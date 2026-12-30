/*
 * SPDX-FileCopyrightText: 2020-2020 CSSlayer <wengxt@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#include "quickphraseprovider.h"
#include <fcntl.h>
#include <cstddef>
#include <istream>
#include <string>
#include <string_view>
#include <utility>
#include "fcitx-utils/fdstreambuf.h"
#include "fcitx-utils/fs.h"
#include "fcitx-utils/macros.h"
#include "fcitx-utils/misc.h"
#include "fcitx-utils/standardpaths.h"
#include "fcitx-utils/stringutils.h"
#include "fcitx-utils/utf8.h"
#include "fcitx/inputcontext.h"
#include "fcitx/inputmethodentry.h"
#include "quickphrase.h"
#include "quickphrase_public.h"
#include "spell_public.h"

namespace fcitx {

bool BuiltInQuickPhraseProvider::populate(
    InputContext *, const std::string &userInput,
    const QuickPhraseAddCandidateCallbackV2 &addCandidate) {
    auto start = map_.lower_bound(userInput);
    auto end = map_.end();

    for (; start != end; start++) {
        if (!start->first.starts_with(userInput)) {
            break;
        }
        addCandidate(start->second, start->second, start->first,
                     QuickPhraseAction::Commit);
    }
    return true;
}

void BuiltInQuickPhraseProvider::populateAlternatives(
    const QuickPhraseBuffer &buffer,
    const QuickPhraseSpellLookup &spell,
    const QuickPhraseAddCandidateCallbackV2 &addCandidate) {
    // DFS visits single substitutions from the last group to the first.
    // Only those bounded spell branches may continue past a dictionary miss.
    size_t spellBudget = spell.addon && buffer.userInput().size() <= 12 ? 4 : 0;
    std::string prefix;
    const auto visit = [&](const auto &self, size_t pos, size_t changes) -> void {
        const auto first = map_.lower_bound(prefix);
        const bool inDictionary =
            first != map_.end() && first->first.starts_with(prefix);
        if (!inDictionary && (!spellBudget || changes > 1)) {
            return;
        }
        if (pos == buffer.size()) {
            if (changes && inDictionary) {
                populate(nullptr, prefix, addCandidate);
            }
            if (changes == 1 && spellBudget) {
                spell.populate(prefix, addCandidate);
                --spellBudget;
            }
            return;
        }
        const auto &group = buffer.groups()[pos];
        const auto length = prefix.size();
        if (group.empty()) {
            prefix += buffer.viewAt(pos);
            self(self, pos + 1, changes);
            prefix.resize(length);
        } else {
            for (char letter : group) {
                prefix += letter;
                self(self, pos + 1, changes + (letter != group.front()));
                prefix.resize(length);
                if (!inDictionary && (!spellBudget || changes)) {
                    break;
                }
            }
        }
    };
    visit(visit, 0, 0);
}

void BuiltInQuickPhraseProvider::reloadConfig() {

    map_.clear();
    if (auto file = StandardPaths::global().open(StandardPathsType::PkgData,
                                                 "data/QuickPhrase.mb");
        file.isValid()) {
        load(file.fd());
    }

    auto files = StandardPaths::global().locate(StandardPathsType::PkgData,
                                                "data/quickphrase.d/",
                                                pathfilter::extension(".mb"));
    auto disableFiles = StandardPaths::global().locate(
        StandardPathsType::PkgData, "data/quickphrase.d/",
        pathfilter::extension(".disable"));
    for (const auto &p : files) {
        auto path = p.first;
        // std::filesystem::path can only do +=.
        path += ".disable";
        if (disableFiles.contains(path)) {
            continue;
        }
        UnixFD fd = StandardPaths::openPath(p.second);
        if (fd.isValid()) {
            load(fd.fd());
        }
    }
}

void BuiltInQuickPhraseProvider::load(int fd) {
    IFDStreamBuf buf(fd);
    std::istream in(&buf);
    std::string line;
    while (std::getline(in, line)) {
        std::string_view text = stringutils::trimView(line);
        if (text.empty()) {
            continue;
        }
        if (!utf8::validate(text)) {
            continue;
        }

        auto pos = text.find_first_of(FCITX_WHITESPACE);
        if (pos == std::string::npos) {
            continue;
        }

        auto word = text.find_first_not_of(FCITX_WHITESPACE, pos);
        if (word == std::string::npos) {
            continue;
        }

        std::string key(text.begin(), text.begin() + pos);
        auto wordString = stringutils::unescapeForValue(text.substr(word));

        if (!wordString) {
            continue;
        }
        map_.emplace(std::move(key), std::move(*wordString));
    }
}

SpellQuickPhraseProvider::SpellQuickPhraseProvider(QuickPhrase *parent)
    : parent_(parent), instance_(parent_->instance()) {}

QuickPhraseSpellLookup SpellQuickPhraseProvider::prepare(
    InputContext *ic, const std::string &input) {
    // A grouped letter never changes URL punctuation, so this applies to
    // every branch and can precede even loading the spell addon.
    if (!*parent_->config().enableSpell ||
        input.find_first_of(".@/+%") != std::string::npos) {
        return {};
    }
    auto *spell = this->spell();
    if (!spell) {
        return {};
    }
    std::string lang = *parent_->config().fallbackSpellLanguage;
    if (const auto *entry = instance_->inputMethodEntry(ic)) {
        if (spell->call<ISpell::checkDict>(entry->languageCode())) {
            lang = entry->languageCode();
        } else if (lang == entry->languageCode() ||
                   !spell->call<ISpell::checkDict>(lang)) {
            return {};
        }
    }

    return {spell, std::move(lang),
            static_cast<size_t>(instance_->globalConfig().defaultPageSize())};
}

void QuickPhraseSpellLookup::populate(
    const std::string &input,
    const QuickPhraseAddCandidateCallbackV2 &addCandidate) const {
    if (!addon) {
        return;
    }
    const auto result = addon->call<ISpell::hint>(language, input, limit);
    for (const auto &word : result) {
        addCandidate(word, word, "", QuickPhraseAction::Commit);
    }
}

bool CallbackQuickPhraseProvider::populate(
    InputContext *ic, const std::string &userInput,
    const QuickPhraseAddCandidateCallbackV2 &addCandidate) {
    for (const auto &callback : callbackV2_.view()) {
        if (!callback(ic, userInput, addCandidate)) {
            return false;
        }
    }
    for (const auto &callback : callback_.view()) {
        if (!callback(ic, userInput,
                      [&addCandidate](const std::string &word,
                                      const std::string &aux,
                                      QuickPhraseAction action) {
                          return addCandidate(word, aux, "", action);
                      })) {
            return false;
        }
    }
    return true;
}

} // namespace fcitx

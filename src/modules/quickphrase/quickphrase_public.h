/*
 * SPDX-FileCopyrightText: 2017-2017 CSSlayer <wengxt@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#ifndef _FCITX_MODULES_QUICKPHRASE_QUICKPHRASE_PUBLIC_H_
#define _FCITX_MODULES_QUICKPHRASE_QUICKPHRASE_PUBLIC_H_

#include <functional>
#include <memory>
#include <string>
#include <fcitx-utils/handlertable.h>
#include <fcitx-utils/key.h>
#include <fcitx-utils/metastring.h>
#include <fcitx/addoninstance.h>
#include <fcitx/inputcontext.h>

namespace fcitx {

enum class QuickPhraseAction {
    Commit,
    TypeToBuffer,
    DigitSelection,
    AlphaSelection,
    NoneSelection,
    DoNothing,
    AutoCommit,
};

using QuickPhraseAddCandidateCallback = std::function<void(
    const std::string &, const std::string &, QuickPhraseAction action)>;
using QuickPhraseProviderCallback =
    std::function<bool(InputContext *ic, const std::string &,
                       const QuickPhraseAddCandidateCallback &)>;

using QuickPhraseAddCandidateCallbackV2 =
    std::function<void(const std::string &, const std::string &,
                       const std::string &, QuickPhraseAction action)>;
using QuickPhraseProviderCallbackV2 =
    std::function<bool(InputContext *ic, const std::string &,
                       const QuickPhraseAddCandidateCallbackV2 &)>;
using QuickPhraseRestoreCallback =
    std::function<void(InputContext *ic, const std::string &buffer)>;

} // namespace fcitx

/// Whether QuickPhrase currently owns key handling for this input context.
FCITX_ADDON_DECLARE_FUNCTION(QuickPhrase, isActive, bool(InputContext *ic));

/// Insert literal text or one ordered ASCII key group into an active session.
/// Returns false when the caller should handle the input normally.
FCITX_ADDON_DECLARE_FUNCTION(QuickPhrase, typeInput,
                             bool(InputContext *ic, const std::string &text,
                                  bool grouped));

/// Trigger quickphrase, with following format:
/// description_text prefix_text
FCITX_ADDON_DECLARE_FUNCTION(QuickPhrase, trigger,
                             void(InputContext *ic, const std::string &text,
                                  const std::string &prefix,
                                  const std::string &str,
                                  const std::string &alt, const Key &key));
FCITX_ADDON_DECLARE_FUNCTION(QuickPhrase, setBuffer,
                             void(InputContext *ic, const std::string &text));
// Set buffer with a restore callback.
// If after "backspace", the current buffer is restore to the original value,
// the callback will be invoked, to allow input method to restore the buffer to
// original state.
FCITX_ADDON_DECLARE_FUNCTION(QuickPhrase, setBufferWithRestoreCallback,
                             void(InputContext *ic, const std::string &text,
                                  const std::string &original,
                                  QuickPhraseRestoreCallback callback));

FCITX_ADDON_DECLARE_FUNCTION(
    QuickPhrase, addProvider,
    std::unique_ptr<HandlerTableEntry<QuickPhraseProviderCallback>>(
        QuickPhraseProviderCallback));

FCITX_ADDON_DECLARE_FUNCTION(
    QuickPhrase, addProviderV2,
    std::unique_ptr<HandlerTableEntry<QuickPhraseProviderCallbackV2>>(
        QuickPhraseProviderCallbackV2));

#endif // _FCITX_MODULES_QUICKPHRASE_QUICKPHRASE_PUBLIC_H_

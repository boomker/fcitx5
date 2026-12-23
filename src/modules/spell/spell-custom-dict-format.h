/*
 * SPDX-FileCopyrightText: 2026-2026 CSSlayer <wengxt@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#ifndef _FCITX_MODULES_SPELL_SPELL_CUSTOM_DICT_FORMAT_H_
#define _FCITX_MODULES_SPELL_SPELL_CUSTOM_DICT_FORMAT_H_

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "fcitx-utils/charutils.h"
#include "fcitx-utils/endian_p.h"
#include "fcitx-utils/utf8.h"
#include "radixtrie.h"

namespace fcitx {

inline constexpr std::string_view kSpellDictBinMagic = "FSCD0001";
inline constexpr float kSpellDictFreqCostScale = 1024.0F;
inline constexpr float kSpellApostropheExactBonus = 6.5F;

inline constexpr uint32_t kSpellWordFlagHasApostrophe = 1U << 0U;
inline constexpr uint32_t kSpellWordFlagApostropheOmitted = 1U << 1U;

inline constexpr uint32_t kSpellWordOffsetBits = 23U;
inline constexpr uint32_t kSpellWordLenBits = 7U;
inline constexpr uint32_t kSpellWordMaxOffset =
    (1U << kSpellWordOffsetBits) - 1U;
inline constexpr uint32_t kSpellWordMaxLen = (1U << kSpellWordLenBits) - 1U;

struct SpellDictHeader {
    std::array<char, 8> magic;
    uint32_t trieBytes;
    uint32_t stringPoolBytes;
    uint32_t maxKeyChars;
};
static_assert(sizeof(SpellDictHeader) == 20);

inline std::optional<SpellDictHeader>
parseSpellDictHeader(std::span<const std::byte> bytes) noexcept {
    static_assert(alignof(SpellDictHeader) == alignof(uint32_t));
    if (bytes.size() < sizeof(SpellDictHeader) ||
        (reinterpret_cast<uintptr_t>(bytes.data()) %
         alignof(SpellDictHeader)) != 0) {
        return std::nullopt;
    }
    const auto &header =
        *reinterpret_cast<const SpellDictHeader *>(bytes.data());
    const auto maxKeyChars = le32toh(header.maxKeyChars);
    if (std::string_view(header.magic.data(), header.magic.size()) !=
            kSpellDictBinMagic ||
        maxKeyChars > kSpellWordMaxLen) {
        return std::nullopt;
    }
    return SpellDictHeader{
        .magic = header.magic,
        .trieBytes = le32toh(header.trieBytes),
        .stringPoolBytes = le32toh(header.stringPoolBytes),
        .maxKeyChars = maxKeyChars,
    };
}

// The caller owns the backing bytes for both the trie and the string pool.
struct SpellDictView {
    RadixTrieView trie;
    std::string_view stringPool;
    uint32_t maxKeyChars;
};

inline std::optional<SpellDictView>
parseSpellDict(std::span<const std::byte> bytes) noexcept {
    const auto header = parseSpellDictHeader(bytes);
    if (!header) {
        return std::nullopt;
    }
    const auto data = bytes.subspan(sizeof(SpellDictHeader));
    RadixTrieView trie;
    if (header->trieBytes > data.size() ||
        data.size() - header->trieBytes != header->stringPoolBytes ||
        !trie.load(data.first(header->trieBytes))) {
        return std::nullopt;
    }
    const auto pool = data.subspan(header->trieBytes);
    return SpellDictView{
        .trie = trie,
        .stringPool = {reinterpret_cast<const char *>(pool.data()), pool.size()},
        .maxKeyChars = header->maxKeyChars,
    };
}

struct SpellWordRef {
    uint32_t offset;
    uint16_t len; // 0 means display word matches the RadixTrie key verbatim.
    uint8_t flags;
};

inline uint32_t packSpellWordRef(uint32_t offset, uint16_t len, uint8_t flags) {
    return (offset & kSpellWordMaxOffset) |
           ((static_cast<uint32_t>(len) & kSpellWordMaxLen)
            << kSpellWordOffsetBits) |
           ((static_cast<uint32_t>(flags) & 0x3U)
            << (kSpellWordOffsetBits + kSpellWordLenBits));
}

inline SpellWordRef unpackSpellWordRef(uint32_t packed) noexcept {
    return SpellWordRef{
        .offset = packed & kSpellWordMaxOffset,
        .len = static_cast<uint16_t>((packed >> kSpellWordOffsetBits) &
                                     kSpellWordMaxLen),
        .flags = static_cast<uint8_t>(
            packed >> (kSpellWordOffsetBits + kSpellWordLenBits)),
    };
}

// Invert the dict's logistic-like frequency compression ceff ~= 65535*f/(f+K)
// via logit: log2((65535 - ceff) / ceff) = -log2(f) + const.
// Adding 16 shifts the highest frequency (ceff = 65534) to 0.0 bits, with rare
// words around ~24 bits.
inline float ceffToFreqCost(uint16_t ceff) {
    constexpr uint16_t kMaxCeff = 65535;
    const uint16_t clamped = std::clamp<uint16_t>(ceff, 1, kMaxCeff - 1);
    return std::log2(static_cast<float>(kMaxCeff - clamped) /
                     static_cast<float>(clamped)) +
           16.0F;
}

inline uint16_t encodeFreqCost(float freqCost) {
    const float scaled =
        std::clamp(freqCost * kSpellDictFreqCostScale, 0.0F,
                   static_cast<float>(std::numeric_limits<uint16_t>::max()));
    return static_cast<uint16_t>(std::lround(scaled));
}

inline float decodeFreqCost(uint16_t encoded) noexcept {
    return static_cast<float>(encoded) / kSpellDictFreqCostScale;
}

inline std::string foldLowerUtf8(std::string_view text,
                                 std::vector<uint32_t> *codepoints = nullptr) {
    if (codepoints != nullptr) {
        codepoints->clear();
    }
    if (text.empty()) {
        return {};
    }
    std::string folded;
    folded.reserve(text.size());
    try {
        const auto range = utf8::MakeUTF8CharRange(text);
        for (auto iter = range.begin(); iter != range.end(); ++iter) {
            const uint32_t c = *iter;
            if (c == 0) {
                break;
            }
            if (c < 0x80U) {
                const char lower = charutils::tolower(static_cast<char>(c));
                if (codepoints != nullptr) {
                    codepoints->push_back(static_cast<uint8_t>(lower));
                }
                folded.push_back(lower);
            } else {
                if (codepoints != nullptr) {
                    codepoints->push_back(c);
                }
                folded.append(iter.view());
            }
        }
    } catch (const std::exception &) {
        if (codepoints != nullptr) {
            codepoints->clear();
        }
        return {};
    }
    return folded;
}

} // namespace fcitx

#endif // _FCITX_MODULES_SPELL_SPELL_CUSTOM_DICT_FORMAT_H_

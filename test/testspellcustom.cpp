/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include "fcitx-utils/endian_p.h"
#include "fcitx-utils/log.h"
#include "fcitx-utils/testing.h"
#include "radixtrie.h"
#include "spell-custom-dict-format.h"
#include "spell-custom-dict.h"
#include "spell-custom.h"

using namespace fcitx;

int main() {
    const auto root = std::filesystem::current_path() / "testspellcustom-data";
    const auto dir = root / "spell";
    std::filesystem::create_directories(dir);
    setupTestingEnvironmentPath(root, {}, {root});

    RadixTrieBuilder builder;
    builder.add("apple", 0, 1);
    builder.add("z", 0, 1);
    auto bytes = builder.serialize();
    const SpellDictHeader header{{'F', 'S', 'C', 'D', '0', '0', '0', '1'},
                                 htole32(static_cast<uint32_t>(bytes.size())),
                                 0,
                                 htole32(5)};
    const auto writeDict = [&](const char *name, bool truncated) {
        std::ofstream out(dir / name, std::ios::binary);
        out.write(reinterpret_cast<const char *>(&header), sizeof(header));
        if (!truncated) {
            out.write(reinterpret_cast<const char *>(bytes.data()),
                      bytes.size());
        }
        out.close();
        FCITX_ASSERT(out);
    };

    writeDict("xx_dict.fscd", true);
    writeDict("zz_dict.fscd", false);
    SpellCustom provider(nullptr);
    FCITX_ASSERT(!provider.checkDict(""));
    FCITX_ASSERT(!provider.checkDict("xx"));
    FCITX_ASSERT(!SpellCustomDict::checkDict("xx"));

    // A broken regional dictionary must not silently use the valid base file.
    const auto regional = dir / "zz_US_dict.fscd";
    writeDict("zz_US_dict.fscd", true);
    FCITX_ASSERT(!provider.checkDict("zz_US"));
    FCITX_ASSERT(provider.hint("zz_US", "apple", 5).empty());
    FCITX_ASSERT(std::filesystem::remove(regional));
    FCITX_ASSERT(std::filesystem::create_directory(regional));
    FCITX_ASSERT(!provider.checkDict("zz_US"));
    FCITX_ASSERT(std::filesystem::remove(regional));

    // Missing regional file. The check must cache the loaded base dictionary.
    FCITX_ASSERT(provider.checkDict("zz_US"));
    FCITX_ASSERT(std::filesystem::remove(dir / "zz_dict.fscd"));
    FCITX_ASSERT(provider.checkDict("zz_US"));
    const auto hints = provider.hint("zz_US", "aplpe", 5);
    FCITX_ASSERT(hints.size() == 1 && hints.front().second == "apple");
    FCITX_ASSERT(!provider.checkDict("zz_CA"));
    FCITX_ASSERT(provider.checkDict("zz_US"));

    // An invalid UTF-8 label after a valid match must not yield partial hints.
    FCITX_ASSERT(bytes.back() == std::byte{'z'});
    bytes.back() = std::byte{0xff};
    writeDict("yy_dict.fscd", false);
    FCITX_ASSERT(provider.checkDict("yy"));
    FCITX_ASSERT(provider.hint("yy", "apple", 5).empty());

    std::filesystem::remove(dir / "yy_dict.fscd");
    std::filesystem::remove(dir / "xx_dict.fscd");
    std::filesystem::remove(dir);
    std::filesystem::remove(root);
}

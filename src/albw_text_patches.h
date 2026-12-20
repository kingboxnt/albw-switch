#pragma once

// Rewords a few handheld-specific control messages in memory when the game
// unpacks its message archives; the game data on disk stays untouched. Every
// replacement is the exact same UTF-16 code-unit length as the text it
// replaces, so no message moves and no MSBT offset table changes.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace StarboardTitle {

struct AlbwTextReplacement {
    std::u16string_view Find;
    std::u16string_view Replace;
};

inline constexpr std::array<AlbwTextReplacement, 11U> kAlbwTextReplacements{{
    // Getting the lamp.
    {u"Equip it\non the Touch Screen.", u"Equip it\nfrom the Items menu."},
    // The Maiamai Map icon on the map page.
    {u"Go on\u2014tap the ", u"Go on\u2014try the "},
    {u"icon on\nyour Touch Screen!", u"icon on\nthe Map menu page!"},
    // Entering a file name.
    {u"Type on the Touch Screen.", u"Type with the keys shown."},
    // Sahasrahla's map zoom tip (3DS + / - icons -> Switch ZR / ZL).
    {u"by using\n\uE045 and \uE046.", u"by using\nZR & ZL."},
    // Milk Bar customer's map zoom line.
    {u"going all \uE045\uE046\uE045\uE046", u"using ZR or ZL"},
    // Pause menu button prompt.
    {u"opened by pressing\nSTART.", u"opened with the +\nbutton."},
    // Octoball Derby stance control.
    {u"Move the Circle Pad up", u"Move the Left Stick up"},
    // Ravio's Quick Equip tutorial lines.
    {u"Press your equipped items to use", u"Press + to open your menu or use"},
    {u"using the Items button.", u"using the + Items menu."},
    {u"taking a\nlook at the lower screen?", u"pressing +\nto open the Items menu?"},
}};

[[nodiscard]] constexpr bool AlbwTextReplacementsKeepLength() noexcept {
    for (const AlbwTextReplacement& entry : kAlbwTextReplacements) {
        if (entry.Find.size() < 2U || entry.Find.size() > 64U || entry.Find.size() != entry.Replace.size()) {
            return false;
        }
    }
    return true;
}
static_assert(AlbwTextReplacementsKeepLength(), "A replacement must be as long as the wording it replaces");

inline constexpr size_t kAlbwTextReplacementMaxUnits = 64U;

// Fast O(1) header check so large 3D/model/layout archives (2+ MiB) skip the
// UTF-16 message scan without touching their payload bytes. Every language
// message archive is either a raw MsgStdBn/MsgFlwBn file or a SARC archive
// whose first file begins with "MsgStdBn" or "MsgFlwBn".
[[nodiscard]] inline bool AlbwIsMessageArchive(std::span<const uint8_t> data) noexcept {
    const auto isMsgMagic = [](std::span<const uint8_t> s) noexcept -> bool {
        return s.size() >= 8U && s[0] == 'M' && s[1] == 's' && s[2] == 'g' && s[6] == 'B' && s[7] == 'n' &&
               ((s[3] == 'S' && s[4] == 't' && s[5] == 'd') || (s[3] == 'F' && s[4] == 'l' && s[5] == 'w'));
    };
    if (isMsgMagic(data)) {
        return true;
    }
    if (data.size() < 20U || data[0] != 'S' || data[1] != 'A' || data[2] != 'R' || data[3] != 'C') {
        return false;
    }
    const uint16_t bom = static_cast<uint16_t>(data[6]) | (static_cast<uint16_t>(data[7]) << 8U);
    uint32_t dataOffset = 0U;
    if (bom == 0xFEFFU) {
        dataOffset = static_cast<uint32_t>(data[12]) | (static_cast<uint32_t>(data[13]) << 8U) |
                     (static_cast<uint32_t>(data[14]) << 16U) | (static_cast<uint32_t>(data[15]) << 24U);
    } else if (bom == 0xFFFEU) {
        dataOffset = (static_cast<uint32_t>(data[12]) << 24U) | (static_cast<uint32_t>(data[13]) << 16U) |
                     (static_cast<uint32_t>(data[14]) << 8U) | static_cast<uint32_t>(data[15]);
    } else {
        return false;
    }
    if (dataOffset >= data.size() || data.size() - dataOffset < 8U) {
        return false;
    }
    return isMsgMagic(data.subspan(dataOffset));
}

// Rewords the messages in one unpacked archive. Returns whether any changed.
inline bool AlbwPatchMessageText(std::span<uint8_t> data) noexcept {
    if (!AlbwIsMessageArchive(data)) {
        return false;
    }
    bool changed = false;
    for (const AlbwTextReplacement& entry : kAlbwTextReplacements) {
        const size_t bytes = entry.Find.size() * 2U;
        if (entry.Find.size() > kAlbwTextReplacementMaxUnits || data.size() < bytes) {
            continue;
        }
        std::array<uint8_t, kAlbwTextReplacementMaxUnits * 2U> needle{};
        for (size_t i = 0U; i < entry.Find.size(); ++i) {
            const uint16_t unit = static_cast<uint16_t>(entry.Find[i]);
            needle[i * 2U] = static_cast<uint8_t>(unit & 0xFFU);
            needle[i * 2U + 1U] = static_cast<uint8_t>(unit >> 8U);
        }
        const size_t probe = bytes - 2U;
        std::array<size_t, 256U> skip{};
        skip.fill(probe + 1U);
        for (size_t i = 0U; i < probe; ++i) {
            skip[needle[i]] = probe - i;
        }
        const size_t end = data.size() - bytes;
        for (size_t at = 0U; at <= end;) {
            const uint8_t seen = data[at + probe];
            if (seen != needle[probe] ||
                !std::equal(needle.begin(), needle.begin() + static_cast<std::ptrdiff_t>(bytes),
                            data.begin() + static_cast<std::ptrdiff_t>(at))) {
                at += skip[seen];
                continue;
            }
            for (size_t i = 0U; i < entry.Replace.size(); ++i) {
                const uint16_t unit = static_cast<uint16_t>(entry.Replace[i]);
                data[at + i * 2U] = static_cast<uint8_t>(unit & 0xFFU);
                data[at + i * 2U + 1U] = static_cast<uint8_t>(unit >> 8U);
            }
            changed = true;
            at += bytes;
        }
    }
    return changed;
}

} // namespace StarboardTitle

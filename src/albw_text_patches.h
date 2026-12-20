#pragma once

// A few of the game's messages name the handheld's touch screen, which this
// port does not have: items are equipped from the Items page of the menu and
// the map is a page of it too. Those messages are reworded here, in memory,
// when the game unpacks its message archives; the game data stays as it is.
// Every replacement is exactly as long as the wording it replaces, so no
// message moves and no table inside the archive changes.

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

inline constexpr std::array<AlbwTextReplacement, 4U> kAlbwTextReplacements{{
    // Getting the lamp.
    {u"Equip it\non the Touch Screen.", u"Equip it\nfrom the Items menu."},
    // The Maiamai Map, which is an icon on the map.
    {u"Go on\u2014tap the ", u"Go on\u2014try the "},
    {u"icon on\nyour Touch Screen!", u"icon on\nthe Map menu page!"},
    // Entering a name.
    {u"Type on the Touch Screen.", u"Type with the keys shown."},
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

// Rewords the messages in one unpacked archive. Returns whether any changed.
inline bool AlbwPatchMessageText(std::span<uint8_t> data) noexcept {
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
        // Most of an archive is not text. The low byte of the wording's last
        // character is looked at first, and a byte the wording does not hold
        // skips the search ahead by nearly the wording's whole length.
        const size_t probe = bytes - 2U;
        std::array<size_t, 256U> skip{};
        skip.fill(probe + 1U);
        for (size_t i = 0U; i < probe; ++i) {
            skip[needle[i]] = probe - i;
        }
        const size_t end = data.size() - bytes;
        for (size_t at = 0U; at <= end;) {
            const uint8_t seen = data[at + probe];
            if (seen != needle[probe] || !std::equal(needle.begin(), needle.begin() + static_cast<std::ptrdiff_t>(bytes),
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

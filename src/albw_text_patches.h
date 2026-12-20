#pragma once

// Rewords a few handheld-specific control messages in memory when the game
// unpacks its message archives; the game data on disk stays untouched. Every
// replacement is the exact same UTF-16 code-unit length as the text it
// replaces, so no message moves and no MSBT offset table changes.

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace StarboardTitle {

struct AlbwTextReplacement {
    std::u16string_view Find;
    std::u16string_view Replace;
};

// Dynamic flag synced from Starboard's live Button Mapping: true when 3DS L/R
// (Boots/Shield) are bound to Switch ZL/ZR and map zoom is on L/R (the default
// ALBW Switch layout), false when the player binds Boots/Shield back to L/R.
inline std::atomic<bool>& AlbwTriggersAsShouldersTextFlag() noexcept {
    static std::atomic<bool> flag{true};
    return flag;
}

inline constexpr std::array<AlbwTextReplacement, 9U> kAlbwCommonTextReplacements{{
    // Getting the lamp.
    {u"Equip it\non the Touch Screen.", u"Equip it\nfrom the Items menu."},
    // The Maiamai Map icon on the map page.
    {u"Go on\u2014tap the ", u"Go on\u2014try the "},
    {u"icon on\nyour Touch Screen!", u"icon on\nthe Map menu page!"},
    // Entering a file name.
    {u"Type on the Touch Screen.", u"Type with the keys shown."},
    // Pause menu button prompt.
    {u"opened by pressing\nSTART.", u"opened with the +\nbutton."},
    // Octoball Derby stance control.
    {u"Move the Circle Pad up", u"Move the Left Stick up"},
    // Ravio's Quick Equip tutorial lines.
    {u"Press your equipped items to use", u"Press + to open your menu or use"},
    {u"using the Items button.", u"using the + Items menu."},
    {u"taking a\nlook at the lower screen?", u"pressing +\nto open the Items menu?"},
}};

// Trigger-shoulder replacements (default Switch layout: ZL=Boots, ZR=Shield,
// L=Map Out, R=Map In). Every replacement matches the source length identically.
inline constexpr std::array<AlbwTextReplacement, 10U> kAlbwTriggerShoulderReplacements{{
    // Sahasrahla's map zoom tip (3DS + / - icons -> Switch R / L).
    {u"by using\n\uE045 and \uE046.", u"by using\nR and L."},
    // Milk Bar customer's map zoom line.
    {u"going all \uE045\uE046\uE045\uE046 with 'em.", u"zooming in with R and L."},
    // Pegasus Boots tutorials & item-get text (3DS L -> Switch ZL).
    {u"Press \uE004 for a", u"Hold ZL for a"},
    {u"press \uE004.", u"hold ZL."},
    // Shield tutorials, shop tip, and Gear text (3DS R -> Switch ZR).
    {u"Just press \uE005 to hold it", u"Just hold ZR to keep it"},
    {u"Press and\nhold \uE005 to raise it.", u"Hold down\nZR to raise shield."},
    {u"Hold it up with \uE005.", u"Hold ZR to use it."},
    {u"Raise it with \uE005", u"Hold ZR anytime"},
    {u"Raise it with\n\uE005 to block flames", u"Hold ZR anytime\nto block flames"},
    // Save-file delete confirmation prompt (X + 3DS L + 3DS R -> X + ZL & ZR).
    {u"Hold X, L and R Buttons", u"Hold X, ZL & ZR Buttons"},
}};

// Classic shoulder replacements when the player rebinds 3DS L/R back to L/R
// and map zoom to ZR/ZL in Button Mapping.
inline constexpr std::array<AlbwTextReplacement, 2U> kAlbwClassicShoulderReplacements{{
    {u"by using\n\uE045 and \uE046.", u"by using\nZR & ZL."},
    {u"going all \uE045\uE046\uE045\uE046", u"using ZR or ZL"},
}};

// Backwards-compatible alias for unit tests inspecting common replacements.
inline constexpr const auto& kAlbwTextReplacements = kAlbwCommonTextReplacements;

template <size_t N>
[[nodiscard]] constexpr bool AlbwReplacementTableKeepsLength(
    const std::array<AlbwTextReplacement, N>& table) noexcept {
    for (const AlbwTextReplacement& entry : table) {
        if (entry.Find.size() < 2U || entry.Find.size() > 64U || entry.Find.size() != entry.Replace.size()) {
            return false;
        }
    }
    return true;
}

static_assert(AlbwReplacementTableKeepsLength(kAlbwCommonTextReplacements),
              "Every common replacement must match the source UTF-16 length");
static_assert(AlbwReplacementTableKeepsLength(kAlbwTriggerShoulderReplacements),
              "Every trigger-shoulder replacement must match the source UTF-16 length");
static_assert(AlbwReplacementTableKeepsLength(kAlbwClassicShoulderReplacements),
              "Every classic-shoulder replacement must match the source UTF-16 length");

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

inline bool AlbwApplyReplacementTable(std::span<uint8_t> data,
                                      std::span<const AlbwTextReplacement> table) noexcept {
    bool changed = false;
    for (const AlbwTextReplacement& entry : table) {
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

// Rewords the messages in one unpacked archive. Returns whether any changed.
inline bool AlbwPatchMessageText(std::span<uint8_t> data) noexcept {
    if (!AlbwIsMessageArchive(data)) {
        return false;
    }
    bool changed = AlbwApplyReplacementTable(data, kAlbwCommonTextReplacements);
    if (AlbwTriggersAsShouldersTextFlag().load(std::memory_order_relaxed)) {
        changed |= AlbwApplyReplacementTable(data, kAlbwTriggerShoulderReplacements);
    } else {
        changed |= AlbwApplyReplacementTable(data, kAlbwClassicShoulderReplacements);
    }
    return changed;
}

} // namespace StarboardTitle

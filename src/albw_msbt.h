#pragma once

// Reads authentic item, gear, sage, counter, and banner strings directly from
// the user's installed LanguageBoot.szs archive (hash-only SARC containing
// MsgStdBn MSBT tables). Resolves every MSBT file by anchor label rather than
// hardcoded filename hashes so EUR, USA, and JPN copies all work seamlessly.
//
// Generic MsgStdBn (MSBT) & SARC binary parsing lives in starboard-ctr's
// `ctr_msbt.h`; this file only holds ALBW's LanguageBoot table anchor logic
// and control-tag substitutions.

#include "ctr_msbt.h"
#include "starboard_title_overlay.h"

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace StarboardTitle {

using AlbwMsbtRawEntry = StarboardCtr::MsbtRawEntry;
using AlbwMsbtTable = StarboardCtr::MsbtTable;

[[nodiscard]] inline bool ParseAlbwMsbt(std::span<const uint8_t> data, AlbwMsbtTable& out) {
    return StarboardCtr::ParseMsbt(data, out);
}

// Holds all localized item, gear, sage, counter, and banner strings decoded
// once from the active language's LanguageBoot.szs archive.
struct AlbwLocalizedStrings {
    bool Loaded = false;
    bool Tried = false;
    std::string LoadedLanguage;
    std::unordered_map<std::string, std::string> Items;
    std::unordered_map<std::string, std::string> Gear;
    std::unordered_map<std::string, std::string> Locations;
    std::string BannerItems;
    std::string BannerGear;
    std::string WarpCaption;
    std::string WarpNoVanesInfo;
    std::string WarpOkLabel;
    std::string WarpCancelLabel;

    [[nodiscard]] std::string_view ItemText(std::string_view label, std::string_view fallback = {}) const noexcept {
        const auto it = Items.find(std::string(label));
        return (it != Items.end() && !it->second.empty()) ? std::string_view(it->second) : fallback;
    }

    [[nodiscard]] std::string_view GearText(std::string_view label, std::string_view fallback = {}) const noexcept {
        const auto it = Gear.find(std::string(label));
        return (it != Gear.end() && !it->second.empty()) ? std::string_view(it->second) : fallback;
    }

    [[nodiscard]] std::string_view LocationText(std::string_view label, std::string_view fallback = {}) const noexcept {
        const auto it = Locations.find(std::string(label));
        return (it != Locations.end() && !it->second.empty()) ? std::string_view(it->second) : fallback;
    }

    [[nodiscard]] std::string_view WarpCaptionText(
        std::string_view fallback = "Where do you want to go?") const noexcept {
        return !WarpCaption.empty() ? std::string_view(WarpCaption) : fallback;
    }

    [[nodiscard]] std::string_view WarpNoVanesText(
        std::string_view fallback = "You haven't found any weather vanes here yet.") const noexcept {
        return !WarpNoVanesInfo.empty() ? std::string_view(WarpNoVanesInfo) : fallback;
    }

    [[nodiscard]] std::string_view WarpOkText(std::string_view fallback = "OK") const noexcept {
        return !WarpOkLabel.empty() ? std::string_view(WarpOkLabel) : fallback;
    }

    [[nodiscard]] std::string_view WarpCancelText(std::string_view fallback = "Cancel") const noexcept {
        return !WarpCancelLabel.empty() ? std::string_view(WarpCancelLabel) : fallback;
    }

    // Substitutes "{N}" placeholders (from MSBT <1:5:...>) with an integer count.
    [[nodiscard]] static std::string FormatCount(std::string_view tmpl, uint32_t count) {
        const size_t pos = tmpl.find("{N}");
        if (pos == std::string_view::npos) {
            return std::string(tmpl);
        }
        std::string out;
        out.reserve(tmpl.size() + 8U);
        out.append(tmpl.substr(0U, pos));
        out.append(std::to_string(count));
        out.append(tmpl.substr(pos + 3U));
        return out;
    }

    // Loads from a raw decompressed SARC buffer (testable on host without RomFS).
    bool LoadFromLanguageBootSarc(std::span<const uint8_t> sarc) {
        Items.clear();
        Gear.clear();
        Locations.clear();
        BannerItems.clear();
        BannerGear.clear();
        WarpCaption.clear();
        WarpNoVanesInfo.clear();
        WarpOkLabel.clear();
        WarpCancelLabel.clear();
        Loaded = false;

        AlbwMsbtTable itemsTable{};
        AlbwMsbtTable gearTable{};
        AlbwMsbtTable npcTable{};
        std::vector<AlbwMsbtTable> itemNameTables;
        std::vector<AlbwMsbtTable> locationTables;
        AlbwMsbtTable bannerTable{};
        AlbwMsbtTable warpCaptionTable{};
        AlbwMsbtTable warpInfoTable{};
        bool haveItems = false;
        bool haveGear = false;
        bool haveNpc = false;
        bool haveBanner = false;
        bool haveWarpCaption = false;
        bool haveWarpInfo = false;

        const bool parsedSarc = StarboardCtr::ForEachSarcEntry(
            sarc, [&](uint32_t /*nameHash*/, std::span<const uint8_t> entryBytes) {
                if (entryBytes.size() < 0x20U || entryBytes[0] != 'M' || entryBytes[1] != 's' ||
                    entryBytes[2] != 'g') {
                    return;
                }
                AlbwMsbtTable tbl{};
                if (!ParseAlbwMsbt(entryBytes, tbl)) {
                    return;
                }
                if (!haveItems && tbl.HasLabel("is_name_icerod_rental")) {
                    itemsTable = std::move(tbl);
                    haveItems = true;
                } else if (!haveGear && tbl.HasLabel("cl_name_sword")) {
                    gearTable = std::move(tbl);
                    haveGear = true;
                } else if (!haveNpc && tbl.HasLabel("npc_name_zelda")) {
                    npcTable = std::move(tbl);
                    haveNpc = true;
                } else if (tbl.HasLabel("item_name_icerod")) {
                    itemNameTables.push_back(std::move(tbl));
                } else if (tbl.HasLabel("loc_name_east")) {
                    locationTables.push_back(std::move(tbl));
                } else if (!haveWarpCaption && tbl.HasLabel("T_ItemNameR_00") && tbl.HasLabel("T_Caption_00")) {
                    warpCaptionTable = std::move(tbl);
                    haveWarpCaption = true;
                } else if (!haveWarpInfo && tbl.HasLabel("L_BtnOK_00_T_Btn_00") &&
                           tbl.HasLabel("L_BtnCancel_00_T_Btn_00") && tbl.HasLabel("T_Information_00")) {
                    warpInfoTable = std::move(tbl);
                    haveWarpInfo = true;
                } else if (!haveBanner && tbl.HasLabel("TextBox_00") && tbl.HasLabel("TextBox_01")) {
                    const auto* b0 = tbl.Find("TextBox_00");
                    const auto* b1 = tbl.Find("TextBox_01");
                    if (b0 != nullptr && b1 != nullptr &&
                        !StarboardCtr::DecodePlainMsbtUnits(b0->Units).empty() &&
                        !StarboardCtr::DecodePlainMsbtUnits(b1->Units).empty()) {
                        bannerTable = std::move(tbl);
                        haveBanner = true;
                    }
                }
            });
        if (!parsedSarc || (!haveItems && !haveGear)) {
            return false;
        }

        // Resolve inline lowercase (variant 0) vs Title Case (variant 1) item names.
        std::vector<std::string> itemNamesLower;
        std::vector<std::string> itemNamesTitle;
        if (!itemNameTables.empty()) {
            size_t lowerIdx = 0U;
            size_t titleIdx = itemNameTables.size() > 1U ? 1U : 0U;
            if (itemNameTables.size() >= 2U) {
                const auto* probe0 = itemNameTables[0].Find("item_name_bomb");
                if (probe0 != nullptr) {
                    const std::string s0 = StarboardCtr::DecodePlainMsbtUnits(probe0->Units);
                    if (!s0.empty() && std::isupper(static_cast<unsigned char>(s0[0]))) {
                        lowerIdx = 1U;
                        titleIdx = 0U;
                    }
                }
            }
            itemNamesLower.reserve(itemNameTables[lowerIdx].Entries.size());
            for (const auto& e : itemNameTables[lowerIdx].Entries) {
                itemNamesLower.push_back(StarboardCtr::DecodePlainMsbtUnits(e.Units));
            }
            itemNamesTitle.reserve(itemNameTables[titleIdx].Entries.size());
            for (const auto& e : itemNameTables[titleIdx].Entries) {
                itemNamesTitle.push_back(StarboardCtr::DecodePlainMsbtUnits(e.Units));
            }
        }
        std::vector<std::string> npcNames;
        if (haveNpc) {
            npcNames.reserve(npcTable.Entries.size());
            for (const auto& e : npcTable.Entries) {
                npcNames.push_back(StarboardCtr::DecodePlainMsbtUnits(e.Units));
            }
        }
        std::vector<std::string> locationNamesLower;
        std::vector<std::string> locationNamesTitle;
        size_t titleLocIdx = 0U;
        if (!locationTables.empty()) {
            size_t lowerLocIdx = 0U;
            titleLocIdx = locationTables.size() > 1U ? 1U : 0U;
            if (locationTables.size() >= 2U) {
                const auto* probe0 = locationTables[0].Find("loc_name_east");
                if (probe0 != nullptr) {
                    const std::string s0 = StarboardCtr::DecodePlainMsbtUnits(probe0->Units);
                    if (!s0.empty() && std::isupper(static_cast<unsigned char>(s0[0]))) {
                        lowerLocIdx = 1U;
                        titleLocIdx = 0U;
                    }
                }
            }
            locationNamesLower.reserve(locationTables[lowerLocIdx].Entries.size());
            for (const auto& e : locationTables[lowerLocIdx].Entries) {
                locationNamesLower.push_back(StarboardCtr::DecodePlainMsbtUnits(e.Units));
            }
            locationNamesTitle.reserve(locationTables[titleLocIdx].Entries.size());
            for (const auto& e : locationTables[titleLocIdx].Entries) {
                locationNamesTitle.push_back(StarboardCtr::DecodePlainMsbtUnits(e.Units));
            }
        }

        const auto resolveEntry = [&](std::span<const uint16_t> units) -> std::string {
            std::string out;
            out.reserve(units.size());
            for (size_t i = 0U; i < units.size(); ++i) {
                const uint16_t u = units[i];
                if (u == 0x0000U) {
                    break;
                }
                if (u == 0x000EU) {
                    if (i + 3U >= units.size()) {
                        break;
                    }
                    const uint16_t group = units[i + 1U];
                    const uint16_t type = units[i + 2U];
                    const uint16_t paramBytes = units[i + 3U];
                    const size_t paramUnits = (static_cast<size_t>(paramBytes) + 1U) / 2U;
                    const size_t dataPos = i + 4U;
                    if (dataPos + paramUnits <= units.size()) {
                        if (group == 2U && type == 2U && paramUnits >= 1U) {
                            const uint16_t idx = units[dataPos];
                            const uint8_t variant =
                                (paramUnits >= 2U) ? static_cast<uint8_t>(units[dataPos + 1U] & 0xFFU) : 0U;
                            const auto& bank = (variant == 0U) ? itemNamesLower : itemNamesTitle;
                            if (idx < bank.size()) {
                                out.append(bank[idx]);
                            }
                        } else if (group == 2U && type == 1U && paramUnits >= 1U) {
                            const uint16_t idx = units[dataPos];
                            const uint8_t variant =
                                (paramUnits >= 2U) ? static_cast<uint8_t>(units[dataPos + 1U] & 0xFFU) : 0U;
                            const auto& bank = (variant == 0U) ? locationNamesLower : locationNamesTitle;
                            if (idx < bank.size()) {
                                out.append(bank[idx]);
                            }
                        } else if (group == 2U && type == 0U && paramUnits >= 1U) {
                            const uint16_t idx = units[dataPos];
                            if (idx < npcNames.size()) {
                                out.append(npcNames[idx]);
                            }
                        } else if (group == 1U && type == 5U) {
                            out.append("{N}");
                        }
                    }
                    i += 3U + paramUnits;
                    continue;
                }
                if (u == 0x000FU) {
                    i += 2U;
                    continue;
                }
                StarboardCtr::AppendNormalizedMsbtUnit(out, u);
            }
            // Trim trailing spaces/newlines cleanly.
            while (!out.empty() && (out.back() == ' ' || out.back() == '\n' || out.back() == '\r')) {
                out.pop_back();
            }
            return out;
        };

        if (haveItems) {
            for (const auto& e : itemsTable.Entries) {
                if (!e.Label.empty()) {
                    Items.emplace(e.Label, resolveEntry(e.Units));
                }
            }
        }
        if (haveGear) {
            for (const auto& e : gearTable.Entries) {
                if (!e.Label.empty()) {
                    Gear.emplace(e.Label, resolveEntry(e.Units));
                }
            }
        }
        if (haveBanner) {
            if (const auto* b0 = bannerTable.Find("TextBox_00"); b0 != nullptr) {
                BannerItems = resolveEntry(b0->Units);
            }
            if (const auto* b1 = bannerTable.Find("TextBox_01"); b1 != nullptr) {
                BannerGear = resolveEntry(b1->Units);
            }
        }
        if (!locationTables.empty()) {
            for (const auto& e : locationTables[titleLocIdx].Entries) {
                if (!e.Label.empty()) {
                    Locations.emplace(e.Label, resolveEntry(e.Units));
                }
            }
        }
        if (haveWarpCaption) {
            if (const auto* cap = warpCaptionTable.Find("T_Caption_00"); cap != nullptr) {
                WarpCaption = resolveEntry(cap->Units);
            }
        }
        if (haveWarpInfo) {
            const auto stripButtonPrefix = [](std::string text) {
                if (text.size() >= 3U && text[0] == '[' && text[2] == ']') {
                    text.erase(0U, 3U);
                }
                while (!text.empty() && text.front() == ' ') {
                    text.erase(text.begin());
                }
                return text;
            };
            if (const auto* info = warpInfoTable.Find("T_Information_00"); info != nullptr) {
                WarpNoVanesInfo = resolveEntry(info->Units);
                for (char& ch : WarpNoVanesInfo) {
                    if (ch == '\n') {
                        ch = ' ';
                    }
                }
            }
            if (const auto* ok = warpInfoTable.Find("L_BtnOK_00_T_Btn_00"); ok != nullptr) {
                WarpOkLabel = stripButtonPrefix(resolveEntry(ok->Units));
            }
            if (const auto* cancel = warpInfoTable.Find("L_BtnCancel_00_T_Btn_00"); cancel != nullptr) {
                WarpCancelLabel = stripButtonPrefix(resolveEntry(cancel->Units));
            }
        }

        Loaded = !Items.empty() || !Gear.empty();
        return Loaded;
    }
};

namespace detail {

inline std::mutex& LocalizedStringsMutex() noexcept {
    static std::mutex m{};
    return m;
}

inline AlbwLocalizedStrings& LocalizedStrings() noexcept {
    static AlbwLocalizedStrings strings{};
    return strings;
}

[[nodiscard]] inline AlbwLocalizedStrings LoadAlbwLocalizedStringsFor(uint8_t regionCode,
                                                                      const std::string& lang) {
    AlbwLocalizedStrings strings{};
    strings.Tried = true;
    strings.LoadedLanguage = lang;

    // Build ordered candidate paths matching the active language and region.
    // Note: the overlay body font covers Basic Latin + Latin-1, so JP copies
    // keep crisp English fallback strings unless Latin text is present.
    std::vector<std::string> candidates;
    const bool preferUs = (regionCode == 2U || regionCode == 5U);
    auto addLang = [&](std::string_view code) {
        if (code == "fr") {
            if (preferUs) {
                candidates.emplace_back("US_French/LanguageBoot.szs");
                candidates.emplace_back("EU_French/LanguageBoot.szs");
            } else {
                candidates.emplace_back("EU_French/LanguageBoot.szs");
                candidates.emplace_back("US_French/LanguageBoot.szs");
            }
        } else if (code == "de") {
            candidates.emplace_back("EU_German/LanguageBoot.szs");
        } else if (code == "it") {
            candidates.emplace_back("EU_Italian/LanguageBoot.szs");
        } else if (code == "es") {
            if (preferUs) {
                candidates.emplace_back("US_Spanish/LanguageBoot.szs");
                candidates.emplace_back("EU_Spanish/LanguageBoot.szs");
            } else {
                candidates.emplace_back("EU_Spanish/LanguageBoot.szs");
                candidates.emplace_back("US_Spanish/LanguageBoot.szs");
            }
        } else if (code == "ja") {
            candidates.emplace_back("JP_Japanese/LanguageBoot.szs");
        } else if (code == "ko") {
            candidates.emplace_back("KR_Korean/LanguageBoot.szs");
        } else if (code == "en") {
            if (preferUs) {
                candidates.emplace_back("US_English/LanguageBoot.szs");
                candidates.emplace_back("EU_English/LanguageBoot.szs");
            } else {
                candidates.emplace_back("EU_English/LanguageBoot.szs");
                candidates.emplace_back("US_English/LanguageBoot.szs");
            }
        }
    };
    if (!lang.empty()) {
        addLang(lang);
    }
    addLang("en");
    if (regionCode == 4U) {
        candidates.emplace_back("KR_Korean/LanguageBoot.szs");
    } else if (regionCode == 3U) {
        candidates.emplace_back("JP_Japanese/LanguageBoot.szs");
    }

    for (const std::string& path : candidates) {
        const auto archive = StarboardCtr::ReadTitleGameArchive(path);
        if (archive.has_value() && strings.LoadFromLanguageBootSarc(*archive)) {
            return strings;
        }
    }
    return strings;
}

inline void AdoptLocalizedStrings(AlbwLocalizedStrings&& loaded) {
    std::lock_guard<std::mutex> lock(LocalizedStringsMutex());
    LocalizedStrings() = std::move(loaded);
}

[[nodiscard]] inline bool HasLocalizedStringsFor(const std::string& lang) noexcept {
    std::lock_guard<std::mutex> lock(LocalizedStringsMutex());
    const AlbwLocalizedStrings& strings = LocalizedStrings();
    return strings.Tried && strings.LoadedLanguage == lang;
}

inline void EnsureLocalizedStrings(uint8_t regionCode = 0U) {
    const std::string lang = StarboardCtr::TitleActiveLanguageCode();
    if (HasLocalizedStringsFor(lang)) {
        return;
    }
    AlbwLocalizedStrings loaded = LoadAlbwLocalizedStringsFor(regionCode, lang);
    AdoptLocalizedStrings(std::move(loaded));
}

} // namespace detail

} // namespace StarboardTitle

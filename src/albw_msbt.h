#pragma once

// Reads authentic item, gear, sage, counter, and banner strings directly from
// the user's installed LanguageBoot.szs archive (hash-only SARC containing
// MsgStdBn MSBT tables). Resolves every MSBT file by anchor label rather than
// hardcoded filename hashes so EUR, USA, and JPN copies all work seamlessly.

#include "starboard_title_overlay.h"

#include <algorithm>
#include <array>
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

struct AlbwMsbtRawEntry {
    std::string Label;
    std::vector<uint16_t> Units;
};

struct AlbwMsbtTable {
    std::vector<AlbwMsbtRawEntry> Entries;
    std::unordered_map<std::string, uint32_t> ByLabel;

    [[nodiscard]] bool HasLabel(std::string_view label) const noexcept {
        return ByLabel.find(std::string(label)) != ByLabel.end();
    }
    [[nodiscard]] const AlbwMsbtRawEntry* Find(std::string_view label) const noexcept {
        const auto it = ByLabel.find(std::string(label));
        if (it == ByLabel.end() || it->second >= Entries.size()) {
            return nullptr;
        }
        return &Entries[it->second];
    }
};

namespace detail {

[[nodiscard]] inline uint16_t ReadLe16(std::span<const uint8_t> data, size_t offset) noexcept {
    return static_cast<uint16_t>(data[offset]) | (static_cast<uint16_t>(data[offset + 1U]) << 8U);
}

[[nodiscard]] inline uint32_t ReadLe32(std::span<const uint8_t> data, size_t offset) noexcept {
    return static_cast<uint32_t>(data[offset]) | (static_cast<uint32_t>(data[offset + 1U]) << 8U) |
           (static_cast<uint32_t>(data[offset + 2U]) << 16U) | (static_cast<uint32_t>(data[offset + 3U]) << 24U);
}

[[nodiscard]] inline uint16_t ReadBe16(std::span<const uint8_t> data, size_t offset) noexcept {
    return (static_cast<uint16_t>(data[offset]) << 8U) | static_cast<uint16_t>(data[offset + 1U]);
}

[[nodiscard]] inline uint32_t ReadBe32(std::span<const uint8_t> data, size_t offset) noexcept {
    return (static_cast<uint32_t>(data[offset]) << 24U) | (static_cast<uint32_t>(data[offset + 1U]) << 16U) |
           (static_cast<uint32_t>(data[offset + 2U]) << 8U) | static_cast<uint32_t>(data[offset + 3U]);
}

inline void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80U) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800U) {
        out.push_back(static_cast<char>(0xC0U | (cp >> 6U)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else if (cp < 0x10000U) {
        out.push_back(static_cast<char>(0xE0U | (cp >> 12U)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else {
        out.push_back(static_cast<char>(0xF0U | (cp >> 18U)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 12U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    }
}

// Normalizes typography that falls outside Latin-1 into crisp glyphs supported
// by the overlay body font, and converts 3DS private-use button icons into
// readable button tags.
inline void AppendNormalizedMsbtUnit(std::string& out, uint16_t unit) {
    switch (unit) {
    case 0x000AU:
        out.push_back('\n');
        return;
    case 0x000DU:
        return;
    case 0x2014U: // em dash
    case 0x2013U: // en dash
        out.append(" - ");
        return;
    case 0x2018U:
    case 0x2019U:
        out.push_back('\'');
        return;
    case 0x201CU:
    case 0x201DU:
        out.push_back('"');
        return;
    case 0x2026U:
        out.append("...");
        return;
    case 0xE000U:
        out.append("[A]");
        return;
    case 0xE001U:
        out.append("[B]");
        return;
    case 0xE002U:
        out.append("[X]");
        return;
    case 0xE003U:
        out.append("[Y]");
        return;
    case 0xE004U:
        out.append("[L]");
        return;
    case 0xE005U:
        out.append("[R]");
        return;
    case 0xE006U:
        out.append("[D-Pad]");
        return;
    case 0xE045U:
        out.append("[ZR]");
        return;
    case 0xE046U:
        out.append("[ZL]");
        return;
    default:
        break;
    }
    if (unit >= 0xE000U && unit <= 0xF8FFU) {
        return;
    }
    if (unit < 0x0020U) {
        return;
    }
    AppendUtf8(out, unit);
}

[[nodiscard]] inline std::string DecodePlainMsbtUnits(std::span<const uint16_t> units) {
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
            const uint16_t paramBytes = units[i + 3U];
            i += 3U + (static_cast<size_t>(paramBytes) + 1U) / 2U;
            continue;
        }
        if (u == 0x000FU) {
            i += 2U;
            continue;
        }
        AppendNormalizedMsbtUnit(out, u);
    }
    return out;
}

} // namespace detail

// Parses a single Nintendo MsgStdBn (MSBT) binary into raw UTF-16 entries
// indexed by both numeric entry ID and label string.
[[nodiscard]] inline bool ParseAlbwMsbt(std::span<const uint8_t> data, AlbwMsbtTable& out) {
    out = {};
    if (data.size() < 0x20U || data[0] != 'M' || data[1] != 's' || data[2] != 'g' || data[3] != 'S' ||
        data[4] != 't' || data[5] != 'd' || data[6] != 'B' || data[7] != 'n') {
        return false;
    }
    const uint16_t bom = detail::ReadLe16(data, 0x08U);
    const bool littleEndian = (bom == 0xFEFFU);
    if (!littleEndian && bom != 0xFFFEU) {
        return false;
    }
    const auto r16 = [&](size_t off) noexcept { return littleEndian ? detail::ReadLe16(data, off) : detail::ReadBe16(data, off); };
    const auto r32 = [&](size_t off) noexcept { return littleEndian ? detail::ReadLe32(data, off) : detail::ReadBe32(data, off); };

    const uint16_t sectionCount = r16(0x0EU);
    std::span<const uint8_t> lbl1{};
    std::span<const uint8_t> txt2{};

    size_t pos = 0x20U;
    for (uint16_t s = 0U; s < sectionCount && pos + 0x10U <= data.size(); ++s) {
        const uint32_t secSize = r32(pos + 4U);
        const size_t bodyStart = pos + 0x10U;
        if (bodyStart + secSize > data.size()) {
            return false;
        }
        const std::span<const uint8_t> body = data.subspan(bodyStart, secSize);
        if (data[pos] == 'L' && data[pos + 1U] == 'B' && data[pos + 2U] == 'L' && data[pos + 3U] == '1') {
            lbl1 = body;
        } else if (data[pos] == 'T' && data[pos + 1U] == 'X' && data[pos + 2U] == 'T' && data[pos + 3U] == '2') {
            txt2 = body;
        }
        const size_t aligned = (static_cast<size_t>(secSize) + 15U) & ~size_t{15U};
        pos = bodyStart + aligned;
    }
    if (txt2.size() < 4U) {
        return false;
    }

    const auto t16 = [&](std::span<const uint8_t> s, size_t off) noexcept {
        return littleEndian ? detail::ReadLe16(s, off) : detail::ReadBe16(s, off);
    };
    const auto t32 = [&](std::span<const uint8_t> s, size_t off) noexcept {
        return littleEndian ? detail::ReadLe32(s, off) : detail::ReadBe32(s, off);
    };

    const uint32_t entryCount = t32(txt2, 0U);
    if (entryCount == 0U || entryCount > 4096U || 4U + static_cast<size_t>(entryCount) * 4U > txt2.size()) {
        return false;
    }
    out.Entries.resize(entryCount);
    for (uint32_t i = 0U; i < entryCount; ++i) {
        const uint32_t start = t32(txt2, 4U + static_cast<size_t>(i) * 4U);
        const uint32_t end = (i + 1U < entryCount) ? t32(txt2, 4U + static_cast<size_t>(i + 1U) * 4U)
                                                   : static_cast<uint32_t>(txt2.size());
        if (start >= txt2.size() || end > txt2.size() || end < start) {
            continue;
        }
        const size_t unitCount = (end - start) / 2U;
        out.Entries[i].Units.resize(unitCount);
        for (size_t u = 0U; u < unitCount; ++u) {
            out.Entries[i].Units[u] = t16(txt2, start + u * 2U);
        }
    }

    if (lbl1.size() >= 4U) {
        const uint32_t bucketCount = t32(lbl1, 0U);
        if (4U + static_cast<size_t>(bucketCount) * 8U <= lbl1.size()) {
            for (uint32_t b = 0U; b < bucketCount; ++b) {
                const uint32_t count = t32(lbl1, 4U + static_cast<size_t>(b) * 8U);
                size_t cursor = t32(lbl1, 4U + static_cast<size_t>(b) * 8U + 4U);
                for (uint32_t k = 0U; k < count && cursor < lbl1.size(); ++k) {
                    const uint8_t nameLen = lbl1[cursor++];
                    if (cursor + nameLen + 4U > lbl1.size()) {
                        break;
                    }
                    std::string label(reinterpret_cast<const char*>(lbl1.data() + cursor), nameLen);
                    cursor += nameLen;
                    const uint32_t idx = t32(lbl1, cursor);
                    cursor += 4U;
                    if (idx < entryCount) {
                        out.Entries[idx].Label = label;
                        out.ByLabel.emplace(std::move(label), idx);
                    }
                }
            }
        }
    }
    return true;
}

// Holds all localized item, gear, sage, counter, and banner strings decoded
// once from the active language's LanguageBoot.szs archive.
struct AlbwLocalizedStrings {
    bool Loaded = false;
    bool Tried = false;
    std::string LoadedLanguage;
    std::unordered_map<std::string, std::string> Items;
    std::unordered_map<std::string, std::string> Gear;
    std::string BannerItems;
    std::string BannerGear;

    [[nodiscard]] std::string_view ItemText(std::string_view label, std::string_view fallback = {}) const noexcept {
        const auto it = Items.find(std::string(label));
        return (it != Items.end() && !it->second.empty()) ? std::string_view(it->second) : fallback;
    }

    [[nodiscard]] std::string_view GearText(std::string_view label, std::string_view fallback = {}) const noexcept {
        const auto it = Gear.find(std::string(label));
        return (it != Gear.end() && !it->second.empty()) ? std::string_view(it->second) : fallback;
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
        BannerItems.clear();
        BannerGear.clear();
        Loaded = false;

        if (sarc.size() < 0x20U || sarc[0] != 'S' || sarc[1] != 'A' || sarc[2] != 'R' || sarc[3] != 'C') {
            return false;
        }
        const uint16_t bom = detail::ReadLe16(sarc, 0x06U);
        const bool le = (bom == 0xFEFFU);
        if (!le && bom != 0xFFFEU) {
            return false;
        }
        const auto r16 = [&](size_t off) noexcept { return le ? detail::ReadLe16(sarc, off) : detail::ReadBe16(sarc, off); };
        const auto r32 = [&](size_t off) noexcept { return le ? detail::ReadLe32(sarc, off) : detail::ReadBe32(sarc, off); };

        const uint16_t headerSize = r16(0x04U);
        const uint32_t dataOffset = r32(0x0CU);
        if (headerSize + 12U > sarc.size() || dataOffset > sarc.size()) {
            return false;
        }
        if (sarc[headerSize] != 'S' || sarc[headerSize + 1U] != 'F' || sarc[headerSize + 2U] != 'A' ||
            sarc[headerSize + 3U] != 'T') {
            return false;
        }
        const uint16_t nodeCount = r16(headerSize + 6U);
        const size_t nodesBase = static_cast<size_t>(headerSize) + 12U;
        if (nodesBase + static_cast<size_t>(nodeCount) * 16U > sarc.size()) {
            return false;
        }

        AlbwMsbtTable itemsTable{};
        AlbwMsbtTable gearTable{};
        AlbwMsbtTable npcTable{};
        std::vector<AlbwMsbtTable> itemNameTables;
        AlbwMsbtTable bannerTable{};
        bool haveItems = false;
        bool haveGear = false;
        bool haveNpc = false;
        bool haveBanner = false;

        for (uint16_t i = 0U; i < nodeCount; ++i) {
            const size_t node = nodesBase + static_cast<size_t>(i) * 16U;
            const uint32_t start = r32(node + 8U);
            const uint32_t end = r32(node + 12U);
            if (end < start || dataOffset + end > sarc.size()) {
                continue;
            }
            const std::span<const uint8_t> entryBytes = sarc.subspan(dataOffset + start, end - start);
            if (entryBytes.size() < 0x20U || entryBytes[0] != 'M' || entryBytes[1] != 's' || entryBytes[2] != 'g') {
                continue;
            }
            AlbwMsbtTable tbl{};
            if (!ParseAlbwMsbt(entryBytes, tbl)) {
                continue;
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
            } else if (!haveBanner && tbl.HasLabel("TextBox_00") && tbl.HasLabel("TextBox_01")) {
                const auto* b0 = tbl.Find("TextBox_00");
                const auto* b1 = tbl.Find("TextBox_01");
                if (b0 != nullptr && b1 != nullptr && !detail::DecodePlainMsbtUnits(b0->Units).empty() &&
                    !detail::DecodePlainMsbtUnits(b1->Units).empty()) {
                    bannerTable = std::move(tbl);
                    haveBanner = true;
                }
            }
        }

        if (!haveItems && !haveGear) {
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
                    const std::string s0 = detail::DecodePlainMsbtUnits(probe0->Units);
                    if (!s0.empty() && std::isupper(static_cast<unsigned char>(s0[0]))) {
                        lowerIdx = 1U;
                        titleIdx = 0U;
                    }
                }
            }
            itemNamesLower.reserve(itemNameTables[lowerIdx].Entries.size());
            for (const auto& e : itemNameTables[lowerIdx].Entries) {
                itemNamesLower.push_back(detail::DecodePlainMsbtUnits(e.Units));
            }
            itemNamesTitle.reserve(itemNameTables[titleIdx].Entries.size());
            for (const auto& e : itemNameTables[titleIdx].Entries) {
                itemNamesTitle.push_back(detail::DecodePlainMsbtUnits(e.Units));
            }
        }
        std::vector<std::string> npcNames;
        if (haveNpc) {
            npcNames.reserve(npcTable.Entries.size());
            for (const auto& e : npcTable.Entries) {
                npcNames.push_back(detail::DecodePlainMsbtUnits(e.Units));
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
                detail::AppendNormalizedMsbtUnit(out, u);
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
    const bool preferUs = (regionCode == 2U);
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
    if (!lang.empty() && lang != "ja") {
        addLang(lang);
    }
    addLang("en");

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

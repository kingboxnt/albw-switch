#include "albw_overworld_lod.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace StarboardTitle {

namespace {

constexpr uint32_t kSarcDefaultHashKey = 0x65U;
constexpr uint32_t kSarcEntryAlign = 128U;
// With 96 MiB CTR Memory Mode 2 + Res:Root expanded to 50.375 MiB (+24 MiB),
// each ping-pong Res:Stage0/1 area heap is ~16.915 MiB.
// For all 68 lowland (non-VR) overworld areas, mount full-detail 1-hop
// (cardinal + diagonal) neighbour BCHs processed in-place by the zero-slice
// Build 8 BCH pruner:
//   - Whole-mesh shadow drop (m_shadow / m_sp_shadow)
//   - O(1) L2-BVH asymmetric whole-L3-chunk AABB pruning (30N / 20S / 34X
//     outside viewer cell), eliminating unreachable chunks while covering the
//     full 0.70x 16:9 frustum (including FL19/22 -> FL20 and FL8 -> FL1)
//   - Dead-mesh BVH collapse (c1/c2 -> 1 degenerate leaf) so H3D skips 64-255
//     dead nodes per dropped mesh during world cull-box allocation & update
//   - 0% triangle or vertex mutation on non-skirt materials (trees, fences,
//     houses, props stay 100% intact)
//   - Two-pass all-3-vertices-outside drop + in-place float32 VBO (x,z) clamp
//     on terrain/wall/water skirt materials only (zero overhangs, zero double-
//     blended water rectangles, zero blue holes)
//   - Clean skirt-only self-BCH clamp on fully covered 1-hop neighbour sides
//     only (West=1, East=2, North=4, South=8), 0% mutation on non-skirt meshes
//   - The 4 northern castle viewers (FieldLight11/12, FieldDark11/12) mount
//     clamped fld_o_1B_low / fld_u_1B_low so castle superstructures never block
//     sightlines while self moat water covers 99.2-99.7% of the south view
//   - Unreachable 2-hop _low.bch injections are dropped on non-VR lowlands.
constexpr uint64_t kMaxExpandedAreaSarcBytes = 10'500'000ULL;
constexpr float kMaxOneHopGapUnits = 2.0F;  // Direct edge/corner (1-hop) neighbours
constexpr float kMaxTwoHopGapUnits = 34.0F; // Extended 2-hop pure _low.bch (VR only)
constexpr float kDonorAntiZFightDy = -0.015F;
constexpr uint32_t kExtraFlagClipDonorFull = 1U;
constexpr size_t kSzsHeaderProbeBytes = 8192U;
constexpr size_t kSzsHeaderDecompProbeBytes = 4096U;
constexpr std::array<uint8_t, 8U> kLodCacheMagic{'A', 'L', 'B', 'W', 'L', 'D', '0', '6'};
constexpr uint32_t kLodCacheVersion = 6U;
constexpr uint32_t kLodCacheFlagYaz0 = 1U;
constexpr size_t kLodCacheHeaderSize = 32U;
constexpr size_t kLodCacheMaxFileBytes = 16U << 20U;

[[nodiscard]] inline uint32_t AlignUp32(uint32_t v, uint32_t align) noexcept {
    return (v + (align - 1U)) & ~(align - 1U);
}

[[nodiscard]] inline uint16_t ReadLe16(std::span<const uint8_t> b, size_t off) noexcept {
    return static_cast<uint16_t>(b[off]) | (static_cast<uint16_t>(b[off + 1U]) << 8U);
}

[[nodiscard]] inline uint16_t ReadBe16(std::span<const uint8_t> b, size_t off) noexcept {
    return (static_cast<uint16_t>(b[off]) << 8U) | static_cast<uint16_t>(b[off + 1U]);
}

[[nodiscard]] inline uint32_t ReadLe24(std::span<const uint8_t> b, size_t off) noexcept {
    return static_cast<uint32_t>(b[off]) | (static_cast<uint32_t>(b[off + 1U]) << 8U) |
           (static_cast<uint32_t>(b[off + 2U]) << 16U);
}

[[nodiscard]] inline uint32_t ReadLe32(std::span<const uint8_t> b, size_t off) noexcept {
    return static_cast<uint32_t>(b[off]) | (static_cast<uint32_t>(b[off + 1U]) << 8U) |
           (static_cast<uint32_t>(b[off + 2U]) << 16U) | (static_cast<uint32_t>(b[off + 3U]) << 24U);
}

[[nodiscard]] inline uint32_t ReadBe32(std::span<const uint8_t> b, size_t off) noexcept {
    return (static_cast<uint32_t>(b[off]) << 24U) | (static_cast<uint32_t>(b[off + 1U]) << 16U) |
           (static_cast<uint32_t>(b[off + 2U]) << 8U) | static_cast<uint32_t>(b[off + 3U]);
}

inline void PushLe16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFU));
    out.push_back(static_cast<uint8_t>((v >> 8U) & 0xFFU));
}

inline void PushLe24(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFU));
    out.push_back(static_cast<uint8_t>((v >> 8U) & 0xFFU));
    out.push_back(static_cast<uint8_t>((v >> 16U) & 0xFFU));
}

inline void PushLe32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFU));
    out.push_back(static_cast<uint8_t>((v >> 8U) & 0xFFU));
    out.push_back(static_cast<uint8_t>((v >> 16U) & 0xFFU));
    out.push_back(static_cast<uint8_t>((v >> 24U) & 0xFFU));
}

[[nodiscard]] inline float ReadLeFloat(std::span<const uint8_t> b, size_t off) noexcept {
    return std::bit_cast<float>(ReadLe32(b, off));
}

inline void WriteLe16At(std::span<uint8_t> out, size_t off, uint16_t v) noexcept {
    out[off] = static_cast<uint8_t>(v & 0xFFU);
    out[off + 1U] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
}

inline void WriteLe32SpanAt(std::span<uint8_t> out, size_t off, uint32_t v) noexcept {
    out[off] = static_cast<uint8_t>(v & 0xFFU);
    out[off + 1U] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
    out[off + 2U] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
    out[off + 3U] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
}

inline void WriteLeFloatSpanAt(std::span<uint8_t> out, size_t off, float v) noexcept {
    WriteLe32SpanAt(out, off, std::bit_cast<uint32_t>(v));
}

inline void WriteLe32At(std::vector<uint8_t>& out, size_t off, uint32_t v) noexcept {
    out[off] = static_cast<uint8_t>(v & 0xFFU);
    out[off + 1U] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
    out[off + 2U] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
    out[off + 3U] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
}

inline void PadTo4(std::vector<uint8_t>& out) {
    while ((out.size() & 3U) != 0U) {
        out.push_back(0U);
    }
}

// ---------------------------------------------------------------------------
// Minimal BYAML v1 (little-endian "YB") DOM + serializer
// ---------------------------------------------------------------------------

enum class ByamlType : uint8_t {
    String = 0xA0U,
    Array = 0xC0U,
    Dict = 0xC1U,
    StringTable = 0xC2U,
    Bool = 0xD0U,
    Int = 0xD1U,
    Float = 0xD2U,
    UInt = 0xD3U,
    Null = 0xFFU,
};

struct ByamlNode {
    ByamlType Type = ByamlType::Null;
    uint32_t ScalarBits = 0U;
    std::string StrValue;
    std::vector<ByamlNode> ArrayItems;
    std::map<std::string, ByamlNode> DictItems;

    static ByamlNode MakeInt(int32_t v) {
        ByamlNode n;
        n.Type = ByamlType::Int;
        n.ScalarBits = static_cast<uint32_t>(v);
        return n;
    }
    static ByamlNode MakeFloat(float v) {
        ByamlNode n;
        n.Type = ByamlType::Float;
        n.ScalarBits = std::bit_cast<uint32_t>(v);
        return n;
    }
    static ByamlNode MakeString(std::string s) {
        ByamlNode n;
        n.Type = ByamlType::String;
        n.StrValue = std::move(s);
        return n;
    }
    static ByamlNode MakeArray() {
        ByamlNode n;
        n.Type = ByamlType::Array;
        return n;
    }
    static ByamlNode MakeDict() {
        ByamlNode n;
        n.Type = ByamlType::Dict;
        return n;
    }

    [[nodiscard]] int32_t AsInt(int32_t fallback = 0) const noexcept {
        return Type == ByamlType::Int ? static_cast<int32_t>(ScalarBits) : fallback;
    }
    [[nodiscard]] float AsFloat(float fallback = 0.0F) const noexcept {
        return Type == ByamlType::Float ? std::bit_cast<float>(ScalarBits) : fallback;
    }
    [[nodiscard]] const ByamlNode* Find(const std::string& key) const noexcept {
        if (Type != ByamlType::Dict) return nullptr;
        const auto it = DictItems.find(key);
        return it == DictItems.end() ? nullptr : &it->second;
    }
    [[nodiscard]] ByamlNode* FindMut(const std::string& key) noexcept {
        if (Type != ByamlType::Dict) return nullptr;
        const auto it = DictItems.find(key);
        return it == DictItems.end() ? nullptr : &it->second;
    }
};

bool ParseByamlStringTable(std::span<const uint8_t> b, uint32_t tableOff,
                           std::vector<std::string>& outStrings) {
    outStrings.clear();
    if (tableOff == 0U) {
        return true;
    }
    if (static_cast<size_t>(tableOff) + 4U > b.size() || b[tableOff] != 0xC2U) {
        return false;
    }
    const uint32_t count = ReadLe24(b, tableOff + 1U);
    if (static_cast<size_t>(tableOff) + 4U + (static_cast<size_t>(count) + 1U) * 4U > b.size()) {
        return false;
    }
    outStrings.reserve(count);
    for (uint32_t i = 0U; i < count; ++i) {
        const uint32_t startRel = ReadLe32(b, tableOff + 4U + i * 4U);
        const uint32_t endRel = ReadLe32(b, tableOff + 4U + (i + 1U) * 4U);
        const size_t absStart = static_cast<size_t>(tableOff) + startRel;
        const size_t absEnd = static_cast<size_t>(tableOff) + endRel;
        if (absStart > absEnd || absEnd > b.size()) {
            return false;
        }
        size_t len = absEnd - absStart;
        while (len > 0U && b[absStart + len - 1U] == 0U) {
            --len;
        }
        outStrings.emplace_back(reinterpret_cast<const char*>(b.data() + absStart), len);
    }
    return true;
}

bool ParseByamlNode(std::span<const uint8_t> b, const std::vector<std::string>& keys,
                    const std::vector<std::string>& strs, uint8_t typeByte, uint32_t valOrOff,
                    ByamlNode& outNode, int depth) {
    if (depth > 32) {
        return false;
    }
    switch (typeByte) {
    case 0xA0U:
        if (valOrOff >= strs.size()) return false;
        outNode.Type = ByamlType::String;
        outNode.StrValue = strs[valOrOff];
        return true;
    case 0xD0U:
        outNode.Type = ByamlType::Bool;
        outNode.ScalarBits = valOrOff;
        return true;
    case 0xD1U:
        outNode.Type = ByamlType::Int;
        outNode.ScalarBits = valOrOff;
        return true;
    case 0xD2U:
        outNode.Type = ByamlType::Float;
        outNode.ScalarBits = valOrOff;
        return true;
    case 0xD3U:
        outNode.Type = ByamlType::UInt;
        outNode.ScalarBits = valOrOff;
        return true;
    case 0xFFU:
        outNode.Type = ByamlType::Null;
        outNode.ScalarBits = 0U;
        return true;
    case 0xC0U: {
        if (static_cast<size_t>(valOrOff) + 4U > b.size() || b[valOrOff] != 0xC0U) {
            return false;
        }
        const uint32_t count = ReadLe24(b, valOrOff + 1U);
        const size_t typesOff = static_cast<size_t>(valOrOff) + 4U;
        const size_t valsOff = (typesOff + count + 3U) & ~static_cast<size_t>(3U);
        if (valsOff + static_cast<size_t>(count) * 4U > b.size()) {
            return false;
        }
        outNode.Type = ByamlType::Array;
        outNode.ArrayItems.resize(count);
        for (uint32_t i = 0U; i < count; ++i) {
            const uint8_t childType = b[typesOff + i];
            const uint32_t childVal = ReadLe32(b, valsOff + i * 4U);
            if (!ParseByamlNode(b, keys, strs, childType, childVal, outNode.ArrayItems[i], depth + 1)) {
                return false;
            }
        }
        return true;
    }
    case 0xC1U: {
        if (static_cast<size_t>(valOrOff) + 4U > b.size() || b[valOrOff] != 0xC1U) {
            return false;
        }
        const uint32_t count = ReadLe24(b, valOrOff + 1U);
        const size_t entriesOff = static_cast<size_t>(valOrOff) + 4U;
        if (entriesOff + static_cast<size_t>(count) * 8U > b.size()) {
            return false;
        }
        outNode.Type = ByamlType::Dict;
        for (uint32_t i = 0U; i < count; ++i) {
            const size_t eOff = entriesOff + i * 8U;
            const uint32_t keyIdx = ReadLe24(b, eOff);
            const uint8_t childType = b[eOff + 3U];
            const uint32_t childVal = ReadLe32(b, eOff + 4U);
            if (keyIdx >= keys.size()) {
                return false;
            }
            ByamlNode child;
            if (!ParseByamlNode(b, keys, strs, childType, childVal, child, depth + 1)) {
                return false;
            }
            outNode.DictItems.emplace(keys[keyIdx], std::move(child));
        }
        return true;
    }
    default:
        return false;
    }
}

bool ParseByaml(std::span<const uint8_t> b, ByamlNode& outRoot) {
    if (b.size() < 16U || b[0] != 'Y' || b[1] != 'B') {
        return false;
    }
    const uint16_t version = ReadLe16(b, 2U);
    if (version != 1U) {
        return false;
    }
    const uint32_t keyTableOff = ReadLe32(b, 4U);
    const uint32_t strTableOff = ReadLe32(b, 8U);
    const uint32_t rootOff = ReadLe32(b, 12U);
    if (rootOff >= b.size()) {
        return false;
    }
    std::vector<std::string> keys;
    std::vector<std::string> strs;
    if (!ParseByamlStringTable(b, keyTableOff, keys) ||
        !ParseByamlStringTable(b, strTableOff, strs)) {
        return false;
    }
    return ParseByamlNode(b, keys, strs, b[rootOff], rootOff, outRoot, 0);
}

void CollectByamlStrings(const ByamlNode& node, std::set<std::string>& keys,
                         std::set<std::string>& strs) {
    switch (node.Type) {
    case ByamlType::String:
        strs.insert(node.StrValue);
        break;
    case ByamlType::Array:
        for (const auto& item : node.ArrayItems) {
            CollectByamlStrings(item, keys, strs);
        }
        break;
    case ByamlType::Dict:
        for (const auto& [k, v] : node.DictItems) {
            keys.insert(k);
            CollectByamlStrings(v, keys, strs);
        }
        break;
    default:
        break;
    }
}

uint32_t EmitByamlStringTable(std::vector<uint8_t>& out, const std::vector<std::string>& table) {
    if (table.empty()) {
        return 0U;
    }
    PadTo4(out);
    const uint32_t baseOff = static_cast<uint32_t>(out.size());
    out.push_back(0xC2U);
    PushLe24(out, static_cast<uint32_t>(table.size()));
    const size_t offsetsPos = out.size();
    out.resize(offsetsPos + (table.size() + 1U) * 4U, 0U);
    for (size_t i = 0U; i < table.size(); ++i) {
        const uint32_t rel = static_cast<uint32_t>(out.size() - baseOff);
        WriteLe32At(out, offsetsPos + i * 4U, rel);
        out.insert(out.end(), table[i].begin(), table[i].end());
        out.push_back(0U);
    }
    WriteLe32At(out, offsetsPos + table.size() * 4U, static_cast<uint32_t>(out.size() - baseOff));
    PadTo4(out);
    return baseOff;
}

uint32_t EmitByamlContainer(std::vector<uint8_t>& out, const ByamlNode& node,
                            const std::unordered_map<std::string, uint32_t>& keyIdxMap,
                            const std::unordered_map<std::string, uint32_t>& strIdxMap,
                            uint32_t& emptyArrayOff) {
    if (node.Type == ByamlType::Array) {
        if (node.ArrayItems.empty() && emptyArrayOff != 0U) {
            return emptyArrayOff;
        }
        std::vector<uint32_t> values(node.ArrayItems.size(), 0U);
        for (size_t i = 0U; i < node.ArrayItems.size(); ++i) {
            const auto& child = node.ArrayItems[i];
            if (child.Type == ByamlType::Array || child.Type == ByamlType::Dict) {
                values[i] = EmitByamlContainer(out, child, keyIdxMap, strIdxMap, emptyArrayOff);
            } else if (child.Type == ByamlType::String) {
                values[i] = strIdxMap.at(child.StrValue);
            } else {
                values[i] = child.ScalarBits;
            }
        }
        PadTo4(out);
        const uint32_t off = static_cast<uint32_t>(out.size());
        out.push_back(0xC0U);
        PushLe24(out, static_cast<uint32_t>(node.ArrayItems.size()));
        for (const auto& child : node.ArrayItems) {
            out.push_back(static_cast<uint8_t>(child.Type));
        }
        PadTo4(out);
        for (const uint32_t v : values) {
            PushLe32(out, v);
        }
        if (node.ArrayItems.empty()) {
            emptyArrayOff = off;
        }
        return off;
    }

    // Dict (std::map iterates in strictly ascending lexicographical key order).
    std::vector<uint32_t> values;
    values.reserve(node.DictItems.size());
    for (const auto& [k, child] : node.DictItems) {
        (void)k;
        if (child.Type == ByamlType::Array || child.Type == ByamlType::Dict) {
            values.push_back(EmitByamlContainer(out, child, keyIdxMap, strIdxMap, emptyArrayOff));
        } else if (child.Type == ByamlType::String) {
            values.push_back(strIdxMap.at(child.StrValue));
        } else {
            values.push_back(child.ScalarBits);
        }
    }
    PadTo4(out);
    const uint32_t off = static_cast<uint32_t>(out.size());
    out.push_back(0xC1U);
    PushLe24(out, static_cast<uint32_t>(node.DictItems.size()));
    size_t idx = 0U;
    for (const auto& [k, child] : node.DictItems) {
        PushLe24(out, keyIdxMap.at(k));
        out.push_back(static_cast<uint8_t>(child.Type));
        PushLe32(out, values[idx++]);
    }
    return off;
}

bool SerializeByaml(const ByamlNode& root, std::vector<uint8_t>& outBytes) {
    if (root.Type != ByamlType::Dict && root.Type != ByamlType::Array) {
        return false;
    }
    std::set<std::string> keySet;
    std::set<std::string> strSet;
    CollectByamlStrings(root, keySet, strSet);

    std::vector<std::string> keys(keySet.begin(), keySet.end());
    std::vector<std::string> strs(strSet.begin(), strSet.end());
    std::unordered_map<std::string, uint32_t> keyIdxMap;
    keyIdxMap.reserve(keys.size());
    for (uint32_t i = 0U; i < keys.size(); ++i) {
        keyIdxMap.emplace(keys[i], i);
    }
    std::unordered_map<std::string, uint32_t> strIdxMap;
    strIdxMap.reserve(strs.size());
    for (uint32_t i = 0U; i < strs.size(); ++i) {
        strIdxMap.emplace(strs[i], i);
    }

    outBytes.clear();
    outBytes.reserve(32768U);
    outBytes.push_back('Y');
    outBytes.push_back('B');
    PushLe16(outBytes, 1U);
    PushLe32(outBytes, 0U);
    PushLe32(outBytes, 0U);
    PushLe32(outBytes, 0U);

    const uint32_t keyTableOff = EmitByamlStringTable(outBytes, keys);
    const uint32_t strTableOff = EmitByamlStringTable(outBytes, strs);
    uint32_t emptyArrayOff = 0U;
    const uint32_t rootOff = EmitByamlContainer(outBytes, root, keyIdxMap, strIdxMap, emptyArrayOff);
    PadTo4(outBytes);

    WriteLe32At(outBytes, 4U, keyTableOff);
    WriteLe32At(outBytes, 8U, strTableOff);
    WriteLe32At(outBytes, 12U, rootOff);
    return true;
}

// ---------------------------------------------------------------------------
// In-place H3D BCH parser & triangle clipper (zero layout/reloc mutation)
// ---------------------------------------------------------------------------

struct BchView {
    std::span<const uint8_t> Data;
    uint8_t BackwardCompat = 0U;
    uint8_t ForwardCompat = 0U;
    uint16_t Version = 0U;
    uint32_t ContentsOff = 0U;
    uint32_t StringsOff = 0U;
    uint32_t CommandsOff = 0U;
    uint32_t RawOff = 0U;
    uint32_t RawExtOff = 0U;
    uint32_t RelocOff = 0U;
    uint32_t RelocLen = 0U;
    // Sorted (fieldOffset << 8) | targetSection entries from the relocation table.
    std::vector<uint64_t> Relocs;

    [[nodiscard]] uint32_t SectOff(uint8_t s) const noexcept {
        if (s == 0U) return ContentsOff;
        if (s == 1U) return StringsOff;
        if (s == 2U || s == 3U) return CommandsOff;
        if (s >= 4U && s <= 8U) return RawOff;
        if (s >= 9U && s <= 13U) return RawExtOff;
        return 0U;
    }

    [[nodiscard]] bool Parse(std::span<const uint8_t> bytes) {
        Data = bytes;
        Relocs.clear();
        if (bytes.size() < 0x40U || std::memcmp(bytes.data(), "BCH\0", 4U) != 0) {
            return false;
        }
        BackwardCompat = bytes[4];
        ForwardCompat = bytes[5];
        Version = ReadLe16(bytes, 6U);
        size_t o = 8U;
        ContentsOff = ReadLe32(bytes, o);
        StringsOff = ReadLe32(bytes, o + 4U);
        CommandsOff = ReadLe32(bytes, o + 8U);
        RawOff = ReadLe32(bytes, o + 12U);
        o += 16U;
        RawExtOff = 0U;
        if (BackwardCompat > 0x20U) {
            if (o + 4U > bytes.size()) return false;
            RawExtOff = ReadLe32(bytes, o);
            o += 4U;
        }
        if (o + 24U > bytes.size()) {
            return false;
        }
        RelocOff = ReadLe32(bytes, o);
        o += 4U;
        // Skip contents_len, strings_len, commands_len, raw_len
        o += 16U;
        if (BackwardCompat > 0x20U) {
            if (o + 4U > bytes.size()) return false;
            o += 4U;
        }
        if (o + 4U > bytes.size()) {
            return false;
        }
        RelocLen = ReadLe32(bytes, o);
        if (ContentsOff >= bytes.size() ||
            static_cast<uint64_t>(RelocOff) + RelocLen > bytes.size()) {
            return false;
        }

        const uint32_t relocCount = RelocLen / 4U;
        Relocs.reserve(relocCount);
        for (uint32_t i = 0U; i < relocCount; ++i) {
            const uint32_t v = ReadLe32(bytes, RelocOff + i * 4U);
            uint32_t ptr = v & 0x1FFFFFFU;
            const uint8_t tgt = static_cast<uint8_t>((v >> 25U) & 0xFU);
            const uint8_t src = static_cast<uint8_t>(v >> 29U);
            if (tgt != 1U) {
                ptr <<= 2U;
            }
            const uint64_t pos = static_cast<uint64_t>(ptr) + SectOff(src);
            if (pos + 4ULL <= bytes.size()) {
                Relocs.push_back((pos << 8U) | static_cast<uint64_t>(tgt));
            }
        }
        std::sort(Relocs.begin(), Relocs.end());
        return true;
    }

    [[nodiscard]] bool ResolvePtr(uint32_t fieldOff, uint32_t& outOff,
                                  bool* outIsU16 = nullptr) const noexcept {
        if (outIsU16 != nullptr) {
            *outIsU16 = false;
        }
        if (static_cast<uint64_t>(fieldOff) + 4ULL > Data.size()) {
            outOff = 0U;
            return false;
        }
        const uint32_t rawVal = ReadLe32(Data, fieldOff);
        const uint64_t key = static_cast<uint64_t>(fieldOff) << 8U;
        const auto it = std::lower_bound(Relocs.begin(), Relocs.end(), key);
        if (it != Relocs.end() && (*it >> 8U) == fieldOff) {
            const uint8_t tgt = static_cast<uint8_t>(*it & 0xFFU);
            outOff = rawVal + SectOff(tgt);
            if (outIsU16 != nullptr) {
                *outIsU16 = (tgt == 7U || tgt == 12U);
            }
            return true;
        }
        outOff = rawVal;
        return false;
    }

    [[nodiscard]] std::string_view ReadCString(uint32_t off) const noexcept {
        if (off == 0U || off >= Data.size()) {
            return {};
        }
        size_t end = off;
        while (end < Data.size() && Data[end] != 0U) {
            ++end;
        }
        return std::string_view(reinterpret_cast<const char*>(Data.data() + off), end - off);
    }

    void ReadPatriciaNames(uint32_t treeOff, uint32_t count,
                           std::vector<std::string_view>& outNames) const {
        outNames.clear();
        if (treeOff == 0U || count == 0U) {
            return;
        }
        outNames.reserve(count);
        for (uint32_t i = 0U; i < count; ++i) {
            const uint32_t nodeOff = treeOff + 12U * (i + 1U);
            uint32_t strOff = 0U;
            if (static_cast<uint64_t>(nodeOff) + 12ULL <= Data.size() &&
                ResolvePtr(nodeOff + 8U, strOff)) {
                outNames.push_back(ReadCString(strOff));
            } else {
                outNames.push_back({});
            }
        }
    }
};

struct BchMeshVertexLayout {
    bool Valid = false;
    uint32_t VboOff = 0U;
    uint32_t Stride = 0U;
    uint32_t PosAttrOff = 0U;
    uint8_t PosType = 3U;  // 0=i8, 1=u8, 2=i16, 3=f32
    uint8_t PosCount = 3U; // 1..4 components
    float PosScale = 1.0F;
    float PosOffX = 0.0F;
    float PosOffY = 0.0F;
    float PosOffZ = 0.0F;
};

bool DecodeBchMeshEnc(const BchView& view, uint32_t encOff, uint32_t encWords,
                      BchMeshVertexLayout& outLayout) noexcept {
    outLayout = {};
    if (encOff == 0U || encWords < 2U ||
        static_cast<uint64_t>(encOff) + static_cast<uint64_t>(encWords) * 4ULL > view.Data.size()) {
        return false;
    }

    uint32_t reg201 = 0U;
    uint32_t reg202 = 0U;
    uint32_t reg204 = 0U;
    uint32_t reg205 = 0U;
    uint32_t reg2bb = 0U;
    uint32_t reg2bc = 0U;
    uint32_t vboOff = 0U;
    bool hasVbo = false;

    int curUni = -1;
    uint32_t uniAcc[4]{};
    int uniAccCount = 0;
    float posOff[3]{0.0F, 0.0F, 0.0F};
    float posScale = 1.0F;

    auto handleReg = [&](uint32_t regId, uint32_t paramOff, uint32_t paramVal) noexcept {
        if (regId == 0x2C0U) {
            curUni = static_cast<int>(paramVal & 0xFFU);
            uniAccCount = 0;
            return;
        }
        if (regId >= 0x2C1U && regId <= 0x2C8U) {
            if (curUni >= 0) {
                uniAcc[uniAccCount++] = paramVal;
                if (uniAccCount == 4) {
                    // PICA float32 uniforms arrive in [w, z, y, x] word order.
                    const float x = std::bit_cast<float>(uniAcc[3]);
                    const float y = std::bit_cast<float>(uniAcc[2]);
                    const float z = std::bit_cast<float>(uniAcc[1]);
                    if (curUni == 6) {
                        posOff[0] = x;
                        posOff[1] = y;
                        posOff[2] = z;
                    } else if (curUni == 7) {
                        posScale = x;
                    }
                    ++curUni;
                    uniAccCount = 0;
                }
            }
            return;
        }
        switch (regId) {
        case 0x201U: reg201 = paramVal; break;
        case 0x202U: reg202 = paramVal; break;
        case 0x203U:
            hasVbo = view.ResolvePtr(paramOff, vboOff);
            if (!hasVbo && paramVal != 0U) {
                vboOff = paramVal;
                hasVbo = true;
            }
            break;
        case 0x204U: reg204 = paramVal; break;
        case 0x205U: reg205 = paramVal; break;
        case 0x2BBU: reg2bb = paramVal; break;
        case 0x2BCU: reg2bc = paramVal; break;
        default: break;
        }
    };

    uint32_t i = 0U;
    while (i + 1U < encWords) {
        const uint32_t p0Off = encOff + i * 4U;
        const uint32_t p0Val = ReadLe32(view.Data, p0Off);
        const uint32_t hdr = ReadLe32(view.Data, p0Off + 4U);
        i += 2U;
        const uint32_t rid = hdr & 0xFFFFU;
        const uint32_t extra = (hdr >> 20U) & 0x7FFU;
        const bool consec = (hdr >> 31U) != 0U;
        handleReg(rid, p0Off, p0Val);
        for (uint32_t k = 0U; k < extra && i < encWords; ++k, ++i) {
            const uint32_t pkOff = encOff + i * 4U;
            handleReg(consec ? (rid + 1U + k) : rid, pkOff, ReadLe32(view.Data, pkOff));
        }
        if ((i & 1U) != 0U) {
            ++i;
        }
    }

    const uint64_t fmt = static_cast<uint64_t>(reg201) | (static_cast<uint64_t>(reg202) << 32U);
    const uint64_t perm =
        static_cast<uint64_t>(reg204) | (static_cast<uint64_t>(reg205 & 0xFFFFU) << 32U);
    const uint32_t stride = (reg205 >> 16U) & 0xFFU;
    const uint32_t ncomp = (reg205 >> 28U) & 0xFU;
    const uint64_t inmap = static_cast<uint64_t>(reg2bb) | (static_cast<uint64_t>(reg2bc) << 32U);

    if (!hasVbo || stride == 0U || ncomp == 0U || vboOff >= view.Data.size()) {
        return false;
    }

    static constexpr uint32_t kTypeSizes[4] = {1U, 1U, 2U, 4U};
    uint32_t off = 0U;
    bool foundPos = false;
    uint32_t posAttrOff = 0U;
    uint8_t posType = 3U;
    uint8_t posCount = 3U;
    for (uint32_t c = 0U; c < ncomp; ++c) {
        const uint32_t ai = static_cast<uint32_t>((perm >> (4U * c)) & 0xFU);
        if (ai >= 12U) {
            off += 4U * (ai - 11U);
            continue;
        }
        const uint32_t f = static_cast<uint32_t>((fmt >> (4U * ai)) & 0xFU);
        const uint8_t t = static_cast<uint8_t>(f & 3U);
        const uint8_t n = static_cast<uint8_t>((f >> 2U) + 1U);
        const uint32_t sz = kTypeSizes[t];
        if ((off % sz) != 0U) {
            off += sz - (off % sz);
        }
        const uint32_t attrName = static_cast<uint32_t>((inmap >> (4U * ai)) & 0xFU);
        if (attrName == 0U) {
            posAttrOff = off;
            posType = t;
            posCount = n;
            foundPos = true;
        }
        off += sz * n;
    }
    if (!foundPos || posCount < 3U) {
        return false;
    }

    outLayout.Valid = true;
    outLayout.VboOff = vboOff;
    outLayout.Stride = stride;
    outLayout.PosAttrOff = posAttrOff;
    outLayout.PosType = posType;
    outLayout.PosCount = posCount;
    outLayout.PosScale = posScale;
    outLayout.PosOffX = posOff[0];
    outLayout.PosOffY = posOff[1];
    outLayout.PosOffZ = posOff[2];
    return true;
}

[[nodiscard]] inline bool ReadBchVertexPos(std::span<const uint8_t> data,
                                           const BchMeshVertexLayout& vl,
                                           uint32_t vi,
                                           float& ox, float& oy, float& oz) noexcept {
    static constexpr uint32_t kTypeSizes[4] = {1U, 1U, 2U, 4U};
    const uint32_t sz = kTypeSizes[vl.PosType & 3U];
    const uint64_t base =
        static_cast<uint64_t>(vl.VboOff) + static_cast<uint64_t>(vi) * vl.Stride + vl.PosAttrOff;
    if (base + static_cast<uint64_t>(sz) * 3ULL > data.size()) {
        return false;
    }
    float rx = 0.0F;
    float ry = 0.0F;
    float rz = 0.0F;
    const size_t p = static_cast<size_t>(base);
    if (vl.PosType == 3U) {
        rx = ReadLeFloat(data, p);
        ry = ReadLeFloat(data, p + 4U);
        rz = ReadLeFloat(data, p + 8U);
    } else if (vl.PosType == 2U) {
        rx = static_cast<float>(static_cast<int16_t>(ReadLe16(data, p)));
        ry = static_cast<float>(static_cast<int16_t>(ReadLe16(data, p + 2U)));
        rz = static_cast<float>(static_cast<int16_t>(ReadLe16(data, p + 4U)));
    } else if (vl.PosType == 1U) {
        rx = static_cast<float>(data[p]);
        ry = static_cast<float>(data[p + 1U]);
        rz = static_cast<float>(data[p + 2U]);
    } else {
        rx = static_cast<float>(static_cast<int8_t>(data[p]));
        ry = static_cast<float>(static_cast<int8_t>(data[p + 1U]));
        rz = static_cast<float>(static_cast<int8_t>(data[p + 2U]));
    }
    ox = rx * vl.PosScale + vl.PosOffX;
    oy = ry * vl.PosScale + vl.PosOffY;
    oz = rz * vl.PosScale + vl.PosOffZ;
    return true;
}

uint32_t PatchBchSubMeshDrawCount(const BchView& view, std::span<uint8_t> bch,
                                  uint32_t smp, uint32_t smc, uint32_t newCount) noexcept {
    uint32_t updated = 0U;
    if (smp == 0U || smc == 0U) {
        return 0U;
    }
    for (uint32_t si = 0U; si < smc; ++si) {
        const uint32_t so = smp + si * 0x34U;
        if (static_cast<uint64_t>(so) + 0x34ULL > bch.size()) {
            break;
        }
        uint32_t cp = 0U;
        if (!view.ResolvePtr(so + 0x2CU, cp)) {
            continue;
        }
        const uint32_t cw = ReadLe32(bch, so + 0x30U);
        if (cw < 2U || static_cast<uint64_t>(cp) + static_cast<uint64_t>(cw) * 4ULL > bch.size()) {
            continue;
        }
        uint32_t i = 0U;
        bool patchedThis = false;
        while (i + 1U < cw) {
            const uint32_t p0Off = cp + i * 4U;
            const uint32_t hdr = ReadLe32(bch, p0Off + 4U);
            i += 2U;
            const uint32_t rid = hdr & 0xFFFFU;
            const uint32_t extra = (hdr >> 20U) & 0x7FFU;
            const bool consec = (hdr >> 31U) != 0U;
            if (rid == 0x228U) {
                WriteLe32SpanAt(bch, p0Off, newCount);
                patchedThis = true;
            }
            for (uint32_t k = 0U; k < extra && i < cw; ++k, ++i) {
                const uint32_t regId = consec ? (rid + 1U + k) : rid;
                if (regId == 0x228U) {
                    WriteLe32SpanAt(bch, cp + i * 4U, newCount);
                    patchedThis = true;
                }
            }
            if ((i & 1U) != 0U) {
                ++i;
            }
        }
        if (patchedThis) {
            ++updated;
        }
    }
    return updated;
}

[[nodiscard]] bool IsSoftGroundMaterial(std::string_view mat) noexcept {
    return mat.find("Tree") != std::string_view::npos ||
           mat.find("flower") != std::string_view::npos ||
           mat.find("stone") != std::string_view::npos ||
           mat.find("shadow") != std::string_view::npos ||
           mat.find("weed") != std::string_view::npos ||
           mat.find("fence") != std::string_view::npos ||
           mat.find("vr") != std::string_view::npos;
}

[[nodiscard]] bool IsDonorShadowMaterial(std::string_view mat) noexcept {
    return mat == "m_shadow" || mat == "m_sp_shadow";
}

[[nodiscard]] bool IsDonorTerrainSkirtMaterial(std::string_view mat) noexcept {
    static constexpr std::string_view kSkirtSubstrs[] = {
        "ground", "grass", "cliff", "slice",
        "water", "shallow",
        "caswall", "casedge", "casroof", "castlehyrule", "casfioor",
        "east_tile", "dark_wall", "dark_tile", "dark_vine",
        "sand_pillar", "east_edge", "WallBreakDarkGate",
    };
    for (const auto s : kSkirtSubstrs) {
        if (mat.find(s) != std::string_view::npos) {
            return true;
        }
    }
    return false;
}

inline void WriteBchVertexPosXZFloat32(std::span<uint8_t> data,
                                       const BchMeshVertexLayout& vl,
                                       uint32_t vi, float x, float z) noexcept {
    const uint64_t base =
        static_cast<uint64_t>(vl.VboOff) + static_cast<uint64_t>(vi) * vl.Stride + vl.PosAttrOff;
    if (base + 12ULL > data.size()) {
        return;
    }
    const size_t p = static_cast<size_t>(base);
    WriteLeFloatSpanAt(data, p, x);
    WriteLeFloatSpanAt(data, p + 8U, z);
}

[[nodiscard]] float SurfaceMedianHeight(std::vector<float>& vals) noexcept {
    if (vals.empty()) {
        return 0.0F;
    }
    // Filter deep Lorule chasm floors (< -6.0) whenever walkable ground exists.
    std::vector<float> nonChasm;
    nonChasm.reserve(vals.size());
    for (const float v : vals) {
        if (v >= -6.0F) {
            nonChasm.push_back(v);
        }
    }
    std::vector<float>& target = nonChasm.empty() ? vals : nonChasm;
    const size_t mid = target.size() / 2U;
    std::nth_element(target.begin(), target.begin() + static_cast<ptrdiff_t>(mid), target.end());
    return target[mid];
}

template <typename MeshFilterFn, typename TriKeepFn>
bool ClipFieldBchInternal(std::span<uint8_t> bch,
                          MeshFilterFn&& dropWholeMesh,
                          TriKeepFn&& keepTriangle,
                          AlbwBchClipStats* outStats) {
    if (outStats != nullptr) {
        *outStats = {};
    }
    BchView view;
    if (!view.Parse(bch)) {
        return false;
    }
    uint32_t modelsPtr = 0U;
    if (!view.ResolvePtr(view.ContentsOff, modelsPtr)) {
        return false;
    }
    const uint32_t modelCount = ReadLe32(bch, view.ContentsOff + 4U);
    if (modelCount == 0U ||
        static_cast<uint64_t>(modelsPtr) + static_cast<uint64_t>(modelCount) * 4ULL > bch.size()) {
        return false;
    }

    struct BBox {
        bool Empty = true;
        float MinX = 0.0F;
        float MinY = 0.0F;
        float MinZ = 0.0F;
        float MaxX = 0.0F;
        float MaxY = 0.0F;
        float MaxZ = 0.0F;

        void Expand(float x, float y, float z) noexcept {
            if (Empty) {
                Empty = false;
                MinX = MaxX = x;
                MinY = MaxY = y;
                MinZ = MaxZ = z;
            } else {
                MinX = std::min(MinX, x);
                MinY = std::min(MinY, y);
                MinZ = std::min(MinZ, z);
                MaxX = std::max(MaxX, x);
                MaxY = std::max(MaxY, y);
                MaxZ = std::max(MaxZ, z);
            }
        }
        void Union(const BBox& o) noexcept {
            if (o.Empty) return;
            if (Empty) {
                *this = o;
            } else {
                MinX = std::min(MinX, o.MinX);
                MinY = std::min(MinY, o.MinY);
                MinZ = std::min(MinZ, o.MinZ);
                MaxX = std::max(MaxX, o.MaxX);
                MaxY = std::max(MaxY, o.MaxY);
                MaxZ = std::max(MaxZ, o.MaxZ);
            }
        }
    };

    AlbwBchClipStats stats{};
    std::vector<std::string_view> matNames;
    std::vector<BBox> chunkBoxes;
    std::vector<uint32_t> chunkKeptCounts;
    std::vector<BBox> nodeBoxes;
    std::vector<uint32_t> nodeTotalMeshes;
    std::vector<uint32_t> nodeLiveMeshes;

    for (uint32_t mIdx = 0U; mIdx < modelCount; ++mIdx) {
        uint32_t mo = 0U;
        if (!view.ResolvePtr(modelsPtr + mIdx * 4U, mo) ||
            static_cast<uint64_t>(mo) + 0x90ULL > bch.size()) {
            return false;
        }
        uint32_t o = mo + 52U;
        uint32_t matTree = 0U;
        const uint32_t matc = ReadLe32(bch, o + 4U);
        (void)view.ResolvePtr(o + 8U, matTree);
        o += 12U;

        uint32_t meshp = 0U;
        (void)view.ResolvePtr(o, meshp);
        const uint32_t meshc = ReadLe32(bch, o + 4U);
        o += 8U;
        o += 32U; // layers[8]

        uint32_t cullp = 0U;
        uint32_t cullc = 0U;
        if (view.BackwardCompat > 6U) {
            (void)view.ResolvePtr(o, cullp);
            cullc = ReadLe32(bch, o + 4U);
            o += 8U;
        }
        o += 12U; // skeleton dict

        uint32_t visp = 0U;
        const bool hasVis = view.ResolvePtr(o, visp);
        const uint32_t visc = ReadLe32(bch, o + 4U);
        o += 8U;
        o += 4U; // model name ptr
        const uint32_t nodec = ReadLe32(bch, o);

        view.ReadPatriciaNames(matTree, matc, matNames);
        nodeTotalMeshes.assign(nodec, 0U);
        nodeLiveMeshes.assign(nodec, 0U);

        for (uint32_t mi = 0U; mi < meshc; ++mi) {
            const uint32_t eo = meshp + mi * 0x38U;
            if (static_cast<uint64_t>(eo) + 0x38ULL > bch.size()) {
                return false;
            }
            ++stats.MeshCount;
            const uint16_t matIdx = ReadLe16(bch, eo);
            const uint16_t nodeIdx = ReadLe16(bch, eo + 4U);
            const std::string_view matName = (matIdx < matNames.size()) ? matNames[matIdx] : std::string_view{};
            if (nodeIdx < nodec) {
                ++nodeTotalMeshes[nodeIdx];
            }

            if (mi >= cullc || cullp == 0U ||
                static_cast<uint64_t>(cullp) + static_cast<uint64_t>(mi + 1U) * 28ULL > bch.size()) {
                if (nodeIdx < nodec) {
                    ++nodeLiveMeshes[nodeIdx];
                }
                continue;
            }

            uint32_t encp = 0U;
            (void)view.ResolvePtr(eo + 8U, encp);
            const uint32_t encw = ReadLe32(bch, eo + 12U);
            uint32_t smp = 0U;
            (void)view.ResolvePtr(eo + 16U, smp);
            const uint32_t smc = ReadLe32(bch, eo + 20U);

            const bool dropAll = dropWholeMesh(matName);
            BchMeshVertexLayout vl{};
            if (!dropAll && !DecodeBchMeshEnc(view, encp, encw, vl)) {
                if (nodeIdx < nodec) {
                    ++nodeLiveMeshes[nodeIdx];
                }
                continue;
            }

            const uint32_t co = cullp + mi * 28U;
            uint32_t p1 = 0U;
            uint32_t p2 = 0U;
            uint32_t p3 = 0U;
            (void)view.ResolvePtr(co, p1);
            const uint32_t c1 = ReadLe32(bch, co + 4U);
            (void)view.ResolvePtr(co + 8U, p2);
            const uint32_t c2 = ReadLe32(bch, co + 12U);
            (void)view.ResolvePtr(co + 16U, p3);
            const uint32_t c3 = ReadLe32(bch, co + 20U);
            if (c3 == 0U || p3 == 0U ||
                static_cast<uint64_t>(p3) + static_cast<uint64_t>(c3) * 8ULL > bch.size()) {
                if (!dropAll && nodeIdx < nodec) {
                    ++nodeLiveMeshes[nodeIdx];
                }
                continue;
            }

            chunkBoxes.assign(c3, BBox{});
            chunkKeptCounts.assign(c3, 0U);
            BBox meshBox{};
            uint32_t meshOrigTris = 0U;
            uint32_t meshKeptTris = 0U;

            for (uint32_t j = 0U; j < c3; ++j) {
                const uint32_t l3Off = p3 + j * 8U;
                bool isU16 = false;
                uint32_t idxOff = 0U;
                if (!view.ResolvePtr(l3Off, idxOff, &isU16)) {
                    continue;
                }
                const uint32_t origCount = ReadLe32(bch, l3Off + 4U);
                const uint32_t elemSz = isU16 ? 2U : 1U;
                if (static_cast<uint64_t>(idxOff) + static_cast<uint64_t>(origCount) * elemSz >
                    bch.size()) {
                    return false;
                }
                ++stats.OrigChunks;
                const uint32_t numTris = origCount / 3U;
                meshOrigTris += numTris;

                if (dropAll || numTris == 0U) {
                    if (origCount > 0U) {
                        std::memset(bch.data() + idxOff, 0,
                                    static_cast<size_t>(origCount) * elemSz);
                    }
                    WriteLe32SpanAt(bch, l3Off + 4U, 0U);
                    chunkKeptCounts[j] = 0U;
                    continue;
                }

                uint32_t writeTri = 0U;
                uint16_t padIdx = 0U;
                BBox& cb = chunkBoxes[j];
                for (uint32_t t = 0U; t < numTris; ++t) {
                    uint16_t i0 = 0U;
                    uint16_t i1 = 0U;
                    uint16_t i2 = 0U;
                    if (isU16) {
                        const size_t base = idxOff + static_cast<size_t>(t) * 6U;
                        i0 = ReadLe16(bch, base);
                        i1 = ReadLe16(bch, base + 2U);
                        i2 = ReadLe16(bch, base + 4U);
                    } else {
                        const size_t base = idxOff + static_cast<size_t>(t) * 3U;
                        i0 = bch[base];
                        i1 = bch[base + 1U];
                        i2 = bch[base + 2U];
                    }
                    float x0 = 0.0F, y0 = 0.0F, z0 = 0.0F;
                    float x1 = 0.0F, y1 = 0.0F, z1 = 0.0F;
                    float x2 = 0.0F, y2 = 0.0F, z2 = 0.0F;
                    if (!ReadBchVertexPos(bch, vl, i0, x0, y0, z0) ||
                        !ReadBchVertexPos(bch, vl, i1, x1, y1, z1) ||
                        !ReadBchVertexPos(bch, vl, i2, x2, y2, z2)) {
                        continue;
                    }
                    if (!keepTriangle(x0, y0, z0, x1, y1, z1, x2, y2, z2)) {
                        continue;
                    }
                    if (writeTri == 0U) {
                        padIdx = i0;
                    }
                    if (writeTri != t) {
                        if (isU16) {
                            const size_t dst = idxOff + static_cast<size_t>(writeTri) * 6U;
                            WriteLe16At(bch, dst, i0);
                            WriteLe16At(bch, dst + 2U, i1);
                            WriteLe16At(bch, dst + 4U, i2);
                        } else {
                            const size_t dst = idxOff + static_cast<size_t>(writeTri) * 3U;
                            bch[dst] = static_cast<uint8_t>(i0);
                            bch[dst + 1U] = static_cast<uint8_t>(i1);
                            bch[dst + 2U] = static_cast<uint8_t>(i2);
                        }
                    }
                    cb.Expand(x0, y0, z0);
                    cb.Expand(x1, y1, z1);
                    cb.Expand(x2, y2, z2);
                    ++writeTri;
                }

                const uint32_t keptIndices = writeTri * 3U;
                // Pad all trailing dropped index slots with degenerate (padIdx, padIdx, padIdx)
                // triangles so ALBW's L3 span coalescer (0x568898) can never resurrect dropped
                // triangles when merging adjacent visible L3 chunks into one PICA draw.
                if (keptIndices < origCount) {
                    if (isU16) {
                        for (uint32_t k = keptIndices; k < origCount; ++k) {
                            WriteLe16At(bch, idxOff + static_cast<size_t>(k) * 2U, padIdx);
                        }
                    } else {
                        std::memset(bch.data() + idxOff + keptIndices,
                                    static_cast<int>(padIdx & 0xFFU),
                                    origCount - keptIndices);
                    }
                }
                WriteLe32SpanAt(bch, l3Off + 4U, keptIndices);
                chunkKeptCounts[j] = keptIndices;
                if (writeTri > 0U) {
                    ++stats.LiveChunks;
                    meshKeptTris += writeTri;
                    meshBox.Union(cb);
                }
            }

            stats.OrigTriangles += meshOrigTris;
            stats.KeptTriangles += meshKeptTris;
            if (meshKeptTris > 0U && nodeIdx < nodec) {
                ++nodeLiveMeshes[nodeIdx];
            }

            // Update sub-mesh 0x228 vertex count when smc > 0 (all 644 smc==1 terrain
            // meshes have c3==1; if a synthetic mesh has c3>1, use full coalesced span).
            if (smc > 0U && smp != 0U) {
                uint32_t smNewCount = 0U;
                if (c3 == 1U) {
                    smNewCount = chunkKeptCounts[0];
                } else if (meshKeptTris > 0U) {
                    bool isU16First = false;
                    uint32_t firstAddr = 0U;
                    (void)view.ResolvePtr(p3, firstAddr, &isU16First);
                    for (int j = static_cast<int>(c3) - 1; j >= 0; --j) {
                        if (chunkKeptCounts[static_cast<size_t>(j)] > 0U) {
                            uint32_t lastAddr = 0U;
                            (void)view.ResolvePtr(p3 + static_cast<uint32_t>(j) * 8U, lastAddr);
                            const uint32_t shift = isU16First ? 1U : 0U;
                            smNewCount = chunkKeptCounts[static_cast<size_t>(j)] +
                                         ((lastAddr - firstAddr) >> shift);
                            break;
                        }
                    }
                }
                stats.UpdatedSubMeshes += PatchBchSubMeshDrawCount(view, bch, smp, smc, smNewCount);
            }

            // Refit L2 AABBs bottom-up across L1 (all internal nodes have left > k, right > k).
            // Empty leaves receive [emptyCx, -1e5, emptyCz, 0, 0, 0] so H3D's frustum culler
            // skips empty chunks/subtrees with zero PICA draw calls while keeping non-empty
            // parent X/Z bounds tight.
            if (c1 > 0U && c1 == c2 && p1 != 0U && p2 != 0U &&
                static_cast<uint64_t>(p1) + static_cast<uint64_t>(c1) * 8ULL <= bch.size() &&
                static_cast<uint64_t>(p2) + static_cast<uint64_t>(c2) * 24ULL <= bch.size()) {
                const float emptyCx = meshBox.Empty ? 0.0F : 0.5F * (meshBox.MinX + meshBox.MaxX);
                const float emptyCz = meshBox.Empty ? 0.0F : 0.5F * (meshBox.MinZ + meshBox.MaxZ);
                nodeBoxes.assign(c1, BBox{});
                for (int k = static_cast<int>(c1) - 1; k >= 0; --k) {
                    const uint32_t nOff = p1 + static_cast<uint32_t>(k) * 8U;
                    const uint8_t left = bch[nOff];
                    const uint8_t right = bch[nOff + 1U];
                    const uint8_t firstL3 = bch[nOff + 3U];
                    const uint8_t l3Cnt = bch[nOff + 4U];
                    BBox& nb = nodeBoxes[static_cast<size_t>(k)];
                    if (left == static_cast<uint8_t>(k)) {
                        for (uint32_t c = 0U; c < l3Cnt; ++c) {
                            const uint32_t ci = static_cast<uint32_t>(firstL3) + c;
                            if (ci < c3) {
                                nb.Union(chunkBoxes[ci]);
                            }
                        }
                    } else {
                        if (left < c1) {
                            nb.Union(nodeBoxes[left]);
                        }
                        if (right < c1 && right != left) {
                            nb.Union(nodeBoxes[right]);
                        }
                    }

                    const uint32_t bOff = p2 + static_cast<uint32_t>(k) * 24U;
                    if (nb.Empty) {
                        WriteLeFloatSpanAt(bch, bOff + 0U, emptyCx);
                        WriteLeFloatSpanAt(bch, bOff + 4U, -100000.0F);
                        WriteLeFloatSpanAt(bch, bOff + 8U, emptyCz);
                        WriteLeFloatSpanAt(bch, bOff + 12U, 0.0F);
                        WriteLeFloatSpanAt(bch, bOff + 16U, 0.0F);
                        WriteLeFloatSpanAt(bch, bOff + 20U, 0.0F);
                    } else {
                        WriteLeFloatSpanAt(bch, bOff + 0U, 0.5F * (nb.MinX + nb.MaxX));
                        WriteLeFloatSpanAt(bch, bOff + 4U, 0.5F * (nb.MinY + nb.MaxY));
                        WriteLeFloatSpanAt(bch, bOff + 8U, 0.5F * (nb.MinZ + nb.MaxZ));
                        WriteLeFloatSpanAt(bch, bOff + 12U, 0.5F * (nb.MaxX - nb.MinX) + 0.01F);
                        WriteLeFloatSpanAt(bch, bOff + 16U, 0.5F * (nb.MaxY - nb.MinY) + 0.01F);
                        WriteLeFloatSpanAt(bch, bOff + 20U, 0.5F * (nb.MaxZ - nb.MinZ) + 0.01F);
                    }
                }
            }
        }

        // Clear nodevis bit ONLY when ALL meshes referencing that node are empty.
        if (hasVis && visp != 0U) {
            const uint32_t limit = std::min(nodec, visc);
            for (uint32_t ni = 0U; ni < limit; ++ni) {
                if (nodeTotalMeshes[ni] > 0U && nodeLiveMeshes[ni] == 0U) {
                    const size_t byteOff = static_cast<size_t>(visp) + (ni >> 3U);
                    if (byteOff < bch.size()) {
                        bch[byteOff] &= static_cast<uint8_t>(~(1U << (ni & 7U)));
                        ++stats.HiddenNodes;
                    }
                }
            }
        }
    }

    if (outStats != nullptr) {
        *outStats = stats;
    }
    return true;
}

// ---------------------------------------------------------------------------
// SARC header parsing & repacking (little-endian CTR SARC)
// ---------------------------------------------------------------------------

struct SarcNodeHeader {
    uint32_t Hash = 0U;
    uint32_t Attr = 0U;
    uint32_t DataStart = 0U;
    uint32_t DataEnd = 0U;
};

struct SarcHeaderInfo {
    uint32_t DataOffset = 0U;
    uint32_t HashKey = kSarcDefaultHashKey;
    uint32_t SfntOffset = 0U;
    uint32_t SfntSize = 8U;
    std::vector<SarcNodeHeader> Nodes;
};

bool ParseSarcHeader(std::span<const uint8_t> sarc, SarcHeaderInfo& outInfo) {
    outInfo = {};
    if (sarc.size() < 32U || std::memcmp(sarc.data(), "SARC", 4U) != 0) {
        return false;
    }
    const uint16_t bom = ReadBe16(sarc, 6U);
    if (bom != 0xFFFEU) { // Little-endian 0xFEFF stored as FF FE
        return false;
    }
    outInfo.DataOffset = ReadLe32(sarc, 12U);
    if (std::memcmp(sarc.data() + 20U, "SFAT", 4U) != 0) {
        return false;
    }
    const uint16_t nodeCount = ReadLe16(sarc, 26U);
    outInfo.HashKey = ReadLe32(sarc, 28U);
    const size_t sfntOff = 32U + static_cast<size_t>(nodeCount) * 16U;
    if (sfntOff + 8U > sarc.size() || std::memcmp(sarc.data() + sfntOff, "SFNT", 4U) != 0) {
        return false;
    }
    outInfo.SfntOffset = static_cast<uint32_t>(sfntOff);
    if (outInfo.DataOffset < sfntOff + 8U) {
        return false;
    }
    outInfo.SfntSize = outInfo.DataOffset - outInfo.SfntOffset;
    outInfo.Nodes.resize(nodeCount);
    for (uint16_t i = 0U; i < nodeCount; ++i) {
        const size_t p = 32U + static_cast<size_t>(i) * 16U;
        outInfo.Nodes[i].Hash = ReadLe32(sarc, p);
        outInfo.Nodes[i].Attr = ReadLe32(sarc, p + 4U);
        outInfo.Nodes[i].DataStart = ReadLe32(sarc, p + 8U);
        outInfo.Nodes[i].DataEnd = ReadLe32(sarc, p + 12U);
        if (outInfo.Nodes[i].DataEnd < outInfo.Nodes[i].DataStart) {
            return false;
        }
    }
    return true;
}

struct ExtraSarcEntrySpec {
    // TargetHash is always the destination "_low.bch" path hash so ALBW loads
    // it without KCL collision or main-stage naming conflicts. SourceHash is
    // the donor node hash inside DonorSzs (full "<main>.bch" for 1-hop clipped
    // donors when kExtraFlagClipDonorFull is set, or "<main>_low.bch" for 2-hop
    // and VR stages).
    uint32_t TargetHash = 0U;
    uint32_t SourceHash = 0U;
    uint32_t ByteLength = 0U;
    uint32_t Flags = 0U;
    uint64_t DonorSzsOffset = 0U;
    uint64_t DonorSzsSize = 0U;
    float DonorHalfX = 16.0F;
    float DonorHalfZ = 16.0F;
    float RelX = 0.0F;
    float RelY = 0.0F;
    float RelZ = 0.0F;
};

[[nodiscard]] uint32_t ComputeMergedSarcUncompressedSize(
    const SarcHeaderInfo& orig,
    const std::vector<ExtraSarcEntrySpec>& extras) noexcept {
    struct EntrySize {
        uint32_t Hash = 0U;
        uint32_t Len = 0U;
    };
    std::vector<EntrySize> all;
    all.reserve(orig.Nodes.size() + extras.size());
    for (const auto& n : orig.Nodes) {
        all.push_back({n.Hash, n.DataEnd - n.DataStart});
    }
    for (const auto& e : extras) {
        const auto it = std::find_if(all.begin(), all.end(),
                                     [&](const EntrySize& cur) { return cur.Hash == e.TargetHash; });
        if (it != all.end()) {
            it->Len = e.ByteLength;
        } else {
            all.push_back({e.TargetHash, e.ByteLength});
        }
    }
    std::sort(all.begin(), all.end(),
              [](const EntrySize& a, const EntrySize& b) { return a.Hash < b.Hash; });
    const uint32_t sfntOff = 32U + static_cast<uint32_t>(all.size()) * 16U;
    const uint32_t dataOff = AlignUp32(sfntOff + orig.SfntSize, kSarcEntryAlign);
    uint32_t cursor = 0U;
    for (const auto& item : all) {
        cursor = AlignUp32(cursor, kSarcEntryAlign);
        cursor += item.Len;
    }
    return AlignUp32(dataOff + cursor, 4U);
}

struct SharedLowBchCache {
    std::mutex Mutex;
    std::unordered_set<uint32_t> WantedLowHashes;
    std::unordered_map<uint32_t, std::vector<uint8_t>> ByHash;
    std::set<uint64_t> LoadedDonorOffsets;
};

bool EnsureDonorLowBchLoaded(SharedLowBchCache& cache,
                             const StarboardCtr::TitleRomFsReadRangeFn& readBaseRange,
                             uint32_t sourceHash, uint64_t donorOffset, uint64_t donorSize,
                             std::vector<uint8_t>& outPayload) {
    {
        std::lock_guard<std::mutex> lock(cache.Mutex);
        if (const auto it = cache.ByHash.find(sourceHash); it != cache.ByHash.end()) {
            outPayload = it->second;
            return true;
        }
    }

    // Decompress only up to the end of the last wanted donor BCH inside this
    // donor archive (avoiding decoding unrelated trailing entries).
    std::vector<uint8_t> comp(static_cast<size_t>(donorSize));
    if (!readBaseRange(donorOffset, comp)) {
        return false;
    }
    std::vector<uint8_t> sarcPrefix;
    SarcHeaderInfo hdr;
    size_t maxDecompBytes = static_cast<size_t>(-1);
    if (DecompressAlbwYaz0(comp, sarcPrefix, kSzsHeaderDecompProbeBytes) &&
        ParseSarcHeader(sarcPrefix, hdr)) {
        size_t maxNeededEnd = 0U;
        std::lock_guard<std::mutex> lock(cache.Mutex);
        for (const auto& node : hdr.Nodes) {
            if (node.DataEnd <= node.DataStart || cache.ByHash.contains(node.Hash)) {
                continue;
            }
            if (node.Hash == sourceHash || cache.WantedLowHashes.contains(node.Hash)) {
                const size_t end = static_cast<size_t>(hdr.DataOffset) + node.DataEnd;
                maxNeededEnd = std::max(maxNeededEnd, end);
            }
        }
        if (maxNeededEnd > 0U) {
            maxDecompBytes = maxNeededEnd;
        }
    }
    std::vector<uint8_t> sarc;
    if (!DecompressAlbwYaz0(comp, sarc, maxDecompBytes)) {
        return false;
    }
    if (!ParseSarcHeader(sarc, hdr)) {
        return false;
    }

    std::lock_guard<std::mutex> lock(cache.Mutex);
    for (const auto& node : hdr.Nodes) {
        const size_t start = static_cast<size_t>(hdr.DataOffset) + node.DataStart;
        const size_t end = static_cast<size_t>(hdr.DataOffset) + node.DataEnd;
        if (end > sarc.size() || end <= start || cache.ByHash.contains(node.Hash)) {
            continue;
        }
        if (node.Hash == sourceHash || cache.WantedLowHashes.contains(node.Hash)) {
            cache.ByHash.emplace(
                node.Hash,
                std::vector<uint8_t>(sarc.begin() + static_cast<ptrdiff_t>(start),
                                     sarc.begin() + static_cast<ptrdiff_t>(end)));
        }
    }
    cache.LoadedDonorOffsets.insert(donorOffset);

    const auto it = cache.ByHash.find(sourceHash);
    if (it == cache.ByHash.end()) {
        return false;
    }
    outPayload = it->second;
    return true;
}

bool SynthesizeMergedSzs(const StarboardCtr::TitleRomFsReadRangeFn& readBaseRange,
                         uint64_t baseSzsOffset, uint64_t baseSzsSize,
                         uint32_t selfMainBchHash, uint32_t selfFlags,
                         float selfHalfX, float selfHalfZ,
                         const std::vector<ExtraSarcEntrySpec>& extras,
                         const std::shared_ptr<SharedLowBchCache>& lowCache,
                         uint64_t expectedVirtualSize,
                         std::vector<uint8_t>& outBytes) {
    std::vector<uint8_t> baseComp(static_cast<size_t>(baseSzsSize));
    if (!readBaseRange(baseSzsOffset, baseComp)) {
        return false;
    }
    std::vector<uint8_t> baseSarc;
    if (!DecompressAlbwYaz0(baseComp, baseSarc)) {
        return false;
    }
    SarcHeaderInfo hdr;
    if (!ParseSarcHeader(baseSarc, hdr)) {
        return false;
    }

    struct MergedEntry {
        uint32_t Hash = 0U;
        uint32_t Attr = 0U;
        std::vector<uint8_t> Bytes;
    };
    std::vector<MergedEntry> merged;
    merged.reserve(hdr.Nodes.size() + extras.size());
    size_t selfMainIdx = static_cast<size_t>(-1);
    for (const auto& n : hdr.Nodes) {
        const size_t start = static_cast<size_t>(hdr.DataOffset) + n.DataStart;
        const size_t end = static_cast<size_t>(hdr.DataOffset) + n.DataEnd;
        if (end > baseSarc.size()) {
            return false;
        }
        if (selfMainBchHash != 0U && n.Hash == selfMainBchHash) {
            selfMainIdx = merged.size();
        }
        MergedEntry entry;
        entry.Hash = n.Hash;
        entry.Attr = n.Attr;
        entry.Bytes.assign(baseSarc.begin() + static_cast<ptrdiff_t>(start),
                           baseSarc.begin() + static_cast<ptrdiff_t>(end));
        merged.push_back(std::move(entry));
    }

    for (const auto& extra : extras) {
        std::vector<uint8_t> payload;
        if (!EnsureDonorLowBchLoaded(*lowCache, readBaseRange, extra.SourceHash,
                                     extra.DonorSzsOffset, extra.DonorSzsSize, payload) ||
            payload.size() != extra.ByteLength) {
            return false;
        }
        if ((extra.Flags & kExtraFlagClipDonorFull) != 0U) {
            AlbwBchDonorClipParams cp{};
            cp.DonorHalfX = extra.DonorHalfX;
            cp.DonorHalfZ = extra.DonorHalfZ;
            cp.ViewerHalfX = selfHalfX;
            cp.ViewerHalfZ = selfHalfZ;
            cp.RelX = extra.RelX;
            cp.RelY = extra.RelY;
            cp.RelZ = extra.RelZ;
            (void)ClipFieldBchDonorInPlace(payload, cp);
        }
        const auto it = std::find_if(merged.begin(), merged.end(),
                                     [&](const MergedEntry& m) { return m.Hash == extra.TargetHash; });
        if (it != merged.end()) {
            it->Bytes = std::move(payload);
        } else {
            merged.push_back({extra.TargetHash, 0U, std::move(payload)});
        }
    }

    if (selfMainIdx != static_cast<size_t>(-1) && (selfFlags & 0x0FU) != 0U) {
        AlbwBchSelfSkirtClipParams sp{};
        sp.SelfHalfX = selfHalfX;
        sp.SelfHalfZ = selfHalfZ;
        sp.CoveredSidesMask = selfFlags & 0x0FU;
        (void)ClipFieldBchSelfSkirtsInPlace(merged[selfMainIdx].Bytes, sp);
    }

    std::sort(merged.begin(), merged.end(),
              [](const MergedEntry& a, const MergedEntry& b) { return a.Hash < b.Hash; });

    const uint32_t sfntOff = 32U + static_cast<uint32_t>(merged.size()) * 16U;
    const uint32_t dataOff = AlignUp32(sfntOff + hdr.SfntSize, kSarcEntryAlign);
    uint32_t cursor = 0U;
    std::vector<std::pair<uint32_t, uint32_t>> ranges(merged.size());
    for (size_t i = 0U; i < merged.size(); ++i) {
        cursor = AlignUp32(cursor, kSarcEntryAlign);
        ranges[i] = {cursor, cursor + static_cast<uint32_t>(merged[i].Bytes.size())};
        cursor += static_cast<uint32_t>(merged[i].Bytes.size());
    }
    const uint32_t totalSarcSize = AlignUp32(dataOff + cursor, 4U);

    std::vector<uint8_t> newSarc(totalSarcSize, 0U);
    // SARC header (20 bytes)
    std::memcpy(newSarc.data(), "SARC", 4U);
    newSarc[4] = 0x14U;
    newSarc[5] = 0x00U;
    newSarc[6] = 0xFFU;
    newSarc[7] = 0xFEU;
    WriteLe32At(newSarc, 8U, totalSarcSize);
    WriteLe32At(newSarc, 12U, dataOff);
    WriteLe32At(newSarc, 16U, 0x00000100U);
    // SFAT header (12 bytes) + nodes
    std::memcpy(newSarc.data() + 20U, "SFAT", 4U);
    newSarc[24] = 0x0CU;
    newSarc[25] = 0x00U;
    newSarc[26] = static_cast<uint8_t>(merged.size() & 0xFFU);
    newSarc[27] = static_cast<uint8_t>((merged.size() >> 8U) & 0xFFU);
    WriteLe32At(newSarc, 28U, hdr.HashKey);
    for (size_t i = 0U; i < merged.size(); ++i) {
        const size_t p = 32U + i * 16U;
        WriteLe32At(newSarc, p, merged[i].Hash);
        WriteLe32At(newSarc, p + 4U, merged[i].Attr);
        WriteLe32At(newSarc, p + 8U, ranges[i].first);
        WriteLe32At(newSarc, p + 12U, ranges[i].second);
    }
    // Preserve SFNT verbatim
    if (hdr.SfntOffset + hdr.SfntSize <= baseSarc.size()) {
        std::memcpy(newSarc.data() + sfntOff, baseSarc.data() + hdr.SfntOffset, hdr.SfntSize);
    } else {
        std::memcpy(newSarc.data() + sfntOff, "SFNT\x08\x00\x00\x00", 8U);
    }
    // Copy payloads
    for (size_t i = 0U; i < merged.size(); ++i) {
        if (!merged[i].Bytes.empty()) {
            std::memcpy(newSarc.data() + dataOff + ranges[i].first,
                        merged[i].Bytes.data(), merged[i].Bytes.size());
        }
    }

    // Store-mode Yaz0 synthesizes in <1 ms on Switch Cortex-A57 (avoiding
    // 45-66 ms synchronous hash-compression stalls during region crossings)
    // and decodes in <0.5 ms through native Yaz0 HLE.
    EncodeAlbwYaz0Store(newSarc, outBytes);
    if (outBytes.size() != expectedVirtualSize) {
        return false;
    }
    return true;
}

bool ReadWholeBaseFile(const StarboardCtr::TitleRomFsReader& reader,
                       std::string_view path, std::vector<uint8_t>& outBytes,
                       uint64_t* outOffset = nullptr, uint64_t* outSize = nullptr) {
    uint64_t off = 0U;
    uint64_t sz = 0U;
    if (!reader.LocateFile(reader.Context, path, &off, &sz) || sz == 0U || sz > (16ULL << 20)) {
        return false;
    }
    if (outOffset != nullptr) *outOffset = off;
    if (outSize != nullptr) *outSize = sz;
    outBytes.resize(static_cast<size_t>(sz));
    return reader.ReadRange(reader.Context, off, outBytes);
}

bool IsStandardHexTerrainName(std::string_view fldName) noexcept {
    // Matches "fld_o_XX" or "fld_u_XX" where XX are two hex digits (skips SD/P2/UB special maps).
    if (fldName.size() != 8U || (!fldName.starts_with("fld_o_") && !fldName.starts_with("fld_u_"))) {
        return false;
    }
    const auto isHex = [](char c) noexcept {
        return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
    };
    return isHex(fldName[6]) && isHex(fldName[7]);
}

bool IsHighAltitudeVrTerrain(std::string_view fldName) noexcept {
    // Exact 6 high-altitude Death Mountain stages across both worlds
    // (fld_o_03/05/07 and fld_u_03/05/07) contain giant floating m_sp_vr*
    // skybox/cloud planes in both full and _low BCHs.
    return fldName.ends_with("03") || fldName.ends_with("05") || fldName.ends_with("07");
}

// ---------------------------------------------------------------------------
// Binary metadata cache for BuildAlbwOverworldLodVirtualRomFsFilesCached
// ---------------------------------------------------------------------------

inline constexpr uint64_t kFnv1a64OffsetBasis = 14695981039346656037ULL;
inline constexpr uint64_t kFnv1a64Prime = 1099511628211ULL;

[[nodiscard]] inline uint64_t Fnv1a64Update(uint64_t h, std::span<const uint8_t> bytes) noexcept {
    for (const uint8_t b : bytes) {
        h ^= static_cast<uint64_t>(b);
        h *= kFnv1a64Prime;
    }
    return h;
}

[[nodiscard]] inline uint64_t Fnv1a64UpdateU64(uint64_t h, uint64_t v) noexcept {
    std::array<uint8_t, 8U> buf{};
    for (size_t i = 0U; i < 8U; ++i) {
        buf[i] = static_cast<uint8_t>((v >> (i * 8U)) & 0xFFU);
    }
    return Fnv1a64Update(h, buf);
}

inline void PushLe64(std::vector<uint8_t>& out, uint64_t v) {
    for (size_t i = 0U; i < 8U; ++i) {
        out.push_back(static_cast<uint8_t>((v >> (i * 8U)) & 0xFFU));
    }
}

[[nodiscard]] inline uint64_t ReadLe64(std::span<const uint8_t> b, size_t off) noexcept {
    uint64_t v = 0U;
    for (size_t i = 0U; i < 8U; ++i) {
        v |= static_cast<uint64_t>(b[off + i]) << (i * 8U);
    }
    return v;
}

struct CachedStaticFileRecord {
    std::string Path;
    std::vector<uint8_t> Data;
};

struct CachedLazySzsRecord {
    std::string Path;
    uint64_t VirtualSize = 0U;
    uint64_t BaseOff = 0U;
    uint64_t BaseSz = 0U;
    uint32_t SelfMainBchHash = 0U;
    uint32_t SelfFlags = 0U;
    float SelfHalfX = 16.0F;
    float SelfHalfZ = 16.0F;
    std::vector<ExtraSarcEntrySpec> Extras;
};

struct LodCacheBundle {
    std::vector<CachedStaticFileRecord> StaticFiles;
    std::vector<CachedLazySzsRecord> LazySzsFiles;
};

[[nodiscard]] uint64_t ComputeLodRomFsFingerprint(
    const StarboardCtr::TitleRomFsReader& reader,
    std::vector<uint8_t>& outLightCourse,
    bool& outHasLightCourse,
    std::vector<uint8_t>& outDarkCourse,
    bool& outHasDarkCourse) {
    uint64_t h = kFnv1a64OffsetBasis;
    uint64_t lightOff = 0U;
    uint64_t lightSz = 0U;
    outHasLightCourse = ReadWholeBaseFile(
        reader, "/World/Byaml/FieldLight_course.byaml", outLightCourse, &lightOff, &lightSz);
    h = Fnv1a64UpdateU64(h, outHasLightCourse ? 1ULL : 0ULL);
    h = Fnv1a64UpdateU64(h, lightOff);
    h = Fnv1a64UpdateU64(h, lightSz);
    if (outHasLightCourse) {
        h = Fnv1a64Update(h, outLightCourse);
    }

    uint64_t darkOff = 0U;
    uint64_t darkSz = 0U;
    outHasDarkCourse = ReadWholeBaseFile(
        reader, "/World/Byaml/FieldDark_course.byaml", outDarkCourse, &darkOff, &darkSz);
    h = Fnv1a64UpdateU64(h, outHasDarkCourse ? 1ULL : 0ULL);
    h = Fnv1a64UpdateU64(h, darkOff);
    h = Fnv1a64UpdateU64(h, darkSz);
    if (outHasDarkCourse) {
        h = Fnv1a64Update(h, outDarkCourse);
    }

    // Fold in zero-I/O RomFS table offsets for anchor archives so repacked
    // RomFS images with shifted SARC offsets always miss cleanly.
    for (const std::string_view anchor :
         {std::string_view{"/Archive/FieldLight1.szs"},
          std::string_view{"/Archive/FieldLight18.szs"},
          std::string_view{"/Archive/FieldDark1.szs"},
          std::string_view{"/Archive/FieldDark18.szs"}}) {
        uint64_t aOff = 0U;
        uint64_t aSz = 0U;
        const bool found = reader.LocateFile(reader.Context, anchor, &aOff, &aSz);
        h = Fnv1a64UpdateU64(h, found ? 1ULL : 0ULL);
        h = Fnv1a64UpdateU64(h, aOff);
        h = Fnv1a64UpdateU64(h, aSz);
    }
    return h;
}

void EmitLodVirtualFilesFromBundle(
    const LodCacheBundle& bundle,
    const std::shared_ptr<SharedLowBchCache>& lowCache,
    std::vector<StarboardCtr::TitleVirtualRomFsFile>& outFiles) {
    outFiles.reserve(outFiles.size() + bundle.StaticFiles.size() + bundle.LazySzsFiles.size());
    for (const auto& sf : bundle.StaticFiles) {
        StarboardCtr::TitleVirtualRomFsFile vf;
        vf.Path = sf.Path;
        vf.VirtualSize = sf.Data.size();
        vf.StaticData = sf.Data;
        outFiles.push_back(std::move(vf));
    }
    for (const auto& lf : bundle.LazySzsFiles) {
        const uint64_t baseOff = lf.BaseOff;
        const uint64_t baseSz = lf.BaseSz;
        const uint32_t selfMainBchHash = lf.SelfMainBchHash;
        const uint32_t selfFlags = lf.SelfFlags;
        const float selfHalfX = lf.SelfHalfX;
        const float selfHalfZ = lf.SelfHalfZ;
        const uint64_t expectedVirtualSize = lf.VirtualSize;
        std::vector<ExtraSarcEntrySpec> extras = lf.Extras;
        StarboardCtr::TitleVirtualRomFsFile vf;
        vf.Path = lf.Path;
        vf.VirtualSize = expectedVirtualSize;
        vf.LazyGenerator = [baseOff, baseSz, selfMainBchHash, selfFlags, selfHalfX, selfHalfZ,
                            chosenSarc = std::move(extras), lowCache, expectedVirtualSize](
                               const StarboardCtr::TitleRomFsReadRangeFn& readRange,
                               std::vector<uint8_t>& outSzs) -> bool {
            return SynthesizeMergedSzs(readRange, baseOff, baseSz, selfMainBchHash, selfFlags,
                                       selfHalfX, selfHalfZ, chosenSarc, lowCache,
                                       expectedVirtualSize, outSzs);
        };
        outFiles.push_back(std::move(vf));
    }
}

bool TryLoadLodCache(std::string_view cachePath,
                     uint64_t expectedFingerprint,
                     LodCacheBundle& outBundle,
                     SharedLowBchCache& outLowCache,
                     size_t* outFileBytes = nullptr) {
    if (cachePath.empty()) {
        return false;
    }
    const std::string pathStr(cachePath);
    std::FILE* fp = std::fopen(pathStr.c_str(), "rb");
    if (fp == nullptr) {
        return false;
    }
    if (std::fseek(fp, 0, SEEK_END) != 0) {
        std::fclose(fp);
        return false;
    }
    const long rawLen = std::ftell(fp);
    if (rawLen < static_cast<long>(kLodCacheHeaderSize) ||
        static_cast<size_t>(rawLen) > kLodCacheMaxFileBytes ||
        std::fseek(fp, 0, SEEK_SET) != 0) {
        std::fclose(fp);
        return false;
    }
    std::vector<uint8_t> buf(static_cast<size_t>(rawLen));
    const size_t got = std::fread(buf.data(), 1U, buf.size(), fp);
    std::fclose(fp);
    if (got != buf.size()) {
        return false;
    }
    if (std::memcmp(buf.data(), kLodCacheMagic.data(), kLodCacheMagic.size()) != 0) {
        return false;
    }
    const uint32_t version = ReadLe32(buf, 8U);
    const uint32_t flags = ReadLe32(buf, 12U);
    if (version != kLodCacheVersion || (flags & ~kLodCacheFlagYaz0) != 0U) {
        return false;
    }
    const uint64_t storedFp = ReadLe64(buf, 16U);
    if (storedFp != expectedFingerprint) {
        return false;
    }
    const uint64_t storedChecksum = ReadLe64(buf, 24U);
    const std::span<const uint8_t> onDiskPayload(buf.data() + kLodCacheHeaderSize,
                                                 buf.size() - kLodCacheHeaderSize);
    if (Fnv1a64Update(kFnv1a64OffsetBasis, onDiskPayload) != storedChecksum) {
        return false;
    }

    std::vector<uint8_t> decodedPayload;
    std::span<const uint8_t> payload = onDiskPayload;
    if ((flags & kLodCacheFlagYaz0) != 0U) {
        if (!DecompressAlbwYaz0(onDiskPayload, decodedPayload) ||
            decodedPayload.size() > kLodCacheMaxFileBytes) {
            return false;
        }
        payload = decodedPayload;
    }

    size_t pos = 0U;
    auto readU32 = [&](uint32_t& out) noexcept -> bool {
        if (pos + 4U > payload.size()) return false;
        out = ReadLe32(payload, pos);
        pos += 4U;
        return true;
    };
    auto readU64 = [&](uint64_t& out) noexcept -> bool {
        if (pos + 8U > payload.size()) return false;
        out = ReadLe64(payload, pos);
        pos += 8U;
        return true;
    };
    auto readStr = [&](std::string& out) -> bool {
        uint32_t len = 0U;
        if (!readU32(len) || len == 0U || len > 512U || pos + len > payload.size()) {
            return false;
        }
        out.assign(reinterpret_cast<const char*>(payload.data() + pos), len);
        pos += len;
        return true;
    };

    auto readF32 = [&](float& out) noexcept -> bool {
        uint32_t bits = 0U;
        if (!readU32(bits)) return false;
        out = std::bit_cast<float>(bits);
        return true;
    };

    LodCacheBundle bundle;
    uint32_t staticCount = 0U;
    if (!readU32(staticCount) || staticCount > 256U) {
        return false;
    }
    bundle.StaticFiles.reserve(staticCount);
    for (uint32_t i = 0U; i < staticCount; ++i) {
        CachedStaticFileRecord rec;
        uint32_t dataLen = 0U;
        if (!readStr(rec.Path) || !readU32(dataLen) ||
            dataLen > (4U << 20U) || pos + dataLen > payload.size()) {
            return false;
        }
        rec.Data.assign(payload.begin() + static_cast<ptrdiff_t>(pos),
                        payload.begin() + static_cast<ptrdiff_t>(pos + dataLen));
        pos += dataLen;
        bundle.StaticFiles.push_back(std::move(rec));
    }

    uint32_t lazyCount = 0U;
    if (!readU32(lazyCount) || lazyCount > 256U) {
        return false;
    }
    bundle.LazySzsFiles.reserve(lazyCount);
    for (uint32_t i = 0U; i < lazyCount; ++i) {
        CachedLazySzsRecord rec;
        uint32_t extraCount = 0U;
        if (!readStr(rec.Path) || !readU64(rec.VirtualSize) ||
            !readU64(rec.BaseOff) || !readU64(rec.BaseSz) ||
            !readU32(rec.SelfMainBchHash) || !readU32(rec.SelfFlags) ||
            !readF32(rec.SelfHalfX) || !readF32(rec.SelfHalfZ) ||
            !readU32(extraCount) || extraCount > 64U) {
            return false;
        }
        rec.Extras.reserve(extraCount);
        for (uint32_t j = 0U; j < extraCount; ++j) {
            ExtraSarcEntrySpec spec{};
            if (!readU32(spec.TargetHash) || !readU32(spec.SourceHash) ||
                !readU32(spec.ByteLength) || !readU32(spec.Flags) ||
                !readU64(spec.DonorSzsOffset) || !readU64(spec.DonorSzsSize) ||
                !readF32(spec.DonorHalfX) || !readF32(spec.DonorHalfZ) ||
                !readF32(spec.RelX) || !readF32(spec.RelY) || !readF32(spec.RelZ)) {
                return false;
            }
            rec.Extras.push_back(spec);
        }
        bundle.LazySzsFiles.push_back(std::move(rec));
    }

    uint32_t wantedCount = 0U;
    if (!readU32(wantedCount) || wantedCount > 4096U ||
        pos + static_cast<size_t>(wantedCount) * 4U != payload.size()) {
        return false;
    }
    outLowCache.WantedLowHashes.clear();
    outLowCache.WantedLowHashes.reserve(wantedCount);
    for (uint32_t i = 0U; i < wantedCount; ++i) {
        uint32_t h = 0U;
        if (!readU32(h)) {
            return false;
        }
        outLowCache.WantedLowHashes.insert(h);
    }

    outBundle = std::move(bundle);
    if (outFileBytes != nullptr) {
        *outFileBytes = buf.size();
    }
    return true;
}

void TrySaveLodCache(std::string_view cachePath,
                     uint64_t fingerprint,
                     const LodCacheBundle& bundle,
                     const SharedLowBchCache& lowCache) {
    if (cachePath.empty() ||
        (bundle.StaticFiles.empty() && bundle.LazySzsFiles.empty())) {
        return;
    }
    std::vector<uint8_t> rawPayload;
    rawPayload.reserve(256U * 1024U);

    PushLe32(rawPayload, static_cast<uint32_t>(bundle.StaticFiles.size()));
    for (const auto& sf : bundle.StaticFiles) {
        PushLe32(rawPayload, static_cast<uint32_t>(sf.Path.size()));
        rawPayload.insert(rawPayload.end(), sf.Path.begin(), sf.Path.end());
        PushLe32(rawPayload, static_cast<uint32_t>(sf.Data.size()));
        rawPayload.insert(rawPayload.end(), sf.Data.begin(), sf.Data.end());
    }

    PushLe32(rawPayload, static_cast<uint32_t>(bundle.LazySzsFiles.size()));
    for (const auto& lf : bundle.LazySzsFiles) {
        PushLe32(rawPayload, static_cast<uint32_t>(lf.Path.size()));
        rawPayload.insert(rawPayload.end(), lf.Path.begin(), lf.Path.end());
        PushLe64(rawPayload, lf.VirtualSize);
        PushLe64(rawPayload, lf.BaseOff);
        PushLe64(rawPayload, lf.BaseSz);
        PushLe32(rawPayload, lf.SelfMainBchHash);
        PushLe32(rawPayload, lf.SelfFlags);
        PushLe32(rawPayload, std::bit_cast<uint32_t>(lf.SelfHalfX));
        PushLe32(rawPayload, std::bit_cast<uint32_t>(lf.SelfHalfZ));
        PushLe32(rawPayload, static_cast<uint32_t>(lf.Extras.size()));
        for (const auto& spec : lf.Extras) {
            PushLe32(rawPayload, spec.TargetHash);
            PushLe32(rawPayload, spec.SourceHash);
            PushLe32(rawPayload, spec.ByteLength);
            PushLe32(rawPayload, spec.Flags);
            PushLe64(rawPayload, spec.DonorSzsOffset);
            PushLe64(rawPayload, spec.DonorSzsSize);
            PushLe32(rawPayload, std::bit_cast<uint32_t>(spec.DonorHalfX));
            PushLe32(rawPayload, std::bit_cast<uint32_t>(spec.DonorHalfZ));
            PushLe32(rawPayload, std::bit_cast<uint32_t>(spec.RelX));
            PushLe32(rawPayload, std::bit_cast<uint32_t>(spec.RelY));
            PushLe32(rawPayload, std::bit_cast<uint32_t>(spec.RelZ));
        }
    }

    std::vector<uint32_t> sortedWanted(lowCache.WantedLowHashes.begin(),
                                       lowCache.WantedLowHashes.end());
    std::sort(sortedWanted.begin(), sortedWanted.end());
    PushLe32(rawPayload, static_cast<uint32_t>(sortedWanted.size()));
    for (const uint32_t h : sortedWanted) {
        PushLe32(rawPayload, h);
    }

    std::vector<uint8_t> compPayload;
    const bool useYaz0 = CompressAlbwYaz0Fast(rawPayload, compPayload) &&
                         compPayload.size() < rawPayload.size();
    const std::span<const uint8_t> storedPayload =
        useYaz0 ? std::span<const uint8_t>(compPayload) : std::span<const uint8_t>(rawPayload);
    const uint64_t checksum = Fnv1a64Update(kFnv1a64OffsetBasis, storedPayload);

    std::vector<uint8_t> out;
    out.reserve(kLodCacheHeaderSize + storedPayload.size());
    out.insert(out.end(), kLodCacheMagic.begin(), kLodCacheMagic.end());
    PushLe32(out, kLodCacheVersion);
    PushLe32(out, useYaz0 ? kLodCacheFlagYaz0 : 0U);
    PushLe64(out, fingerprint);
    PushLe64(out, checksum);
    out.insert(out.end(), storedPayload.begin(), storedPayload.end());

    const std::filesystem::path dstPath{std::string(cachePath)};
    if (dstPath.has_parent_path()) {
        std::error_code dirEc;
        std::filesystem::create_directories(dstPath.parent_path(), dirEc);
    }
    const std::filesystem::path tmpPath{std::string(cachePath) + ".tmp"};
    std::FILE* fp = std::fopen(tmpPath.string().c_str(), "wb");
    if (fp == nullptr) {
        return;
    }
    const size_t wrote = std::fwrite(out.data(), 1U, out.size(), fp);
    const int flushOk = std::fflush(fp);
    const int closeOk = std::fclose(fp);
    if (wrote != out.size() || flushOk != 0 || closeOk != 0) {
        std::error_code rmEc;
        std::filesystem::remove(tmpPath, rmEc);
        return;
    }
    // Handle Horizon OS / FAT32 rename EEXIST semantics cleanly.
    std::error_code ec;
    std::filesystem::rename(tmpPath, dstPath, ec);
    if (ec) {
        std::error_code rmEc;
        std::filesystem::remove(dstPath, rmEc);
        ec.clear();
        std::filesystem::rename(tmpPath, dstPath, ec);
        if (ec) {
            std::filesystem::remove(tmpPath, rmEc);
        }
    }
}

void BuildWorldOverworldLodFiles(const StarboardCtr::TitleRomFsReader& reader,
                                 std::string_view worldPrefix,
                                 std::span<const uint8_t> courseRaw,
                                 const std::shared_ptr<SharedLowBchCache>& lowCache,
                                 LodCacheBundle& outBundle) {
    ByamlNode courseRoot;
    if (!ParseByaml(courseRaw, courseRoot)) {
        return;
    }
    const ByamlNode* setArr = courseRoot.Find("SET");
    if (setArr == nullptr || setArr->Type != ByamlType::Array) {
        return;
    }

    struct AreaInfo {
        std::string Name;
        float PosX = 0.0F;
        float PosY = 0.0F;
        float PosZ = 0.0F;
        float MainOffX = 0.0F;
        float MainOffY = 0.0F;
        float MainOffZ = 0.0F;
        float HalfX = 16.0F;
        float HalfZ = 16.0F;
        std::string MainFld;
        std::set<std::string> ExistingLows;
        std::vector<uint8_t> StageByamlRaw;
        uint64_t SzsOffset = 0U;
        uint64_t SzsSize = 0U;
        SarcHeaderInfo SarcHdr{};
        bool HasSarcHdr = false;
    };

    std::vector<AreaInfo> areas;
    areas.reserve(setArr->ArrayItems.size());
    std::unordered_set<std::string> seenMainFlds;

    struct DonorInfo {
        uint32_t Hash = 0U;
        uint32_t ByteLength = 0U;
        uint64_t SzsOffset = 0U;
        uint64_t SzsSize = 0U;
    };
    std::unordered_map<std::string, DonorInfo> donorByLowName;
    std::unordered_map<std::string, DonorInfo> donorByFullName;

    for (const auto& entry : setArr->ArrayItems) {
        const ByamlNode* nmeNode = entry.Find("NME");
        const ByamlNode* posNode = entry.Find("POS");
        if (nmeNode == nullptr || nmeNode->Type != ByamlType::String ||
            posNode == nullptr || posNode->Type != ByamlType::Array ||
            posNode->ArrayItems.size() < 3U) {
            continue;
        }
        AreaInfo info;
        info.Name = nmeNode->StrValue;
        info.PosX = posNode->ArrayItems[0].AsFloat();
        info.PosY = posNode->ArrayItems[1].AsFloat();
        info.PosZ = posNode->ArrayItems[2].AsFloat();
        info.HalfX = (std::lround(info.PosX) % 32L == 0L) ? 32.0F : 16.0F;
        info.HalfZ = (std::lround(info.PosZ) % 32L == 0L) ? 32.0F : 16.0F;

        // Skip Octoball Derby (FieldDark39), which appears before real Lorule
        // FieldDark23 (-112,0,48) in FieldDark_course.byaml and aliases
        // fld_u_28 at (16,0,112) inside Lorule Swamp. Must run BEFORE
        // seenMainFlds so FieldDark23 is preserved.
        if (info.Name == "FieldDark39") {
            continue;
        }

        const std::string stagePath = "/World/Byaml/" + info.Name + "_stage.byaml";
        if (!ReadWholeBaseFile(reader, stagePath, info.StageByamlRaw)) {
            continue;
        }
        ByamlNode stageRoot;
        if (!ParseByaml(info.StageByamlRaw, stageRoot)) {
            continue;
        }
        const ByamlNode* objs = stageRoot.Find("Objs");
        if (objs != nullptr && objs->Type == ByamlType::Array) {
            for (const auto& obj : objs->ArrayItems) {
                const ByamlNode* idNode = obj.Find("ID");
                const ByamlNode* objNme = obj.Find("NME");
                if (idNode == nullptr || idNode->AsInt(-1) != 25 ||
                    objNme == nullptr || objNme->Type != ByamlType::String) {
                    continue;
                }
                const std::string& s = objNme->StrValue;
                if (s.starts_with("fld_")) {
                    if (s.ends_with("_low")) {
                        info.ExistingLows.insert(s);
                    } else if (info.MainFld.empty()) {
                        info.MainFld = s;
                        if (const ByamlNode* srt = obj.Find("SRT");
                            srt != nullptr && srt->Type == ByamlType::Array &&
                            srt->ArrayItems.size() >= 9U) {
                            info.MainOffX = srt->ArrayItems[6].AsFloat();
                            info.MainOffY = srt->ArrayItems[7].AsFloat();
                            info.MainOffZ = srt->ArrayItems[8].AsFloat();
                        }
                    }
                }
            }
        }
        if (!IsStandardHexTerrainName(info.MainFld)) {
            continue;
        }
        if (!seenMainFlds.insert(info.MainFld).second) {
            continue;
        }

        const std::string szsPath = "/Archive/" + info.Name + ".szs";
        if (reader.LocateFile(reader.Context, szsPath, &info.SzsOffset, &info.SzsSize) &&
            info.SzsSize >= 16U) {
            const size_t probeLen = static_cast<size_t>(std::min<uint64_t>(info.SzsSize, kSzsHeaderProbeBytes));
            std::vector<uint8_t> compPrefix(probeLen);
            std::vector<uint8_t> sarcPrefix;
            if (reader.ReadRange(reader.Context, info.SzsOffset, compPrefix) &&
                DecompressAlbwYaz0(compPrefix, sarcPrefix, kSzsHeaderDecompProbeBytes) &&
                ParseSarcHeader(sarcPrefix, info.SarcHdr)) {
                info.HasSarcHdr = true;
                // Record donor offset/size for this area's own full MainFld BCH.
                if (!donorByFullName.contains(info.MainFld)) {
                    const std::string fullBchPath = "World/MapActor/" + info.MainFld + ".bch";
                    const uint32_t fullHash = CalcAlbwSarcHash(fullBchPath, info.SarcHdr.HashKey);
                    for (const auto& node : info.SarcHdr.Nodes) {
                        if (node.Hash == fullHash && node.DataEnd > node.DataStart) {
                            donorByFullName.emplace(
                                info.MainFld,
                                DonorInfo{fullHash, node.DataEnd - node.DataStart, info.SzsOffset, info.SzsSize});
                            break;
                        }
                    }
                }
                // Record donor offsets/sizes for every pure _low BCH already inside this SARC.
                for (const auto& lowName : info.ExistingLows) {
                    if (donorByLowName.contains(lowName)) {
                        continue;
                    }
                    const std::string bchPath = "World/MapActor/" + lowName + ".bch";
                    const uint32_t hash = CalcAlbwSarcHash(bchPath, info.SarcHdr.HashKey);
                    for (const auto& node : info.SarcHdr.Nodes) {
                        if (node.Hash == hash && node.DataEnd > node.DataStart) {
                            donorByLowName.emplace(
                                lowName,
                                DonorInfo{hash, node.DataEnd - node.DataStart, info.SzsOffset, info.SzsSize});
                            break;
                        }
                    }
                }
            }
        }
        areas.push_back(std::move(info));
    }

    // For each non-VR (lowland) area:
    //   - 1-hop (cardinal + diagonal, gap <= 2) non-VR neighbours mount their
    //     full MainFld.bch processed in-place by ClipFieldBchDonorInPlace (into
    //     the area's "<other>_low.bch" slot with dy = -0.015F), upgrading even
    //     hollow vanilla _low.bch slots with zero duplicate actors.
    //   - Viewer's own MainFld.bch has its covered border skirts (> 0.35 units)
    //     clipped in-place to eliminate coplanar cliff/grass z-fighting.
    //   - 2-hop (2 < gap <= 34) non-VR neighbours mount pure _low.bch backdrops
    //     when within kMaxExpandedAreaSarcBytes.
    // High-altitude Death Mountain VR stages (03/05/07) are never injected into
    // lowland stages and keep pure _low.bch neighbours without clipping their
    // own m_sp_vr* skybox/cloud planes.
    size_t patchedStageCount = 0U;
    size_t injectedTotal = 0U;
    uint32_t peakUncompBytes = 0U;
    for (size_t i = 0U; i < areas.size(); ++i) {
        const AreaInfo& self = areas[i];
        if (!self.HasSarcHdr) {
            continue;
        }
        const bool selfIsVr = IsHighAltitudeVrTerrain(self.MainFld);
        struct Candidate {
            uint8_t Priority = 2U; // 0 = 1-hop cardinal, 1 = 1-hop diagonal, 2 = 2-hop
            float DistSq = 0.0F;
            AlbwLowNeighbourInjection Inj;
            ExtraSarcEntrySpec SarcSpec;
        };
        std::vector<Candidate> candidates;
        const float selfWorldX = self.PosX + self.MainOffX;
        const float selfWorldY = self.PosY + self.MainOffY;
        const float selfWorldZ = self.PosZ + self.MainOffZ;
        for (size_t j = 0U; j < areas.size(); ++j) {
            if (i == j) {
                continue;
            }
            const AreaInfo& other = areas[j];
            if (other.MainFld == self.MainFld) {
                continue;
            }
            // Skip elevated/offset mountain stages whose main mesh carries a
            // non-zero SRT offset (FieldLight4 / FieldDark4 Death Mountain,
            // MainOff=[128,0,32]).
            if (std::fabs(other.MainOffX) > 0.5F ||
                std::fabs(other.MainOffY) > 0.5F ||
                std::fabs(other.MainOffZ) > 0.5F) {
                continue;
            }
            const bool otherIsVr = IsHighAltitudeVrTerrain(other.MainFld);
            // Never inject Death Mountain VR skybox/cloud stages (03/05/07).
            if (otherIsVr) {
                continue;
            }
            const float otherWorldX = other.PosX + other.MainOffX;
            const float otherWorldY = other.PosY + other.MainOffY;
            const float otherWorldZ = other.PosZ + other.MainOffZ;
            const float dx = otherWorldX - selfWorldX;
            const float dy = otherWorldY - selfWorldY;
            const float dz = otherWorldZ - selfWorldZ;
            const float gapX = std::fabs(dx) - (self.HalfX + other.HalfX);
            const float gapZ = std::fabs(dz) - (self.HalfZ + other.HalfZ);
            // Cover 1-hop (gap <= 2) and 2-hop (gap <= 34) neighbours.
            if (gapX > kMaxTwoHopGapUnits || gapZ > kMaxTwoHopGapUnits) {
                continue;
            }
            // Skip duplicate or degenerate same-position aliases.
            if (dx * dx + dz * dz < 16.0F) {
                continue;
            }
            const bool isOneHop = (gapX <= kMaxOneHopGapUnits && gapZ <= kMaxOneHopGapUnits);
            // Drop unreachable 2-hop neighbours on non-VR lowlands (every 2-hop
            // tile starts >= 32 u outside the viewer cell, outside 0.70x 16:9).
            if (!selfIsVr && !isOneHop) {
                continue;
            }
            const bool isCardinal =
                isOneHop && (gapX < -kMaxOneHopGapUnits || gapZ < -kMaxOneHopGapUnits);
            const std::string lowName = other.MainFld + "_low";
            const uint32_t targetLowHash =
                CalcAlbwSarcHash("World/MapActor/" + lowName + ".bch", self.SarcHdr.HashKey);
            // Stage coordinates are relative to self.Pos (not self.Pos + MainOff).
            const float stageRelX = otherWorldX - self.PosX;
            const float stageRelY = otherWorldY - self.PosY;
            const float stageRelZ = otherWorldZ - self.PosZ;

            if (isOneHop && !selfIsVr) {
                // For the 4 northern Castle viewers (FieldLight11/12, FieldDark11/12,
                // where Hyrule/Lorule Castle sits due south at dz > 32 u), mount
                // clamped fld_*_1B_low instead of the full castle superstructure so
                // walls/roofs never block Link's sightline while self moat covers
                // 99.2-99.7% of the walkable south view. West/East/South viewers keep
                // the full intact castle with skirt clamping only.
                const bool isNorthCastleViewer =
                    (other.MainFld == "fld_o_1B" || other.MainFld == "fld_u_1B") && dz > 32.0F;
                if (isNorthCastleViewer) {
                    const auto lowIt = donorByLowName.find(lowName);
                    if (lowIt != donorByLowName.end()) {
                        const DonorInfo& lowDonor = lowIt->second;
                        Candidate cand{};
                        cand.Priority = isCardinal ? 0U : 1U;
                        cand.DistSq = dx * dx + dz * dz;
                        cand.Inj = AlbwLowNeighbourInjection{
                            lowName, stageRelX, stageRelY + kDonorAntiZFightDy, stageRelZ};
                        cand.SarcSpec = ExtraSarcEntrySpec{
                            targetLowHash, lowDonor.Hash, lowDonor.ByteLength,
                            kExtraFlagClipDonorFull, lowDonor.SzsOffset, lowDonor.SzsSize,
                            other.HalfX, other.HalfZ, dx, dy, dz};
                        candidates.push_back(std::move(cand));
                        continue;
                    }
                }
                const auto fullIt = donorByFullName.find(other.MainFld);
                if (fullIt != donorByFullName.end()) {
                    const DonorInfo& fullDonor = fullIt->second;
                    Candidate cand{};
                    cand.Priority = isCardinal ? 0U : 1U;
                    cand.DistSq = dx * dx + dz * dz;
                    cand.Inj = AlbwLowNeighbourInjection{
                        lowName, stageRelX, stageRelY + kDonorAntiZFightDy, stageRelZ};
                    cand.SarcSpec = ExtraSarcEntrySpec{
                        targetLowHash, fullDonor.Hash, fullDonor.ByteLength,
                        kExtraFlagClipDonorFull, fullDonor.SzsOffset, fullDonor.SzsSize,
                        other.HalfX, other.HalfZ, dx, dy, dz};
                    candidates.push_back(std::move(cand));
                    continue;
                }
            }

            // 2-hop neighbour (or VR viewer / fallback): keep pure _low.bch.
            if (self.ExistingLows.contains(lowName)) {
                continue;
            }
            const auto lowIt = donorByLowName.find(lowName);
            if (lowIt == donorByLowName.end()) {
                continue;
            }
            const DonorInfo& lowDonor = lowIt->second;
            Candidate cand{};
            cand.Priority = isCardinal ? 0U : (isOneHop ? 1U : 2U);
            cand.DistSq = dx * dx + dz * dz;
            cand.Inj = AlbwLowNeighbourInjection{lowName, stageRelX, stageRelY, stageRelZ};
            cand.SarcSpec = ExtraSarcEntrySpec{
                targetLowHash, lowDonor.Hash, lowDonor.ByteLength, 0U,
                lowDonor.SzsOffset, lowDonor.SzsSize, other.HalfX, other.HalfZ, dx, dy, dz};
            candidates.push_back(std::move(cand));
        }
        if (candidates.empty()) {
            continue;
        }
        std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
            if (a.Priority != b.Priority) {
                return a.Priority < b.Priority;
            }
            return a.DistSq < b.DistSq;
        });

        std::vector<AlbwLowNeighbourInjection> chosenInj;
        std::vector<ExtraSarcEntrySpec> chosenSarc;
        bool hasClippedOneHop = false;
        uint32_t acceptedSarcUncomp = ComputeMergedSarcUncompressedSize(self.SarcHdr, chosenSarc);
        for (const auto& cand : candidates) {
            std::vector<ExtraSarcEntrySpec> trial = chosenSarc;
            trial.push_back(cand.SarcSpec);
            const uint32_t trialUncomp = ComputeMergedSarcUncompressedSize(self.SarcHdr, trial);
            if (trialUncomp <= kMaxExpandedAreaSarcBytes) {
                chosenInj.push_back(cand.Inj);
                chosenSarc = std::move(trial);
                acceptedSarcUncomp = trialUncomp;
                if ((cand.SarcSpec.Flags & kExtraFlagClipDonorFull) != 0U) {
                    hasClippedOneHop = true;
                }
                lowCache->WantedLowHashes.insert(cand.SarcSpec.SourceHash);
            }
        }
        if (chosenSarc.empty()) {
            continue;
        }
        peakUncompBytes = std::max(peakUncompBytes, acceptedSarcUncomp);

        std::vector<uint8_t> patchedByaml;
        if (!PatchAlbwStageByamlAddLowNeighbours(self.StageByamlRaw, chosenInj, patchedByaml)) {
            continue;
        }
        outBundle.StaticFiles.push_back(
            {"/World/Byaml/" + self.Name + "_stage.byaml", std::move(patchedByaml)});

        const uint32_t selfMainBchHash =
            CalcAlbwSarcHash("World/MapActor/" + self.MainFld + ".bch", self.SarcHdr.HashKey);
        (void)hasClippedOneHop;
        uint32_t coveredSidesMask = 0U;
        if (!selfIsVr) {
            struct Interval {
                float Lo = 0.0F;
                float Hi = 0.0F;
            };
            std::vector<Interval> westSpans;
            std::vector<Interval> eastSpans;
            std::vector<Interval> northSpans;
            std::vector<Interval> southSpans;
            for (const auto& spec : chosenSarc) {
                if ((spec.Flags & kExtraFlagClipDonorFull) == 0U) {
                    continue;
                }
                const float dMinX = spec.RelX - spec.DonorHalfX;
                const float dMaxX = spec.RelX + spec.DonorHalfX;
                const float dMinZ = spec.RelZ - spec.DonorHalfZ;
                const float dMaxZ = spec.RelZ + spec.DonorHalfZ;
                const float zLo = std::max(-self.HalfZ, dMinZ);
                const float zHi = std::min(self.HalfZ, dMaxZ);
                if (zHi - zLo > 1.0F) {
                    if (dMaxX >= -self.HalfX - 1.0F && dMinX < -self.HalfX - 1.0F) {
                        westSpans.push_back({zLo, zHi});
                    }
                    if (dMinX <= self.HalfX + 1.0F && dMaxX > self.HalfX + 1.0F) {
                        eastSpans.push_back({zLo, zHi});
                    }
                }
                const float xLo = std::max(-self.HalfX, dMinX);
                const float xHi = std::min(self.HalfX, dMaxX);
                if (xHi - xLo > 1.0F) {
                    if (dMaxZ >= -self.HalfZ - 1.0F && dMinZ < -self.HalfZ - 1.0F) {
                        northSpans.push_back({xLo, xHi});
                    }
                    if (dMinZ <= self.HalfZ + 1.0F && dMaxZ > self.HalfZ + 1.0F) {
                        southSpans.push_back({xLo, xHi});
                    }
                }
            }
            const auto coversFullSpan = [](std::vector<Interval>& spans, float half) noexcept -> bool {
                if (spans.empty()) {
                    return false;
                }
                std::sort(spans.begin(), spans.end(),
                          [](const Interval& a, const Interval& b) { return a.Lo < b.Lo; });
                float reach = -half;
                for (const auto& iv : spans) {
                    if (iv.Lo > reach + 0.5F) {
                        return false;
                    }
                    reach = std::max(reach, iv.Hi);
                }
                return reach >= half - 0.5F;
            };
            if (coversFullSpan(westSpans, self.HalfZ)) {
                coveredSidesMask |= AlbwBchSelfSkirtClipParams::kCoveredSideWest;
            }
            if (coversFullSpan(eastSpans, self.HalfZ)) {
                coveredSidesMask |= AlbwBchSelfSkirtClipParams::kCoveredSideEast;
            }
            if (coversFullSpan(northSpans, self.HalfX)) {
                coveredSidesMask |= AlbwBchSelfSkirtClipParams::kCoveredSideNorth;
            }
            if (coversFullSpan(southSpans, self.HalfX)) {
                coveredSidesMask |= AlbwBchSelfSkirtClipParams::kCoveredSideSouth;
            }
        }
        const uint32_t selfFlags = coveredSidesMask;
        const uint64_t expectedVirtualSize = CalcAlbwYaz0StoreSize(acceptedSarcUncomp);
        outBundle.LazySzsFiles.push_back({
            "/Archive/" + self.Name + ".szs",
            expectedVirtualSize,
            self.SzsOffset,
            self.SzsSize,
            selfMainBchHash,
            selfFlags,
            self.HalfX,
            self.HalfZ,
            std::move(chosenSarc),
        });

        ++patchedStageCount;
        injectedTotal += outBundle.LazySzsFiles.back().Extras.size();
    }
    if (patchedStageCount > 0U) {
        std::fprintf(stderr,
                     "ALBW_OVERWORLD_LOD world=%.*s patched_areas=%zu injected_low_models=%zu peak_sarc_kib=%u\n",
                     static_cast<int>(worldPrefix.size()), worldPrefix.data(),
                     patchedStageCount, injectedTotal,
                     peakUncompBytes / 1024U);
    }
}

} // namespace

uint32_t CalcAlbwSarcHash(std::string_view name, uint32_t key) noexcept {
    uint32_t h = 0U;
    for (const unsigned char ch : name) {
        h = h * key + static_cast<uint32_t>(ch);
    }
    return h;
}

uint64_t CalcAlbwYaz0StoreSize(uint64_t uncompSize) noexcept {
    return 16ULL + uncompSize + ((uncompSize + 7ULL) / 8ULL);
}

uint64_t CalcAlbwYaz0CompressedBudgetSize(uint64_t origSzsSize,
                                          uint64_t extraRawBytes,
                                          uint64_t newUncompSize) noexcept {
    const uint64_t storeCap = CalcAlbwYaz0StoreSize(newUncompSize);
    const uint64_t scaledOrig = (origSzsSize * 135ULL) / 100ULL;
    const uint64_t scaledExtra = (extraRawBytes * 85ULL) / 100ULL;
    const uint64_t budget = ((scaledOrig + scaledExtra + 65536ULL) + 15ULL) & ~15ULL;
    return std::min(storeCap, budget);
}

bool DecompressAlbwYaz0(std::span<const uint8_t> input,
                        std::vector<uint8_t>& outBytes,
                        size_t maxOutBytes) {
    outBytes.clear();
    if (input.size() < 16U || std::memcmp(input.data(), "Yaz0", 4U) != 0) {
        const size_t n = std::min(input.size(), maxOutBytes);
        outBytes.assign(input.begin(), input.begin() + static_cast<ptrdiff_t>(n));
        return true;
    }
    const uint32_t uncompSize = ReadBe32(input, 4U);
    if (uncompSize > (32U << 20)) {
        return false;
    }
    const size_t targetSize = std::min<size_t>(uncompSize, maxOutBytes);
    outBytes.resize(targetSize);
    size_t src = 16U;
    size_t dst = 0U;
    uint8_t code = 0U;
    int validBits = 0;
    while (dst < targetSize && src < input.size()) {
        if (validBits == 0) {
            code = input[src++];
            validBits = 8;
        }
        if ((code & 0x80U) != 0U) {
            if (src >= input.size()) break;
            outBytes[dst++] = input[src++];
        } else {
            if (src + 1U >= input.size()) break;
            const uint8_t b1 = input[src++];
            const uint8_t b2 = input[src++];
            const size_t dist = ((static_cast<size_t>(b1 & 0x0FU) << 8U) | b2) + 1U;
            size_t len = static_cast<size_t>(b1 >> 4U);
            if (len == 0U) {
                if (src >= input.size()) break;
                len = static_cast<size_t>(input[src++]) + 0x12U;
            } else {
                len += 2U;
            }
            if (dist > dst) {
                return false;
            }
            size_t copySrc = dst - dist;
            for (size_t k = 0U; k < len && dst < targetSize; ++k) {
                outBytes[dst++] = outBytes[copySrc++];
            }
        }
        code = static_cast<uint8_t>(code << 1U);
        --validBits;
    }
    if (dst < targetSize) {
        outBytes.resize(dst);
    }
    return dst == targetSize || maxOutBytes < uncompSize;
}

void EncodeAlbwYaz0Store(std::span<const uint8_t> raw, std::vector<uint8_t>& outBytes) {
    const uint64_t totalSize = CalcAlbwYaz0StoreSize(raw.size());
    outBytes.resize(static_cast<size_t>(totalSize));
    uint8_t* dst = outBytes.data();
    dst[0] = 'Y';
    dst[1] = 'a';
    dst[2] = 'z';
    dst[3] = '0';
    const uint32_t sz = static_cast<uint32_t>(raw.size());
    dst[4] = static_cast<uint8_t>((sz >> 24U) & 0xFFU);
    dst[5] = static_cast<uint8_t>((sz >> 16U) & 0xFFU);
    dst[6] = static_cast<uint8_t>((sz >> 8U) & 0xFFU);
    dst[7] = static_cast<uint8_t>(sz & 0xFFU);
    std::memset(dst + 8U, 0, 8U);
    dst += 16U;

    const uint8_t* src = raw.data();
    size_t rem = raw.size();
    while (rem >= 8U) {
        *dst++ = 0xFFU;
        std::memcpy(dst, src, 8U);
        dst += 8U;
        src += 8U;
        rem -= 8U;
    }
    if (rem > 0U) {
        *dst++ = 0xFFU;
        std::memcpy(dst, src, rem);
    }
}

namespace {

void RunHashYaz0Pass(std::span<const uint8_t> raw, std::vector<uint8_t>& outBytes,
                     size_t maxProbes) {
    const size_t n = raw.size();
    outBytes.clear();
    outBytes.reserve(16U + (n * 3U) / 4U);
    outBytes.push_back('Y');
    outBytes.push_back('a');
    outBytes.push_back('z');
    outBytes.push_back('0');
    const uint32_t sz = static_cast<uint32_t>(n);
    outBytes.push_back(static_cast<uint8_t>((sz >> 24U) & 0xFFU));
    outBytes.push_back(static_cast<uint8_t>((sz >> 16U) & 0xFFU));
    outBytes.push_back(static_cast<uint8_t>((sz >> 8U) & 0xFFU));
    outBytes.push_back(static_cast<uint8_t>(sz & 0xFFU));
    for (int i = 0; i < 8; ++i) {
        outBytes.push_back(0U);
    }

    constexpr size_t kHashBits = 13U;
    constexpr size_t kHashSize = 1U << kHashBits;
    constexpr size_t kHashMask = kHashSize - 1U;
    constexpr size_t kWindow = 4096U;
    constexpr size_t kMaxMatch = 273U; // 0xFF + 0x12

    auto hash3 = [&](size_t p) noexcept -> size_t {
        const uint32_t v = (static_cast<uint32_t>(raw[p]) << 16U) |
                           (static_cast<uint32_t>(raw[p + 1U]) << 8U) |
                           static_cast<uint32_t>(raw[p + 2U]);
        return ((v * 2654435761U) >> (32U - kHashBits)) & kHashMask;
    };

    std::vector<int32_t> head(kHashSize, -1);
    std::vector<int32_t> prev;
    if (maxProbes > 1U) {
        prev.assign(kWindow, -1);
    }

    const uint8_t* const base = raw.data();
    size_t pos = 0U;
    size_t flagIdx = 0U;
    uint8_t flagBit = 0U;

    while (pos < n) {
        if (flagBit == 0U) {
            flagIdx = outBytes.size();
            outBytes.push_back(0U);
            flagBit = 0x80U;
        }
        size_t bestLen = 0U;
        size_t bestDist = 0U;
        if (pos + 3U <= n) {
            const size_t h = hash3(pos);
            int32_t cand = head[h];
            head[h] = static_cast<int32_t>(pos);
            if (maxProbes > 1U) {
                prev[pos & (kWindow - 1U)] = cand;
            }
            const size_t maxLen = std::min(kMaxMatch, n - pos);
            size_t probes = 0U;
            while (cand >= 0 && probes < maxProbes) {
                const size_t dist = pos - static_cast<size_t>(cand);
                if (dist == 0U || dist > kWindow) {
                    break;
                }
                const uint8_t* cPtr = base + cand;
                const uint8_t* pPtr = base + pos;
                if (cPtr[0] == pPtr[0] && cPtr[1] == pPtr[1] && cPtr[2] == pPtr[2]) {
                    size_t len = 3U;
                    while (len < maxLen && cPtr[len] == pPtr[len]) {
                        ++len;
                    }
                    if (len > bestLen) {
                        bestLen = len;
                        bestDist = dist;
                        if (len == maxLen) {
                            break;
                        }
                    }
                }
                if (maxProbes <= 1U) {
                    break;
                }
                cand = prev[static_cast<size_t>(cand) & (kWindow - 1U)];
                ++probes;
            }
        }
        if (bestLen >= 3U) {
            const uint32_t d = static_cast<uint32_t>(bestDist - 1U);
            if (bestLen >= 18U) {
                outBytes.push_back(static_cast<uint8_t>((d >> 8U) & 0x0FU));
                outBytes.push_back(static_cast<uint8_t>(d & 0xFFU));
                outBytes.push_back(static_cast<uint8_t>(bestLen - 0x12U));
            } else {
                outBytes.push_back(static_cast<uint8_t>(((bestLen - 2U) << 4U) | ((d >> 8U) & 0x0FU)));
                outBytes.push_back(static_cast<uint8_t>(d & 0xFFU));
            }
            if (maxProbes > 1U) {
                const size_t endSkip = std::min(pos + bestLen, n >= 3U ? n - 2U : 0U);
                for (size_t k = pos + 1U; k < endSkip; ++k) {
                    const size_t hk = hash3(k);
                    prev[k & (kWindow - 1U)] = head[hk];
                    head[hk] = static_cast<int32_t>(k);
                }
            }
            pos += bestLen;
        } else {
            outBytes[flagIdx] |= flagBit;
            outBytes.push_back(base[pos]);
            ++pos;
        }
        flagBit >>= 1U;
    }
}

} // namespace

bool CompressAlbwYaz0Fast(std::span<const uint8_t> raw,
                          std::vector<uint8_t>& outBytes,
                          uint64_t maxBudgetBytes) {
    RunHashYaz0Pass(raw, outBytes, 1U);
    if (maxBudgetBytes != 0U && outBytes.size() > maxBudgetBytes) {
        RunHashYaz0Pass(raw, outBytes, 8U);
        if (outBytes.size() > maxBudgetBytes) {
            EncodeAlbwYaz0Store(raw, outBytes);
            return outBytes.size() <= maxBudgetBytes;
        }
    }
    return true;
}

float AlbwViewerGroundGrid::EstimateBorderGroundY(float donorMinX, float donorMaxX,
                                                  float donorMinZ, float donorMaxZ) const {
    if (GridW <= 0 || GridH <= 0 || MaxY.empty()) {
        return SouthEdgeGroundY;
    }
    const int minIx = std::max(0, static_cast<int>(std::floor(donorMinX - 3.0F + HalfX)));
    const int maxIx = std::min(GridW - 1, static_cast<int>(std::floor(donorMaxX + 3.0F + HalfX)));
    const int minIz = std::max(0, static_cast<int>(std::floor(donorMinZ - 3.0F + HalfZ)));
    const int maxIz = std::min(GridH - 1, static_cast<int>(std::floor(donorMaxZ + 3.0F + HalfZ)));
    std::vector<float> vals;
    vals.reserve(128U);
    for (int iz = minIz; iz <= maxIz; ++iz) {
        const float cz = static_cast<float>(iz) - HalfZ + 0.5F;
        if (cz < donorMinZ - 3.0F || cz > donorMaxZ + 3.0F) {
            continue;
        }
        const size_t rowBase = static_cast<size_t>(iz) * static_cast<size_t>(GridW);
        for (int ix = minIx; ix <= maxIx; ++ix) {
            const float cx = static_cast<float>(ix) - HalfX + 0.5F;
            if (cx < donorMinX - 3.0F || cx > donorMaxX + 3.0F) {
                continue;
            }
            const float y = MaxY[rowBase + static_cast<size_t>(ix)];
            if (y > -1.0e8F) {
                vals.push_back(y);
            }
        }
    }
    return vals.empty() ? SouthEdgeGroundY : SurfaceMedianHeight(vals);
}

bool BuildAlbwViewerGroundGrid(std::span<const uint8_t> mainBchBytes,
                               float selfHalfX, float selfHalfZ,
                               AlbwViewerGroundGrid& outGrid) {
    outGrid = {};
    outGrid.HalfX = selfHalfX;
    outGrid.HalfZ = selfHalfZ;
    outGrid.GridW = std::max(1, static_cast<int>(std::lround(selfHalfX * 2.0F)));
    outGrid.GridH = std::max(1, static_cast<int>(std::lround(selfHalfZ * 2.0F)));
    outGrid.MaxY.assign(static_cast<size_t>(outGrid.GridW) * static_cast<size_t>(outGrid.GridH),
                        -1.0e9F);

    BchView view;
    if (!view.Parse(mainBchBytes)) {
        return false;
    }
    uint32_t modelsPtr = 0U;
    if (!view.ResolvePtr(view.ContentsOff, modelsPtr)) {
        return false;
    }
    const uint32_t modelCount = ReadLe32(mainBchBytes, view.ContentsOff + 4U);
    if (modelCount == 0U ||
        static_cast<uint64_t>(modelsPtr) + static_cast<uint64_t>(modelCount) * 4ULL >
            mainBchBytes.size()) {
        return false;
    }

    std::vector<std::string_view> matNames;
    for (uint32_t mIdx = 0U; mIdx < modelCount; ++mIdx) {
        uint32_t mo = 0U;
        if (!view.ResolvePtr(modelsPtr + mIdx * 4U, mo) ||
            static_cast<uint64_t>(mo) + 0x90ULL > mainBchBytes.size()) {
            return false;
        }
        uint32_t o = mo + 52U;
        uint32_t matTree = 0U;
        const uint32_t matc = ReadLe32(mainBchBytes, o + 4U);
        (void)view.ResolvePtr(o + 8U, matTree);
        o += 12U;
        uint32_t meshp = 0U;
        (void)view.ResolvePtr(o, meshp);
        const uint32_t meshc = ReadLe32(mainBchBytes, o + 4U);
        o += 8U + 32U;
        uint32_t cullp = 0U;
        uint32_t cullc = 0U;
        if (view.BackwardCompat > 6U) {
            (void)view.ResolvePtr(o, cullp);
            cullc = ReadLe32(mainBchBytes, o + 4U);
        }
        view.ReadPatriciaNames(matTree, matc, matNames);

        for (uint32_t mi = 0U; mi < meshc && mi < cullc; ++mi) {
            const uint32_t eo = meshp + mi * 0x38U;
            if (static_cast<uint64_t>(eo) + 0x38ULL > mainBchBytes.size()) {
                break;
            }
            const uint16_t matIdx = ReadLe16(mainBchBytes, eo);
            const std::string_view matName = (matIdx < matNames.size()) ? matNames[matIdx] : std::string_view{};
            if (IsSoftGroundMaterial(matName)) {
                continue;
            }
            uint32_t encp = 0U;
            (void)view.ResolvePtr(eo + 8U, encp);
            const uint32_t encw = ReadLe32(mainBchBytes, eo + 12U);
            BchMeshVertexLayout vl{};
            if (!DecodeBchMeshEnc(view, encp, encw, vl)) {
                continue;
            }
            const uint32_t co = cullp + mi * 28U;
            if (static_cast<uint64_t>(co) + 28ULL > mainBchBytes.size()) {
                break;
            }
            uint32_t p3 = 0U;
            (void)view.ResolvePtr(co + 16U, p3);
            const uint32_t c3 = ReadLe32(mainBchBytes, co + 20U);
            if (p3 == 0U || static_cast<uint64_t>(p3) + static_cast<uint64_t>(c3) * 8ULL >
                                mainBchBytes.size()) {
                continue;
            }
            for (uint32_t j = 0U; j < c3; ++j) {
                bool isU16 = false;
                uint32_t idxOff = 0U;
                if (!view.ResolvePtr(p3 + j * 8U, idxOff, &isU16)) {
                    continue;
                }
                const uint32_t cnt = ReadLe32(mainBchBytes, p3 + j * 8U + 4U);
                const uint32_t elemSz = isU16 ? 2U : 1U;
                if (static_cast<uint64_t>(idxOff) + static_cast<uint64_t>(cnt) * elemSz >
                    mainBchBytes.size()) {
                    continue;
                }
                const uint32_t numTris = cnt / 3U;
                for (uint32_t t = 0U; t < numTris; ++t) {
                    uint16_t i0 = 0U, i1 = 0U, i2 = 0U;
                    if (isU16) {
                        const size_t base = idxOff + static_cast<size_t>(t) * 6U;
                        i0 = ReadLe16(mainBchBytes, base);
                        i1 = ReadLe16(mainBchBytes, base + 2U);
                        i2 = ReadLe16(mainBchBytes, base + 4U);
                    } else {
                        const size_t base = idxOff + static_cast<size_t>(t) * 3U;
                        i0 = mainBchBytes[base];
                        i1 = mainBchBytes[base + 1U];
                        i2 = mainBchBytes[base + 2U];
                    }
                    float x0 = 0.0F, y0 = 0.0F, z0 = 0.0F;
                    float x1 = 0.0F, y1 = 0.0F, z1 = 0.0F;
                    float x2 = 0.0F, y2 = 0.0F, z2 = 0.0F;
                    if (!ReadBchVertexPos(mainBchBytes, vl, i0, x0, y0, z0) ||
                        !ReadBchVertexPos(mainBchBytes, vl, i1, x1, y1, z1) ||
                        !ReadBchVertexPos(mainBchBytes, vl, i2, x2, y2, z2)) {
                        continue;
                    }
                    const float cx = (x0 + x1 + x2) * (1.0F / 3.0F);
                    const float cy = (y0 + y1 + y2) * (1.0F / 3.0F);
                    const float cz = (z0 + z1 + z2) * (1.0F / 3.0F);
                    if (std::fabs(cx) <= selfHalfX && std::fabs(cz) <= selfHalfZ) {
                        const int ix = std::clamp(static_cast<int>(std::floor(cx + selfHalfX)),
                                                  0, outGrid.GridW - 1);
                        const int iz = std::clamp(static_cast<int>(std::floor(cz + selfHalfZ)),
                                                  0, outGrid.GridH - 1);
                        float& cell = outGrid.MaxY[static_cast<size_t>(iz) *
                                                       static_cast<size_t>(outGrid.GridW) +
                                                   static_cast<size_t>(ix)];
                        if (cy > cell) {
                            cell = cy;
                        }
                    }
                }
            }
        }
    }

    std::vector<float> southVals;
    southVals.reserve(192U);
    const int southMinIz = std::max(0, static_cast<int>(std::floor(selfHalfZ * 2.0F - 3.0F)));
    for (int iz = southMinIz; iz < outGrid.GridH; ++iz) {
        const size_t rowBase = static_cast<size_t>(iz) * static_cast<size_t>(outGrid.GridW);
        for (int ix = 0; ix < outGrid.GridW; ++ix) {
            const float y = outGrid.MaxY[rowBase + static_cast<size_t>(ix)];
            if (y > -1.0e8F) {
                southVals.push_back(y);
            }
        }
    }
    outGrid.SouthEdgeGroundY = SurfaceMedianHeight(southVals);
    return true;
}

bool ClipFieldBchDonorInPlace(std::span<uint8_t> bch,
                              const AlbwBchDonorClipParams& params,
                              AlbwBchClipStats* outStats) {
    if (outStats != nullptr) {
        *outStats = {};
    }
    BchView view;
    if (!view.Parse(bch)) {
        return false;
    }
    uint32_t modelsPtr = 0U;
    if (!view.ResolvePtr(view.ContentsOff, modelsPtr)) {
        return false;
    }
    const uint32_t modelCount = ReadLe32(bch, view.ContentsOff + 4U);
    if (modelCount == 0U ||
        static_cast<uint64_t>(modelsPtr) + static_cast<uint64_t>(modelCount) * 4ULL > bch.size()) {
        return false;
    }

    // Asymmetric viewer-cell keep box transformed into donor-local coordinates.
    const float keepMinX = -params.ViewerHalfX - params.BandSide - params.RelX;
    const float keepMaxX = params.ViewerHalfX + params.BandSide - params.RelX;
    const float keepMinZ = -params.ViewerHalfZ - params.BandNorth - params.RelZ;
    const float keepMaxZ = params.ViewerHalfZ + params.BandSouth - params.RelZ;

    struct BBox {
        bool Empty = true;
        float MinX = 0.0F;
        float MinY = 0.0F;
        float MinZ = 0.0F;
        float MaxX = 0.0F;
        float MaxY = 0.0F;
        float MaxZ = 0.0F;

        void Expand(float x, float y, float z) noexcept {
            if (Empty) {
                Empty = false;
                MinX = MaxX = x;
                MinY = MaxY = y;
                MinZ = MaxZ = z;
            } else {
                MinX = std::min(MinX, x);
                MinY = std::min(MinY, y);
                MinZ = std::min(MinZ, z);
                MaxX = std::max(MaxX, x);
                MaxY = std::max(MaxY, y);
                MaxZ = std::max(MaxZ, z);
            }
        }
        void Union(const BBox& o) noexcept {
            if (o.Empty) return;
            if (Empty) {
                *this = o;
            } else {
                MinX = std::min(MinX, o.MinX);
                MinY = std::min(MinY, o.MinY);
                MinZ = std::min(MinZ, o.MinZ);
                MaxX = std::max(MaxX, o.MaxX);
                MaxY = std::max(MaxY, o.MaxY);
                MaxZ = std::max(MaxZ, o.MaxZ);
            }
        }
    };

    const auto aabbOverlapsKeepBox = [&](float cx, float cz, float hx, float hz) noexcept -> bool {
        return !(cx + hx < keepMinX || cx - hx > keepMaxX ||
                 cz + hz < keepMinZ || cz - hz > keepMaxZ);
    };
    const auto isVertOutsideDonor = [&](float x, float z) noexcept -> bool {
        return std::fabs(x) > params.DonorHalfX + 0.01F ||
               std::fabs(z) > params.DonorHalfZ + 0.01F;
    };

    AlbwBchClipStats stats{};
    std::vector<std::string_view> matNames;
    std::vector<BBox> chunkBoxes;
    std::vector<BBox> origChunkBoxes;
    std::vector<uint8_t> chunkInKeepBox;
    std::vector<uint32_t> chunkKeptCounts;
    std::vector<BBox> nodeBoxes;
    std::vector<uint32_t> nodeTotalMeshes;
    std::vector<uint32_t> nodeLiveMeshes;
    std::vector<uint16_t> vertsToClamp;

    for (uint32_t mIdx = 0U; mIdx < modelCount; ++mIdx) {
        uint32_t mo = 0U;
        if (!view.ResolvePtr(modelsPtr + mIdx * 4U, mo) ||
            static_cast<uint64_t>(mo) + 0x90ULL > bch.size()) {
            return false;
        }
        uint32_t o = mo + 52U;
        uint32_t matTree = 0U;
        const uint32_t matc = ReadLe32(bch, o + 4U);
        (void)view.ResolvePtr(o + 8U, matTree);
        o += 12U;

        uint32_t meshp = 0U;
        (void)view.ResolvePtr(o, meshp);
        const uint32_t meshc = ReadLe32(bch, o + 4U);
        o += 8U;
        o += 32U; // layers[8]

        uint32_t cullp = 0U;
        uint32_t cullc = 0U;
        if (view.BackwardCompat > 6U) {
            (void)view.ResolvePtr(o, cullp);
            cullc = ReadLe32(bch, o + 4U);
            o += 8U;
        }
        o += 12U; // skeleton dict

        uint32_t visp = 0U;
        const bool hasVis = view.ResolvePtr(o, visp);
        const uint32_t visc = ReadLe32(bch, o + 4U);
        o += 8U;
        o += 4U; // model name ptr
        const uint32_t nodec = ReadLe32(bch, o);

        view.ReadPatriciaNames(matTree, matc, matNames);
        nodeTotalMeshes.assign(nodec, 0U);
        nodeLiveMeshes.assign(nodec, 0U);

        for (uint32_t mi = 0U; mi < meshc; ++mi) {
            const uint32_t eo = meshp + mi * 0x38U;
            if (static_cast<uint64_t>(eo) + 0x38ULL > bch.size()) {
                return false;
            }
            ++stats.MeshCount;
            const uint16_t matIdx = ReadLe16(bch, eo);
            const uint16_t nodeIdx = ReadLe16(bch, eo + 4U);
            const std::string_view matName = (matIdx < matNames.size()) ? matNames[matIdx] : std::string_view{};
            if (nodeIdx < nodec) {
                ++nodeTotalMeshes[nodeIdx];
            }

            if (mi >= cullc || cullp == 0U ||
                static_cast<uint64_t>(cullp) + static_cast<uint64_t>(mi + 1U) * 28ULL > bch.size()) {
                if (nodeIdx < nodec) {
                    ++nodeLiveMeshes[nodeIdx];
                }
                continue;
            }

            uint32_t encp = 0U;
            (void)view.ResolvePtr(eo + 8U, encp);
            const uint32_t encw = ReadLe32(bch, eo + 12U);
            uint32_t smp = 0U;
            (void)view.ResolvePtr(eo + 16U, smp);
            const uint32_t smc = ReadLe32(bch, eo + 20U);

            const uint32_t co = cullp + mi * 28U;
            uint32_t p1 = 0U;
            uint32_t p2 = 0U;
            uint32_t p3 = 0U;
            (void)view.ResolvePtr(co, p1);
            const uint32_t c1 = ReadLe32(bch, co + 4U);
            (void)view.ResolvePtr(co + 8U, p2);
            const uint32_t c2 = ReadLe32(bch, co + 12U);
            (void)view.ResolvePtr(co + 16U, p3);
            const uint32_t c3 = ReadLe32(bch, co + 20U);
            if (c3 == 0U || p3 == 0U ||
                static_cast<uint64_t>(p3) + static_cast<uint64_t>(c3) * 8ULL > bch.size()) {
                if (!(params.SkipShadowMaterials && IsDonorShadowMaterial(matName)) && nodeIdx < nodec) {
                    ++nodeLiveMeshes[nodeIdx];
                }
                continue;
            }

            const bool hasBvh =
                c1 > 0U && c1 == c2 && p1 != 0U && p2 != 0U &&
                static_cast<uint64_t>(p1) + static_cast<uint64_t>(c1) * 8ULL <= bch.size() &&
                static_cast<uint64_t>(p2) + static_cast<uint64_t>(c2) * 24ULL <= bch.size();

            bool dropAll = params.SkipShadowMaterials && IsDonorShadowMaterial(matName);
            if (!dropAll && hasBvh) {
                const float rcx = ReadLeFloat(bch, p2 + 0U);
                const float rcz = ReadLeFloat(bch, p2 + 8U);
                const float rhx = ReadLeFloat(bch, p2 + 12U);
                const float rhy = ReadLeFloat(bch, p2 + 16U);
                const float rhz = ReadLeFloat(bch, p2 + 20U);
                const bool rootValid = (rhx > 0.0F || rhy > 0.0F || rhz > 0.0F);
                if (rootValid && rhx >= 0.0F && rhz >= 0.0F && !aabbOverlapsKeepBox(rcx, rcz, rhx, rhz)) {
                    dropAll = true;
                }
            }

            const bool isSkirt = IsDonorTerrainSkirtMaterial(matName);
            chunkInKeepBox.assign(c3, 1U);
            origChunkBoxes.assign(c3, BBox{});
            bool anyChunkFromBvh = false;
            if (!dropAll && hasBvh) {
                for (uint32_t k = 0U; k < c1; ++k) {
                    const uint32_t nOff = p1 + k * 8U;
                    const uint8_t left = bch[nOff];
                    if (left != static_cast<uint8_t>(k)) {
                        continue;
                    }
                    const uint8_t firstL3 = bch[nOff + 3U];
                    const uint8_t l3Cnt = bch[nOff + 4U];
                    const uint32_t bOff = p2 + k * 24U;
                    const float cx = ReadLeFloat(bch, bOff + 0U);
                    const float cy = ReadLeFloat(bch, bOff + 4U);
                    const float cz = ReadLeFloat(bch, bOff + 8U);
                    const float hx = ReadLeFloat(bch, bOff + 12U);
                    const float hy = ReadLeFloat(bch, bOff + 16U);
                    const float hz = ReadLeFloat(bch, bOff + 20U);
                    const bool boxValid = (hx > 0.0F || hy > 0.0F || hz > 0.0F);
                    const bool overlaps =
                        (boxValid && hx >= 0.0F && hz >= 0.0F) ? aabbOverlapsKeepBox(cx, cz, hx, hz) : true;
                    BBox lb{};
                    if (boxValid && hx >= 0.0F && hy >= 0.0F && hz >= 0.0F) {
                        lb.Empty = false;
                        lb.MinX = cx - hx;
                        lb.MinY = cy - hy;
                        lb.MinZ = cz - hz;
                        lb.MaxX = cx + hx;
                        lb.MaxY = cy + hy;
                        lb.MaxZ = cz + hz;
                    }
                    for (uint32_t c = 0U; c < l3Cnt; ++c) {
                        const uint32_t ci = static_cast<uint32_t>(firstL3) + c;
                        if (ci < c3) {
                            if (boxValid) {
                                anyChunkFromBvh = true;
                            }
                            chunkInKeepBox[ci] = overlaps ? 1U : 0U;
                            origChunkBoxes[ci] = lb;
                        }
                    }
                }
            }

            BchMeshVertexLayout vl{};
            bool hasVl = false;
            bool canClampVbo = false;
            if (!dropAll && (isSkirt || !anyChunkFromBvh)) {
                hasVl = DecodeBchMeshEnc(view, encp, encw, vl);
                canClampVbo = hasVl && vl.PosType == 3U &&
                              std::fabs(vl.PosScale - 1.0F) < 1.0e-4F &&
                              std::fabs(vl.PosOffX) < 1.0e-4F &&
                              std::fabs(vl.PosOffZ) < 1.0e-4F;
            }

            chunkBoxes.assign(c3, BBox{});
            chunkKeptCounts.assign(c3, 0U);
            BBox meshBox{};
            uint32_t meshOrigTris = 0U;
            uint32_t meshKeptTris = 0U;
            vertsToClamp.clear();

            for (uint32_t j = 0U; j < c3; ++j) {
                const uint32_t l3Off = p3 + j * 8U;
                bool isU16 = false;
                uint32_t idxOff = 0U;
                if (!view.ResolvePtr(l3Off, idxOff, &isU16)) {
                    continue;
                }
                const uint32_t origCount = ReadLe32(bch, l3Off + 4U);
                const uint32_t elemSz = isU16 ? 2U : 1U;
                if (static_cast<uint64_t>(idxOff) + static_cast<uint64_t>(origCount) * elemSz >
                    bch.size()) {
                    return false;
                }
                ++stats.OrigChunks;
                const uint32_t numTris = origCount / 3U;
                meshOrigTris += numTris;

                if (dropAll || chunkInKeepBox[j] == 0U || numTris == 0U) {
                    if (origCount > 0U) {
                        std::memset(bch.data() + idxOff, 0,
                                    static_cast<size_t>(origCount) * elemSz);
                    }
                    WriteLe32SpanAt(bch, l3Off + 4U, 0U);
                    chunkKeptCounts[j] = 0U;
                    continue;
                }

                // Non-skirt materials (trees, water, fences, houses, props) inside the
                // keep box stay 100% intact with zero vertex reads or triangle slicing.
                if (!isSkirt) {
                    if (!origChunkBoxes[j].Empty) {
                        chunkBoxes[j] = origChunkBoxes[j];
                    } else if (hasVl) {
                        // Synthetic test BCH without pre-populated L2 leaf boxes:
                        // check whole-chunk AABB from vertices without slicing triangles.
                        BBox scanned{};
                        for (uint32_t k = 0U; k < origCount; ++k) {
                            const uint16_t vi =
                                isU16 ? ReadLe16(bch, idxOff + static_cast<size_t>(k) * 2U)
                                      : static_cast<uint16_t>(bch[idxOff + k]);
                            float vx = 0.0F, vy = 0.0F, vz = 0.0F;
                            if (ReadBchVertexPos(bch, vl, vi, vx, vy, vz)) {
                                scanned.Expand(vx, vy, vz);
                            }
                        }
                        if (!scanned.Empty &&
                            (scanned.MaxX < keepMinX || scanned.MinX > keepMaxX ||
                             scanned.MaxZ < keepMinZ || scanned.MinZ > keepMaxZ)) {
                            std::memset(bch.data() + idxOff, 0,
                                        static_cast<size_t>(origCount) * elemSz);
                            WriteLe32SpanAt(bch, l3Off + 4U, 0U);
                            chunkKeptCounts[j] = 0U;
                            continue;
                        }
                        chunkBoxes[j] = scanned;
                    }
                    chunkKeptCounts[j] = origCount;
                    ++stats.LiveChunks;
                    meshKeptTris += numTris;
                    meshBox.Union(chunkBoxes[j]);
                    continue;
                }

                if (!hasVl) {
                    chunkBoxes[j] = origChunkBoxes[j];
                    chunkKeptCounts[j] = origCount;
                    ++stats.LiveChunks;
                    meshKeptTris += numTris;
                    meshBox.Union(chunkBoxes[j]);
                    continue;
                }

                // Pass 1 for terrain/wall skirts: drop triangles where all 3 vertices
                // lie strictly outside the donor cell, and record out-of-cell vertices
                // of straddling triangles for Pass 2 VBO clamping (order-independent).
                uint32_t writeTri = 0U;
                uint16_t padIdx = 0U;
                BBox& cb = chunkBoxes[j];
                for (uint32_t t = 0U; t < numTris; ++t) {
                    uint16_t i0 = 0U;
                    uint16_t i1 = 0U;
                    uint16_t i2 = 0U;
                    if (isU16) {
                        const size_t base = idxOff + static_cast<size_t>(t) * 6U;
                        i0 = ReadLe16(bch, base);
                        i1 = ReadLe16(bch, base + 2U);
                        i2 = ReadLe16(bch, base + 4U);
                    } else {
                        const size_t base = idxOff + static_cast<size_t>(t) * 3U;
                        i0 = bch[base];
                        i1 = bch[base + 1U];
                        i2 = bch[base + 2U];
                    }
                    float x0 = 0.0F, y0 = 0.0F, z0 = 0.0F;
                    float x1 = 0.0F, y1 = 0.0F, z1 = 0.0F;
                    float x2 = 0.0F, y2 = 0.0F, z2 = 0.0F;
                    if (!ReadBchVertexPos(bch, vl, i0, x0, y0, z0) ||
                        !ReadBchVertexPos(bch, vl, i1, x1, y1, z1) ||
                        !ReadBchVertexPos(bch, vl, i2, x2, y2, z2)) {
                        continue;
                    }
                    const bool o0 = isVertOutsideDonor(x0, z0);
                    const bool o1 = isVertOutsideDonor(x1, z1);
                    const bool o2 = isVertOutsideDonor(x2, z2);
                    if (o0 && o1 && o2) {
                        continue;
                    }
                    if (canClampVbo) {
                        if (o0) vertsToClamp.push_back(i0);
                        if (o1) vertsToClamp.push_back(i1);
                        if (o2) vertsToClamp.push_back(i2);
                    }
                    if (writeTri == 0U) {
                        padIdx = i0;
                    }
                    if (writeTri != t) {
                        if (isU16) {
                            const size_t dst = idxOff + static_cast<size_t>(writeTri) * 6U;
                            WriteLe16At(bch, dst, i0);
                            WriteLe16At(bch, dst + 2U, i1);
                            WriteLe16At(bch, dst + 4U, i2);
                        } else {
                            const size_t dst = idxOff + static_cast<size_t>(writeTri) * 3U;
                            bch[dst] = static_cast<uint8_t>(i0);
                            bch[dst + 1U] = static_cast<uint8_t>(i1);
                            bch[dst + 2U] = static_cast<uint8_t>(i2);
                        }
                    }
                    const float cx0 = canClampVbo ? std::clamp(x0, -params.DonorHalfX, params.DonorHalfX) : x0;
                    const float cz0 = canClampVbo ? std::clamp(z0, -params.DonorHalfZ, params.DonorHalfZ) : z0;
                    const float cx1 = canClampVbo ? std::clamp(x1, -params.DonorHalfX, params.DonorHalfX) : x1;
                    const float cz1 = canClampVbo ? std::clamp(z1, -params.DonorHalfZ, params.DonorHalfZ) : z1;
                    const float cx2 = canClampVbo ? std::clamp(x2, -params.DonorHalfX, params.DonorHalfX) : x2;
                    const float cz2 = canClampVbo ? std::clamp(z2, -params.DonorHalfZ, params.DonorHalfZ) : z2;
                    cb.Expand(cx0, y0, cz0);
                    cb.Expand(cx1, y1, cz1);
                    cb.Expand(cx2, y2, cz2);
                    ++writeTri;
                }

                const uint32_t keptIndices = writeTri * 3U;
                if (keptIndices < origCount) {
                    if (isU16) {
                        for (uint32_t k = keptIndices; k < origCount; ++k) {
                            WriteLe16At(bch, idxOff + static_cast<size_t>(k) * 2U, padIdx);
                        }
                    } else {
                        std::memset(bch.data() + idxOff + keptIndices,
                                    static_cast<int>(padIdx & 0xFFU),
                                    origCount - keptIndices);
                    }
                }
                WriteLe32SpanAt(bch, l3Off + 4U, keptIndices);
                chunkKeptCounts[j] = keptIndices;
                if (writeTri > 0U) {
                    ++stats.LiveChunks;
                    meshKeptTris += writeTri;
                    meshBox.Union(cb);
                }
            }

            // Pass 2: clamp surviving straddling skirt vertices in-place in the
            // mesh's dedicated float32 VBO so zero terrain triangles ever overhang
            // past DonorHalfX / DonorHalfZ while preserving every border quad.
            if (canClampVbo && !vertsToClamp.empty()) {
                std::sort(vertsToClamp.begin(), vertsToClamp.end());
                vertsToClamp.erase(std::unique(vertsToClamp.begin(), vertsToClamp.end()),
                                   vertsToClamp.end());
                for (const uint16_t vi : vertsToClamp) {
                    float vx = 0.0F, vy = 0.0F, vz = 0.0F;
                    if (ReadBchVertexPos(bch, vl, vi, vx, vy, vz)) {
                        const float cx = std::clamp(vx, -params.DonorHalfX, params.DonorHalfX);
                        const float cz = std::clamp(vz, -params.DonorHalfZ, params.DonorHalfZ);
                        WriteBchVertexPosXZFloat32(bch, vl, vi, cx, cz);
                    }
                }
            }

            stats.OrigTriangles += meshOrigTris;
            stats.KeptTriangles += meshKeptTris;
            if (meshKeptTris > 0U && nodeIdx < nodec) {
                ++nodeLiveMeshes[nodeIdx];
            }

            if (smc > 0U && smp != 0U) {
                uint32_t smNewCount = 0U;
                if (c3 == 1U) {
                    smNewCount = chunkKeptCounts[0];
                } else if (meshKeptTris > 0U) {
                    bool isU16First = false;
                    uint32_t firstAddr = 0U;
                    (void)view.ResolvePtr(p3, firstAddr, &isU16First);
                    for (int j = static_cast<int>(c3) - 1; j >= 0; --j) {
                        if (chunkKeptCounts[static_cast<size_t>(j)] > 0U) {
                            uint32_t lastAddr = 0U;
                            (void)view.ResolvePtr(p3 + static_cast<uint32_t>(j) * 8U, lastAddr);
                            const uint32_t shift = isU16First ? 1U : 0U;
                            smNewCount = chunkKeptCounts[static_cast<size_t>(j)] +
                                         ((lastAddr - firstAddr) >> shift);
                            break;
                        }
                    }
                }
                stats.UpdatedSubMeshes += PatchBchSubMeshDrawCount(view, bch, smp, smc, smNewCount);
            }

            if (hasBvh) {
                if (meshKeptTris == 0U) {
                    // Collapse dead-mesh BVH to a single valid degenerate leaf
                    // matching native ALBW c1==1 layout {0,0,0,0,1,0,0,0}
                    // (firstL3=0, l3Cnt=1, pointing at p3[0] whose count is 0):
                    // l3Cnt MUST stay >= 1 because H3D CullSubMesh (0x568934)
                    // indexes p3[firstL3 + l3Cnt - 1] whenever a zero-plane pass
                    // emits node 0.
                    if (c1 > 1U) {
                        ++stats.CollapsedDeadBvhs;
                    }
                    WriteLe32SpanAt(bch, co + 4U, 1U);
                    WriteLe32SpanAt(bch, co + 12U, 1U);
                    std::memset(bch.data() + p1, 0, 8U);
                    bch[p1 + 4U] = 1U;
                    WriteLeFloatSpanAt(bch, p2 + 0U, 0.0F);
                    WriteLeFloatSpanAt(bch, p2 + 4U, -100000.0F);
                    WriteLeFloatSpanAt(bch, p2 + 8U, 0.0F);
                    WriteLeFloatSpanAt(bch, p2 + 12U, 0.0F);
                    WriteLeFloatSpanAt(bch, p2 + 16U, 0.0F);
                    WriteLeFloatSpanAt(bch, p2 + 20U, 0.0F);
                } else {
                    const float emptyCx = meshBox.Empty ? 0.0F : 0.5F * (meshBox.MinX + meshBox.MaxX);
                    const float emptyCz = meshBox.Empty ? 0.0F : 0.5F * (meshBox.MinZ + meshBox.MaxZ);
                    nodeBoxes.assign(c1, BBox{});
                    for (int k = static_cast<int>(c1) - 1; k >= 0; --k) {
                        const uint32_t nOff = p1 + static_cast<uint32_t>(k) * 8U;
                        const uint8_t left = bch[nOff];
                        const uint8_t right = bch[nOff + 1U];
                        const uint8_t firstL3 = bch[nOff + 3U];
                        const uint8_t l3Cnt = bch[nOff + 4U];
                        BBox& nb = nodeBoxes[static_cast<size_t>(k)];
                        if (left == static_cast<uint8_t>(k)) {
                            for (uint32_t c = 0U; c < l3Cnt; ++c) {
                                const uint32_t ci = static_cast<uint32_t>(firstL3) + c;
                                if (ci < c3) {
                                    nb.Union(chunkBoxes[ci]);
                                }
                            }
                        } else {
                            if (left < c1) {
                                nb.Union(nodeBoxes[left]);
                            }
                            if (right < c1 && right != left) {
                                nb.Union(nodeBoxes[right]);
                            }
                        }

                        const uint32_t bOff = p2 + static_cast<uint32_t>(k) * 24U;
                        if (nb.Empty) {
                            WriteLeFloatSpanAt(bch, bOff + 0U, emptyCx);
                            WriteLeFloatSpanAt(bch, bOff + 4U, -100000.0F);
                            WriteLeFloatSpanAt(bch, bOff + 8U, emptyCz);
                            WriteLeFloatSpanAt(bch, bOff + 12U, 0.0F);
                            WriteLeFloatSpanAt(bch, bOff + 16U, 0.0F);
                            WriteLeFloatSpanAt(bch, bOff + 20U, 0.0F);
                        } else {
                            WriteLeFloatSpanAt(bch, bOff + 0U, 0.5F * (nb.MinX + nb.MaxX));
                            WriteLeFloatSpanAt(bch, bOff + 4U, 0.5F * (nb.MinY + nb.MaxY));
                            WriteLeFloatSpanAt(bch, bOff + 8U, 0.5F * (nb.MinZ + nb.MaxZ));
                            WriteLeFloatSpanAt(bch, bOff + 12U, 0.5F * (nb.MaxX - nb.MinX) + 0.01F);
                            WriteLeFloatSpanAt(bch, bOff + 16U, 0.5F * (nb.MaxY - nb.MinY) + 0.01F);
                            WriteLeFloatSpanAt(bch, bOff + 20U, 0.5F * (nb.MaxZ - nb.MinZ) + 0.01F);
                        }
                    }
                }
            }
        }

        if (hasVis && visp != 0U) {
            const uint32_t limit = std::min(nodec, visc);
            for (uint32_t ni = 0U; ni < limit; ++ni) {
                if (nodeTotalMeshes[ni] > 0U && nodeLiveMeshes[ni] == 0U) {
                    const size_t byteOff = static_cast<size_t>(visp) + (ni >> 3U);
                    if (byteOff < bch.size()) {
                        bch[byteOff] &= static_cast<uint8_t>(~(1U << (ni & 7U)));
                        ++stats.HiddenNodes;
                    }
                }
            }
        }
    }

    if (outStats != nullptr) {
        *outStats = stats;
    }
    return true;
}

bool ClipFieldBchSelfSkirtsInPlace(std::span<uint8_t> bchBytes,
                                   const AlbwBchSelfSkirtClipParams& params,
                                   AlbwBchClipStats* outStats) {
    if (params.CoveredSidesMask != 0U) {
        // Clean Build 8 skirt-only self-BCH clamp on fully covered 1-hop neighbour
        // sides ONLY: 0% mutation on non-skirt meshes (trees, houses, fences, props),
        // two-pass all-3-vertices-outside drop + in-place float32 VBO clamp strictly
        // on covered sides for IsDonorTerrainSkirtMaterial (including water/shallow).
        AlbwBchClipStats stats{};
        BchView view;
        if (!view.Parse(bchBytes)) {
            return false;
        }
        uint32_t modelsPtr = 0U;
        if (!view.ResolvePtr(view.ContentsOff, modelsPtr)) {
            return false;
        }
        const uint32_t modelCount = ReadLe32(bchBytes, view.ContentsOff + 4U);
        if (modelCount == 0U ||
            static_cast<uint64_t>(modelsPtr) + static_cast<uint64_t>(modelCount) * 4ULL >
                bchBytes.size()) {
            return false;
        }

        const bool coverWest = (params.CoveredSidesMask & AlbwBchSelfSkirtClipParams::kCoveredSideWest) != 0U;
        const bool coverEast = (params.CoveredSidesMask & AlbwBchSelfSkirtClipParams::kCoveredSideEast) != 0U;
        const bool coverNorth = (params.CoveredSidesMask & AlbwBchSelfSkirtClipParams::kCoveredSideNorth) != 0U;
        const bool coverSouth = (params.CoveredSidesMask & AlbwBchSelfSkirtClipParams::kCoveredSideSouth) != 0U;
        const float halfX = params.SelfHalfX;
        const float halfZ = params.SelfHalfZ;
        constexpr float kEps = 0.01F;
        const auto isVertOutsideCovered = [&](float vx, float vz) noexcept -> bool {
            return (coverWest && vx < -halfX - kEps) || (coverEast && vx > halfX + kEps) ||
                   (coverNorth && vz < -halfZ - kEps) || (coverSouth && vz > halfZ + kEps);
        };
        const auto clampCoveredXZ = [&](float& vx, float& vz) noexcept {
            if (coverWest && vx < -halfX) vx = -halfX;
            if (coverEast && vx > halfX) vx = halfX;
            if (coverNorth && vz < -halfZ) vz = -halfZ;
            if (coverSouth && vz > halfZ) vz = halfZ;
        };

        struct SelfBBox {
            bool Empty = true;
            float MinX = 0.0F;
            float MinY = 0.0F;
            float MinZ = 0.0F;
            float MaxX = 0.0F;
            float MaxY = 0.0F;
            float MaxZ = 0.0F;
            void Expand(float x, float y, float z) noexcept {
                if (Empty) {
                    MinX = MaxX = x;
                    MinY = MaxY = y;
                    MinZ = MaxZ = z;
                    Empty = false;
                } else {
                    MinX = std::min(MinX, x);
                    MaxX = std::max(MaxX, x);
                    MinY = std::min(MinY, y);
                    MaxY = std::max(MaxY, y);
                    MinZ = std::min(MinZ, z);
                    MaxZ = std::max(MaxZ, z);
                }
            }
            void Union(const SelfBBox& other) noexcept {
                if (other.Empty) return;
                if (Empty) {
                    *this = other;
                } else {
                    MinX = std::min(MinX, other.MinX);
                    MaxX = std::max(MaxX, other.MaxX);
                    MinY = std::min(MinY, other.MinY);
                    MaxY = std::max(MaxY, other.MaxY);
                    MinZ = std::min(MinZ, other.MinZ);
                    MaxZ = std::max(MaxZ, other.MaxZ);
                }
            }
        };

        std::vector<std::string_view> matNames;
        std::vector<SelfBBox> chunkBoxes;
        std::vector<uint32_t> chunkKeptCounts;
        std::vector<SelfBBox> nodeBoxes;
        std::vector<uint16_t> vertsToClamp;

        for (uint32_t mIdx = 0U; mIdx < modelCount; ++mIdx) {
            uint32_t mo = 0U;
            if (!view.ResolvePtr(modelsPtr + mIdx * 4U, mo) ||
                static_cast<uint64_t>(mo) + 0x90ULL > bchBytes.size()) {
                return false;
            }
            uint32_t o = mo + 52U;
            uint32_t matTree = 0U;
            const uint32_t matc = ReadLe32(bchBytes, o + 4U);
            (void)view.ResolvePtr(o + 8U, matTree);
            o += 12U;
            uint32_t meshp = 0U;
            (void)view.ResolvePtr(o, meshp);
            const uint32_t meshc = ReadLe32(bchBytes, o + 4U);
            o += 8U + 32U;
            uint32_t cullp = 0U;
            uint32_t cullc = 0U;
            if (view.BackwardCompat > 6U) {
                (void)view.ResolvePtr(o, cullp);
                cullc = ReadLe32(bchBytes, o + 4U);
                o += 8U;
            }
            o += 12U; // skeleton dict
            uint32_t visp = 0U;
            const bool hasVis = view.ResolvePtr(o, visp);
            const uint32_t visc = ReadLe32(bchBytes, o + 4U);
            o += 8U;
            o += 4U; // model name ptr
            const uint32_t nodec = ReadLe32(bchBytes, o);
            view.ReadPatriciaNames(matTree, matc, matNames);

            std::vector<uint32_t> nodeTotalMeshes(nodec, 0U);
            std::vector<uint32_t> nodeLiveMeshes(nodec, 0U);
            const uint32_t loopMeshes = std::min(meshc, cullc);
            stats.MeshCount += loopMeshes;

            for (uint32_t mi = 0U; mi < loopMeshes; ++mi) {
                const uint32_t eo = meshp + mi * 0x38U;
                const uint32_t co = cullp + mi * 28U;
                if (static_cast<uint64_t>(eo) + 0x38ULL > bchBytes.size() ||
                    static_cast<uint64_t>(co) + 28ULL > bchBytes.size()) {
                    return false;
                }
                const uint16_t matIdx = ReadLe16(bchBytes, eo);
                const uint16_t nodeIdx = ReadLe16(bchBytes, eo + 4U);
                if (nodeIdx < nodec) {
                    ++nodeTotalMeshes[nodeIdx];
                }
                const std::string_view matName =
                    (matIdx < matNames.size()) ? matNames[matIdx] : std::string_view{};

                uint32_t p3 = 0U;
                (void)view.ResolvePtr(co + 16U, p3);
                const uint32_t c3 = ReadLe32(bchBytes, co + 20U);
                if (p3 == 0U || c3 == 0U ||
                    static_cast<uint64_t>(p3) + static_cast<uint64_t>(c3) * 8ULL > bchBytes.size()) {
                    if (nodeIdx < nodec) {
                        ++nodeLiveMeshes[nodeIdx];
                    }
                    continue;
                }

                // 0% mutation on non-skirt self meshes (trees, houses, fences, props).
                if (!IsDonorTerrainSkirtMaterial(matName)) {
                    for (uint32_t j = 0U; j < c3; ++j) {
                        const uint32_t origCount = ReadLe32(bchBytes, p3 + j * 8U + 4U);
                        const uint32_t tris = origCount / 3U;
                        ++stats.OrigChunks;
                        stats.OrigTriangles += tris;
                        stats.KeptTriangles += tris;
                        if (tris > 0U) {
                            ++stats.LiveChunks;
                        }
                    }
                    if (nodeIdx < nodec) {
                        ++nodeLiveMeshes[nodeIdx];
                    }
                    continue;
                }

                uint32_t encp = 0U;
                (void)view.ResolvePtr(eo + 8U, encp);
                const uint32_t encw = ReadLe32(bchBytes, eo + 12U);
                uint32_t smp = 0U;
                (void)view.ResolvePtr(eo + 16U, smp);
                const uint32_t smc = ReadLe32(bchBytes, eo + 20U);
                uint32_t p1 = 0U;
                uint32_t p2 = 0U;
                (void)view.ResolvePtr(co + 0U, p1);
                const uint32_t c1 = ReadLe32(bchBytes, co + 4U);
                (void)view.ResolvePtr(co + 8U, p2);
                const uint32_t c2 = ReadLe32(bchBytes, co + 12U);
                const bool hasBvh =
                    p1 != 0U && p2 != 0U && c1 > 0U && c2 >= c1 &&
                    static_cast<uint64_t>(p1) + static_cast<uint64_t>(c1) * 8ULL <= bchBytes.size() &&
                    static_cast<uint64_t>(p2) + static_cast<uint64_t>(c2) * 24ULL <= bchBytes.size();

                BchMeshVertexLayout vl{};
                const bool hasVl = DecodeBchMeshEnc(view, encp, encw, vl);
                const bool canClampVbo = hasVl && vl.PosType == 3U &&
                                         std::fabs(vl.PosScale - 1.0F) < 1.0e-4F &&
                                         std::fabs(vl.PosOffX) < 1.0e-4F &&
                                         std::fabs(vl.PosOffZ) < 1.0e-4F;

                chunkBoxes.assign(c3, SelfBBox{});
                chunkKeptCounts.assign(c3, 0U);
                SelfBBox meshBox{};
                uint32_t meshOrigTris = 0U;
                uint32_t meshKeptTris = 0U;
                bool meshMutated = false;
                vertsToClamp.clear();

                for (uint32_t j = 0U; j < c3; ++j) {
                    const uint32_t l3Off = p3 + j * 8U;
                    bool isU16 = false;
                    uint32_t idxOff = 0U;
                    if (!view.ResolvePtr(l3Off, idxOff, &isU16)) {
                        continue;
                    }
                    const uint32_t origCount = ReadLe32(bchBytes, l3Off + 4U);
                    const uint32_t elemSz = isU16 ? 2U : 1U;
                    if (static_cast<uint64_t>(idxOff) + static_cast<uint64_t>(origCount) * elemSz >
                        bchBytes.size()) {
                        return false;
                    }
                    ++stats.OrigChunks;
                    const uint32_t numTris = origCount / 3U;
                    meshOrigTris += numTris;
                    if (!hasVl || numTris == 0U) {
                        chunkKeptCounts[j] = origCount;
                        if (numTris > 0U) {
                            ++stats.LiveChunks;
                            meshKeptTris += numTris;
                        }
                        continue;
                    }

                    uint32_t writeTri = 0U;
                    uint16_t padIdx = 0U;
                    SelfBBox& cb = chunkBoxes[j];
                    for (uint32_t t = 0U; t < numTris; ++t) {
                        uint16_t i0 = 0U;
                        uint16_t i1 = 0U;
                        uint16_t i2 = 0U;
                        if (isU16) {
                            const size_t base = idxOff + static_cast<size_t>(t) * 6U;
                            i0 = ReadLe16(bchBytes, base);
                            i1 = ReadLe16(bchBytes, base + 2U);
                            i2 = ReadLe16(bchBytes, base + 4U);
                        } else {
                            const size_t base = idxOff + static_cast<size_t>(t) * 3U;
                            i0 = bchBytes[base];
                            i1 = bchBytes[base + 1U];
                            i2 = bchBytes[base + 2U];
                        }
                        float x0 = 0.0F, y0 = 0.0F, z0 = 0.0F;
                        float x1 = 0.0F, y1 = 0.0F, z1 = 0.0F;
                        float x2 = 0.0F, y2 = 0.0F, z2 = 0.0F;
                        if (!ReadBchVertexPos(bchBytes, vl, i0, x0, y0, z0) ||
                            !ReadBchVertexPos(bchBytes, vl, i1, x1, y1, z1) ||
                            !ReadBchVertexPos(bchBytes, vl, i2, x2, y2, z2)) {
                            continue;
                        }
                        const bool o0 = isVertOutsideCovered(x0, z0);
                        const bool o1 = isVertOutsideCovered(x1, z1);
                        const bool o2 = isVertOutsideCovered(x2, z2);
                        if (o0 && o1 && o2) {
                            meshMutated = true;
                            continue;
                        }
                        if (canClampVbo && (o0 || o1 || o2)) {
                            meshMutated = true;
                            if (o0) vertsToClamp.push_back(i0);
                            if (o1) vertsToClamp.push_back(i1);
                            if (o2) vertsToClamp.push_back(i2);
                        }
                        if (writeTri == 0U) {
                            padIdx = i0;
                        }
                        if (writeTri != t) {
                            if (isU16) {
                                const size_t dst = idxOff + static_cast<size_t>(writeTri) * 6U;
                                WriteLe16At(bchBytes, dst, i0);
                                WriteLe16At(bchBytes, dst + 2U, i1);
                                WriteLe16At(bchBytes, dst + 4U, i2);
                            } else {
                                const size_t dst = idxOff + static_cast<size_t>(writeTri) * 3U;
                                bchBytes[dst] = static_cast<uint8_t>(i0);
                                bchBytes[dst + 1U] = static_cast<uint8_t>(i1);
                                bchBytes[dst + 2U] = static_cast<uint8_t>(i2);
                            }
                        }
                        float cx0 = x0, cz0 = z0;
                        float cx1 = x1, cz1 = z1;
                        float cx2 = x2, cz2 = z2;
                        if (canClampVbo) {
                            clampCoveredXZ(cx0, cz0);
                            clampCoveredXZ(cx1, cz1);
                            clampCoveredXZ(cx2, cz2);
                        }
                        cb.Expand(cx0, y0, cz0);
                        cb.Expand(cx1, y1, cz1);
                        cb.Expand(cx2, y2, cz2);
                        ++writeTri;
                    }

                    const uint32_t keptIndices = writeTri * 3U;
                    if (keptIndices < origCount) {
                        if (isU16) {
                            for (uint32_t k = keptIndices; k < origCount; ++k) {
                                WriteLe16At(bchBytes, idxOff + static_cast<size_t>(k) * 2U, padIdx);
                            }
                        } else {
                            std::memset(bchBytes.data() + idxOff + keptIndices,
                                        static_cast<int>(padIdx & 0xFFU),
                                        origCount - keptIndices);
                        }
                        WriteLe32SpanAt(bchBytes, l3Off + 4U, keptIndices);
                    }
                    chunkKeptCounts[j] = keptIndices;
                    if (writeTri > 0U) {
                        ++stats.LiveChunks;
                        meshKeptTris += writeTri;
                        meshBox.Union(cb);
                    }
                }

                if (canClampVbo && !vertsToClamp.empty()) {
                    std::sort(vertsToClamp.begin(), vertsToClamp.end());
                    vertsToClamp.erase(std::unique(vertsToClamp.begin(), vertsToClamp.end()),
                                       vertsToClamp.end());
                    for (const uint16_t vi : vertsToClamp) {
                        float vx = 0.0F, vy = 0.0F, vz = 0.0F;
                        if (ReadBchVertexPos(bchBytes, vl, vi, vx, vy, vz)) {
                            clampCoveredXZ(vx, vz);
                            WriteBchVertexPosXZFloat32(bchBytes, vl, vi, vx, vz);
                        }
                    }
                }

                stats.OrigTriangles += meshOrigTris;
                stats.KeptTriangles += meshKeptTris;
                if (meshKeptTris > 0U && nodeIdx < nodec) {
                    ++nodeLiveMeshes[nodeIdx];
                }

                if (meshMutated && smc > 0U && smp != 0U) {
                    uint32_t smNewCount = 0U;
                    if (c3 == 1U) {
                        smNewCount = chunkKeptCounts[0];
                    } else if (meshKeptTris > 0U) {
                        bool isU16First = false;
                        uint32_t firstAddr = 0U;
                        (void)view.ResolvePtr(p3, firstAddr, &isU16First);
                        for (int j = static_cast<int>(c3) - 1; j >= 0; --j) {
                            if (chunkKeptCounts[static_cast<size_t>(j)] > 0U) {
                                uint32_t lastAddr = 0U;
                                (void)view.ResolvePtr(p3 + static_cast<uint32_t>(j) * 8U, lastAddr);
                                const uint32_t shift = isU16First ? 1U : 0U;
                                smNewCount = chunkKeptCounts[static_cast<size_t>(j)] +
                                             ((lastAddr - firstAddr) >> shift);
                                break;
                            }
                        }
                    }
                    stats.UpdatedSubMeshes += PatchBchSubMeshDrawCount(view, bchBytes, smp, smc, smNewCount);
                }

                if (meshMutated && hasBvh) {
                    if (meshKeptTris == 0U) {
                        if (c1 > 1U) {
                            ++stats.CollapsedDeadBvhs;
                        }
                        WriteLe32SpanAt(bchBytes, co + 4U, 1U);
                        WriteLe32SpanAt(bchBytes, co + 12U, 1U);
                        std::memset(bchBytes.data() + p1, 0, 8U);
                        bchBytes[p1 + 4U] = 1U;
                        WriteLeFloatSpanAt(bchBytes, p2 + 0U, 0.0F);
                        WriteLeFloatSpanAt(bchBytes, p2 + 4U, -100000.0F);
                        WriteLeFloatSpanAt(bchBytes, p2 + 8U, 0.0F);
                        WriteLeFloatSpanAt(bchBytes, p2 + 12U, 0.0F);
                        WriteLeFloatSpanAt(bchBytes, p2 + 16U, 0.0F);
                        WriteLeFloatSpanAt(bchBytes, p2 + 20U, 0.0F);
                    } else {
                        const float emptyCx = meshBox.Empty ? 0.0F : 0.5F * (meshBox.MinX + meshBox.MaxX);
                        const float emptyCz = meshBox.Empty ? 0.0F : 0.5F * (meshBox.MinZ + meshBox.MaxZ);
                        nodeBoxes.assign(c1, SelfBBox{});
                        for (int k = static_cast<int>(c1) - 1; k >= 0; --k) {
                            const uint32_t nOff = p1 + static_cast<uint32_t>(k) * 8U;
                            const uint8_t left = bchBytes[nOff];
                            const uint8_t right = bchBytes[nOff + 1U];
                            const uint8_t firstL3 = bchBytes[nOff + 3U];
                            const uint8_t l3Cnt = bchBytes[nOff + 4U];
                            SelfBBox& nb = nodeBoxes[static_cast<size_t>(k)];
                            if (left == static_cast<uint8_t>(k)) {
                                for (uint32_t c = 0U; c < l3Cnt; ++c) {
                                    const uint32_t ci = static_cast<uint32_t>(firstL3) + c;
                                    if (ci < c3) {
                                        nb.Union(chunkBoxes[ci]);
                                    }
                                }
                            } else {
                                if (left < c1) {
                                    nb.Union(nodeBoxes[left]);
                                }
                                if (right < c1 && right != left) {
                                    nb.Union(nodeBoxes[right]);
                                }
                            }
                            const uint32_t bOff = p2 + static_cast<uint32_t>(k) * 24U;
                            if (nb.Empty) {
                                WriteLeFloatSpanAt(bchBytes, bOff + 0U, emptyCx);
                                WriteLeFloatSpanAt(bchBytes, bOff + 4U, -100000.0F);
                                WriteLeFloatSpanAt(bchBytes, bOff + 8U, emptyCz);
                                WriteLeFloatSpanAt(bchBytes, bOff + 12U, 0.0F);
                                WriteLeFloatSpanAt(bchBytes, bOff + 16U, 0.0F);
                                WriteLeFloatSpanAt(bchBytes, bOff + 20U, 0.0F);
                            } else {
                                WriteLeFloatSpanAt(bchBytes, bOff + 0U, 0.5F * (nb.MinX + nb.MaxX));
                                WriteLeFloatSpanAt(bchBytes, bOff + 4U, 0.5F * (nb.MinY + nb.MaxY));
                                WriteLeFloatSpanAt(bchBytes, bOff + 8U, 0.5F * (nb.MinZ + nb.MaxZ));
                                WriteLeFloatSpanAt(bchBytes, bOff + 12U, 0.5F * (nb.MaxX - nb.MinX) + 0.01F);
                                WriteLeFloatSpanAt(bchBytes, bOff + 16U, 0.5F * (nb.MaxY - nb.MinY) + 0.01F);
                                WriteLeFloatSpanAt(bchBytes, bOff + 20U, 0.5F * (nb.MaxZ - nb.MinZ) + 0.01F);
                            }
                        }
                    }
                }
            }

            if (hasVis && visp != 0U) {
                const uint32_t limit = std::min(nodec, visc);
                for (uint32_t ni = 0U; ni < limit; ++ni) {
                    if (nodeTotalMeshes[ni] > 0U && nodeLiveMeshes[ni] == 0U) {
                        const size_t byteOff = static_cast<size_t>(visp) + (ni >> 3U);
                        if (byteOff < bchBytes.size()) {
                            bchBytes[byteOff] &= static_cast<uint8_t>(~(1U << (ni & 7U)));
                            ++stats.HiddenNodes;
                        }
                    }
                }
            }
        }
        if (outStats != nullptr) {
            *outStats = stats;
        }
        return true;
    }

    if (params.CoveredRegions.empty()) {
        if (outStats != nullptr) {
            *outStats = {};
        }
        return true;
    }
    const float limX = params.SelfHalfX + params.SkirtMargin;
    const float limZ = params.SelfHalfZ + params.SkirtMargin;

    return ClipFieldBchInternal(
        bchBytes,
        [](std::string_view) noexcept -> bool { return false; },
        [&](float x0, float y0, float z0,
            float x1, float y1, float z1,
            float x2, float y2, float z2) noexcept -> bool {
            (void)y0;
            (void)y1;
            (void)y2;
            const float cx = (x0 + x1 + x2) * (1.0F / 3.0F);
            const float cz = (z0 + z1 + z2) * (1.0F / 3.0F);
            if (std::fabs(cx) <= limX && std::fabs(cz) <= limZ) {
                return true;
            }
            for (const auto& reg : params.CoveredRegions) {
                if (cx >= reg.MinX - 0.5F && cx <= reg.MaxX + 0.5F &&
                    cz >= reg.MinZ - 0.5F && cz <= reg.MaxZ + 0.5F) {
                    return false;
                }
            }
            return true;
        },
        outStats);
}

bool PatchAlbwStageByamlAddLowNeighbours(
    std::span<const uint8_t> rawByaml,
    std::span<const AlbwLowNeighbourInjection> additions,
    std::vector<uint8_t>& outByaml) {
    if (additions.empty()) {
        outByaml.assign(rawByaml.begin(), rawByaml.end());
        return true;
    }
    ByamlNode root;
    if (!ParseByaml(rawByaml, root) || root.Type != ByamlType::Dict) {
        return false;
    }
    ByamlNode* objs = root.FindMut("Objs");
    if (objs == nullptr || objs->Type != ByamlType::Array) {
        return false;
    }

    int32_t maxUnq = 0;
    int32_t maxSer = 0;
    int32_t clipBoxUnq = -1;

    const auto scanMaxUnq = [&](const ByamlNode* arr) {
        if (arr == nullptr || arr->Type != ByamlType::Array) return;
        for (const auto& item : arr->ArrayItems) {
            if (const auto* u = item.Find("UNQ")) {
                maxUnq = std::max(maxUnq, u->AsInt(0));
            }
        }
    };
    scanMaxUnq(objs);
    scanMaxUnq(root.Find("System"));
    scanMaxUnq(root.Find("Rails"));

    for (const auto& item : objs->ArrayItems) {
        if (const auto* s = item.Find("SER")) {
            maxSer = std::max(maxSer, s->AsInt(0));
        }
    }
    if (const auto* sys = root.Find("System"); sys != nullptr && sys->Type == ByamlType::Array) {
        for (const auto& item : sys->ArrayItems) {
            const auto* id = item.Find("ID");
            const auto* typ = item.Find("TYP");
            const auto* unq = item.Find("UNQ");
            if (id != nullptr && id->AsInt(-1) == 27 &&
                typ != nullptr && typ->AsInt(-1) == 6 &&
                unq != nullptr) {
                clipBoxUnq = unq->AsInt(-1);
                break;
            }
        }
    }

    for (const auto& add : additions) {
        // If an ID=25 actor with this exact model name already exists (e.g. a
        // vanilla _low slot upgraded in-place to a clipped full BCH), update
        // its SRT Y offset without duplicating the actor.
        ByamlNode* existing = nullptr;
        for (auto& item : objs->ArrayItems) {
            const auto* id = item.Find("ID");
            const auto* nme = item.Find("NME");
            if (id != nullptr && id->AsInt(-1) == 25 &&
                nme != nullptr && nme->Type == ByamlType::String &&
                nme->StrValue == add.LowModelName) {
                existing = &item;
                break;
            }
        }
        if (existing != nullptr) {
            if (auto* srt = existing->FindMut("SRT");
                srt != nullptr && srt->Type == ByamlType::Array &&
                srt->ArrayItems.size() >= 9U) {
                srt->ArrayItems[7] = ByamlNode::MakeFloat(add.Dy);
            }
            continue;
        }

        ByamlNode obj = ByamlNode::MakeDict();
        ByamlNode arg = ByamlNode::MakeArray();
        arg.ArrayItems.reserve(14U);
        for (int i = 0; i < 13; ++i) {
            arg.ArrayItems.push_back(ByamlNode::MakeInt(0));
        }
        arg.ArrayItems.push_back(ByamlNode::MakeFloat(0.0F));
        obj.DictItems.emplace("ARG", std::move(arg));

        obj.DictItems.emplace("CLP", ByamlNode::MakeInt(clipBoxUnq >= 0 ? -1 : 0));

        ByamlNode flg = ByamlNode::MakeArray();
        for (int i = 0; i < 4; ++i) {
            flg.ArrayItems.push_back(ByamlNode::MakeInt(0));
        }
        obj.DictItems.emplace("FLG", std::move(flg));
        obj.DictItems.emplace("ID", ByamlNode::MakeInt(25));

        ByamlNode lnk = ByamlNode::MakeArray();
        if (clipBoxUnq >= 0) {
            ByamlNode linkEntry = ByamlNode::MakeArray();
            linkEntry.ArrayItems.push_back(ByamlNode::MakeInt(clipBoxUnq));
            linkEntry.ArrayItems.push_back(ByamlNode::MakeInt(0));
            linkEntry.ArrayItems.push_back(ByamlNode::MakeInt(0));
            lnk.ArrayItems.push_back(std::move(linkEntry));
        }
        obj.DictItems.emplace("LNK", std::move(lnk));
        obj.DictItems.emplace("NME", ByamlNode::MakeString(add.LowModelName));
        obj.DictItems.emplace("RIL", ByamlNode::MakeArray());
        obj.DictItems.emplace("SER", ByamlNode::MakeInt(++maxSer));

        ByamlNode srt = ByamlNode::MakeArray();
        const std::array<float, 9U> srtVals{
            1.0F, 1.0F, 1.0F, 0.0F, 0.0F, 0.0F, add.Dx, add.Dy, add.Dz};
        for (const float v : srtVals) {
            srt.ArrayItems.push_back(ByamlNode::MakeFloat(v));
        }
        obj.DictItems.emplace("SRT", std::move(srt));
        obj.DictItems.emplace("TYP", ByamlNode::MakeInt(7));
        obj.DictItems.emplace("UNQ", ByamlNode::MakeInt(++maxUnq));

        objs->ArrayItems.push_back(std::move(obj));
    }

    return SerializeByaml(root, outByaml);
}

void BuildAlbwOverworldLodVirtualRomFsFilesCached(
    const StarboardCtr::TitleRomFsReader& reader,
    std::string_view cachePath,
    std::vector<StarboardCtr::TitleVirtualRomFsFile>& outFiles) {
    if (reader.LocateFile == nullptr || reader.ReadRange == nullptr) {
        return;
    }
    auto lowCache = std::make_shared<SharedLowBchCache>();
    std::vector<uint8_t> lightCourseRaw;
    std::vector<uint8_t> darkCourseRaw;
    bool hasLightCourse = false;
    bool hasDarkCourse = false;
    const uint64_t fingerprint = ComputeLodRomFsFingerprint(
        reader, lightCourseRaw, hasLightCourse, darkCourseRaw, hasDarkCourse);

    LodCacheBundle bundle;
    size_t cachedBytes = 0U;
    if (TryLoadLodCache(cachePath, fingerprint, bundle, *lowCache, &cachedBytes)) {
        EmitLodVirtualFilesFromBundle(bundle, lowCache, outFiles);
        std::fprintf(stderr,
                     "ALBW_OVERWORLD_LOD cache=hit static=%zu lazy=%zu bytes=%zu\n",
                     bundle.StaticFiles.size(), bundle.LazySzsFiles.size(), cachedBytes);
        return;
    }

    if (hasLightCourse) {
        BuildWorldOverworldLodFiles(reader, "FieldLight", lightCourseRaw, lowCache, bundle);
    }
    if (hasDarkCourse) {
        BuildWorldOverworldLodFiles(reader, "FieldDark", darkCourseRaw, lowCache, bundle);
    }
    TrySaveLodCache(cachePath, fingerprint, bundle, *lowCache);
    EmitLodVirtualFilesFromBundle(bundle, lowCache, outFiles);
}

void BuildAlbwOverworldLodVirtualRomFsFiles(
    const StarboardCtr::TitleRomFsReader& reader,
    std::vector<StarboardCtr::TitleVirtualRomFsFile>& outFiles) {
#if defined(__SWITCH__)
    const std::string cachePath =
        StarboardCtr::GetTitleHooks().Identity.SwitchPath("shadercache/albw_lod.v6.cache");
    BuildAlbwOverworldLodVirtualRomFsFilesCached(reader, cachePath, outFiles);
#else
    BuildAlbwOverworldLodVirtualRomFsFilesCached(reader, {}, outFiles);
#endif
}

namespace {

enum class LegacyLodLayout : uint32_t {
    StoreLowSkipOtherMainOff = 0U, // v0.2.0 preview (21:43 House of Gales 2F: 817,750,176 NA)
    FastYaz0LowNoMainOff = 1U,     // v0.1.1-dev c990b40 (746,272,176 NA)
    StoreLowKeepOtherMainOff = 2U, // v0.2.0 preview 7cc7258 (824,610,832 NA)
    Count = 3U,
};

[[nodiscard]] uint64_t CalcLegacyC990BudgetSize(uint64_t origSzsSize,
                                                uint64_t extraRawBytes,
                                                uint64_t newUncompSize) noexcept {
    const uint64_t storeCap = CalcAlbwYaz0StoreSize(newUncompSize);
    const uint64_t scaledOrig = (origSzsSize * 120ULL) / 100ULL;
    const uint64_t scaledExtra = (extraRawBytes * 72ULL) / 100ULL;
    const uint64_t budget = ((scaledOrig + scaledExtra + 65536ULL) + 15ULL) & ~15ULL;
    return std::min(storeCap, budget);
}

bool SynthesizeLegacyMergedSzs(const StarboardCtr::TitleRomFsReadRangeFn& readBaseRange,
                               uint64_t baseSzsOffset, uint64_t baseSzsSize,
                               const std::vector<ExtraSarcEntrySpec>& extras,
                               const std::shared_ptr<SharedLowBchCache>& lowCache,
                               uint64_t expectedVirtualSize,
                               bool useFastYaz0Budget,
                               std::vector<uint8_t>& outBytes) {
    std::vector<uint8_t> baseComp(static_cast<size_t>(baseSzsSize));
    if (!readBaseRange(baseSzsOffset, baseComp)) {
        return false;
    }
    std::vector<uint8_t> baseSarc;
    if (!DecompressAlbwYaz0(baseComp, baseSarc)) {
        return false;
    }
    SarcHeaderInfo hdr;
    if (!ParseSarcHeader(baseSarc, hdr)) {
        return false;
    }
    struct MergedEntry {
        uint32_t Hash = 0U;
        uint32_t Attr = 0U;
        std::vector<uint8_t> Bytes;
    };
    std::vector<MergedEntry> merged;
    merged.reserve(hdr.Nodes.size() + extras.size());
    for (const auto& n : hdr.Nodes) {
        const size_t start = static_cast<size_t>(hdr.DataOffset) + n.DataStart;
        const size_t end = static_cast<size_t>(hdr.DataOffset) + n.DataEnd;
        if (end > baseSarc.size()) {
            return false;
        }
        MergedEntry entry;
        entry.Hash = n.Hash;
        entry.Attr = n.Attr;
        entry.Bytes.assign(baseSarc.begin() + static_cast<ptrdiff_t>(start),
                           baseSarc.begin() + static_cast<ptrdiff_t>(end));
        merged.push_back(std::move(entry));
    }
    for (const auto& extra : extras) {
        std::vector<uint8_t> payload;
        if (!EnsureDonorLowBchLoaded(*lowCache, readBaseRange, extra.SourceHash,
                                     extra.DonorSzsOffset, extra.DonorSzsSize, payload) ||
            payload.size() != extra.ByteLength) {
            return false;
        }
        const auto it = std::find_if(merged.begin(), merged.end(),
                                     [&](const MergedEntry& m) { return m.Hash == extra.TargetHash; });
        if (it != merged.end()) {
            it->Bytes = std::move(payload);
        } else {
            merged.push_back({extra.TargetHash, 0U, std::move(payload)});
        }
    }
    std::sort(merged.begin(), merged.end(),
              [](const MergedEntry& a, const MergedEntry& b) { return a.Hash < b.Hash; });

    const uint32_t sfntOff = 32U + static_cast<uint32_t>(merged.size()) * 16U;
    const uint32_t dataOff = AlignUp32(sfntOff + hdr.SfntSize, kSarcEntryAlign);
    uint32_t cursor = 0U;
    std::vector<std::pair<uint32_t, uint32_t>> ranges(merged.size());
    for (size_t i = 0U; i < merged.size(); ++i) {
        cursor = AlignUp32(cursor, kSarcEntryAlign);
        ranges[i] = {cursor, cursor + static_cast<uint32_t>(merged[i].Bytes.size())};
        cursor += static_cast<uint32_t>(merged[i].Bytes.size());
    }
    const uint32_t totalSarcSize = AlignUp32(dataOff + cursor, 4U);

    std::vector<uint8_t> newSarc(totalSarcSize, 0U);
    std::memcpy(newSarc.data(), "SARC", 4U);
    newSarc[4] = 0x14U;
    newSarc[6] = 0xFFU;
    newSarc[7] = 0xFEU;
    WriteLe32At(newSarc, 8U, totalSarcSize);
    WriteLe32At(newSarc, 12U, dataOff);
    WriteLe32At(newSarc, 16U, 0x00000100U);
    std::memcpy(newSarc.data() + 20U, "SFAT", 4U);
    newSarc[24] = 0x0CU;
    newSarc[26] = static_cast<uint8_t>(merged.size() & 0xFFU);
    newSarc[27] = static_cast<uint8_t>((merged.size() >> 8U) & 0xFFU);
    WriteLe32At(newSarc, 28U, hdr.HashKey);
    for (size_t i = 0U; i < merged.size(); ++i) {
        const size_t p = 32U + i * 16U;
        WriteLe32At(newSarc, p, merged[i].Hash);
        WriteLe32At(newSarc, p + 4U, merged[i].Attr);
        WriteLe32At(newSarc, p + 8U, ranges[i].first);
        WriteLe32At(newSarc, p + 12U, ranges[i].second);
    }
    if (hdr.SfntOffset + hdr.SfntSize <= baseSarc.size()) {
        std::memcpy(newSarc.data() + sfntOff, baseSarc.data() + hdr.SfntOffset, hdr.SfntSize);
    } else {
        std::memcpy(newSarc.data() + sfntOff, "SFNT\x08\x00\x00\x00", 8U);
    }
    for (size_t i = 0U; i < merged.size(); ++i) {
        if (!merged[i].Bytes.empty()) {
            std::memcpy(newSarc.data() + dataOff + ranges[i].first,
                        merged[i].Bytes.data(), merged[i].Bytes.size());
        }
    }

    if (useFastYaz0Budget) {
        if (!CompressAlbwYaz0Fast(newSarc, outBytes, expectedVirtualSize) ||
            outBytes.size() > expectedVirtualSize) {
            return false;
        }
        outBytes.resize(static_cast<size_t>(expectedVirtualSize), 0U);
        return true;
    }
    EncodeAlbwYaz0Store(newSarc, outBytes);
    return outBytes.size() == expectedVirtualSize;
}

void BuildLegacyWorldLodFiles(const StarboardCtr::TitleRomFsReader& reader,
                              std::span<const uint8_t> courseRaw,
                              LegacyLodLayout layout,
                              const std::shared_ptr<SharedLowBchCache>& lowCache,
                              std::vector<StarboardCtr::TitleVirtualRomFsFile>& outFiles) {
    ByamlNode courseRoot;
    if (!ParseByaml(courseRaw, courseRoot)) {
        return;
    }
    const ByamlNode* setArr = courseRoot.Find("SET");
    if (setArr == nullptr || setArr->Type != ByamlType::Array) {
        return;
    }
    const bool useMainOff = (layout != LegacyLodLayout::FastYaz0LowNoMainOff);
    const bool skipOtherMainOff = (layout == LegacyLodLayout::StoreLowSkipOtherMainOff);
    const bool useFastYaz0 = (layout == LegacyLodLayout::FastYaz0LowNoMainOff);
    const uint64_t sarcCap = useFastYaz0 ? 5'400'000ULL : 10'500'000ULL;
    const float maxGap = useFastYaz0 ? 1.0F : 2.0F;

    struct AreaInfo {
        std::string Name;
        float PosX = 0.0F;
        float PosY = 0.0F;
        float PosZ = 0.0F;
        float MainOffX = 0.0F;
        float MainOffY = 0.0F;
        float MainOffZ = 0.0F;
        float HalfX = 16.0F;
        float HalfZ = 16.0F;
        std::string MainFld;
        std::set<std::string> ExistingLows;
        std::vector<uint8_t> StageByamlRaw;
        uint64_t SzsOffset = 0U;
        uint64_t SzsSize = 0U;
        SarcHeaderInfo SarcHdr{};
        bool HasSarcHdr = false;
    };
    struct DonorInfo {
        uint32_t Hash = 0U;
        uint32_t ByteLength = 0U;
        uint64_t SzsOffset = 0U;
        uint64_t SzsSize = 0U;
    };
    std::vector<AreaInfo> areas;
    areas.reserve(setArr->ArrayItems.size());
    std::unordered_map<std::string, DonorInfo> donorByLowName;

    for (const auto& entry : setArr->ArrayItems) {
        const ByamlNode* nmeNode = entry.Find("NME");
        const ByamlNode* posNode = entry.Find("POS");
        if (nmeNode == nullptr || nmeNode->Type != ByamlType::String ||
            posNode == nullptr || posNode->Type != ByamlType::Array ||
            posNode->ArrayItems.size() < 3U) {
            continue;
        }
        AreaInfo info;
        info.Name = nmeNode->StrValue;
        info.PosX = posNode->ArrayItems[0].AsFloat();
        info.PosY = posNode->ArrayItems[1].AsFloat();
        info.PosZ = posNode->ArrayItems[2].AsFloat();
        info.HalfX = (std::lround(info.PosX) % 32L == 0L) ? 32.0F : 16.0F;
        info.HalfZ = (std::lround(info.PosZ) % 32L == 0L) ? 32.0F : 16.0F;

        const std::string stagePath = "/World/Byaml/" + info.Name + "_stage.byaml";
        if (!ReadWholeBaseFile(reader, stagePath, info.StageByamlRaw)) {
            continue;
        }
        ByamlNode stageRoot;
        if (!ParseByaml(info.StageByamlRaw, stageRoot)) {
            continue;
        }
        const ByamlNode* objs = stageRoot.Find("Objs");
        if (objs != nullptr && objs->Type == ByamlType::Array) {
            for (const auto& obj : objs->ArrayItems) {
                const ByamlNode* idNode = obj.Find("ID");
                const ByamlNode* objNme = obj.Find("NME");
                if (idNode == nullptr || idNode->AsInt(-1) != 25 ||
                    objNme == nullptr || objNme->Type != ByamlType::String) {
                    continue;
                }
                const std::string& s = objNme->StrValue;
                if (s.starts_with("fld_")) {
                    if (s.ends_with("_low")) {
                        info.ExistingLows.insert(s);
                    } else if (info.MainFld.empty()) {
                        info.MainFld = s;
                        if (useMainOff) {
                            if (const ByamlNode* srt = obj.Find("SRT");
                                srt != nullptr && srt->Type == ByamlType::Array &&
                                srt->ArrayItems.size() >= 9U) {
                                info.MainOffX = srt->ArrayItems[6].AsFloat();
                                info.MainOffY = srt->ArrayItems[7].AsFloat();
                                info.MainOffZ = srt->ArrayItems[8].AsFloat();
                            }
                        }
                    }
                }
            }
        }
        if (!IsStandardHexTerrainName(info.MainFld)) {
            continue;
        }
        const std::string szsPath = "/Archive/" + info.Name + ".szs";
        if (reader.LocateFile(reader.Context, szsPath, &info.SzsOffset, &info.SzsSize) &&
            info.SzsSize >= 16U) {
            const size_t probeLen = static_cast<size_t>(std::min<uint64_t>(info.SzsSize, kSzsHeaderProbeBytes));
            std::vector<uint8_t> compPrefix(probeLen);
            std::vector<uint8_t> sarcPrefix;
            if (reader.ReadRange(reader.Context, info.SzsOffset, compPrefix) &&
                DecompressAlbwYaz0(compPrefix, sarcPrefix, kSzsHeaderDecompProbeBytes) &&
                ParseSarcHeader(sarcPrefix, info.SarcHdr)) {
                info.HasSarcHdr = true;
                for (const auto& lowName : info.ExistingLows) {
                    if (donorByLowName.contains(lowName)) {
                        continue;
                    }
                    const std::string bchPath = "World/MapActor/" + lowName + ".bch";
                    const uint32_t hash = CalcAlbwSarcHash(bchPath, info.SarcHdr.HashKey);
                    for (const auto& node : info.SarcHdr.Nodes) {
                        if (node.Hash == hash && node.DataEnd > node.DataStart) {
                            donorByLowName.emplace(
                                lowName,
                                DonorInfo{hash, node.DataEnd - node.DataStart, info.SzsOffset, info.SzsSize});
                            lowCache->WantedLowHashes.insert(hash);
                            break;
                        }
                    }
                }
            }
        }
        areas.push_back(std::move(info));
    }

    for (size_t i = 0U; i < areas.size(); ++i) {
        const AreaInfo& self = areas[i];
        if (!self.HasSarcHdr) {
            continue;
        }
        struct Candidate {
            bool IsCardinal = false;
            float DistSq = 0.0F;
            AlbwLowNeighbourInjection Inj;
            ExtraSarcEntrySpec SarcSpec;
        };
        std::vector<Candidate> candidates;
        const float selfWorldX = self.PosX + self.MainOffX;
        const float selfWorldZ = self.PosZ + self.MainOffZ;
        for (size_t j = 0U; j < areas.size(); ++j) {
            if (i == j) {
                continue;
            }
            const AreaInfo& other = areas[j];
            if (useMainOff && other.MainFld == self.MainFld) {
                continue;
            }
            if (skipOtherMainOff &&
                (std::fabs(other.MainOffX) > 0.5F ||
                 std::fabs(other.MainOffY) > 0.5F ||
                 std::fabs(other.MainOffZ) > 0.5F)) {
                continue;
            }
            const std::string lowName = other.MainFld + "_low";
            if (self.ExistingLows.contains(lowName)) {
                continue;
            }
            const auto lowIt = donorByLowName.find(lowName);
            if (lowIt == donorByLowName.end()) {
                continue;
            }
            const float otherWorldX = other.PosX + other.MainOffX;
            const float otherWorldY = other.PosY + other.MainOffY;
            const float otherWorldZ = other.PosZ + other.MainOffZ;
            const float dx = otherWorldX - selfWorldX;
            const float dz = otherWorldZ - selfWorldZ;
            const float gapX = std::fabs(dx) - (self.HalfX + other.HalfX);
            const float gapZ = std::fabs(dz) - (self.HalfZ + other.HalfZ);
            if (gapX > maxGap || gapZ > maxGap) {
                continue;
            }
            if (dx * dx + dz * dz < 16.0F) {
                continue;
            }
            const bool isCardinal =
                useMainOff && (gapX < -maxGap || gapZ < -maxGap);
            const DonorInfo& donor = lowIt->second;
            const uint32_t targetLowHash =
                useMainOff ? CalcAlbwSarcHash("World/MapActor/" + lowName + ".bch", self.SarcHdr.HashKey)
                           : donor.Hash;
            const float relX = otherWorldX - self.PosX;
            const float relY = otherWorldY - self.PosY;
            const float relZ = otherWorldZ - self.PosZ;
            ExtraSarcEntrySpec spec{};
            spec.TargetHash = targetLowHash;
            spec.SourceHash = donor.Hash;
            spec.ByteLength = donor.ByteLength;
            spec.DonorSzsOffset = donor.SzsOffset;
            spec.DonorSzsSize = donor.SzsSize;
            candidates.push_back({
                isCardinal,
                dx * dx + dz * dz,
                AlbwLowNeighbourInjection{lowName, relX, relY, relZ},
                spec,
            });
        }
        if (candidates.empty()) {
            continue;
        }
        std::sort(candidates.begin(), candidates.end(),
                  [useMainOff](const Candidate& a, const Candidate& b) {
                      if (useMainOff && a.IsCardinal != b.IsCardinal) {
                          return a.IsCardinal;
                      }
                      return a.DistSq < b.DistSq;
                  });
        std::vector<AlbwLowNeighbourInjection> chosenInj;
        std::vector<ExtraSarcEntrySpec> chosenSarc;
        uint32_t acceptedSarcUncomp = ComputeMergedSarcUncompressedSize(self.SarcHdr, chosenSarc);
        for (const auto& cand : candidates) {
            std::vector<ExtraSarcEntrySpec> trial = chosenSarc;
            trial.push_back(cand.SarcSpec);
            const uint32_t trialUncomp = ComputeMergedSarcUncompressedSize(self.SarcHdr, trial);
            if (trialUncomp > sarcCap) {
                continue;
            }
            chosenInj.push_back(cand.Inj);
            chosenSarc = std::move(trial);
            acceptedSarcUncomp = trialUncomp;
            lowCache->WantedLowHashes.insert(cand.SarcSpec.SourceHash);
        }
        if (chosenSarc.empty()) {
            continue;
        }
        std::vector<uint8_t> patchedByaml;
        if (!PatchAlbwStageByamlAddLowNeighbours(self.StageByamlRaw, chosenInj, patchedByaml)) {
            continue;
        }
        StarboardCtr::TitleVirtualRomFsFile byamlVf;
        byamlVf.Path = "/World/Byaml/" + self.Name + "_stage.byaml";
        byamlVf.VirtualSize = patchedByaml.size();
        byamlVf.StaticData = std::move(patchedByaml);
        outFiles.push_back(std::move(byamlVf));

        uint64_t expectedVirtualSize = 0U;
        if (useFastYaz0) {
            uint64_t extraRawBytes = 0U;
            for (const auto& spec : chosenSarc) {
                extraRawBytes += spec.ByteLength;
            }
            expectedVirtualSize =
                CalcLegacyC990BudgetSize(self.SzsSize, extraRawBytes, acceptedSarcUncomp);
        } else {
            expectedVirtualSize = CalcAlbwYaz0StoreSize(acceptedSarcUncomp);
        }
        const uint64_t baseOff = self.SzsOffset;
        const uint64_t baseSz = self.SzsSize;
        StarboardCtr::TitleVirtualRomFsFile szsVf;
        szsVf.Path = "/Archive/" + self.Name + ".szs";
        szsVf.VirtualSize = expectedVirtualSize;
        szsVf.LazyGenerator = [baseOff, baseSz, chosenSarc = std::move(chosenSarc), lowCache,
                               expectedVirtualSize, useFastYaz0](
                                  const StarboardCtr::TitleRomFsReadRangeFn& readRange,
                                  std::vector<uint8_t>& outSzs) -> bool {
            return SynthesizeLegacyMergedSzs(readRange, baseOff, baseSz, chosenSarc, lowCache,
                                             expectedVirtualSize, useFastYaz0, outSzs);
        };
        outFiles.push_back(std::move(szsVf));
    }
}

} // namespace

bool BuildAlbwLegacyOverworldLodVirtualRomFsFiles(
    const StarboardCtr::TitleRomFsReader& reader,
    uint32_t candidateIndex,
    std::vector<StarboardCtr::TitleVirtualRomFsFile>& outFiles) {
    if (candidateIndex >= static_cast<uint32_t>(LegacyLodLayout::Count) ||
        reader.LocateFile == nullptr || reader.ReadRange == nullptr) {
        return false;
    }
    const auto layout = static_cast<LegacyLodLayout>(candidateIndex);
    auto lowCache = std::make_shared<SharedLowBchCache>();
    std::vector<uint8_t> lightCourseRaw;
    std::vector<uint8_t> darkCourseRaw;
    if (ReadWholeBaseFile(reader, "/World/Byaml/FieldLight_course.byaml", lightCourseRaw)) {
        BuildLegacyWorldLodFiles(reader, lightCourseRaw, layout, lowCache, outFiles);
    }
    if (ReadWholeBaseFile(reader, "/World/Byaml/FieldDark_course.byaml", darkCourseRaw)) {
        BuildLegacyWorldLodFiles(reader, darkCourseRaw, layout, lowCache, outFiles);
    }
    return !outFiles.empty();
}

} // namespace StarboardTitle

#include "albw_overworld_lod.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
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
// 1-hop cardinal (edge-sharing) neighbours are seen 15-18 units deep at Very
// far (0.70F), past Nintendo's ~8-unit border-only _low.bch strip, so they
// receive the full visual BCH under "<main>_low.bch". Diagonal (corner-touching)
// neighbours only touch the extreme screen corner and keep lightweight _low.bch
// (falling back to full BCH only when an area ships no _low variant). Skipping
// 2-hop neighbours and compressing with fast Yaz0 cuts archive sizes, model
// counts, and border texture loads by 2-4x compared to 1-hop+2-hop store-Yaz0.
constexpr uint64_t kMaxExpandedAreaSarcBytes = 10'500'000ULL;
constexpr float kMaxNeighbourGapUnits = 2.0F; // Direct edge/corner (1-hop) neighbours
// Diagonal (corner-touching) neighbours whose Nintendo _low.bch is heavily
// cropped (< 100 KB) leave corner blue voids at Very far (0.70F), while their
// full visual BCHs (<= 650 KB, typically 0-4 textures) are cheap enough to
// upgrade without pulling in 1-2 MB village/castle meshes diagonally.
constexpr uint32_t kStrippedDiagLowMaxBytes = 100U * 1024U;
constexpr uint32_t kCheapDiagFullMaxBytes = 650U * 1024U;
constexpr size_t kSzsHeaderProbeBytes = 8192U;
constexpr size_t kSzsHeaderDecompProbeBytes = 4096U;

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
    // TargetHash is always the destination "_low.bch" path hash so ALBW sets
    // isLow=1 (skipping KCL collision and environment/lighting overrides while
    // keeping native cross-stage deduplication). SourceHash is the donor node
    // hash inside DonorSzs (either full "<main>.bch" or "<main>_low.bch").
    uint32_t TargetHash = 0U;
    uint32_t SourceHash = 0U;
    uint32_t ByteLength = 0U;
    uint64_t DonorSzsOffset = 0U;
    uint64_t DonorSzsSize = 0U;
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
                             uint32_t targetHash, uint64_t donorOffset, uint64_t donorSize,
                             std::vector<uint8_t>& outPayload) {
    {
        std::lock_guard<std::mutex> lock(cache.Mutex);
        if (const auto it = cache.ByHash.find(targetHash); it != cache.ByHash.end()) {
            outPayload = it->second;
            return true;
        }
    }

    // Decompress donor archive outside cache.Mutex so other threads are never
    // blocked by donor I/O, then cache every wanted _low BCH present inside it.
    std::vector<uint8_t> comp(static_cast<size_t>(donorSize));
    if (!readBaseRange(donorOffset, comp)) {
        return false;
    }
    std::vector<uint8_t> sarc;
    if (!DecompressAlbwYaz0(comp, sarc)) {
        return false;
    }
    SarcHeaderInfo hdr;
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
        if (node.Hash == targetHash || cache.WantedLowHashes.contains(node.Hash)) {
            cache.ByHash.emplace(
                node.Hash,
                std::vector<uint8_t>(sarc.begin() + static_cast<ptrdiff_t>(start),
                                     sarc.begin() + static_cast<ptrdiff_t>(end)));
        }
    }
    cache.LoadedDonorOffsets.insert(donorOffset);

    const auto it = cache.ByHash.find(targetHash);
    if (it == cache.ByHash.end()) {
        return false;
    }
    outPayload = it->second;
    return true;
}

bool SynthesizeMergedSzs(const StarboardCtr::TitleRomFsReadRangeFn& readBaseRange,
                         uint64_t baseSzsOffset, uint64_t baseSzsSize,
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

    // Fast hash-table Yaz0 compression runs off-thread inside the async RomFS
    // warm worker, keeping synthesized archives ~1.5-2.5 MB (close to vanilla
    // .szs sizes) so guest 16 KB ReadFile loops finish in ~100 calls instead of
    // ~900 and Yaz0 HLE decodes in <1 ms.
    if (!CompressAlbwYaz0Fast(newSarc, outBytes, expectedVirtualSize)) {
        return false;
    }
    if (outBytes.size() > expectedVirtualSize) {
        return false;
    }
    // Zero-pad tail to the deterministic virtual RomFS file size; sead::SZSDecompressor
    // stops as soon as decoded bytes reach the exact uncompressed size in the Yaz0 header.
    outBytes.resize(static_cast<size_t>(expectedVirtualSize), 0U);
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

void BuildWorldOverworldLodFiles(const StarboardCtr::TitleRomFsReader& reader,
                                 std::string_view worldPrefix,
                                 const std::shared_ptr<SharedLowBchCache>& lowCache,
                                 std::vector<StarboardCtr::TitleVirtualRomFsFile>& outFiles) {
    const std::string coursePath = std::string("/World/Byaml/") + std::string(worldPrefix) + "_course.byaml";
    std::vector<uint8_t> courseRaw;
    if (!ReadWholeBaseFile(reader, coursePath, courseRaw)) {
        return;
    }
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
                // Record donor offsets/sizes for every _low BCH already inside this SARC.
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
                // Record this area's own full visual BCH as a fallback donor for
                // areas that do not ship a dedicated _low.bch in RomFS.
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
            }
        }
        areas.push_back(std::move(info));
    }

    // For each area, handle 1-hop direct neighbours (gap <= 2 units):
    //  - Cardinal (edge-sharing) neighbours (gapX < -2 || gapZ < -2): supply
    //    the FULL visual BCH under "<other.MainFld>_low.bch" (upgrading
    //    Nintendo's cropped border-only _low.bch in-place if already present)
    //    so Very far (0.70F) never sees into hollow _low centers.
    //  - Diagonal (corner-touching) neighbours: keep/inject lightweight
    //    _low.bch, falling back to full visual BCH only for the few areas
    //    that ship no _low.bch in RomFS.
    // Keeping the "_low" name preserves ALBW's native isLow=1 path (no KCL
    // collision or lighting/env overrides).
    size_t patchedStageCount = 0U;
    size_t injectedTotal = 0U;
    size_t upgradedCardinalTotal = 0U;
    size_t injectedFallbackTotal = 0U;
    for (size_t i = 0U; i < areas.size(); ++i) {
        const AreaInfo& self = areas[i];
        if (!self.HasSarcHdr) {
            continue;
        }
        struct Candidate {
            bool IsCardinal = false;
            float DistSq = 0.0F;
            bool NeedsByamlInsert = true;
            bool IsFullDonor = false;
            AlbwLowNeighbourInjection Inj;
            ExtraSarcEntrySpec SarcSpec;
        };
        std::vector<Candidate> candidates;
        for (size_t j = 0U; j < areas.size(); ++j) {
            if (i == j) {
                continue;
            }
            const AreaInfo& other = areas[j];
            if (other.MainFld == self.MainFld) {
                continue;
            }
            const float dx = other.PosX - self.PosX;
            const float dy = other.PosY - self.PosY;
            const float dz = other.PosZ - self.PosZ;
            const float gapX = std::fabs(dx) - (self.HalfX + other.HalfX);
            const float gapZ = std::fabs(dz) - (self.HalfZ + other.HalfZ);
            if (gapX > kMaxNeighbourGapUnits || gapZ > kMaxNeighbourGapUnits) {
                continue;
            }
            // Skip duplicate or degenerate same-position aliases.
            if (dx * dx + dz * dz < 16.0F) {
                continue;
            }
            const bool isCardinal =
                (gapX < -kMaxNeighbourGapUnits || gapZ < -kMaxNeighbourGapUnits);
            const std::string lowName = other.MainFld + "_low";
            const bool alreadyHasLow = self.ExistingLows.contains(lowName);
            const uint32_t targetLowHash =
                CalcAlbwSarcHash("World/MapActor/" + lowName + ".bch", self.SarcHdr.HashKey);

            DonorInfo donor{};
            bool isFullDonor = false;
            if (isCardinal) {
                if (const auto fullIt = donorByFullName.find(other.MainFld);
                    fullIt != donorByFullName.end()) {
                    donor = fullIt->second;
                    isFullDonor = true;
                } else if (!alreadyHasLow) {
                    if (const auto lowIt = donorByLowName.find(lowName);
                        lowIt != donorByLowName.end()) {
                        donor = lowIt->second;
                    } else {
                        continue;
                    }
                } else {
                    continue;
                }
            } else {
                const auto lowIt = donorByLowName.find(lowName);
                const auto fullIt = donorByFullName.find(other.MainFld);
                const bool strippedLow =
                    (lowIt != donorByLowName.end() &&
                     lowIt->second.ByteLength < kStrippedDiagLowMaxBytes &&
                     fullIt != donorByFullName.end() &&
                     fullIt->second.ByteLength <= kCheapDiagFullMaxBytes);
                if (strippedLow) {
                    donor = fullIt->second;
                    isFullDonor = true;
                } else if (alreadyHasLow) {
                    continue;
                } else if (lowIt != donorByLowName.end()) {
                    donor = lowIt->second;
                } else if (fullIt != donorByFullName.end()) {
                    donor = fullIt->second;
                    isFullDonor = true;
                } else {
                    continue;
                }
            }
            candidates.push_back({
                isCardinal,
                dx * dx + dz * dz,
                !alreadyHasLow,
                isFullDonor,
                AlbwLowNeighbourInjection{lowName, dx, dy, dz},
                ExtraSarcEntrySpec{targetLowHash, donor.Hash, donor.ByteLength,
                                   donor.SzsOffset, donor.SzsSize},
            });
        }
        if (candidates.empty()) {
            continue;
        }
        std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
            if (a.IsCardinal != b.IsCardinal) {
                return a.IsCardinal;
            }
            return a.DistSq < b.DistSq;
        });

        std::vector<AlbwLowNeighbourInjection> chosenInj;
        std::vector<ExtraSarcEntrySpec> chosenSarc;
        uint32_t acceptedSarcUncomp = ComputeMergedSarcUncompressedSize(self.SarcHdr, chosenSarc);
        uint64_t addedRawBytes = 0ULL;
        for (const auto& cand : candidates) {
            std::vector<ExtraSarcEntrySpec> trial = chosenSarc;
            trial.push_back(cand.SarcSpec);
            const uint32_t trialUncomp = ComputeMergedSarcUncompressedSize(self.SarcHdr, trial);
            if (trialUncomp > kMaxExpandedAreaSarcBytes) {
                continue;
            }
            if (cand.NeedsByamlInsert) {
                chosenInj.push_back(cand.Inj);
            }
            chosenSarc = std::move(trial);
            acceptedSarcUncomp = trialUncomp;
            addedRawBytes += cand.SarcSpec.ByteLength;
            lowCache->WantedLowHashes.insert(cand.SarcSpec.SourceHash);
            if (cand.IsCardinal && cand.IsFullDonor) {
                ++upgradedCardinalTotal;
            } else if (cand.IsFullDonor) {
                ++injectedFallbackTotal;
            }
        }
        if (chosenSarc.empty()) {
            continue;
        }

        if (!chosenInj.empty()) {
            std::vector<uint8_t> patchedByaml;
            if (!PatchAlbwStageByamlAddLowNeighbours(self.StageByamlRaw, chosenInj, patchedByaml)) {
                continue;
            }
            StarboardCtr::TitleVirtualRomFsFile byamlFile;
            byamlFile.Path = "/World/Byaml/" + self.Name + "_stage.byaml";
            byamlFile.VirtualSize = patchedByaml.size();
            byamlFile.StaticData = std::move(patchedByaml);
            outFiles.push_back(std::move(byamlFile));
        }

        const uint64_t expectedVirtualSize =
            CalcAlbwYaz0CompressedBudgetSize(self.SzsSize, addedRawBytes, acceptedSarcUncomp);
        const uint64_t baseOff = self.SzsOffset;
        const uint64_t baseSz = self.SzsSize;
        StarboardCtr::TitleVirtualRomFsFile szsFile;
        szsFile.Path = "/Archive/" + self.Name + ".szs";
        szsFile.VirtualSize = expectedVirtualSize;
        szsFile.LazyGenerator = [baseOff, baseSz, chosenSarc = std::move(chosenSarc), lowCache,
                                 expectedVirtualSize](
                                    const StarboardCtr::TitleRomFsReadRangeFn& readRange,
                                    std::vector<uint8_t>& outSzs) -> bool {
            return SynthesizeMergedSzs(readRange, baseOff, baseSz, chosenSarc, lowCache,
                                       expectedVirtualSize, outSzs);
        };
        outFiles.push_back(std::move(szsFile));

        ++patchedStageCount;
        injectedTotal += chosenInj.size();
    }
    if (patchedStageCount > 0U) {
        std::fprintf(stderr,
                     "ALBW_OVERWORLD_LOD world=%.*s patched_areas=%zu injected_models=%zu cardinal_full=%zu diag_fallback_full=%zu\n",
                     static_cast<int>(worldPrefix.size()), worldPrefix.data(),
                     patchedStageCount, injectedTotal, upgradedCardinalTotal, injectedFallbackTotal);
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
    outBytes.clear();
    outBytes.reserve(static_cast<size_t>(totalSize));
    outBytes.push_back('Y');
    outBytes.push_back('a');
    outBytes.push_back('z');
    outBytes.push_back('0');
    const uint32_t sz = static_cast<uint32_t>(raw.size());
    outBytes.push_back(static_cast<uint8_t>((sz >> 24U) & 0xFFU));
    outBytes.push_back(static_cast<uint8_t>((sz >> 16U) & 0xFFU));
    outBytes.push_back(static_cast<uint8_t>((sz >> 8U) & 0xFFU));
    outBytes.push_back(static_cast<uint8_t>(sz & 0xFFU));
    for (int i = 0; i < 8; ++i) {
        outBytes.push_back(0U);
    }
    size_t pos = 0U;
    while (pos < raw.size()) {
        outBytes.push_back(0xFFU);
        const size_t chunk = std::min<size_t>(8U, raw.size() - pos);
        outBytes.insert(outBytes.end(),
                        raw.begin() + static_cast<ptrdiff_t>(pos),
                        raw.begin() + static_cast<ptrdiff_t>(pos + chunk));
        pos += chunk;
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

void BuildAlbwOverworldLodVirtualRomFsFiles(
    const StarboardCtr::TitleRomFsReader& reader,
    std::vector<StarboardCtr::TitleVirtualRomFsFile>& outFiles) {
    if (reader.LocateFile == nullptr || reader.ReadRange == nullptr) {
        return;
    }
    auto lowCache = std::make_shared<SharedLowBchCache>();
    BuildWorldOverworldLodFiles(reader, "FieldLight", lowCache, outFiles);
    BuildWorldOverworldLodFiles(reader, "FieldDark", lowCache, outFiles);
}

} // namespace StarboardTitle

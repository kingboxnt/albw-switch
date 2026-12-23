#pragma once

#include "starboard_title_hooks.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace StarboardTitle {

// Standard SARC path hash (multiplier 0x65).
[[nodiscard]] uint32_t CalcAlbwSarcHash(std::string_view name, uint32_t key = 0x65U) noexcept;

// Computes exact store-mode Yaz0 byte length for an uncompressed payload of `uncompSize` bytes.
[[nodiscard]] uint64_t CalcAlbwYaz0StoreSize(uint64_t uncompSize) noexcept;

// Computes a deterministic padded virtual size for a fast-compressed Yaz0 archive
// derived from an original compressed archive of `origSzsSize` bytes plus `extraRawBytes`.
[[nodiscard]] uint64_t CalcAlbwYaz0CompressedBudgetSize(uint64_t origSzsSize,
                                                        uint64_t extraRawBytes,
                                                        uint64_t newUncompSize) noexcept;

// Decompresses a Yaz0 stream (or copies raw bytes if not Yaz0) up to `maxOutBytes`.
[[nodiscard]] bool DecompressAlbwYaz0(std::span<const uint8_t> input,
                                      std::vector<uint8_t>& outBytes,
                                      size_t maxOutBytes = static_cast<size_t>(-1));

// Encodes `raw` into a valid Yaz0 store-mode stream (deterministic size, >1 GB/s HLE decode).
void EncodeAlbwYaz0Store(std::span<const uint8_t> raw, std::vector<uint8_t>& outBytes);

// Fast hash-table Yaz0 compressor (keeps synthesized archives close to vanilla .szs size).
// When `maxBudgetBytes` is non-zero and fast 1-slot hashing exceeds the budget,
// automatically retries with deeper 4-way hash probing.
[[nodiscard]] bool CompressAlbwYaz0Fast(std::span<const uint8_t> raw,
                                        std::vector<uint8_t>& outBytes,
                                        uint64_t maxBudgetBytes = 0U);

struct AlbwLowNeighbourInjection {
    std::string LowModelName; // e.g. "fld_o_11_low"
    float Dx = 0.0F;
    float Dy = 0.0F;
    float Dz = 0.0F;
};

struct AlbwBchClipStats {
    uint32_t MeshCount = 0U;
    uint32_t OrigTriangles = 0U;
    uint32_t KeptTriangles = 0U;
    uint32_t OrigChunks = 0U;
    uint32_t LiveChunks = 0U;
    uint32_t HiddenNodes = 0U;
    uint32_t UpdatedSubMeshes = 0U;
    uint32_t CollapsedDeadBvhs = 0U;
};

struct AlbwBchDonorClipParams {
    float DonorHalfX = 16.0F;
    float DonorHalfZ = 16.0F;
    float ViewerHalfX = 16.0F;
    float ViewerHalfZ = 16.0F;
    float RelX = 0.0F; // donorWorldPos.x - viewerWorldPos.x
    float RelY = 0.0F; // donorWorldPos.y - viewerWorldPos.y
    float RelZ = 0.0F; // donorWorldPos.z - viewerWorldPos.z
    float BorderGroundY = 0.0F;
    float ViewerSouthGroundY = 0.0F;
    float SeamMargin = 1.5F;
    float SeamHeightAllowance = 0.5F;
    float BandDist = 22.0F;
    float BandDiagDist = 28.0F;
    float BandNorth = 30.0F;
    float BandSouth = 20.0F;
    float BandSide = 34.0F;
    float SouthHeightCap = 4.5F;
    bool SkipShadowMaterials = true;
};

struct AlbwBchCoveredRegion {
    float MinX = 0.0F;
    float MaxX = 0.0F;
    float MinZ = 0.0F;
    float MaxZ = 0.0F;
};

struct AlbwBchSelfSkirtClipParams {
    static constexpr uint32_t kCoveredSideWest = 1U;
    static constexpr uint32_t kCoveredSideEast = 2U;
    static constexpr uint32_t kCoveredSideNorth = 4U;
    static constexpr uint32_t kCoveredSideSouth = 8U;

    float SelfHalfX = 16.0F;
    float SelfHalfZ = 16.0F;
    float SkirtMargin = 0.35F;
    uint32_t CoveredSidesMask = 0U;
    std::span<const AlbwBchCoveredRegion> CoveredRegions;
};

struct AlbwViewerGroundGrid {
    float HalfX = 16.0F;
    float HalfZ = 16.0F;
    int GridW = 0;
    int GridH = 0;
    std::vector<float> MaxY;
    float SouthEdgeGroundY = 0.0F;

    [[nodiscard]] float EstimateBorderGroundY(float donorMinX, float donorMaxX,
                                              float donorMinZ, float donorMaxZ) const;
};

// Extracts a 1-unit surface-max ground height grid from a viewer's MainFld.bch
// (excluding soft foliage/prop/shadow/VR materials and deep Lorule chasm floors).
[[nodiscard]] bool BuildAlbwViewerGroundGrid(std::span<const uint8_t> mainBchBytes,
                                             float selfHalfX, float selfHalfZ,
                                             AlbwViewerGroundGrid& outGrid);

// In-place H3D BCH triangle clipper for 1-hop full donor terrain models:
// filters triangles with Rules A/B/C/D, compacts surviving indices in each L3
// chunk, pads trailing dropped slots with degenerate triangles (safe under
// ALBW's L3 span coalescer), updates L3 counts and sub-mesh 0x228, refits L2
// AABBs bottom-up across L1, and clears nodevis bits for fully empty nodes.
[[nodiscard]] bool ClipFieldBchDonorInPlace(std::span<uint8_t> bchBytes,
                                            const AlbwBchDonorClipParams& params,
                                            AlbwBchClipStats* outStats = nullptr);

// In-place H3D BCH clipper for the viewer's own MainFld.bch: drops skirt
// triangles extending past SelfHalfX/SelfHalfZ + SkirtMargin on sides covered
// by mounted clipped-full 1-hop neighbours (collision in .kcl is untouched).
[[nodiscard]] bool ClipFieldBchSelfSkirtsInPlace(std::span<uint8_t> bchBytes,
                                                 const AlbwBchSelfSkirtClipParams& params,
                                                 AlbwBchClipStats* outStats = nullptr);

// Patches a little-endian BYAML v1 stage file by appending missing ID=25 TYP=7
// neighbour terrain actors (matching native LNK/CLP/ARG/FLG/SRT schema) and
// updating SRT.y for existing matching ID=25 actors when requested.
[[nodiscard]] bool PatchAlbwStageByamlAddLowNeighbours(
    std::span<const uint8_t> rawByaml,
    std::span<const AlbwLowNeighbourInjection> additions,
    std::vector<uint8_t>& outByaml);

// Synthesizes virtual RomFS overrides for Hyrule (FieldLight) and Lorule
// (FieldDark) overworld stages so Far / Very Far camera views display clipped
// full-detail 1-hop neighbours and pure low-LOD (*_low.bch) 2-hop backdrops
// sourced strictly from the player's own base RomFS image.
void BuildAlbwOverworldLodVirtualRomFsFiles(
    const StarboardCtr::TitleRomFsReader& reader,
    std::vector<StarboardCtr::TitleVirtualRomFsFile>& outFiles);

// Same as BuildAlbwOverworldLodVirtualRomFsFiles, with an optional on-disk
// binary cache path (empty disables disk caching) keyed by course BYAML hash
// and base RomFS offsets to avoid cold-boot synchronous RomFS scans.
void BuildAlbwOverworldLodVirtualRomFsFilesCached(
    const StarboardCtr::TitleRomFsReader& reader,
    std::string_view cachePath,
    std::vector<StarboardCtr::TitleVirtualRomFsFile>& outFiles);

// On-demand legacy virtual RomFS builder for rescuing savestates created under
// earlier ALBW v0.1.1-dev / v0.2.0-preview overworld LOD layouts. Zero boot cost.
[[nodiscard]] bool BuildAlbwLegacyOverworldLodVirtualRomFsFiles(
    const StarboardCtr::TitleRomFsReader& reader,
    uint32_t candidateIndex,
    std::vector<StarboardCtr::TitleVirtualRomFsFile>& outFiles);

} // namespace StarboardTitle

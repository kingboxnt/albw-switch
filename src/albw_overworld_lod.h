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

// Patches a little-endian BYAML v1 stage file by appending ID=25 TYP=7 low-LOD
// neighbour terrain actors (matching native LNK/CLP/ARG/FLG/SRT schema).
[[nodiscard]] bool PatchAlbwStageByamlAddLowNeighbours(
    std::span<const uint8_t> rawByaml,
    std::span<const AlbwLowNeighbourInjection> additions,
    std::vector<uint8_t>& outByaml);

// Synthesizes virtual RomFS overrides for Hyrule (FieldLight) and Lorule
// (FieldDark) overworld stages so Far / Very Far camera views display missing
// cardinal & diagonal neighbouring low-LOD terrain models sourced strictly from
// the player's own base RomFS image.
void BuildAlbwOverworldLodVirtualRomFsFiles(
    const StarboardCtr::TitleRomFsReader& reader,
    std::vector<StarboardCtr::TitleVirtualRomFsFile>& outFiles);

} // namespace StarboardTitle

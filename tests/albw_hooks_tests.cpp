#include "albw_hooks_entry.h"
#include "albw_overworld_lod.h"
#include "albw_runtime_hooks.h"
#include "albw_text_patches.h"
#include "albw_texture_cosmetics.h"
#include "albw_title_hooks.h"
#include "starboard_config_defaults.h"
#include "starboard_title_ui_i18n.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace {

using namespace StarboardTitle;
using StarboardCtr::HdRumblePreset;

int gFailures = 0;

void Require(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++gFailures;
    }
}

[[nodiscard]] bool ApproxEqual(float a, float b, float eps = 1e-4F) {
    return std::fabs(a - b) <= eps;
}

struct RecordedRumble {
    HdRumblePreset Preset = HdRumblePreset::None;
    float Left = 0.0F;
    float Right = 0.0F;
};

struct RumbleRecorder {
    static inline bool Enabled = true;
    static inline std::vector<RecordedRumble> Events{};

    static void Reset(bool enabled = true) {
        Enabled = enabled;
        Events.clear();
    }

    static bool IsEnabled() { return Enabled; }

    static void OnTrigger(HdRumblePreset preset, float left, float right) {
        Events.push_back({preset, left, right});
    }
};

struct FakeState {
    std::array<uint32_t, 16> r{};
};

struct FakeMemory {
    std::unordered_map<uint32_t, uint8_t> Bytes;
    uint64_t Reads = 0;
    uint64_t Writes = 0;

    void MapRange(uint32_t start, size_t size) {
        for (size_t i = 0; i < size; ++i) {
            Bytes.try_emplace(start + static_cast<uint32_t>(i), uint8_t{0U});
        }
    }

    bool IsMapped(uint32_t addr, size_t size) const noexcept {
        for (size_t i = 0; i < size; ++i) {
            if (!Bytes.contains(addr + static_cast<uint32_t>(i))) return false;
        }
        return true;
    }

    bool Read8(uint32_t addr, uint8_t* out) noexcept {
        ++Reads;
        const auto it = Bytes.find(addr);
        if (it == Bytes.end()) return false;
        *out = it->second;
        return true;
    }

    bool Read16(uint32_t addr, uint16_t* out) noexcept {
        ++Reads;
        uint8_t b[2]{};
        for (uint32_t i = 0U; i < 2U; ++i) {
            const auto it = Bytes.find(addr + i);
            if (it == Bytes.end()) return false;
            b[i] = it->second;
        }
        std::memcpy(out, b, sizeof(b));
        return true;
    }

    bool Read32(uint32_t addr, uint32_t* out) noexcept {
        ++Reads;
        uint8_t b[4]{};
        for (uint32_t i = 0U; i < 4U; ++i) {
            const auto it = Bytes.find(addr + i);
            if (it == Bytes.end()) return false;
            b[i] = it->second;
        }
        std::memcpy(out, b, sizeof(b));
        return true;
    }

    bool WriteHostBytes(uint32_t addr, std::span<const uint8_t> data) noexcept {
        ++Writes;
        for (size_t i = 0; i < data.size(); ++i) {
            if (!Bytes.contains(addr + static_cast<uint32_t>(i))) return false;
        }
        for (size_t i = 0; i < data.size(); ++i) {
            Bytes[addr + static_cast<uint32_t>(i)] = data[i];
        }
        return true;
    }

    bool Write8(uint32_t addr, uint8_t val) noexcept {
        const std::array<uint8_t, 1> b{val};
        return WriteHostBytes(addr, b);
    }

    bool Write16(uint32_t addr, uint16_t val) noexcept {
        std::array<uint8_t, 2> b{};
        std::memcpy(b.data(), &val, sizeof(val));
        return WriteHostBytes(addr, b);
    }

    bool Write32(uint32_t addr, uint32_t val) noexcept {
        std::array<uint8_t, 4> b{};
        std::memcpy(b.data(), &val, sizeof(val));
        return WriteHostBytes(addr, b);
    }

    void PutU8(uint32_t addr, uint8_t v) { Bytes[addr] = v; }

    void PutU16(uint32_t addr, uint16_t v) {
        MapRange(addr, 2U);
        std::array<uint8_t, 2> b{};
        std::memcpy(b.data(), &v, sizeof(v));
        Bytes[addr] = b[0];
        Bytes[addr + 1U] = b[1];
    }

    void PutS16(uint32_t addr, int16_t v) {
        uint16_t u = 0U;
        std::memcpy(&u, &v, sizeof(u));
        PutU16(addr, u);
    }

    void PutU32(uint32_t addr, uint32_t v) {
        MapRange(addr, 4U);
        std::array<uint8_t, 4> b{};
        std::memcpy(b.data(), &v, sizeof(v));
        for (size_t i = 0U; i < 4U; ++i) {
            Bytes[addr + static_cast<uint32_t>(i)] = b[i];
        }
    }

    void PutS32(uint32_t addr, int32_t v) {
        uint32_t u = 0U;
        std::memcpy(&u, &v, sizeof(u));
        PutU32(addr, u);
    }

    void PutF32(uint32_t addr, float v) {
        PutU32(addr, std::bit_cast<uint32_t>(v));
    }

    uint8_t GetU8(uint32_t addr) const { return Bytes.at(addr); }

    uint16_t GetU16(uint32_t addr) const {
        uint8_t b[2]{Bytes.at(addr), Bytes.at(addr + 1U)};
        uint16_t v = 0U;
        std::memcpy(&v, b, sizeof(v));
        return v;
    }

    uint32_t GetU32(uint32_t addr) const {
        uint8_t b[4]{Bytes.at(addr), Bytes.at(addr + 1U),
                     Bytes.at(addr + 2U), Bytes.at(addr + 3U)};
        uint32_t v = 0U;
        std::memcpy(&v, b, sizeof(v));
        return v;
    }

    float GetF32(uint32_t addr) const {
        return std::bit_cast<float>(GetU32(addr));
    }

    StarboardCtr::TitleCheatMemory AsBridge() noexcept {
        StarboardCtr::TitleCheatMemory bridge{};
        bridge.Context = this;
        bridge.IsMappedFn = [](void* ctx, uint32_t addr, size_t size) noexcept {
            return static_cast<FakeMemory*>(ctx)->IsMapped(addr, size);
        };
        bridge.Read8Fn = [](void* ctx, uint32_t addr, uint8_t* out) noexcept {
            return static_cast<FakeMemory*>(ctx)->Read8(addr, out);
        };
        bridge.Read16Fn = [](void* ctx, uint32_t addr, uint16_t* out) noexcept {
            return static_cast<FakeMemory*>(ctx)->Read16(addr, out);
        };
        bridge.Read32Fn = [](void* ctx, uint32_t addr, uint32_t* out) noexcept {
            return static_cast<FakeMemory*>(ctx)->Read32(addr, out);
        };
        bridge.Write8Fn = [](void* ctx, uint32_t addr, uint8_t v) noexcept {
            return static_cast<FakeMemory*>(ctx)->Write8(addr, v);
        };
        bridge.Write16Fn = [](void* ctx, uint32_t addr, uint16_t v) noexcept {
            return static_cast<FakeMemory*>(ctx)->Write16(addr, v);
        };
        bridge.Write32Fn = [](void* ctx, uint32_t addr, uint32_t v) noexcept {
            return static_cast<FakeMemory*>(ctx)->Write32(addr, v);
        };
        bridge.WriteHostBytesFn = [](void* ctx, uint32_t addr,
                                     std::span<const uint8_t> data) noexcept {
            return static_cast<FakeMemory*>(ctx)->WriteHostBytes(addr, data);
        };
        return bridge;
    }
};

struct SyntheticAlbw {
    FakeMemory Mem;
    const AlbwRuntimeHooks::BuildInfo& Build;

    // Heap addresses for synthetic guest subsystems.
    static constexpr uint32_t kRenderCamStereo = 0x09000000U;
    static constexpr uint32_t kRenderCamMgr = 0x09010000U;
    static constexpr uint32_t kCameraMgr = 0x09020000U;
    static constexpr uint32_t kGameCamera = 0x09030000U;
    static constexpr uint32_t kLookAtCamera =
        kGameCamera + AlbwRuntimeHooks::kLookAtToGameCameraDelta;
    static constexpr uint32_t kCameraStateMgr = 0x09040000U;
    static constexpr uint32_t kCameraQuake = 0x09050000U;
    static constexpr uint32_t kEventMgr = 0x09060000U;
    static constexpr uint32_t kEventSlotBase = 0x09070000U;
    static constexpr uint32_t kStageMgr = 0x09080000U;
    static constexpr uint32_t kPlayerMgr = 0x09090000U;
    static constexpr uint32_t kPlayerData = 0x090A0000U;
    static constexpr uint32_t kPlayerAction = 0x090B0000U;
    static constexpr uint32_t kEnergyGauge = 0x090C0000U;
    static constexpr uint32_t kPlayerWallCtrl = 0x090D0000U;

    explicit SyntheticAlbw(size_t buildIndex)
        : Build(AlbwRuntimeHooks::kKnownBuilds[buildIndex]) {
        // Simulate contiguous mapped .text/.rodata across all candidate build
        // probe addresses before writing this region's exact 10-word signature.
        for (const auto& candidate : AlbwRuntimeHooks::kKnownBuilds) {
            for (const auto& word : candidate.Words) {
                Mem.PutU32(word.Address, 0xE1A00000U);
            }
        }
        // 10-word region signature.
        for (const auto& [addr, word] : Build.Words) {
            Mem.PutU32(addr, word);
        }

        // Vtable slots initialized to original target PCs.
        Mem.PutU32(Build.RenderCameraStereoGetCameraSlot,
                   Build.RenderCameraStereoGetCameraOrigPc);
        Mem.PutU32(Build.LookAtCameraDoUpdateMatrixSlot,
                   Build.LookAtCameraDoUpdateMatrixOrigPc);

        // RenderCameraStereo & RenderCameraMgr frustum fields.
        Mem.PutF32(kRenderCamStereo + AlbwRuntimeHooks::kCamProjRM01Offset, 2.50F);
        Mem.PutF32(kRenderCamStereo + AlbwRuntimeHooks::kCamProjRM10Offset, 1.50F);
        Mem.PutF32(kRenderCamStereo + AlbwRuntimeHooks::kCamProjLM10Offset, -1.50F);
        Mem.PutF32(kRenderCamStereo + AlbwRuntimeHooks::kCamProjLM01Offset, 2.50F);
        Mem.PutF32(kRenderCamMgr + AlbwRuntimeHooks::kRenderCamMgrCullFarOffset, 4000.0F);
        // Simulate real VRAM PICA command buffer pointer at RenderCamMgr+0x2C04 (must never be touched!).
        Mem.PutU32(kRenderCamMgr + 0x2C04U, 0x1F120120U);

        // CameraMgr -> GameCamera -> LookAtCamera / CameraStateMgr / CameraQuake.
        Mem.PutU32(Build.CameraMgrStaticPtr, kCameraMgr);
        Mem.PutU32(kCameraMgr + AlbwRuntimeHooks::kCameraMgrGameCameraOffset, kGameCamera);
        Mem.PutU32(kGameCamera, Build.GameCameraVtable);
        Mem.PutU32(kGameCamera + AlbwRuntimeHooks::kGameCameraStateMgrOffset, kCameraStateMgr);
        Mem.PutU32(kGameCamera + AlbwRuntimeHooks::kGameCameraWallMergeFlagOffset, 0U);
        Mem.PutU32(kGameCamera + AlbwRuntimeHooks::kGameCameraQuakeOffset, kCameraQuake);
        Mem.PutU32(kCameraStateMgr + AlbwRuntimeHooks::kCameraStateMgrNormalOffset, 0x0A001000U);
        Mem.PutU32(kCameraStateMgr + AlbwRuntimeHooks::kCameraStateMgrCurrentOffset, 0x0A001000U);
        SetCameraVectors(0.0F, 100.0F, 200.0F, 0.0F, 0.0F, 0.0F);

        // CameraQuake (inactive by default).
        Mem.MapRange(kCameraQuake, 0x60U);
        Mem.PutU32(kCameraQuake, Build.CameraQuakeVtable);
        Mem.PutU8(kCameraQuake + AlbwRuntimeHooks::kCameraQuakeActiveMaskOffset, 0U);

        // EventMgr (no active events).
        Mem.MapRange(kEventMgr, 0x60U);
        Mem.PutU32(Build.EventMgrStaticPtr, kEventMgr);
        Mem.PutS32(kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 0);
        for (uint32_t i = 0U; i < AlbwRuntimeHooks::kEventMgrSlotCount; ++i) {
            const uint32_t slotAddr = kEventSlotBase + i * 0x200U;
            Mem.PutU32(kEventMgr + AlbwRuntimeHooks::kEventMgrSlotsOffset + i * 4U, slotAddr);
            Mem.PutU8(slotAddr + AlbwRuntimeHooks::kEventSlotActiveFlagOffset, 0U);
        }

        // StageMgr (Hyrule FieldLight, area 0).
        Mem.MapRange(kStageMgr, 0x30U);
        Mem.PutU32(Build.StageMgrStaticPtr, kStageMgr);
        Mem.PutU8(kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
        Mem.PutS32(kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 0);

        // PlayerMgr -> PlayerData & PlayerAction & EnergyGauge & WallCtrl.
        Mem.PutU32(Build.PlayerMgrStaticPtr, kPlayerMgr);
        Mem.PutU32(kPlayerMgr + AlbwRuntimeHooks::kPlayerMgrDataOffset, kPlayerData);
        Mem.PutU32(kPlayerMgr + AlbwRuntimeHooks::kPlayerMgrActionOffset, kPlayerAction);
        Mem.PutU32(kPlayerMgr + AlbwRuntimeHooks::kPlayerMgrWallCtrlOffset, kPlayerWallCtrl);
        Mem.PutU32(kPlayerWallCtrl + AlbwRuntimeHooks::kWallCtrlScaleOffset,
                   AlbwRuntimeHooks::kFloatOneBits);
        Mem.PutU16(kPlayerData + AlbwRuntimeHooks::kPlayerDataRupeesOffset, 123U);
        Mem.PutU8(kPlayerData + AlbwRuntimeHooks::kPlayerDataHpOffset, 24U);
        Mem.PutU8(kPlayerData + AlbwRuntimeHooks::kPlayerDataMaxHpOffset, 24U);
        Mem.PutU32(kPlayerData + AlbwRuntimeHooks::kPlayerDataEnergyGaugeOffset, kEnergyGauge);
        Mem.PutF32(kEnergyGauge + AlbwRuntimeHooks::kEnergyGaugeValueOffset, 250.0F);
        Mem.PutU32(kEnergyGauge + AlbwRuntimeHooks::kEnergyGaugeDelayOffset, 30U);
        Mem.PutU8(kEnergyGauge + AlbwRuntimeHooks::kEnergyGaugeHasScrollOffset, 0U);
        Mem.PutS16(kPlayerAction + AlbwRuntimeHooks::kPlayerActionIdOffset, 0);
        Mem.PutU8(kPlayerAction + AlbwRuntimeHooks::kPlayerActionInvincibleOffset, 0U);

        // PlayerAction 178-entry descriptor table in .data: seed native bit 0x100
        // on the exact 98 natively-invulnerable entries and distinct non-0x100 bits
        // on every entry to prove Invincible toggles bit 0x100 cleanly.
        if (Build.ActionTableAddr != 0U) {
            Mem.MapRange(Build.ActionTableAddr,
                         AlbwRuntimeHooks::kActionTableEntryCount *
                             AlbwRuntimeHooks::kActionTableEntryStride);
            for (uint32_t i = 0U; i < AlbwRuntimeHooks::kActionTableEntryCount; ++i) {
                const uint32_t baseFlags = 0x000328A5U & ~AlbwRuntimeHooks::kActionFlagInvulnerable;
                const uint32_t flags =
                    AlbwRuntimeHooks::IsNativeInvulnerableAction(i)
                        ? (baseFlags | AlbwRuntimeHooks::kActionFlagInvulnerable)
                        : baseFlags;
                Mem.PutU32(Build.ActionTableAddr +
                               i * AlbwRuntimeHooks::kActionTableEntryStride +
                               AlbwRuntimeHooks::kActionTableFlagsOffset,
                           flags);
            }
        }
    }

    void SetCameraVectors(float px, float py, float pz, float ax, float ay, float az) {
        Mem.PutF32(kLookAtCamera + AlbwRuntimeHooks::kLookAtPosOffset + 0U, px);
        Mem.PutF32(kLookAtCamera + AlbwRuntimeHooks::kLookAtPosOffset + 4U, py);
        Mem.PutF32(kLookAtCamera + AlbwRuntimeHooks::kLookAtPosOffset + 8U, pz);
        Mem.PutF32(kLookAtCamera + AlbwRuntimeHooks::kLookAtAtOffset + 0U, ax);
        Mem.PutF32(kLookAtCamera + AlbwRuntimeHooks::kLookAtAtOffset + 4U, ay);
        Mem.PutF32(kLookAtCamera + AlbwRuntimeHooks::kLookAtAtOffset + 8U, az);
    }

    void SetQuakeSlot(size_t slot, bool maskBit, uint16_t totalFrames, float amp,
                      uint16_t remainingFrames, uint16_t remainingDelay) {
        uint8_t mask = Mem.GetU8(kCameraQuake + AlbwRuntimeHooks::kCameraQuakeActiveMaskOffset);
        if (maskBit) {
            mask = static_cast<uint8_t>(mask | (1U << slot));
        } else {
            mask = static_cast<uint8_t>(mask & ~(1U << slot));
        }
        Mem.PutU8(kCameraQuake + AlbwRuntimeHooks::kCameraQuakeActiveMaskOffset, mask);
        const uint32_t base =
            kCameraQuake + AlbwRuntimeHooks::kCameraQuakeSlotsOffset +
            static_cast<uint32_t>(slot) * AlbwRuntimeHooks::kCameraQuakeSlotStride;
        Mem.PutU16(base + AlbwRuntimeHooks::kQuakeSlotTotalFramesOffset, totalFrames);
        Mem.PutF32(base + AlbwRuntimeHooks::kQuakeSlotAmpOffset, amp);
        Mem.PutU16(base + AlbwRuntimeHooks::kQuakeSlotRemainingFramesOffset, remainingFrames);
        Mem.PutU16(base + AlbwRuntimeHooks::kQuakeSlotRemainingDelayOffset, remainingDelay);
    }
};

void TestSignaturesAndRegionDetection() {
    for (const AlbwBuildInfo& b : kAlbwKnownBuilds) {
        const auto& s = b.Segments;
        Require(s.HasValidSegments() &&
                    s.IsRodataAddress(b.RenderCameraStereoGetCameraSlot) &&
                    s.IsRodataAddress(b.LookAtCameraDoUpdateMatrixSlot) &&
                    s.IsRodataAddress(b.GameCameraVtable) &&
                    s.IsRodataAddress(b.CameraQuakeVtable) &&
                    s.IsRodataAddress(b.FieldMapVtable) &&
                    s.IsRodataAddress(b.PauseMenuVtableSlot) &&
                    s.IsRodataAddress(b.BorderPreloadTriggerVtableSlot) &&
                    s.IsRodataAddress(b.DungeonMapVtable) &&
                    s.IsRodataAddress(b.CullMgrVtable),
                "all vtable addresses must lie inside CodeSegmentMap .rodata");
        Require(s.IsTextAddress(b.RenderCameraStereoGetCameraOrigPc) &&
                    s.IsTextAddress(b.LookAtCameraDoUpdateMatrixOrigPc) &&
                    s.IsTextAddress(b.PauseMenuCalcOrigPc) &&
                    s.IsTextAddress(b.BorderPreloadTriggerCalcOrigPc) &&
                    s.IsTextAddress(b.SkipBtnChangeStatePc) &&
                    (b.FieldMapCalcOrigPc == 0U || s.IsTextAddress(b.FieldMapCalcOrigPc)),
                "all callee PCs must lie inside CodeSegmentMap .text");
        Require(s.IsDataAddress(b.EventMgrStaticPtr) &&
                    s.IsDataAddress(b.StageMgrStaticPtr) &&
                    s.IsDataAddress(b.PlayerMgrStaticPtr) &&
                    s.IsDataAddress(b.CameraMgrStaticPtr) &&
                    s.IsDataAddress(b.UiMgrStaticPtr) &&
                    s.IsDataAddress(b.GameMgrStaticPtr) &&
                    s.IsDataAddress(b.SoundMgrStaticPtr) &&
                    s.IsDataAddress(b.CullMgrStaticPtr),
                "all manager static pointers must lie inside CodeSegmentMap .data");
    }

    constexpr std::array<AlbwBuildRegion, 5> kExpectedRegions{
        AlbwBuildRegion::Europe,
        AlbwBuildRegion::NorthAmerica,
        AlbwBuildRegion::Japan,
        AlbwBuildRegion::Korea,
        AlbwBuildRegion::Taiwan,
    };

    for (size_t idx = 0U; idx < kExpectedRegions.size(); ++idx) {
        SyntheticAlbw sim(idx);
        AlbwRuntimeHooks hooks;
        AlbwRuntimeConfig cfg{};

        hooks.Update(sim.Mem, cfg);
        Require(hooks.GetStats().SignatureChecked && hooks.GetStats().SignatureMatches,
                "known EU/NA/JP/KR/TW build must match signature");
        Require(hooks.GetStats().Region == kExpectedRegions[idx],
                "detected build region must match exact region without cross-region collision");
        Require(sim.Mem.GetU32(sim.Build.RenderCameraStereoGetCameraSlot) ==
                    AlbwRuntimeHooks::kFrustumHookPc,
                "default config must patch RenderCameraStereo::vtable[6]");
        Require(sim.Mem.GetU32(sim.Build.LookAtCameraDoUpdateMatrixSlot) ==
                    AlbwRuntimeHooks::kCameraZoomHookPc,
                "widescreen Normal camera distance must patch LookAtCamera::vtable[4] for edge-guard zoom");

        // Mutating any single signature word must reject the build cleanly.
        for (size_t w = 0U; w < sim.Build.Words.size(); ++w) {
            SyntheticAlbw badSim(idx);
            const uint32_t addr = badSim.Build.Words[w].Address;
            const uint32_t origWord = badSim.Build.Words[w].Value;
            badSim.Mem.PutU32(addr, origWord ^ 0x00000001U);

            AlbwRuntimeHooks badHooks;
            AlbwRuntimeConfig allOn{};
            allOn.WidescreenFrustumEnabled = true;
            allOn.CameraDistanceIndex = 2;
            allOn.InfiniteEnergy = true;
            allOn.MaxRupees = true;
            allOn.Invincible = true;

            const uint64_t writesBefore = badSim.Mem.Writes;
            badHooks.Update(badSim.Mem, allOn);
            Require(badHooks.GetStats().SignatureChecked && !badHooks.GetStats().SignatureMatches,
                    "single-word signature mismatch must fail detection");
            Require(badHooks.GetStats().Region == AlbwBuildRegion::Unknown,
                    "mismatched build must report Unknown region");
            Require(badSim.Mem.Writes == writesBefore,
                    "unknown build must perform zero writes to guest memory");
            Require(!badHooks.ShouldUpdate(allOn),
                    "unknown build must stop requesting per-frame updates");
        }
    }

    // Early-boot unreadable/zeroed guest memory must retry cleanly instead of
    // permanently latching SignatureChecked = true with SignatureMatches = false.
    {
        FakeMemory earlyMem;
        AlbwRuntimeHooks earlyHooks;
        AlbwRuntimeConfig cfg{};

        // 1) Completely unmapped guest memory retries without latching.
        earlyHooks.Update(earlyMem, cfg);
        Require(!earlyHooks.GetStats().SignatureChecked && !earlyHooks.GetStats().SignatureMatches &&
                    earlyHooks.GetStats().Region == AlbwBuildRegion::Unknown &&
                    earlyHooks.ShouldUpdate(cfg) && earlyMem.Writes == 0U,
                "unmapped early-boot memory must retry without latching mismatch");

        // 2) Zero-filled guest code pages also retry without latching.
        for (const auto& candidate : AlbwRuntimeHooks::kKnownBuilds) {
            for (const auto& w : candidate.Words) {
                earlyMem.PutU32(w.Address, 0U);
            }
        }
        earlyHooks.Update(earlyMem, cfg);
        Require(!earlyHooks.GetStats().SignatureChecked && !earlyHooks.GetStats().SignatureMatches &&
                    earlyHooks.ShouldUpdate(cfg) && earlyMem.Writes == 0U,
                "zero-initialized early-boot memory must retry without latching mismatch");

        // 3) Once EU code.bin maps, the next Update() matches cleanly and patches vtable slots.
        const auto& eu = AlbwRuntimeHooks::kKnownBuilds[0];
        for (const auto& w : eu.Words) {
            earlyMem.PutU32(w.Address, w.Value);
        }
        earlyMem.PutU32(eu.RenderCameraStereoGetCameraSlot, eu.RenderCameraStereoGetCameraOrigPc);
        earlyMem.PutU32(eu.LookAtCameraDoUpdateMatrixSlot, eu.LookAtCameraDoUpdateMatrixOrigPc);
        earlyHooks.Update(earlyMem, cfg);
        Require(earlyHooks.GetStats().SignatureChecked && earlyHooks.GetStats().SignatureMatches &&
                    earlyHooks.GetStats().Region == AlbwBuildRegion::Europe &&
                    earlyMem.GetU32(eu.RenderCameraStereoGetCameraSlot) ==
                        AlbwRuntimeHooks::kFrustumHookPc,
                "retry after early-boot code mapping must match EU and patch frustum hook");
    }

    // Verify RegisterTitleHooks wires DefaultConfigFiles (post_tune) and seeds
    // missing config files without overwriting existing user overrides.
    {
        RegisterTitleHooks();
        const auto& defaults = StarboardCtr::GetTitleHooks().DefaultConfigFiles;
        constexpr std::string_view kExpectedPostTune =
            "look=neutral vib=0.12 cas=0.6 bloom=0.14 bloomth=0.65 gi=0.2 ao=0.5 aor=2.0\n";
        Require(defaults.size() == 1U && defaults[0].Filename == "post_tune" &&
                    defaults[0].Contents == kExpectedPostTune,
                "RegisterTitleHooks must wire calibrated post_tune into DefaultConfigFiles");

        const auto tmpDir = std::filesystem::temp_directory_path() / "albw_hooks_default_cfg_test";
        std::error_code ec;
        std::filesystem::remove_all(tmpDir, ec);
        std::filesystem::create_directories(tmpDir, ec);
        Require(!ec, "temporary config directory created");

        const auto firstSeed = StarboardCtr::SeedMissingConfigFiles(tmpDir, defaults);
        Require(firstSeed.Written == 1U && firstSeed.SkippedExisting == 0U &&
                    firstSeed.Failed == 0U && firstSeed.SkippedInvalid == 0U,
                "first boot seeds missing config/post_tune");
        {
            std::ifstream in(tmpDir / "post_tune", std::ios::binary);
            std::string seeded((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
            Require(seeded == kExpectedPostTune,
                    "seeded config/post_tune matches exact ALBW calibration");
        }

        // Existing user override must never be overwritten.
        constexpr std::string_view kUserOverride = "look=cinematic cas=0.2\n";
        {
            std::ofstream out(tmpDir / "post_tune", std::ios::binary | std::ios::trunc);
            out.write(kUserOverride.data(), static_cast<std::streamsize>(kUserOverride.size()));
        }
        const auto secondSeed = StarboardCtr::SeedMissingConfigFiles(tmpDir, defaults);
        Require(secondSeed.Written == 0U && secondSeed.SkippedExisting == 1U &&
                    secondSeed.Failed == 0U,
                "existing config/post_tune override is skipped");
        {
            std::ifstream in(tmpDir / "post_tune", std::ios::binary);
            std::string kept((std::istreambuf_iterator<char>(in)),
                             std::istreambuf_iterator<char>());
            Require(kept == kUserOverride,
                    "existing user post_tune override remains intact byte-for-byte");
        }

        std::filesystem::remove_all(tmpDir, ec);
    }
}

void TestFrustumCullingAllRegions() {
    for (size_t idx = 0U; idx < kAlbwKnownBuilds.size(); ++idx) {
        SyntheticAlbw sim(idx);
        AlbwRuntimeHooks hooks;
        AlbwRuntimeConfig cfg{};
        hooks.Update(sim.Mem, cfg);

        const uint32_t origProjRM01 =
            sim.Mem.GetU32(SyntheticAlbw::kRenderCamStereo + AlbwRuntimeHooks::kCamProjRM01Offset);
        const uint32_t origProjRM10 =
            sim.Mem.GetU32(SyntheticAlbw::kRenderCamStereo + AlbwRuntimeHooks::kCamProjRM10Offset);
        const uint32_t origProjLM10 =
            sim.Mem.GetU32(SyntheticAlbw::kRenderCamStereo + AlbwRuntimeHooks::kCamProjLM10Offset);
        const uint32_t origProjLM01 =
            sim.Mem.GetU32(SyntheticAlbw::kRenderCamStereo + AlbwRuntimeHooks::kCamProjLM01Offset);
        const uint32_t origCullFar =
            sim.Mem.GetU32(SyntheticAlbw::kRenderCamMgr + AlbwRuntimeHooks::kRenderCamMgrCullFarOffset);
        const uint32_t origVramCmdPtr =
            sim.Mem.GetU32(SyntheticAlbw::kRenderCamMgr + 0x2C04U);

        const std::array<std::pair<uint32_t, uint32_t>, 2> kPaths{{
            {sim.Build.FrustumPath1PreLr, sim.Build.FrustumPath1PostLr},
            {sim.Build.FrustumPath2PreLr, sim.Build.FrustumPath2PostLr},
        }};

        for (const auto& [preLr, postLr] : kPaths) {
            FakeState st{};
            st.r[0] = SyntheticAlbw::kRenderCamStereo;
            st.r[1] = 0U; // eye == 0
            st.r[9] = SyntheticAlbw::kRenderCamMgr;
            st.r[14] = preLr;
            uint32_t next = 0U;

            Require(hooks.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, st, sim.Mem, &next) &&
                        next == sim.Build.RenderCameraStereoGetCameraOrigPc &&
                        st.r[15] == sim.Build.RenderCameraStereoGetCameraOrigPc,
                    "Pre-Cull must branch to original RenderCameraStereo::getCamera");
            Require(ApproxEqual(sim.Mem.GetF32(SyntheticAlbw::kRenderCamStereo +
                                               AlbwRuntimeHooks::kCamProjRM10Offset),
                                1.50F / AlbwRuntimeHooks::kFrustumHorizFactor),
                    "Pre-Cull must divide projR_m10 by kFrustumHorizFactor");
            Require(ApproxEqual(sim.Mem.GetF32(SyntheticAlbw::kRenderCamStereo +
                                               AlbwRuntimeHooks::kCamProjLM10Offset),
                                -1.50F / AlbwRuntimeHooks::kFrustumHorizFactor),
                    "Pre-Cull must divide negative projL_m10 by kFrustumHorizFactor preserving sign");
            Require(ApproxEqual(sim.Mem.GetF32(SyntheticAlbw::kRenderCamStereo +
                                               AlbwRuntimeHooks::kCamProjRM01Offset),
                                2.50F / AlbwRuntimeHooks::kFrustumVertFactorNormal),
                    "Pre-Cull normal zoom must divide projR_m01 by kFrustumVertFactorNormal");
            Require(ApproxEqual(sim.Mem.GetF32(SyntheticAlbw::kRenderCamStereo +
                                               AlbwRuntimeHooks::kCamProjLM01Offset),
                                2.50F / AlbwRuntimeHooks::kFrustumVertFactorNormal),
                    "Pre-Cull normal zoom must divide projL_m01 by kFrustumVertFactorNormal");
            Require(ApproxEqual(sim.Mem.GetF32(SyntheticAlbw::kRenderCamMgr +
                                               AlbwRuntimeHooks::kRenderCamMgrCullFarOffset),
                                4000.0F * AlbwRuntimeHooks::kFrustumFarFactorNormal),
                    "Pre-Cull normal zoom must multiply mCullFar by kFrustumFarFactorNormal");
            Require(sim.Mem.GetU32(SyntheticAlbw::kRenderCamMgr + 0x2C04U) == origVramCmdPtr,
                    "Pre-Cull must NEVER modify VRAM PICA cmdbuf pointer at RenderCamMgr+0x2C04");

            // Post-Cull restores exact original 32-bit words bit-for-bit even when r9 is clobbered
            // (matches Path 2 code.bin where ldm overwrites r9 before Post-Cull).
            st.r[9] = 0xDEADBEEFU;
            st.r[14] = postLr;
            next = 0U;
            Require(hooks.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, st, sim.Mem, &next) &&
                        next == sim.Build.RenderCameraStereoGetCameraOrigPc,
                    "Post-Cull must branch to original getCamera");
            Require(sim.Mem.GetU32(SyntheticAlbw::kRenderCamStereo +
                                   AlbwRuntimeHooks::kCamProjRM01Offset) == origProjRM01 &&
                        sim.Mem.GetU32(SyntheticAlbw::kRenderCamStereo +
                                       AlbwRuntimeHooks::kCamProjRM10Offset) == origProjRM10 &&
                        sim.Mem.GetU32(SyntheticAlbw::kRenderCamStereo +
                                       AlbwRuntimeHooks::kCamProjLM10Offset) == origProjLM10 &&
                        sim.Mem.GetU32(SyntheticAlbw::kRenderCamStereo +
                                       AlbwRuntimeHooks::kCamProjLM01Offset) == origProjLM01 &&
                        sim.Mem.GetU32(SyntheticAlbw::kRenderCamMgr +
                                       AlbwRuntimeHooks::kRenderCamMgrCullFarOffset) == origCullFar &&
                        sim.Mem.GetU32(SyntheticAlbw::kRenderCamMgr + 0x2C04U) == origVramCmdPtr,
                    "Post-Cull must restore exact original 32-bit words");
        }

        // Zoomed-out (Far / Very far) dynamically scales horizFactor, vertFactor, and farFactor
        // with camera distance so even Very far never culls loaded geometry.
        cfg.CameraDistanceIndex = 3; // Far (0.84x -> 1.1905x distance)
        hooks.Update(sim.Mem, cfg);
        {
            const float expectedExtra =
                std::max(0.0F, (1.0F / AlbwRuntimeConfig::ZoomForDistanceIndex(3)) - 1.0F);
            const float expectedHoriz =
                std::max(AlbwRuntimeHooks::kFrustumHorizFactor,
                         AlbwRuntimeHooks::kFrustumHorizFactor * (1.0F + expectedExtra * 1.25F));
            const float expectedVert =
                std::max(AlbwRuntimeHooks::kFrustumVertFactorZoomedOut,
                         AlbwRuntimeHooks::kFrustumVertFactorNormal * (1.0F + expectedExtra * 1.35F));
            const float expectedFar =
                std::max(AlbwRuntimeHooks::kFrustumFarFactorZoomedOut,
                         AlbwRuntimeHooks::kFrustumFarFactorNormal * (1.0F + expectedExtra * 1.35F));
            FakeState st{};
            st.r[0] = SyntheticAlbw::kRenderCamStereo;
            st.r[1] = 0U;
            st.r[9] = SyntheticAlbw::kRenderCamMgr;
            st.r[14] = sim.Build.FrustumPath1PreLr;
            uint32_t next = 0U;
            Require(hooks.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, st, sim.Mem, &next),
                    "zoomed-out Pre-Cull succeeds");
            Require(ApproxEqual(sim.Mem.GetF32(SyntheticAlbw::kRenderCamStereo +
                                               AlbwRuntimeHooks::kCamProjLM01Offset),
                                2.50F / expectedVert),
                    "zoomed-out Pre-Cull must divide projL_m01 by dynamic zoomed-out vert factor");
            Require(ApproxEqual(sim.Mem.GetF32(SyntheticAlbw::kRenderCamMgr +
                                               AlbwRuntimeHooks::kRenderCamMgrCullFarOffset),
                                4000.0F * expectedFar, 1e-2F),
                    "zoomed-out Pre-Cull must multiply mCullFar by dynamic zoomed-out far factor");
            Require(sim.Mem.GetU32(SyntheticAlbw::kRenderCamMgr + 0x2C04U) == origVramCmdPtr,
                    "zoomed-out Pre-Cull must leave RenderCamMgr+0x2C04 untouched");

            // Second Pre-Cull before Post-Cull must clean up stale saved state first (no double-scaling).
            const uint64_t staleBefore = hooks.GetStats().FrustumStaleCleanups;
            st.r[14] = sim.Build.FrustumPath2PreLr;
            Require(hooks.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, st, sim.Mem, &next),
                    "back-to-back Pre-Cull succeeds");
            Require(hooks.GetStats().FrustumStaleCleanups == staleBefore + 1U,
                    "back-to-back Pre-Cull must record stale cleanup");
            Require(ApproxEqual(sim.Mem.GetF32(SyntheticAlbw::kRenderCamStereo +
                                               AlbwRuntimeHooks::kCamProjRM10Offset),
                                1.50F / expectedHoriz),
                    "back-to-back Pre-Cull must NOT double-scale projR_m10");

            st.r[14] = sim.Build.FrustumPath2PostLr;
            Require(hooks.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, st, sim.Mem, &next),
                    "Post-Cull after stale recovery succeeds");
            Require(sim.Mem.GetU32(SyntheticAlbw::kRenderCamStereo +
                                   AlbwRuntimeHooks::kCamProjRM01Offset) == origProjRM01 &&
                        sim.Mem.GetU32(SyntheticAlbw::kRenderCamStereo +
                                       AlbwRuntimeHooks::kCamProjRM10Offset) == origProjRM10 &&
                        sim.Mem.GetU32(SyntheticAlbw::kRenderCamMgr +
                                       AlbwRuntimeHooks::kRenderCamMgrCullFarOffset) == origCullFar,
                    "Post-Cull after stale recovery restores exact original bits");
        }

        // Non-matching LR and eye != 0 must pass straight through untouched.
        {
            FakeState st{};
            st.r[0] = SyntheticAlbw::kRenderCamStereo;
            st.r[1] = 0U;
            st.r[9] = SyntheticAlbw::kRenderCamMgr;
            st.r[14] = 0x00111110U;
            const uint64_t writesBefore = sim.Mem.Writes;
            uint32_t next = 0U;
            Require(hooks.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, st, sim.Mem, &next) &&
                        next == sim.Build.RenderCameraStereoGetCameraOrigPc &&
                        sim.Mem.Writes == writesBefore,
                    "non-matching LR must pass through with zero writes");

            st.r[1] = 1U; // right eye
            st.r[14] = sim.Build.FrustumPath1PreLr;
            Require(hooks.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, st, sim.Mem, &next) &&
                        next == sim.Build.RenderCameraStereoGetCameraOrigPc &&
                        sim.Mem.Writes == writesBefore,
                    "eye != 0 must pass through with zero writes");
        }

        // Savestate load recovery: NoteStateRestored clears stale state and lazy re-check works.
        {
            FakeState st{};
            st.r[0] = SyntheticAlbw::kRenderCamStereo;
            st.r[1] = 0U;
            st.r[9] = SyntheticAlbw::kRenderCamMgr;
            st.r[14] = sim.Build.FrustumPath1PreLr;
            uint32_t next = 0U;
            Require(hooks.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, st, sim.Mem, &next),
                    "Pre-Cull before savestate load");

            // Simulate loading a fresh savestate where original values are in RAM and vtable is patched.
            sim.Mem.PutU32(SyntheticAlbw::kRenderCamStereo + AlbwRuntimeHooks::kCamProjRM10Offset,
                           origProjRM10);
            sim.Mem.PutU32(SyntheticAlbw::kRenderCamStereo + AlbwRuntimeHooks::kCamProjLM10Offset,
                           origProjLM10);
            sim.Mem.PutU32(SyntheticAlbw::kRenderCamStereo + AlbwRuntimeHooks::kCamProjLM01Offset,
                           origProjLM01);
            sim.Mem.PutU32(SyntheticAlbw::kRenderCamMgr + AlbwRuntimeHooks::kRenderCamMgrCullFarOffset,
                           origCullFar);
            sim.Mem.PutU32(SyntheticAlbw::kRenderCamMgr + 0x2C04U, origVramCmdPtr);
            hooks.NoteStateRestored();
            Require(!hooks.GetStats().SignatureChecked,
                    "NoteStateRestored must invalidate cached build signature");

            // Lazy re-verification inside ExecuteHook works even before next Update().
            Require(hooks.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, st, sim.Mem, &next) &&
                        hooks.GetStats().SignatureMatches &&
                        next == sim.Build.RenderCameraStereoGetCameraOrigPc,
                    "ExecuteHook after savestate load lazily re-verifies signature");
            st.r[14] = sim.Build.FrustumPath1PostLr;
            Require(hooks.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, st, sim.Mem, &next),
                    "Post-Cull after savestate load restores cleanly");
            Require(sim.Mem.GetU32(SyntheticAlbw::kRenderCamStereo +
                                   AlbwRuntimeHooks::kCamProjRM10Offset) == origProjRM10,
                    "savestate load recovery leaves exact original bits intact");

            // Disabling WidescreenFrustumEnabled restores RenderCameraStereo::vtable[6].
            cfg.WidescreenFrustumEnabled = false;
            hooks.Update(sim.Mem, cfg);
            Require(sim.Mem.GetU32(sim.Build.RenderCameraStereoGetCameraSlot) ==
                        sim.Build.RenderCameraStereoGetCameraOrigPc &&
                        !hooks.GetStats().FrustumHookPatched,
                    "disabling widescreen frustum must restore RenderCameraStereo::vtable[6]");
        }
    }
}

void TestCameraZoomAndAutoReset() {
    // Verify setting metadata.
    Require(kAlbwDisplayControlSettingRows[0].Key == "camera_distance" &&
                kAlbwDisplayControlSettingRows[0].Category == "Camera" &&
                kAlbwDisplayControlSettingRows[0].Options.size() == 5U &&
                kAlbwDisplayControlSettingRows[0].Options[0].Name == "Very close" &&
                kAlbwDisplayControlSettingRows[0].Options[0].FileValue == "very_close" &&
                kAlbwDisplayControlSettingRows[0].Options[1].Name == "Close" &&
                kAlbwDisplayControlSettingRows[0].Options[1].FileValue == "close" &&
                kAlbwDisplayControlSettingRows[0].Options[2].Name == "Normal" &&
                !kAlbwDisplayControlSettingRows[0].Options[2].FileValue.has_value() &&
                kAlbwDisplayControlSettingRows[0].Options[3].Name == "Far" &&
                kAlbwDisplayControlSettingRows[0].Options[3].FileValue == "far" &&
                kAlbwDisplayControlSettingRows[0].Options[4].Name == "Very far" &&
                kAlbwDisplayControlSettingRows[0].Options[4].FileValue == "very_far",
            "camera_distance setting spec must match expected options and Camera category");

    for (size_t idx = 0U; idx < 3U; ++idx) {
        SyntheticAlbw sim(idx);
        AlbwRuntimeHooks hooks;
        AlbwRuntimeConfig cfg{};
        // In 16:9 widescreen mode, Normal (index 2) applies the subtle 1.028x edge guard
        // (hiding 6-7 px region-mesh edge slivers); when widescreen is disabled,
        // Normal is 1.00x and leaves LookAtCamera::vtable[4] untouched.
        cfg.CameraDistanceIndex = AlbwRuntimeConfig::kNormalCameraDistanceIndex;
        cfg.WidescreenFrustumEnabled = true;
        hooks.Update(sim.Mem, cfg);
        Require(hooks.GetStats().CameraZoomHookPatched &&
                    ApproxEqual(cfg.TargetCameraZoom(), AlbwRuntimeConfig::kWidescreenNormalCameraZoom),
                "widescreen Normal camera distance must apply subtle edge-guard zoom");
        cfg.WidescreenFrustumEnabled = false;
        hooks.Update(sim.Mem, cfg);
        Require(!hooks.GetStats().CameraZoomHookPatched &&
                    sim.Mem.GetU32(sim.Build.LookAtCameraDoUpdateMatrixSlot) ==
                        sim.Build.LookAtCameraDoUpdateMatrixOrigPc,
                "non-widescreen Normal camera distance must not patch LookAtCamera::vtable[4]");

        // Test Very close (1.22), Close (1.11), Far (0.84), Very far (0.70).
        constexpr std::array<std::pair<int, float>, 4> kPresets{{
            {0, 1.22F},
            {1, 1.11F},
            {3, 0.84F},
            {4, 0.70F},
        }};

        for (const auto& [distIdx, expectedZoom] : kPresets) {
            cfg.CameraDistanceIndex = distIdx;
            hooks.Update(sim.Mem, cfg);
            Require(hooks.GetStats().CameraZoomHookPatched &&
                        sim.Mem.GetU32(sim.Build.LookAtCameraDoUpdateMatrixSlot) ==
                            AlbwRuntimeHooks::kCameraZoomHookPc,
                    "non-Normal camera distance must patch LookAtCamera::vtable[4]");

            // Non-GameCamera caller LR passes straight through untouched.
            {
                sim.SetCameraVectors(10.0F, 110.0F, 210.0F, 10.0F, 10.0F, 10.0F);
                FakeState st{};
                st.r[0] = SyntheticAlbw::kLookAtCamera;
                st.r[14] = 0x00222220U;
                uint32_t next = 0U;
                Require(hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &next) &&
                            next == sim.Build.LookAtCameraDoUpdateMatrixOrigPc,
                        "non-GameCamera caller branches to original doUpdateMatrix");
                Require(sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera +
                                       AlbwRuntimeHooks::kLookAtPosOffset + 4U) == 110.0F,
                        "non-GameCamera caller must leave mPos unmodified");
            }

            // Smooth lerp over multiple frames converges to exact targetDistScale = 1 / zoom.
            const float expectedScale = 1.0F / expectedZoom;
            for (int tick = 0; tick < 50; ++tick) {
                sim.SetCameraVectors(10.0F, 110.0F, 210.0F, 10.0F, 10.0F, 10.0F);
                FakeState st{};
                st.r[0] = SyntheticAlbw::kLookAtCamera;
                st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                uint32_t next = 0U;
                Require(hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &next) &&
                            next == sim.Build.LookAtCameraDoUpdateMatrixOrigPc,
                        "GameCamera zoom hook must branch to original doUpdateMatrix");
            }
            Require(ApproxEqual(hooks.SmoothDistScale(), expectedScale, 1e-4F),
                    "smoothDistScale must converge to 1/targetZoom");
            Require(ApproxEqual(sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera +
                                               AlbwRuntimeHooks::kLookAtPosOffset + 0U),
                                10.0F),
                    "dolly scaling preserves mAt.x component");
            Require(ApproxEqual(sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera +
                                               AlbwRuntimeHooks::kLookAtPosOffset + 4U),
                                10.0F + 100.0F * expectedScale, 1e-3F),
                    "dolly scaling scales mPos.y relative to mAt.y");
            Require(ApproxEqual(sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera +
                                               AlbwRuntimeHooks::kLookAtPosOffset + 8U),
                                10.0F + 200.0F * expectedScale, 1e-3F),
                    "dolly scaling scales mPos.z relative to mAt.z");
        }

        // Now zoomed out at Very far (scale = 1/0.70). Test all auto-reset conditions!
        constexpr float kVeryFarScale = 1.0F / 0.70F;
        const auto runCameraTicks = [&](int count) {
            for (int t = 0; t < count; ++t) {
                sim.SetCameraVectors(0.0F, 100.0F, 200.0F, 0.0F, 0.0F, 0.0F);
                FakeState st{};
                st.r[0] = SyntheticAlbw::kLookAtCamera;
                st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                uint32_t next = 0U;
                (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &next);
            }
        };

        // 1a. EventMgr active count > 0 keeps chosen proportional distance multiplier.
        sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 1);
        runCameraTicks(50);
        Require(ApproxEqual(hooks.SmoothDistScale(), kVeryFarScale, 1e-4F),
                "EventMgr active count > 0 must preserve proportional camera distance");
        sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 0);
        runCameraTicks(10);

        // 1b. EventMgr slot[14] active flag != 0 keeps chosen proportional distance multiplier.
        const uint32_t lastSlot = SyntheticAlbw::kEventSlotBase + 14U * 0x200U;
        sim.Mem.PutU8(lastSlot + AlbwRuntimeHooks::kEventSlotActiveFlagOffset, 1U);
        runCameraTicks(50);
        Require(ApproxEqual(hooks.SmoothDistScale(), kVeryFarScale, 1e-4F),
                "EventMgr slot 14 active flag must preserve proportional camera distance");
        sim.Mem.PutU8(lastSlot + AlbwRuntimeHooks::kEventSlotActiveFlagOffset, 0U);
        runCameraTicks(10);

        // 1c. Returning to Title / File Select (!PlayerValid) and loading a save
        //     must snap immediately to target distance on the first gameplay tick
        //     instead of visibly zooming out from 1.0x during fade-in.
        {
            const uint32_t savedPlayerMgr = sim.Mem.GetU32(sim.Build.PlayerMgrStaticPtr);
            sim.Mem.PutU32(sim.Build.PlayerMgrStaticPtr, 0U);
            AlbwRuntimeConfig snapCfg{};
            snapCfg.CameraDistanceIndex = 4; // Very far
            hooks.Update(sim.Mem, snapCfg); // Title / File Select: arms snap-on-load
            // Simulate camera sitting on Title / File Select: in 16:9 widescreen
            // it frames at 1.067x (exact 3DS 5:3 horizontal FOV, zero intro blue).
            sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 1);
            runCameraTicks(50);
            Require(ApproxEqual(hooks.SmoothDistScale(),
                                1.0F / AlbwRuntimeHooks::kTitleIntroWidescreenZoom, 1e-4F),
                    "Title / File Select resets camera to widescreen-safe 1.067x");
            // Re-arm on !PlayerValid after cutscene reset, then load save into gameplay.
            hooks.Update(sim.Mem, snapCfg);
            sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 0);
            sim.Mem.PutU32(sim.Build.PlayerMgrStaticPtr, savedPlayerMgr);
            hooks.Update(sim.Mem, snapCfg);
            runCameraTicks(1);
            Require(ApproxEqual(hooks.SmoothDistScale(), kVeryFarScale, 1e-4F),
                    "first gameplay camera tick after save load snaps immediately to preset distance");
        }

        // 2a. Overworld zone-specific CameraStateMgr state preserves chosen zoom (zero border rubber-banding).
        sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
        sim.Mem.PutU32(SyntheticAlbw::kCameraStateMgr +
                           AlbwRuntimeHooks::kCameraStateMgrCurrentOffset,
                       0x0A009999U);
        runCameraTicks(20);
        Require(ApproxEqual(hooks.SmoothDistScale(), kVeryFarScale, 1e-4F),
                "overworld zone CameraStateMgr override must preserve chosen camera distance");

        // 2b. Indoor/dungeon special CameraStateMgr state preserves chosen proportional distance.
        sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 9U);
        runCameraTicks(50);
        Require(ApproxEqual(hooks.SmoothDistScale(), kVeryFarScale, 1e-4F),
                "non-overworld CameraStateMgr special state must preserve proportional camera distance");
        sim.Mem.PutU32(SyntheticAlbw::kCameraStateMgr +
                           AlbwRuntimeHooks::kCameraStateMgrCurrentOffset,
                       0x0A001000U);
        sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
        runCameraTicks(10);

        // 3. Octoball Derby (StageMgr world == 1 && area == 38) -> resets to 1.0x.
        sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
        sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 38);
        runCameraTicks(10);
        Require(ApproxEqual(hooks.SmoothDistScale(), kVeryFarScale, 1e-4F),
                "Hyrule area 38 (world == 0) must NOT trigger Octoball Derby auto-reset");
        sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 1U);
        runCameraTicks(50);
        Require(ApproxEqual(hooks.SmoothDistScale(), 1.0F, 1e-4F),
                "Octoball Derby (FieldDark38: world==1, area==38) must auto-reset to 1.0x");
        sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 37);
        runCameraTicks(50);
        Require(ApproxEqual(hooks.SmoothDistScale(), kVeryFarScale, 1e-4F),
                "leaving Octoball Derby resumes Very far scale");

        // 4a. Generic camera parameter request flag (camera + 0x1F4 != 0) must NOT reset zoom.
        sim.Mem.PutU32(SyntheticAlbw::kGameCamera +
                           AlbwRuntimeHooks::kGameCameraWallMergeFlagOffset,
                       1U);
        runCameraTicks(50);
        Require(ApproxEqual(hooks.SmoothDistScale(), kVeryFarScale, 1e-4F),
                "generic camera + 0x1F4 request flag must preserve proportional camera distance");
        sim.Mem.PutU32(SyntheticAlbw::kGameCamera +
                           AlbwRuntimeHooks::kGameCameraWallMergeFlagOffset,
                       0U);
        runCameraTicks(10);

        // 4b. Swimming (63..67) and Pegasus Boots (68..73) must NOT reset zoom!
        for (int16_t keepZoomId : {int16_t{63}, int16_t{64}, int16_t{66}, int16_t{68}, int16_t{69}, int16_t{70}}) {
            sim.Mem.PutS16(SyntheticAlbw::kPlayerAction +
                               AlbwRuntimeHooks::kPlayerActionIdOffset,
                           keepZoomId);
            runCameraTicks(50);
            Require(ApproxEqual(hooks.SmoothDistScale(), kVeryFarScale, 1e-4F),
                    "Swimming (63..67) and Pegasus Boots (68..73) must preserve chosen camera distance");
        }
        sim.Mem.PutS16(SyntheticAlbw::kPlayerAction + AlbwRuntimeHooks::kPlayerActionIdOffset, 0);

        // 4c. True 2D wall-merge (category 15: 103..106 State_PreWallIn/Out, plus
        //     native PlayerMgr::isWall() flatten scale < 1.0f) must preserve
        //     proportional camera distance and suppress top-down overworld edge
        //     clamping. Talk/Event/Cutscene actions (145..151) and fruit actions
        //     (166..167) MUST NOT be misclassified as wall-merge!
        for (int16_t mergeId : {int16_t{103}, int16_t{104}, int16_t{105}, int16_t{106}}) {
            sim.Mem.PutS16(SyntheticAlbw::kPlayerAction +
                               AlbwRuntimeHooks::kPlayerActionIdOffset,
                           mergeId);
            runCameraTicks(50);
            Require(ApproxEqual(hooks.SmoothDistScale(), kVeryFarScale, 1e-4F),
                    "PlayerAction wall-merge (103..106) must preserve Very far scale");
            sim.Mem.PutS16(SyntheticAlbw::kPlayerAction +
                               AlbwRuntimeHooks::kPlayerActionIdOffset,
                           0);
            runCameraTicks(50);
            Require(ApproxEqual(hooks.SmoothDistScale(), kVeryFarScale, 1e-4F),
                    "exiting PlayerAction wall-merge stays at Very far scale");
        }
        // Native PlayerMgr::isWall() active wall-merge (scale < 1.0f) also preserves scale.
        sim.Mem.PutF32(SyntheticAlbw::kPlayerWallCtrl + AlbwRuntimeHooks::kWallCtrlScaleOffset,
                       0.05F);
        runCameraTicks(50);
        Require(ApproxEqual(hooks.SmoothDistScale(), kVeryFarScale, 1e-4F),
                "PlayerMgr::isWall() active wall-merge must preserve Very far scale");
        sim.Mem.PutU32(SyntheticAlbw::kPlayerWallCtrl + AlbwRuntimeHooks::kWallCtrlScaleOffset,
                       AlbwRuntimeHooks::kFloatOneBits);
        runCameraTicks(10);
        for (int16_t nonMergeId : {int16_t{145}, int16_t{146}, int16_t{150}, int16_t{151},
                                   int16_t{166}, int16_t{167}}) {
            Require(!AlbwRuntimeHooks::IsWallMergeActionId(nonMergeId),
                    "Talk/Event/Cutscene (145..151) and Fruit (166..167) must NOT match IsWallMergeActionId");
        }

        // Switching back to Normal (index 2) keeps vtable[4] patched until smoothDistScale settles to 1.0x,
        // then restores original LookAtCamera::doUpdateMatrix PC cleanly.
        cfg.CameraDistanceIndex = AlbwRuntimeConfig::kNormalCameraDistanceIndex; // Normal
        hooks.Update(sim.Mem, cfg);
        Require(hooks.GetStats().CameraZoomHookPatched &&
                    sim.Mem.GetU32(sim.Build.LookAtCameraDoUpdateMatrixSlot) ==
                        AlbwRuntimeHooks::kCameraZoomHookPc,
                "returning to Normal keeps vtable[4] patched while smooth scale is settling");
        runCameraTicks(50);
        Require(ApproxEqual(hooks.SmoothDistScale(), 1.0F, 1e-4F),
                "smoothDistScale settles to 1.0x when Normal is selected");
        hooks.Update(sim.Mem, cfg);
        Require(!hooks.GetStats().CameraZoomHookPatched &&
                    sim.Mem.GetU32(sim.Build.LookAtCameraDoUpdateMatrixSlot) ==
                        sim.Build.LookAtCameraDoUpdateMatrixOrigPc,
                "once settled at Normal, LookAtCamera::vtable[4] restores original PC");

        // Savestate loaded with kCameraZoomHookPc already in vtable[4] while non-widescreen Normal is selected
        // must cleanly restore origDoUpdateMatrixPc on Update().
        sim.Mem.PutU32(sim.Build.LookAtCameraDoUpdateMatrixSlot,
                       AlbwRuntimeHooks::kCameraZoomHookPc);
        hooks.NoteStateRestored();
        hooks.Update(sim.Mem, cfg);
        Require(sim.Mem.GetU32(sim.Build.LookAtCameraDoUpdateMatrixSlot) ==
                    sim.Build.LookAtCameraDoUpdateMatrixOrigPc &&
                    !hooks.GetStats().CameraZoomHookPatched,
                "savestate with patched LookAtCamera::vtable[4] restores orig PC under non-widescreen Normal");

        // Special camera states (e.g. death spin or scripted camera pan) must mark
        // EventActive so the circular minimap hides cleanly even when EventMgr is idle.
        sim.Mem.MapRange(SyntheticAlbw::kPlayerData, 0x700U);
        sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataHpOffset, 24U);
        sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataMaxHpOffset, 24U);
        sim.Mem.PutU32(SyntheticAlbw::kCameraStateMgr + AlbwRuntimeHooks::kCameraStateMgrCurrentOffset,
                       0x006C5800U); // != normalState
        hooks.Update(sim.Mem, cfg);
        (void)detail::MenuTransport().PullGuestToHost(detail::MenuShared());
        Require(detail::MenuShared().Snapshot.EventActive &&
                    !detail::MenuShared().Snapshot.InGameplay(),
                "special camera state must hide native gameplay overlay/minimap");
        sim.Mem.PutU32(SyntheticAlbw::kCameraStateMgr + AlbwRuntimeHooks::kCameraStateMgrCurrentOffset,
                       0x0A001000U); // back to normalState
        hooks.Update(sim.Mem, cfg);
        (void)detail::MenuTransport().PullGuestToHost(detail::MenuShared());
        Require(!detail::MenuShared().Snapshot.EventActive &&
                    detail::MenuShared().Snapshot.InGameplay(),
                "normal camera state must restore native gameplay overlay/minimap");

        // 5. Overworld interior seam zero-void bounds + native GameCamera timer border pan.
        //    Verify A15 (Kakariko 64x64, Z=[-32, 32]) -> A23 (Cucco Ranch 32x32, Z=[32, 64]):
        //    - In A15 South (Link at Z=31.0, Y=0.0), frustum stays strictly inside Z <= 32.00
        //      at constant Very far zoom (no 0.75u outward skirt pad!).
        //    - Crossing South into A23 with native GameCamera timer (+0x10C/+0x110/+0xD4)
        //      glides linearly across all 30 frames with zero stall, zero snap, and
        //      coupled smooth zoom transition that lands identically on frame 31.
        {
            AlbwRuntimeHooks panHooks;
            AlbwRuntimeConfig panCfg{};
            panCfg.CameraDistanceIndex = 4; // Very far (0.70x)
            panCfg.WidescreenFrustumEnabled = true;
            sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
            sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 15);
            sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraFovyDegOffset, 24.0F);
            sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraProjNearOffset, 1.0F);
            sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraProjFarOffset, 500.0F);
            sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraProjAngleOffset, 0.4188790F);
            sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
            sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
            sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 0U, -72.5F);
            sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 0.0F);
            sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 31.0F);
            panHooks.Update(sim.Mem, panCfg);

            auto stepCam = [&](float ax, float ay, float az) -> float {
                // Real ALBW overworld top-down offset: pos = at + (0, +22.0, +11.5)
                sim.SetCameraVectors(ax, ay + 22.0F, az + 11.5F, ax, ay, az);
                FakeState st{};
                st.r[0] = SyntheticAlbw::kLookAtCamera;
                st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                uint32_t next = 0U;
                Require(panHooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &next),
                        "overworld pan camera hook executes");
                const float finalAtZ =
                    sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtAtOffset + 8U);
                // Simulate next-frame restore via Update()
                panHooks.Update(sim.Mem, panCfg);
                return finalAtZ;
            };

            // Frame 1 in A15 South (snaps immediately to Very far = 1/0.70, clamped inside Z <= 32.00).
            const float a15AtZ = stepCam(-72.5F, 0.7F, 26.0F);
            Require(ApproxEqual(panHooks.SmoothDistScale(), 1.0F / 0.70F, 1e-3F),
                    "A15 64x64 Kakariko South keeps constant Very far zoom");
            // Check South frustum edge at Y=0.0..0.95 stays <= 32.00 (offS ~ 7.39u -> At.Z ~ 24.61).
            Require(a15AtZ > 24.0F && a15AtZ < 24.8F,
                    "A15 South clamps camera At.Z so bottom frustum stops at Z <= 32.00");

            // Now cross South into A23 (Cucco Ranch, 32x32, X=[-96,-64], Z=[32,64]) with native 30-frame pan.
            sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 23);
            sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 33.0F);
            sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, -78.0F);
            sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 4U, 0.7F);
            sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 42.0F);
            sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 30);

            std::vector<float> panZs;
            std::vector<float> panScales;
            for (int f = 0; f <= 30; ++f) {
                const int32_t remAfter = 30 - f - 1; // 29 down to -1
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset,
                               remAfter);
                const float t = static_cast<float>(f) / 30.0F;
                const float nativeZ = 26.0F + (42.0F - 26.0F) * t;
                const float nativeX = -72.5F + (-78.0F - (-72.5F)) * t;
                panZs.push_back(stepCam(nativeX, 0.7F, nativeZ));
                panScales.push_back(panHooks.SmoothDistScale());
            }
            // Frame 0 (u=0) must start continuously at a15AtZ (zero 1-frame snap!).
            Require(ApproxEqual(panZs.front(), a15AtZ, 1e-3F),
                    "native border pan frame 0 starts C0-continuously at previous clamped Z");
            // Every step must be identical (constant linear velocity, zero stall, zero end snap!).
            const float expectedStep = (panZs.back() - panZs.front()) / 30.0F;
            Require(expectedStep > 0.3F, "A15 -> A23 border pan moves monotonically South");
            for (size_t f = 1U; f < panZs.size(); ++f) {
                const float dz = panZs[f] - panZs[f - 1U];
                Require(ApproxEqual(dz, expectedStep, 2e-3F),
                        "native border pan must have uniform per-frame Z velocity with zero stalls or snaps");
            }
            // Post-pan frame (remAfter = -1, pan finished) must match final pan frame seamlessly!
            sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
            sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
            const float postPanZ = stepCam(-78.0F, 0.7F, 42.0F);
            Require(ApproxEqual(postPanZ, panZs.back(), 1e-3F) &&
                        ApproxEqual(panHooks.SmoothDistScale(), panScales.back(), 1e-3F),
                    "post-pan frame matches final pan frame continuously in both position and zoom");

            // Regression: real ALBW border pan (e.g. A34 -> A27) ends its 34-frame
            // countdown (rem=33/34..0/34) with a 1-frame settle timer (rem=0/1) before
            // rem=-1/1. The rem=0/1 timer reset must advance monotonically halfway to
            // the destination instead of resetting u to 0.0 and snapping back into the
            // unloading previous area.
            {
                AlbwRuntimeHooks settleHooks;
                sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
                sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 34);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 15);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 0U, 53.2F);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 1.5F);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 66.0F);
                settleHooks.Update(sim.Mem, panCfg);

                auto stepSettle = [&](float ax, float ay, float az) -> float {
                    sim.SetCameraVectors(ax, ay + 22.0F, az + 11.5F, ax, ay, az);
                    FakeState st{};
                    st.r[0] = SyntheticAlbw::kLookAtCamera;
                    st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                    uint32_t next = 0U;
                    Require(settleHooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &next),
                            "settle-pan hook executes");
                    const float zOut =
                        sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtAtOffset + 8U);
                    settleHooks.Update(sim.Mem, panCfg);
                    return zOut;
                };

                const float startZ = stepSettle(53.23F, 1.50F, 69.09F);
                // Cross North into A27 (rem=-1/15 for 1 frame, then 33/34..0/34, then 0/1, then -1/1).
                sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 27);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 63.0F);
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, 53.23F);
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 4U, 1.50F);
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 59.59F);

                float prevZ = stepSettle(53.23F, 1.50F, 69.09F);
                Require(ApproxEqual(prevZ, startZ, 1e-3F),
                        "crossing frame 0 with idle rem=-1/15 holds exact startZ");

                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 34);
                for (int32_t rem = 33; rem >= 0; --rem) {
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, rem);
                    const float zNow = stepSettle(53.23F, 1.50F, 69.09F - static_cast<float>(33 - rem) * 0.28F);
                    Require(zNow <= prevZ + 1e-4F,
                            "34-frame north pan advances monotonically with zero backward snap");
                    prevZ = zNow;
                }
                // Critical frame: ALBW switches to 1-frame settle (rem=0/1) before rem=-1/1!
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 1);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, 0);
                const float settleZ = stepSettle(53.23F, 1.50F, 59.73F);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                const float doneZ = stepSettle(53.23F, 1.50F, 59.59F);
                Require(settleZ < prevZ && settleZ > doneZ &&
                            ApproxEqual(settleZ, 0.5F * (prevZ + doneZ), 2e-2F),
                        "rem=0/1 post-pan settle frame advances halfway to doneZ instead of snapping back to startZ");
            }

            // Regression (Task 1A + 1B + 2): FieldLight_A26 -> FieldLight_A25 border pan
            // preempted right after rem=0/1 settleHalfStep by the 64-frame Gulley cutscene
            // pan (-8.39, 4.50, 49.11) -> (-22.50, 0.00, 37.00) and 64-frame return while
            // Link stands on the southern cliff (playerY = 3.00):
            //   1A: zero 1-frame teleport to (-22.50, 37.00) or whip-back on preemption
            //       (including mid-pan timer restart and EventMgr preemption);
            //   1B: smooth single-diagonal S-curve on both entry and return without hitting
            //       a 13-frame East-border X-wall stall, while unclamped curved pans stay exact;
            //   2:  top and left 16:9 frustum rays projected onto the lower clearing plane
            //       Y = 0.00 stay strictly inside FieldLight_A25 (X >= -32, Z >= 32) on every
            //       frame at both Far (0.84x) and Very Far (0.70x) (zero sky-blue void sliver).
            for (const uint8_t distIdx : std::array<uint8_t, 2>{3U, 4U}) {
                AlbwRuntimeHooks gulleyHooks;
                AlbwRuntimeConfig gCfg{};
                gCfg.CameraDistanceIndex = distIdx;
                gCfg.WidescreenFrustumEnabled = true;

                sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
                sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 26);
                sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 0);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 0U, 2.0F);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 3.0F);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 49.5F);
                gulleyHooks.Update(sim.Mem, gCfg);

                struct CamOut {
                    float PosX = 0.0F, PosY = 0.0F, PosZ = 0.0F;
                    float AtX = 0.0F, AtY = 0.0F, AtZ = 0.0F;
                };
                auto stepGulley = [&](float ax, float ay, float az) -> CamOut {
                    sim.SetCameraVectors(ax, ay + 22.0F, az + 11.5F, ax, ay, az);
                    FakeState st{};
                    st.r[0] = SyntheticAlbw::kLookAtCamera;
                    st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                    uint32_t next = 0U;
                    Require(gulleyHooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &next),
                            "Gulley cutscene camera hook executes");
                    CamOut out{};
                    out.PosX = sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtPosOffset + 0U);
                    out.PosY = sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtPosOffset + 4U);
                    out.PosZ = sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtPosOffset + 8U);
                    out.AtX = sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtAtOffset + 0U);
                    out.AtY = sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtAtOffset + 4U);
                    out.AtZ = sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtAtOffset + 8U);
                    gulleyHooks.Update(sim.Mem, gCfg);
                    return out;
                };

                auto checkNoA25Void = [&](const CamOut& c, const char* label) {
                    const float fx = c.AtX - c.PosX;
                    const float fy = c.AtY - c.PosY;
                    const float fz = c.AtZ - c.PosZ;
                    const float fLen = std::sqrt(fx * fx + fy * fy + fz * fz);
                    const float fux = fx / fLen, fuy = fy / fLen, fuz = fz / fLen;
                    // Right = normalize(forward x (0,1,0))
                    const float rxRaw = -fuz, rzRaw = fux;
                    const float rLen = std::hypot(rxRaw, rzRaw);
                    const float rux = rxRaw / rLen, ruz = rzRaw / rLen;
                    // Up = right x forward
                    const float uux = -ruz * fuy;
                    const float uuy = ruz * fux - rux * fuz;
                    const float uuz = rux * fuy;
                    const float tanHalfY = std::tan(24.0F * 0.5F * 3.14159265F / 180.0F);
                    const float tanHalfX = tanHalfY * (16.0F / 9.0F);
                    float minX = 1e9F, minZ = 1e9F;
                    for (float sx : std::array<float, 2>{-1.0F, 1.0F}) {
                        for (float sy : std::array<float, 2>{-1.0F, 1.0F}) {
                            const float dx = fux + sx * tanHalfX * rux + sy * tanHalfY * uux;
                            const float dy = fuy + sy * tanHalfY * uuy;
                            const float dz = fuz + sx * tanHalfX * ruz + sy * tanHalfY * uuz;
                            if (dy < -1e-4F) {
                                const float t = (0.0F - c.PosY) / dy; // lower clearing plane Y = 0.00
                                minX = std::min(minX, c.PosX + t * dx);
                                minZ = std::min(minZ, c.PosZ + t * dz);
                            }
                        }
                    }
                    Require(minX >= -32.02F && minZ >= 31.98F, label);
                };

                // Frame 0 in A26 before crossing West into A25.
                (void)stepGulley(2.0F, 4.5F, 49.5F);

                // Cross West into A25 (X=[-32, 0], Z=[32, 64]) with 34-frame border pan + rem=0/1 settle.
                sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 25);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 0U, -1.2F);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 3.0F);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 49.11F);
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, -8.39F);
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 4U, 4.50F);
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 49.11F);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 34);

                CamOut prev{};
                for (int32_t rem = 33; rem >= 0; --rem) {
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, rem);
                    const float u = static_cast<float>(34 - rem) / 34.0F;
                    prev = stepGulley(2.0F + (-8.39F - 2.0F) * u, 4.50F, 49.5F + (49.11F - 49.5F) * u);
                }
                // 1-frame settleHalfStep (rem=0/1) leaves mBorderPan.Active == true.
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 1);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, 0);
                prev = stepGulley(-8.39F, 4.50F, 49.11F);

                // Critical preemption frame: Gulley 64-frame cutscene starts immediately (rem=63/64,
                // targetAt=(-22.50, 0.00, 37.00)) while EventMgr is still 0.
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, -22.50F);
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 4U, 0.00F);
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 37.00F);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 64);

                auto smoothStep = [](float t) -> float {
                    const float c = std::clamp(t, 0.0F, 1.0F);
                    return c * c * (3.0F - 2.0F * c);
                };

                float maxJumpOnStart = 0.0F;
                for (int f = 0; f < 64; ++f) {
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset,
                                   63 - f);
                    const float s = smoothStep(static_cast<float>(f) / 64.0F);
                    const float rawX = -8.39F + (-22.50F - (-8.39F)) * s;
                    const float rawY = 4.50F + (0.00F - 4.50F) * s;
                    const float rawZ = 49.11F + (37.00F - 49.11F) * s;
                    const CamOut cur = stepGulley(rawX, rawY, rawZ);
                    const float stepDist = std::hypot(cur.AtX - prev.AtX, cur.AtZ - prev.AtZ);
                    if (f <= 2) {
                        maxJumpOnStart = std::max(maxJumpOnStart, stepDist);
                    }
                    // Every frame must keep lower clearing Y=0.00 inside X>=-32, Z>=32 (zero blue void).
                    checkNoA25Void(cur, "Gulley cutscene entry keeps clearing Y=0.00 inside A25 bounds (zero blue void)");
                    prev = cur;
                }
                Require(maxJumpOnStart < 1.2F,
                        "Cutscene pan preempting border pan after rem=0/1 never teleports 1 frame to distant target");

                // Hold at Gulley for 3 frames with rem=-1.
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                for (int h = 0; h < 3; ++h) {
                    prev = stepGulley(-22.50F, 0.00F, 37.00F);
                    checkNoA25Void(prev, "Gulley clearing hold stays free of top/left sky-blue void");
                }

                // 64-frame return from Gulley (-22.50, 0.00, 37.00) -> Link (-8.39, 4.50, 48.16):
                // verify smooth diagonal X+Z motion all the way through late frames (zero 13-frame East-wall stall)
                // AND zero departure blue void as camAt.Y rises back above 0.00.
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, -8.39F);
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 4U, 4.50F);
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 48.16F);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 64);

                std::vector<CamOut> retFrames;
                retFrames.reserve(65U);
                for (int f = 0; f < 64; ++f) {
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset,
                                   63 - f);
                    const float s = smoothStep(static_cast<float>(f) / 64.0F);
                    const float rawX = -22.50F + (-8.39F - (-22.50F)) * s;
                    const float rawY = 0.00F + (4.50F - 0.00F) * s;
                    const float rawZ = 37.00F + (48.16F - 37.00F) * s;
                    const CamOut cur = stepGulley(rawX, rawY, rawZ);
                    checkNoA25Void(cur, "Gulley return departure stays free of top/left sky-blue void");
                    retFrames.push_back(cur);
                }
                // Check late frames f=48..58 keep moving smoothly without wall stall:
                // At Far (0.84x), A25 has horizontal room so BOTH X and Z advance smoothly on
                // a single diagonal (no 13-frame East-border wall stall); at Very Far (0.70x),
                // A25's 32u width is nearly full-screen so Z advances smoothly with monotonic X.
                for (size_t f = 48U; f <= 58U; ++f) {
                    const float dx = retFrames[f].AtX - retFrames[f - 1U].AtX;
                    const float dz = retFrames[f].AtZ - retFrames[f - 1U].AtZ;
                    if (distIdx == 3U) {
                        Require(dx > 0.015F && dz > 0.015F,
                                "Gulley return at Far moves smoothly along single diagonal without East-border wall stall");
                    } else {
                        Require(dx >= -1e-4F && dz > 0.015F,
                                "Gulley return at Very Far moves smoothly with monotonic X and Z");
                    }
                }
                // Post-return gameplay frame (rem=-1) hands off with <0.05u error.
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                const CamOut postRet = stepGulley(-8.39F, 4.50F, 48.16F);
                Require(std::hypot(postRet.AtX - retFrames.back().AtX,
                                   postRet.AtZ - retFrames.back().AtZ) < 0.08F,
                        "Gulley return hands off smoothly into gameplay with zero end snap");
            }

            // Regression (Task 1A mid-pan preemption + 1B unclamped open-field pan preservation):
            //   - Mid-pan EventMgr activation or same-total timer restart aborts mBorderPan cleanly;
            //   - Unclamped curved pan inside a spacious 64x64 area (A15) is NOT linearized.
            {
                AlbwRuntimeHooks miscHooks;
                AlbwRuntimeConfig mCfg{};
                mCfg.CameraDistanceIndex = 3U; // Far
                mCfg.WidescreenFrustumEnabled = true;
                sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
                sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 15);
                sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 0);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 0U, -96.0F);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 0.0F);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 0.0F);
                miscHooks.Update(sim.Mem, mCfg);

                auto stepPair = [&](float ax, float az) -> std::pair<float, float> {
                    sim.SetCameraVectors(ax, 22.0F, az + 11.5F, ax, 0.0F, az);
                    FakeState st{};
                    st.r[0] = SyntheticAlbw::kLookAtCamera;
                    st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                    uint32_t next = 0U;
                    Require(miscHooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &next),
                            "unclamped pan hook executes");
                    const float outX = sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtAtOffset + 0U);
                    const float outZ = sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtAtOffset + 8U);
                    miscHooks.Update(sim.Mem, mCfg);
                    return {outX, outZ};
                };

                // Open-field curved pan in center of A15 (X=[-128,-64], Z=[-32,32]):
                // neither start (-100, -4) nor end (-90, +4) is border-clamped -> arc preserved exactly!
                (void)stepPair(-100.0F, -4.0F);
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, -90.0F);
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 4U, 0.0F);
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 4.0F);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 20);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, 19);
                (void)stepPair(-100.0F, -4.0F);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, 10);
                // Midpoint curves off the straight line by +3.0u in Z.
                const auto midArc = stepPair(-95.0F, 3.0F);
                Require(ApproxEqual(midArc.first, -95.0F, 1e-3F) && ApproxEqual(midArc.second, 3.0F, 1e-3F),
                        "Unclamped open-field curved pan preserves native camera arc untouched");

                // Mid-pan timer restart preemption during A26 -> A25 border pan:
                sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 26);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 0U, 2.0F);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 48.0F);
                (void)stepPair(2.0F, 48.0F);

                sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 25);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 0U, -1.5F);
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, -8.5F);
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 48.0F);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 34);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, 33);
                (void)stepPair(1.0F, 48.0F);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, 20);
                const auto beforeRestart = stepPair(-3.0F, 48.0F);
                // Sudden same-total timer restart (rem jumps 20 -> 33) + distant target (-22.5, 37.0):
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, -22.5F);
                sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 37.0F);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, 33);
                const auto afterRestart = stepPair(-3.2F, 47.9F);
                Require(std::hypot(afterRestart.first - beforeRestart.first,
                                   afterRestart.second - beforeRestart.second) < 1.5F,
                        "Mid-pan timer restart + target jump preempts mBorderPan cleanly with zero teleport");
            }

            // Regression: FieldLight_A26 Weather Vane / Gulley scripted dialogue zoom-in &
            // zoom-out with simultaneous camPos, camAt, and fovyDeg changes across the 32x32
            // zone border clamp at Very Far (0.70x) and Far (0.84x):
            //   A: Timed 60f dialogue zoom-in & zoom-out (9.0 -> 11.5, dist 24.8 -> 12.3, fovy 24 -> 20)
            //      is strictly monotonic with zero reversal, zero velocity-halving kink, zero stall,
            //      zero 12x snap, and zero sky-blue void on every frame.
            //   B: Timed 60f dialogue zoom crossing clamped center (17.5 -> 10.5) has zero initial
            //      wrong-way reversal on zoom-in and monotonic return on zoom-out.
            //   C: Timed small-XZ zoom (lenSq < 4.0) and lagging-camAt + rem=0/1 settle zoom-out
            //      advance smoothly with zero stall-dead -> 12x snap jump.
            //   D: Timerless scripted dialogue zoom-in & zoom-out (no 0x10C/0x110 timer, including
            //      angled talk cam) stays smooth, monotonic on zoom-out, and zero-void.
            //   E: Unclamped open-field dialogue zoom (center of 64x64 A15) leaves camAt untouched.
            {
                struct ZoomCamOut {
                    float PosX = 0.0F, PosY = 0.0F, PosZ = 0.0F;
                    float AtX = 0.0F, AtY = 0.0F, AtZ = 0.0F;
                    float FovyDeg = 24.0F;
                    float DistScale = 1.0F;
                };
                auto smoothStep = [](float t) -> float {
                    const float c = std::clamp(t, 0.0F, 1.0F);
                    return c * c * (3.0F - 2.0F * c);
                };
                auto checkNoA26Void = [&](const ZoomCamOut& c, const char* label) {
                    const float fx = c.AtX - c.PosX;
                    const float fy = c.AtY - c.PosY;
                    const float fz = c.AtZ - c.PosZ;
                    const float fLen = std::sqrt(fx * fx + fy * fy + fz * fz);
                    const float fux = fx / fLen, fuy = fy / fLen, fuz = fz / fLen;
                    const float rxRaw = -fuz, rzRaw = fux;
                    const float rLen = std::hypot(rxRaw, rzRaw);
                    const float rux = rxRaw / rLen, ruz = rzRaw / rLen;
                    const float uux = -ruz * fuy;
                    const float uuy = ruz * fux - rux * fuz;
                    const float uuz = rux * fuy;
                    const float tanHalfY =
                        std::tan(c.FovyDeg * 0.5F * 3.14159265F / 180.0F) * c.DistScale;
                    const float tanHalfX = tanHalfY * (16.0F / 9.0F);
                    float minX = 1.0e9F, maxX = -1.0e9F, minZ = 1.0e9F, maxZ = -1.0e9F;
                    for (float planeY : std::array<float, 3>{c.AtY, 2.82F, c.AtY + 0.15F}) {
                        for (float sx : std::array<float, 2>{-1.0F, 1.0F}) {
                            for (float sy : std::array<float, 2>{-1.0F, 1.0F}) {
                                const float dx = fux + sx * tanHalfX * rux + sy * tanHalfY * uux;
                                const float dy = fuy + sy * tanHalfY * uuy;
                                const float dz = fuz + sx * tanHalfX * ruz + sy * tanHalfY * uuz;
                                if (dy < -1.0e-4F) {
                                    const float t = (planeY - c.PosY) / dy;
                                    minX = std::min(minX, c.PosX + t * dx);
                                    maxX = std::max(maxX, c.PosX + t * dx);
                                    minZ = std::min(minZ, c.PosZ + t * dz);
                                    maxZ = std::max(maxZ, c.PosZ + t * dz);
                                }
                            }
                        }
                    }
                    Require(minX >= -0.05F && maxX <= 32.05F && minZ >= 31.95F && maxZ <= 64.05F, label);
                };

                auto runStep = [&](AlbwRuntimeHooks& h, const AlbwRuntimeConfig& cfg,
                                   float px, float py, float pz,
                                   float ax, float ay, float az, float fovyDeg) -> ZoomCamOut {
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraFovyDegOffset,
                                   fovyDeg);
                    sim.SetCameraVectors(px, py, pz, ax, ay, az);
                    FakeState st{};
                    st.r[0] = SyntheticAlbw::kLookAtCamera;
                    st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                    uint32_t next = 0U;
                    Require(h.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &next),
                            "A26 dialogue zoom camera hook executes");
                    ZoomCamOut out{};
                    out.PosX = sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtPosOffset + 0U);
                    out.PosY = sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtPosOffset + 4U);
                    out.PosZ = sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtPosOffset + 8U);
                    out.AtX = sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtAtOffset + 0U);
                    out.AtY = sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtAtOffset + 4U);
                    out.AtZ = sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtAtOffset + 8U);
                    out.FovyDeg = fovyDeg;
                    out.DistScale = h.SmoothDistScale();
                    h.Update(sim.Mem, cfg);
                    return out;
                };

                // A & B: Timed 60f dialogue zoom-in & zoom-out at Very Far (0.70x) and Far (0.84x).
                struct TimedZoomScenario {
                    uint8_t DistIdx;
                    float StartX;
                    float EndX;
                    int TotalFrames;
                    bool LagAt;
                    bool UseSettle;
                };
                const std::array<TimedZoomScenario, 5> kTimedScenarios{{
                    {4U, 9.0F, 11.5F, 60, false, false},  // A1: Very Far standard Weather Vane zoom
                    {3U, 9.0F, 11.5F, 60, false, false},  // A2: Far standard Weather Vane zoom
                    {4U, 17.5F, 10.5F, 60, false, false}, // B:  Very Far crossing clamped center 16.0
                    {4U, 9.0F, 9.8F, 48, false, false},   // C1: Very Far small XZ translation (lenSq < 4)
                    {4U, 8.0F, 12.0F, 36, true, true},    // C2: Very Far lagging camAt + rem=0/1 settle
                }};
                for (const TimedZoomScenario& sc : kTimedScenarios) {
                    AlbwRuntimeHooks zHooks;
                    AlbwRuntimeConfig zCfg{};
                    zCfg.CameraDistanceIndex = sc.DistIdx;
                    zCfg.WidescreenFrustumEnabled = true;

                    sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
                    sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 26);
                    sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 0);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 0U, sc.StartX);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 3.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 48.0F);
                    zHooks.Update(sim.Mem, zCfg);

                    // Warm steady normal gameplay in FieldLight_A26.
                    ZoomCamOut steadyOut{};
                    for (int i = 0; i < 12; ++i) {
                        steadyOut = runStep(zHooks, zCfg, sc.StartX, 26.5F, 59.5F,
                                            sc.StartX, 4.5F, 48.0F, 24.0F);
                        checkNoA26Void(steadyOut, "A26 steady gameplay stays strictly void-free");
                    }

                    // Zoom-in into Weather Vane / Gulley dialogue.
                    sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 1);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, sc.EndX);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 4U, 4.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 47.0F);
                    const int nFrames = sc.TotalFrames;
                    const int extraFrames = sc.UseSettle ? 2 : 1;
                    std::vector<ZoomCamOut> inFrames;
                    inFrames.reserve(static_cast<size_t>(nFrames + extraFrames));
                    ZoomCamOut prev = steadyOut;
                    float maxInStep = 0.0F;
                    for (int f = 0; f < nFrames + extraFrames; ++f) {
                        if (f < nFrames) {
                            sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, nFrames);
                            sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset,
                                           nFrames - 1 - f);
                        } else if (sc.UseSettle && f == nFrames) {
                            sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 1);
                            sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, 0);
                        } else {
                            sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset,
                                           sc.UseSettle ? 1 : nFrames);
                            sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                        }
                        const float u = smoothStep(std::min(1.0F, static_cast<float>(f) / static_cast<float>(nFrames)));
                        const float ax = sc.StartX + (sc.EndX - sc.StartX) * u;
                        const float ay = 4.5F + (4.0F - 4.5F) * u;
                        const float az = 48.0F + (47.0F - 48.0F) * u;
                        const float offY = 22.0F + (10.5F - 22.0F) * u;
                        const float offZ = 11.5F + (6.5F - 11.5F) * u;
                        const float fov = 24.0F + (20.0F - 24.0F) * u;
                        const ZoomCamOut cur = runStep(zHooks, zCfg, ax, ay + offY, az + offZ, ax, ay, az, fov);
                        checkNoA26Void(cur, "A26 dialogue zoom-in stays strictly inside zone bounds");
                        const float dAtX = cur.AtX - prev.AtX;
                        // Net motion is West (steadyOut.AtX > sc.EndX): AtX must be monotonically non-increasing!
                        Require(dAtX <= 2.0e-3F,
                                "A26 dialogue zoom-in must never reverse direction against net zoom target");
                        maxInStep = std::max(maxInStep, std::fabs(dAtX));
                        inFrames.push_back(cur);
                        prev = cur;
                    }
                    Require(std::fabs(inFrames.back().AtX - sc.EndX) < 0.05F && maxInStep < 0.45F,
                            "A26 dialogue zoom-in lands cleanly on dialogue target with bounded velocity");

                    // Hold dialogue close-up for 10 frames.
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                    for (int h = 0; h < 10; ++h) {
                        prev = runStep(zHooks, zCfg, sc.EndX, 14.5F, 53.5F, sc.EndX, 4.0F, 47.0F, 20.0F);
                        checkNoA26Void(prev, "A26 dialogue hold stays void-free");
                    }

                    // Zoom-out back to normal gameplay.
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, sc.StartX);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 4U, 4.5F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 48.0F);
                    std::vector<ZoomCamOut> outFrames;
                    outFrames.reserve(static_cast<size_t>(nFrames + extraFrames));
                    float prevStepX = 0.0F;
                    float maxOutStep = 0.0F;
                    for (int f = 0; f < nFrames + extraFrames; ++f) {
                        if (f < nFrames) {
                            sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, nFrames);
                            sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset,
                                           nFrames - 1 - f);
                        } else if (sc.UseSettle && f == nFrames) {
                            sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 1);
                            sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, 0);
                        } else {
                            sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset,
                                           sc.UseSettle ? 1 : nFrames);
                            sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                        }
                        const float u = smoothStep(std::min(1.0F, static_cast<float>(f) / static_cast<float>(nFrames)));
                        const float uAt = (sc.LagAt && f < nFrames) ? std::min(1.0F, u * 0.45F) : u;
                        const float ax = sc.EndX + (sc.StartX - sc.EndX) * uAt;
                        const float ay = 4.0F + (4.5F - 4.0F) * u;
                        const float az = 47.0F + (48.0F - 47.0F) * uAt;
                        const float offY = 10.5F + (22.0F - 10.5F) * u;
                        const float offZ = 6.5F + (11.5F - 6.5F) * u;
                        const float fov = 20.0F + (24.0F - 20.0F) * u;
                        const ZoomCamOut cur = runStep(zHooks, zCfg, ax, ay + offY, az + offZ, ax, ay, az, fov);
                        checkNoA26Void(cur, "A26 dialogue zoom-out stays strictly inside zone bounds");
                        const float dAtX = cur.AtX - prev.AtX;
                        // Net motion is East (sc.EndX < steadyOut.AtX): AtX must be monotonically non-decreasing!
                        Require(dAtX >= -2.0e-3F,
                                "A26 dialogue zoom-out must never reverse direction before hitting border clamp");
                        // Reject mid/late-pan stall-dead -> snap jump (e.g. 12x jump in clip 2026122520212200).
                        if (f > nFrames / 2 && dAtX > 0.08F) {
                            Require(dAtX <= std::max(0.08F, prevStepX * 3.0F),
                                    "A26 dialogue zoom-out must never stall and snap-jump on late/exit frames");
                        }
                        prevStepX = dAtX;
                        maxOutStep = std::max(maxOutStep, dAtX);
                        outFrames.push_back(cur);
                        prev = cur;
                    }
                    // Post-dialogue gameplay handoff must land seamlessly on steadyOut with zero snap.
                    sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 0);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                    const ZoomCamOut postZoomOut =
                        runStep(zHooks, zCfg, sc.StartX, 26.5F, 59.5F, sc.StartX, 4.5F, 48.0F, 24.0F);
                    Require(std::fabs(postZoomOut.AtX - outFrames.back().AtX) < 0.05F &&
                                std::fabs(postZoomOut.AtX - steadyOut.AtX) < 0.05F &&
                                maxOutStep < 0.45F,
                            "A26 dialogue zoom-out hands off seamlessly to gameplay with zero end snap");
                }

                // D: Timerless scripted dialogue zoom-in & zoom-out (rem=-1, total=0, including angled talk cam).
                {
                    AlbwRuntimeHooks tlHooks;
                    AlbwRuntimeConfig tlCfg{};
                    tlCfg.CameraDistanceIndex = 4U; // Very Far
                    tlCfg.WidescreenFrustumEnabled = true;
                    sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
                    sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 26);
                    sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 0);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 0U, 10.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 3.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 48.0F);
                    tlHooks.Update(sim.Mem, tlCfg);

                    ZoomCamOut steady{};
                    for (int i = 0; i < 12; ++i) {
                        steady = runStep(tlHooks, tlCfg, 10.0F, 26.5F, 59.5F, 10.0F, 4.5F, 48.0F, 24.0F);
                        checkNoA26Void(steady, "timerless A26 steady gameplay is void-free");
                    }
                    sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 1);
                    ZoomCamOut prev = steady;
                    for (int f = 0; f <= 66; ++f) {
                        const float u = smoothStep(std::min(1.0F, static_cast<float>(f) / 60.0F));
                        const float ax = 10.0F + (9.5F - 10.0F) * u;
                        const float ay = 4.5F + (4.0F - 4.5F) * u;
                        const float az = 48.0F + (47.0F - 48.0F) * u;
                        const float offX = 1.8F * u; // angled top-down talk cam (|fx/fz| = 0.28 < 0.35)
                        const float offY = 22.0F + (11.0F - 22.0F) * u;
                        const float offZ = 11.5F + (6.5F - 11.5F) * u;
                        const float fov = 24.0F + (20.0F - 24.0F) * u;
                        const ZoomCamOut cur = runStep(tlHooks, tlCfg, ax + offX, ay + offY, az + offZ, ax, ay, az, fov);
                        checkNoA26Void(cur, "timerless angled dialogue zoom-in stays void-free");
                        Require(cur.AtX <= prev.AtX + 0.015F,
                                "timerless angled dialogue zoom-in avoids wrong-way East reversal");
                        prev = cur;
                    }
                    // Hold dialogue close-up for 12 frames before zooming out.
                    for (int h = 0; h < 12; ++h) {
                        prev = runStep(tlHooks, tlCfg, 9.5F + 1.8F, 15.0F, 53.5F, 9.5F, 4.0F, 47.0F, 20.0F);
                        checkNoA26Void(prev, "timerless dialogue hold stays void-free");
                    }
                    // Timerless zoom-out back to steady gameplay.
                    for (int f = 1; f <= 60; ++f) {
                        const float u = smoothStep(static_cast<float>(f) / 60.0F);
                        const float ax = 9.5F + (10.0F - 9.5F) * u;
                        const float ay = 4.0F + (4.5F - 4.0F) * u;
                        const float az = 47.0F + (48.0F - 47.0F) * u;
                        const float offX = 1.8F * (1.0F - u);
                        const float offY = 11.0F + (22.0F - 11.0F) * u;
                        const float offZ = 6.5F + (11.5F - 6.5F) * u;
                        const float fov = 20.0F + (24.0F - 20.0F) * u;
                        const ZoomCamOut cur = runStep(tlHooks, tlCfg, ax + offX, ay + offY, az + offZ, ax, ay, az, fov);
                        checkNoA26Void(cur, "timerless dialogue zoom-out stays void-free");
                        Require(cur.AtX >= prev.AtX - 5.0e-3F,
                                "timerless dialogue zoom-out is strictly monotonic East");
                        prev = cur;
                    }
                    Require(std::fabs(prev.AtX - steady.AtX) < 0.05F,
                            "timerless dialogue zoom-out lands cleanly at steady clamped gameplay framing");
                }

                // E: Unclamped center-of-area dialogue zoom (A15 Kakariko center) stays untouched.
                {
                    AlbwRuntimeHooks openHooks;
                    AlbwRuntimeConfig openCfg{};
                    openCfg.CameraDistanceIndex = 4U; // Very Far
                    openCfg.WidescreenFrustumEnabled = true;
                    sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
                    sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 15);
                    sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 0);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 0U, -96.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 0.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 0.0F);
                    openHooks.Update(sim.Mem, openCfg);
                    (void)runStep(openHooks, openCfg, -96.0F, 22.0F, 11.5F, -96.0F, 0.0F, 0.0F, 24.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, -94.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 4U, 0.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, -1.0F);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 30);
                    for (int f = 0; f < 30; ++f) {
                        sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, 29 - f);
                        const float u = smoothStep(static_cast<float>(f) / 30.0F);
                        const float ax = -96.0F + 2.0F * u;
                        const float az = -1.0F * u + 1.5F * std::sin(3.14159265F * u);
                        const float offY = 22.0F - 10.0F * u;
                        const float offZ = 11.5F - 5.0F * u;
                        const ZoomCamOut cur = runStep(openHooks, openCfg, ax, offY, az + offZ, ax, 0.0F, az, 24.0F - 4.0F * u);
                        Require(ApproxEqual(cur.AtX, ax, 1.0e-3F) && ApproxEqual(cur.AtZ, az, 1.0e-3F),
                                "Unclamped open-field dialogue zoom preserves native camAt arc untouched");
                    }
                    // Restore fovyDeg=24.0 for downstream tests sharing `sim`.
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraFovyDegOffset, 24.0F);
                }

                // F: Nested Gulley cutscene -> Weather Vane dialogue zoom-in & zoom-out
                //    in FieldLight_A26 while cutsceneEventActive == true and mSteadyCam
                //    holds stale full-gameplay A26 (32-wide clamp X=16.0):
                //      - F1: Outer cutscene zooms into intermediate cutscene-base at Weather
                //            Vane (unclamped X=11.0), nested dialogue zooms in (11.0 -> 10.5)
                //            and zooms out (10.5 -> 11.0) in 16 frames: zero East whip toward
                //            X=16.0, zero >0.25u (~15px) single-frame snap on handoff, and
                //            subsequent outer cutscene zoom-out still returns smoothly to X=16.0.
                //      - F2: Partial zoom-out without prior intermediate hold (single zoom-in
                //            from gameplay to close-up, then partial 16f zoom-out to cutscene
                //            base while cutsceneEventActive == true): target-consistency guard
                //            disarms hasSteadyDest cleanly with zero East whip and zero snap.
                {
                    // F1: Full nested cutscene sequence (Gameplay 16.0 -> Cutscene Base 11.0
                    //     -> Nested Close-up 10.5 -> Nested Zoom-Out 11.0 -> Final Return 16.0).
                    AlbwRuntimeHooks nestHooks;
                    AlbwRuntimeConfig nestCfg{};
                    nestCfg.CameraDistanceIndex = 4U; // Very Far (0.70x)
                    nestCfg.WidescreenFrustumEnabled = true;

                    sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
                    sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 26);
                    sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 0);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 0U, 12.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 3.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 48.0F);
                    nestHooks.Update(sim.Mem, nestCfg);

                    // 1. Warm normal gameplay outside Link's House -> mSteadyCam caches 32-wide X=16.0.
                    ZoomCamOut gameSteady{};
                    for (int i = 0; i < 12; ++i) {
                        gameSteady = runStep(nestHooks, nestCfg, 12.0F, 26.5F, 59.5F,
                                             12.0F, 4.5F, 48.0F, 24.0F);
                        checkNoA26Void(gameSteady, "nested F1 gameplay warm stays void-free");
                    }
                    Require(std::fabs(gameSteady.AtX - 16.0F) < 0.05F,
                            "nested F1 caches full-gameplay A26 center clamp at X=16.0");

                    // 2. Outer Gulley cutscene starts (cutsceneEventActive = true), zooms in to
                    //    intermediate cutscene-base (offY=13.5, offZ=7.5, fovy=22) and walks to
                    //    Weather Vane (X=11.0, unclamped!).
                    sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 1);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, 11.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 4U, 4.2F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 48.0F);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 40);
                    ZoomCamOut prev = gameSteady;
                    for (int f = 0; f <= 40; ++f) {
                        sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset,
                                       (f < 40) ? (39 - f) : -1);
                        const float u = smoothStep(std::min(1.0F, static_cast<float>(f) / 40.0F));
                        const float ax = 12.0F + (11.0F - 12.0F) * u;
                        const float ay = 4.5F + (4.2F - 4.5F) * u;
                        const float offY = 22.0F + (13.5F - 22.0F) * u;
                        const float offZ = 11.5F + (7.5F - 11.5F) * u;
                        const float fov = 24.0F + (22.0F - 24.0F) * u;
                        prev = runStep(nestHooks, nestCfg, ax, ay + offY, 48.0F + offZ, ax, ay, 48.0F, fov);
                        checkNoA26Void(prev, "nested F1 outer cutscene zoom-in stays void-free");
                    }
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                    for (int h = 0; h < 12; ++h) {
                        prev = runStep(nestHooks, nestCfg, 11.0F, 4.2F + 13.5F, 48.0F + 7.5F,
                                       11.0F, 4.2F, 48.0F, 22.0F);
                        checkNoA26Void(prev, "nested F1 intermediate cutscene hold stays void-free");
                    }
                    const ZoomCamOut cutsceneBase = prev;
                    Require(std::fabs(cutsceneBase.AtX - 11.0F) < 0.05F,
                            "nested F1 intermediate cutscene-base is unclamped at Weather Vane X=11.0");

                    // 3. Nested Weather Vane dialogue zoom-in (11.0 -> 10.5, offY 13.5 -> 9.5, fovy 22 -> 20).
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, 10.5F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 4U, 4.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 47.5F);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 20);
                    for (int f = 0; f <= 20; ++f) {
                        sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset,
                                       (f < 20) ? (19 - f) : -1);
                        const float u = smoothStep(std::min(1.0F, static_cast<float>(f) / 20.0F));
                        const float ax = 11.0F + (10.5F - 11.0F) * u;
                        const float ay = 4.2F + (4.0F - 4.2F) * u;
                        const float az = 48.0F + (47.5F - 48.0F) * u;
                        const float offY = 13.5F + (9.5F - 13.5F) * u;
                        const float offZ = 7.5F + (5.5F - 7.5F) * u;
                        const float fov = 22.0F + (20.0F - 22.0F) * u;
                        prev = runStep(nestHooks, nestCfg, ax, ay + offY, az + offZ, ax, ay, az, fov);
                        checkNoA26Void(prev, "nested F1 Weather Vane zoom-in stays void-free");
                    }
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                    for (int h = 0; h < 10; ++h) {
                        prev = runStep(nestHooks, nestCfg, 10.5F, 4.0F + 9.5F, 47.5F + 5.5F,
                                       10.5F, 4.0F, 47.5F, 20.0F);
                        checkNoA26Void(prev, "nested F1 Weather Vane hold stays void-free");
                    }

                    // 4. Nested Weather Vane dialogue zoom-out (16f: f=429..444) while cutsceneEventActive
                    //    stays true: MUST return smoothly to Weather Vane X=11.0 with ZERO East whip
                    //    toward Link's House center (16.0) and ZERO single-frame snap on f=445!
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, 11.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 4U, 4.2F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 48.0F);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 16);
                    float maxNestedAtX = prev.AtX;
                    float maxNestedStepX = 0.0F;
                    for (int f = 0; f <= 16; ++f) {
                        sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset,
                                       (f < 16) ? (15 - f) : -1);
                        const float u = smoothStep(std::min(1.0F, static_cast<float>(f) / 16.0F));
                        const float ax = 10.5F + (11.0F - 10.5F) * u;
                        const float ay = 4.0F + (4.2F - 4.0F) * u;
                        const float az = 47.5F + (48.0F - 47.5F) * u;
                        const float offY = 9.5F + (13.5F - 9.5F) * u;
                        const float offZ = 5.5F + (7.5F - 5.5F) * u;
                        const float fov = 20.0F + (22.0F - 20.0F) * u;
                        const ZoomCamOut cur = runStep(nestHooks, nestCfg, ax, ay + offY, az + offZ, ax, ay, az, fov);
                        checkNoA26Void(cur, "nested F1 Weather Vane zoom-out stays void-free");
                        const float dAtX = cur.AtX - prev.AtX;
                        Require(dAtX >= -2.0e-3F,
                                "nested F1 Weather Vane zoom-out is strictly monotonic toward cutscene base");
                        maxNestedAtX = std::max(maxNestedAtX, cur.AtX);
                        maxNestedStepX = std::max(maxNestedStepX, std::fabs(dAtX));
                        prev = cur;
                    }
                    // Post-nested-zoom-out handoff frames (f=445..450, cutsceneEventActive still true).
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                    for (int h = 0; h < 6; ++h) {
                        const ZoomCamOut cur = runStep(nestHooks, nestCfg, 11.0F, 4.2F + 13.5F, 48.0F + 7.5F,
                                                       11.0F, 4.2F, 48.0F, 22.0F);
                        checkNoA26Void(cur, "nested F1 post-dialogue cutscene hold stays void-free");
                        maxNestedStepX = std::max(maxNestedStepX, std::fabs(cur.AtX - prev.AtX));
                        maxNestedAtX = std::max(maxNestedAtX, cur.AtX);
                        prev = cur;
                    }
                    Require(maxNestedAtX <= 11.10F && maxNestedStepX < 0.25F &&
                                std::fabs(prev.AtX - 11.0F) < 0.05F,
                            "nested F1 Weather Vane zoom-out has zero East whip to Link's House center and zero handoff snap");

                    // 5. Outer Gulley cutscene finally ends and zooms out (11.0 -> full gameplay 16.0):
                    //    must pop the inner framing and smoothly return to full gameplay X=16.0.
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, 12.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 4U, 4.5F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 48.0F);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 40);
                    float maxFinalStepX = 0.0F;
                    for (int f = 0; f <= 40; ++f) {
                        sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset,
                                       (f < 40) ? (39 - f) : -1);
                        const float u = smoothStep(std::min(1.0F, static_cast<float>(f) / 40.0F));
                        const float ax = 11.0F + (12.0F - 11.0F) * u;
                        const float ay = 4.2F + (4.5F - 4.2F) * u;
                        const float offY = 13.5F + (22.0F - 13.5F) * u;
                        const float offZ = 7.5F + (11.5F - 7.5F) * u;
                        const float fov = 22.0F + (24.0F - 22.0F) * u;
                        const ZoomCamOut cur = runStep(nestHooks, nestCfg, ax, ay + offY, 48.0F + offZ, ax, ay, 48.0F, fov);
                        checkNoA26Void(cur, "nested F1 final outer zoom-out stays void-free");
                        Require(cur.AtX >= prev.AtX - 2.0e-3F,
                                "nested F1 final outer zoom-out is monotonic East back to gameplay");
                        maxFinalStepX = std::max(maxFinalStepX, cur.AtX - prev.AtX);
                        prev = cur;
                    }
                    sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 0);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                    const ZoomCamOut finalGame = runStep(nestHooks, nestCfg, 12.0F, 26.5F, 59.5F,
                                                         12.0F, 4.5F, 48.0F, 24.0F);
                    Require(std::fabs(finalGame.AtX - prev.AtX) < 0.05F &&
                                std::fabs(finalGame.AtX - gameSteady.AtX) < 0.05F &&
                                maxFinalStepX < 0.45F,
                            "nested F1 outer cutscene return lands seamlessly on gameplay X=16.0");

                    // F2: Single zoom-in from gameplay directly to close-up followed by a PARTIAL
                    //     16f zoom-out to intermediate cutscene base (while cutsceneEventActive == true):
                    //     verifies Defense Layer 2 (no pTimer^2 East whip + smooth re-anchor + blend).
                    AlbwRuntimeHooks partHooks;
                    sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 0);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                    partHooks.Update(sim.Mem, nestCfg);
                    for (int i = 0; i < 12; ++i) {
                        prev = runStep(partHooks, nestCfg, 12.0F, 26.5F, 59.5F, 12.0F, 4.5F, 48.0F, 24.0F);
                    }
                    sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 1);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, 10.5F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 4U, 4.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 47.5F);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 30);
                    for (int f = 0; f <= 30; ++f) {
                        sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset,
                                       (f < 30) ? (29 - f) : -1);
                        const float u = smoothStep(std::min(1.0F, static_cast<float>(f) / 30.0F));
                        const float ax = 12.0F + (10.5F - 12.0F) * u;
                        const float ay = 4.5F + (4.0F - 4.5F) * u;
                        const float az = 48.0F + (47.5F - 48.0F) * u;
                        const float offY = 22.0F + (9.5F - 22.0F) * u;
                        const float offZ = 11.5F + (5.5F - 11.5F) * u;
                        const float fov = 24.0F + (20.0F - 24.0F) * u;
                        prev = runStep(partHooks, nestCfg, ax, ay + offY, az + offZ, ax, ay, az, fov);
                    }
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                    for (int h = 0; h < 8; ++h) {
                        prev = runStep(partHooks, nestCfg, 10.5F, 4.0F + 9.5F, 47.5F + 5.5F,
                                       10.5F, 4.0F, 47.5F, 20.0F);
                    }
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, 11.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 4U, 4.2F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 48.0F);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 16);
                    float maxPartAtX = prev.AtX;
                    float maxPartStepX = 0.0F;
                    for (int f = 0; f <= 16; ++f) {
                        sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset,
                                       (f < 16) ? (15 - f) : -1);
                        const float u = smoothStep(std::min(1.0F, static_cast<float>(f) / 16.0F));
                        const float ax = 10.5F + (11.0F - 10.5F) * u;
                        const float ay = 4.0F + (4.2F - 4.0F) * u;
                        const float az = 47.5F + (48.0F - 47.5F) * u;
                        const float offY = 9.5F + (13.5F - 9.5F) * u;
                        const float offZ = 5.5F + (7.5F - 5.5F) * u;
                        const float fov = 20.0F + (22.0F - 20.0F) * u;
                        const ZoomCamOut cur = runStep(partHooks, nestCfg, ax, ay + offY, az + offZ, ax, ay, az, fov);
                        checkNoA26Void(cur, "nested F2 partial zoom-out stays void-free");
                        maxPartAtX = std::max(maxPartAtX, cur.AtX);
                        maxPartStepX = std::max(maxPartStepX, std::fabs(cur.AtX - prev.AtX));
                        prev = cur;
                    }
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                    for (int h = 0; h < 20; ++h) {
                        const ZoomCamOut cur = runStep(partHooks, nestCfg, 11.0F, 4.2F + 13.5F, 48.0F + 7.5F,
                                                       11.0F, 4.2F, 48.0F, 22.0F);
                        checkNoA26Void(cur, "nested F2 post-partial hold stays void-free");
                        maxPartStepX = std::max(maxPartStepX, std::fabs(cur.AtX - prev.AtX));
                        prev = cur;
                    }
                    Require(maxPartAtX < 12.2F && maxPartStepX < 0.25F &&
                                std::fabs(prev.AtX - 11.0F) < 0.05F,
                            "nested F2 partial zoom-out disarms stale mSteadyCam with zero East whip and zero handoff snap");
                }

                // G: mNativePan completion handoff with non-zero residual delta MUST arm
                //    mEdgeShiftBlending instead of snapping in 1 frame (Bug B).
                {
                    AlbwRuntimeHooks handHooks;
                    AlbwRuntimeConfig handCfg{};
                    handCfg.CameraDistanceIndex = 3U; // Far (0.84x)
                    handCfg.WidescreenFrustumEnabled = true;

                    sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
                    sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 17); // A17 [-32,32]x[-32,32]
                    sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 1);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 0U, -22.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 3.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 0.0F);
                    handHooks.Update(sim.Mem, handCfg);

                    // Start near West wall of A17 (raw X=-22.0 is clamped East to ~-15.6 -> startClamped=true).
                    ZoomCamOut prev = runStep(handHooks, handCfg, -22.0F, 26.5F, 11.5F, -22.0F, 4.5F, 0.0F, 24.0F);
                    // Timed 20f pan targeting unclamped X=-10.0 while guest camAt finishes at X=-14.0
                    // (both unclamped at end -> 4.0u residual between appliedFinalAtX and curClampedX).
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, -10.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 4U, 4.5F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 0.0F);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 20);
                    for (int f = 0; f <= 20; ++f) {
                        sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset,
                                       (f < 20) ? (19 - f) : -1);
                        const float u = smoothStep(std::min(1.0F, static_cast<float>(f) / 20.0F));
                        const float ax = -22.0F + (-14.0F - (-22.0F)) * u;
                        prev = runStep(handHooks, handCfg, ax, 26.5F, 11.5F, ax, 4.5F, 0.0F, 24.0F);
                    }
                    const float panEndX = prev.AtX;
                    const float expectedResidual = std::fabs(panEndX - (-14.0F));
                    Require(expectedResidual > 3.0F,
                            "mNativePan completion residual scenario produces >3.0u end discrepancy");
                    // On post-pan frame 1, mEdgeShiftBlending must absorb the residual smoothly (~25% step)
                    // instead of teleporting the full >3.0u delta in 1 frame.
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                    const ZoomCamOut handoff1 =
                        runStep(handHooks, handCfg, -14.0F, 26.5F, 11.5F, -14.0F, 4.5F, 0.0F, 24.0F);
                    const float firstHandoffStep = std::fabs(handoff1.AtX - panEndX);
                    Require(firstHandoffStep < 0.35F * expectedResidual && firstHandoffStep > 0.15F * expectedResidual,
                            "mNativePan completion residual arms smooth mEdgeShiftBlending instead of 1-frame teleport");
                    ZoomCamOut cur = handoff1;
                    float prevStep = firstHandoffStep;
                    for (int s = 0; s < 40; ++s) {
                        const ZoomCamOut nextOut =
                            runStep(handHooks, handCfg, -14.0F, 26.5F, 11.5F, -14.0F, 4.5F, 0.0F, 24.0F);
                        const float step = std::fabs(nextOut.AtX - cur.AtX);
                        // Allow the final sub-pixel kBlendDoneShiftEps (0.015u) settle snap.
                        Require(step <= prevStep + 0.015F,
                                "mNativePan completion handoff blend decays monotonically");
                        prevStep = step;
                        cur = nextOut;
                    }
                    Require(std::fabs(cur.AtX - (-14.0F)) < 0.05F,
                            "mNativePan completion handoff blend converges cleanly to curClampedX");
                }

                // H: FieldLight_A17 pan-left zoom-in hitting the West A17 interior clamp wall
                //    (Clip 3 regression): starting unclamped at X=-8.0 and panning West toward
                //    X=-25.0 while zooming in over 44 frames must decelerate smoothly without
                //    dropping dx abruptly to ~0 on wall contact (both timed and timerless).
                {
                    auto checkNoA17Void = [&](const ZoomCamOut& c, const char* label) {
                        const float fx = c.AtX - c.PosX;
                        const float fy = c.AtY - c.PosY;
                        const float fz = c.AtZ - c.PosZ;
                        const float fLen = std::sqrt(fx * fx + fy * fy + fz * fz);
                        const float fux = fx / fLen, fuy = fy / fLen, fuz = fz / fLen;
                        const float rxRaw = -fuz, rzRaw = fux;
                        const float rLen = std::hypot(rxRaw, rzRaw);
                        const float rux = rxRaw / rLen, ruz = rzRaw / rLen;
                        const float uux = -ruz * fuy;
                        const float uuy = ruz * fux - rux * fuz;
                        const float uuz = rux * fuy;
                        const float tanHalfY =
                            std::tan(c.FovyDeg * 0.5F * 3.14159265F / 180.0F) * c.DistScale;
                        const float tanHalfX = tanHalfY * (16.0F / 9.0F);
                        float minX = 1.0e9F, maxX = -1.0e9F;
                        float minZ = 1.0e9F, maxZ = -1.0e9F;
                        for (float sx : std::array<float, 2>{-1.0F, 1.0F}) {
                            for (float sy : std::array<float, 2>{-1.0F, 1.0F}) {
                                const float dx = fux + sx * tanHalfX * rux + sy * tanHalfY * uux;
                                const float dy = fuy + sy * tanHalfY * uuy;
                                const float dz = fuz + sx * tanHalfX * ruz + sy * tanHalfY * uuz;
                                if (dy < -1.0e-4F) {
                                    const float t = (c.AtY - c.PosY) / dy;
                                    minX = std::min(minX, c.PosX + t * dx);
                                    maxX = std::max(maxX, c.PosX + t * dx);
                                    minZ = std::min(minZ, c.PosZ + t * dz);
                                    maxZ = std::max(maxZ, c.PosZ + t * dz);
                                }
                            }
                        }
                        Require(minX >= -32.05F && maxX <= 32.05F && minZ >= -32.05F && maxZ <= 32.05F, label);
                    };

                    for (const bool timed : std::array<bool, 2>{true, false}) {
                        AlbwRuntimeHooks a17Hooks;
                        AlbwRuntimeConfig a17Cfg{};
                        a17Cfg.CameraDistanceIndex = 4U; // Very Far (0.70x)
                        a17Cfg.WidescreenFrustumEnabled = true;

                        sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
                        sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 17); // A17 [-32,32]x[-32,32]
                        sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 0);
                        sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                        sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 0U, -8.0F);
                        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 3.0F);
                        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 0.0F);
                        a17Hooks.Update(sim.Mem, a17Cfg);

                        ZoomCamOut prev{};
                        for (int i = 0; i < 8; ++i) {
                            prev = runStep(a17Hooks, a17Cfg, -8.0F, 26.5F, 11.5F, -8.0F, 4.5F, 0.0F, 24.0F);
                            checkNoA17Void(prev, "A17 warm start stays void-free");
                        }
                        Require(std::fabs(prev.AtX - (-8.0F)) < 0.05F,
                                "A17 start at X=-8.0 is unclamped");

                        sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 1);
                        if (timed) {
                            sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 0U, -25.0F);
                            sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 4U, 4.0F);
                            sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 0.0F);
                            sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 44);
                        }
                        float prevSpeed = 0.0F;
                        float maxDropRatio = 0.0F;
                        for (int f = 1; f <= 44; ++f) {
                            if (timed) {
                                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset,
                                               (f < 44) ? (44 - f) : -1);
                            }
                            const float u = smoothStep(static_cast<float>(f) / 44.0F);
                            const float ax = -8.0F + (-25.0F - (-8.0F)) * u;
                            const float ay = 4.5F + (4.0F - 4.5F) * u;
                            const float offY = 22.0F + (13.0F - 22.0F) * u;
                            const float offZ = 11.5F + (7.0F - 11.5F) * u;
                            const float fov = 24.0F + (20.0F - 24.0F) * u;
                            const ZoomCamOut cur = runStep(a17Hooks, a17Cfg, ax, ay + offY, offZ, ax, ay, 0.0F, fov);
                            checkNoA17Void(cur, "A17 pan-left zoom-in stays strictly inside West clamp wall");
                            const float speed = prev.AtX - cur.AtX; // positive moving West
                            Require(speed >= -2.0e-3F,
                                    "A17 pan-left zoom-in moves monotonically West with zero reversal");
                            if (f >= 12 && f <= 36 && prevSpeed > 0.25F) {
                                const float dropRatio = (prevSpeed - speed) / prevSpeed;
                                maxDropRatio = std::max(maxDropRatio, dropRatio);
                            }
                            prevSpeed = speed;
                            prev = cur;
                        }
                        if (timed) {
                            Require(maxDropRatio < 0.20F,
                                    "A17 timed pan-left zoom-in decelerates smoothly into West clamp wall with zero kink");
                        } else {
                            Require(maxDropRatio < 0.50F,
                                    "A17 timerless pan-left zoom-in preserves incoming velocity without +34->0 drop");
                        }
                    }
                    // Restore shared `sim` memory state for downstream tests.
                    sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
                    sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 15);
                    sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 0);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                    sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 0U, -96.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 0.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 0.0F);
                    sim.Mem.PutF32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraFovyDegOffset, 24.0F);
                }
            }

            // 5b. Outer-perimeter soft clamping (South perimeter A35/A36 and West Kakariko A15):
            //     Regular flat/cliff-walled world perimeters hold Very Far zoom without
            //     2x over-zooming or stepped-cliff bounce, while keeping Link comfortably
            //     framed (>= 30% from edge) and keeping zero unloaded void off-screen.
            {
                AlbwRuntimeHooks outerHooks;
                sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
                sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 35); // X=[-64,0], Z=[64,128]
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, -1);
                sim.Mem.PutS32(SyntheticAlbw::kGameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 0U, -32.0F);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 0.0F);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 122.0F);
                outerHooks.Update(sim.Mem, panCfg);
                sim.SetCameraVectors(-32.0F, 22.7F, 133.5F, -32.0F, 0.7F, 122.0F);
                FakeState st{};
                st.r[0] = SyntheticAlbw::kLookAtCamera;
                st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                uint32_t next = 0U;
                Require(outerHooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &next),
                        "outer south perimeter hook executes");
                const float southAtZ =
                    sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtAtOffset + 8U);
                Require(outerHooks.SmoothDistScale() > 1.25F,
                        "outer south perimeter keeps gentle wide framing without 2x over-zooming");
                Require(southAtZ <= 121.5F && southAtZ >= 120.5F,
                        "outer south perimeter uses mild north soft-clamp so Link stays well above the bottom edge");

                // West Kakariko perimeter (A15 X=[-128,-64]):
                // - Walking along west path (X=-117): soft-clamps modestly (~38% of half-frustum)
                //   and holds full Very far zoom with zero over-zooming.
                // - Extreme NW corner pressed to X=-121: combines soft clamp + gentle zoom capped
                //   at native 3DS framing (never 1.15x over-zoom).
                AlbwRuntimeHooks westHooks;
                sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 15);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 0U, -117.0F);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 0.0F);
                westHooks.Update(sim.Mem, panCfg);
                sim.SetCameraVectors(-117.0F, 22.7F, 11.5F, -117.0F, 0.7F, 0.0F);
                Require(westHooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &next),
                        "outer west path hook executes");
                const float westPathAtX =
                    sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtAtOffset + 0U);
                Require(ApproxEqual(westHooks.SmoothDistScale(), 1.0F / 0.70F, 0.04F) &&
                            westPathAtX > -117.0F && westPathAtX < -110.5F,
                        "outer west path holds Very far zoom via gentle soft clamp");

                AlbwRuntimeHooks cornerHooks;
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 0U, -121.0F);
                cornerHooks.Update(sim.Mem, panCfg);
                sim.SetCameraVectors(-121.0F, 22.7F, 11.5F, -121.0F, 0.7F, 0.0F);
                Require(cornerHooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &next),
                        "outer west corner hook executes");
                const float westAtX =
                    sim.Mem.GetF32(SyntheticAlbw::kLookAtCamera + AlbwRuntimeHooks::kLookAtAtOffset + 0U);
                Require(cornerHooks.SmoothDistScale() >= (1.0F / AlbwRuntimeHooks::kEdgeMinWidescreenZoom) - 0.02F &&
                            westAtX > -121.0F && westAtX < -115.0F,
                        "outer west corner combines gentle soft clamp with mild zoom capped at native 3DS framing");
            }

            // 5c. Return-to-Title lower picture mode must never return Held when !PlayerValid
            //     (prevents stale gameplay lower snapshots from flashing when File Select opens).
            {
                AlbwMenuShared titleShared{};
                titleShared.Snapshot.PlayerValid = false;
                titleShared.Menu.LowerShaded = true;
                titleShared.Menu.PictureHeld = true;
                Require(AlbwLowerPictureMode(titleShared) == StarboardCtr::TitleOverlayLowerPicture::AsShown,
                        "non-gameplay fade shades must never hold stale lower gameplay snapshots");
            }

            // 5d. Kakariko zoom-in/out minimap follow: during MapZoomState==1 (zoomingIn),
            //     only PanTarget is updated toward Link so ALBW's native BFLAN ease curve
            //     interpolates PanStart(0,0) -> PanTarget in lockstep with scale (256->512),
            //     while MapZoomState==3 (zoomingOut) is left completely untouched.
            {
                constexpr uint32_t kUiMgr = 0x0A110000U;
                constexpr uint32_t kMainSys = 0x0A120000U;
                constexpr uint32_t kFieldMap = 0x0A130000U;
                constexpr uint32_t kMapPane = 0x0A140000U;
                sim.Mem.MapRange(kUiMgr, 0x100U);
                sim.Mem.MapRange(kMainSys, 0x100U);
                sim.Mem.MapRange(kFieldMap, 0x300U);
                sim.Mem.MapRange(kMapPane, 0x100U);
                sim.Mem.PutU32(sim.Build.UiMgrStaticPtr, kUiMgr);
                sim.Mem.PutU32(kUiMgr + AlbwRuntimeHooks::kUiMgrMainSystemOffset, kMainSys);
                sim.Mem.PutU32(kMainSys + AlbwRuntimeHooks::kMainSystemFieldMapOffset, kFieldMap);
                sim.Mem.PutU32(kFieldMap, sim.Build.FieldMapVtable);
                sim.Mem.PutU8(kFieldMap + AlbwRuntimeHooks::kFieldMapZoomCurOffset,
                              AlbwRuntimeHooks::kFieldMapZoomingInState);
                sim.Mem.PutF32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanStartXOffset, 0.0F);
                sim.Mem.PutF32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanStartYOffset, 0.0F);
                sim.Mem.PutF32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanTargetXOffset, 0.0F);
                sim.Mem.PutF32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanTargetYOffset, 0.0F);
                sim.Mem.PutF32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanCurXOffset, 12.0F);
                sim.Mem.PutF32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanCurYOffset, -8.0F);
                sim.Mem.PutU32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanPaneOffset, kMapPane);
                sim.Mem.PutF32(kMapPane + AlbwRuntimeHooks::kPanePosOffset, 12.0F);
                sim.Mem.PutF32(kMapPane + AlbwRuntimeHooks::kPanePosOffset + 4U, -8.0F);
                sim.Mem.PutF32(kMapPane + AlbwRuntimeHooks::kPaneScaleOffset, 1.0F);
                sim.Mem.PutF32(kMapPane + AlbwRuntimeHooks::kPaneScaleOffset + 4U, 1.0F);
                sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
                sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 15);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 0U, -90.0F);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 0.0F);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, -52.0F);
                AlbwRuntimeHooks zoomHooks;
                zoomHooks.Update(sim.Mem, panCfg);
                const float writtenTargetY = sim.Mem.GetF32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanTargetYOffset);
                const float curPaneY = sim.Mem.GetF32(kMapPane + AlbwRuntimeHooks::kPanePosOffset + 4U);
                Require(writtenTargetY < -90.0F && ApproxEqual(curPaneY, -8.0F, 0.01F),
                        "Kakariko zoom-in updates PanTarget toward Link without snapping mapPane ahead of BFLAN scale");
                // Zoom-out must remain completely untouched so ALBW eases pan back to (0,0).
                sim.Mem.PutU8(kFieldMap + AlbwRuntimeHooks::kFieldMapZoomCurOffset,
                              AlbwRuntimeHooks::kFieldMapZoomingOutState);
                sim.Mem.PutF32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanTargetXOffset, 0.0F);
                sim.Mem.PutF32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanTargetYOffset, 0.0F);
                zoomHooks.Update(sim.Mem, panCfg);
                Require(ApproxEqual(sim.Mem.GetF32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanTargetXOffset), 0.0F, 0.01F) &&
                            ApproxEqual(sim.Mem.GetF32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanTargetYOffset), 0.0F, 0.01F),
                        "Kakariko zoom-out leaves native pan ease to (0,0) untouched");
                sim.Mem.PutU32(sim.Build.UiMgrStaticPtr, 0U);
            }
        }
    }
}

void TestCheatsAndGuards() {
    Require(kAlbwCheatRows.size() == 3U &&
                kAlbwCheatRows[0].Key == "infinite_energy" &&
                kAlbwCheatRows[0].File == "cheat_infinite_energy" &&
                kAlbwCheatRows[0].EnvVar == "ALBW_CHEAT_INFINITE_ENERGY" &&
                kAlbwCheatRows[0].Category == "Cheats" &&
                kAlbwCheatRows[1].Key == "max_rupees" &&
                kAlbwCheatRows[1].File == "cheat_max_rupees" &&
                kAlbwCheatRows[1].EnvVar == "ALBW_CHEAT_MAX_RUPEES" &&
                kAlbwCheatRows[1].Category == "Cheats" &&
                kAlbwCheatRows[2].Key == "invincible" &&
                kAlbwCheatRows[2].File == "cheat_invincible" &&
                kAlbwCheatRows[2].EnvVar == "ALBW_CHEAT_INVINCIBLE" &&
                kAlbwCheatRows[2].Category == "Cheats",
            "kAlbwCheatRows metadata must match specification");

    // Verify all 5 regions (EU, NA, JP, KR, TW) have valid ActionTable addresses
    // and exact silent non-blinking Invincibility (Issue #76).
    for (size_t idx = 0U; idx < AlbwRuntimeHooks::kKnownBuilds.size(); ++idx) {
        SyntheticAlbw sim(idx);
        AlbwRuntimeHooks hooks;
        AlbwRuntimeConfig cfg{};
        cfg.WidescreenFrustumEnabled = false;
        cfg.InfiniteEnergy = true;
        cfg.MaxRupees = true;
        cfg.Invincible = true;

        const uint32_t actionTable = sim.Build.ActionTableAddr;
        Require(actionTable == ((sim.Build.Region == AlbwBuildRegion::Japan) ? 0x007131B0U
                                                                              : 0x007111A8U),
                "ActionTableAddr must match verified regional .data address across all 5 regions");

        const auto countInvulnFlags = [&]() -> std::pair<uint32_t, uint32_t> {
            uint32_t natSet = 0U;
            uint32_t vulnSet = 0U;
            for (uint32_t i = 0U; i < AlbwRuntimeHooks::kActionTableEntryCount; ++i) {
                const uint32_t fl = sim.Mem.GetU32(
                    actionTable + i * AlbwRuntimeHooks::kActionTableEntryStride +
                    AlbwRuntimeHooks::kActionTableFlagsOffset);
                if ((fl & AlbwRuntimeHooks::kActionFlagInvulnerable) != 0U) {
                    if (AlbwRuntimeHooks::IsNativeInvulnerableAction(i)) {
                        ++natSet;
                    } else {
                        ++vulnSet;
                    }
                }
            }
            return {natSet, vulnSet};
        };

        // Title-screen / file-select guard: maxHp out of [12, 80] must perform ZERO cheat writes.
        for (uint8_t badMaxHp : {uint8_t{0U}, uint8_t{8U}, uint8_t{11U}, uint8_t{81U}, uint8_t{255U}}) {
            sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataMaxHpOffset,
                          badMaxHp);
            sim.Mem.PutU16(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataRupeesOffset,
                           77U);
            sim.Mem.PutF32(SyntheticAlbw::kEnergyGauge + AlbwRuntimeHooks::kEnergyGaugeValueOffset,
                           100.0F);
            sim.Mem.PutU8(SyntheticAlbw::kPlayerAction +
                              AlbwRuntimeHooks::kPlayerActionInvincibleOffset,
                          0U);
            hooks.Update(sim.Mem, cfg);
            const auto [natSet, vulnSet] = countInvulnFlags();
            Require(sim.Mem.GetU16(SyntheticAlbw::kPlayerData +
                                   AlbwRuntimeHooks::kPlayerDataRupeesOffset) == 77U &&
                        ApproxEqual(sim.Mem.GetF32(SyntheticAlbw::kEnergyGauge +
                                                   AlbwRuntimeHooks::kEnergyGaugeValueOffset),
                                    100.0F) &&
                        sim.Mem.GetU8(SyntheticAlbw::kPlayerAction +
                                      AlbwRuntimeHooks::kPlayerActionInvincibleOffset) == 0U &&
                        natSet == 98U && vulnSet == 0U,
                    "title-screen guard (invalid maxHp) must block all cheat and ActionTable writes");
        }

        // Valid in-game state (6 hearts = 24 HP, without Stamina Scroll).
        // Seed legacy +0xB0 == 1 (as if loading a v0.2.0 savestate) to verify
        // silent invincibility clears it back to 0 (no blinking / no beeping!).
        sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataMaxHpOffset, 24U);
        sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataHpOffset, 16U);
        sim.Mem.PutU8(SyntheticAlbw::kEnergyGauge + AlbwRuntimeHooks::kEnergyGaugeHasScrollOffset, 0U);
        sim.Mem.PutF32(SyntheticAlbw::kEnergyGauge + AlbwRuntimeHooks::kEnergyGaugeValueOffset, 120.0F);
        sim.Mem.PutU32(SyntheticAlbw::kEnergyGauge + AlbwRuntimeHooks::kEnergyGaugeDelayOffset, 45U);
        sim.Mem.PutU8(SyntheticAlbw::kPlayerAction +
                          AlbwRuntimeHooks::kPlayerActionInvincibleOffset,
                      1U);
        hooks.Update(sim.Mem, cfg);

        Require(ApproxEqual(sim.Mem.GetF32(SyntheticAlbw::kEnergyGauge +
                                           AlbwRuntimeHooks::kEnergyGaugeValueOffset),
                            600.0F),
                "Infinite energy without Stamina Scroll must refill to 600.0");
        Require(sim.Mem.GetU32(SyntheticAlbw::kEnergyGauge +
                               AlbwRuntimeHooks::kEnergyGaugeDelayOffset) == 0U,
                "Infinite energy must clear recharge delay to 0");
        Require(sim.Mem.GetU16(SyntheticAlbw::kPlayerData +
                               AlbwRuntimeHooks::kPlayerDataRupeesOffset) == 9999U,
                "Max Rupees must write 9999");
        {
            const auto [natSet, vulnSet] = countInvulnFlags();
            Require(natSet == 98U && vulnSet == 80U && hooks.GetStats().InvincibleWrites == 1U,
                    "Silent Invincible must set ActionTable bit 0x100 on all 80 vulnerable actions while keeping 98 native entries");
        }
        Require(sim.Mem.GetU8(SyntheticAlbw::kPlayerAction +
                              AlbwRuntimeHooks::kPlayerActionInvincibleOffset) == 0U,
                "Silent Invincible must NEVER set Yellow Potion +0xB0 and must clear legacy +0xB0=1 back to 0");
        Require(sim.Mem.GetU8(SyntheticAlbw::kPlayerData +
                              AlbwRuntimeHooks::kPlayerDataHpOffset) == 24U,
                "Invincible must clamp pitfall HP drop (16 -> 24) back to maxHp");

        // Steady-state frame with Invincible ON performs zero redundant ActionTable writes.
        hooks.Update(sim.Mem, cfg);
        Require(hooks.GetStats().InvincibleWrites == 1U,
                "Steady-state Invincible ON performs zero redundant ActionTable writes");

        // With Stamina Scroll (+0x38 != 0): refills to 900.0F.
        sim.Mem.PutU8(SyntheticAlbw::kEnergyGauge + AlbwRuntimeHooks::kEnergyGaugeHasScrollOffset, 1U);
        sim.Mem.PutF32(SyntheticAlbw::kEnergyGauge + AlbwRuntimeHooks::kEnergyGaugeValueOffset, 600.0F);
        sim.Mem.PutU32(SyntheticAlbw::kEnergyGauge + AlbwRuntimeHooks::kEnergyGaugeDelayOffset, 10U);
        hooks.Update(sim.Mem, cfg);
        Require(ApproxEqual(sim.Mem.GetF32(SyntheticAlbw::kEnergyGauge +
                                           AlbwRuntimeHooks::kEnergyGaugeValueOffset),
                            900.0F) &&
                    sim.Mem.GetU32(SyntheticAlbw::kEnergyGauge +
                                   AlbwRuntimeHooks::kEnergyGaugeDelayOffset) == 0U,
                "Infinite energy with Stamina Scroll must refill to 900.0 and clear delay");

        // Invincible must NOT overwrite hp == 0 (preserves clean death state).
        sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataHpOffset, 0U);
        hooks.Update(sim.Mem, cfg);
        Require(sim.Mem.GetU8(SyntheticAlbw::kPlayerData +
                              AlbwRuntimeHooks::kPlayerDataHpOffset) == 0U,
                "Invincible must not resurrect hp == 0");

        // Disable-edge cleanup: turning Invincible OFF clears bit 0x100 from all 80
        // vulnerable entries while preserving the 98 native entries and all other bits,
        // and leaves subsequent game-driven +0xB0 writes (manual Yellow Potion) untouched.
        cfg.Invincible = false;
        hooks.Update(sim.Mem, cfg);
        {
            const auto [natSet, vulnSet] = countInvulnFlags();
            Require(natSet == 98U && vulnSet == 0U && hooks.GetStats().InvincibleClears == 1U,
                    "disabling Invincible must clear ActionTable bit 0x100 on all 80 vulnerable entries and keep 98 native entries");
            // Verify non-0x100 flag bits remained completely intact on action 0.
            const uint32_t act0Flags = sim.Mem.GetU32(
                actionTable + AlbwRuntimeHooks::kActionTableFlagsOffset);
            Require(act0Flags == (0x000328A5U & ~AlbwRuntimeHooks::kActionFlagInvulnerable),
                    "toggling Invincible must preserve all non-0x100 ActionTable flag bits");
        }

        sim.Mem.PutU8(SyntheticAlbw::kPlayerAction +
                          AlbwRuntimeHooks::kPlayerActionInvincibleOffset,
                      1U);
        hooks.Update(sim.Mem, cfg);
        Require(sim.Mem.GetU8(SyntheticAlbw::kPlayerAction +
                              AlbwRuntimeHooks::kPlayerActionInvincibleOffset) == 1U &&
                    hooks.GetStats().InvincibleClears == 1U,
                "after disable-edge clear, game-driven Yellow Potion +0xB0 writes must remain untouched");

        // Savestate-restore reconciliation: loading a savestate captured while Invincible
        // was ON (stale bit 0x100 on vulnerable entries) when Invincible is now OFF
        // must automatically clear all 80 stale entries on Update().
        for (uint32_t i = 0U; i < AlbwRuntimeHooks::kActionTableEntryCount; ++i) {
            const uint32_t addr = actionTable + i * AlbwRuntimeHooks::kActionTableEntryStride +
                                  AlbwRuntimeHooks::kActionTableFlagsOffset;
            sim.Mem.PutU32(addr, sim.Mem.GetU32(addr) | AlbwRuntimeHooks::kActionFlagInvulnerable);
        }
        hooks.NoteStateRestored();
        hooks.Update(sim.Mem, cfg);
        {
            const auto [natSet, vulnSet] = countInvulnFlags();
            Require(natSet == 98U && vulnSet == 0U && hooks.GetStats().InvincibleClears == 2U,
                    "NoteStateRestored with Invincible OFF must reconcile stale ActionTable 0x100 bits from savestate");
        }
    }
}

void TestHybridHdRumble() {
    Require(kAlbwDisplayControlSettingRows[1].Key == "low_hp_rumble" &&
                kAlbwDisplayControlSettingRows[1].File == "low_hp_rumble" &&
                kAlbwDisplayControlSettingRows[1].EnvVar == "ALBW_LOW_HP_RUMBLE" &&
                kAlbwDisplayControlSettingRows[1].Category == "Controls" &&
                kAlbwDisplayControlSettingRows[1].Options.empty(),
            "low_hp_rumble setting spec must be an Off/On Controls toggle");

    // 1. CameraQuake: all 4 amplitude tiers, delay gating, vtable guard, sustained earthquake pulses.
    {
        SyntheticAlbw sim(0U); // EU
        RumbleRecorder::Reset(true);
        AlbwRuntimeHooks hooks(&RumbleRecorder::OnTrigger, &RumbleRecorder::IsEnabled);
        AlbwRuntimeConfig cfg{};

        // Establish baseline with no quakes.
        hooks.Update(sim.Mem, cfg);
        Require(RumbleRecorder::Events.empty(), "idle frame must not emit rumble");

        // Verify all 4 CameraQuake amplitude tiers.
        struct TierCase {
            float Amp;
            HdRumblePreset ExpectedPreset;
            float ExpectedGain;
        };
        constexpr std::array<TierCase, 4> kTiers{{
            {0.80F, HdRumblePreset::Explosion, 0.95F},
            {0.45F, HdRumblePreset::HeavyThud, 0.85F},
            {0.25F, HdRumblePreset::MediumImpact, 0.72F},
            {0.10F, HdRumblePreset::LightTap, 0.50F},
        }};
        for (const auto& tc : kTiers) {
            RumbleRecorder::Events.clear();
            // First set delayed quake (remainingDelay > 0) -> must not fire yet.
            sim.SetQuakeSlot(0U, true, 10U, tc.Amp, 10U, 2U);
            hooks.Update(sim.Mem, cfg);
            Require(RumbleRecorder::Events.empty(),
                    "CameraQuake with remainingDelay > 0 must not trigger rumble early");
            // Delay reaches 0 -> triggers immediately!
            sim.SetQuakeSlot(0U, true, 10U, tc.Amp, 10U, 0U);
            hooks.Update(sim.Mem, cfg);
            Require(RumbleRecorder::Events.size() == 1U &&
                        RumbleRecorder::Events[0].Preset == tc.ExpectedPreset &&
                        ApproxEqual(RumbleRecorder::Events[0].Left, tc.ExpectedGain) &&
                        ApproxEqual(RumbleRecorder::Events[0].Right, tc.ExpectedGain),
                    "CameraQuake tier must map to expected preset and gain");
            // Clear slot so next tier tests a fresh inactive -> active edge.
            sim.SetQuakeSlot(0U, false, 0U, 0.0F, 0U, 0U);
            hooks.Update(sim.Mem, cfg);
        }

        // Sustained earthquake across 45 ticks: initial Explosion on tick 0 + scaled follow-ups
        // every 14 ticks (ticks 14, 28, 42).
        RumbleRecorder::Events.clear();
        for (uint16_t tick = 0U; tick < 45U; ++tick) {
            const uint16_t remaining = static_cast<uint16_t>(45U - tick);
            sim.SetQuakeSlot(1U, true, 45U, 0.80F, remaining, 0U);
            hooks.Update(sim.Mem, cfg);
        }
        Require(RumbleRecorder::Events.size() == 4U,
                "45-tick sustained quake must emit 1 initial + 3 follow-up pulses (ticks 0, 14, 28, 42)");
        Require(RumbleRecorder::Events[0].Preset == HdRumblePreset::Explosion &&
                    RumbleRecorder::Events[1].Preset == HdRumblePreset::HeavyThud &&
                    RumbleRecorder::Events[2].Preset == HdRumblePreset::HeavyThud &&
                    RumbleRecorder::Events[3].Preset == HdRumblePreset::LightTap,
                "sustained quake follow-up pulses must scale down smoothly with amp*(remaining/total)");
        Require(RumbleRecorder::Events[0].Left > RumbleRecorder::Events[1].Left &&
                    RumbleRecorder::Events[1].Left > RumbleRecorder::Events[2].Left &&
                    RumbleRecorder::Events[2].Left > RumbleRecorder::Events[3].Left,
                "sustained quake follow-up gain must decay monotonically");

        // Re-trigger when remainingFrames jumps upward on an already-active slot.
        RumbleRecorder::Events.clear();
        sim.SetQuakeSlot(1U, true, 20U, 0.40F, 20U, 0U);
        hooks.Update(sim.Mem, cfg);
        Require(RumbleRecorder::Events.size() == 1U &&
                    RumbleRecorder::Events[0].Preset == HdRumblePreset::HeavyThud,
                "remainingFrames increasing on active slot must trigger fresh quake pulse");

        // Wrong CameraQuake vtable suppresses quake rumble safely.
        sim.SetQuakeSlot(1U, false, 0U, 0.0F, 0U, 0U);
        hooks.Update(sim.Mem, cfg);
        RumbleRecorder::Events.clear();
        sim.Mem.PutU32(SyntheticAlbw::kCameraQuake, 0xDEADBEEFU);
        sim.SetQuakeSlot(0U, true, 20U, 0.90F, 20U, 0U);
        hooks.Update(sim.Mem, cfg);
        Require(RumbleRecorder::Events.empty(),
                "mismatched CameraQuake vtable must not emit rumble");
        sim.Mem.PutU32(SyntheticAlbw::kCameraQuake, sim.Build.CameraQuakeVtable);
        sim.SetQuakeSlot(0U, false, 0U, 0.0F, 0U, 0U);
        hooks.Update(sim.Mem, cfg);
    }

    // 2. PlayerData HP drops + PlayerAction transitions + Rumble-Off guard (tested on JP build too).
    {
        SyntheticAlbw sim(2U); // JP
        RumbleRecorder::Reset(true);
        AlbwRuntimeHooks hooks(&RumbleRecorder::OnTrigger, &RumbleRecorder::IsEnabled);
        AlbwRuntimeConfig cfg{};

        // Initial baseline frame (24/24 HP, actionId = 0).
        hooks.Update(sim.Mem, cfg);
        Require(RumbleRecorder::Events.empty(), "baseline player frame emits no rumble");

        // Small HP drop (24 -> 23, diff = 1): gain = clamp(0.65 + 0.08*1, 0.70, 1.0) = 0.73.
        sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataHpOffset, 23U);
        hooks.Update(sim.Mem, cfg);
        Require(RumbleRecorder::Events.size() == 1U &&
                    RumbleRecorder::Events[0].Preset == HdRumblePreset::DamageHit &&
                    ApproxEqual(RumbleRecorder::Events[0].Left, 0.73F),
                "1-unit HP drop must emit DamageHit at 0.73 gain");

        // Consecutive-frame HP drop inside cooldown must be suppressed.
        RumbleRecorder::Events.clear();
        sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataHpOffset, 22U);
        hooks.Update(sim.Mem, cfg);
        Require(RumbleRecorder::Events.empty(),
                "HP drop within cooldown window must not double-trigger DamageHit");

        // Wait out cooldown, then test larger HP drop (22 -> 14, diff = 8 -> clamped to 1.0F).
        for (uint32_t i = 0U; i < AlbwRuntimeHooks::kDamageRumbleCooldownTicks; ++i) {
            hooks.Update(sim.Mem, cfg);
        }
        RumbleRecorder::Events.clear();
        sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataHpOffset, 14U);
        hooks.Update(sim.Mem, cfg);
        Require(RumbleRecorder::Events.size() == 1U &&
                    RumbleRecorder::Events[0].Preset == HdRumblePreset::DamageHit &&
                    ApproxEqual(RumbleRecorder::Events[0].Left, 1.00F),
                "large HP drop must clamp DamageHit gain to 1.00");

        // Wait out cooldown, heal (14 -> 24) -> no rumble.
        for (uint32_t i = 0U; i < AlbwRuntimeHooks::kDamageRumbleCooldownTicks; ++i) {
            hooks.Update(sim.Mem, cfg);
        }
        RumbleRecorder::Events.clear();
        sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataHpOffset, 24U);
        hooks.Update(sim.Mem, cfg);
        Require(RumbleRecorder::Events.empty(), "healing must not emit DamageHit");

        // MaxHP change (save switch) must not emit DamageHit even if hp < prevHp.
        sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataMaxHpOffset, 16U);
        sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataHpOffset, 12U);
        hooks.Update(sim.Mem, cfg);
        Require(RumbleRecorder::Events.empty(),
                "MaxHP change must suppress false-positive DamageHit");

        // ActionId transitions: 31/32 -> WallClink, 21/22/23 -> BreakShatter, 68/69 -> WarpShimmer.
        const auto triggerAction = [&](int16_t id) {
            RumbleRecorder::Events.clear();
            sim.Mem.PutS16(SyntheticAlbw::kPlayerAction +
                               AlbwRuntimeHooks::kPlayerActionIdOffset,
                           id);
            hooks.Update(sim.Mem, cfg);
        };

        triggerAction(31);
        Require(RumbleRecorder::Events.size() == 1U &&
                    RumbleRecorder::Events[0].Preset == HdRumblePreset::WallClink &&
                    ApproxEqual(RumbleRecorder::Events[0].Left, 0.72F),
                "ActionId 31 must emit WallClink at 0.72");
        triggerAction(0);
        Require(RumbleRecorder::Events.empty(), "returning to ActionId 0 emits no rumble");

        triggerAction(32);
        Require(RumbleRecorder::Events.size() == 1U &&
                    RumbleRecorder::Events[0].Preset == HdRumblePreset::WallClink &&
                    ApproxEqual(RumbleRecorder::Events[0].Left, 0.72F),
                "ActionId 32 must emit WallClink at 0.72");

        for (int16_t elemId : {int16_t{21}, int16_t{22}, int16_t{23}}) {
            triggerAction(0);
            triggerAction(elemId);
            Require(RumbleRecorder::Events.size() == 1U &&
                        RumbleRecorder::Events[0].Preset == HdRumblePreset::BreakShatter &&
                        ApproxEqual(RumbleRecorder::Events[0].Left, 0.82F),
                    "ActionId 21/22/23 must emit BreakShatter at 0.82");
        }

        // Pegasus Boots (68/69) must NOT emit WarpShimmer.
        triggerAction(0);
        triggerAction(68);
        Require(RumbleRecorder::Events.empty(),
                "Pegasus Boots ActionId 68 must not emit wall-merge WarpShimmer");
        triggerAction(69);
        Require(RumbleRecorder::Events.empty(),
                "Pegasus Boots ActionId 69 must not emit wall-merge WarpShimmer");

        // Talk/Event/Cutscene (145..151) and Fruit (166..167) must NOT emit WarpShimmer.
        triggerAction(0);
        triggerAction(145);
        Require(RumbleRecorder::Events.empty(),
                "Cutscene/Talk ActionId 145 must not emit wall-merge WarpShimmer");
        triggerAction(151);
        Require(RumbleRecorder::Events.empty(),
                "Cutscene FlowRailMove ActionId 151 must not emit wall-merge WarpShimmer");
        triggerAction(166);
        Require(RumbleRecorder::Events.empty(),
                "Fruit ActionId 166 must not emit wall-merge WarpShimmer");

        // Entering true wall-merge (0 -> 103..106) fires WarpShimmer once;
        // transitioning within wall-merge states does NOT re-fire!
        triggerAction(0);
        triggerAction(103);
        Require(RumbleRecorder::Events.size() == 1U &&
                    RumbleRecorder::Events[0].Preset == HdRumblePreset::WarpShimmer &&
                    ApproxEqual(RumbleRecorder::Events[0].Left, 0.70F),
                "entering wall-merge (0 -> 103 State_PreWallIn) must emit WarpShimmer at 0.70");
        triggerAction(104);
        Require(RumbleRecorder::Events.empty(),
                "transitioning 103 -> 104 while already wall-merged must not re-emit WarpShimmer");
        triggerAction(105);
        Require(RumbleRecorder::Events.empty(),
                "transitioning 104 -> 105 while already wall-merged must not re-emit WarpShimmer");
        triggerAction(0);
        triggerAction(106);
        Require(RumbleRecorder::Events.size() == 1U &&
                    RumbleRecorder::Events[0].Preset == HdRumblePreset::WarpShimmer &&
                    ApproxEqual(RumbleRecorder::Events[0].Left, 0.70F),
                "re-entering wall-merge (0 -> 106) must emit WarpShimmer at 0.70");

        // Global Rumble disabled -> zero rumble events even on action/HP changes.
        RumbleRecorder::Reset(false);
        sim.Mem.PutS16(SyntheticAlbw::kPlayerAction + AlbwRuntimeHooks::kPlayerActionIdOffset, 31);
        sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataHpOffset, 4U);
        hooks.Update(sim.Mem, cfg);
        Require(RumbleRecorder::Events.empty(),
                "RumbleEnabledFn() == false must suppress all rumble events");
    }

    // 3. Low-Health Heartbeat: exact thresholds across MaxHP {12,16,20,24,28,32,36,40,80},
    //    double-tap timing (0 / +8 / period 72), cutscene suppression, and clean resets.
    {
        struct ThresholdCase {
            uint8_t MaxHp;
            uint8_t ExpectedThreshold;
        };
        constexpr std::array<ThresholdCase, 9> kCases{{
            {12U, 4U},
            {16U, 6U},
            {20U, 6U},
            {24U, 8U},
            {28U, 8U},
            {32U, 10U},
            {36U, 10U},
            {40U, 12U},
            {80U, 12U},
        }};

        for (const auto& tc : kCases) {
            Require(AlbwRuntimeHooks::LowHealthThreshold(tc.MaxHp) == tc.ExpectedThreshold,
                    "LowHealthThreshold table must match exact verified values");
            Require(AlbwRuntimeHooks::IsLowHealth(tc.ExpectedThreshold, tc.MaxHp) &&
                        !AlbwRuntimeHooks::IsLowHealth(
                            static_cast<uint8_t>(tc.ExpectedThreshold + 1U), tc.MaxHp) &&
                        !AlbwRuntimeHooks::IsLowHealth(0U, tc.MaxHp),
                    "IsLowHealth boundary checks (threshold, threshold+1, 0) must match");

            SyntheticAlbw sim(1U); // NA
            RumbleRecorder::Reset(true);
            AlbwRuntimeHooks hooks(&RumbleRecorder::OnTrigger, &RumbleRecorder::IsEnabled);
            AlbwRuntimeConfig cfg{};
            cfg.LowHpRumble = true;

            // Above threshold -> silent.
            sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataMaxHpOffset,
                          tc.MaxHp);
            sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataHpOffset,
                          static_cast<uint8_t>(tc.ExpectedThreshold + 1U));
            hooks.Update(sim.Mem, cfg);
            Require(RumbleRecorder::Events.empty(),
                    "HP == threshold + 1 must not trigger low-health heartbeat");

            // At threshold (reset prev state cleanly via fresh engine so DamageHit isn't mixed in).
            AlbwRuntimeHooks lowHooks(&RumbleRecorder::OnTrigger, &RumbleRecorder::IsEnabled);
            sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataHpOffset,
                          tc.ExpectedThreshold);
            RumbleRecorder::Events.clear();
            lowHooks.Update(sim.Mem, cfg);
            Require(RumbleRecorder::Events.size() == 1U &&
                        RumbleRecorder::Events[0].Preset == HdRumblePreset::LightTap &&
                        ApproxEqual(RumbleRecorder::Events[0].Left, 0.42F) &&
                        ApproxEqual(RumbleRecorder::Events[0].Right, 0.36F),
                    "HP == threshold must fire lub LightTap (0.42/0.36) on tick 0");
        }

        // Exact timing verification across 82 ticks (lub at 0, dub at 8, lub at 72, dub at 80).
        SyntheticAlbw sim(0U);
        RumbleRecorder::Reset(true);
        AlbwRuntimeHooks hooks(&RumbleRecorder::OnTrigger, &RumbleRecorder::IsEnabled);
        AlbwRuntimeConfig cfg{};
        cfg.LowHpRumble = true;
        sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataMaxHpOffset, 24U);
        sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataHpOffset, 8U);

        std::vector<uint32_t> lubTicks;
        std::vector<uint32_t> dubTicks;
        for (uint32_t tick = 0U; tick < 82U; ++tick) {
            const size_t before = RumbleRecorder::Events.size();
            hooks.Update(sim.Mem, cfg);
            if (RumbleRecorder::Events.size() > before) {
                const auto& ev = RumbleRecorder::Events.back();
                if (ev.Preset == HdRumblePreset::LightTap &&
                    ApproxEqual(ev.Left, 0.42F) && ApproxEqual(ev.Right, 0.36F)) {
                    lubTicks.push_back(tick);
                } else if (ev.Preset == HdRumblePreset::LightTap &&
                           ApproxEqual(ev.Left, 0.28F) && ApproxEqual(ev.Right, 0.34F)) {
                    dubTicks.push_back(tick);
                }
            }
        }
        Require(RumbleRecorder::Events.size() == 4U &&
                    lubTicks.size() == 2U && lubTicks[0] == 0U && lubTicks[1] == 72U &&
                    dubTicks.size() == 2U && dubTicks[0] == 8U && dubTicks[1] == 80U,
                "heartbeat must fire lub at ticks 0,72 and dub at ticks 8,80");

        // Cutscene suppression resets heartbeat cleanly; resumes at lub on exit.
        RumbleRecorder::Events.clear();
        sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 1);
        for (int i = 0; i < 20; ++i) {
            hooks.Update(sim.Mem, cfg);
        }
        Require(RumbleRecorder::Events.empty(),
                "active EventMgr cutscene must suppress low-health heartbeat");

        sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 0);
        hooks.Update(sim.Mem, cfg);
        Require(RumbleRecorder::Events.size() == 1U &&
                    ApproxEqual(RumbleRecorder::Events[0].Left, 0.42F) &&
                    ApproxEqual(RumbleRecorder::Events[0].Right, 0.36F),
                "exiting cutscene resumes heartbeat cleanly at lub (tick 0)");

        // Setting OFF suppresses heartbeat.
        RumbleRecorder::Events.clear();
        cfg.LowHpRumble = false;
        for (int i = 0; i < 80; ++i) {
            hooks.Update(sim.Mem, cfg);
        }
        Require(RumbleRecorder::Events.empty(),
                "LowHpRumble == false must suppress heartbeat");

        // Death (hp == 0) suppresses heartbeat; NoteStateRestored resets phase cleanly.
        cfg.LowHpRumble = true;
        sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataHpOffset, 0U);
        hooks.Update(sim.Mem, cfg); // DamageHit may fire on 8->0 drop
        RumbleRecorder::Events.clear();
        for (int i = 0; i < 80; ++i) {
            hooks.Update(sim.Mem, cfg);
        }
        Require(RumbleRecorder::Events.empty(), "hp == 0 must never emit heartbeat");

        sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataHpOffset, 8U);
        hooks.Update(sim.Mem, cfg); // tick 0 lub
        hooks.Update(sim.Mem, cfg); // tick 1
        hooks.NoteStateRestored();
        RumbleRecorder::Events.clear();
        hooks.Update(sim.Mem, cfg);
        Require(RumbleRecorder::Events.size() == 1U &&
                    ApproxEqual(RumbleRecorder::Events[0].Left, 0.42F) &&
                    ApproxEqual(RumbleRecorder::Events[0].Right, 0.36F),
                "NoteStateRestored must reset heartbeat phase cleanly to lub");
    }
}

void TestProviderBridge() {
    SyntheticAlbw sim(0U);
    RumbleRecorder::Reset(true);

    const auto provider =
        MakeAlbwCheatsProvider(&RumbleRecorder::OnTrigger, &RumbleRecorder::IsEnabled);
    Require(provider.Rows.size() == 3U &&
                provider.OnSettingChanged != nullptr &&
                provider.ShouldUpdate != nullptr &&
                provider.NoteStateRestored != nullptr &&
                provider.Update != nullptr &&
                provider.HandlesPc != nullptr &&
                provider.ExecuteHook != nullptr,
            "MakeAlbwCheatsProvider must populate all callbacks and 3 cheat rows");
    Require(provider.HandlesPc(AlbwRuntimeHooks::kFrustumHookPc) &&
                provider.HandlesPc(AlbwRuntimeHooks::kCameraZoomHookPc) &&
                !provider.HandlesPc(0x001312BCU),
            "provider.HandlesPc must match only ALBW synthetic hook PCs");

    provider.NoteStateRestored();
    OnAlbwRuntimeSettingChanged("camera_distance", 2); // Far
    OnAlbwRuntimeSettingChanged("low_hp_rumble", 1);
    OnAlbwRuntimeSettingChanged("max_rupees", 1);
    OnAlbwRuntimeSettingChanged("infinite_energy", 1);
    OnAlbwRuntimeSettingChanged("invincible", 1);

    const auto bridge = sim.Mem.AsBridge();
    Require(provider.ShouldUpdate(), "provider.ShouldUpdate must be true when features enabled");
    provider.Update(bridge);
    Require(sim.Mem.GetU32(sim.Build.RenderCameraStereoGetCameraSlot) ==
                AlbwRuntimeHooks::kFrustumHookPc &&
                sim.Mem.GetU32(sim.Build.LookAtCameraDoUpdateMatrixSlot) ==
                    AlbwRuntimeHooks::kCameraZoomHookPc &&
                sim.Mem.GetU16(SyntheticAlbw::kPlayerData +
                               AlbwRuntimeHooks::kPlayerDataRupeesOffset) == 9999U &&
                (sim.Mem.GetU32(sim.Build.ActionTableAddr +
                                AlbwRuntimeHooks::kActionTableFlagsOffset) &
                 AlbwRuntimeHooks::kActionFlagInvulnerable) != 0U &&
                sim.Mem.GetU8(SyntheticAlbw::kPlayerAction +
                              AlbwRuntimeHooks::kPlayerActionInvincibleOffset) == 0U,
            "provider.Update must apply frustum, camera zoom, and silent ActionTable invincibility via TitleCheatMemory");

    std::array<uint32_t, 16> regs{};
    regs[0] = SyntheticAlbw::kRenderCamStereo;
    regs[1] = 0U;
    regs[9] = SyntheticAlbw::kRenderCamMgr;
    regs[14] = sim.Build.FrustumPath1PreLr;
    StarboardCtr::TitleCheatGuestState guestState{regs.data()};
    uint32_t nextPc = 0U;
    Require(provider.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, guestState, bridge, &nextPc) &&
                nextPc == sim.Build.RenderCameraStereoGetCameraOrigPc,
            "provider.ExecuteHook must dispatch frustum hook cleanly");
    regs[14] = sim.Build.FrustumPath1PostLr;
    Require(provider.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, guestState, bridge, &nextPc),
            "provider.ExecuteHook must dispatch frustum Post-Cull cleanly");

    // Reset singleton settings back to defaults cleanly.
    OnAlbwRuntimeSettingChanged("camera_distance", 0);
    OnAlbwRuntimeSettingChanged("low_hp_rumble", 0);
    OnAlbwRuntimeSettingChanged("max_rupees", 0);
    OnAlbwRuntimeSettingChanged("infinite_energy", 0);
    OnAlbwRuntimeSettingChanged("invincible", 0);
    provider.NoteStateRestored();
}

void TestAlbwTitleProfileUiPolish() {
    const auto p = SelectProfile(0x00040000000EC400ULL);
    Require(p.OverlayBaseLayout.Anchor == Sm3dl::Renderer::UiOverlayAnchor::Center &&
                ApproxEqual(p.OverlayBaseLayout.HeightFraction, p.OverlayBootLayout.HeightFraction) &&
                ApproxEqual(p.OverlayBaseLayout.VerticalBias, p.OverlayBootLayout.VerticalBias) &&
                p.OverlayBaseLayout.HideFooterLegend,
            "Base and boot modal layouts must match so File Select never visibly resizes");
    Require(p.OverlayBootLayout.Anchor == Sm3dl::Renderer::UiOverlayAnchor::Center &&
                p.OverlayBootLayout.HeightFraction <= 0.62F &&
                p.OverlayBootLayout.VerticalBias <= 0.10F &&
                ApproxEqual(p.OverlayBootLayout.DimAlphaScale, 0.0F) &&
                ApproxEqual(p.OverlayBootLayout.UnDimBottomFraction, 0.0F) &&
                p.OverlayBootLayout.HideFooterLegend,
            "File Select boot modal must sit top-aligned with uniform backdrop brightness");
    Require(p.BottomScreenOverlayBootEnterFrames >= 6U && p.BottomScreenOverlayBootEnterFrames <= 24U &&
                p.OverlayModalDarkRim,
            "The file menu opens once it is complete, in a frame that leaves nothing bright on a fade to black");
    Require(!p.OverlayZlTab.Enabled() && !p.OverlayZrTab.Enabled() && !p.HasLowerQuickTapRules() &&
                !p.OverlayStartOpensModal,
            "No lower-screen tab or button may be tapped for the player: Items / Gear / Map are the native menu");
    Require(!p.CornerMinimap.HasCrop(),
            "The corner picture-in-picture minimap must stay off (the native round minimap replaces it)");
    Require(p.ModalPanelTransform.Valid() && p.ModalPanelTransform.HasCutout() &&
                p.ModalPanelTransform.HasSuppressRect() &&
                p.ModalPanelTransform.SuppressExitGracePasses > 0U &&
                p.ModalPanelTransform.ActiveTabMask == ((1U << 1U) | (1U << 2U)) &&
                p.ModalPanelTransform.WideSide > 0.5F,
            "ModalPanelTransform must extract Gear/Items description card and suppress dual-screen footer banner");
    Require(p.OverlayHideTouchCursorHint,
            "ALBW modals must hide the R-Stick + A touch hint");
    Require(p.DialogTransform.Enabled && p.DialogTransform.ApplyToTopDialog &&
                p.DialogTransform.SrcLeft <= -30.0F && p.DialogTransform.SrcRight >= 430.0F &&
                p.DialogTransform.SrcBottom >= 260.0F && p.DialogTransform.TopSrcTop <= -30.0F &&
                p.DialogTransform.SrcTop <= 84.0F && ApproxEqual(p.DialogTransform.Scale, 0.66F),
            "Dialogue transform must cover translucent outer-glow wings at 0.80x");
    Require(p.UpperHudRegionCount >= 6U,
            "ALBW profile must declare Energy, Hearts, A-prompt, and Rupee-suppress upper regions");
    // Heart Row 1 region (index 3) must cover low-health pulsing golden halo [204.4..239.8].
    const auto& heartRow1 = p.UpperHudRegions[3];
    Require(heartRow1.SrcTop <= 204.0F && heartRow1.SrcBottom >= 241.0F &&
                heartRow1.MaxDrawHeight >= 38.0F &&
                heartRow1.DialogReaction == Sm3dlNativeGame::HudDialogReaction::HideOnAnyDialog,
            "Heart Row 1 region must capture pulsing low-health golden halo and hide on dialogue");
    // Bottom-right [A] action prompt (index 4) must require lower HUD presence
    // so black save-load Triforce outlines are never relocated.
    // Bottom-right [A] action prompt (index 4) must require lower HUD presence,
    // carry grace frames, and slide margin so it stays locked through dialogue exit.
    Require(p.UpperHudRegions[4].RequireLowerHudPresent &&
                p.UpperHudRegions[4].LowerHudGraceFrames >= 3U &&
                p.UpperHudRegions[4].OffscreenSlideMargin >= 48.0F,
            "Bottom-right A-prompt region must stay anchored through dialogue exit");
    // Currency probes (3) + Energy Gauge tutorial arrow probe (1) + multi-currency
    // upper regions (indices 5..9) + off-bottom catch (indices 10, 11) + dungeon keys suppressor (12) + dungeon floor banner (13).
    Require(p.UpperDrawProbeCount == 4U && p.UpperHudRegionCount == 14U &&
                p.UpperHudRegions[0].ExcludeUpperProbeMask == 8U &&
                p.UpperHudRegions[1].ExcludeUpperProbeMask == 8U &&
                p.UpperHudRegions[5].Action == Sm3dlNativeGame::UpperHudAction::Relocate &&
                p.UpperHudRegions[5].RequireUpperProbeMask == 2U &&
                p.UpperHudRegions[6].Action == Sm3dlNativeGame::UpperHudAction::Suppress &&
                p.UpperHudRegions[6].RequireUpperProbeMask == 1U &&
                p.UpperHudRegions[6].RequireLowerHudPresent &&
                p.UpperHudRegions[7].Action == Sm3dlNativeGame::UpperHudAction::Relocate &&
                p.UpperHudRegions[7].RequireUpperProbeMask == 1U &&
                !p.UpperHudRegions[7].RequireLowerHudPresent &&
                p.UpperHudRegions[8].RequireUpperProbeMask == 4U &&
                p.UpperHudRegions[8].ExcludeUpperProbeMask == 1U &&
                p.UpperHudRegions[8].RequireLowerHudPresent &&
                p.UpperHudRegions[8].TargetY > 50.0F &&
                p.UpperHudRegions[9].RequireUpperProbeMask == 4U &&
                !p.UpperHudRegions[9].RequireLowerHudPresent &&
                p.UpperHudRegions[10].Action == Sm3dlNativeGame::UpperHudAction::Suppress &&
                p.UpperHudRegions[10].SuppressDuringWideOverlay &&
                p.UpperHudRegions[10].SrcBottom >= 320.0F &&
                p.UpperHudRegions[11].Action == Sm3dlNativeGame::UpperHudAction::Suppress &&
                p.UpperHudRegions[11].ExcludeUpperProbeMask == 8U &&
                p.UpperHudRegions[11].SuppressDuringWideOverlay &&
                p.UpperHudRegions[11].SrcBottom >= 340.0F &&
                p.UpperHudRegions[12].Action == Sm3dlNativeGame::UpperHudAction::Suppress &&
                p.UpperHudRegions[12].RequireLowerHudPresent &&
                p.UpperHudRegions[12].RequiredTextureWidth == 32U &&
                p.UpperHudRegions[12].RequiredTextureHeight == 32U &&
                p.UpperHudRegions[13].SrcLeft <= 0.0F && p.UpperHudRegions[13].SrcTop <= -4.0F &&
                p.UpperHudRegions[13].SrcRight >= 108.0F && p.UpperHudRegions[13].SrcBottom >= 64.0F &&
                p.UpperHudRegions[13].MaxDrawWidth >= 96.0F && p.UpperHudRegions[13].MaxDrawHeight >= 64.0F &&
                p.UpperHudRegions[13].MinDrawWidth <= 4.0F && p.UpperHudRegions[13].MinDrawHeight <= 4.0F,
            "Currency/tutorial probes, regions, off-bottom catch, dungeon key suppressor, and full animated floor banner must be configured");
    Require(p.PopupTransform.Enabled && p.PopupTransform.ProbeTextureWidth == 64U &&
                p.PopupTransform.ProbeTextureHeight == 32U && p.PopupTransform.ProbeMinVertexCount == 12U &&
                p.PopupTransform.Scale > 0.45F && p.PopupTransform.Scale < 0.70F,
            "LowerPopupTransform anchors strictly on 12-vertex W_BalloonBase_00 so map pins never shift");
    // Rupees anchor comes FIRST (ahead of Y/X slots) so its 1px drop shadow
    // is never stolen by the adjacent X-item slot region; Y/X gate on Rupees presence.
    Require(p.LowerHudRegionCount == 3U &&
                p.LowerHudRegions[0].CountsForHudPresence && !p.LowerHudRegions[0].RequireHudPresence &&
                !p.LowerHudRegions[1].CountsForHudPresence && p.LowerHudRegions[1].RequireHudPresence &&
                !p.LowerHudRegions[2].CountsForHudPresence && p.LowerHudRegions[2].RequireHudPresence &&
                p.LowerHudRequiresUpper3dScene &&
                p.DialogTransform.SrcTop >= 54.0F &&
                p.DialogTransform.TopSrcBottom >= 132.0F &&
                p.DialogTransform.ChoiceSrcLeft >= 180.0F &&
                p.DialogTransform.ChoiceSrcTop <= 28.0F &&
                p.DialogTransform.ChoiceSrcBottom >= 192.0F &&
                p.DialogTransform.ChoiceMaxDrawHeight > 0.0F &&
                p.UpperDimModalScale >= 0.64F && p.UpperDimModalScale < 0.85F,
            "Lower HUD Rupees-first ordering, 3D scene gate, top/choice dialogue bands, and dim modal scale must be configured");
    // Subtitle strip must precede AutoModal, require no upper overlay, stay
    // dialogue-sized (0.62x) with no flashing dark backdrop, and cover full width.
    Require(p.LowerAutoModeRuleCount >= 3U &&
                p.LowerAutoModeRules[0].Action == Sm3dlNativeGame::LowerScreenAutoAction::SubtitleStrip &&
                p.LowerAutoModeRules[0].RequireUpperOverlay && !p.LowerAutoModeRules[0].RequireNoUpperOverlay &&
                p.LowerAutoModeRules[0].SubtitleSpec.MaxDrawHeight <= 30.0F &&
                p.LowerAutoModeRules[0].SubtitleSpec.MaxDrawWidth >= 200.0F &&
                p.LowerAutoModeRules[0].SubtitleSpec.MaxDrawWidth <= 260.0F &&
                p.LowerAutoModeRules[0].SubtitleSpec.SrcLeft <= 35.0F &&
                p.LowerAutoModeRules[0].SubtitleSpec.SrcRight >= 285.0F &&
                !p.LowerAutoModeRules[0].SubtitleSpec.DrawBackdropBar,
            "The title prompt rule lifts single-line prompt glyphs across EN/DE/FR/ES/IT/JA under the title logo");
    Require(p.LowerAutoModeRules[1].Action == Sm3dlNativeGame::LowerScreenAutoAction::SubtitleStrip &&
                p.LowerAutoModeRules[2].Action == Sm3dlNativeGame::LowerScreenAutoAction::AutoModal &&
                p.LowerAutoModeRules[1].RequireNoUpperOverlay && !p.LowerAutoModeRules[1].RequireUpperOverlay &&
                p.LowerAutoModeRules[1].EnterStreak > p.LowerAutoModeRules[2].EnterStreak &&
                p.LowerAutoModeRules[1].HoldsOffAutoModal && !p.LowerAutoModeRules[0].HoldsOffAutoModal,
            "SubtitleStrip rule must precede AutoModal, require no upper overlay, and not preempt File Select");
    const auto& sub = p.LowerAutoModeRules[1].SubtitleSpec;
    Require(!sub.DrawBackdropBar && ApproxEqual(sub.Scale, 0.62F) &&
                sub.SrcLeft <= 2.0F && sub.SrcRight >= 318.0F &&
                sub.MaxDrawHeight >= sub.SrcBottom - sub.SrcTop && sub.OutlinePixels > 0.0F &&
                sub.AlignBottomToContent && sub.RequiredTextureWidth == 512U && sub.RequiredTextureHeight == 1024U &&
                p.LowerAutoModeRules[1].RequiredTextureWidth == 512U &&
                p.LowerAutoModeRules[1].RequiredTextureHeight == 1024U &&
                sub.TargetBottomY >= 234.0F && sub.TargetBottomY <= 238.0F,
            "Subtitle strip must be backdrop-free, content-bottom-aligned, font-sheet-filtered on both probe and lift, and slightly lower");
}

// --- Native menu / minimap -------------------------------------------------

struct RecordingCanvas final : StarboardCtr::TitleOverlayCanvas {
    float W = 1280.0F;
    float H = 720.0F;
    int Fills = 0;
    int Texts = 0;
    int Images = 0;
    int Glyphs = 0;
    std::vector<uint32_t> ButtonGlyphIds;
    struct Disc {
        float X = 0.0F;
        float Y = 0.0F;
        float Radius = 0.0F;
    };
    std::vector<Disc> Discs;
    std::vector<Disc> StrokedCircles;
    int Triangles = 0;
    std::vector<StarboardCtr::TitleOverlayScreenRegion> Regions;
    std::vector<std::string> Strings;

    [[nodiscard]] float Width() const noexcept override { return W; }
    [[nodiscard]] float Height() const noexcept override { return H; }
    void FillRect(const StarboardCtr::TitleOverlayRect&, uint32_t, float) override { ++Fills; }
    void StrokeRect(const StarboardCtr::TitleOverlayRect&, uint32_t, float, float) override {}
    void FillCircle(float x, float y, float radius, uint32_t) override { Discs.push_back({x, y, radius}); }
    void StrokeCircle(float x, float y, float radius, uint32_t, float) override {
        StrokedCircles.push_back({x, y, radius});
    }
    void FillTriangle(float, float, float, float, float, float, uint32_t) override { ++Triangles; }
    [[nodiscard]] StarboardCtr::TitleOverlaySize MeasureText(StarboardCtr::TitleOverlayFont, float size,
                                                             std::string_view text) override {
        return {static_cast<float>(text.size()) * size * 0.5F, size};
    }
    void Text(StarboardCtr::TitleOverlayFont, float, float, float, uint32_t, std::string_view text,
              float) override {
        ++Texts;
        Strings.emplace_back(text);
    }
    void Image(uint32_t, const StarboardCtr::TitleOverlayRect&, float, float, float, float, uint32_t) override {
        ++Images;
    }
    void ButtonGlyph(uint32_t button, float, float, float, float) override {
        ++Glyphs;
        ButtonGlyphIds.push_back(button);
    }
    void ScreenRegion(const StarboardCtr::TitleOverlayScreenRegion& region) override {
        Regions.push_back(region);
    }
    [[nodiscard]] bool Has(std::string_view text) const {
        for (const auto& s : Strings) {
            if (s == text) return true;
        }
        return false;
    }
    [[nodiscard]] bool HasButtonGlyph(uint32_t button) const {
        for (const uint32_t b : ButtonGlyphIds) {
            if (b == button) return true;
        }
        return false;
    }
};

void GiveItem(SyntheticAlbw& game, uint8_t item, uint32_t value) {
    game.Mem.PutU32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataInventoryOffset +
                        static_cast<uint32_t>(item) * 4U,
                    value);
}

[[nodiscard]] uint32_t SlotRecord(uint32_t slot) {
    return SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataSlotRecordsOffset +
           slot * AlbwRuntimeHooks::kSlotRecordSize;
}

void MapPlayerData(SyntheticAlbw& game) {
    game.Mem.MapRange(SyntheticAlbw::kPlayerData, 0x800U);
    game.Mem.MapRange(SyntheticAlbw::kPlayerAction, 0x100U);
    for (uint32_t slot = 0U; slot < 3U; ++slot) {
        game.Mem.PutU8(SlotRecord(slot) + AlbwRuntimeHooks::kSlotRecordItemOffset, 0xFFU);
        game.Mem.PutU8(SlotRecord(slot) + AlbwRuntimeHooks::kSlotRecordRequestOffset, 0xFEU);
    }
    game.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, -10.5F);
    game.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 43.25F);
}

// What the game's own slot update does with a request on the next frame.
void RunGameSlotUpdate(SyntheticAlbw& game) {
    for (uint32_t slot = 1U; slot < 3U; ++slot) {
        const uint8_t request = game.Mem.GetU8(SlotRecord(slot) + AlbwRuntimeHooks::kSlotRecordRequestOffset);
        if (request == 0xFEU) continue;
        game.Mem.PutU8(SlotRecord(slot) + AlbwRuntimeHooks::kSlotRecordItemOffset, request);
        game.Mem.PutU8(SlotRecord(slot) + AlbwRuntimeHooks::kSlotRecordRequestOffset, 0xFEU);
    }
}

void TestNativeMenuLogic() {
    namespace B = StarboardCtr::TitleOverlayButton;
    // Assign / swap.
    uint8_t y = AlbwInv::kNone;
    uint8_t x = AlbwInv::kNone;
    Require(AlbwAssignSlot(AlbwInv::kBow, false, y, x) && y == AlbwInv::kBow && x == AlbwInv::kNone,
            "Y on an item puts it on Y");
    Require(!AlbwAssignSlot(AlbwInv::kBow, false, y, x), "Y on the item already on Y changes nothing");
    Require(AlbwAssignSlot(AlbwInv::kLamp, true, y, x) && x == AlbwInv::kLamp, "X on an item puts it on X");
    Require(AlbwAssignSlot(AlbwInv::kLamp, false, y, x) && y == AlbwInv::kLamp && x == AlbwInv::kBow,
            "Y on the item on X swaps the two buttons");
    Require(AlbwInv::Assignable(AlbwInv::kBombs) && AlbwInv::Assignable(AlbwInv::kBottleLast) &&
                !AlbwInv::Assignable(AlbwInv::kSword) && !AlbwInv::Assignable(AlbwInv::kShield) &&
                !AlbwInv::Assignable(AlbwInv::kBell) && !AlbwInv::Assignable(AlbwInv::kBracelet) &&
                !AlbwInv::Assignable(AlbwInv::kNone),
            "Only the game's Y / X items are assignable");

    // Cursor wraps on both axes.
    Require(AlbwMoveCursor(0, B::Left) == 4 && AlbwMoveCursor(4, B::Right) == 0 &&
                AlbwMoveCursor(0, B::Up) == 15 && AlbwMoveCursor(17, B::Down) == 2 &&
                AlbwMoveCursor(7, 0U) == 7,
            "Item cursor moves one cell and wraps");

    // The grid lists every item once and only assignable ones.
    for (size_t i = 0U; i < kAlbwMenuItems.size(); ++i) {
        const auto& spec = kAlbwMenuItems[i];
        if (spec.Item == AlbwInv::kNone) continue;
        Require(AlbwInv::Assignable(spec.Item) && !spec.Name.empty() && !spec.Icon.empty(),
                "Every grid item is assignable and named");
        for (size_t j = i + 1U; j < kAlbwMenuItems.size(); ++j) {
            Require(kAlbwMenuItems[j].Item != spec.Item, "No item appears twice in the grid");
        }
    }

    AlbwMenuShared shared{};
    StarboardCtr::TitleOverlayInput in{};
    in.Seconds = 1.0;
    // Not in gameplay: nothing is taken from the game.
    in.Pressed = in.Held = B::Plus;
    auto r = AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open && !r.HoldsGuest && r.SwallowButtons == 0U,
            "Outside gameplay + stays the game's");
    Require(!AlbwOverlayVisible(shared), "Nothing is drawn outside gameplay");

    shared.Snapshot.PlayerValid = true;
    shared.Snapshot.Inventory[AlbwInv::kBow] = 1U;
    shared.Snapshot.Inventory[AlbwInv::kLamp] = 2U;
    shared.Snapshot.SlotY = AlbwInv::kBow;
    Require(AlbwOverlayVisible(shared), "The minimap shows during play");
    shared.Menu.MinimapEnabled = false;
    Require(!AlbwOverlayVisible(shared), "The minimap setting hides it");
    shared.Menu.MinimapEnabled = true;
    {
        // Hide HUD takes the minimap with the rest; the menu still opens.
        StarboardCtr::TitleOverlayInput hidden{};
        hidden.HideHud = true;
        (void)AlbwMenuHandleInput(shared, hidden);
        Require(shared.Menu.HideHud && !AlbwOverlayVisible(shared), "Hide HUD hides the minimap");
        hidden.Pressed = hidden.Held = StarboardCtr::TitleOverlayButton::Plus;
        (void)AlbwMenuHandleInput(shared, hidden);
        Require(shared.Menu.Open && AlbwOverlayVisible(shared), "The menu still opens with the HUD hidden");
        shared.Menu.Open = false;
        StarboardCtr::TitleOverlayInput shown{};
        (void)AlbwMenuHandleInput(shared, shown);
        Require(!shared.Menu.HideHud && AlbwOverlayVisible(shared), "and it is back with the HUD");
    }

    // Dialogue, events and the lower-screen panel keep the menu shut.
    in.DialogVisible = true;
    r = AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open && r.SwallowButtons == 0U && !AlbwOverlayVisible(shared),
            "Dialogue keeps the menu shut and hides the minimap");
    in.DialogVisible = false;
    in.LowerScreenShown = true;
    r = AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open && !AlbwOverlayVisible(shared), "A lower-screen panel keeps the menu shut");
    in.LowerScreenShown = false;
    shared.Snapshot.EventActive = true;
    r = AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open && r.SwallowButtons == 0U, "An event keeps the menu shut");
    shared.Snapshot.EventActive = false;
    shared.Snapshot.MaxHp = 12U;
    shared.Snapshot.Hp = 0U;
    r = AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open && !AlbwOverlayVisible(shared), "Zero HP (death animation) hides minimap and menu");
    shared.Snapshot.Hp = 12U;
    in.Blocked = true;
    r = AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open, "Another host interface keeps the menu shut");
    in.Blocked = false;

    // In gameplay without a press: + and - are hidden from the game, nothing else.
    in.Pressed = 0U;
    in.Held = B::A;
    r = AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open && !r.HoldsGuest && r.SwallowButtons == (B::Plus | B::Minus),
            "In gameplay only + and - are taken from the game");

    // + opens the paused menu on Items with authentic in-guest world pause + 40% BGM ducking.
    in.Pressed = in.Held = B::Plus;
    r = AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Open && shared.Menu.Tab == AlbwMenuTab::Items && !r.HoldsGuest &&
                shared.WantWorldPause &&
                (r.SwallowButtons & (B::A | B::B | B::Y | B::Plus)) == (B::A | B::B | B::Y | B::Plus),
            "+ opens the paused Items tab, requests native world pause + BGM ducking, and swallows the pad");
    Require(shared.Menu.ShownY == AlbwInv::kBow && shared.Menu.ShownX == AlbwInv::kNone,
            "The menu opens showing the game's Y / X");

    // R / L cycle the 3 paused tabs: Items -> Gear -> System -> Items.
    in.Pressed = in.Held = B::R;
    (void)AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Tab == AlbwMenuTab::Gear, "R goes to Gear");
    in.Pressed = in.Held = B::R | B::ZR;
    (void)AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Tab == AlbwMenuTab::System, "R from Gear goes to System");
    in.Pressed = in.Held = B::R;
    (void)AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Tab == AlbwMenuTab::Items, "R from System wraps to Items");
    in.Pressed = in.Held = B::L;
    (void)AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Tab == AlbwMenuTab::System, "L from Items wraps to System");
    // Y outside Items assigns nothing.
    in.Pressed = in.Held = B::Y;
    (void)AlbwMenuHandleInput(shared, in);
    Require(!shared.Request.Pending, "Y / X do nothing outside the Items tab");
    in.Pressed = in.Held = B::R;
    (void)AlbwMenuHandleInput(shared, in);

    // Move to the Lamp (cell 9) and press Y: one press, one request.
    shared.Menu.Cursor = 8;
    in.Pressed = 0U;
    in.Held = in.Repeated = B::Right;
    (void)AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Cursor == 9 && kAlbwMenuItems[9].Item == AlbwInv::kLamp, "Right moves to the Lamp");
    in.Repeated = 0U;
    in.Pressed = in.Held = B::Y;
    (void)AlbwMenuHandleInput(shared, in);
    Require(shared.Request.Pending && shared.Request.Y == AlbwInv::kLamp &&
                shared.Request.X == AlbwInv::kNone && shared.Menu.ShownY == AlbwInv::kLamp,
            "One press of Y asks for the Lamp on Y");
    // X is locked without the pouch.
    shared.Request = {};
    shared.Menu.Cursor = 0;
    in.Pressed = in.Held = B::X;
    (void)AlbwMenuHandleInput(shared, in);
    Require(!shared.Request.Pending && shared.Menu.ShownX == AlbwInv::kNone, "X is not offered before it is unlocked");
    shared.Snapshot.Inventory[AlbwInv::kPouch] = 2U;
    (void)AlbwMenuHandleInput(shared, in);
    Require(shared.Request.Pending && shared.Request.X == AlbwInv::kBow, "X assigns once unlocked");
    // An item the player does not own cannot be assigned.
    shared.Request = {};
    shared.Menu.Cursor = 2; // Hookshot, not owned
    in.Pressed = in.Held = B::Y;
    (void)AlbwMenuHandleInput(shared, in);
    Require(!shared.Request.Pending, "An item that is not owned cannot be assigned");
    shared.Menu.Cursor = 14; // empty cell
    (void)AlbwMenuHandleInput(shared, in);
    Require(!shared.Request.Pending, "An empty cell assigns nothing");

    // Drawing: Items, Gear, System, Map, and the minimap.
    // Ensure both async icon-atlas phases finish deterministically before asserting icon draws.
    for (int attempt = 0; attempt < 20 && !detail::IconAtlas().Phase2Uploaded; ++attempt) {
        detail::EnsureIconAtlas(0U, true);
    }
    RecordingCanvas canvas;
    shared.Menu.Tab = AlbwMenuTab::Items;
    shared.Menu.Cursor = 9;
    detail::DrawMenu(canvas, shared, 2.0);
    Require(canvas.Has("Items") && canvas.Has("Gear") && canvas.Has("System") && canvas.Has("Map") &&
                canvas.Has("Close") && canvas.Images >= 2 && canvas.Regions.empty(),
            "The paused Items tab draws Items/Gear/System tabs, Map switch, Close pill, and icons");
    Require(canvas.Has("Lamp") && !canvas.Has("Equip your items."),
            "Over an owned item the description card shows its name");
    Require(canvas.HasButtonGlyph(B::X) && canvas.Has("Equip X"),
            "With the Pouch unlocked, Items tab draws the X slot and Equip X hint");
    {
        RecordingCanvas lockedPouchCanvas;
        const uint8_t savedPouch = shared.Snapshot.Inventory[AlbwInv::kPouch];
        const uint8_t savedShownX = shared.Menu.ShownX;
        shared.Snapshot.Inventory[AlbwInv::kPouch] = 0U;
        shared.Menu.ShownX = AlbwInv::kNone;
        detail::DrawMenu(lockedPouchCanvas, shared, 2.0);
        Require(lockedPouchCanvas.HasButtonGlyph(B::Y) && lockedPouchCanvas.Has("Equip Y") &&
                    !lockedPouchCanvas.HasButtonGlyph(B::X) && !lockedPouchCanvas.Has("Equip X"),
                "Before unlocking the Pouch, Items tab hides both the X slot and Equip X hint");
        shared.Snapshot.Inventory[AlbwInv::kPouch] = savedPouch;
        shared.Menu.ShownX = savedShownX;
    }
    // Verify pure UI SFX transitions from AlbwMenuHandleInput.
    {
        AlbwMenuShared sfxShared{};
        sfxShared.Snapshot.PlayerValid = true;
        sfxShared.Snapshot.Inventory[AlbwInv::kBow] = 2U;
        sfxShared.Snapshot.Inventory[AlbwInv::kLamp] = 2U;
        sfxShared.Snapshot.Inventory[AlbwInv::kPouch] = 2U;
        sfxShared.Snapshot.SlotY = AlbwInv::kBow;
        StarboardCtr::TitleOverlayInput sfxIn{};
        sfxIn.Seconds = 5.0;

        // Open Pause (+) -> Open chime.
        sfxIn.Pressed = sfxIn.Held = B::Plus;
        auto sfxRes = AlbwMenuHandleInput(sfxShared, sfxIn);
        Require(sfxShared.Menu.Open && !sfxRes.HoldsGuest && sfxShared.WantWorldPause &&
                    sfxRes.SoundEffect == StarboardCtr::UiSfxEvent::Open,
                "Pressing + to pause emits Open UI SFX");

        // Move cursor in Items -> Cursor pip.
        sfxIn.Seconds = 5.1;
        sfxIn.Pressed = 0U;
        sfxIn.Held = sfxIn.Repeated = B::Right;
        sfxRes = AlbwMenuHandleInput(sfxShared, sfxIn);
        Require(sfxRes.SoundEffect == StarboardCtr::UiSfxEvent::Cursor,
                "Moving cursor in Items emits Cursor UI SFX");

        // Equip Lamp on X -> Equip chime.
        sfxShared.Menu.Cursor = 9;
        sfxIn.Seconds = 5.2;
        sfxIn.Repeated = 0U;
        sfxIn.Pressed = sfxIn.Held = B::X;
        sfxRes = AlbwMenuHandleInput(sfxShared, sfxIn);
        Require(sfxRes.SoundEffect == StarboardCtr::UiSfxEvent::Equip,
                "Equipping an item emits Equip UI SFX");

        // Switch tab R (Items -> Gear) -> Tab chime.
        sfxIn.Seconds = 5.3;
        sfxIn.Pressed = sfxIn.Held = B::R;
        sfxRes = AlbwMenuHandleInput(sfxShared, sfxIn);
        Require(sfxShared.Menu.Tab == AlbwMenuTab::Gear &&
                    sfxRes.SoundEffect == StarboardCtr::UiSfxEvent::Tab,
                "Switching pause tabs emits Tab UI SFX");

        // Switch to System, move down to Settings, activate -> None (Settings plays its own Open).
        sfxIn.Seconds = 5.4;
        sfxIn.Pressed = sfxIn.Held = B::R;
        sfxRes = AlbwMenuHandleInput(sfxShared, sfxIn);
        Require(sfxShared.Menu.Tab == AlbwMenuTab::System &&
                    sfxRes.SoundEffect == StarboardCtr::UiSfxEvent::Tab,
                "Switching to System emits Tab UI SFX");
        sfxIn.Seconds = 5.5;
        sfxIn.Pressed = 0U;
        sfxIn.Held = sfxIn.Repeated = B::Down;
        sfxRes = AlbwMenuHandleInput(sfxShared, sfxIn);
        Require(sfxShared.Menu.SystemCursor == 1 &&
                    sfxRes.SoundEffect == StarboardCtr::UiSfxEvent::Cursor,
                "Moving cursor in System emits Cursor UI SFX");
        sfxIn.Seconds = 5.6;
        sfxIn.Repeated = 0U;
        sfxIn.Pressed = sfxIn.Held = B::A;
        sfxRes = AlbwMenuHandleInput(sfxShared, sfxIn);
        Require(sfxRes.OpenSettingsMenu &&
                    sfxRes.SoundEffect == StarboardCtr::UiSfxEvent::None,
                "System -> Settings emits None so Starboard Settings Open chime does not double");

        // Close Pause (+) -> Close chime.
        sfxShared.Menu.ClosingToSettings = false;
        sfxShared.Menu.Open = true;
        sfxShared.Menu.Tab = AlbwMenuTab::Items;
        sfxIn.Seconds = 5.7;
        sfxIn.Pressed = sfxIn.Held = B::Plus;
        sfxRes = AlbwMenuHandleInput(sfxShared, sfxIn);
        Require(!sfxShared.Menu.Open &&
                    sfxRes.SoundEffect == StarboardCtr::UiSfxEvent::Close,
                "Pressing + to resume emits Close UI SFX");
    }
    {
        RecordingCanvas emptyCanvas;
        shared.Menu.Cursor = 14; // Bow of Light, not owned yet
        detail::DrawMenu(emptyCanvas, shared, 2.0);
        Require(emptyCanvas.Has("Equip your items.") && !emptyCanvas.Has("Bow of Light"),
                "Over an unowned Bow of Light cell the card shows Equip your items.");
        shared.Menu.Cursor = 2; // Hookshot, not owned
        RecordingCanvas unownedCanvas;
        detail::DrawMenu(unownedCanvas, shared, 2.0);
        Require(unownedCanvas.Has("Equip your items.") && !unownedCanvas.Has("Hookshot"),
                "An item that is not owned is not named");
        shared.Menu.Cursor = 9;
    }
    RecordingCanvas gearCanvas;
    shared.Menu.Tab = AlbwMenuTab::Gear;
    shared.Menu.GearCursor = 0;
    shared.Snapshot.Inventory[AlbwInv::kSword] = 3U;
    shared.Snapshot.Inventory[AlbwInv::kTunic] = 2U;
    shared.Snapshot.Hp = 20U;
    shared.Snapshot.MaxHp = 24U;
    shared.Snapshot.Rupees = 345U;
    detail::DrawMenu(gearCanvas, shared, 2.0);
    {
        const auto swordSlot = AlbwResolveCollectSlot(shared.Snapshot, 0);
        const auto tunicSlot = AlbwResolveCollectSlot(shared.Snapshot, 1);
        Require(swordSlot.Visible && swordSlot.FallbackName == "Master Sword" &&
                    tunicSlot.Visible && tunicSlot.FallbackName == "Green Tunic",
                "Collect board resolves the highest owned version of Sword and Tunic");
    }
    Require(gearCanvas.Has("345") && gearCanvas.Has("0/4") && gearCanvas.Has("Master Sword") &&
                gearCanvas.Has("Close") && gearCanvas.Images >= 2,
            "The Gear tab draws icons, always-visible Heart Pieces & Rupees counters, and selected name");
    {
        shared.Menu.GearCursor = 2; // Shield, not owned
        RecordingCanvas emptyGear;
        detail::DrawMenu(emptyGear, shared, 2.0);
        Require(emptyGear.Has("View your gear.") && !emptyGear.Has("Master Sword"),
                "Over an empty gear slot the description card shows View your gear.");
        shared.Menu.GearCursor = 0;
    }
    {
        // Bottles show what they hold; empty bottle falls back cleanly.
        AlbwGuestSnapshot bottles = MakeDefaultAlbwGuestSnapshot();
        bottles.Bottles = {0U, 5U, 3U, 13U, 200U};
        Require(AlbwBottleContentFor(bottles, AlbwInv::kBottleFirst) == nullptr &&
                    AlbwBottleContentFor(bottles, AlbwInv::kBottleFirst + 1U)->Name == "Fairy" &&
                    AlbwBottleContentFor(bottles, AlbwInv::kBottleFirst + 2U)->Icon == "II_BinPurple32_00" &&
                    AlbwBottleContentFor(bottles, AlbwInv::kBottleFirst + 3U)->Name == "Premium Milk" &&
                    AlbwBottleContentFor(bottles, AlbwInv::kBottleLast) == nullptr &&
                    AlbwBottleContentFor(bottles, AlbwInv::kBow) == nullptr,
                "Bottle contents map to the game's names and icons; unknown numbers fall back to the bottle");
        // Counters render when unlocked/non-zero and stay hidden before discovery.
        RecordingCanvas countCanvas;
        shared.Snapshot.Maiamais = 17U;
        shared.Snapshot.MonsterHorns = 4U;
        detail::DrawMenu(countCanvas, shared, 2.0);
        RecordingCanvas noCountCanvas;
        shared.Snapshot.Maiamais = 0U;
        shared.Snapshot.MonsterHorns = 0U;
        detail::DrawMenu(noCountCanvas, shared, 2.0);
        Require(!noCountCanvas.Has("17") && !noCountCanvas.Has("4"), "Undiscovered zero counters stay hidden");
        Require(countCanvas.Has("17") && countCanvas.Has("4"), "Discovered Maiamai & Monster Horn counts render");
    }
    RecordingCanvas mapCanvas;
    shared.Menu.Tab = AlbwMenuTab::Map;
    detail::DrawMenu(mapCanvas, shared, 2.0);
    Require(mapCanvas.Regions.size() == 1U && mapCanvas.Regions[0].Valid() && !mapCanvas.Regions[0].Round &&
                mapCanvas.Regions[0].SourceBottom <= 216U,
            "The Map tab shows the game's own map picture without its touch tab bar");
    Require(mapCanvas.Regions[0].SourceLeft == kAlbwMapScrollLeft && mapCanvas.Regions[0].SourceRight > 240U,
            "The picture is the whole map scroll: magnifier, pin holder and map");
    Require(mapCanvas.Has("Close") && mapCanvas.Has("Menu") && mapCanvas.Has("Map") &&
                !mapCanvas.Has("Hyrule Map") && !mapCanvas.Has("Lorule Map"),
            "The dedicated Full Map shows Close, Menu, and a clean Map title");
    {
        // The map's flight out of the minimap: one picture that starts as the
        // minimap's square and what it showed, and ends as the Map tab's.
        AlbwMenuShared flight = shared;
        flight.Menu.OpenFromMinimap = true;
        flight.Menu.OpenedAt = 10.0;
        flight.Snapshot.World = 0;
        flight.Snapshot.PosX = 12.0F;
        flight.Snapshot.PosZ = 50.5F;
        const AlbwMenuLayout layout = AlbwComputeMenuLayout(1280.0F, 720.0F, flight.Snapshot.World);
        RecordingCanvas start;
        detail::DrawMenuFlight(start, flight, 10.0, 0.0F);
        Require(start.Regions.size() == 1U && start.Regions[0].Valid() && start.Regions[0].Round &&
                    std::fabs(start.Regions[0].Target.X - layout.Minimap.X) <= 1.0F &&
                    std::fabs(start.Regions[0].Target.Y - layout.Minimap.Y) <= 1.0F &&
                    std::fabs(start.Regions[0].Target.W - layout.Minimap.W) <= 1.0F &&
                    start.Regions[0].SourceRight < start.Regions[0].SourceLeft + 100.0F,
                "The flight starts as the round minimap with the minimap's piece of the map");
        Require(start.StrokedCircles.size() >= 2U &&
                    std::fabs(start.StrokedCircles.back().X - (layout.Minimap.X + layout.Minimap.W * 0.5F)) <= 0.5F &&
                    std::fabs(start.StrokedCircles.back().Y - (layout.Minimap.Y + layout.Minimap.H * 0.5F)) <= 0.5F &&
                    std::fabs(start.StrokedCircles.back().Radius - layout.Minimap.H * 0.5F) <= 0.5F,
                "DrawMenuFlight anchors the minimap ring to the minimap center and radius at flight start");

        // Early flight (amount=0.20 -> e=0.104 < 0.14): the fading ring must
        // track the moving mapTarget center/radius rather than staying pinned
        // to the fixed layout.Minimap corner (preventing slicing across the map).
        RecordingCanvas early;
        detail::DrawMenuFlight(early, flight, 10.0, 0.20F);
        const float eEarly = 0.20F * 0.20F * (3.0F - 2.0F * 0.20F);
        const float expX = layout.Minimap.X + (layout.MapRect.X - layout.Minimap.X) * eEarly;
        const float expY = layout.Minimap.Y + (layout.MapRect.Y - layout.Minimap.Y) * eEarly;
        const float expW = layout.Minimap.W + (layout.MapRect.W - layout.Minimap.W) * eEarly;
        const float expH = layout.Minimap.H + (layout.MapRect.H - layout.Minimap.H) * eEarly;
        const float expCx = expX + expW * 0.5F;
        const float expCy = expY + expH * 0.5F;
        const float miniCx = layout.Minimap.X + layout.Minimap.W * 0.5F;
        Require(early.StrokedCircles.size() >= 2U &&
                    std::fabs(early.StrokedCircles.back().X - expCx) <= 0.5F &&
                    std::fabs(early.StrokedCircles.back().Y - expCy) <= 0.5F &&
                    std::fabs(early.StrokedCircles.back().Radius - expH * 0.5F) <= 0.5F &&
                    std::fabs(early.StrokedCircles.back().X - miniCx) > 5.0F,
                "DrawMenuFlight moves the fading minimap border ring with mapTarget instead of slicing across it");

        // Just before the circular clip switches to rectangle (amount=0.24 -> e=0.145 > 0.14):
        // the fading ring must already be completely dissolved (0 rim rings drawn).
        RecordingCanvas preRect;
        detail::DrawMenuFlight(preRect, flight, 10.0, 0.24F);
        bool hasRimRing = false;
        for (const auto& c : preRect.StrokedCircles) {
            if (c.Radius > layout.Minimap.H * 0.45F) {
                hasRimRing = true;
            }
        }
        Require(!hasRimRing,
                "DrawMenuFlight dissolves the minimap border ring completely before e=0.14 (prior to rectangle switch)");
        RecordingCanvas middle;
        detail::DrawMenuFlight(middle, flight, 10.0, 0.5F);
        Require(middle.Regions.size() == 1U && middle.Regions[0].Valid() && !middle.Regions[0].Round &&
                    middle.Has("Close") && middle.Glyphs > 0 &&
                    middle.Regions[0].Target.W > layout.Minimap.W && middle.Regions[0].Target.W < layout.MapRect.W &&
                    middle.Regions[0].Target.X > layout.Minimap.X && middle.Regions[0].Target.X < layout.MapRect.X,
                "Half way the picture is between the two, growing, with the menu around it");
        RecordingCanvas nearly;
        detail::DrawMenuFlight(nearly, flight, 10.0, 1.0F);
        Require(nearly.Regions.size() == 1U && std::fabs(nearly.Regions[0].Target.X - layout.MapRect.X) <= 0.01F &&
                    std::fabs(nearly.Regions[0].Target.W - layout.MapRect.W) <= 0.01F &&
                    nearly.Regions[0].SourceLeft == layout.MapCrop.Left &&
                    nearly.Regions[0].SourceBottom == layout.MapCrop.Bottom,
                "The flight ends exactly on the Map tab's picture");
        RecordingCanvas landed;
        detail::DrawMenu(landed, flight, 10.0 + kAlbwMapOpenSeconds + 0.01);
        Require(landed.Regions.size() == 1U && landed.Has("Close") &&
                    landed.Regions[0].Target.X == layout.MapRect.X && landed.Regions[0].Target.W == layout.MapRect.W,
                "After the flight the menu is there with the map in its place");
    }
    RecordingCanvas miniCanvas;
    detail::DrawMinimap(miniCanvas, shared);
    Require(miniCanvas.Regions.size() == 1U && miniCanvas.Regions[0].Valid() && miniCanvas.Regions[0].Round &&
                miniCanvas.Regions[0].Target.X < 100.0F &&
                miniCanvas.Regions[0].Target.Y + miniCanvas.Regions[0].Target.H < 720.0F &&
                miniCanvas.Regions[0].Target.Y > 360.0F &&
                ApproxEqual(miniCanvas.Regions[0].Target.W, miniCanvas.Regions[0].Target.H) &&
                miniCanvas.Texts == 0,
            "The minimap is one round region in the bottom-left corner");

    // B closes; the pad stays taken for that frame.
    in.Pressed = in.Held = B::B;
    r = AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open && !r.HoldsGuest && (r.SwallowButtons & B::B) != 0U,
            "B closes the menu without reaching the game");
    in.Pressed = 0U;
    in.Held = B::B;
    r = AlbwMenuHandleInput(shared, in);
    Require(!r.HoldsGuest && r.SwallowButtons == (B::Plus | B::Minus), "After closing the game runs again");
    // - opens on the Map.
    in.Pressed = in.Held = B::Minus;
    (void)AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Open && shared.Menu.Tab == AlbwMenuTab::Map, "- opens the Map tab");
    in.Pressed = in.Held = B::Minus;
    (void)AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open, "- closes it again");

    // Minimap source: whole map when the scene is not placed, a square
    // around the player (kept inside the map) when it is.
    AlbwMapPlacement map;
    map.Left = 42U; map.Top = 12U; map.Right = 240U; map.Bottom = 212U;
    auto source = AlbwMinimapSourceFor(map, 5.0F, 5.0F, 38.0F);
    Require(source.Left >= 42U && source.Right <= 240U && source.Top >= 12U && source.Bottom <= 212U &&
                source.Right - source.Left == source.Bottom - source.Top && source.Right - source.Left >= 190,
            "Unplaced scenes show the whole map as a square");
    map.OriginX = 141.0F; map.OriginY = 112.0F; map.Scale = 1.0F;
    source = AlbwMinimapSourceFor(map, 10.0F, -20.0F, 38.0F);
    Require(source.Left == 113U && source.Right == 189U && source.Top == 54U && source.Bottom == 130U,
            "Placed scenes centre the minimap on the player");
    source = AlbwMinimapSourceFor(map, 10.25F, -20.5F, 38.0F);
    Require(source.Left == 113.25F && source.Right == 189.25F && source.Top == 53.5F && source.Bottom == 129.5F,
            "The minimap follows the player by parts of a pixel");
    source = AlbwMinimapSourceFor(map, -500.0F, 900.0F, 38.0F);
    Require(ApproxEqual(0.5F * (source.Left + source.Right), 42.0F) &&
                ApproxEqual(0.5F * (source.Top + source.Bottom), 212.0F) &&
                ApproxEqual(source.Right - source.Left, 76.0F),
            "The minimap clamps its centre to world edges so Link remains visible in all four corners");

    // Hyrule / Lorule overworld calibration centres on Link and zooms in;
    // dungeons fall back to the full map square.
    const auto hyruleMap = AlbwMapPlacementFor(0);
    const auto loruleMap = AlbwMapPlacementFor(1);
    const auto dungeonMap = AlbwMapPlacementFor(9);
    const auto houseMap = AlbwMapPlacementFor(2);
    Require(AlbwIsDungeon(9) && !AlbwIsDungeon(2) && !AlbwIsDungeon(0) && !AlbwIsDungeon(-1),
            "Scene group 9 is the first dungeon; houses and overworlds are not dungeons");
    Require(houseMap.Scale == 0.0F && houseMap.Left == hyruleMap.Left && houseMap.Top == hyruleMap.Top,
            "A house keeps the overworld map picture");
    {
        const auto houseTab = AlbwMapTabCropFor(2);
        const auto hyruleTab = AlbwMapTabCropFor(0);
        const auto dungeonTab = AlbwMapTabCropFor(9);
        Require(houseTab.Left == hyruleTab.Left && houseTab.Top == hyruleTab.Top &&
                    houseTab.Right == hyruleTab.Right && houseTab.Bottom == hyruleTab.Bottom,
                "The Map tab in a house crops the overworld map page");
        Require(dungeonTab.Left != hyruleTab.Left || dungeonTab.Bottom != hyruleTab.Bottom,
                "Only a dungeon uses the dungeon map page");
    }
    Require(dungeonMap.Top >= 29U && dungeonMap.Left >= 72U && dungeonMap.Right <= 249U &&
                dungeonMap.Bottom <= 197U &&
                dungeonMap.Right - dungeonMap.Left == dungeonMap.Bottom - dungeonMap.Top,
            "The dungeon minimap is a square inside the room map box, below the dungeon's name");
    Require(hyruleMap.Scale > 0.5F && loruleMap.Scale == hyruleMap.Scale && dungeonMap.Scale == 0.0F,
            "Overworld scenes carry calibrated tracking scale while dungeons show whole map");
    const auto linkHouse = AlbwMinimapSourceFor(hyruleMap, 12.0F, 50.5F, 42.0F);
    const float linkHouseCx = 0.5F * static_cast<float>(linkHouse.Left + linkHouse.Right);
    const float linkHouseCy = 0.5F * static_cast<float>(linkHouse.Top + linkHouse.Bottom);
    Require(std::fabs(linkHouseCx - 154.0F) <= 1.5F && std::fabs(linkHouseCy - 138.6F) <= 1.5F,
            "Link's House minimap crop centres directly on Link's map icon");

    // X on the Map tab is the pin button now: the minimap's switch is the
    // settings row alone. Gear tab D-pad moves GearCursor; fractional hearts
    // format cleanly.
    shared.Menu.Open = true;
    shared.Menu.Tab = AlbwMenuTab::Map;
    shared.Menu.MinimapEnabled = true;
    in.Pressed = in.Held = B::X;
    in.Repeated = 0U;
    {
        const auto pin = AlbwMenuHandleInput(shared, in);
        Require(shared.Menu.MinimapEnabled && pin.SettingKey.empty(),
                "X on the Map tab leaves the minimap setting alone");
        AlbwLeaveMapTab(shared.Menu);
    }
    shared.Menu.Tab = AlbwMenuTab::Gear;
    shared.Menu.GearCursor = 0;
    in.Pressed = 0U;
    in.Held = in.Repeated = B::Right;
    (void)AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.GearCursor == 1, "Right navigates Gear tab cursor across 3x3 grid");
    {
        // All 26 Collect slots: Sword+GreatSpin, Bracelet EventFlag(250),
        // Flippers/SmoothGem shared, Stamina Scroll, Charm/Courage shared,
        // 7 Sages, always-visible Heart Pieces, and Master Ore remaining math.
        AlbwGuestSnapshot s = MakeDefaultAlbwGuestSnapshot();
        s.PlayerValid = true;
        Require(AlbwResolveCollectSlot(s, 1).Visible && AlbwResolveCollectSlot(s, 19).Visible &&
                    AlbwResolveCollectSlot(s, 20).Visible && !AlbwResolveCollectSlot(s, 0).Visible,
                "Tunic, Heart Pieces, and Rupees are always visible on the 26-slot Collect board");
        s.Inventory[AlbwInv::kSword] = 4U;
        s.Inventory[AlbwInv::kGreatSpin] = 3U;
        s.Inventory[AlbwInv::kBracelet] = 1U;
        s.BraceletActive = false;
        s.Inventory[AlbwInv::kSmoothGem] = 1U;
        s.Inventory[AlbwInv::kStaminaScroll] = 1U;
        s.Inventory[AlbwInv::kCharm] = 1U;
        s.SageMask = (1U << 0U) | (1U << 3U); // Gulley + Impa
        s.Inventory[AlbwInv::kOreFirst] = 1U;
        s.Inventory[AlbwInv::kOreFirst + 1U] = 1U;
        s.Inventory[AlbwInv::kOreFirst + 2U] = 1U;
        s.MasterOreSeen = true;
        const auto sword = AlbwResolveCollectSlot(s, 0);
        const auto brac0 = AlbwResolveCollectSlot(s, 3);
        const auto gem = AlbwResolveCollectSlot(s, 6);
        const auto scroll = AlbwResolveCollectSlot(s, 8);
        const auto charm = AlbwResolveCollectSlot(s, 11);
        const auto gulley = AlbwResolveCollectSlot(s, 12);
        const auto impa = AlbwResolveCollectSlot(s, 15);
        const auto oren = AlbwResolveCollectSlot(s, 13);
        const auto ore = AlbwResolveCollectSlot(s, 25);
        Require(sword.ShowGreatSpinBadge && sword.FallbackName == "Master Sword Lv2",
                "Sword slot shows Great Spin Attack badge when inv[44] >= 3");
        Require(brac0.Visible && brac0.Icon == "CIS_Udewa_00" && brac0.DescLabel == "cl_instruction_emptyBracelet",
                "Unawakened bracelet uses EventFlag(250) == false");
        s.BraceletActive = true;
        const auto brac1 = AlbwResolveCollectSlot(s, 3);
        Require(brac1.Icon == "CIS_Udewa_01" && brac1.DescLabel == "cl_instruction_bracelet",
                "Awakened bracelet switches on EventFlag(250)");
        Require(gem.Visible && gem.FallbackName == "Smooth Gem", "Shared slot 6 shows Smooth Gem first");
        s.Inventory[AlbwInv::kFlippers] = 1U;
        Require(AlbwResolveCollectSlot(s, 6).FallbackName == "Zora's Flippers",
                "Shared slot 6 upgrades to Zora's Flippers");
        Require(scroll.Visible && scroll.Icon == "CIS_Torisetsu_00", "Stamina Scroll appears in slot 8");
        Require(charm.Visible && charm.FallbackName == "Zelda's Charm", "Shared slot 11 shows Zelda's Charm");
        s.Inventory[AlbwInv::kPendantCourage] = 1U;
        Require(AlbwResolveCollectSlot(s, 11).FallbackName == "Pendant of Courage",
                "Shared slot 11 upgrades to Pendant of Courage");
        Require(gulley.Visible && gulley.DetailIcon == "CIS_KaigaKajiya_01" &&
                    impa.Visible && !oren.Visible,
                "Sage portraits follow SageMask and supply tall detail portraits");
        Require(ore.Visible && ore.CounterValue == 1U, "3 found ores minus 2 spent on Lv2 leaves 1 held");
        s.Inventory[AlbwInv::kSword] = 5U;
        s.Inventory[AlbwInv::kOreFirst + 3U] = 1U;
        Require(AlbwMasterOreHeld(s) == 0U, "4 found ores minus 4 spent on Lv3 leaves 0 held");

        // Spatial 2D D-pad moves cleanly Down through the 3x3 Gear Grid.
        shared.Menu.GearCursor = 0;
        in.Held = in.Repeated = B::Down;
        (void)AlbwMenuHandleInput(shared, in);
        Require(shared.Menu.GearCursor == 3, "Down moves one row in the 3x3 Gear grid");
    }
}

void TestNativeMenuPauseHold() {
    // BotW split: + opens Paused Menu (HoldsGuest=true) with Items/Gear/System;
    // - opens live unpaused Full Map (HoldsGuest=false); System triggers
    // Continue, Starboard Settings, and native Return to Title.
    namespace B = StarboardCtr::TitleOverlayButton;
    AlbwMenuShared shared{};
    shared.Snapshot.PlayerValid = true;
    shared.Snapshot.World = 0;
    StarboardCtr::TitleOverlayInput in{};
    in.Seconds = 1.0;
    in.Pressed = in.Held = B::Plus;
    auto r = AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Open && shared.Menu.Tab == AlbwMenuTab::Items && !r.HoldsGuest &&
                shared.WantWorldPause && (r.SwallowButtons & B::Plus) != 0U,
            "+ opens the paused Items menu with native world pause + 40% BGM ducking");
    // + again closes the paused menu and resumes the game.
    in.Seconds = 1.2;
    in.Pressed = in.Held = B::Plus;
    r = AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open && !r.HoldsGuest && !shared.WantWorldPause,
            "+ closes the paused menu and resumes gameplay");

    // Reopen with +, switch to System, test Continue / Settings / Return to Title.
    in.Seconds = 2.0;
    in.Pressed = in.Held = B::Plus;
    (void)AlbwMenuHandleInput(shared, in);
    in.Seconds = 2.1;
    in.Pressed = in.Held = B::L; // Items -> System
    r = AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Tab == AlbwMenuTab::System && !r.HoldsGuest && shared.WantWorldPause,
            "L from Items reaches System tab");
    in.Seconds = 2.2;
    in.Pressed = in.Held = B::Down;
    in.Repeated = B::Down;
    (void)AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.SystemCursor == 1, "Down highlights Settings on System tab");
    in.Repeated = 0U;
    in.Seconds = 2.3;
    in.Pressed = in.Held = B::A;
    r = AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Open && shared.Menu.ClosingToSettings && !r.HoldsGuest &&
                r.NativeWorldPauseActive && r.OpenSettingsMenu && shared.WantWorldPause,
            "Selecting Settings keeps native world-pause BGM active through handoff and requests Starboard Settings");
    // Next frame: Starboard Settings takes focus (input.Blocked = true, SettingsMenuOpen = true) ->
    // native menu closes cleanly while keeping WantWorldPause + NativeWorldPauseActive live so BGM keeps playing!
    in.Seconds = 2.32;
    in.Pressed = in.Held = 0U;
    in.Blocked = true;
    in.SettingsMenuOpen = true;
    r = AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open && !shared.Menu.ClosingToSettings && !r.HoldsGuest &&
                r.NativeWorldPauseActive && shared.WantWorldPause,
            "Native menu closes cleanly once Starboard Settings opens while keeping ducked BGM playing");
    in.Blocked = false;
    in.SettingsMenuOpen = false;
    r = AlbwMenuHandleInput(shared, in);
    Require(!shared.WantWorldPause && !r.NativeWorldPauseActive,
            "Closing Starboard Settings releases native world pause and unducks BGM");

    // Gear tab cursor graph: all 26 slots (including all 3 inner Pendants 9..11) must be reachable.
    {
        std::array<bool, kAlbwCollectSlotCount> seen{};
        std::vector<int> q{0};
        seen[0] = true;
        const std::array<uint32_t, 4> dirs{B::Left, B::Right, B::Up, B::Down};
        for (size_t qi = 0U; qi < q.size(); ++qi) {
            for (uint32_t d : dirs) {
                const int nxt = AlbwMoveCollectCursor(q[qi], d);
                if (!seen[static_cast<size_t>(nxt)]) {
                    seen[static_cast<size_t>(nxt)] = true;
                    q.push_back(nxt);
                }
            }
        }
        Require(seen[9] && seen[10] && seen[11] && q.size() == static_cast<size_t>(kAlbwCollectSlotCount),
                "All 26 Gear tab slots including the 3 inner Pendant circles must be reachable");
    }

    // B on Full Map closes immediately when PinMenuOpen is false (even if LowerPopupActive is stale),
    // and suppresses LowerPopupTransform whenever PinMenuOpen is false.
    {
        AlbwMenuShared mapClose{};
        mapClose.Snapshot.PlayerValid = true;
        mapClose.Snapshot.World = 0;
        mapClose.Snapshot.PinMenuOpen = false;
        StarboardCtr::TitleOverlayInput mi{};
        mi.Seconds = 1.0;
        mi.LowerHudPresent = true;
        mi.Pressed = mi.Held = B::Minus;
        auto mr = AlbwMenuHandleInput(mapClose, mi);
        Require(mapClose.Menu.Open && mapClose.Menu.Tab == AlbwMenuTab::Map && mr.SuppressLowerPopupTransform,
                "Full Map opens and suppresses LowerPopupTransform when PinMenuOpen is false");
        mi.Seconds = 1.1;
        mi.LowerPopupActive = true;
        mi.Pressed = mi.Held = B::B;
        mr = AlbwMenuHandleInput(mapClose, mi);
        Require(!mapClose.Menu.Open, "B closes Full Map cleanly when PinMenuOpen is false");
    }

    // Return to Title keeps the native System menu visually up for 1-2 frames
    // while queuing OpenQuitConfirm (zero 3DS pause-menu glimpse).
    in.Seconds = 3.0;
    in.Pressed = in.Held = B::Plus;
    (void)AlbwMenuHandleInput(shared, in);
    shared.Menu.Tab = AlbwMenuTab::System;
    shared.Menu.SystemCursor = 2;
    in.Seconds = 3.1;
    in.Pressed = in.Held = B::A;
    r = AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Open && shared.Menu.ClosingToQuitConfirm && !r.HoldsGuest && !r.GuestTouch &&
                shared.Action.Pending && shared.Action.Kind == AlbwMenuActionKind::OpenQuitConfirm,
            "Return to Title holds System menu while queuing direct guest OpenQuitConfirm action");
    shared.Snapshot.QuitCautionActive = true;
    in.Pressed = in.Held = 0U;
    for (int qf = 0; qf < 3; ++qf) {
        in.Seconds = 3.13 + qf * 0.02;
        (void)AlbwMenuHandleInput(shared, in);
    }
    Require(!shared.Menu.Open && !shared.Menu.ClosingToQuitConfirm,
            "System menu closes cleanly after 2-frame zero-glimpse hold once QuitCautionActive becomes true");
    shared.Snapshot.QuitCautionActive = false;
    shared.Action = {};

    // - from paused menu switches to live Full Map (HoldsGuest=false); + switches back.
    AlbwMenuShared flip{};
    flip.Snapshot.PlayerValid = true;
    flip.Snapshot.World = 0;
    in = {};
    in.Seconds = 5.0;
    in.Pressed = in.Held = B::Plus;
    r = AlbwMenuHandleInput(flip, in);
    Require(flip.Menu.Tab == AlbwMenuTab::Items && !r.HoldsGuest && flip.WantWorldPause,
            "+ opens paused Items with world pause");
    in.Seconds = 5.1;
    in.Pressed = in.Held = B::Minus;
    r = AlbwMenuHandleInput(flip, in);
    Require(flip.Menu.Open && flip.Menu.Tab == AlbwMenuTab::Map && !r.HoldsGuest && !flip.WantWorldPause,
            "- flips from paused menu to live unpaused Full Map");
    in.Seconds = 5.2;
    in.Pressed = in.Held = B::Plus;
    r = AlbwMenuHandleInput(flip, in);
    Require(flip.Menu.Open && flip.Menu.Tab == AlbwMenuTab::Items && !r.HoldsGuest && flip.WantWorldPause,
            "+ flips from Full Map back to paused Items menu");
}

// The game's map as the runtime's draw probes report it: the picture, its
// zoom, the pins and the cross, and where those land on the round minimap.
void TestNativeMenuMapMarks() {
    using Input = StarboardCtr::TitleOverlayInput;
    const auto profile = SelectProfile(0x00040000000EC400ULL);
    Require(profile.LowerDrawProbeCount == 5U &&
                profile.LowerDrawProbes[kAlbwProbeLowerShade].AcceptsTexture(8U, 8U) &&
                profile.LowerDrawProbes[kAlbwProbeLowerShade].AcceptsTexture(0U, 0U) &&
                profile.LowerDrawProbes[kAlbwProbeLowerShade].AcceptsSize(320.0F, 240.0F) &&
                !profile.LowerDrawProbes[kAlbwProbeMapPicture].AcceptsSize(320.0F, 240.0F) &&
                profile.LowerDrawProbes[kAlbwProbeMapPicture].AcceptsSize(256.0F, 256.0F) &&
                profile.LowerDrawProbes[kAlbwProbeMapPicture].AcceptsSize(512.0F, 512.0F) &&
                !profile.LowerDrawProbes[kAlbwProbeMapPicture].AcceptsSize(220.0F, 12.0F) &&
                profile.LowerDrawProbes[kAlbwProbeMapPin].AcceptsTexture(32U, 16U) &&
                profile.LowerDrawProbes[kAlbwProbeMapPin].AcceptsSize(16.0F, 32.0F) &&
                profile.LowerDrawProbes[kAlbwProbeMapObjective].AcceptsTexture(16U, 16U) &&
                profile.LowerDrawProbes[kAlbwProbeMapObjective].AcceptsSize(12.8F, 12.8F) &&
                profile.LowerDrawProbes[kAlbwProbeMapObjective].AcceptsSize(15.9F, 15.9F) &&
                !profile.LowerDrawProbes[kAlbwProbeMapObjective].AcceptsSize(28.8F, 28.8F) &&
                profile.LowerDrawProbes[4].AcceptsTexture(64U, 32U) &&
                profile.LowerDrawProbes[4].AcceptsSize(35.2F, 70.4F) &&
                profile.PopupTransform.AnchorProbeIndex == 4,
            "The profile asks for the map picture, pins, the cross, the shade, and the enlarged pin anchor");

    Input in{};
    AlbwMapView view = AlbwReadMapView(in);
    Require(!view.Zoomed() && view.MarkCount == 0U && view.Left == kAlbwMapPictureLeft && view.Zoom() == 1.0F,
            "With nothing reported the map is the zoomed-out picture without marks");

    // As seen live: the zoomed-out picture, one pin dropped on the player,
    // the cross to the east, and a 16 px icon that is no mark.
    in.LowerMarks[0] = {kAlbwProbeMapPin, 144.0F, 119.0F, 160.0F, 151.0F};
    in.LowerMarks[1] = {kAlbwProbeMapPicture, 17.0F, -24.0F, 273.0F, 232.0F};
    in.LowerMarks[2] = {kAlbwProbeMapObjective, 218.6F, 82.6F, 231.4F, 95.4F};
    in.LowerMarks[3] = {kAlbwProbeMapPin, 400.0F, 119.0F, 416.0F, 151.0F};
    // The player's own 16 px icon, the end of a button under the scroll that
    // is drawn with a pin-sized sprite, and the cross at its largest.
    in.LowerMarks[4] = {kAlbwProbeMapObjective, 145.0F, 131.0F, 161.0F, 147.0F};
    in.LowerMarks[5] = {kAlbwProbeMapPin, 160.0F, 211.0F, 176.0F, 243.0F};
    in.LowerMarkCount = 6U;
    const auto hyrule = AlbwMapPlacementFor(0);
    view = AlbwReadMapView(in, hyrule, 12.0F, 50.5F);
    {
        // A full-size 16x16 sprite only stays an Objective if it matches an
        // already-pulsing Objective; static 16x16 village icons never create one.
        Input swollen = in;
        swollen.LowerMarks[2] = {kAlbwProbeMapObjective, 217.0F, 81.0F, 233.0F, 97.0F};
        const AlbwMapView unconfirmed = AlbwReadMapView(swollen, hyrule, 12.0F, 50.5F);
        Require(unconfirmed.MarkCount == 1U, "Unconfirmed static 16x16 icon never creates a phantom Objective X");
        const AlbwMapPoint knownObj{true, 225.0F - 145.0F, 89.0F - 104.0F};
        const AlbwMapView swollenView = AlbwReadMapView(swollen, hyrule, 12.0F, 50.5F, knownObj);
        Require(swollenView.MarkCount == 2U && swollenView.Marks[1].Kind == AlbwMapMarkKind::Objective &&
                    ApproxEqual(swollenView.Marks[1].X, 225.0F - 145.0F),
                "An already-confirmed cross stays an Objective when it swells to 16px");
    }
    Require(!view.Zoomed() && view.MarkCount == 2U && view.Marks[0].Kind == AlbwMapMarkKind::Pin &&
                ApproxEqual(view.Marks[0].X, 152.0F - 145.0F) && ApproxEqual(view.Marks[0].Y, 139.0F - 104.0F) &&
                view.Marks[1].Kind == AlbwMapMarkKind::Objective &&
                ApproxEqual(view.Marks[1].X, 225.0F - 145.0F) && ApproxEqual(view.Marks[1].Y, 89.0F - 104.0F),
            "Pins are read at the place they mark and the cross at its middle; the player's icon, a button's end "
            "and sprites off the map are no marks");

    // The minimap around Link's house: the pin on the player is inside the
    // circle and left to the game's own picture; the cross to the north-east
    // is past the rim and held on it, in its direction.
    const auto source = AlbwMinimapSourceFor(hyrule, 12.0F, 50.5F, 42.0F, view);
    const AlbwMinimapMark pin = AlbwPlaceMinimapMark(view, source, view.Marks[0]);
    const AlbwMinimapMark cross = AlbwPlaceMinimapMark(view, source, view.Marks[1]);
    Require(!pin.OnEdge && std::hypot(pin.X, pin.Y) < 0.2F, "A pin under the player is inside the minimap");
    Require(cross.OnEdge && cross.X > 0.0F && cross.Y < 0.0F &&
                ApproxEqual(std::hypot(cross.X, cross.Y), kAlbwMinimapEdgeRing),
            "A mark the circle would cut off sits on the rim towards it");

    AlbwMenuShared shared;
    shared.Snapshot.PlayerValid = true;
    shared.Snapshot.World = 0;
    shared.Snapshot.PosX = 12.0F;
    shared.Snapshot.PosZ = 50.5F;
    (void)AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.MapView.MarkCount == 2U, "The menu keeps what the game's map shows each frame");
    RecordingCanvas canvas;
    detail::DrawMinimap(canvas, shared);
    const size_t plainDiscs = [] {
        AlbwMenuShared plain;
        plain.Snapshot.PlayerValid = true;
        plain.Snapshot.World = 0;
        plain.Snapshot.PosX = 12.0F;
        plain.Snapshot.PosZ = 50.5F;
        RecordingCanvas plainCanvas;
        detail::DrawMinimap(plainCanvas, plain);
        Require(plainCanvas.Triangles == 0, "A minimap without marks draws none");
        return plainCanvas.Discs.size();
    }();
    Require(canvas.Regions.size() == 1U && canvas.Discs.size() == plainDiscs &&
                (canvas.Images >= 1 || canvas.Triangles >= 8),
            "The zoomed-out cross past the rim draws a bare authentic red X directly on the rim with no backing circle");
    {
        // A cross the rim only begins to cut: the lens is exactly over it,
        // at the minimap's own scale, so nothing is seen twice.
        const AlbwMinimapSource around{100.0F, 60.0F, 184.0F, 144.0F};
        AlbwMapView near;
        near.Marks[0] = {34.0F, 0.0F, AlbwMapMarkKind::Objective};
        near.MarkCount = 1U;
        const float markX = near.CentreX() + 34.0F;
        const AlbwMinimapSource centred{markX - 34.0F - 42.0F, near.CentreY() - 42.0F, markX - 34.0F + 42.0F,
                                        near.CentreY() + 42.0F};
        (void)around;
        const detail::AlbwMinimapLens lens = detail::AlbwMinimapLensFor(near, centred, near.Marks[0]);
        Require(lens.Shown && ApproxEqual(lens.X, 34.0F / 42.0F) && ApproxEqual(lens.Y, 0.0F) &&
                    ApproxEqual(lens.Radius, detail::kAlbwMinimapLensHalf / 42.0F) && lens.Edge > 0.0F && lens.Edge < 0.2F,
                "A cross the rim begins to cut gets its lens exactly over itself");
        near.Marks[0].X = 20.0F;
        Require(!detail::AlbwMinimapLensFor(near, centred, near.Marks[0]).Shown,
                "A cross whole on the minimap needs no lens");
        near.Marks[0].X = 200.0F;
        const detail::AlbwMinimapLens far = detail::AlbwMinimapLensFor(near, centred, near.Marks[0]);
        Require(far.Shown && ApproxEqual(far.X, 1.0F) && ApproxEqual(far.Edge, 1.0F),
                "A cross far away is held on the rim");
        near.Marks[0].Kind = AlbwMapMarkKind::Pin;
        Require(!detail::AlbwMinimapLensFor(near, centred, near.Marks[0]).Shown, "Pins get no lens");
    }
    // A second pin far to the west gets its red head on the rim.
    in.LowerMarks[3] = {kAlbwProbeMapPin, 60.0F, 119.0F, 76.0F, 151.0F};
    (void)AlbwMenuHandleInput(shared, in);
    RecordingCanvas withPin;
    detail::DrawMinimap(withPin, shared);
    Require(withPin.Discs.size() == plainDiscs + 4U && withPin.Regions.size() == 1U,
            "A pin past the rim is drawn as a pin head on it alongside the bare objective X");
    {
        const auto& head = withPin.Discs[plainDiscs];
        const auto& region = withPin.Regions[0];
        const float cx = region.Target.X + region.Target.W * 0.5F;
        const float cy = region.Target.Y + region.Target.H * 0.5F;
        Require(head.X < cx && std::fabs(std::hypot(head.X - cx, head.Y - cy) -
                                          kAlbwMinimapEdgeRing * region.Target.W * 0.5F) < 1.5F,
                "The pin head is on the rim, west of the middle");
    }
    {
        // At the western edge of the map the minimap clamps strictly inside the
        // At the map's edge/corner Link stays centred in the circular aperture
        // while FillMinimapOutOfBoundsMask renders a clean parchment backdrop.
        AlbwMenuShared edge;
        edge.Snapshot.PlayerValid = true;
        edge.Snapshot.World = 0;
        edge.Snapshot.PosX = (static_cast<float>(hyrule.Left) - hyrule.OriginX) / hyrule.Scale;
        edge.Snapshot.PosZ = 0.0F;
        RecordingCanvas edgeCanvas;
        detail::DrawMinimap(edgeCanvas, edge);
        const auto& region = edgeCanvas.Regions[0];
        Require(ApproxEqual(0.5F * (region.SourceLeft + region.SourceRight), static_cast<float>(hyrule.Left)) &&
                    region.SourceLeft < static_cast<float>(hyrule.Left) && region.Valid() &&
                    edgeCanvas.Triangles > 0,
                "At the map's edge the minimap stays centred on Link and masks out-of-bounds cleanly");
    }
    // A dungeon's map is not placed: no marks there.
    shared.Snapshot.World = kAlbwFirstDungeonWorld;
    RecordingCanvas dungeon;
    detail::DrawMinimap(dungeon, shared);
    Require(dungeon.Triangles == 0 && dungeon.Discs.size() == plainDiscs, "A dungeon minimap carries no marks");

    // Zoomed in (as seen live: the 512 px picture at -134, -248, Link in the
    // middle of the window): the minimap reads the same stretch of world from
    // twice the pixels and stays inside the scroll's window.
    Input zoomed{};
    zoomed.LowerMarks[0] = {kAlbwProbeMapPicture, -134.0F, -248.0F, 378.0F, 264.0F};
    zoomed.LowerMarkCount = 1U;
    const AlbwMapView zoomedView = AlbwReadMapView(zoomed, hyrule, 12.0F, 50.5F);
    Require(zoomedView.Zoomed() && ApproxEqual(zoomedView.Zoom(), 64.0F / 23.0F) &&
                std::fabs(zoomedView.X(hyrule.OriginX + 12.0F * hyrule.Scale) - 145.0F) < 1.5F &&
                std::fabs(zoomedView.Y(hyrule.OriginY + 50.5F * hyrule.Scale) - 104.0F) < 1.5F,
            "A 512 px picture is the zoomed-in map, and the player lands where the game drew them");
    // A pin read off the zoomed-in map is the same place as on the other.
    zoomed.LowerMarks[1] = {kAlbwProbeMapPin, zoomedView.X(152.0F) - 8.0F, zoomedView.Y(139.0F) - 20.0F,
                            zoomedView.X(152.0F) + 8.0F, zoomedView.Y(139.0F) + 12.0F};
    // Seen live on the zoomed-in map: the ends of the two buttons under the
    // scroll and the player's icon, none of which is a mark.
    zoomed.LowerMarks[2] = {kAlbwProbeMapPin, 0.0F, 211.0F, 16.0F, 243.0F};
    zoomed.LowerMarks[3] = {kAlbwProbeMapPin, 160.0F, 211.0F, 176.0F, 243.0F};
    zoomed.LowerMarks[4] = {kAlbwProbeMapObjective, 137.0F, 96.0F, 153.0F, 112.0F};
    zoomed.LowerMarks[5] = {kAlbwProbeMapObjective, 41.0F, 96.0F, 57.0F, 112.0F};
    zoomed.LowerMarkCount = 6U;
    const AlbwMapView zoomedPins = AlbwReadMapView(zoomed, hyrule, 12.0F, 50.5F);
    Require(zoomedPins.MarkCount == 1U && std::fabs(zoomedPins.Marks[0].X - 7.0F) < 0.1F &&
                std::fabs(zoomedPins.Marks[0].Y - 35.0F) < 0.1F,
            "A pin on the zoomed-in map is read as the same place");
    const auto zoomedSource = AlbwMinimapSourceFor(hyrule, 12.0F, 50.5F, 42.0F, zoomedView);
    const float zoomedCx = 0.5F * static_cast<float>(zoomedSource.Left + zoomedSource.Right);
    const float zoomedCy = 0.5F * static_cast<float>(zoomedSource.Top + zoomedSource.Bottom);
    Require(ApproxEqual(zoomedSource.Right - zoomedSource.Left, 84.0F * kAlbwMinimapZoomedSpan) &&
                ApproxEqual(zoomedSource.Bottom - zoomedSource.Top, zoomedSource.Right - zoomedSource.Left) &&
                std::fabs(zoomedCx - zoomedView.X(hyrule.OriginX + 12.0F * hyrule.Scale)) <= 0.01F &&
                std::fabs(zoomedCy - zoomedView.Y(hyrule.OriginY + 50.5F * hyrule.Scale)) <= 0.01F,
            "Zoomed in, the minimap takes a little more of the map, centred on the player");
    shared.Snapshot.World = 0;
    (void)AlbwMenuHandleInput(shared, zoomed);
    AlbwMenuState placed = shared.Menu;
    AlbwPlaceMapCursor(placed, shared.Snapshot);
    Require(std::fabs(placed.MapCursorX - 145.0F) <= 5.0F && std::fabs(placed.MapCursorY - 104.0F) <= 5.0F,
            "The pointer starts on the player on the zoomed-in map too");
}

void TestNativeMenuMapPointer() {
    namespace B = StarboardCtr::TitleOverlayButton;
    AlbwMenuShared shared{};
    shared.Snapshot.PlayerValid = true;
    shared.Snapshot.World = 0;
    shared.Snapshot.PosX = 12.0F;
    shared.Snapshot.PosZ = 50.5F;
    StarboardCtr::TitleOverlayInput in{};
    in.Seconds = 1.0;
    in.Pressed = in.Held = B::Minus;
    auto r = AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Open && shared.Menu.Tab == AlbwMenuTab::Map && !r.HoldsGuest && !r.GuestTouch &&
                r.SwallowSticks && r.SwallowPointer && !r.ToggleLowerScreen,
            "- opens the Map tab: the game goes on and nothing touches its map");
    Require(shared.Menu.OpenFromMinimap, "With the minimap on screen the map grows out of it");
    const auto expectedPlacement = AlbwMapPlacementFor(0);
    Require(std::fabs(shared.Menu.MapCursorX - (expectedPlacement.OriginX + 12.0F * expectedPlacement.Scale)) < 0.5F &&
                std::fabs(shared.Menu.MapCursorY - (expectedPlacement.OriginY + 50.5F * expectedPlacement.Scale)) < 0.5F,
            "The pointer starts on the player");

    // The stick and the D-pad move the pointer; looking leaves the game held.
    in.Pressed = in.Held = 0U;
    in.Seconds = 1.04;
    in.StickX = 1.0F;
    float before = shared.Menu.MapCursorX;
    r = AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.MapCursorX > before + 5.0F && shared.Menu.MapCursorX < before + 7.0F && !r.HoldsGuest &&
                !r.GuestTouch,
            "The stick moves the pointer and never reaches the game");
    in.StickX = 0.0F;
    in.StickY = 1.0F;
    in.Seconds = 1.08;
    before = shared.Menu.MapCursorY;
    (void)AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.MapCursorY < before - 5.0F, "Up on the stick is up on the map");
    in.StickY = 0.0F;
    in.Held = B::Left;
    in.Seconds = 1.12;
    before = shared.Menu.MapCursorX;
    (void)AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.MapCursorX < before - 3.0F && shared.Menu.MapCursorX > before - 4.5F,
            "The D-pad moves it at a steady pace");
    for (int i = 0; i < 200; ++i) {
        in.Seconds += 0.05;
        (void)AlbwMenuHandleInput(shared, in);
    }
    Require(shared.Menu.MapCursorX == static_cast<float>(kAlbwMapScrollLeft), "The pointer stays on the map scroll");

    // A is a finger under the pointer; from then on the game runs.
    shared.Menu.MapCursorX = 150.0F;
    shared.Menu.MapCursorY = 100.0F;
    in.Held = in.Pressed = B::A;
    in.Seconds += 0.02;
    r = AlbwMenuHandleInput(shared, in);
    Require(r.GuestTouch && r.GuestTouchX == 150U && r.GuestTouchY == 100U && !r.HoldsGuest &&
                (r.SwallowButtons & B::A) != 0U && r.SwallowSticks && shared.Menu.MapLive && shared.Menu.MapTouching,
            "A touches the game's map under the pointer and the game runs to see it");
    in.Held = in.Pressed = 0U;
    in.Seconds += 0.02;
    r = AlbwMenuHandleInput(shared, in);
    Require(!r.GuestTouch && !r.HoldsGuest && !shared.Menu.MapTouching,
            "Letting go ends the touch at once; the game keeps running under its map");

    // X queues a direct guest PlacePinAt action at MapCursor (zero timed drag touches).
    shared.Serial = 100U;
    shared.Action = {};
    in.Held = in.Pressed = B::X;
    in.Seconds += 0.02;
    r = AlbwMenuHandleInput(shared, in);
    Require(!r.GuestTouch && shared.Action.Pending && shared.Action.Kind == AlbwMenuActionKind::PlacePinAt &&
                ApproxEqual(shared.Action.ScreenX, 150.0F) && ApproxEqual(shared.Action.ScreenY, 100.0F),
            "X queues direct guest PlacePinAt dead-centre on MapCursor with zero synthetic touch");
    shared.Action = {};
    in.Held = in.Pressed = 0U;

    // ZR queues direct guest ZoomInAt centred on MapCursor; ZL/ZR when zoomed
    // queues direct guest ZoomOut (zero synthetic double-tap or magnifier touch).
    shared.Menu.MapCursorX = 172.0F;
    shared.Menu.MapCursorY = 94.0F;
    shared.Menu.MapView.Size = kAlbwMapPictureSize;
    shared.Serial = 200U;
    in.Held = in.Pressed = B::ZR;
    in.Seconds += 0.02;
    r = AlbwMenuHandleInput(shared, in);
    Require(!r.GuestTouch && shared.Action.Pending && shared.Action.Kind == AlbwMenuActionKind::ZoomInAt &&
                ApproxEqual(shared.Action.ScreenX, 172.0F) && ApproxEqual(shared.Action.ScreenY, 94.0F) &&
                shared.Menu.Tab == AlbwMenuTab::Map,
            "ZR queues direct guest ZoomInAt centred on MapCursor");
    shared.Action = {};
    in.LowerMarks[0] = {kAlbwProbeMapPicture, -134.0F, -248.0F, 378.0F, 264.0F};
    in.LowerMarkCount = 1U;
    shared.Serial = 210U;
    in.Held = in.Pressed = B::ZL;
    in.Seconds += 0.02;
    r = AlbwMenuHandleInput(shared, in);
    Require(!r.GuestTouch && shared.Action.Pending && shared.Action.Kind == AlbwMenuActionKind::ZoomOut &&
                shared.Menu.Tab == AlbwMenuTab::Map,
            "ZL while zoomed in queues direct guest ZoomOut");
    shared.Action = {};
    in.LowerMarkCount = 0U;
    in.Held = in.Pressed = 0U;
    shared.Serial = 214U;
    in.Seconds += 0.02;
    (void)AlbwMenuHandleInput(shared, in);

    // A finger on the picture is a finger on the game's map there.
    const AlbwMenuLayout layout = AlbwComputeMenuLayout(1280.0F, 720.0F, 0);
    Require(layout.MapRect.W > 400.0F && layout.MapRect.H > 300.0F &&
                layout.MapRect.X >= layout.Body.X && layout.MapRect.X + layout.MapRect.W <= layout.Body.X + layout.Body.W,
            "The map scroll sits inside the menu's body");
    in = {};
    in.Seconds = 30.0;
    (void)AlbwMenuHandleInput(shared, in);
    in.PointerDown = true;
    in.PointerX = (layout.MapRect.X + layout.MapRect.W * 0.5F) / 1280.0F;
    in.PointerY = (layout.MapRect.Y + layout.MapRect.H * 0.5F) / 720.0F;
    in.Seconds = 30.02;
    r = AlbwMenuHandleInput(shared, in);
    Require(r.GuestTouch && r.GuestTouchX == 125U && r.GuestTouchY == 104U && shared.Menu.MapFinger,
            "A finger in the middle of the picture touches the middle of the scroll");
    in.PointerX = 0.99F;
    in.Seconds = 30.04;
    r = AlbwMenuHandleInput(shared, in);
    Require(r.GuestTouch && r.GuestTouchX == 249U, "A finger that slides off stays on the scroll's edge");
    in.PointerDown = false;
    in.Seconds = 30.06;
    r = AlbwMenuHandleInput(shared, in);
    Require(!r.GuestTouch && !shared.Menu.MapFinger, "Lifting the finger ends the touch");
    in.PointerDown = true;
    in.PointerX = 0.02F;
    in.PointerY = 0.5F;
    in.Seconds = 30.08;
    r = AlbwMenuHandleInput(shared, in);
    Require(!r.GuestTouch && r.SwallowPointer, "A finger beside the picture touches nothing in the game");
    in.PointerDown = false;
    in.Seconds = 30.10;
    (void)AlbwMenuHandleInput(shared, in);

    // A finger on the top-right Menu pill flips to paused Items; Close pill closes.
    in.PointerDown = true;
    in.PointerX = (layout.SwitchPill.X + layout.SwitchPill.W * 0.5F) / 1280.0F;
    in.PointerY = (layout.SwitchPill.Y + layout.SwitchPill.H * 0.5F) / 720.0F;
    in.Seconds = 30.12;
    r = AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Tab == AlbwMenuTab::Items && !shared.Menu.MapLive && !r.HoldsGuest &&
                shared.WantWorldPause && !r.GuestTouch,
            "Tapping Menu pill flips from live Full Map to paused Items");
    in.PointerDown = false;
    in.Seconds = 30.14;
    (void)AlbwMenuHandleInput(shared, in);
    in.PointerDown = true;
    // The Map page has no bottom ochre Close bar and maximizes MapRect height
    // (>570px at 720p while keeping TV-safe margins clear of the bottom-left FPS pill).
    const AlbwMenuLayout itemsLayout = AlbwComputeMenuLayout(1280.0F, 720.0F, 0, AlbwMenuTab::Items);
    Require(!layout.Footer.Valid() && layout.MapRect.H >= 570.0F &&
                layout.MapRect.H > itemsLayout.Body.H + 40.0F && itemsLayout.Footer.Valid() &&
                layout.ClosePill.Valid(),
            "Map page maximizes map height with no bottom Close bar; paused pages have compact footer");
    in.PointerX = (itemsLayout.ClosePill.X + itemsLayout.ClosePill.W * 0.5F) / 1280.0F;
    in.PointerY = (itemsLayout.ClosePill.Y + itemsLayout.ClosePill.H * 0.5F) / 720.0F;
    in.Seconds = 30.16;
    r = AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open, "Tapping the Close pill closes the menu");

    // In a dungeon there is no magnifier or pin holder to press.
    AlbwMenuShared dungeon{};
    dungeon.Snapshot.PlayerValid = true;
    dungeon.Snapshot.World = 9;
    in = {};
    in.Seconds = 40.0;
    in.Pressed = in.Held = B::Minus;
    (void)AlbwMenuHandleInput(dungeon, in);
    Require(dungeon.Menu.Open && dungeon.Menu.Tab == AlbwMenuTab::Map, "The Map tab opens in a dungeon");
    in.Pressed = in.Held = B::X;
    in.Seconds = 40.1;
    r = AlbwMenuHandleInput(dungeon, in);
    Require(!r.GuestTouch && !r.HoldsGuest, "X presses nothing on a dungeon's map");
    in.Pressed = in.Held = B::ZR;
    in.Seconds = 40.2;
    r = AlbwMenuHandleInput(dungeon, in);
    Require(!r.GuestTouch && !r.HoldsGuest, "and neither does ZR");
    in.Pressed = in.Held = B::A;
    in.Seconds = 40.3;
    r = AlbwMenuHandleInput(dungeon, in);
    Require(r.GuestTouch && !r.HoldsGuest, "A still touches what is under the pointer (the floor buttons)");

    // The game moving on by itself (a journey, someone talking) closes the menu.
    dungeon.Snapshot.EventActive = true;
    in.Pressed = in.Held = 0U;
    in.Seconds = 40.4;
    r = AlbwMenuHandleInput(dungeon, in);
    Require(!dungeon.Menu.Open && !r.HoldsGuest && !dungeon.Menu.MapLive,
            "When the game goes on by itself the menu steps aside");

    // L / R stay on the dedicated Full Map (only + switches to Paused Menu).
    AlbwMenuShared paged{};
    paged.Snapshot.PlayerValid = true;
    in = {};
    in.Seconds = 50.0;
    in.Pressed = in.Held = B::Minus;
    (void)AlbwMenuHandleInput(paged, in);
    in.Pressed = in.Held = B::A;
    in.Seconds = 50.1;
    r = AlbwMenuHandleInput(paged, in);
    Require(paged.Menu.MapLive && !r.HoldsGuest, "The map is live after a touch");
    in.Pressed = in.Held = B::R;
    in.Seconds = 50.2;
    r = AlbwMenuHandleInput(paged, in);
    Require(paged.Menu.Tab == AlbwMenuTab::Map && !r.HoldsGuest,
            "R on the dedicated Full Map does not unexpectedly switch to paused Items");
    in.Pressed = in.Held = B::Plus;
    in.Seconds = 50.3;
    r = AlbwMenuHandleInput(paged, in);
    Require(paged.Menu.Tab == AlbwMenuTab::Items && !paged.Menu.MapLive && !r.HoldsGuest &&
                paged.WantWorldPause && !r.GuestTouch,
            "+ from Full Map enters the paused Items menu");
    {
        // L / R cycle the 3 paused pages: Items -> Gear -> System -> Items.
        AlbwMenuShared pages = shared;
        pages.Menu = {};
        auto page = in;
        page.Seconds = 60.0;
        page.Pressed = page.Held = B::Plus;
        (void)AlbwMenuHandleInput(pages, page);
        constexpr std::array<AlbwMenuTab, 6> kRight{AlbwMenuTab::Gear, AlbwMenuTab::System, AlbwMenuTab::Items,
                                                    AlbwMenuTab::Gear, AlbwMenuTab::System, AlbwMenuTab::Items};
        for (const AlbwMenuTab expected : kRight) {
            page.Seconds += 0.1;
            page.Pressed = page.Held = B::R;
            (void)AlbwMenuHandleInput(pages, page);
            page.Seconds += 0.1;
            page.Pressed = 0U;
            (void)AlbwMenuHandleInput(pages, page);
            page.Held = 0U;
            (void)AlbwMenuHandleInput(pages, page);
            Require(pages.Menu.Open && pages.Menu.Tab == expected, "R cycles paused tabs: Items -> Gear -> System");
        }
        constexpr std::array<AlbwMenuTab, 3> kLeft{AlbwMenuTab::System, AlbwMenuTab::Gear, AlbwMenuTab::Items};
        for (const AlbwMenuTab expected : kLeft) {
            page.Seconds += 0.1;
            page.Pressed = page.Held = B::L;
            (void)AlbwMenuHandleInput(pages, page);
            page.Pressed = page.Held = 0U;
            (void)AlbwMenuHandleInput(pages, page);
            Require(pages.Menu.Open && pages.Menu.Tab == expected, "L cycles paused tabs backward");
        }
        // Switch to Map with -, then close with B -> flight back to corner minimap.
        page.Seconds = 69.0;
        page.Pressed = page.Held = B::Minus;
        (void)AlbwMenuHandleInput(pages, page);
        Require(pages.Menu.Tab == AlbwMenuTab::Map, "- flips to Map");
        page.Seconds = 70.0;
        page.Pressed = page.Held = B::B;
        r = AlbwMenuHandleInput(pages, page);
        Require(!pages.Menu.Open && pages.Menu.CloseToMinimap && AlbwOverlayVisible(pages) && !r.HoldsGuest,
                "Closing the Map tab starts the flight back to the minimap");
        page.Pressed = page.Held = 0U;
        page.Seconds = 70.0 + kAlbwMapCloseSeconds * 0.5;
        (void)AlbwMenuHandleInput(pages, page);
        Require(pages.Menu.CloseToMinimap, "The flight back lasts its time");
        page.Seconds = 70.0 + kAlbwMapCloseSeconds + 0.01;
        (void)AlbwMenuHandleInput(pages, page);
        Require(!pages.Menu.CloseToMinimap, "and is over after it");
        // Closing a paused page has no flight.
        page.Pressed = page.Held = B::Plus;
        (void)AlbwMenuHandleInput(pages, page);
        page.Pressed = page.Held = 0U;
        (void)AlbwMenuHandleInput(pages, page);
        page.Seconds += 1.0;
        page.Pressed = page.Held = B::B;
        (void)AlbwMenuHandleInput(pages, page);
        Require(!pages.Menu.Open && !pages.Menu.CloseToMinimap, "The paused Items page closes immediately");
    }
    {
        // The minimap stays up through a short break in play (the camera
        // sliding to the next area) and goes in a long one (a scene).
        AlbwMenuShared walk{};
        walk.Snapshot.PlayerValid = true;
        walk.Snapshot.World = 0;
        auto step = in;
        step.Pressed = step.Held = 0U;
        step.LowerMarks[0] = {kAlbwProbeMapPicture, 17.0F, -24.0F, 273.0F, 232.0F};
        step.LowerMarkCount = 1U;
        step.Seconds = 80.0;
        (void)AlbwMenuHandleInput(walk, step);
        Require(AlbwMinimapUp(walk) && AlbwOverlayVisible(walk), "In play the minimap is up");
        walk.Snapshot.EventActive = true;
        step.Seconds = 80.3;
        (void)AlbwMenuHandleInput(walk, step);
        Require(AlbwMinimapUp(walk), "A short break in play leaves the minimap up");
        step.Seconds = 80.0 + kAlbwMinimapGraceSeconds + 0.1;
        (void)AlbwMenuHandleInput(walk, step);
        Require(!AlbwMinimapUp(walk), "A long one takes it away");
        walk.Snapshot.EventActive = false;
        step.Seconds = 82.0;
        (void)AlbwMenuHandleInput(walk, step);
        Require(AlbwMinimapUp(walk), "and it is back with the play");
        // The game's lower screen shows something else (a new item flies
        // into the item screen): the map's last picture is kept and the
        // minimap stays, with the view it had.
        const AlbwMapView keptView = walk.Menu.MapView;
        Require(!walk.Menu.PictureHeld && keptView.Seen, "Nothing is kept while the map is on the lower screen");
        Require(AlbwLowerPictureMode(walk) == StarboardCtr::TitleOverlayLowerPicture::Fresh,
                "In play the lower screen's picture is kept up to date");
        step.LowerMarkCount = 0U;
        for (int i = 0; i < 3 * 60; ++i) {
            step.Seconds += 1.0 / 60.0;
            (void)AlbwMenuHandleInput(walk, step);
            Require(AlbwLowerPictureMode(walk) == StarboardCtr::TitleOverlayLowerPicture::Held,
                    "The runtime is told to keep the picture");
            Require(walk.Menu.PictureHeld && AlbwMinimapUp(walk) && walk.Menu.MapView.Seen &&
                        walk.Menu.MapView.Left == keptView.Left && walk.Menu.MapView.Top == keptView.Top,
                    "With the game's lower screen off its map the minimap keeps the map as it was");
        }
        // The map fades back in: the kept picture stays a few frames more.
        step.LowerMarkCount = 1U;
        for (int i = 0; i + 1 < kAlbwPictureHoldCleanFrames; ++i) {
            step.Seconds += 1.0 / 60.0;
            (void)AlbwMenuHandleInput(walk, step);
            Require(walk.Menu.PictureHeld && AlbwMinimapUp(walk), "The kept picture outlasts the map's fade back in");
        }
        step.Seconds += 1.0 / 60.0;
        (void)AlbwMenuHandleInput(walk, step);
        Require(!walk.Menu.PictureHeld && AlbwMinimapUp(walk), "and then the minimap is live again");
        // A picture is not kept for ever: after its time the minimap goes
        // until the map is back.
        step.LowerMarkCount = 0U;
        step.Seconds += 1.0 / 60.0;
        (void)AlbwMenuHandleInput(walk, step);
        Require(walk.Menu.PictureHeld, "Kept again");
        step.Seconds += kAlbwPictureHoldSeconds + 0.1;
        (void)AlbwMenuHandleInput(walk, step);
        Require(!walk.Menu.PictureHeld, "A kept picture has its time");
        for (int i = 0; i <= kAlbwMinimapMissingFrames; ++i) {
            step.Seconds += 1.0 / 60.0;
            (void)AlbwMenuHandleInput(walk, step);
        }
        Require(!walk.Menu.PictureHeld && !AlbwMinimapUp(walk) && !AlbwOverlayVisible(walk),
                "After it, with the lower screen still off its map, there is no minimap");
        step.LowerMarkCount = 1U;
        step.Seconds += 1.0 / 60.0;
        (void)AlbwMenuHandleInput(walk, step);
        Require(AlbwMinimapUp(walk), "The minimap is back as soon as the map is");
        // Nothing is kept under the menu (its map is live), and opening it
        // lets a kept picture go.
        step.LowerMarkCount = 0U;
        step.Seconds += 1.0 / 60.0;
        (void)AlbwMenuHandleInput(walk, step);
        Require(walk.Menu.PictureHeld, "Kept once more");
        walk.Menu.Open = true;
        step.Seconds += 1.0 / 60.0;
        (void)AlbwMenuHandleInput(walk, step);
        Require(!walk.Menu.PictureHeld, "The menu's map is never a kept picture");
        walk.Menu.Open = false;
        step.LowerMarkCount = 1U;
        step.Seconds += 1.0 / 60.0;
        (void)AlbwMenuHandleInput(walk, step);
        Require(!walk.Menu.PictureHeld && AlbwMinimapUp(walk), "Back to the live map");
        // A dungeon's lower screen is its own map: no picture to wait for.
        walk.Snapshot.World = kAlbwFirstDungeonWorld;
        step.LowerMarkCount = 0U;
        for (int i = 0; i < 10; ++i) {
            (void)AlbwMenuHandleInput(walk, step);
        }
        Require(AlbwMinimapUp(walk), "A dungeon's minimap does not wait for the overworld picture");
        // It grows into its place, never dark.
        walk.Menu.MinimapUpAt = 90.0;
        RecordingCanvas rising;
        detail::DrawMinimap(rising, walk, 90.05);
        RecordingCanvas risen;
        detail::DrawMinimap(risen, walk, 90.0 + kAlbwMinimapFadeSeconds + 0.01);
        Require(rising.Regions.size() == 1U && risen.Regions.size() >= 1U &&
                    rising.Regions[0].Target.W < risen.Regions[0].Target.W &&
                    ApproxEqual(rising.Regions[0].Target.X + 0.5F * rising.Regions[0].Target.W,
                                risen.Regions[0].Target.X + 0.5F * risen.Regions[0].Target.W) &&
                    rising.Regions[0].Round,
                "The minimap grows into its place after it has been away");
        // The game's shade over the lower screen: the minimap waits.
        walk.Snapshot.World = 0;
        step.LowerMarks[0] = {kAlbwProbeMapPicture, 17.0F, -24.0F, 273.0F, 232.0F};
        step.LowerMarks[1] = {kAlbwProbeLowerShade, 0.0F, 0.0F, 320.0F, 240.0F};
        step.LowerMarkCount = 2U;
        (void)AlbwMenuHandleInput(walk, step);
        Require(!AlbwMinimapUp(walk), "The minimap is not shown dark under the game's shade");
        Require(walk.Menu.PictureHeld && !walk.Menu.HeldMapGone,
                "The bright picture from before the shade is kept from its first frame");
        step.LowerMarkCount = 1U;
        (void)AlbwMenuHandleInput(walk, step);
        Require(AlbwMinimapUp(walk) && !walk.Menu.PictureHeld,
                "and the minimap is back, live, when the shade is off");
        // Shade, then the item screen under it, then the item screen alone:
        // the minimap comes back on the kept map, not on the item screen.
        step.LowerMarkCount = 2U;
        (void)AlbwMenuHandleInput(walk, step);
        step.LowerMarks[0] = {kAlbwProbeLowerShade, 0.0F, 0.0F, 320.0F, 240.0F};
        step.LowerMarkCount = 1U;
        (void)AlbwMenuHandleInput(walk, step);
        Require(walk.Menu.PictureHeld && walk.Menu.HeldMapGone && !AlbwMinimapUp(walk),
                "Under the shade the lower screen leaves its map: still kept, still hidden");
        step.LowerMarkCount = 0U;
        (void)AlbwMenuHandleInput(walk, step);
        Require(walk.Menu.PictureHeld && AlbwMinimapUp(walk) && walk.Menu.MapView.Seen,
                "With the shade off and the item screen up the minimap shows the kept map");
        step.LowerMarks[0] = {kAlbwProbeMapPicture, 17.0F, -24.0F, 273.0F, 232.0F};
        step.LowerMarkCount = 1U;
        for (int i = 0; i < kAlbwPictureHoldCleanFrames; ++i) {
            (void)AlbwMenuHandleInput(walk, step);
        }
        Require(!walk.Menu.PictureHeld && AlbwMinimapUp(walk), "and goes live once the map is back");
    }
    {
        // Indoors (scene group 2) the overworld map stays on the lower
        // screen: the minimap follows the game's own icon for the player
        // from where they came in.
        AlbwMenuShared house{};
        house.Snapshot.PlayerValid = true;
        house.Snapshot.World = 0;
        house.Snapshot.PosX = 12.0F;
        house.Snapshot.PosZ = 50.5F;
        auto look = in;
        look.Pressed = look.Held = 0U;
        look.Seconds = 95.0;
        const AlbwMapPlacement outdoors = AlbwMapPlacementFor(0);
        const float doorX = outdoors.OriginX + 12.0F * outdoors.Scale;
        const float doorY = outdoors.OriginY + 50.5F * outdoors.Scale;
        look.LowerMarks[0] = {kAlbwProbeMapPicture, 17.0F, -24.0F, 273.0F, 232.0F};
        look.LowerMarks[1] = {kAlbwProbeMapObjective, doorX - 8.0F, doorY - 8.0F, doorX + 8.0F, doorY + 8.0F};
        look.LowerMarks[2] = {kAlbwProbeMapObjective, 218.0F, 82.0F, 232.0F, 96.0F};
        look.LowerMarkCount = 3U;
        (void)AlbwMenuHandleInput(house, look);
        Require(house.Menu.Player.Known && ApproxEqual(house.Menu.Player.X, doorX) &&
                    house.Menu.Objective.Known && house.Menu.MapView.MarkCount == 1U,
                "Outdoors the player is placed from where they stand and the cross is noted");
        house.Snapshot.World = 2;
        house.Snapshot.PosX = 0.0F;
        house.Snapshot.PosZ = 0.0F;
        // The cross at the top of its swell is a full-size sprite too.
        look.LowerMarks[2] = {kAlbwProbeMapObjective, 217.0F, 81.0F, 233.0F, 97.0F};
        look.LowerMarks[1] = {kAlbwProbeMapObjective, doorX - 6.0F, doorY - 8.0F, doorX + 10.0F, doorY + 8.0F};
        (void)AlbwMenuHandleInput(house, look);
        Require(house.Menu.Player.Known && ApproxEqual(house.Menu.Player.X, doorX + 2.0F) &&
                    ApproxEqual(house.Menu.Player.Y, doorY) && house.Menu.MapView.MarkCount == 1U &&
                    house.Menu.MapView.Marks[0].Kind == AlbwMapMarkKind::Objective,
                "Indoors the player's own icon is followed and the cross stays a mark");
        RecordingCanvas indoors;
        detail::DrawMinimap(indoors, house);
        Require(ApproxEqual(0.5F * (indoors.Regions[0].SourceLeft + indoors.Regions[0].SourceRight), doorX + 2.0F) &&
                    ApproxEqual(indoors.Regions[0].SourceRight - indoors.Regions[0].SourceLeft, 84.0F),
                "The minimap indoors is centred on the player like outdoors");
        // The game's map zoomed in (a village) with the cross off its
        // window: the rim still points to where the cross was.
        house.Snapshot.World = 0;
        house.Snapshot.PosX = 12.0F;
        house.Snapshot.PosZ = 50.5F;
        look.LowerMarks[0] = {kAlbwProbeMapPicture, -134.0F, -248.0F, 378.0F, 264.0F};
        look.LowerMarkCount = 1U;
        (void)AlbwMenuHandleInput(house, look);
        Require(house.Menu.MapView.Zoomed() && house.Menu.MapView.MarkCount == 0U && house.Menu.Objective.Known,
                "Zoomed in without the cross in sight, the cross is remembered");
        RecordingCanvas village;
        detail::DrawMinimap(village, house);
        Require(village.Regions.size() == 1U && (village.Images >= 1 || village.Triangles == 8) &&
                    village.Discs.size() == 3U,
                "and drawn on the rim as a bare X with no lens or backing circle");
        // Back on the whole map with no cross on it, it is forgotten.
        look.LowerMarks[0] = {kAlbwProbeMapPicture, 17.0F, -24.0F, 273.0F, 232.0F};
        (void)AlbwMenuHandleInput(house, look);
        Require(!house.Menu.Objective.Known, "A whole map without a cross has none to point to");
    }
    // + from the Items page shows no minimap flight.
    AlbwMenuShared items{};
    items.Snapshot.PlayerValid = true;
    in = {};
    in.Seconds = 60.0;
    in.Pressed = in.Held = B::Plus;
    (void)AlbwMenuHandleInput(items, in);
    Require(items.Menu.Open && items.Menu.Tab == AlbwMenuTab::Items && !items.Menu.OpenFromMinimap,
            "+ opens Items without the map's flight");
}

void TestNativeMenuGuestSync() {
    for (size_t buildIndex = 0U; buildIndex < AlbwRuntimeHooks::kKnownBuilds.size(); ++buildIndex) {
        SyntheticAlbw game(buildIndex);
        MapPlayerData(game);
        AlbwRuntimeHooks hooks;
        AlbwRuntimeConfig config{};
        detail::ResetMenuStateForTest();
        AlbwMenuShared& shared = detail::MenuShared();
        AlbwMenuTransport& transport = detail::MenuTransport();
        Require(hooks.ShouldUpdate(config), "A build that is not yet checked always updates");

        GiveItem(game, AlbwInv::kBow, 1U);
        GiveItem(game, AlbwInv::kLamp, 2U);
        GiveItem(game, AlbwInv::kSword, 3U);
        game.Mem.PutU8(SlotRecord(1U) + AlbwRuntimeHooks::kSlotRecordItemOffset, AlbwInv::kBow);
        game.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 4U);
        game.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 17);
        const uint64_t serial = shared.Serial;
        hooks.Update(game.Mem, config);
        (void)transport.PullGuestToHost(shared);
        const AlbwGuestSnapshot& snap = shared.Snapshot;
        Require(shared.Serial == serial + 1U && snap.PlayerValid && !snap.EventActive && snap.InGameplay(),
                "Update fills a gameplay snapshot");
        Require(snap.Inventory[AlbwInv::kBow] == 1U && snap.Inventory[AlbwInv::kLamp] == 2U &&
                    snap.Inventory[AlbwInv::kSword] == 3U && snap.SlotY == AlbwInv::kBow &&
                    snap.SlotX == AlbwInv::kNone && snap.Rupees == 123U && snap.Hp == 24U && snap.MaxHp == 24U &&
                    snap.World == 4 && snap.Area == 17 && ApproxEqual(snap.PosX, -10.5F) &&
                    ApproxEqual(snap.PosZ, 43.25F) && !snap.XUnlocked(),
                "The snapshot carries inventory, Y / X, Rupees, hearts, scene and position");
        Require(hooks.ShouldUpdate(config), "A verified build keeps updating with every feature off");

        // A Y request is written as the game's own request and applied by the game.
        const uint64_t writesBefore = game.Mem.Writes;
        Require(transport.PushSlotRequest({true, AlbwInv::kLamp, AlbwInv::kNone, 0U}),
                "PushSlotRequest enqueues a Y equip request");
        hooks.Update(game.Mem, config);
        (void)transport.PullGuestToHost(shared);
        Require(game.Mem.GetU8(SlotRecord(1U) + AlbwRuntimeHooks::kSlotRecordRequestOffset) == AlbwInv::kLamp &&
                    game.Mem.GetU8(SlotRecord(1U) + AlbwRuntimeHooks::kSlotRecordForceOffset) == 1U &&
                    game.Mem.GetU8(SlotRecord(1U) + AlbwRuntimeHooks::kSlotRecordAllowSwapOffset) == 0U &&
                    game.Mem.GetU8(SlotRecord(1U) + AlbwRuntimeHooks::kSlotRecordItemOffset) == AlbwInv::kBow &&
                    game.Mem.GetU8(SlotRecord(2U) + AlbwRuntimeHooks::kSlotRecordRequestOffset) == 0xFEU &&
                    game.Mem.GetU8(SlotRecord(0U) + AlbwRuntimeHooks::kSlotRecordRequestOffset) == 0xFEU &&
                    game.Mem.Writes > writesBefore && shared.Request.Pending,
                "A request is queued on the Y record only; the item byte is the game's to change");
        RunGameSlotUpdate(game);
        hooks.Update(game.Mem, config);
        (void)transport.PullGuestToHost(shared);
        Require(shared.Snapshot.SlotY == AlbwInv::kLamp && !shared.Request.Pending,
                "Once the game applied it the request is done");
        const uint64_t writesSettled = game.Mem.Writes;
        hooks.Update(game.Mem, config);
        Require(game.Mem.Writes == writesSettled, "No request, no writes");

        // Swap: X unlocked, bow to X and lamp stays on Y, then swap both.
        GiveItem(game, AlbwInv::kPouch, 2U);
        hooks.Update(game.Mem, config);
        Require(transport.PushSlotRequest({true, AlbwInv::kBow, AlbwInv::kLamp, 0U}),
                "PushSlotRequest enqueues a Y/X swap request");
        hooks.Update(game.Mem, config);
        Require(game.Mem.GetU8(SlotRecord(1U) + AlbwRuntimeHooks::kSlotRecordRequestOffset) == AlbwInv::kBow &&
                    game.Mem.GetU8(SlotRecord(2U) + AlbwRuntimeHooks::kSlotRecordRequestOffset) == AlbwInv::kLamp,
                "A swap asks both records");
        RunGameSlotUpdate(game);
        hooks.Update(game.Mem, config);
        (void)transport.PullGuestToHost(shared);
        Require(shared.Snapshot.SlotY == AlbwInv::kBow && shared.Snapshot.SlotX == AlbwInv::kLamp &&
                    !shared.Request.Pending,
                "The swap lands on both buttons");

        // Guards: not owned, X locked, sword, a blocking action, an unanswered request.
        const auto writesFor = [&](AlbwSlotRequest request) {
            const uint64_t before = game.Mem.Writes;
            (void)transport.PushSlotRequest(request);
            hooks.Update(game.Mem, config);
            (void)transport.PullGuestToHost(shared);
            return game.Mem.Writes - before;
        };
        Require(writesFor({true, AlbwInv::kHookshot, AlbwInv::kLamp, 0U}) == 0U && !shared.Request.Pending,
                "An item that is not owned is refused");
        Require(writesFor({true, AlbwInv::kSword, AlbwInv::kLamp, 0U}) == 0U && !shared.Request.Pending,
                "The sword is never put on Y / X");
        GiveItem(game, AlbwInv::kPouch, 0U);
        hooks.Update(game.Mem, config);
        Require(writesFor({true, AlbwInv::kLamp, AlbwInv::kBow, 0U}) == 0U && !shared.Request.Pending,
                "X is refused while it is locked");
        game.Mem.PutS16(SyntheticAlbw::kPlayerAction + AlbwRuntimeHooks::kPlayerActionIdOffset, 78);
        Require(writesFor({true, AlbwInv::kLamp, AlbwInv::kNone, 0U}) == 0U && shared.Request.Pending,
                "A request waits while the game would refuse it");
        game.Mem.PutS16(SyntheticAlbw::kPlayerAction + AlbwRuntimeHooks::kPlayerActionIdOffset, 0);
        hooks.Update(game.Mem, config);
        Require(game.Mem.GetU8(SlotRecord(1U) + AlbwRuntimeHooks::kSlotRecordRequestOffset) == AlbwInv::kLamp,
                "and goes through once the action ends");
        // The game never answers: the request is not repeated over its own
        // pending byte and is dropped after the attempt limit.
        const uint64_t stuckWrites = game.Mem.Writes;
        for (uint32_t i = 0U; i < AlbwRuntimeHooks::kSlotRequestMaxAttempts + 2U; ++i) {
            hooks.Update(game.Mem, config);
        }
        (void)transport.PullGuestToHost(shared);
        Require(game.Mem.Writes == stuckWrites && !shared.Request.Pending,
                "An unanswered request is not rewritten and is dropped");
        RunGameSlotUpdate(game);

        // An event hides gameplay; an invalid player clears everything.
        game.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 1);
        hooks.Update(game.Mem, config);
        (void)transport.PullGuestToHost(shared);
        Require(shared.Snapshot.PlayerValid && shared.Snapshot.EventActive && !shared.Snapshot.InGameplay(),
                "A running event is not gameplay");
        game.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 0);
        game.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataMaxHpOffset, 0U);
        (void)transport.PushSlotRequest({true, AlbwInv::kLamp, AlbwInv::kNone, 0U});
        hooks.Update(game.Mem, config);
        (void)transport.PullGuestToHost(shared);
        Require(!shared.Snapshot.PlayerValid && !shared.Request.Pending,
                "Without a valid player nothing is shown and nothing stays queued");
        game.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataMaxHpOffset, 24U);
        hooks.Update(game.Mem, config);
        (void)transport.PullGuestToHost(shared);
        shared.Menu.Open = true;
        transport.PublishHostMenu(shared);
        (void)transport.PushSlotRequest({true, AlbwInv::kLamp, AlbwInv::kNone, 0U});
        hooks.NoteStateRestored();
        (void)transport.PullGuestToHost(shared);
        Require(!shared.Menu.Open && !shared.Request.Pending && !shared.Snapshot.PlayerValid,
                "A restored state closes the menu and drops what was queued");
        detail::ResetMenuStateForTest();
    }

    // The provider is registered and its minimap setting works.
    const auto overlay = MakeAlbwNativeOverlayProvider();
    Require(overlay.Enabled() && overlay.Visible != nullptr, "The title provides its native overlay");
    detail::ResetMenuStateForTest();
    Require(!overlay.Visible(), "Nothing to draw before the game runs");
    {
        // Through the provider: a snapshot that stops being refreshed while
        // the menu is closed stops being shown.
        AlbwGuestSnapshot freshSnap = MakeDefaultAlbwGuestSnapshot();
        freshSnap.PlayerValid = true;
        (void)detail::MenuTransport().PublishSnapshot(freshSnap);
        StarboardCtr::TitleOverlayInput idle{};
        (void)overlay.HandleInput(idle);
        Require(overlay.Visible(), "A fresh gameplay snapshot shows the minimap");
        for (int i = 0; i < 100; ++i) {
            (void)overlay.HandleInput(idle);
        }
        Require(!overlay.Visible(), "A stale snapshot is not shown");
        RecordingCanvas canvas;
        overlay.Draw(canvas, 1.0);
        Require(canvas.Regions.empty() && canvas.Fills == 0, "and nothing is drawn for it");
        (void)detail::MenuTransport().PublishSnapshot(freshSnap);
        StarboardCtr::TitleOverlayInput noHud{};
        noHud.LowerHudPresent = false;
        noHud.Pressed = StarboardCtr::TitleOverlayButton::Plus;
        const auto noHudRes = overlay.HandleInput(noHud);
        Require(!overlay.Visible() && !noHudRes.HoldsGuest,
                "Boot/loading screen with LowerHudPresent=false hides minimap and blocks menu open");
        (void)overlay.HandleInput(idle);
        overlay.Draw(canvas, 1.0);
        Require(canvas.Regions.empty(), "A 1-frame transient re-entry does not flash the minimap");
        (void)overlay.HandleInput(idle);
        (void)overlay.HandleInput(idle);
        overlay.Draw(canvas, 1.05);
        Require(canvas.Regions.size() == 1U && canvas.Regions[0].Round, "The provider draws the minimap in play");
    }
    Require(kAlbwDisplayControlSettingRows[2].Key == "minimap" &&
                kAlbwDisplayControlSettingRows[2].Category == "Display" &&
                kAlbwDisplayControlSettingRows[2].Options.empty() &&
                kAlbwDisplayControlSettingRows[2].DefaultOn,
            "Settings -> Display -> Minimap exists as a toggle that defaults to On");
    bool listed = false;
    for (const auto& row : MakeAlbwSettingsProvider().Rows) {
        listed = listed || row.Key == "minimap";
    }
    Require(listed, "The Minimap row is in the title's settings");
    detail::MenuShared() = {};
    Require(detail::MenuShared().Menu.MinimapEnabled, "The minimap is on by default");
    OnAlbwSettingChanged("minimap", 0);
    Require(!detail::MenuShared().Menu.MinimapEnabled, "Minimap Off hides it");
    OnAlbwSettingChanged("camera_distance", 2);
    OnAlbwSettingChanged("low_hp_rumble", 1);
    Require(!detail::MenuShared().Menu.MinimapEnabled, "Another setting changing leaves the minimap off");
    detail::MenuShared().Menu.MinimapEnabled = true;
    OnAlbwSettingChanged("camera_distance", 0);
    Require(detail::MenuShared().Menu.MinimapEnabled,
            "and does not put back a minimap value the player changed since");
    OnAlbwSettingChanged("minimap", 1);
    Require(detail::MenuShared().Menu.MinimapEnabled, "Minimap On shows it");
    OnAlbwSettingChanged("camera_distance", 0);
    OnAlbwSettingChanged("low_hp_rumble", 0);
    detail::MenuShared() = {};
}

} // namespace

// The host runtime's side of starboard_title_overlay.h, for a test build
// that links no runtime.
namespace StarboardCtr {
RumbleStrength HdRumble::Strength() noexcept { return RumbleStrength::Off; }
void HdRumble::TriggerPreset(HdRumblePreset, float, float, bool) noexcept {}
uint32_t RegisterTitleOverlayTexture(uint32_t, std::span<const uint8_t>, uint32_t, uint32_t) { return 7U; }
uint32_t RegisterTitleOverlayTextureMove(uint32_t, std::vector<uint8_t>&&, uint32_t, uint32_t) { return 7U; }
void UnregisterTitleOverlayTexture(uint32_t) {}
std::optional<std::vector<uint8_t>> ReadTitleGameFile(std::string_view) { return std::nullopt; }
std::optional<std::vector<uint8_t>> ReadTitleGameArchive(std::string_view) { return std::nullopt; }
std::string TitleActiveLanguageCode() { return "en"; }
uint64_t TitleOverlayAssetGeneration() noexcept { return 1U; }
std::optional<TitleOverlayPixels> ReadTitleLayoutImage(std::string_view, std::string_view, uint32_t) {
    TitleOverlayPixels pixels;
    pixels.Width = 32U;
    pixels.Height = 32U;
    pixels.Rgba8.assign(32U * 32U * 4U, 0xFFU);
    return pixels;
}
#ifdef STARBOARD_CTR_HAS_TITLE_FONT_GLYPH_MATCH_SCALE
std::optional<TitleOverlayPixels> ReadTitleFontGlyph(std::string_view, std::string_view, uint32_t, uint32_t, bool) {
    return std::nullopt;
}
#else
std::optional<TitleOverlayPixels> ReadTitleFontGlyph(std::string_view, std::string_view, uint32_t, uint32_t) {
    return std::nullopt;
}
#endif
void ReleaseTitleLayoutArchive() {}
} // namespace StarboardCtr

void TestMessageRewording() {
    using namespace StarboardTitle;
    const auto bytesOf = [](std::u16string_view text) {
        std::vector<uint8_t> bytes;
        for (const char16_t unit : text) {
            bytes.push_back(static_cast<uint8_t>(static_cast<uint16_t>(unit) & 0xFFU));
            bytes.push_back(static_cast<uint8_t>(static_cast<uint16_t>(unit) >> 8U));
        }
        return bytes;
    };
    for (const AlbwTextReplacement& entry : kAlbwTextReplacements) {
        Require(entry.Find.size() == entry.Replace.size() && entry.Find != entry.Replace,
                "A replacement is exactly as long as the wording it replaces");
        Require(entry.Replace.find(u"Touch Screen") == std::u16string_view::npos, "No replacement names the touch screen");
    }
    using namespace std::string_view_literals;
    // Non-message archive (missing SARC+MsgStdBn/MsgFlwBn header) skips in O(1).
    std::vector<uint8_t> nonMsg(64U, 0x42U);
    const auto lamp = bytesOf(u"You got the lamp! Equip it\non the Touch Screen.\0You got"sv);
    nonMsg.insert(nonMsg.end(), lamp.begin(), lamp.end());
    Require(!AlbwIsMessageArchive(nonMsg) && !AlbwPatchMessageText(nonMsg),
            "Non-message archives skip the UTF-16 scan in O(1)");

    // SARC archive starting with MsgFlwBn (like FieldLight.szs) gets patched cleanly.
    std::vector<uint8_t> archive(0x40U, 0x00U);
    archive[0] = 'S'; archive[1] = 'A'; archive[2] = 'R'; archive[3] = 'C';
    archive[6] = 0xFFU; archive[7] = 0xFEU; // LE BOM 0xFEFF
    archive[12] = 0x40U; // dataOffset = 0x40
    const char magic[8] = {'M', 's', 'g', 'F', 'l', 'w', 'B', 'n'};
    for (char c : magic) archive.push_back(static_cast<uint8_t>(c));
    const size_t bodyOff = archive.size();
    const auto name = bytesOf(u"@\0Type on the Touch Screen.\0The name"sv);
    const auto sahasrahla = bytesOf(u"zoom in and out by using\n\uE045 and \uE046. But"sv);
    const auto boots = bytesOf(u"Press \uE004 for a dash! Just press \uE004."sv);
    const auto shield = bytesOf(u"Just press \uE005 to hold it! Hold it up with \uE005."sv);
    const auto delPrompt = bytesOf(u"Hold X, L and R Buttons"sv);
    const auto octo = bytesOf(u"Move the Circle Pad up and down"sv);
    const auto ravioQuick = bytesOf(u"Press your equipped items to use\nQuick Equip."sv);
    const auto ravioBtn = bytesOf(u"keep\nusing the Items button."sv);
    const auto other = bytesOf(u"Just go on and touch it.\0"sv);
    archive.insert(archive.end(), lamp.begin(), lamp.end());
    archive.insert(archive.end(), other.begin(), other.end());
    archive.insert(archive.end(), name.begin(), name.end());
    archive.insert(archive.end(), sahasrahla.begin(), sahasrahla.end());
    archive.insert(archive.end(), boots.begin(), boots.end());
    archive.insert(archive.end(), shield.begin(), shield.end());
    archive.insert(archive.end(), delPrompt.begin(), delPrompt.end());
    archive.insert(archive.end(), octo.begin(), octo.end());
    archive.insert(archive.end(), ravioQuick.begin(), ravioQuick.end());
    archive.insert(archive.end(), ravioBtn.begin(), ravioBtn.end());
    archive.insert(archive.end(), lamp.begin(), lamp.end());
    const std::vector<uint8_t> before = archive;
    // Default layout: TriggersAsShoulders = true (ZL=Boots, ZR=Shield, L/R=Map Zoom).
    AlbwTriggersAsShouldersTextFlag().store(true, std::memory_order_relaxed);
    Require(AlbwIsMessageArchive(archive) && AlbwPatchMessageText(archive) && archive.size() == before.size(),
            "SARC message archives are reworded in place");
    const auto lampNew = bytesOf(u"You got the lamp! Equip it\nfrom the Items menu.\0You got"sv);
    const auto nameNew = bytesOf(u"@\0Type with the keys shown.\0The name"sv);
    const auto sahaTrigNew = bytesOf(u"zoom in and out by using\nR and L. But"sv);
    const auto bootsNew = bytesOf(u"Hold ZL for a dash! Just hold ZL."sv);
    const auto shieldNew = bytesOf(u"Just hold ZR to keep it! Hold ZR to use it."sv);
    const auto delNew = bytesOf(u"Hold X, ZL & ZR Buttons"sv);
    const auto octoNew = bytesOf(u"Move the Left Stick up and down"sv);
    const auto ravioQuickNew = bytesOf(u"Press + to open your menu or use\nQuick Equip."sv);
    const auto ravioBtnNew = bytesOf(u"keep\nusing the + Items menu."sv);
    Require(std::equal(lampNew.begin(), lampNew.end(), archive.begin() + static_cast<std::ptrdiff_t>(bodyOff)) &&
                std::equal(lampNew.begin(), lampNew.end(), archive.end() - static_cast<std::ptrdiff_t>(lampNew.size())),
            "Every copy of the lamp message sends the player to the Items menu");
    Require(std::search(archive.begin(), archive.end(), nameNew.begin(), nameNew.end()) != archive.end() &&
                std::search(archive.begin(), archive.end(), sahaTrigNew.begin(), sahaTrigNew.end()) != archive.end() &&
                std::search(archive.begin(), archive.end(), bootsNew.begin(), bootsNew.end()) != archive.end() &&
                std::search(archive.begin(), archive.end(), shieldNew.begin(), shieldNew.end()) != archive.end() &&
                std::search(archive.begin(), archive.end(), delNew.begin(), delNew.end()) != archive.end() &&
                std::search(archive.begin(), archive.end(), octoNew.begin(), octoNew.end()) != archive.end() &&
                std::search(archive.begin(), archive.end(), ravioQuickNew.begin(), ravioQuickNew.end()) != archive.end() &&
                std::search(archive.begin(), archive.end(), ravioBtnNew.begin(), ravioBtnNew.end()) != archive.end() &&
                std::search(archive.begin(), archive.end(), other.begin(), other.end()) != archive.end(),
            "Default trigger-shoulder mode rewords R/L map zoom, ZL boots, ZR shield, and delete prompts cleanly");
    // Classic shoulder mode (player rebound L/R back to Boots/Shield).
    std::vector<uint8_t> classicArchive = before;
    AlbwTriggersAsShouldersTextFlag().store(false, std::memory_order_relaxed);
    Require(AlbwPatchMessageText(classicArchive) && classicArchive.size() == before.size(),
            "Classic shoulder mode rewords message archives in place");
    const auto sahaClassicNew = bytesOf(u"zoom in and out by using\nZR & ZL. But"sv);
    Require(std::search(classicArchive.begin(), classicArchive.end(), sahaClassicNew.begin(), sahaClassicNew.end()) !=
                    classicArchive.end() &&
                std::search(classicArchive.begin(), classicArchive.end(), boots.begin(), boots.end()) !=
                    classicArchive.end(),
            "Classic shoulder mode uses ZR & ZL for map zoom and leaves L/R prompts untouched");
    AlbwTriggersAsShouldersTextFlag().store(true, std::memory_order_relaxed);
    std::vector<uint8_t> tiny{0x45U};
    Require(!AlbwPatchMessageText(tiny) && !AlbwPatchMessageText({}), "A buffer shorter than the wording is safe");
    static_assert(std::is_same_v<decltype(&AlbwPatchMessageText), decltype(StarboardCtr::TitleHooks{}.PatchDecompressedData)>,
                  "The rewording fits the runtime's hook");
}

void TestMsbtParserAndWave1Extras() {
    using namespace StarboardTitle;
    namespace B = StarboardCtr::TitleOverlayButton;

    // 1. Build a minimal synthetic hash-only SARC with Items, Gear, NPC, and
    //    ItemName MsgStdBn tables to exercise tag decoding & normalization.
    auto putU16 = [](std::vector<uint8_t>& v, uint16_t x) {
        v.push_back(static_cast<uint8_t>(x & 0xFFU));
        v.push_back(static_cast<uint8_t>(x >> 8U));
    };
    auto putU32 = [](std::vector<uint8_t>& v, uint32_t x) {
        v.push_back(static_cast<uint8_t>(x & 0xFFU));
        v.push_back(static_cast<uint8_t>((x >> 8U) & 0xFFU));
        v.push_back(static_cast<uint8_t>((x >> 16U) & 0xFFU));
        v.push_back(static_cast<uint8_t>((x >> 24U) & 0xFFU));
    };
    auto makeMsbt = [&](const std::vector<std::pair<std::string, std::vector<uint16_t>>>& entries) {
        std::vector<uint8_t> lbl;
        putU32(lbl, 1U); // 1 bucket
        putU32(lbl, static_cast<uint32_t>(entries.size()));
        putU32(lbl, 12U); // offset to entries inside LBL1
        for (size_t i = 0U; i < entries.size(); ++i) {
            lbl.push_back(static_cast<uint8_t>(entries[i].first.size()));
            lbl.insert(lbl.end(), entries[i].first.begin(), entries[i].first.end());
            putU32(lbl, static_cast<uint32_t>(i));
        }
        std::vector<uint8_t> txt;
        putU32(txt, static_cast<uint32_t>(entries.size()));
        uint32_t cur = 4U + static_cast<uint32_t>(entries.size()) * 4U;
        for (const auto& e : entries) {
            putU32(txt, cur);
            cur += static_cast<uint32_t>((e.second.size() + 1U) * 2U);
        }
        for (const auto& e : entries) {
            for (uint16_t u : e.second) putU16(txt, u);
            putU16(txt, 0U);
        }
        auto appendSec = [&](const char tag[4], const std::vector<uint8_t>& body, std::vector<uint8_t>& dst) {
            for (size_t i = 0U; i < 4U; ++i) dst.push_back(static_cast<uint8_t>(tag[i]));
            putU32(dst, static_cast<uint32_t>(body.size()));
            putU32(dst, 0U);
            putU32(dst, 0U);
            dst.insert(dst.end(), body.begin(), body.end());
            while ((dst.size() & 15U) != 0U) dst.push_back(0xABU);
        };
        std::vector<uint8_t> out(0x20U, 0U);
        const char hdr[8] = {'M', 's', 'g', 'S', 't', 'd', 'B', 'n'};
        std::copy(hdr, hdr + 8, out.begin());
        out[8] = 0xFFU; out[9] = 0xFEU; // LE BOM
        out[0x0EU] = 2U; // 2 sections
        appendSec("LBL1", lbl, out);
        appendSec("TXT2", txt, out);
        return out;
    };
    auto u16s = [](std::u16string_view sv) {
        std::vector<uint16_t> out;
        for (char16_t c : sv) out.push_back(static_cast<uint16_t>(c));
        return out;
    };
    std::vector<uint16_t> descUnits = u16s(u"Hold \uE005\u2014see ");
    descUnits.insert(descUnits.end(), {0x000EU, 2U, 0U, 2U, 0U});
    descUnits.push_back(' ');
    descUnits.insert(descUnits.end(), {0x000EU, 2U, 2U, 4U, 0U, 1U});
    descUnits.push_back(' ');
    descUnits.insert(descUnits.end(), {0x000EU, 2U, 1U, 4U, 1U, 0U});
    descUnits.push_back(' ');
    descUnits.insert(descUnits.end(), {0x000EU, 1U, 5U, 0U});
    const auto itemsMsbt = makeMsbt({{"is_name_icerod_rental", u16s(u"Rented Ice Rod")},
                                     {"is_instruction_bow", descUnits}});
    const auto gearMsbt = makeMsbt({{"cl_name_sword", u16s(u"Forgotten Sword")},
                                    {"cl_instruction_kinstaFlagOn_01", descUnits}});
    const auto npcMsbt = makeMsbt({{"npc_name_zelda", u16s(u"Zelda")}});
    const auto itemNamesLower = makeMsbt({{"item_name_bomb", u16s(u"bombs")}, {"item_name_icerod", u16s(u"ice rod")}});
    const auto itemNamesTitle = makeMsbt({{"item_name_bomb", u16s(u"Bombs")}, {"item_name_icerod", u16s(u"Ice Rod")}});
    const auto locNamesLower = makeMsbt({{"loc_name_east", u16s(u"the Eastern Palace")}, {"loc_name_gales", u16s(u"the House of Gales")}});
    const auto locNamesTitle = makeMsbt({{"loc_name_east", u16s(u"Eastern Palace")}, {"loc_name_gales", u16s(u"House of Gales")}});
    const std::vector<std::vector<uint8_t>> files{
        itemsMsbt, gearMsbt, npcMsbt, itemNamesLower, itemNamesTitle, locNamesLower, locNamesTitle};
    std::vector<uint8_t> sarc;
    sarc.insert(sarc.end(), {'S', 'A', 'R', 'C'});
    putU16(sarc, 0x14U);
    putU16(sarc, 0xFEFFU);
    putU32(sarc, 0U);
    const uint32_t sfatSize = 12U + static_cast<uint32_t>(files.size()) * 16U;
    const uint32_t dataOff = (0x14U + sfatSize + 8U + 15U) & ~15U;
    putU32(sarc, dataOff);
    putU16(sarc, 0x0100U);
    putU16(sarc, 0U);
    sarc.insert(sarc.end(), {'S', 'F', 'A', 'T'});
    putU16(sarc, 12U);
    putU16(sarc, static_cast<uint16_t>(files.size()));
    putU32(sarc, 0x00000065U);
    uint32_t rel = 0U;
    for (size_t i = 0U; i < files.size(); ++i) {
        putU32(sarc, static_cast<uint32_t>(0x1000U + i));
        putU32(sarc, 0U);
        putU32(sarc, rel);
        rel += static_cast<uint32_t>(files[i].size());
        putU32(sarc, rel);
    }
    sarc.insert(sarc.end(), {'S', 'F', 'N', 'T'});
    putU16(sarc, 8U);
    putU16(sarc, 0U);
    while (sarc.size() < dataOff) sarc.push_back(0U);
    for (const auto& f : files) sarc.insert(sarc.end(), f.begin(), f.end());

    AlbwLocalizedStrings loc{};
    Require(loc.LoadFromLanguageBootSarc(sarc), "Hash-only SARC LanguageBoot loads by anchor labels");
    Require(loc.ItemText("is_name_icerod_rental") == "Rented Ice Rod", "Items MSBT label resolves");
    Require(loc.ItemText("is_instruction_bow") == "Hold [R] - see Zelda Bombs the House of Gales {N}",
            "MSBT decodes <2:0>, <2:1>, <2:2>, <1:5>, button glyphs, and normalizes em-dash");
    Require(loc.LocationText("loc_name_gales") == "House of Gales",
            "Locations map uses title-case location table");
    Require(AlbwLocalizedStrings::FormatCount(loc.GearText("cl_instruction_kinstaFlagOn_01"), 7U) ==
                "Hold [R] - see Zelda Bombs the House of Gales 7",
            "FormatCount substitutes live MaiamaisHeld count into {N}");

    // 2. Compact pin-picker popup inverse touch mapping (#7).
    StarboardCtr::TitleOverlayInput popIn{};
    popIn.LowerPopupActive = true;
    popIn.LowerPopupSrcLeft = 100.0F; popIn.LowerPopupSrcTop = 50.0F;
    popIn.LowerPopupSrcRight = 260.0F; popIn.LowerPopupSrcBottom = 110.0F;
    popIn.LowerPopupDstLeft = 130.0F; popIn.LowerPopupDstTop = 73.0F;
    popIn.LowerPopupDstRight = 230.0F; popIn.LowerPopupDstBottom = 110.0F;
    float tx = 180.0F;
    float ty = 91.5F;
    AlbwInvertLowerPopupTouch(popIn, &tx, &ty);
    Require(std::fabs(tx - 180.0F) < 0.2F && std::fabs(ty - 80.0F) < 0.2F,
            "Inverse popup touch maps shrunken popup midpoint back to native source midpoint");

    // 3. Tapping corner minimap opens Full Map (#26), and Blocked stops stall wipe (#25).
    AlbwMenuShared tapShared{};
    tapShared.Snapshot.PlayerValid = true;
    tapShared.Snapshot.World = 0;
    const AlbwMenuLayout lay = AlbwComputeMenuLayout(1280.0F, 720.0F, 0);
    StarboardCtr::TitleOverlayInput tapIn{};
    tapIn.Seconds = 1.0;
    tapIn.PointerDown = true;
    tapIn.PointerX = (lay.Minimap.X + lay.Minimap.W * 0.5F) / 1280.0F;
    tapIn.PointerY = (lay.Minimap.Y + lay.Minimap.H * 0.5F) / 720.0F;
    const auto tapRes = AlbwMenuHandleInput(tapShared, tapIn);
    Require(tapShared.Menu.Open && tapShared.Menu.Tab == AlbwMenuTab::Map &&
                !tapRes.HoldsGuest && !tapRes.GuestTouch && tapRes.SwallowPointer,
            "Tapping the corner minimap opens the live Full Map without leaking a touch");

    detail::ResetMenuStateForTest();
    AlbwMenuShared& liveShared = detail::MenuShared();
    AlbwGuestSnapshot blockedSnap = MakeDefaultAlbwGuestSnapshot();
    blockedSnap.PlayerValid = true;
    blockedSnap.World = 0;
    (void)detail::MenuTransport().PublishSnapshot(blockedSnap);
    const auto provider = MakeAlbwNativeOverlayProvider();
    StarboardCtr::TitleOverlayInput blockedIn{};
    blockedIn.Blocked = true;
    for (int f = 0; f < 120; ++f) {
        blockedIn.Seconds = 1.0 + f * (1.0 / 60.0);
        (void)provider.HandleInput(blockedIn);
    }
    Require(liveShared.Snapshot.PlayerValid && liveShared.Menu.StalledFrames == 0U,
            "Opening Settings (Blocked=true) never wipes PlayerValid or hides the minimap");

    // 4. Irene's Bell Fast Travel on Map tab queues direct guest OpenWarp (zero timed touch).
    AlbwMenuShared bell{};
    bell.Snapshot.PlayerValid = true;
    bell.Snapshot.World = 0;
    bell.Snapshot.Inventory[AlbwInv::kBell] = 1U;
    bell.Menu.Open = true;
    bell.Menu.Tab = AlbwMenuTab::Map;
    StarboardCtr::TitleOverlayInput bellIn{};
    bellIn.Seconds = 2.0;
    bellIn.Pressed = bellIn.Held = B::Y;
    const auto bellRes = AlbwMenuHandleInput(bell, bellIn);
    Require(bell.Menu.Open && bell.Menu.WarpPending && bellRes.SuppressAutoModal && !bellRes.GuestTouch &&
                bell.Action.Pending && bell.Action.Kind == AlbwMenuActionKind::OpenWarp,
            "Pressing Y on the overworld Map tab with Irene's Bell enters Fast Travel inside Native Map");

    // 5. Continuous Kakariko zoom progress (#23) and indoor single-icon snap (#20/#21).
    AlbwMapView midZoom{};
    midZoom.Seen = true;
    midZoom.Size = 384.0F;
    Require(midZoom.IsZoomTransition() && ApproxEqual(midZoom.ZoomProgress(), 0.5F) &&
                ApproxEqual(midZoom.Zoom(), 1.0F + (kAlbwMapZoomedInScale - 1.0F) * 0.5F),
            "ZoomProgress and Zoom interpolate continuously across 256..512 without snapping at 384");

    StarboardCtr::TitleOverlayInput indoor{};
    indoor.LowerMarks[0] = {kAlbwProbeMapPicture, 17.0F, -24.0F, 273.0F, 232.0F};
    indoor.LowerMarks[1] = {kAlbwProbeMapObjective, 146.0F, 131.0F, 162.0F, 147.0F};
    indoor.LowerMarkCount = 2U;
    const AlbwMapPoint staleKakariko{true, 80.0F, 95.0F};
    const AlbwMapPoint snapped = AlbwFollowPlayerIcon(indoor, AlbwMapPlacementFor(2), staleKakariko);
    Require(snapped.Known && std::fabs(snapped.X - 154.0F) < 1.0F && std::fabs(snapped.Y - 139.0F) < 1.0F,
            "Indoor respawn snaps to sole 16px Link icon even when >24px from stale location");

    // 6. EventFlagMgr bitfield reads + FieldMap zoomed pan follow (#10) in AlbwRuntimeHooks.
    SyntheticAlbw game(0U);
    MapPlayerData(game);
    const auto& build = AlbwRuntimeHooks::kKnownBuilds[0];
    constexpr uint32_t kEventFlagMgr = 0x0A100000U;
    constexpr uint32_t kUiMgr = 0x0A110000U;
    constexpr uint32_t kMainSys = 0x0A120000U;
    constexpr uint32_t kFieldMap = 0x0A130000U;
    game.Mem.MapRange(kEventFlagMgr, 0x200U);
    game.Mem.MapRange(kUiMgr, 0x100U);
    game.Mem.MapRange(kMainSys, 0x200U);
    game.Mem.MapRange(kFieldMap, 0x300U);
    game.Mem.PutU32(build.EventFlagMgrStaticPtr, kEventFlagMgr);
    game.Mem.PutU32(build.UiMgrStaticPtr, kUiMgr);
    game.Mem.PutU32(kUiMgr + AlbwRuntimeHooks::kUiMgrMainSystemOffset, kMainSys);
    game.Mem.PutU32(kMainSys + AlbwRuntimeHooks::kMainSystemFieldMapOffset, kFieldMap);
    constexpr uint32_t kMapPane = 0x0A104000U;
    game.Mem.MapRange(kMapPane, 0x100U);
    game.Mem.PutF32(kMapPane + AlbwRuntimeHooks::kPanePosOffset, 0.0F);
    game.Mem.PutF32(kMapPane + AlbwRuntimeHooks::kPanePosOffset + 4U, 0.0F);
    game.Mem.PutF32(kMapPane + AlbwRuntimeHooks::kPaneScaleOffset, 1.0F);
    game.Mem.PutF32(kMapPane + AlbwRuntimeHooks::kPaneScaleOffset + 4U, 1.0F);
    game.Mem.PutU32(kFieldMap, build.FieldMapVtable);
    game.Mem.PutU32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanPaneOffset, kMapPane);
    game.Mem.PutU8(kFieldMap + AlbwRuntimeHooks::kFieldMapZoomCurOffset, AlbwRuntimeHooks::kFieldMapZoomedState);
    game.Mem.PutU8(kFieldMap + AlbwRuntimeHooks::kFieldMapZoomTargetOffset, AlbwRuntimeHooks::kFieldMapZoomedState);
    game.Mem.PutF32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanTargetXOffset, 0.0F);
    game.Mem.PutF32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanTargetYOffset, 0.0F);
    auto setFlag = [&](uint32_t bit) {
        const uint32_t addr = kEventFlagMgr + AlbwRuntimeHooks::kEventFlagMgrBitsOffset + (bit >> 5U) * 4U;
        game.Mem.PutU32(addr, game.Mem.GetU32(addr) | (1U << (bit & 31U)));
    };
    setFlag(AlbwRuntimeHooks::kFlagBitBraceletActive);
    setFlag(AlbwRuntimeHooks::kFlagBitSageGulley);
    setFlag(AlbwRuntimeHooks::kFlagBitMotherMaiamaiMet);
    game.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataMaiamaisHeldOffset, 5U);
    game.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
    game.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, -40.0F);
    game.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 30.0F);

    detail::ResetMenuStateForTest();
    AlbwRuntimeConfig cfg{};
    AlbwRuntimeHooks hooks;
    hooks.Update(game.Mem, cfg);
    (void)detail::MenuTransport().PullGuestToHost(liveShared);
    Require(liveShared.Snapshot.BraceletActive && liveShared.Snapshot.MotherMaiamaiMet &&
                (liveShared.Snapshot.SageMask & 1U) != 0U && liveShared.Snapshot.MaiamaisHeld == 5U,
            "SyncNativeMenu reads EventFlagMgr bits and MaiamaisHeld accurately");
    const float panX = std::bit_cast<float>(game.Mem.GetU32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanTargetXOffset));
    const float panY = std::bit_cast<float>(game.Mem.GetU32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanTargetYOffset));
    const float panCurX = std::bit_cast<float>(game.Mem.GetU32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanCurXOffset));
    const float panCurY = std::bit_cast<float>(game.Mem.GetU32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanCurYOffset));
    const float paneMemX = std::bit_cast<float>(game.Mem.GetU32(kMapPane + AlbwRuntimeHooks::kPanePosOffset));
    const float paneMemY = std::bit_cast<float>(game.Mem.GetU32(kMapPane + AlbwRuntimeHooks::kPanePosOffset + 4U));
    Require(panX > 10.0F && panY > 10.0F &&
                ApproxEqual(panX, std::floor(panX), 0.001F) &&
                ApproxEqual(panY, std::floor(panY), 0.001F) &&
                ApproxEqual(panCurX, panX, 0.01F) &&
                ApproxEqual(panCurY, panY, 0.01F) &&
                ApproxEqual(paneMemX, 0.0F, 0.01F) &&
                ApproxEqual(paneMemY, 0.0F, 0.01F) &&
                ApproxEqual(liveShared.Snapshot.MapPanePosX, 0.0F, 0.01F) &&
                ApproxEqual(liveShared.Snapshot.MapPanePosY, 0.0F, 0.01F),
            "UpdateZoomedFieldMapFollow updates floored guest FieldMap pan for FieldMap::updatePan without bypassing mapPane dirty flags");

    // Verify FieldMap::calc post-base::calc hook neutralizes Kakariko center snaps
    // right before FieldMap::updatePan commits mapPane/mapPane2 + NW4C dirty bits.
    {
        const uint32_t calcPc = build.FieldMapCalcOrigPc;
        game.Mem.MapRange(build.FieldMapVtable, 0x40U);
        game.Mem.MapRange(calcPc, 0x40U);
        constexpr uint32_t kFakeStack = 0x0FFFF000U;
        game.Mem.MapRange(kFakeStack - 0x40U, 0x80U);
        game.Mem.PutU32(build.FieldMapVtable + 0x0CU, calcPc);
        game.Mem.PutU32(calcPc, 0xE92D4010U);
        game.Mem.PutU32(calcPc + 4U, 0xE1A04000U);
        game.Mem.PutU32(calcPc + 8U, 0xEBF38584U); // bl 0x12c85c
        game.Mem.PutU32(calcPc + 12U, 0xEDD42A98U);
        hooks.Update(game.Mem, cfg);
        Require(hooks.GetStats().FieldMapCalcHookPatched &&
                    game.Mem.GetU32(build.FieldMapVtable + 0x0CU) == AlbwRuntimeHooks::kFieldMapCalcHookPc,
                "FieldMap::calc vtable[3] patched after 4-word prologue verification");
        StarboardCtr::TitleCheatGuestState st{};
        uint32_t stRegs[16]{};
        st.r = stRegs;
        st.r[0] = kFieldMap;
        st.r[4] = 0x11223344U;
        st.r[13] = kFakeStack;
        st.r[14] = 0x00222222U;
        uint32_t nextPc = 0U;
        Require(hooks.ExecuteHook(AlbwRuntimeHooks::kFieldMapCalcHookPc, st, game.Mem, &nextPc) &&
                    st.r[13] == kFakeStack - 8U &&
                    game.Mem.GetU32(kFakeStack - 8U) == 0x11223344U &&
                    game.Mem.GetU32(kFakeStack - 4U) == 0x00222222U &&
                    st.r[4] == kFieldMap &&
                    st.r[14] == AlbwRuntimeHooks::kFieldMapCalcPostBasePc &&
                    nextPc == 0x0012C85CU,
                "FieldMap::calc entry hook pushes {r4,lr} and dispatches base::calc");
        // Simulate base::calc (state_1_calc/state_2_calc) snapping pan to Kakariko center.
        game.Mem.PutF32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanTargetXOffset, 140.0F);
        game.Mem.PutF32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanTargetYOffset, -48.0F);
        game.Mem.PutF32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanCurXOffset, 140.0F);
        game.Mem.PutF32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanCurYOffset, -48.0F);
        game.Mem.PutF32(kFieldMap + AlbwRuntimeHooks::kFieldMapZoomFramesOffset, 1.0F);
        Require(hooks.ExecuteHook(AlbwRuntimeHooks::kFieldMapCalcPostBasePc, st, game.Mem, &nextPc) &&
                    nextPc == calcPc + 12U,
                "FieldMap::calc post-base hook resumes straight into FieldMap::updatePan");
        const float fixedCurX = std::bit_cast<float>(game.Mem.GetU32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanCurXOffset));
        const float fixedCurY = std::bit_cast<float>(game.Mem.GetU32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanCurYOffset));
        const float fixedFrames = std::bit_cast<float>(game.Mem.GetU32(kFieldMap + AlbwRuntimeHooks::kFieldMapZoomFramesOffset));
        Require(ApproxEqual(fixedCurX, panX, 0.01F) &&
                    ApproxEqual(fixedCurY, panY, 0.01F) &&
                    ApproxEqual(fixedFrames, 0.0F, 0.001F),
                "FieldMap::calc post-base hook erases Kakariko center snap before updatePan runs");
    }

    // 7. Direct guest menu hooks (ZoomInAt, ZoomOut, PlacePinAt, OpenWarp,
    //    OpenQuitConfirm -> state 3 -> state 4 caution -> Cancel close) and
    //    BorderPreloadTrigger overlapping anti-thrash hook.
    {
        SyntheticAlbw hookGame(0U);
        MapPlayerData(hookGame);
        const auto& b = AlbwRuntimeHooks::kKnownBuilds[0];
        constexpr uint32_t kUi = 0x0A110000U;
        constexpr uint32_t kMain = 0x0A120000U;
        constexpr uint32_t kFMap = 0x0A130000U;
        constexpr uint32_t kPause = 0x0A140000U;
        constexpr uint32_t kWarp = 0x0A150000U;
        constexpr uint32_t kStack = 0x0A160000U;
        constexpr uint32_t kTrigA = 0x0A170000U;
        constexpr uint32_t kTrigB = 0x0A171000U;
        hookGame.Mem.MapRange(kUi, 0x200U);
        hookGame.Mem.MapRange(kMain, 0x200U);
        hookGame.Mem.MapRange(kFMap, 0x300U);
        hookGame.Mem.MapRange(kPause, 0x200U);
        hookGame.Mem.MapRange(kWarp, 0x200U);
        hookGame.Mem.MapRange(kStack, 0x1000U);
        hookGame.Mem.MapRange(kTrigA, 0x500U);
        hookGame.Mem.MapRange(kTrigB, 0x500U);
        hookGame.Mem.PutU32(b.PauseMenuVtableSlot, b.PauseMenuCalcOrigPc);
        hookGame.Mem.PutU32(b.BorderPreloadTriggerVtableSlot, b.BorderPreloadTriggerCalcOrigPc);
        hookGame.Mem.PutU32(b.UiMgrStaticPtr, kUi);
        hookGame.Mem.PutU32(kUi + AlbwRuntimeHooks::kUiMgrMainSystemOffset, kMain);
        hookGame.Mem.PutU32(kMain + AlbwRuntimeHooks::kMainSystemFieldMapOffset, kFMap);
        hookGame.Mem.PutU32(kUi + AlbwRuntimeHooks::kUiMgrDynamicWidgetOffset, kWarp);
        hookGame.Mem.PutU16(kUi + AlbwRuntimeHooks::kUiMgrDynamicWidgetTypeOffset,
                            AlbwRuntimeHooks::kUiMgrDynamicWidgetWarpMap);
        hookGame.Mem.PutU8(kWarp + AlbwRuntimeHooks::kWarpMapStateCurOffset, 1U);
        hookGame.Mem.PutU32(kFMap, b.FieldMapVtable);
        hookGame.Mem.PutU8(kFMap + AlbwRuntimeHooks::kFieldMapZoomCurOffset, AlbwRuntimeHooks::kFieldMapZoomOutState);

        AlbwRuntimeHooks dh;
        AlbwRuntimeConfig dcfg{};
        detail::ResetMenuStateForTest();
        dh.Update(hookGame.Mem, dcfg);
        (void)detail::MenuTransport().PullGuestToHost(liveShared);
        Require(dh.GetStats().MenuActionHookPatched && dh.GetStats().PreloadHookPatched &&
                    hookGame.Mem.GetU32(b.PauseMenuVtableSlot) == AlbwRuntimeHooks::kMenuActionHookPc &&
                    hookGame.Mem.GetU32(b.BorderPreloadTriggerVtableSlot) == AlbwRuntimeHooks::kPreloadHookPc,
                "Update patches PauseMenu and BorderPreloadTrigger vtable slots on verified builds");

        // 7a. Direct ZoomInAt at (160, 120): writes pan target & invokes FieldMapChangeState(1).
        (void)detail::MenuTransport().PushAction({true, AlbwMenuActionKind::ZoomInAt, 160.0F, 120.0F, 0U});
        StarboardCtr::TitleCheatGuestState st{};
        std::array<uint32_t, 16> regs{};
        st.r = regs.data();
        regs[0] = kPause;
        regs[13] = kStack + 0x800U;
        regs[14] = 0x00123456U;
        uint32_t next = 0U;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, st, hookGame.Mem, &next) &&
                    next == b.FieldMapChangeStatePc && regs[0] == kFMap + AlbwRuntimeHooks::kFieldMapStateMgrOffset &&
                    regs[1] == AlbwRuntimeHooks::kFieldMapZoomingInState &&
                    regs[14] == AlbwRuntimeHooks::kMenuActionResumePc,
                "ZoomInAt invokes StateMgr<FieldMap>::changeState(1) directly with synthetic resume LR");
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &next) &&
                    next == b.PauseMenuCalcOrigPc && regs[0] == kPause && regs[14] == 0x00123456U,
                "ZoomInAt resume restores caller registers and tail-branches to PauseMenu::calc");

        // 7b. Direct PlacePinAt: writes exact map coords on stack -> placePinAnimated -> refresh -> save.
        (void)detail::MenuTransport().PushAction({true, AlbwMenuActionKind::PlacePinAt, 145.0F, 104.0F, 1U});
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, st, hookGame.Mem, &next) &&
                    next == b.FieldMapPlacePinAnimatedPc && regs[0] == kFMap && regs[2] == 1U,
                "PlacePinAt invokes FieldMap::placePinAnimated directly");
        const float px = std::bit_cast<float>(hookGame.Mem.GetU32(regs[1]));
        const float py = std::bit_cast<float>(hookGame.Mem.GetU32(regs[1] + 4U));
        Require(ApproxEqual(px, -15.0F) && ApproxEqual(py, 16.0F),
                "Map centre (145, 104) maps to exact FieldMap coordinates (-15, 16) with zero offset");
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &next) &&
                    next == b.FieldMapRefreshPinStockPc,
                "PlacePinAt chains into FieldMap::refreshPinStock");
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &next) &&
                    next == b.FieldMapSavePinsPc,
                "PlacePinAt chains into FieldMap::savePinsToPlayerData");
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &next) &&
                    next == b.PauseMenuCalcOrigPc && regs[13] == kStack + 0x800U,
                "PlacePinAt restores stack pointer and returns to PauseMenu::calc");

        // 7c. Direct OpenQuitConfirm -> openPauseMenu -> first calc (onEnterOpen) ->
        //     state 3 -> state 4 caution on the exact same frame -> state 6 (SelectOK)
        //     stays open -> state 7 (Cancel) closes and waits for openA==0 && openB==0.
        hookGame.Mem.PutU8(kPause + AlbwRuntimeHooks::kPauseMenuOpenAOffset, 0U);
        hookGame.Mem.PutU8(kPause + AlbwRuntimeHooks::kPauseMenuOpenBOffset, 0U);
        (void)detail::MenuTransport().PushAction({true, AlbwMenuActionKind::OpenQuitConfirm, 0.0F, 0.0F, 0U});
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, st, hookGame.Mem, &next) &&
                    next == b.PauseMenuCanTogglePc,
                "OpenQuitConfirm checks PauseMenu::canTogglePause");
        regs[0] = 1U;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &next) &&
                    next == b.UiMgrOpenPauseMenuPc,
                "OpenQuitConfirm opens PauseMenu when allowed");
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &next) &&
                    next == b.PauseMenuCalcOrigPc && regs[0] == kPause,
                "OpenQuitConfirm runs PauseMenu::calc on the same frame to execute onEnterOpen");
        hookGame.Mem.PutU8(kPause + AlbwRuntimeHooks::kPauseMenuOpenAOffset, 1U);
        hookGame.Mem.PutU8(kPause + AlbwRuntimeHooks::kPauseMenuStateCurOffset, 0U);
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &next) &&
                    next == b.PauseMenuChangeStatePc && regs[1] == 3U,
                "Direct quit jumps state 0 -> 3 (loads caution string and hides pause buttons) on the same frame");
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &next) &&
                    next == b.PauseMenuChangeStatePc && regs[1] == 4U,
                "Direct quit immediately jumps 3 -> 4 (G_CautionWindow_00) on the same frame");
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &next) &&
                    next == b.PauseMenuCalcOrigPc,
                "Direct quit resumes PauseMenu::calc in caution state with zero 3DS pause glimpse");
        // Moving cursor to OK enters state 6 (cState_SelectOK): must NOT cancel!
        hookGame.Mem.PutU8(kPause + AlbwRuntimeHooks::kPauseMenuStateCurOffset, 6U);
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, st, hookGame.Mem, &next) &&
                    next == b.PauseMenuCalcOrigPc,
                "PauseMenu state 6 (cState_SelectOK) stays open and never cancels back to System");
        // Pressing Cancel enters state 7 (cState_BtnOutCancel): closes PauseMenu and immediately
        // reopens our opaque System menu so the closing animation never leaks gameplay/HUD.
        hookGame.Mem.PutU8(kPause + AlbwRuntimeHooks::kPauseMenuStateCurOffset, 7U);
        detail::MenuTransport().ReopenSystemMenu.store(false, std::memory_order_relaxed);
        liveShared.ReopenSystemMenu = false;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, st, hookGame.Mem, &next) &&
                    next == b.UiMgrClosePauseMenuPc &&
                    detail::MenuTransport().ReopenSystemMenu.load(std::memory_order_acquire),
                "Cancelling caution dialog (state 7) immediately reopens System menu and closes PauseMenu");
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &next) &&
                    next == b.PauseMenuCalcOrigPc,
                "Cancel close resumes PauseMenu::calc behind the reopened System menu");
        detail::MenuTransport().ReopenSystemMenu.store(false, std::memory_order_relaxed);
        liveShared.ReopenSystemMenu = false;

        // 7d. Overlapping BorderPreloadTrigger anti-thrash (Kakariko 16 <-> 25).
        hookGame.Mem.PutU8(kTrigA + AlbwRuntimeHooks::kPreloadTriggerWorldOffset, 0U);
        hookGame.Mem.PutU32(kTrigA + AlbwRuntimeHooks::kPreloadTriggerAreaOffset, 16U);
        hookGame.Mem.PutU8(kTrigB + AlbwRuntimeHooks::kPreloadTriggerWorldOffset, 0U);
        hookGame.Mem.PutU32(kTrigB + AlbwRuntimeHooks::kPreloadTriggerAreaOffset, 25U);
        hookGame.Mem.PutU32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrPrefetchArchiveOffset, 0x0A190000U);
        hookGame.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrPrefetchWorldOffset, 0U);
        hookGame.Mem.PutU32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrPrefetchAreaOffset, 16U);
        regs[0] = kTrigA;
        regs[14] = 0x00222222U;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kPreloadHookPc, st, hookGame.Mem, &next) &&
                    next == b.BorderPreloadTriggerCalcOrigPc,
                "Matching active trigger (area 16) runs normally");
        regs[0] = kTrigB;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kPreloadHookPc, st, hookGame.Mem, &next) &&
                    next == 0x00222222U && dh.GetStats().PreloadThrashSuppressed == 1U,
                "Competing overlapping trigger (area 25) is suppressed while area 16 trigger is active");

        // 7e. Zoomed Kakariko static 16px sprite never spawns a phantom Objective X,
        //     and indoor visits preserve a previously confirmed overworld Objective X.
        AlbwMenuShared objTest{};
        objTest.Snapshot.PlayerValid = true;
        objTest.Snapshot.World = 0;
        objTest.Snapshot.PosX = 12.0F;
        objTest.Snapshot.PosZ = 50.5F;
        StarboardCtr::TitleOverlayInput oin{};
        oin.Seconds = 1.0;
        oin.LowerMarks[0] = {kAlbwProbeMapPicture, -134.0F, -248.0F, 378.0F, 264.0F}; // zoomed 512px
        oin.LowerMarks[1] = {kAlbwProbeMapObjective, 120.0F, 80.0F, 134.0F, 94.0F};    // 14px Kakariko icon
        oin.LowerMarkCount = 2U;
        (void)AlbwMenuHandleInput(objTest, oin);
        Require(!objTest.Menu.Objective.Known,
                "Zoomed-in map icon never creates a phantom Objective X in Kakariko");
        objTest.Menu.Objective = {true, 40.0F, -20.0F};
        objTest.Snapshot.World = 2; // enter house
        oin.LowerMarks[0] = {kAlbwProbeMapPicture, 17.0F, -24.0F, 273.0F, 232.0F};
        oin.LowerMarkCount = 1U;
        for (int f = 0; f < 15; ++f) {
            oin.Seconds = 2.0 + f * 0.02;
            (void)AlbwMenuHandleInput(objTest, oin);
        }
        Require(objTest.Menu.Objective.Known && ApproxEqual(objTest.Menu.Objective.X, 40.0F),
                "Entering a house preserves the overworld Objective X for zoomed-in outdoor return");

        // 7f. 1-frame LowerHudPresent dip never flashes the minimap away while
        //     LowerShaded still hides immediately so dark lower shades never show.
        AlbwMenuShared deb{};
        deb.Snapshot.PlayerValid = true;
        deb.Snapshot.World = 0;
        StarboardCtr::TitleOverlayInput din{};
        din.Seconds = 10.0;
        din.LowerHudPresent = true;
        din.LowerMarks[0] = {kAlbwProbeMapPicture, 17.0F, -24.0F, 273.0F, 232.0F};
        din.LowerMarkCount = 1U;
        (void)AlbwMenuHandleInput(deb, din);
        Require(AlbwMinimapUp(deb), "Minimap is up during normal play");
        din.LowerHudPresent = false;
        din.Seconds = 10.02;
        (void)AlbwMenuHandleInput(deb, din);
        Require(AlbwMinimapUp(deb), "1-frame LowerHudPresent blink keeps minimap up without flashing");
        din.LowerHudPresent = true;
        din.LowerMarks[1] = {kAlbwProbeLowerShade, 0.0F, 0.0F, 320.0F, 240.0F};
        din.LowerMarkCount = 2U;
        din.Seconds = 10.04;
        (void)AlbwMenuHandleInput(deb, din);
        Require(!AlbwMinimapUp(deb), "LowerShaded still hides minimap immediately under dark shade");

        // 7g. Pressing B on Full Map while PinMenuWindow is open dismisses ONLY
        //     the pin popup (ClosePinMenu writes +0x0E = 4) and keeps Map open.
        AlbwMenuShared pinClose{};
        pinClose.Snapshot.PlayerValid = true;
        pinClose.Snapshot.World = 0;
        pinClose.Snapshot.PinMenuOpen = true;
        pinClose.Menu.Open = true;
        pinClose.Menu.Tab = AlbwMenuTab::Map;
        StarboardCtr::TitleOverlayInput pinIn{};
        pinIn.Seconds = 12.0;
        pinIn.Pressed = StarboardCtr::TitleOverlayButton::B;
        (void)AlbwMenuHandleInput(pinClose, pinIn);
        Require(pinClose.Menu.Open && pinClose.Menu.Tab == AlbwMenuTab::Map &&
                    pinClose.Action.Pending && pinClose.Action.Kind == AlbwMenuActionKind::ClosePinMenu,
                "B with pin popup open queues ClosePinMenu and keeps the Map open");
        constexpr uint32_t kPinMenuAddr = 0x0A125400U;
        hookGame.Mem.PutU32(kUiMgr + AlbwRuntimeHooks::kUiMgrPinMenuOffset, kPinMenuAddr);
        hookGame.Mem.PutU8(kPinMenuAddr + 0x0DU, 3U);
        hookGame.Mem.PutU8(kPinMenuAddr + 0x0EU, 3U);
        AlbwRuntimeConfig pinCfg{};
        dh.Update(hookGame.Mem, pinCfg);
        (void)detail::MenuTransport().PullGuestToHost(detail::MenuShared());
        Require(detail::MenuShared().Snapshot.PinMenuOpen,
                "Update reads PinMenuOpen from UiMgr + 0xA0");
        (void)detail::MenuTransport().PushAction(pinClose.Action);
        regs[0] = kPause;
        regs[14] = 0x00440020U;
        uint32_t pinCloseNext = 0U;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, st, hookGame.Mem, &pinCloseNext),
                "ClosePinMenu hook executes");
        uint8_t nextPinState = 0U;
        Require(hookGame.Mem.Read8(kPinMenuAddr + 0x0EU, &nextPinState) && nextPinState == 4U,
                "ClosePinMenu sets PinMenuWindow nextState to 4 (native close anim)");
        hookGame.Mem.PutU8(kPinMenuAddr + 0x0DU, 4U);
        dh.Update(hookGame.Mem, pinCfg);
        (void)detail::MenuTransport().PullGuestToHost(detail::MenuShared());
        Require(!detail::MenuShared().Snapshot.PinMenuOpen && detail::MenuShared().Snapshot.PinMenuActive,
                "PinMenuOpen clears while PinMenuActive stays true during state 4 close anim");
        hookGame.Mem.PutU8(kPinMenuAddr + 0x0DU, 0U);
        hookGame.Mem.PutU8(kPinMenuAddr + 0x0EU, 0U);
        dh.Update(hookGame.Mem, pinCfg);
        (void)detail::MenuTransport().PullGuestToHost(detail::MenuShared());
        Require(!detail::MenuShared().Snapshot.PinMenuActive,
                "PinMenuActive clears once PinMenuWindow returns to closed state 0");
        pinClose.Snapshot.PinMenuOpen = false;
        pinClose.Action = {};
        (void)AlbwMenuHandleInput(pinClose, pinIn);
        Require(!pinClose.Menu.Open, "Pressing B once pin popup is closed exits the Map cleanly");

        // 7h. Live corner minimap zoom during overworld gameplay: ZR zooms in on
        //     Link, ZL zooms back out (direct FieldMap state actions).
        AlbwMenuShared liveZoom{};
        liveZoom.Snapshot.PlayerValid = true;
        liveZoom.Snapshot.World = 0;
        liveZoom.Snapshot.PosX = 20.0F;
        liveZoom.Snapshot.PosZ = -10.0F;
        StarboardCtr::TitleOverlayInput lzIn{};
        lzIn.Seconds = 20.0;
        lzIn.LowerHudPresent = true;
        lzIn.LowerMarks[0] = {kAlbwProbeMapPicture, 17.0F, -24.0F, 273.0F, 232.0F};
        lzIn.LowerMarkCount = 1U;
        lzIn.Pressed = StarboardCtr::TitleOverlayButton::ZR;
        const auto lzResIn = AlbwMenuHandleInput(liveZoom, lzIn);
        Require(!liveZoom.Menu.Open && liveZoom.Action.Pending &&
                    liveZoom.Action.Kind == AlbwMenuActionKind::ZoomInAt &&
                    (lzResIn.SwallowButtons & StarboardCtr::TitleOverlayButton::ZR) != 0U,
                "Live ZR with zoomed-out corner minimap queues ZoomInAt around Link");
        liveZoom.Action = {};
        lzIn.Seconds = 21.0;
        lzIn.LowerMarks[0] = {kAlbwProbeMapPicture, -110.0F, -150.0F, 402.0F, 362.0F}; // 512px zoomed
        lzIn.Pressed = StarboardCtr::TitleOverlayButton::ZL;
        const auto lzResOut = AlbwMenuHandleInput(liveZoom, lzIn);
        Require(!liveZoom.Menu.Open && liveZoom.Action.Pending &&
                    liveZoom.Action.Kind == AlbwMenuActionKind::ZoomOut &&
                    (lzResOut.SwallowButtons & StarboardCtr::TitleOverlayButton::ZL) != 0U,
                "Live ZL with zoomed-in corner minimap queues ZoomOut");

        // 7i. EventDialogLatched prevents 1-frame minimap flicker when LowerShaded
        //     blinks off during an active dialogue event before DialogVisible rises.
        AlbwMenuShared dlgLatch{};
        dlgLatch.Snapshot.PlayerValid = true;
        dlgLatch.Snapshot.World = 0;
        StarboardCtr::TitleOverlayInput dlIn{};
        dlIn.Seconds = 30.0;
        dlIn.LowerHudPresent = true;
        dlIn.LowerMarks[0] = {kAlbwProbeMapPicture, 17.0F, -24.0F, 273.0F, 232.0F};
        dlIn.LowerMarkCount = 1U;
        (void)AlbwMenuHandleInput(dlgLatch, dlIn);
        Require(AlbwMinimapUp(dlgLatch), "Minimap is up before dialogue event");
        dlgLatch.Snapshot.EventActive = true;
        dlIn.Seconds = 30.05;
        dlIn.LowerMarks[1] = {kAlbwProbeLowerShade, 0.0F, 0.0F, 320.0F, 240.0F};
        dlIn.LowerMarkCount = 2U;
        (void)AlbwMenuHandleInput(dlgLatch, dlIn);
        Require(!AlbwMinimapUp(dlgLatch) && dlgLatch.Menu.EventDialogLatched,
                "LowerShaded during EventActive hides minimap and latches EventDialogLatched");
        dlIn.Seconds = 30.07;
        dlIn.LowerMarkCount = 1U; // Shade briefly drops before DialogVisible turns true
        (void)AlbwMenuHandleInput(dlgLatch, dlIn);
        Require(!AlbwMinimapUp(dlgLatch),
                "Minimap stays hidden (zero 1-frame flash) if shade drops mid-event");
        dlgLatch.Snapshot.EventActive = false;
        dlIn.Seconds = 31.0;
        (void)AlbwMenuHandleInput(dlgLatch, dlIn);
        Require(AlbwMinimapUp(dlgLatch) && !dlgLatch.Menu.EventDialogLatched,
                "Minimap returns cleanly once the dialogue event finishes");

        // 7j. Pulsing objective X (>16.5px at peak pulse or 1-frame occlusion) stays
        //     tracked and never clears on a single frame.
        AlbwMenuShared objPulse{};
        objPulse.Snapshot.PlayerValid = true;
        objPulse.Snapshot.World = 0;
        objPulse.Snapshot.PosX = 0.0F;
        objPulse.Snapshot.PosZ = 0.0F;
        StarboardCtr::TitleOverlayInput opIn{};
        opIn.Seconds = 40.0;
        opIn.LowerHudPresent = true;
        opIn.LowerMarks[0] = {kAlbwProbeMapPicture, 17.0F, -24.0F, 273.0F, 232.0F};
        opIn.LowerMarks[1] = {kAlbwProbeMapObjective, 210.0F, 70.0F, 224.0F, 84.0F}; // 14px pulsing
        opIn.LowerMarkCount = 2U;
        (void)AlbwMenuHandleInput(objPulse, opIn);
        Require(objPulse.Menu.Objective.Known, "14px pulsing cross confirms objective");
        opIn.Seconds = 40.02;
        opIn.LowerMarks[1] = {kAlbwProbeMapObjective, 208.0F, 68.0F, 226.0F, 86.0F}; // 18px pulse peak
        (void)AlbwMenuHandleInput(objPulse, opIn);
        Require(objPulse.Menu.Objective.Known && objPulse.Menu.MapView.MarkCount == 1U,
                "18px pulse peak stays live (never falls back to dark circle)");
        opIn.Seconds = 40.04;
        opIn.LowerMarks[1] = {kAlbwProbeMapObjective, 209.0F, 69.0F, 225.0F, 85.0F}; // 16px peak
        (void)AlbwMenuHandleInput(objPulse, opIn);
        Require(objPulse.Menu.Objective.Known && objPulse.Menu.MapView.MarkCount == 1U,
                "16px pulse peak stays live on confirmed objective");

        // 7k. Frame-0 region-crossing grace: AlbwMinimapUp stays true even if
        //     EventActive rises before HandleInput runs for that frame.
        AlbwMenuShared regCross{};
        regCross.Snapshot.PlayerValid = true;
        regCross.Snapshot.World = 0;
        StarboardCtr::TitleOverlayInput rcIn{};
        rcIn.Seconds = 50.0;
        rcIn.LowerHudPresent = true;
        rcIn.LowerMarks[0] = {kAlbwProbeMapPicture, 17.0F, -24.0F, 273.0F, 232.0F};
        rcIn.LowerMarkCount = 1U;
        (void)AlbwMenuHandleInput(regCross, rcIn);
        Require(AlbwMinimapUp(regCross), "Minimap steady before region crossing");
        regCross.Snapshot.EventActive = true;
        Require(AlbwMinimapUp(regCross),
                "Frame-0 EventActive rise before HandleInput must not flash minimap off");

        // 7l. ReopenSystemMenu returns straight to System tab after Return to Title Cancel.
        AlbwMenuShared rtt{};
        rtt.Snapshot.PlayerValid = true;
        rtt.Snapshot.World = 0;
        rtt.ReopenSystemMenu = true;
        StarboardCtr::TitleOverlayInput rttIn{};
        rttIn.Seconds = 60.0;
        rttIn.LowerHudPresent = true;
        const auto rttRes = AlbwMenuHandleInput(rtt, rttIn);
        Require(!rtt.ReopenSystemMenu && rtt.Menu.Open && rtt.Menu.Tab == AlbwMenuTab::System &&
                    rtt.Menu.SystemCursor == 2 && !rttRes.HoldsGuest && rtt.WantWorldPause,
                "ReopenSystemMenu opens native System tab cleanly once gameplay resumes");

        // 7m. AlbwInvertLowerPopupTouch inverts left D-cap delete button coordinates.
        StarboardCtr::TitleOverlayInput popIn{};
        popIn.LowerPopupActive = true;
        popIn.LowerPopupSrcLeft = 100.0F;
        popIn.LowerPopupSrcTop = 80.0F;
        popIn.LowerPopupSrcRight = 200.0F;
        popIn.LowerPopupSrcBottom = 130.0F;
        popIn.LowerPopupDstLeft = 120.0F;
        popIn.LowerPopupDstTop = 99.0F;
        popIn.LowerPopupDstRight = 182.0F;
        popIn.LowerPopupDstBottom = 130.0F;
        float tx = 101.4F;
        float ty = 114.5F;
        AlbwInvertLowerPopupTouch(popIn, &tx, &ty);
        Require(ApproxEqual(tx, 70.0F, 0.25F) && ApproxEqual(ty, 105.0F, 0.25F),
                "AlbwInvertLowerPopupTouch must invert clicks on left-side white D-cap button");

        // 7n. DungeonMap auto-resets to Link's current floor when closing full map.
        for (const auto& build : AlbwRuntimeHooks::kKnownBuilds) {
            Require(build.DungeonMapVtable != 0U && build.DungeonMapResetToPlayerFloorPc != 0U,
                    "Every region build table must define DungeonMap vtable and resetToPlayerFloor PC");
        }
        constexpr uint32_t kDungeonMapAddr = 0x0A126800U;
        hookGame.Mem.PutU32(kMainSys + 0x160U, kDungeonMapAddr);
        hookGame.Mem.PutU32(kDungeonMapAddr, AlbwRuntimeHooks::kKnownBuilds[0].DungeonMapVtable);
        hookGame.Mem.PutU8(kDungeonMapAddr + AlbwRuntimeHooks::kDungeonMapActiveOffset, 1U);
        hookGame.Mem.PutU8(kDungeonMapAddr + AlbwRuntimeHooks::kDungeonMapPlayerFloorOffset, 1U);
        hookGame.Mem.PutU8(kDungeonMapAddr + AlbwRuntimeHooks::kDungeonMapSelectedFloorOffset, 2U);
        hookGame.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset,
                           static_cast<uint8_t>(kAlbwFirstDungeonWorld));
        detail::MenuShared().Action = {};
        detail::MenuShared().Menu.Open = false;
        detail::MenuShared().Menu.CloseToMinimap = false;
        detail::MenuTransport().PublishHostMenu(detail::MenuShared());
        dh.Update(hookGame.Mem, dcfg);
        (void)detail::MenuTransport().PullGuestToHost(detail::MenuShared());
        regs[0] = kPause;
        regs[14] = 0x00440020U;
        uint32_t dngNext = 0U;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, st, hookGame.Mem, &dngNext) &&
                    dngNext == AlbwRuntimeHooks::kKnownBuilds[0].DungeonMapResetToPlayerFloorPc &&
                    regs[0] == kDungeonMapAddr &&
                    regs[14] == AlbwRuntimeHooks::kMenuActionResumePc,
                "Closing map in a dungeon invokes DungeonMap::resetToPlayerFloor when viewing another floor");
        uint32_t dngResumed = 0U;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &dngResumed) &&
                    dngResumed == AlbwRuntimeHooks::kKnownBuilds[0].PauseMenuCalcOrigPc,
                "DungeonMap::resetToPlayerFloor resumes cleanly into PauseMenu::calc");
        dngNext = 0U;
        regs[0] = kPause;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, st, hookGame.Mem, &dngNext) &&
                    dngNext == AlbwRuntimeHooks::kKnownBuilds[0].PauseMenuCalcOrigPc,
                "DungeonMap floor reset debounces repeated calls for the same floor pair");
        hookGame.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
        dh.Update(hookGame.Mem, dcfg);

        // 7o. Irene's Bell Fast Travel invokes UiMgr::canOpenMenu -> PlayerMgr::tryUseBell
        //     -> StateMgr<MainSystem>::changeState(1U), NOT state 4 (Items), widens
        //     cStep_WarpOpen's 1-tick grace counter to -4 for Link_Bell (163), auto-zooms
        //     out FieldMap if zoomed in, retries transient rejections, and reads Weather
        //     Vane screen focus for cursor snap.
        for (const auto& build : AlbwRuntimeHooks::kKnownBuilds) {
            Require(build.PlayerMgrTryUseBellPc != 0U && build.UiMgrCanOpenWarpPc != 0U,
                    "Every region build table must define PlayerMgr::tryUseBell and UiMgr::canOpenMenu");
        }
        Require(AlbwRuntimeHooks::kMainSystemStateWarp == 1U,
                "MainSystem Fast Travel state must be 1 (Irene's Bell), not 4 (Items)");
        hookGame.Mem.PutU8(kFMap + AlbwRuntimeHooks::kFieldMapZoomCurOffset,
                           AlbwRuntimeHooks::kFieldMapZoomOutState);
        hookGame.Mem.PutU8(kMainSys + AlbwRuntimeHooks::kMainSystemStateCurOffset, 0U);
        constexpr uint32_t kActionCtrlAddr = 0x0A158000U;
        hookGame.Mem.MapRange(kActionCtrlAddr, 0x40U);
        hookGame.Mem.PutU32(SyntheticAlbw::kPlayerAction + AlbwRuntimeHooks::kPlayerActionCtrlOffset,
                            kActionCtrlAddr);
        hookGame.Mem.PutS16(kActionCtrlAddr + AlbwRuntimeHooks::kPlayerActionCtrlPendingOffset,
                            AlbwRuntimeHooks::kPlayerActionLinkBellId);
        hookGame.Mem.PutU16(kMainSys + AlbwRuntimeHooks::kMainSystemWarpOpenCounterOffset, 0U);
        detail::MenuShared().Menu.Open = true;
        detail::MenuShared().Menu.Tab = AlbwMenuTab::Map;
        detail::MenuTransport().PublishHostMenu(detail::MenuShared());
        detail::MenuTransport().WarpRejected.store(false, std::memory_order_relaxed);
        (void)detail::MenuTransport().PushAction({true, AlbwMenuActionKind::OpenWarp, 0.0F, 0.0F, 0U});
        regs[0] = kPause;
        regs[14] = 0x00440030U;
        uint32_t warpNext = 0U;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, st, hookGame.Mem, &warpNext) &&
                    warpNext == b.UiMgrCanOpenWarpPc && regs[0] == kUi,
                "OpenWarp first checks UiMgr::canOpenMenu");
        regs[0] = 1U;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &warpNext) &&
                    warpNext == b.PlayerMgrTryUseBellPc && regs[0] == SyntheticAlbw::kPlayerMgr,
                "OpenWarp invokes PlayerMgr::tryUseBell with PlayerMgr*");
        regs[0] = 1U;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &warpNext) &&
                    warpNext == b.MainSystemChangeStatePc &&
                    regs[0] == kMainSys + AlbwRuntimeHooks::kMainSystemStateMgrOffset &&
                    regs[1] == 1U,
                "OpenWarp transitions MainSystem into state 1 (Fast Travel) after tryUseBell succeeds");
        // Simulate MainSystem entering cState_Warp (1) -> cStep_WarpOpen (8) with counter=0.
        hookGame.Mem.PutU8(kMainSys + AlbwRuntimeHooks::kMainSystemStateCurOffset,
                           AlbwRuntimeHooks::kMainSystemStateWarp);
        hookGame.Mem.PutU8(kMainSys + AlbwRuntimeHooks::kMainSystemStepCurOffset,
                           AlbwRuntimeHooks::kMainSystemStepWarpOpen);
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &warpNext) &&
                    warpNext == b.PauseMenuCalcOrigPc,
                "OpenWarp restores PauseMenu::calc cleanly");
        Require(static_cast<int16_t>(
                    hookGame.Mem.GetU16(kMainSys + AlbwRuntimeHooks::kMainSystemWarpOpenCounterOffset)) ==
                    AlbwRuntimeHooks::kWarpOpenGraceCounterInit,
                "OpenWarp widens cStep_WarpOpen counter to -4 (5 ticks) for Link_Bell (163)");

        // 7o-2. Pressing Fast Travel while FieldMap is zoomed in (state 2) triggers
        //       FieldMap ZoomOut (state 3), keeps OpenWarp pending during zoom-out,
        //       and fires UiMgr::canOpenMenu on the very first frame state == 0.
        hookGame.Mem.PutU8(kMainSys + AlbwRuntimeHooks::kMainSystemStateCurOffset, 0U);
        hookGame.Mem.PutU8(kFMap + AlbwRuntimeHooks::kFieldMapZoomCurOffset,
                           AlbwRuntimeHooks::kFieldMapZoomedState);
        (void)detail::MenuTransport().PushAction({true, AlbwMenuActionKind::OpenWarp, 0.0F, 0.0F, 0U});
        regs[0] = kPause;
        regs[14] = 0x00440034U;
        warpNext = 0U;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, st, hookGame.Mem, &warpNext) &&
                    warpNext == b.FieldMapChangeStatePc &&
                    regs[0] == kFMap + AlbwRuntimeHooks::kFieldMapStateMgrOffset &&
                    regs[1] == AlbwRuntimeHooks::kFieldMapZoomingOutState &&
                    detail::MenuTransport().HasPendingAction() &&
                    detail::MenuTransport().PendingActionKind() == AlbwMenuActionKind::OpenWarp,
                "OpenWarp from zoomed-in FieldMap auto-zooms out first while keeping OpenWarp pending");
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &warpNext) &&
                    warpNext == b.PauseMenuCalcOrigPc,
                "Zoom-out prep resumes PauseMenu::calc cleanly");
        hookGame.Mem.PutU8(kFMap + AlbwRuntimeHooks::kFieldMapZoomCurOffset,
                           AlbwRuntimeHooks::kFieldMapZoomingOutState);
        regs[0] = kPause;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, st, hookGame.Mem, &warpNext) &&
                    warpNext == b.PauseMenuCalcOrigPc &&
                    detail::MenuTransport().HasPendingAction() &&
                    !detail::MenuTransport().WarpRejected.load(std::memory_order_acquire),
                "OpenWarp waits cleanly while FieldMap is still zooming out");
        hookGame.Mem.PutU8(kFMap + AlbwRuntimeHooks::kFieldMapZoomCurOffset,
                           AlbwRuntimeHooks::kFieldMapZoomOutState);
        regs[0] = kPause;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, st, hookGame.Mem, &warpNext) &&
                    warpNext == b.UiMgrCanOpenWarpPc,
                "OpenWarp fires immediately once FieldMap settles to ZoomOut (state 0)");
        // 7o-3. Transient PlayerMgr::tryUseBell == 0 while Map is open retries cleanly
        //       instead of dropping press #1 and succeeds on the next tick.
        regs[0] = 1U;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &warpNext) &&
                    warpNext == b.PlayerMgrTryUseBellPc,
                "OpenWarp proceeds to PlayerMgr::tryUseBell");
        regs[0] = 0U;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &warpNext) &&
                    warpNext == b.PauseMenuCalcOrigPc &&
                    detail::MenuTransport().HasPendingAction() &&
                    detail::MenuTransport().PendingActionKind() == AlbwMenuActionKind::OpenWarp &&
                    !detail::MenuTransport().WarpRejected.load(std::memory_order_acquire),
                "Transient tryUseBell == 0 re-queues OpenWarp instead of rejecting first press");
        regs[0] = kPause;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, st, hookGame.Mem, &warpNext) &&
                    warpNext == b.UiMgrCanOpenWarpPc,
                "Retried OpenWarp re-enters UiMgr::canOpenMenu on next tick");
        regs[0] = 1U;
        (void)dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &warpNext);
        regs[0] = 1U;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &warpNext) &&
                    warpNext == b.MainSystemChangeStatePc,
                "Retried OpenWarp transitions MainSystem to Fast Travel once tryUseBell returns 1");
        (void)dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &warpNext);

        // 7o-4. WarpMap Weather Vane focus reads nearest unlocked vane screen coords
        //       and AlbwMenuHandleInput snaps the Fast Travel cursor right onto it.
        constexpr uint32_t kVane0Addr = 0x0A159000U;
        constexpr uint32_t kVane1Addr = 0x0A159200U;
        hookGame.Mem.MapRange(kVane0Addr, 0x100U);
        hookGame.Mem.MapRange(kVane1Addr, 0x100U);
        hookGame.Mem.PutU8(kMainSys + AlbwRuntimeHooks::kMainSystemStateCurOffset,
                           AlbwRuntimeHooks::kMainSystemStateWarp);
        hookGame.Mem.PutU8(kWarp + AlbwRuntimeHooks::kWarpMapStateCurOffset, 1U);
        hookGame.Mem.PutS16(kWarp + AlbwRuntimeHooks::kWarpMapSelectedVaneOffset, -1);
        hookGame.Mem.PutU32(kWarp + AlbwRuntimeHooks::kWarpMapUnlockedCountOffset, 2U);
        hookGame.Mem.PutU32(kWarp + AlbwRuntimeHooks::kWarpMapSortedIndicesOffset, 0U);
        hookGame.Mem.PutU32(kWarp + AlbwRuntimeHooks::kWarpMapSortedIndicesOffset + 4U, 1U);
        hookGame.Mem.PutU32(kWarp + AlbwRuntimeHooks::kWarpMapIconsArrayOffset, kVane0Addr);
        hookGame.Mem.PutU32(kWarp + AlbwRuntimeHooks::kWarpMapIconsArrayOffset + 4U, kVane1Addr);
        // Vane 0 far at world (80, 80) -> layout (74, -37) => screen (234, 157).
        hookGame.Mem.PutF32(kVane0Addr + AlbwRuntimeHooks::kWarpPointIconLayoutXOffset, 74.0F);
        hookGame.Mem.PutF32(kVane0Addr + AlbwRuntimeHooks::kWarpPointIconLayoutYOffset, -37.0F);
        hookGame.Mem.PutF32(kVane0Addr + AlbwRuntimeHooks::kWarpPointIconWorldXOffset, 80.0F);
        hookGame.Mem.PutF32(kVane0Addr + AlbwRuntimeHooks::kWarpPointIconWorldZOffset, 80.0F);
        // Vane 1 close to Link at world (0, 0) -> layout (20, 17) => screen (180, 103).
        hookGame.Mem.PutF32(kVane1Addr + AlbwRuntimeHooks::kWarpPointIconLayoutXOffset, 20.0F);
        hookGame.Mem.PutF32(kVane1Addr + AlbwRuntimeHooks::kWarpPointIconLayoutYOffset, 17.0F);
        hookGame.Mem.PutF32(kVane1Addr + AlbwRuntimeHooks::kWarpPointIconWorldXOffset, 0.0F);
        hookGame.Mem.PutF32(kVane1Addr + AlbwRuntimeHooks::kWarpPointIconWorldZOffset, 0.0F);
        hookGame.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, 4.0F);
        hookGame.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 4.0F);
        dh.Update(hookGame.Mem, dcfg);
        (void)detail::MenuTransport().PullGuestToHost(detail::MenuShared());
        Require(detail::MenuShared().Snapshot.WarpFocusValid &&
                    ApproxEqual(detail::MenuShared().Snapshot.WarpFocusX, 180.0F, 0.5F) &&
                    ApproxEqual(detail::MenuShared().Snapshot.WarpFocusY, 103.0F, 0.5F),
                "WarpMap focus selects the nearest unlocked Weather Vane screen coordinates");
        AlbwMenuShared snapTest{};
        snapTest.Menu.Open = true;
        snapTest.Menu.Tab = AlbwMenuTab::Map;
        snapTest.Menu.MapCursorX = 155.0F;
        snapTest.Menu.MapCursorY = 109.0F;
        snapTest.Snapshot.PlayerValid = true;
        snapTest.Snapshot.World = 0;
        snapTest.Snapshot.WarpActive = true;
        snapTest.Snapshot.WarpMapState = 1U;
        snapTest.Snapshot.WarpFocusValid = true;
        snapTest.Snapshot.WarpFocusX = 180.0F;
        snapTest.Snapshot.WarpFocusY = 103.0F;
        StarboardCtr::TitleOverlayInput snapIn{};
        snapIn.Seconds = 70.0;
        snapIn.LowerHudPresent = true;
        (void)AlbwMenuHandleInput(snapTest, snapIn);
        Require(ApproxEqual(snapTest.Menu.MapCursorX, 180.0F, 0.5F) &&
                    ApproxEqual(snapTest.Menu.MapCursorY, 103.0F, 0.5F),
                "Fast Travel snaps cursor onto Weather Vane when WarpMap becomes interactive");
        hookGame.Mem.PutU8(kMainSys + AlbwRuntimeHooks::kMainSystemStateCurOffset, 0U);
        detail::MenuShared().Menu.Open = false;
        detail::MenuShared().Action = {};
        detail::MenuTransport().PublishHostMenu(detail::MenuShared());

        // 7p. Map header BellPill fits "(Y) [bell] Fast Travel" with clear separation from Menu pill,
        //     and HUD LowerHudRegions place [Y] left of [X] (matching Switch layout + native Items menu).
        const auto mapLayout = AlbwComputeMenuLayout(1280.0F, 720.0F, 0, AlbwMenuTab::Map);
        Require(mapLayout.BellPill.W >= 196.0F &&
                    mapLayout.BellPill.X + mapLayout.BellPill.W + 10.0F <= mapLayout.SwitchPill.X,
                "Fast Travel pill has full width for text + icon without overlapping Menu pill");
        const auto albwProfile = SelectProfile(0x00040000000EC400ULL);
        Require(albwProfile.LowerHudRegionCount == 3U &&
                    albwProfile.LowerHudRegions[0].DialogReaction == Sm3dlNativeGame::HudDialogReaction::None &&
                    albwProfile.LowerHudRegions[0].DialogNudgeY == 0.0F &&
                    albwProfile.LowerHudRegions[1].TargetX == 384.0F &&
                    albwProfile.LowerHudRegions[2].TargetX == 356.0F &&
                    albwProfile.LowerHudRegions[2].AlignXWhenRegionMask == (1U << 1U) &&
                    albwProfile.LowerHudRegions[2].AbsentTargetX == 384.0F &&
                    albwProfile.OverlayDisableVirtualCursor,
                "HUD places [Y] snugly left of [X] and disables virtual touch cursor on File Select");

        // 7q. TitleHooks: DefaultTriggersAsShoulders, ButtonMapActionLabels,
        //     67 built-in BootPrewarmTextures (27 blocking UI + 40 background world),
        //     HiddenUntilPressed HoldPlus CutsceneSkip with Zelda Gold accent,
        //     and crisp vector body font in Settings.
        RegisterTitleHooks();
        const auto& hooksReg = StarboardCtr::GetTitleHooks();
        size_t blockingUiSeeds = 0U;
        size_t nonBlockingWorldSeeds = 0U;
        bool hasCrestOrbSeeds = false;
        size_t crestOrbMatches = 0U;
        for (size_t i = 0U; i < hooksReg.BootPrewarmTextures.size(); ++i) {
            const auto& seed = hooksReg.BootPrewarmTextures[i];
            if (seed.UiTexture && seed.Blocking) {
                ++blockingUiSeeds;
            } else if (!seed.UiTexture && !seed.Blocking) {
                ++nonBlockingWorldSeeds;
            }
            if ((seed.Hash == 0x2a36c7a25b119109ULL ||
                 seed.Hash == 0x9ae958ab1514bf12ULL ||
                 seed.Hash == 0xf30cf89997f8c106ULL) &&
                seed.Width == 64U && seed.Height == 64U && seed.NativeFormat == 13U &&
                seed.UiTexture && seed.Blocking && i < 27U) {
                ++crestOrbMatches;
            }
        }
        hasCrestOrbSeeds = (crestOrbMatches == 3U);
        Require(hooksReg.DefaultTriggersAsShoulders &&
                    hooksReg.ButtonMapActionLabels[4] == "L (Boots)" &&
                    hooksReg.ButtonMapActionLabels[5] == "R (Shield)" &&
                    hooksReg.ButtonMapActionLabels[6] == "ZL (Map Out)" &&
                    hooksReg.ButtonMapActionLabels[7] == "ZR (Map In)" &&
                    hooksReg.BootPrewarmTextures.size() == 67U &&
                    blockingUiSeeds == 27U && nonBlockingWorldSeeds == 40U &&
                    hasCrestOrbSeeds &&
                    !hooksReg.MenuTheme.UseGameTitleFont &&
                    !hooksReg.MenuTheme.UseGameOverlayTitleFont &&
                    !hooksReg.MenuTheme.PreferGameBodyFont &&
                    hooksReg.CutsceneSkip.Enabled() &&
                    hooksReg.CutsceneSkip.ConsumePlusWhileActive &&
                    hooksReg.CutsceneSkip.HiddenUntilPressed &&
                    hooksReg.CutsceneSkip.AccentRgba32 == StarboardCtr::kCutsceneSkipAccentGold,
                "TitleHooks configure triggers, button labels, 67 boot prewarm seeds (27 blocking UI + 40 world), HiddenUntilPressed HoldPlus CutsceneSkip, and crisp Settings vector title font");

        // 7r. Exact FieldMap->mapPane minimap centring zoomed out, mid-zoom, and zoomed in,
        //     plus multiple (2+) simultaneous objective X markers surviving zoom-in without drop.
        {
            // Multi-objective rim X test assumes no RomFS atlas is currently warming/uploaded.
            detail::ShutdownMenuAssetWarmWorker();
            AlbwMenuShared multi{};
            multi.Snapshot.PlayerValid = true;
            multi.Snapshot.World = 0;
            multi.Snapshot.PosX = 20.0F;
            multi.Snapshot.PosZ = -10.0F;
            multi.Snapshot.MapPaneValid = true;
            multi.Snapshot.MapZoomState = 0U;
            multi.Snapshot.MapPanePosX = 0.0F;
            multi.Snapshot.MapPanePosY = 0.0F;
            multi.Snapshot.MapPaneScaleX = kAlbwMapZoomOutScale;
            multi.Snapshot.MapPaneScaleY = kAlbwMapZoomOutScale;

            StarboardCtr::TitleOverlayInput mo{};
            mo.Seconds = 100.0;
            mo.LowerHudPresent = true;
            mo.LowerMarks[0] = {kAlbwProbeMapPicture, 17.0F, -24.0F, 273.0F, 232.0F};
            mo.LowerMarks[1] = {kAlbwProbeMapObjective, 210.0F, 70.0F, 224.0F, 84.0F}; // East X
            mo.LowerMarks[2] = {kAlbwProbeMapObjective, 80.0F, 40.0F, 94.0F, 54.0F};   // NW X
            mo.LowerMarkCount = 3U;
            (void)AlbwMenuHandleInput(multi, mo);
            Require(multi.Menu.ObjectiveCount == 2U, "Both overworld objective X markers are tracked simultaneously");
            RecordingCanvas multiOutCanvas;
            detail::DrawMinimap(multiOutCanvas, multi, 100.0);
            Require(multiOutCanvas.Regions.size() == 1U && multiOutCanvas.Discs.size() == 3U &&
                        multiOutCanvas.Triangles >= 16,
                    "Zoomed-out minimap draws both off-circle bare red X markers on the rim with no backing circles");

            // Now enter ZoomIn frame 1 (MapZoomState == 1, picture still 256px, Xs gone) ->
            // objectives must NOT be cleared, and zoomed-in minimap stays dead-centred on Link!
            multi.Snapshot.MapZoomState = 1U;
            mo.Seconds = 100.02;
            mo.LowerMarkCount = 1U;
            (void)AlbwMenuHandleInput(multi, mo);
            Require(multi.Menu.ObjectiveCount == 2U, "Frame-1 ZoomIn never clears tracked objective Xs");

            // Steady zoomed-in centred on Link (panX = -38.125, panY = -19.0625, scale = 1.0):
            // Rendered P_SampleMapL_00 (512x512) centre = (145 + panX, 104 - panY) = (106.875, 123.0625).
            multi.Snapshot.MapZoomState = 2U;
            multi.Snapshot.MapPanePosX = -38.125F;
            multi.Snapshot.MapPanePosY = -19.0625F;
            multi.Snapshot.MapPaneScaleX = 1.0F;
            multi.Snapshot.MapPaneScaleY = 1.0F;
            mo.LowerMarks[0] = {kAlbwProbeMapPicture, -149.125F, -132.9375F, 362.875F, 379.0625F};
            (void)AlbwMenuHandleInput(multi, mo);
            const auto exactSrc = AlbwMinimapSourceForSnapshot(multi.Menu, multi.Snapshot, 42.0F);
            const float exactCx = 0.5F * (exactSrc.Left + exactSrc.Right);
            const float exactCy = 0.5F * (exactSrc.Top + exactSrc.Bottom);
            Require(ApproxEqual(exactCx, 145.0F, 0.05F) && ApproxEqual(exactCy, 104.0F, 0.05F),
                    "Zoomed-in minimap locks exact FieldMap->mapPane centre dead onto Link");
            RecordingCanvas multiInCanvas;
            detail::DrawMinimap(multiInCanvas, multi, 100.5);
            Require(multiInCanvas.Regions.size() == 1U && multiInCanvas.Discs.size() == 3U &&
                        multiInCanvas.Triangles >= 16,
                    "Zoomed-in minimap draws BOTH bare red X markers on the rim with no backing circles");
        }

        // 7s. Live Button Mapping via GuestPressed / GlyphForGuest* + Gear description token formatting.
        {
            namespace B = StarboardCtr::TitleOverlayButton;
            AlbwMenuShared bm{};
            bm.Snapshot.PlayerValid = true;
            bm.Snapshot.World = 0;
            StarboardCtr::TitleOverlayInput bi{};
            bi.Seconds = 120.0;
            bi.LowerHudPresent = true;
            bi.GuestPadValid = true;
            bi.GlyphForGuestL = B::ZL;
            bi.GlyphForGuestR = B::ZR;
            bi.GlyphForGuestZl = B::L;
            bi.GlyphForGuestZr = B::R;
            bi.Pressed = B::R;      // Physical R
            bi.GuestPressed = B::ZR; // Mapped to 3DS ZR (Map In)
            bi.LowerMarks[0] = {kAlbwProbeMapPicture, 17.0F, -24.0F, 273.0F, 232.0F};
            bi.LowerMarkCount = 1U;
            const auto bmRes = AlbwMenuHandleInput(bm, bi);
            Require(bm.Action.Pending && bm.Action.Kind == AlbwMenuActionKind::ZoomInAt &&
                        (bmRes.SwallowButtons & B::ZR) != 0U &&
                        bm.Menu.ZoomInGlyph == B::R && bm.Menu.ZoomOutGlyph == B::L,
                    "Physical R bound to 3DS ZR zooms minimap in and updates live glyphs");
            Require(AlbwFormatBoundButtonTokens("Hold [L] to dash, [R] for shield, [ZR]/[ZL] map.", bm.Menu) ==
                        "Hold [ZL] to dash, [ZR] for shield, [R]/[L] map.",
                    "Gear/Items description tokens reflect live Button Mapping");
            // Custom rebind to R3 for Map In:
            bm.Menu.ZoomInGlyph = B::R3;
            Require(AlbwFormatBoundButtonTokens("Zoom with [ZR].", bm.Menu) == "Zoom with [R3].",
                    "Custom R3 binding resolves cleanly in description tokens");
        }

        // 7t. Fast Travel stays seamlessly inside our Native Map UI (SuppressAutoModal=true,
        //     B passes through to cancel back to Map), and Return to Title holds System menu
        //     visually until QuitCautionActive turns true (zero 3DS pause glimpse).
        {
            namespace B = StarboardCtr::TitleOverlayButton;
            AlbwMenuShared ft{};
            ft.Snapshot.PlayerValid = true;
            ft.Snapshot.World = 0;
            ft.Snapshot.Inventory[AlbwInv::kBell] = 2U;
            ft.Menu.Open = true;
            ft.Menu.Tab = AlbwMenuTab::Map;
            StarboardCtr::TitleOverlayInput fi{};
            fi.Seconds = 200.0;
            fi.Pressed = B::Y;
            const auto ftOpen = AlbwMenuHandleInput(ft, fi);
            Require(ft.Menu.Open && ft.Menu.Tab == AlbwMenuTab::Map && ft.Action.Pending &&
                        ft.Action.Kind == AlbwMenuActionKind::OpenWarp && ftOpen.SuppressAutoModal,
                    "Y on Map enters Fast Travel right inside Native Map and suppresses AutoModal");
            ft.Action = {};
            ft.Snapshot.WarpActive = true;
            ft.Snapshot.WarpMapState = 1U; // cState_Wait ("Where do you want to go?")
            ft.Snapshot.WarpConfirmActive = false;
            fi.Seconds = 200.05;
            fi.DialogVisible = true; // "Where do you want to go?" stays INSIDE Native Fast Travel Map
            fi.Pressed = 0U;
            const auto ftPick = AlbwMenuHandleInput(ft, fi);
            Require(ft.Menu.Open && AlbwOverlayVisible(ft) && ftPick.SuppressAutoModal,
                    "During WarpMap cState_Wait (1), Native Fast Travel Map stays visible");
            // Selecting a Weather Vane enters cState_Selected (2): pressing A with
            // cursor still on the chosen vane passes native A through to fly.
            ft.Snapshot.WarpMapState = 2U;
            fi.Seconds = 200.08;
            fi.Held = B::A;
            fi.Pressed = B::A;
            const auto ftConfirmA = AlbwMenuHandleInput(ft, fi);
            Require(ft.Menu.Open && AlbwOverlayVisible(ft) && !ftConfirmA.GuestTouch &&
                        (ftConfirmA.SwallowButtons & B::A) == 0U && (ftConfirmA.SwallowButtons & B::B) == 0U,
                    "In WarpMap cState_Selected (2) with cursor on vane, A passes directly through to fly");
            // Once WarpMap transitions to cState_Pushed/Decided (3..5), overlay
            // hides immediately, passes all input, and latches hidden until warp ends.
            ft.Snapshot.WarpMapState = 3U;
            ft.Snapshot.WarpConfirmActive = true;
            fi.Seconds = 200.1;
            fi.DialogVisible = true;
            fi.Held = 0U;
            fi.Pressed = B::B;
            const auto ftCancel = AlbwMenuHandleInput(ft, fi);
            Require(ft.Menu.Open && !AlbwOverlayVisible(ft) && ftCancel.SuppressAutoModal &&
                        ftCancel.SwallowButtons == 0U && !ftCancel.SwallowSticks && !ftCancel.SwallowPointer,
                    "Once WarpMap confirms (state >= 3), overlay hides and passes all input");
            // Ending after confirmed flight closes cleanly back to gameplay.
            ft.Snapshot.WarpActive = false;
            ft.Snapshot.WarpMapState = 0U;
            ft.Snapshot.WarpConfirmActive = false;
            fi.Seconds = 200.2;
            fi.DialogVisible = false;
            fi.Pressed = 0U;
            (void)AlbwMenuHandleInput(ft, fi);
            Require(!ft.Menu.Open,
                    "Finishing a confirmed Fast Travel flight closes cleanly back to gameplay");
            // Second Fast Travel opening with stale WarpMapState == 5 from the
            // previous flight must NOT close or hide the overlay before Wait (1) arrives.
            ft.Menu.Open = true;
            ft.Menu.Tab = AlbwMenuTab::Map;
            ft.Menu.WarpOpenedFromMap = true;
            ft.Snapshot.WarpActive = true;
            ft.Snapshot.WarpMapState = 5U; // stale state from previous flight
            ft.Snapshot.WarpConfirmActive = true;
            fi.Seconds = 200.25;
            fi.Pressed = 0U;
            (void)AlbwMenuHandleInput(ft, fi);
            Require(ft.Menu.Open && AlbwOverlayVisible(ft) && !ft.Menu.WarpConfirmedLatched &&
                        !ft.Menu.WarpSawInteractive,
                    "Stale WarpMapState == 5 on 2nd Fast Travel never latches confirm or hides overlay");
            // Once WarpMap enters interactive Wait (state 1), pressing B cancels
            // through state 3 (selectedVane < 0 => WarpConfirmActive == false) and
            // state 4 (cState_FadeOutIcon) without hiding our overlay, returning
            // seamlessly to Native Map.
            ft.Snapshot.WarpMapState = 1U;
            ft.Snapshot.WarpConfirmActive = false;
            fi.Seconds = 200.3;
            (void)AlbwMenuHandleInput(ft, fi);
            Require(ft.Menu.WarpSawInteractive && AlbwOverlayVisible(ft),
                    "Entering WarpMap cState_Wait (1) marks Fast Travel interactive");
            ft.Snapshot.WarpMapState = 3U; // Cancel Pushed (selectedVane = -1)
            ft.Snapshot.WarpConfirmActive = false;
            fi.Seconds = 200.33;
            (void)AlbwMenuHandleInput(ft, fi);
            Require(ft.Menu.Open && AlbwOverlayVisible(ft) && !ft.Menu.WarpConfirmedLatched,
                    "Cancelling Fast Travel through state 3 (selectedVane < 0) never hides overlay");
            ft.Snapshot.WarpMapState = 4U; // cState_FadeOutIcon (Cancel close)
            ft.Snapshot.WarpConfirmActive = false;
            fi.Seconds = 200.36;
            (void)AlbwMenuHandleInput(ft, fi);
            Require(ft.Menu.Open && AlbwOverlayVisible(ft) && !ft.Menu.WarpConfirmedLatched,
                    "Cancelling Fast Travel through state 4 (FadeOutIcon) keeps overlay up with zero prompt flash");
            ft.Snapshot.WarpActive = false;
            ft.Snapshot.WarpMapState = 0U;
            fi.Seconds = 200.4;
            (void)AlbwMenuHandleInput(ft, fi);
            Require(ft.Menu.Open && ft.Menu.Tab == AlbwMenuTab::Map && AlbwOverlayVisible(ft),
                    "Cancelling Fast Travel opened from Map returns seamlessly to Native Map");

            // Custom Map UI zoom: R (ZR) zooms in ONLY, L (ZL) zooms out ONLY.
            AlbwMenuShared zm{};
            zm.Snapshot.PlayerValid = true;
            zm.Snapshot.World = 0;
            zm.Snapshot.MapPaneValid = true;
            zm.Snapshot.MapZoomState = 0U;
            zm.Menu.Open = true;
            zm.Menu.Tab = AlbwMenuTab::Map;
            zm.Menu.MapCursorX = 145.0F;
            zm.Menu.MapCursorY = 104.0F;
            StarboardCtr::TitleOverlayInput zi{};
            zi.Seconds = 205.0;
            zi.GuestPadValid = true;
            zi.GuestPressed = B::ZR;
            (void)AlbwMenuHandleInput(zm, zi);
            Require(zm.Action.Pending && zm.Action.Kind == AlbwMenuActionKind::ZoomInAt,
                    "Map UI R (3DS ZR) triggers ZoomInAt when zoomed out");
            zm.Action = {};
            zm.Snapshot.MapZoomState = 2U;
            zi.Seconds = 205.1;
            zi.GuestPressed = B::ZR;
            (void)AlbwMenuHandleInput(zm, zi);
            Require(!zm.Action.Pending,
                    "Map UI R (3DS ZR) does NOT zoom out when already zoomed in");
            zi.Seconds = 205.2;
            zi.GuestPressed = B::ZL;
            (void)AlbwMenuHandleInput(zm, zi);
            Require(zm.Action.Pending && zm.Action.Kind == AlbwMenuActionKind::ZoomOut,
                    "Map UI L (3DS ZL) triggers ZoomOut when zoomed in");

            // Compact ALBW Gm_PinMenuWindow: PopupTransform activates strictly
            // while PinMenuActive is true (anchored on 12-vertex W_BalloonBase_00
            // after all map icons/pins/Xs finish drawing) and stays suppressed otherwise.
            AlbwMenuShared pm{};
            pm.Snapshot.PlayerValid = true;
            pm.Snapshot.World = 0;
            pm.Snapshot.PinMenuOpen = true;
            pm.Snapshot.PinMenuActive = true;
            pm.Snapshot.PinMenuColor = 2U;
            pm.Menu.Open = true;
            pm.Menu.Tab = AlbwMenuTab::Map;
            StarboardCtr::TitleOverlayInput pi{};
            pi.Seconds = 206.0;
            const auto pRes0 = AlbwMenuHandleInput(pm, pi);
            Require(!pRes0.SuppressLowerPopupTransform,
                    "Active PinMenuWindow enables compact 12-vertex LowerPopupTransform");
            pi.Seconds = 206.02;
            pi.Pressed = B::R;
            (void)AlbwMenuHandleInput(pm, pi);
            Require(pm.Action.Pending && pm.Action.Kind == AlbwMenuActionKind::SetPinColor && pm.Action.PinColor == 3U,
                    "R while PinMenuWindow is open cycles pin colour via SetPinColor");
            pm.Action = {};
            pi.Seconds = 206.04;
            pi.Pressed = B::L;
            (void)AlbwMenuHandleInput(pm, pi);
            Require(pm.Action.Pending && pm.Action.Kind == AlbwMenuActionKind::SetPinColor && pm.Action.PinColor == 1U,
                    "L while PinMenuWindow is open reverse-cycles pin colour via SetPinColor");
            pm.Action = {};
            pi.Seconds = 206.06;
            pi.Pressed = B::X;
            (void)AlbwMenuHandleInput(pm, pi);
            Require(pm.Action.Pending && pm.Action.Kind == AlbwMenuActionKind::DeletePin,
                    "X while PinMenuWindow is open deletes the selected pin directly");
            pm.Action = {};
            pi.Seconds = 206.1;
            pi.Pressed = B::B;
            (void)AlbwMenuHandleInput(pm, pi);
            Require(pm.Menu.Open && pm.Action.Pending && pm.Action.Kind == AlbwMenuActionKind::ClosePinMenu,
                    "B while PinMenuWindow is open queues ClosePinMenu and keeps Map open");
            pm.Action = {};
            pm.Snapshot.PinMenuOpen = false;
            pm.Snapshot.PinMenuActive = true; // closing anim
            pi.Seconds = 206.2;
            pi.Pressed = 0U;
            const auto pResClose = AlbwMenuHandleInput(pm, pi);
            Require(!pResClose.SuppressLowerPopupTransform,
                    "LowerPopupTransform stays active through PinMenuWindow close animation");
            pm.Snapshot.PinMenuActive = false;
            pi.Seconds = 206.3;
            const auto pResTail = AlbwMenuHandleInput(pm, pi);
            Require(!pResTail.SuppressLowerPopupTransform,
                    "LowerPopupTransform stays latched through post-close fade tail frames");
            StarboardCtr::TitleOverlayInputResult pResDone{};
            for (int f = 0; f < 16; ++f) {
                pi.Seconds += 0.0167;
                pResDone = AlbwMenuHandleInput(pm, pi);
            }
            Require(pResDone.SuppressLowerPopupTransform,
                    "LowerPopupTransform stays suppressed after PinMenuWindow close tail completes");

            // Fast Travel crop preserves exact 250x204 scroll aspect (zero map shift/resize).
            {
                const auto normalMap = AlbwComputeMenuLayout(1280.0F, 720.0F, 0, AlbwMenuTab::Map, false);
                const auto warpMap = AlbwComputeMenuLayout(1280.0F, 720.0F, 0, AlbwMenuTab::Map, true);
                Require(ApproxEqual(normalMap.MapRect.X, warpMap.MapRect.X, 0.01F) &&
                            ApproxEqual(normalMap.MapRect.Y, warpMap.MapRect.Y, 0.01F) &&
                            ApproxEqual(normalMap.MapRect.W, warpMap.MapRect.W, 0.01F) &&
                            ApproxEqual(normalMap.MapRect.H, warpMap.MapRect.H, 0.01F),
                        "Fast Travel MapRect matches normal MapRect with zero shift or resize");
            }

            // Rendered map pane resolution uses continuous guest MapPane when MapPaneValid
            // (eliminating 1-frame LowerMarks phase jitter while Link walks) and falls back
            // to LowerMarks quad centre only when MapPaneValid is false.
            {
                AlbwMapView renderedView{};
                renderedView.Seen = true;
                renderedView.Left = -161.0F;
                renderedView.Top = -182.0F;
                renderedView.Size = 512.0F;
                AlbwGuestSnapshot aheadSnap = MakeDefaultAlbwGuestSnapshot();
                aheadSnap.MapPaneValid = true;
                aheadSnap.MapZoomState = 2U;
                aheadSnap.MapPanePosX = -50.0F;
                aheadSnap.MapPanePosY = 30.0F;
                aheadSnap.MapPaneScaleX = 1.0F;
                aheadSnap.MapPaneScaleY = 1.0F;
                const auto pane = AlbwResolveRenderedMapPane(renderedView, aheadSnap);
                Require(ApproxEqual(pane.OriginX, 95.0F, 0.01F) &&
                            ApproxEqual(pane.OriginY, 74.0F, 0.01F) &&
                            ApproxEqual(pane.ScaleX, 1.0F, 0.01F),
                        "AlbwResolveRenderedMapPane uses phase-matched guest MapPane when steady zoomed in");
                // Stale 1-frame-behind LowerMarks 512px quad must NOT override
                // 0-frame phase-matched guest MapPanePos on zoom-end transition.
                AlbwMapView laggingQuad = renderedView;
                laggingQuad.Left = -140.0F;
                laggingQuad.Top = -170.0F;
                const auto syncedPane = AlbwResolveRenderedMapPane(laggingQuad, aheadSnap);
                Require(ApproxEqual(syncedPane.OriginX, 95.0F, 0.01F) &&
                            ApproxEqual(syncedPane.OriginY, 74.0F, 0.01F) &&
                            ApproxEqual(syncedPane.ScaleX, 1.0F, 0.01F),
                        "AlbwResolveRenderedMapPane trusts 0-frame guest MapPanePos over lagging 512px LowerMarks quad");
                aheadSnap.MapPaneValid = false;
                const auto fallbackPane = AlbwResolveRenderedMapPane(renderedView, aheadSnap);
                Require(ApproxEqual(fallbackPane.OriginX, renderedView.CentreX(), 0.01F) &&
                            ApproxEqual(fallbackPane.OriginY, renderedView.CentreY(), 0.01F) &&
                            ApproxEqual(fallbackPane.ScaleX, 1.0F, 0.01F),
                        "AlbwResolveRenderedMapPane falls back to LowerMarks quad when MapPaneValid is false");
                // During zoom-in (1) and zoom-out (3), always trust FieldMap->mapPane's
                // exact continuous pan and scale even when LowerMarks sees an intermediate
                // quad (view.Zoom() overshoots 256->512 scale and drifts Link off-centre).
                AlbwMapView midZoomView{};
                midZoomView.Seen = true;
                midZoomView.Left = -20.0F;
                midZoomView.Top = -60.0F;
                midZoomView.Size = 384.0F;
                aheadSnap.MapPaneValid = true;
                aheadSnap.MapZoomState = 1U;
                aheadSnap.MapPaneScaleX = 0.55F;
                aheadSnap.MapPaneScaleY = 0.55F;
                const auto zoomInPane = AlbwResolveRenderedMapPane(midZoomView, aheadSnap);
                Require(ApproxEqual(zoomInPane.OriginX, 95.0F, 0.01F) &&
                            ApproxEqual(zoomInPane.OriginY, 74.0F, 0.01F) &&
                            ApproxEqual(zoomInPane.ScaleX, 0.55F, 0.001F),
                        "AlbwResolveRenderedMapPane uses exact guest MapPane during zoom-in even when view is mid-zoom");
                aheadSnap.MapZoomState = 3U;
                aheadSnap.MapPaneScaleX = 0.62F;
                aheadSnap.MapPaneScaleY = 0.62F;
                const auto zoomOutPane = AlbwResolveRenderedMapPane(midZoomView, aheadSnap);
                Require(ApproxEqual(zoomOutPane.OriginX, 95.0F, 0.01F) &&
                            ApproxEqual(zoomOutPane.OriginY, 74.0F, 0.01F) &&
                            ApproxEqual(zoomOutPane.ScaleX, 0.62F, 0.001F),
                        "AlbwResolveRenderedMapPane uses exact guest MapPane during zoom-out even when view is mid-zoom");
                // 1-frame Kakariko entry desync: guest MapZoomState switched to 2
                // while rendered lower texture is still the 256px zoomed-out quad.
                AlbwMapView staleOutView{};
                staleOutView.Seen = true;
                staleOutView.Left = 17.0F;
                staleOutView.Top = -24.0F;
                staleOutView.Size = 256.0F;
                aheadSnap.MapZoomState = 2U;
                const auto desyncPane = AlbwResolveRenderedMapPane(staleOutView, aheadSnap);
                Require(ApproxEqual(desyncPane.OriginX, 145.0F, 0.01F) &&
                            ApproxEqual(desyncPane.OriginY, 104.0F, 0.01F) &&
                            ApproxEqual(desyncPane.ScaleX, kAlbwMapZoomOutScale, 0.001F),
                        "AlbwResolveRenderedMapPane stays on zoomed-out 256px texture during 1-frame Kakariko zoom desync");
            }

            // Dungeon Keys HUD: trimmed HD KeySmall_00 + authentic MessageFont.bffnt (GameText)
            // digits right underneath Rupees with zero dark pill background.
            {
                detail::AlbwIconAtlasStaging::Standalone padImg{};
                padImg.Width = 16U;
                padImg.Height = 16U;
                padImg.Rgba8.assign(16U * 16U * 4U, 0U);
                for (uint32_t y = 4U; y <= 11U; ++y) {
                    for (uint32_t x = 6U; x <= 9U; ++x) {
                        padImg.Rgba8[(y * 16U + x) * 4U + 3U] = 255U;
                    }
                }
                detail::TrimStandaloneAlpha(padImg);
                Require(padImg.Width == 6U && padImg.Height == 10U,
                        "TrimStandaloneAlpha crops transparent margins while preserving 1px bilinear pad");
            }
            AlbwMenuShared dk{};
            dk.Snapshot.PlayerValid = true;
            dk.Snapshot.World = kAlbwFirstDungeonWorld; // Dungeon
            dk.Snapshot.SmallKeys = 2U;
            dk.Menu.LowerHudPresent = true;
            Require(AlbwDungeonKeysHudVisible(dk) && AlbwOverlayVisible(dk),
                    "Dungeon Keys HUD is visible in dungeons when holding small keys");
            dk.Menu.Open = true;
            dk.Menu.Tab = AlbwMenuTab::Map;
            Require(!AlbwDungeonKeysHudVisible(dk),
                    "Dungeon Keys HUD hides while Full Map is open so gameplay HUD never ghosts behind side wings");
            dk.Menu.Tab = AlbwMenuTab::Items;
            Require(!AlbwDungeonKeysHudVisible(dk),
                    "Dungeon Keys HUD hides when paused Items/Gear/System menu is open");
            dk.Menu.Open = false;
            RecordingCanvas dkCanvas;
            detail::DrawDungeonKeysHud(dkCanvas, dk);
            Require(dkCanvas.Fills == 0 && dkCanvas.Texts > 0,
                    "Dungeon Keys HUD draws zero dark pill background and renders count via GameText font");
            dk.Snapshot.World = 0; // Overworld
            Require(!AlbwDungeonKeysHudVisible(dk),
                    "Dungeon Keys HUD stays hidden on the overworld");

            // Return to Title zero-delay handoff: drops immediately when QuitCautionActive turns true.
            AlbwMenuShared qm{};
            qm.Snapshot.PlayerValid = true;
            qm.Snapshot.World = 0;
            qm.Menu.Open = true;
            qm.Menu.Tab = AlbwMenuTab::System;
            qm.Menu.SystemCursor = 2;
            StarboardCtr::TitleOverlayInput qi{};
            qi.Seconds = 210.0;
            qi.Pressed = B::A;
            const auto qRes1 = AlbwMenuHandleInput(qm, qi);
            Require(qm.Menu.Open && qm.Menu.ClosingToQuitConfirm && !qRes1.HoldsGuest &&
                        qm.Action.Pending && qm.Action.Kind == AlbwMenuActionKind::OpenQuitConfirm,
                    "Return to Title keeps Native System menu up while guest ticks to caution dialog");
            qm.Snapshot.QuitCautionActive = true;
            qi.Pressed = 0U;
            qi.Seconds = 210.02;
            (void)AlbwMenuHandleInput(qm, qi);
            Require(!qm.Menu.Open && !qm.Menu.ClosingToQuitConfirm,
                    "Native System menu drops immediately on QuitCautionActive with zero enforced delay");
            qm.ReopenSystemMenu = true;
            qi.DialogVisible = true;
            qi.Seconds = 210.08;
            (void)AlbwMenuHandleInput(qm, qi);
            Require(qm.Menu.Open && qm.Menu.Tab == AlbwMenuTab::System,
                    "Cancelling Return to Title reopens System menu immediately even while dialog fades");

            // 7u. Direct Gm_DestinationIcon reading from [UiMgr + 0xB4 + i*4] (8 slots).
            constexpr uint32_t kDestIcon0 = 0x0A180000U;
            constexpr uint32_t kDestIcon1 = 0x0A180100U;
            constexpr uint32_t kDestIcon2 = 0x0A180200U;
            hookGame.Mem.MapRange(kDestIcon0, 0x100U);
            hookGame.Mem.MapRange(kDestIcon1, 0x100U);
            hookGame.Mem.MapRange(kDestIcon2, 0x100U);
            hookGame.Mem.PutU32(kUi + AlbwRuntimeHooks::kUiMgrDestinationIconsOffset + 0U, kDestIcon0);
            hookGame.Mem.PutU32(kUi + AlbwRuntimeHooks::kUiMgrDestinationIconsOffset + 4U, kDestIcon1);
            hookGame.Mem.PutU32(kUi + AlbwRuntimeHooks::kUiMgrDestinationIconsOffset + 8U, kDestIcon2);
            // Slot 0: active Eastern Palace objective
            hookGame.Mem.PutU8(kDestIcon0 + 0x0DU, 2U);
            hookGame.Mem.PutU8(kDestIcon0 + 0x0EU, 2U);
            hookGame.Mem.PutF32(kDestIcon0 + 0x80U, 95.0F);
            hookGame.Mem.PutF32(kDestIcon0 + 0x84U, -12.5F);
            hookGame.Mem.PutU32(kDestIcon0 + 0x88U, 1U);
            hookGame.Mem.PutU8(kDestIcon0 + 0x8CU, 1U);
            // Slot 1: inactive slot (id = -1)
            hookGame.Mem.PutU8(kDestIcon1 + 0x0DU, 0U);
            hookGame.Mem.PutU8(kDestIcon1 + 0x0EU, 0U);
            hookGame.Mem.PutU32(kDestIcon1 + 0x88U, 0xFFFFFFFFU);
            hookGame.Mem.PutU8(kDestIcon1 + 0x8CU, 0U);
            // Slot 2: second active objective
            hookGame.Mem.PutU8(kDestIcon2 + 0x0DU, 2U);
            hookGame.Mem.PutU8(kDestIcon2 + 0x0EU, 2U);
            hookGame.Mem.PutF32(kDestIcon2 + 0x80U, -80.0F);
            hookGame.Mem.PutF32(kDestIcon2 + 0x84U, 45.0F);
            hookGame.Mem.PutU32(kDestIcon2 + 0x88U, 2U);
            hookGame.Mem.PutU8(kDestIcon2 + 0x8CU, 1U);
            hookGame.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
            dh.Update(hookGame.Mem, dcfg);
            (void)detail::MenuTransport().PullGuestToHost(detail::MenuShared());
            Require(detail::MenuShared().Snapshot.GuestObjectivesValid &&
                        detail::MenuShared().Snapshot.GuestObjectiveCount == 2U &&
                        ApproxEqual(detail::MenuShared().Snapshot.GuestObjectives[0].WorldX, 95.0F, 0.01F) &&
                        ApproxEqual(detail::MenuShared().Snapshot.GuestObjectives[0].WorldZ, -12.5F, 0.01F) &&
                        ApproxEqual(detail::MenuShared().Snapshot.GuestObjectives[1].WorldX, -80.0F, 0.01F) &&
                        ApproxEqual(detail::MenuShared().Snapshot.GuestObjectives[1].WorldZ, 45.0F, 0.01F),
                    "Update reads live Gm_DestinationIcon world coordinates directly from [UiMgr + 0xB4]");

            // 7v. StripA4FontOutlineHalo strips nibbles 0..8 (<=138) and maps core 139..255 to pure white.
            {
                std::vector<uint8_t> px{
                    120U, 120U, 120U, 136U, // nibble 8 halo -> alpha 0
                    180U, 180U, 180U, 255U, // nibble 15 core -> pure white 255
                    150U, 150U, 150U, 197U, // mid-core -> pure white, ~50% alpha
                };
                detail::StripA4FontOutlineHalo(px);
                Require(px[3] == 0U && px[4] == 255U && px[5] == 255U && px[6] == 255U && px[7] == 255U &&
                            px[8] == 255U && px[11] > 100U && px[11] < 160U,
                        "StripA4FontOutlineHalo strips 2-zone A4 grey halo and preserves pure white core");
            }

            // 7w. Multi-language DE/FR/ES/IT Switch button & Touch Screen text patches.
            {
                const auto makeMsgBlob = [](std::u16string_view s) {
                    std::vector<uint8_t> buf{'M', 's', 'g', 'S', 't', 'd', 'B', 'n', 0, 0, 0, 0, 0, 0, 0, 0};
                    for (char16_t u : s) {
                        buf.push_back(static_cast<uint8_t>(static_cast<uint16_t>(u) & 0xFFU));
                        buf.push_back(static_cast<uint8_t>(static_cast<uint16_t>(u) >> 8U));
                    }
                    return buf;
                };
                AlbwTriggersAsShouldersTextFlag().store(true, std::memory_order_relaxed);
                auto deBlob = makeMsgBlob(u"Verwende den Touchscreen. Halte \uE004 gedr\u00FCckt, Wehre mit \uE005");
                auto frBlob = makeMsgBlob(u"depuis l'\u00E9cran tactile. boutons X, L et R (3 s)");
                auto esBlob = makeMsgBlob(u"Utiliza la pantalla t\u00E1ctil oprime el bot\u00F3n START. Mant\u00E9n \uE002, \uE004 y \uE005");
                auto itBlob = makeMsgBlob(u"Usa il touch screen per Premi \uE002, \uE004 e \uE005 per\n3 secondi");
                auto jaBlob = makeMsgBlob(u"START\u30DC\u30BF\u30F3\u30E1\u30CB\u30E5\u30FC \u3001\uE045\u3067 \uE004\u3067\u30C0\u30C3\u30B7\u30E5");
                Require(AlbwPatchMessageText(deBlob) && AlbwPatchMessageText(frBlob) &&
                            AlbwPatchMessageText(esBlob) && AlbwPatchMessageText(itBlob) &&
                            AlbwPatchMessageText(jaBlob),
                        "DE, FR, ES, IT, and JA Switch button and Touch Screen wording patches apply cleanly");
            }

            // 7x. Fast Travel zero-jump WarpSlideX from zoomed-in map, D-Pad pass-through,
            //     and Gm_SelectWarpPointT live name + exit cover suppression.
            {
                AlbwMenuShared wm{};
                wm.Snapshot.PlayerValid = true;
                wm.Snapshot.World = 0;
                wm.Snapshot.Inventory[AlbwInv::kBell] = 1U;
                wm.Menu.Open = true;
                wm.Menu.Tab = AlbwMenuTab::Map;
                wm.Menu.MapView.Seen = true;
                wm.Menu.MapView.Size = 512.0F; // zoomed in!
                StarboardCtr::TitleOverlayInput wi{};
                wi.Seconds = 220.0;
                wi.Pressed = B::Y;
                (void)AlbwMenuHandleInput(wm, wi);
                Require(wm.Menu.WarpPending && ApproxEqual(wm.Menu.WarpSlideX, 0.0F, 0.01F),
                        "Opening Fast Travel from zoomed-in map anchors WarpSlideX at 0 with zero jump");
                wm.Snapshot.WarpActive = true;
                wm.Snapshot.WarpMapState = 1U;
                wm.Snapshot.WarpUnlockedCount = 3U;
                wm.Snapshot.WarpTopUiActive = true;
                wi.Seconds = 220.1;
                wi.Pressed = 0U;
                const auto wResWait = AlbwMenuHandleInput(wm, wi);
                Require((wResWait.SwallowButtons & B::Directions) == 0U &&
                            (wResWait.SwallowButtons & B::B) == 0U &&
                            ApproxEqual(wm.Menu.WarpSlideX, 0.0F, 0.01F),
                        "Fast Travel passes D-Pad and B through while holding WarpSlideX steady during zoom-out");
                // Once zoomed out and in WarpMapState >= 1, WarpSlideX locks solidly
                // to kAlbwWarpMapScrollLeft (30px) so the map never drifts or jumps.
                wi.LowerMarkCount = 1U;
                wi.LowerMarks[0] = {kAlbwProbeMapPicture, 47.0F, -24.0F, 47.0F + kAlbwMapPictureSize,
                                    -24.0F + kAlbwMapPictureSize};
                wi.Seconds = 220.15;
                (void)AlbwMenuHandleInput(wm, wi);
                Require(ApproxEqual(wm.Menu.WarpSlideX,
                                    static_cast<float>(kAlbwWarpMapScrollLeft), 0.01F),
                        "Fast Travel locks WarpSlideX to 30px once unzoomed and interactive");
                wi.LowerMarkCount = 0U;
                // Fresh save with no assignable items hides both Y and X slots.
                AlbwGuestSnapshot fresh = MakeDefaultAlbwGuestSnapshot();
                Require(!fresh.YUnlocked() && !fresh.XUnlocked(),
                        "Fresh save hides both Y and X slots before any assignable item is owned");
                fresh.Inventory[AlbwInv::kLamp] = 1U;
                Require(fresh.YUnlocked() && !fresh.XUnlocked(),
                        "Owning a Y-assignable item unlocks Y while keeping X hidden until Pouch");
                fresh.Inventory[AlbwInv::kPouch] = 1U;
                Require(fresh.YUnlocked() && fresh.XUnlocked(),
                        "Owning Pouch unlocks both Y and X slots");
                // Confirm flight while Gm_SelectWarpPointT is still exiting (WarpTopUiActive == true):
                wm.Snapshot.WarpMapState = 2U;
                wm.Snapshot.WarpSelectedVane = 1;
                std::snprintf(wm.Snapshot.WarpDestinationName.data(), wm.Snapshot.WarpDestinationName.size(),
                              "Kakariko Village");
                wm.Snapshot.WarpDestinationNameLen = 16U;
                wi.Seconds = 220.2;
                const auto wResSel = AlbwMenuHandleInput(wm, wi);
                Require((wResSel.SwallowButtons & B::A) == 0U &&
                            wm.Snapshot.WarpDestinationText() == "Kakariko Village",
                        "Fast Travel selected vane passes A through and exposes live destination name");
                wm.Snapshot.WarpMapState = 3U;
                wm.Snapshot.WarpConfirmActive = true;
                wi.Seconds = 220.3;
                (void)AlbwMenuHandleInput(wm, wi);
                Require(wm.Menu.WarpConfirmedLatched && !AlbwWarpDialogHidden(wm) &&
                            ApproxEqual(wm.Menu.WarpSlideX, static_cast<float>(kAlbwWarpMapScrollLeft), 0.01F),
                        "Exit cover stays active and WarpSlideX stays locked at 30px through confirm");
                wm.Snapshot.WarpTopUiActive = false;
                // 2-frame tail keeps Fast Travel overlay up while Gm_SelectWarpPointT clears its final frame.
                wi.Seconds = 220.316;
                (void)AlbwMenuHandleInput(wm, wi);
                Require(!AlbwWarpDialogHidden(wm),
                        "Fast Travel overlay holds through 1-frame upper-banner pipeline tail");
                wi.Seconds = 220.333;
                (void)AlbwMenuHandleInput(wm, wi);
                Require(AlbwWarpDialogHidden(wm),
                        "Overlay hides cleanly once Gm_SelectWarpPointT tail finishes");
            }
        }
    }
}

int main() {
    TestMessageRewording();
    TestMsbtParserAndWave1Extras();
    TestSignaturesAndRegionDetection();
    TestFrustumCullingAllRegions();
    TestCameraZoomAndAutoReset();
    TestCheatsAndGuards();
    TestHybridHdRumble();
    TestProviderBridge();
    TestAlbwTitleProfileUiPolish();
    TestNativeMenuLogic();
    TestNativeMenuPauseHold();
    TestNativeMenuMapPointer();
    TestNativeMenuMapMarks();
    TestNativeMenuGuestSync();

    // Native menu chrome localization covers EN/DE/FR/ES/IT/NL/PT/JA + English fallback,
    // and MakeAlbwSettingsProvider().TranslateText covers all 8 non-EN languages cleanly.
    {
        const auto& en = AlbwChromeLabelsForLanguage("en");
        const auto& de = AlbwChromeLabelsForLanguage("de");
        const auto& fr = AlbwChromeLabelsForLanguage("fr");
        const auto& es = AlbwChromeLabelsForLanguage("es");
        const auto& it = AlbwChromeLabelsForLanguage("it");
        const auto& nl = AlbwChromeLabelsForLanguage("nl");
        const auto& pt = AlbwChromeLabelsForLanguage("pt");
        const auto& ru = AlbwChromeLabelsForLanguage("ru");
        const auto& ja = AlbwChromeLabelsForLanguage("ja");
        const auto& ko = AlbwChromeLabelsForLanguage("ko");
        const auto& zhHans = AlbwChromeLabelsForLanguage("zh-Hans");
        const auto& zhHant = AlbwChromeLabelsForLanguage("zh-Hant");
        const auto& fb = AlbwChromeLabelsForLanguage("unknown");
        Require(en.Map == "Map" && en.Rented == "Rented" && en.SageRescued == "Sage Rescued" &&
                    en.BannerItemsFallback == "Equip your items." && en.BannerGearFallback == "View your gear.",
                "EN chrome labels");
        Require(de.Map == "Karte" && de.Rented == "Geliehen" && de.Gear == "Status" && !de.SageRescued.empty() &&
                    !de.BannerItemsFallback.empty() && !de.BannerGearFallback.empty(),
                "DE chrome labels");
        Require(fr.Map == "Carte" && fr.Items == "Objets" && fr.Close == "Fermer" && !fr.FoundFmt.empty() &&
                    fr.BannerItemsFallback != en.BannerItemsFallback &&
                    fr.BannerGearFallback != en.BannerGearFallback,
                "FR chrome labels");
        Require(es.Map == "Mapa" && es.Items == "Objetos" && es.Rented == "Alquilado" && !es.PiecesFmt.empty() &&
                    !es.BannerItemsFallback.empty(),
                "ES chrome labels");
        Require(it.Map == "Mappa" && it.Items == "Oggetti" && it.Close == "Chiudi" && !it.HeldFmt.empty() &&
                    !it.BannerItemsFallback.empty(),
                "IT chrome labels");
        Require(nl.Map == "Kaart" && nl.Items == "Voorwerpen" && nl.Close == "Sluiten" && !nl.BannerGearFallback.empty(),
                "NL chrome labels");
        Require(pt.Map == "Mapa" && pt.Items == "Itens" && pt.Close == "Fechar" && !pt.BannerGearFallback.empty(),
                "PT chrome labels");
        Require(!ru.Map.empty() && ru.Map != en.Map && !ru.Items.empty() && ru.Items != en.Items &&
                    !ru.Close.empty() && !ru.BannerItemsFallback.empty(),
                "RU chrome labels");
        Require(!ja.Map.empty() && ja.Map != en.Map && !ja.Items.empty() && ja.Items != en.Items &&
                    !ja.Close.empty() && !ja.BannerItemsFallback.empty() && !ja.BannerGearFallback.empty(),
                "JA chrome labels");
        Require(!ko.Map.empty() && ko.Map != en.Map && !ko.Items.empty() && ko.Items != en.Items &&
                    !ko.Close.empty() && !ko.BannerItemsFallback.empty(),
                "KO chrome labels");
        Require(!zhHans.Map.empty() && zhHans.Map != en.Map && !zhHans.Items.empty() && zhHans.Items != en.Items &&
                    !zhHans.Close.empty() && !zhHans.BannerItemsFallback.empty(),
                "zh-Hans chrome labels");
        Require(!zhHant.Map.empty() && zhHant.Map != en.Map && !zhHant.Items.empty() && zhHant.Items != en.Items &&
                    !zhHant.Close.empty() && !zhHant.BannerItemsFallback.empty() &&
                    zhHant.Menu != zhHans.Menu,
                "zh-Hant chrome labels");
        Require(fb.Map == en.Map && fb.Close == en.Close, "unknown language falls back to EN");

        const auto settingsProvider = MakeAlbwSettingsProvider();
        Require(settingsProvider.TranslateText != nullptr, "ALBW settings provider wires TranslateText");
        Require(settingsProvider.ExtraGlyphText != nullptr &&
                    settingsProvider.ExtraGlyphText("ko") != nullptr &&
                    settingsProvider.ExtraGlyphText("zh-Hans") != nullptr &&
                    settingsProvider.ExtraGlyphText("zh-Hant") != nullptr,
                "ALBW settings provider wires CJK ExtraGlyphText");
        Require(settingsProvider.TranslateText("Tunic colour", "en") == nullptr,
                "TranslateAlbwUiText returns nullptr for English");
        constexpr std::array<std::string_view, 11> kLangs{
            "de", "fr", "es", "it", "nl", "pt", "ru", "ja", "ko", "zh-Hans", "zh-Hant"};
        constexpr std::array<std::string_view, 7> kKeys{
            "Tunic colour", "Cap colour", "Camera distance", "Minimap",
            "Infinite energy", "L (Boots)", "R (Shield)",
        };
        for (const std::string_view lang : kLangs) {
            for (const std::string_view key : kKeys) {
                const char* tr = settingsProvider.TranslateText(key, lang);
                Require(tr != nullptr && tr[0] != '\0',
                        "TranslateAlbwUiText provides non-empty translation for core ALBW keys across all 8 languages");
            }
            Require(settingsProvider.TranslateText("Close", lang) == nullptr,
                    "TranslateAlbwUiText must not shadow shared 'Close' footer verb");
        }
    }

    // US_French, US_Spanish, and JP_Japanese handheld prompts patch cleanly with exact length.
    {
        auto makeMsgBuf = [](std::u16string_view body) {
            std::vector<uint8_t> buf(8U + body.size() * 2U, 0U);
            constexpr char kMagic[8] = {'M', 's', 'g', 'S', 't', 'd', 'B', 'n'};
            std::memcpy(buf.data(), kMagic, 8U);
            for (size_t i = 0U; i < body.size(); ++i) {
                const uint16_t u = static_cast<uint16_t>(body[i]);
                buf[8U + i * 2U] = static_cast<uint8_t>(u & 0xFFU);
                buf[8U + i * 2U + 1U] = static_cast<uint8_t>(u >> 8U);
            }
            return buf;
        };
        auto readMsgBody = [](const std::vector<uint8_t>& buf) {
            std::u16string out;
            out.reserve((buf.size() - 8U) / 2U);
            for (size_t i = 8U; i + 1U < buf.size(); i += 2U) {
                out.push_back(static_cast<char16_t>(
                    static_cast<uint16_t>(buf[i]) | (static_cast<uint16_t>(buf[i + 1U]) << 8U)));
            }
            return out;
        };
        AlbwTriggersAsShouldersTextFlag().store(true, std::memory_order_relaxed);
        auto usFr = makeMsgBuf(u"Regarde l'\u00E9cran tactile, tu veux? Maintenez \uE004 enfonc\u00E9 en le levant avec \uE005!");
        Require(AlbwPatchMessageText(usFr), "US_French prompts patched");
        const auto usFrOut = readMsgBody(usFr);
        Require(usFrOut.find(u"menu Objets (+)") != std::u16string::npos &&
                    usFrOut.find(u"Appuyez fort sur ZL") != std::u16string::npos &&
                    usFrOut.find(u"par ZR!") != std::u16string::npos,
                "US_French prompt replacements applied");

        auto usEs = makeMsgBuf(u"Si mantienes oprimido \uE004 durante unos instantes. Primero \uE045, luego \uE046, y \uE045, y \uE046. C\u00FAbrete oprimiendo \uE005.");
        Require(AlbwPatchMessageText(usEs), "US_Spanish prompts patched");
        const auto usEsOut = readMsgBody(usEs);
        Require(usEsOut.find(u"mantienes pulsado ZL") != std::u16string::npos &&
                    usEsOut.find(u"Primero R, luego L, y R, y L") != std::u16string::npos &&
                    usEsOut.find(u"usando el ZR.") != std::u16string::npos,
                "US_Spanish prompt replacements applied");

        auto jp = makeMsgBuf(u"\u30B9\u30E9\u30A4\u30C9\u30D1\u30C3\u30C9\u3067 \u30BF\u30C3\u30C1\u3057\u3066\u30D7\u30EA\u30FC\u30BA\uFF01");
        Require(AlbwPatchMessageText(jp), "JP_Japanese prompts patched");
        const auto jpOut = readMsgBody(jp);
        Require(jpOut.find(u"\u5DE6\u306E\u30B9\u30C6\u30A3\u30C3\u30AF\u3067") != std::u16string::npos &&
                    jpOut.find(u"\u304A\u3057\u3066\u307F\u3066\u30D7\u30EA\u30FC\u30BA\uFF01") != std::u16string::npos,
                "JP_Japanese prompt replacements applied");
    }

    // Diagnostic stage/mode marker callbacks are wired on the cheats provider.
    {
        auto provider = MakeAlbwCheatsProvider();
        Require(provider.CurrentStageName != nullptr && provider.CurrentModeMarker != nullptr,
                "ALBW provider exposes CurrentStageName and CurrentModeMarker");
        const char* stage = provider.CurrentStageName();
        const char* mode = provider.CurrentModeMarker();
        Require(stage != nullptr && mode != nullptr,
                "ALBW diagnostic marker callbacks return valid non-null strings");
    }

    // Game Over suppresses lower HUD extraction + RequireLowerHudPresent upper HUD
    // relocation; dungeon keys stay visible through dungeon events & dialogue just
    // like Rupees; swimming / bell-blocked state disables Map Fast Travel cleanly.
    {
        AlbwMenuShared shared{};
        shared.Snapshot.PlayerValid = true;
        shared.Snapshot.World = 4; // Dungeon
        shared.Snapshot.Hp = 0U;
        shared.Snapshot.MaxHp = 16U;
        shared.Snapshot.SmallKeys = 2U;
        StarboardCtr::TitleOverlayInput in{};
        in.Seconds = 10.0;
        in.LowerHudPresent = true;
        const auto deadRes = AlbwMenuHandleInput(shared, in);
        Require(deadRes.SuppressLowerHud,
                "Game Over (Hp == 0) must set SuppressLowerHud so HUD/Quit-game artefact never shows");
        Require(!AlbwDungeonKeysHudVisible(shared),
                "dungeon keys hide when Link is dead");

        shared.Snapshot.Hp = 12U;
        shared.Snapshot.EventActive = true;
        in.DialogVisible = true;
        const auto aliveRes = AlbwMenuHandleInput(shared, in);
        Require(!aliveRes.SuppressLowerHud, "alive gameplay must not suppress lower HUD");
        Require(AlbwDungeonKeysHudVisible(shared),
                "dungeon keys must stay visible during dungeon events and dialogue like Rupees");
        // LowerShaded (8x8 shade OR untextured 320x240 white/black warp fade)
        // must immediately hide Dungeon Keys & Minimap and hold lower picture!
        shared.Snapshot.HasBossKey = true;
        shared.Menu.MinimapEnabled = true;
        shared.Menu.MapOnLower = true;
        shared.Menu.LowerHudDebounced = true;
        shared.Menu.LowerShaded = true;
        Require(!AlbwDungeonKeysHudVisible(shared) && !AlbwMinimapUp(shared) &&
                    AlbwLowerPictureMode(shared) == StarboardCtr::TitleOverlayLowerPicture::Held,
                "LowerShaded immediately hides dungeon keys and minimap and holds lower picture");
        shared.Menu.LowerShaded = false;

        shared.Snapshot.World = 0; // Overworld
        shared.Snapshot.EventActive = false;
        shared.Snapshot.Inventory[AlbwInv::kBell] = 1U;
        shared.Snapshot.CanFastTravel = false;
        shared.Menu.Open = true;
        shared.Menu.Tab = AlbwMenuTab::Map;
        in.DialogVisible = false;
        in.Pressed = StarboardCtr::TitleOverlayButton::Y;
        (void)AlbwMenuHandleInput(shared, in);
        Require(!shared.Menu.WarpPending && !shared.Action.Pending,
                "Fast Travel Y press must be ignored when CanFastTravel is false (e.g. swimming)");
    }

    // Overworld neighbour LOD synthesis primitives (SARC hash, store-mode Yaz0 round-trip).
    {
        Require(CalcAlbwSarcHash("World/MapActor/fld_o_1A_low.bch") == 0x618EA94AU,
                "SARC hash matches verified World/MapActor/fld_o_1A_low.bch hash");
        Require(CalcAlbwSarcHash("World/MapActor/fld_o_22.bch") == 0x68DE1BDFU,
                "SARC hash matches verified World/MapActor/fld_o_22.bch hash");
        std::vector<uint8_t> raw(1027U);
        for (size_t i = 0U; i < raw.size(); ++i) {
            raw[i] = static_cast<uint8_t>((i * 37U + 13U) & 0xFFU);
        }
        std::vector<uint8_t> enc;
        EncodeAlbwYaz0Store(raw, enc);
        Require(enc.size() == CalcAlbwYaz0StoreSize(raw.size()),
                "EncodeAlbwYaz0Store output size matches exact CalcAlbwYaz0StoreSize formula");
        std::vector<uint8_t> dec;
        Require(DecompressAlbwYaz0(enc, dec) && dec == raw,
                "DecompressAlbwYaz0 round-trips EncodeAlbwYaz0Store byte-for-byte");
        std::vector<uint8_t> prefix;
        Require(DecompressAlbwYaz0(enc, prefix, 64U) && prefix.size() == 64U &&
                    std::memcmp(prefix.data(), raw.data(), 64U) == 0,
                "DecompressAlbwYaz0 prefix decode returns exact leading bytes");

        // Fast hash-table Yaz0 compression must compress repetitive data well below
        // raw size and round-trip identically via DecompressAlbwYaz0.
        std::vector<uint8_t> rep(4096U);
        for (size_t i = 0U; i < rep.size(); ++i) {
            rep[i] = static_cast<uint8_t>((i % 29U) * 7U);
        }
        std::vector<uint8_t> fastComp;
        const uint64_t budget = CalcAlbwYaz0CompressedBudgetSize(1200U, 512U, rep.size());
        Require(CompressAlbwYaz0Fast(rep, fastComp, budget) && fastComp.size() < rep.size() / 2U,
                "CompressAlbwYaz0Fast compresses repetitive payloads below budget");
        std::vector<uint8_t> fastDec;
        Require(DecompressAlbwYaz0(fastComp, fastDec) && fastDec == rep,
                "DecompressAlbwYaz0 round-trips CompressAlbwYaz0Fast byte-for-byte");

        // End-to-end synthetic BuildAlbwOverworldLodVirtualRomFsFiles test:
        // verifies:
        //  1) Only pure "_low.bch" donors are injected (NEVER blanket-substituting
        //     full visual BCHs into *_low.bch), preserving existing vanilla _low
        //     entries untouched without duplicating BYAML ID=25 actors.
        //  2) 1-hop cardinal, 1-hop diagonal, and 2-hop pure "_low.bch" neighbours
        //     are injected cleanly in priority order.
        //  3) High-altitude Death Mountain VR stages (03/05/07) are never
        //     injected into lowland stages.
        //  4) FieldDark39 (Octoball Derby) is skipped BEFORE seenMainFlds so
        //     real Lorule FieldDark23 (fld_u_28_low) is preserved.
        //  5) Binary LOD cache (ALBWLD03, v3) round-trips identically with zero
        //     stage/SZS SD reads on warm hit, and invalidates cleanly on
        //     corruption or course BYAML change.
        auto buildTestSarc = [](std::initializer_list<std::pair<std::string_view, std::string_view>> items) {
            struct Entry {
                uint32_t Hash;
                std::string_view Data;
            };
            std::vector<Entry> sorted;
            for (const auto& [name, data] : items) {
                sorted.push_back({CalcAlbwSarcHash(name), data});
            }
            std::sort(sorted.begin(), sorted.end(),
                      [](const Entry& a, const Entry& b) { return a.Hash < b.Hash; });
            const uint32_t sfntOff = 32U + static_cast<uint32_t>(sorted.size()) * 16U;
            const uint32_t dataOff = (sfntOff + 8U + 127U) & ~127U;
            uint32_t cursor = 0U;
            std::vector<std::pair<uint32_t, uint32_t>> ranges;
            for (const auto& e : sorted) {
                cursor = (cursor + 127U) & ~127U;
                ranges.push_back({cursor, cursor + static_cast<uint32_t>(e.Data.size())});
                cursor += static_cast<uint32_t>(e.Data.size());
            }
            const uint32_t total = (dataOff + cursor + 3U) & ~3U;
            std::vector<uint8_t> buf(total, 0U);
            auto put32 = [&](size_t o, uint32_t v) {
                buf[o] = static_cast<uint8_t>(v & 0xFFU);
                buf[o + 1U] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
                buf[o + 2U] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
                buf[o + 3U] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
            };
            std::memcpy(buf.data(), "SARC", 4U);
            buf[4] = 0x14U; buf[6] = 0xFFU; buf[7] = 0xFEU;
            put32(8U, total); put32(12U, dataOff); put32(16U, 0x100U);
            std::memcpy(buf.data() + 20U, "SFAT", 4U);
            buf[24] = 0x0CU;
            buf[26] = static_cast<uint8_t>(sorted.size() & 0xFFU);
            put32(28U, 0x65U);
            for (size_t i = 0U; i < sorted.size(); ++i) {
                const size_t p = 32U + i * 16U;
                put32(p, sorted[i].Hash);
                put32(p + 8U, ranges[i].first);
                put32(p + 12U, ranges[i].second);
            }
            std::memcpy(buf.data() + sfntOff, "SFNT\x08\x00\x00\x00", 8U);
            for (size_t i = 0U; i < sorted.size(); ++i) {
                std::memcpy(buf.data() + dataOff + ranges[i].first,
                            sorted[i].Data.data(), sorted[i].Data.size());
            }
            std::vector<uint8_t> szs;
            EncodeAlbwYaz0Store(buf, szs);
            return szs;
        };
        auto makeStringTable = [](const std::vector<std::string>& strs) {
            std::vector<uint8_t> t;
            const uint32_t cnt = static_cast<uint32_t>(strs.size());
            t.push_back(0xC2U);
            t.push_back(static_cast<uint8_t>(cnt & 0xFFU));
            t.push_back(static_cast<uint8_t>((cnt >> 8U) & 0xFFU));
            t.push_back(static_cast<uint8_t>((cnt >> 16U) & 0xFFU));
            uint32_t off = 4U + (cnt + 1U) * 4U;
            auto push32 = [&](uint32_t v) {
                t.push_back(static_cast<uint8_t>(v & 0xFFU));
                t.push_back(static_cast<uint8_t>((v >> 8U) & 0xFFU));
                t.push_back(static_cast<uint8_t>((v >> 16U) & 0xFFU));
                t.push_back(static_cast<uint8_t>((v >> 24U) & 0xFFU));
            };
            for (const auto& s : strs) {
                push32(off);
                off += static_cast<uint32_t>(s.size()) + 1U;
            }
            push32(off);
            for (const auto& s : strs) {
                t.insert(t.end(), s.begin(), s.end());
                t.push_back(0U);
            }
            while ((t.size() & 3U) != 0U) t.push_back(0U);
            return t;
        };
        struct CourseAreaSpec {
            std::string Name;
            std::array<float, 3> Pos;
        };
        auto buildCourseByaml = [&](const std::vector<CourseAreaSpec>& entries) {
            const std::vector<std::string> keys{"NME", "POS", "SET"};
            std::vector<std::string> strs;
            strs.reserve(entries.size());
            for (const auto& e : entries) strs.push_back(e.Name);
            std::vector<uint8_t> out(16U, 0U);
            out[0] = 'Y'; out[1] = 'B'; out[2] = 1U;
            auto push32 = [&](uint32_t v) {
                out.push_back(static_cast<uint8_t>(v & 0xFFU));
                out.push_back(static_cast<uint8_t>((v >> 8U) & 0xFFU));
                out.push_back(static_cast<uint8_t>((v >> 16U) & 0xFFU));
                out.push_back(static_cast<uint8_t>((v >> 24U) & 0xFFU));
            };
            auto put32At = [&](size_t o, uint32_t v) {
                out[o] = static_cast<uint8_t>(v & 0xFFU);
                out[o + 1U] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
                out[o + 2U] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
                out[o + 3U] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
            };
            const uint32_t keyOff = static_cast<uint32_t>(out.size());
            const auto kt = makeStringTable(keys);
            out.insert(out.end(), kt.begin(), kt.end());
            const uint32_t strOff = static_cast<uint32_t>(out.size());
            const auto st = makeStringTable(strs);
            out.insert(out.end(), st.begin(), st.end());
            std::vector<uint32_t> dictOffs;
            dictOffs.reserve(entries.size());
            for (size_t i = 0U; i < entries.size(); ++i) {
                const uint32_t posOff = static_cast<uint32_t>(out.size());
                out.push_back(0xC0U); out.push_back(3U); out.push_back(0U); out.push_back(0U);
                out.push_back(0xD2U); out.push_back(0xD2U); out.push_back(0xD2U); out.push_back(0U);
                for (float v : entries[i].Pos) push32(std::bit_cast<uint32_t>(v));
                dictOffs.push_back(static_cast<uint32_t>(out.size()));
                out.push_back(0xC1U); out.push_back(2U); out.push_back(0U); out.push_back(0U);
                out.push_back(0U); out.push_back(0U); out.push_back(0U); out.push_back(0xA0U);
                push32(static_cast<uint32_t>(i));
                out.push_back(1U); out.push_back(0U); out.push_back(0U); out.push_back(0xC0U);
                push32(posOff);
            }
            const uint32_t setOff = static_cast<uint32_t>(out.size());
            out.push_back(0xC0U);
            out.push_back(static_cast<uint8_t>(dictOffs.size()));
            out.push_back(0U); out.push_back(0U);
            for (size_t i = 0U; i < dictOffs.size(); ++i) out.push_back(0xC1U);
            while ((out.size() & 3U) != 0U) out.push_back(0U);
            for (uint32_t o : dictOffs) push32(o);
            const uint32_t rootOff = static_cast<uint32_t>(out.size());
            out.push_back(0xC1U); out.push_back(1U); out.push_back(0U); out.push_back(0U);
            out.push_back(2U); out.push_back(0U); out.push_back(0U); out.push_back(0xC0U);
            push32(setOff);
            put32At(4U, keyOff); put32At(8U, strOff); put32At(12U, rootOff);
            return out;
        };
        auto buildStageByaml = [&](const std::vector<std::string>& objNames) {
            const std::vector<std::string> keys{"ID", "NME", "Objs", "SER", "UNQ"};
            std::vector<uint8_t> out(16U, 0U);
            out[0] = 'Y'; out[1] = 'B'; out[2] = 1U;
            auto push32 = [&](uint32_t v) {
                out.push_back(static_cast<uint8_t>(v & 0xFFU));
                out.push_back(static_cast<uint8_t>((v >> 8U) & 0xFFU));
                out.push_back(static_cast<uint8_t>((v >> 16U) & 0xFFU));
                out.push_back(static_cast<uint8_t>((v >> 24U) & 0xFFU));
            };
            auto put32At = [&](size_t o, uint32_t v) {
                out[o] = static_cast<uint8_t>(v & 0xFFU);
                out[o + 1U] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
                out[o + 2U] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
                out[o + 3U] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
            };
            const uint32_t keyOff = static_cast<uint32_t>(out.size());
            const auto kt = makeStringTable(keys);
            out.insert(out.end(), kt.begin(), kt.end());
            const uint32_t strOff = static_cast<uint32_t>(out.size());
            const auto st = makeStringTable(objNames);
            out.insert(out.end(), st.begin(), st.end());
            std::vector<uint32_t> objOffs;
            for (size_t i = 0U; i < objNames.size(); ++i) {
                objOffs.push_back(static_cast<uint32_t>(out.size()));
                out.push_back(0xC1U); out.push_back(4U); out.push_back(0U); out.push_back(0U);
                out.push_back(0U); out.push_back(0U); out.push_back(0U); out.push_back(0xD1U);
                push32(25U); // ID=25
                out.push_back(1U); out.push_back(0U); out.push_back(0U); out.push_back(0xA0U);
                push32(static_cast<uint32_t>(i)); // NME
                out.push_back(3U); out.push_back(0U); out.push_back(0U); out.push_back(0xD1U);
                push32(static_cast<uint32_t>(i + 1U)); // SER
                out.push_back(4U); out.push_back(0U); out.push_back(0U); out.push_back(0xD1U);
                push32(static_cast<uint32_t>(i + 1U)); // UNQ
            }
            const uint32_t objsOff = static_cast<uint32_t>(out.size());
            out.push_back(0xC0U);
            out.push_back(static_cast<uint8_t>(objOffs.size()));
            out.push_back(0U); out.push_back(0U);
            for (size_t i = 0U; i < objOffs.size(); ++i) out.push_back(0xC1U);
            while ((out.size() & 3U) != 0U) out.push_back(0U);
            for (uint32_t o : objOffs) push32(o);
            const uint32_t rootOff = static_cast<uint32_t>(out.size());
            out.push_back(0xC1U); out.push_back(1U); out.push_back(0U); out.push_back(0U);
            out.push_back(2U); out.push_back(0U); out.push_back(0U); out.push_back(0xC0U);
            push32(objsOff);
            put32At(4U, keyOff); put32At(8U, strOff); put32At(12U, rootOff);
            return out;
        };
        struct SyntheticRomFs {
            struct Entry {
                std::string Path;
                uint64_t Offset = 0U;
                uint64_t Size = 0U;
            };
            std::vector<uint8_t> Blob;
            std::vector<Entry> Files;
            mutable uint64_t ReadCalls = 0U;
            void Add(std::string path, const std::vector<uint8_t>& data) {
                const uint64_t off = Blob.size();
                Blob.insert(Blob.end(), data.begin(), data.end());
                Files.push_back({std::move(path), off, uint64_t{data.size()}});
            }
            void Replace(std::string_view path, const std::vector<uint8_t>& data) {
                const uint64_t off = Blob.size();
                Blob.insert(Blob.end(), data.begin(), data.end());
                for (auto& e : Files) {
                    if (e.Path == path) {
                        e.Offset = off;
                        e.Size = uint64_t{data.size()};
                        return;
                    }
                }
            }
        } romfs;
        romfs.Add("/World/Byaml/FieldLight_course.byaml",
                  buildCourseByaml({
                      {"FieldLight1", {16.0F, 0.0F, 16.0F}},
                      {"FieldLight2", {48.0F, 0.0F, 16.0F}},
                      {"FieldLight6", {16.0F, 0.0F, 48.0F}},
                      {"FieldLight10", {48.0F, 0.0F, 48.0F}},
                      {"FieldLight3", {-16.0F, 0.0F, 16.0F}},  // VR stage (03)
                      {"FieldLight20", {80.0F, 0.0F, 16.0F}},  // 2-hop east of FieldLight1
                  }));
        romfs.Add("/World/Byaml/FieldLight1_stage.byaml",
                  buildStageByaml({"fld_o_01", "fld_o_02_low"}));
        romfs.Add("/World/Byaml/FieldLight2_stage.byaml",
                  buildStageByaml({"fld_o_02", "fld_o_01_low", "fld_o_03_low", "fld_o_1A_low", "fld_o_12_low", "fld_o_1B_low"}));
        romfs.Add("/World/Byaml/FieldLight6_stage.byaml", buildStageByaml({"fld_o_1A"}));
        romfs.Add("/World/Byaml/FieldLight10_stage.byaml", buildStageByaml({"fld_o_12"}));
        romfs.Add("/World/Byaml/FieldLight3_stage.byaml", buildStageByaml({"fld_o_03"}));
        romfs.Add("/World/Byaml/FieldLight20_stage.byaml", buildStageByaml({"fld_o_1B"}));
        romfs.Add("/Archive/FieldLight1.szs",
                  buildTestSarc({{"World/MapActor/fld_o_01.bch", "FULL1_ORIG_MESH"},
                                 {"World/MapActor/fld_o_02_low.bch", "LOW2_STRIP"}}));
        romfs.Add("/Archive/FieldLight2.szs",
                  buildTestSarc({{"World/MapActor/fld_o_02.bch", "FULL2_DETAIL_MESH"},
                                 {"World/MapActor/fld_o_01_low.bch", "LOW1_STRIP"},
                                 {"World/MapActor/fld_o_03_low.bch", "LOW3_VR_STRIP"},
                                 {"World/MapActor/fld_o_1A_low.bch", "LOW1A_CARD_STRIP"},
                                 {"World/MapActor/fld_o_12_low.bch", "LOW12_DIAG_STRIP"},
                                 {"World/MapActor/fld_o_1B_low.bch", "LOW1B_TWOHOP_STRIP"}}));
        romfs.Add("/Archive/FieldLight6.szs",
                  buildTestSarc({{"World/MapActor/fld_o_1A.bch", "FULL1A_DETAIL_MESH"}}));
        romfs.Add("/Archive/FieldLight10.szs",
                  buildTestSarc({{"World/MapActor/fld_o_12.bch", "FULL12_DIAG_MESH"}}));
        romfs.Add("/Archive/FieldLight3.szs",
                  buildTestSarc({{"World/MapActor/fld_o_03.bch", "FULL3_VR_SKYBOX"}}));
        romfs.Add("/Archive/FieldLight20.szs",
                  buildTestSarc({{"World/MapActor/fld_o_1B.bch", "FULL1B_TWOHOP_MESH"}}));
        // Lorule: FieldDark39 (Octoball Derby) intentionally precedes FieldDark23
        // with the same MainFld fld_u_28 to verify ordering fix.
        romfs.Add("/World/Byaml/FieldDark_course.byaml",
                  buildCourseByaml({
                      {"FieldDark39", {16.0F, 0.0F, 112.0F}},
                      {"FieldDark23", {-112.0F, 0.0F, 48.0F}},
                      {"FieldDark24", {-80.0F, 0.0F, 48.0F}},
                      {"FieldDark16", {-112.0F, 0.0F, 16.0F}},
                  }));
        romfs.Add("/World/Byaml/FieldDark39_stage.byaml", buildStageByaml({"fld_u_28"}));
        romfs.Add("/World/Byaml/FieldDark23_stage.byaml", buildStageByaml({"fld_u_28"}));
        romfs.Add("/World/Byaml/FieldDark24_stage.byaml", buildStageByaml({"fld_u_29"}));
        romfs.Add("/World/Byaml/FieldDark16_stage.byaml", buildStageByaml({"fld_u_18", "fld_u_28_low"}));
        romfs.Add("/Archive/FieldDark39.szs",
                  buildTestSarc({{"World/MapActor/fld_u_28.bch", "OCTOBALL_DARK39_MESH"}}));
        romfs.Add("/Archive/FieldDark23.szs",
                  buildTestSarc({{"World/MapActor/fld_u_28.bch", "REAL_DARK23_MESH"}}));
        romfs.Add("/Archive/FieldDark24.szs",
                  buildTestSarc({{"World/MapActor/fld_u_29.bch", "REAL_DARK24_MESH"}}));
        romfs.Add("/Archive/FieldDark16.szs",
                  buildTestSarc({{"World/MapActor/fld_u_18.bch", "REAL_DARK16_MESH"},
                                 {"World/MapActor/fld_u_28_low.bch", "LOW_DARK23_STRIP"}}));

        StarboardCtr::TitleRomFsReader reader{};
        reader.Context = &romfs;
        reader.LocateFile = [](void* ctx, std::string_view p, uint64_t* outOff, uint64_t* outSz) -> bool {
            const auto* r = static_cast<const SyntheticRomFs*>(ctx);
            for (const auto& e : r->Files) {
                if (e.Path == p) {
                    *outOff = e.Offset;
                    *outSz = e.Size;
                    return true;
                }
            }
            return false;
        };
        reader.ReadRange = [](void* ctx, uint64_t off, std::span<uint8_t> dst) -> bool {
            const auto* r = static_cast<const SyntheticRomFs*>(ctx);
            ++r->ReadCalls;
            if (off + dst.size() > r->Blob.size()) return false;
            std::memcpy(dst.data(), r->Blob.data() + off, dst.size());
            return true;
        };
        const auto cacheTmpPath =
            (std::filesystem::temp_directory_path() / "albw_overworld_lod_test.v4.cache").string();
        std::error_code rmEc;
        std::filesystem::remove(cacheTmpPath, rmEc);

        std::vector<StarboardCtr::TitleVirtualRomFsFile> virtualFiles;
        romfs.ReadCalls = 0U;
        BuildAlbwOverworldLodVirtualRomFsFilesCached(reader, cacheTmpPath, virtualFiles);
        const uint64_t coldReads = romfs.ReadCalls;
        Require(coldReads > 4U, "Cold LOD build scans stage BYAMLs and SARC headers");

        const auto findVfile = [](const std::vector<StarboardCtr::TitleVirtualRomFsFile>& list,
                                  std::string_view path) -> const StarboardCtr::TitleVirtualRomFsFile* {
            for (const auto& vf : list) {
                if (vf.Path == path) return &vf;
            }
            return nullptr;
        };
        const auto* stage1Byaml = findVfile(virtualFiles, "/World/Byaml/FieldLight1_stage.byaml");
        const auto* area1Szs = findVfile(virtualFiles, "/Archive/FieldLight1.szs");
        const auto* dark24Szs = findVfile(virtualFiles, "/Archive/FieldDark24.szs");
        const auto* dark39Szs = findVfile(virtualFiles, "/Archive/FieldDark39.szs");
        Require(stage1Byaml != nullptr && !stage1Byaml->StaticData.empty(),
                "BuildAlbwOverworldLodVirtualRomFsFiles emits patched FieldLight1_stage.byaml");
        Require(area1Szs != nullptr && static_cast<bool>(area1Szs->LazyGenerator),
                "BuildAlbwOverworldLodVirtualRomFsFiles emits lazy FieldLight1.szs");
        Require(dark24Szs != nullptr && static_cast<bool>(dark24Szs->LazyGenerator),
                "FieldDark24 emits lazy SARC with real FieldDark23 neighbour");
        Require(dark39Szs == nullptr,
                "FieldDark39 Octoball Derby is skipped before seenMainFlds");

        std::vector<uint8_t> coldArea1Szs;
        if (stage1Byaml != nullptr && area1Szs != nullptr && area1Szs->LazyGenerator) {
            const std::string_view byamlView(
                reinterpret_cast<const char*>(stage1Byaml->StaticData.data()),
                stage1Byaml->StaticData.size());
            Require(byamlView.find("fld_o_1A_low") != std::string_view::npos &&
                        byamlView.find("fld_o_12_low") != std::string_view::npos &&
                        byamlView.find("fld_o_1B_low") == std::string_view::npos,
                    "1-hop cardinal and diagonal neighbours injected into stage BYAML while unreachable 2-hop lowland is skipped");
            Require(byamlView.find("fld_o_03_low") == std::string_view::npos,
                    "high-altitude VR stage (03) is never injected into lowland stage BYAML");
            const size_t firstPos = byamlView.find("fld_o_02_low");
            Require(firstPos != std::string_view::npos &&
                        byamlView.find("fld_o_02_low", firstPos + 1U) == std::string_view::npos,
                    "existing vanilla _low entry is updated in-place without duplicating in BYAML string table");

            const bool genOk = area1Szs->LazyGenerator(
                [&](uint64_t off, std::span<uint8_t> dst) -> bool {
                    return reader.ReadRange(reader.Context, off, dst);
                },
                coldArea1Szs);
            Require(genOk && coldArea1Szs.size() == area1Szs->VirtualSize,
                    "LazyGenerator synthesizes exact VirtualSize for FieldLight1.szs");
            std::vector<uint8_t> genSarc;
            Require(DecompressAlbwYaz0(coldArea1Szs, genSarc), "Synthesized FieldLight1.szs decompresses");
            const std::string_view sarcView(
                reinterpret_cast<const char*>(genSarc.data()), genSarc.size());
            Require(sarcView.find("FULL2_DETAIL_MESH") != std::string_view::npos &&
                        sarcView.find("FULL1A_DETAIL_MESH") != std::string_view::npos &&
                        sarcView.find("FULL12_DIAG_MESH") != std::string_view::npos,
                    "1-hop cardinal and diagonal neighbours (including upgraded vanilla _low) mount full BCHs");
            Require(sarcView.find("LOW1B_TWOHOP_STRIP") == std::string_view::npos &&
                        sarcView.find("FULL1B_TWOHOP_MESH") == std::string_view::npos,
                    "unreachable 2-hop lowland neighbour is omitted from lowland SARC for fast region hops");
            Require(sarcView.find("FULL3_VR_SKYBOX") == std::string_view::npos &&
                        sarcView.find("LOW3_VR_STRIP") == std::string_view::npos,
                    "VR stage 03 full and _low BCHs are never injected into lowland SARC");
        }
        if (dark24Szs != nullptr && dark24Szs->LazyGenerator) {
            std::vector<uint8_t> genDark24;
            const bool ok = dark24Szs->LazyGenerator(
                [&](uint64_t off, std::span<uint8_t> dst) -> bool {
                    return reader.ReadRange(reader.Context, off, dst);
                },
                genDark24);
            std::vector<uint8_t> decDark24;
            Require(ok && DecompressAlbwYaz0(genDark24, decDark24), "FieldDark24.szs decompresses");
            const std::string_view darkView(
                reinterpret_cast<const char*>(decDark24.data()), decDark24.size());
            Require(darkView.find("REAL_DARK23_MESH") != std::string_view::npos &&
                        darkView.find("OCTOBALL_DARK39_MESH") == std::string_view::npos,
                    "FieldDark24 receives real FieldDark23 full fld_u_28 donor instead of FieldDark39");
        }
        // Verify ALBWLD06 v6 magic header on disk so v5 caches are cleanly invalidated.
        {
            std::FILE* hfp = std::fopen(cacheTmpPath.c_str(), "rb");
            Require(hfp != nullptr, "v6 LOD cache file written on cold build");
            if (hfp != nullptr) {
                std::array<uint8_t, 12U> hdr{};
                const size_t n = std::fread(hdr.data(), 1U, hdr.size(), hfp);
                std::fclose(hfp);
                const uint32_t ver = static_cast<uint32_t>(hdr[8]) |
                                     (static_cast<uint32_t>(hdr[9]) << 8U) |
                                     (static_cast<uint32_t>(hdr[10]) << 16U) |
                                     (static_cast<uint32_t>(hdr[11]) << 24U);
                Require(n == hdr.size() && std::memcmp(hdr.data(), "ALBWLD06", 8U) == 0 && ver == 6U,
                        "LOD cache uses ALBWLD06 magic and version 6");
            }
        }

        // Warm LOD cache hit: only 2 course BYAML reads, byte-for-byte identical output.
        std::vector<StarboardCtr::TitleVirtualRomFsFile> warmFiles;
        romfs.ReadCalls = 0U;
        BuildAlbwOverworldLodVirtualRomFsFilesCached(reader, cacheTmpPath, warmFiles);
        Require(romfs.ReadCalls == 2U,
                "Warm LOD binary cache hit reads only the 2 course BYAMLs (zero stage/SZS scans)");
        Require(warmFiles.size() == virtualFiles.size(),
                "Warm LOD cache produces exact same virtual file count");
        bool cacheMatch = (warmFiles.size() == virtualFiles.size());
        for (size_t i = 0U; cacheMatch && i < warmFiles.size(); ++i) {
            if (warmFiles[i].Path != virtualFiles[i].Path ||
                warmFiles[i].VirtualSize != virtualFiles[i].VirtualSize ||
                warmFiles[i].StaticData != virtualFiles[i].StaticData) {
                cacheMatch = false;
            }
        }
        Require(cacheMatch, "Warm LOD cache preserves exact paths, VirtualSize, and StaticData");
        const auto* warmArea1Szs = findVfile(warmFiles, "/Archive/FieldLight1.szs");
        std::vector<uint8_t> warmArea1Bytes;
        Require(warmArea1Szs != nullptr && warmArea1Szs->LazyGenerator &&
                    warmArea1Szs->LazyGenerator(
                        [&](uint64_t off, std::span<uint8_t> dst) -> bool {
                            return reader.ReadRange(reader.Context, off, dst);
                        },
                        warmArea1Bytes) &&
                    warmArea1Bytes == coldArea1Szs,
                "Warm LOD cache LazyGenerator synthesizes byte-for-byte identical SARC");

        // Corrupt cache file -> checksum rejects cleanly and rebuilds.
        {
            std::FILE* cfp = std::fopen(cacheTmpPath.c_str(), "r+b");
            Require(cfp != nullptr, "LOD cache file exists on disk");
            if (cfp != nullptr) {
                std::fseek(cfp, 40L, SEEK_SET);
                uint8_t b = 0U;
                if (std::fread(&b, 1U, 1U, cfp) == 1U) {
                    b ^= 0x5AU;
                    std::fseek(cfp, 40L, SEEK_SET);
                    std::fwrite(&b, 1U, 1U, cfp);
                }
                std::fclose(cfp);
            }
            std::vector<StarboardCtr::TitleVirtualRomFsFile> recoveredFiles;
            romfs.ReadCalls = 0U;
            BuildAlbwOverworldLodVirtualRomFsFilesCached(reader, cacheTmpPath, recoveredFiles);
            Require(romfs.ReadCalls > 4U && recoveredFiles.size() == virtualFiles.size(),
                    "Corrupted LOD cache fails checksum and rebuilds cleanly");
        }

        // Mutating FieldLight_course.byaml invalidates cache fingerprint and rebuilds.
        {
            auto mutatedCourse = buildCourseByaml({
                {"FieldLight1", {16.0F, 0.0F, 16.0F}},
                {"FieldLight2", {48.0F, 0.0F, 16.0F}},
                {"FieldLight6", {16.0F, 0.0F, 48.0F}},
            });
            romfs.Replace("/World/Byaml/FieldLight_course.byaml", mutatedCourse);
            std::vector<StarboardCtr::TitleVirtualRomFsFile> invalidatedFiles;
            romfs.ReadCalls = 0U;
            BuildAlbwOverworldLodVirtualRomFsFilesCached(reader, cacheTmpPath, invalidatedFiles);
            Require(romfs.ReadCalls > 4U && invalidatedFiles.size() < virtualFiles.size(),
                    "Changed course BYAML invalidates LOD cache fingerprint and rebuilds");
        }
        std::filesystem::remove(cacheTmpPath, rmEc);
    }

    // In-place H3D BCH Clipper unit tests: Rules A/B/C/D, L3 compaction +
    // degenerate tail padding (coalescer safety), smc==1 0x228 update, L1/L2
    // bottom-up AABB refit, shared-vs-exclusive nodevis clearing, viewer ground
    // grid chasm filtering, and self-skirt clipping on covered borders only.
    {
        struct SynthTri {
            std::array<float, 3> V0;
            std::array<float, 3> V1;
            std::array<float, 3> V2;
        };
        struct SynthMeshSpec {
            std::string MatName;
            uint16_t NodeIdx = 0U;
            bool UseU16 = true;
            bool HasSm = false;
            std::vector<std::vector<SynthTri>> Chunks;
        };
        struct SynthBchOffsets {
            std::vector<uint32_t> L2Offs;
            std::vector<uint32_t> L3Offs;
            std::vector<uint32_t> Sm228Offs;
            std::vector<std::vector<uint32_t>> IdxOffs;
            uint32_t VisOff = 0U;
            uint32_t RelocOff = 0U;
            uint32_t RelocLen = 0U;
        };

        auto buildSynthBch = [](const std::vector<SynthMeshSpec>& meshes, uint32_t nodeCount,
                                SynthBchOffsets& outOffs) -> std::vector<uint8_t> {
            outOffs = {};
            std::vector<uint8_t> contents;
            std::vector<uint8_t> strings;
            std::vector<uint8_t> commands;
            std::vector<uint8_t> raw;
            std::vector<uint32_t> relocs; // packed (src<<29) | (tgt<<25) | ptr

            auto pushU16 = [](std::vector<uint8_t>& v, uint16_t x) {
                v.push_back(static_cast<uint8_t>(x & 0xFFU));
                v.push_back(static_cast<uint8_t>((x >> 8U) & 0xFFU));
            };
            auto pushU32 = [](std::vector<uint8_t>& v, uint32_t x) {
                v.push_back(static_cast<uint8_t>(x & 0xFFU));
                v.push_back(static_cast<uint8_t>((x >> 8U) & 0xFFU));
                v.push_back(static_cast<uint8_t>((x >> 16U) & 0xFFU));
                v.push_back(static_cast<uint8_t>((x >> 24U) & 0xFFU));
            };
            auto pushF32 = [&](std::vector<uint8_t>& v, float x) {
                pushU32(v, std::bit_cast<uint32_t>(x));
            };
            auto wrU32 = [](std::vector<uint8_t>& v, size_t off, uint32_t x) {
                v[off] = static_cast<uint8_t>(x & 0xFFU);
                v[off + 1U] = static_cast<uint8_t>((x >> 8U) & 0xFFU);
                v[off + 2U] = static_cast<uint8_t>((x >> 16U) & 0xFFU);
                v[off + 3U] = static_cast<uint8_t>((x >> 24U) & 0xFFU);
            };
            auto addReloc = [&](uint32_t srcSect, uint32_t byteOffInSrc, uint32_t tgtSect) {
                const uint32_t ptrField = (tgtSect == 1U) ? byteOffInSrc : (byteOffInSrc >> 2U);
                relocs.push_back((srcSect << 29U) | (tgtSect << 25U) | (ptrField & 0x1FFFFFFU));
            };
            auto addStr = [&](const std::string& s) -> uint32_t {
                const uint32_t off = static_cast<uint32_t>(strings.size());
                strings.insert(strings.end(), s.begin(), s.end());
                strings.push_back(0U);
                return off;
            };

            // Contents layout:
            // [0..11]: dict 0 (modelsPtr, modelCount=1, modelsTree=0)
            // [12..15]: modelPtrs[0] -> mo
            contents.resize(16U, 0U);
            wrU32(contents, 0U, 12U);
            addReloc(0U, 0U, 0U);
            wrU32(contents, 4U, 1U);

            const uint32_t mo = static_cast<uint32_t>(contents.size());
            wrU32(contents, 12U, mo);
            addReloc(0U, 12U, 0U);
            contents.resize(mo + 0x90U, 0U);

            // Materials Patricia tree (root + meshes.size() nodes)
            const uint32_t matTreeOff = static_cast<uint32_t>(contents.size());
            contents.resize(matTreeOff + 12U * (meshes.size() + 1U), 0U);
            for (size_t i = 0U; i < meshes.size(); ++i) {
                const uint32_t strOff = addStr(meshes[i].MatName);
                const uint32_t nOff = matTreeOff + 12U * static_cast<uint32_t>(i + 1U);
                wrU32(contents, nOff + 8U, strOff);
                addReloc(0U, nOff + 8U, 1U);
            }
            wrU32(contents, mo + 56U, static_cast<uint32_t>(meshes.size()));
            wrU32(contents, mo + 60U, matTreeOff);
            addReloc(0U, mo + 60U, 0U);

            // Meshes array (0x38 each) + culling array (28 each)
            const uint32_t meshArrOff = static_cast<uint32_t>(contents.size());
            contents.resize(meshArrOff + meshes.size() * 0x38U, 0U);
            wrU32(contents, mo + 64U, meshArrOff);
            addReloc(0U, mo + 64U, 0U);
            wrU32(contents, mo + 68U, static_cast<uint32_t>(meshes.size()));

            const uint32_t cullArrOff = static_cast<uint32_t>(contents.size());
            contents.resize(cullArrOff + meshes.size() * 28U, 0U);
            wrU32(contents, mo + 104U, cullArrOff);
            addReloc(0U, mo + 104U, 0U);
            wrU32(contents, mo + 108U, static_cast<uint32_t>(meshes.size()));

            // Node visibility bitfield (all visible initially)
            const uint32_t visOff = static_cast<uint32_t>(contents.size());
            const uint32_t visBytes = ((nodeCount + 7U) / 8U + 3U) & ~3U;
            contents.resize(visOff + visBytes, 0xFFU);
            wrU32(contents, mo + 124U, visOff);
            addReloc(0U, mo + 124U, 0U);
            wrU32(contents, mo + 128U, nodeCount);
            wrU32(contents, mo + 136U, nodeCount);

            std::vector<uint32_t> relL2Offs, relL3Offs, relSm228Offs;
            std::vector<std::vector<uint32_t>> relIdxOffs;

            for (size_t mi = 0U; mi < meshes.size(); ++mi) {
                const auto& ms = meshes[mi];
                const uint32_t eo = meshArrOff + static_cast<uint32_t>(mi) * 0x38U;
                contents[eo] = static_cast<uint8_t>(mi & 0xFFU);
                contents[eo + 4U] = static_cast<uint8_t>(ms.NodeIdx & 0xFFU);

                // Append vertex buffer in raw (stride=12, float3 pos)
                while ((raw.size() & 3U) != 0U) raw.push_back(0U);
                const uint32_t vboRel = static_cast<uint32_t>(raw.size());
                uint32_t vtxCursor = 0U;
                std::vector<uint32_t> chunkIdxRel;
                std::vector<uint32_t> chunkIdxCnt;
                for (const auto& ch : ms.Chunks) {
                    for (const auto& t : ch) {
                        for (float f : t.V0) pushF32(raw, f);
                        for (float f : t.V1) pushF32(raw, f);
                        for (float f : t.V2) pushF32(raw, f);
                    }
                }
                while ((raw.size() & 3U) != 0U) raw.push_back(0U);
                for (const auto& ch : ms.Chunks) {
                    chunkIdxRel.push_back(static_cast<uint32_t>(raw.size()));
                    const uint32_t nIdx = static_cast<uint32_t>(ch.size()) * 3U;
                    chunkIdxCnt.push_back(nIdx);
                    for (uint32_t k = 0U; k < nIdx; ++k) {
                        if (ms.UseU16) {
                            pushU16(raw, static_cast<uint16_t>(vtxCursor++));
                        } else {
                            raw.push_back(static_cast<uint8_t>(vtxCursor++));
                        }
                    }
                }
                while ((raw.size() & 3U) != 0U) raw.push_back(0U);
                relIdxOffs.push_back(chunkIdxRel);

                // Emit enc PICA command list (0x201..0x205, 0x2bb, 0x2bc, uni6=0, uni7=1)
                while ((commands.size() & 7U) != 0U) commands.push_back(0U);
                const uint32_t encRel = static_cast<uint32_t>(commands.size());
                auto emitCmd = [&](uint32_t reg, uint32_t val, bool relocRaw = false) {
                    const uint32_t pOff = static_cast<uint32_t>(commands.size());
                    pushU32(commands, val);
                    pushU32(commands, 0x000F0000U | (reg & 0xFFFFU));
                    if (relocRaw) addReloc(2U, pOff, 5U);
                };
                // attr 0: type=3 (f32), count=3 ((3-1)<<2 | 3 = 0xB), stride=12, ncomp=1, perm=0, inmap=0
                emitCmd(0x201U, 0x0000000BU);
                emitCmd(0x202U, 0x00000000U);
                emitCmd(0x203U, vboRel, true);
                emitCmd(0x204U, 0x00000000U);
                emitCmd(0x205U, (1U << 28U) | (12U << 16U));
                emitCmd(0x2BBU, 0x00000000U);
                emitCmd(0x2BCU, 0x00000000U);
                emitCmd(0x2C0U, 6U);
                for (int k = 0; k < 4; ++k) emitCmd(0x2C1U, 0U); // uni6 posOff = 0
                // uni7 [w, z, y, x] -> x=1.0F is word 3
                emitCmd(0x2C1U, 0U);
                emitCmd(0x2C1U, 0U);
                emitCmd(0x2C1U, 0U);
                emitCmd(0x2C1U, std::bit_cast<uint32_t>(1.0F));
                const uint32_t encWords = (static_cast<uint32_t>(commands.size()) - encRel) / 4U;
                wrU32(contents, eo + 8U, encRel);
                addReloc(0U, eo + 8U, 2U);
                wrU32(contents, eo + 12U, encWords);

                // Optional sm (smc == 1)
                if (ms.HasSm) {
                    const uint32_t smOff = static_cast<uint32_t>(contents.size());
                    contents.resize(smOff + 0x34U, 0U);
                    while ((commands.size() & 7U) != 0U) commands.push_back(0U);
                    const uint32_t smCmdRel = static_cast<uint32_t>(commands.size());
                    const uint32_t p227 = static_cast<uint32_t>(commands.size());
                    pushU32(commands, chunkIdxRel[0]);
                    pushU32(commands, 0x000F0227U);
                    addReloc(2U, p227, ms.UseU16 ? 7U : 8U);
                    const uint32_t p228 = static_cast<uint32_t>(commands.size());
                    uint32_t totCnt = 0U;
                    for (uint32_t c : chunkIdxCnt) totCnt += c;
                    pushU32(commands, totCnt);
                    pushU32(commands, 0x000F0228U);
                    relSm228Offs.push_back(p228);
                    const uint32_t smCmdWords = (static_cast<uint32_t>(commands.size()) - smCmdRel) / 4U;
                    wrU32(contents, smOff + 0x2CU, smCmdRel);
                    addReloc(0U, smOff + 0x2CU, 2U);
                    wrU32(contents, smOff + 0x30U, smCmdWords);
                    wrU32(contents, eo + 16U, smOff);
                    addReloc(0U, eo + 16U, 0U);
                    wrU32(contents, eo + 20U, 1U);
                } else {
                    relSm228Offs.push_back(0U);
                }

                // Build L1 (1 leaf if 1 chunk, or 1 parent + 2 leaves if 2 chunks), L2, L3
                const uint32_t c3 = static_cast<uint32_t>(ms.Chunks.size());
                const uint32_t c1 = (c3 == 2U) ? 3U : 1U;
                const uint32_t p1 = static_cast<uint32_t>(contents.size());
                if (c3 == 2U) {
                    // Node 0: internal (left=1, right=2, next=0, firstL3=0, l3Cnt=2)
                    // Node 1: leaf 0 (left=1, right=1, next=2, firstL3=0, l3Cnt=1)
                    // Node 2: leaf 1 (left=2, right=2, next=0, firstL3=1, l3Cnt=1)
                    const uint8_t nodes[24] = {
                        1, 2, 0, 0, 2, 0, 0, 0,
                        1, 1, 2, 0, 1, 0, 0, 0,
                        2, 2, 0, 1, 1, 0, 0, 0,
                    };
                    contents.insert(contents.end(), std::begin(nodes), std::end(nodes));
                } else {
                    const uint8_t node[8] = {0, 0, 0, 0, 1, 0, 0, 0};
                    contents.insert(contents.end(), std::begin(node), std::end(node));
                }
                const uint32_t p2 = static_cast<uint32_t>(contents.size());
                relL2Offs.push_back(p2);
                contents.resize(p2 + c1 * 24U, 0U);
                // Populate real L2 AABBs (matching real ALBW BCHs) so O(1) L2-BVH
                // chunk pruning is exercised directly by the test.
                auto writeL2Box = [&](uint32_t nodeIdx, float minX, float minY, float minZ,
                                      float maxX, float maxY, float maxZ) {
                    const uint32_t bo = p2 + nodeIdx * 24U;
                    const float vals[6] = {
                        0.5F * (minX + maxX), 0.5F * (minY + maxY), 0.5F * (minZ + maxZ),
                        0.5F * (maxX - minX) + 0.01F, 0.5F * (maxY - minY) + 0.01F,
                        0.5F * (maxZ - minZ) + 0.01F,
                    };
                    for (uint32_t vi = 0U; vi < 6U; ++vi) {
                        wrU32(contents, bo + vi * 4U, std::bit_cast<uint32_t>(vals[vi]));
                    }
                };
                float rMinX = 1e9F, rMinY = 1e9F, rMinZ = 1e9F;
                float rMaxX = -1e9F, rMaxY = -1e9F, rMaxZ = -1e9F;
                for (uint32_t j = 0U; j < c3; ++j) {
                    float cMinX = 1e9F, cMinY = 1e9F, cMinZ = 1e9F;
                    float cMaxX = -1e9F, cMaxY = -1e9F, cMaxZ = -1e9F;
                    for (const auto& tri : ms.Chunks[j]) {
                        for (const auto* vp : {&tri.V0, &tri.V1, &tri.V2}) {
                            const auto& v = *vp;
                            cMinX = std::min(cMinX, v[0]); cMaxX = std::max(cMaxX, v[0]);
                            cMinY = std::min(cMinY, v[1]); cMaxY = std::max(cMaxY, v[1]);
                            cMinZ = std::min(cMinZ, v[2]); cMaxZ = std::max(cMaxZ, v[2]);
                        }
                    }
                    rMinX = std::min(rMinX, cMinX); rMaxX = std::max(rMaxX, cMaxX);
                    rMinY = std::min(rMinY, cMinY); rMaxY = std::max(rMaxY, cMaxY);
                    rMinZ = std::min(rMinZ, cMinZ); rMaxZ = std::max(rMaxZ, cMaxZ);
                    writeL2Box(c3 == 2U ? (1U + j) : 0U, cMinX, cMinY, cMinZ, cMaxX, cMaxY, cMaxZ);
                }
                if (c3 == 2U) {
                    writeL2Box(0U, rMinX, rMinY, rMinZ, rMaxX, rMaxY, rMaxZ);
                }
                const uint32_t p3 = static_cast<uint32_t>(contents.size());
                relL3Offs.push_back(p3);
                for (uint32_t j = 0U; j < c3; ++j) {
                    const uint32_t entryOff = static_cast<uint32_t>(contents.size());
                    pushU32(contents, chunkIdxRel[j]);
                    addReloc(0U, entryOff, ms.UseU16 ? 7U : 8U);
                    pushU32(contents, chunkIdxCnt[j]);
                }
                const uint32_t co = cullArrOff + static_cast<uint32_t>(mi) * 28U;
                wrU32(contents, co + 0U, p1); addReloc(0U, co + 0U, 0U);
                wrU32(contents, co + 4U, c1);
                wrU32(contents, co + 8U, p2); addReloc(0U, co + 8U, 0U);
                wrU32(contents, co + 12U, c1);
                wrU32(contents, co + 16U, p3); addReloc(0U, co + 16U, 0U);
                wrU32(contents, co + 20U, c3);
                wrU32(contents, co + 24U, 0xFFFF2689U);
            }

            while ((contents.size() & 3U) != 0U) contents.push_back(0U);
            while ((strings.size() & 3U) != 0U) strings.push_back(0U);
            while ((commands.size() & 7U) != 0U) commands.push_back(0U);
            while ((raw.size() & 3U) != 0U) raw.push_back(0U);

            const uint32_t hdrLen = 0x40U;
            const uint32_t contentsOff = hdrLen;
            const uint32_t stringsOff = contentsOff + static_cast<uint32_t>(contents.size());
            const uint32_t commandsOff = stringsOff + static_cast<uint32_t>(strings.size());
            const uint32_t rawOff = commandsOff + static_cast<uint32_t>(commands.size());
            const uint32_t relocOff = rawOff + static_cast<uint32_t>(raw.size());
            const uint32_t relocLen = static_cast<uint32_t>(relocs.size()) * 4U;

            std::vector<uint8_t> bch;
            bch.reserve(relocOff + relocLen);
            bch.push_back('B'); bch.push_back('C'); bch.push_back('H'); bch.push_back(0U);
            bch.push_back(0x21U); bch.push_back(0x21U); pushU16(bch, 0xA2E1U);
            pushU32(bch, contentsOff);
            pushU32(bch, stringsOff);
            pushU32(bch, commandsOff);
            pushU32(bch, rawOff);
            pushU32(bch, 0U); // rawext
            pushU32(bch, relocOff);
            pushU32(bch, static_cast<uint32_t>(contents.size()));
            pushU32(bch, static_cast<uint32_t>(strings.size()));
            pushU32(bch, static_cast<uint32_t>(commands.size()));
            pushU32(bch, static_cast<uint32_t>(raw.size()));
            pushU32(bch, 0U); // rawext_len
            pushU32(bch, relocLen);
            pushU32(bch, 0U); // uninit_data
            pushU32(bch, 0U); // uninit_cmd
            bch.insert(bch.end(), contents.begin(), contents.end());
            bch.insert(bch.end(), strings.begin(), strings.end());
            bch.insert(bch.end(), commands.begin(), commands.end());
            bch.insert(bch.end(), raw.begin(), raw.end());
            for (uint32_t r : relocs) pushU32(bch, r);

            outOffs.VisOff = contentsOff + visOff;
            outOffs.RelocOff = relocOff;
            outOffs.RelocLen = relocLen;
            for (uint32_t x : relL2Offs) outOffs.L2Offs.push_back(contentsOff + x);
            for (uint32_t x : relL3Offs) outOffs.L3Offs.push_back(contentsOff + x);
            for (uint32_t x : relSm228Offs) outOffs.Sm228Offs.push_back(x ? (commandsOff + x) : 0U);
            for (const auto& v : relIdxOffs) {
                std::vector<uint32_t> abs;
                for (uint32_t x : v) abs.push_back(rawOff + x);
                outOffs.IdxOffs.push_back(std::move(abs));
            }
            return bch;
        };

        auto rd32 = [](std::span<const uint8_t> b, size_t o) -> uint32_t {
            return static_cast<uint32_t>(b[o]) | (static_cast<uint32_t>(b[o + 1U]) << 8U) |
                   (static_cast<uint32_t>(b[o + 2U]) << 16U) | (static_cast<uint32_t>(b[o + 3U]) << 24U);
        };
        auto rd16 = [](std::span<const uint8_t> b, size_t o) -> uint16_t {
            return static_cast<uint16_t>(b[o]) | (static_cast<uint16_t>(b[o + 1U]) << 8U);
        };
        auto rdf = [&](std::span<const uint8_t> b, size_t o) -> float {
            return std::bit_cast<float>(rd32(b, o));
        };

        // Donor test BCH (Build 8 zero-slice pruner + widened 30N/20S/34X keep box +
        // water/shallow skirt VBO clamp + dead-mesh BVH collapse):
        //  Mesh 0 (m_shadow, node 0, u8, smc=1, 2 chunks -> 3-node L1 BVH):
        //    whole-mesh shadow drop collapses its 3-node BVH to 1 degenerate leaf!
        //  Mesh 1 (m_o_groundA, node 1, u16, 2 chunks -> 3-node L1 BVH):
        //    Chunk 0 (inside keep box): 4 skirt tris (keep, straddle->clamp z=-16, 2 outside->drop)
        //    Chunk 1 (z=+21..+22.5, RelZ=+32 -> w.z=+53..+54.5 > ViewerHalfZ+BandSouth=36 -> outside keep box):
        //      O(1) L2-AABB whole-chunk prune -> 0 tris, L2 leaf y=-1e5/ext=0!
        //  Mesh 2 (m_o_TreeLight, node 1 SHARED with Mesh 1, u8, smc=1):
        //    Chunk 0 (1 tall border tree overhanging z=-17): NON-SKIRT material -> kept 100% INTACT!
        //  Mesh 3 (m_o_water, node 1, u16, 1 chunk):
        //    water skirt straddling z=-22 -> kept & clamped in-place to DonorHalfZ=-16.0!
        SynthBchOffsets offs{};
        std::vector<uint8_t> donorBch = buildSynthBch(
            {
                {"m_shadow", 0U, false, true, {
                    {{{{0, 0, 0}, {1, 0, 0}, {0, 0, 1}}}},
                    {{{{2, 0, 0}, {3, 0, 0}, {2, 0, 1}}}},
                }},
                {"m_o_groundA", 1U, true, false, {
                    {
                        {{-2.0F, 0.0F, -10.0F}, {2.0F, 0.0F, -10.0F}, {0.0F, 0.5F, -8.0F}},   // keep inside
                        {{-2.0F, 3.0F, -13.5F}, {2.0F, 3.0F, -13.5F}, {0.0F, 3.0F, -27.0F}},  // straddle -> keep & clamp z=-16
                        {{-1.0F, 3.0F, -17.0F}, {1.0F, 3.0F, -17.0F}, {0.0F, 3.0F, -16.8F}},  // all 3 outside -> drop
                        {{-1.0F, 0.0F, -19.0F}, {1.0F, 0.0F, -19.0F}, {0.0F, 0.0F, -18.8F}},  // all 3 outside -> drop
                    },
                    {
                        {{-1.0F, 0.0F, 21.0F}, {1.0F, 0.0F, 21.0F}, {0.0F, 0.0F, 21.5F}},     // L2-AABB outside 20S keep box -> prune
                        {{-1.0F, 7.0F, 22.0F}, {1.0F, 7.0F, 22.0F}, {0.0F, 7.5F, 22.5F}},     // L2-AABB outside 20S keep box -> prune
                    },
                }},
                {"m_o_TreeLight", 1U, false, true, {{{{-1.0F, 7.5F, -17.0F}, {1.0F, 7.5F, -17.0F}, {0.0F, 7.5F, -15.5F}}}}},
                {"m_o_water", 1U, true, false, {{
                    {{-2.0F, -3.0F, -14.0F}, {2.0F, -3.0F, -14.0F}, {0.0F, -3.0F, -22.0F}},   // straddling water -> clamp z=-16
                    {{-2.0F, -3.0F, -18.0F}, {2.0F, -3.0F, -18.0F}, {0.0F, -3.0F, -20.0F}},   // all 3 outside water -> drop
                }}},
            },
            2U, offs);
        const std::vector<uint8_t> origRelocs(donorBch.begin() + offs.RelocOff,
                                              donorBch.begin() + offs.RelocOff + offs.RelocLen);
        const size_t origSize = donorBch.size();

        AlbwBchDonorClipParams cp{};
        Require(cp.BandNorth == 30.0F && cp.BandSouth == 20.0F && cp.BandSide == 34.0F,
                "Build 8 donor keep box defaults widen to 30N / 20S / 34X");
        cp.DonorHalfX = 16.0F;
        cp.DonorHalfZ = 16.0F;
        cp.ViewerHalfX = 16.0F;
        cp.ViewerHalfZ = 16.0F;
        cp.RelX = 0.0F;
        cp.RelY = 0.0F;
        cp.RelZ = 32.0F; // south donor

        AlbwBchClipStats st{};
        Require(ClipFieldBchDonorInPlace(donorBch, cp, &st),
                "ClipFieldBchDonorInPlace succeeds on synthetic H3D BCH");
        Require(donorBch.size() == origSize &&
                    std::equal(origRelocs.begin(), origRelocs.end(), donorBch.begin() + offs.RelocOff),
                "In-place BCH clipper preserves exact byte length and relocation table verbatim");
        Require(st.OrigTriangles == 11U && st.KeptTriangles == 4U &&
                    st.OrigChunks == 6U && st.LiveChunks == 3U &&
                    st.HiddenNodes == 1U && st.UpdatedSubMeshes == 2U &&
                    st.CollapsedDeadBvhs == 1U,
                "Build 8 pruner collapses dead 3-node shadow BVH, prunes far chunk, clamps ground+water skirts, keeps tree intact");
        // Verify m_shadow zeroed + sm 0x228 == 0 + exclusive node 0 hidden +
        // dead BVH collapsed to c1=1, c2=1 with valid l3Cnt=1 (prevents H3D 0x568934 p3[-1] underflow!)
        const uint32_t m0P1Off = offs.L2Offs[0] - 24U; // 3-node L1 (24 bytes) immediately precedes L2 in buildSynthBch
        Require(rd32(donorBch, offs.L3Offs[0] + 4U) == 0U &&
                    rd32(donorBch, offs.Sm228Offs[0]) == 0U &&
                    (donorBch[offs.VisOff] & 1U) == 0U &&
                    donorBch[m0P1Off + 0U] == 0U && donorBch[m0P1Off + 1U] == 0U &&
                    donorBch[m0P1Off + 2U] == 0U && donorBch[m0P1Off + 3U] == 0U &&
                    donorBch[m0P1Off + 4U] == 1U &&
                    rdf(donorBch, offs.L2Offs[0] + 4U) == -100000.0F &&
                    rdf(donorBch, offs.L2Offs[0] + 16U) == 0.0F,
                "Dead m_shadow zeroes L3/0x228, hides exclusive node 0, and collapses BVH to valid l3Cnt=1 degenerate leaf");
        // Verify water skirt clamped in-place to DonorHalfZ=-16.0 (2 tris -> 1 tri, 3 indices)
        const float waterMinZ = rdf(donorBch, offs.L2Offs[3] + 8U) - rdf(donorBch, offs.L2Offs[3] + 20U);
        Require(rd32(donorBch, offs.L3Offs[3] + 4U) == 3U &&
                    waterMinZ >= -16.05F && waterMinZ <= -15.95F,
                "Donor water skirt drops outside tris and clamps straddling vertices flush to DonorHalfZ=-16.0");
        // Verify non-skirt m_o_TreeLight kept 100% intact (zero tree slicing!) and shared node 1 stays visible
        Require(rd32(donorBch, offs.L3Offs[2] + 4U) == 3U &&
                    rd32(donorBch, offs.Sm228Offs[2]) == 3U &&
                    (donorBch[offs.VisOff] & 2U) != 0U,
                "Non-skirt m_o_TreeLight stays 100% intact with zero slicing and keeps shared nodevis bit 1");
        // Verify Mesh 1 chunk 0 compacted (6 indices = 2 tris) + chunk 1 O(1) L2-pruned to 0 + clamped z >= -16.0!
        Require(rd32(donorBch, offs.L3Offs[1] + 4U) == 6U &&
                    rd32(donorBch, offs.L3Offs[1] + 12U) == 0U,
                "Mesh 1 chunk 0 compacts to 6 indices (2 skirt tris) and far chunk 1 prunes to 0");
        const float leaf0MinZ = rdf(donorBch, offs.L2Offs[1] + 1U * 24U + 8U) -
                                rdf(donorBch, offs.L2Offs[1] + 1U * 24U + 20U);
        Require(leaf0MinZ >= -16.05F && leaf0MinZ <= -15.95F,
                "Straddling skirt vertex at z=-27.0 is clamped in-place to DonorHalfZ=-16.0");
        const uint16_t padIdx = rd16(donorBch, offs.IdxOffs[1][0]);
        bool tailDegenerate = true;
        for (uint32_t k = 6U; k < 12U; ++k) {
            if (rd16(donorBch, offs.IdxOffs[1][0] + k * 2U) != padIdx) {
                tailDegenerate = false;
            }
        }
        Require(tailDegenerate,
                "Dropped tail slots in partially clipped L3 chunk are padded with degenerate triangles for coalescer safety");
        // Verify L1/L2 refit: Mesh 1 leaf 1 (node 2) is empty -> cy=-1e5, extents=0; leaf 0 & root tightly bound surviving tris!
        Require(rdf(donorBch, offs.L2Offs[1] + 2U * 24U + 4U) == -100000.0F &&
                    rdf(donorBch, offs.L2Offs[1] + 2U * 24U + 16U) == 0.0F &&
                    rdf(donorBch, offs.L2Offs[1] + 0U * 24U + 4U) > 0.0F &&
                    rdf(donorBch, offs.L2Offs[1] + 0U * 24U + 4U) < 3.5F,
                "L1/L2 refit sets empty leaf to y=-1e5/ext=0 while tightening live leaf and root AABBs");

        // Verify BuildAlbwViewerGroundGrid (ignores soft Tree/shadow and deep Lorule chasm < -6.0)
        // and ClipFieldBchSelfSkirtsInPlace (clips covered east skirt, keeps uncovered west border).
        SynthBchOffsets selfOffs{};
        std::vector<uint8_t> selfBch = buildSynthBch(
            {
                {"m_o_grassA", 0U, true, false, {{
                    {{-2.0F, 1.5F, 14.0F}, {2.0F, 1.5F, 14.0F}, {0.0F, 1.5F, 15.0F}},   // south ground y=1.5
                    {{-12.0F, -25.0F, 14.0F}, {-10.0F, -25.0F, 14.0F}, {-11.0F, -25.0F, 15.0F}}, // chasm <-6
                    {{18.0F, 0.0F, 0.0F}, {19.0F, 0.0F, 0.0F}, {18.5F, 0.0F, 1.0F}},    // east skirt (covered)
                    {{-18.0F, 0.0F, 0.0F}, {-19.0F, 0.0F, 0.0F}, {-18.5F, 0.0F, 1.0F}}, // west outer (uncovered)
                }}},
                {"m_o_TreeLight", 0U, true, false, {{
                    {{-2.0F, 12.0F, 14.0F}, {2.0F, 12.0F, 14.0F}, {0.0F, 12.0F, 15.0F}}, // soft material (ignored)
                }}},
            },
            1U, selfOffs);
        AlbwViewerGroundGrid grid{};
        Require(BuildAlbwViewerGroundGrid(selfBch, 16.0F, 16.0F, grid) &&
                    std::fabs(grid.SouthEdgeGroundY - 1.5F) < 0.01F,
                "BuildAlbwViewerGroundGrid ignores soft Tree material and deep chasm floors < -6.0");

        const std::array<AlbwBchCoveredRegion, 1> covered{{{16.0F, 48.0F, -16.0F, 16.0F}}};
        AlbwBchSelfSkirtClipParams sp{};
        sp.SelfHalfX = 16.0F;
        sp.SelfHalfZ = 16.0F;
        sp.CoveredRegions = covered;
        AlbwBchClipStats selfSt{};
        Require(ClipFieldBchSelfSkirtsInPlace(selfBch, sp, &selfSt) &&
                    selfSt.OrigTriangles == 5U && selfSt.KeptTriangles == 4U,
                "ClipFieldBchSelfSkirtsInPlace drops covered east skirt while keeping uncovered west outer border");

        // Build 8 covered-sides-only self-skirt clamp:
        //  - Covers East + South ONLY (mask = 2 | 8):
        //    * m_o_grassA & m_o_shallow: drops all-outside east/south skirt tris,
        //      clamps straddling east/south vertices to +16.0, leaves uncovered West (-19) untouched!
        //    * m_o_TreeLight (non-skirt overhanging East x=+19): 0% mutation (100% byte-identical)!
        SynthBchOffsets maskOffs{};
        std::vector<uint8_t> maskSelfBch = buildSynthBch(
            {
                {"m_o_grassA", 0U, true, false, {{
                    {{14.0F, 0.0F, 0.0F}, {15.0F, 0.0F, 0.0F}, {20.0F, 0.0F, 1.0F}},    // straddles covered East -> clamp x=16
                    {{18.0F, 0.0F, 0.0F}, {19.0F, 0.0F, 0.0F}, {18.5F, 0.0F, 1.0F}},    // all outside covered East -> drop
                    {{-18.0F, 0.0F, 0.0F}, {-19.0F, 0.0F, 0.0F}, {-18.5F, 0.0F, 1.0F}}, // uncovered West outer -> KEEP intact
                }}},
                {"m_o_shallow", 0U, true, false, {{
                    {{0.0F, -0.5F, 14.0F}, {1.0F, -0.5F, 14.0F}, {0.5F, -0.5F, 22.0F}}, // straddles covered South -> clamp z=16
                }}},
                {"m_o_TreeLight", 0U, false, true, {{
                    {{18.0F, 7.0F, 0.0F}, {19.0F, 7.0F, 0.0F}, {18.5F, 7.0F, 1.0F}},    // non-skirt overhanging East -> 0% mutation
                }}},
            },
            1U, maskOffs);
        const std::vector<uint8_t> treeOrigIdx(
            maskSelfBch.begin() + maskOffs.IdxOffs[2][0],
            maskSelfBch.begin() + maskOffs.IdxOffs[2][0] + 3U);
        AlbwBchSelfSkirtClipParams maskSp{};
        maskSp.SelfHalfX = 16.0F;
        maskSp.SelfHalfZ = 16.0F;
        maskSp.CoveredSidesMask =
            AlbwBchSelfSkirtClipParams::kCoveredSideEast | AlbwBchSelfSkirtClipParams::kCoveredSideSouth;
        AlbwBchClipStats maskSt{};
        Require(ClipFieldBchSelfSkirtsInPlace(maskSelfBch, maskSp, &maskSt) &&
                    maskSt.OrigTriangles == 5U && maskSt.KeptTriangles == 4U,
                "CoveredSidesMask self-skirt clamp drops only covered outside skirt tris");
        const float grassMaxX = rdf(maskSelfBch, maskOffs.L2Offs[0] + 0U) + rdf(maskSelfBch, maskOffs.L2Offs[0] + 12U);
        const float grassMinX = rdf(maskSelfBch, maskOffs.L2Offs[0] + 0U) - rdf(maskSelfBch, maskOffs.L2Offs[0] + 12U);
        const float shallowMaxZ = rdf(maskSelfBch, maskOffs.L2Offs[1] + 8U) + rdf(maskSelfBch, maskOffs.L2Offs[1] + 20U);
        Require(grassMaxX >= 15.95F && grassMaxX <= 16.05F && grassMinX <= -18.95F &&
                    shallowMaxZ >= 15.95F && shallowMaxZ <= 16.05F &&
                    rd32(maskSelfBch, maskOffs.L3Offs[2] + 4U) == 3U &&
                    std::equal(treeOrigIdx.begin(), treeOrigIdx.end(),
                               maskSelfBch.begin() + maskOffs.IdxOffs[2][0]),
                "CoveredSidesMask clamps covered grass+shallow to +16, keeps uncovered West (-19) and non-skirt tree untouched");
    }

    // Proportional FOV camera zoom keeps LookAtCamera::Pos at vanilla depth (so
    // ALBW's native mFar=40 and object shadow horizon never clip/z-fight) while
    // scaling GameCamera's embedded PerspectiveProjection tan(fovy/2) proportionally
    // and restoring native FOV cleanly on wall-merge.
    {
        SyntheticAlbw sim(0U);
        const uint32_t gameCamera = SyntheticAlbw::kGameCamera;
        const uint32_t lookAt = SyntheticAlbw::kLookAtCamera;
        sim.Mem.PutU32(gameCamera, sim.Build.GameCameraVtable);
        sim.Mem.PutF32(gameCamera + 0xE8U, 20.0F);
        sim.Mem.PutF32(gameCamera + 0xACU, 20.0F * 3.14159265358979323846F / 180.0F);
        sim.Mem.PutF32(gameCamera + 0xB0U, std::sin(10.0F * 3.14159265358979323846F / 180.0F));
        sim.Mem.PutF32(gameCamera + 0xB4U, std::cos(10.0F * 3.14159265358979323846F / 180.0F));
        sim.Mem.PutF32(gameCamera + 0xB8U, std::tan(10.0F * 3.14159265358979323846F / 180.0F));
        sim.Mem.PutU8(gameCamera + 0x14U, 0U);
        sim.Mem.PutU8(gameCamera + 0x15U, 0U);
        sim.Mem.PutF32(lookAt + 0x34U, 0.0F);
        sim.Mem.PutF32(lookAt + 0x38U, 25.0F);
        sim.Mem.PutF32(lookAt + 0x3CU, 3.0F);
        sim.Mem.PutF32(lookAt + 0x40U, 0.0F);
        sim.Mem.PutF32(lookAt + 0x44U, 0.0F);
        sim.Mem.PutF32(lookAt + 0x48U, 0.0F);

        AlbwRuntimeHooks hooks;
        AlbwRuntimeConfig cfg{};
        cfg.CameraDistanceIndex = 4; // Very far (0.70x -> distScale = 1.4286x)
        hooks.Update(sim.Mem, cfg);

        FakeState st{};
        uint32_t nextPc = 0U;
        for (int i = 0; i < 60; ++i) {
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            Require(hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc),
                    "FOV zoom hook executes cleanly");
        }
        const float expectedTan =
            std::tan(10.0F * 3.14159265358979323846F / 180.0F) * (1.0F / 0.70F);
        const float actualTan = sim.Mem.GetF32(gameCamera + 0xB8U);
        const float actualPosY = sim.Mem.GetF32(lookAt + 0x38U);
        Require(std::fabs(actualTan - expectedTan) < 0.002F,
                "Very far scales GameCamera PerspectiveProjection tan(fovy/2) proportionally");
        Require(std::fabs(actualPosY - 25.0F) < 0.001F,
                "FOV zoom keeps LookAtCamera::Pos at exact vanilla depth");
        Require(sim.Mem.GetU8(gameCamera + 0x14U) == 1U && sim.Mem.GetU8(gameCamera + 0x15U) == 1U,
                "FOV zoom marks PerspectiveProjection dirty");

        // Next frame's Update() must restore GameCamera + 0x10 back to exact
        // native unscaled FOV BEFORE guest logic (e.g. CameraMgr::getCurrentCameraParam
        // during region/dungeon transitions) can read it, preventing feedback
        // zoom-out bounce while keeping mProjection clean.
        hooks.Update(sim.Mem, cfg);
        const float nativeTan = std::tan(10.0F * 3.14159265358979323846F / 180.0F);
        Require(std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - nativeTan) < 1e-5F,
                "Update() restores native unscaled GameCamera projection before region transitions");
        // Re-apply zoom on next camera update before Pegasus Boots / wall-merge checks.
        st.r[0] = lookAt;
        st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
        Require(hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc),
                "FOV zoom re-applies cleanly after projection restore");
        Require(std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - expectedTan) < 0.002F,
                "FOV zoom matches expected tan(fovy/2) immediately after restore");

        // Pegasus Boots (ActionId 68/69) must keep Very far FOV unchanged.
        sim.Mem.PutS16(SyntheticAlbw::kPlayerAction + AlbwRuntimeHooks::kPlayerActionIdOffset, 68);
        for (int i = 0; i < 60; ++i) {
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        }
        Require(std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - expectedTan) < 0.002F,
                "Pegasus Boots ActionId 68 preserves Very far FOV");

        // Entering 2D wall-merge (ActionId 104) preserves proportional FOV so there
        // is no 2x zoom whiplash (LookAtCamera::Pos stays at exact vanilla depth).
        sim.Mem.PutS16(SyntheticAlbw::kPlayerAction + AlbwRuntimeHooks::kPlayerActionIdOffset, 104);
        for (int i = 0; i < 60; ++i) {
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        }
        const float wallMergeTan = sim.Mem.GetF32(gameCamera + 0xB8U);
        Require(std::fabs(wallMergeTan - expectedTan) < 0.002F,
                "Wall-merge preserves proportional PerspectiveProjection tan(fovy/2)");

        // NoteStateRestored snaps to the configured camera distance on frame 1
        // instead of visibly ramping from 1.0x across 30 frames.
        hooks.NoteStateRestored();
        hooks.Update(sim.Mem, cfg);
        st.r[0] = lookAt;
        st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
        Require(hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc),
                "post-restore FOV zoom hook executes cleanly");
        Require(std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - expectedTan) < 0.002F,
                "NoteStateRestored snaps camera distance on frame 1");

        // Constant-zoom rigid edge clamping + border-pan glide:
        //   Stage 1 stops the camera rigidly at every region border while
        //   keeping the player's exact zoom (Normal, Far, Very Far, custom)
        //   constant everywhere the region fits the frustum;
        //   Stage 2 tightens FOV ONLY where rigid clamping still physically
        //   exposes void (outer perimeter drop-offs, Death Mountain secondary
        //   plane, wall-merge where shift is disabled, or very narrow areas).
        const float edgeTan = nativeTan * (1.0F / AlbwRuntimeHooks::kEdgeMinWidescreenZoom);
        sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
        sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 15); // FieldLight16 Kakariko [-128,-64]x[-32,32]
        sim.Mem.PutS16(SyntheticAlbw::kPlayerAction + AlbwRuntimeHooks::kPlayerActionIdOffset, 0);
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, -96.0F);
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 0.0F);
        sim.Mem.PutF32(lookAt + 0x34U, -96.0F);
        sim.Mem.PutF32(lookAt + 0x40U, -96.0F);
        for (int i = 0; i < 40; ++i) {
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        }
        Require(std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - expectedTan) < 0.002F &&
                    std::fabs(hooks.SmoothEdgeShiftX()) < 0.01F,
                "Kakariko 2x2 center (-96, 0) stays pure Very far (0.70x) with zero rigid edge shift");

        // Kakariko West border is X=-128: X=-110 stays pure Very far (0.70x);
        // X=-121.5 clamps rigidly inward (positive SmoothEdgeShiftX) while
        // keeping exact constant Very far (0.70x) FOV -- ZERO zoom-in at borders!
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, -110.0F);
        sim.Mem.PutF32(lookAt + 0x34U, -110.0F);
        sim.Mem.PutF32(lookAt + 0x40U, -110.0F);
        for (int i = 0; i < 60; ++i) {
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        }
        Require(std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - expectedTan) < 0.002F,
                "Kakariko West stays pure Very far (0.70x) through X=-110");

        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, -121.5F);
        for (int i = 0; i < 60; ++i) {
            sim.Mem.PutF32(lookAt + 0x34U, -121.5F);
            sim.Mem.PutF32(lookAt + 0x40U, -121.5F);
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        }
        Require(hooks.SmoothEdgeShiftX() > 1.5F && hooks.SmoothEdgeShiftX() < 6.5F &&
                    sim.Mem.GetF32(gameCamera + 0xB8U) < expectedTan - 0.010F,
                "Kakariko outer West perimeter (X=-121.5) combines gentle soft clamp with mild zoom");
        // Verify SuppressInputFrameDelay is false in Kakariko center, true near an interior seam.
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, -96.0F);
        sim.Mem.PutF32(lookAt + 0x34U, -96.0F);
        sim.Mem.PutF32(lookAt + 0x40U, -96.0F);
        for (int i = 0; i < 30; ++i) {
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        }
        Require(!hooks.SuppressInputFrameDelay(),
                "SuppressInputFrameDelay stays off in interior center of Kakariko");
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, -68.0F);
        sim.Mem.PutF32(lookAt + 0x34U, -68.0F);
        sim.Mem.PutF32(lookAt + 0x40U, -68.0F);
        st.r[0] = lookAt;
        st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
        (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        Require(hooks.SuppressInputFrameDelay(),
                "SuppressInputFrameDelay arms within 8u of Kakariko East interior seam");
        // Verify idle native pan timer (rem == -1, leftover total == 30) does NOT snap
        // on Frame 1 of an adjacent overworld crossing and glides smoothly instead!
        sim.Mem.PutU32(gameCamera + AlbwRuntimeHooks::kGameCameraInterpRemainingOffset, 0xFFFFFFFFU);
        sim.Mem.PutU32(gameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 30U);
        sim.Mem.PutF32(gameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset, -56.0F);
        sim.Mem.PutF32(gameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 4U, 0.0F);
        sim.Mem.PutF32(gameCamera + AlbwRuntimeHooks::kGameCameraTargetAtOffset + 8U, 0.0F);
        const float preCrossAtX = sim.Mem.GetF32(lookAt + 0x40U);
        sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 16); // East of Kakariko
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, -63.0F);
        sim.Mem.PutF32(lookAt + 0x34U, -63.0F);
        sim.Mem.PutF32(lookAt + 0x40U, -63.0F);
        st.r[0] = lookAt;
        st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
        (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        const float crossFrame1AtX = sim.Mem.GetF32(lookAt + 0x40U);
        Require(std::fabs(crossFrame1AtX - preCrossAtX) < 0.05F && hooks.SuppressInputFrameDelay(),
                "Idle native timer (rem==-1, total==30) holds C0 continuity on crossing Frame 1 instead of snapping");
        for (int i = 0; i < 6; ++i) {
            sim.Mem.PutF32(lookAt + 0x34U, -63.0F);
            sim.Mem.PutF32(lookAt + 0x40U, -63.0F);
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        }
        const float crossFrame7AtX = sim.Mem.GetF32(lookAt + 0x40U);
        Require(crossFrame7AtX > preCrossAtX + 1.5F && crossFrame7AtX < -48.0F,
                "Smooth border pan glides progressively across the interior seam after Frame 1");
        // Verify platform jump-down across playerY = 3.6 -> 3.4 has zero 1-frame lurch!
        sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 15);
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, -96.0F);
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 3.6F);
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, -28.0F);
        for (int i = 0; i < 40; ++i) {
            sim.Mem.PutF32(lookAt + 0x34U, -96.0F);
            sim.Mem.PutF32(lookAt + 0x38U, 29.0F);
            sim.Mem.PutF32(lookAt + 0x3CU, -25.0F);
            sim.Mem.PutF32(lookAt + 0x40U, -96.0F);
            sim.Mem.PutF32(lookAt + 0x44U, 4.0F);
            sim.Mem.PutF32(lookAt + 0x48U, -28.0F);
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        }
        const float beforeDropAtZ = sim.Mem.GetF32(lookAt + 0x48U);
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 3.4F);
        sim.Mem.PutF32(lookAt + 0x34U, -96.0F);
        sim.Mem.PutF32(lookAt + 0x38U, 29.0F);
        sim.Mem.PutF32(lookAt + 0x3CU, -25.0F);
        sim.Mem.PutF32(lookAt + 0x40U, -96.0F);
        sim.Mem.PutF32(lookAt + 0x44U, 4.0F);
        sim.Mem.PutF32(lookAt + 0x48U, -28.0F);
        st.r[0] = lookAt;
        st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
        (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        const float afterDropAtZ = sim.Mem.GetF32(lookAt + 0x48U);
        Require(std::fabs(afterDropAtZ - beforeDropAtZ) < 0.25F,
                "Stepping playerY across 3.5u ledge height causes zero vertical camera lurch");
        // Restore test defaults before subsequent wall-merge check.
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, -121.5F);
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 0.0F);
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 0.0F);
        sim.Mem.PutF32(lookAt + 0x38U, 25.0F);
        sim.Mem.PutF32(lookAt + 0x3CU, 3.0F);
        sim.Mem.PutF32(lookAt + 0x44U, 0.0F);
        sim.Mem.PutF32(lookAt + 0x48U, 0.0F);
        sim.Mem.PutU32(gameCamera + AlbwRuntimeHooks::kGameCameraInterpTotalOffset, 0U);

        // Wall-merge disables rigid shift (keeps shift at 0) and relies on analytical edge zoom.
        sim.Mem.PutS16(SyntheticAlbw::kPlayerAction + AlbwRuntimeHooks::kPlayerActionIdOffset, 104);
        for (int i = 0; i < 60; ++i) {
            sim.Mem.PutF32(lookAt + 0x34U, -121.5F);
            sim.Mem.PutF32(lookAt + 0x40U, -121.5F);
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        }
        Require(std::fabs(hooks.SmoothEdgeShiftX()) < 0.01F &&
                    sim.Mem.GetF32(gameCamera + 0xB8U) < expectedTan - 0.015F,
                "Wall-merge keeps zero shift and relies on analytical edge zoom");
        sim.Mem.PutS16(SyntheticAlbw::kPlayerAction + AlbwRuntimeHooks::kPlayerActionIdOffset, 0);

        // Verify rigid edge clamping keeps CONSTANT user zoom across ALL view
        // distances (Normal 1.028x, Far 0.84x, custom 0.78x, Very far 0.70x) on
        // Sanctuary (FieldLight11: [-32, 0] x [-64, -32]) north border Z=-64!
        {
            const std::array<std::pair<int, float>, 4> kEdgeModes{{
                {2, 0.0F},   // Normal 1.028x widescreen
                {3, 0.0F},   // Far 0.84x
                {2, 0.78F},  // Custom float 0.78x
                {4, 0.0F},   // Very far 0.70x
            }};
            sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 10); // FieldLight11
            for (const auto& [distIdx, customZoom] : kEdgeModes) {
                AlbwRuntimeConfig mcfg{};
                mcfg.WidescreenFrustumEnabled = true;
                mcfg.CameraDistanceIndex = distIdx;
                mcfg.CustomCameraZoom = customZoom;
                hooks.Update(sim.Mem, mcfg);
                const float wantTan = nativeTan * (1.0F / mcfg.TargetCameraZoom());
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, -16.0F);
                sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, -61.5F);
                for (int i = 0; i < 60; ++i) {
                    sim.Mem.PutF32(lookAt + 0x34U, -16.0F);
                    sim.Mem.PutF32(lookAt + 0x3CU, -58.5F);
                    sim.Mem.PutF32(lookAt + 0x40U, -16.0F);
                    sim.Mem.PutF32(lookAt + 0x48U, -61.5F);
                    st.r[0] = lookAt;
                    st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                    (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
                }
                Require(hooks.SmoothEdgeShiftZ() > 1.0F &&
                            std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - wantTan) < 0.003F,
                        "Rigid edge clamp holds Sanctuary Z=-64 at exact constant zoom across Normal/Far/custom 0.78x/Very far");
            }
            // Restore Very Far preset for subsequent checks.
            hooks.Update(sim.Mem, cfg);
        }

        // Smooth ALBW-pan-driven C0-continuous adjacent-region border crossing:
        // walking East from Kakariko (A15 [-128,-64]x[-32,32]) into Blacksmith
        // (A20 [-64,-32]x[0,32]) across X=-64 clamps at Kakariko's east border at
        // constant Very far (0.70x) zoom, then glides monotonically across X=-64
        // driven by ALBW's native pan with ZERO frame-0 jump and ZERO zoom yo-yo!
        {
            const auto kakBounds = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, 15, -66.0F, 16.0F);
            const auto blkBounds = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, 20, -62.0F, 16.0F);
            const auto lakeBounds = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, 34, 64.0F, 96.0F);
            AlbwRuntimeHooks::OverworldSafeBounds glideStart{};
            AlbwRuntimeHooks::OverworldSafeBounds glideMid{};
            AlbwRuntimeHooks::OverworldSafeBounds glideWarp{};
            Require(AlbwRuntimeHooks::TryComputeRegionGlideBounds(
                        kakBounds, blkBounds, -63.0F, 16.0F,
                        AlbwRuntimeHooks::kRegionGlideTotalFrames, glideStart) &&
                        glideStart.MinX == -128.0F && glideStart.MaxX == -32.0F &&
                        glideStart.MinZ == 0.0F && glideStart.MaxZ == 32.0F,
                    "Adjacent Kakariko->Blacksmith crossing opens full X union [-128,-32] while intersecting Z to [0,32]");
            Require(AlbwRuntimeHooks::TryComputeRegionGlideBounds(
                        kakBounds, blkBounds, -58.0F, 16.0F, 11U, glideMid) &&
                        glideMid.MinX > glideStart.MinX && glideMid.MinX < -64.0F,
                    "Region crossing glide smoothly closes trailing edge toward new area border");
            Require(!AlbwRuntimeHooks::TryComputeRegionGlideBounds(
                        kakBounds, lakeBounds, 64.0F, 96.0F,
                        AlbwRuntimeHooks::kRegionGlideTotalFrames, glideWarp),
                    "Non-adjacent warp (Kakariko->Lake Hylia) never activates border crossing glide");

            // Stand near Kakariko East border (X=-68, Z=16): camera clamps inward
            // rigidly at constant Very far (0.70x) zoom.
            sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 15);
            for (int i = 0; i < 60; ++i) {
                sim.Mem.PutF32(lookAt + 0x34U, -68.0F);
                sim.Mem.PutF32(lookAt + 0x3CU, 19.0F);
                sim.Mem.PutF32(lookAt + 0x40U, -68.0F);
                sim.Mem.PutF32(lookAt + 0x48U, 16.0F);
                st.r[0] = lookAt;
                st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
            }
            const float preCrossTan = sim.Mem.GetF32(gameCamera + 0xB8U);
            const float preCrossAtX = sim.Mem.GetF32(lookAt + 0x40U);
            Require(std::fabs(preCrossTan - expectedTan) < 0.003F && hooks.SmoothEdgeShiftX() < -2.0F,
                    "Approaching Kakariko East border clamps rigidly inward at constant Very far (0.70x) zoom");

            // Trigger crossing into Blacksmith (A20): ALBW starts its native pan
            // from X=-68 across X=-64 to X=-54 over 30 frames. Verify frame-0
            // continuity (0.000u jump), monotonic East glide, and constant 0.70x zoom!
            sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 20);
            float prevPanAtX = preCrossAtX;
            for (int step = 0; step <= 30; ++step) {
                const float nativeX = -68.0F + 14.0F * (static_cast<float>(step) / 30.0F);
                sim.Mem.PutF32(lookAt + 0x34U, nativeX);
                sim.Mem.PutF32(lookAt + 0x3CU, 19.0F);
                sim.Mem.PutF32(lookAt + 0x40U, nativeX);
                sim.Mem.PutF32(lookAt + 0x48U, 16.0F);
                st.r[0] = lookAt;
                st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
                const float curAtX = sim.Mem.GetF32(lookAt + 0x40U);
                const float curTan = sim.Mem.GetF32(gameCamera + 0xB8U);
                if (step == 0) {
                    Require(std::fabs(curAtX - preCrossAtX) < 0.01F,
                            "Border pan frame 0 is C0-continuous with previous clamped camera (zero snap)");
                }
                Require(curAtX >= prevPanAtX - 0.01F,
                        "Border pan glides monotonically East into Blacksmith without rubber-banding");
                Require(std::fabs(curTan - expectedTan) < 0.003F,
                        "Border pan keeps constant Very far (0.70x) zoom throughout crossing");
                prevPanAtX = curAtX;
            }
            Require(prevPanAtX > -55.0F && prevPanAtX < -44.0F,
                    "Border pan arrives cleanly inside Blacksmith clamped corridor");

            // Real overworld camera geometry (fovy=24 deg, dy=22, dz=11.5):
            //   1. Interior 32x32 tile (Link's House A26 [0,32]x[32,64]) keeps
            //      100% constant Very far (0.70x) zoom everywhere AND places
            //      the left screen edge past X=0 (into MainFld skirt) so Link
            //      reaches the exact screen edge without walking off-screen.
            //   2. Outer South perimeter of Lake Hylia (A34, Z=126.5) clamps
            //      rigidly with Y-2.5m hull at constant Very far (0.70x) zoom.
            sim.Mem.PutF32(gameCamera + 0xE8U, 24.0F);
            const float realTan24 = std::tan(12.0F * 3.14159265358979323846F / 180.0F);
            const float expectedTan24 = realTan24 * (1.0F / 0.70F);
            sim.Mem.PutF32(gameCamera + 0xACU, 24.0F * 3.14159265358979323846F / 180.0F);
            sim.Mem.PutF32(gameCamera + 0xB0U, std::sin(12.0F * 3.14159265358979323846F / 180.0F));
            sim.Mem.PutF32(gameCamera + 0xB4U, std::cos(12.0F * 3.14159265358979323846F / 180.0F));
            sim.Mem.PutF32(gameCamera + 0xB8U, realTan24);
            sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 26); // Link's House A26
            for (int i = 0; i < 60; ++i) {
                sim.Mem.PutF32(lookAt + 0x34U, 4.0F);
                sim.Mem.PutF32(lookAt + 0x38U, 22.0F);
                sim.Mem.PutF32(lookAt + 0x3CU, 59.5F);
                sim.Mem.PutF32(lookAt + 0x40U, 4.0F);
                sim.Mem.PutF32(lookAt + 0x44U, 0.0F);
                sim.Mem.PutF32(lookAt + 0x48U, 48.0F);
                st.r[0] = lookAt;
                st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
            }
            const float a26AtX = sim.Mem.GetF32(lookAt + 0x40U);
            const float a26Tan = sim.Mem.GetF32(gameCamera + 0xB8U);
            Require(std::fabs(a26Tan - expectedTan24) < 0.003F && a26AtX > 14.5F && a26AtX < 16.5F,
                    "Link's House 32x32 interior keeps exact constant Very far (0.70x) zoom and centers cleanly with skirt");
            //   2. Eastern Palace (A19) outer East cliff wall-merge:
            //      Standing at X=127 clamps rigidly west; once wall-merged
            //      (PlayerMgr::isWall() flatten scale < 1.0f) or camera rotates
            //      90 deg CCW facing East (+X), rigid shift decays cleanly to 0
            //      and zoom stays capped at native 3DS framing.
            sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 19); // Eastern Palace A19
            sim.Mem.PutS16(SyntheticAlbw::kPlayerAction + AlbwRuntimeHooks::kPlayerActionIdOffset, 0);
            for (int i = 0; i < 40; ++i) {
                sim.Mem.PutF32(lookAt + 0x34U, 127.0F);
                sim.Mem.PutF32(lookAt + 0x38U, 22.0F);
                sim.Mem.PutF32(lookAt + 0x3CU, 26.5F);
                sim.Mem.PutF32(lookAt + 0x40U, 127.0F);
                sim.Mem.PutF32(lookAt + 0x44U, 0.0F);
                sim.Mem.PutF32(lookAt + 0x48U, 15.0F);
                st.r[0] = lookAt;
                st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
            }
            Require(hooks.SmoothEdgeShiftX() < -1.5F && hooks.SmoothEdgeShiftX() > -6.5F &&
                        sim.Mem.GetF32(gameCamera + 0xB8U) < expectedTan24 - 0.010F,
                    "Eastern Palace standing at outer East cliff combines gentle soft clamp with mild zoom");
            // Active wall-merge via PlayerMgr::isWall() (scale=0.05f, camera rotated 90 deg CCW facing +X):
            sim.Mem.PutF32(SyntheticAlbw::kPlayerWallCtrl + AlbwRuntimeHooks::kWallCtrlScaleOffset, 0.05F);
            for (int i = 0; i < 60; ++i) {
                sim.Mem.PutF32(lookAt + 0x34U, 115.5F);
                sim.Mem.PutF32(lookAt + 0x38U, 22.0F);
                sim.Mem.PutF32(lookAt + 0x3CU, 15.0F);
                sim.Mem.PutF32(lookAt + 0x40U, 127.0F);
                sim.Mem.PutF32(lookAt + 0x44U, 0.0F);
                sim.Mem.PutF32(lookAt + 0x48U, 15.0F);
                st.r[0] = lookAt;
                st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
            }
            const float wallMergeTan = sim.Mem.GetF32(gameCamera + 0xB8U);
            const float native3dsTan24 = realTan24 / AlbwRuntimeHooks::kEdgeMinWidescreenZoom;
            Require(std::fabs(hooks.SmoothEdgeShiftX()) < 0.01F &&
                        wallMergeTan >= native3dsTan24 - 0.003F &&
                        wallMergeTan <= expectedTan24 + 0.003F,
                    "Eastern Palace wall-merge (PlayerMgr::isWall) zeroes rigid shift and caps zoom at native 3DS framing");
            // Even after PlayerMgr::isWall() returns to 1.0f while camera is still rotated 90 deg CCW facing East,
            // orientation guard still suppresses top-down rigid shift.
            sim.Mem.PutU32(SyntheticAlbw::kPlayerWallCtrl + AlbwRuntimeHooks::kWallCtrlScaleOffset,
                           AlbwRuntimeHooks::kFloatOneBits);
            for (int i = 0; i < 20; ++i) {
                sim.Mem.PutF32(lookAt + 0x34U, 115.5F);
                sim.Mem.PutF32(lookAt + 0x38U, 22.0F);
                sim.Mem.PutF32(lookAt + 0x3CU, 15.0F);
                sim.Mem.PutF32(lookAt + 0x40U, 127.0F);
                sim.Mem.PutF32(lookAt + 0x44U, 0.0F);
                sim.Mem.PutF32(lookAt + 0x48U, 15.0F);
                st.r[0] = lookAt;
                st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
            }
            Require(std::fabs(hooks.SmoothEdgeShiftX()) < 0.01F,
                    "Rotated East-facing camera suppresses top-down overworld rigid shift");

            //   3. Opening New Game Gulley cutscene regression (Bug 1):
            //      a) During FieldLight_A26 (Link's House) cutscene with actionId=145/150/151
            //         (category 21 Talk/EventFlow), camera follows Gulley west to X=5.52 and
            //         pulls back to (8.30, 4.00, 50.00) at Normal (1.028x), Far (0.84x), and
            //         Very Far (0.70x) with 100% constant zoom (zero zoom pumping, zero
            //         Stage-2 jump, and zero frame-15 hard snap).
            //      b) Resuming from real wall-merge (103..106 / PlayerMgr::isWall) near an
            //         area border converges smoothly with zero frame-15 snap.
            //      c) Hard scripted camera cut (>6u jump across adjacent areas) snaps
            //         cleanly without starting a walking border pan or bleeding old shift.
            {
                const std::array<int, 3> kPresets{2, 3, 4}; // Normal, Far, Very far
                for (const int distIdx : kPresets) {
                    AlbwRuntimeHooks introHooks;
                    AlbwRuntimeConfig introCfg{};
                    introCfg.WidescreenFrustumEnabled = true;
                    introCfg.CameraDistanceIndex = distIdx;
                    const float wantZoom = introCfg.TargetCameraZoom();
                    const float wantScale = 1.0F / wantZoom;
                    sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
                    sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 26);
                    sim.Mem.PutF32(gameCamera + 0xE8U, 20.0F);
                    sim.Mem.PutF32(gameCamera + 0xACU, 20.0F * 3.14159265358979323846F / 180.0F);
                    sim.Mem.PutF32(gameCamera + 0xB0U, std::sin(10.0F * 3.14159265358979323846F / 180.0F));
                    sim.Mem.PutF32(gameCamera + 0xB4U, std::cos(10.0F * 3.14159265358979323846F / 180.0F));
                    sim.Mem.PutF32(gameCamera + 0xB8U, nativeTan);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 2.0F);
                    sim.Mem.PutS16(SyntheticAlbw::kPlayerAction + AlbwRuntimeHooks::kPlayerActionIdOffset, 0);
                    introHooks.Update(sim.Mem, introCfg);

                    auto runIntroTick = [&](float ax, float ay, float az, int16_t actId) -> float {
                        sim.Mem.PutS16(SyntheticAlbw::kPlayerAction + AlbwRuntimeHooks::kPlayerActionIdOffset, actId);
                        // Real ALBW Link's House outside camera vector: fwd ~ (0, -0.991, -0.131), dist ~ 22..28
                        sim.SetCameraVectors(ax, ay + 25.0F, az + 3.3F, ax, ay, az);
                        FakeState ist{};
                        ist.r[0] = lookAt;
                        ist.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                        uint32_t inext = 0U;
                        Require(introHooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, ist, sim.Mem, &inext),
                                "intro cutscene camera hook executes");
                        const float outAtX = sim.Mem.GetF32(lookAt + AlbwRuntimeHooks::kLookAtAtOffset + 0U);
                        introHooks.Update(sim.Mem, introCfg);
                        return outAtX;
                    };

                    // Start outside Link's house -> enter cutscene (action 145) -> ease in (ay 4.5 -> 3.0) -> chase Gulley west to X=5.52 -> pullback to X=8.30 -> exit cutscene (action 0).
                    (void)runIntroTick(12.0F, 4.5F, 50.5F, 0);
                    float prevAtX = runIntroTick(12.0F, 4.5F, 50.5F, 145);
                    for (int step = 0; step < 30; ++step) {
                        const float u = static_cast<float>(step) / 29.0F;
                        const float ay = 4.5F - 1.5F * u;
                        const float curAtX = runIntroTick(12.0F, ay, 50.5F, 145);
                        Require(ApproxEqual(introHooks.SmoothDistScale(), wantScale, 2e-3F),
                                "Gulley intro zoom-in holds exact constant zoom");
                        Require(std::fabs(curAtX - prevAtX) < 0.35F,
                                "Gulley intro zoom-in has zero camera jolt/snap");
                        prevAtX = curAtX;
                    }
                    for (int step = 0; step < 30; ++step) {
                        const float ax = 12.0F - (6.48F * static_cast<float>(step) / 29.0F);
                        const float curAtX = runIntroTick(ax, 3.0F, 50.5F, 151);
                        Require(ApproxEqual(introHooks.SmoothDistScale(), wantScale, 2e-3F),
                                "Gulley chase cutscene holds exact constant zoom with zero pumping");
                        Require(std::fabs(curAtX - prevAtX) < 0.35F,
                                "Gulley chase cutscene has zero camera jolt/snap");
                        prevAtX = curAtX;
                    }
                    for (int step = 0; step < 30; ++step) {
                        const float ax = 7.5F + (0.8F * static_cast<float>(step) / 29.0F);
                        const float ay = 3.0F + (1.0F * static_cast<float>(step) / 29.0F);
                        const float curAtX = runIntroTick(ax, ay, 50.0F, 145);
                        Require(ApproxEqual(introHooks.SmoothDistScale(), wantScale, 2e-3F),
                                "Gulley pullback holds exact constant zoom");
                        prevAtX = curAtX;
                    }
                    // Cutscene ends (actionId 145 -> 0): zero Stage-2 jump and zero frame-15 snap!
                    for (int step = 0; step < 30; ++step) {
                        const float curAtX = runIntroTick(8.3F, 4.0F, 50.0F, 0);
                        Require(ApproxEqual(introHooks.SmoothDistScale(), wantScale, 2e-3F) &&
                                    std::fabs(curAtX - prevAtX) < 0.05F,
                                "Cutscene end (145 -> 0) transitions seamlessly with zero Stage-2 jump or frame-15 snap");
                        prevAtX = curAtX;
                    }
                }

                // Real wall-merge exit near Link's House west border (Far 0.84x):
                // verify convergence-gated smooth resume has monotonically decreasing
                // steps and ZERO frame-15 hard snap!
                {
                    AlbwRuntimeHooks wmHooks;
                    AlbwRuntimeConfig wmCfg{};
                    wmCfg.WidescreenFrustumEnabled = true;
                    wmCfg.CameraDistanceIndex = 3; // Far (0.84x)
                    sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
                    sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 26);
                    sim.Mem.PutF32(gameCamera + 0xE8U, 24.0F);
                    sim.Mem.PutF32(gameCamera + 0xACU, 24.0F * 3.14159265358979323846F / 180.0F);
                    sim.Mem.PutF32(gameCamera + 0xB0U, std::sin(12.0F * 3.14159265358979323846F / 180.0F));
                    sim.Mem.PutF32(gameCamera + 0xB4U, std::cos(12.0F * 3.14159265358979323846F / 180.0F));
                    sim.Mem.PutF32(gameCamera + 0xB8U, realTan24);
                    sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 4U, 0.0F);
                    sim.Mem.PutS16(SyntheticAlbw::kPlayerAction + AlbwRuntimeHooks::kPlayerActionIdOffset, 103);
                    wmHooks.Update(sim.Mem, wmCfg);
                    for (int i = 0; i < 30; ++i) {
                        sim.SetCameraVectors(6.0F, 22.0F, 59.5F, 6.0F, 0.0F, 48.0F);
                        FakeState wst{};
                        wst.r[0] = lookAt;
                        wst.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                        uint32_t wnext = 0U;
                        (void)wmHooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, wst, sim.Mem, &wnext);
                        wmHooks.Update(sim.Mem, wmCfg);
                    }
                    Require(std::fabs(wmHooks.SmoothEdgeShiftX()) < 0.01F,
                            "Active wall-merge (103) holds edge shift at 0");
                    // Exit wall-merge -> smooth blend must never jump on frame 15!
                    sim.Mem.PutS16(SyntheticAlbw::kPlayerAction + AlbwRuntimeHooks::kPlayerActionIdOffset, 0);
                    float prevShift = wmHooks.SmoothEdgeShiftX();
                    float maxLateStep = 0.0F;
                    for (int f = 0; f < 40; ++f) {
                        sim.SetCameraVectors(6.0F, 22.0F, 59.5F, 6.0F, 0.0F, 48.0F);
                        FakeState wst{};
                        wst.r[0] = lookAt;
                        wst.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                        uint32_t wnext = 0U;
                        (void)wmHooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, wst, sim.Mem, &wnext);
                        const float curShift = wmHooks.SmoothEdgeShiftX();
                        const float d = std::fabs(curShift - prevShift);
                        if (f >= 12) {
                            maxLateStep = std::max(maxLateStep, d);
                        }
                        prevShift = curShift;
                        wmHooks.Update(sim.Mem, wmCfg);
                    }
                    Require(prevShift > 1.0F && maxLateStep < 0.16F,
                            "Wall-merge resume converges smoothly to clamped shift with zero frame-15 hard snap");
                }

                // Hard camera cut (>6u jump from A26 to adjacent A25) must NOT trigger
                // walking border pan or carry A26's edge shift into A25.
                {
                    AlbwRuntimeHooks cutHooks;
                    AlbwRuntimeConfig cutCfg{};
                    cutCfg.WidescreenFrustumEnabled = true;
                    cutCfg.CameraDistanceIndex = 4; // Very far
                    sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
                    sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 26);
                    cutHooks.Update(sim.Mem, cutCfg);
                    sim.SetCameraVectors(4.0F, 22.0F, 59.5F, 4.0F, 0.0F, 48.0F);
                    FakeState cst{};
                    cst.r[0] = lookAt;
                    cst.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
                    uint32_t cnext = 0U;
                    (void)cutHooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, cst, sim.Mem, &cnext);
                    cutHooks.Update(sim.Mem, cutCfg);
                    Require(cutHooks.SmoothEdgeShiftX() > 4.0F, "A26 west edge clamps East before cut");
                    // Instantaneous scripted camera cut across seam to A25 center (-16, 48):
                    sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 25);
                    sim.SetCameraVectors(-16.0F, 22.0F, 59.5F, -16.0F, 0.0F, 48.0F);
                    (void)cutHooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, cst, sim.Mem, &cnext);
                    const float cutAtX = sim.Mem.GetF32(lookAt + AlbwRuntimeHooks::kLookAtAtOffset + 0U);
                    Require(std::fabs(cutAtX - (-16.0F)) < 1.0F && std::fabs(cutHooks.SmoothEdgeShiftX()) < 1.0F,
                            "Hard camera cut across adjacent areas snaps cleanly without border-pan bleed");
                }
            }
            // Restore test camera geometry (fovy=20, dy=25, dz=3).
            sim.Mem.PutF32(gameCamera + 0xE8U, 20.0F);
            sim.Mem.PutF32(gameCamera + 0xACU, 20.0F * 3.14159265358979323846F / 180.0F);
            sim.Mem.PutF32(gameCamera + 0xB0U, std::sin(10.0F * 3.14159265358979323846F / 180.0F));
            sim.Mem.PutF32(gameCamera + 0xB4U, std::cos(10.0F * 3.14159265358979323846F / 180.0F));
            sim.Mem.PutF32(gameCamera + 0xB8U, nativeTan);
            sim.Mem.PutF32(lookAt + 0x38U, 25.0F);
            sim.Mem.PutF32(lookAt + 0x44U, 0.0F);
        }

        // Verify Lost Woods (FieldLight1, A00) stays pure 0.70x at center (-96,-96),
        // clamps rigidly inward at its East border X=-70 at constant 0.70x zoom, and
        // Rosso (FieldLight2, A01) extreme East border (X=-32.2) also clamps rigidly
        // inside Rosso at constant 0.70x zoom.
        sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 0);
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, -96.0F);
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, -96.0F);
        for (int i = 0; i < 100; ++i) {
            sim.Mem.PutF32(lookAt + 0x34U, -96.0F);
            sim.Mem.PutF32(lookAt + 0x3CU, -93.0F);
            sim.Mem.PutF32(lookAt + 0x40U, -96.0F);
            sim.Mem.PutF32(lookAt + 0x48U, -96.0F);
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        }
        Require(std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - expectedTan) < 0.003F &&
                    std::fabs(hooks.SmoothEdgeShiftX()) < 0.01F,
                "Lost Woods center (-96, -96) stays at pure Very far (0.70x) with zero shift");
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, -70.0F);
        for (int i = 0; i < 60; ++i) {
            sim.Mem.PutF32(lookAt + 0x34U, -70.0F);
            sim.Mem.PutF32(lookAt + 0x3CU, -93.0F);
            sim.Mem.PutF32(lookAt + 0x40U, -70.0F);
            sim.Mem.PutF32(lookAt + 0x48U, -96.0F);
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        }
        Require(std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - expectedTan) < 0.003F &&
                    hooks.SmoothEdgeShiftX() < -2.0F,
                "Lost Woods east edge (X=-70 near X=-64) clamps rigidly inward at constant Very far (0.70x) zoom");

        sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 1); // FieldLight2
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, -32.2F);
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, -112.0F);
        for (int i = 0; i < 80; ++i) {
            sim.Mem.PutF32(lookAt + 0x34U, -32.2F);
            sim.Mem.PutF32(lookAt + 0x3CU, -109.0F);
            sim.Mem.PutF32(lookAt + 0x40U, -32.2F);
            sim.Mem.PutF32(lookAt + 0x48U, -112.0F);
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        }
        Require(hooks.SmoothEdgeShiftX() < -10.0F &&
                    std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - expectedTan) < 0.003F,
                "Rosso extreme East border (X=-32.2) clamps rigidly inside Rosso at constant Very far (0.70x) zoom");

        // Verify Death Mountain West (FieldLight3, areaId=2) center stays 0.70x and
        // extreme east cliff edge clamps rigidly inside X=32 while keeping constant zoom
        // when the secondary VR skybox plane still fits.
        sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 2);
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, 0.0F);
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, -96.0F);
        for (int i = 0; i < 120; ++i) {
            sim.Mem.PutF32(lookAt + 0x34U, 0.0F);
            sim.Mem.PutF32(lookAt + 0x3CU, -93.0F);
            sim.Mem.PutF32(lookAt + 0x40U, 0.0F);
            sim.Mem.PutF32(lookAt + 0x48U, -96.0F);
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        }
        Require(std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - expectedTan) < 0.003F,
                "Death Mountain West center (0, -96) stays at pure Very far (0.70x)");
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, 32.2F);
        for (int i = 0; i < 80; ++i) {
            sim.Mem.PutF32(lookAt + 0x34U, 32.2F);
            sim.Mem.PutF32(lookAt + 0x3CU, -93.0F);
            sim.Mem.PutF32(lookAt + 0x40U, 32.2F);
            sim.Mem.PutF32(lookAt + 0x48U, -96.0F);
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        }
        Require(std::fabs(hooks.SmoothEdgeShiftX()) < 0.01F &&
                    sim.Mem.GetF32(gameCamera + 0xB8U) < expectedTan - 0.015F,
                "Death Mountain West extreme edge (X=32.2 at X=32) zooms in cleanly at elevated cliff perimeter");
        sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 17);
        (void)edgeTan;

        // Verify ComputeOverworldSafeCameraBounds exact per-region rectangles across both worlds + isolated stages.
        const auto lw = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, -96.0F, -96.0F);
        const auto sw = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(1, -96.0F, -96.0F);
        const auto rosso = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, -48.0F, -112.0F);
        const auto rossoDark = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(1, -48.0F, -112.0F);
        const auto dmLightW = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, 2, 0.0F, -96.0F);
        const auto dmDarkW = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(1, 2, 0.0F, -96.0F);
        const auto dmLightE = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, 3, 64.0F, -96.0F);
        const auto dmDarkE = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(1, 3, 64.0F, -96.0F);
        const auto dmNE = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, 4, 112.0F, -112.0F);
        const auto zora = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, 6, 112.0F, -80.0F);
        const auto nwKak = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, -112.0F, -48.0F);
        const auto northCastle = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, -16.0F, -48.0F);
        const auto kakariko = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, 15, -96.0F, 0.0F);
        const auto castle = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, 17, 0.0F, 0.0F);
        const auto blacksmith = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, 20, -48.0F, 16.0F);
        const auto linksHouse = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, 26, 16.0F, 48.0F);
        const auto lakeHylia = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, 34, 64.0F, 96.0F);
        const auto lwMazeRemote = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, 37, -290.0F, 230.0F);
        const auto sacredGrove = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, 33, 24.0F, 72.0F);
        const auto underBridge = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, 38, 38.0F, 88.0F);
        Require(lw.MinX == -128.0F && lw.MaxX == -64.0F && lw.MinZ == -127.5F && lw.MaxZ == -64.0F && lw.HardBounds &&
                    sw.MinX == -128.0F && sw.MaxX == -64.0F && sw.MinZ == -127.5F && sw.MaxZ == -64.0F &&
                    rosso.MinX == -64.0F && rosso.MaxX == -32.0F && rosso.MinZ == -124.5F && rosso.MaxZ == -96.0F && rosso.HardBounds &&
                    rossoDark.MinZ == -128.0F,
                "Lost Woods, Skull Woods, and Rosso enforce exact per-region RomFS bounds");
        Require(dmLightW.MinX == -32.0F && dmLightW.MaxX == 32.0F && dmLightW.MaxZ == -64.0F && dmLightW.HasSecondaryPlane &&
                    dmDarkW.MinX == -32.0F && dmDarkW.MaxX == 32.0F && dmDarkW.SecMaxX == 156.0F &&
                    dmLightE.MinX == 32.0F && dmLightE.MaxX == 96.0F && dmLightE.HasSecondaryPlane &&
                    dmDarkE.MinX == 32.0F && dmDarkE.MaxX == 96.0F &&
                    dmNE.MinX == 96.0F && dmNE.MaxX == 124.0F && dmNE.MaxZ == -96.0F && dmNE.HasSecondaryPlane &&
                    zora.MinX == 96.0F && zora.MaxX == 127.5F && zora.MinZ == -96.0F && zora.MaxZ == -64.0F && zora.HardBounds,
                "Death Mountain West/East/NE two-plane bounds and Zora bounds match exact Hyrule & Lorule VR cells");
        Require(nwKak.MinX == -127.5F && nwKak.MaxX == -96.0F && nwKak.MinZ == -62.0F && nwKak.MaxZ == -32.0F && nwKak.HardBounds &&
                    northCastle.MinX == -32.0F && northCastle.MaxX == 0.0F && northCastle.MinZ == -64.0F && northCastle.MaxZ == -32.0F &&
                    kakariko.MinX == -128.0F && kakariko.MaxX == -64.0F && kakariko.MinZ == -32.0F && kakariko.MaxZ == 32.0F &&
                    castle.MinX == -32.0F && castle.MaxX == 32.0F && castle.MinZ == -32.0F && castle.MaxZ == 32.0F &&
                    blacksmith.MinX == -64.0F && blacksmith.MaxX == -32.0F && blacksmith.MinZ == 0.0F && blacksmith.MaxZ == 32.0F &&
                    linksHouse.MinX == 0.0F && linksHouse.MaxX == 32.0F && linksHouse.MinZ == 32.0F && linksHouse.MaxZ == 64.0F &&
                    lakeHylia.MinX == 32.0F && lakeHylia.MaxX == 96.0F && lakeHylia.MinZ == 64.0F && lakeHylia.MaxZ == 126.5F &&
                    lwMazeRemote.HardBounds && lwMazeRemote.MinX == -308.5F && lwMazeRemote.MaxX == -271.5F &&
                    sacredGrove.HardBounds && sacredGrove.MinX == 10.5F && sacredGrove.MaxZ == 94.0F &&
                    underBridge.HardBounds && underBridge.MinX == 27.0F && underBridge.MaxX == 50.5F,
                "All per-region Hyrule/Lorule grid areas and isolated stages match exact RomFS bounds");

        // Verify all 64 tiles of [-128,128]x[-128,128] map cleanly to the 37 grid areas.
        for (int tx = 0; tx < 8; ++tx) {
            for (int tz = 0; tz < 8; ++tz) {
                const float cx = -112.0F + static_cast<float>(tx) * 32.0F;
                const float cz = -112.0F + static_cast<float>(tz) * 32.0F;
                const auto b = AlbwRuntimeHooks::ComputeOverworldSafeCameraBounds(0, cx, cz);
                Require(b.HardBounds && cx >= b.MinX && cx <= b.MaxX && cz >= b.MinZ && cz <= b.MaxZ,
                        "Every 32x32 tile in [-128,128]^2 resolves to a containing hard-bounded grid area");
            }
        }

        // Verify pure vanilla-weight SZS default + legacy savestate rescue registration.
        {
            RegisterTitleHooks();
            const auto& titleHooks = StarboardCtr::GetTitleHooks();
            Require(titleHooks.BuildVirtualRomFsFiles == nullptr &&
                        titleHooks.BuildLegacyVirtualRomFsFiles != nullptr,
                    "Build 9 uses pure vanilla-weight SZS by default while keeping legacy savestate rescue intact");
        }

        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, 0.0F);
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 0.0F);
        sim.Mem.PutF32(lookAt + 0x34U, 0.0F);
        sim.Mem.PutF32(lookAt + 0x3CU, 3.0F);
        sim.Mem.PutF32(lookAt + 0x40U, 0.0F);
        sim.Mem.PutF32(lookAt + 0x48U, 0.0F);

        // Title/FileSelect (UiMgr->MainSystem closed 0/0) and Demo (World=8)
        // frame at 1.067x in 16:9 widescreen so intro flyovers show zero blue edges.
        const float introTan = nativeTan * (1.0F / AlbwRuntimeHooks::kTitleIntroWidescreenZoom);
        sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 8U);
        for (int i = 0; i < 80; ++i) {
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        }
        Require(std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - introTan) < 0.002F,
                "Demo cutscene scene (World=8) uses widescreen-safe 1.067x framing");
        sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
        sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 17); // Hyrule Castle
        constexpr uint32_t kTestUiMgr = 0x08340000U;
        constexpr uint32_t kTestMainSys = 0x08340400U;
        sim.Mem.PutU32(sim.Build.UiMgrStaticPtr, kTestUiMgr);
        sim.Mem.PutU32(kTestUiMgr + AlbwRuntimeHooks::kUiMgrMainSystemOffset, kTestMainSys);
        sim.Mem.PutU8(kTestMainSys + AlbwRuntimeHooks::kUiWidgetCurStateOffset, 3U);
        sim.Mem.PutU8(kTestMainSys + AlbwRuntimeHooks::kUiWidgetNextStateOffset, 3U);
        hooks.NoteStateRestored();
        st.r[0] = lookAt;
        st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
        (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        Require(std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - expectedTan) < 0.002F,
                "Open MainSystem (3/3) restores Very far gameplay zoom");
        // Title Screen / File Select (MainSystem closed 0/0) ALWAYS snaps on
        // frame 1 to exact native 5:3 framing (1.067x on 16:9) with zero shift
        // and zero zoom-out, regardless of camera distance preset or area!
        sim.Mem.PutU8(kTestMainSys + AlbwRuntimeHooks::kUiWidgetCurStateOffset, 0U);
        sim.Mem.PutU8(kTestMainSys + AlbwRuntimeHooks::kUiWidgetNextStateOffset, 0U);
        st.r[0] = lookAt;
        st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
        (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        Require(std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - introTan) < 0.002F &&
                    std::fabs(hooks.SmoothEdgeShiftX()) < 0.01F,
                "Title Screen / File Select snaps on frame 1 to native 1.067x framing with zero zoom-out");
        // Verify Title Screen cut to Kakariko east cliff (-69, 0) or 32x32
        // Blacksmith North also holds strict native 1.067x framing with zero shift.
        sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 15);
        sim.Mem.PutF32(lookAt + 0x34U, -69.0F);
        sim.Mem.PutF32(lookAt + 0x3CU, 3.0F);
        sim.Mem.PutF32(lookAt + 0x40U, -69.0F);
        sim.Mem.PutF32(lookAt + 0x48U, 0.0F);
        st.r[0] = lookAt;
        st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
        (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        Require(std::fabs(hooks.SmoothEdgeShiftX()) < 0.01F &&
                    std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - introTan) < 0.002F,
                "Title Screen cut to Kakariko east cliff holds native 1.067x framing with zero shift");
        sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 16);
        sim.Mem.PutF32(gameCamera + 0xE8U, 38.0F);
        const float wideNativeTan = std::tan(19.0F * 3.14159265358979323846F / 180.0F);
        const float wideIntroTan = wideNativeTan * (1.0F / AlbwRuntimeHooks::kTitleIntroWidescreenZoom);
        sim.Mem.PutF32(gameCamera + 0xACU, 38.0F * 3.14159265358979323846F / 180.0F);
        sim.Mem.PutF32(gameCamera + 0xB0U, std::sin(19.0F * 3.14159265358979323846F / 180.0F));
        sim.Mem.PutF32(gameCamera + 0xB4U, std::cos(19.0F * 3.14159265358979323846F / 180.0F));
        sim.Mem.PutF32(gameCamera + 0xB8U, wideNativeTan);
        sim.Mem.PutF32(lookAt + 0x34U, -40.0F);
        sim.Mem.PutF32(lookAt + 0x3CU, -13.0F);
        sim.Mem.PutF32(lookAt + 0x40U, -40.0F);
        sim.Mem.PutF32(lookAt + 0x48U, -16.0F);
        st.r[0] = lookAt;
        st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
        (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        Require(std::fabs(hooks.SmoothEdgeShiftX()) < 0.01F &&
                    std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - wideIntroTan) < 0.002F,
                "Title Screen over 32x32 Blacksmith North holds native 1.067x framing with zero shift");
        sim.Mem.PutF32(gameCamera + 0xE8U, 20.0F);
        sim.Mem.PutF32(gameCamera + 0xACU, 20.0F * 3.14159265358979323846F / 180.0F);
        sim.Mem.PutF32(gameCamera + 0xB0U, std::sin(10.0F * 3.14159265358979323846F / 180.0F));
        sim.Mem.PutF32(gameCamera + 0xB4U, std::cos(10.0F * 3.14159265358979323846F / 180.0F));
        sim.Mem.PutF32(gameCamera + 0xB8U, nativeTan);
        sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 17);
        sim.Mem.PutF32(lookAt + 0x34U, 0.0F);
        sim.Mem.PutF32(lookAt + 0x3CU, 3.0F);
        sim.Mem.PutF32(lookAt + 0x40U, 0.0F);
        sim.Mem.PutF32(lookAt + 0x48U, 0.0F);
    }

    // Death (Hp == 0 with valid player) suppresses both lower HUD and AutoModal
    // so the dimmed 3DS bottom screen never pops up over the Game Over fade, and
    // active minimap reports BottomLeftAvoidWidth so bottom-edge toasts stay clear.
    {
        AlbwMenuShared shared{};
        shared.Snapshot.PlayerValid = true;
        shared.Snapshot.Hp = 8U;
        shared.Snapshot.MaxHp = 16U;
        shared.Snapshot.World = 1; // FieldLight
        shared.Menu.MinimapEnabled = true;
        shared.Menu.MapOnLower = true;
        StarboardCtr::TitleOverlayInput in{};
        in.Seconds = 2.0;
        in.LowerHudPresent = true;
        const auto aliveRes = AlbwMenuHandleInput(shared, in);
        Require(!aliveRes.SuppressLowerHud && !aliveRes.SuppressAutoModal,
                "alive gameplay keeps lower HUD and auto-modal active");
        Require(aliveRes.BottomLeftAvoidWidth >= 220.0F,
                "visible minimap reports bottom-left toast clearance width");

        shared.Snapshot.Hp = 0U;
        const auto deadRes = AlbwMenuHandleInput(shared, in);
        Require(deadRes.SuppressLowerHud && deadRes.SuppressAutoModal,
                "death suppresses both lower HUD and auto-modal so bottom screen stays hidden");
        Require(deadRes.BottomLeftAvoidWidth == 0.0F,
                "death clears bottom-left toast avoidance width");
    }

    // Stamina empty-energy red caution animation (P_Caution_00: 32x128 at [4..36, 129..257])
    // matches UpperHudRegion #1 so it relocates to the top-left stamina bar.
    {
        const auto profile = SelectProfile(0x00040000000EC400ULL);
        Require(profile.UpperHudRegionCount >= 1U, "profile has stamina UpperHudRegion");
        const auto& r = profile.UpperHudRegions[0];
        Require(r.SrcLeft <= 4.0F && r.SrcTop <= 129.0F &&
                    r.SrcRight >= 36.0F && r.SrcBottom >= 257.0F &&
                    r.MaxDrawWidth >= 32.0F && r.MaxDrawHeight >= 128.0F &&
                    r.MinDrawHeight <= 128.0F && r.SuppressBelowTop > 129.0F,
                "stamina UpperHudRegion captures P_Caution_00 empty-energy pulse");
        // Row 1 heart containers (UpperHudRegion #4, index 3): P_HeartS_00 dark
        // base sits +1.0 px below P_Heart_00 (top ~= 220.8-221.2 when pulsed
        // small), so SuppressBelowTop must stay >= 222.0 to keep half-hearts opaque.
        Require(profile.UpperHudRegionCount >= 4U &&
                    profile.UpperHudRegions[3].SuppressBelowTop >= 222.0F &&
                    profile.UpperHudRegions[3].SuppressBelowTop <= 225.0F,
                "row 1 heart UpperHudRegion keeps P_HeartS_00 dark backing opaque across pulse cycle");
    }

    // Mother Maiamai cave tutorial (cStep_TutorialKinsta), overworld Maiamai
    // Map toggle (FieldMap states 4..7), and Lamp equip tutorial auto-completion
    // (cStep_Tutorial, EventFlag 109 / bit 73).
    {
        namespace B = StarboardCtr::TitleOverlayButton;

        // 1. Map crop expands bottom from 206 to 208 when KinstaMap is active
        //    so P_KMapLight_06..08 never clip while staying above category buttons.
        const auto normalCrop = AlbwMapTabCropFor(1, false, false);
        const auto kinstaCrop = AlbwMapTabCropFor(1, false, true);
        Require(normalCrop.Bottom == kAlbwMapScrollBottom &&
                    kinstaCrop.Bottom == kAlbwKinstaMapScrollBottom &&
                    kinstaCrop.Bottom > normalCrop.Bottom && kinstaCrop.Bottom <= 208U,
                "AlbwMapTabCropFor uses 208px bottom when KinstaMap is active");

        // 2. All 11 supported languages define non-empty Maiamai, Skip, Hyrule, Lorule labels.
        constexpr std::array<const char*, 12> kLangs = {
            "en", "de", "fr", "es", "it", "nl", "pt", "ru", "ja", "ko", "zh-Hans", "zh-Hant"};
        for (const char* lang : kLangs) {
            const auto& labels = AlbwChromeLabelsForLanguage(lang);
            Require(!labels.Maiamai.empty() &&
                        !labels.Hyrule.empty() && !labels.Lorule.empty(),
                    "AlbwChromeLabelsForLanguage has non-empty Maiamai, Hyrule, and Lorule labels");
        }

        // 3. Mother Maiamai cave tutorial input flow (CaveLight World == 2,
        //    EventActive == true, DialogVisible == true):
        //    - Minimap stays hidden, LowerPicture stays Fresh even if MinimapEnabled==false,
        //      and AlbwKinstaTutorialOverlayVisible is true.
        //    - Pressing (-) opens Native Full Map with cursor directly on (24, 77).
        //    - Pressing A/ZL/Y queues OpenKinstaMap directly (zero timed touch).
        //    - Once KinstaMapOpen becomes true, Full Map closes automatically
        //      WITHOUT queuing CloseKinstaMap so Mother Maiamai's explanation
        //      dialogue and A advance are unobstructed while the preview card shows.
        AlbwMenuShared shared{};
        shared.Snapshot.PlayerValid = true;
        shared.Snapshot.Hp = 12U;
        shared.Snapshot.MaxHp = 16U;
        shared.Snapshot.World = 2; // CaveLight (Mother Maiamai's cave)
        shared.Snapshot.EventActive = true;
        shared.Snapshot.KinstaTutorialActive = true;
        shared.Menu.MinimapEnabled = false;
        shared.Menu.MapOnLower = true;

        StarboardCtr::TitleOverlayInput in{};
        in.Seconds = 10.0;
        in.DialogVisible = true;
        in.LowerHudPresent = true;
        const auto waitRes = AlbwMenuHandleInput(shared, in);
        Require(!shared.Menu.Open && !AlbwMinimapUp(shared) &&
                    AlbwKinstaTutorialOverlayVisible(shared) && AlbwOverlayVisible(shared) &&
                    AlbwLowerPictureMode(shared) == StarboardCtr::TitleOverlayLowerPicture::Fresh &&
                    (waitRes.SwallowButtons & B::Minus) != 0U &&
                    (waitRes.SwallowButtons & B::A) == 0U &&
                    waitRes.BottomLeftAvoidWidth >= 220.0F,
                "Mother Maiamai tutorial shows prompt pill, passes A to dialogue, and keeps lower picture fresh");

        // Open Full Map via (-).
        in.Seconds = 10.1;
        in.Pressed = B::Minus;
        in.Held = B::Minus;
        const auto openRes = AlbwMenuHandleInput(shared, in);
        Require(shared.Menu.Open && shared.Menu.Tab == AlbwMenuTab::Map &&
                    shared.Menu.KinstaTutorialOpened &&
                    ApproxEqual(shared.Menu.MapCursorX, static_cast<float>(kAlbwMapKinstaX)) &&
                    ApproxEqual(shared.Menu.MapCursorY, static_cast<float>(kAlbwMapKinstaY)) &&
                    !openRes.HoldsGuest,
                "Mother Maiamai tutorial (-) opens Native Full Map with cursor on Maiamai icon");

        // Trigger OpenKinstaMap with A on the Maiamai icon.
        in.Seconds = 10.2;
        in.Pressed = B::A;
        in.Held = B::A;
        (void)AlbwMenuHandleInput(shared, in);
        Require(shared.Action.Pending && shared.Action.Kind == AlbwMenuActionKind::OpenKinstaMap,
                "Pressing A on Maiamai icon during tutorial queues direct OpenKinstaMap");
        shared.Action = {};

        // Guest enters KinstaMapOpen -> Full Map yields automatically WITHOUT
        // closing KinstaMap, and preview card stays visible even after Mother
        // Maiamai's script calls endKinstaTutorial (KinstaTutorialActive=false)
        // while EventActive && KinstaMapOpen remain true for her explanation lines.
        shared.Snapshot.KinstaMapActive = true;
        shared.Snapshot.KinstaMapOpen = true;
        in.Seconds = 10.3;
        in.Pressed = 0U;
        in.Held = 0U;
        (void)AlbwMenuHandleInput(shared, in);
        Require(!shared.Menu.Open && !shared.Action.Pending &&
                    AlbwKinstaTutorialOverlayVisible(shared) && AlbwOverlayVisible(shared),
                "KinstaMapOpen during tutorial yields Full Map cleanly without closing KinstaMap");

        shared.Snapshot.KinstaTutorialActive = false;
        in.Seconds = 10.35;
        (void)AlbwMenuHandleInput(shared, in);
        Require(!shared.Action.Pending && AlbwKinstaTutorialOverlayVisible(shared) &&
                    AlbwLowerPictureMode(shared) == StarboardCtr::TitleOverlayLowerPicture::Fresh,
                "Preview card stays visible during Mother Maiamai explanation lines while EventActive && KinstaMapOpen");

        // Tutorial finishes (KinstaTutorialActive=false, EventActive=false) while
        // KinstaMapOpen is still true -> auto-queues CloseKinstaMap once back in play.
        shared.Snapshot.EventActive = false;
        in.Seconds = 10.4;
        in.DialogVisible = false;
        (void)AlbwMenuHandleInput(shared, in);
        Require(shared.Action.Pending && shared.Action.Kind == AlbwMenuActionKind::CloseKinstaMap,
                "Returning to gameplay outside tutorial auto-closes lingering KinstaMap");
        shared.Action = {};
        shared.Snapshot.KinstaMapActive = false;
        shared.Snapshot.KinstaMapOpen = false;

        // 4. Overworld Full Map toggle with BootsGlyph (GuestPadValid + GuestPressed B::L)
        //    and layered B (closes KinstaMap first, keeping Full Map open).
        shared.Snapshot.World = 1; // FieldLight
        shared.Snapshot.MotherMaiamaiMet = true;
        in.Seconds = 11.0;
        in.GuestPadValid = true;
        in.GlyphForGuestL = B::ZL;
        in.Pressed = B::Minus;
        in.Held = B::Minus;
        in.GuestPressed = B::Minus;
        (void)AlbwMenuHandleInput(shared, in);
        Require(shared.Menu.Open && shared.Menu.Tab == AlbwMenuTab::Map,
                "Overworld (-) opens Full Map");

        in.Seconds = 11.1;
        in.Pressed = B::ZL;
        in.Held = B::ZL;
        in.GuestPressed = B::L;
        (void)AlbwMenuHandleInput(shared, in);
        Require(shared.Action.Pending && shared.Action.Kind == AlbwMenuActionKind::OpenKinstaMap,
                "Pressing Boots button in overworld Full Map queues OpenKinstaMap");
        shared.Action = {};
        shared.Snapshot.KinstaMapActive = true;
        shared.Snapshot.KinstaMapOpen = true;

        // Layered B closes KinstaMap first while keeping Full Map open.
        in.Seconds = 11.2;
        in.Pressed = B::B;
        in.Held = B::B;
        in.GuestPressed = B::B;
        (void)AlbwMenuHandleInput(shared, in);
        Require(shared.Menu.Open && shared.Action.Pending &&
                    shared.Action.Kind == AlbwMenuActionKind::CloseKinstaMap,
                "B with Maiamai Map open closes Maiamai Map first while keeping Full Map open");
        shared.Action = {};
        shared.Snapshot.KinstaMapActive = false;
        shared.Snapshot.KinstaMapOpen = false;

        // 5. Guest hook verification: ReadUiNavigationState indoors (World == 2),
        //    OpenKinstaMap (FieldMap::changeState(4)), CloseKinstaMap (7), and
        //    Lamp Equip Tutorial (cStep_Tutorial -> EventFlag 109 bit 73 + changeStep(0)).
        SyntheticAlbw kinstaGame(0U);
        MapPlayerData(kinstaGame);
        const auto& kb = AlbwRuntimeHooks::kKnownBuilds[0];
        constexpr uint32_t kUi = 0x0A210000U;
        constexpr uint32_t kMain = 0x0A220000U;
        constexpr uint32_t kFMap = 0x0A230000U;
        constexpr uint32_t kPause = 0x0A240000U;
        constexpr uint32_t kKMap = 0x0A250000U;
        constexpr uint32_t kStack = 0x0A260000U;
        constexpr uint32_t kFlags = 0x0A270000U;
        kinstaGame.Mem.MapRange(kUi, 0x200U);
        kinstaGame.Mem.MapRange(kMain, 0x200U);
        kinstaGame.Mem.MapRange(kFMap, 0x300U);
        kinstaGame.Mem.MapRange(kPause, 0x200U);
        kinstaGame.Mem.MapRange(kKMap, 0x100U);
        kinstaGame.Mem.MapRange(kStack, 0x1000U);
        kinstaGame.Mem.MapRange(kFlags, 0x200U);
        kinstaGame.Mem.PutU32(kb.PauseMenuVtableSlot, kb.PauseMenuCalcOrigPc);
        kinstaGame.Mem.PutU32(kb.UiMgrStaticPtr, kUi);
        kinstaGame.Mem.PutU32(kb.EventFlagMgrStaticPtr, kFlags);
        kinstaGame.Mem.PutU32(kUi + AlbwRuntimeHooks::kUiMgrMainSystemOffset, kMain);
        kinstaGame.Mem.PutU32(kMain + AlbwRuntimeHooks::kMainSystemFieldMapOffset, kFMap);
        kinstaGame.Mem.PutU32(kFMap, kb.FieldMapVtable);
        kinstaGame.Mem.PutU8(kFMap + AlbwRuntimeHooks::kFieldMapZoomCurOffset,
                             AlbwRuntimeHooks::kFieldMapZoomOutState);
        // Set World = 2 (CaveLight) and MainSystem step = 4 (cStep_TutorialKinsta) + FieldMap+0x293 = 1.
        kinstaGame.Mem.PutU8(kMain + AlbwRuntimeHooks::kMainSystemStepCurOffset,
                             AlbwRuntimeHooks::kMainSystemStepTutorialKinsta);
        kinstaGame.Mem.PutU8(kFMap + AlbwRuntimeHooks::kFieldMapKinstaTutorialFlagOffset, 1U);
        kinstaGame.Mem.PutU32(kUi + AlbwRuntimeHooks::kUiMgrDynamicWidgetOffset, kKMap);
        kinstaGame.Mem.PutU16(kUi + AlbwRuntimeHooks::kUiMgrDynamicWidgetTypeOffset,
                              AlbwRuntimeHooks::kUiMgrDynamicWidgetKMapLight);
        kinstaGame.Mem.PutU8(kKMap + AlbwRuntimeHooks::kUiWidgetCurStateOffset, 0U);
        kinstaGame.Mem.PutU8(kKMap + AlbwRuntimeHooks::kUiWidgetNextStateOffset, 0U);

        AlbwRuntimeHooks kh;
        AlbwRuntimeConfig kcfg{};
        detail::ResetMenuStateForTest();
        AlbwMenuShared& liveShared = detail::MenuShared();
        AlbwMenuTransport& ktransport = detail::MenuTransport();
        kh.Update(kinstaGame.Mem, kcfg);
        (void)ktransport.PullGuestToHost(liveShared);
        Require(liveShared.Snapshot.KinstaTutorialActive && !liveShared.Snapshot.KinstaMapActive &&
                    !liveShared.Snapshot.KinstaMapOpen,
                "ReadUiNavigationState detects Mother Maiamai tutorial indoors before KinstaMap opens");

        // OpenKinstaMap invokes FieldMap::changeState(fieldMap+0x158, 4).
        (void)ktransport.PushAction({true, AlbwMenuActionKind::OpenKinstaMap, 0.0F, 0.0F, 0U});
        StarboardCtr::TitleCheatGuestState kst{};
        std::array<uint32_t, 16> kregs{};
        kst.r = kregs.data();
        kregs[0] = kPause;
        kregs[13] = kStack + 0x800U;
        kregs[14] = 0x00123456U;
        uint32_t knext = 0U;
        Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, kst, kinstaGame.Mem, &knext) &&
                    knext == kb.FieldMapChangeStatePc &&
                    kregs[0] == kFMap + AlbwRuntimeHooks::kFieldMapStateMgrOffset &&
                    kregs[1] == AlbwRuntimeHooks::kFieldMapPrepareKinstaState,
                "OpenKinstaMap invokes FieldMap::changeState(4=PrepareKinsta) directly");
        Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, kst, kinstaGame.Mem, &knext) &&
                    knext == kb.PauseMenuCalcOrigPc && kregs[14] == 0x00123456U,
                "OpenKinstaMap resume restores caller registers and returns to PauseMenu::calc");

        // Simulate FieldMap entering state 5 (StartKinsta, opening) before widget opens:
        // KinstaMapActive is true while KinstaMapOpen stays false until widget opens / state 6.
        kinstaGame.Mem.PutU8(kFMap + AlbwRuntimeHooks::kFieldMapZoomCurOffset,
                             AlbwRuntimeHooks::kFieldMapStartKinstaState);
        kh.Update(kinstaGame.Mem, kcfg);
        (void)ktransport.PullGuestToHost(liveShared);
        Require(liveShared.Snapshot.KinstaMapActive && !liveShared.Snapshot.KinstaMapOpen,
                "ReadUiNavigationState treats FieldMap state 5 without active widget as opening, not open");

        // Simulate FieldMap reaching state 6 (Kinsta) and KMapLight widget opening.
        kinstaGame.Mem.PutU8(kFMap + AlbwRuntimeHooks::kFieldMapZoomCurOffset,
                             AlbwRuntimeHooks::kFieldMapKinstaState);
        kinstaGame.Mem.PutU8(kKMap + AlbwRuntimeHooks::kUiWidgetCurStateOffset, 1U);
        kh.Update(kinstaGame.Mem, kcfg);
        (void)ktransport.PullGuestToHost(liveShared);
        Require(liveShared.Snapshot.KinstaMapActive && liveShared.Snapshot.KinstaMapOpen,
                "ReadUiNavigationState reports KinstaMapActive and KinstaMapOpen in FieldMap state 6");

        // CloseKinstaMap invokes FieldMap::changeState(fieldMap+0x158, 7).
        (void)ktransport.PushAction({true, AlbwMenuActionKind::CloseKinstaMap, 0.0F, 0.0F, 0U});
        Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, kst, kinstaGame.Mem, &knext) &&
                    knext == kb.FieldMapChangeStatePc &&
                    kregs[0] == kFMap + AlbwRuntimeHooks::kFieldMapStateMgrOffset &&
                    kregs[1] == AlbwRuntimeHooks::kFieldMapEndKinstaState,
                "CloseKinstaMap invokes FieldMap::changeState(7=EndKinsta) directly");
        Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, kst, kinstaGame.Mem, &knext) &&
                    knext == kb.PauseMenuCalcOrigPc,
                "CloseKinstaMap resume returns cleanly to PauseMenu::calc");

        // Outside tutorial/step 0 (e.g. step 2 = cStep_BellGet), OpenKinstaMap refuses
        // cleanly so FieldMap can never stall in state 5.
        kinstaGame.Mem.PutU8(kMain + AlbwRuntimeHooks::kMainSystemStepCurOffset, 2U);
        kinstaGame.Mem.PutU8(kFMap + AlbwRuntimeHooks::kFieldMapZoomCurOffset,
                             AlbwRuntimeHooks::kFieldMapZoomOutState);
        (void)ktransport.PushAction({true, AlbwMenuActionKind::OpenKinstaMap, 0.0F, 0.0F, 0U});
        Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, kst, kinstaGame.Mem, &knext) &&
                    knext == kb.PauseMenuCalcOrigPc,
                "OpenKinstaMap refuses cleanly when MainSystem is busy in non-idle step");

        // Lamp Equip Tutorial (cStep_Tutorial, MainSystem+0x9C == 1):
        // Once SlotY is equipped, ExecuteMenuActionHook sets EventFlag 109 (bit 73)
        // in EventFlagMgr+0x48 and invokes MainSystem::changeStep(0).
        kinstaGame.Mem.PutU8(kMain + AlbwRuntimeHooks::kMainSystemStepCurOffset,
                             AlbwRuntimeHooks::kMainSystemStepTutorial);
        kinstaGame.Mem.PutU8(kFMap + AlbwRuntimeHooks::kFieldMapKinstaTutorialFlagOffset, 0U);
        kinstaGame.Mem.PutU8(kFMap + AlbwRuntimeHooks::kFieldMapZoomCurOffset,
                             AlbwRuntimeHooks::kFieldMapZoomOutState);
        kinstaGame.Mem.PutU8(kKMap + AlbwRuntimeHooks::kUiWidgetCurStateOffset, 0U);
        kinstaGame.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataSlotRecordsOffset +
                                 AlbwRuntimeHooks::kSlotRecordSize + AlbwRuntimeHooks::kSlotRecordItemOffset,
                             AlbwInv::kLamp);
        kh.Update(kinstaGame.Mem, kcfg);
        (void)ktransport.PullGuestToHost(liveShared);
        Require(liveShared.Snapshot.ItemTutorialActive,
                "ReadUiNavigationState reports ItemTutorialActive when MainSystem step == 1");
        liveShared.Menu.Open = false;
        ktransport.PublishHostMenu(liveShared);
        const uint32_t flagWordOff =
            AlbwRuntimeHooks::kEventFlagMgrBitsOffset + (AlbwRuntimeHooks::kFlagBitItemTutorialDone >> 5U) * 4U;
        const uint32_t flagBitMask = 1U << (AlbwRuntimeHooks::kFlagBitItemTutorialDone & 31U);
        kinstaGame.Mem.PutU32(kFlags + flagWordOff, 0U);
        Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, kst, kinstaGame.Mem, &knext) &&
                    knext == kb.MainSystemChangeStatePc &&
                    kregs[0] == kMain + AlbwRuntimeHooks::kMainSystemStepMgrOffset &&
                    kregs[1] == AlbwRuntimeHooks::kMainSystemStepMap &&
                    (kinstaGame.Mem.GetU32(kFlags + flagWordOff) & flagBitMask) != 0U,
                "Lamp equip tutorial auto-sets EventFlag 109 (bit 73) and exits cStep_Tutorial");
        Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, kst, kinstaGame.Mem, &knext) &&
                    knext == kb.PauseMenuCalcOrigPc,
                "Lamp equip tutorial resume returns cleanly to PauseMenu::calc");

        // 6. Native Cutscene Skip (Cm_SkipB) routed through shared TitleHooks::CutsceneSkip:
        //    Works both during gameplay and when PlayerValid == false (scene 8 / 38).
        constexpr uint32_t kSkipBtn = 0x0A280000U;
        kinstaGame.Mem.MapRange(kSkipBtn, 0x100U);
        kinstaGame.Mem.PutU32(kUi + AlbwRuntimeHooks::kUiMgrSkipBtnOffset, kSkipBtn);
        kinstaGame.Mem.PutU8(kSkipBtn + AlbwRuntimeHooks::kSkipBtnStateCurOffset,
                             AlbwRuntimeHooks::kSkipBtnWaitState);
        // Drop PlayerValid (maxHp = 0) to prove ReadCutsceneSkipState still runs in scenes 8/38.
        kinstaGame.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataMaxHpOffset, 0U);
        kh.Update(kinstaGame.Mem, kcfg);
        (void)ktransport.PullGuestToHost(liveShared);
        const auto cutsceneProvider = MakeAlbwCutsceneSkipProvider();
        const auto skipStatus = cutsceneProvider.QueryStatus(cutsceneProvider.UserData);
        const auto directStatus = QueryAlbwCutsceneSkipStatus(liveShared);
        Require(!liveShared.Snapshot.PlayerValid && liveShared.Snapshot.CutsceneSkipWaiting &&
                    skipStatus.Active && skipStatus.Waiting &&
                    skipStatus.Mode == StarboardCtr::CutsceneSkipTriggerMode::HoldPlus &&
                    directStatus.Active && directStatus.Waiting &&
                    directStatus.Mode == StarboardCtr::CutsceneSkipTriggerMode::HoldPlus &&
                    cutsceneProvider.ConsumePlusWhileActive &&
                    cutsceneProvider.HiddenUntilPressed &&
                    cutsceneProvider.AccentRgba32 == StarboardCtr::kCutsceneSkipAccentGold &&
                    !AlbwOverlayVisible(liveShared),
                "CutsceneSkipWaiting is exposed to shared TitleHooks::CutsceneSkip in HoldPlus + HiddenUntilPressed + Gold mode even when PlayerValid is false");

        // Opening ALBW's native menu or showing the lower screen hides shared cutscene skip status.
        liveShared.Menu.Open = true;
        Require(!cutsceneProvider.QueryStatus(cutsceneProvider.UserData).Active,
                "Shared CutsceneSkip status is suppressed while ALBW native menu is open");
        liveShared.Menu.Open = false;
        liveShared.Menu.LowerScreenShown = true;
        Require(!cutsceneProvider.QueryStatus(cutsceneProvider.UserData).Active,
                "Shared CutsceneSkip status is suppressed while lower screen is shown");
        liveShared.Menu.LowerScreenShown = false;

        // Pressing A does NOT accidentally skip; AlbwMenuHandleInput suppresses duplicate SubtitleStrip
        // and leaves (+) unswallowed so the shared CutsceneSkipController consumes it cleanly.
        StarboardCtr::TitleOverlayInput skipIn{};
        skipIn.Seconds = 20.0;
        skipIn.Pressed = B::A;
        skipIn.Held = B::A;
        const auto aRes = AlbwMenuHandleInput(liveShared, skipIn);
        Require(aRes.SuppressSubtitleStrip && !liveShared.Action.Pending,
                "Pressing A while CutsceneSkipWaiting suppresses SubtitleStrip and does not skip");

        StarboardCtr::CutsceneSkipController skipController{};
        StarboardCtr::CutsceneSkipFrameInput ctrlIn{};
        ctrlIn.Seconds = 20.0;
        ctrlIn.PlusHeld = false;
        const auto idleRes0 = skipController.Step(cutsceneProvider, ctrlIn);
        ctrlIn.Seconds = 20.06;
        const auto idleRes1 = skipController.Step(cutsceneProvider, ctrlIn);
        Require(!idleRes0.Visible && !idleRes1.Visible && idleRes1.ConsumePlus &&
                    !idleRes1.TriggeredThisFrame && !liveShared.Action.Pending,
                "HiddenUntilPressed keeps cutscene skip pill invisible while idle until (+) is pressed");

        skipIn.Seconds = 20.1;
        skipIn.Pressed = B::Plus;
        skipIn.Held = B::Plus;
        const auto plusOverlayRes = AlbwMenuHandleInput(liveShared, skipIn);
        Require((plusOverlayRes.SwallowButtons & B::Plus) == 0U && plusOverlayRes.SuppressSubtitleStrip &&
                    !liveShared.Menu.Open && !liveShared.Action.Pending,
                "AlbwMenuHandleInput leaves (+) for shared CutsceneSkipController without opening pause menu");

        // Pressing (+) reveals the pill immediately with Zelda Gold accent, without skipping on a tap.
        ctrlIn.Seconds = 20.1;
        ctrlIn.PlusHeld = true;
        const auto holdStartRes = skipController.Step(cutsceneProvider, ctrlIn);
        Require(holdStartRes.Visible && holdStartRes.ConsumePlus &&
                    holdStartRes.Mode == StarboardCtr::CutsceneSkipTriggerMode::HoldPlus &&
                    holdStartRes.AccentRgba32 == StarboardCtr::kCutsceneSkipAccentGold &&
                    holdStartRes.HoldProgress > 0.0F && holdStartRes.HoldProgress < 1.0F &&
                    !holdStartRes.TriggeredThisFrame && !liveShared.Action.Pending,
                "Pressing (+) reveals HoldPlus pill immediately with Zelda Gold accent without instant tap skip");

        // Continuing to hold (+) across HoldDurationSec (0.55s) completes the ring and triggers skip.
        StarboardCtr::CutsceneSkipFrameState ctrlRes{};
        for (int step = 1; step <= 7; ++step) {
            ctrlIn.Seconds = 20.1 + 0.09 * static_cast<double>(step);
            ctrlIn.PlusHeld = true;
            ctrlRes = skipController.Step(cutsceneProvider, ctrlIn);
            if (ctrlRes.TriggeredThisFrame) {
                break;
            }
        }
        Require(ctrlRes.Visible && ctrlRes.ConsumePlus && ctrlRes.TriggeredThisFrame &&
                    ctrlRes.TriggerAcceptedThisFrame && ctrlRes.Skipping &&
                    ctrlRes.AccentRgba32 == StarboardCtr::kCutsceneSkipAccentGold &&
                    liveShared.Action.Pending &&
                    liveShared.Action.Kind == AlbwMenuActionKind::ConfirmCutsceneSkip,
                "Shared CutsceneSkipController queues ConfirmCutsceneSkip after holding (+) and consumes (+)");
        Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, kst, kinstaGame.Mem, &knext) &&
                    knext == kb.SkipBtnChangeStatePc &&
                    kregs[0] == kSkipBtn + AlbwRuntimeHooks::kSkipBtnStateMgrOffset &&
                    kregs[1] == AlbwRuntimeHooks::kSkipBtnOutState,
                "ConfirmCutsceneSkip invokes StateMgr<Cm_SkipB>::changeState(3=BtnOut)");
        Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, kst, kinstaGame.Mem, &knext) &&
                    knext == kb.PauseMenuCalcOrigPc,
                "ConfirmCutsceneSkip resume returns cleanly to PauseMenu::calc");
        // Verify USA & JPN SkipBtnChangeStatePc addresses are non-zero and distinct.
        Require(AlbwRuntimeHooks::kKnownBuilds[1].SkipBtnChangeStatePc == 0x0066F2B8U &&
                    AlbwRuntimeHooks::kKnownBuilds[2].SkipBtnChangeStatePc == 0x00670FF0U,
                "USA and JPN SkipBtnChangeStatePc addresses match verified disassembly");

        // 7. Native Hyrule/Lorule Map Peek (Gm_MapSwitch):
        //    Restore PlayerValid + overworld World = 0 + Gm_MapSwitch->mButton (+0x14)->mFlags (+0x16) bit 6 (0x40).
        constexpr uint32_t kMapSwitch = 0x0A290000U;
        constexpr uint32_t kMapSwitchBtn = 0x0A291000U;
        kinstaGame.Mem.MapRange(kMapSwitch, 0x100U);
        kinstaGame.Mem.MapRange(kMapSwitchBtn, 0x100U);
        kinstaGame.Mem.PutU8(kSkipBtn + AlbwRuntimeHooks::kSkipBtnStateCurOffset, 0U);
        kinstaGame.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataMaxHpOffset, 24U);
        kinstaGame.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataHpOffset, 24U);
        kinstaGame.Mem.PutU8(kMain + AlbwRuntimeHooks::kMainSystemStepCurOffset,
                             AlbwRuntimeHooks::kMainSystemStepMap);
        kinstaGame.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
        kinstaGame.Mem.PutU32(kFMap + AlbwRuntimeHooks::kFieldMapSwitchOffset, kMapSwitch);
        kinstaGame.Mem.PutU32(kMapSwitch + AlbwRuntimeHooks::kFieldMapSwitchBtnPtrOffset, kMapSwitchBtn);
        // Before Lorule unlock (button flag bit 6 clear): MapSwitchAvailable must stay false even when
        // the pointer's high 16 bits contain 0x0040!
        kinstaGame.Mem.PutU16(kMapSwitchBtn + AlbwRuntimeHooks::kFieldMapSwitchFlagsOffset, 0U);
        kh.Update(kinstaGame.Mem, kcfg);
        (void)ktransport.PullGuestToHost(liveShared);
        Require(!liveShared.Snapshot.MapSwitchAvailable && !liveShared.Snapshot.MapSwitchPeeking,
                "ReadUiNavigationState keeps MapSwitchAvailable false until switch button +0x16 bit 6 is set");
        kinstaGame.Mem.PutU16(kMapSwitchBtn + AlbwRuntimeHooks::kFieldMapSwitchFlagsOffset,
                              AlbwRuntimeHooks::kFieldMapSwitchEnabledBit);
        kinstaGame.Mem.PutU8(kFMap + AlbwRuntimeHooks::kFieldMapSwitchPeekingOffset, 1U);
        kh.Update(kinstaGame.Mem, kcfg);
        (void)ktransport.PullGuestToHost(liveShared);
        Require(liveShared.Snapshot.MapSwitchAvailable && liveShared.Snapshot.MapSwitchPeeking,
                "ReadUiNavigationState reads MapSwitchAvailable and MapSwitchPeeking from FieldMap");

        // Open Full Map and hold Shield (guest R) -> continuous pass-through touch at (250, 184).
        liveShared.Menu.Open = true;
        liveShared.Menu.Tab = AlbwMenuTab::Map;
        StarboardCtr::TitleOverlayInput peekIn{};
        peekIn.Seconds = 21.0;
        peekIn.LowerHudPresent = true;
        peekIn.GuestPadValid = true;
        peekIn.GlyphForGuestR = B::ZR;
        peekIn.Held = B::ZR;
        peekIn.GuestHeld = B::R;
        const auto peekHold = AlbwMenuHandleInput(liveShared, peekIn);
        Require(peekHold.GuestTouch && peekHold.GuestTouchX == kAlbwMapSwitchX &&
                    peekHold.GuestTouchY == kAlbwMapSwitchY,
                "Holding Shield button on overworld Full Map passes continuous touch to Gm_MapSwitch (250, 184)");
        peekIn.Seconds = 21.05;
        peekIn.Held = 0U;
        peekIn.GuestHeld = 0U;
        const auto peekRelease = AlbwMenuHandleInput(liveShared, peekIn);
        Require(!peekRelease.GuestTouch,
                "Releasing Shield button stops Gm_MapSwitch touch immediately");

        // 8. Title / File Select (UiMgr->MainSystem == nullptr) marks PlayerValid false
        //    so Title and File Select always hold 1.067x framing and mode=title_or_files.
        kinstaGame.Mem.PutU32(kUi + AlbwRuntimeHooks::kUiMgrMainSystemOffset, 0U);
        kh.Update(kinstaGame.Mem, kcfg);
        (void)ktransport.PullGuestToHost(liveShared);
        Require(!liveShared.Snapshot.PlayerValid,
                "Null MainSystem (TaskFileSelect) clears PlayerValid for Title/File Select framing");
        kinstaGame.Mem.PutU32(kUi + AlbwRuntimeHooks::kUiMgrMainSystemOffset, kMain);
        kh.Update(kinstaGame.Mem, kcfg);
        (void)ktransport.PullGuestToHost(liveShared);
        Require(liveShared.Snapshot.PlayerValid,
                "Valid MainSystem restores PlayerValid in TaskMainGame");

        // 9. Fast Travel cancel smooth WarpSlideX 30 -> 0 tracking, 1-frame blackout hold,
        //    and Pause Menu SuppressLowerHud protrusion guard.
        {
            AlbwMenuShared ft{};
            ft.Snapshot.PlayerValid = true;
            ft.Snapshot.World = 0;
            ft.Snapshot.Inventory[AlbwInv::kBell] = 1U;
            ft.Snapshot.CanFastTravel = true;
            ft.Menu.Open = true;
            ft.Menu.Tab = AlbwMenuTab::Map;
            ft.Menu.WarpOpenedFromMap = true;
            ft.Menu.WarpWasActive = true;
            ft.Menu.WarpSawInteractive = true;
            ft.Menu.WarpSlideX = static_cast<float>(kAlbwWarpMapScrollLeft);
            ft.Snapshot.WarpActive = true;
            ft.Snapshot.WarpMapState = 1U;
            StarboardCtr::TitleOverlayInput fti{};
            fti.Seconds = 50.0;
            fti.LowerHudPresent = true;
            fti.LowerMarkCount = 1U;
            fti.LowerMarks[0] = {kAlbwProbeMapPicture, 47.0F, -24.0F, 47.0F + kAlbwMapPictureSize,
                                 -24.0F + kAlbwMapPictureSize};
            (void)AlbwMenuHandleInput(ft, fti);
            // Cancel Fast Travel: WarpActive drops while map starts sliding back at CentreX=165 (slideX=20)
            ft.Snapshot.WarpActive = false;
            ft.Snapshot.WarpMapState = 0U;
            fti.Seconds = 50.016;
            // 1-frame blackout (LowerMarkCount == 0): must hold picture and keep WarpSlideX at 30!
            fti.LowerMarkCount = 0U;
            (void)AlbwMenuHandleInput(ft, fti);
            Require(ft.Menu.Open &&
                        AlbwLowerPictureMode(ft) == StarboardCtr::TitleOverlayLowerPicture::Held &&
                        ApproxEqual(ft.Menu.WarpSlideX, 30.0F, 0.01F),
                    "Fast Travel cancel holds lower picture and WarpSlideX across 1-frame MapView drop");
            // Next frame: MapView returns mid-slide at Left=37 (measured=20, velocity=-10 -> leads 1 frame to 10)
            fti.Seconds = 50.033;
            fti.LowerMarkCount = 1U;
            fti.LowerMarks[0] = {kAlbwProbeMapPicture, 37.0F, -24.0F, 37.0F + kAlbwMapPictureSize,
                                 -24.0F + kAlbwMapPictureSize};
            (void)AlbwMenuHandleInput(ft, fti);
            Require(ApproxEqual(ft.Menu.WarpSlideX, 10.0F, 0.05F),
                    "Fast Travel cancel leads 1-frame-old LowerMarks by velocity instead of lagging or snapping");
            // Settled back at Left=17 (CentreX=145, offset=0)
            fti.Seconds = 50.05;
            fti.LowerMarks[0] = {kAlbwProbeMapPicture, 17.0F, -24.0F, 17.0F + kAlbwMapPictureSize,
                                 -24.0F + kAlbwMapPictureSize};
            (void)AlbwMenuHandleInput(ft, fti);
            Require(ApproxEqual(ft.Menu.WarpSlideX, 0.0F, 0.01F),
                    "Fast Travel cancel settles WarpSlideX cleanly to 0 once scroll returns");
            // 9b. 24-frame smoothstep opening slide (0 -> 30): velocity lead tracks next-frame truth within 0.35 px.
            {
                AlbwMenuShared ss{};
                ss.Snapshot.PlayerValid = true;
                ss.Snapshot.World = 0;
                ss.Snapshot.Inventory[AlbwInv::kBell] = 1U;
                ss.Snapshot.CanFastTravel = true;
                ss.Snapshot.WarpActive = true;
                ss.Snapshot.WarpMapState = 0U;
                ss.Menu.Open = true;
                ss.Menu.Tab = AlbwMenuTab::Map;
                ss.Menu.WarpOpenedFromMap = true;
                ss.Menu.WarpWasActive = true;
                StarboardCtr::TitleOverlayInput ssi{};
                ssi.LowerHudPresent = true;
                ssi.LowerMarkCount = 1U;
                auto smoothstep = [](int k) noexcept -> float {
                    const float t = std::clamp(static_cast<float>(k) / 24.0F, 0.0F, 1.0F);
                    return 30.0F * t * t * (3.0F - 2.0F * t);
                };
                float maxErr = 0.0F;
                for (int k = 0; k < 24; ++k) {
                    const float prevPos = smoothstep(k);
                    const float nextTruth = smoothstep(k + 1);
                    ssi.Seconds = 60.0 + static_cast<double>(k) * (1.0 / 60.0);
                    const float left = 17.0F + prevPos;
                    ssi.LowerMarks[0] = {kAlbwProbeMapPicture, left, -24.0F, left + kAlbwMapPictureSize,
                                         -24.0F + kAlbwMapPictureSize};
                    (void)AlbwMenuHandleInput(ss, ssi);
                    maxErr = std::max(maxErr, std::fabs(ss.Menu.WarpSlideX - nextTruth));
                }
                Require(maxErr < 0.35F,
                        "Fast Travel opening slide velocity lead tracks 24-frame smoothstep within 0.35 lower px");
                // Landing flicker guard: once flight is confirmed and top UI closes, dropping WarpActive
                // before the next HandleInput must NEVER flash the normal Map menu for 1 frame.
                ss.Menu.WarpSawInteractive = true;
                ss.Menu.WarpConfirmedLatched = true;
                ss.Menu.WarpTopUiTailFrames = 0U;
                ss.Snapshot.WarpTopUiActive = false;
                ss.Snapshot.WarpActive = false;
                ss.Menu.WarpPending = false;
                Require(AlbwWarpDialogHidden(ss) && !AlbwOverlayVisible(ss),
                        "Confirmed Fast Travel stays hidden on the landing frame before HandleInput runs");
            }
            // Full Map & Fast Travel hide gameplay HUD (zero HUD ghosting behind side wings)
            // without suppressing lower-HUD detection, and keep Pin Edit PopupTransform active
            // even while lower-HUD compose is paused.
            {
                const auto prof = StarboardTitle::SelectProfile(std::nullopt);
                Require(!prof.PopupTransform.ActiveOnlyDuringCompose,
                        "Pin Edit PopupTransform remains enabled when Full Map pauses lower-HUD compose via HideHud");
                AlbwMenuShared fm{};
                fm.Snapshot.PlayerValid = true;
                fm.Snapshot.World = 0;
                fm.Menu.Open = true;
                fm.Menu.Tab = AlbwMenuTab::Map;
                StarboardCtr::TitleOverlayInput fmi{};
                fmi.Seconds = 50.0;
                fmi.LowerHudPresent = true;
                const auto mapRes = AlbwMenuHandleInput(fm, fmi);
                Require(!mapRes.SuppressLowerHud && mapRes.HideHud,
                        "Full Map sets HideHud without SuppressLowerHud so gameplay HUD never ghosts behind side wings");
                fm.Snapshot.WarpActive = true;
                fm.Snapshot.WarpMapState = 1U;
                fmi.Seconds = 50.05;
                const auto warpRes = AlbwMenuHandleInput(fm, fmi);
                Require(!warpRes.SuppressLowerHud && warpRes.HideHud,
                        "Fast Travel keeps HideHud set while selecting a Weather Vane");
                fm.Menu.WarpConfirmedLatched = true;
                fm.Snapshot.WarpTopUiActive = false;
                fm.Menu.WarpTopUiTailFrames = 0U;
                fmi.Seconds = 50.1;
                const auto flightRes = AlbwMenuHandleInput(fm, fmi);
                Require(!flightRes.HideHud,
                        "Confirmed Fast Travel flight releases HideHud once the map overlay hides");
            }
            // Switch to Pause Menu (Items): HideHud hides protruding Y/X/Rupees & upper Rupees
            // without suppressing lower-HUD matching (so AutoModal dark rim never opens).
            ft.Menu.Tab = AlbwMenuTab::Items;
            fti.Seconds = 50.1;
            const auto pauseRes = AlbwMenuHandleInput(ft, fti);
            Require(!pauseRes.SuppressLowerHud && pauseRes.HideHud,
                    "Pause Menu uses HideHud instead of SuppressLowerHud so AutoModal and upper Rupees stay off");
        }

        // 10. DungeonMap->mIcons[0] Link position centres the circular dungeon minimap dead on Link.
        {
            constexpr uint32_t kDngMap = 0x0A2A0000U;
            constexpr uint32_t kDngBuf = 0x0A2A1000U;
            constexpr uint32_t kLinkIcon = 0x0A2A2000U;
            kinstaGame.Mem.MapRange(kDngMap, 0x500U);
            kinstaGame.Mem.MapRange(kDngBuf, 0x100U);
            kinstaGame.Mem.MapRange(kLinkIcon, 0x100U);
            kinstaGame.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset,
                                 static_cast<uint8_t>(kAlbwFirstDungeonWorld));
            kinstaGame.Mem.PutU32(kMain + 0x150U, kDngMap);
            kinstaGame.Mem.PutU32(kDngMap, kb.DungeonMapVtable);
            kinstaGame.Mem.PutU8(kDngMap + AlbwRuntimeHooks::kDungeonMapActiveOffset, 1U);
            kinstaGame.Mem.PutU32(kDngMap + AlbwRuntimeHooks::kDungeonMapWidgetFlagsOffset, 0U);
            kinstaGame.Mem.PutS32(kDngMap + AlbwRuntimeHooks::kDungeonMapIconsCountOffset, 4);
            kinstaGame.Mem.PutU32(kDngMap + AlbwRuntimeHooks::kDungeonMapIconsBufferOffset, kDngBuf);
            kinstaGame.Mem.PutU32(kDngBuf, kLinkIcon);
            kinstaGame.Mem.PutU32(kLinkIcon, kb.DungeonMapVtable + AlbwRuntimeHooks::kDungeonIconVtableDelta);
            kinstaGame.Mem.PutU8(kLinkIcon + AlbwRuntimeHooks::kDungeonIconTypeOffset, 0U);
            kinstaGame.Mem.PutU8(kLinkIcon + AlbwRuntimeHooks::kUiWidgetCurStateOffset, 3U);
            kinstaGame.Mem.PutU8(kLinkIcon + AlbwRuntimeHooks::kUiWidgetNextStateOffset, 3U);
            kinstaGame.Mem.PutU32(kLinkIcon + AlbwRuntimeHooks::kDungeonMapWidgetFlagsOffset, 0x02U);
            // mapX = -40, mapZ = +60, originX = 0, originY = 11, scale = 0.5625
            // -> screenX = 160 + (-40*0.5625) = 137.5, screenY = 120 - (11 - 60*0.5625) = 142.75
            kinstaGame.Mem.PutF32(kLinkIcon + AlbwRuntimeHooks::kDungeonIconMapXOffset, -40.0F);
            kinstaGame.Mem.PutF32(kLinkIcon + AlbwRuntimeHooks::kDungeonIconMapZOffset, 60.0F);
            kinstaGame.Mem.PutF32(kLinkIcon + AlbwRuntimeHooks::kDungeonIconOriginXOffset, 0.0F);
            kinstaGame.Mem.PutF32(kLinkIcon + AlbwRuntimeHooks::kDungeonIconOriginYOffset, 11.0F);
            kinstaGame.Mem.PutF32(kLinkIcon + AlbwRuntimeHooks::kDungeonIconScaleOffset, 0.5625F);
            kh.Update(kinstaGame.Mem, kcfg);
            (void)ktransport.PullGuestToHost(liveShared);
            Require(liveShared.Snapshot.DungeonPlayerValid &&
                        ApproxEqual(liveShared.Snapshot.DungeonPlayerX, 137.5F, 0.05F) &&
                        ApproxEqual(liveShared.Snapshot.DungeonPlayerY, 142.75F, 0.05F),
                    "ReadUiNavigationState extracts exact Link lower-screen coords from DungeonMap->mIcons[0]");
            const auto dSrc = AlbwMinimapSourceForSnapshot(liveShared.Menu, liveShared.Snapshot, 42.0F);
            const float expectedDungeonSpan =
                static_cast<float>(kAlbwDungeonRoomMapRight - kAlbwDungeonRoomMapLeft) * 0.82F;
            Require(ApproxEqual(0.5F * (dSrc.Left + dSrc.Right), 137.5F, 0.05F) &&
                        ApproxEqual(0.5F * (dSrc.Top + dSrc.Bottom), 142.75F, 0.05F) &&
                        ApproxEqual(dSrc.Right - dSrc.Left, expectedDungeonSpan, 0.05F) &&
                        ApproxEqual(dSrc.Bottom - dSrc.Top, expectedDungeonSpan, 0.05F),
                    "Dungeon circular minimap uses zoomed-out ~82% floor span centred dead on Link");
            // Extreme dungeon corner softly clamps overhang to <= 25% of span
            // so the circle avoids excessive empty void while keeping Link inside.
            AlbwGuestSnapshot cornerSnap = liveShared.Snapshot;
            cornerSnap.DungeonPlayerX = 80.0F;
            cornerSnap.DungeonPlayerY = 192.0F;
            const auto dCorner = AlbwMinimapSourceForSnapshot(liveShared.Menu, cornerSnap, 42.0F);
            Require(ApproxEqual(dCorner.Right - dCorner.Left, expectedDungeonSpan, 0.05F) &&
                        dCorner.Left >= static_cast<float>(kAlbwDungeonRoomMapLeft) - expectedDungeonSpan * 0.25F - 0.05F &&
                        dCorner.Bottom <= static_cast<float>(kAlbwDungeonRoomMapBottom) + expectedDungeonSpan * 0.25F + 0.05F &&
                        dCorner.Left < cornerSnap.DungeonPlayerX && dCorner.Bottom > cornerSnap.DungeonPlayerY,
                    "Dungeon minimap softly clamps extreme-corner overhang while keeping Link visible");
            kinstaGame.Mem.PutU32(kMain + 0x150U, 0U);
            kinstaGame.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
        }

        // 11. Authentic ALBW Pause Menu world freeze + 40% BGM ducking across all 5 regions:
        //     GameMgr::setPause(1) + SoundMgr::enterItemMenu on open, reverse on close,
        //     same-frame unpause+unduck before OpenQuitConfirm, and savestate restore reconciliation.
        {
            for (const auto& build : AlbwRuntimeHooks::kKnownBuilds) {
                Require(build.GameMgrStaticPtr != 0U && build.SoundMgrStaticPtr != 0U &&
                            build.GameMgrSetPausePc != 0U && build.SoundMgrEnterItemMenuPc != 0U &&
                            build.SoundMgrExitItemMenuPc != 0U,
                        "All 5 regions populate GameMgr/SoundMgr world-pause + BGM-ducking addresses");
            }
            constexpr uint32_t kGameMgr = 0x0A2B0000U;
            constexpr uint32_t kSoundMgr = 0x0A2B1000U;
            kinstaGame.Mem.MapRange(kGameMgr, 0x100U);
            kinstaGame.Mem.MapRange(kSoundMgr, 0x100U);
            kinstaGame.Mem.PutU32(kb.GameMgrStaticPtr, kGameMgr);
            kinstaGame.Mem.PutU32(kb.SoundMgrStaticPtr, kSoundMgr);
            kinstaGame.Mem.PutU8(kGameMgr + AlbwRuntimeHooks::kGameMgrTaskKindOffset, 0U);
            kinstaGame.Mem.PutU8(kGameMgr + AlbwRuntimeHooks::kGameMgrPausedOffset, 0U);
            kinstaGame.Mem.PutU8(kSoundMgr + AlbwRuntimeHooks::kSoundMgrMenuDuckedOffset, 0U);
            kinstaGame.Mem.PutU8(kPause + AlbwRuntimeHooks::kPauseMenuOpenAOffset, 0U);
            kinstaGame.Mem.PutU8(kPause + AlbwRuntimeHooks::kPauseMenuOpenBOffset, 0U);

            // Enter native world pause -> SoundMgr::enterItemMenu -> GameMgr::setPause(1) -> orig PauseMenu::calc.
            liveShared.Action = {};
            liveShared.WantWorldPause = true;
            ktransport.PublishHostMenu(liveShared);
            kregs[0] = kPause;
            kregs[13] = 0x0FFFF000U;
            kregs[14] = 0x0012E900U;
            Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, kst, kinstaGame.Mem, &knext) &&
                        knext == kb.SoundMgrEnterItemMenuPc && kregs[0] == kSoundMgr,
                    "Opening Pause Menu invokes SoundMgr::enterItemMenu for 40% BGM ducking");
            Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, kst, kinstaGame.Mem, &knext) &&
                        knext == kb.GameMgrSetPausePc && kregs[0] == kGameMgr && kregs[1] == 1U,
                    "Pause Menu chains GameMgr::setPause(1) on the exact same frame");
            Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, kst, kinstaGame.Mem, &knext) &&
                        knext == kb.PauseMenuCalcOrigPc,
                    "Pause Menu enter chain resumes cleanly into PauseMenu::calc");

            // OpenQuitConfirm while paused -> same-frame GameMgr::setPause(0) -> SoundMgr::exitItemMenu -> canTogglePause.
            liveShared.WantWorldPause = false;
            ktransport.PublishHostMenu(liveShared);
            (void)ktransport.PushAction({true, AlbwMenuActionKind::OpenQuitConfirm, 0.0F, 0.0F, 0U});
            kregs[0] = kPause;
            Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, kst, kinstaGame.Mem, &knext) &&
                        knext == kb.GameMgrSetPausePc && kregs[0] == kGameMgr && kregs[1] == 0U,
                    "Return to Title from paused System menu unpauses GameMgr on the same frame");
            Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, kst, kinstaGame.Mem, &knext) &&
                        knext == kb.SoundMgrExitItemMenuPc && kregs[0] == kSoundMgr,
                    "Return to Title unducks SoundMgr before entering PauseMenu caution");
            Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, kst, kinstaGame.Mem, &knext) &&
                        knext == kb.PauseMenuCanTogglePc && kregs[0] == kPause,
                    "Return to Title chains seamlessly into PauseMenu::canTogglePause");
            kregs[0] = 0U; // cancel branch cleanly back to PauseMenu::calc
            Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, kst, kinstaGame.Mem, &knext) &&
                        knext == kb.PauseMenuCalcOrigPc,
                    "Return to Title prep resumes cleanly into PauseMenu::calc");

            // Savestate restore captured while paused (GameMgr+0x22=1, SoundMgr+0x7A=1) reconciles cleanly.
            kinstaGame.Mem.PutU8(kGameMgr + AlbwRuntimeHooks::kGameMgrPausedOffset, 1U);
            kinstaGame.Mem.PutU8(kSoundMgr + AlbwRuntimeHooks::kSoundMgrMenuDuckedOffset, 1U);
            kh.NoteStateRestored();
            (void)ktransport.PullGuestToHost(liveShared);
            kh.Update(kinstaGame.Mem, kcfg);
            liveShared.WantWorldPause = false;
            liveShared.Action = {};
            ktransport.PublishHostMenu(liveShared);
            kregs[0] = kPause;
            Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, kst, kinstaGame.Mem, &knext) &&
                        knext == kb.GameMgrSetPausePc && kregs[0] == kGameMgr && kregs[1] == 0U,
                    "Restoring a savestate taken while paused reconciles GameMgr::setPause(0)");
            Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, kst, kinstaGame.Mem, &knext) &&
                        knext == kb.SoundMgrExitItemMenuPc && kregs[0] == kSoundMgr,
                    "Savestate restore reconciliation chains SoundMgr::exitItemMenu()");
            Require(kh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, kst, kinstaGame.Mem, &knext) &&
                        knext == kb.PauseMenuCalcOrigPc,
                    "Savestate restore reconciliation resumes cleanly into PauseMenu::calc");
        }

        // 8. CullMgr synchronous camera-cut stale-entry clear (all 5 regions):
        //    When RenderCamMgr::calc takes Path 2 Pre-Cull with r8 == 0 (camera cut /
        //    teleport), clear ONLY entry[i].culled (+0x35) in buf[curIdx].wholeModelBuf
        //    while preserving valid (+0x34), unregistered (+0x36), ready (+0x7C), and
        //    buf[1 - curIdx], even when widescreen frustum widening is disabled.
        {
            for (const auto& b : AlbwRuntimeHooks::kKnownBuilds) {
                Require(b.CullMgrStaticPtr != 0U && b.CullMgrVtable != 0U,
                        "Every known ALBW region provides verified g_CullMgr pointer and vtable");
            }
            SyntheticAlbw cg(0U);
            const auto& cb = AlbwRuntimeHooks::kKnownBuilds[0];
            constexpr uint32_t kCullMgr = 0x0A300000U;
            constexpr uint32_t kCam = 0x0A320000U;
            constexpr uint32_t kRcm = 0x0A330000U;
            cg.Mem.MapRange(kCullMgr, 0xC000U);
            cg.Mem.MapRange(kCam, 0x1000U);
            cg.Mem.MapRange(kRcm, 0x4000U);
            cg.Mem.PutU32(cb.CullMgrStaticPtr, kCullMgr);
            cg.Mem.PutU32(kCullMgr, cb.CullMgrVtable);
            cg.Mem.PutU8(kCullMgr + AlbwRuntimeHooks::kCullMgrCurIdxOffset, 1U);

            const auto setupBuf = [&](uint32_t idx, uint8_t culledVal) {
                const uint32_t wb = kCullMgr + AlbwRuntimeHooks::kCullMgrWholeBufOffset +
                                    idx * AlbwRuntimeHooks::kCullMgrBufStride;
                const uint32_t entries = wb + 0x8CU;
                cg.Mem.PutU8(wb + 0x7CU, 1U); // ready
                cg.Mem.PutU32(wb + AlbwRuntimeHooks::kCullWholeBufCountOffset, 3U);
                cg.Mem.PutU32(wb + AlbwRuntimeHooks::kCullWholeBufEntriesPtrOffset, entries);
                for (uint32_t i = 0U; i < 3U; ++i) {
                    const uint32_t e = entries + i * AlbwRuntimeHooks::kCullWholeEntryStride;
                    cg.Mem.PutU8(e + 0x34U, 1U);        // valid
                    cg.Mem.PutU8(e + 0x35U, culledVal); // culled
                    cg.Mem.PutU8(e + 0x36U, 0U);        // unregistered
                }
            };
            setupBuf(0U, 1U); // back buffer (async worker): must stay untouched
            setupBuf(1U, 1U); // front buffer (curIdx == 1): cleared on Path 2 r8 == 0

            AlbwRuntimeHooks ch;
            AlbwRuntimeConfig ccfg{};
            ccfg.WidescreenFrustumEnabled = false; // vanilla bug still fixed when 4:3/5:3
            ch.Update(cg.Mem, ccfg);

            StarboardCtr::TitleCheatGuestState cst{};
            std::array<uint32_t, 16> cregs{};
            cst.r = cregs.data();
            uint32_t cnext = 0U;
            const uint32_t buf0Entries = kCullMgr + AlbwRuntimeHooks::kCullMgrWholeBufOffset + 0x8CU;
            const uint32_t buf1Entries = kCullMgr + AlbwRuntimeHooks::kCullMgrWholeBufOffset +
                                         AlbwRuntimeHooks::kCullMgrBufStride + 0x8CU;

            // Path 1 Pre-Cull with r8 == 0 must NOT clear CullMgr (r8 is a camera pointer on Path 1).
            cregs[0] = kCam;
            cregs[1] = 0U;
            cregs[8] = 0U;
            cregs[9] = kRcm;
            cregs[14] = cb.FrustumPath1PreLr;
            Require(ch.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, cst, cg.Mem, &cnext) &&
                        cnext == cb.RenderCameraStereoGetCameraOrigPc &&
                        cg.Mem.GetU8(buf1Entries + 0x35U) == 1U &&
                        ch.GetStats().CullCutClears == 0U,
                    "Path 1 Pre-Cull does not touch CullMgr even when r8 == 0");

            // Path 2 Pre-Cull with r8 == 1 (continuous camera) must NOT clear CullMgr.
            cregs[8] = 1U;
            cregs[14] = cb.FrustumPath2PreLr;
            Require(ch.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, cst, cg.Mem, &cnext) &&
                        cg.Mem.GetU8(buf1Entries + 0x35U) == 1U &&
                        ch.GetStats().CullCutClears == 0U,
                    "Path 2 Pre-Cull leaves CullMgr intact on continuous frames (r8 == 1)");

            // Path 2 Pre-Cull with r8 == 0 (camera cut) clears only culled (+0x35) in buf[1].
            cregs[8] = 0U;
            cregs[14] = cb.FrustumPath2PreLr;
            Require(ch.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, cst, cg.Mem, &cnext) &&
                        cnext == cb.RenderCameraStereoGetCameraOrigPc &&
                        ch.GetStats().CullCutClears == 1U,
                    "Path 2 Pre-Cull clears stale wholeModelBuf culled flags on camera cut (r8 == 0)");
            for (uint32_t i = 0U; i < 3U; ++i) {
                const uint32_t e1 = buf1Entries + i * AlbwRuntimeHooks::kCullWholeEntryStride;
                const uint32_t e0 = buf0Entries + i * AlbwRuntimeHooks::kCullWholeEntryStride;
                Require(cg.Mem.GetU8(e1 + 0x35U) == 0U && cg.Mem.GetU8(e1 + 0x34U) == 1U &&
                            cg.Mem.GetU8(e1 + 0x36U) == 0U,
                        "buf[curIdx] entry clears culled while preserving valid and unregistered");
                Require(cg.Mem.GetU8(e0 + 0x35U) == 1U,
                        "buf[1 - curIdx] async back-buffer stays untouched");
            }
            const uint32_t buf1ReadyAddr = kCullMgr + AlbwRuntimeHooks::kCullMgrWholeBufOffset +
                                           AlbwRuntimeHooks::kCullMgrBufStride + 0x7CU;
            Require(cg.Mem.GetU8(buf1ReadyAddr) == 1U,
                    "wholeModelBuf.ready (+0x7C) stays intact after camera-cut clear");

            // 8b. CullMgr async-resume stale back-buffer guard (c4 f482 fix):
            //     After a border pan / camera cut (useAsync == 0, curIdx == 0,
            //     curStamp > otherStamp), if buf[1 - curIdx] still holds an
            //     unprocessed pending job (ready=0, pending=1) with a stale
            //     pre-crossing frustum, Path 2 Pre-Cull with r8 == 1 must cancel
            //     pending and mark ready=1 before CullMgr::beginFrame flips
            //     mUseAsync back to 1 (even with widescreen frustum disabled).
            const uint32_t sub0 = kCullMgr + AlbwRuntimeHooks::kCullMgrSubBufOffset;
            const uint32_t sub1 = sub0 + AlbwRuntimeHooks::kCullMgrBufStride;
            const uint32_t whole1 = kCullMgr + AlbwRuntimeHooks::kCullMgrWholeBufOffset +
                                    AlbwRuntimeHooks::kCullMgrBufStride;
            cg.Mem.PutU8(kCullMgr + AlbwRuntimeHooks::kCullMgrCurIdxOffset, 0U);
            cg.Mem.PutU8(kCullMgr + AlbwRuntimeHooks::kCullMgrUseAsyncOffset, 0U);
            cg.Mem.PutU32(sub0 + AlbwRuntimeHooks::kCullBufFrameStampOffset, 118641U);
            cg.Mem.PutU32(sub1 + AlbwRuntimeHooks::kCullBufFrameStampOffset, 118605U);
            cg.Mem.PutU8(sub1 + AlbwRuntimeHooks::kCullBufReadyOffset, 0U);
            cg.Mem.PutU8(sub1 + AlbwRuntimeHooks::kCullBufPendingOffset, 1U);
            cg.Mem.PutU8(whole1 + AlbwRuntimeHooks::kCullBufReadyOffset, 0U);
            cg.Mem.PutU8(whole1 + AlbwRuntimeHooks::kCullBufPendingOffset, 1U);

            cregs[8] = 1U;
            cregs[14] = cb.FrustumPath2PreLr;
            Require(ch.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, cst, cg.Mem, &cnext) &&
                        cnext == cb.RenderCameraStereoGetCameraOrigPc &&
                        ch.GetStats().CullAsyncResumeClears == 1U,
                    "Path 2 Pre-Cull r8==1 clears stale pending async back-buffer when resuming from useAsync==0");
            Require(cg.Mem.GetU8(sub1 + AlbwRuntimeHooks::kCullBufPendingOffset) == 0U &&
                        cg.Mem.GetU8(sub1 + AlbwRuntimeHooks::kCullBufReadyOffset) == 1U &&
                        cg.Mem.GetU8(whole1 + AlbwRuntimeHooks::kCullBufPendingOffset) == 0U &&
                        cg.Mem.GetU8(whole1 + AlbwRuntimeHooks::kCullBufReadyOffset) == 1U,
                    "Stale async back-buffer clears pending=0 and sets ready=1 for both subMeshBuf and wholeModelBuf");

            // No-op guards: steady-state async (useAsync==1), non-stale stamp
            // (curStamp <= otherStamp), and already-ready buffers stay untouched.
            cg.Mem.PutU8(sub1 + AlbwRuntimeHooks::kCullBufReadyOffset, 0U);
            cg.Mem.PutU8(sub1 + AlbwRuntimeHooks::kCullBufPendingOffset, 1U);
            cg.Mem.PutU8(kCullMgr + AlbwRuntimeHooks::kCullMgrUseAsyncOffset, 1U);
            Require(ch.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, cst, cg.Mem, &cnext) &&
                        cg.Mem.GetU8(sub1 + AlbwRuntimeHooks::kCullBufReadyOffset) == 0U &&
                        cg.Mem.GetU8(sub1 + AlbwRuntimeHooks::kCullBufPendingOffset) == 1U &&
                        ch.GetStats().CullAsyncResumeClears == 1U,
                    "Steady-state async (useAsync==1) leaves active worker back-buffer untouched");

            cg.Mem.PutU8(kCullMgr + AlbwRuntimeHooks::kCullMgrUseAsyncOffset, 0U);
            cg.Mem.PutU32(sub0 + AlbwRuntimeHooks::kCullBufFrameStampOffset, 118605U);
            Require(ch.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, cst, cg.Mem, &cnext) &&
                        cg.Mem.GetU8(sub1 + AlbwRuntimeHooks::kCullBufReadyOffset) == 0U &&
                        ch.GetStats().CullAsyncResumeClears == 1U,
                    "Non-stale back-buffer (curStamp <= otherStamp) is never cleared");
        }

        // 9. FieldMap::calc post-base hook insets N_BtnScope_00 cleanly inside the
        //    Switch Full Map border (preventing magnifying-glass drop-shadow clipping
        //    at x=0 / y=2) while leaving OutBtnScope off-screen, KinstaMap, and Warp untouched.
        {
            SyntheticAlbw sg(0U);
            const auto& sb = AlbwRuntimeHooks::kKnownBuilds[0];
            constexpr uint32_t kFieldMap = 0x0A350000U;
            constexpr uint32_t kLayout = 0x0A351000U;
            constexpr uint32_t kRootPane = 0x0A352000U;
            constexpr uint32_t kNRootPane = 0x0A352200U;
            constexpr uint32_t kMapPane = 0x0A352400U;
            constexpr uint32_t kOtherPane = 0x0A352600U;
            constexpr uint32_t kScopePane = 0x0A352800U;
            sg.Mem.MapRange(kFieldMap, 0x3000U);

            // Install a valid FieldMap::calc prologue so PatchFieldMapCalcHook patches vtable[3].
            const uint32_t calcPc = sb.FieldMapCalcOrigPc;
            sg.Mem.MapRange(calcPc & ~0xFFFU, 0x1000U);
            sg.Mem.PutU32(sb.FieldMapVtable + 0x0CU, calcPc);
            sg.Mem.PutU32(calcPc + 0U, 0xE92D4010U);
            sg.Mem.PutU32(calcPc + 4U, 0xE1A04000U);
            sg.Mem.PutU32(calcPc + 8U, 0xEB000010U);
            sg.Mem.PutU32(calcPc + 12U, 0xEDD42A98U);

            // Build NW4C pane hierarchy: RootPane -> {N_Root_00 -> N_FieldMap_00, B_BtnScope_00, N_BtnScope_00}.
            sg.Mem.PutU32(kFieldMap, sb.FieldMapVtable);
            sg.Mem.PutU32(kFieldMap + AlbwRuntimeHooks::kFieldMapLayoutOffset, kLayout);
            sg.Mem.PutU32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanPaneOffset, kMapPane);
            MapPlayerData(sg);
            sg.Mem.PutU8(kFieldMap + AlbwRuntimeHooks::kFieldMapZoomCurOffset,
                         AlbwRuntimeHooks::kFieldMapZoomOutState);
            sg.Mem.PutU8(kFieldMap + AlbwRuntimeHooks::kFieldMapNeedCalcMtxOffset, 0U);
            sg.Mem.PutU8(kLayout + AlbwRuntimeHooks::kLayoutFlagOffset, 0U);

            sg.Mem.PutU32(kMapPane + AlbwRuntimeHooks::kPaneParentOffset, kNRootPane);
            sg.Mem.PutU32(kNRootPane + AlbwRuntimeHooks::kPaneParentOffset, kRootPane);
            sg.Mem.PutU32(kRootPane + AlbwRuntimeHooks::kPaneParentOffset, 0U);
            sg.Mem.PutU32(kRootPane + AlbwRuntimeHooks::kPaneChildCountOffset, 3U);
            const uint32_t sentinel = kRootPane + AlbwRuntimeHooks::kPaneChildFirstOffset;
            sg.Mem.PutU32(sentinel, kNRootPane + AlbwRuntimeHooks::kPaneLinkNextOffset);
            sg.Mem.PutU32(kNRootPane + AlbwRuntimeHooks::kPaneLinkNextOffset,
                          kOtherPane + AlbwRuntimeHooks::kPaneLinkNextOffset);
            sg.Mem.PutU32(kOtherPane + AlbwRuntimeHooks::kPaneLinkNextOffset,
                          kScopePane + AlbwRuntimeHooks::kPaneLinkNextOffset);
            sg.Mem.PutU32(kScopePane + AlbwRuntimeHooks::kPaneLinkNextOffset, sentinel);
            auto writeName = [&](uint32_t pane, const char* name) {
                for (uint32_t i = 0U; i < 16U; ++i) {
                    const uint8_t ch = static_cast<uint8_t>(name[i]);
                    sg.Mem.PutU8(pane + AlbwRuntimeHooks::kPaneNameOffset + i, ch);
                    if (ch == 0U) break;
                }
            };
            writeName(kNRootPane, "N_Root_00");
            writeName(kOtherPane, "B_BtnScope_00");
            writeName(kScopePane, "N_BtnScope_00");
            sg.Mem.PutF32(kScopePane + AlbwRuntimeHooks::kPanePosOffset, -162.0F);
            sg.Mem.PutF32(kScopePane + AlbwRuntimeHooks::kPanePosOffset + 4U, 122.0F);
            sg.Mem.PutF32(kScopePane + AlbwRuntimeHooks::kPaneScaleOffset, 1.0F);
            sg.Mem.PutF32(kScopePane + AlbwRuntimeHooks::kPaneScaleOffset + 4U, 1.0F);
            sg.Mem.PutU8(kScopePane + AlbwRuntimeHooks::kPaneFlagOffset, 0x01U);

            AlbwRuntimeHooks sh;
            AlbwRuntimeConfig scfg{};
            sh.Update(sg.Mem, scfg);
            Require(sh.GetStats().FieldMapCalcHookPatched,
                    "FieldMap::calc hook patches vtable[3] for scope inset verification");

            StarboardCtr::TitleCheatGuestState sst{};
            std::array<uint32_t, 16> sregs{};
            sst.r = sregs.data();
            sregs[4] = kFieldMap;
            uint32_t snext = 0U;
            liveShared = {};
            liveShared.Menu.Open = true;
            liveShared.Menu.Tab = AlbwMenuTab::Map;
            detail::MenuTransport().PublishHostMenu(liveShared);

            // 1. Resting (-162, +122), scale (1, 1) -> cleanly inset (-153.5, +113.5), scale (0.78, 0.78) + dirty flags.
            Require(sh.ExecuteHook(AlbwRuntimeHooks::kFieldMapCalcPostBasePc, sst, sg.Mem, &snext) &&
                        snext == calcPc + 12U,
                    "ExecuteFieldMapCalcPostBase resumes FieldMap::calc cleanly");
            Require(ApproxEqual(sg.Mem.GetF32(kScopePane + AlbwRuntimeHooks::kPanePosOffset),
                                AlbwRuntimeHooks::kFieldMapScopeInsetPosX, 0.001F) &&
                        ApproxEqual(sg.Mem.GetF32(kScopePane + AlbwRuntimeHooks::kPanePosOffset + 4U),
                                    AlbwRuntimeHooks::kFieldMapScopeInsetPosY, 0.001F) &&
                        ApproxEqual(sg.Mem.GetF32(kScopePane + AlbwRuntimeHooks::kPaneScaleOffset),
                                    AlbwRuntimeHooks::kFieldMapScopeInsetScale, 0.001F) &&
                        ApproxEqual(sg.Mem.GetF32(kScopePane + AlbwRuntimeHooks::kPaneScaleOffset + 4U),
                                    AlbwRuntimeHooks::kFieldMapScopeInsetScale, 0.001F),
                    "N_BtnScope_00 resting transform is inset cleanly inside the Full Map left/top border");
            Require((sg.Mem.GetU8(kScopePane + AlbwRuntimeHooks::kPaneFlagOffset) &
                     AlbwRuntimeHooks::kPaneDirtyMtxBit) != 0U &&
                        (sg.Mem.GetU8(kLayout + AlbwRuntimeHooks::kLayoutFlagOffset) &
                         AlbwRuntimeHooks::kLayoutDirtyMtxBit) != 0U &&
                        sg.Mem.GetU8(kFieldMap + AlbwRuntimeHooks::kFieldMapNeedCalcMtxOffset) == 1U,
                    "Inset transform marks NW4C pane, layout, and FieldMap dirty flags");

            // 2. Idempotent: second call when already inset does not re-dirty flags.
            sg.Mem.PutU8(kScopePane + AlbwRuntimeHooks::kPaneFlagOffset, 0x01U);
            sg.Mem.PutU8(kLayout + AlbwRuntimeHooks::kLayoutFlagOffset, 0U);
            sg.Mem.PutU8(kFieldMap + AlbwRuntimeHooks::kFieldMapNeedCalcMtxOffset, 0U);
            (void)sh.ExecuteHook(AlbwRuntimeHooks::kFieldMapCalcPostBasePc, sst, sg.Mem, &snext);
            Require((sg.Mem.GetU8(kScopePane + AlbwRuntimeHooks::kPaneFlagOffset) &
                     AlbwRuntimeHooks::kPaneDirtyMtxBit) == 0U &&
                        sg.Mem.GetU8(kFieldMap + AlbwRuntimeHooks::kFieldMapNeedCalcMtxOffset) == 0U,
                    "Already-inset N_BtnScope_00 is idempotent with zero redundant dirty writes");

            // 3. Off-screen OutBtnScope position (-208, +168) stays untouched.
            sg.Mem.PutF32(kScopePane + AlbwRuntimeHooks::kPanePosOffset, -208.0F);
            sg.Mem.PutF32(kScopePane + AlbwRuntimeHooks::kPanePosOffset + 4U, 168.0F);
            sg.Mem.PutF32(kScopePane + AlbwRuntimeHooks::kPaneScaleOffset, 0.80F);
            sg.Mem.PutF32(kScopePane + AlbwRuntimeHooks::kPaneScaleOffset + 4U, 0.80F);
            (void)sh.ExecuteHook(AlbwRuntimeHooks::kFieldMapCalcPostBasePc, sst, sg.Mem, &snext);
            Require(ApproxEqual(sg.Mem.GetF32(kScopePane + AlbwRuntimeHooks::kPanePosOffset), -208.0F, 0.001F) &&
                        ApproxEqual(sg.Mem.GetF32(kScopePane + AlbwRuntimeHooks::kPanePosOffset + 4U), 168.0F, 0.001F),
                    "Off-screen OutBtnScope slide position is preserved untouched");

            // 4. KinstaMap state and WarpActive skip scope inset so native transitions run freely.
            sg.Mem.PutF32(kScopePane + AlbwRuntimeHooks::kPanePosOffset, -162.0F);
            sg.Mem.PutF32(kScopePane + AlbwRuntimeHooks::kPanePosOffset + 4U, 122.0F);
            sg.Mem.PutF32(kScopePane + AlbwRuntimeHooks::kPaneScaleOffset, 1.0F);
            sg.Mem.PutF32(kScopePane + AlbwRuntimeHooks::kPaneScaleOffset + 4U, 1.0F);
            sg.Mem.PutU8(kFieldMap + AlbwRuntimeHooks::kFieldMapZoomCurOffset,
                         AlbwRuntimeHooks::kFieldMapKinstaState);
            (void)sh.ExecuteHook(AlbwRuntimeHooks::kFieldMapCalcPostBasePc, sst, sg.Mem, &snext);
            Require(ApproxEqual(sg.Mem.GetF32(kScopePane + AlbwRuntimeHooks::kPanePosOffset), -162.0F, 0.001F),
                    "KinstaMap state leaves N_BtnScope_00 untouched");
            MapPlayerData(sg);
            sg.Mem.PutU8(kFieldMap + AlbwRuntimeHooks::kFieldMapZoomCurOffset,
                         AlbwRuntimeHooks::kFieldMapZoomOutState);
            constexpr uint32_t kScopeUi = 0x0A310000U;
            constexpr uint32_t kScopeMainSys = 0x0A311000U;
            sg.Mem.MapRange(kScopeUi, 0x200U);
            sg.Mem.MapRange(kScopeMainSys, 0x200U);
            sg.Mem.PutU32(sb.UiMgrStaticPtr, kScopeUi);
            sg.Mem.PutU32(kScopeUi + AlbwRuntimeHooks::kUiMgrMainSystemOffset, kScopeMainSys);
            sg.Mem.PutU8(kScopeMainSys + AlbwRuntimeHooks::kMainSystemStateCurOffset,
                         AlbwRuntimeHooks::kMainSystemStateWarp);
            sh.Update(sg.Mem, scfg);
            (void)sh.ExecuteHook(AlbwRuntimeHooks::kFieldMapCalcPostBasePc, sst, sg.Mem, &snext);
            Require(ApproxEqual(sg.Mem.GetF32(kScopePane + AlbwRuntimeHooks::kPanePosOffset), -162.0F, 0.001F),
                    "WarpActive leaves N_BtnScope_00 untouched for Fast Travel OutBtnScope animation");
        }

        // Wave 4 checks: dungeon map top/bottom scroll bounds match overworld
        // scroll [0..250, 2..206] (avoiding 6px top border clip above dungeon
        // names), and bottom-left minimap avoids host status toasts without
        // shifting the FPS counter (BottomLeftFpsAvoidWidth == 0).
        {
            const AlbwMapCrop dungeonCrop = AlbwMapTabCropFor(9);
            Require(ApproxEqual(dungeonCrop.Left, 0.0F) && ApproxEqual(dungeonCrop.Top, 2.0F) &&
                        ApproxEqual(dungeonCrop.Right, 250.0F) && ApproxEqual(dungeonCrop.Bottom, 204.0F),
                    "Dungeon Full Map crop must preserve full top scroll border [0..250, 2..204]");

            AlbwMenuShared fpsShared{};
            fpsShared.Snapshot.PlayerValid = true;
            fpsShared.Snapshot.World = 0;
            fpsShared.Snapshot.Hp = 12U;
            fpsShared.Snapshot.MaxHp = 12U;
            fpsShared.Menu.MinimapEnabled = true;
            StarboardCtr::TitleOverlayInput fpsInput{};
            fpsInput.Seconds = 5.0;
            fpsInput.LowerHudPresent = true;
            const auto fpsResult = AlbwMenuHandleInputImpl(fpsShared, fpsInput);
            Require(ApproxEqual(fpsResult.BottomLeftAvoidWidth, 238.0F),
                    "Gameplay minimap must still clear host bottom-left toasts by 238px");
            Require(ApproxEqual(fpsResult.BottomLeftFpsAvoidWidth, 0.0F),
                    "Gameplay minimap must keep BottomLeftFpsAvoidWidth at 0 so FPS pill stays in its normal corner");

            // Wave 7 check: Full Map, Items/Gear/System gold borders, circular
            // minimap outer ring, and Kinsta prompt pill must all sit cleanly
            // above the bottom-left FPS pill at both 720p and 1080p.
            for (const auto [vw, vh] : std::array<std::pair<float, float>, 2>{{{1280.0F, 720.0F}, {1920.0F, 1080.0F}}}) {
                const float s = vh / 720.0F;
                const float fpsFont = std::max(14.0F, std::round(vh / 40.0F));
                const float fpsPadY = std::round(fpsFont * 0.22F);
                const float fpsMarginY = std::round(vh * 0.010F);
                const float fpsTopY = std::round(vh - fpsMarginY - (fpsFont + fpsPadY * 2.0F));
                const auto mapLay = AlbwComputeMenuLayout(vw, vh, 0, AlbwMenuTab::Map);
                const auto itemsLay = AlbwComputeMenuLayout(vw, vh, 0, AlbwMenuTab::Items);
                Require(mapLay.Panel.Y + mapLay.Panel.H + 1.5F * s + 4.0F * s <= fpsTopY,
                        "Full Map gold panel border must clear the bottom-left FPS counter pill");
                Require(itemsLay.Panel.Y + itemsLay.Panel.H + 1.5F * s + 4.0F * s <= fpsTopY,
                        "Items/Gear/System gold panel border must clear the bottom-left FPS counter pill");
                Require(mapLay.Minimap.Y + mapLay.Minimap.H + 5.0F * s + 4.0F * s <= fpsTopY,
                        "Overworld circular minimap outer rim must clear the bottom-left FPS counter pill");
                Require(mapLay.KinstaPromptPill.Y + mapLay.KinstaPromptPill.H + 4.0F * s <= fpsTopY,
                        "Kinsta tutorial prompt pill must clear the bottom-left FPS counter pill");
            }

            // Wave 7 check: closing Full Map on the exact same frame (seconds == ClosedAt,
            // flight == 1.0) must render the Full Map seamlessly instead of falling through
            // to DrawMinimap for 1 frame before DrawMenuFlight begins.
            AlbwMenuShared& closeShared = detail::MenuShared();
            closeShared = {};
            closeShared.Snapshot.PlayerValid = true;
            closeShared.Snapshot.World = 0;
            closeShared.Snapshot.Hp = 12U;
            closeShared.Snapshot.MaxHp = 12U;
            closeShared.Menu.MinimapEnabled = true;
            closeShared.Menu.Open = false;
            closeShared.Menu.Tab = AlbwMenuTab::Map;
            closeShared.Menu.CloseToMinimap = true;
            closeShared.Menu.ClosedAt = 10.0;
            closeShared.Menu.MapOnLower = true;
            closeShared.Menu.LowerHudPresent = true;
            const auto closeProvider = MakeAlbwNativeOverlayProvider();
            RecordingCanvas closeCanvas;
            closeProvider.Draw(closeCanvas, 10.0);
            const auto mapLay720 = AlbwComputeMenuLayout(1280.0F, 720.0F, 0, AlbwMenuTab::Map);
            Require(!closeCanvas.Regions.empty() && !closeCanvas.Regions[0].Round &&
                        std::fabs(closeCanvas.Regions[0].Target.W - mapLay720.MapRect.W) <= 1.0F &&
                        std::fabs(closeCanvas.Regions[0].Target.H - mapLay720.MapRect.H) <= 1.0F,
                    "Full Map close frame 0 (flight == 1.0) must draw Full Map with zero 1-frame minimap flash");

            // Wave 8 checks:
            // 1) Closing Items/Gear/System releases HideHud immediately on the close
            //    frame (zero stale HideHud frame) while PauseCloseHoldFrames holds the
            //    menu visually across the 1-frame GX pipeline handoff, then drops cleanly.
            {
                AlbwMenuShared& ps = detail::MenuShared();
                ps = {};
                ps.Snapshot.PlayerValid = true;
                ps.Snapshot.World = 9;
                ps.Snapshot.Hp = 12U;
                ps.Snapshot.MaxHp = 12U;
                ps.Snapshot.Rupees = 581U;
                ps.Snapshot.SmallKeys = 2U;
                ps.Menu.MinimapEnabled = true;
                ps.Menu.Open = true;
                ps.Menu.Tab = AlbwMenuTab::Items;
                ps.Menu.MapOnLower = true;
                ps.Menu.LowerHudPresent = true;
                StarboardCtr::TitleOverlayInput pi{};
                pi.Seconds = 20.0;
                pi.LowerHudPresent = true;
                pi.Pressed = StarboardCtr::TitleOverlayButton::B;
                const auto closeRes = AlbwMenuHandleInput(ps, pi);
                Require(!ps.Menu.Open && !closeRes.HideHud && !ps.WantWorldPause &&
                            ps.Menu.PauseCloseHoldFrames == 1U && AlbwOverlayVisible(ps) &&
                            !AlbwDungeonKeysHudVisible(ps),
                        "Closing Items releases HideHud immediately and holds the panel visually for 1 pipeline frame");
                RecordingCanvas holdCanvas;
                closeProvider.Draw(holdCanvas, 20.0);
                bool sawPaddedRupees = false;
                for (const auto& t : holdCanvas.Strings) {
                    if (t == "0581") {
                        sawPaddedRupees = true;
                    }
                }
                Require(sawPaddedRupees,
                        "Items sidebar draws 4-digit zero-padded rupees matching gameplay HUD during pause & close hold");
                pi.Seconds = 20.017;
                pi.Pressed = 0U;
                (void)AlbwMenuHandleInput(ps, pi);
                Require(ps.Menu.PauseCloseHoldFrames == 0U && AlbwDungeonKeysHudVisible(ps),
                        "PauseCloseHoldFrames expires cleanly on the next frame once fresh HUD frame presents");
                ps = {};
            }

            // 2) Opening Full Map from corner minimap keeps HideHud false during the
            //    initial bare-gameplay liftoff (<35% of kAlbwMapOpenSeconds), then sets
            //    HideHud true once the dark map panel sweeps in.
            {
                AlbwMenuShared ms{};
                ms.Snapshot.PlayerValid = true;
                ms.Snapshot.World = 0;
                ms.Snapshot.Hp = 12U;
                ms.Snapshot.MaxHp = 12U;
                ms.Menu.MinimapEnabled = true;
                ms.Menu.MapOnLower = true;
                ms.Menu.LowerHudPresent = true;
                StarboardCtr::TitleOverlayInput mi{};
                mi.Seconds = 30.0;
                mi.LowerHudPresent = true;
                mi.Pressed = StarboardCtr::TitleOverlayButton::Minus;
                const auto openRes = AlbwMenuHandleInput(ms, mi);
                Require(ms.Menu.Open && ms.Menu.OpenFromMinimap && !openRes.HideHud,
                        "Map open liftoff keeps gameplay HUD visible while minimap is still tiny");
                mi.Pressed = 0U;
                mi.Seconds = 30.0 + kAlbwMapOpenSeconds * 0.40;
                const auto midRes = AlbwMenuHandleInput(ms, mi);
                Require(midRes.HideHud,
                        "Map open hides gameplay HUD once flight passes initial liftoff");
            }

            // 3) Fast Travel confirm: live WarpConfirmActive keeps the selected CTA banner
            //    ("Fly Here") active on the 1-frame handoff before HandleInput latches
            //    WarpConfirmedLatched, and cached WarpLastDestName preserves the destination
            //    name during WarpTopUiTailFrames after Gm_SelectWarpPointT tears down.
            {
                AlbwMenuShared& ws = detail::MenuShared();
                ws = {};
                ws.Snapshot.PlayerValid = true;
                ws.Snapshot.World = 0;
                ws.Snapshot.WarpActive = true;
                ws.Snapshot.WarpTopUiActive = true;
                ws.Snapshot.WarpMapState = 2U;
                ws.Snapshot.WarpSelectedVane = 4;
                ws.Snapshot.WarpUnlockedCount = 6U;
                std::snprintf(ws.Snapshot.WarpDestinationName.data(), ws.Snapshot.WarpDestinationName.size(),
                              "House of Gales");
                ws.Snapshot.WarpDestinationNameLen = 14U;
                ws.Menu.Open = true;
                ws.Menu.Tab = AlbwMenuTab::Map;
                ws.Menu.WarpWasActive = true;
                ws.Menu.WarpSawInteractive = true;
                StarboardCtr::TitleOverlayInput wi{};
                wi.Seconds = 40.0;
                wi.LowerHudPresent = true;
                (void)AlbwMenuHandleInput(ws, wi);
                Require(ws.Menu.WarpLastDestText() == "House of Gales",
                        "Fast Travel latches the active Weather Vane destination name");

                // Simulate guest advancing to WarpMapState=3 + WarpConfirmActive=true
                // before the next HandleInput sets WarpConfirmedLatched.
                ws.Snapshot.WarpMapState = 3U;
                ws.Snapshot.WarpConfirmActive = true;
                RecordingCanvas confirmCanvas;
                closeProvider.Draw(confirmCanvas, 40.016);
                bool sawFlyHere = false;
                bool sawSelectVane = false;
                for (const auto& t : confirmCanvas.Strings) {
                    if (t == "Fly Here") sawFlyHere = true;
                    if (t == "Select Weather Vane") sawSelectVane = true;
                }
                Require(sawFlyHere && !sawSelectVane,
                        "Fast Travel confirm never flashes Select Weather Vane for 1 frame on state 2->3 handoff");

                // Simulate Gm_SelectWarpPointT teardown during WarpTopUiTailFrames:
                // live WarpDestinationName empties, cached destination keeps banner stable.
                wi.Seconds = 40.032;
                (void)AlbwMenuHandleInput(ws, wi);
                ws.Snapshot.WarpTopUiActive = false;
                ws.Snapshot.WarpDestinationNameLen = 0U;
                ws.Snapshot.WarpDestinationName[0] = '\0';
                RecordingCanvas tailCanvas;
                closeProvider.Draw(tailCanvas, 40.048);
                bool sawCachedDest = false;
                for (const auto& t : tailCanvas.Strings) {
                    if (t.find("House of Gales") != std::string::npos) {
                        sawCachedDest = true;
                    }
                }
                Require(sawCachedDest,
                        "Fast Travel preserves cached destination name across WarpTopUiTailFrames");
                ws = {};
            }

            // 4) Dungeon Map places the initial (A) cursor cleanly on the left-column
            //    floor selector (x=35, y=112) instead of obscuring Link's head on the rooms.
            {
                AlbwMenuState dm{};
                AlbwGuestSnapshot ds = MakeDefaultAlbwGuestSnapshot();
                ds.PlayerValid = true;
                ds.World = kAlbwFirstDungeonWorld;
                ds.DungeonPlayerValid = true;
                ds.DungeonPlayerX = 160.0F;
                ds.DungeonPlayerY = 175.0F;
                AlbwPlaceMapCursor(dm, ds, false);
                Require(ApproxEqual(dm.MapCursorX, 35.0F, 0.5F) && ApproxEqual(dm.MapCursorY, 112.0F, 0.5F),
                        "Dungeon Map opens with cursor centered on the floor selector column, clear of Link");
            }
            closeShared = {};
        }

        detail::ResetMenuStateForTest();
    }

    // Wave 10: shared starboard_title_ui_i18n.h lookup + TSan-clean guest/host channels.
    {
        const auto settingsProvider = MakeAlbwSettingsProvider();
        Require(settingsProvider.TranslateText != nullptr && settingsProvider.ExtraGlyphText != nullptr,
                "ALBW settings provider exposes shared i18n TranslateText and ExtraGlyphText");
        Require(settingsProvider.TranslateText("Camera distance", "en") == nullptr &&
                    settingsProvider.TranslateText("", "zh-Hant") == nullptr &&
                    settingsProvider.TranslateText("Camera distance", "xx") == nullptr,
                "LookupTitleUiText returns nullptr for English, empty, or unknown language codes");
        for (const std::string_view lang : StarboardCtr::kTitleUiCanonicalLanguages) {
            const char* translated = settingsProvider.TranslateText("Camera distance", lang);
            Require(translated != nullptr && translated[0] != '\0',
                    "All 11 canonical languages translate Camera distance via shared i18n table");
        }
        const char* zhHantMinimap = settingsProvider.TranslateText("Minimap", "zh-Hant");
        Require(zhHantMinimap != nullptr && std::string_view(zhHantMinimap) == "\xE5\xB0\x8F\xE5\x9C\xB0\xE5\x9C\x96",
                "zh-Hant Minimap lookup returns Traditional Chinese translation");
        Require(settingsProvider.ExtraGlyphText("ja") != nullptr &&
                    settingsProvider.ExtraGlyphText("ko") != nullptr &&
                    settingsProvider.ExtraGlyphText("zh-Hans") != nullptr &&
                    settingsProvider.ExtraGlyphText("zh-Hant") != nullptr &&
                    settingsProvider.ExtraGlyphText("en") == nullptr &&
                    settingsProvider.ExtraGlyphText("de") == nullptr,
                "AlbwExtraGlyphText returns CJK corpora via TitleUiLanguageStrings");

        // Multi-threaded concurrent stress test of AlbwMenuTransport + DoubleBufferedSnapshotChannel
        // + SpscRingQueue (tear-free snapshots, monotonic generations, lossless SPSC actions).
        AlbwMenuTransport stress{};
        constexpr uint32_t kStressIters = 10000U;
        std::atomic<bool> producerDone{false};
        std::atomic<uint32_t> tornReads{0U};
        std::atomic<uint32_t> nonMonotonic{0U};
        std::atomic<uint32_t> actionsConsumed{0U};

        std::thread guestThread([&]() {
            for (uint32_t i = 1U; i <= kStressIters; ++i) {
                AlbwGuestSnapshot s = MakeDefaultAlbwGuestSnapshot();
                s.PlayerValid = true;
                s.Rupees = static_cast<uint16_t>(i & 0x1FFFU);
                s.Area = static_cast<int32_t>(i);
                s.PosX = static_cast<float>(i);
                s.PosZ = static_cast<float>(i) * 2.0F;
                (void)stress.PublishSnapshot(s);

                AlbwMenuActionRequest act{};
                while (stress.PopAction(act)) {
                    stress.MarkActionDone(act.Seq);
                    actionsConsumed.fetch_add(1U, std::memory_order_relaxed);
                }
            }
            producerDone.store(true, std::memory_order_release);
        });

        AlbwMenuShared hostView{};
        uint64_t lastGen = 0U;
        uint32_t pushed = 0U;
        while (!producerDone.load(std::memory_order_acquire)) {
            if (stress.PullGuestToHost(hostView)) {
                if (hostView.Serial <= lastGen) {
                    nonMonotonic.fetch_add(1U, std::memory_order_relaxed);
                }
                lastGen = hostView.Serial;
                const uint32_t expected = static_cast<uint32_t>(hostView.Snapshot.Area);
                if (hostView.Snapshot.Rupees != static_cast<uint16_t>(expected & 0x1FFFU) ||
                    !ApproxEqual(hostView.Snapshot.PosX, static_cast<float>(expected)) ||
                    !ApproxEqual(hostView.Snapshot.PosZ, static_cast<float>(expected) * 2.0F)) {
                    tornReads.fetch_add(1U, std::memory_order_relaxed);
                }
            }
            if (pushed < 256U && !stress.HasPendingAction()) {
                if (stress.PushAction({true, AlbwMenuActionKind::ZoomOut, 0.0F, 0.0F, 0U})) {
                    ++pushed;
                }
            }
        }
        guestThread.join();
        AlbwMenuActionRequest leftover{};
        while (stress.PopAction(leftover)) {
            stress.MarkActionDone(leftover.Seq);
            actionsConsumed.fetch_add(1U, std::memory_order_relaxed);
        }
        Require(tornReads.load() == 0U && nonMonotonic.load() == 0U &&
                    actionsConsumed.load() == pushed && !stress.HasPendingAction(),
                "AlbwMenuTransport delivers tear-free monotonic snapshots and lossless SPSC actions under concurrency");
    }

    detail::ShutdownMenuAssetWarmWorker();
    if (gFailures == 0) {
        std::printf("albw_hooks_tests: all passed\n");
    } else {
        std::fprintf(stderr, "albw_hooks_tests: %d failure(s)\n", gFailures);
    }
    return gFailures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

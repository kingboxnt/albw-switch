#include "albw_overworld_lod.h"
#include "albw_runtime_hooks.h"
#include "albw_text_patches.h"
#include "albw_texture_cosmetics.h"
#include "albw_title_hooks.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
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

    explicit SyntheticAlbw(size_t buildIndex)
        : Build(AlbwRuntimeHooks::kKnownBuilds[buildIndex]) {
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

        // PlayerMgr -> PlayerData & PlayerAction & EnergyGauge.
        Mem.PutU32(Build.PlayerMgrStaticPtr, kPlayerMgr);
        Mem.PutU32(kPlayerMgr + AlbwRuntimeHooks::kPlayerMgrDataOffset, kPlayerData);
        Mem.PutU32(kPlayerMgr + AlbwRuntimeHooks::kPlayerMgrActionOffset, kPlayerAction);
        Mem.PutU16(kPlayerData + AlbwRuntimeHooks::kPlayerDataRupeesOffset, 123U);
        Mem.PutU8(kPlayerData + AlbwRuntimeHooks::kPlayerDataHpOffset, 24U);
        Mem.PutU8(kPlayerData + AlbwRuntimeHooks::kPlayerDataMaxHpOffset, 24U);
        Mem.PutU32(kPlayerData + AlbwRuntimeHooks::kPlayerDataEnergyGaugeOffset, kEnergyGauge);
        Mem.PutF32(kEnergyGauge + AlbwRuntimeHooks::kEnergyGaugeValueOffset, 250.0F);
        Mem.PutU32(kEnergyGauge + AlbwRuntimeHooks::kEnergyGaugeDelayOffset, 30U);
        Mem.PutU8(kEnergyGauge + AlbwRuntimeHooks::kEnergyGaugeHasScrollOffset, 0U);
        Mem.PutS16(kPlayerAction + AlbwRuntimeHooks::kPlayerActionIdOffset, 0);
        Mem.PutU8(kPlayerAction + AlbwRuntimeHooks::kPlayerActionInvincibleOffset, 0U);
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
            const uint32_t addr = badSim.Build.Words[w][0];
            const uint32_t origWord = badSim.Build.Words[w][1];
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
            // Simulate camera sitting at 1.0x on Title / File Select.
            sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 1);
            runCameraTicks(50);
            Require(ApproxEqual(hooks.SmoothDistScale(), 1.0F, 1e-4F),
                    "Title / File Select resets camera to 1.0x");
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

        // 4c. True 2D wall-merge (category 15: ActionId 103..106, plus PaintIn 166..167)
        //     must preserve the proportional camera distance (FOV zoom keeps
        //     LookAtCamera::Pos at exact vanilla depth with no 2x zoom whiplash).
        for (int16_t mergeId : {int16_t{103}, int16_t{104}, int16_t{105}, int16_t{106}, int16_t{166}, int16_t{167}}) {
            sim.Mem.PutS16(SyntheticAlbw::kPlayerAction +
                               AlbwRuntimeHooks::kPlayerActionIdOffset,
                           mergeId);
            runCameraTicks(50);
            Require(ApproxEqual(hooks.SmoothDistScale(), kVeryFarScale, 1e-4F),
                    "PlayerAction wall-merge (103..106, 166..167) must preserve Very far scale");
            sim.Mem.PutS16(SyntheticAlbw::kPlayerAction +
                               AlbwRuntimeHooks::kPlayerActionIdOffset,
                           0);
            runCameraTicks(50);
            Require(ApproxEqual(hooks.SmoothDistScale(), kVeryFarScale, 1e-4F),
                    "exiting PlayerAction wall-merge stays at Very far scale");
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
        Require(detail::MenuShared().Snapshot.EventActive &&
                    !detail::MenuShared().Snapshot.InGameplay(),
                "special camera state must hide native gameplay overlay/minimap");
        sim.Mem.PutU32(SyntheticAlbw::kCameraStateMgr + AlbwRuntimeHooks::kCameraStateMgrCurrentOffset,
                       0x0A001000U); // back to normalState
        hooks.Update(sim.Mem, cfg);
        Require(!detail::MenuShared().Snapshot.EventActive &&
                    detail::MenuShared().Snapshot.InGameplay(),
                "normal camera state must restore native gameplay overlay/minimap");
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

    for (size_t idx = 0U; idx < 3U; ++idx) {
        SyntheticAlbw sim(idx);
        AlbwRuntimeHooks hooks;
        AlbwRuntimeConfig cfg{};
        cfg.WidescreenFrustumEnabled = false;
        cfg.InfiniteEnergy = true;
        cfg.MaxRupees = true;
        cfg.Invincible = true;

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
            Require(sim.Mem.GetU16(SyntheticAlbw::kPlayerData +
                                   AlbwRuntimeHooks::kPlayerDataRupeesOffset) == 77U &&
                        ApproxEqual(sim.Mem.GetF32(SyntheticAlbw::kEnergyGauge +
                                                   AlbwRuntimeHooks::kEnergyGaugeValueOffset),
                                    100.0F) &&
                        sim.Mem.GetU8(SyntheticAlbw::kPlayerAction +
                                      AlbwRuntimeHooks::kPlayerActionInvincibleOffset) == 0U,
                    "title-screen guard (invalid maxHp) must block all cheat writes");
        }

        // Valid in-game state (6 hearts = 24 HP, without Stamina Scroll).
        sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataMaxHpOffset, 24U);
        sim.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataHpOffset, 16U);
        sim.Mem.PutU8(SyntheticAlbw::kEnergyGauge + AlbwRuntimeHooks::kEnergyGaugeHasScrollOffset, 0U);
        sim.Mem.PutF32(SyntheticAlbw::kEnergyGauge + AlbwRuntimeHooks::kEnergyGaugeValueOffset, 120.0F);
        sim.Mem.PutU32(SyntheticAlbw::kEnergyGauge + AlbwRuntimeHooks::kEnergyGaugeDelayOffset, 45U);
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
        Require(sim.Mem.GetU8(SyntheticAlbw::kPlayerAction +
                              AlbwRuntimeHooks::kPlayerActionInvincibleOffset) == 1U,
                "Invincible must write 1 to playerAction + 0xB0");
        Require(sim.Mem.GetU8(SyntheticAlbw::kPlayerData +
                              AlbwRuntimeHooks::kPlayerDataHpOffset) == 24U,
                "Invincible must clamp pitfall HP drop (16 -> 24) back to maxHp");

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

        // Disable-edge cleanup: turning Invincible OFF clears playerAction + 0xB0 to 0 once,
        // and does not clobber subsequent game writes.
        cfg.Invincible = false;
        hooks.Update(sim.Mem, cfg);
        Require(sim.Mem.GetU8(SyntheticAlbw::kPlayerAction +
                              AlbwRuntimeHooks::kPlayerActionInvincibleOffset) == 0U &&
                    hooks.GetStats().InvincibleClears == 1U,
                "disabling Invincible must clear playerAction + 0xB0 back to 0");

        sim.Mem.PutU8(SyntheticAlbw::kPlayerAction +
                          AlbwRuntimeHooks::kPlayerActionInvincibleOffset,
                      1U);
        hooks.Update(sim.Mem, cfg);
        Require(sim.Mem.GetU8(SyntheticAlbw::kPlayerAction +
                              AlbwRuntimeHooks::kPlayerActionInvincibleOffset) == 1U &&
                    hooks.GetStats().InvincibleClears == 1U,
                "after disable-edge clear, game-driven +0xB0 writes must remain untouched");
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

        // Entering true wall-merge (0 -> 103..106 / 166..167) fires WarpShimmer once;
        // transitioning within wall-merge states does NOT re-fire!
        triggerAction(0);
        triggerAction(166);
        Require(RumbleRecorder::Events.size() == 1U &&
                    RumbleRecorder::Events[0].Preset == HdRumblePreset::WarpShimmer &&
                    ApproxEqual(RumbleRecorder::Events[0].Left, 0.70F),
                "entering wall-merge (0 -> 166) must emit WarpShimmer at 0.70");
        triggerAction(104);
        Require(RumbleRecorder::Events.empty(),
                "transitioning 166 -> 104 while already wall-merged must not re-emit WarpShimmer");
        triggerAction(105);
        Require(RumbleRecorder::Events.empty(),
                "transitioning 104 -> 105 while already wall-merged must not re-emit WarpShimmer");
        triggerAction(0);
        triggerAction(103);
        Require(RumbleRecorder::Events.size() == 1U &&
                    RumbleRecorder::Events[0].Preset == HdRumblePreset::WarpShimmer &&
                    ApproxEqual(RumbleRecorder::Events[0].Left, 0.70F),
                "re-entering wall-merge (0 -> 103) must emit WarpShimmer at 0.70");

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
                sim.Mem.GetU8(SyntheticAlbw::kPlayerAction +
                              AlbwRuntimeHooks::kPlayerActionInvincibleOffset) == 1U,
            "provider.Update must apply frustum, camera zoom, and cheats via TitleCheatMemory");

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
    Require(p.BottomScreenOverlayBootEnterFrames >= 6U && p.BottomScreenOverlayBootEnterFrames <= 10U &&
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
                p.UpperHudRegions[12].RequiredTextureHeight == 32U,
            "Currency/tutorial probes, regions, off-bottom catch, and dungeon key suppressor must be configured");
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
    int Triangles = 0;
    std::vector<StarboardCtr::TitleOverlayScreenRegion> Regions;
    std::vector<std::string> Strings;

    [[nodiscard]] float Width() const noexcept override { return W; }
    [[nodiscard]] float Height() const noexcept override { return H; }
    void FillRect(const StarboardCtr::TitleOverlayRect&, uint32_t, float) override { ++Fills; }
    void StrokeRect(const StarboardCtr::TitleOverlayRect&, uint32_t, float, float) override {}
    void FillCircle(float x, float y, float radius, uint32_t) override { Discs.push_back({x, y, radius}); }
    void StrokeCircle(float, float, float, uint32_t, float) override {}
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

    // + opens the paused menu on Items and immediately holds the guest.
    in.Pressed = in.Held = B::Plus;
    r = AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Open && shared.Menu.Tab == AlbwMenuTab::Items && r.HoldsGuest &&
                (r.SwallowButtons & (B::A | B::B | B::Y | B::Plus)) == (B::A | B::B | B::Y | B::Plus),
            "+ opens the paused Items tab, holds guest frames, and swallows the pad");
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
        Require(sfxShared.Menu.Open && sfxRes.HoldsGuest &&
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
        AlbwGuestSnapshot bottles{};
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
        AlbwGuestSnapshot s{};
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
    Require(shared.Menu.Open && shared.Menu.Tab == AlbwMenuTab::Items && r.HoldsGuest &&
                (r.SwallowButtons & B::Plus) != 0U,
            "+ opens the paused Items menu and holds the guest immediately");
    // + again closes the paused menu and resumes the game.
    in.Seconds = 1.2;
    in.Pressed = in.Held = B::Plus;
    r = AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open && !r.HoldsGuest, "+ closes the paused menu and resumes gameplay");

    // Reopen with +, switch to System, test Continue / Settings / Return to Title.
    in.Seconds = 2.0;
    in.Pressed = in.Held = B::Plus;
    (void)AlbwMenuHandleInput(shared, in);
    in.Seconds = 2.1;
    in.Pressed = in.Held = B::L; // Items -> System
    r = AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Tab == AlbwMenuTab::System && r.HoldsGuest, "L from Items reaches System tab");
    in.Seconds = 2.2;
    in.Pressed = in.Held = B::Down;
    in.Repeated = B::Down;
    (void)AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.SystemCursor == 1, "Down highlights Settings on System tab");
    in.Repeated = 0U;
    in.Seconds = 2.3;
    in.Pressed = in.Held = B::A;
    r = AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Open && shared.Menu.ClosingToSettings && r.HoldsGuest && r.OpenSettingsMenu,
            "Selecting Settings holds native menu through handoff frame and requests Starboard Settings");
    // Next frame: Starboard Settings takes focus (input.Blocked = true) -> native menu closes with zero flash.
    in.Seconds = 2.32;
    in.Pressed = in.Held = 0U;
    in.Blocked = true;
    r = AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open && !shared.Menu.ClosingToSettings && !r.HoldsGuest,
            "Native menu closes cleanly once Starboard Settings blocks input");
    in.Blocked = false;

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
    Require(flip.Menu.Tab == AlbwMenuTab::Items && r.HoldsGuest, "+ opens paused Items");
    in.Seconds = 5.1;
    in.Pressed = in.Held = B::Minus;
    r = AlbwMenuHandleInput(flip, in);
    Require(flip.Menu.Open && flip.Menu.Tab == AlbwMenuTab::Map && !r.HoldsGuest,
            "- flips from paused menu to live unpaused Full Map");
    in.Seconds = 5.2;
    in.Pressed = in.Held = B::Plus;
    r = AlbwMenuHandleInput(flip, in);
    Require(flip.Menu.Open && flip.Menu.Tab == AlbwMenuTab::Items && r.HoldsGuest,
            "+ flips from Full Map back to paused Items menu");
}

// The game's map as the runtime's draw probes report it: the picture, its
// zoom, the pins and the cross, and where those land on the round minimap.
void TestNativeMenuMapMarks() {
    using Input = StarboardCtr::TitleOverlayInput;
    const auto profile = SelectProfile(0x00040000000EC400ULL);
    Require(profile.LowerDrawProbeCount == 5U &&
                profile.LowerDrawProbes[kAlbwProbeLowerShade].AcceptsTexture(8U, 8U) &&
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
    Require(shared.Menu.Tab == AlbwMenuTab::Items && !shared.Menu.MapLive && r.HoldsGuest && !r.GuestTouch,
            "Tapping Menu pill flips from live Full Map to paused Items");
    in.PointerDown = false;
    in.Seconds = 30.14;
    (void)AlbwMenuHandleInput(shared, in);
    in.PointerDown = true;
    // The Map page has no bottom ochre Close bar and maximizes MapRect height (>620px at 720p).
    const AlbwMenuLayout itemsLayout = AlbwComputeMenuLayout(1280.0F, 720.0F, 0, AlbwMenuTab::Items);
    Require(!layout.Footer.Valid() && layout.MapRect.H >= 620.0F && itemsLayout.Footer.Valid() &&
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
    Require(paged.Menu.Tab == AlbwMenuTab::Items && !paged.Menu.MapLive && r.HoldsGuest && !r.GuestTouch,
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
        AlbwMenuShared& shared = detail::MenuShared();
        shared = {};
        Require(hooks.ShouldUpdate(config), "A build that is not yet checked always updates");

        GiveItem(game, AlbwInv::kBow, 1U);
        GiveItem(game, AlbwInv::kLamp, 2U);
        GiveItem(game, AlbwInv::kSword, 3U);
        game.Mem.PutU8(SlotRecord(1U) + AlbwRuntimeHooks::kSlotRecordItemOffset, AlbwInv::kBow);
        game.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 4U);
        game.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 17);
        const uint64_t serial = shared.Serial;
        hooks.Update(game.Mem, config);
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
        shared.Request = {true, AlbwInv::kLamp, AlbwInv::kNone, 0U};
        hooks.Update(game.Mem, config);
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
        Require(shared.Snapshot.SlotY == AlbwInv::kLamp && !shared.Request.Pending,
                "Once the game applied it the request is done");
        const uint64_t writesSettled = game.Mem.Writes;
        hooks.Update(game.Mem, config);
        Require(game.Mem.Writes == writesSettled, "No request, no writes");

        // Swap: X unlocked, bow to X and lamp stays on Y, then swap both.
        GiveItem(game, AlbwInv::kPouch, 2U);
        hooks.Update(game.Mem, config);
        shared.Request = {true, AlbwInv::kBow, AlbwInv::kLamp, 0U};
        hooks.Update(game.Mem, config);
        Require(game.Mem.GetU8(SlotRecord(1U) + AlbwRuntimeHooks::kSlotRecordRequestOffset) == AlbwInv::kBow &&
                    game.Mem.GetU8(SlotRecord(2U) + AlbwRuntimeHooks::kSlotRecordRequestOffset) == AlbwInv::kLamp,
                "A swap asks both records");
        RunGameSlotUpdate(game);
        hooks.Update(game.Mem, config);
        Require(shared.Snapshot.SlotY == AlbwInv::kBow && shared.Snapshot.SlotX == AlbwInv::kLamp &&
                    !shared.Request.Pending,
                "The swap lands on both buttons");

        // Guards: not owned, X locked, sword, a blocking action, an unanswered request.
        const auto writesFor = [&](AlbwSlotRequest request) {
            const uint64_t before = game.Mem.Writes;
            shared.Request = request;
            hooks.Update(game.Mem, config);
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
        Require(game.Mem.Writes == stuckWrites && !shared.Request.Pending,
                "An unanswered request is not rewritten and is dropped");
        RunGameSlotUpdate(game);

        // An event hides gameplay; an invalid player clears everything.
        game.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 1);
        hooks.Update(game.Mem, config);
        Require(shared.Snapshot.PlayerValid && shared.Snapshot.EventActive && !shared.Snapshot.InGameplay(),
                "A running event is not gameplay");
        game.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 0);
        game.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataMaxHpOffset, 0U);
        shared.Request = {true, AlbwInv::kLamp, AlbwInv::kNone, 0U};
        hooks.Update(game.Mem, config);
        Require(!shared.Snapshot.PlayerValid && !shared.Request.Pending,
                "Without a valid player nothing is shown and nothing stays queued");
        game.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataMaxHpOffset, 24U);
        hooks.Update(game.Mem, config);
        shared.Menu.Open = true;
        shared.Request = {true, AlbwInv::kLamp, AlbwInv::kNone, 0U};
        hooks.NoteStateRestored();
        Require(!shared.Menu.Open && !shared.Request.Pending && !shared.Snapshot.PlayerValid,
                "A restored state closes the menu and drops what was queued");
        shared = {};
    }

    // The provider is registered and its minimap setting works.
    const auto overlay = MakeAlbwNativeOverlayProvider();
    Require(overlay.Enabled() && overlay.Visible != nullptr, "The title provides its native overlay");
    detail::MenuShared() = {};
    Require(!overlay.Visible(), "Nothing to draw before the game runs");
    {
        // Through the provider: a snapshot that stops being refreshed while
        // the menu is closed stops being shown.
        AlbwMenuShared& shared = detail::MenuShared();
        shared.Snapshot.PlayerValid = true;
        shared.Serial = 5U;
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
        shared.Snapshot.PlayerValid = true;
        ++shared.Serial;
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
std::optional<TitleOverlayPixels> ReadTitleFontGlyph(std::string_view, std::string_view, uint32_t, uint32_t) {
    return std::nullopt;
}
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

    AlbwMenuShared& liveShared = detail::MenuShared();
    liveShared = {};
    liveShared.Snapshot.PlayerValid = true;
    liveShared.Snapshot.World = 0;
    liveShared.Serial = 42U;
    liveShared.Menu.LastSerial = 42U;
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

    liveShared = {};
    AlbwRuntimeConfig cfg{};
    AlbwRuntimeHooks hooks;
    hooks.Update(game.Mem, cfg);
    Require(liveShared.Snapshot.BraceletActive && liveShared.Snapshot.MotherMaiamaiMet &&
                (liveShared.Snapshot.SageMask & 1U) != 0U && liveShared.Snapshot.MaiamaisHeld == 5U,
            "SyncNativeMenu reads EventFlagMgr bits and MaiamaisHeld accurately");
    const float panX = std::bit_cast<float>(game.Mem.GetU32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanTargetXOffset));
    const float panY = std::bit_cast<float>(game.Mem.GetU32(kFieldMap + AlbwRuntimeHooks::kFieldMapPanTargetYOffset));
    Require(panX > 10.0F && panY > 10.0F &&
                ApproxEqual(liveShared.Snapshot.MapPanePosX, panX, 0.01F) &&
                ApproxEqual(liveShared.Snapshot.MapPanePosY, panY, 0.01F),
            "UpdateZoomedFieldMapFollow smoothly steers zoomed FieldMap pan and syncs snapshot MapPanePos on the same frame");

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
        liveShared = {};
        dh.Update(hookGame.Mem, dcfg);
        Require(dh.GetStats().MenuActionHookPatched && dh.GetStats().PreloadHookPatched &&
                    hookGame.Mem.GetU32(b.PauseMenuVtableSlot) == AlbwRuntimeHooks::kMenuActionHookPc &&
                    hookGame.Mem.GetU32(b.BorderPreloadTriggerVtableSlot) == AlbwRuntimeHooks::kPreloadHookPc,
                "Update patches PauseMenu and BorderPreloadTrigger vtable slots on verified builds");

        // 7a. Direct ZoomInAt at (160, 120): writes pan target & invokes FieldMapChangeState(1).
        liveShared.Action = {true, AlbwMenuActionKind::ZoomInAt, 160.0F, 120.0F, 0U};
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
        liveShared.Action = {true, AlbwMenuActionKind::PlacePinAt, 145.0F, 104.0F, 1U};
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
        liveShared.Action = {true, AlbwMenuActionKind::OpenQuitConfirm, 0.0F, 0.0F, 0U};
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
        liveShared.ReopenSystemMenu = false;
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionHookPc, st, hookGame.Mem, &next) &&
                    next == b.UiMgrClosePauseMenuPc && liveShared.ReopenSystemMenu,
                "Cancelling caution dialog (state 7) immediately reopens System menu and closes PauseMenu");
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &next) &&
                    next == b.PauseMenuCalcOrigPc,
                "Cancel close resumes PauseMenu::calc behind the reopened System menu");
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
        Require(detail::MenuShared().Snapshot.PinMenuOpen,
                "Update reads PinMenuOpen from UiMgr + 0xA0");
        detail::MenuShared().Action = pinClose.Action;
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
        Require(!detail::MenuShared().Snapshot.PinMenuOpen && detail::MenuShared().Snapshot.PinMenuActive,
                "PinMenuOpen clears while PinMenuActive stays true during state 4 close anim");
        hookGame.Mem.PutU8(kPinMenuAddr + 0x0DU, 0U);
        hookGame.Mem.PutU8(kPinMenuAddr + 0x0EU, 0U);
        dh.Update(hookGame.Mem, pinCfg);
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
                    rtt.Menu.SystemCursor == 2 && rttRes.HoldsGuest,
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
        detail::MenuShared().Action = {};
        detail::MenuShared().Menu.Open = false;
        detail::MenuShared().Menu.CloseToMinimap = false;
        detail::MenuShared().Snapshot.World = kAlbwFirstDungeonWorld;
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

        // 7o. Irene's Bell Fast Travel invokes UiMgr::canOpenMenu -> PlayerMgr::tryUseBell
        //     -> StateMgr<MainSystem>::changeState(1U), NOT state 4 (Items).
        for (const auto& build : AlbwRuntimeHooks::kKnownBuilds) {
            Require(build.PlayerMgrTryUseBellPc != 0U && build.UiMgrCanOpenWarpPc != 0U,
                    "Every region build table must define PlayerMgr::tryUseBell and UiMgr::canOpenMenu");
        }
        Require(AlbwRuntimeHooks::kMainSystemStateWarp == 1U,
                "MainSystem Fast Travel state must be 1 (Irene's Bell), not 4 (Items)");
        detail::MenuShared().Action = {true, AlbwMenuActionKind::OpenWarp, 0.0F, 0.0F, 0U};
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
        Require(dh.ExecuteHook(AlbwRuntimeHooks::kMenuActionResumePc, st, hookGame.Mem, &warpNext) &&
                    warpNext == b.PauseMenuCalcOrigPc,
                "OpenWarp restores PauseMenu::calc cleanly");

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

        // 7q. RC5 TitleHooks: DefaultTriggersAsShoulders, ButtonMapActionLabels,
        //     46 built-in BootPrewarmTextures, and game font on Settings title only.
        RegisterTitleHooks();
        const auto& hooksReg = StarboardCtr::GetTitleHooks();
        Require(hooksReg.DefaultTriggersAsShoulders &&
                    hooksReg.ButtonMapActionLabels[4] == "L (Boots)" &&
                    hooksReg.ButtonMapActionLabels[5] == "R (Shield)" &&
                    hooksReg.ButtonMapActionLabels[6] == "ZL (Map Out)" &&
                    hooksReg.ButtonMapActionLabels[7] == "ZR (Map In)" &&
                    hooksReg.BootPrewarmTextures.size() == 64U &&
                    hooksReg.MenuTheme.UseGameTitleFont &&
                    !hooksReg.MenuTheme.UseGameOverlayTitleFont &&
                    !hooksReg.MenuTheme.PreferGameBodyFont,
                "TitleHooks configure triggers, button labels, 64 boot prewarm seeds, and Settings-only game title font");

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
                renderedView.Left = -140.0F;
                renderedView.Top = -170.0F;
                renderedView.Size = 512.0F;
                AlbwGuestSnapshot aheadSnap{};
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
                aheadSnap.MapPaneValid = false;
                const auto fallbackPane = AlbwResolveRenderedMapPane(renderedView, aheadSnap);
                Require(ApproxEqual(fallbackPane.OriginX, renderedView.CentreX(), 0.01F) &&
                            ApproxEqual(fallbackPane.OriginY, renderedView.CentreY(), 0.01F) &&
                            ApproxEqual(fallbackPane.ScaleX, 1.0F, 0.01F),
                        "AlbwResolveRenderedMapPane falls back to LowerMarks quad when MapPaneValid is false");
                aheadSnap.MapPaneValid = true;
                aheadSnap.MapZoomState = 1U;
                aheadSnap.MapPaneScaleX = 0.55F;
                aheadSnap.MapPaneScaleY = 0.55F;
                const auto animPane = AlbwResolveRenderedMapPane(renderedView, aheadSnap);
                Require(ApproxEqual(animPane.OriginX, 95.0F, 0.01F) &&
                            ApproxEqual(animPane.OriginY, 74.0F, 0.01F) &&
                            ApproxEqual(animPane.ScaleX, 0.55F, 0.01F),
                        "AlbwResolveRenderedMapPane uses continuous guest MapPane during zoom transition");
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
            Require(AlbwDungeonKeysHudVisible(dk),
                    "Dungeon Keys HUD remains visible while Full Map is open in a dungeon");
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
                Require(wm.Menu.WarpConfirmedLatched && !AlbwWarpDialogHidden(wm),
                        "Exit cover stays active while Gm_SelectWarpPointT closes (zero raw 3DS bar flash)");
                wm.Snapshot.WarpTopUiActive = false;
                Require(AlbwWarpDialogHidden(wm),
                        "Overlay hides cleanly the exact frame Gm_SelectWarpPointT finishes closing");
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

        // End-to-end synthetic 3-area BuildAlbwOverworldLodVirtualRomFsFiles test:
        // verifies 1-hop stripped _low.bch is replaced in-place with FULL .bch and
        // 1-hop NO_LOW areas are injected under *_low.bch / NME="*_low" (isLow=1).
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
        // Minimal BYAML v1 builder helpers for course + stage files.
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
        auto buildCourseByaml = [&]() {
            // Root dict: {"SET": [{"NME": "FieldLight1", "POS": [16,0,16]}, ...]}
            const std::vector<std::string> keys{"NME", "POS", "SET"};
            const std::vector<std::string> strs{"FieldLight1", "FieldLight2", "FieldLight3"};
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
            const std::array<std::array<float, 3>, 3> coords{{{16.0F, 0.0F, 16.0F},
                                                              {48.0F, 0.0F, 16.0F},
                                                              {16.0F, 0.0F, 48.0F}}};
            std::array<uint32_t, 3> dictOffs{};
            for (size_t i = 0U; i < 3U; ++i) {
                const uint32_t posOff = static_cast<uint32_t>(out.size());
                out.push_back(0xC0U); out.push_back(3U); out.push_back(0U); out.push_back(0U);
                out.push_back(0xD2U); out.push_back(0xD2U); out.push_back(0xD2U); out.push_back(0U);
                for (float v : coords[i]) push32(std::bit_cast<uint32_t>(v));
                dictOffs[i] = static_cast<uint32_t>(out.size());
                out.push_back(0xC1U); out.push_back(2U); out.push_back(0U); out.push_back(0U);
                // Entry 0: NME (key 0), String (0xA0), value i
                out.push_back(0U); out.push_back(0U); out.push_back(0U); out.push_back(0xA0U);
                push32(static_cast<uint32_t>(i));
                // Entry 1: POS (key 1), Array (0xC0), posOff
                out.push_back(1U); out.push_back(0U); out.push_back(0U); out.push_back(0xC0U);
                push32(posOff);
            }
            const uint32_t setOff = static_cast<uint32_t>(out.size());
            out.push_back(0xC0U); out.push_back(3U); out.push_back(0U); out.push_back(0U);
            out.push_back(0xC1U); out.push_back(0xC1U); out.push_back(0xC1U); out.push_back(0U);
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
            void Add(std::string path, const std::vector<uint8_t>& data) {
                const uint64_t off = Blob.size();
                Blob.insert(Blob.end(), data.begin(), data.end());
                Files.push_back({std::move(path), off, uint64_t{data.size()}});
            }
        } romfs;
        romfs.Add("/World/Byaml/FieldLight_course.byaml", buildCourseByaml());
        romfs.Add("/World/Byaml/FieldLight1_stage.byaml",
                  buildStageByaml({"fld_o_01", "fld_o_02_low"}));
        romfs.Add("/World/Byaml/FieldLight2_stage.byaml",
                  buildStageByaml({"fld_o_02", "fld_o_01_low", "fld_o_03_low"}));
        romfs.Add("/World/Byaml/FieldLight3_stage.byaml", buildStageByaml({"fld_o_03"}));
        romfs.Add("/Archive/FieldLight1.szs",
                  buildTestSarc({{"World/MapActor/fld_o_01.bch", "FULL1_ORIG_MESH"},
                                 {"World/MapActor/fld_o_02_low.bch", "LOW2_STRIP"}}));
        romfs.Add("/Archive/FieldLight2.szs",
                  buildTestSarc({{"World/MapActor/fld_o_02.bch", "FULL2_DETAIL_MESH"},
                                 {"World/MapActor/fld_o_01_low.bch", "LOW1_STRIP"},
                                 {"World/MapActor/fld_o_03_low.bch", "LOW3_STRIP"}}));
        romfs.Add("/Archive/FieldLight3.szs",
                  buildTestSarc({{"World/MapActor/fld_o_03.bch", "FULL3_DETAIL_MESH"}}));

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
            if (off + dst.size() > r->Blob.size()) return false;
            std::memcpy(dst.data(), r->Blob.data() + off, dst.size());
            return true;
        };
        std::vector<StarboardCtr::TitleVirtualRomFsFile> virtualFiles;
        BuildAlbwOverworldLodVirtualRomFsFiles(reader, virtualFiles);
        const auto findVfile = [&](std::string_view path) -> const StarboardCtr::TitleVirtualRomFsFile* {
            for (const auto& vf : virtualFiles) {
                if (vf.Path == path) return &vf;
            }
            return nullptr;
        };
        const auto* stage1Byaml = findVfile("/World/Byaml/FieldLight1_stage.byaml");
        const auto* area1Szs = findVfile("/Archive/FieldLight1.szs");
        Require(stage1Byaml != nullptr && !stage1Byaml->StaticData.empty(),
                "BuildAlbwOverworldLodVirtualRomFsFiles emits patched FieldLight1_stage.byaml");
        Require(area1Szs != nullptr && static_cast<bool>(area1Szs->LazyGenerator),
                "BuildAlbwOverworldLodVirtualRomFsFiles emits lazy FieldLight1.szs");
        if (stage1Byaml != nullptr && area1Szs != nullptr && area1Szs->LazyGenerator) {
            const std::string_view byamlView(
                reinterpret_cast<const char*>(stage1Byaml->StaticData.data()),
                stage1Byaml->StaticData.size());
            Require(byamlView.find("fld_o_03_low") != std::string_view::npos,
                    "missing 1-hop neighbour injected with _low suffix so ID=25 sets isLow=1");
            std::vector<uint8_t> genSzs;
            const bool genOk = area1Szs->LazyGenerator(
                [&](uint64_t off, std::span<uint8_t> dst) -> bool {
                    return reader.ReadRange(reader.Context, off, dst);
                },
                genSzs);
            Require(genOk && genSzs.size() == area1Szs->VirtualSize,
                    "LazyGenerator synthesizes exact VirtualSize for FieldLight1.szs");
            std::vector<uint8_t> genSarc;
            Require(DecompressAlbwYaz0(genSzs, genSarc), "Synthesized FieldLight1.szs decompresses");
            const std::string_view sarcView(
                reinterpret_cast<const char*>(genSarc.data()), genSarc.size());
            Require(sarcView.find("LOW2_STRIP") != std::string_view::npos &&
                        sarcView.find("FULL2_DETAIL_MESH") == std::string_view::npos,
                    "existing vanilla _low.bch preserved verbatim without full BCH substitution");
            Require(sarcView.find("LOW3_STRIP") != std::string_view::npos &&
                        sarcView.find("FULL3_DETAIL_MESH") == std::string_view::npos,
                    "missing 1-hop neighbour receives authentic _low.bch donor");
        }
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

        // Outer overworld perimeter (e.g. NW Kakariko X=-120) smoothly tapers
        // Very far (0.70x) toward 0.90x so no blue out-of-bounds strip shows.
        const float edgeTan = nativeTan * (1.0F / 0.90F);
        sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, -120.0F);
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset + 8U, 0.0F);
        for (int i = 0; i < 80; ++i) {
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        }
        Require(std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - edgeTan) < 0.003F,
                "Outer world perimeter gently tapers Very far FOV toward 0.90x");
        sim.Mem.PutF32(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataPositionOffset, 0.0F);

        // Title/FileSelect (UiMgr->MainSystem closed 0/0) and Demo (World=8)
        // keep native 1.0x camera framing even when PlayerMgr is populated.
        sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 8U);
        for (int i = 0; i < 80; ++i) {
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        }
        Require(std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - nativeTan) < 0.002F,
                "Demo cutscene scene (World=8) resets camera zoom to native 1.0x");
        sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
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
        sim.Mem.PutU8(kTestMainSys + AlbwRuntimeHooks::kUiWidgetCurStateOffset, 0U);
        sim.Mem.PutU8(kTestMainSys + AlbwRuntimeHooks::kUiWidgetNextStateOffset, 0U);
        for (int i = 0; i < 80; ++i) {
            st.r[0] = lookAt;
            st.r[14] = sim.Build.GameCameraUpdateLookAtRetLr;
            (void)hooks.ExecuteHook(AlbwRuntimeHooks::kCameraZoomHookPc, st, sim.Mem, &nextPc);
        }
        Require(std::fabs(sim.Mem.GetF32(gameCamera + 0xB8U) - nativeTan) < 0.002F,
                "Closed MainSystem (0/0 on Title/FileSelect) keeps native 1.0x zoom");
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
            Require(!labels.Maiamai.empty() && !labels.Skip.empty() &&
                        !labels.Hyrule.empty() && !labels.Lorule.empty(),
                    "AlbwChromeLabelsForLanguage has non-empty Maiamai, Skip, Hyrule, and Lorule labels");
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
        AlbwMenuShared& liveShared = detail::MenuShared();
        liveShared = {};
        kh.Update(kinstaGame.Mem, kcfg);
        Require(liveShared.Snapshot.KinstaTutorialActive && !liveShared.Snapshot.KinstaMapActive &&
                    !liveShared.Snapshot.KinstaMapOpen,
                "ReadUiNavigationState detects Mother Maiamai tutorial indoors before KinstaMap opens");

        // OpenKinstaMap invokes FieldMap::changeState(fieldMap+0x158, 4).
        liveShared.Action = {true, AlbwMenuActionKind::OpenKinstaMap, 0.0F, 0.0F, 0U};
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
        Require(liveShared.Snapshot.KinstaMapActive && !liveShared.Snapshot.KinstaMapOpen,
                "ReadUiNavigationState treats FieldMap state 5 without active widget as opening, not open");

        // Simulate FieldMap reaching state 6 (Kinsta) and KMapLight widget opening.
        kinstaGame.Mem.PutU8(kFMap + AlbwRuntimeHooks::kFieldMapZoomCurOffset,
                             AlbwRuntimeHooks::kFieldMapKinstaState);
        kinstaGame.Mem.PutU8(kKMap + AlbwRuntimeHooks::kUiWidgetCurStateOffset, 1U);
        kh.Update(kinstaGame.Mem, kcfg);
        Require(liveShared.Snapshot.KinstaMapActive && liveShared.Snapshot.KinstaMapOpen,
                "ReadUiNavigationState reports KinstaMapActive and KinstaMapOpen in FieldMap state 6");

        // CloseKinstaMap invokes FieldMap::changeState(fieldMap+0x158, 7).
        liveShared.Action = {true, AlbwMenuActionKind::CloseKinstaMap, 0.0F, 0.0F, 0U};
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
        liveShared.Action = {true, AlbwMenuActionKind::OpenKinstaMap, 0.0F, 0.0F, 0U};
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
        kh.Update(kinstaGame.Mem, kcfg);
        Require(liveShared.Snapshot.ItemTutorialActive,
                "ReadUiNavigationState reports ItemTutorialActive when MainSystem step == 1");
        liveShared.Snapshot.PlayerValid = true;
        liveShared.Snapshot.SlotY = AlbwInv::kLamp;
        liveShared.Menu.Open = false;
        liveShared.Action = {};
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

        // 6. Native Cutscene Skip (Cm_SkipB):
        //    Works both during gameplay and when PlayerValid == false (scene 8 / 38).
        constexpr uint32_t kSkipBtn = 0x0A280000U;
        kinstaGame.Mem.MapRange(kSkipBtn, 0x100U);
        kinstaGame.Mem.PutU32(kUi + AlbwRuntimeHooks::kUiMgrSkipBtnOffset, kSkipBtn);
        kinstaGame.Mem.PutU8(kSkipBtn + AlbwRuntimeHooks::kSkipBtnStateCurOffset,
                             AlbwRuntimeHooks::kSkipBtnWaitState);
        // Drop PlayerValid (maxHp = 0) to prove ReadCutsceneSkipState still runs in scenes 8/38.
        kinstaGame.Mem.PutU8(SyntheticAlbw::kPlayerData + AlbwRuntimeHooks::kPlayerDataMaxHpOffset, 0U);
        kh.Update(kinstaGame.Mem, kcfg);
        Require(!liveShared.Snapshot.PlayerValid && liveShared.Snapshot.CutsceneSkipWaiting &&
                    AlbwCutsceneSkipOverlayVisible(liveShared) && AlbwOverlayVisible(liveShared),
                "CutsceneSkipWaiting is detected and overlay becomes visible even when PlayerValid is false");

        // Pressing A does NOT accidentally skip; pressing (+) queues ConfirmCutsceneSkip.
        StarboardCtr::TitleOverlayInput skipIn{};
        skipIn.Seconds = 20.0;
        skipIn.Pressed = B::A;
        skipIn.Held = B::A;
        (void)AlbwMenuHandleInput(liveShared, skipIn);
        Require(!liveShared.Action.Pending,
                "Pressing A while CutsceneSkipWaiting does not accidentally skip cutscene");
        skipIn.Seconds = 20.1;
        skipIn.Pressed = B::Plus;
        skipIn.Held = B::Plus;
        const auto skipRes = AlbwMenuHandleInput(liveShared, skipIn);
        Require((skipRes.SwallowButtons & B::Plus) != 0U && skipRes.SuppressSubtitleStrip &&
                    liveShared.Action.Pending &&
                    liveShared.Action.Kind == AlbwMenuActionKind::ConfirmCutsceneSkip,
                "Pressing (+) while CutsceneSkipWaiting queues ConfirmCutsceneSkip and suppresses duplicate SubtitleStrip");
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
        Require(!liveShared.Snapshot.MapSwitchAvailable && !liveShared.Snapshot.MapSwitchPeeking,
                "ReadUiNavigationState keeps MapSwitchAvailable false until switch button +0x16 bit 6 is set");
        kinstaGame.Mem.PutU16(kMapSwitchBtn + AlbwRuntimeHooks::kFieldMapSwitchFlagsOffset,
                              AlbwRuntimeHooks::kFieldMapSwitchEnabledBit);
        kinstaGame.Mem.PutU8(kFMap + AlbwRuntimeHooks::kFieldMapSwitchPeekingOffset, 1U);
        kh.Update(kinstaGame.Mem, kcfg);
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

        liveShared = {};
    }

    if (gFailures == 0) {
        std::printf("albw_hooks_tests: all passed\n");
    } else {
        std::fprintf(stderr, "albw_hooks_tests: %d failure(s)\n", gFailures);
    }
    return gFailures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

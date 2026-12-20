#include "albw_runtime_hooks.h"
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
    constexpr std::array<AlbwBuildRegion, 3> kExpectedRegions{
        AlbwBuildRegion::Europe,
        AlbwBuildRegion::NorthAmerica,
        AlbwBuildRegion::Japan,
    };

    for (size_t idx = 0U; idx < 3U; ++idx) {
        SyntheticAlbw sim(idx);
        AlbwRuntimeHooks hooks;
        AlbwRuntimeConfig cfg{};

        hooks.Update(sim.Mem, cfg);
        Require(hooks.GetStats().SignatureChecked && hooks.GetStats().SignatureMatches,
                "known EU/NA/JP build must match signature");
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
    for (size_t idx = 0U; idx < 3U; ++idx) {
        SyntheticAlbw sim(idx);
        AlbwRuntimeHooks hooks;
        AlbwRuntimeConfig cfg{};
        hooks.Update(sim.Mem, cfg);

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

        // Zoomed-out (Far / Very far) uses vertFactor 1.10 and farFactor 1.15.
        cfg.CameraDistanceIndex = 2; // Far
        hooks.Update(sim.Mem, cfg);
        {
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
                                2.50F / AlbwRuntimeHooks::kFrustumVertFactorZoomedOut),
                    "zoomed-out Pre-Cull must divide projL_m01 by kFrustumVertFactorZoomedOut");
            Require(ApproxEqual(sim.Mem.GetF32(SyntheticAlbw::kRenderCamMgr +
                                               AlbwRuntimeHooks::kRenderCamMgrCullFarOffset),
                                4000.0F * AlbwRuntimeHooks::kFrustumFarFactorZoomedOut),
                    "zoomed-out Pre-Cull must multiply mCullFar by kFrustumFarFactorZoomedOut");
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
                                1.50F / AlbwRuntimeHooks::kFrustumHorizFactor),
                    "back-to-back Pre-Cull must NOT double-scale projR_m10");

            st.r[14] = sim.Build.FrustumPath2PostLr;
            Require(hooks.ExecuteHook(AlbwRuntimeHooks::kFrustumHookPc, st, sim.Mem, &next),
                    "Post-Cull after stale recovery succeeds");
            Require(sim.Mem.GetU32(SyntheticAlbw::kRenderCamStereo +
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
                kAlbwDisplayControlSettingRows[0].Options.size() == 4U &&
                kAlbwDisplayControlSettingRows[0].Options[0].Name == "Normal" &&
                !kAlbwDisplayControlSettingRows[0].Options[0].FileValue.has_value() &&
                kAlbwDisplayControlSettingRows[0].Options[1].Name == "Close" &&
                kAlbwDisplayControlSettingRows[0].Options[1].FileValue == "close" &&
                kAlbwDisplayControlSettingRows[0].Options[2].Name == "Far" &&
                kAlbwDisplayControlSettingRows[0].Options[2].FileValue == "far" &&
                kAlbwDisplayControlSettingRows[0].Options[3].Name == "Very far" &&
                kAlbwDisplayControlSettingRows[0].Options[3].FileValue == "very_far",
            "camera_distance setting spec must match expected options and Camera category");

    for (size_t idx = 0U; idx < 3U; ++idx) {
        SyntheticAlbw sim(idx);
        AlbwRuntimeHooks hooks;
        AlbwRuntimeConfig cfg{};
        // In 16:9 widescreen mode, Normal applies the subtle 1.028x edge guard
        // (hiding 6-7 px region-mesh edge slivers); when widescreen is disabled,
        // Normal is 1.00x and leaves LookAtCamera::vtable[4] untouched.
        cfg.CameraDistanceIndex = 0; // Normal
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

        // Test Close (1.15), Far (0.88), Very far (0.80).
        constexpr std::array<std::pair<int, float>, 3> kPresets{{
            {1, 1.15F},
            {2, 0.88F},
            {3, 0.80F},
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

        // Now zoomed out at Very far (scale = 1.25). Test all 4 auto-reset conditions!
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

        // 1a. EventMgr active count > 0 -> resets to 1.0x.
        sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 1);
        runCameraTicks(45);
        Require(ApproxEqual(hooks.SmoothDistScale(), 1.0F, 1e-4F),
                "EventMgr active count > 0 must auto-reset camera to 1.0x");
        sim.Mem.PutS32(SyntheticAlbw::kEventMgr + AlbwRuntimeHooks::kEventMgrActiveCountOffset, 0);
        runCameraTicks(45);
        Require(ApproxEqual(hooks.SmoothDistScale(), 1.25F, 1e-4F),
                "ending EventMgr cutscene resumes Very far 1.25x scale");

        // 1b. EventMgr slot[14] active flag != 0 -> resets to 1.0x.
        const uint32_t lastSlot = SyntheticAlbw::kEventSlotBase + 14U * 0x200U;
        sim.Mem.PutU8(lastSlot + AlbwRuntimeHooks::kEventSlotActiveFlagOffset, 1U);
        runCameraTicks(45);
        Require(ApproxEqual(hooks.SmoothDistScale(), 1.0F, 1e-4F),
                "EventMgr slot 14 active flag must auto-reset camera to 1.0x");
        sim.Mem.PutU8(lastSlot + AlbwRuntimeHooks::kEventSlotActiveFlagOffset, 0U);
        runCameraTicks(45);
        Require(ApproxEqual(hooks.SmoothDistScale(), 1.25F, 1e-4F),
                "clearing EventMgr slot flag resumes Very far 1.25x scale");

        // 2. CameraStateMgr special camera (current != normal) -> resets to 1.0x.
        sim.Mem.PutU32(SyntheticAlbw::kCameraStateMgr +
                           AlbwRuntimeHooks::kCameraStateMgrCurrentOffset,
                       0x0A009999U);
        runCameraTicks(45);
        Require(ApproxEqual(hooks.SmoothDistScale(), 1.0F, 1e-4F),
                "non-normal CameraStateMgr state must auto-reset camera to 1.0x");
        sim.Mem.PutU32(SyntheticAlbw::kCameraStateMgr +
                           AlbwRuntimeHooks::kCameraStateMgrCurrentOffset,
                       0x0A001000U);
        runCameraTicks(45);
        Require(ApproxEqual(hooks.SmoothDistScale(), 1.25F, 1e-4F),
                "normal CameraStateMgr state resumes Very far 1.25x scale");

        // 3. Octoball Derby (StageMgr world == 1 && area == 38) -> resets to 1.0x.
        sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 0U);
        sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 38);
        runCameraTicks(10);
        Require(ApproxEqual(hooks.SmoothDistScale(), 1.25F, 1e-4F),
                "Hyrule area 38 (world == 0) must NOT trigger Octoball Derby auto-reset");
        sim.Mem.PutU8(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrWorldOffset, 1U);
        runCameraTicks(45);
        Require(ApproxEqual(hooks.SmoothDistScale(), 1.0F, 1e-4F),
                "Octoball Derby (FieldDark38: world==1, area==38) must auto-reset to 1.0x");
        sim.Mem.PutS32(SyntheticAlbw::kStageMgr + AlbwRuntimeHooks::kStageMgrAreaOffset, 37);
        runCameraTicks(45);
        Require(ApproxEqual(hooks.SmoothDistScale(), 1.25F, 1e-4F),
                "leaving Octoball Derby resumes Very far 1.25x scale");

        // 4a. Wall-merge camera flag (camera + 0x1F4 != 0) -> resets to 1.0x.
        sim.Mem.PutU32(SyntheticAlbw::kGameCamera +
                           AlbwRuntimeHooks::kGameCameraWallMergeFlagOffset,
                       1U);
        runCameraTicks(45);
        Require(ApproxEqual(hooks.SmoothDistScale(), 1.0F, 1e-4F),
                "camera wall-merge flag must auto-reset camera to 1.0x");
        sim.Mem.PutU32(SyntheticAlbw::kGameCamera +
                           AlbwRuntimeHooks::kGameCameraWallMergeFlagOffset,
                       0U);
        runCameraTicks(45);
        Require(ApproxEqual(hooks.SmoothDistScale(), 1.25F, 1e-4F),
                "clearing camera wall-merge flag resumes Very far 1.25x scale");

        // 4b. PlayerAction::ActionId == 68 or 69 -> resets to 1.0x.
        for (int16_t mergeId : {int16_t{68}, int16_t{69}}) {
            sim.Mem.PutS16(SyntheticAlbw::kPlayerAction +
                               AlbwRuntimeHooks::kPlayerActionIdOffset,
                           mergeId);
            runCameraTicks(45);
            Require(ApproxEqual(hooks.SmoothDistScale(), 1.0F, 1e-4F),
                    "PlayerAction wall-merge 68/69 must auto-reset camera to 1.0x");
            sim.Mem.PutS16(SyntheticAlbw::kPlayerAction +
                               AlbwRuntimeHooks::kPlayerActionIdOffset,
                           0);
            runCameraTicks(45);
            Require(ApproxEqual(hooks.SmoothDistScale(), 1.25F, 1e-4F),
                    "exiting PlayerAction wall-merge resumes Very far 1.25x scale");
        }

        // Switching back to Normal keeps vtable[4] patched until smoothDistScale settles to 1.0x,
        // then restores original LookAtCamera::doUpdateMatrix PC cleanly.
        cfg.CameraDistanceIndex = 0; // Normal
        hooks.Update(sim.Mem, cfg);
        Require(hooks.GetStats().CameraZoomHookPatched &&
                    sim.Mem.GetU32(sim.Build.LookAtCameraDoUpdateMatrixSlot) ==
                        AlbwRuntimeHooks::kCameraZoomHookPc,
                "returning to Normal keeps vtable[4] patched while smooth scale is settling");
        runCameraTicks(45);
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

        // Entering wall-merge (0 -> 68) fires WarpShimmer; transitioning 68 <-> 69 does NOT re-fire!
        triggerAction(0);
        triggerAction(68);
        Require(RumbleRecorder::Events.size() == 1U &&
                    RumbleRecorder::Events[0].Preset == HdRumblePreset::WarpShimmer &&
                    ApproxEqual(RumbleRecorder::Events[0].Left, 0.70F),
                "entering wall-merge (0 -> 68) must emit WarpShimmer at 0.70");
        triggerAction(69);
        Require(RumbleRecorder::Events.empty(),
                "transitioning 68 -> 69 while already wall-merged must not re-emit WarpShimmer");
        triggerAction(68);
        Require(RumbleRecorder::Events.empty(),
                "transitioning 69 -> 68 while already wall-merged must not re-emit WarpShimmer");
        triggerAction(0);
        triggerAction(69);
        Require(RumbleRecorder::Events.size() == 1U &&
                    RumbleRecorder::Events[0].Preset == HdRumblePreset::WarpShimmer &&
                    ApproxEqual(RumbleRecorder::Events[0].Left, 0.70F),
                "re-entering wall-merge (0 -> 69) must emit WarpShimmer at 0.70");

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
                p.OverlayBootLayout.UnDimBottomFraction >= 0.32F &&
                p.OverlayBootLayout.HideFooterLegend,
            "File Select boot modal must sit top-aligned above the unobstructed bottom Save Preview bar");
    Require(p.BottomScreenOverlayBootEnterFrames >= 4U && p.BottomScreenOverlayBootEnterFrames <= 10U &&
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
    Require(p.UpperHudRegions[4].RequireLowerHudPresent,
            "Bottom-right A-prompt region must require lower HUD presence");
    // Off-bottom sliding hearts/halo and stamina suppress catch regions (indices 6, 7)
    // must drop sliding artifacts past y=241 without touching wide dialogue overlays.
    Require(p.UpperHudRegionCount >= 8U &&
                p.UpperHudRegions[6].Action == Sm3dlNativeGame::UpperHudAction::Suppress &&
                p.UpperHudRegions[6].SuppressDuringWideOverlay &&
                p.UpperHudRegions[6].SrcBottom >= 300.0F &&
                p.UpperHudRegions[7].Action == Sm3dlNativeGame::UpperHudAction::Suppress &&
                p.UpperHudRegions[7].SuppressDuringWideOverlay &&
                p.UpperHudRegions[7].SrcBottom >= 320.0F,
            "Off-bottom sliding hearts and stamina catch regions must suppress during gameplay only");
    // Y/X slots require Rupees anchor HUD presence so wide story subtitles never leak top-right.
    Require(p.LowerHudRegionCount == 3U &&
                !p.LowerHudRegions[0].CountsForHudPresence && p.LowerHudRegions[0].RequireHudPresence &&
                !p.LowerHudRegions[1].CountsForHudPresence && p.LowerHudRegions[1].RequireHudPresence &&
                p.LowerHudRegions[2].CountsForHudPresence && !p.LowerHudRegions[2].RequireHudPresence,
            "Lower HUD Y/X slots must gate on Rupee anchor HUD presence");
    // Subtitle strip must precede AutoModal, require no upper overlay, stay
    // dialogue-sized (0.62x) with no flashing dark backdrop, and cover full width.
    Require(p.LowerAutoModeRuleCount >= 3U &&
                p.LowerAutoModeRules[0].Action == Sm3dlNativeGame::LowerScreenAutoAction::SubtitleStrip &&
                p.LowerAutoModeRules[0].RequireUpperOverlay && !p.LowerAutoModeRules[0].RequireNoUpperOverlay &&
                p.LowerAutoModeRules[0].SubtitleSpec.MaxDrawHeight <= 30.0F &&
                p.LowerAutoModeRules[0].SubtitleSpec.MaxDrawWidth <= 110.0F &&
                !p.LowerAutoModeRules[0].SubtitleSpec.DrawBackdropBar,
            "The title prompt rule lifts only small prompt glyphs and only under the title logo");
    Require(p.LowerAutoModeRules[1].Action == Sm3dlNativeGame::LowerScreenAutoAction::SubtitleStrip &&
                p.LowerAutoModeRules[2].Action == Sm3dlNativeGame::LowerScreenAutoAction::AutoModal &&
                p.LowerAutoModeRules[1].RequireNoUpperOverlay && !p.LowerAutoModeRules[1].RequireUpperOverlay &&
                p.LowerAutoModeRules[1].EnterStreak > p.LowerAutoModeRules[2].EnterStreak &&
                p.LowerAutoModeRules[1].HoldsOffAutoModal && !p.LowerAutoModeRules[0].HoldsOffAutoModal,
            "SubtitleStrip rule must precede AutoModal, require no upper overlay, and not preempt File Select");
    const auto& sub = p.LowerAutoModeRules[1].SubtitleSpec;
    const float twoLineBottom = sub.TargetBottomY + (147.5F - sub.SrcBottom) * sub.Scale;
    const float threeLineBottom = sub.TargetBottomY + (162.0F - sub.SrcBottom) * sub.Scale;
    Require(!sub.DrawBackdropBar && ApproxEqual(sub.Scale, 0.62F) &&
                sub.SrcLeft <= 2.0F && sub.SrcRight >= 318.0F &&
                // One glyph batch of a caption can span all three of its lines.
                sub.MaxDrawHeight >= sub.SrcBottom - sub.SrcTop && sub.OutlinePixels > 0.0F &&
                twoLineBottom >= 200.0F && threeLineBottom <= 236.0F,
            "Subtitle strip must be backdrop-free, full-width, outlined, dialogue-sized (0.62x) at the bottom");
}

// --- Native menu / minimap -------------------------------------------------

struct RecordingCanvas final : StarboardCtr::TitleOverlayCanvas {
    float W = 1280.0F;
    float H = 720.0F;
    int Fills = 0;
    int Texts = 0;
    int Images = 0;
    int Glyphs = 0;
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
    void ButtonGlyph(uint32_t, float, float, float, float) override { ++Glyphs; }
    void ScreenRegion(const StarboardCtr::TitleOverlayScreenRegion& region) override {
        Regions.push_back(region);
    }
    [[nodiscard]] bool Has(std::string_view text) const {
        for (const auto& s : Strings) {
            if (s == text) return true;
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
        shared.Menu.PlusHeldSinceOpen = false;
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

    // + opens on Items and holds the game.
    in.Pressed = in.Held = B::Plus;
    r = AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Open && shared.Menu.Tab == AlbwMenuTab::Items && !r.HoldsGuest &&
                (r.SwallowButtons & (B::A | B::B | B::Y | B::Plus)) == (B::A | B::B | B::Y | B::Plus),
            "+ opens the Items tab and takes the pad; the game goes on");
    Require(shared.Menu.ShownY == AlbwInv::kBow && shared.Menu.ShownX == AlbwInv::kNone,
            "The menu opens showing the game's Y / X");

    // R / L cycle tabs; ZR is the Map tab's own and turns no page.
    in.Pressed = in.Held = B::R;
    (void)AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Tab == AlbwMenuTab::Gear, "R goes to Gear");
    in.Pressed = in.Held = B::R | B::ZR;
    (void)AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Tab == AlbwMenuTab::Map, "ZR + R is one step, to Map");
    in.Pressed = in.Held = B::R;
    (void)AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Tab == AlbwMenuTab::Items, "R wraps to Items");
    in.Pressed = in.Held = B::L;
    (void)AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Tab == AlbwMenuTab::Map, "L wraps to Map");
    // Y on the Map tab assigns nothing.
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

    // Drawing: the menu and the minimap.
    RecordingCanvas canvas;
    shared.Menu.Tab = AlbwMenuTab::Items;
    shared.Menu.Cursor = 9;
    detail::DrawMenu(canvas, shared, 2.0);
    Require(canvas.Has("Items") && canvas.Has("Gear") && canvas.Has("Map") && canvas.Images >= 2 &&
                canvas.Regions.empty(),
            "The Items tab draws the tabs and the icons");
    Require(canvas.Has("Lamp") && !canvas.Has("Equip your items.") && canvas.Has("Close") &&
                !canvas.Has("Back") && !canvas.Has("Hold: Pause") && !canvas.Has("Rented from Ravio"),
            "Over an owned item the banner carries the game's name for it, and nothing else of ours is written");
    {
        RecordingCanvas emptyCanvas;
        shared.Menu.Cursor = 14; // empty cell
        detail::DrawMenu(emptyCanvas, shared, 2.0);
        Require(emptyCanvas.Has("Equip your items.") && !emptyCanvas.Has("Lamp"),
                "Over an empty cell the banner carries the game's own line for the page");
        shared.Menu.Cursor = 2; // Hookshot, not owned
        RecordingCanvas unownedCanvas;
        detail::DrawMenu(unownedCanvas, shared, 2.0);
        Require(unownedCanvas.Has("Equip your items.") && !unownedCanvas.Has("Hookshot"),
                "An item that is not owned is not named");
        shared.Menu.Cursor = 9;
    }
    for (const std::string& text : canvas.Strings) {
        Require(text.size() <= 17U, "No sentence of ours is drawn on the Items tab");
    }
    RecordingCanvas gearCanvas;
    shared.Menu.Tab = AlbwMenuTab::Gear;
    shared.Snapshot.Inventory[AlbwInv::kSword] = 3U;
    shared.Snapshot.Inventory[AlbwInv::kTunic] = 2U;
    shared.Snapshot.Hp = 20U;
    shared.Snapshot.MaxHp = 24U;
    shared.Snapshot.Rupees = 345U;
    detail::DrawMenu(gearCanvas, shared, 2.0);
    {
        bool masterSword = false;
        bool forgottenSword = false;
        bool tunic = false;
        for (const auto& slot : AlbwGearSlots(shared.Snapshot)) {
            masterSword = masterSword || (slot.Owned && slot.Spec->Name == "Master Sword");
            forgottenSword = forgottenSword || slot.Spec->Name == "Forgotten Sword";
            tunic = tunic || (slot.Owned && slot.Spec->Name == "Green Tunic");
        }
        Require(masterSword && !forgottenSword && tunic, "The Gear tab holds the best owned version of each piece");
    }
    Require(gearCanvas.Has("345") && gearCanvas.Has("Master Sword") && !gearCanvas.Has("View your gear.") &&
                gearCanvas.Has("Close") && gearCanvas.Images >= 2 && !gearCanvas.Has("Green Tunic"),
            "The Gear tab draws icons, the Rupee count and the name of the piece under the cursor only");
    {
        const auto slots = AlbwGearSlots(shared.Snapshot);
        int unowned = -1;
        for (size_t i = 0U; i < slots.size(); ++i) {
            if (!slots[i].Owned) {
                unowned = static_cast<int>(i);
                break;
            }
        }
        Require(unowned >= 0, "The test snapshot leaves a gear cell empty");
        const int before = shared.Menu.GearCursor;
        shared.Menu.GearCursor = unowned;
        RecordingCanvas emptyGear;
        detail::DrawMenu(emptyGear, shared, 2.0);
        Require(emptyGear.Has("View your gear.") && !emptyGear.Has("Master Sword"),
                "Over an empty gear cell the banner carries the game's own line");
        shared.Menu.GearCursor = before;
    }
    for (const std::string& text : gearCanvas.Strings) {
        Require(text.size() <= 15U, "No sentence of ours is drawn on the Gear tab");
    }
    {
        // Bottles show what they hold; the empty bottle keeps its own name.
        AlbwGuestSnapshot bottles{};
        bottles.Bottles = {0U, 5U, 3U, 13U, 200U};
        Require(AlbwBottleContentFor(bottles, AlbwInv::kBottleFirst) == nullptr &&
                    AlbwBottleContentFor(bottles, AlbwInv::kBottleFirst + 1U)->Name == "Fairy" &&
                    AlbwBottleContentFor(bottles, AlbwInv::kBottleFirst + 2U)->Icon == "II_BinPurple32_00" &&
                    AlbwBottleContentFor(bottles, AlbwInv::kBottleFirst + 3U)->Name == "Premium Milk" &&
                    AlbwBottleContentFor(bottles, AlbwInv::kBottleLast) == nullptr &&
                    AlbwBottleContentFor(bottles, AlbwInv::kBow) == nullptr,
                "Bottle contents map to the game's names and icons; unknown numbers fall back to the bottle");
        // The gear board counts Maiamais and monster parts once there are any.
        RecordingCanvas countCanvas;
        shared.Snapshot.Maiamais = 17U;
        shared.Snapshot.MonsterHorns = 4U;
        detail::DrawMenu(countCanvas, shared, 2.0);
        RecordingCanvas noCountCanvas;
        shared.Snapshot.Maiamais = 0U;
        shared.Snapshot.MonsterHorns = 0U;
        detail::DrawMenu(noCountCanvas, shared, 2.0);
        Require(!noCountCanvas.Has("17") && !noCountCanvas.Has("0"), "A counter at zero is left out");
        Require(countCanvas.Has("17") == countCanvas.Has("4"), "Counters are drawn together with their pictures");
    }
    RecordingCanvas mapCanvas;
    shared.Menu.Tab = AlbwMenuTab::Map;
    detail::DrawMenu(mapCanvas, shared, 2.0);
    Require(mapCanvas.Regions.size() == 1U && mapCanvas.Regions[0].Valid() && !mapCanvas.Regions[0].Round &&
                mapCanvas.Regions[0].SourceBottom <= 216U,
            "The Map tab shows the game's own map picture without its touch tab bar");
    Require(mapCanvas.Regions[0].SourceLeft == kAlbwMapScrollLeft && mapCanvas.Regions[0].SourceRight > 240U,
            "The picture is the whole map scroll: magnifier, pin holder and map");
    Require(mapCanvas.Has("Close") && !mapCanvas.Has("Minimap") && !mapCanvas.Has("Zoom / Pins") &&
                !mapCanvas.Has("Hyrule") && !mapCanvas.Has("Touch Screen"),
            "The Map tab has the Close bar and nothing of ours written around the map");
    for (const std::string& text : mapCanvas.Strings) {
        Require(text == "Items" || text == "Gear" || text == "Map" || text == "Pause" || text == "Close",
                "Only the game's own page names and Close are written on the Map tab");
    }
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
    Require(source.Left == -397.0F && source.Right == -321.0F && source.Top == 974.0F && source.Bottom == 1050.0F,
            "The minimap stays centred on the player past the edge of the map");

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
    Require(shared.Menu.GearCursor == 1, "Right navigates Gear tab cursor");
    {
        // The Gear grid has one cell per kind of gear, owned or not.
        AlbwGuestSnapshot none{};
        none.PlayerValid = true;
        const auto empty = AlbwGearSlots(none);
        Require(empty.size() == 14U, "The Gear grid has one cell per kind of gear");
        for (const AlbwGearSlot& slot : empty) {
            Require(slot.Spec != nullptr && !slot.Owned, "Nothing is owned in an empty inventory");
        }
        AlbwGuestSnapshot some = none;
        some.Inventory[AlbwInv::kSword] = 3U;
        some.Inventory[AlbwInv::kOreFirst + 2U] = 1U;
        const auto slots = AlbwGearSlots(some);
        Require(slots.size() == empty.size() && slots.front().Owned &&
                    slots.front().Spec->Name == "Master Sword" && slots.back().Owned &&
                    slots.back().Spec->Item == AlbwInv::kOreFirst && !slots[1].Owned,
                "Owned gear shows its highest reached form in its fixed cell");
        shared.Menu.GearCursor = 0;
        in.Held = in.Repeated = B::Down;
        (void)AlbwMenuHandleInput(shared, in);
        Require(shared.Menu.GearCursor == kAlbwGearColumns, "Down moves one row in the Gear grid");
        in.Held = in.Repeated = B::Left;
        (void)AlbwMenuHandleInput(shared, in);
        Require(shared.Menu.GearCursor == kAlbwGearColumns - 1, "Left steps back through the Gear grid");
    }
}

void TestNativeMenuPauseHold() {
    namespace B = StarboardCtr::TitleOverlayButton;
    AlbwMenuShared shared{};
    shared.Snapshot.PlayerValid = true;
    StarboardCtr::TitleOverlayInput in{};
    in.Seconds = 1.0;
    in.Pressed = in.Held = B::Plus;
    auto r = AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Open && !r.HoldsGuest && (r.SwallowButtons & B::Plus) != 0U && r.ReleaseButtons == 0U,
            "+ opens the menu and is swallowed");
    // Still held, below the hold time: the menu stays.
    in.Pressed = 0U;
    in.Seconds = 1.0 + kAlbwPauseHoldSeconds * 0.5;
    r = AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Open && !r.HoldsGuest && r.ReleaseButtons == 0U, "A short + hold keeps the menu");
    // Held past the hold time: the menu closes and + goes on to the game.
    in.Seconds = 1.0 + kAlbwPauseHoldSeconds + 0.01;
    r = AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open && !r.HoldsGuest && r.ReleaseButtons == B::Plus &&
                (r.SwallowButtons & B::Plus) == 0U,
            "A long + hold closes the menu and hands + to the game");
    in.Seconds += 0.1;
    r = AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open && (r.SwallowButtons & B::Plus) == 0U && (r.SwallowButtons & B::Minus) != 0U,
            "The handed-on hold stays the game's until released");
    // Released, then a new tap: the menu's again.
    in.Held = 0U;
    in.Seconds += 0.1;
    r = AlbwMenuHandleInput(shared, in);
    Require((r.SwallowButtons & B::Plus) != 0U, "After release + is the menu's again");
    in.Pressed = in.Held = B::Plus;
    in.Seconds += 0.1;
    r = AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Open, "A new + press opens the menu");
    // A tap (released before the hold time) never reaches the game.
    in.Pressed = in.Held = 0U;
    in.Seconds += kAlbwPauseHoldSeconds + 1.0;
    r = AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Open && r.ReleaseButtons == 0U, "A released + never turns into a hold");
    // + again while the menu is open: the menu closes and the game gets that
    // press, which opens its own pause screen (Continue / Quit).
    in.Pressed = in.Held = B::Plus;
    in.Seconds += 0.1;
    r = AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open && !r.HoldsGuest && r.ReleaseButtons == B::Plus &&
                (r.SwallowButtons & B::Plus) == 0U,
            "+ again closes the menu and hands the press to the game's pause screen");
    in.Pressed = 0U;
    in.Seconds += 0.1;
    r = AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open && (r.SwallowButtons & B::Plus) == 0U,
            "and the menu does not reopen while that + is held");
    // Opened with -: holding it does nothing more.
    AlbwMenuShared other{};
    other.Snapshot.PlayerValid = true;
    in = {};
    in.Seconds = 5.0;
    in.Pressed = in.Held = B::Minus;
    r = AlbwMenuHandleInput(other, in);
    in.Pressed = 0U;
    in.Seconds = 7.0;
    r = AlbwMenuHandleInput(other, in);
    Require(other.Menu.Open && other.Menu.Tab == AlbwMenuTab::Map && r.ReleaseButtons == 0U,
            "Holding - keeps the map open");
}

// The game's map as the runtime's draw probes report it: the picture, its
// zoom, the pins and the cross, and where those land on the round minimap.
void TestNativeMenuMapMarks() {
    using Input = StarboardCtr::TitleOverlayInput;
    const auto profile = SelectProfile(0x00040000000EC400ULL);
    Require(profile.LowerDrawProbeCount == 4U &&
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
                !profile.LowerDrawProbes[kAlbwProbeMapObjective].AcceptsSize(28.8F, 28.8F),
            "The profile asks for the map picture, pins, the cross and the shade, in the order the menu reads them");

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
        Input swollen = in;
        swollen.LowerMarks[2] = {kAlbwProbeMapObjective, 217.0F, 81.0F, 233.0F, 97.0F};
        const AlbwMapView swollenView = AlbwReadMapView(swollen, hyrule, 12.0F, 50.5F);
        Require(swollenView.MarkCount == 2U && swollenView.Marks[1].Kind == AlbwMapMarkKind::Objective &&
                    ApproxEqual(swollenView.Marks[1].X, 225.0F - 145.0F),
                "The cross is still the cross when it swells to the size of an icon");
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
    Require(canvas.Regions.size() == 2U && canvas.Regions[1].Valid() && canvas.Regions[1].Round &&
                canvas.Discs.size() == plainDiscs,
            "The cross past the rim is the game's own, in a lens; the pin inside is left to the game's picture");
    {
        const auto& mini = canvas.Regions[0];
        const auto& glass = canvas.Regions[1];
        const float cx = mini.Target.X + mini.Target.W * 0.5F;
        const float cy = mini.Target.Y + mini.Target.H * 0.5F;
        const float gx = glass.Target.X + glass.Target.W * 0.5F;
        const float gy = glass.Target.Y + glass.Target.H * 0.5F;
        Require(gx > cx && gy < cy && std::fabs(std::hypot(gx - cx, gy - cy) - mini.Target.W * 0.5F) < 0.5F,
                "The lens sits on the rim towards the cross");
        Require(ApproxEqual(0.5F * (glass.SourceLeft + glass.SourceRight), 225.0F) &&
                    ApproxEqual(0.5F * (glass.SourceTop + glass.SourceBottom), 89.0F) &&
                    ApproxEqual(glass.SourceRight - glass.SourceLeft, 2.0F * detail::kAlbwMinimapLensHalf),
                "The lens shows the cross where the game drew it");
        Require(canvas.Triangles > 0, "The rim leaves room for the lens");
    }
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
    Require(withPin.Discs.size() == plainDiscs + 4U && withPin.Regions.size() == 2U,
            "A pin past the rim is drawn as a pin head on it");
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
        // At the western edge of the map the minimap stays centred on the
        // player and paints over what lies beyond the map.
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
                    edgeCanvas.Triangles > 4,
                "At the map's edge the minimap is still centred on the player, the far half painted over");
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
    Require(zoomedView.Zoomed() && ApproxEqual(zoomedView.Zoom(), 8.0F / 3.0F) &&
                std::fabs(zoomedView.X(145.0F + 12.0F * 0.715F) - 145.0F) < 1.0F &&
                std::fabs(zoomedView.Y(104.0F + 50.5F * 0.715F) - 104.0F) < 1.0F,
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
    Require(std::fabs(shared.Menu.MapCursorX - 154.08F) < 0.5F && std::fabs(shared.Menu.MapCursorY - 138.6F) < 0.5F,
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

    // X takes a pin out of the holder and carries it on the pointer.
    shared.Serial = 100U;
    in.Held = in.Pressed = B::X;
    in.Seconds += 0.02;
    r = AlbwMenuHandleInput(shared, in);
    Require(r.GuestTouch && r.GuestTouchX == kAlbwMapPinHolderX && r.GuestTouchY == kAlbwMapPinHolderY,
            "X first touches the pin holder");
    in.Pressed = 0U;
    shared.Serial = 101U;
    in.Seconds += 0.02;
    r = AlbwMenuHandleInput(shared, in);
    Require(r.GuestTouch && r.GuestTouchX == kAlbwMapPinHolderX, "until the game has seen the pin taken");
    shared.Serial = 102U;
    in.Seconds += 0.02;
    r = AlbwMenuHandleInput(shared, in);
    Require(r.GuestTouch && r.GuestTouchX == 150U && r.GuestTouchY == 100U, "then the pin follows the pointer");
    in.StickX = 1.0F;
    in.Seconds += 0.04;
    r = AlbwMenuHandleInput(shared, in);
    Require(r.GuestTouch && r.GuestTouchX == 156U, "and moves with it while X is held");
    in.StickX = 0.0F;
    in.Held = 0U;
    in.Seconds += 0.02;
    r = AlbwMenuHandleInput(shared, in);
    Require(!r.GuestTouch && !shared.Menu.MapPinHeld, "Letting go of X drops the pin there");

    // ZL / ZR press the magnifier and turn no page.
    in.Held = in.Pressed = B::ZR;
    in.Seconds += 0.02;
    r = AlbwMenuHandleInput(shared, in);
    Require(r.GuestTouch && r.GuestTouchX == kAlbwMapZoomX && r.GuestTouchY == kAlbwMapZoomY &&
                shared.Menu.Tab == AlbwMenuTab::Map,
            "ZR presses the map's magnifier");
    in.Held = in.Pressed = B::ZL;
    in.Seconds += 0.02;
    r = AlbwMenuHandleInput(shared, in);
    Require(r.GuestTouch && r.GuestTouchX == kAlbwMapZoomX && shared.Menu.Tab == AlbwMenuTab::Map,
            "and so does ZL");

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

    // A finger on a page's name turns to it; the game is held again there.
    in.PointerDown = true;
    in.PointerX = (layout.Tabs[1].X + layout.Tabs[1].W * 0.5F) / 1280.0F;
    in.PointerY = (layout.Tabs[1].Y + layout.Tabs[1].H * 0.5F) / 720.0F;
    in.Seconds = 30.12;
    r = AlbwMenuHandleInput(shared, in);
    Require(shared.Menu.Tab == AlbwMenuTab::Items && !shared.Menu.MapLive && !r.HoldsGuest && !r.GuestTouch,
            "A finger on Items turns to it and lets go of the game's map");
    in.PointerDown = false;
    in.Seconds = 30.14;
    (void)AlbwMenuHandleInput(shared, in);
    in.PointerDown = true;
    // The Items page is shorter than the Map page: its Close bar is higher.
    const AlbwMenuLayout itemsLayout = AlbwComputeMenuLayout(1280.0F, 720.0F, 0, AlbwMenuTab::Items);
    Require(itemsLayout.Bar.Y < layout.Bar.Y && itemsLayout.Panel.Y == layout.Panel.Y &&
                layout.MapRect.H > 540.0F && layout.Panel.Y + layout.Panel.H <= 712.0F,
            "The Map page takes most of the screen; the other pages leave room for their banner");
    in.PointerX = (itemsLayout.Bar.X + itemsLayout.Bar.W * 0.5F) / 1280.0F;
    in.PointerY = (itemsLayout.Bar.Y + itemsLayout.Bar.H * 0.5F) / 720.0F;
    in.Seconds = 30.16;
    r = AlbwMenuHandleInput(shared, in);
    Require(!shared.Menu.Open, "A finger on the Close bar closes the menu");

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

    // L from a live map turns the page and the game is held again.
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
    in.Pressed = in.Held = B::L;
    in.Seconds = 50.2;
    r = AlbwMenuHandleInput(paged, in);
    Require(paged.Menu.Tab == AlbwMenuTab::Gear && !paged.Menu.MapLive && !r.HoldsGuest && !r.GuestTouch,
            "L turns to Gear and lets go of the game's map");
    {
        // L / R turn the pages every time, round and round: Map, Items, Gear.
        AlbwMenuShared pages = shared;
        pages.Menu = {};
        auto page = in;
        page.Seconds = 60.0;
        page.Pressed = page.Held = B::Minus;
        (void)AlbwMenuHandleInput(pages, page);
        constexpr std::array<AlbwMenuTab, 7> kRight{AlbwMenuTab::Items, AlbwMenuTab::Gear, AlbwMenuTab::Map,
                                                    AlbwMenuTab::Items, AlbwMenuTab::Gear, AlbwMenuTab::Map,
                                                    AlbwMenuTab::Items};
        for (const AlbwMenuTab expected : kRight) {
            page.Seconds += 0.1;
            page.Pressed = page.Held = B::R;
            (void)AlbwMenuHandleInput(pages, page);
            page.Seconds += 0.1;
            page.Pressed = 0U;
            (void)AlbwMenuHandleInput(pages, page);
            page.Held = 0U;
            (void)AlbwMenuHandleInput(pages, page);
            Require(pages.Menu.Open && pages.Menu.Tab == expected, "R turns one page to the right, every press");
        }
        constexpr std::array<AlbwMenuTab, 4> kLeft{AlbwMenuTab::Map, AlbwMenuTab::Gear, AlbwMenuTab::Items,
                                                   AlbwMenuTab::Map};
        for (const AlbwMenuTab expected : kLeft) {
            page.Seconds += 0.1;
            page.Pressed = page.Held = B::L;
            (void)AlbwMenuHandleInput(pages, page);
            page.Pressed = page.Held = 0U;
            (void)AlbwMenuHandleInput(pages, page);
            Require(pages.Menu.Open && pages.Menu.Tab == expected, "L turns one page to the left, every press");
        }
        // B on the Map tab: the map goes back into the corner minimap.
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
        // Closing another page has no flight.
        page.Pressed = page.Held = B::Plus;
        (void)AlbwMenuHandleInput(pages, page);
        page.Pressed = page.Held = 0U;
        (void)AlbwMenuHandleInput(pages, page);
        page.Seconds += 1.0;
        page.Pressed = page.Held = B::B;
        (void)AlbwMenuHandleInput(pages, page);
        Require(!pages.Menu.Open && !pages.Menu.CloseToMinimap, "The Items page closes on the spot");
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
        Require(village.Regions.size() == 1U && village.Triangles > 8,
                "and drawn on the rim, with no lens to look through");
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
uint32_t RegisterTitleOverlayTexture(uint32_t, std::span<const uint8_t>, uint32_t, uint32_t) { return 7U; }
void UnregisterTitleOverlayTexture(uint32_t) {}
std::optional<std::vector<uint8_t>> ReadTitleGameFile(std::string_view) { return std::nullopt; }
std::optional<TitleOverlayPixels> ReadTitleLayoutImage(std::string_view, std::string_view) {
    TitleOverlayPixels pixels;
    pixels.Width = 32U;
    pixels.Height = 32U;
    pixels.Rgba8.assign(32U * 32U * 4U, 0xFFU);
    return pixels;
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
    // An archive: bytes that are not text, then messages with their ends.
    std::vector<uint8_t> archive(301U, 0x6EU);
    const auto lamp = bytesOf(u"You got the lamp! Equip it\non the Touch Screen.\0You got"sv);
    const auto name = bytesOf(u"@\0Type on the Touch Screen.\0The name"sv);
    const auto other = bytesOf(u"Just go on and touch it.\0"sv);
    archive.insert(archive.end(), lamp.begin(), lamp.end());
    archive.insert(archive.end(), other.begin(), other.end());
    archive.insert(archive.end(), name.begin(), name.end());
    archive.insert(archive.end(), lamp.begin(), lamp.end());
    const std::vector<uint8_t> before = archive;
    Require(AlbwPatchMessageText(archive) && archive.size() == before.size(), "Messages are reworded in place");
    const auto lampNew = bytesOf(u"You got the lamp! Equip it\nfrom the Items menu.\0You got"sv);
    const auto nameNew = bytesOf(u"@\0Type with the keys shown.\0The name"sv);
    Require(std::equal(lampNew.begin(), lampNew.end(), archive.begin() + 301) &&
                std::equal(lampNew.begin(), lampNew.end(), archive.end() - static_cast<std::ptrdiff_t>(lampNew.size())),
            "Every copy of the lamp message sends the player to the Items menu");
    Require(std::search(archive.begin(), archive.end(), nameNew.begin(), nameNew.end()) != archive.end() &&
                std::search(archive.begin(), archive.end(), other.begin(), other.end()) != archive.end() &&
                std::equal(before.begin(), before.begin() + 301, archive.begin()),
            "The name prompt is reworded and everything else is left alone");
    std::vector<uint8_t> plain = bytesOf(u"Touch Screen\0on the Touch Screen\0"sv);
    const std::vector<uint8_t> plainBefore = plain;
    Require(!AlbwPatchMessageText(plain) && plain == plainBefore, "Wording that is not one of the messages is not touched");
    std::vector<uint8_t> tiny{0x45U};
    Require(!AlbwPatchMessageText(tiny) && !AlbwPatchMessageText({}), "A buffer shorter than the wording is safe");
    static_assert(std::is_same_v<decltype(&AlbwPatchMessageText), decltype(StarboardCtr::TitleHooks{}.PatchDecompressedData)>,
                  "The rewording fits the runtime's hook");
}

void TestFontSheetRim() {
    using namespace StarboardTitle;
    const auto curve = AlbwGlyphEdgeCurve();
    Require(curve[0] == 0U && curve[255] == 255U, "The edge curve keeps black and white");
    // The faint rim goes; the edge stays a ramp and half strength stays
    // near half, so letters keep their weight and no edge turns hard.
    Require(curve[70] == 0U && curve[235] == 255U && curve[153] >= 110U && curve[153] <= 146U &&
                curve[115] > 0U && curve[115] < 60U && curve[200] > 200U && curve[200] < 255U,
            "The rim is taken off and the edge stays soft");
    for (size_t i = 1U; i < curve.size(); ++i) {
        Require(curve[i] >= curve[i - 1U] && curve[i] - curve[i - 1U] <= 4, "The edge curve rises gently");
    }
    std::array<uint8_t, 8> pixels{60U, 60U, 60U, 255U, 245U, 245U, 245U, 90U};
    AlbwSharpenGlyphsRgba8(2U, 1U, pixels.data());
    Require(pixels[0] == 0U && pixels[3] == 255U && pixels[4] == 255U && pixels[7] < 90U,
            "Every channel of the sheet is pushed towards its nearer end");
    const auto hooks = MakeAlbwTextureHooks();
    Require(hooks.Active() && hooks.HasActiveTransform() && hooks.MatchesTexture(kAlbwHudDigitsTextureHash, 0U) &&
                !hooks.MatchesTexture(0x1234U, 0U),
            "The texture hooks take the font sheet and leave other textures alone");
    std::array<uint8_t, 4> other{60U, 60U, 60U, 60U};
    hooks.TransformRgba8(0x1234U, 0U, 1U, 1U, other.data());
    Require(other[0] == 60U && other[3] == 60U, "A texture that is neither the sheet nor a tunic is not touched");
}

int main() {
    TestFontSheetRim();
    TestMessageRewording();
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

    if (gFailures == 0) {
        std::printf("albw_hooks_tests: all passed\n");
    } else {
        std::fprintf(stderr, "albw_hooks_tests: %d failure(s)\n", gFailures);
    }
    return gFailures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

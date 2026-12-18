#include "albw_runtime_hooks.h"
#include "albw_title_hooks.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>
#include <string_view>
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
                    sim.Build.LookAtCameraDoUpdateMatrixOrigPc,
                "Normal camera distance must leave LookAtCamera::vtable[4] unpatched");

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
        cfg.CameraDistanceIndex = 0; // Normal
        hooks.Update(sim.Mem, cfg);
        Require(!hooks.GetStats().CameraZoomHookPatched &&
                    sim.Mem.GetU32(sim.Build.LookAtCameraDoUpdateMatrixSlot) ==
                        sim.Build.LookAtCameraDoUpdateMatrixOrigPc,
                "Normal camera distance must not patch LookAtCamera::vtable[4]");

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

        // Savestate loaded with kCameraZoomHookPc already in vtable[4] while Normal is selected
        // must cleanly restore origDoUpdateMatrixPc on Update().
        sim.Mem.PutU32(sim.Build.LookAtCameraDoUpdateMatrixSlot,
                       AlbwRuntimeHooks::kCameraZoomHookPc);
        hooks.NoteStateRestored();
        hooks.Update(sim.Mem, cfg);
        Require(sim.Mem.GetU32(sim.Build.LookAtCameraDoUpdateMatrixSlot) ==
                    sim.Build.LookAtCameraDoUpdateMatrixOrigPc &&
                    !hooks.GetStats().CameraZoomHookPatched,
                "savestate with patched LookAtCamera::vtable[4] restores orig PC under Normal");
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
                !p.OverlayBaseLayout.HideFooterLegend,
            "Map modal must stay centered with bottom close legend");
    Require(p.OverlayBootLayout.Anchor == Sm3dl::Renderer::UiOverlayAnchor::Center &&
                p.OverlayBootLayout.HeightFraction <= 0.62F &&
                p.OverlayBootLayout.VerticalBias <= 0.10F &&
                p.OverlayBootLayout.UnDimBottomFraction >= 0.32F &&
                p.OverlayBootLayout.HideFooterLegend,
            "File Select boot modal must sit top-aligned above the unobstructed bottom Save Preview bar");
    Require(p.OverlayZlTab.Layout.Anchor == Sm3dl::Renderer::UiOverlayAnchor::Center &&
                p.OverlayZlTab.DockLeftWhenUpperPanelActive &&
                p.OverlayZlTab.Layout.HideFooterLegend &&
                p.OverlayZlTab.Layout.HeightFraction <= 0.65F &&
                p.OverlayZrTab.Layout.Anchor == Sm3dl::Renderer::UiOverlayAnchor::Center &&
                p.OverlayZrTab.DockLeftWhenUpperPanelActive &&
                p.OverlayZrTab.Layout.HideFooterLegend &&
                p.OverlayZrTab.Layout.HeightFraction <= 0.65F,
            "Gear and Items modals must center when empty and adaptively dock left beside the upper description card");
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
                ApproxEqual(p.DialogTransform.Scale, 0.80F),
            "Dialogue transform must cover translucent outer-glow wings at 0.80x");
    Require(p.UpperHudRegionCount >= 6U,
            "ALBW profile must declare Energy, Hearts, A-prompt, and Rupee-suppress upper regions");
    // Heart Row 1 region (index 3) must cover low-health pulsing golden halo [204.4..239.8].
    const auto& heartRow1 = p.UpperHudRegions[3];
    Require(heartRow1.SrcTop <= 204.0F && heartRow1.SrcBottom >= 241.0F &&
                heartRow1.MaxDrawHeight >= 38.0F &&
                heartRow1.DialogReaction == Sm3dlNativeGame::HudDialogReaction::HideOnAnyDialog,
            "Heart Row 1 region must capture pulsing low-health golden halo and hide on dialogue");
    // Subtitle strip must precede AutoModal and place 2- and 3-line captions in bottom band.
    Require(p.LowerAutoModeRuleCount >= 2U &&
                p.LowerAutoModeRules[0].Action == Sm3dlNativeGame::LowerScreenAutoAction::SubtitleStrip &&
                p.LowerAutoModeRules[1].Action == Sm3dlNativeGame::LowerScreenAutoAction::AutoModal,
            "SubtitleStrip rule must take priority before AutoModal");
    const auto& sub = p.LowerAutoModeRules[0].SubtitleSpec;
    const float twoLineBottom = sub.TargetBottomY + (147.5F - sub.SrcBottom) * sub.Scale;
    const float threeLineBottom = sub.TargetBottomY + (162.0F - sub.SrcBottom) * sub.Scale;
    Require(sub.DrawBackdropBar && !sub.Backdrop2dOnly && sub.BackdropSkipWhenUpperOverlay &&
                sub.BackdropAlpha >= 0.80F &&
                twoLineBottom >= 215.0F && threeLineBottom <= 238.0F,
            "Subtitle strip must enable upper-overlay-aware behind-text cinema scrim and place 2- and 3-line captions cleanly");
}

} // namespace

int main() {
    TestSignaturesAndRegionDetection();
    TestFrustumCullingAllRegions();
    TestCameraZoomAndAutoReset();
    TestCheatsAndGuards();
    TestHybridHdRumble();
    TestProviderBridge();
    TestAlbwTitleProfileUiPolish();

    if (gFailures == 0) {
        std::printf("albw_hooks_tests: all passed\n");
    } else {
        std::fprintf(stderr, "albw_hooks_tests: %d failure(s)\n", gFailures);
    }
    return gFailures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

#pragma once

// A Link Between Worlds (3DS) runtime hooks for Starboard:
//   1. 16:9 widescreen frustum culling (RenderCameraStereo::vtable[6] getCamera)
//   2. Gameplay camera distance / zoom with automatic cutscene/minigame/wall-merge
//      reset (sead::LookAtCamera::vtable[4] doUpdateMatrix)
//   3. Optional RAM-only built-in cheats (Infinite energy, Max Rupees, Invincible)
//   4. Passive read-only Hybrid HD Rumble polling (CameraQuake, HP drops,
//      PlayerAction transitions, and optional Low-health heartbeat)
//
// Supported builds (verified via unique 10-word signatures with zero cross-region
// collisions; unknown builds fail verification and are left untouched):
//   - Europe v0        (CTR-P-BZLP, title 00040000000EC400)
//   - North America v0 (CTR-P-BZLE, title 00040000000EC300)
//   - Japan v0         (CTR-P-BZLJ, title 00040000000EC200)

#include "albw_build_signatures.h"
#include "albw_native_menu.h"
#include "starboard_hd_rumble.h"
#include "starboard_title_hooks.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>

namespace StarboardTitle {

struct AlbwRuntimeConfig {
    bool WidescreenFrustumEnabled = true;
    bool MinimapEnabled = true;
    // 0 = Very close (1.22x), 1 = Close (1.11x), 2 = Normal (1.00x, default),
    // 3 = Far (0.84x), 4 = Very far (0.70x).
    int CameraDistanceIndex = 2;
    // Optional custom float camera zoom override (> 0.1x overrides CameraDistanceIndex).
    float CustomCameraZoom = 0.0F;
    bool LowHpRumble = false;
    bool InfiniteEnergy = false;
    bool MaxRupees = false;
    bool Invincible = false;

    [[nodiscard]] constexpr bool AnyCheatEnabled() const noexcept {
        return InfiniteEnergy || MaxRupees || Invincible;
    }

    // Subtle default 16:9 widescreen edge guard (~2.8% closer = ~18 px inward
    // on each side at 720p): eliminates the 6-7 px sky-blue clear-color sliver
    // peeking past Nintendo's 5:3 overworld region ground mesh boundaries while
    // keeping full edge-to-edge 16:9 widescreen and auto-resetting on cutscenes.
    static constexpr float kWidescreenNormalCameraZoom = 1.028F;
    static constexpr int kNormalCameraDistanceIndex = 2;

    [[nodiscard]] static constexpr float ZoomForDistanceIndex(int index) noexcept {
        switch (index) {
        case 0:  return 1.22F; // Very close
        case 1:  return 1.11F; // Close
        case 3:  return 0.84F; // Far
        case 4:  return 0.70F; // Very far
        default: return 1.00F; // Normal (index 2)
        }
    }

    [[nodiscard]] constexpr float TargetCameraZoom() const noexcept {
        if (CustomCameraZoom > 0.1F) {
            return CustomCameraZoom;
        }
        if (CameraDistanceIndex == kNormalCameraDistanceIndex && WidescreenFrustumEnabled) {
            return kWidescreenNormalCameraZoom;
        }
        return ZoomForDistanceIndex(CameraDistanceIndex);
    }
};

// Pure aggregate / trivial type: a default member initializer would make it
// non-trivial and trigger -Wclass-memaccess in DoubleBufferedSnapshotChannel.
struct AlbwStageNameSnapshot {
    std::array<char, 48> Name;
};
static_assert(std::is_trivial_v<AlbwStageNameSnapshot>,
              "AlbwStageNameSnapshot must be trivial for DoubleBufferedSnapshotChannel memcpy");
static_assert(std::is_trivially_copyable_v<AlbwStageNameSnapshot>,
              "AlbwStageNameSnapshot must be trivially copyable for DoubleBufferedSnapshotChannel");
static_assert(std::is_default_constructible_v<AlbwStageNameSnapshot>,
              "AlbwStageNameSnapshot must be default-constructible for DoubleBufferedSnapshotChannel");

class AlbwRuntimeHooks {
  public:
    using TriggerRumbleFn = void (*)(StarboardCtr::HdRumblePreset, float, float);
    using RumbleEnabledFn = bool (*)();

    // Guest heap bounds (linear heap + application heap).
    static constexpr uint32_t kHeapMin = 0x08000000U;
    static constexpr uint32_t kHeapMax = 0x1C000000U;

    // Synthetic hook PCs outside valid 3DS code/RAM ranges.
    static constexpr uint32_t kFrustumHookPc = 0xFFFF0110U;
    static constexpr uint32_t kCameraZoomHookPc = 0xFFFF0120U;
    static constexpr uint32_t kMenuActionHookPc = 0xFFFF0130U;
    static constexpr uint32_t kMenuActionResumePc = 0xFFFF0134U;
    static constexpr uint32_t kPreloadHookPc = 0xFFFF0140U;
    static constexpr uint32_t kFieldMapCalcHookPc = 0xFFFF0150U;
    static constexpr uint32_t kFieldMapCalcPostBasePc = 0xFFFF0154U;

    // 16:9 widescreen frustum widening factors:
    //   horiz: (16/9)/(5/3) = 1.0667 + generous edge-canopy/actor margin -> 1.34x
    //   vert:  1.08x normal, 1.10x when camera is zoomed out
    //   far:   1.12x normal, 1.14x when camera is zoomed out
    static constexpr float kFrustumHorizFactor = 1.34F;
    static constexpr float kFrustumVertFactorNormal = 1.08F;
    static constexpr float kFrustumVertFactorZoomedOut = 1.10F;
    static constexpr float kFrustumFarFactorNormal = 1.12F;
    static constexpr float kFrustumFarFactorZoomedOut = 1.14F;
    // Exact 3DS 5:3 horizontal framing on 16:9 ((16/9) / (5/3) = 1.0667x):
    // keeps scripted Title/Intro flyovers and outermost world borders 100% free
    // of out-of-bounds sky-blue clear-color voids.
    static constexpr float kTitleIntroWidescreenZoom = 1.067F;
    static constexpr float kEdgeMinWidescreenZoom = 1.067F;
    static constexpr float kEdgeMaxSolveZoom = 1.15F;

    // RenderCameraStereo / RenderCameraMgr frustum field offsets.
    // Note: RenderCamMgr+0x2C04 holds a VRAM PICA command buffer pointer and must never be modified.
    static constexpr uint32_t kCamProjRM01Offset = 0x574U;
    static constexpr uint32_t kCamProjRM10Offset = 0x580U;
    static constexpr uint32_t kCamProjLM10Offset = 0x654U;
    static constexpr uint32_t kCamProjLM01Offset = 0x648U;
    static constexpr uint32_t kRenderCamMgrCullFarOffset = 0x2C14U;

    // CullMgr double-buffered subMeshBuf / wholeModelBuf layout (identical across all 5 regions).
    static constexpr uint32_t kCullMgrSubBufOffset = 0x10U;
    static constexpr uint32_t kCullMgrBufStride = 0x5C1CU;
    static constexpr uint32_t kCullMgrWholeBufOffset = 0x159CU;
    static constexpr uint32_t kCullBufReadyOffset = 0x7CU;
    static constexpr uint32_t kCullBufPendingOffset = 0x7DU;
    static constexpr uint32_t kCullBufFrameStampOffset = 0x5C18U;
    static constexpr uint32_t kCullMgrCurIdxOffset = 0xB848U;
    static constexpr uint32_t kCullMgrUseAsyncOffset = 0xB904U;
    static constexpr uint32_t kCullWholeBufCountOffset = 0x80U;
    static constexpr uint32_t kCullWholeBufEntriesPtrOffset = 0x88U;
    static constexpr uint32_t kCullWholeBufMaxEntries = 320U;
    static constexpr uint32_t kCullWholeEntryStride = 0x38U;
    static constexpr uint32_t kCullWholeEntryCulledOffset = 0x35U;

    // Camera distance / zoom parameters and struct offsets.
    static constexpr float kCameraZoomSmoothInAlpha = 0.24F;
    static constexpr float kCameraZoomSmoothOutAlpha = 0.14F;
    static constexpr float kCameraZoomSnapEpsilon = 0.0005F;
    static constexpr float kCameraZoomMaxCoordMagnitude = 1.0e6F;
    static constexpr float kEdgeShiftSmoothAlpha = 0.25F;
    static constexpr float kEdgeShiftGlideAlpha = 0.24F;
    static constexpr float kEdgeShiftDecayAlpha = 0.22F;
    static constexpr float kEdgeShiftMaxSpanFraction = 0.46F;
    static constexpr float kEdgeShiftSnapEpsilon = 1.0e-3F;
    static constexpr uint32_t kRegionGlideTotalFrames = 40U;
    static constexpr uint32_t kRegionGlideHoldFrames = 22U;
    static constexpr uint32_t kBorderPanMaxFrames = 44U;
    static constexpr uint32_t kBorderPanMinStallCheckFrames = 16U;
    static constexpr uint32_t kLookAtToGameCameraDelta = 0x114U;
    static constexpr uint32_t kLookAtPosOffset = 0x34U;
    static constexpr uint32_t kLookAtAtOffset = 0x40U;
    // GameCamera embeds sead::PerspectiveProjection at +0x10:
    // +0x04 mDirty (u8), +0x05 mDeviceDirty (u8), +0x94 mNear (f32), +0x98 mFar (f32),
    // +0x9C mAngle (f32 rad), +0xA0 mFovySin, +0xA4 mFovyCos, +0xA8 mFovyTan.
    static constexpr uint32_t kGameCameraProjDirtyOffset = 0x14U;
    static constexpr uint32_t kGameCameraProjDeviceDirtyOffset = 0x15U;
    static constexpr uint32_t kGameCameraProjNearOffset = 0xA4U;
    static constexpr uint32_t kGameCameraProjFarOffset = 0xA8U;
    static constexpr uint32_t kGameCameraProjAngleOffset = 0xACU;
    static constexpr uint32_t kGameCameraProjSinOffset = 0xB0U;
    static constexpr uint32_t kGameCameraProjCosOffset = 0xB4U;
    static constexpr uint32_t kGameCameraProjTanOffset = 0xB8U;
    // GameCamera::update native region-transition interpolator fields
    // (0x001219a0..0x00121aa0): linear lerp from mStartAt to mTargetAt over
    // mInterpTotalFrames using s0 = 1.0f - remBefore / total.
    static constexpr uint32_t kGameCameraTargetAtOffset = 0xD4U;
    static constexpr uint32_t kGameCameraFovyDegOffset = 0xE8U;
    static constexpr uint32_t kGameCameraStartAtOffset = 0xF8U;
    static constexpr uint32_t kGameCameraInterpRemainingOffset = 0x10CU;
    static constexpr uint32_t kGameCameraInterpTotalOffset = 0x110U;
    static constexpr uint32_t kGameCameraStateMgrOffset = 0x1C8U;
    static constexpr uint32_t kCameraStateMgrNormalOffset = 0xE24U;
    static constexpr uint32_t kCameraStateMgrCurrentOffset = 0xE34U;
    static constexpr uint32_t kGameCameraWallMergeFlagOffset = 0x1F4U;

    // EventMgr / StageMgr auto-reset offsets.
    static constexpr uint32_t kEventMgrSlotsOffset = 0x10U;
    static constexpr uint32_t kEventMgrSlotCount = 15U;
    static constexpr uint32_t kEventMgrActiveCountOffset = 0x54U;
    static constexpr uint32_t kEventSlotActiveFlagOffset = 0x1E9U;
    static constexpr uint32_t kStageMgrWorldOffset = 0x18U;
    static constexpr uint32_t kStageMgrAreaOffset = 0x1CU;
    static constexpr int8_t kOctoballWorld = 1;
    static constexpr int32_t kOctoballArea = 38;

    // PlayerMgr / PlayerData / PlayerAction offsets & limits.
    static constexpr uint32_t kPlayerMgrDataOffset = 0x10U;
    static constexpr uint32_t kPlayerMgrActionOffset = 0x14U;
    static constexpr uint32_t kPlayerDataSmallKeysOffset = 0x430U;
    static constexpr uint32_t kPlayerDataBossKeyOffset = 0x431U;
    static constexpr uint32_t kPlayerDataRupeesOffset = 0x4FCU;
    // Five u32 bottle contents, then the collection counters (u8 each).
    static constexpr uint32_t kPlayerDataBottlesOffset = 0x4E8U;
    static constexpr uint32_t kPlayerDataMonsterTailsOffset = 0x505U;
    static constexpr uint32_t kPlayerDataMonsterGutsOffset = 0x506U;
    static constexpr uint32_t kPlayerDataMonsterHornsOffset = 0x507U;
    static constexpr uint32_t kPlayerDataMaiamaisOffset = 0x508U;
    static constexpr uint32_t kPlayerDataMaiamaisHeldOffset = 0x509U;
    static constexpr uint32_t kPlayerDataHeartPiecesOffset = 0x59AU;
    // EventFlagMgr bitfield (verified identical across EUR / USA / JPN).
    static constexpr uint32_t kEventFlagMgrBitsOffset = 0x48U;
    static constexpr uint32_t kFlagBitItemTutorialDone = 73U; // EventFlag(109)
    static constexpr uint32_t kFlagBitBraceletActive = 173U;
    static constexpr uint32_t kFlagBitSageGulley = 441U;
    static constexpr uint32_t kFlagBitSageOren = 477U;
    static constexpr uint32_t kFlagBitSageSeres = 509U;
    static constexpr uint32_t kFlagBitSageOsfala = 533U;
    static constexpr uint32_t kFlagBitSageRosso = 561U;
    static constexpr uint32_t kFlagBitSageIrene = 585U;
    static constexpr uint32_t kFlagBitSageImpa = 621U;
    static constexpr uint32_t kFlagBitMonsterHornSeen = 906U;
    static constexpr uint32_t kFlagBitMonsterTailSeen = 907U;
    static constexpr uint32_t kFlagBitMonsterGutsSeen = 908U;
    static constexpr uint32_t kFlagBitMotherMaiamaiMet = 950U;
    static constexpr uint32_t kFlagBitMasterOreSeen = 955U;
    // FieldMap zoomed-in pan tracking & direct guest actions (zero input injection):
    //   UiMgr -> +0x80 (MainSystem) -> +0x154 (FieldMap, vtable verified).
    static constexpr uint32_t kUiMgrDynamicWidgetOffset = 0x54U;
    static constexpr uint32_t kUiMgrDynamicWidgetTypeOffset = 0x58U;
    static constexpr uint16_t kUiMgrDynamicWidgetWarpMap = 2U;
    static constexpr uint16_t kUiMgrDynamicWidgetKMapLight = 4U;
    static constexpr uint16_t kUiMgrDynamicWidgetKMapDark = 5U;
    static constexpr uint32_t kUiMgrTopDynamicWidgetOffset = 0x70U;
    static constexpr uint32_t kUiMgrTopDynamicWidgetTypeOffset = 0x74U;
    static constexpr uint16_t kUiMgrTopDynamicWidgetSelectWarpPoint = 3U;
    static constexpr uint32_t kWarpMapIconsArrayOffset = 0xECU;
    static constexpr uint32_t kWarpMapUnlockedCountOffset = 0x160U;
    static constexpr uint32_t kWarpMapSortedIndicesOffset = 0x164U;
    static constexpr uint32_t kWarpMapSelectedVaneOffset = 0x1B0U;
    static constexpr uint32_t kWarpPointIconWorldXOffset = 0x74U;
    static constexpr uint32_t kWarpPointIconWorldZOffset = 0x78U;
    static constexpr uint32_t kWarpPointIconLayoutXOffset = 0x7CU;
    static constexpr uint32_t kWarpPointIconLayoutYOffset = 0x80U;
    static constexpr uint32_t kWarpTopUiNamePtrOffset = 0xBCU;
    static constexpr uint32_t kWarpTopUiAltNamePtrOffset = 0x148U;
    static constexpr uint32_t kUiMgrMainSystemOffset = 0x80U;
    static constexpr uint32_t kUiMgrSkipBtnOffset = 0x8CU;
    static constexpr uint32_t kSkipBtnStateMgrOffset = 0x8CU;
    static constexpr uint32_t kSkipBtnStateCurOffset = 0x90U;
    static constexpr uint8_t kSkipBtnWaitState = 2U;
    static constexpr uint8_t kSkipBtnOutState = 3U;
    static constexpr uint32_t kUiMgrPinMenuOffset = 0xA0U;
    static constexpr uint32_t kUiMgrDestinationIconsOffset = 0xB4U;
    static constexpr uint32_t kDestinationIconCount = 8U;
    static constexpr uint32_t kDestinationIconWorldXOffset = 0x80U;
    static constexpr uint32_t kDestinationIconWorldZOffset = 0x84U;
    static constexpr uint32_t kDestinationIconIdOffset = 0x88U;
    static constexpr uint32_t kDestinationIconActiveOffset = 0x8CU;
    static constexpr uint32_t kUiMgrPauseMenuOffset = 0xECU;
    static constexpr uint32_t kMainSystemStateMgrOffset = 0x74U;
    static constexpr uint32_t kMainSystemStateCurOffset = 0x78U;
    static constexpr uint32_t kMainSystemStateNextOffset = 0x79U;
    static constexpr uint32_t kMainSystemStepMgrOffset = 0x98U;
    static constexpr uint32_t kMainSystemStepCurOffset = 0x9CU;
    static constexpr uint8_t kMainSystemStepMap = 0U;
    static constexpr uint8_t kMainSystemStepTutorial = 1U;
    static constexpr uint8_t kMainSystemStepTutorialKinsta = 4U;
    static constexpr uint8_t kMainSystemStepWarpOpen = 8U;
    static constexpr uint32_t kMainSystemWarpOpenCounterOffset = 0x174U;
    static constexpr int16_t kWarpOpenGraceCounterInit = -4;
    static constexpr uint32_t kPlayerActionCtrlOffset = 0x48U;
    static constexpr uint32_t kPlayerActionCtrlPendingOffset = 0x04U;
    static constexpr int16_t kPlayerActionLinkBellId = 163;
    static constexpr uint8_t kOpenWarpMaxDeferFrames = 90U;
    static constexpr uint8_t kOpenWarpMaxRetryFrames = 12U;
    static constexpr uint32_t kMainSystemFieldMapOffset = 0x154U;
    static constexpr std::array<uint32_t, 9> kMainSystemDungeonMapSlotOffsets{
        0x130U, 0x148U, 0x14CU, 0x150U, 0x154U, 0x158U, 0x15CU, 0x160U, 0x164U};
    static constexpr uint32_t kDungeonMapPlayerFloorOffset = 0x129U;
    static constexpr uint32_t kDungeonMapSelectedFloorOffset = 0x12BU;
    static constexpr uint32_t kDungeonMapActiveOffset = 0x12CU;
    static constexpr uint32_t kDungeonMapWidgetFlagsOffset = 0x18U;
    static constexpr uint32_t kDungeonMapIconsCountOffset = 0x148U;
    static constexpr uint32_t kDungeonMapIconsBufferOffset = 0x150U;
    static constexpr uint32_t kDungeonIconVtableDelta = 0x44U;
    static constexpr uint32_t kDungeonIconTypeOffset = 0x88U;
    static constexpr uint32_t kDungeonIconMapXOffset = 0x8CU;
    static constexpr uint32_t kDungeonIconMapZOffset = 0x90U;
    static constexpr uint32_t kDungeonIconOriginXOffset = 0x94U;
    static constexpr uint32_t kDungeonIconOriginYOffset = 0x98U;
    static constexpr uint32_t kDungeonIconScaleOffset = 0x9CU;
    static constexpr uint8_t kMainSystemStateWarp = 1U;
    static constexpr uint32_t kPauseMenuOpenAOffset = 0x0DU;
    static constexpr uint32_t kPauseMenuOpenBOffset = 0x0EU;
    static constexpr uint32_t kPauseMenuStateMgrOffset = 0x98U;
    static constexpr uint32_t kPauseMenuStateCurOffset = 0x9CU;
    static constexpr uint32_t kFieldMapStateMgrOffset = 0x158U;
    static constexpr uint32_t kFieldMapZoomCurOffset = 0x15CU;
    static constexpr uint32_t kFieldMapZoomTargetOffset = 0x15DU;
    static constexpr uint32_t kFieldMapSwitchOffset = 0x214U;
    static constexpr uint32_t kFieldMapSwitchBtnPtrOffset = 0x14U;
    static constexpr uint32_t kFieldMapSwitchFlagsOffset = 0x16U;
    static constexpr uint16_t kFieldMapSwitchEnabledBit = 0x40U;
    static constexpr uint32_t kFieldMapPanPaneOffset = 0x21CU;
    static constexpr uint32_t kFieldMapSwitchPeekingOffset = 0x244U;
    static constexpr uint32_t kUiWidgetCurStateOffset = 0x0DU;
    static constexpr uint32_t kUiWidgetNextStateOffset = 0x0EU;
    static constexpr uint32_t kWarpMapStateCurOffset = 0xCCU;
    static constexpr uint32_t kPinMenuColorOffset = 0xE8U;
    static constexpr uint32_t kPinMenuActionMaskOffset = 0xEAU;
    static constexpr uint32_t kFieldMapPanCurXOffset = 0x248U;
    static constexpr uint32_t kFieldMapPanCurYOffset = 0x24CU;
    static constexpr uint32_t kFieldMapPanTargetXOffset = 0x250U;
    static constexpr uint32_t kFieldMapPanTargetYOffset = 0x254U;
    static constexpr uint32_t kFieldMapPanStartXOffset = 0x258U;
    static constexpr uint32_t kFieldMapPanStartYOffset = 0x25CU;
    static constexpr uint32_t kFieldMapZoomFramesOffset = 0x260U;
    static constexpr uint32_t kFieldMapVelXOffset = 0x264U;
    static constexpr uint32_t kFieldMapVelYOffset = 0x268U;
    static constexpr uint32_t kFieldMapDragFlagOffset = 0x291U;
    static constexpr uint32_t kGameMgrPausedOffset = 0x22U;
    static constexpr uint32_t kGameMgrTaskKindOffset = 0x25U;
    static constexpr uint32_t kSoundMgrHardPausedOffset = 0x79U;
    static constexpr uint32_t kSoundMgrMenuDuckedOffset = 0x7AU;
    static constexpr uint32_t kUiMgrDynWidgetTypeOffset = 0x58U;
    static constexpr uint8_t kMainSystemStateItemMenu = 4U;
    static constexpr uint32_t kFieldMapLayoutOffset = 0x1CU;
    static constexpr uint32_t kFieldMapKinstaTutorialFlagOffset = 0x293U;
    static constexpr uint32_t kFieldMapNeedCalcMtxOffset = 0x295U;
    static constexpr uint32_t kLayoutFlagOffset = 0x70U;
    static constexpr uint8_t kLayoutDirtyMtxBit = 0x02U;
    static constexpr uint32_t kPaneLinkNextOffset = 0x04U;
    static constexpr uint32_t kPaneParentOffset = 0x0CU;
    static constexpr uint32_t kPaneChildCountOffset = 0x10U;
    static constexpr uint32_t kPaneChildFirstOffset = 0x14U;
    static constexpr uint32_t kPanePosOffset = 0x1CU;
    static constexpr uint32_t kPaneScaleOffset = 0x34U;
    static constexpr uint32_t kPaneFlagOffset = 0x44U;
    static constexpr uint8_t kPaneDirtyMtxBit = 0x10U;
    static constexpr uint32_t kPaneNameOffset = 0x80U;
    static constexpr float kFieldMapScopeInsetPosX = -153.5F;
    static constexpr float kFieldMapScopeInsetPosY = 113.5F;
    static constexpr float kFieldMapScopeInsetScale = 0.78F;
    static constexpr uint8_t kFieldMapZoomOutState = 0U;
    static constexpr uint8_t kFieldMapZoomingInState = 1U;
    static constexpr uint8_t kFieldMapZoomedState = 2U;
    static constexpr uint8_t kFieldMapZoomingOutState = 3U;
    static constexpr uint8_t kFieldMapPrepareKinstaState = 4U;
    static constexpr uint8_t kFieldMapStartKinstaState = 5U;
    static constexpr uint8_t kFieldMapKinstaState = 6U;
    static constexpr uint8_t kFieldMapEndKinstaState = 7U;
    static constexpr float kFieldMapZoomRatio = 2.7826087F; // 64.0 / 23.0 (0x4032161E)
    static constexpr float kFieldMapCenterX = -15.0F;
    static constexpr float kFieldMapCenterY = 16.0F;
    static constexpr float kFieldMapWorldToPanScale = 1.90625F;
    static constexpr float kFieldMapPanLimit = 164.0F;
    // StageMgr single-slot prefetch state + BorderPreloadTrigger target offsets.
    static constexpr uint32_t kStageMgrPrefetchArchiveOffset = 0xD4U;
    static constexpr uint32_t kStageMgrPrefetchWorldOffset = 0xD8U;
    static constexpr uint32_t kStageMgrPrefetchAreaOffset = 0xDCU;
    static constexpr uint32_t kPreloadTriggerWorldOffset = 0x424U;
    static constexpr uint32_t kPreloadTriggerAreaOffset = 0x428U;
    static constexpr uint32_t kPlayerDataHpOffset = 0x598U;
    static constexpr uint32_t kPlayerDataMaxHpOffset = 0x599U;
    static constexpr uint32_t kPlayerDataEnergyGaugeOffset = 0x5F8U;
    static constexpr uint32_t kEnergyGaugeValueOffset = 0x10U;
    static constexpr uint32_t kEnergyGaugeDelayOffset = 0x20U;
    static constexpr uint32_t kEnergyGaugeHasScrollOffset = 0x38U;
    // Item stock (one u32 per inventory index), world position, and the
    // three button slot records {owner; s8 slot; u8 item; s8 request; u8 held;
    // u8 allowSwap; u8 force} (sword, Y, X) the native menu reads and requests.
    static constexpr uint32_t kPlayerDataPositionOffset = 0x3D0U;
    static constexpr uint32_t kPlayerDataInventoryOffset = 0x434U;
    static constexpr uint32_t kPlayerDataSlotRecordsOffset = 0x694U;
    static constexpr uint32_t kSlotRecordSize = 12U;
    static constexpr uint32_t kSlotRecordItemOffset = 5U;
    static constexpr uint32_t kSlotRecordRequestOffset = 6U;
    static constexpr uint32_t kSlotRecordAllowSwapOffset = 8U;
    static constexpr uint32_t kSlotRecordForceOffset = 9U;
    static constexpr uint8_t kSlotRequestNone = 0xFEU;
    static constexpr uint32_t kSlotRequestMaxAttempts = 180U;
    static constexpr uint32_t kPlayerActionIdOffset = 0x42U;
    static constexpr uint32_t kPlayerActionInvincibleOffset = 0xB0U;
    static constexpr uint32_t kPlayerMgrWallCtrlOffset = 0x28U;
    static constexpr uint32_t kWallCtrlScaleOffset = 0x04U;
    static constexpr uint32_t kFloatOneBits = 0x3F800000U;

    // PlayerAction 178-entry descriptor table in .data (identical across all
    // 5 regions: EU/NA/JP/KR/TW). Bit 0x100 is ALBW's native silent
    // invulnerability flag (checked at all 9 damage/knockback/grab/hazard
    // intake sites with zero blink animation, zero SE_PL_INVINCIBILITY beep,
    // and zero energy drain).
    static constexpr uint32_t kActionTableEntryCount = 178U;
    static constexpr uint32_t kActionTableEntryStride = 0x10U;
    static constexpr uint32_t kActionTableFlagsOffset = 0x04U;
    static constexpr uint32_t kActionFlagInvulnerable = 0x100U;
    // Exact 178-bit mask of the 98 entries that natively have bit 0x100 set
    // (cutscenes, warps, chests, wall-merge, etc.); the remaining 80 entries
    // are toggled cleanly by the Invincible cheat and restored on disable.
    static constexpr std::array<uint64_t, 3> kNativeInvulnerableActionMask{{
        0x0001837DFF3FF870ULL, // actions 0..63
        0x3F0407FFFF0040C4ULL, // actions 64..127
        0x000003DFCF3FBFFFULL, // actions 128..177
    }};

    [[nodiscard]] static constexpr bool IsNativeInvulnerableAction(uint32_t actionIdx) noexcept {
        if (actionIdx >= kActionTableEntryCount) {
            return true;
        }
        return (kNativeInvulnerableActionMask[actionIdx >> 6U] &
                (uint64_t{1U} << (actionIdx & 63U))) != 0ULL;
    }

    static constexpr uint8_t kMinValidMaxHp = 12U; // 3 hearts
    static constexpr uint8_t kMaxValidMaxHp = 80U; // 20 hearts
    static constexpr uint16_t kMaxRupeesValue = 9999U;
    static constexpr float kFullEnergyNormal = 600.0F;
    static constexpr float kFullEnergyScroll = 900.0F;

    // CameraQuake & HD Rumble offsets / timing (60 Hz guest ticks).
    static constexpr uint32_t kCameraMgrGameCameraOffset = 0x18U;
    static constexpr uint32_t kGameCameraQuakeOffset = 0x184U;
    static constexpr uint32_t kCameraQuakeActiveMaskOffset = 0x10U;
    static constexpr uint32_t kCameraQuakeSlotsOffset = 0x14U;
    static constexpr uint32_t kCameraQuakeSlotStride = 24U;
    static constexpr size_t kCameraQuakeSlotCount = 2U;
    static constexpr uint32_t kQuakeSlotTotalFramesOffset = 0x00U;
    static constexpr uint32_t kQuakeSlotAmpOffset = 0x04U;
    static constexpr uint32_t kQuakeSlotRemainingFramesOffset = 0x10U;
    static constexpr uint32_t kQuakeSlotRemainingDelayOffset = 0x12U;
    static constexpr uint32_t kQuakeSustainedIntervalTicks = 14U;
    static constexpr uint32_t kDamageRumbleCooldownTicks = 12U;
    static constexpr uint32_t kHeartbeatPeriodTicks = 72U;
    static constexpr uint32_t kHeartbeatDubOffsetTicks = 8U;

    // PlayerAction IDs used for wall-merge detection and tactile cues.
    // Verified identical across EU/NA/JP/KR/TW PlayerAction state table:
    //   category  8 (63..67): Swimming (State_Swim*)
    //   category  9 (68..73): Pegasus Boots (State_Dash*)
    //   category 15 (103..106): 2D wall-merge transitions (State_PreWallIn,
    //     State_PreWallOut, State_PreWallOutForce, State_PreWallOutForceDamege).
    // Active wall-merged mode is checked natively via PlayerMgr::isWall()
    // ([[PlayerMgr + 0x28] + 0x04] != 1.0f). Category 21 (145..151: State_Talk,
    // State_Read, State_Look, State_Check, State_Touch, State_AnmFromFlow,
    // State_FlowRailMove) is dialogue/cutscene flow and MUST NOT be treated as
    // wall-merge; 166..167 (State_UseFruitDoron/Dahlian) are fruit items.
    static constexpr int16_t kActionShock = 21;
    static constexpr int16_t kActionBurn = 22;
    static constexpr int16_t kActionFreeze = 23;
    static constexpr int16_t kActionWallRecoilA = 31;
    static constexpr int16_t kActionWallRecoilB = 32;
    static constexpr int16_t kActionWallMergeMin = 103;
    static constexpr int16_t kActionWallMergeMax = 106;

    [[nodiscard]] static constexpr bool IsWallMergeActionId(int16_t actionId) noexcept {
        return actionId >= kActionWallMergeMin && actionId <= kActionWallMergeMax;
    }

    using BuildInfo = AlbwBuildInfo;
    static constexpr const auto& kKnownBuilds = kAlbwKnownBuilds;

    struct Stats {
        bool SignatureChecked = false;
        bool SignatureMatches = false;
        AlbwBuildRegion Region = AlbwBuildRegion::Unknown;
        bool FrustumHookPatched = false;
        bool CameraZoomHookPatched = false;
        bool MenuActionHookPatched = false;
        bool PreloadHookPatched = false;
        bool FieldMapCalcHookPatched = false;
        uint64_t PatchWrites = 0;
        uint64_t FrustumPreCalls = 0;
        uint64_t FrustumPostRestores = 0;
        uint64_t FrustumStaleCleanups = 0;
        uint64_t FrustumPassthroughCalls = 0;
        uint64_t CullCutClears = 0;
        uint64_t CullAsyncResumeClears = 0;
        uint64_t CameraZoomAppliedCalls = 0;
        uint64_t CameraZoomAutoResetCalls = 0;
        uint64_t CameraZoomPassthroughCalls = 0;
        uint64_t DirectMenuActions = 0;
        uint64_t PreloadThrashSuppressed = 0;
        uint64_t EnergyWrites = 0;
        uint64_t RupeeWrites = 0;
        uint64_t InvincibleWrites = 0;
        uint64_t InvincibleHpClamps = 0;
        uint64_t InvincibleClears = 0;
        uint64_t RumbleEvents = 0;
    };

    explicit AlbwRuntimeHooks(TriggerRumbleFn triggerFn = nullptr,
                              RumbleEnabledFn enabledFn = nullptr) noexcept
        : mTriggerRumble(triggerFn), mRumbleEnabled(enabledFn) {}

    void SetRumbleCallbacks(TriggerRumbleFn triggerFn, RumbleEnabledFn enabledFn) noexcept {
        mTriggerRumble = triggerFn;
        mRumbleEnabled = enabledFn;
    }

    [[nodiscard]] const Stats& GetStats() const noexcept { return mStats; }
    [[nodiscard]] float SmoothDistScale() const noexcept { return mSmoothDistScale; }
    [[nodiscard]] float SmoothEdgeShiftX() const noexcept { return mSmoothEdgeShiftX; }
    [[nodiscard]] float SmoothEdgeShiftZ() const noexcept { return mSmoothEdgeShiftZ; }

    [[nodiscard]] bool HasPatchedHooks() const noexcept {
        return mStats.FrustumHookPatched || mStats.CameraZoomHookPatched ||
               mStats.MenuActionHookPatched || mStats.PreloadHookPatched ||
               mStats.FieldMapCalcHookPatched;
    }

    [[nodiscard]] bool IsZoomSettledAtNormal() const noexcept {
        return std::fabs(mSmoothDistScale - 1.0F) < kCameraZoomSnapEpsilon;
    }

    [[nodiscard]] bool IsEdgeShiftSettledAtZero() const noexcept {
        return std::fabs(mSmoothEdgeShiftX) < kEdgeShiftSnapEpsilon &&
               std::fabs(mSmoothEdgeShiftZ) < kEdgeShiftSnapEpsilon;
    }

    [[nodiscard]] bool IsRumbleEnabled() const noexcept {
        return mRumbleEnabled != nullptr && mRumbleEnabled();
    }

    [[nodiscard]] bool HandlesPc(uint32_t pc) const noexcept {
        return pc == kFrustumHookPc || pc == kCameraZoomHookPc ||
               pc == kMenuActionHookPc || pc == kMenuActionResumePc ||
               pc == kPreloadHookPc || pc == kFieldMapCalcHookPc ||
               pc == kFieldMapCalcPostBasePc;
    }

    [[nodiscard]] bool ShouldUpdate(const AlbwRuntimeConfig& config) const noexcept {
        // A verified build always updates: the native menu and minimap read
        // their state here every guest frame. Retries while code is unmapped.
        (void)config;
        return mBuildLatch.ShouldUpdate();
    }

    [[nodiscard]] static constexpr uint8_t LowHealthThreshold(uint8_t maxHp) noexcept {
        if (maxHp <= 12U) return 4U;
        if (maxHp <= 20U) return 6U;
        if (maxHp <= 28U) return 8U;
        if (maxHp <= 36U) return 10U;
        return 12U;
    }

    [[nodiscard]] static constexpr bool IsLowHealth(uint8_t hp, uint8_t maxHp) noexcept {
        return hp > 0U && maxHp >= kMinValidMaxHp && maxHp <= kMaxValidMaxHp &&
               hp <= LowHealthThreshold(maxHp);
    }

    void NoteStateRestored() noexcept {
        mGuestSnapshot = {};
        mPendingGuestAction = {};
        mActiveSlotRequest = {};
        detail::MenuTransport().NoteGuestStateRestored();
        mBuildLatch.Reset();
        mStats.SignatureChecked = false;
        mStats.SignatureMatches = false;
        mStats.Region = AlbwBuildRegion::Unknown;
        mStats.FrustumHookPatched = false;
        mStats.CameraZoomHookPatched = false;
        mStats.MenuActionHookPatched = false;
        mStats.PreloadHookPatched = false;
        mStats.FieldMapCalcHookPatched = false;
        mFieldMapCalcOrigPc = 0U;
        mFieldMapBaseCalcPc = 0U;
        mBuild = nullptr;
        mFrustumSaved = {};
        mGameCameraProjSaved = {};
        mLookAtShiftSaved = {};
        mMenuActionStep = MenuActionStep::Idle;
        mMenuActionSaved = {};
        mDirectQuitToCaution = false;
        mDirectQuitEnteredCaution = false;
        mDirectQuitSawCaution = false;
        mDirectQuitPendingReopen = false;
        mNativeWorldPaused = false;
        mReconcilePauseAfterRestore = true;
        mOpenWarpDeferFrames = 0U;
        mOpenWarpRetryCount = 0U;
        mLastDungeonResetObj = 0U;
        mLastDungeonResetSelected = 0;
        mLastDungeonResetPlayer = 0;
        mPreloadTick = 0U;
        mLastPreloadTriggerTick = 0U;
        mPreloadRecent = {};
        mPreloadLastWorld = -1;
        mPreloadLastArea = -1;
        mSmoothDistScale = 1.0F;
        mSmoothEdgeShiftX = 0.0F;
        mSmoothEdgeShiftZ = 0.0F;
        mHasSmoothInteriorGroundY = false;
        mSmoothInteriorGroundY = 0.0F;
        mCrossingDelaySuppressFrames = 0U;
        mSuppressInputFrameDelay.store(false, std::memory_order_relaxed);
        mActiveOverworldWorld = -1;
        mActiveOverworldArea = -1;
        mPrevOverworldWorld = -1;
        mPrevOverworldArea = -1;
        mRegionGlideFrames = 0U;
        mBorderPan = {};
        mNativePan = {};
        mZoomTransition = {};
        mSteadyCam = {};
        mLastSteadyCam = {};
        mZoomReturnDepth = 0U;
        mSpanShrinking = false;
        mHasPrevNativeSpan = false;
        mPrevNativeSpan = 0.0F;
        mHasLastFinalCamAt = false;
        mLastFinalCamAtX = 0.0F;
        mLastFinalCamAtZ = 0.0F;
        mHasPrevFinalCamAt = false;
        mPrevFinalCamAtX = 0.0F;
        mPrevFinalCamAtZ = 0.0F;
        mHasLastOrigCamAt = false;
        mLastOrigCamAtX = 0.0F;
        mLastOrigCamAtZ = 0.0F;
        mEdgeShiftBlending = false;
        mWasWallMergeActive = false;
        mWasTitleOverworld = false;
        mTitleLastWorld = -1;
        mTitleLastArea = -1;
        mCameraZoomSnapNextGameplay = true;
        mCameraFovModified = false;
        mInvincibleWasApplied = false;
        mInvincibleTableReconciled = false;
        ResetRumbleState();
    }

    template <typename Memory>
    void Update(Memory& memory, const AlbwRuntimeConfig& config) noexcept {
        mWidescreenFrustumEnabled = config.WidescreenFrustumEnabled;
        mActiveTargetZoom = config.TargetCameraZoom();

        if (!EnsureSignatureChecked(memory) || mBuild == nullptr) {
            mCameraZoomSnapNextGameplay = true;
            mGuestSnapshot = {};
            mGuestSnapshot.PlayerValid = false;
            detail::MenuTransport().PublishSnapshot(mGuestSnapshot);
            return;
        }

        // Always restore any orphaned Pre-Cull frustum modification and keep
        // GameCamera::mProjection at native unscaled FOV between frames so
        // ALBW's border/dungeon camera transitions (CameraMgr::getCurrentCameraParam)
        // never read an already-zoomed FOV and double-scale it across regions.
        if (mFrustumSaved.Active) {
            RestoreFrustumSaved(memory, true);
        }
        if (mGameCameraProjSaved.Active) {
            RestoreGameCameraProjection(memory);
        }
        if (mLookAtShiftSaved.Active) {
            RestoreLookAtShiftSaved(memory);
        }

        // 1. Sync RenderCameraStereo::vtable[6] (16:9 widescreen frustum culling).
        PatchSlotIfMatched(memory, mBuild->RenderCameraStereoGetCameraSlot,
                           mBuild->RenderCameraStereoGetCameraOrigPc, kFrustumHookPc,
                           config.WidescreenFrustumEnabled, mStats.FrustumHookPatched);

        // 2. Sync sead::LookAtCamera::vtable[4] (gameplay camera distance / zoom).
        //    Keep patched while target != 1.0, smooth zoom/edge shift has not settled
        //    back to neutral, or projection was modified; cleanly restores origPc if
        //    loaded from a patched savestate while non-widescreen Normal is selected.
        const bool wantCameraZoomHook =
            mWidescreenFrustumEnabled ||
            (std::fabs(mActiveTargetZoom - 1.0F) >= kCameraZoomSnapEpsilon) ||
            !IsZoomSettledAtNormal() || !IsEdgeShiftSettledAtZero() || mCameraFovModified;
        PatchSlotIfMatched(memory, mBuild->LookAtCameraDoUpdateMatrixSlot,
                           mBuild->LookAtCameraDoUpdateMatrixOrigPc, kCameraZoomHookPc,
                           wantCameraZoomHook, mStats.CameraZoomHookPatched);

        // 2b. Sync PauseMenu::vtable[20] (direct guest menu/map actions) and
        //     BorderPreloadTrigger::vtable (overlapping-border prefetch anti-thrash).
        PatchSlotIfMatched(memory, mBuild->PauseMenuVtableSlot,
                           mBuild->PauseMenuCalcOrigPc, kMenuActionHookPc,
                           true, mStats.MenuActionHookPatched);
        PatchSlotIfMatched(memory, mBuild->BorderPreloadTriggerVtableSlot,
                           mBuild->BorderPreloadTriggerCalcOrigPc, kPreloadHookPc,
                           true, mStats.PreloadHookPatched);
        PatchFieldMapCalcHook(memory);
        ++mPreloadTick;

        // Reconcile stale ActionTable bit 0x100 flags whenever Invincible is
        // disabled (covers both live disable-edge and loading a savestate saved
        // while Invincible was enabled).
        if (!config.Invincible && (mInvincibleWasApplied || !mInvincibleTableReconciled)) {
            bool allReadable = false;
            const uint32_t cleared = SyncInvincibleActionTable(memory, false, allReadable);
            if (cleared > 0U) {
                ++mStats.InvincibleClears;
            }
            if (allReadable) {
                mInvincibleTableReconciled = true;
            }
            mInvincibleWasApplied = false;
        }

        const bool rumbleOn = IsRumbleEnabled();
        const bool needPlayerCtx =
            config.AnyCheatEnabled() || mInvincibleWasApplied || rumbleOn;

        PlayerContext playerCtx{};
        const bool playerCtxValid =
            !IsNonMainGameTask(memory) && ReadValidPlayerContext(memory, playerCtx);
        if (!playerCtxValid) {
            mCameraZoomSnapNextGameplay = true;
        }
        const bool hasPlayerCtx = needPlayerCtx && playerCtxValid;

        // 0. Native menu / minimap: read what they show, apply a queued Y / X
        //    request the way the game's own item screen does.
        AlbwMenuTransport& transport = detail::MenuTransport();
        SyncNativeMenu(memory, playerCtxValid, playerCtx, transport);

        // 3. Built-in RAM-only cheats (strictly guarded by valid in-game PlayerContext).
        if (hasPlayerCtx) {
            ApplyCheats(memory, config, playerCtx);
        }

        // 4. Passive read-only Hybrid HD Rumble polling (paused while the
        //    native Pause Menu holds the game world frozen with ducked BGM).
        const AlbwHostMenuMirror hostMenu = transport.LoadHostMenu();
        if (rumbleOn && !mNativeWorldPaused && !hostMenu.WantWorldPause) {
            PollCameraQuake(memory);
            PollPlayerRumble(memory, config, hasPlayerCtx, playerCtx);
        } else {
            ResetRumbleState();
        }
    }

    // The game refuses a slot request while one of these actions runs (its
    // own request function checks the same ids).
    [[nodiscard]] static constexpr bool ActionBlocksSlotRequest(int16_t actionId) noexcept {
        return (actionId >= 77 && actionId <= 80) || actionId == 82;
    }

    template <typename GuestState, typename Memory>
    bool ExecuteHook(uint32_t pc, GuestState& state, Memory& memory, uint32_t* nextPc) noexcept {
        if (!HandlesPc(pc)) {
            return false;
        }
        if constexpr (std::is_pointer_v<std::remove_cvref_t<decltype(state.r)>>) {
            if (state.r == nullptr) {
                return false;
            }
        }
        if (mBuild == nullptr && !mStats.SignatureChecked) {
            (void)EnsureSignatureChecked(memory);
        }
        if (mBuild == nullptr) {
            return false;
        }

        if (pc == kFrustumHookPc) {
            return ExecuteFrustumHook(state, memory, nextPc);
        }
        if (pc == kMenuActionHookPc) {
            return ExecuteMenuActionHook(state, memory, nextPc);
        }
        if (pc == kMenuActionResumePc) {
            return ExecuteMenuActionResume(state, memory, nextPc);
        }
        if (pc == kPreloadHookPc) {
            return ExecutePreloadHook(state, memory, nextPc);
        }
        if (pc == kFieldMapCalcHookPc) {
            return ExecuteFieldMapCalcHook(state, memory, nextPc);
        }
        if (pc == kFieldMapCalcPostBasePc) {
            return ExecuteFieldMapCalcPostBase(state, memory, nextPc);
        }
        return ExecuteCameraZoomHook(state, memory, nextPc);
    }

    struct OverworldSafeBounds {
        float MinX = -130.5F;
        float MaxX = 132.0F;
        float MinZ = -127.0F;
        float MaxZ = 131.5F;
        bool HardBounds = false;
        bool HasSecondaryPlane = false;
        float SecondaryY = 0.0F;
        float SecMinX = 0.0F;
        float SecMaxX = 0.0F;
        float SecMinZ = 0.0F;
        float SecMaxZ = 0.0F;
        bool HasExcludeRect = false;
        float ExclMinX = 0.0F;
        float ExclMaxX = 0.0F;
        float ExclMinZ = 0.0F;
        float ExclMaxZ = 0.0F;
    };

    // Exact per-region camera containment rectangle for every Hyrule (world=0)
    // and Lorule (world=1) area, extracted directly from FieldLight_course.byaml,
    // FieldDark_course.byaml, and each area's MainFld.bch / vanilla *_low.bch
    // solid terrain & water coverage. Keeps every 16:9 frustum (Normal, Far,
    // Very Far, custom float zoom, and Title/File Select flyovers) strictly
    // inside the active region's loaded geometry with zero blue voids.
    static constexpr float kOuterWorldHalfExtent = 128.0F;
    static constexpr float kOuterWorldMaxCoord = 128.0F;

    struct OverworldAreaCell {
        int32_t AreaId = -1; // 0-based StageMgr AreaId (FieldLightN -> N - 1)
        float MinX = 0.0F;
        float MaxX = 0.0F;
        float MinZ = 0.0F;
        float MaxZ = 0.0F;
    };

    // Exact 37-area partition of [-128, 128] x [-128, 128] (9 x 64x64 areas +
    // 28 x 32x32 areas = 64 tiles with zero overlaps and zero gaps).
    static constexpr std::array<OverworldAreaCell, 37> kOverworldGridCells{{
        { 0, -128.0F,  -64.0F, -128.0F,  -64.0F}, // Field1  (Lost Woods / Skull Woods)
        { 1,  -64.0F,  -32.0F, -128.0F,  -96.0F}, // Field2  (Rosso's Ore Mine)
        { 2,  -32.0F,   32.0F, -128.0F,  -64.0F}, // Field3  (Death Mountain West VR)
        { 3,   32.0F,   96.0F, -128.0F,  -64.0F}, // Field4  (Death Mountain East VR)
        { 4,   96.0F,  128.0F, -128.0F,  -96.0F}, // Field5  (Death Mountain NE VR)
        { 5,  -64.0F,  -32.0F,  -96.0F,  -64.0F}, // Field6  (Rosso South / Sanctuary W)
        { 6,   96.0F,  128.0F,  -96.0F,  -64.0F}, // Field7  (Zora's Domain)
        { 7, -128.0F,  -96.0F,  -64.0F,  -32.0F}, // Field8  (NW of Kakariko)
        { 8,  -96.0F,  -64.0F,  -64.0F,  -32.0F}, // Field9  (North of Kakariko)
        { 9,  -64.0F,  -32.0F,  -64.0F,  -32.0F}, // Field10 (NW of Castle)
        {10,  -32.0F,    0.0F,  -64.0F,  -32.0F}, // Field11 (Sanctuary)
        {11,    0.0F,   32.0F,  -64.0F,  -32.0F}, // Field12 (Graveyard / N of Castle)
        {12,   32.0F,   64.0F,  -64.0F,  -32.0F}, // Field13 (Witch's House W)
        {13,   64.0F,   96.0F,  -64.0F,  -32.0F}, // Field14 (Witch's House)
        {14,   96.0F,  128.0F,  -64.0F,  -32.0F}, // Field15 (Zora River South)
        {15, -128.0F,  -64.0F,  -32.0F,   32.0F}, // Field16 (Kakariko / Thieves' Town)
        {16,  -64.0F,  -32.0F,  -32.0F,    0.0F}, // Field17 (Blacksmith North)
        {17,  -32.0F,   32.0F,  -32.0F,   32.0F}, // Field18 (Hyrule / Lorule Castle)
        {18,   32.0F,   64.0F,  -32.0F,    0.0F}, // Field19 (East of Castle North)
        {19,   64.0F,  128.0F,  -32.0F,   32.0F}, // Field20 (Eastern / Dark Palace)
        {20,  -64.0F,  -32.0F,    0.0F,   32.0F}, // Field21 (Blacksmith)
        {21,   32.0F,   64.0F,    0.0F,   32.0F}, // Field22 (East of Castle South)
        {22, -128.0F,  -96.0F,   32.0F,   64.0F}, // Field23 (SW of Kakariko)
        {23,  -96.0F,  -64.0F,   32.0F,   64.0F}, // Field24 (South of Kakariko)
        {24,  -64.0F,  -32.0F,   32.0F,   64.0F}, // Field25 (Haunted Grove North)
        {25,  -32.0F,    0.0F,   32.0F,   64.0F}, // Field26 (Link's House West)
        {26,    0.0F,   32.0F,   32.0F,   64.0F}, // Field27 (Link's House)
        {27,   32.0F,   64.0F,   32.0F,   64.0F}, // Field28 (River Bridge)
        {28,   64.0F,   96.0F,   32.0F,   64.0F}, // Field29 (South of Eastern Palace W)
        {29,   96.0F,  128.0F,   32.0F,   64.0F}, // Field30 (South of Eastern Palace E)
        {30, -128.0F,  -64.0F,   64.0F,  128.0F}, // Field31 (Desert / Misery Mire)
        {31,  -64.0F,  -32.0F,   64.0F,   96.0F}, // Field32 (Swamp West North)
        {32,  -32.0F,   32.0F,   64.0F,  128.0F}, // Field33 (Great Swamp)
        {34,   32.0F,   96.0F,   64.0F,  128.0F}, // Field35 (Lake Hylia / Turtle Rock)
        {35,   96.0F,  128.0F,   64.0F,   96.0F}, // Field36 (East of Lake Hylia N)
        {36,  -64.0F,  -32.0F,   96.0F,  128.0F}, // Field37 (Swamp West South)
        {39,   96.0F,  128.0F,   96.0F,  128.0F}, // Field40 (Lake Hylia SE)
    }};

    [[nodiscard]] static constexpr int32_t FindOverworldGridAreaForPoint(
        float atX, float atZ) noexcept {
        for (const auto& cell : kOverworldGridCells) {
            const bool inX = (atX >= cell.MinX) &&
                             ((cell.MaxX >= 128.0F) ? (atX <= cell.MaxX) : (atX < cell.MaxX));
            const bool inZ = (atZ >= cell.MinZ) &&
                             ((cell.MaxZ >= 128.0F) ? (atZ <= cell.MaxZ) : (atZ < cell.MaxZ));
            if (inX && inZ) {
                return cell.AreaId;
            }
        }
        int32_t bestArea = 17;
        float bestDistSq = 1.0e30F;
        for (const auto& cell : kOverworldGridCells) {
            const float dx = (atX < cell.MinX) ? (cell.MinX - atX)
                                               : ((atX > cell.MaxX) ? (atX - cell.MaxX) : 0.0F);
            const float dz = (atZ < cell.MinZ) ? (cell.MinZ - atZ)
                                               : ((atZ > cell.MaxZ) ? (atZ - cell.MaxZ) : 0.0F);
            const float d2 = dx * dx + dz * dz;
            if (d2 < bestDistSq) {
                bestDistSq = d2;
                bestArea = cell.AreaId;
            }
        }
        return bestArea;
    }

    [[nodiscard]] static constexpr int32_t ResolveOverworldAreaId(
        int8_t world, int32_t areaId, float atX, float atZ) noexcept {
        if (world == 0 && (areaId == 33 || areaId == 37 || areaId == 38)) {
            return areaId;
        }
        if (areaId >= 0) {
            for (const auto& cell : kOverworldGridCells) {
                if (cell.AreaId == areaId) {
                    const float dx = (atX < cell.MinX) ? (cell.MinX - atX)
                                                       : ((atX > cell.MaxX) ? (atX - cell.MaxX) : 0.0F);
                    const float dz = (atZ < cell.MinZ) ? (cell.MinZ - atZ)
                                                       : ((atZ > cell.MaxZ) ? (atZ - cell.MaxZ) : 0.0F);
                    if (dx <= 20.0F && dz <= 20.0F) {
                        return areaId;
                    }
                    break;
                }
            }
        }
        return FindOverworldGridAreaForPoint(atX, atZ);
    }

    [[nodiscard]] static constexpr OverworldSafeBounds ComputeOverworldAreaBoundsById(
        int8_t world, int32_t areaId, float atX, float atZ) noexcept {
        // Isolated Hyrule stages (Lost Woods Maze, Sacred Grove, Under Bridge).
        if (world == 0 && areaId == 37) {
            constexpr OverworldSafeBounds kLostWoodsMazeIslands[10] = {
                { -35.0F,    3.0F,  105.0F,  140.0F, true}, // fld_o_P2
                {-123.5F,  -85.5F,   77.4F,  140.0F, true}, // fld_o_P4
                {-124.0F,  -86.0F,  -14.5F,   20.5F, true}, // fld_o_P2
                {  55.2F,   97.8F,   93.0F,  131.0F, true}, // fld_o_P4_B
                {  76.0F,  101.8F,  212.5F,  249.5F, true}, // fld_o_P3
                {-308.5F, -271.5F,  217.5F,  242.5F, true}, // fld_o_P3_B
                {-220.5F, -157.9F,  220.2F,  258.5F, true}, // fld_o_P4_C
                {-121.3F,  -84.2F,  -96.2F,  -71.2F, true}, // fld_o_P3_B
                { -31.0F,    7.0F,  205.5F,  240.5F, true}, // fld_o_P1
                {-218.5F, -178.9F,  105.0F,  140.0F, true}, // fld_o_P5
            };
            int bestIdx = 0;
            float bestDistSq = 1.0e30F;
            for (int i = 0; i < 10; ++i) {
                const auto& b = kLostWoodsMazeIslands[i];
                const float dx = (atX < b.MinX) ? (b.MinX - atX) : ((atX > b.MaxX) ? (atX - b.MaxX) : 0.0F);
                const float dz = (atZ < b.MinZ) ? (b.MinZ - atZ) : ((atZ > b.MaxZ) ? (atZ - b.MaxZ) : 0.0F);
                const float d2 = dx * dx + dz * dz;
                if (d2 < bestDistSq) {
                    bestDistSq = d2;
                    bestIdx = i;
                }
            }
            return kLostWoodsMazeIslands[bestIdx];
        }
        if (world == 0 && areaId == 33) {
            return {10.5F, 37.5F, 52.5F, 94.0F, true};
        }
        if (world == 0 && areaId == 38) {
            return {27.0F, 50.5F, 79.0F, 95.0F, true};
        }

        // Elevated Death Mountain VR stages (exact area cell + Y=-11 skybox SecondaryPlane).
        if (areaId == 2) {
            if (world == 1) {
                return {-32.0F, 32.0F, -124.0F, -64.0F, true, true, -11.0F, -84.0F, 156.0F, -155.0F, -49.0F};
            }
            return {-32.0F, 32.0F, -124.0F, -64.0F, true, true, -11.0F, -84.0F, 92.0F, -155.0F, -49.0F};
        }
        if (areaId == 3) {
            if (world == 1) {
                return {32.0F, 96.0F, -124.0F, -64.0F, true, true, -11.0F, -84.0F, 156.0F, -155.0F, -49.0F};
            }
            return {32.0F, 96.0F, -124.0F, -64.0F, true, true, -11.0F, -20.0F, 156.0F, -155.0F, -49.0F};
        }
        if (areaId == 4) {
            if (world == 1) {
                return {96.0F, 124.0F, -122.0F, -96.0F, true, true, -11.0F, 32.0F, 135.5F, -137.0F, -89.0F};
            }
            return {96.0F, 124.0F, -122.0F, -96.0F, true, true, -11.0F, 72.0F, 135.5F, -137.0F, -89.0F};
        }

        // Per-area exact solid bounds from MainFld.bch / vanilla SZS coverage.
        if (areaId == 0) {
            // Lost Woods / Skull Woods: MainFld stops at Z=-128.5 (Light), keep 0.5u margin.
            return {-128.0F, -64.0F, -127.5F, -64.0F, true};
        }
        if (areaId == 1) {
            // Rosso's Ore Mine: Light north cliff stops at -124.5; Dark solid to -128.0.
            return {-64.0F, -32.0F, (world == 0) ? -124.5F : -128.0F, -96.0F, true};
        }
        if (areaId == 6) {
            // Zora's Domain: keep 0.5u east margin inside 128.0.
            return {96.0F, 127.5F, -96.0F, -64.0F, true};
        }
        if (areaId == 7) {
            // Field8 (NW of Kakariko): west stops hard at -128.0, north KCL starts at -61.8.
            return {-127.5F, -96.0F, -62.0F, -32.0F, true};
        }
        if (areaId == 34) {
            // Field35 (Lake Hylia / Turtle Rock): south water edge stops at 126.5.
            return {32.0F, 96.0F, 64.0F, 126.5F, true};
        }

        for (const auto& cell : kOverworldGridCells) {
            if (cell.AreaId == areaId) {
                return {cell.MinX, cell.MaxX, cell.MinZ, cell.MaxZ, true};
            }
        }
        return {-32.0F, 32.0F, -32.0F, 32.0F, true};
    }

    [[nodiscard]] static constexpr OverworldSafeBounds ComputeOverworldSafeCameraBounds(
        int8_t world, int32_t areaId, float atX, float atZ) noexcept {
        const int32_t resolvedArea = ResolveOverworldAreaId(world, areaId, atX, atZ);
        return ComputeOverworldAreaBoundsById(world, resolvedArea, atX, atZ);
    }

    [[nodiscard]] static constexpr OverworldSafeBounds ComputeOverworldSafeCameraBounds(
        int8_t world, float atX, float atZ) noexcept {
        return ComputeOverworldSafeCameraBounds(world, -1, atX, atZ);
    }

    // Computes a silky-smooth crossing-corridor clamp when transitioning
    // between two adjacent same-world areas (while ALBW natively holds both
    // regions loaded during the border camera scroll). Returns false if the
    // two areas are not adjacent or the camera is not near their shared seam.
    [[nodiscard]] static constexpr bool TryComputeRegionGlideBounds(
        const OverworldSafeBounds& prev,
        const OverworldSafeBounds& cur,
        float atX, float atZ,
        uint32_t remainingFrames,
        OverworldSafeBounds& outZone) noexcept {
        if (remainingFrames == 0U || prev.HasSecondaryPlane || cur.HasSecondaryPlane) {
            return false;
        }
        const float closeT =
            (remainingFrames >= kRegionGlideHoldFrames)
                ? 0.0F
                : (1.0F - static_cast<float>(remainingFrames) /
                              static_cast<float>(kRegionGlideHoldFrames));
        constexpr float kSeamEps = 1.0F;
        constexpr float kMinPerpOverlap = 16.0F;
        constexpr float kMaxCamFromSeam = 28.0F;

        const float overlapZMin = std::max(prev.MinZ, cur.MinZ);
        const float overlapZMax = std::min(prev.MaxZ, cur.MaxZ);
        if ((overlapZMax - overlapZMin) >= kMinPerpOverlap) {
            // Crossed East (prev.MaxX == cur.MinX): ALBW holds both prev and cur
            // loaded throughout its native ~35-frame border pan.
            if (std::fabs(prev.MaxX - cur.MinX) <= kSeamEps &&
                std::fabs(atX - cur.MinX) <= kMaxCamFromSeam) {
                const float openMinX = prev.MinX;
                outZone = cur;
                outZone.MinX = openMinX + (cur.MinX - openMinX) * closeT;
                outZone.MinZ = overlapZMin + (cur.MinZ - overlapZMin) * closeT;
                outZone.MaxZ = overlapZMax + (cur.MaxZ - overlapZMax) * closeT;
                outZone.HardBounds = true;
                return true;
            }
            // Crossed West (cur.MaxX == prev.MinX)
            if (std::fabs(cur.MaxX - prev.MinX) <= kSeamEps &&
                std::fabs(atX - cur.MaxX) <= kMaxCamFromSeam) {
                const float openMaxX = prev.MaxX;
                outZone = cur;
                outZone.MaxX = openMaxX + (cur.MaxX - openMaxX) * closeT;
                outZone.MinZ = overlapZMin + (cur.MinZ - overlapZMin) * closeT;
                outZone.MaxZ = overlapZMax + (cur.MaxZ - overlapZMax) * closeT;
                outZone.HardBounds = true;
                return true;
            }
        }

        const float overlapXMin = std::max(prev.MinX, cur.MinX);
        const float overlapXMax = std::min(prev.MaxX, cur.MaxX);
        if ((overlapXMax - overlapXMin) >= kMinPerpOverlap) {
            // Crossed South (prev.MaxZ == cur.MinZ)
            if (std::fabs(prev.MaxZ - cur.MinZ) <= kSeamEps &&
                std::fabs(atZ - cur.MinZ) <= kMaxCamFromSeam) {
                const float openMinZ = prev.MinZ;
                outZone = cur;
                outZone.MinZ = openMinZ + (cur.MinZ - openMinZ) * closeT;
                outZone.MinX = overlapXMin + (cur.MinX - overlapXMin) * closeT;
                outZone.MaxX = overlapXMax + (cur.MaxX - overlapXMax) * closeT;
                outZone.HardBounds = true;
                return true;
            }
            // Crossed North (cur.MaxZ == prev.MinZ)
            if (std::fabs(cur.MaxZ - prev.MinZ) <= kSeamEps &&
                std::fabs(atZ - cur.MaxZ) <= kMaxCamFromSeam) {
                const float openMaxZ = prev.MaxZ;
                outZone = cur;
                outZone.MaxZ = openMaxZ + (cur.MaxZ - openMaxZ) * closeT;
                outZone.MinX = overlapXMin + (cur.MinX - overlapXMin) * closeT;
                outZone.MaxX = overlapXMax + (cur.MaxX - overlapXMax) * closeT;
                outZone.HardBounds = true;
                return true;
            }
        }
        return false;
    }

  private:
    enum class MenuActionStep : uint8_t {
        Idle = 0,
        AfterFieldMapChangeState,
        AfterPinPlace,
        AfterPinRefresh,
        AfterPinSave,
        AfterCanOpenWarp,
        AfterWarpIsAllowed,
        AfterMainSystemWarp,
        AfterOpenWarpStateChange,
        AfterPauseCanToggle,
        AfterOpenPauseMenu,
        AfterPauseFirstCalc,
        AfterPauseChangeToOutEnd,
        AfterPauseChangeToCaution,
        AfterClosePauseMenu,
        AfterDungeonMapResetFloor,
        AfterEnterWorldPauseSnd,
        AfterExitWorldPauseGame,
        AfterWorldPauseDone,
        AfterQuitPrepUnpauseGame,
        AfterQuitPrepUnduckSnd,
    };

    struct MenuActionSavedState {
        uint32_t R0 = 0U;
        uint32_t R1 = 0U;
        uint32_t R2 = 0U;
        uint32_t R3 = 0U;
        uint32_t R12 = 0U;
        uint32_t Sp = 0U;
        uint32_t Lr = 0U;
        uint32_t UiMgr = 0U;
        uint32_t MainSystem = 0U;
        uint32_t FieldMap = 0U;
        uint32_t PauseMenu = 0U;
        uint32_t GameMgr = 0U;
        uint32_t SoundMgr = 0U;
        uint32_t ScratchSp = 0U;
        uint64_t ActionSeq = 0U;
    };

    struct PreloadSeenEntry {
        bool Valid = false;
        int8_t World = -1;
        int32_t Area = -1;
        uint64_t LastTick = 0U;
    };

    template <typename GuestState>
    void RestoreMenuActionAndBranchOrig(GuestState& state, uint32_t* nextPc) noexcept {
        state.r[0] = mMenuActionSaved.R0;
        state.r[1] = mMenuActionSaved.R1;
        state.r[2] = mMenuActionSaved.R2;
        state.r[3] = mMenuActionSaved.R3;
        state.r[12] = mMenuActionSaved.R12;
        state.r[13] = mMenuActionSaved.Sp;
        state.r[14] = mMenuActionSaved.Lr;
        mMenuActionStep = MenuActionStep::Idle;
        const uint32_t origPc = mBuild->PauseMenuCalcOrigPc;
        state.r[15] = origPc;
        if (nextPc != nullptr) {
            *nextPc = origPc;
        }
    }

    template <typename GuestState>
    void InvokeGuestHelper(GuestState& state, uint32_t* nextPc, uint32_t targetPc,
                           MenuActionStep resumeStep, uint32_t a0, uint32_t a1 = 0U,
                           uint32_t a2 = 0U, uint32_t spOverride = 0U) noexcept {
        mMenuActionStep = resumeStep;
        state.r[0] = a0;
        state.r[1] = a1;
        state.r[2] = a2;
        if (spOverride != 0U) {
            state.r[13] = spOverride;
        }
        state.r[14] = kMenuActionResumePc;
        state.r[15] = targetPc;
        if (nextPc != nullptr) {
            *nextPc = targetPc;
        }
    }

    // Executes queued direct guest actions from the native menu (map zoom at
    // cursor, zoom out, pin placement, Irene's Bell fast travel, and Return to
    // Title straight to G_CautionWindow_00) without any timed input injection.
    template <typename GuestState, typename Memory>
    bool ExecuteMenuActionHook(GuestState& state, Memory& memory, uint32_t* nextPc) noexcept {
        if (mGameCameraProjSaved.Active) {
            RestoreGameCameraProjection(memory);
        }
        const uint32_t origPc = mBuild->PauseMenuCalcOrigPc;
        const auto branchOrig = [&]() noexcept -> bool {
            state.r[15] = origPc;
            if (nextPc != nullptr) {
                *nextPc = origPc;
            }
            return true;
        };

        const uint32_t pauseMenu = state.r[0];
        if (!IsValidHeapPtr(pauseMenu)) {
            return branchOrig();
        }
        uint32_t uiMgr = 0U;
        if (!ReadU32(memory, mBuild->UiMgrStaticPtr, uiMgr) || !IsValidHeapPtr(uiMgr)) {
            return branchOrig();
        }

        const auto saveCaller = [&]() noexcept {
            mMenuActionSaved = {};
            mMenuActionSaved.R0 = state.r[0];
            mMenuActionSaved.R1 = state.r[1];
            mMenuActionSaved.R2 = state.r[2];
            mMenuActionSaved.R3 = state.r[3];
            mMenuActionSaved.R12 = state.r[12];
            mMenuActionSaved.Sp = state.r[13];
            mMenuActionSaved.Lr = state.r[14];
            mMenuActionSaved.UiMgr = uiMgr;
            mMenuActionSaved.PauseMenu = pauseMenu;
        };

        const auto readPauseManagers = [&](uint32_t& outGameMgr, uint32_t& outSoundMgr) noexcept -> bool {
            if (mBuild->GameMgrStaticPtr == 0U || mBuild->SoundMgrStaticPtr == 0U ||
                mBuild->GameMgrSetPausePc == 0U || mBuild->SoundMgrEnterItemMenuPc == 0U ||
                mBuild->SoundMgrExitItemMenuPc == 0U) {
                return false;
            }
            return ReadU32(memory, mBuild->GameMgrStaticPtr, outGameMgr) && IsValidHeapPtr(outGameMgr) &&
                   ReadU32(memory, mBuild->SoundMgrStaticPtr, outSoundMgr) && IsValidHeapPtr(outSoundMgr);
        };

        AlbwMenuTransport& transport = detail::MenuTransport();
        const AlbwHostMenuMirror hostMenu = transport.LoadHostMenu();
        if (!mPendingGuestAction.Pending) {
            AlbwMenuActionRequest popped{};
            if (transport.PopAction(popped)) {
                mPendingGuestAction = popped;
            }
        }

        // 0. Reconcile orphaned native world-pause/duck state if a savestate was
        //    captured from System -> Starboard Settings (where GameMgr+0x22 == 1
        //    and SoundMgr+0x7A == 1 in guest RAM while our menu is now closed).
        if (mReconcilePauseAfterRestore) {
            uint32_t gm = 0U;
            uint32_t sm = 0U;
            if (readPauseManagers(gm, sm)) {
                mReconcilePauseAfterRestore = false;
                uint8_t openA = 1U;
                uint8_t openB = 1U;
                uint8_t gmPaused = 0U;
                uint8_t smDucked = 0U;
                uint8_t taskKind = 1U;
                if (!hostMenu.WantWorldPause && !mDirectQuitToCaution &&
                    ReadU8(memory, pauseMenu + kPauseMenuOpenAOffset, openA) &&
                    ReadU8(memory, pauseMenu + kPauseMenuOpenBOffset, openB) &&
                    openA == 0U && openB == 0U &&
                    ReadU8(memory, gm + kGameMgrTaskKindOffset, taskKind) && taskKind == 0U &&
                    ReadU8(memory, gm + kGameMgrPausedOffset, gmPaused) && gmPaused != 0U &&
                    ReadU8(memory, sm + kSoundMgrMenuDuckedOffset, smDucked) && smDucked != 0U) {
                    bool nativeItemMenuOpen = false;
                    uint32_t mainSys = 0U;
                    uint8_t msCur = 0U;
                    uint8_t msNxt = 0U;
                    uint8_t msState = 0U;
                    uint16_t dynType = 0U;
                    if (ReadU32(memory, uiMgr + kUiMgrMainSystemOffset, mainSys) && IsValidHeapPtr(mainSys) &&
                        ReadU8(memory, mainSys + kUiWidgetCurStateOffset, msCur) &&
                        ReadU8(memory, mainSys + kUiWidgetNextStateOffset, msNxt) &&
                        ReadU8(memory, mainSys + kMainSystemStateCurOffset, msState) &&
                        msCur == 3U && msNxt == 3U && msState == kMainSystemStateItemMenu) {
                        nativeItemMenuOpen = true;
                    }
                    if (ReadU16(memory, uiMgr + kUiMgrDynWidgetTypeOffset, dynType) && dynType == 3U) {
                        nativeItemMenuOpen = true;
                    }
                    if (!nativeItemMenuOpen) {
                        saveCaller();
                        mMenuActionSaved.GameMgr = gm;
                        mMenuActionSaved.SoundMgr = sm;
                        InvokeGuestHelper(state, nextPc, mBuild->GameMgrSetPausePc,
                                          MenuActionStep::AfterExitWorldPauseGame, gm, 0U);
                        return true;
                    }
                }
            }
        }

        // 1. Continue direct-to-caution Return to Title state machine:
        //    PauseMenu states (0x6a6550):
        //      0 = cState_BtnIn, 1 = cState_SelectCnt, 2 = cState_SelectEnd,
        //      3 = cState_BtnOutEnd, 4 = cState_BtnInEnd, 5 = cState_SelectCancel,
        //      6 = cState_SelectOK, 7 = cState_BtnOutCancel, 8 = cState_End.
        //    - AfterOpenPauseMenu chains 0 -> 3 -> 4 on the exact same frame so
        //      G_Pause_00 never appears on screen.
        //    - State 5 (SelectCancel) and state 6 (SelectOK) are both live
        //      caution confirmation states (moving cursor to OK enters state 6).
        //    - Only state 7 (cState_BtnOutCancel) closes the caution back to the
        //      native System menu once PauseMenu finishes closing (openA==0 && openB==0).
        if (mDirectQuitPendingReopen) {
            uint8_t openA = 1U;
            uint8_t openB = 1U;
            if (ReadU8(memory, pauseMenu + kPauseMenuOpenAOffset, openA) &&
                ReadU8(memory, pauseMenu + kPauseMenuOpenBOffset, openB) &&
                openA == 0U && openB == 0U) {
                mDirectQuitPendingReopen = false;
                transport.ReopenSystemMenu.store(true, std::memory_order_release);
            }
        }
        if (mDirectQuitToCaution) {
            uint8_t openA = 0U;
            uint8_t openB = 0U;
            uint8_t pState = 0xFFU;
            if (ReadU8(memory, pauseMenu + kPauseMenuOpenAOffset, openA) &&
                ReadU8(memory, pauseMenu + kPauseMenuOpenBOffset, openB) &&
                ReadU8(memory, pauseMenu + kPauseMenuStateCurOffset, pState)) {
                if (openA == 0U && openB == 0U) {
                    mDirectQuitToCaution = false;
                    mDirectQuitEnteredCaution = false;
                    mDirectQuitSawCaution = false;
                } else if (!mDirectQuitEnteredCaution && pState == 0U) {
                    saveCaller();
                    InvokeGuestHelper(state, nextPc, mBuild->PauseMenuChangeStatePc,
                                      MenuActionStep::AfterPauseChangeToOutEnd,
                                      pauseMenu + kPauseMenuStateMgrOffset, 3U);
                    return true;
                } else if (mDirectQuitEnteredCaution && (pState == 5U || pState == 6U)) {
                    mDirectQuitSawCaution = true;
                } else if (mDirectQuitEnteredCaution && pState == 7U) {
                    mDirectQuitToCaution = false;
                    mDirectQuitEnteredCaution = false;
                    mDirectQuitSawCaution = false;
                    mDirectQuitPendingReopen = false;
                    // Reopen our opaque System menu immediately on Cancel so
                    // PauseMenu finishes closing behind it with zero HUD leak.
                    transport.ReopenSystemMenu.store(true, std::memory_order_release);
                    saveCaller();
                    InvokeGuestHelper(state, nextPc, mBuild->UiMgrClosePauseMenuPc,
                                      MenuActionStep::AfterClosePauseMenu, uiMgr);
                    return true;
                }
            }
        }

        // 1b. Native 3DS Item-Menu world freeze + 40% BGM ducking for our Pause
        //     Menu (Items | Gear | System): freezes TaskMainGame (Link, enemies,
        //     timers, lava, stamina, particles) via GameMgr::setPause(1) while
        //     keeping SoundMgr running with BGM smoothly faded to 40% and world /
        //     ambient SE muted via SoundMgr::enterItemMenu / exitItemMenu.
        //     OpenQuitConfirm handles its own same-frame unpause + unduck chain.
        const bool isQuitConfirmAction =
            mPendingGuestAction.Pending && mPendingGuestAction.Kind == AlbwMenuActionKind::OpenQuitConfirm;
        if (!isQuitConfirmAction) {
            if (mNativeWorldPaused && !hostMenu.WantWorldPause) {
                mNativeWorldPaused = false;
                uint32_t gm = 0U;
                uint32_t sm = 0U;
                if (readPauseManagers(gm, sm)) {
                    saveCaller();
                    mMenuActionSaved.GameMgr = gm;
                    mMenuActionSaved.SoundMgr = sm;
                    InvokeGuestHelper(state, nextPc, mBuild->GameMgrSetPausePc,
                                      MenuActionStep::AfterExitWorldPauseGame, gm, 0U);
                    return true;
                }
            } else if (hostMenu.WantWorldPause && !mNativeWorldPaused && !mDirectQuitToCaution) {
                uint8_t openA = 1U;
                uint8_t openB = 1U;
                uint32_t gm = 0U;
                uint32_t sm = 0U;
                uint8_t taskKind = 1U;
                if (ReadU8(memory, pauseMenu + kPauseMenuOpenAOffset, openA) &&
                    ReadU8(memory, pauseMenu + kPauseMenuOpenBOffset, openB) &&
                    openA == 0U && openB == 0U &&
                    readPauseManagers(gm, sm) &&
                    ReadU8(memory, gm + kGameMgrTaskKindOffset, taskKind) && taskKind == 0U) {
                    mNativeWorldPaused = true;
                    saveCaller();
                    mMenuActionSaved.GameMgr = gm;
                    mMenuActionSaved.SoundMgr = sm;
                    InvokeGuestHelper(state, nextPc, mBuild->SoundMgrEnterItemMenuPc,
                                      MenuActionStep::AfterEnterWorldPauseSnd, sm);
                    return true;
                }
            } else if (mNativeWorldPaused) {
                uint32_t gm = 0U;
                uint32_t sm = 0U;
                uint8_t taskKind = 0U;
                if (readPauseManagers(gm, sm) &&
                    ReadU8(memory, gm + kGameMgrTaskKindOffset, taskKind) && taskKind != 0U) {
                    mNativeWorldPaused = false;
                }
            }
        }

        // 2. Consume at most one pending direct action queued by AlbwMenuHandleInput,
        //    auto-complete the 3DS touch-screen Lamp equip tutorial (cStep_Tutorial)
        //    once the player has equipped an item via our native Items menu, or
        //    auto-sync the dungeon minimap back to Link's current floor once the
        //    full map menu is closed.
        if (!mPendingGuestAction.Pending) {
            if (!hostMenu.MenuOpen || hostMenu.MenuTab != AlbwMenuTab::Map) {
                mOpenWarpDeferFrames = 0U;
                mOpenWarpRetryCount = 0U;
            }
            if (!hostMenu.MenuOpen && !mDirectQuitToCaution &&
                mBuild->MainSystemChangeStatePc != 0U && mBuild->EventFlagMgrStaticPtr != 0U &&
                mGuestSnapshot.PlayerValid &&
                (mGuestSnapshot.SlotY != AlbwInv::kNone || mGuestSnapshot.SlotX != AlbwInv::kNone)) {
                uint32_t mainSysTut = 0U;
                uint8_t msStep = 0U;
                if (ReadU32(memory, uiMgr + kUiMgrMainSystemOffset, mainSysTut) &&
                    IsValidHeapPtr(mainSysTut) &&
                    ReadU8(memory, mainSysTut + kMainSystemStepCurOffset, msStep) &&
                    msStep == kMainSystemStepTutorial) {
                    uint32_t flagMgr = 0U;
                    uint32_t word = 0U;
                    const uint32_t wordOff = kEventFlagMgrBitsOffset + (kFlagBitItemTutorialDone >> 5U) * 4U;
                    if (ReadU32(memory, mBuild->EventFlagMgrStaticPtr, flagMgr) && IsValidHeapPtr(flagMgr) &&
                        ReadU32(memory, flagMgr + wordOff, word)) {
                        const uint32_t bit = 1U << (kFlagBitItemTutorialDone & 31U);
                        if ((word & bit) == 0U) {
                            (void)WriteHostU32(memory, flagMgr + wordOff, word | bit);
                        }
                    }
                    saveCaller();
                    ++mStats.DirectMenuActions;
                    InvokeGuestHelper(state, nextPc, mBuild->MainSystemChangeStatePc,
                                      MenuActionStep::AfterMainSystemWarp,
                                      mainSysTut + kMainSystemStepMgrOffset, kMainSystemStepMap);
                    return true;
                }
            }
            if (hostMenu.MenuOpen || !AlbwIsDungeon(mGuestSnapshot.World)) {
                mLastDungeonResetObj = 0U;
                return branchOrig();
            }
            if (!hostMenu.CloseToMinimap && !mDirectQuitToCaution &&
                mBuild->DungeonMapVtable != 0U && mBuild->DungeonMapResetToPlayerFloorPc != 0U) {
                uint32_t mainSys = 0U;
                if (ReadU32(memory, uiMgr + kUiMgrMainSystemOffset, mainSys) && IsValidHeapPtr(mainSys)) {
                    for (const uint32_t slotOff : kMainSystemDungeonMapSlotOffsets) {
                        uint32_t candidate = 0U;
                        uint32_t vt = 0U;
                        if (!ReadU32(memory, mainSys + slotOff, candidate) || !IsValidHeapPtr(candidate) ||
                            !ReadU32(memory, candidate, vt) || vt != mBuild->DungeonMapVtable) {
                            continue;
                        }
                        uint8_t isActive = 0U;
                        uint8_t rawPlayerFloor = 0U;
                        uint8_t rawSelectedFloor = 0U;
                        if (ReadU8(memory, candidate + kDungeonMapActiveOffset, isActive) && isActive != 0U &&
                            ReadU8(memory, candidate + kDungeonMapPlayerFloorOffset, rawPlayerFloor) &&
                            ReadU8(memory, candidate + kDungeonMapSelectedFloorOffset, rawSelectedFloor)) {
                            const auto playerFloor = static_cast<int8_t>(rawPlayerFloor);
                            const auto selectedFloor = static_cast<int8_t>(rawSelectedFloor);
                            if (selectedFloor == playerFloor) {
                                mLastDungeonResetObj = 0U;
                            } else if (playerFloor != 0 &&
                                       (candidate != mLastDungeonResetObj ||
                                        selectedFloor != mLastDungeonResetSelected ||
                                        playerFloor != mLastDungeonResetPlayer)) {
                                mLastDungeonResetObj = candidate;
                                mLastDungeonResetSelected = selectedFloor;
                                mLastDungeonResetPlayer = playerFloor;
                                saveCaller();
                                ++mStats.DirectMenuActions;
                                InvokeGuestHelper(state, nextPc, mBuild->DungeonMapResetToPlayerFloorPc,
                                                  MenuActionStep::AfterDungeonMapResetFloor, candidate);
                                return true;
                            }
                        }
                        break;
                    }
                }
            }
            return branchOrig();
        }
        const AlbwMenuActionRequest req = mPendingGuestAction;
        mPendingGuestAction = {};
        const auto finishAction = [&]() noexcept { transport.MarkActionDone(req.Seq); };

        uint32_t mainSys = 0U;
        uint32_t fieldMap = 0U;
        uint32_t fieldMapVt = 0U;
        const bool hasMainSys =
            ReadU32(memory, uiMgr + kUiMgrMainSystemOffset, mainSys) && IsValidHeapPtr(mainSys);
        const bool hasFieldMap =
            hasMainSys &&
            ReadU32(memory, mainSys + kMainSystemFieldMapOffset, fieldMap) && IsValidHeapPtr(fieldMap) &&
            ReadU32(memory, fieldMap, fieldMapVt) && fieldMapVt == mBuild->FieldMapVtable;

        if (req.Kind == AlbwMenuActionKind::ZoomInAt) {
            finishAction();
            uint8_t zoomCur = 0xFFU;
            if (!hasFieldMap || !ReadU8(memory, fieldMap + kFieldMapZoomCurOffset, zoomCur) ||
                zoomCur != kFieldMapZoomOutState) {
                return branchOrig();
            }
            float panX = 0.0F;
            float panY = 0.0F;
            if (req.PinColor == 99U && mGuestSnapshot.PlayerValid &&
                std::isfinite(mGuestSnapshot.PosX) && std::isfinite(mGuestSnapshot.PosZ)) {
                panX = std::clamp(mGuestSnapshot.PosX * -kFieldMapWorldToPanScale,
                                  -kFieldMapPanLimit, kFieldMapPanLimit);
                panY = std::clamp(mGuestSnapshot.PosZ * kFieldMapWorldToPanScale,
                                  -kFieldMapPanLimit, kFieldMapPanLimit);
            } else {
                const float cx = req.ScreenX - 160.0F;
                const float cy = 120.0F - req.ScreenY;
                panX = std::floor(std::clamp((kFieldMapCenterX - cx) * kFieldMapZoomRatio,
                                             -kFieldMapPanLimit, kFieldMapPanLimit));
                panY = std::floor(std::clamp((kFieldMapCenterY - cy) * kFieldMapZoomRatio,
                                             -kFieldMapPanLimit, kFieldMapPanLimit));
            }
            uint32_t curXBits = 0U;
            uint32_t curYBits = 0U;
            (void)ReadU32(memory, fieldMap + kFieldMapPanCurXOffset, curXBits);
            (void)ReadU32(memory, fieldMap + kFieldMapPanCurYOffset, curYBits);
            (void)WriteHostU32(memory, fieldMap + kFieldMapPanTargetXOffset, std::bit_cast<uint32_t>(panX));
            (void)WriteHostU32(memory, fieldMap + kFieldMapPanTargetYOffset, std::bit_cast<uint32_t>(panY));
            (void)WriteHostU32(memory, fieldMap + kFieldMapPanStartXOffset, curXBits);
            (void)WriteHostU32(memory, fieldMap + kFieldMapPanStartYOffset, curYBits);
            (void)WriteHostU32(memory, fieldMap + kFieldMapZoomFramesOffset, std::bit_cast<uint32_t>(24.0F));
            (void)WriteHostU8(memory, fieldMap + kFieldMapDragFlagOffset, 0U);
            saveCaller();
            mMenuActionSaved.FieldMap = fieldMap;
            ++mStats.DirectMenuActions;
            InvokeGuestHelper(state, nextPc, mBuild->FieldMapChangeStatePc,
                              MenuActionStep::AfterFieldMapChangeState,
                              fieldMap + kFieldMapStateMgrOffset, kFieldMapZoomingInState);
            return true;
        }

        if (req.Kind == AlbwMenuActionKind::ZoomOut) {
            finishAction();
            uint8_t zoomCur = 0xFFU;
            if (!hasFieldMap || !ReadU8(memory, fieldMap + kFieldMapZoomCurOffset, zoomCur) ||
                zoomCur != kFieldMapZoomedState) {
                return branchOrig();
            }
            (void)WriteHostU8(memory, fieldMap + kFieldMapDragFlagOffset, 0U);
            saveCaller();
            mMenuActionSaved.FieldMap = fieldMap;
            ++mStats.DirectMenuActions;
            InvokeGuestHelper(state, nextPc, mBuild->FieldMapChangeStatePc,
                              MenuActionStep::AfterFieldMapChangeState,
                              fieldMap + kFieldMapStateMgrOffset, kFieldMapZoomingOutState);
            return true;
        }

        if (req.Kind == AlbwMenuActionKind::PlacePinAt) {
            finishAction();
            uint8_t zoomCur = 0xFFU;
            if (!hasFieldMap || !ReadU8(memory, fieldMap + kFieldMapZoomCurOffset, zoomCur) ||
                (zoomCur != kFieldMapZoomOutState && zoomCur != kFieldMapZoomedState)) {
                return branchOrig();
            }
            const float cx = req.ScreenX - 160.0F;
            const float cy = 120.0F - req.ScreenY;
            float mapX = 0.0F;
            float mapY = 0.0F;
            if (zoomCur == kFieldMapZoomedState) {
                uint32_t panPane = 0U;
                uint32_t pxBits = 0U;
                uint32_t pyBits = 0U;
                if (!ReadU32(memory, fieldMap + kFieldMapPanPaneOffset, panPane) ||
                    !IsValidHeapPtr(panPane) ||
                    !ReadU32(memory, panPane + kPanePosOffset, pxBits) ||
                    !ReadU32(memory, panPane + kPanePosOffset + 4U, pyBits)) {
                    return branchOrig();
                }
                mapX = cx - std::bit_cast<float>(pxBits);
                mapY = cy - std::bit_cast<float>(pyBits);
            } else {
                mapX = kFieldMapCenterX + (cx - kFieldMapCenterX) * kFieldMapZoomRatio;
                mapY = kFieldMapCenterY + (cy - kFieldMapCenterY) * kFieldMapZoomRatio;
            }
            const uint32_t scratchSp = (state.r[13] - 16U) & ~7U;
            if (!WriteU32(memory, scratchSp, std::bit_cast<uint32_t>(mapX)) ||
                !WriteU32(memory, scratchSp + 4U, std::bit_cast<uint32_t>(mapY))) {
                return branchOrig();
            }
            const uint32_t pinColor = (req.PinColor >= 1U && req.PinColor <= 3U) ? req.PinColor : 1U;
            saveCaller();
            mMenuActionSaved.FieldMap = fieldMap;
            mMenuActionSaved.ScratchSp = scratchSp;
            ++mStats.DirectMenuActions;
            InvokeGuestHelper(state, nextPc, mBuild->FieldMapPlacePinAnimatedPc,
                              MenuActionStep::AfterPinPlace,
                              fieldMap, scratchSp, pinColor, scratchSp);
            return true;
        }

        if (req.Kind == AlbwMenuActionKind::OpenWarp) {
            if (!hasMainSys) {
                mOpenWarpDeferFrames = 0U;
                mOpenWarpRetryCount = 0U;
                transport.WarpRejected.store(true, std::memory_order_release);
                finishAction();
                return branchOrig();
            }
            // 1. Wait if GameMgr world-pause is still releasing (e.g. fast tab
            //    switch from Pause Menu -> Map -> Y) so TaskMainGame ticks.
            uint32_t gm = 0U;
            uint32_t sm = 0U;
            uint8_t gmPaused = 0U;
            if (readPauseManagers(gm, sm) &&
                ReadU8(memory, gm + kGameMgrPausedOffset, gmPaused) && gmPaused != 0U) {
                if (mOpenWarpDeferFrames < kOpenWarpMaxDeferFrames) {
                    ++mOpenWarpDeferFrames;
                    mPendingGuestAction = req;
                } else {
                    mOpenWarpDeferFrames = 0U;
                    mOpenWarpRetryCount = 0U;
                    transport.WarpRejected.store(true, std::memory_order_release);
                    finishAction();
                }
                return branchOrig();
            }
            // 2. FieldMap only reads [FieldMap + 0x284] (WarpMap slide trigger)
            //    in State 0 (ZoomOut) and State 7 (EndKinsta) -- NEVER in ZoomedIn
            //    (State 2) or mid-zoom (States 1/3). Zoom FieldMap back to State 0
            //    first so pressing Y from a zoomed map works on the very first press.
            if (hasFieldMap) {
                uint8_t zoomCur = kFieldMapZoomOutState;
                if (ReadU8(memory, fieldMap + kFieldMapZoomCurOffset, zoomCur) &&
                    zoomCur != kFieldMapZoomOutState) {
                    if (mOpenWarpDeferFrames >= kOpenWarpMaxDeferFrames) {
                        mOpenWarpDeferFrames = 0U;
                        mOpenWarpRetryCount = 0U;
                        transport.WarpRejected.store(true, std::memory_order_release);
                        finishAction();
                        return branchOrig();
                    }
                    ++mOpenWarpDeferFrames;
                    mPendingGuestAction = req;
                    if (zoomCur == kFieldMapZoomedState && mBuild->FieldMapChangeStatePc != 0U) {
                        (void)WriteHostU8(memory, fieldMap + kFieldMapDragFlagOffset, 0U);
                        saveCaller();
                        mMenuActionSaved.FieldMap = fieldMap;
                        InvokeGuestHelper(state, nextPc, mBuild->FieldMapChangeStatePc,
                                          MenuActionStep::AfterFieldMapChangeState,
                                          fieldMap + kFieldMapStateMgrOffset,
                                          kFieldMapZoomingOutState);
                        return true;
                    }
                    return branchOrig();
                }
            }
            // 3. Ensure MainSystem is in State 0 (Normal) before entering State 1
            //    (Warp). If already in State 1 (Warp), we're done; if transitioning
            //    from another state, defer cleanly until it settles.
            uint8_t msCur = 0U;
            if (ReadU8(memory, mainSys + kMainSystemStateCurOffset, msCur)) {
                if (msCur == kMainSystemStateWarp) {
                    mOpenWarpDeferFrames = 0U;
                    mOpenWarpRetryCount = 0U;
                    finishAction();
                    return branchOrig();
                }
                if (msCur != 0U) {
                    if (mOpenWarpDeferFrames < kOpenWarpMaxDeferFrames) {
                        ++mOpenWarpDeferFrames;
                        mPendingGuestAction = req;
                    } else {
                        mOpenWarpDeferFrames = 0U;
                        mOpenWarpRetryCount = 0U;
                        transport.WarpRejected.store(true, std::memory_order_release);
                        finishAction();
                    }
                    return branchOrig();
                }
            }
            saveCaller();
            mMenuActionSaved.MainSystem = mainSys;
            mMenuActionSaved.ActionSeq = req.Seq;
            InvokeGuestHelper(state, nextPc, mBuild->UiMgrCanOpenWarpPc,
                              MenuActionStep::AfterCanOpenWarp, uiMgr);
            return true;
        }

        if (req.Kind == AlbwMenuActionKind::ClosePinMenu ||
            req.Kind == AlbwMenuActionKind::SetPinColor ||
            req.Kind == AlbwMenuActionKind::DeletePin) {
            finishAction();
            uint32_t pinMenu = 0U;
            uint8_t cur = 0U;
            uint8_t nxt = 0U;
            if (ReadU32(memory, uiMgr + kUiMgrPinMenuOffset, pinMenu) &&
                IsValidHeapPtr(pinMenu) &&
                ReadU8(memory, pinMenu + kUiWidgetCurStateOffset, cur) &&
                ReadU8(memory, pinMenu + kUiWidgetNextStateOffset, nxt) &&
                ((cur >= 1U && cur <= 3U) || (nxt >= 1U && nxt <= 3U))) {
                if (req.Kind == AlbwMenuActionKind::DeletePin) {
                    uint8_t mask = 0U;
                    (void)ReadU8(memory, pinMenu + kPinMenuActionMaskOffset, mask);
                    (void)WriteHostU8(memory, pinMenu + kPinMenuActionMaskOffset,
                                      static_cast<uint8_t>(mask | 1U));
                } else if (req.Kind == AlbwMenuActionKind::SetPinColor) {
                    const uint8_t color = (req.PinColor >= 1U && req.PinColor <= 3U) ? req.PinColor : 1U;
                    uint8_t mask = 0U;
                    (void)ReadU8(memory, pinMenu + kPinMenuActionMaskOffset, mask);
                    (void)WriteHostU8(memory, pinMenu + kPinMenuColorOffset, color);
                    (void)WriteHostU8(memory, pinMenu + kPinMenuActionMaskOffset,
                                      static_cast<uint8_t>(mask | static_cast<uint8_t>(1U << color)));
                }
                // Exact native UiWidget::close() transition (0x12c718):
                // (cur == 3 && nxt == 3) -> 4 (close anim), else -> 2.
                const uint8_t closeState = (cur == 3U && nxt == 3U) ? 4U : 2U;
                (void)WriteHostU8(memory, pinMenu + kUiWidgetNextStateOffset, closeState);
                ++mStats.DirectMenuActions;
            }
            return branchOrig();
        }

        if (req.Kind == AlbwMenuActionKind::OpenKinstaMap) {
            finishAction();
            uint8_t fmCur = 0xFFU;
            uint8_t msStep = 0xFFU;
            if (!hasFieldMap || !ReadU8(memory, fieldMap + kFieldMapZoomCurOffset, fmCur) ||
                (fmCur != kFieldMapZoomOutState && fmCur != kFieldMapZoomedState) ||
                !ReadU8(memory, mainSys + kMainSystemStepCurOffset, msStep) ||
                (msStep != kMainSystemStepMap && msStep != kMainSystemStepTutorialKinsta)) {
                return branchOrig();
            }
            if (msStep == kMainSystemStepMap) {
                uint16_t dynType = 0xFFFFU;
                uint32_t dynWidget = 0U;
                uint8_t cur = 0U;
                uint8_t nxt = 0U;
                if (ReadU16(memory, uiMgr + kUiMgrDynamicWidgetTypeOffset, dynType) && dynType <= 1U &&
                    ReadU32(memory, uiMgr + kUiMgrDynamicWidgetOffset, dynWidget) && IsValidHeapPtr(dynWidget) &&
                    ReadU8(memory, dynWidget + kUiWidgetCurStateOffset, cur) &&
                    ReadU8(memory, dynWidget + kUiWidgetNextStateOffset, nxt) &&
                    (cur != 0U || nxt != 0U)) {
                    return branchOrig();
                }
            }
            (void)WriteHostU8(memory, fieldMap + kFieldMapDragFlagOffset, 0U);
            saveCaller();
            mMenuActionSaved.FieldMap = fieldMap;
            ++mStats.DirectMenuActions;
            InvokeGuestHelper(state, nextPc, mBuild->FieldMapChangeStatePc,
                              MenuActionStep::AfterFieldMapChangeState,
                              fieldMap + kFieldMapStateMgrOffset, kFieldMapPrepareKinstaState);
            return true;
        }

        if (req.Kind == AlbwMenuActionKind::CloseKinstaMap) {
            finishAction();
            uint8_t fmCur = 0xFFU;
            if (!hasFieldMap || !ReadU8(memory, fieldMap + kFieldMapZoomCurOffset, fmCur) ||
                (fmCur != kFieldMapStartKinstaState && fmCur != kFieldMapKinstaState)) {
                return branchOrig();
            }
            saveCaller();
            mMenuActionSaved.FieldMap = fieldMap;
            ++mStats.DirectMenuActions;
            InvokeGuestHelper(state, nextPc, mBuild->FieldMapChangeStatePc,
                              MenuActionStep::AfterFieldMapChangeState,
                              fieldMap + kFieldMapStateMgrOffset, kFieldMapEndKinstaState);
            return true;
        }

        if (req.Kind == AlbwMenuActionKind::ConfirmCutsceneSkip) {
            finishAction();
            uint32_t skipBtn = 0U;
            uint8_t skipCur = 0xFFU;
            if (mBuild->SkipBtnChangeStatePc == 0U ||
                !ReadU32(memory, uiMgr + kUiMgrSkipBtnOffset, skipBtn) || !IsValidHeapPtr(skipBtn) ||
                !ReadU8(memory, skipBtn + kSkipBtnStateCurOffset, skipCur) ||
                skipCur != kSkipBtnWaitState) {
                return branchOrig();
            }
            saveCaller();
            ++mStats.DirectMenuActions;
            InvokeGuestHelper(state, nextPc, mBuild->SkipBtnChangeStatePc,
                              MenuActionStep::AfterMainSystemWarp,
                              skipBtn + kSkipBtnStateMgrOffset, kSkipBtnOutState);
            return true;
        }

        if (req.Kind == AlbwMenuActionKind::OpenQuitConfirm) {
            finishAction();
            uint8_t openA = 1U;
            uint8_t openB = 1U;
            if (!ReadU8(memory, pauseMenu + kPauseMenuOpenAOffset, openA) ||
                !ReadU8(memory, pauseMenu + kPauseMenuOpenBOffset, openB) ||
                openA != 0U || openB != 0U) {
                return branchOrig();
            }
            saveCaller();
            uint32_t gm = 0U;
            uint32_t sm = 0U;
            if (mNativeWorldPaused && readPauseManagers(gm, sm)) {
                // Release native item-menu world pause + 40% BGM duck in the
                // exact same frame before opening PauseMenu caution so Title
                // Screen BGM/SE play at full 100% volume with zero leaked frames.
                mNativeWorldPaused = false;
                mMenuActionSaved.GameMgr = gm;
                mMenuActionSaved.SoundMgr = sm;
                InvokeGuestHelper(state, nextPc, mBuild->GameMgrSetPausePc,
                                  MenuActionStep::AfterQuitPrepUnpauseGame, gm, 0U);
                return true;
            }
            InvokeGuestHelper(state, nextPc, mBuild->PauseMenuCanTogglePc,
                              MenuActionStep::AfterPauseCanToggle, pauseMenu);
            return true;
        }

        finishAction();
        return branchOrig();
    }

    template <typename GuestState, typename Memory>
    bool ExecuteMenuActionResume(GuestState& state, Memory& memory, uint32_t* nextPc) noexcept {
        switch (mMenuActionStep) {
        case MenuActionStep::AfterFieldMapChangeState:
        case MenuActionStep::AfterPinSave:
        case MenuActionStep::AfterMainSystemWarp:
        case MenuActionStep::AfterPauseChangeToCaution:
        case MenuActionStep::AfterClosePauseMenu:
        case MenuActionStep::AfterDungeonMapResetFloor:
        case MenuActionStep::AfterWorldPauseDone:
            RestoreMenuActionAndBranchOrig(state, nextPc);
            return true;

        case MenuActionStep::AfterEnterWorldPauseSnd:
            InvokeGuestHelper(state, nextPc, mBuild->GameMgrSetPausePc,
                              MenuActionStep::AfterWorldPauseDone,
                              mMenuActionSaved.GameMgr, 1U);
            return true;

        case MenuActionStep::AfterExitWorldPauseGame:
            InvokeGuestHelper(state, nextPc, mBuild->SoundMgrExitItemMenuPc,
                              MenuActionStep::AfterWorldPauseDone,
                              mMenuActionSaved.SoundMgr);
            return true;

        case MenuActionStep::AfterQuitPrepUnpauseGame:
            InvokeGuestHelper(state, nextPc, mBuild->SoundMgrExitItemMenuPc,
                              MenuActionStep::AfterQuitPrepUnduckSnd,
                              mMenuActionSaved.SoundMgr);
            return true;

        case MenuActionStep::AfterQuitPrepUnduckSnd:
            InvokeGuestHelper(state, nextPc, mBuild->PauseMenuCanTogglePc,
                              MenuActionStep::AfterPauseCanToggle,
                              mMenuActionSaved.PauseMenu);
            return true;

        case MenuActionStep::AfterOpenPauseMenu:
            // Run PauseMenu::calc once right now on the same frame so
            // UIWindow::calc executes PauseMenu::onEnterOpen (initializing child
            // layouts and entering state 0) BEFORE we transition 0 -> 3 -> 4,
            // guaranteeing G_Pause_00 never renders a single frame.
            InvokeGuestHelper(state, nextPc, mBuild->PauseMenuCalcOrigPc,
                              MenuActionStep::AfterPauseFirstCalc,
                              mMenuActionSaved.PauseMenu);
            return true;

        case MenuActionStep::AfterPauseFirstCalc:
            InvokeGuestHelper(state, nextPc, mBuild->PauseMenuChangeStatePc,
                              MenuActionStep::AfterPauseChangeToOutEnd,
                              mMenuActionSaved.PauseMenu + kPauseMenuStateMgrOffset, 3U);
            return true;

        case MenuActionStep::AfterPinPlace:
            InvokeGuestHelper(state, nextPc, mBuild->FieldMapRefreshPinStockPc,
                              MenuActionStep::AfterPinRefresh,
                              mMenuActionSaved.FieldMap, 0U, 0U, mMenuActionSaved.ScratchSp);
            return true;

        case MenuActionStep::AfterPinRefresh:
            InvokeGuestHelper(state, nextPc, mBuild->FieldMapSavePinsPc,
                              MenuActionStep::AfterPinSave,
                              mMenuActionSaved.FieldMap, 0U, 0U, mMenuActionSaved.ScratchSp);
            return true;

        case MenuActionStep::AfterCanOpenWarp: {
            AlbwMenuTransport& transport = detail::MenuTransport();
            const AlbwHostMenuMirror hostMenu = transport.LoadHostMenu();
            if (state.r[0] == 0U) {
                if (hostMenu.MenuOpen && hostMenu.MenuTab == AlbwMenuTab::Map &&
                    mOpenWarpRetryCount < kOpenWarpMaxRetryFrames) {
                    ++mOpenWarpRetryCount;
                    mPendingGuestAction = {true, AlbwMenuActionKind::OpenWarp, 0.0F, 0.0F, 0U, true,
                                           mMenuActionSaved.ActionSeq};
                } else {
                    mOpenWarpDeferFrames = 0U;
                    mOpenWarpRetryCount = 0U;
                    transport.WarpRejected.store(true, std::memory_order_release);
                    transport.MarkActionDone(mMenuActionSaved.ActionSeq);
                }
                RestoreMenuActionAndBranchOrig(state, nextPc);
                return true;
            }
            uint32_t playerMgr = 0U;
            if (!ReadU32(memory, mBuild->PlayerMgrStaticPtr, playerMgr) ||
                !IsValidHeapPtr(playerMgr)) {
                mOpenWarpDeferFrames = 0U;
                mOpenWarpRetryCount = 0U;
                transport.WarpRejected.store(true, std::memory_order_release);
                transport.MarkActionDone(mMenuActionSaved.ActionSeq);
                RestoreMenuActionAndBranchOrig(state, nextPc);
                return true;
            }
            InvokeGuestHelper(state, nextPc, mBuild->PlayerMgrTryUseBellPc,
                              MenuActionStep::AfterWarpIsAllowed, playerMgr);
            return true;
        }

        case MenuActionStep::AfterWarpIsAllowed: {
            AlbwMenuTransport& transport = detail::MenuTransport();
            const AlbwHostMenuMirror hostMenu = transport.LoadHostMenu();
            if (state.r[0] == 0U) {
                if (hostMenu.MenuOpen && hostMenu.MenuTab == AlbwMenuTab::Map &&
                    mOpenWarpRetryCount < kOpenWarpMaxRetryFrames) {
                    ++mOpenWarpRetryCount;
                    mPendingGuestAction = {true, AlbwMenuActionKind::OpenWarp, 0.0F, 0.0F, 0U, true,
                                           mMenuActionSaved.ActionSeq};
                } else {
                    mOpenWarpDeferFrames = 0U;
                    mOpenWarpRetryCount = 0U;
                    transport.WarpRejected.store(true, std::memory_order_release);
                    transport.MarkActionDone(mMenuActionSaved.ActionSeq);
                }
                RestoreMenuActionAndBranchOrig(state, nextPc);
                return true;
            }
            mOpenWarpDeferFrames = 0U;
            mOpenWarpRetryCount = 0U;
            transport.MarkActionDone(mMenuActionSaved.ActionSeq);
            ++mStats.DirectMenuActions;
            InvokeGuestHelper(state, nextPc, mBuild->MainSystemChangeStatePc,
                              MenuActionStep::AfterOpenWarpStateChange,
                              mMenuActionSaved.MainSystem + kMainSystemStateMgrOffset,
                              kMainSystemStateWarp);
            return true;
        }

        case MenuActionStep::AfterOpenWarpStateChange: {
            // MainSystem::cStep_WarpOpen (0x43d16c EUR) only waits 1 tick
            // (int16 counter at MainSystem+0x174 < 1) before checking whether
            // BellEvent is active and aborting back to State 0 if not. When
            // PlayerMgr::tryUseBell queued Link_Bell (action 163), widen that
            // signed 16-bit counter from 0 to -4 (5 ticks) so a 1-frame delay
            // in PlayerAction/EventMgr never aborts Fast Travel on press #1.
            uint8_t msState = 0U;
            uint8_t msStep = 0U;
            uint32_t playerMgr = 0U;
            uint32_t playerAction = 0U;
            uint32_t actionCtrl = 0U;
            int16_t pendingAction = -2;
            if (IsValidHeapPtr(mMenuActionSaved.MainSystem) &&
                ReadU8(memory, mMenuActionSaved.MainSystem + kMainSystemStateCurOffset, msState) &&
                msState == kMainSystemStateWarp &&
                ReadU8(memory, mMenuActionSaved.MainSystem + kMainSystemStepCurOffset, msStep) &&
                msStep == kMainSystemStepWarpOpen &&
                ReadU32(memory, mBuild->PlayerMgrStaticPtr, playerMgr) && IsValidHeapPtr(playerMgr) &&
                ReadU32(memory, playerMgr + kPlayerMgrActionOffset, playerAction) &&
                IsValidHeapPtr(playerAction) &&
                ReadU32(memory, playerAction + kPlayerActionCtrlOffset, actionCtrl) &&
                IsValidHeapPtr(actionCtrl) &&
                ReadS16(memory, actionCtrl + kPlayerActionCtrlPendingOffset, pendingAction) &&
                pendingAction == kPlayerActionLinkBellId) {
                (void)WriteHostU16(memory,
                                   mMenuActionSaved.MainSystem + kMainSystemWarpOpenCounterOffset,
                                   static_cast<uint16_t>(kWarpOpenGraceCounterInit));
            }
            RestoreMenuActionAndBranchOrig(state, nextPc);
            return true;
        }

        case MenuActionStep::AfterPauseCanToggle:
            if (state.r[0] == 0U) {
                RestoreMenuActionAndBranchOrig(state, nextPc);
                return true;
            }
            mDirectQuitToCaution = true;
            mDirectQuitEnteredCaution = false;
            mDirectQuitSawCaution = false;
            mDirectQuitPendingReopen = false;
            ++mStats.DirectMenuActions;
            InvokeGuestHelper(state, nextPc, mBuild->UiMgrOpenPauseMenuPc,
                              MenuActionStep::AfterOpenPauseMenu, mMenuActionSaved.UiMgr);
            return true;

        case MenuActionStep::AfterPauseChangeToOutEnd:
            // Immediately enter state 4 (cState_BtnInEnd: G_CautionWindow_00)
            // on the very same frame after state 3 loaded T_Caution_00 text so
            // the intermediate Continue/Quit pause buttons never appear.
            mDirectQuitEnteredCaution = true;
            InvokeGuestHelper(state, nextPc, mBuild->PauseMenuChangeStatePc,
                              MenuActionStep::AfterPauseChangeToCaution,
                              mMenuActionSaved.PauseMenu + kPauseMenuStateMgrOffset, 4U);
            return true;

        case MenuActionStep::Idle:
        default:
            RestoreMenuActionAndBranchOrig(state, nextPc);
            return true;
        }
    }

    // Prevents overlapping overworld BorderPreloadTrigger boxes (such as south
    // of Kakariko where FieldLight16 and FieldLight25 triggers overlap) from
    // thrashing StageMgr's single prefetch slot every frame (46 ms spikes).
    template <typename GuestState, typename Memory>
    bool ExecutePreloadHook(GuestState& state, Memory& memory, uint32_t* nextPc) noexcept {
        const uint32_t origPc = mBuild->BorderPreloadTriggerCalcOrigPc;
        const auto branchOrig = [&]() noexcept -> bool {
            state.r[15] = origPc;
            if (nextPc != nullptr) {
                *nextPc = origPc;
            }
            return true;
        };

        const uint32_t trigger = state.r[0];
        if (!IsValidHeapPtr(trigger)) {
            return branchOrig();
        }
        uint8_t rawWorld = 0xFFU;
        int32_t targetArea = -1;
        if (!ReadU8(memory, trigger + kPreloadTriggerWorldOffset, rawWorld) ||
            !ReadS32(memory, trigger + kPreloadTriggerAreaOffset, targetArea)) {
            return branchOrig();
        }
        const int8_t targetWorld = static_cast<int8_t>(rawWorld);
        if (targetWorld < 0 || targetArea < 0) {
            return branchOrig();
        }

        uint32_t stageMgr = 0U;
        uint8_t curWorldRaw = 0xFFU;
        int32_t curArea = -1;
        if (ReadU32(memory, mBuild->StageMgrStaticPtr, stageMgr) && IsValidHeapPtr(stageMgr) &&
            ReadU8(memory, stageMgr + kStageMgrWorldOffset, curWorldRaw) &&
            ReadS32(memory, stageMgr + kStageMgrAreaOffset, curArea)) {
            const int8_t curWorld = static_cast<int8_t>(curWorldRaw);
            if (curWorld != mPreloadLastWorld || curArea != mPreloadLastArea) {
                mPreloadRecent = {};
                mPreloadLastWorld = curWorld;
                mPreloadLastArea = curArea;
            }
        }

        // Record this trigger's requested (world, area) in our tiny recent window.
        mLastPreloadTriggerTick = mPreloadTick;
        bool recorded = false;
        size_t oldestIdx = 0U;
        for (size_t i = 0U; i < mPreloadRecent.size(); ++i) {
            if (mPreloadRecent[i].Valid && mPreloadRecent[i].World == targetWorld &&
                mPreloadRecent[i].Area == targetArea) {
                mPreloadRecent[i].LastTick = mPreloadTick;
                recorded = true;
                break;
            }
            if (!mPreloadRecent[i].Valid || mPreloadRecent[i].LastTick < mPreloadRecent[oldestIdx].LastTick) {
                oldestIdx = i;
            }
        }
        if (!recorded) {
            mPreloadRecent[oldestIdx] = {true, targetWorld, targetArea, mPreloadTick};
        }

        uint32_t pfArchive = 0U;
        uint8_t rawPfWorld = 0xFFU;
        int32_t pfArea = -1;
        if (IsValidHeapPtr(stageMgr) &&
            ReadU32(memory, stageMgr + kStageMgrPrefetchArchiveOffset, pfArchive) &&
            ReadU8(memory, stageMgr + kStageMgrPrefetchWorldOffset, rawPfWorld) &&
            ReadS32(memory, stageMgr + kStageMgrPrefetchAreaOffset, pfArea)) {
            const int8_t pfWorld = static_cast<int8_t>(rawPfWorld);
            if ((pfArchive != 0U || (pfWorld >= 0 && pfArea >= 0)) &&
                (pfWorld != targetWorld || pfArea != targetArea)) {
                // Only suppress true same-frame / immediate overlapping trigger
                // ping-pong (within 4 ticks = ~67 ms); never block a new area
                // preload when Link walks toward a neighbouring region like Kakariko.
                constexpr uint64_t kOverlapWindowTicks = 4U;
                for (const PreloadSeenEntry& e : mPreloadRecent) {
                    if (e.Valid && e.World == pfWorld && e.Area == pfArea &&
                        mPreloadTick >= e.LastTick && (mPreloadTick - e.LastTick) <= kOverlapWindowTicks) {
                        ++mStats.PreloadThrashSuppressed;
                        state.r[15] = state.r[14];
                        if (nextPc != nullptr) {
                            *nextPc = state.r[14];
                        }
                        return true;
                    }
                }
            }
        }
        return branchOrig();
    }

    struct FrustumSavedState {
        bool Active = false;
        uint32_t Cam = 0U;
        uint32_t RenderCamMgr = 0U;
        bool HasProjRM01 = false;
        bool HasProjRM10 = false;
        bool HasProjLM10 = false;
        bool HasProjLM01 = false;
        bool HasCullFar = false;
        uint32_t ProjRM01Bits = 0U;
        uint32_t ProjRM10Bits = 0U;
        uint32_t ProjLM10Bits = 0U;
        uint32_t ProjLM01Bits = 0U;
        uint32_t CullFarBits = 0U;
    };

    struct GameCameraProjSavedState {
        bool Active = false;
        uint32_t Camera = 0U;
        uint32_t AngleBits = 0U;
        uint32_t SinBits = 0U;
        uint32_t CosBits = 0U;
        uint32_t TanBits = 0U;
    };

    struct PlayerContext {
        uint32_t PlayerMgr = 0U;
        uint32_t PlayerData = 0U;
        uint32_t PlayerAction = 0U;
        uint8_t Hp = 0U;
        uint8_t MaxHp = 0U;
    };

    struct QuakeSlotState {
        bool Active = false;
        uint16_t PrevRemaining = 0U;
        uint32_t TicksSincePulse = 0U;
    };

    struct QuakePresetGain {
        StarboardCtr::HdRumblePreset Preset = StarboardCtr::HdRumblePreset::None;
        float Gain = 0.0F;
    };

    [[nodiscard]] static constexpr bool IsValidHeapPtr(uint32_t addr) noexcept {
        return addr >= kHeapMin && addr < kHeapMax && (addr & 3U) == 0U;
    }

    [[nodiscard]] static constexpr QuakePresetGain SelectQuakePreset(float amp) noexcept {
        if (amp >= 0.65F) {
            return {StarboardCtr::HdRumblePreset::Explosion, 0.95F};
        }
        if (amp >= 0.30F) {
            return {StarboardCtr::HdRumblePreset::HeavyThud, 0.85F};
        }
        if (amp >= 0.20F) {
            return {StarboardCtr::HdRumblePreset::MediumImpact, 0.72F};
        }
        return {StarboardCtr::HdRumblePreset::LightTap, 0.50F};
    }

    void ResetRumbleState() noexcept {
        mQuakeSlots = {};
        mHasPrevPlayer = false;
        mHasPrevActionId = false;
        mPrevHp = 0U;
        mPrevMaxHp = 0U;
        mPrevActionId = 0;
        mDamageCooldownTicks = 0U;
        mHeartbeatActive = false;
        mHeartbeatTick = 0U;
    }

    void EmitRumble(StarboardCtr::HdRumblePreset preset,
                    float leftGain, float rightGain) noexcept {
        if (mTriggerRumble != nullptr) {
            mTriggerRumble(preset, leftGain, rightGain);
            ++mStats.RumbleEvents;
        }
    }

    template <typename Memory>
    bool EnsureSignatureChecked(Memory& memory) noexcept {
        bool settledNow = false;
        const auto reader = [&memory](uint32_t addr, uint32_t& out) noexcept {
            return ReadU32(memory, addr, out);
        };
        const bool matched = mBuildLatch.Probe(reader, kKnownBuilds, 0U, &settledNow);
        mBuild = mBuildLatch.Build();
        mStats.SignatureChecked = mBuildLatch.Checked();
        mStats.SignatureMatches = mBuildLatch.Matched();
        mStats.Region = (mBuild != nullptr) ? mBuild->Region : AlbwBuildRegion::Unknown;
        if (settledNow) {
            std::fprintf(stderr, "ALBW_BUILD_SIGNATURE matched=%d region=%s unreadable_retries=%u\n",
                         matched ? 1 : 0, AlbwBuildRegionName(mStats.Region),
                         mBuildLatch.UnreadableChecks());
        }
        return matched;
    }

    template <typename Memory>
    void PatchSlotIfMatched(Memory& memory, uint32_t slotAddr, uint32_t origPc, uint32_t hookPc,
                            bool wantHook, bool& patchedFlag) noexcept {
        if (!memory.IsMapped(slotAddr, 4U)) {
            patchedFlag = false;
            return;
        }
        (void)StarboardCtr::SyncVtableSlot(
            memory, StarboardCtr::VtableSlotSpec{slotAddr, origPc, hookPc},
            wantHook, patchedFlag, &mStats.PatchWrites);
    }

    template <typename Memory>
    void RestoreFrustumSaved(Memory& memory, bool isStaleCleanup) noexcept {
        if (!mFrustumSaved.Active) {
            return;
        }
        const uint32_t cam = mFrustumSaved.Cam;
        const uint32_t r9 = mFrustumSaved.RenderCamMgr;
        if (IsValidHeapPtr(cam)) {
            if (mFrustumSaved.HasProjRM01) {
                (void)WriteU32(memory, cam + kCamProjRM01Offset, mFrustumSaved.ProjRM01Bits);
            }
            if (mFrustumSaved.HasProjRM10) {
                (void)WriteU32(memory, cam + kCamProjRM10Offset, mFrustumSaved.ProjRM10Bits);
            }
            if (mFrustumSaved.HasProjLM10) {
                (void)WriteU32(memory, cam + kCamProjLM10Offset, mFrustumSaved.ProjLM10Bits);
            }
            if (mFrustumSaved.HasProjLM01) {
                (void)WriteU32(memory, cam + kCamProjLM01Offset, mFrustumSaved.ProjLM01Bits);
            }
        }
        if (IsValidHeapPtr(r9)) {
            if (mFrustumSaved.HasCullFar) {
                (void)WriteU32(memory, r9 + kRenderCamMgrCullFarOffset, mFrustumSaved.CullFarBits);
            }
        }
        mFrustumSaved = {};
        if (isStaleCleanup) {
            ++mStats.FrustumStaleCleanups;
        } else {
            ++mStats.FrustumPostRestores;
        }
    }

    template <typename GuestState, typename Memory>
    bool ExecuteFrustumHook(GuestState& state, Memory& memory, uint32_t* nextPc) noexcept {
        const uint32_t origPc = mBuild->RenderCameraStereoGetCameraOrigPc;
        const auto branchOrig = [&]() noexcept -> bool {
            state.r[15] = origPc;
            if (nextPc != nullptr) {
                *nextPc = origPc;
            }
            return true;
        };

        const uint32_t cam = state.r[0];
        const uint32_t eye = state.r[1];
        const uint32_t renderCamMgr = state.r[9];
        const uint32_t lr = state.r[14];

        if (eye != 0U) {
            ++mStats.FrustumPassthroughCalls;
            return branchOrig();
        }

        const bool isPre = (lr == mBuild->FrustumPath1PreLr || lr == mBuild->FrustumPath2PreLr);
        const bool isPost = (lr == mBuild->FrustumPath1PostLr || lr == mBuild->FrustumPath2PostLr);
        if (!isPre && !isPost) {
            ++mStats.FrustumPassthroughCalls;
            return branchOrig();
        }

        if (isPost) {
            // Path 2 clobbers r9 via ldm before Post-Cull, so match by Cam and
            // let RestoreFrustumSaved use the RenderCamMgr saved during Pre-Cull.
            if (mFrustumSaved.Active && mFrustumSaved.Cam == cam) {
                RestoreFrustumSaved(memory, false);
            }
            return branchOrig();
        }

        // Pre-Cull: RenderCameraMgr::setProjection has already copied this
        // frame's scaled projection into RenderCameraStereo, so restore
        // GameCamera::mProjection back to native FOV immediately.
        if (mGameCameraProjSaved.Active) {
            RestoreGameCameraProjection(memory);
        }
        // Restore any stale saved frustum state from an interrupted previous pass first
        // so values are never double-scaled.
        if (mFrustumSaved.Active) {
            RestoreFrustumSaved(memory, true);
        }
        // On a Path 2 camera cut / teleport (r8 == 0: dist > 0.5 or !mHasPrevCamPos),
        // RenderCamMgr::calc runs its visibility pass BEFORE syncWhole updates
        // buf[curIdx].wholeModelBuf, leaving actors outside the prior camera's
        // frustum culled for 1 frame. Clear only entry[i].culled (+0x35) on the
        // main-thread-exclusive buf[curIdx] (never valid/+0x34 or ready/+0x7C).
        // Conversely, when r8 transitions 0 -> 1 after a border pan or camera cut
        // (CullMgr::mUseAsync == 0), the inactive async buffer buf[1 - curIdx]
        // may still hold an unprocessed pending job (ready=0, pending=1) with a
        // stale pre-crossing frustum; cancel that stale pending job before
        // CullMgr::beginFrame flips mUseAsync back to 1 so the worker culls the
        // current frustum instead of poisoning the next frame with old culling.
        if (lr == mBuild->FrustumPath2PreLr) {
            if (state.r[8] == 0U) {
                ClearStaleWholeModelCullOnCameraCut(memory);
            } else {
                ClearStaleAsyncCullBufferOnResume(memory);
            }
        }
        if (!mWidescreenFrustumEnabled) {
            ++mStats.FrustumPassthroughCalls;
            return branchOrig();
        }
        if (!IsValidHeapPtr(cam) || !IsValidHeapPtr(renderCamMgr)) {
            ++mStats.FrustumPassthroughCalls;
            return branchOrig();
        }

        const float targetScale =
            (std::isfinite(mActiveTargetZoom) && mActiveTargetZoom > 0.1F)
                ? (1.0F / mActiveTargetZoom)
                : 1.0F;
        const float effectiveDistScale = std::max(mSmoothDistScale, targetScale);
        const bool zoomedOut = (mActiveTargetZoom < 0.999F) || (mSmoothDistScale > 1.005F);
        const float extraOut = std::max(0.0F, effectiveDistScale - 1.0F);
        // Camera zoom uses proportional FOV scaling (tan(fovy/2) *= effectiveDistScale),
        // so both horizontal and vertical culling frustum planes must expand by at least
        // the full effectiveDistScale (1.0 + extraOut) plus safety margin to prevent
        // submesh culling along screen edges when zoomed out.
        const float horizFactor =
            zoomedOut ? std::max(kFrustumHorizFactor, kFrustumHorizFactor * (1.0F + extraOut * 1.25F))
                      : kFrustumHorizFactor;
        const float vertFactor =
            zoomedOut ? std::max(kFrustumVertFactorZoomedOut,
                                 kFrustumVertFactorNormal * (1.0F + extraOut * 1.35F))
                      : kFrustumVertFactorNormal;
        const float farFactor =
            zoomedOut ? std::max(kFrustumFarFactorZoomedOut,
                                 kFrustumFarFactorNormal * (1.0F + extraOut * 1.35F))
                      : kFrustumFarFactorNormal;

        FrustumSavedState saved{};
        saved.Cam = cam;
        saved.RenderCamMgr = renderCamMgr;
        bool anyApplied = false;

        const auto tryScaleField = [&](uint32_t addr, float scale, bool divide,
                                       bool& hasFlag, uint32_t& savedBits) noexcept {
            uint32_t raw = 0U;
            if (!ReadU32(memory, addr, raw)) {
                return;
            }
            const float val = std::bit_cast<float>(raw);
            if (!std::isfinite(val) || std::fabs(val) < 1.0e-3F || std::fabs(val) > 1.0e6F) {
                return;
            }
            const float updated = divide ? (val / scale) : (val * scale);
            if (!std::isfinite(updated)) {
                return;
            }
            if (WriteU32(memory, addr, std::bit_cast<uint32_t>(updated))) {
                hasFlag = true;
                savedBits = raw;
                anyApplied = true;
            }
        };

        tryScaleField(cam + kCamProjRM01Offset, vertFactor, true,
                      saved.HasProjRM01, saved.ProjRM01Bits);
        tryScaleField(cam + kCamProjRM10Offset, horizFactor, true,
                      saved.HasProjRM10, saved.ProjRM10Bits);
        tryScaleField(cam + kCamProjLM10Offset, horizFactor, true,
                      saved.HasProjLM10, saved.ProjLM10Bits);
        tryScaleField(cam + kCamProjLM01Offset, vertFactor, true,
                      saved.HasProjLM01, saved.ProjLM01Bits);
        tryScaleField(renderCamMgr + kRenderCamMgrCullFarOffset, farFactor, false,
                      saved.HasCullFar, saved.CullFarBits);

        if (anyApplied) {
            saved.Active = true;
            mFrustumSaved = saved;
            ++mStats.FrustumPreCalls;
        } else {
            ++mStats.FrustumPassthroughCalls;
        }
        return branchOrig();
    }

    template <typename Memory>
    void SyncNativeMenu(Memory& memory, bool playerCtxValid, const PlayerContext& ctx,
                        AlbwMenuTransport& transport) noexcept {
        AlbwGuestSnapshot snapshot = MakeDefaultAlbwGuestSnapshot();
        const AlbwHostMenuMirror hostMenu = transport.LoadHostMenu();
        AlbwSlotRequest incomingSlot{};
        while (transport.PopSlotRequest(incomingSlot)) {
            if (mActiveSlotRequest.Pending && mActiveSlotRequest.Seq != 0U) {
                transport.MarkSlotRequestDone(mActiveSlotRequest.Seq);
            }
            mActiveSlotRequest = incomingSlot;
        }
        const auto clearSlotRequest = [&]() noexcept {
            if (mActiveSlotRequest.Pending) {
                transport.MarkSlotRequestDone(mActiveSlotRequest.Seq);
                mActiveSlotRequest = {};
            }
        };
        if (!playerCtxValid) {
            ReadCutsceneSkipState(memory, snapshot);
            mGuestSnapshot = snapshot;
            clearSlotRequest();
            transport.PublishSnapshot(snapshot);
            PublishDiagnosticMarkers(snapshot, hostMenu);
            return;
        }
        const uint32_t slotY = ctx.PlayerData + kPlayerDataSlotRecordsOffset + kSlotRecordSize;
        const uint32_t slotX = slotY + kSlotRecordSize;
        bool ok = true;
        for (size_t i = 0U; i < snapshot.Inventory.size(); ++i) {
            uint32_t value = 0U;
            ok = ok && ReadU32(memory, ctx.PlayerData + kPlayerDataInventoryOffset +
                                           static_cast<uint32_t>(i) * 4U, value);
            snapshot.Inventory[i] = static_cast<uint8_t>(std::min<uint32_t>(value, 255U));
        }
        ok = ok && ReadU8(memory, slotY + kSlotRecordItemOffset, snapshot.SlotY) &&
             ReadU8(memory, slotX + kSlotRecordItemOffset, snapshot.SlotX) &&
             ReadU16(memory, ctx.PlayerData + kPlayerDataRupeesOffset, snapshot.Rupees);
        uint8_t smallKeys = 0U;
        uint8_t bossKey = 0U;
        if (ReadU8(memory, ctx.PlayerData + kPlayerDataSmallKeysOffset, smallKeys)) {
            snapshot.SmallKeys = smallKeys;
        }
        if (ReadU8(memory, ctx.PlayerData + kPlayerDataBossKeyOffset, bossKey)) {
            snapshot.HasBossKey = (bossKey != 0U);
        }
        // Extras for the menu's pictures: a failed read leaves them at zero.
        for (size_t i = 0U; i < snapshot.Bottles.size(); ++i) {
            uint32_t content = 0U;
            snapshot.Bottles[i] =
                ReadU32(memory, ctx.PlayerData + kPlayerDataBottlesOffset + static_cast<uint32_t>(i) * 4U, content)
                    ? static_cast<uint8_t>(std::min<uint32_t>(content, 255U))
                    : uint8_t{0U};
        }
        const auto readCounter = [&](uint32_t offset, uint8_t& out) {
            uint8_t value = 0U;
            out = ReadU8(memory, ctx.PlayerData + offset, value) ? value : uint8_t{0U};
        };
        readCounter(kPlayerDataMonsterTailsOffset, snapshot.MonsterTails);
        readCounter(kPlayerDataMonsterGutsOffset, snapshot.MonsterGuts);
        readCounter(kPlayerDataMonsterHornsOffset, snapshot.MonsterHorns);
        readCounter(kPlayerDataMaiamaisOffset, snapshot.Maiamais);
        readCounter(kPlayerDataMaiamaisHeldOffset, snapshot.MaiamaisHeld);
        readCounter(kPlayerDataHeartPiecesOffset, snapshot.HeartPieces);
        snapshot.Region = static_cast<uint8_t>(mBuild->Region);
        uint32_t eventFlagMgr = 0U;
        if (mBuild->EventFlagMgrStaticPtr != 0U &&
            ReadU32(memory, mBuild->EventFlagMgrStaticPtr, eventFlagMgr) &&
            IsValidHeapPtr(eventFlagMgr)) {
            const auto readFlag = [&](uint32_t bit) noexcept -> bool {
                uint32_t word = 0U;
                if (!ReadU32(memory, eventFlagMgr + kEventFlagMgrBitsOffset + (bit >> 5U) * 4U, word)) {
                    return false;
                }
                return ((word >> (bit & 31U)) & 1U) != 0U;
            };
            snapshot.BraceletActive = readFlag(kFlagBitBraceletActive);
            snapshot.MotherMaiamaiMet = readFlag(kFlagBitMotherMaiamaiMet);
            snapshot.MasterOreSeen = readFlag(kFlagBitMasterOreSeen);
            if (readFlag(kFlagBitMonsterTailSeen)) snapshot.MonsterSeenMask |= 1U << 0U;
            if (readFlag(kFlagBitMonsterHornSeen)) snapshot.MonsterSeenMask |= 1U << 1U;
            if (readFlag(kFlagBitMonsterGutsSeen)) snapshot.MonsterSeenMask |= 1U << 2U;
            constexpr std::array<uint32_t, 7U> kSageBits{{
                kFlagBitSageGulley,
                kFlagBitSageOren,
                kFlagBitSageRosso,
                kFlagBitSageImpa,
                kFlagBitSageIrene,
                kFlagBitSageOsfala,
                kFlagBitSageSeres,
            }};
            for (size_t s = 0U; s < kSageBits.size(); ++s) {
                if (readFlag(kSageBits[s])) {
                    snapshot.SageMask |= static_cast<uint8_t>(1U << s);
                }
            }
        }
        uint32_t position[3]{};
        for (uint32_t i = 0U; i < 3U; ++i) {
            ok = ok && ReadU32(memory, ctx.PlayerData + kPlayerDataPositionOffset + i * 4U, position[i]);
        }
        if (!ok) {
            mGuestSnapshot = {};
            clearSlotRequest();
            transport.PublishSnapshot(mGuestSnapshot);
            PublishDiagnosticMarkers(mGuestSnapshot, hostMenu);
            return;
        }
        snapshot.PosX = std::bit_cast<float>(position[0]);
        snapshot.PosY = std::bit_cast<float>(position[1]);
        snapshot.PosZ = std::bit_cast<float>(position[2]);
        snapshot.Hp = ctx.Hp;
        snapshot.MaxHp = ctx.MaxHp;
        snapshot.PlayerValid = true;
        snapshot.CanFastTravel = ReadCanFastTravel(memory, ctx);
        snapshot.EventActive = IsCutsceneOrEventActive(memory) || IsSpecialCameraActive(memory);
        uint32_t stageMgr = 0U;
        if (ReadU32(memory, mBuild->StageMgrStaticPtr, stageMgr) && IsValidHeapPtr(stageMgr)) {
            uint8_t world = 0U;
            int32_t area = 0;
            if (ReadU8(memory, stageMgr + kStageMgrWorldOffset, world) &&
                ReadS32(memory, stageMgr + kStageMgrAreaOffset, area)) {
                snapshot.World = static_cast<int8_t>(world);
                snapshot.Area = area;
            }
        }

        AlbwSlotRequest& request = mActiveSlotRequest;
        if (request.Pending && !mNativeWorldPaused && !hostMenu.WantWorldPause) {
            const auto valid = [&snapshot](uint8_t item) noexcept {
                return item == AlbwInv::kNone || (AlbwInv::Assignable(item) && snapshot.Owns(item));
            };
            int16_t actionId = 0;
            const bool settled = snapshot.SlotY == request.Y && snapshot.SlotX == request.X;
            if (settled || !valid(request.Y) || !valid(request.X) ||
                (request.X != AlbwInv::kNone && !snapshot.XUnlocked()) ||
                ++request.Attempts > kSlotRequestMaxAttempts) {
                clearSlotRequest();
            } else if (ReadS16(memory, ctx.PlayerAction + kPlayerActionIdOffset, actionId) &&
                       !ActionBlocksSlotRequest(actionId)) {
                // The game's own request: {request = item, allowSwap = 0,
                // force = 1}; its slot update applies it on the next frame.
                const auto ask = [&](uint32_t record, uint8_t current, uint8_t wanted) noexcept {
                    uint8_t queued = kSlotRequestNone;
                    if (current == wanted || !ReadU8(memory, record + kSlotRecordRequestOffset, queued) ||
                        queued != kSlotRequestNone) {
                        return;
                    }
                    (void)WriteHostU8(memory, record + kSlotRecordAllowSwapOffset, 0U);
                    (void)WriteHostU8(memory, record + kSlotRecordForceOffset, 1U);
                    (void)WriteHostU8(memory, record + kSlotRecordRequestOffset, wanted);
                };
                ask(slotY, snapshot.SlotY, request.Y);
                ask(slotX, snapshot.SlotX, request.X);
            }
        }
        ReadPinMenuState(memory, snapshot);
        ReadUiNavigationState(memory, snapshot);
        UpdateZoomedFieldMapFollow(memory, snapshot, hostMenu);
        mGuestSnapshot = snapshot;
        transport.PublishSnapshot(snapshot);
        PublishDiagnosticMarkers(snapshot, hostMenu);
    }

    template <typename Memory>
    [[nodiscard]] bool ReadCanFastTravel(Memory& memory, const PlayerContext& ctx) const noexcept {
        // Mirror ALBW's native PlayerMgr::tryUseBell (0x290490 EUR) + UiMgr::canOpenMenu
        // so Fast Travel is hidden and disabled whenever Irene's Bell is blocked
        // (swimming, wall-merged, mid-air, climbing, or during modal UI).
        if (mBuild == nullptr || mBuild->PlayerMgrTryUseBellPc == 0U) {
            return true;
        }
        uint32_t ldrIns = 0U;
        if (!ReadU32(memory, mBuild->PlayerMgrTryUseBellPc + 0x20U, ldrIns) ||
            (ldrIns & 0xFFFFF000U) != 0xE59F1000U) {
            // Host unit-test memory without guest code image: default to allowed.
            return true;
        }
        const uint32_t litAddr = mBuild->PlayerMgrTryUseBellPc + 0x28U + (ldrIns & 0xFFFU);
        uint32_t actionTableAddr = 0U;
        if (!ReadU32(memory, litAddr, actionTableAddr) || actionTableAddr < 0x00100000U) {
            return true;
        }
        uint8_t canUseBell = 0U;
        if (!ReadU8(memory, ctx.PlayerAction + 0xCEU, canUseBell) || canUseBell == 0U) {
            return false;
        }
        int16_t actionId = 0;
        if (!ReadS16(memory, ctx.PlayerAction + kPlayerActionIdOffset, actionId) || actionId < 0) {
            return false;
        }
        uint32_t actionFlags = 0U;
        if (!ReadU32(memory, actionTableAddr + (static_cast<uint32_t>(actionId) << 4U) + 4U, actionFlags) ||
            (actionFlags & 0x10000U) == 0U) {
            return false;
        }
        uint32_t groundObj = 0U;
        if (!ReadU32(memory, ctx.PlayerAction + 0x1CU, groundObj) || !IsValidHeapPtr(groundObj)) {
            return false;
        }
        uint8_t groundFlags = 0U;
        uint8_t groundAlt = 0U;
        if (!ReadU8(memory, groundObj + 0x324U, groundFlags) ||
            !ReadU8(memory, groundObj + 0x168U, groundAlt) ||
            ((groundFlags & 0x09U) == 0U && groundAlt == 0U)) {
            return false;
        }
        if (mBuild->UiMgrStaticPtr != 0U) {
            uint32_t uiMgr = 0U;
            if (ReadU32(memory, mBuild->UiMgrStaticPtr, uiMgr) && IsValidHeapPtr(uiMgr)) {
                uint32_t blocker = 0U;
                if (ReadU32(memory, uiMgr + 0xA0U, blocker) && IsValidHeapPtr(blocker)) {
                    uint8_t s0 = 0U;
                    uint8_t s1 = 0U;
                    if (ReadU8(memory, blocker + 13U, s0) && ReadU8(memory, blocker + 14U, s1) &&
                        (s0 != 0U || s1 != 0U)) {
                        return false;
                    }
                }
            }
        }
        return true;
    }

    template <typename Memory>
    void ReadCutsceneSkipState(Memory& memory, AlbwGuestSnapshot& snapshot) const noexcept {
        if (mBuild->UiMgrStaticPtr == 0U) {
            return;
        }
        uint32_t uiMgr = 0U;
        uint32_t skipBtn = 0U;
        uint8_t skipCur = 0U;
        if (ReadU32(memory, mBuild->UiMgrStaticPtr, uiMgr) && IsValidHeapPtr(uiMgr) &&
            ReadU32(memory, uiMgr + kUiMgrSkipBtnOffset, skipBtn) && IsValidHeapPtr(skipBtn) &&
            ReadU8(memory, skipBtn + kSkipBtnStateCurOffset, skipCur)) {
            snapshot.CutsceneSkipActive = (skipCur >= 1U && skipCur <= kSkipBtnOutState);
            snapshot.CutsceneSkipWaiting = (skipCur == kSkipBtnWaitState);
        }
    }

    template <typename Memory>
    void ReadUiNavigationState(Memory& memory, AlbwGuestSnapshot& snapshot) const noexcept {
        if (mBuild->UiMgrStaticPtr == 0U) {
            return;
        }
        ReadCutsceneSkipState(memory, snapshot);
        uint32_t uiMgr = 0U;
        if (!ReadU32(memory, mBuild->UiMgrStaticPtr, uiMgr) || !IsValidHeapPtr(uiMgr)) {
            return;
        }
        // Return-to-Title caution modal visibility: active only once PauseMenu
        // enters states 5 (cState_SelectCancel) or 6 (cState_SelectOK), after
        // state 4 (cState_BtnInEnd) has finished fading out the brown "Pause"
        // banner (r4+116) and pause buttons (r4+128) and fading in the caution
        // box (r4+140), guaranteeing zero "Pause" banner flash with zero delay.
        uint32_t pauseMenu = 0U;
        uint8_t openA = 0U;
        uint8_t openB = 0U;
        uint8_t pState = 0xFFU;
        if (ReadU32(memory, uiMgr + kUiMgrPauseMenuOffset, pauseMenu) && IsValidHeapPtr(pauseMenu) &&
            ReadU8(memory, pauseMenu + kPauseMenuOpenAOffset, openA) &&
            ReadU8(memory, pauseMenu + kPauseMenuOpenBOffset, openB) &&
            ReadU8(memory, pauseMenu + kPauseMenuStateCurOffset, pState) &&
            (openA != 0U || openB != 0U)) {
            snapshot.PauseMenuActive = true;
            snapshot.PauseMenuClosing = (pState == 7U);
            if (pState == 5U || pState == 6U) {
                snapshot.QuitCautionActive = true;
            }
        }
        // MainSystem Warp state & exact FieldMap->mapPane transform for pixel-locked minimap centring.
        // Note: StateMgr+0x04 (+0x78) is mCurState; +0x05 (+0x79) is mPrevState (never check +0x79!).
        uint32_t mainSys = 0U;
        if (!ReadU32(memory, uiMgr + kUiMgrMainSystemOffset, mainSys) || !IsValidHeapPtr(mainSys)) {
            return;
        }
        uint8_t msCur = 0U;
        if (ReadU8(memory, mainSys + kMainSystemStateCurOffset, msCur)) {
            snapshot.WarpActive = (msCur == kMainSystemStateWarp);
        }
        uint8_t msStep = 0U;
        if (ReadU8(memory, mainSys + kMainSystemStepCurOffset, msStep)) {
            snapshot.MainSystemStep = msStep;
            snapshot.ItemTutorialActive = (msStep == kMainSystemStepTutorial);
            snapshot.KinstaTutorialActive = (msStep == kMainSystemStepTutorialKinsta);
        }
        // Check active dynamic KMapLight (4) / KMapDark (5) widget on UiMgr.
        {
            uint16_t dynType = 0U;
            uint32_t dynWidget = 0U;
            uint8_t cur = 0U;
            uint8_t nxt = 0U;
            if (ReadU16(memory, uiMgr + kUiMgrDynamicWidgetTypeOffset, dynType) &&
                (dynType == kUiMgrDynamicWidgetKMapLight || dynType == kUiMgrDynamicWidgetKMapDark) &&
                ReadU32(memory, uiMgr + kUiMgrDynamicWidgetOffset, dynWidget) &&
                IsValidHeapPtr(dynWidget) &&
                ReadU8(memory, dynWidget + kUiWidgetCurStateOffset, cur) &&
                ReadU8(memory, dynWidget + kUiWidgetNextStateOffset, nxt) &&
                (cur != 0U || nxt != 0U)) {
                snapshot.KinstaMapActive = true;
                snapshot.KinstaMapOpen = true;
            }
        }
        // Upper-screen Gm_SelectWarpPointT dynamic widget (UiMgr + 0x70, type 3
        // at +0x74): read unconditionally so WarpTopUiActive stays true through
        // every exit slide-out frame and WarpDestinationName carries the live
        // localized Weather Vane title.
        {
            uint16_t topDynType = 0U;
            uint32_t warpTop = 0U;
            if (ReadU16(memory, uiMgr + kUiMgrTopDynamicWidgetTypeOffset, topDynType) &&
                topDynType == kUiMgrTopDynamicWidgetSelectWarpPoint &&
                ReadU32(memory, uiMgr + kUiMgrTopDynamicWidgetOffset, warpTop) &&
                IsValidHeapPtr(warpTop)) {
                uint8_t topCur = 0U;
                uint8_t topNxt = 0U;
                if (ReadU8(memory, warpTop + kUiWidgetCurStateOffset, topCur) &&
                    ReadU8(memory, warpTop + kUiWidgetNextStateOffset, topNxt)) {
                    snapshot.WarpTopUiActive = (topCur != 0U || topNxt != 0U);
                }
                auto readWarpUtf16 = [&](uint32_t ptrOff) -> std::string {
                    uint32_t strPtr = 0U;
                    if (!ReadU32(memory, warpTop + ptrOff, strPtr) || !IsValidHeapPtr(strPtr)) {
                        return {};
                    }
                    std::string out;
                    out.reserve(48U);
                    for (uint32_t idx = 0U; idx < 63U; ++idx) {
                        uint16_t unit = 0U;
                        if (!ReadU16(memory, strPtr + idx * 2U, unit) || unit == 0U) {
                            break;
                        }
                        if (unit == 0x000AU || unit == 0x000DU) {
                            out.push_back(' ');
                            continue;
                        }
                        StarboardCtr::AppendNormalizedMsbtUnit(out, unit);
                    }
                    while (!out.empty() && out.back() == ' ') {
                        out.pop_back();
                    }
                    return out;
                };
                std::string name = readWarpUtf16(kWarpTopUiNamePtrOffset);
                if (name.empty()) {
                    name = readWarpUtf16(kWarpTopUiAltNamePtrOffset);
                }
                if (!name.empty()) {
                    const size_t n = std::min(name.size(), snapshot.WarpDestinationName.size() - 1U);
                    std::copy_n(name.data(), n, snapshot.WarpDestinationName.data());
                    snapshot.WarpDestinationName[n] = '\0';
                    snapshot.WarpDestinationNameLen = static_cast<uint8_t>(n);
                }
            }
        }
        if (snapshot.WarpActive) {
            uint16_t dynType = 0U;
            uint32_t warpMap = 0U;
            uint8_t warpSub = 0U;
            if (ReadU16(memory, uiMgr + kUiMgrDynamicWidgetTypeOffset, dynType) &&
                dynType == kUiMgrDynamicWidgetWarpMap &&
                ReadU32(memory, uiMgr + kUiMgrDynamicWidgetOffset, warpMap) &&
                IsValidHeapPtr(warpMap) &&
                ReadU8(memory, warpMap + kWarpMapStateCurOffset, warpSub)) {
                snapshot.WarpMapState = warpSub;
                // WarpMap states: 0=Invalid, 1=Wait (picking vane), 2=Selected
                // (vane highlighted, press A to fly / B to deselect), 3=Pushed
                // (both OK and Cancel pass through state 3; [warpMap+0x1B0] >= 0
                // means a destination vane was confirmed, < 0 means Cancel),
                // 4=FadeOutIcon (Cancel close), 5=Decided (flying), 6=AddPoint.
                // Only confirm-flight hides our overlay so pressing B to cancel
                // returns seamlessly to our Native Map with zero prompt flash.
                int16_t selectedVane = -1;
                (void)ReadS16(memory, warpMap + kWarpMapSelectedVaneOffset, selectedVane);
                snapshot.WarpSelectedVane = selectedVane;
                uint32_t unlockedVanes = 0U;
                if (ReadU32(memory, warpMap + kWarpMapUnlockedCountOffset, unlockedVanes) &&
                    unlockedVanes <= 13U) {
                    snapshot.WarpUnlockedCount = static_cast<uint8_t>(unlockedVanes);
                }
                snapshot.WarpConfirmActive =
                    (warpSub == 3U && selectedVane >= 0) || warpSub == 5U || warpSub == 6U;
                const auto readVaneScreen = [&](uint32_t vaneIdx, float& outX, float& outY,
                                                float* outWx, float* outWz) noexcept -> bool {
                    if (vaneIdx >= 13U) {
                        return false;
                    }
                    uint32_t iconPtr = 0U;
                    uint32_t lxBits = 0U;
                    uint32_t lyBits = 0U;
                    if (!ReadU32(memory, warpMap + kWarpMapIconsArrayOffset + vaneIdx * 4U, iconPtr) ||
                        !IsValidHeapPtr(iconPtr) ||
                        !ReadU32(memory, iconPtr + kWarpPointIconLayoutXOffset, lxBits) ||
                        !ReadU32(memory, iconPtr + kWarpPointIconLayoutYOffset, lyBits)) {
                        return false;
                    }
                    const float sx = 160.0F + std::bit_cast<float>(lxBits);
                    const float sy = 120.0F - std::bit_cast<float>(lyBits);
                    if (!std::isfinite(sx) || !std::isfinite(sy) ||
                        sx < 30.0F || sx > 280.0F || sy < 16.0F || sy > 202.0F) {
                        return false;
                    }
                    outX = sx;
                    outY = sy;
                    if (outWx != nullptr && outWz != nullptr) {
                        uint32_t wxBits = 0U;
                        uint32_t wzBits = 0U;
                        if (ReadU32(memory, iconPtr + kWarpPointIconWorldXOffset, wxBits) &&
                            ReadU32(memory, iconPtr + kWarpPointIconWorldZOffset, wzBits)) {
                            *outWx = std::bit_cast<float>(wxBits);
                            *outWz = std::bit_cast<float>(wzBits);
                        }
                    }
                    return true;
                };
                float fx = 0.0F;
                float fy = 0.0F;
                if (selectedVane >= 0 && selectedVane < 13 &&
                    readVaneScreen(static_cast<uint32_t>(selectedVane), fx, fy, nullptr, nullptr)) {
                    snapshot.WarpFocusValid = true;
                    snapshot.WarpFocusX = fx;
                    snapshot.WarpFocusY = fy;
                } else if (snapshot.WarpUnlockedCount > 0U) {
                    const bool hasLinkPos = snapshot.PlayerValid &&
                                            std::isfinite(snapshot.PosX) && std::isfinite(snapshot.PosZ);
                    float bestDistSq = 1.0e30F;
                    for (uint32_t k = 0U; k < snapshot.WarpUnlockedCount; ++k) {
                        uint32_t idx = 0U;
                        if (!ReadU32(memory, warpMap + kWarpMapSortedIndicesOffset + k * 4U, idx)) {
                            continue;
                        }
                        float vx = 0.0F;
                        float vy = 0.0F;
                        float wx = 0.0F;
                        float wz = 0.0F;
                        if (!readVaneScreen(idx, vx, vy, &wx, &wz)) {
                            continue;
                        }
                        if (!hasLinkPos || !std::isfinite(wx) || !std::isfinite(wz)) {
                            if (!snapshot.WarpFocusValid) {
                                snapshot.WarpFocusValid = true;
                                snapshot.WarpFocusX = vx;
                                snapshot.WarpFocusY = vy;
                            }
                            continue;
                        }
                        const float dx = wx - snapshot.PosX;
                        const float dz = wz - snapshot.PosZ;
                        const float d2 = dx * dx + dz * dz;
                        if (!snapshot.WarpFocusValid || d2 < bestDistSq) {
                            bestDistSq = d2;
                            snapshot.WarpFocusValid = true;
                            snapshot.WarpFocusX = vx;
                            snapshot.WarpFocusY = vy;
                        }
                    }
                }
            }
        }
        // Exact Link lower-screen [0..320] x [0..240] position from DungeonMap->mIcons[0]
        // (DungeonIcon::updatePos) so the dungeon circular minimap stays pixel-locked
        // on Link across every room and floor of every dungeon.
        if (AlbwIsDungeon(snapshot.World) && mBuild->DungeonMapVtable != 0U) {
            const uint32_t iconVt = mBuild->DungeonMapVtable + kDungeonIconVtableDelta;
            for (const uint32_t slotOff : kMainSystemDungeonMapSlotOffsets) {
                uint32_t dm = 0U;
                uint32_t dmVt = 0U;
                if (!ReadU32(memory, mainSys + slotOff, dm) || !IsValidHeapPtr(dm) ||
                    !ReadU32(memory, dm, dmVt) || dmVt != mBuild->DungeonMapVtable) {
                    continue;
                }
                uint8_t isActive = 0U;
                uint32_t dmFlags = 0U;
                int32_t iconCount = 0;
                uint32_t iconBuf = 0U;
                uint32_t linkIcon = 0U;
                uint32_t liVt = 0U;
                if (!ReadU8(memory, dm + kDungeonMapActiveOffset, isActive) || isActive == 0U ||
                    !ReadU32(memory, dm + kDungeonMapWidgetFlagsOffset, dmFlags) ||
                    (dmFlags & 0x14U) != 0U ||
                    !ReadS32(memory, dm + kDungeonMapIconsCountOffset, iconCount) || iconCount <= 0 ||
                    !ReadU32(memory, dm + kDungeonMapIconsBufferOffset, iconBuf) || !IsValidHeapPtr(iconBuf) ||
                    !ReadU32(memory, iconBuf, linkIcon) || !IsValidHeapPtr(linkIcon) ||
                    !ReadU32(memory, linkIcon, liVt) || liVt != iconVt) {
                    break;
                }
                uint8_t iconType = 0xFFU;
                uint8_t iCur = 0U;
                uint8_t iNxt = 0U;
                uint32_t iFlags = 0U;
                uint32_t mxBits = 0U;
                uint32_t mzBits = 0U;
                uint32_t oxBits = 0U;
                uint32_t oyBits = 0U;
                uint32_t scBits = 0U;
                if (ReadU8(memory, linkIcon + kDungeonIconTypeOffset, iconType) && iconType <= 3U &&
                    ReadU8(memory, linkIcon + kUiWidgetCurStateOffset, iCur) &&
                    ReadU8(memory, linkIcon + kUiWidgetNextStateOffset, iNxt) &&
                    !(iCur == 0U && iNxt == 0U) &&
                    ReadU32(memory, linkIcon + kDungeonMapWidgetFlagsOffset, iFlags) &&
                    (iFlags & 0x02U) != 0U && (iFlags & 0x14U) == 0U &&
                    ReadU32(memory, linkIcon + kDungeonIconMapXOffset, mxBits) &&
                    ReadU32(memory, linkIcon + kDungeonIconMapZOffset, mzBits) &&
                    ReadU32(memory, linkIcon + kDungeonIconOriginXOffset, oxBits) &&
                    ReadU32(memory, linkIcon + kDungeonIconOriginYOffset, oyBits) &&
                    ReadU32(memory, linkIcon + kDungeonIconScaleOffset, scBits)) {
                    const float mapX = std::bit_cast<float>(mxBits);
                    const float mapZ = std::bit_cast<float>(mzBits);
                    const float originX = std::bit_cast<float>(oxBits);
                    const float originY = std::bit_cast<float>(oyBits);
                    const float scale = std::bit_cast<float>(scBits);
                    const float screenX = 160.0F + (originX + mapX * scale);
                    const float screenY = 120.0F - (originY - mapZ * scale);
                    if (std::isfinite(screenX) && std::isfinite(screenY) &&
                        std::isfinite(scale) && scale > 0.05F && scale < 4.0F &&
                        screenX >= 60.0F && screenX <= 260.0F &&
                        screenY >= 15.0F && screenY <= 210.0F) {
                        snapshot.DungeonPlayerValid = true;
                        snapshot.DungeonPlayerX = screenX;
                        snapshot.DungeonPlayerY = screenY;
                    }
                }
                break;
            }
        }
        if (mBuild->FieldMapVtable == 0U) {
            return;
        }
        uint32_t fieldMap = 0U;
        uint32_t vtable = 0U;
        if (!ReadU32(memory, mainSys + kMainSystemFieldMapOffset, fieldMap) || !IsValidHeapPtr(fieldMap) ||
            !ReadU32(memory, fieldMap, vtable) || vtable != mBuild->FieldMapVtable) {
            return;
        }
        uint8_t zoomCur = 0xFFU;
        if (ReadU8(memory, fieldMap + kFieldMapZoomCurOffset, zoomCur)) {
            if (zoomCur <= kFieldMapZoomingOutState) {
                snapshot.MapZoomState = zoomCur;
            } else if (zoomCur >= kFieldMapPrepareKinstaState && zoomCur <= kFieldMapEndKinstaState) {
                snapshot.KinstaMapActive = true;
                if (zoomCur == kFieldMapKinstaState) {
                    snapshot.KinstaMapOpen = true;
                }
            }
        }
        uint8_t kinstaTut = 0U;
        if (ReadU8(memory, fieldMap + kFieldMapKinstaTutorialFlagOffset, kinstaTut) && kinstaTut != 0U) {
            snapshot.KinstaTutorialActive = true;
        }
        uint32_t mapSwitch = 0U;
        uint32_t switchBtn = 0U;
        uint16_t switchFlags = 0U;
        if (ReadU32(memory, fieldMap + kFieldMapSwitchOffset, mapSwitch) && IsValidHeapPtr(mapSwitch) &&
            ReadU32(memory, mapSwitch + kFieldMapSwitchBtnPtrOffset, switchBtn) && IsValidHeapPtr(switchBtn) &&
            ReadU16(memory, switchBtn + kFieldMapSwitchFlagsOffset, switchFlags) &&
            (switchFlags & kFieldMapSwitchEnabledBit) != 0U) {
            snapshot.MapSwitchAvailable = true;
            uint8_t peeking = 0U;
            if (ReadU8(memory, fieldMap + kFieldMapSwitchPeekingOffset, peeking) && peeking != 0U) {
                snapshot.MapSwitchPeeking = true;
            }
        }
        if (!AlbwIsOverworld(snapshot.World) || snapshot.WarpActive) {
            return;
        }
        // Authoritative overworld red-X objective markers from UiMgr + 0xB4
        // (8 Gm_DestinationIcon* slots: +0x0D curState, +0x0E nextState,
        // +0x80 float WorldX, +0x84 float WorldZ, +0x88 int32 Id >= 0, +0x8C Active).
        bool sawIconSlot = false;
        snapshot.GuestObjectiveCount = 0U;
        for (uint32_t i = 0U; i < kDestinationIconCount && snapshot.GuestObjectiveCount < kAlbwMaxObjectives; ++i) {
            uint32_t icon = 0U;
            if (!ReadU32(memory, uiMgr + kUiMgrDestinationIconsOffset + i * 4U, icon) || !IsValidHeapPtr(icon)) {
                continue;
            }
            sawIconSlot = true;
            uint8_t cur = 0U;
            uint8_t nxt = 0U;
            int32_t id = -1;
            uint8_t activeFlag = 0U;
            uint32_t wxBits = 0U;
            uint32_t wzBits = 0U;
            if (!ReadU8(memory, icon + kUiWidgetCurStateOffset, cur) ||
                !ReadU8(memory, icon + kUiWidgetNextStateOffset, nxt) ||
                (cur == 0U && nxt == 0U) ||
                !ReadS32(memory, icon + kDestinationIconIdOffset, id) || id < 0 ||
                !ReadU8(memory, icon + kDestinationIconActiveOffset, activeFlag) || activeFlag == 0U ||
                !ReadU32(memory, icon + kDestinationIconWorldXOffset, wxBits) ||
                !ReadU32(memory, icon + kDestinationIconWorldZOffset, wzBits)) {
                continue;
            }
            const float wx = std::bit_cast<float>(wxBits);
            const float wz = std::bit_cast<float>(wzBits);
            if (!std::isfinite(wx) || !std::isfinite(wz) || std::fabs(wx) > 160.0F || std::fabs(wz) > 160.0F) {
                continue;
            }
            bool dup = false;
            for (uint8_t j = 0U; j < snapshot.GuestObjectiveCount; ++j) {
                if (std::hypot(wx - snapshot.GuestObjectives[j].WorldX,
                               wz - snapshot.GuestObjectives[j].WorldZ) <= 1.5F) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                snapshot.GuestObjectives[snapshot.GuestObjectiveCount++] = {wx, wz};
            }
        }
        snapshot.GuestObjectivesValid = sawIconSlot;
        uint32_t mapPane = 0U;
        uint32_t posXBits = 0U;
        uint32_t posYBits = 0U;
        uint32_t scaleXBits = 0U;
        uint32_t scaleYBits = 0U;
        if (ReadU32(memory, fieldMap + kFieldMapPanPaneOffset, mapPane) && IsValidHeapPtr(mapPane) &&
            ReadU32(memory, mapPane + kPanePosOffset, posXBits) &&
            ReadU32(memory, mapPane + kPanePosOffset + 4U, posYBits) &&
            ReadU32(memory, mapPane + kPaneScaleOffset, scaleXBits) &&
            ReadU32(memory, mapPane + kPaneScaleOffset + 4U, scaleYBits)) {
            const float px = std::bit_cast<float>(posXBits);
            const float py = std::bit_cast<float>(posYBits);
            const float sx = std::bit_cast<float>(scaleXBits);
            const float sy = std::bit_cast<float>(scaleYBits);
            if (std::isfinite(px) && std::isfinite(py) && std::isfinite(sx) && std::isfinite(sy) &&
                std::fabs(px) <= 320.0F && std::fabs(py) <= 320.0F &&
                sx > 0.05F && sx < 2.0F && sy > 0.05F && sy < 2.0F) {
                snapshot.MapPaneValid = true;
                snapshot.MapPanePosX = px;
                snapshot.MapPanePosY = py;
                snapshot.MapPaneScaleX = sx;
                snapshot.MapPaneScaleY = sy;
            }
        }
    }

    template <typename Memory>
    void ReadPinMenuState(Memory& memory, AlbwGuestSnapshot& snapshot) const noexcept {
        snapshot.PinMenuOpen = false;
        snapshot.PinMenuActive = false;
        snapshot.PinMenuColor = 1U;
        if (mBuild->UiMgrStaticPtr == 0U) {
            return;
        }
        uint32_t uiMgr = 0U;
        uint32_t pinMenu = 0U;
        uint8_t cur = 0U;
        uint8_t nxt = 0U;
        if (!ReadU32(memory, mBuild->UiMgrStaticPtr, uiMgr) || !IsValidHeapPtr(uiMgr) ||
            !ReadU32(memory, uiMgr + kUiMgrPinMenuOffset, pinMenu) || !IsValidHeapPtr(pinMenu) ||
            !ReadU8(memory, pinMenu + kUiWidgetCurStateOffset, cur) ||
            !ReadU8(memory, pinMenu + kUiWidgetNextStateOffset, nxt)) {
            return;
        }
        snapshot.PinMenuActive = (cur >= 1U && cur <= 4U) || (nxt >= 1U && nxt <= 4U);
        if ((cur >= 1U && cur <= 3U) || (nxt >= 1U && nxt <= 3U)) {
            snapshot.PinMenuOpen = true;
            uint8_t color = 1U;
            if (ReadU8(memory, pinMenu + kPinMenuColorOffset, color) && color >= 1U && color <= 3U) {
                snapshot.PinMenuColor = color;
            }
        }
    }

    // Keeps the game's zoomed-in overworld FieldMap centred smoothly on Link
    // while the native menu is closed, eliminating zoomed minimap boundary
    // cut-offs and Kakariko center snaps without injecting any synthetic input.
    template <typename Memory>
    void ApplyZoomedFieldMapFollowTo(Memory& memory, uint32_t fieldMap,
                                     float posX, float posZ) const noexcept {
        uint8_t zoomCur = 0U;
        if (!ReadU8(memory, fieldMap + kFieldMapZoomCurOffset, zoomCur)) {
            return;
        }
        // StateMgr+0x04 (+0x15C) is mCurState; +0x05 (+0x15D) is mPrevState.
        // Leave zoomingOut (state 3) untouched so ALBW's native smooth 24-frame
        // ease returns mapPane->pos to (0,0) in exact lockstep with its BFLAN
        // 512->256 scale curve.
        const bool zoomingIn = (zoomCur == kFieldMapZoomingInState);
        const bool zoomedSteady = (zoomCur == kFieldMapZoomedState);
        if (!zoomingIn && !zoomedSteady) {
            return;
        }
        uint32_t curXBits = 0U;
        uint32_t curYBits = 0U;
        if (!ReadU32(memory, fieldMap + kFieldMapPanTargetXOffset, curXBits) ||
            !ReadU32(memory, fieldMap + kFieldMapPanTargetYOffset, curYBits)) {
            return;
        }
        const float curX = std::bit_cast<float>(curXBits);
        const float curY = std::bit_cast<float>(curYBits);
        if (!std::isfinite(curX) || !std::isfinite(curY) ||
            std::fabs(curX) > kFieldMapPanLimit + 2.0F || std::fabs(curY) > kFieldMapPanLimit + 2.0F) {
            return;
        }
        // Floor to exact integer pixels matching FieldMap::computePanTarget and
        // FieldMap::updatePan. Never write mapPane (+0x21C)->pos directly:
        // FieldMap::updatePan compares mapPane->pos against floor(PanCur) and
        // skips updating mapPane2 (+0x220) and NW4C dirty bits (pane+0x44|=0x10,
        // layout+0x70|=0x02, fieldMap+0x295=1) if they already match.
        const float targetX = std::floor(std::clamp(posX * -kFieldMapWorldToPanScale,
                                                    -kFieldMapPanLimit, kFieldMapPanLimit));
        const float targetY = std::floor(std::clamp(posZ * kFieldMapWorldToPanScale,
                                                    -kFieldMapPanLimit, kFieldMapPanLimit));
        const uint32_t nextXBits = std::bit_cast<uint32_t>(targetX);
        const uint32_t nextYBits = std::bit_cast<uint32_t>(targetY);
        if (zoomingIn) {
            (void)WriteHostU32(memory, fieldMap + kFieldMapPanTargetXOffset, nextXBits);
            (void)WriteHostU32(memory, fieldMap + kFieldMapPanTargetYOffset, nextYBits);
            return;
        }
        const uint32_t zeroBits = std::bit_cast<uint32_t>(0.0F);
        (void)WriteHostU32(memory, fieldMap + kFieldMapPanTargetXOffset, nextXBits);
        (void)WriteHostU32(memory, fieldMap + kFieldMapPanTargetYOffset, nextYBits);
        (void)WriteHostU32(memory, fieldMap + kFieldMapPanCurXOffset, nextXBits);
        (void)WriteHostU32(memory, fieldMap + kFieldMapPanCurYOffset, nextYBits);
        (void)WriteHostU32(memory, fieldMap + kFieldMapPanStartXOffset, nextXBits);
        (void)WriteHostU32(memory, fieldMap + kFieldMapPanStartYOffset, nextYBits);
        (void)WriteHostU32(memory, fieldMap + kFieldMapZoomFramesOffset, zeroBits);
        (void)WriteHostU32(memory, fieldMap + kFieldMapVelXOffset, zeroBits);
        (void)WriteHostU32(memory, fieldMap + kFieldMapVelYOffset, zeroBits);
    }

    // Insets Gm_FieldMap's top-left zoom magnifying-glass pane (N_BtnScope_00)
    // cleanly inside the Switch Full Map border so its circular drop-shadow
    // halo (P_BtnExtensionS_00 / P_BtnExtension_00) never clips at x=0 or y=2.
    template <typename Memory>
    void ApplyFieldMapScopeInsetTo(Memory& memory, uint32_t fieldMap) const noexcept {
        uint8_t zoomCur = 0xFFU;
        if (!ReadU8(memory, fieldMap + kFieldMapZoomCurOffset, zoomCur) ||
            zoomCur > kFieldMapZoomingOutState) {
            return;
        }
        uint32_t mapPane = 0U;
        uint32_t rootParent = 0U;
        uint32_t rootPane = 0U;
        if (!ReadU32(memory, fieldMap + kFieldMapPanPaneOffset, mapPane) || !IsValidHeapPtr(mapPane) ||
            !ReadU32(memory, mapPane + kPaneParentOffset, rootParent) || !IsValidHeapPtr(rootParent) ||
            !ReadU32(memory, rootParent + kPaneParentOffset, rootPane) || !IsValidHeapPtr(rootPane)) {
            return;
        }
        uint32_t childCount = 0U;
        uint32_t curLink = 0U;
        if (!ReadU32(memory, rootPane + kPaneChildCountOffset, childCount) ||
            childCount == 0U || childCount > 32U ||
            !ReadU32(memory, rootPane + kPaneChildFirstOffset, curLink)) {
            return;
        }
        const uint32_t sentinel = rootPane + kPaneChildFirstOffset;
        constexpr char kTargetName[] = "N_BtnScope_00";
        uint32_t scopePane = 0U;
        for (uint32_t i = 0U; i < childCount && curLink != 0U && curLink != sentinel; ++i) {
            if (curLink < kPaneLinkNextOffset) {
                break;
            }
            const uint32_t pane = curLink - kPaneLinkNextOffset;
            if (!IsValidHeapPtr(pane)) {
                break;
            }
            bool matched = true;
            for (uint32_t ci = 0U; ci < sizeof(kTargetName); ++ci) {
                uint8_t ch = 0U;
                if (!ReadU8(memory, pane + kPaneNameOffset + ci, ch) ||
                    ch != static_cast<uint8_t>(kTargetName[ci])) {
                    matched = false;
                    break;
                }
            }
            if (matched) {
                scopePane = pane;
                break;
            }
            uint32_t nextLink = 0U;
            if (!ReadU32(memory, pane + kPaneLinkNextOffset, nextLink) || nextLink == curLink) {
                break;
            }
            curLink = nextLink;
        }
        if (scopePane == 0U) {
            return;
        }
        uint32_t pxBits = 0U;
        uint32_t pyBits = 0U;
        uint32_t sxBits = 0U;
        uint32_t syBits = 0U;
        if (!ReadU32(memory, scopePane + kPanePosOffset, pxBits) ||
            !ReadU32(memory, scopePane + kPanePosOffset + 4U, pyBits) ||
            !ReadU32(memory, scopePane + kPaneScaleOffset, sxBits) ||
            !ReadU32(memory, scopePane + kPaneScaleOffset + 4U, syBits)) {
            return;
        }
        const float px = std::bit_cast<float>(pxBits);
        const float py = std::bit_cast<float>(pyBits);
        const float sx = std::bit_cast<float>(sxBits);
        const float sy = std::bit_cast<float>(syBits);
        if (!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(sx) || !std::isfinite(sy)) {
            return;
        }
        // Only adjust when N_BtnScope_00 is in its on-screen resting window so
        // OutBtnScope off-screen slide animations (-208, +168) stay untouched.
        if (px < -163.5F || px > -150.0F || py < 110.0F || py > 123.5F ||
            sx < 0.72F || sx > 1.15F || sy < 0.72F || sy > 1.15F) {
            return;
        }
        if (std::fabs(px - kFieldMapScopeInsetPosX) <= 0.01F &&
            std::fabs(py - kFieldMapScopeInsetPosY) <= 0.01F &&
            std::fabs(sx - kFieldMapScopeInsetScale) <= 0.01F &&
            std::fabs(sy - kFieldMapScopeInsetScale) <= 0.01F) {
            return;
        }
        (void)WriteHostU32(memory, scopePane + kPanePosOffset, std::bit_cast<uint32_t>(kFieldMapScopeInsetPosX));
        (void)WriteHostU32(memory, scopePane + kPanePosOffset + 4U, std::bit_cast<uint32_t>(kFieldMapScopeInsetPosY));
        (void)WriteHostU32(memory, scopePane + kPaneScaleOffset, std::bit_cast<uint32_t>(kFieldMapScopeInsetScale));
        (void)WriteHostU32(memory, scopePane + kPaneScaleOffset + 4U, std::bit_cast<uint32_t>(kFieldMapScopeInsetScale));
        uint8_t paneFlag = 0U;
        if (ReadU8(memory, scopePane + kPaneFlagOffset, paneFlag)) {
            (void)WriteHostU8(memory, scopePane + kPaneFlagOffset,
                              static_cast<uint8_t>(paneFlag | kPaneDirtyMtxBit));
        }
        uint32_t layout = 0U;
        uint8_t layoutFlag = 0U;
        if (ReadU32(memory, fieldMap + kFieldMapLayoutOffset, layout) && IsValidHeapPtr(layout) &&
            ReadU8(memory, layout + kLayoutFlagOffset, layoutFlag)) {
            (void)WriteHostU8(memory, layout + kLayoutFlagOffset,
                              static_cast<uint8_t>(layoutFlag | kLayoutDirtyMtxBit));
        }
        (void)WriteHostU8(memory, fieldMap + kFieldMapNeedCalcMtxOffset, 1U);
    }

    template <typename Memory>
    void UpdateZoomedFieldMapFollow(Memory& memory, AlbwGuestSnapshot& snapshot,
                                    const AlbwHostMenuMirror& hostMenu) const noexcept {
        if (hostMenu.MenuOpen || !snapshot.InGameplay() || !AlbwIsOverworld(snapshot.World) ||
            !std::isfinite(snapshot.PosX) || !std::isfinite(snapshot.PosZ) ||
            mBuild->UiMgrStaticPtr == 0U || mBuild->FieldMapVtable == 0U) {
            return;
        }
        uint32_t uiMgr = 0U;
        uint32_t mainSys = 0U;
        uint32_t fieldMap = 0U;
        uint32_t vtable = 0U;
        if (!ReadU32(memory, mBuild->UiMgrStaticPtr, uiMgr) || !IsValidHeapPtr(uiMgr) ||
            !ReadU32(memory, uiMgr + kUiMgrMainSystemOffset, mainSys) || !IsValidHeapPtr(mainSys) ||
            !ReadU32(memory, mainSys + kMainSystemFieldMapOffset, fieldMap) || !IsValidHeapPtr(fieldMap) ||
            !ReadU32(memory, fieldMap, vtable) || vtable != mBuild->FieldMapVtable) {
            return;
        }
        ApplyZoomedFieldMapFollowTo(memory, fieldMap, snapshot.PosX, snapshot.PosZ);
    }

    // Patches FieldMap::vtable[3] (FieldMap::calc) so zoomed overworld pan is
    // re-centered on Link right after base::calc (state_1_calc/state_2_calc) and
    // right before FieldMap::updatePan commits both map panes + NW4C dirty bits.
    // Neutralizes ALBW's hardcoded Kakariko Village center snap on frame 0 before
    // any lower-screen draw ever observes it.
    template <typename Memory>
    void PatchFieldMapCalcHook(Memory& memory) noexcept {
        if (mBuild == nullptr || mBuild->FieldMapVtable == 0U) {
            return;
        }
        const uint32_t slotAddr = mBuild->FieldMapVtable + 0x0CU;
        uint32_t origPc = mFieldMapCalcOrigPc != 0U ? mFieldMapCalcOrigPc : mBuild->FieldMapCalcOrigPc;
        if (origPc == 0U) {
            uint32_t cur = 0U;
            if (!ReadU32(memory, slotAddr, cur) || cur == 0U || cur == kFieldMapCalcHookPc) {
                return;
            }
            origPc = cur;
        }
        if (mFieldMapBaseCalcPc == 0U) {
            uint32_t w0 = 0U;
            uint32_t w1 = 0U;
            uint32_t w2 = 0U;
            uint32_t w3 = 0U;
            // Verify exact ARM32 FieldMap::calc prologue:
            //   push {r4, lr} ; mov r4, r0 ; bl base::calc ; vldr s5, [r4, #0x260]
            if (!ReadU32(memory, origPc, w0) || w0 != 0xE92D4010U ||
                !ReadU32(memory, origPc + 4U, w1) || w1 != 0xE1A04000U ||
                !ReadU32(memory, origPc + 8U, w2) || (w2 & 0xFF000000U) != 0xEB000000U ||
                !ReadU32(memory, origPc + 12U, w3) || w3 != 0xEDD42A98U) {
                return;
            }
            int32_t imm = static_cast<int32_t>(w2 & 0x00FFFFFFU);
            if ((imm & 0x00800000) != 0) {
                imm -= 0x01000000;
            }
            const uint32_t baseCalcPc = origPc + 16U + static_cast<uint32_t>(imm << 2);
            if (baseCalcPc < 0x00100000U || baseCalcPc >= 0x01000000U) {
                return;
            }
            mFieldMapCalcOrigPc = origPc;
            mFieldMapBaseCalcPc = baseCalcPc;
        }
        PatchSlotIfMatched(memory, slotAddr, mFieldMapCalcOrigPc, kFieldMapCalcHookPc,
                           true, mStats.FieldMapCalcHookPatched);
    }

    template <typename GuestState, typename Memory>
    bool ExecuteFieldMapCalcHook(GuestState& state, Memory& memory, uint32_t* nextPc) noexcept {
        if (mFieldMapCalcOrigPc == 0U || mFieldMapBaseCalcPc == 0U) {
            return false;
        }
        // Emulate `push {r4, lr}; mov r4, r0; bl base::calc` with lr set to
        // kFieldMapCalcPostBasePc so FieldMap::updatePan unwinds via `pop {r4, pc}`.
        if (state.r[13] < 0x00100008U) {
            *nextPc = mFieldMapCalcOrigPc;
            return true;
        }
        const uint32_t newSp = state.r[13] - 8U;
        if (!WriteHostU32(memory, newSp, state.r[4]) ||
            !WriteHostU32(memory, newSp + 4U, state.r[14])) {
            *nextPc = mFieldMapCalcOrigPc;
            return true;
        }
        state.r[13] = newSp;
        state.r[4] = state.r[0];
        state.r[14] = kFieldMapCalcPostBasePc;
        *nextPc = mFieldMapBaseCalcPc;
        return true;
    }

    template <typename GuestState, typename Memory>
    bool ExecuteFieldMapCalcPostBase(GuestState& state, Memory& memory, uint32_t* nextPc) noexcept {
        if (mFieldMapCalcOrigPc == 0U) {
            return false;
        }
        const uint32_t fieldMap = state.r[4];
        const AlbwHostMenuMirror hostMenu = detail::MenuTransport().LoadHostMenu();
        if (!IsNonMainGameTask(memory) && IsValidHeapPtr(fieldMap)) {
            uint32_t vtable = 0U;
            if (ReadU32(memory, fieldMap, vtable) && vtable == mBuild->FieldMapVtable) {
                if (!mGuestSnapshot.WarpActive) {
                    ApplyFieldMapScopeInsetTo(memory, fieldMap);
                }
                uint32_t stageMgr = 0U;
                uint8_t worldRaw = 0xFFU;
                PlayerContext ctx{};
                if (!hostMenu.MenuOpen &&
                    ReadU32(memory, mBuild->StageMgrStaticPtr, stageMgr) && IsValidHeapPtr(stageMgr) &&
                    ReadU8(memory, stageMgr + kStageMgrWorldOffset, worldRaw) &&
                    AlbwIsOverworld(static_cast<int8_t>(worldRaw)) &&
                    ReadValidPlayerContext(memory, ctx)) {
                    uint32_t pxBits = 0U;
                    uint32_t pzBits = 0U;
                    if (ReadU32(memory, ctx.PlayerData + kPlayerDataPositionOffset, pxBits) &&
                        ReadU32(memory, ctx.PlayerData + kPlayerDataPositionOffset + 8U, pzBits)) {
                        const float px = std::bit_cast<float>(pxBits);
                        const float pz = std::bit_cast<float>(pzBits);
                        if (std::isfinite(px) && std::isfinite(pz)) {
                            ApplyZoomedFieldMapFollowTo(memory, fieldMap, px, pz);
                        }
                    }
                }
            }
        }
        *nextPc = mFieldMapCalcOrigPc + 12U;
        return true;
    }

    template <typename Memory>
    [[nodiscard]] bool IsCutsceneOrEventActive(Memory& memory) const noexcept {
        uint32_t eventMgr = 0U;
        if (!ReadU32(memory, mBuild->EventMgrStaticPtr, eventMgr) || !IsValidHeapPtr(eventMgr)) {
            return false;
        }
        int32_t activeCount = 0;
        if (ReadS32(memory, eventMgr + kEventMgrActiveCountOffset, activeCount) &&
            activeCount > 0) {
            return true;
        }
        for (uint32_t i = 0U; i < kEventMgrSlotCount; ++i) {
            uint32_t slot = 0U;
            if (!ReadU32(memory, eventMgr + kEventMgrSlotsOffset + i * 4U, slot) ||
                !IsValidHeapPtr(slot)) {
                continue;
            }
            uint8_t activeFlag = 0U;
            if (ReadU8(memory, slot + kEventSlotActiveFlagOffset, activeFlag) &&
                activeFlag != 0U) {
                return true;
            }
        }
        return false;
    }

    template <typename Memory>
    [[nodiscard]] bool IsSpecialCameraActive(Memory& memory) const noexcept {
        uint32_t cameraMgr = 0U;
        uint32_t gameCamera = 0U;
        uint32_t gameCameraVt = 0U;
        if (!ReadU32(memory, mBuild->CameraMgrStaticPtr, cameraMgr) ||
            !IsValidHeapPtr(cameraMgr) ||
            !ReadU32(memory, cameraMgr + kCameraMgrGameCameraOffset, gameCamera) ||
            !IsValidHeapPtr(gameCamera) ||
            !ReadU32(memory, gameCamera, gameCameraVt) ||
            gameCameraVt != mBuild->GameCameraVtable) {
            return false;
        }
        return IsSpecialCameraState(memory, gameCamera);
    }

    template <typename Memory>
    [[nodiscard]] bool IsSpecialCameraState(Memory& memory, uint32_t camera) const noexcept {
        uint32_t stateMgr = 0U;
        if (!ReadU32(memory, camera + kGameCameraStateMgrOffset, stateMgr) ||
            !IsValidHeapPtr(stateMgr)) {
            return false;
        }
        uint32_t currentState = 0U;
        uint32_t normalState = 0U;
        if (ReadU32(memory, stateMgr + kCameraStateMgrCurrentOffset, currentState) &&
            ReadU32(memory, stateMgr + kCameraStateMgrNormalOffset, normalState) &&
            currentState != normalState) {
            return true;
        }
        return false;
    }

    template <typename Memory>
    [[nodiscard]] bool ReadOverworldStageWorld(Memory& memory, int8_t& outWorld,
                                               int32_t* outAreaId = nullptr) const noexcept {
        uint32_t stageMgr = 0U;
        if (!ReadU32(memory, mBuild->StageMgrStaticPtr, stageMgr) || !IsValidHeapPtr(stageMgr)) {
            return false;
        }
        uint8_t worldByte = 0xFFU;
        if (!ReadU8(memory, stageMgr + kStageMgrWorldOffset, worldByte)) {
            return false;
        }
        const auto world = static_cast<int8_t>(worldByte);
        if (!AlbwIsOverworld(world)) {
            return false;
        }
        outWorld = world;
        if (outAreaId != nullptr) {
            int32_t area = -1;
            if (ReadS32(memory, stageMgr + kStageMgrAreaOffset, area)) {
                *outAreaId = area;
            } else {
                *outAreaId = -1;
            }
        }
        return true;
    }

    template <typename Memory>
    [[nodiscard]] bool IsDedicatedDemoWorld(Memory& memory) const noexcept {
        if (mBuild == nullptr) {
            return false;
        }
        uint32_t stageMgr = 0U;
        uint8_t worldByte = 0xFFU;
        if (ReadU32(memory, mBuild->StageMgrStaticPtr, stageMgr) && IsValidHeapPtr(stageMgr) &&
            ReadU8(memory, stageMgr + kStageMgrWorldOffset, worldByte)) {
            const auto world = static_cast<int8_t>(worldByte);
            return world == 8 || world == 38;
        }
        return false;
    }

    template <typename Memory>
    [[nodiscard]] bool IsOverworldStage(Memory& memory) const noexcept {
        int8_t world = -1;
        return ReadOverworldStageWorld(memory, world);
    }

    template <typename Memory>
    [[nodiscard]] bool IsNonMainGameTask(Memory& memory) const noexcept {
        if (mBuild == nullptr || mBuild->UiMgrStaticPtr == 0U) {
            return false;
        }
        uint32_t uiMgr = 0U;
        if (!ReadU32(memory, mBuild->UiMgrStaticPtr, uiMgr) || !IsValidHeapPtr(uiMgr)) {
            return false;
        }
        uint32_t mainSys = 0U;
        return ReadU32(memory, uiMgr + kUiMgrMainSystemOffset, mainSys) &&
               !IsValidHeapPtr(mainSys);
    }

    template <typename Memory>
    [[nodiscard]] bool IsTitleFileSelectOrDemo(Memory& memory) const noexcept {
        if (mBuild == nullptr) {
            return false;
        }
        uint32_t stageMgr = 0U;
        if (ReadU32(memory, mBuild->StageMgrStaticPtr, stageMgr) && IsValidHeapPtr(stageMgr)) {
            uint8_t worldByte = 0xFFU;
            if (ReadU8(memory, stageMgr + kStageMgrWorldOffset, worldByte)) {
                const auto world = static_cast<int8_t>(worldByte);
                // StageMgr scene IDs 8 (Demo) and 38 (TestDemo) are dedicated
                // scripted cutscenes that should always keep native framing.
                if (world == 8 || world == 38) {
                    return true;
                }
            }
        }
        if (IsNonMainGameTask(memory)) {
            return true;
        }
        if (mBuild->UiMgrStaticPtr != 0U) {
            uint32_t uiMgr = 0U;
            uint32_t mainSys = 0U;
            uint8_t cur = 0U;
            uint8_t nxt = 0U;
            if (ReadU32(memory, mBuild->UiMgrStaticPtr, uiMgr) && IsValidHeapPtr(uiMgr) &&
                ReadU32(memory, uiMgr + kUiMgrMainSystemOffset, mainSys) && IsValidHeapPtr(mainSys) &&
                ReadU8(memory, mainSys + kUiWidgetCurStateOffset, cur) &&
                ReadU8(memory, mainSys + kUiWidgetNextStateOffset, nxt) &&
                cur == 0U && nxt == 0U) {
                return true;
            }
        }
        return false;
    }

    template <typename Memory>
    [[nodiscard]] bool IsOctoballDerbyStage(Memory& memory) const noexcept {
        uint32_t stageMgr = 0U;
        if (!ReadU32(memory, mBuild->StageMgrStaticPtr, stageMgr) || !IsValidHeapPtr(stageMgr)) {
            return false;
        }
        uint8_t worldByte = 0U;
        int32_t areaId = 0;
        if (ReadU8(memory, stageMgr + kStageMgrWorldOffset, worldByte) &&
            ReadS32(memory, stageMgr + kStageMgrAreaOffset, areaId) &&
            static_cast<int8_t>(worldByte) == kOctoballWorld &&
            areaId == kOctoballArea) {
            return true;
        }
        return false;
    }

    template <typename Memory>
    [[nodiscard]] bool IsWallMergeActive(Memory& memory, uint32_t /*camera*/) const noexcept {
        // Matches ALBW's native wall-merge state helpers (verified identical
        // across EU/NA/JP/KR/TW):
        //   1. PlayerMgr::isWall(): [[PlayerMgr + 0x28] + 0x04] != 1.0f
        //      (active 2D wall-merged flatten scale in [0.0, 1.0)).
        //   2. PlayerAction category 15 (103..106: State_PreWallIn /
        //      State_PreWallOut / Force / ForceDamege).
        // Swimming (63..67), Pegasus Boots (68..73), and Talk/Event/Cutscene
        // actions (145..151) stay false so they keep normal camera clamping.
        uint32_t playerMgr = 0U;
        if (!ReadU32(memory, mBuild->PlayerMgrStaticPtr, playerMgr) ||
            !IsValidHeapPtr(playerMgr)) {
            return false;
        }
        uint32_t wallCtrl = 0U;
        uint32_t wallScaleBits = 0U;
        if (ReadU32(memory, playerMgr + kPlayerMgrWallCtrlOffset, wallCtrl) &&
            IsValidHeapPtr(wallCtrl) &&
            ReadU32(memory, wallCtrl + kWallCtrlScaleOffset, wallScaleBits) &&
            wallScaleBits != kFloatOneBits) {
            const float wallScale = std::bit_cast<float>(wallScaleBits);
            if (std::isfinite(wallScale) && wallScale >= 0.0F && wallScale < 1.0F) {
                return true;
            }
        }
        uint32_t playerAction = 0U;
        int16_t actionId = 0;
        if (ReadU32(memory, playerMgr + kPlayerMgrActionOffset, playerAction) &&
            IsValidHeapPtr(playerAction) &&
            ReadS16(memory, playerAction + kPlayerActionIdOffset, actionId) &&
            IsWallMergeActionId(actionId)) {
            return true;
        }
        return false;
    }

    template <typename GuestState, typename Memory>
    bool ExecuteCameraZoomHook(GuestState& state, Memory& memory, uint32_t* nextPc) noexcept {
        const uint32_t origPc = mBuild->LookAtCameraDoUpdateMatrixOrigPc;
        const auto branchOrig = [&]() noexcept -> bool {
            state.r[15] = origPc;
            if (nextPc != nullptr) {
                *nextPc = origPc;
            }
            return true;
        };

        if (state.r[14] != mBuild->GameCameraUpdateLookAtRetLr) {
            ++mStats.CameraZoomPassthroughCalls;
            return branchOrig();
        }

        const uint32_t lookAt = state.r[0];
        if (!IsValidHeapPtr(lookAt) || lookAt < (kHeapMin + kLookAtToGameCameraDelta)) {
            ++mStats.CameraZoomPassthroughCalls;
            return branchOrig();
        }
        const uint32_t camera = lookAt - kLookAtToGameCameraDelta;
        if (!IsValidHeapPtr(camera)) {
            ++mStats.CameraZoomPassthroughCalls;
            return branchOrig();
        }

        // Apply the user's chosen camera distance as a pure proportional
        // multiplier everywhere during gameplay (overworld, dungeons, indoor
        // rooms, events, Pegasus Boots dashes, wall-merge, and cutscenes), so
        // whenever the original game zooms in or out it scales proportionately
        // instead of snapping back to native 1.0x. Only reset on Title / File
        // Select (!PlayerValid) and fixed-framing minigames (Octoball Derby).
        // Because ApplyCameraFovZoom keeps LookAtCamera::Pos at exact vanilla
        // 3D depth, wall-merge never clips opposing walls.
        PlayerContext playerCtx{};
        const bool playerCtxOk = ReadValidPlayerContext(memory, playerCtx);
        const bool inTitleOrMenu = !playerCtxOk || IsTitleFileSelectOrDemo(memory);
        const bool hardResetToNative =
            IsDedicatedDemoWorld(memory) || IsOctoballDerbyStage(memory);
        int8_t overworldWorld = -1;
        int32_t overworldArea = -1;
        const bool isOverworldStage = ReadOverworldStageWorld(memory, overworldWorld, &overworldArea);
        // Title Screen, File Select, and Intro flyovers always stay at native
        // 5:3-equivalent framing (1.067x on 16:9) with zero zoom-out so scripted
        // flyovers never expose unloaded neighbouring terrain.
        const bool isTitleOverworld = false;
        bool autoResetToNormal = hardResetToNative || inTitleOrMenu;

        float safeZoom =
            (std::isfinite(mActiveTargetZoom) && mActiveTargetZoom > 0.1F)
                ? mActiveTargetZoom
                : 1.0F;
        // Constant-zoom rigid edge clamping + ALBW-pan-driven cross-border
        // transitions for ALL gameplay view distances (Normal, Far, Very Far,
        // custom float zoom) across Hyrule and Lorule:
        //   - Inside any region that fits the chosen view distance (all 64x64
        //     areas at Far/Very Far and all North/South edges of 32x32 areas),
        //     the camera rigidly stops when the screen edge reaches the region
        //     border at 100% CONSTANT zoom (identical to Normal view distance;
        //     Link walks right up to the edge of the screen with zero zoom
        //     pumping).
        //   - When crossing into an adjacent region, the camera glides smoothly
        //     from the previous clamped position to the new region's clamped
        //     position driven directly by ALBW's native ~35-frame border pan
        //     progress (C0-continuous, monotonic, zero snap).
        //   - Analytical FOV tightening engages ONLY where rigid clamping still
        //     cannot keep unloaded voids off-screen (outer perimeter drop-offs,
        //     Death Mountain VR secondary plane, or narrow 32-wide tiles whose
        //     solid span is narrower than Far/Very Far -- held steady across
        //     the tile rather than pumping at borders).
        const float edgeMinZoom = mWidescreenFrustumEnabled ? kEdgeMinWidescreenZoom : 1.00F;
        const bool wallMergeActive = IsWallMergeActive(memory, camera);
        bool nonStandardOverworldCam = wallMergeActive;
        bool allowRigidShift = !autoResetToNormal && isOverworldStage && !nonStandardOverworldCam;
        bool elevatedZoneActive = false;
        bool regionGlideActive = false;
        bool titleRegionCutSnap = false;
        float targetShiftX = 0.0F;
        float targetShiftZ = 0.0F;
        float origCamPos[3]{};
        float origCamAt[3]{};
        bool haveLookAtCoords = false;
        bool directShiftApply = false;
        bool directDistScaleApply = false;
        float appliedDistScale = 1.0F;
        float appliedFinalAtX = 0.0F;
        float appliedFinalAtZ = 0.0F;
        bool haveAppliedFinalAt = false;

        // If a previous tick shifted lookAt and guest code has not overwritten it
        // yet (e.g. back-to-back doUpdateMatrix calls), recover exact unshifted
        // coordinates first so rigid shift never accumulates.
        if (mLookAtShiftSaved.Active && mLookAtShiftSaved.LookAt == lookAt) {
            RestoreLookAtShiftSaved(memory);
        }

        if (!autoResetToNormal && isOverworldStage) {
            bool solvedAnalytically = false;
            uint32_t camVt = 0U;
            uint32_t fovyDegRaw = 0U;
            float camPos[3]{};
            float camAt[3]{};
            bool geomOk = ReadU32(memory, camera, camVt) && camVt == mBuild->GameCameraVtable &&
                          ReadU32(memory, camera + kGameCameraFovyDegOffset, fovyDegRaw);
            for (uint32_t i = 0U; geomOk && i < 3U; ++i) {
                uint32_t posRaw = 0U;
                uint32_t atRaw = 0U;
                if (!ReadU32(memory, lookAt + kLookAtPosOffset + i * 4U, posRaw) ||
                    !ReadU32(memory, lookAt + kLookAtAtOffset + i * 4U, atRaw)) {
                    geomOk = false;
                    break;
                }
                camPos[i] = std::bit_cast<float>(posRaw);
                camAt[i] = std::bit_cast<float>(atRaw);
                if (!std::isfinite(camPos[i]) || !std::isfinite(camAt[i])) {
                    geomOk = false;
                    break;
                }
            }
            const float fovyDeg = std::bit_cast<float>(fovyDegRaw);
            // Allow up to +-350 u so remote Lost Woods Maze islands (FieldLight38,
            // X down to -309, Z up to +259) are solved analytically.
            constexpr float kMaxOverworldSolveCoord = 350.0F;
            if (geomOk && std::isfinite(fovyDeg) && fovyDeg >= 5.0F && fovyDeg <= 120.0F &&
                std::fabs(camAt[0]) <= kMaxOverworldSolveCoord &&
                std::fabs(camAt[2]) <= kMaxOverworldSolveCoord) {
                for (uint32_t i = 0U; i < 3U; ++i) {
                    origCamPos[i] = camPos[i];
                    origCamAt[i] = camAt[i];
                }
                haveLookAtCoords = true;
                const float vx = camAt[0] - camPos[0];
                const float vy = camAt[1] - camPos[1];
                const float vz = camAt[2] - camPos[2];
                const float dist = std::sqrt(vx * vx + vy * vy + vz * vz);
                const bool pitchOk =
                    dist > 1.0F && vy < -0.5F && (!isTitleOverworld || (vy / dist) <= -0.35F);
                if (pitchOk) {
                    const float fx = vx / dist;
                    const float fy = vy / dist;
                    const float fz = vz / dist;
                    // Standard top-down overworld gameplay always looks North (-Z)
                    // and downward (native pitch ~-62 deg). Sideways/rotated wall-merge
                    // or event cameras must never be clamped to the top-down ground box.
                    const bool isTopDownNorthUp =
                        (fy <= -0.35F) && (fz < -0.05F) && (std::fabs(fx) <= 0.35F * (-fz));
                    if (!isTopDownNorthUp) {
                        nonStandardOverworldCam = true;
                        allowRigidShift = false;
                    }
                    const float rxRaw = -fz;
                    const float rzRaw = fx;
                    const float rLen = std::hypot(rxRaw, rzRaw);
                    if (rLen > 1.0e-4F) {
                        const float rx = rxRaw / rLen;
                        const float rz = rzRaw / rLen;
                        // up = cross(right, fwd) with right = (rx, 0, rz)
                        const float ux = -rz * fy;
                        const float uy = rz * fx - rx * fz;
                        const float uz = rx * fy;
                        constexpr float kDegToRad = 3.14159265358979323846F / 180.0F;
                        const float tanY0 = std::tan(fovyDeg * 0.5F * kDegToRad);
                        const auto cornerExtentsOnPlane = [&](float zoom, float aspect,
                                                              float planeY,
                                                              float& minX, float& maxX,
                                                              float& minZ, float& maxZ) noexcept {
                            minX = camAt[0];
                            maxX = camAt[0];
                            minZ = camAt[2];
                            maxZ = camAt[2];
                            const float planeDy = planeY - camPos[1];
                            if (planeDy >= -0.25F) {
                                minX = -1000.0F;
                                maxX = 1000.0F;
                                minZ = -1000.0F;
                                maxZ = 1000.0F;
                                return;
                            }
                            const float ty = tanY0 / zoom;
                            const float tx = ty * aspect;
                            constexpr float kSigns[2] = {-1.0F, 1.0F};
                            for (const float sx : kSigns) {
                                for (const float sy : kSigns) {
                                    const float dx = fx + sx * tx * rx + sy * ty * ux;
                                    const float dy = fy + sy * ty * uy;
                                    const float dz = fz + sx * tx * rz + sy * ty * uz;
                                    if (dy >= -0.05F) {
                                        minX = -1000.0F;
                                        maxX = 1000.0F;
                                        minZ = -1000.0F;
                                        maxZ = 1000.0F;
                                        return;
                                    }
                                    const float t = planeDy / dy;
                                    const float hx = camPos[0] + t * dx;
                                    const float hz = camPos[2] + t * dz;
                                    minX = std::min(minX, hx);
                                    maxX = std::max(maxX, hx);
                                    minZ = std::min(minZ, hz);
                                    maxZ = std::max(maxZ, hz);
                                }
                            }
                        };

                        const int32_t resolvedArea = ResolveOverworldAreaId(
                            overworldWorld, overworldArea, camAt[0], camAt[2]);
                        const OverworldSafeBounds zone = ComputeOverworldAreaBoundsById(
                            overworldWorld, resolvedArea, camAt[0], camAt[2]);

                        // Read ALBW's native GameCamera transition interpolator
                        // (+0x10C remaining frames, +0x110 total frames, +0xD4
                        // destination targetAt) so cross-border glides match
                        // Normal view distance's exact timing and velocity curve
                        // with zero stalls or snaps.
                        // Note: an idle GameCamera leaves rem == -1 alongside a
                        // stale non-zero total (e.g. 30). Only enter
                        // UsingNativeTimer when rem >= 0 (actively counting down);
                        // rem == -1 is only accepted as the final completion tick
                        // of an already-running native timer.
                        int32_t nativePanRemAfter = -1;
                        int32_t nativePanTotal = 0;
                        bool nativePanTimerRunning = false;
                        bool nativePanTimerFinishing = false;
                        float nativeTargetAt[3]{};
                        bool nativeTargetAtOk = false;
                        {
                            uint32_t remRaw = 0U;
                            uint32_t totRaw = 0U;
                            if (ReadU32(memory, camera + kGameCameraInterpRemainingOffset, remRaw) &&
                                ReadU32(memory, camera + kGameCameraInterpTotalOffset, totRaw)) {
                                nativePanRemAfter = static_cast<int32_t>(remRaw);
                                nativePanTotal = static_cast<int32_t>(totRaw);
                                nativePanTimerRunning =
                                    (nativePanTotal > 0 && nativePanTotal <= 180 &&
                                     nativePanRemAfter >= 0 && nativePanRemAfter < nativePanTotal);
                                nativePanTimerFinishing =
                                    (nativePanTotal > 0 && nativePanTotal <= 180 &&
                                     nativePanRemAfter == -1);
                            }
                            uint32_t tx = 0U;
                            uint32_t ty = 0U;
                            uint32_t tz = 0U;
                            if (ReadU32(memory, camera + kGameCameraTargetAtOffset + 0U, tx) &&
                                ReadU32(memory, camera + kGameCameraTargetAtOffset + 4U, ty) &&
                                ReadU32(memory, camera + kGameCameraTargetAtOffset + 8U, tz)) {
                                nativeTargetAt[0] = std::bit_cast<float>(tx);
                                nativeTargetAt[1] = std::bit_cast<float>(ty);
                                nativeTargetAt[2] = std::bit_cast<float>(tz);
                                nativeTargetAtOk =
                                    std::isfinite(nativeTargetAt[0]) &&
                                    std::isfinite(nativeTargetAt[1]) &&
                                    std::isfinite(nativeTargetAt[2]) &&
                                    std::fabs(nativeTargetAt[0]) <= kMaxOverworldSolveCoord &&
                                    std::fabs(nativeTargetAt[2]) <= kMaxOverworldSolveCoord;
                            }
                        }

                        // Detect instantaneous scripted camera cuts (e.g. cutscene
                        // shot switching across actors/areas) so we never start a
                        // walking border pan or bleed the prior shot's edge shift
                        // into the new camera cut.
                        constexpr float kHardCamCutThreshold = 6.0F;
                        const bool hardCamCut =
                            mHasLastOrigCamAt &&
                            (std::hypot(camAt[0] - mLastOrigCamAtX, camAt[2] - mLastOrigCamAtZ) >
                             kHardCamCutThreshold);
                        if (hardCamCut) {
                            mBorderPan.Active = false;
                            mNativePan.Active = false;
                            mZoomTransition = {};
                            mLastSteadyCam = {};
                            mZoomReturnDepth = 0U;
                            mSpanShrinking = false;
                            mHasPrevNativeSpan = false;
                            mHasPrevFinalCamAt = false;
                            mEdgeShiftBlending = false;
                            mWasWallMergeActive = false;
                            mHasSmoothInteriorGroundY = false;
                        }

                        const bool cutsceneEventActive = IsCutsceneOrEventActive(memory);

                        // Detect adjacent walking border crossings and start a
                        // C0/C1-continuous cross-border glide driven directly by
                        // ALBW's native GameCamera pan state.
                        mWasTitleOverworld = false;
                        if (allowRigidShift && mHasLastFinalCamAt && !hardCamCut &&
                            !cutsceneEventActive &&
                            mActiveOverworldWorld == overworldWorld &&
                            mActiveOverworldArea >= 0 &&
                            mActiveOverworldArea != resolvedArea &&
                            !mCameraZoomSnapNextGameplay) {
                            const OverworldSafeBounds prevZone = ComputeOverworldAreaBoundsById(
                                overworldWorld, mActiveOverworldArea, camAt[0], camAt[2]);
                            constexpr float kSeamEps = 1.5F;
                            constexpr float kMinPerpOverlap = 16.0F;
                            constexpr float kMaxCamFromSeam = 28.0F;
                            const float overlapZ = std::min(prevZone.MaxZ, zone.MaxZ) -
                                                   std::max(prevZone.MinZ, zone.MinZ);
                            const float overlapX = std::min(prevZone.MaxX, zone.MaxX) -
                                                   std::max(prevZone.MinX, zone.MinX);
                            const bool adjacentCrossing =
                                (overlapZ >= kMinPerpOverlap &&
                                 std::fabs(prevZone.MaxX - zone.MinX) <= kSeamEps &&
                                 std::fabs(camAt[0] - zone.MinX) <= kMaxCamFromSeam) ||
                                (overlapZ >= kMinPerpOverlap &&
                                 std::fabs(zone.MaxX - prevZone.MinX) <= kSeamEps &&
                                 std::fabs(camAt[0] - zone.MaxX) <= kMaxCamFromSeam) ||
                                (overlapX >= kMinPerpOverlap &&
                                 std::fabs(prevZone.MaxZ - zone.MinZ) <= kSeamEps &&
                                 std::fabs(camAt[2] - zone.MinZ) <= kMaxCamFromSeam) ||
                                (overlapX >= kMinPerpOverlap &&
                                 std::fabs(zone.MaxZ - prevZone.MinZ) <= kSeamEps &&
                                 std::fabs(camAt[2] - zone.MaxZ) <= kMaxCamFromSeam);

                            if (adjacentCrossing) {
                                mNativePan.Active = false;
                                mZoomTransition = {};
                                mSteadyCam = {};
                                mLastSteadyCam = {};
                                mZoomReturnDepth = 0U;
                                mSpanShrinking = false;
                                mBorderPan.Active = true;
                                mBorderPan.World = overworldWorld;
                                mBorderPan.PrevArea = mActiveOverworldArea;
                                mBorderPan.CurArea = resolvedArea;
                                mBorderPan.UsingNativeTimer =
                                    nativePanTimerRunning && nativePanTotal >= 4 &&
                                    nativeTargetAtOk;
                                mBorderPan.NativeTotal =
                                    mBorderPan.UsingNativeTimer ? nativePanTotal : 0;
                                mBorderPan.LastRemAfter =
                                    mBorderPan.UsingNativeTimer ? nativePanRemAfter : -1;
                                mBorderPan.SawSettleHalfStep = false;
                                mBorderPan.HasNativeTarget =
                                    mBorderPan.UsingNativeTimer && nativeTargetAtOk;
                                mBorderPan.NativeTargetX =
                                    mBorderPan.HasNativeTarget ? nativeTargetAt[0] : 0.0F;
                                mBorderPan.NativeTargetZ =
                                    mBorderPan.HasNativeTarget ? nativeTargetAt[2] : 0.0F;
                                mBorderPan.MaxU = 0.0F;
                                mBorderPan.StartFinalX = mLastFinalCamAtX;
                                mBorderPan.StartFinalZ = mLastFinalCamAtZ;
                                mBorderPan.StartDistScale = mSmoothDistScale;
                                mBorderPan.CurFinalX = mLastFinalCamAtX;
                                mBorderPan.CurFinalZ = mLastFinalCamAtZ;
                                mBorderPan.FramesElapsed = 0U;
                                mCrossingDelaySuppressFrames = 20U;
                            } else {
                                mBorderPan.Active = false;
                            }
                        } else if (mActiveOverworldWorld != overworldWorld || !allowRigidShift) {
                            mBorderPan.Active = false;
                            mNativePan.Active = false;
                            mZoomTransition = {};
                            if (mActiveOverworldWorld != overworldWorld) {
                                mSteadyCam = {};
                                mLastSteadyCam = {};
                                mZoomReturnDepth = 0U;
                                mSpanShrinking = false;
                                mHasPrevNativeSpan = false;
                            }
                        } else if (mActiveOverworldArea != resolvedArea) {
                            mNativePan.Active = false;
                            mZoomTransition = {};
                            mSteadyCam = {};
                            mLastSteadyCam = {};
                            mZoomReturnDepth = 0U;
                            mSpanShrinking = false;
                        }
                        mActiveOverworldWorld = overworldWorld;
                        mActiveOverworldArea = resolvedArea;

                        elevatedZoneActive = zone.HasSecondaryPlane;
                        const bool useHardBounds = zone.HardBounds || isTitleOverworld;
                        float boundMinX = zone.MinX;
                        float boundMaxX = zone.MaxX;
                        float boundMinZ = zone.MinZ;
                        float boundMaxZ = zone.MaxZ;
                        if (!useHardBounds) {
                            float vMinX = 0.0F;
                            float vMaxX = 0.0F;
                            float vMinZ = 0.0F;
                            float vMaxZ = 0.0F;
                            cornerExtentsOnPlane(1.0F, 5.0F / 3.0F, camAt[1], vMinX, vMaxX, vMinZ, vMaxZ);
                            boundMinX = std::min(zone.MinX, vMinX);
                            boundMaxX = std::max(zone.MaxX, vMaxX);
                            boundMinZ = std::min(zone.MinZ, vMinZ);
                            boundMaxZ = std::max(zone.MaxZ, vMaxZ);
                        }
                        const bool checkSecondary =
                            zone.HasSecondaryPlane && camAt[1] > (zone.SecondaryY + 1.0F);
                        const float curAspect = mWidescreenFrustumEnabled ? (16.0F / 9.0F) : (5.0F / 3.0F);

                        // Read Link's current Y height so interior-seam frustum
                        // bounds cover the true ground plane below camAt[1]
                        // (preventing upper-corner perspective blue wedges on
                        // terraces like Graveyard East or roads like Kakariko
                        // South / Cucco Ranch North).
                        float playerY = camAt[1];
                        bool havePlayerY = false;
                        if (playerCtxOk) {
                            uint32_t pyBits = 0U;
                            if (ReadU32(memory, playerCtx.PlayerData + kPlayerDataPositionOffset + 4U, pyBits)) {
                                const float py = std::bit_cast<float>(pyBits);
                                if (std::isfinite(py) && std::fabs(py) <= kMaxOverworldSolveCoord) {
                                    playerY = py;
                                    havePlayerY = true;
                                }
                            }
                        }
                        // Normally playerY <= camAt[1] gives the true ground
                        // plane under Link. When Link stands on an upper cliff
                        // while a cutscene camera pans down into a lower basin
                        // (e.g. FieldLight_A25 Gulley cutscene: playerY=3.0
                        // while the northern clearing is at Y=0.0), playerY >
                        // camAt[1] must smoothly drop below camAt[1] instead of
                        // clamping up to camAt[1]. Track downward immediately so
                        // descending pans never lag above lower ground and leak
                        // top-edge sky-blue slivers.
                        float rawGroundY = camAt[1] - 1.0F;
                        if (havePlayerY) {
                            if (playerY <= camAt[1]) {
                                rawGroundY = playerY;
                            } else {
                                const float aboveFrac =
                                    std::clamp((playerY - camAt[1]) / 0.65F, 0.0F, 1.0F);
                                rawGroundY = camAt[1] - 0.65F * aboveFrac;
                            }
                        }
                        const float targetGroundY =
                            std::clamp(rawGroundY, camAt[1] - 1.8F, camAt[1]);
                        if (!mHasSmoothInteriorGroundY || mCameraZoomSnapNextGameplay ||
                            !mHasLastFinalCamAt) {
                            mSmoothInteriorGroundY = targetGroundY;
                            mHasSmoothInteriorGroundY = true;
                        } else if (targetGroundY < mSmoothInteriorGroundY) {
                            mSmoothInteriorGroundY = targetGroundY;
                        } else {
                            mSmoothInteriorGroundY +=
                                (targetGroundY - mSmoothInteriorGroundY) * 0.12F;
                        }
                        const float interiorYLow = mSmoothInteriorGroundY - 0.18F;
                        const float interiorYHigh = camAt[1] + 0.15F;

                        // Unified per-side footprint (identical for BOTH rigid
                        // clamping and Stage-2 void fallback so clamping inside a
                        // fitting region NEVER triggers spurious zoom pumping).
                        // MainFld.bch ground/road meshes end at the exact 32-unit
                        // grid seam (zero outward skirt pad!), so stopping the
                        // frustum right at the grid seam both prevents blue voids
                        // and triggers region transitions right at the screen edge
                        // (matching Normal view distance). True elevated drop-offs
                        // (Death Mountain / isolated stages) keep the Y-2.5m hull
                        // and 0.75u inset; regular flat/cliff-walled world outer
                        // perimeters use exact per-area bounds + gentle soft
                        // clamping (up to 32% of half-frustum) so they hold steady
                        // view distance without 2x over-zooming or cliff bouncing
                        // while still keeping Link comfortably framed.
                        constexpr float kLowerGroundDepth = 2.5F;
                        constexpr float kInteriorSkirtPad = 0.0F;
                        constexpr float kOuterPerimeterInset = 0.75F;
                        constexpr float kOuterSoftClampFracX = 0.34F;
                        constexpr float kOuterSoftClampFracZ = 0.15F;
                        const bool isIsolatedStage =
                            (overworldWorld == 0 &&
                             (resolvedArea == 33 || resolvedArea == 37 || resolvedArea == 38));
                        const bool hardOuterDropoff = isIsolatedStage || elevatedZoneActive;
                        const bool worldOuterW = !hardOuterDropoff && (boundMinX <= -126.0F);
                        const bool worldOuterE = !hardOuterDropoff && (boundMaxX >= 126.0F);
                        const bool worldOuterN = !hardOuterDropoff && (boundMinZ <= -122.0F);
                        const bool worldOuterS = !hardOuterDropoff && (boundMaxZ >= 125.0F);
                        const bool outerW = hardOuterDropoff || worldOuterW;
                        const bool outerE = hardOuterDropoff || worldOuterE;
                        const bool outerN = hardOuterDropoff || worldOuterN;
                        const bool outerS = hardOuterDropoff || worldOuterS;
                        const float effMinX =
                            ((boundMaxX - boundMinX) > 4.0F)
                                ? (hardOuterDropoff ? (boundMinX + kOuterPerimeterInset)
                                                    : (boundMinX - kInteriorSkirtPad))
                                : boundMinX;
                        const float effMaxX =
                            ((boundMaxX - boundMinX) > 4.0F)
                                ? (hardOuterDropoff ? (boundMaxX - kOuterPerimeterInset)
                                                    : (boundMaxX + kInteriorSkirtPad))
                                : boundMaxX;
                        const float effMinZ =
                            ((boundMaxZ - boundMinZ) > 4.0F)
                                ? (hardOuterDropoff ? (boundMinZ + kOuterPerimeterInset)
                                                    : (boundMinZ - kInteriorSkirtPad))
                                : boundMinZ;
                        const float effMaxZ =
                            ((boundMaxZ - boundMinZ) > 4.0F)
                                ? (hardOuterDropoff ? (boundMaxZ - kOuterPerimeterInset)
                                                    : (boundMaxZ + kInteriorSkirtPad))
                                : boundMaxZ;
                        const float boxSpanX = std::max(0.0F, effMaxX - effMinX);
                        const float boxSpanZ = std::max(0.0F, effMaxZ - effMinZ);

                        // Translation-invariant frustum offsets relative to camAt,
                        // taking the full ground-to-head vertical envelope
                        // [interiorYLow, interiorYHigh] (plus -2.5u hull on true
                        // elevated drop-offs) so perspective slant never exposes
                        // blue voids.
                        const auto frustumOffsets = [&](float z,
                                                        float& offL, float& offR,
                                                        float& offN, float& offS) noexcept {
                            float lx0 = 0.0F, hx0 = 0.0F, lz0 = 0.0F, hz0 = 0.0F;
                            float lxLow = 0.0F, hxLow = 0.0F, lzLow = 0.0F, hzLow = 0.0F;
                            float lxHigh = 0.0F, hxHigh = 0.0F, lzHigh = 0.0F, hzHigh = 0.0F;
                            cornerExtentsOnPlane(z, curAspect, camAt[1], lx0, hx0, lz0, hz0);
                            cornerExtentsOnPlane(z, curAspect, interiorYLow, lxLow, hxLow, lzLow, hzLow);
                            cornerExtentsOnPlane(z, curAspect, interiorYHigh, lxHigh, hxHigh, lzHigh, hzHigh);
                            float minX = std::min({lx0, lxLow, lxHigh});
                            float maxX = std::max({hx0, hxLow, hxHigh});
                            float minZ = std::min({lz0, lzLow, lzHigh});
                            float maxZ = std::max({hz0, hzLow, hzHigh});
                            if (hardOuterDropoff) {
                                float lxOut = 0.0F, hxOut = 0.0F, lzOut = 0.0F, hzOut = 0.0F;
                                cornerExtentsOnPlane(z, curAspect, camAt[1] - kLowerGroundDepth,
                                                     lxOut, hxOut, lzOut, hzOut);
                                minX = std::min(minX, lxOut);
                                maxX = std::max(maxX, hxOut);
                                minZ = std::min(minZ, lzOut);
                                maxZ = std::max(maxZ, hzOut);
                            }
                            offL = camAt[0] - minX;
                            offR = maxX - camAt[0];
                            offN = camAt[2] - minZ;
                            offS = maxZ - camAt[2];
                        };

                        // Compute exact clamped camera center for any point (ptX, ptZ) at zoom `z`.
                        // - Interior region borders (!outer*): full rigid clamp so interior
                        //   seams hold constant view distance right up to the screen edge.
                        // - Regular world outer perimeters (worldOuter*): soft clamp up to
                        //   kOuterSoftClampFrac of the half-frustum (keeping Link >= 34% from
                        //   screen edge so outer cliffs stay fully visible without 2x over-zoom
                        //   or stepped-cliff bounce).
                        // - Hard drop-offs (Death Mountain / isolated stages): unclamped so
                        //   Stage-2 zoom keeps Link centred and drop-off voids off-screen.
                        const auto clampAxis = [&](float pt, float offLo, float offHi,
                                                   float effMin, float effMax, float boxSpan,
                                                   bool isOuterLo, bool isOuterHi,
                                                   bool isWorldOuterLo, bool isWorldOuterHi,
                                                   float softClampFrac) noexcept -> float {
                            if (!isOuterLo && !isOuterHi) {
                                if ((offLo + offHi) <= boxSpan) {
                                    return std::clamp(pt, effMin + offLo, effMax - offHi);
                                }
                                return 0.5F * ((effMin + effMax) + (offLo - offHi));
                            }
                            float loBound = pt;
                            if (!isOuterLo) {
                                loBound = effMin + offLo;
                            } else if (isWorldOuterLo) {
                                loBound = std::min(effMin + offLo, pt + softClampFrac * offLo);
                            }
                            float hiBound = pt;
                            if (!isOuterHi) {
                                hiBound = effMax - offHi;
                            } else if (isWorldOuterHi) {
                                hiBound = std::max(effMax - offHi, pt - softClampFrac * offHi);
                            }
                            if (loBound <= hiBound) {
                                return std::clamp(pt, loBound, hiBound);
                            }
                            if (!isOuterLo) {
                                return loBound;
                            }
                            if (!isOuterHi) {
                                return hiBound;
                            }
                            return 0.5F * (loBound + hiBound);
                        };
                        const auto clampPointWithOffsets = [&](float ptX, float ptZ,
                                                               float offL, float offR,
                                                               float offN, float offS,
                                                               float& outClampedX,
                                                               float& outClampedZ) noexcept {
                            float clampedX = clampAxis(ptX, offL, offR, effMinX, effMaxX, boxSpanX,
                                                       outerW, outerE, worldOuterW, worldOuterE,
                                                       kOuterSoftClampFracX);
                            float clampedZ = clampAxis(ptZ, offN, offS, effMinZ, effMaxZ, boxSpanZ,
                                                       outerN, outerS, worldOuterN, worldOuterS,
                                                       kOuterSoftClampFracZ);
                            if (zone.HasExcludeRect) {
                                const float elx = clampedX - offL;
                                const float ehx = clampedX + offR;
                                const float elz = clampedZ - offN;
                                const float ehz = clampedZ + offS;
                                if (ehx > zone.ExclMinX && elx < zone.ExclMaxX &&
                                    ehz > zone.ExclMinZ && elz < zone.ExclMaxZ) {
                                    const float dzOut = zone.ExclMaxZ - elz;
                                    float dxOut = 0.0F;
                                    if (ptX < zone.ExclMinX) {
                                        dxOut = zone.ExclMinX - ehx;
                                    } else if (ptX >= zone.ExclMaxX) {
                                        dxOut = zone.ExclMaxX - elx;
                                    }
                                    if (dxOut != 0.0F && std::fabs(dxOut) < std::fabs(dzOut) &&
                                        (elx + dxOut >= effMinX) && (ehx + dxOut <= effMaxX)) {
                                        clampedX += dxOut;
                                    } else {
                                        clampedZ += dzOut;
                                    }
                                }
                            }
                            outClampedX = clampedX;
                            outClampedZ = clampedZ;
                        };
                        const auto clampPointToZone = [&](float ptX, float ptZ, float z,
                                                          float& outClampedX, float& outClampedZ) noexcept {
                            float offL = 0.0F;
                            float offR = 0.0F;
                            float offN = 0.0F;
                            float offS = 0.0F;
                            frustumOffsets(z, offL, offR, offN, offS);
                            clampPointWithOffsets(ptX, ptZ, offL, offR, offN, offS,
                                                  outClampedX, outClampedZ);
                        };

                        // Compute exact clamped rigid shift (sx, sz) for zoom `z`.
                        const auto computeClampedShift = [&](float z, float& outSx, float& outSz) noexcept {
                            if (!allowRigidShift) {
                                outSx = 0.0F;
                                outSz = 0.0F;
                                return;
                            }
                            float cx = camAt[0];
                            float cz = camAt[2];
                            clampPointToZone(camAt[0], camAt[2], z, cx, cz);
                            outSx = cx - camAt[0];
                            outSz = cz - camAt[2];
                        };

                        // Stage 2 check: returns true ONLY when rigid clamping at
                        // zoom `z` STILL exposes unloaded void (narrow 32-wide
                        // tiles at Far/Very Far, outer perimeter drop-offs, or
                        // Death Mountain VR secondary plane).
                        const auto exceedsAtClamped = [&](float z) noexcept -> bool {
                            float offL = 0.0F;
                            float offR = 0.0F;
                            float offN = 0.0F;
                            float offS = 0.0F;
                            frustumOffsets(z, offL, offR, offN, offS);
                            float sx = 0.0F;
                            float sz = 0.0F;
                            computeClampedShift(z, sx, sz);
                            const float lx = camAt[0] - offL + sx;
                            const float hx = camAt[0] + offR + sx;
                            const float lz = camAt[2] - offN + sz;
                            const float hz = camAt[2] + offS + sz;
                            constexpr float kFitTol = 0.02F;
                            if (lx < effMinX - kFitTol || hx > effMaxX + kFitTol ||
                                lz < effMinZ - kFitTol || hz > effMaxZ + kFitTol) {
                                return true;
                            }
                            if (zone.HasExcludeRect &&
                                hx > zone.ExclMinX && lx < zone.ExclMaxX &&
                                hz > zone.ExclMinZ && lz < zone.ExclMaxZ) {
                                return true;
                            }
                            if (checkSecondary) {
                                float slx = 0.0F;
                                float shx = 0.0F;
                                float slz = 0.0F;
                                float shz = 0.0F;
                                cornerExtentsOnPlane(z, curAspect, zone.SecondaryY, slx, shx, slz, shz);
                                slx += sx;
                                shx += sx;
                                slz += sz;
                                shz += sz;
                                if (slx < zone.SecMinX || shx > zone.SecMaxX ||
                                    slz < zone.SecMinZ || shz > zone.SecMaxZ) {
                                    return true;
                                }
                            }
                            return false;
                        };

                        // Only solve zoom when rigid clamping physically cannot
                        // contain the frustum inside solid geometry. During
                        // wall-merge or sideways cameras, rigid shift stays 0
                        // and analytical tightening caps at native 3DS 5:3
                        // framing (edgeMinZoom) so outer cliff corners never
                        // leak void without over-zooming or pushing the wall
                        // off-screen.
                        const float edgeMaxZoom =
                            (allowRigidShift && hardOuterDropoff) ? std::max(edgeMinZoom, kEdgeMaxSolveZoom)
                                                                  : edgeMinZoom;
                        if (safeZoom < edgeMaxZoom && exceedsAtClamped(safeZoom)) {
                            float lo = safeZoom;
                            float hi = edgeMaxZoom;
                            for (int iter = 0; iter < 12; ++iter) {
                                const float mid = 0.5F * (lo + hi);
                                if (exceedsAtClamped(mid)) {
                                    lo = mid;
                                } else {
                                    hi = mid;
                                }
                            }
                            safeZoom = hi;
                        }

                        if (nonStandardOverworldCam) {
                            mWasWallMergeActive = true;
                            mEdgeShiftBlending = false;
                            mBorderPan.Active = false;
                            mNativePan.Active = false;
                            mZoomTransition = {};
                            mLastSteadyCam = {};
                            mZoomReturnDepth = 0U;
                            mSpanShrinking = false;
                            mHasPrevNativeSpan = false;
                            mHasPrevFinalCamAt = false;
                        } else if (mWasWallMergeActive) {
                            mWasWallMergeActive = false;
                            mEdgeShiftBlending = true;
                        }

                        // Pure native camera frustum span on the camAt[1] plane at
                        // zoom = 1.0x: sensitive to distance, pitch, and fovyDeg zooms
                        // while 100% invariant to terrain/playerY changes (so pure
                        // translation cutscene pans like FieldLight_A25 Gulley see
                        // exact 0.000 delta).
                        float planeMinX = 0.0F;
                        float planeMaxX = 0.0F;
                        float planeMinZ = 0.0F;
                        float planeMaxZ = 0.0F;
                        cornerExtentsOnPlane(1.0F, curAspect, camAt[1],
                                             planeMinX, planeMaxX, planeMinZ, planeMaxZ);
                        const float nativeSpan =
                            0.5F * (std::max(0.0F, planeMaxX - planeMinX) +
                                    std::max(0.0F, planeMaxZ - planeMinZ));
                        const float nativeSpanDelta =
                            mHasPrevNativeSpan ? (nativeSpan - mPrevNativeSpan) : 0.0F;

                        // Compute the rendered zoom for this frame (smooth when
                        // transitioning between a 64x64 and 32x32 tile; 100%
                        // constant inside any fitting region) so our rigid clamp
                        // matches the exact rendered FOV on every single frame.
                        const float targetDistScalePreview = 1.0F / safeZoom;
                        float frameZoom = safeZoom;
                        if (!mCameraZoomSnapNextGameplay && mSmoothDistScale > 0.1F) {
                            const float diff = targetDistScalePreview - mSmoothDistScale;
                            float nextScale = mSmoothDistScale;
                            bool zoomClampedForNative = false;
                            if (!(elevatedZoneActive && std::fabs(diff) < 0.012F)) {
                                const float alpha =
                                    elevatedZoneActive
                                        ? ((diff < 0.0F) ? 0.24F : kCameraZoomSmoothOutAlpha)
                                        : ((diff < 0.0F) ? kCameraZoomSmoothInAlpha : kCameraZoomSmoothOutAlpha);
                                nextScale += diff * alpha;
                                if (std::fabs(targetDistScalePreview - nextScale) < kCameraZoomSnapEpsilon) {
                                    nextScale = targetDistScalePreview;
                                }
                            }
                            // While ALBW zooms IN (shrinking native frustum), never let
                            // Stage-2 zoom relaxation expand the rendered frustum faster
                            // than the native zoom-in (prevents initial wrong-way drift).
                            if (allowRigidShift && !elevatedZoneActive &&
                                nativeSpanDelta < -0.02F && nextScale > mSmoothDistScale &&
                                nativeSpan > 1.0e-3F) {
                                const float maxRelax =
                                    mSmoothDistScale *
                                    (1.0F + 0.40F * (mPrevNativeSpan / nativeSpan - 1.0F));
                                if (nextScale > maxRelax) {
                                    nextScale = maxRelax;
                                    zoomClampedForNative = true;
                                }
                            }
                            // While ALBW zooms OUT into a narrow tile's Stage-2 width
                            // limit (e.g. FieldLight_A26 at Very Far), never let
                            // mSmoothDistScale lag above targetDistScalePreview (prevents
                            // temporary void overshoot and hard clamp-center slams).
                            if (allowRigidShift && !elevatedZoneActive &&
                                nativeSpanDelta > 0.02F && nextScale > targetDistScalePreview) {
                                nextScale = targetDistScalePreview;
                                zoomClampedForNative = true;
                            }
                            if (zoomClampedForNative) {
                                directDistScaleApply = true;
                                appliedDistScale = nextScale;
                            }
                            frameZoom = 1.0F / nextScale;
                        }

                        float clampedSx = 0.0F;
                        float clampedSz = 0.0F;
                        computeClampedShift(frameZoom, clampedSx, clampedSz);
                        float curClampedX = camAt[0] + clampedSx;
                        float curClampedZ = camAt[2] + clampedSz;

                        // Guard against a scripted cutscene camera pan (e.g.
                        // FieldLight_A25 Gulley or FieldLight_A20 Blacksmith
                        // triggers sitting 0.5-1.0u inside a region seam)
                        // preempting an in-flight overworld border pan: abort
                        // mBorderPan BEFORE computing appliedFinalAt so we never
                        // fall through with u=1.0 and teleport 1 frame to the
                        // cutscene's distant nativeTargetAt.
                        bool borderPanPreempted = false;
                        if (allowRigidShift && mBorderPan.Active &&
                            mBorderPan.World == overworldWorld &&
                            mBorderPan.CurArea == resolvedArea) {
                            if (cutsceneEventActive) {
                                borderPanPreempted = true;
                            } else if (mBorderPan.UsingNativeTimer) {
                                const bool sameNativePan =
                                    (mBorderPan.NativeTotal > 0 &&
                                     nativePanTotal == mBorderPan.NativeTotal);
                                const bool settleHalfStep =
                                    (!sameNativePan && nativePanTotal == 1 &&
                                     nativePanRemAfter == 0);
                                const bool settleFinish =
                                    (!sameNativePan && mBorderPan.SawSettleHalfStep &&
                                     nativePanTotal == 1 && nativePanRemAfter == -1);
                                const bool timerRestarted =
                                    (sameNativePan && mBorderPan.LastRemAfter >= 0 &&
                                     nativePanRemAfter > mBorderPan.LastRemAfter);
                                constexpr float kMaxBorderTargetJump = 4.0F;
                                const bool targetJumped =
                                    mBorderPan.HasNativeTarget && nativeTargetAtOk &&
                                    (std::hypot(nativeTargetAt[0] - mBorderPan.NativeTargetX,
                                                nativeTargetAt[2] - mBorderPan.NativeTargetZ) >
                                     kMaxBorderTargetJump);
                                if ((!sameNativePan && !settleHalfStep && !settleFinish) ||
                                    timerRestarted || targetJumped) {
                                    borderPanPreempted = true;
                                }
                            }
                        }
                        if (borderPanPreempted) {
                            mBorderPan.Active = false;
                            if (!hardCamCut && mHasLastFinalCamAt) {
                                mSmoothEdgeShiftX = mLastFinalCamAtX - camAt[0];
                                mSmoothEdgeShiftZ = mLastFinalCamAtZ - camAt[2];
                                mEdgeShiftBlending = true;
                            }
                        }

                        if (allowRigidShift && mBorderPan.Active &&
                            mBorderPan.World == overworldWorld &&
                            mBorderPan.CurArea == resolvedArea) {
                            if (!mBorderPan.UsingNativeTimer && mBorderPan.FramesElapsed <= 4U &&
                                nativePanTimerRunning && nativePanTotal >= 4 &&
                                nativeTargetAtOk) {
                                mBorderPan.UsingNativeTimer = true;
                                mBorderPan.NativeTotal = nativePanTotal;
                                mBorderPan.LastRemAfter = nativePanRemAfter;
                                mBorderPan.SawSettleHalfStep = false;
                                mBorderPan.HasNativeTarget = true;
                                mBorderPan.NativeTargetX = nativeTargetAt[0];
                                mBorderPan.NativeTargetZ = nativeTargetAt[2];
                                mBorderPan.MaxU = 0.0F;
                                mBorderPan.StartFinalX = mBorderPan.CurFinalX;
                                mBorderPan.StartFinalZ = mBorderPan.CurFinalZ;
                                mBorderPan.StartDistScale = mSmoothDistScale;
                            }
                            ++mBorderPan.FramesElapsed;
                            if (mBorderPan.UsingNativeTimer) {
                                const bool sameNativePan =
                                    (mBorderPan.NativeTotal > 0 &&
                                     nativePanTotal == mBorderPan.NativeTotal);
                                const bool settleHalfStep =
                                    (!sameNativePan && nativePanTotal == 1 &&
                                     nativePanRemAfter == 0);
                                const bool settleFinish =
                                    (!sameNativePan && mBorderPan.SawSettleHalfStep &&
                                     nativePanTotal == 1 && nativePanRemAfter == -1);
                                float u = 1.0F;
                                if (sameNativePan &&
                                    (nativePanTimerRunning || nativePanTimerFinishing)) {
                                    const int32_t remBefore = nativePanRemAfter + 1;
                                    u = std::clamp(
                                        1.0F - static_cast<float>(remBefore) /
                                                   static_cast<float>(nativePanTotal),
                                        0.0F, 1.0F);
                                    mBorderPan.LastRemAfter = nativePanRemAfter;
                                } else if (settleHalfStep) {
                                    // ALBW finishes its 34-frame overworld border pan with a
                                    // 1-frame settle timer (rem=0/1) that halves the final
                                    // step into targetAt. Advance monotonically instead of
                                    // letting remBefore/1 reset u back to 0.0.
                                    u = 0.5F * (mBorderPan.MaxU + 1.0F);
                                    mBorderPan.SawSettleHalfStep = true;
                                } else if (settleFinish) {
                                    u = 1.0F;
                                }
                                if (nativeTargetAtOk) {
                                    mBorderPan.HasNativeTarget = true;
                                    mBorderPan.NativeTargetX = nativeTargetAt[0];
                                    mBorderPan.NativeTargetZ = nativeTargetAt[2];
                                }
                                u = std::max(u, mBorderPan.MaxU);
                                mBorderPan.MaxU = u;
                                const float endDistScale = 1.0F / safeZoom;
                                const float panDistScale =
                                    mBorderPan.StartDistScale +
                                    (endDistScale - mBorderPan.StartDistScale) * u;
                                directDistScaleApply = true;
                                appliedDistScale = panDistScale;
                                float endX = curClampedX;
                                float endZ = curClampedZ;
                                if (nativeTargetAtOk) {
                                    clampPointToZone(nativeTargetAt[0], nativeTargetAt[2],
                                                     safeZoom, endX, endZ);
                                }
                                appliedFinalAtX =
                                    mBorderPan.StartFinalX + (endX - mBorderPan.StartFinalX) * u;
                                appliedFinalAtZ =
                                    mBorderPan.StartFinalZ + (endZ - mBorderPan.StartFinalZ) * u;
                                mBorderPan.CurFinalX = appliedFinalAtX;
                                mBorderPan.CurFinalZ = appliedFinalAtZ;
                                if (u >= 0.999F ||
                                    (!sameNativePan && !settleHalfStep) ||
                                    (!nativePanTimerRunning && !nativePanTimerFinishing) ||
                                    nativePanRemAfter < 0 ||
                                    mBorderPan.FramesElapsed >= 180U) {
                                    mBorderPan.Active = false;
                                    if (std::hypot(appliedFinalAtX - curClampedX,
                                                   appliedFinalAtZ - curClampedZ) > 0.03F) {
                                        mSmoothEdgeShiftX = appliedFinalAtX - camAt[0];
                                        mSmoothEdgeShiftZ = appliedFinalAtZ - camAt[2];
                                        mEdgeShiftBlending = true;
                                    }
                                }
                            } else {
                                // Smooth Normal-style border pan with C0/C1 ease-in ramp:
                                // hold exact StartFinal on Frame 1 (0.000u jump), ramp in
                                // smoothly over 5 frames, then glide at alpha=0.14 (~0.45s
                                // total, matching ALBW's native Normal border transition)
                                // while tracking Link live across the seam.
                                constexpr float kNativeExpPanAlpha = 0.14F;
                                if (mBorderPan.FramesElapsed > 1U) {
                                    const float ramp = std::min(
                                        1.0F,
                                        static_cast<float>(mBorderPan.FramesElapsed - 1U) / 5.0F);
                                    const float stepAlpha = kNativeExpPanAlpha * ramp;
                                    mBorderPan.CurFinalX +=
                                        (curClampedX - mBorderPan.CurFinalX) * stepAlpha;
                                    mBorderPan.CurFinalZ +=
                                        (curClampedZ - mBorderPan.CurFinalZ) * stepAlpha;
                                    if (std::hypot(curClampedX - mBorderPan.CurFinalX,
                                                   curClampedZ - mBorderPan.CurFinalZ) < 0.02F ||
                                        mBorderPan.FramesElapsed >= kBorderPanMaxFrames) {
                                        mBorderPan.CurFinalX = curClampedX;
                                        mBorderPan.CurFinalZ = curClampedZ;
                                        mBorderPan.Active = false;
                                    }
                                }
                                appliedFinalAtX = mBorderPan.CurFinalX;
                                appliedFinalAtZ = mBorderPan.CurFinalZ;
                            }
                            targetShiftX = appliedFinalAtX - camAt[0];
                            targetShiftZ = appliedFinalAtZ - camAt[2];
                            haveAppliedFinalAt = true;
                            directShiftApply = true;
                            regionGlideActive = true;
                        } else {
                            mBorderPan.Active = false;
                            const auto steadyCamMatches = [&](const OverworldSteadyCamState& sc) noexcept -> bool {
                                return sc.Valid &&
                                       sc.World == overworldWorld &&
                                       sc.Area == resolvedArea &&
                                       std::fabs(sc.TargetZoom - mActiveTargetZoom) < 1.0e-3F &&
                                       sc.Widescreen == mWidescreenFrustumEnabled;
                            };
                            const bool steadyCamMatchesArea = steadyCamMatches(mSteadyCam);
                            // Push the exact pre-zoom steady framing onto a small return
                            // stack whenever a zoom-in begins (including nested cutscene
                            // zooms like Link's House A26 outer Gulley cutscene -> Weather
                            // Vane dialogue close-up), so the nested zoom-out targets the
                            // intermediate cutscene framing instead of stale full-gameplay
                            // mSteadyCam (preventing East whip + 1-frame snap back).
                            if (allowRigidShift && !hardCamCut && !elevatedZoneActive &&
                                !mSpanShrinking && steadyCamMatches(mLastSteadyCam) &&
                                (nativeSpan < mLastSteadyCam.NativeSpan - 0.15F) &&
                                (nativeSpanDelta < -0.004F)) {
                                OverworldSteadyCamState toPush = mLastSteadyCam;
                                if (steadyCamMatchesArea &&
                                    std::fabs(toPush.NativeSpan - mSteadyCam.NativeSpan) < 0.25F) {
                                    toPush = mSteadyCam;
                                }
                                const bool duplicateTop =
                                    (mZoomReturnDepth > 0U &&
                                     steadyCamMatches(mZoomReturnStack[mZoomReturnDepth - 1U]) &&
                                     std::fabs(mZoomReturnStack[mZoomReturnDepth - 1U].NativeSpan -
                                               toPush.NativeSpan) <= 0.35F);
                                if (!duplicateTop) {
                                    if (mZoomReturnDepth >= kMaxZoomReturnDepth) {
                                        for (size_t i = 1U; i < kMaxZoomReturnDepth; ++i) {
                                            mZoomReturnStack[i - 1U] = mZoomReturnStack[i];
                                        }
                                        mZoomReturnDepth = kMaxZoomReturnDepth - 1U;
                                    }
                                    mZoomReturnStack[mZoomReturnDepth++] = toPush;
                                }
                                mSpanShrinking = true;
                            }
                            const auto resolveZoomReturnCam =
                                [&](float startSpan) noexcept -> const OverworldSteadyCamState* {
                                for (size_t i = mZoomReturnDepth; i > 0U; --i) {
                                    const OverworldSteadyCamState& cand = mZoomReturnStack[i - 1U];
                                    if (steadyCamMatches(cand) && cand.NativeSpan > startSpan + 0.5F) {
                                        return &cand;
                                    }
                                }
                                // Only fall back to full-gameplay mSteadyCam when no cutscene
                                // event is active; inside an active cutscene without a matching
                                // pushed pre-zoom frame, mSteadyCam may hold stale gameplay
                                // clamping (e.g. A26 32-wide center X=16.0).
                                if (!cutsceneEventActive && steadyCamMatchesArea &&
                                    mSteadyCam.NativeSpan > startSpan + 0.5F) {
                                    return &mSteadyCam;
                                }
                                return nullptr;
                            };
                            // Smooth path-space remapping for same-area scripted/cutscene
                            // camera pans and dialogue/cutscene zooms (e.g. FieldLight_A25
                            // Gulley entry & return, FieldLight_A20 Blacksmith, and
                            // FieldLight_A26 Weather Vane dialogue zoom-in / zoom-out):
                            //   - Pure translation pans keep exact XZ-projected progress
                            //     between clamped endpoints (zero wall stall, zero void).
                            //   - Simultaneous camPos/camAt/fovyDeg zooms track timer +
                            //     native frustum zoom progress smoothly across zone-border
                            //     clamp entry/exit with zero reversal, stall, or snap.
                            bool remappedNativePan = false;
                            if (allowRigidShift && !hardCamCut && !zone.HasExcludeRect &&
                                !elevatedZoneActive && !mCameraZoomSnapNextGameplay) {
                                if (mNativePan.Active) {
                                    const bool sameNativeTotal =
                                        (mNativePan.NativeTotal > 0 &&
                                         nativePanTotal == mNativePan.NativeTotal);
                                    const bool settleHalfStep =
                                        (!sameNativeTotal && nativePanTotal == 1 &&
                                         nativePanRemAfter == 0);
                                    const bool settleFinish =
                                        (!sameNativeTotal && mNativePan.SawSettleHalfStep &&
                                         nativePanTotal == 1 && nativePanRemAfter == -1);
                                    const bool samePan =
                                        (mNativePan.World == overworldWorld &&
                                         mNativePan.Area == resolvedArea &&
                                         nativeTargetAtOk &&
                                         ((sameNativeTotal &&
                                           (nativePanTimerRunning || nativePanTimerFinishing) &&
                                           nativePanRemAfter <= mNativePan.LastRemAfter) ||
                                          settleHalfStep || settleFinish));
                                    if (!samePan) {
                                        mNativePan.Active = false;
                                        if (mHasLastFinalCamAt &&
                                            std::hypot(mLastFinalCamAtX - curClampedX,
                                                       mLastFinalCamAtZ - curClampedZ) > 0.05F) {
                                            mSmoothEdgeShiftX = mLastFinalCamAtX - camAt[0];
                                            mSmoothEdgeShiftZ = mLastFinalCamAtZ - camAt[2];
                                            mEdgeShiftBlending = true;
                                        }
                                    }
                                }
                                if (!mNativePan.Active && nativePanTimerRunning &&
                                    ((nativePanTotal >= 12) ||
                                     (nativePanTotal >= 8 && std::fabs(nativeSpanDelta) > 0.03F)) &&
                                    nativePanRemAfter >= (nativePanTotal - 3) &&
                                    nativeTargetAtOk) {
                                    mNativePan = {};
                                    mNativePan.Active = true;
                                    mNativePan.World = overworldWorld;
                                    mNativePan.Area = resolvedArea;
                                    mNativePan.NativeTotal = nativePanTotal;
                                    mNativePan.LastRemAfter = nativePanRemAfter;
                                    mNativePan.StartRawX = camAt[0];
                                    mNativePan.StartRawZ = camAt[2];
                                    mNativePan.StartFinalX =
                                        mHasLastFinalCamAt ? mLastFinalCamAtX : curClampedX;
                                    mNativePan.StartFinalZ =
                                        mHasLastFinalCamAt ? mLastFinalCamAtZ : curClampedZ;
                                    mNativePan.StartNativeSpan =
                                        mHasPrevNativeSpan ? mPrevNativeSpan : nativeSpan;
                                    mNativePan.StartFovyDeg = fovyDeg;
                                    mNativePan.StartDistScale = mSmoothDistScale;
                                    float safeStartX = mNativePan.StartFinalX;
                                    float safeStartZ = mNativePan.StartFinalZ;
                                    clampPointToZone(mNativePan.StartFinalX, mNativePan.StartFinalZ,
                                                     frameZoom, safeStartX, safeStartZ);
                                    mNativePan.InitialSeamSlackX =
                                        mNativePan.StartFinalX - safeStartX;
                                    mNativePan.InitialSeamSlackZ =
                                        mNativePan.StartFinalZ - safeStartZ;
                                    mNativePan.IsZoomPan = (std::fabs(nativeSpanDelta) > 0.025F);
                                    mNativePan.ZoomAnchorX = mNativePan.StartFinalX;
                                    mNativePan.ZoomAnchorZ = mNativePan.StartFinalZ;
                                    mNativePan.ZoomAnchorDistScale = mSmoothDistScale;
                                    mZoomTransition = {};
                                    mEdgeShiftBlending = false;
                                }
                                if (mNativePan.Active) {
                                    const bool sameNativeTotal =
                                        (mNativePan.NativeTotal > 0 &&
                                         nativePanTotal == mNativePan.NativeTotal);
                                    const bool settleHalfStep =
                                        (!sameNativeTotal && nativePanTotal == 1 &&
                                         nativePanRemAfter == 0);
                                    const bool settleFinish =
                                        (!sameNativeTotal && mNativePan.SawSettleHalfStep &&
                                         nativePanTotal == 1 && nativePanRemAfter == -1);
                                    const bool panCompleting =
                                        settleFinish ||
                                        (sameNativeTotal &&
                                         (nativePanTimerFinishing || nativePanRemAfter < 0));
                                    const OverworldSteadyCamState* const panReturnCam =
                                        mNativePan.SteadyDestRejected
                                            ? nullptr
                                            : resolveZoomReturnCam(mNativePan.StartNativeSpan);
                                    const bool expectZoomOut = (panReturnCam != nullptr);
                                    const float spanZoomThresh = expectZoomOut ? 0.004F : 0.08F;
                                    const float fovyZoomThresh = expectZoomOut ? 0.005F : 0.08F;
                                    if (!mNativePan.IsZoomPan &&
                                        (std::fabs(nativeSpan - mNativePan.StartNativeSpan) > spanZoomThresh ||
                                         std::fabs(fovyDeg - mNativePan.StartFovyDeg) > fovyZoomThresh ||
                                         std::fabs(nativeSpanDelta) > 0.025F)) {
                                        mNativePan.IsZoomPan = true;
                                    }

                                    if (mNativePan.IsZoomPan) {
                                        const bool zoomingOut =
                                            (nativeSpan > mNativePan.StartNativeSpan + 0.004F) ||
                                            (expectZoomOut && fovyDeg > mNativePan.StartFovyDeg + 0.005F);
                                        const bool zoomingIn =
                                            !zoomingOut &&
                                            ((nativeSpan < mNativePan.StartNativeSpan - 0.004F) ||
                                             (fovyDeg < mNativePan.StartFovyDeg - 0.005F));
                                        float pTimer = 1.0F;
                                        if (panCompleting) {
                                            pTimer = 1.0F;
                                        } else if (settleHalfStep) {
                                            mNativePan.SawSettleHalfStep = true;
                                            pTimer = 0.5F * (mNativePan.MaxP + 1.0F);
                                        } else {
                                            const int32_t remBefore = nativePanRemAfter + 1;
                                            const float uLin = std::clamp(
                                                1.0F - static_cast<float>(remBefore) /
                                                           static_cast<float>(mNativePan.NativeTotal),
                                                0.0F, 1.0F);
                                            pTimer = uLin * uLin * (3.0F - 2.0F * uLin);
                                        }
                                        bool hasSteadyDest = zoomingOut && (panReturnCam != nullptr);
                                        float p = pTimer;
                                        if (hasSteadyDest && !panCompleting && !settleHalfStep) {
                                            const float pZoom = std::clamp(
                                                (nativeSpan - mNativePan.StartNativeSpan) /
                                                    (panReturnCam->NativeSpan - mNativePan.StartNativeSpan),
                                                0.0F, 1.0F);
                                            // Track actual frustum expansion (never let pTimer^2
                                            // overtake pZoom and whip toward an outer framing). If
                                            // nativeSpan expansion lags far below pTimer, ALBW is
                                            // zooming out to an intermediate cutscene framing rather
                                            // than panReturnCam: disarm hasSteadyDest cleanly.
                                            if (pTimer >= 0.30F && pZoom < 0.60F * pTimer) {
                                                mNativePan.SteadyDestRejected = true;
                                                hasSteadyDest = false;
                                                if (mNativePan.ZoomRemapArmed) {
                                                    mNativePan.ZoomAnchorP = (pTimer < 0.95F) ? pTimer : 0.0F;
                                                    mNativePan.ZoomAnchorX =
                                                        mHasLastFinalCamAt ? mLastFinalCamAtX
                                                                           : mNativePan.StartFinalX;
                                                    mNativePan.ZoomAnchorZ =
                                                        mHasLastFinalCamAt ? mLastFinalCamAtZ
                                                                           : mNativePan.StartFinalZ;
                                                    mNativePan.ZoomAnchorDistScale = mSmoothDistScale;
                                                }
                                                p = pTimer;
                                            } else {
                                                p = pZoom;
                                            }
                                        } else if (hasSteadyDest && panCompleting) {
                                            const float finalPZoom = std::clamp(
                                                (nativeSpan - mNativePan.StartNativeSpan) /
                                                    (panReturnCam->NativeSpan - mNativePan.StartNativeSpan),
                                                0.0F, 1.0F);
                                            if (finalPZoom < 0.82F) {
                                                mNativePan.SteadyDestRejected = true;
                                                hasSteadyDest = false;
                                            }
                                        }
                                        p = std::max(p, mNativePan.MaxP);
                                        mNativePan.MaxP = p;

                                        const bool startClamped =
                                            std::hypot(mNativePan.StartFinalX - mNativePan.StartRawX,
                                                       mNativePan.StartFinalZ - mNativePan.StartRawZ) >
                                            0.05F;
                                        float destX = nativeTargetAt[0];
                                        float destZ = nativeTargetAt[2];
                                        if (zoomingIn) {
                                            if (startClamped) {
                                                // Starting on a clamp wall (e.g. A26 Weather Vane):
                                                // target raw destination so the camera leaves the
                                                // receding wall immediately with zero kink/reversal.
                                                destX = nativeTargetAt[0];
                                                destZ = nativeTargetAt[2];
                                            } else {
                                                // Starting unclamped and approaching a clamp wall
                                                // (e.g. A17 pan-left zoom-in): pace against the
                                                // live frameZoom-clamped destination so deceleration
                                                // into the moving wall stays strictly smooth.
                                                clampPointToZone(nativeTargetAt[0], nativeTargetAt[2],
                                                                 frameZoom, destX, destZ);
                                            }
                                        } else if (hasSteadyDest) {
                                            // Target the verified return framing from frame 0 and
                                            // couple Stage-2 zoom smoothly across the zoom-out.
                                            const float endScale = 1.0F / panReturnCam->SafeZoom;
                                            float panScale = 0.0F;
                                            if (mNativePan.ZoomRemapArmed) {
                                                const float fracScale =
                                                    (p >= 0.999F)
                                                        ? 1.0F
                                                        : std::clamp(
                                                              (p - mNativePan.ZoomAnchorP) /
                                                                  std::max(1.0e-4F,
                                                                           1.0F - mNativePan.ZoomAnchorP),
                                                              0.0F, 1.0F);
                                                panScale =
                                                    mNativePan.ZoomAnchorDistScale +
                                                    (endScale - mNativePan.ZoomAnchorDistScale) * fracScale;
                                            } else {
                                                panScale =
                                                    mNativePan.StartDistScale +
                                                    (endScale - mNativePan.StartDistScale) * p;
                                            }
                                            panScale = std::min(panScale, targetDistScalePreview);
                                            directDistScaleApply = true;
                                            appliedDistScale = panScale;
                                            frameZoom = 1.0F / panScale;
                                            computeClampedShift(frameZoom, clampedSx, clampedSz);
                                            curClampedX = camAt[0] + clampedSx;
                                            curClampedZ = camAt[2] + clampedSz;

                                            float curOffL = 0.0F;
                                            float curOffR = 0.0F;
                                            float curOffN = 0.0F;
                                            float curOffS = 0.0F;
                                            frustumOffsets(frameZoom, curOffL, curOffR, curOffN, curOffS);
                                            clampPointWithOffsets(
                                                nativeTargetAt[0], nativeTargetAt[2],
                                                std::max(curOffL, panReturnCam->OffL),
                                                std::max(curOffR, panReturnCam->OffR),
                                                std::max(curOffN, panReturnCam->OffN),
                                                std::max(curOffS, panReturnCam->OffS),
                                                destX, destZ);
                                        } else {
                                            clampPointToZone(nativeTargetAt[0], nativeTargetAt[2],
                                                             frameZoom, destX, destZ);
                                        }

                                        const bool destClamped =
                                            std::hypot(destX - nativeTargetAt[0],
                                                       destZ - nativeTargetAt[2]) > 0.05F;
                                        if (startClamped || destClamped || mNativePan.ZoomRemapArmed) {
                                            if (!mNativePan.ZoomRemapArmed) {
                                                mNativePan.ZoomRemapArmed = true;
                                                mNativePan.ZoomAnchorP = (p < 0.95F) ? p : 0.0F;
                                                mNativePan.ZoomAnchorX =
                                                    mHasLastFinalCamAt ? mLastFinalCamAtX
                                                                       : mNativePan.StartFinalX;
                                                mNativePan.ZoomAnchorZ =
                                                    mHasLastFinalCamAt ? mLastFinalCamAtZ
                                                                       : mNativePan.StartFinalZ;
                                                mNativePan.ZoomAnchorDistScale = mSmoothDistScale;
                                            }
                                            const float frac =
                                                (p >= 0.999F)
                                                    ? 1.0F
                                                    : std::clamp(
                                                          (p - mNativePan.ZoomAnchorP) /
                                                              std::max(1.0e-4F,
                                                                       1.0F - mNativePan.ZoomAnchorP),
                                                          0.0F, 1.0F);
                                            float rx = mNativePan.ZoomAnchorX +
                                                       (destX - mNativePan.ZoomAnchorX) * frac;
                                            float rz = mNativePan.ZoomAnchorZ +
                                                       (destZ - mNativePan.ZoomAnchorZ) * frac;
                                            clampPointToZone(rx, rz, frameZoom, rx, rz);
                                            appliedFinalAtX = rx;
                                            appliedFinalAtZ = rz;
                                            targetShiftX = rx - camAt[0];
                                            targetShiftZ = rz - camAt[2];
                                            haveAppliedFinalAt = true;
                                            directShiftApply = true;
                                            mEdgeShiftBlending = false;
                                            remappedNativePan = true;
                                        }
                                    } else {
                                        float endClampedX = nativeTargetAt[0];
                                        float endClampedZ = nativeTargetAt[2];
                                        clampPointToZone(nativeTargetAt[0], nativeTargetAt[2],
                                                         frameZoom, endClampedX, endClampedZ);
                                        const bool startClamped =
                                            std::hypot(mNativePan.StartFinalX - mNativePan.StartRawX,
                                                       mNativePan.StartFinalZ - mNativePan.StartRawZ) >
                                            0.05F;
                                        const bool endClamped =
                                            std::hypot(endClampedX - nativeTargetAt[0],
                                                       endClampedZ - nativeTargetAt[2]) > 0.05F;
                                        const float vx = nativeTargetAt[0] - mNativePan.StartRawX;
                                        const float vz = nativeTargetAt[2] - mNativePan.StartRawZ;
                                        const float lenSq = vx * vx + vz * vz;
                                        if ((startClamped || endClamped) &&
                                            lenSq >= 4.0F && lenSq <= 45.0F * 45.0F) {
                                            float p = 1.0F;
                                            if (panCompleting) {
                                                p = 1.0F;
                                            } else if (settleHalfStep) {
                                                mNativePan.SawSettleHalfStep = true;
                                                p = 0.5F * (mNativePan.MaxP + 1.0F);
                                            } else {
                                                p = std::clamp(
                                                    ((camAt[0] - mNativePan.StartRawX) * vx +
                                                     (camAt[2] - mNativePan.StartRawZ) * vz) /
                                                        lenSq,
                                                    0.0F, 1.0F);
                                            }
                                            p = std::max(p, mNativePan.MaxP);
                                            mNativePan.MaxP = p;
                                            float rx = mNativePan.StartFinalX +
                                                       (endClampedX - mNativePan.StartFinalX) * p;
                                            float rz = mNativePan.StartFinalZ +
                                                       (endClampedZ - mNativePan.StartFinalZ) * p;
                                            float safeRx = rx;
                                            float safeRz = rz;
                                            clampPointToZone(rx, rz, frameZoom, safeRx, safeRz);
                                            const float seamSlackX =
                                                (1.0F - p) * mNativePan.InitialSeamSlackX;
                                            const float seamSlackZ =
                                                (1.0F - p) * mNativePan.InitialSeamSlackZ;
                                            if (seamSlackX > 1e-4F && rx > safeRx) {
                                                rx = std::min(rx, safeRx + seamSlackX);
                                            } else if (seamSlackX < -1e-4F && rx < safeRx) {
                                                rx = std::max(rx, safeRx + seamSlackX);
                                            } else {
                                                rx = safeRx;
                                            }
                                            if (seamSlackZ > 1e-4F && rz > safeRz) {
                                                rz = std::min(rz, safeRz + seamSlackZ);
                                            } else if (seamSlackZ < -1e-4F && rz < safeRz) {
                                                rz = std::max(rz, safeRz + seamSlackZ);
                                            } else {
                                                rz = safeRz;
                                            }
                                            appliedFinalAtX = rx;
                                            appliedFinalAtZ = rz;
                                            targetShiftX = rx - camAt[0];
                                            targetShiftZ = rz - camAt[2];
                                            haveAppliedFinalAt = true;
                                            directShiftApply = true;
                                            mEdgeShiftBlending = false;
                                            remappedNativePan = true;
                                        }
                                    }
                                    if (sameNativeTotal) {
                                        mNativePan.LastRemAfter = nativePanRemAfter;
                                    }
                                    if (panCompleting || mNativePan.MaxP >= 0.999F) {
                                        mNativePan.Active = false;
                                        if (remappedNativePan &&
                                            std::hypot(appliedFinalAtX - curClampedX,
                                                       appliedFinalAtZ - curClampedZ) > 0.03F) {
                                            mSmoothEdgeShiftX = appliedFinalAtX - camAt[0];
                                            mSmoothEdgeShiftZ = appliedFinalAtZ - camAt[2];
                                            mEdgeShiftBlending = true;
                                        }
                                    }
                                }
                            } else {
                                mNativePan.Active = false;
                            }

                            // Timerless scripted zoom smoothing (handles overworld dialogue/
                            // event zooms that animate camPos/camAt/fovyDeg without using
                            // GameCamera's +0x10C/+0x110 interpolator timer).
                            bool remappedZoomTransition = false;
                            if (!remappedNativePan && allowRigidShift && !hardCamCut &&
                                !zone.HasExcludeRect && !elevatedZoneActive &&
                                !mCameraZoomSnapNextGameplay && mHasLastFinalCamAt &&
                                mHasPrevNativeSpan) {
                                if (mZoomTransition.Active &&
                                    (mZoomTransition.World != overworldWorld ||
                                     mZoomTransition.Area != resolvedArea ||
                                     (mZoomTransition.IsZoomOut &&
                                      !steadyCamMatches(mZoomTransition.DestCam)))) {
                                    mZoomTransition = {};
                                }
                                const OverworldSteadyCamState* const zReturnCam =
                                    resolveZoomReturnCam(mPrevNativeSpan);
                                const bool expectZoomOut = (zReturnCam != nullptr);
                                const bool zoomingOutNow =
                                    (nativeSpanDelta > (expectZoomOut ? 0.004F : 0.03F));
                                const bool zoomingInNow = (nativeSpanDelta < -0.03F);
                                if (mZoomTransition.Active &&
                                    ((mZoomTransition.IsZoomOut && zoomingInNow) ||
                                     (!mZoomTransition.IsZoomOut && zoomingOutNow))) {
                                    mZoomTransition = {};
                                }
                                if (!mZoomTransition.Active) {
                                    if (zoomingOutNow && zReturnCam != nullptr) {
                                        float steadyDestX = camAt[0];
                                        float steadyDestZ = camAt[2];
                                        clampPointWithOffsets(
                                            camAt[0], camAt[2],
                                            zReturnCam->OffL, zReturnCam->OffR,
                                            zReturnCam->OffN, zReturnCam->OffS,
                                            steadyDestX, steadyDestZ);
                                        if (std::hypot(steadyDestX - camAt[0],
                                                       steadyDestZ - camAt[2]) > 0.05F ||
                                            std::hypot(mLastFinalCamAtX - camAt[0],
                                                       mLastFinalCamAtZ - camAt[2]) > 0.05F) {
                                            mZoomTransition = {};
                                            mZoomTransition.Active = true;
                                            mZoomTransition.IsZoomOut = true;
                                            mZoomTransition.World = overworldWorld;
                                            mZoomTransition.Area = resolvedArea;
                                            mZoomTransition.StartFinalX = mLastFinalCamAtX;
                                            mZoomTransition.StartFinalZ = mLastFinalCamAtZ;
                                            mZoomTransition.StartNativeSpan = mPrevNativeSpan;
                                            mZoomTransition.StartDistScale = mSmoothDistScale;
                                            mZoomTransition.DestCam = *zReturnCam;
                                            mEdgeShiftBlending = false;
                                        }
                                    } else if (zoomingInNow &&
                                               ((mHasLastOrigCamAt &&
                                                 std::hypot(mLastFinalCamAtX - mLastOrigCamAtX,
                                                            mLastFinalCamAtZ - mLastOrigCamAtZ) > 0.05F) ||
                                                std::hypot(curClampedX - camAt[0],
                                                           curClampedZ - camAt[2]) > 0.05F)) {
                                        mZoomTransition = {};
                                        mZoomTransition.Active = true;
                                        mZoomTransition.IsZoomOut = false;
                                        mZoomTransition.World = overworldWorld;
                                        mZoomTransition.Area = resolvedArea;
                                        mZoomTransition.StartFinalX = mLastFinalCamAtX;
                                        mZoomTransition.StartFinalZ = mLastFinalCamAtZ;
                                        mZoomTransition.StartNativeSpan = mPrevNativeSpan;
                                        mZoomTransition.StartDistScale = mSmoothDistScale;
                                        // Preserve incoming world-space velocity so hitting an
                                        // interior clamp wall mid-zoom decelerates smoothly
                                        // instead of dropping velocity abruptly to zero.
                                        if (mHasPrevFinalCamAt) {
                                            mZoomTransition.VelX = mLastFinalCamAtX - mPrevFinalCamAtX;
                                            mZoomTransition.VelZ = mLastFinalCamAtZ - mPrevFinalCamAtZ;
                                        }
                                        mEdgeShiftBlending = false;
                                    }
                                }
                                if (mZoomTransition.Active) {
                                    if (mZoomTransition.IsZoomOut) {
                                        const OverworldSteadyCamState& zDest = mZoomTransition.DestCam;
                                        const float spanDenom = std::max(
                                            0.5F, zDest.NativeSpan - mZoomTransition.StartNativeSpan);
                                        float zProg = std::clamp(
                                            (nativeSpan - mZoomTransition.StartNativeSpan) / spanDenom,
                                            0.0F, 1.0F);
                                        zProg = std::max(zProg, mZoomTransition.MaxP);
                                        mZoomTransition.MaxP = zProg;

                                        const float endScale = 1.0F / zDest.SafeZoom;
                                        const float panScale = std::min(
                                            targetDistScalePreview,
                                            mZoomTransition.StartDistScale +
                                                (endScale - mZoomTransition.StartDistScale) * zProg);
                                        directDistScaleApply = true;
                                        appliedDistScale = panScale;
                                        frameZoom = 1.0F / panScale;
                                        computeClampedShift(frameZoom, clampedSx, clampedSz);
                                        curClampedX = camAt[0] + clampedSx;
                                        curClampedZ = camAt[2] + clampedSz;

                                        float curOffL = 0.0F;
                                        float curOffR = 0.0F;
                                        float curOffN = 0.0F;
                                        float curOffS = 0.0F;
                                        frustumOffsets(frameZoom, curOffL, curOffR, curOffN, curOffS);
                                        float steadyDestX = camAt[0];
                                        float steadyDestZ = camAt[2];
                                        clampPointWithOffsets(
                                            camAt[0], camAt[2],
                                            std::max(curOffL, zDest.OffL),
                                            std::max(curOffR, zDest.OffR),
                                            std::max(curOffN, zDest.OffN),
                                            std::max(curOffS, zDest.OffS),
                                            steadyDestX, steadyDestZ);

                                        float rx = mZoomTransition.StartFinalX +
                                                   (steadyDestX - mZoomTransition.StartFinalX) * zProg;
                                        float rz = mZoomTransition.StartFinalZ +
                                                   (steadyDestZ - mZoomTransition.StartFinalZ) * zProg;
                                        clampPointToZone(rx, rz, frameZoom, rx, rz);
                                        appliedFinalAtX = rx;
                                        appliedFinalAtZ = rz;
                                        targetShiftX = rx - camAt[0];
                                        targetShiftZ = rz - camAt[2];
                                        haveAppliedFinalAt = true;
                                        directShiftApply = true;
                                        mEdgeShiftBlending = false;
                                        remappedZoomTransition = true;

                                        if (std::fabs(nativeSpanDelta) < 0.003F) {
                                            ++mZoomTransition.IdleFrames;
                                        } else {
                                            mZoomTransition.IdleFrames = 0U;
                                        }
                                        if (zProg >= 0.999F || mZoomTransition.IdleFrames >= 4U) {
                                            mZoomTransition.Active = false;
                                            if (std::hypot(rx - curClampedX, rz - curClampedZ) > 0.03F) {
                                                mSmoothEdgeShiftX = rx - camAt[0];
                                                mSmoothEdgeShiftZ = rz - camAt[2];
                                                mEdgeShiftBlending = true;
                                            }
                                        }
                                    } else {
                                        // Critically-damped world-space spring toward curClamped:
                                        // eliminates clamp-wall exit velocity kinks and keeps
                                        // every frame strictly inside the safe box.
                                        constexpr float kZoomSpringOmega = 0.18F;
                                        const float accX =
                                            kZoomSpringOmega * kZoomSpringOmega *
                                                (curClampedX - mLastFinalCamAtX) -
                                            2.0F * kZoomSpringOmega * mZoomTransition.VelX;
                                        const float accZ =
                                            kZoomSpringOmega * kZoomSpringOmega *
                                                (curClampedZ - mLastFinalCamAtZ) -
                                            2.0F * kZoomSpringOmega * mZoomTransition.VelZ;
                                        mZoomTransition.VelX += accX;
                                        mZoomTransition.VelZ += accZ;
                                        float rx = mLastFinalCamAtX + mZoomTransition.VelX;
                                        float rz = mLastFinalCamAtZ + mZoomTransition.VelZ;
                                        float clampedRx = rx;
                                        float clampedRz = rz;
                                        clampPointToZone(rx, rz, frameZoom, clampedRx, clampedRz);
                                        if (std::fabs(clampedRx - rx) > 1.0e-5F) {
                                            mZoomTransition.VelX = clampedRx - mLastFinalCamAtX;
                                            rx = clampedRx;
                                        }
                                        if (std::fabs(clampedRz - rz) > 1.0e-5F) {
                                            mZoomTransition.VelZ = clampedRz - mLastFinalCamAtZ;
                                            rz = clampedRz;
                                        }
                                        appliedFinalAtX = rx;
                                        appliedFinalAtZ = rz;
                                        targetShiftX = rx - camAt[0];
                                        targetShiftZ = rz - camAt[2];
                                        haveAppliedFinalAt = true;
                                        directShiftApply = true;
                                        mEdgeShiftBlending = false;
                                        remappedZoomTransition = true;

                                        if (std::fabs(nativeSpanDelta) < 0.015F) {
                                            ++mZoomTransition.IdleFrames;
                                            if (mZoomTransition.IdleFrames >= 3U &&
                                                std::hypot(rx - curClampedX, rz - curClampedZ) < 0.02F &&
                                                std::hypot(mZoomTransition.VelX, mZoomTransition.VelZ) < 0.01F) {
                                                mZoomTransition.Active = false;
                                            }
                                        } else {
                                            mZoomTransition.IdleFrames = 0U;
                                        }
                                    }
                                }
                            } else if (!remappedNativePan) {
                                mZoomTransition = {};
                            }

                            if (!remappedNativePan && !remappedZoomTransition) {
                                targetShiftX = clampedSx;
                                targetShiftZ = clampedSz;
                                appliedFinalAtX = curClampedX;
                                appliedFinalAtZ = curClampedZ;
                                if (hardCamCut) {
                                    // On an instantaneous camera cut, snap shift cleanly
                                    // to the new shot's target (0 if non-standard) so the
                                    // old shot's shift never decays across the new cut.
                                    directShiftApply = true;
                                    mEdgeShiftBlending = false;
                                } else if (allowRigidShift) {
                                    if (mEdgeShiftBlending) {
                                        // Stay on smooth exponential blend until both edge
                                        // shift and zoom have converged to sub-pixel delta,
                                        // avoiding any fixed-frame-count hard snap!
                                        constexpr float kBlendDoneShiftEps = 0.015F;
                                        constexpr float kBlendDoneZoomEps = 0.002F;
                                        const float shiftErr =
                                            std::hypot(targetShiftX - mSmoothEdgeShiftX,
                                                       targetShiftZ - mSmoothEdgeShiftZ);
                                        const float zoomErr =
                                            std::fabs(targetDistScalePreview - mSmoothDistScale);
                                        if (shiftErr <= kBlendDoneShiftEps &&
                                            zoomErr <= kBlendDoneZoomEps) {
                                            mEdgeShiftBlending = false;
                                            directShiftApply = true;
                                        }
                                    } else {
                                        directShiftApply = true;
                                    }
                                }
                                haveAppliedFinalAt = allowRigidShift && directShiftApply;
                            }
                        }
                        // Bypass pre-step input-frame-delay sleep when approaching or
                        // crossing an interior overworld seam so region-load swaps get
                        // the full VSync refresh budget (+7..8 ms) on stock Switch clocks.
                        constexpr float kSeamDelaySuppressDist = 8.0F;
                        const bool nearInteriorSeam =
                            (!outerW && (camAt[0] - effMinX) <= kSeamDelaySuppressDist) ||
                            (!outerE && (effMaxX - camAt[0]) <= kSeamDelaySuppressDist) ||
                            (!outerN && (camAt[2] - effMinZ) <= kSeamDelaySuppressDist) ||
                            (!outerS && (effMaxZ - camAt[2]) <= kSeamDelaySuppressDist);
                        const bool preloadRecent =
                            mLastPreloadTriggerTick != 0U &&
                            mPreloadTick >= mLastPreloadTriggerTick &&
                            (mPreloadTick - mLastPreloadTriggerTick) <= 10U;
                        const bool suppressDelayNow =
                            mBorderPan.Active || mCrossingDelaySuppressFrames > 0U ||
                            preloadRecent || nearInteriorSeam;
                        if (mCrossingDelaySuppressFrames > 0U) {
                            --mCrossingDelaySuppressFrames;
                        }
                        mSuppressInputFrameDelay.store(suppressDelayNow,
                                                       std::memory_order_relaxed);
                        // Cache steady frustum snapshots for both normal gameplay
                        // (mSteadyCam) and intermediate cutscene holds (mLastSteadyCam)
                        // so nested dialogue zoom-outs know their exact pre-zoom return
                        // framing and pop reached levels cleanly.
                        if (allowRigidShift && !IsSpecialCameraState(memory, camera) &&
                            !mBorderPan.Active && !mNativePan.Active &&
                            !mZoomTransition.Active && !mEdgeShiftBlending &&
                            !nativePanTimerRunning && !elevatedZoneActive) {
                            const bool spanFlat =
                                (!mHasPrevNativeSpan || std::fabs(nativeSpanDelta) < 0.004F);
                            const bool gameplaySteady =
                                !cutsceneEventActive &&
                                (!mHasPrevNativeSpan || std::fabs(nativeSpanDelta) < 0.03F);
                            if (spanFlat || gameplaySteady) {
                                float sOffL = 0.0F;
                                float sOffR = 0.0F;
                                float sOffN = 0.0F;
                                float sOffS = 0.0F;
                                frustumOffsets(safeZoom, sOffL, sOffR, sOffN, sOffS);
                                OverworldSteadyCamState snap{};
                                snap.Valid = true;
                                snap.World = overworldWorld;
                                snap.Area = resolvedArea;
                                snap.OffL = sOffL;
                                snap.OffR = sOffR;
                                snap.OffN = sOffN;
                                snap.OffS = sOffS;
                                snap.NativeSpan = nativeSpan;
                                snap.SafeZoom = safeZoom;
                                snap.TargetZoom = mActiveTargetZoom;
                                snap.Widescreen = mWidescreenFrustumEnabled;
                                if (spanFlat) {
                                    mSpanShrinking = false;
                                    mLastSteadyCam = snap;
                                    while (mZoomReturnDepth > 0U &&
                                           (mZoomReturnStack[mZoomReturnDepth - 1U].World != overworldWorld ||
                                            mZoomReturnStack[mZoomReturnDepth - 1U].Area != resolvedArea ||
                                            std::fabs(mZoomReturnStack[mZoomReturnDepth - 1U].TargetZoom -
                                                      mActiveTargetZoom) >= 1.0e-3F ||
                                            mZoomReturnStack[mZoomReturnDepth - 1U].Widescreen !=
                                                mWidescreenFrustumEnabled ||
                                            mZoomReturnStack[mZoomReturnDepth - 1U].NativeSpan <=
                                                nativeSpan + 0.5F)) {
                                        --mZoomReturnDepth;
                                    }
                                }
                                if (gameplaySteady) {
                                    mSteadyCam = snap;
                                    if (spanFlat) {
                                        mZoomReturnDepth = 0U;
                                    }
                                }
                            }
                        }
                        mPrevNativeSpan = nativeSpan;
                        mHasPrevNativeSpan = true;
                        solvedAnalytically = true;
                    }
                }
            }
            if (!solvedAnalytically) {
                if (isTitleOverworld) {
                    // Shallow-angle intro/title flyover or non-standard camera:
                    // fall back cleanly to native widescreen title framing.
                    autoResetToNormal = true;
                } else if (!nonStandardOverworldCam && safeZoom < edgeMinZoom && playerCtxOk) {
                    uint32_t posXBits = 0U;
                    uint32_t posZBits = 0U;
                    if (ReadU32(memory, playerCtx.PlayerData + kPlayerDataPositionOffset, posXBits) &&
                        ReadU32(memory, playerCtx.PlayerData + kPlayerDataPositionOffset + 8U, posZBits)) {
                        const float posX = std::bit_cast<float>(posXBits);
                        const float posZ = std::bit_cast<float>(posZBits);
                        if (std::isfinite(posX) && std::isfinite(posZ) &&
                            std::fabs(posX) <= kMaxOverworldSolveCoord &&
                            std::fabs(posZ) <= kMaxOverworldSolveCoord) {
                            const OverworldSafeBounds zone = ComputeOverworldSafeCameraBounds(
                                overworldWorld, overworldArea, posX, posZ);
                            const float edgeDist = std::min({posX - zone.MinX, zone.MaxX - posX,
                                                             posZ - zone.MinZ, zone.MaxZ - posZ});
                            constexpr float kFallbackTaperStart = 18.0F;
                            constexpr float kFallbackTaperSpan = 10.0F;
                            if (edgeDist < kFallbackTaperStart) {
                                const float t = std::clamp((kFallbackTaperStart - edgeDist) / kFallbackTaperSpan,
                                                           0.0F, 1.0F);
                                const float w = t * t * (3.0F - 2.0F * t);
                                safeZoom += (edgeMinZoom - safeZoom) * w;
                            }
                        }
                    }
                }
            }
        }
        if (!isOverworldStage || autoResetToNormal) {
            mRegionGlideFrames = 0U;
            mBorderPan.Active = false;
            mNativePan.Active = false;
            mZoomTransition = {};
            mSteadyCam = {};
            mLastSteadyCam = {};
            mZoomReturnDepth = 0U;
            mSpanShrinking = false;
            mHasPrevNativeSpan = false;
            mPrevNativeSpan = 0.0F;
            mHasLastFinalCamAt = false;
            mHasPrevFinalCamAt = false;
            mHasLastOrigCamAt = false;
            mHasSmoothInteriorGroundY = false;
            mEdgeShiftBlending = false;
            mWasWallMergeActive = false;
            mCrossingDelaySuppressFrames = 0U;
            mSuppressInputFrameDelay.store(false, std::memory_order_relaxed);
            mActiveOverworldWorld = -1;
            mActiveOverworldArea = -1;
            if (!isTitleOverworld) {
                mWasTitleOverworld = false;
            }
        }
        if (autoResetToNormal) {
            ++mStats.CameraZoomAutoResetCalls;
        }
        const float resetDistScale =
            (inTitleOrMenu && mWidescreenFrustumEnabled) ? (1.0F / kTitleIntroWidescreenZoom) : 1.0F;
        const float targetDistScale = autoResetToNormal ? resetDistScale : (1.0F / safeZoom);

        if (inTitleOrMenu) {
            // Stay armed throughout Title / File Select so the very first
            // gameplay camera update snaps directly to the player's preset.
            mCameraZoomSnapNextGameplay = true;
        } else if (autoResetToNormal) {
            mCameraZoomSnapNextGameplay = false;
        }
        const bool snapNow =
            (!inTitleOrMenu && !autoResetToNormal && mCameraZoomSnapNextGameplay) ||
            (inTitleOrMenu && autoResetToNormal) ||
            (isTitleOverworld && !autoResetToNormal && titleRegionCutSnap);
        if (snapNow) {
            // Loading directly into gameplay from Title / File Select, or
            // entering Title / File Select / Intro: frame cleanly on frame 1
            // with zero zoom-out or edge-void flash.
            mSmoothDistScale = targetDistScale;
            mSmoothEdgeShiftX = allowRigidShift ? targetShiftX : 0.0F;
            mSmoothEdgeShiftZ = allowRigidShift ? targetShiftZ : 0.0F;
            mEdgeShiftBlending = false;
            if (!inTitleOrMenu) {
                mCameraZoomSnapNextGameplay = false;
            }
        } else {
            if (directDistScaleApply) {
                mSmoothDistScale = appliedDistScale;
            } else {
                const float diff = targetDistScale - mSmoothDistScale;
                if (elevatedZoneActive && std::fabs(diff) < 0.012F) {
                    // Deadband on elevated VR stages prevents micro-pumping over
                    // Death Mountain stairs and ledges.
                } else {
                    const float smoothAlpha =
                        elevatedZoneActive
                            ? ((diff < 0.0F) ? 0.24F : kCameraZoomSmoothOutAlpha)
                            : ((diff < 0.0F) ? kCameraZoomSmoothInAlpha : kCameraZoomSmoothOutAlpha);
                    mSmoothDistScale += diff * smoothAlpha;
                    if (std::fabs(targetDistScale - mSmoothDistScale) < kCameraZoomSnapEpsilon) {
                        mSmoothDistScale = targetDistScale;
                    }
                }
            }
            const float goalX = allowRigidShift ? targetShiftX : 0.0F;
            const float goalZ = allowRigidShift ? targetShiftZ : 0.0F;
            if (directShiftApply) {
                mSmoothEdgeShiftX = goalX;
                mSmoothEdgeShiftZ = goalZ;
            } else {
                const float shiftAlpha = !allowRigidShift
                                             ? kEdgeShiftDecayAlpha
                                             : (regionGlideActive ? kEdgeShiftGlideAlpha
                                                                  : kEdgeShiftSmoothAlpha);
                mSmoothEdgeShiftX += (goalX - mSmoothEdgeShiftX) * shiftAlpha;
                mSmoothEdgeShiftZ += (goalZ - mSmoothEdgeShiftZ) * shiftAlpha;
                if (std::fabs(goalX - mSmoothEdgeShiftX) < kEdgeShiftSnapEpsilon) {
                    mSmoothEdgeShiftX = goalX;
                }
                if (std::fabs(goalZ - mSmoothEdgeShiftZ) < kEdgeShiftSnapEpsilon) {
                    mSmoothEdgeShiftZ = goalZ;
                }
            }
        }

        if (haveLookAtCoords && !autoResetToNormal) {
            if (mHasLastFinalCamAt) {
                mPrevFinalCamAtX = mLastFinalCamAtX;
                mPrevFinalCamAtZ = mLastFinalCamAtZ;
                mHasPrevFinalCamAt = true;
            }
            mLastFinalCamAtX = haveAppliedFinalAt ? appliedFinalAtX : (origCamAt[0] + mSmoothEdgeShiftX);
            mLastFinalCamAtZ = haveAppliedFinalAt ? appliedFinalAtZ : (origCamAt[2] + mSmoothEdgeShiftZ);
            mHasLastFinalCamAt = true;
            mLastOrigCamAtX = origCamAt[0];
            mLastOrigCamAtZ = origCamAt[2];
            mHasLastOrigCamAt = true;
        }

        // Apply the exact same rigid (mSmoothEdgeShiftX, 0, mSmoothEdgeShiftZ)
        // shift to BOTH camPos and camAt so view angle, pitch, distance, and
        // safeZoom stay 100% preserved. Save original bits so Update() restores
        // them before guest logic next frame (zero feedback accumulation).
        if (!IsEdgeShiftSettledAtZero() && haveLookAtCoords && !autoResetToNormal) {
            const float shiftedPosX = origCamPos[0] + mSmoothEdgeShiftX;
            const float shiftedPosZ = origCamPos[2] + mSmoothEdgeShiftZ;
            const float shiftedAtX = origCamAt[0] + mSmoothEdgeShiftX;
            const float shiftedAtZ = origCamAt[2] + mSmoothEdgeShiftZ;
            if (std::isfinite(shiftedPosX) && std::isfinite(shiftedPosZ) &&
                std::isfinite(shiftedAtX) && std::isfinite(shiftedAtZ)) {
                const uint32_t origPosXBits = std::bit_cast<uint32_t>(origCamPos[0]);
                const uint32_t origPosZBits = std::bit_cast<uint32_t>(origCamPos[2]);
                const uint32_t origAtXBits = std::bit_cast<uint32_t>(origCamAt[0]);
                const uint32_t origAtZBits = std::bit_cast<uint32_t>(origCamAt[2]);
                const uint32_t newPosXBits = std::bit_cast<uint32_t>(shiftedPosX);
                const uint32_t newPosZBits = std::bit_cast<uint32_t>(shiftedPosZ);
                const uint32_t newAtXBits = std::bit_cast<uint32_t>(shiftedAtX);
                const uint32_t newAtZBits = std::bit_cast<uint32_t>(shiftedAtZ);
                (void)WriteU32(memory, lookAt + kLookAtPosOffset + 0U, newPosXBits);
                (void)WriteU32(memory, lookAt + kLookAtPosOffset + 8U, newPosZBits);
                (void)WriteU32(memory, lookAt + kLookAtAtOffset + 0U, newAtXBits);
                (void)WriteU32(memory, lookAt + kLookAtAtOffset + 8U, newAtZBits);
                mLookAtShiftSaved.Active = true;
                mLookAtShiftSaved.LookAt = lookAt;
                mLookAtShiftSaved.OrigPosXBits = origPosXBits;
                mLookAtShiftSaved.OrigPosZBits = origPosZBits;
                mLookAtShiftSaved.OrigAtXBits = origAtXBits;
                mLookAtShiftSaved.OrigAtZBits = origAtZBits;
                mLookAtShiftSaved.ShiftedPosXBits = newPosXBits;
                mLookAtShiftSaved.ShiftedPosZBits = newPosZBits;
                mLookAtShiftSaved.ShiftedAtXBits = newAtXBits;
                mLookAtShiftSaved.ShiftedAtZBits = newAtZBits;
            }
        }

        if (std::fabs(mSmoothDistScale - 1.0F) >= kCameraZoomSnapEpsilon) {
            if (ApplyCameraFovZoom(memory, camera, mSmoothDistScale)) {
                mCameraFovModified = true;
            } else {
                // Fallback for synthetic/unit-test cameras that do not embed a
                // live GameCamera PerspectiveProjection.
                float pos[3]{};
                float at[3]{};
                bool ok = true;
                for (uint32_t i = 0U; i < 3U; ++i) {
                    uint32_t posRaw = 0U;
                    uint32_t atRaw = 0U;
                    if (!ReadU32(memory, lookAt + kLookAtPosOffset + i * 4U, posRaw) ||
                        !ReadU32(memory, lookAt + kLookAtAtOffset + i * 4U, atRaw)) {
                        ok = false;
                        break;
                    }
                    pos[i] = std::bit_cast<float>(posRaw);
                    at[i] = std::bit_cast<float>(atRaw);
                    if (!std::isfinite(pos[i]) || !std::isfinite(at[i]) ||
                        std::fabs(pos[i]) >= kCameraZoomMaxCoordMagnitude ||
                        std::fabs(at[i]) >= kCameraZoomMaxCoordMagnitude) {
                        ok = false;
                        break;
                    }
                }
                if (ok) {
                    float newPos[3]{};
                    bool finiteOut = true;
                    for (uint32_t i = 0U; i < 3U; ++i) {
                        newPos[i] = at[i] + (pos[i] - at[i]) * mSmoothDistScale;
                        if (!std::isfinite(newPos[i])) {
                            finiteOut = false;
                            break;
                        }
                    }
                    if (finiteOut) {
                        for (uint32_t i = 0U; i < 3U; ++i) {
                            (void)WriteU32(memory, lookAt + kLookAtPosOffset + i * 4U,
                                           std::bit_cast<uint32_t>(newPos[i]));
                        }
                        ++mStats.CameraZoomAppliedCalls;
                    }
                }
            }
        } else if (mCameraFovModified) {
            // Immediately restore native projection FOV on the frame we return
            // to 1.0x (e.g. entering 2D wall-merge, Title, or selecting Normal).
            if (ApplyCameraFovZoom(memory, camera, 1.0F)) {
                mCameraFovModified = false;
            }
        }
        return branchOrig();
    }

    template <typename Memory>
    void RestoreLookAtShiftSaved(Memory& memory) noexcept {
        if (!mLookAtShiftSaved.Active) {
            return;
        }
        const uint32_t lookAt = mLookAtShiftSaved.LookAt;
        if (IsValidHeapPtr(lookAt)) {
            uint32_t curPosX = 0U;
            uint32_t curPosZ = 0U;
            uint32_t curAtX = 0U;
            uint32_t curAtZ = 0U;
            if (ReadU32(memory, lookAt + kLookAtPosOffset + 0U, curPosX) &&
                ReadU32(memory, lookAt + kLookAtPosOffset + 8U, curPosZ) &&
                ReadU32(memory, lookAt + kLookAtAtOffset + 0U, curAtX) &&
                ReadU32(memory, lookAt + kLookAtAtOffset + 8U, curAtZ) &&
                curPosX == mLookAtShiftSaved.ShiftedPosXBits &&
                curPosZ == mLookAtShiftSaved.ShiftedPosZBits &&
                curAtX == mLookAtShiftSaved.ShiftedAtXBits &&
                curAtZ == mLookAtShiftSaved.ShiftedAtZBits) {
                (void)WriteU32(memory, lookAt + kLookAtPosOffset + 0U, mLookAtShiftSaved.OrigPosXBits);
                (void)WriteU32(memory, lookAt + kLookAtPosOffset + 8U, mLookAtShiftSaved.OrigPosZBits);
                (void)WriteU32(memory, lookAt + kLookAtAtOffset + 0U, mLookAtShiftSaved.OrigAtXBits);
                (void)WriteU32(memory, lookAt + kLookAtAtOffset + 8U, mLookAtShiftSaved.OrigAtZBits);
            }
        }
        mLookAtShiftSaved = {};
    }

    template <typename Memory>
    void RestoreGameCameraProjection(Memory& memory) noexcept {
        if (!mGameCameraProjSaved.Active) {
            return;
        }
        const uint32_t camera = mGameCameraProjSaved.Camera;
        uint32_t camVt = 0U;
        if (mBuild != nullptr && IsValidHeapPtr(camera) &&
            ReadU32(memory, camera, camVt) && camVt == mBuild->GameCameraVtable) {
            (void)WriteU32(memory, camera + kGameCameraProjAngleOffset, mGameCameraProjSaved.AngleBits);
            (void)WriteU32(memory, camera + kGameCameraProjSinOffset, mGameCameraProjSaved.SinBits);
            (void)WriteU32(memory, camera + kGameCameraProjCosOffset, mGameCameraProjSaved.CosBits);
            (void)WriteU32(memory, camera + kGameCameraProjTanOffset, mGameCameraProjSaved.TanBits);
            (void)WriteHostU8(memory, camera + kGameCameraProjDirtyOffset, 1U);
            (void)WriteHostU8(memory, camera + kGameCameraProjDeviceDirtyOffset, 1U);
        }
        mGameCameraProjSaved = {};
    }

    template <typename Memory>
    bool ApplyCameraFovZoom(Memory& memory, uint32_t camera, float distScale) noexcept {
        uint32_t camVt = 0U;
        if (!ReadU32(memory, camera, camVt) || camVt != mBuild->GameCameraVtable) {
            return false;
        }
        uint32_t fovyDegRaw = 0U;
        if (!ReadU32(memory, camera + kGameCameraFovyDegOffset, fovyDegRaw)) {
            return false;
        }
        const float fovyDeg = std::bit_cast<float>(fovyDegRaw);
        if (!std::isfinite(fovyDeg) || fovyDeg < 5.0F || fovyDeg > 120.0F) {
            return false;
        }
        constexpr float kDegToRad = 3.14159265358979323846F / 180.0F;
        const float baseHalfRad = fovyDeg * 0.5F * kDegToRad;
        const float nativeAngle = baseHalfRad * 2.0F;
        const float nativeSin = std::sin(baseHalfRad);
        const float nativeCos = std::cos(baseHalfRad);
        const float nativeTan = std::tan(baseHalfRad);
        const float scaledTan = nativeTan * distScale;
        const float newHalfRad = std::clamp(std::atan(scaledTan), 0.04F, 1.15F);
        const float newAngle = newHalfRad * 2.0F;
        const float newSin = std::sin(newHalfRad);
        const float newCos = std::cos(newHalfRad);
        const float newTan = std::tan(newHalfRad);
        if (!std::isfinite(newAngle) || !std::isfinite(newSin) ||
            !std::isfinite(newCos) || !std::isfinite(newTan)) {
            return false;
        }
        if (std::fabs(distScale - 1.0F) >= kCameraZoomSnapEpsilon) {
            mGameCameraProjSaved.Active = true;
            mGameCameraProjSaved.Camera = camera;
            mGameCameraProjSaved.AngleBits = std::bit_cast<uint32_t>(nativeAngle);
            mGameCameraProjSaved.SinBits = std::bit_cast<uint32_t>(nativeSin);
            mGameCameraProjSaved.CosBits = std::bit_cast<uint32_t>(nativeCos);
            mGameCameraProjSaved.TanBits = std::bit_cast<uint32_t>(nativeTan);
        } else {
            mGameCameraProjSaved = {};
        }
        (void)WriteU32(memory, camera + kGameCameraProjAngleOffset, std::bit_cast<uint32_t>(newAngle));
        (void)WriteU32(memory, camera + kGameCameraProjSinOffset, std::bit_cast<uint32_t>(newSin));
        (void)WriteU32(memory, camera + kGameCameraProjCosOffset, std::bit_cast<uint32_t>(newCos));
        (void)WriteU32(memory, camera + kGameCameraProjTanOffset, std::bit_cast<uint32_t>(newTan));
        (void)WriteHostU8(memory, camera + kGameCameraProjDirtyOffset, 1U);
        (void)WriteHostU8(memory, camera + kGameCameraProjDeviceDirtyOffset, 1U);
        ++mStats.CameraZoomAppliedCalls;
        return true;
    }

    template <typename Memory>
    [[nodiscard]] bool ReadValidPlayerContext(Memory& memory, PlayerContext& out) const noexcept {
        out = {};
        uint32_t playerMgr = 0U;
        if (!ReadU32(memory, mBuild->PlayerMgrStaticPtr, playerMgr) ||
            !IsValidHeapPtr(playerMgr)) {
            return false;
        }
        uint32_t playerData = 0U;
        uint32_t playerAction = 0U;
        if (!ReadU32(memory, playerMgr + kPlayerMgrDataOffset, playerData) ||
            !IsValidHeapPtr(playerData) ||
            !ReadU32(memory, playerMgr + kPlayerMgrActionOffset, playerAction) ||
            !IsValidHeapPtr(playerAction)) {
            return false;
        }
        uint8_t hp = 0U;
        uint8_t maxHp = 0U;
        if (!ReadU8(memory, playerData + kPlayerDataHpOffset, hp) ||
            !ReadU8(memory, playerData + kPlayerDataMaxHpOffset, maxHp) ||
            maxHp < kMinValidMaxHp || maxHp > kMaxValidMaxHp) {
            return false;
        }
        out.PlayerMgr = playerMgr;
        out.PlayerData = playerData;
        out.PlayerAction = playerAction;
        out.Hp = hp;
        out.MaxHp = maxHp;
        return true;
    }

    template <typename Memory>
    uint32_t SyncInvincibleActionTable(Memory& memory, bool enable,
                                       bool& allReadable) const noexcept {
        allReadable = false;
        if (mBuild == nullptr || mBuild->ActionTableAddr == 0U) {
            return 0U;
        }
        uint32_t changed = 0U;
        uint32_t readable = 0U;
        uint32_t targetCount = 0U;
        for (uint32_t i = 0U; i < kActionTableEntryCount; ++i) {
            if (IsNativeInvulnerableAction(i)) {
                continue;
            }
            ++targetCount;
            const uint32_t flagsAddr =
                mBuild->ActionTableAddr + i * kActionTableEntryStride + kActionTableFlagsOffset;
            uint32_t flags = 0U;
            if (!ReadU32(memory, flagsAddr, flags)) {
                continue;
            }
            ++readable;
            const uint32_t desired =
                enable ? (flags | kActionFlagInvulnerable) : (flags & ~kActionFlagInvulnerable);
            if (flags != desired && WriteHostU32(memory, flagsAddr, desired)) {
                ++changed;
            }
        }
        allReadable = (readable == targetCount && targetCount > 0U);
        return changed;
    }

    template <typename Memory>
    void ApplyCheats(Memory& memory, const AlbwRuntimeConfig& config,
                     PlayerContext& ctx) noexcept {
        // Row 1: Infinite energy
        if (config.InfiniteEnergy) {
            uint32_t energyGauge = 0U;
            if (ReadU32(memory, ctx.PlayerData + kPlayerDataEnergyGaugeOffset, energyGauge) &&
                IsValidHeapPtr(energyGauge)) {
                uint8_t scrollByte = 0U;
                uint32_t curEnergyBits = 0U;
                uint32_t curDelay = 0U;
                if (ReadU8(memory, energyGauge + kEnergyGaugeHasScrollOffset, scrollByte) &&
                    ReadU32(memory, energyGauge + kEnergyGaugeValueOffset, curEnergyBits) &&
                    ReadU32(memory, energyGauge + kEnergyGaugeDelayOffset, curDelay)) {
                    const float targetEnergy =
                        (scrollByte != 0U) ? kFullEnergyScroll : kFullEnergyNormal;
                    const uint32_t targetBits = std::bit_cast<uint32_t>(targetEnergy);
                    bool wrote = false;
                    if (curEnergyBits != targetBits) {
                        wrote |= WriteHostU32(memory, energyGauge + kEnergyGaugeValueOffset,
                                              targetBits);
                    }
                    if (curDelay != 0U) {
                        wrote |= WriteHostU32(memory, energyGauge + kEnergyGaugeDelayOffset, 0U);
                    }
                    if (wrote) {
                        ++mStats.EnergyWrites;
                    }
                }
            }
        }

        // Row 2: Max Rupees
        if (config.MaxRupees) {
            uint16_t curRupees = 0U;
            if (ReadU16(memory, ctx.PlayerData + kPlayerDataRupeesOffset, curRupees) &&
                curRupees != kMaxRupeesValue) {
                if (WriteHostU16(memory, ctx.PlayerData + kPlayerDataRupeesOffset,
                                 kMaxRupeesValue)) {
                    ++mStats.RupeeWrites;
                }
            }
        }

        // Row 3: Silent, non-blinking Invincibility (ActionTable bit 0x100).
        // Sets bit 0x100 on the 80 natively-vulnerable PlayerAction table
        // entries instead of writing the Yellow Potion flag (PlayerAction+0xB0)
        // which triggers SE_PL_INVINCIBILITY beeping, PlayerModel blink, and
        // energy drain. Clears any legacy +0xB0 flag left in old savestates.
        if (config.Invincible) {
            if (!mInvincibleWasApplied || !mInvincibleTableReconciled) {
                bool allReadable = false;
                const uint32_t applied = SyncInvincibleActionTable(memory, true, allReadable);
                if (applied > 0U) {
                    ++mStats.InvincibleWrites;
                }
                uint8_t curPotionInv = 0U;
                if (ReadU8(memory, ctx.PlayerAction + kPlayerActionInvincibleOffset,
                           curPotionInv) &&
                    curPotionInv != 0U) {
                    (void)WriteHostU8(memory, ctx.PlayerAction + kPlayerActionInvincibleOffset,
                                      0U);
                }
                if (allReadable) {
                    mInvincibleTableReconciled = true;
                }
                mInvincibleWasApplied = true;
            }
            if (ctx.Hp > 0U && ctx.Hp < ctx.MaxHp) {
                if (WriteHostU8(memory, ctx.PlayerData + kPlayerDataHpOffset, ctx.MaxHp)) {
                    ctx.Hp = ctx.MaxHp;
                    ++mStats.InvincibleHpClamps;
                }
            }
        }
    }

    template <typename Memory>
    void PollCameraQuake(Memory& memory) noexcept {
        uint32_t cameraMgr = 0U;
        uint32_t gameCamera = 0U;
        uint32_t gameCameraVt = 0U;
        uint32_t cameraQuake = 0U;
        uint32_t cameraQuakeVt = 0U;
        uint8_t activeMask = 0U;
        if (!ReadU32(memory, mBuild->CameraMgrStaticPtr, cameraMgr) ||
            !IsValidHeapPtr(cameraMgr) ||
            !ReadU32(memory, cameraMgr + kCameraMgrGameCameraOffset, gameCamera) ||
            !IsValidHeapPtr(gameCamera) ||
            !ReadU32(memory, gameCamera, gameCameraVt) ||
            gameCameraVt != mBuild->GameCameraVtable ||
            !ReadU32(memory, gameCamera + kGameCameraQuakeOffset, cameraQuake) ||
            !IsValidHeapPtr(cameraQuake) ||
            !ReadU32(memory, cameraQuake, cameraQuakeVt) ||
            cameraQuakeVt != mBuild->CameraQuakeVtable ||
            !ReadU8(memory, cameraQuake + kCameraQuakeActiveMaskOffset, activeMask)) {
            mQuakeSlots = {};
            return;
        }

        for (size_t s = 0U; s < kCameraQuakeSlotCount; ++s) {
            const uint32_t slotBase =
                cameraQuake + kCameraQuakeSlotsOffset +
                static_cast<uint32_t>(s) * kCameraQuakeSlotStride;
            uint16_t totalFrames = 0U;
            uint32_t ampBits = 0U;
            uint16_t remainingFrames = 0U;
            uint16_t remainingDelay = 0U;
            const bool readOk =
                ReadU16(memory, slotBase + kQuakeSlotTotalFramesOffset, totalFrames) &&
                ReadU32(memory, slotBase + kQuakeSlotAmpOffset, ampBits) &&
                ReadU16(memory, slotBase + kQuakeSlotRemainingFramesOffset, remainingFrames) &&
                ReadU16(memory, slotBase + kQuakeSlotRemainingDelayOffset, remainingDelay);
            const float amp = readOk ? std::bit_cast<float>(ampBits) : 0.0F;
            const bool active = readOk &&
                                ((activeMask & static_cast<uint8_t>(1U << s)) != 0U) &&
                                remainingFrames > 0U &&
                                remainingDelay == 0U &&
                                std::isfinite(amp) &&
                                amp > 0.01F;
            auto& slotState = mQuakeSlots[s];
            if (!active) {
                slotState = {};
                continue;
            }

            const bool isNewStart =
                !slotState.Active || (remainingFrames > slotState.PrevRemaining);
            if (isNewStart) {
                const auto presetGain = SelectQuakePreset(amp);
                EmitRumble(presetGain.Preset, presetGain.Gain, presetGain.Gain);
                slotState.Active = true;
                slotState.PrevRemaining = remainingFrames;
                slotState.TicksSincePulse = 0U;
                continue;
            }

            ++slotState.TicksSincePulse;
            slotState.PrevRemaining = remainingFrames;
            if (slotState.TicksSincePulse >= kQuakeSustainedIntervalTicks) {
                const float ratio =
                    (totalFrames > 0U)
                        ? std::clamp(static_cast<float>(remainingFrames) /
                                         static_cast<float>(totalFrames),
                                     0.0F, 1.0F)
                        : 1.0F;
                const float scaledAmp = amp * ratio;
                if (scaledAmp > 0.01F) {
                    const auto presetGain = SelectQuakePreset(scaledAmp);
                    const float gain = std::clamp(
                        presetGain.Gain * (0.65F + 0.35F * ratio), 0.25F, presetGain.Gain);
                    EmitRumble(presetGain.Preset, gain, gain);
                }
                slotState.TicksSincePulse = 0U;
            }
        }
    }

    template <typename Memory>
    void PollPlayerRumble(Memory& memory, const AlbwRuntimeConfig& config,
                          bool hasPlayerCtx, const PlayerContext& ctx) noexcept {
        if (!hasPlayerCtx) {
            mHasPrevPlayer = false;
            mHasPrevActionId = false;
            mPrevHp = 0U;
            mPrevMaxHp = 0U;
            mPrevActionId = 0;
            mDamageCooldownTicks = 0U;
            mHeartbeatActive = false;
            mHeartbeatTick = 0U;
            return;
        }

        if (mDamageCooldownTicks > 0U) {
            --mDamageCooldownTicks;
        }

        int16_t actionId = 0;
        const bool hasActionId = ReadS16(memory, ctx.PlayerAction + kPlayerActionIdOffset, actionId);

        if (mHasPrevPlayer) {
            // HP drop -> scaled DamageHit rumble.
            if (mPrevMaxHp == ctx.MaxHp && ctx.Hp < mPrevHp && mDamageCooldownTicks == 0U) {
                const float hpLost = static_cast<float>(mPrevHp - ctx.Hp);
                const float gain = std::clamp(0.65F + 0.08F * hpLost, 0.70F, 1.0F);
                EmitRumble(StarboardCtr::HdRumblePreset::DamageHit, gain, gain);
                mDamageCooldownTicks = kDamageRumbleCooldownTicks;
            }

            // PlayerAction::ActionId transition cues.
            if (hasActionId && mHasPrevActionId && actionId != mPrevActionId) {
                if (actionId == kActionWallRecoilA || actionId == kActionWallRecoilB) {
                    EmitRumble(StarboardCtr::HdRumblePreset::WallClink, 0.72F, 0.72F);
                } else if (actionId == kActionShock || actionId == kActionBurn ||
                           actionId == kActionFreeze) {
                    EmitRumble(StarboardCtr::HdRumblePreset::BreakShatter, 0.82F, 0.82F);
                } else if (IsWallMergeActionId(actionId) && !IsWallMergeActionId(mPrevActionId)) {
                    EmitRumble(StarboardCtr::HdRumblePreset::WarpShimmer, 0.70F, 0.70F);
                }
            }
        }

        mHasPrevPlayer = true;
        mPrevHp = ctx.Hp;
        mPrevMaxHp = ctx.MaxHp;
        if (hasActionId) {
            mHasPrevActionId = true;
            mPrevActionId = actionId;
        }

        // Optional low-health heartbeat (suppressed during cutscenes/events or death).
        const bool heartbeatEligible =
            config.LowHpRumble && IsLowHealth(ctx.Hp, ctx.MaxHp) &&
            !IsCutsceneOrEventActive(memory);
        if (!heartbeatEligible) {
            mHeartbeatActive = false;
            mHeartbeatTick = 0U;
            return;
        }
        if (!mHeartbeatActive) {
            mHeartbeatActive = true;
            mHeartbeatTick = 0U;
        }
        const uint32_t phase = mHeartbeatTick % kHeartbeatPeriodTicks;
        if (phase == 0U) {
            EmitRumble(StarboardCtr::HdRumblePreset::LightTap, 0.42F, 0.36F);
        } else if (phase == kHeartbeatDubOffsetTicks) {
            EmitRumble(StarboardCtr::HdRumblePreset::LightTap, 0.28F, 0.34F);
        }
        ++mHeartbeatTick;
    }

    template <typename Memory>
    static bool ReadU8(Memory& memory, uint32_t addr, uint8_t& out) noexcept {
        if (!memory.IsMapped(addr, 1U)) return false;
        return memory.Read8(addr, &out);
    }

    template <typename Memory>
    static bool ReadU16(Memory& memory, uint32_t addr, uint16_t& out) noexcept {
        if (!memory.IsMapped(addr, 2U)) return false;
        return memory.Read16(addr, &out);
    }

    template <typename Memory>
    static bool ReadS16(Memory& memory, uint32_t addr, int16_t& out) noexcept {
        uint16_t raw = 0U;
        if (!ReadU16(memory, addr, raw)) return false;
        std::memcpy(&out, &raw, sizeof(out));
        return true;
    }

    template <typename Memory>
    static bool ReadU32(Memory& memory, uint32_t addr, uint32_t& out) noexcept {
        if (!memory.IsMapped(addr, 4U)) return false;
        return memory.Read32(addr, &out);
    }

    template <typename Memory>
    static bool ReadS32(Memory& memory, uint32_t addr, int32_t& out) noexcept {
        uint32_t raw = 0U;
        if (!ReadU32(memory, addr, raw)) return false;
        std::memcpy(&out, &raw, sizeof(out));
        return true;
    }

    template <typename Memory>
    void ClearStaleWholeModelCullOnCameraCut(Memory& memory) noexcept {
        if (mBuild == nullptr || mBuild->CullMgrStaticPtr == 0U) {
            return;
        }
        uint32_t cullMgr = 0U;
        if (!ReadU32(memory, mBuild->CullMgrStaticPtr, cullMgr) || !IsValidHeapPtr(cullMgr)) {
            return;
        }
        if (mBuild->CullMgrVtable != 0U) {
            uint32_t vtable = 0U;
            if (!ReadU32(memory, cullMgr, vtable) || vtable != mBuild->CullMgrVtable) {
                return;
            }
        }
        uint8_t curIdx = 0U;
        if (!ReadU8(memory, cullMgr + kCullMgrCurIdxOffset, curIdx) || curIdx > 1U) {
            return;
        }
        const uint32_t wholeBuf =
            cullMgr + kCullMgrWholeBufOffset + static_cast<uint32_t>(curIdx) * kCullMgrBufStride;
        int32_t rawCount = 0;
        uint32_t entriesPtr = 0U;
        if (!ReadS32(memory, wholeBuf + kCullWholeBufCountOffset, rawCount) || rawCount <= 0 ||
            !ReadU32(memory, wholeBuf + kCullWholeBufEntriesPtrOffset, entriesPtr) ||
            !IsValidHeapPtr(entriesPtr)) {
            return;
        }
        const uint32_t count =
            std::min<uint32_t>(static_cast<uint32_t>(rawCount), kCullWholeBufMaxEntries);
        bool clearedAny = false;
        for (uint32_t i = 0U; i < count; ++i) {
            const uint32_t culledAddr =
                entriesPtr + i * kCullWholeEntryStride + kCullWholeEntryCulledOffset;
            uint8_t culled = 0U;
            if (ReadU8(memory, culledAddr, culled) && culled != 0U) {
                if (WriteU8(memory, culledAddr, 0U)) {
                    clearedAny = true;
                }
            }
        }
        if (clearedAny) {
            ++mStats.CullCutClears;
        }
    }

    template <typename Memory>
    void ClearStaleAsyncCullBufferOnResume(Memory& memory) noexcept {
        if (mBuild == nullptr || mBuild->CullMgrStaticPtr == 0U) {
            return;
        }
        uint32_t cullMgr = 0U;
        if (!ReadU32(memory, mBuild->CullMgrStaticPtr, cullMgr) || !IsValidHeapPtr(cullMgr)) {
            return;
        }
        if (mBuild->CullMgrVtable != 0U) {
            uint32_t vtable = 0U;
            if (!ReadU32(memory, cullMgr, vtable) || vtable != mBuild->CullMgrVtable) {
                return;
            }
        }
        uint8_t useAsync = 1U;
        uint8_t curIdx = 0U;
        if (!ReadU8(memory, cullMgr + kCullMgrUseAsyncOffset, useAsync) || useAsync != 0U ||
            !ReadU8(memory, cullMgr + kCullMgrCurIdxOffset, curIdx) || curIdx > 1U) {
            return;
        }
        const uint32_t otherIdx = 1U - static_cast<uint32_t>(curIdx);
        uint32_t curStamp = 0U;
        uint32_t otherStamp = 0U;
        const uint32_t curSubBuf =
            cullMgr + kCullMgrSubBufOffset + static_cast<uint32_t>(curIdx) * kCullMgrBufStride;
        const uint32_t otherSubBuf =
            cullMgr + kCullMgrSubBufOffset + otherIdx * kCullMgrBufStride;
        const uint32_t otherWholeBuf =
            cullMgr + kCullMgrWholeBufOffset + otherIdx * kCullMgrBufStride;
        if (!ReadU32(memory, curSubBuf + kCullBufFrameStampOffset, curStamp) ||
            !ReadU32(memory, otherSubBuf + kCullBufFrameStampOffset, otherStamp) ||
            curStamp <= otherStamp) {
            return;
        }
        uint8_t subReady = 1U;
        uint8_t subPending = 0U;
        uint8_t wholeReady = 1U;
        uint8_t wholePending = 0U;
        if (!ReadU8(memory, otherSubBuf + kCullBufReadyOffset, subReady) ||
            !ReadU8(memory, otherSubBuf + kCullBufPendingOffset, subPending) ||
            !ReadU8(memory, otherWholeBuf + kCullBufReadyOffset, wholeReady) ||
            !ReadU8(memory, otherWholeBuf + kCullBufPendingOffset, wholePending)) {
            return;
        }
        if (subReady != 0U && subPending == 0U && wholeReady != 0U && wholePending == 0U) {
            return;
        }
        // Clear pending first, then mark ready=1 (matching CullMgr::reset) so
        // CullMgr::beginFrame overwrites buf[otherIdx] with the current frustum
        // instead of letting the resumed worker execute a stale pre-crossing job.
        bool ok = true;
        if (subPending != 0U) {
            ok = WriteU8(memory, otherSubBuf + kCullBufPendingOffset, 0U) && ok;
        }
        if (wholePending != 0U) {
            ok = WriteU8(memory, otherWholeBuf + kCullBufPendingOffset, 0U) && ok;
        }
        if (subReady == 0U) {
            ok = WriteU8(memory, otherSubBuf + kCullBufReadyOffset, 1U) && ok;
        }
        if (wholeReady == 0U) {
            ok = WriteU8(memory, otherWholeBuf + kCullBufReadyOffset, 1U) && ok;
        }
        if (ok) {
            ++mStats.CullAsyncResumeClears;
        }
    }

    template <typename Memory>
    static bool WriteU8(Memory& memory, uint32_t addr, uint8_t value) noexcept {
        if (!memory.IsMapped(addr, 1U)) return false;
        return memory.Write8(addr, value);
    }

    template <typename Memory>
    static bool WriteU32(Memory& memory, uint32_t addr, uint32_t value) noexcept {
        if (!memory.IsMapped(addr, 4U)) return false;
        return memory.Write32(addr, value);
    }

    template <typename Memory>
    static bool WriteHostU8(Memory& memory, uint32_t addr, uint8_t value) noexcept {
        if (!memory.IsMapped(addr, 1U)) return false;
        const std::array<uint8_t, 1> bytes{value};
        return memory.WriteHostBytes(addr, bytes);
    }

    template <typename Memory>
    static bool WriteHostU16(Memory& memory, uint32_t addr, uint16_t value) noexcept {
        if (!memory.IsMapped(addr, 2U)) return false;
        std::array<uint8_t, 2> bytes{};
        std::memcpy(bytes.data(), &value, sizeof(value));
        return memory.WriteHostBytes(addr, bytes);
    }

    template <typename Memory>
    static bool WriteHostU32(Memory& memory, uint32_t addr, uint32_t value) noexcept {
        if (!memory.IsMapped(addr, 4U)) return false;
        return StarboardCtr::WriteGuestU32Host(memory, addr, value);
    }

    TriggerRumbleFn mTriggerRumble = nullptr;
    RumbleEnabledFn mRumbleEnabled = nullptr;
    StarboardCtr::BuildSignatureLatch<BuildInfo> mBuildLatch{};
    const BuildInfo* mBuild = nullptr;
    Stats mStats{};

    struct LookAtShiftSavedState {
        bool Active = false;
        uint32_t LookAt = 0U;
        uint32_t OrigPosXBits = 0U;
        uint32_t OrigPosZBits = 0U;
        uint32_t OrigAtXBits = 0U;
        uint32_t OrigAtZBits = 0U;
        uint32_t ShiftedPosXBits = 0U;
        uint32_t ShiftedPosZBits = 0U;
        uint32_t ShiftedAtXBits = 0U;
        uint32_t ShiftedAtZBits = 0U;
    };

    bool mWidescreenFrustumEnabled = true;
    float mActiveTargetZoom = 1.0F;
    float mSmoothDistScale = 1.0F;
    float mSmoothEdgeShiftX = 0.0F;
    float mSmoothEdgeShiftZ = 0.0F;
    bool mCameraZoomSnapNextGameplay = true;
    bool mCameraFovModified = false;
    FrustumSavedState mFrustumSaved{};
    GameCameraProjSavedState mGameCameraProjSaved{};
    LookAtShiftSavedState mLookAtShiftSaved{};
    MenuActionStep mMenuActionStep = MenuActionStep::Idle;
    MenuActionSavedState mMenuActionSaved{};
    bool mDirectQuitToCaution = false;
    bool mDirectQuitEnteredCaution = false;
    bool mDirectQuitSawCaution = false;
    bool mDirectQuitPendingReopen = false;
    bool mNativeWorldPaused = false;
    bool mReconcilePauseAfterRestore = false;
    uint8_t mOpenWarpDeferFrames = 0U;
    uint8_t mOpenWarpRetryCount = 0U;
    uint32_t mLastDungeonResetObj = 0U;
    int8_t mLastDungeonResetSelected = 0;
    int8_t mLastDungeonResetPlayer = 0;
    uint64_t mPreloadTick = 0U;
    uint64_t mLastPreloadTriggerTick = 0U;
    std::array<PreloadSeenEntry, 4> mPreloadRecent{};
    int8_t mPreloadLastWorld = -1;
    int32_t mPreloadLastArea = -1;
    bool mHasSmoothInteriorGroundY = false;
    float mSmoothInteriorGroundY = 0.0F;
    uint32_t mCrossingDelaySuppressFrames = 0U;
    std::atomic<bool> mSuppressInputFrameDelay{false};
    struct OverworldBorderPanState {
        bool Active = false;
        int8_t World = -1;
        int32_t PrevArea = -1;
        int32_t CurArea = -1;
        bool UsingNativeTimer = false;
        int32_t NativeTotal = 0;
        int32_t LastRemAfter = -1;
        bool SawSettleHalfStep = false;
        bool HasNativeTarget = false;
        float NativeTargetX = 0.0F;
        float NativeTargetZ = 0.0F;
        float MaxU = 0.0F;
        float StartFinalX = 0.0F;
        float StartFinalZ = 0.0F;
        float StartDistScale = 1.0F;
        float CurFinalX = 0.0F;
        float CurFinalZ = 0.0F;
        uint32_t FramesElapsed = 0U;
    };

    struct OverworldNativePanState {
        bool Active = false;
        int8_t World = -1;
        int32_t Area = -1;
        int32_t NativeTotal = 0;
        int32_t LastRemAfter = -1;
        bool SawSettleHalfStep = false;
        bool IsZoomPan = false;
        bool ZoomRemapArmed = false;
        bool SteadyDestRejected = false;
        float StartRawX = 0.0F;
        float StartRawZ = 0.0F;
        float StartFinalX = 0.0F;
        float StartFinalZ = 0.0F;
        float StartNativeSpan = 0.0F;
        float StartFovyDeg = 0.0F;
        float StartDistScale = 1.0F;
        float InitialSeamSlackX = 0.0F;
        float InitialSeamSlackZ = 0.0F;
        float ZoomAnchorP = 0.0F;
        float ZoomAnchorX = 0.0F;
        float ZoomAnchorZ = 0.0F;
        float ZoomAnchorDistScale = 1.0F;
        float MaxP = 0.0F;
    };

    struct OverworldSteadyCamState {
        bool Valid = false;
        int8_t World = -1;
        int32_t Area = -1;
        float OffL = 0.0F;
        float OffR = 0.0F;
        float OffN = 0.0F;
        float OffS = 0.0F;
        float NativeSpan = 0.0F;
        float SafeZoom = 1.0F;
        float TargetZoom = 1.0F;
        bool Widescreen = false;
    };

    struct OverworldZoomTransitionState {
        bool Active = false;
        bool IsZoomOut = false;
        int8_t World = -1;
        int32_t Area = -1;
        float StartFinalX = 0.0F;
        float StartFinalZ = 0.0F;
        float StartNativeSpan = 0.0F;
        float StartDistScale = 1.0F;
        float VelX = 0.0F;
        float VelZ = 0.0F;
        float MaxP = 0.0F;
        uint32_t IdleFrames = 0U;
        OverworldSteadyCamState DestCam{};
    };

    static constexpr size_t kMaxZoomReturnDepth = 4U;

    int8_t mActiveOverworldWorld = -1;
    int32_t mActiveOverworldArea = -1;
    int8_t mPrevOverworldWorld = -1;
    int32_t mPrevOverworldArea = -1;
    uint32_t mRegionGlideFrames = 0U;
    OverworldBorderPanState mBorderPan{};
    OverworldNativePanState mNativePan{};
    OverworldZoomTransitionState mZoomTransition{};
    OverworldSteadyCamState mSteadyCam{};
    OverworldSteadyCamState mLastSteadyCam{};
    std::array<OverworldSteadyCamState, kMaxZoomReturnDepth> mZoomReturnStack{};
    size_t mZoomReturnDepth = 0U;
    bool mSpanShrinking = false;
    bool mHasPrevNativeSpan = false;
    float mPrevNativeSpan = 0.0F;
    bool mHasLastFinalCamAt = false;
    float mLastFinalCamAtX = 0.0F;
    float mLastFinalCamAtZ = 0.0F;
    bool mHasPrevFinalCamAt = false;
    float mPrevFinalCamAtX = 0.0F;
    float mPrevFinalCamAtZ = 0.0F;
    bool mHasLastOrigCamAt = false;
    float mLastOrigCamAtX = 0.0F;
    float mLastOrigCamAtZ = 0.0F;
    bool mEdgeShiftBlending = false;
    bool mWasWallMergeActive = false;
    bool mWasTitleOverworld = false;
    int8_t mTitleLastWorld = -1;
    int32_t mTitleLastArea = -1;
    bool mInvincibleWasApplied = false;
    bool mInvincibleTableReconciled = false;

    std::array<QuakeSlotState, kCameraQuakeSlotCount> mQuakeSlots{};
    bool mHasPrevPlayer = false;
    bool mHasPrevActionId = false;
    uint8_t mPrevHp = 0U;
    uint8_t mPrevMaxHp = 0U;
    int16_t mPrevActionId = 0;
public:
    [[nodiscard]] const char* CurrentStageName() const noexcept {
        thread_local AlbwStageNameSnapshot sReadBuf{};
        if (!mStageNameChannel.TryRead(sReadBuf)) {
            sReadBuf.Name[0] = '\0';
        }
        sReadBuf.Name.back() = '\0';
        return sReadBuf.Name.data();
    }

    [[nodiscard]] const char* CurrentModeMarker() const noexcept {
        switch (mPublishedMode.load(std::memory_order_relaxed)) {
            case 1U: return "title_or_files";
            case 2U: return "gameplay";
            case 3U: return "warp";
            case 4U: return "pause_menu";
            case 5U: return "full_map";
            case 6U: return "pin_menu";
            default: return "";
        }
    }

    [[nodiscard]] bool SuppressInputFrameDelay() const noexcept {
        return mSuppressInputFrameDelay.load(std::memory_order_relaxed);
    }

private:
    void PublishDiagnosticMarkers(const AlbwGuestSnapshot& snapshot,
                                  const AlbwHostMenuMirror& hostMenu) const noexcept {
        AlbwStageNameSnapshot stage{};
        if (!snapshot.PlayerValid) {
            std::snprintf(stage.Name.data(), stage.Name.size(), "TitleOrFileSelect");
        } else if (snapshot.World == 0) {
            std::snprintf(stage.Name.data(), stage.Name.size(), "FieldLight_A%d", snapshot.Area);
        } else if (snapshot.World == 1) {
            std::snprintf(stage.Name.data(), stage.Name.size(), "FieldDark_A%d", snapshot.Area);
        } else if (AlbwIsDungeon(snapshot.World)) {
            std::snprintf(stage.Name.data(), stage.Name.size(), "DungeonW%d_A%d",
                          static_cast<int>(snapshot.World), snapshot.Area);
        } else if (snapshot.World >= 0) {
            std::snprintf(stage.Name.data(), stage.Name.size(), "IndoorW%d_A%d",
                          static_cast<int>(snapshot.World), snapshot.Area);
        } else {
            std::snprintf(stage.Name.data(), stage.Name.size(), "Gameplay");
        }
        stage.Name.back() = '\0';
        if (std::strncmp(mLastPublishedStageName.data(), stage.Name.data(), stage.Name.size()) != 0) {
            mLastPublishedStageName = stage.Name;
            (void)mStageNameChannel.Publish(stage);
        }
        uint8_t mode = 2U;
        if (!snapshot.PlayerValid || snapshot.World == 8 || snapshot.World == 38) {
            mode = 1U;
        } else if (snapshot.WarpActive || snapshot.WarpTopUiActive) {
            mode = 3U;
        } else if (snapshot.PinMenuOpen) {
            mode = 6U;
        } else if (hostMenu.MenuOpen && hostMenu.MenuTab == AlbwMenuTab::Map) {
            mode = 5U;
        } else if (hostMenu.MenuOpen || snapshot.PauseMenuActive) {
            mode = 4U;
        }
        mPublishedMode.store(mode, std::memory_order_relaxed);
    }

    uint32_t mDamageCooldownTicks = 0U;
    uint32_t mFieldMapCalcOrigPc = 0U;
    uint32_t mFieldMapBaseCalcPc = 0U;
    bool mHeartbeatActive = false;
    uint32_t mHeartbeatTick = 0U;
    AlbwGuestSnapshot mGuestSnapshot = MakeDefaultAlbwGuestSnapshot();
    AlbwMenuActionRequest mPendingGuestAction{};
    AlbwSlotRequest mActiveSlotRequest{};
    mutable StarboardCtr::DoubleBufferedSnapshotChannel<AlbwStageNameSnapshot> mStageNameChannel{};
    mutable std::array<char, 48> mLastPublishedStageName{};
    mutable std::atomic<uint8_t> mPublishedMode{0U};
};

inline constexpr std::array<StarboardCtr::TitleCheatOption, 5> kAlbwCameraDistanceOptions{{
    {"Very close", std::string_view("very_close")},
    {"Close", std::string_view("close")},
    {"Normal", std::nullopt},
    {"Far", std::string_view("far")},
    {"Very far", std::string_view("very_far")},
}};


inline constexpr std::array<StarboardCtr::TitleCheatRowSpec, 3> kAlbwDisplayControlSettingRows{{
    {"camera_distance", "camera_distance", "ALBW_CAMERA_DISTANCE", "Camera distance",
     "Adjust camera zoom distance during gameplay (auto-resets in cutscenes)",
     kAlbwCameraDistanceOptions, "Camera"},
    {"low_hp_rumble", "low_hp_rumble", "ALBW_LOW_HP_RUMBLE", "Low-health heartbeat",
     "Subtle HD Rumble heartbeat pulse when health is critically low", {}, "Controls"},
    {"minimap", "minimap", "ALBW_MINIMAP", "Minimap",
     "Round minimap in the bottom-left corner during play", {}, "Display", true},
}};

inline constexpr std::array<StarboardCtr::TitleCheatRowSpec, 3> kAlbwCheatRows{{
    {"infinite_energy", "cheat_infinite_energy", "ALBW_CHEAT_INFINITE_ENERGY", "Infinite energy",
     "Keep the energy gauge permanently full", {}, "Cheats"},
    {"max_rupees", "cheat_max_rupees", "ALBW_CHEAT_MAX_RUPEES", "Max Rupees",
     "Keep your Rupee wallet full at 9,999", {}, "Cheats"},
    {"invincible", "cheat_invincible", "ALBW_CHEAT_INVINCIBLE", "Invincible",
     "Take no damage or knockback from enemies and hazards", {}, "Cheats"},
}};

[[nodiscard]] inline bool ApplyAlbwRuntimeSetting(AlbwRuntimeConfig& config,
                                                  std::string_view key,
                                                  int valueIndex) noexcept {
    if (key == "minimap") {
        config.MinimapEnabled = (valueIndex != 0);
        return true;
    }
    if (key == "camera_distance") {
        config.CameraDistanceIndex = std::clamp(valueIndex, 0, 4);
        return true;
    }
    if (key == "low_hp_rumble") {
        config.LowHpRumble = (valueIndex == 1);
        return true;
    }
    if (key == "infinite_energy") {
        config.InfiniteEnergy = (valueIndex == 1);
        return true;
    }
    if (key == "max_rupees") {
        config.MaxRupees = (valueIndex == 1);
        return true;
    }
    if (key == "invincible") {
        config.Invincible = (valueIndex == 1);
        return true;
    }
    return false;
}

namespace detail {

struct AlbwRuntimeState {
    AlbwRuntimeConfig Config{};
    AlbwRuntimeHooks Engine{};
};

inline AlbwRuntimeState& RuntimeState() noexcept {
    static AlbwRuntimeState state{};
    return state;
}

inline void DefaultTriggerAlbwRumble(StarboardCtr::HdRumblePreset preset,
                                     float leftGain, float rightGain) noexcept {
    StarboardCtr::HdRumble::TriggerPreset(preset, leftGain, rightGain, false);
}

[[nodiscard]] inline bool DefaultAlbwRumbleEnabled() noexcept {
    return StarboardCtr::HdRumble::Strength() != StarboardCtr::RumbleStrength::Off;
}

} // namespace detail

inline void OnAlbwRuntimeSettingChanged(std::string_view key, int valueIndex) noexcept {
    (void)ApplyAlbwRuntimeSetting(detail::RuntimeState().Config, key, valueIndex);
    if (key == "minimap") {
        detail::MenuShared().Menu.MinimapEnabled = detail::RuntimeState().Config.MinimapEnabled;
    }
}

[[nodiscard]] inline StarboardCtr::TitleCheatsProvider MakeAlbwCheatsProvider(
    AlbwRuntimeHooks::TriggerRumbleFn triggerRumble,
    AlbwRuntimeHooks::RumbleEnabledFn rumbleEnabled) noexcept {
    detail::RuntimeState().Engine.SetRumbleCallbacks(triggerRumble, rumbleEnabled);
    StarboardCtr::TitleCheatsProvider provider{};
    provider.Rows = kAlbwCheatRows;
    provider.OnSettingChanged = &OnAlbwRuntimeSettingChanged;
    provider.ShouldUpdate = []() noexcept -> bool {
        const auto& st = detail::RuntimeState();
        return st.Engine.ShouldUpdate(st.Config);
    };
    provider.ResetIdleState = []() noexcept {};
    provider.NoteStateRestored = []() noexcept {
        detail::RuntimeState().Engine.NoteStateRestored();
    };
    provider.Update = [](const StarboardCtr::TitleCheatMemory& memory) noexcept {
        auto& st = detail::RuntimeState();
        auto mem = memory;
        st.Engine.Update(mem, st.Config);
    };
    provider.HandlesPc = [](uint32_t pc) noexcept -> bool {
        return detail::RuntimeState().Engine.HandlesPc(pc);
    };
    provider.ExecuteHook = [](uint32_t pc, StarboardCtr::TitleCheatGuestState& state,
                              const StarboardCtr::TitleCheatMemory& memory,
                              uint32_t* nextPc) noexcept -> bool {
        auto mem = memory;
        return detail::RuntimeState().Engine.ExecuteHook(pc, state, mem, nextPc);
    };
    provider.IsCourseTimerHidden = nullptr;
    provider.CurrentStageName = []() noexcept -> const char* {
        return detail::RuntimeState().Engine.CurrentStageName();
    };
    provider.CurrentModeMarker = []() noexcept -> const char* {
        return detail::RuntimeState().Engine.CurrentModeMarker();
    };
    return provider;
}

[[nodiscard]] inline StarboardCtr::TitleCheatsProvider MakeAlbwCheatsProvider() noexcept {
    return MakeAlbwCheatsProvider(&detail::DefaultTriggerAlbwRumble,
                                  &detail::DefaultAlbwRumbleEnabled);
}

} // namespace StarboardTitle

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

#include "albw_native_menu.h"
#include "starboard_hd_rumble.h"
#include "starboard_title_hooks.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>

namespace StarboardTitle {

enum class AlbwBuildRegion : uint8_t {
    Unknown = 0,
    Europe = 1,
    NorthAmerica = 2,
    Japan = 3,
};

struct AlbwRuntimeConfig {
    bool WidescreenFrustumEnabled = true;
    bool MinimapEnabled = true;
    // 0 = Normal (1.00x), 1 = Close (1.15x), 2 = Far (0.88x), 3 = Very far (0.80x).
    int CameraDistanceIndex = 0;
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

    [[nodiscard]] static constexpr float ZoomForDistanceIndex(int index) noexcept {
        switch (index) {
        case 1:  return 1.15F; // Close
        case 2:  return 0.88F; // Far
        case 3:  return 0.80F; // Very far
        default: return 1.00F; // Normal
        }
    }

    [[nodiscard]] constexpr float TargetCameraZoom() const noexcept {
        if (CameraDistanceIndex == 0 && WidescreenFrustumEnabled) {
            return kWidescreenNormalCameraZoom;
        }
        return ZoomForDistanceIndex(CameraDistanceIndex);
    }
};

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

    // 16:9 widescreen frustum widening factors:
    //   horiz: (16/9)/(5/3) = 1.0667 + clean edge-canopy safety margin -> 1.22x
    //   vert:  1.04x normal, 1.10x when camera is zoomed out
    //   far:   1.06x normal, 1.14x when camera is zoomed out
    static constexpr float kFrustumHorizFactor = 1.22F;
    static constexpr float kFrustumVertFactorNormal = 1.04F;
    static constexpr float kFrustumVertFactorZoomedOut = 1.10F;
    static constexpr float kFrustumFarFactorNormal = 1.06F;
    static constexpr float kFrustumFarFactorZoomedOut = 1.14F;

    // RenderCameraStereo / RenderCameraMgr frustum field offsets.
    // Note: RenderCamMgr+0x2C04 holds a VRAM PICA command buffer pointer and must never be modified.
    static constexpr uint32_t kCamProjRM10Offset = 0x580U;
    static constexpr uint32_t kCamProjLM10Offset = 0x654U;
    static constexpr uint32_t kCamProjLM01Offset = 0x648U;
    static constexpr uint32_t kRenderCamMgrCullFarOffset = 0x2C14U;

    // Camera distance / zoom parameters and struct offsets.
    static constexpr float kCameraZoomSmoothAlpha = 0.18F;
    static constexpr float kCameraZoomSnapEpsilon = 0.0005F;
    static constexpr float kCameraZoomMaxCoordMagnitude = 1.0e6F;
    static constexpr uint32_t kLookAtToGameCameraDelta = 0x114U;
    static constexpr uint32_t kLookAtPosOffset = 0x34U;
    static constexpr uint32_t kLookAtAtOffset = 0x40U;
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
    static constexpr uint32_t kWarpMapSelectedVaneOffset = 0x1B0U;
    static constexpr uint32_t kUiMgrMainSystemOffset = 0x80U;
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
    static constexpr uint32_t kMainSystemFieldMapOffset = 0x154U;
    static constexpr std::array<uint32_t, 9> kMainSystemDungeonMapSlotOffsets{
        0x130U, 0x148U, 0x14CU, 0x150U, 0x154U, 0x158U, 0x15CU, 0x160U, 0x164U};
    static constexpr uint32_t kDungeonMapPlayerFloorOffset = 0x129U;
    static constexpr uint32_t kDungeonMapSelectedFloorOffset = 0x12BU;
    static constexpr uint32_t kDungeonMapActiveOffset = 0x12CU;
    static constexpr uint8_t kMainSystemStateWarp = 1U;
    static constexpr uint32_t kPauseMenuOpenAOffset = 0x0DU;
    static constexpr uint32_t kPauseMenuOpenBOffset = 0x0EU;
    static constexpr uint32_t kPauseMenuStateMgrOffset = 0x98U;
    static constexpr uint32_t kPauseMenuStateCurOffset = 0x9CU;
    static constexpr uint32_t kFieldMapStateMgrOffset = 0x158U;
    static constexpr uint32_t kFieldMapZoomCurOffset = 0x15CU;
    static constexpr uint32_t kFieldMapZoomTargetOffset = 0x15DU;
    static constexpr uint32_t kFieldMapPanPaneOffset = 0x21CU;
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
    static constexpr uint32_t kPanePosOffset = 0x1CU;
    static constexpr uint32_t kPaneScaleOffset = 0x34U;
    static constexpr uint8_t kFieldMapZoomOutState = 0U;
    static constexpr uint8_t kFieldMapZoomingInState = 1U;
    static constexpr uint8_t kFieldMapZoomedState = 2U;
    static constexpr uint8_t kFieldMapZoomingOutState = 3U;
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

    // PlayerAction IDs used for camera auto-reset and tactile cues.
    static constexpr int16_t kActionShock = 21;
    static constexpr int16_t kActionBurn = 22;
    static constexpr int16_t kActionFreeze = 23;
    static constexpr int16_t kActionWallRecoilA = 31;
    static constexpr int16_t kActionWallRecoilB = 32;
    static constexpr int16_t kActionWallMergeA = 68;
    static constexpr int16_t kActionWallMergeB = 69;

    struct BuildInfo {
        AlbwBuildRegion Region = AlbwBuildRegion::Unknown;
        std::array<std::array<uint32_t, 2>, 10> Words{};

        // RenderCameraStereo::vtable[6] (getCamera) + pre/post cull return PCs.
        uint32_t RenderCameraStereoGetCameraSlot = 0U;
        uint32_t RenderCameraStereoGetCameraOrigPc = 0U;
        uint32_t FrustumPath1PreLr = 0U;
        uint32_t FrustumPath1PostLr = 0U;
        uint32_t FrustumPath2PreLr = 0U;
        uint32_t FrustumPath2PostLr = 0U;

        // sead::LookAtCamera::vtable[4] (doUpdateMatrix) + GameCamera caller LR.
        uint32_t LookAtCameraDoUpdateMatrixSlot = 0U;
        uint32_t LookAtCameraDoUpdateMatrixOrigPc = 0U;
        uint32_t GameCameraUpdateLookAtRetLr = 0U;

        // Global manager pointers and verified vtables.
        uint32_t EventMgrStaticPtr = 0U;
        uint32_t StageMgrStaticPtr = 0U;
        uint32_t PlayerMgrStaticPtr = 0U;
        uint32_t CameraMgrStaticPtr = 0U;
        uint32_t GameCameraVtable = 0U;
        uint32_t CameraQuakeVtable = 0U;
        uint32_t EventFlagMgrStaticPtr = 0U;
        uint32_t UiMgrStaticPtr = 0U;
        uint32_t FieldMapVtable = 0U;

        // Direct guest menu actions (PauseMenu::vtable[20] + callees) and
        // overworld BorderPreloadTrigger::vtable anti-thrash hook.
        uint32_t PauseMenuVtableSlot = 0U;
        uint32_t PauseMenuCalcOrigPc = 0U;
        uint32_t PauseMenuCanTogglePc = 0U;
        uint32_t UiMgrOpenPauseMenuPc = 0U;
        uint32_t UiMgrClosePauseMenuPc = 0U;
        uint32_t PauseMenuChangeStatePc = 0U;
        uint32_t FieldMapChangeStatePc = 0U;
        uint32_t MainSystemChangeStatePc = 0U;
        uint32_t UiMgrCanOpenWarpPc = 0U;
        uint32_t PlayerMgrTryUseBellPc = 0U;
        uint32_t FieldMapPlacePinAnimatedPc = 0U;
        uint32_t FieldMapRefreshPinStockPc = 0U;
        uint32_t FieldMapSavePinsPc = 0U;
        uint32_t BorderPreloadTriggerVtableSlot = 0U;
        uint32_t BorderPreloadTriggerCalcOrigPc = 0U;
        uint32_t DungeonMapVtable = 0U;
        uint32_t DungeonMapResetToPlayerFloorPc = 0U;
    };

    static constexpr std::array<BuildInfo, 3> kKnownBuilds{{
        // Europe v0 (CTR-P-BZLP, 00040000000EC400)
        {
            AlbwBuildRegion::Europe,
            {{
                {0x001312BCU, 0xE92D4FF0U},
                {0x00131454U, 0xE12FFF32U},
                {0x00131490U, 0xEB0B2746U},
                {0x001317DCU, 0xE12FFF32U},
                {0x00132148U, 0xE12FFF32U},
                {0x003FB1B0U, 0xE92D40F0U},
                {0x0055A3A0U, 0xE3510000U},
                {0x006E634CU, 0x0055A388U},
                {0x002D4028U, 0xE59005F8U},
                {0x00351BCCU, 0xE5900184U},
            }},
            0x006E6344U, // RenderCameraStereo::vtable[6]
            0x0055A3A0U, // RenderCameraStereo::getCamera
            0x00131458U, // Path 1 Pre-Cull LR
            0x00131580U, // Path 1 Post-Cull LR
            0x001317E0U, // Path 2 Pre-Cull LR
            0x0013214CU, // Path 2 Post-Cull LR
            0x006F5118U, // sead::LookAtCamera::vtable[4]
            0x0057DA98U, // sead::LookAtCamera::doUpdateMatrix
            0x00121BCCU, // GameCamera call-site LR
            0x00712450U, // EventMgr*
            0x00709DF8U, // StageMgr*
            0x0070FB60U, // PlayerMgr*
            0x00708998U, // CameraMgr*
            0x006C57FCU, // GameCamera vtable
            0x006E3498U, // CameraQuake vtable
            0x0070B728U, // EventFlagMgr*
            0x007142C8U, // UiMgr*
            0x006F1A4CU, // FieldMap vtable
            0x006F1864U, // PauseMenu::vtable[20]
            0x00442C6CU, // PauseMenu::calc
            0x005740B0U, // PauseMenu::canTogglePause
            0x00518F7CU, // UiMgr::openPauseMenu
            0x0051C524U, // UiMgr::closePauseMenu
            0x0066C864U, // StateMgr<PauseMenu>::changeState
            0x0066CC30U, // StateMgr<FieldMap>::changeState
            0x0066C3FCU, // StateMgr<MainSystem>::changeState
            0x0058D860U, // UiMgr::canOpenMenu
            0x00290490U, // PlayerMgr::tryUseBell
            0x00446A40U, // FieldMap::placePinAnimated
            0x004486D8U, // FieldMap::refreshPinStock
            0x00446800U, // FieldMap::savePinsToPlayerData
            0x006EBB10U, // BorderPreloadTrigger::vtable
            0x004C5D00U, // BorderPreloadTrigger::calc
            0x006F2618U, // DungeonMap vtable
            0x00466AF0U, // DungeonMap::resetToPlayerFloor
        },
        // North America v0 (CTR-P-BZLE, 00040000000EC300)
        {
            AlbwBuildRegion::NorthAmerica,
            {{
                {0x001312BCU, 0xE92D4FF0U},
                {0x00131454U, 0xE12FFF32U},
                {0x00131490U, 0xEB0B274EU},
                {0x001317DCU, 0xE12FFF32U},
                {0x00132148U, 0xE12FFF32U},
                {0x003FB1D0U, 0xE92D40F0U},
                {0x0055A3C8U, 0xE3510000U},
                {0x006E634CU, 0x0055A3B0U},
                {0x002D404CU, 0xE59005F8U},
                {0x00351BF0U, 0xE5900184U},
            }},
            0x006E6344U, // RenderCameraStereo::vtable[6]
            0x0055A3C8U, // RenderCameraStereo::getCamera
            0x00131458U, // Path 1 Pre-Cull LR
            0x00131580U, // Path 1 Post-Cull LR
            0x001317E0U, // Path 2 Pre-Cull LR
            0x0013214CU, // Path 2 Post-Cull LR
            0x006F5118U, // sead::LookAtCamera::vtable[4]
            0x0057DAC0U, // sead::LookAtCamera::doUpdateMatrix
            0x00121BCCU, // GameCamera call-site LR
            0x00712450U, // EventMgr*
            0x00709DF8U, // StageMgr*
            0x0070FB60U, // PlayerMgr*
            0x00708998U, // CameraMgr*
            0x006C57FCU, // GameCamera vtable
            0x006E3498U, // CameraQuake vtable
            0x0070B728U, // EventFlagMgr*
            0x007142C8U, // UiMgr*
            0x006F1A4CU, // FieldMap vtable
            0x006F1864U, // PauseMenu::vtable[20]
            0x00442C8CU, // PauseMenu::calc
            0x005740D8U, // PauseMenu::canTogglePause
            0x00518FA4U, // UiMgr::openPauseMenu
            0x0051C54CU, // UiMgr::closePauseMenu
            0x0066C88CU, // StateMgr<PauseMenu>::changeState
            0x0066CC58U, // StateMgr<FieldMap>::changeState
            0x0066C424U, // StateMgr<MainSystem>::changeState
            0x0058D888U, // UiMgr::canOpenMenu
            0x00290468U, // PlayerMgr::tryUseBell
            0x00446A68U, // FieldMap::placePinAnimated
            0x00448700U, // FieldMap::refreshPinStock
            0x00446828U, // FieldMap::savePinsToPlayerData
            0x006EBB10U, // BorderPreloadTrigger::vtable
            0x004C5D28U, // BorderPreloadTrigger::calc
            0x006F2618U, // DungeonMap vtable
            0x00466B18U, // DungeonMap::resetToPlayerFloor
        },
        // Japan v0 (CTR-P-BZLJ, 00040000000EC200)
        {
            AlbwBuildRegion::Japan,
            {{
                {0x00131544U, 0xE92D4FF0U},
                {0x001316DCU, 0xE12FFF32U},
                {0x00131718U, 0xEB0B2B98U},
                {0x00131A64U, 0xE12FFF32U},
                {0x001323D0U, 0xE12FFF32U},
                {0x003FC580U, 0xE92D40F0U},
                {0x0055BE98U, 0xE3510000U},
                {0x006E83B0U, 0x0055BE80U},
                {0x002D53ACU, 0xE59005F8U},
                {0x00352F50U, 0xE5900184U},
            }},
            0x006E83A8U, // RenderCameraStereo::vtable[6]
            0x0055BE98U, // RenderCameraStereo::getCamera
            0x001316E0U, // Path 1 Pre-Cull LR
            0x00131808U, // Path 1 Post-Cull LR
            0x00131A68U, // Path 2 Pre-Cull LR
            0x001323D4U, // Path 2 Post-Cull LR
            0x006F718CU, // sead::LookAtCamera::vtable[4]
            0x0057F590U, // sead::LookAtCamera::doUpdateMatrix
            0x00121BCCU, // GameCamera call-site LR
            0x00714458U, // EventMgr*
            0x0070BDF8U, // StageMgr*
            0x00711B68U, // PlayerMgr*
            0x0070A998U, // CameraMgr*
            0x006C77FCU, // GameCamera vtable
            0x006E54FCU, // CameraQuake vtable
            0x0070D728U, // EventFlagMgr*
            0x007162D0U, // UiMgr*
            0x006F3AC0U, // FieldMap vtable
            0x006F38D8U, // PauseMenu::vtable[20]
            0x004441D0U, // PauseMenu::calc
            0x00575BA8U, // PauseMenu::canTogglePause
            0x0051A780U, // UiMgr::openPauseMenu
            0x0051DD28U, // UiMgr::closePauseMenu
            0x0066E5C4U, // StateMgr<PauseMenu>::changeState
            0x0066E990U, // StateMgr<FieldMap>::changeState
            0x0066E15CU, // StateMgr<MainSystem>::changeState
            0x0058F44CU, // UiMgr::canOpenMenu
            0x00291654U, // PlayerMgr::tryUseBell
            0x00448018U, // FieldMap::placePinAnimated
            0x00449CB0U, // FieldMap::refreshPinStock
            0x00447DD8U, // FieldMap::savePinsToPlayerData
            0x006EDB74U, // BorderPreloadTrigger::vtable
            0x004C7504U, // BorderPreloadTrigger::calc
            0x006F468CU, // DungeonMap vtable
            0x00468128U, // DungeonMap::resetToPlayerFloor
        },
    }};

    struct Stats {
        bool SignatureChecked = false;
        bool SignatureMatches = false;
        AlbwBuildRegion Region = AlbwBuildRegion::Unknown;
        bool FrustumHookPatched = false;
        bool CameraZoomHookPatched = false;
        bool MenuActionHookPatched = false;
        bool PreloadHookPatched = false;
        uint64_t PatchWrites = 0;
        uint64_t FrustumPreCalls = 0;
        uint64_t FrustumPostRestores = 0;
        uint64_t FrustumStaleCleanups = 0;
        uint64_t FrustumPassthroughCalls = 0;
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

    [[nodiscard]] bool HasPatchedHooks() const noexcept {
        return mStats.FrustumHookPatched || mStats.CameraZoomHookPatched ||
               mStats.MenuActionHookPatched || mStats.PreloadHookPatched;
    }

    [[nodiscard]] bool IsZoomSettledAtNormal() const noexcept {
        return std::fabs(mSmoothDistScale - 1.0F) < kCameraZoomSnapEpsilon;
    }

    [[nodiscard]] bool IsRumbleEnabled() const noexcept {
        return mRumbleEnabled != nullptr && mRumbleEnabled();
    }

    [[nodiscard]] bool HandlesPc(uint32_t pc) const noexcept {
        return pc == kFrustumHookPc || pc == kCameraZoomHookPc ||
               pc == kMenuActionHookPc || pc == kMenuActionResumePc ||
               pc == kPreloadHookPc;
    }

    [[nodiscard]] bool ShouldUpdate(const AlbwRuntimeConfig& config) const noexcept {
        if (mStats.SignatureChecked && !mStats.SignatureMatches) {
            return false;
        }
        // A verified build always updates: the native menu and minimap read
        // their state here every guest frame.
        (void)config;
        return true;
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
        detail::MenuShared().Snapshot = {};
        detail::MenuShared().Request = {};
        detail::MenuShared().Action = {};
        detail::MenuShared().ReopenSystemMenu = false;
        detail::MenuShared().Menu.Open = false;
        mStats.SignatureChecked = false;
        mStats.SignatureMatches = false;
        mStats.Region = AlbwBuildRegion::Unknown;
        mStats.FrustumHookPatched = false;
        mStats.CameraZoomHookPatched = false;
        mStats.MenuActionHookPatched = false;
        mStats.PreloadHookPatched = false;
        mBuild = nullptr;
        mFrustumSaved = {};
        mMenuActionStep = MenuActionStep::Idle;
        mMenuActionSaved = {};
        mDirectQuitToCaution = false;
        mDirectQuitEnteredCaution = false;
        mDirectQuitSawCaution = false;
        mDirectQuitPendingReopen = false;
        mLastDungeonResetObj = 0U;
        mLastDungeonResetSelected = 0;
        mLastDungeonResetPlayer = 0;
        mPreloadTick = 0U;
        mPreloadRecent = {};
        mPreloadLastWorld = -1;
        mPreloadLastArea = -1;
        mSmoothDistScale = 1.0F;
        mInvincibleWasApplied = false;
        ResetRumbleState();
    }

    template <typename Memory>
    void Update(Memory& memory, const AlbwRuntimeConfig& config) noexcept {
        mWidescreenFrustumEnabled = config.WidescreenFrustumEnabled;
        mActiveTargetZoom = config.TargetCameraZoom();

        if (!EnsureSignatureChecked(memory) || mBuild == nullptr) {
            detail::MenuShared().Snapshot.PlayerValid = false;
            ++detail::MenuShared().Serial;
            return;
        }

        // Always restore any orphaned Pre-Cull frustum modification before the next
        // guest refresh so widened floats can never leak across frames or savestates.
        if (mFrustumSaved.Active) {
            RestoreFrustumSaved(memory, true);
        }

        // 1. Sync RenderCameraStereo::vtable[6] (16:9 widescreen frustum culling).
        PatchSlotIfMatched(memory, mBuild->RenderCameraStereoGetCameraSlot,
                           mBuild->RenderCameraStereoGetCameraOrigPc, kFrustumHookPc,
                           config.WidescreenFrustumEnabled, mStats.FrustumHookPatched);

        // 2. Sync sead::LookAtCamera::vtable[4] (gameplay camera distance / zoom).
        //    Keep patched only while target != 1.0 or smooth scale has not settled back
        //    to 1.0; cleanly restores origDoUpdateMatrixPc if loaded from a patched
        //    savestate while Normal is selected.
        const bool wantCameraZoomHook =
            (std::fabs(mActiveTargetZoom - 1.0F) >= kCameraZoomSnapEpsilon) ||
            !IsZoomSettledAtNormal();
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
        ++mPreloadTick;

        const bool rumbleOn = IsRumbleEnabled();
        const bool needPlayerCtx =
            config.AnyCheatEnabled() || mInvincibleWasApplied || rumbleOn;

        PlayerContext playerCtx{};
        const bool playerCtxValid = ReadValidPlayerContext(memory, playerCtx);
        const bool hasPlayerCtx = needPlayerCtx && playerCtxValid;

        // 0. Native menu / minimap: read what they show, apply a queued Y / X
        //    request the way the game's own item screen does.
        SyncNativeMenu(memory, playerCtxValid, playerCtx, detail::MenuShared());

        // 3. Built-in RAM-only cheats (strictly guarded by valid in-game PlayerContext).
        if (hasPlayerCtx) {
            ApplyCheats(memory, config, playerCtx);
        }

        // 4. Passive read-only Hybrid HD Rumble polling.
        if (rumbleOn) {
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
        return ExecuteCameraZoomHook(state, memory, nextPc);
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
        AfterPauseCanToggle,
        AfterOpenPauseMenu,
        AfterPauseFirstCalc,
        AfterPauseChangeToOutEnd,
        AfterPauseChangeToCaution,
        AfterClosePauseMenu,
        AfterDungeonMapResetFloor,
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
        uint32_t ScratchSp = 0U;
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
                detail::MenuShared().ReopenSystemMenu = true;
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
                    mDirectQuitPendingReopen = true;
                    saveCaller();
                    InvokeGuestHelper(state, nextPc, mBuild->UiMgrClosePauseMenuPc,
                                      MenuActionStep::AfterClosePauseMenu, uiMgr);
                    return true;
                }
            }
        }

        // 2. Consume at most one pending direct action queued by AlbwMenuHandleInput,
        //    or auto-sync the dungeon minimap back to Link's current floor once the
        //    full map menu is closed.
        AlbwMenuShared& shared = detail::MenuShared();
        if (!shared.Action.Pending) {
            if (shared.Menu.Open || !AlbwIsDungeon(shared.Snapshot.World)) {
                mLastDungeonResetObj = 0U;
                return branchOrig();
            }
            if (!shared.Menu.CloseToMinimap && !mDirectQuitToCaution &&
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
        const AlbwMenuActionRequest req = shared.Action;
        shared.Action = {};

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
            uint8_t zoomCur = 0xFFU;
            if (!hasFieldMap || !ReadU8(memory, fieldMap + kFieldMapZoomCurOffset, zoomCur) ||
                zoomCur != kFieldMapZoomOutState) {
                return branchOrig();
            }
            float panX = 0.0F;
            float panY = 0.0F;
            if (req.PinColor == 99U && shared.Snapshot.PlayerValid &&
                std::isfinite(shared.Snapshot.PosX) && std::isfinite(shared.Snapshot.PosZ)) {
                panX = std::floor(std::clamp(shared.Snapshot.PosX * -kFieldMapWorldToPanScale,
                                             -kFieldMapPanLimit, kFieldMapPanLimit));
                panY = std::floor(std::clamp(shared.Snapshot.PosZ * kFieldMapWorldToPanScale,
                                             -kFieldMapPanLimit, kFieldMapPanLimit));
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
                return branchOrig();
            }
            saveCaller();
            mMenuActionSaved.MainSystem = mainSys;
            InvokeGuestHelper(state, nextPc, mBuild->UiMgrCanOpenWarpPc,
                              MenuActionStep::AfterCanOpenWarp, uiMgr);
            return true;
        }

        if (req.Kind == AlbwMenuActionKind::ClosePinMenu ||
            req.Kind == AlbwMenuActionKind::SetPinColor ||
            req.Kind == AlbwMenuActionKind::DeletePin) {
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

        if (req.Kind == AlbwMenuActionKind::OpenQuitConfirm) {
            uint8_t openA = 1U;
            uint8_t openB = 1U;
            if (!ReadU8(memory, pauseMenu + kPauseMenuOpenAOffset, openA) ||
                !ReadU8(memory, pauseMenu + kPauseMenuOpenBOffset, openB) ||
                openA != 0U || openB != 0U) {
                return branchOrig();
            }
            saveCaller();
            InvokeGuestHelper(state, nextPc, mBuild->PauseMenuCanTogglePc,
                              MenuActionStep::AfterPauseCanToggle, pauseMenu);
            return true;
        }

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
            RestoreMenuActionAndBranchOrig(state, nextPc);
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
            if (state.r[0] == 0U) {
                RestoreMenuActionAndBranchOrig(state, nextPc);
                return true;
            }
            uint32_t playerMgr = 0U;
            if (!ReadU32(memory, mBuild->PlayerMgrStaticPtr, playerMgr) ||
                !IsValidHeapPtr(playerMgr)) {
                RestoreMenuActionAndBranchOrig(state, nextPc);
                return true;
            }
            InvokeGuestHelper(state, nextPc, mBuild->PlayerMgrTryUseBellPc,
                              MenuActionStep::AfterWarpIsAllowed, playerMgr);
            return true;
        }

        case MenuActionStep::AfterWarpIsAllowed:
            if (state.r[0] == 0U) {
                RestoreMenuActionAndBranchOrig(state, nextPc);
                return true;
            }
            ++mStats.DirectMenuActions;
            InvokeGuestHelper(state, nextPc, mBuild->MainSystemChangeStatePc,
                              MenuActionStep::AfterMainSystemWarp,
                              mMenuActionSaved.MainSystem + kMainSystemStateMgrOffset,
                              kMainSystemStateWarp);
            return true;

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
        bool HasProjRM10 = false;
        bool HasProjLM10 = false;
        bool HasProjLM01 = false;
        bool HasCullFar = false;
        uint32_t ProjRM10Bits = 0U;
        uint32_t ProjLM10Bits = 0U;
        uint32_t ProjLM01Bits = 0U;
        uint32_t CullFarBits = 0U;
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
        if (mStats.SignatureChecked) {
            return mStats.SignatureMatches;
        }
        mStats.SignatureChecked = true;
        for (const BuildInfo& build : kKnownBuilds) {
            bool matched = true;
            for (const auto& [addr, expected] : build.Words) {
                uint32_t actual = 0U;
                if (!ReadU32(memory, addr, actual) || actual != expected) {
                    matched = false;
                    break;
                }
            }
            if (matched) {
                mBuild = &build;
                mStats.SignatureMatches = true;
                mStats.Region = build.Region;
                return true;
            }
        }
        mBuild = nullptr;
        mStats.SignatureMatches = false;
        mStats.Region = AlbwBuildRegion::Unknown;
        return false;
    }

    template <typename Memory>
    void PatchSlotIfMatched(Memory& memory, uint32_t slotAddr, uint32_t origPc, uint32_t hookPc,
                            bool wantHook, bool& patchedFlag) noexcept {
        uint32_t cur = 0U;
        if (!ReadU32(memory, slotAddr, cur) || (cur != origPc && cur != hookPc)) {
            patchedFlag = false;
            return;
        }
        const uint32_t wanted = wantHook ? hookPc : origPc;
        if (cur != wanted) {
            if (!WriteHostU32(memory, slotAddr, wanted)) {
                return;
            }
            ++mStats.PatchWrites;
        }
        patchedFlag = wantHook;
    }

    template <typename Memory>
    void RestoreFrustumSaved(Memory& memory, bool isStaleCleanup) noexcept {
        if (!mFrustumSaved.Active) {
            return;
        }
        const uint32_t cam = mFrustumSaved.Cam;
        const uint32_t r9 = mFrustumSaved.RenderCamMgr;
        if (IsValidHeapPtr(cam)) {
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

        // Pre-Cull: restore any stale saved state from an interrupted previous pass first
        // so values are never double-scaled.
        if (mFrustumSaved.Active) {
            RestoreFrustumSaved(memory, true);
        }
        if (!mWidescreenFrustumEnabled) {
            ++mStats.FrustumPassthroughCalls;
            return branchOrig();
        }
        if (!IsValidHeapPtr(cam) || !IsValidHeapPtr(renderCamMgr)) {
            ++mStats.FrustumPassthroughCalls;
            return branchOrig();
        }

        const bool zoomedOut = (mActiveTargetZoom < 0.999F) || (mSmoothDistScale > 1.005F);
        const float horizFactor = kFrustumHorizFactor;
        const float vertFactor = zoomedOut ? kFrustumVertFactorZoomedOut : kFrustumVertFactorNormal;
        const float farFactor = zoomedOut ? kFrustumFarFactorZoomedOut : kFrustumFarFactorNormal;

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
                        AlbwMenuShared& shared) const noexcept {
        AlbwGuestSnapshot snapshot{};
        ++shared.Serial;
        if (!playerCtxValid) {
            shared.Snapshot = snapshot;
            shared.Request = {};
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
            shared.Snapshot = {};
            shared.Request = {};
            return;
        }
        snapshot.PosX = std::bit_cast<float>(position[0]);
        snapshot.PosY = std::bit_cast<float>(position[1]);
        snapshot.PosZ = std::bit_cast<float>(position[2]);
        snapshot.Hp = ctx.Hp;
        snapshot.MaxHp = ctx.MaxHp;
        snapshot.PlayerValid = true;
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

        AlbwSlotRequest& request = shared.Request;
        if (request.Pending) {
            const auto valid = [&snapshot](uint8_t item) noexcept {
                return item == AlbwInv::kNone || (AlbwInv::Assignable(item) && snapshot.Owns(item));
            };
            int16_t actionId = 0;
            const bool settled = snapshot.SlotY == request.Y && snapshot.SlotX == request.X;
            if (settled || !valid(request.Y) || !valid(request.X) ||
                (request.X != AlbwInv::kNone && !snapshot.XUnlocked()) ||
                ++request.Attempts > kSlotRequestMaxAttempts) {
                request = {};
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
        UpdateZoomedFieldMapFollow(memory, snapshot, shared);
        shared.Snapshot = snapshot;
    }

    template <typename Memory>
    void ReadUiNavigationState(Memory& memory, AlbwGuestSnapshot& snapshot) const noexcept {
        if (mBuild->UiMgrStaticPtr == 0U) {
            return;
        }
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
            (openA != 0U || openB != 0U) && (pState == 5U || pState == 6U)) {
            snapshot.QuitCautionActive = true;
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
                snapshot.WarpConfirmActive =
                    (warpSub == 3U && selectedVane >= 0) || warpSub == 5U || warpSub == 6U;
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
        if (ReadU8(memory, fieldMap + kFieldMapZoomCurOffset, zoomCur) && zoomCur <= kFieldMapZoomingOutState) {
            snapshot.MapZoomState = zoomCur;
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
    // cut-offs without injecting any synthetic touch or button input.
    template <typename Memory>
    void UpdateZoomedFieldMapFollow(Memory& memory, AlbwGuestSnapshot& snapshot,
                                    const AlbwMenuShared& shared) const noexcept {
        if (shared.Menu.Open || !snapshot.InGameplay() || !AlbwIsOverworld(snapshot.World) ||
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
        uint8_t zoomCur = 0U;
        if (!ReadU8(memory, fieldMap + kFieldMapZoomCurOffset, zoomCur)) {
            return;
        }
        // StateMgr+0x04 (+0x15C) is mCurState; +0x05 (+0x15D) is mPrevState.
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
        const float targetX = std::floor(std::clamp(snapshot.PosX * -kFieldMapWorldToPanScale,
                                                    -kFieldMapPanLimit, kFieldMapPanLimit));
        const float targetY = std::floor(std::clamp(snapshot.PosZ * kFieldMapWorldToPanScale,
                                                    -kFieldMapPanLimit, kFieldMapPanLimit));
        if (zoomingIn) {
            // Keep zoom-in pan destination locked onto Link while running.
            (void)WriteHostU32(memory, fieldMap + kFieldMapPanTargetXOffset, std::bit_cast<uint32_t>(targetX));
            (void)WriteHostU32(memory, fieldMap + kFieldMapPanTargetYOffset, std::bit_cast<uint32_t>(targetY));
            return;
        }
        if (std::fabs(targetX - curX) < 0.5F && std::fabs(targetY - curY) < 0.5F) {
            return;
        }
        // Smooth follow so the zoomed minimap glides naturally without snapping.
        const auto stepToward = [](float cur, float dst) noexcept -> float {
            const float delta = dst - cur;
            if (std::fabs(delta) <= 2.0F) {
                return dst;
            }
            return cur + delta * 0.28F;
        };
        const float nextX = std::floor(std::clamp(stepToward(curX, targetX), -kFieldMapPanLimit, kFieldMapPanLimit));
        const float nextY = std::floor(std::clamp(stepToward(curY, targetY), -kFieldMapPanLimit, kFieldMapPanLimit));
        const uint32_t nextXBits = std::bit_cast<uint32_t>(nextX);
        const uint32_t nextYBits = std::bit_cast<uint32_t>(nextY);
        const uint32_t zeroBits = std::bit_cast<uint32_t>(0.0F);
        (void)WriteHostU32(memory, fieldMap + kFieldMapPanTargetXOffset, nextXBits);
        (void)WriteHostU32(memory, fieldMap + kFieldMapPanTargetYOffset, nextYBits);
        (void)WriteHostU32(memory, fieldMap + kFieldMapPanCurXOffset, nextXBits);
        (void)WriteHostU32(memory, fieldMap + kFieldMapPanCurYOffset, nextYBits);
        (void)WriteHostU32(memory, fieldMap + kFieldMapVelXOffset, zeroBits);
        (void)WriteHostU32(memory, fieldMap + kFieldMapVelYOffset, zeroBits);
        // FieldMap::calc() floors PanCur into mapPane->posX/Y later on this exact
        // same frame before FieldMap::draw(); mirror the snapped coordinates into
        // snapshot immediately so DrawMinimapWhole samples with zero 1-frame lag.
        if (snapshot.MapPaneValid) {
            snapshot.MapPanePosX = nextX;
            snapshot.MapPanePosY = nextY;
        }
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
    [[nodiscard]] bool IsWallMergeActive(Memory& memory, uint32_t camera) const noexcept {
        uint32_t camMergeFlag = 0U;
        if (ReadU32(memory, camera + kGameCameraWallMergeFlagOffset, camMergeFlag) &&
            camMergeFlag != 0U) {
            return true;
        }
        uint32_t playerMgr = 0U;
        uint32_t playerAction = 0U;
        int16_t actionId = 0;
        if (ReadU32(memory, mBuild->PlayerMgrStaticPtr, playerMgr) &&
            IsValidHeapPtr(playerMgr) &&
            ReadU32(memory, playerMgr + kPlayerMgrActionOffset, playerAction) &&
            IsValidHeapPtr(playerAction) &&
            ReadS16(memory, playerAction + kPlayerActionIdOffset, actionId) &&
            (actionId == kActionWallMergeA || actionId == kActionWallMergeB)) {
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

        const bool autoResetToNormal =
            IsCutsceneOrEventActive(memory) ||
            IsSpecialCameraState(memory, camera) ||
            IsOctoballDerbyStage(memory) ||
            IsWallMergeActive(memory, camera);

        if (autoResetToNormal) {
            ++mStats.CameraZoomAutoResetCalls;
        }

        const float safeZoom =
            (std::isfinite(mActiveTargetZoom) && mActiveTargetZoom > 0.1F)
                ? mActiveTargetZoom
                : 1.0F;
        const float targetDistScale = autoResetToNormal ? 1.0F : (1.0F / safeZoom);

        mSmoothDistScale += (targetDistScale - mSmoothDistScale) * kCameraZoomSmoothAlpha;
        if (std::fabs(targetDistScale - mSmoothDistScale) < kCameraZoomSnapEpsilon) {
            mSmoothDistScale = targetDistScale;
        }

        if (std::fabs(mSmoothDistScale - 1.0F) >= kCameraZoomSnapEpsilon) {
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
        return branchOrig();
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

        // Row 3: Invincible (with clean disable-edge teardown)
        if (config.Invincible) {
            uint8_t curInv = 0U;
            if (ReadU8(memory, ctx.PlayerAction + kPlayerActionInvincibleOffset, curInv)) {
                if (curInv != 1U) {
                    if (WriteHostU8(memory, ctx.PlayerAction + kPlayerActionInvincibleOffset, 1U)) {
                        ++mStats.InvincibleWrites;
                    }
                }
                mInvincibleWasApplied = true;
            }
            if (ctx.Hp > 0U && ctx.Hp < ctx.MaxHp) {
                if (WriteHostU8(memory, ctx.PlayerData + kPlayerDataHpOffset, ctx.MaxHp)) {
                    ctx.Hp = ctx.MaxHp;
                    ++mStats.InvincibleHpClamps;
                }
            }
        } else if (mInvincibleWasApplied) {
            if (WriteHostU8(memory, ctx.PlayerAction + kPlayerActionInvincibleOffset, 0U)) {
                ++mStats.InvincibleClears;
            }
            mInvincibleWasApplied = false;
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
                } else if ((actionId == kActionWallMergeA || actionId == kActionWallMergeB) &&
                           mPrevActionId != kActionWallMergeA &&
                           mPrevActionId != kActionWallMergeB) {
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
        std::array<uint8_t, 4> bytes{};
        std::memcpy(bytes.data(), &value, sizeof(value));
        return memory.WriteHostBytes(addr, bytes);
    }

    TriggerRumbleFn mTriggerRumble = nullptr;
    RumbleEnabledFn mRumbleEnabled = nullptr;
    const BuildInfo* mBuild = nullptr;
    Stats mStats{};

    bool mWidescreenFrustumEnabled = true;
    float mActiveTargetZoom = 1.0F;
    float mSmoothDistScale = 1.0F;
    FrustumSavedState mFrustumSaved{};
    MenuActionStep mMenuActionStep = MenuActionStep::Idle;
    MenuActionSavedState mMenuActionSaved{};
    bool mDirectQuitToCaution = false;
    bool mDirectQuitEnteredCaution = false;
    bool mDirectQuitSawCaution = false;
    bool mDirectQuitPendingReopen = false;
    uint32_t mLastDungeonResetObj = 0U;
    int8_t mLastDungeonResetSelected = 0;
    int8_t mLastDungeonResetPlayer = 0;
    uint64_t mPreloadTick = 0U;
    std::array<PreloadSeenEntry, 4> mPreloadRecent{};
    int8_t mPreloadLastWorld = -1;
    int32_t mPreloadLastArea = -1;
    bool mInvincibleWasApplied = false;

    std::array<QuakeSlotState, kCameraQuakeSlotCount> mQuakeSlots{};
    bool mHasPrevPlayer = false;
    bool mHasPrevActionId = false;
    uint8_t mPrevHp = 0U;
    uint8_t mPrevMaxHp = 0U;
    int16_t mPrevActionId = 0;
    uint32_t mDamageCooldownTicks = 0U;
    bool mHeartbeatActive = false;
    uint32_t mHeartbeatTick = 0U;
};

inline constexpr std::array<StarboardCtr::TitleCheatOption, 4> kAlbwCameraDistanceOptions{{
    {"Normal", std::nullopt},
    {"Close", std::string_view("close")},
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
        config.CameraDistanceIndex = std::clamp(valueIndex, 0, 3);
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
    return provider;
}

[[nodiscard]] inline StarboardCtr::TitleCheatsProvider MakeAlbwCheatsProvider() noexcept {
    return MakeAlbwCheatsProvider(&detail::DefaultTriggerAlbwRumble,
                                  &detail::DefaultAlbwRumbleEnabled);
}

} // namespace StarboardTitle

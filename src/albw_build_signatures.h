#pragma once

// Verified EUR / USA / JPN / KOR / TWN build signatures, vtable slots, global
// manager pointers, and callee addresses for A Link Between Worlds (3DS).
// Unknown builds fail 10-word signature verification and are left untouched.

#include "starboard_build_signature.h"

#include <array>
#include <cstdint>

namespace StarboardTitle {

enum class AlbwBuildRegion : uint8_t {
    Unknown = 0,
    Europe = 1,
    NorthAmerica = 2,
    Japan = 3,
    Korea = 4,
    Taiwan = 5,
};

[[nodiscard]] constexpr const char* AlbwBuildRegionName(AlbwBuildRegion region) noexcept {
    switch (region) {
    case AlbwBuildRegion::Europe: return "EU";
    case AlbwBuildRegion::NorthAmerica: return "NA";
    case AlbwBuildRegion::Japan: return "JP";
    case AlbwBuildRegion::Korea: return "KR";
    case AlbwBuildRegion::Taiwan: return "TW";
    case AlbwBuildRegion::Unknown:
    default: return "Unknown";
    }
}

inline constexpr StarboardCtr::CodeSegmentMap kAlbwEuNaKrTwSegments{
    0x00100000U, 0x00593000U, // .text   [0x00100000 .. 0x00693000)
    0x00693000U, 0x0006C000U, // .rodata [0x00693000 .. 0x006FF000)
    0x006FF000U, 0x000B1000U, // .data   [0x006FF000 .. 0x007B0000)
};

inline constexpr StarboardCtr::CodeSegmentMap kAlbwJpSegments{
    0x00100000U, 0x00595000U, // .text   [0x00100000 .. 0x00695000)
    0x00695000U, 0x0006C000U, // .rodata [0x00695000 .. 0x00701000)
    0x00701000U, 0x000B1000U, // .data   [0x00701000 .. 0x007B2000)
};

struct AlbwBuildInfo {
    AlbwBuildRegion Region = AlbwBuildRegion::Unknown;
    StarboardCtr::CodeSegmentMap Segments{};
    std::array<StarboardCtr::SignatureWord, 10> Words{};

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
    uint32_t SkipBtnChangeStatePc = 0U;
    // Native 3DS Item-Menu world freeze + 40% BGM ducking (GameMgr::setPause
    // + SoundMgr::enterItemMenu / exitItemMenu, verified across all 5 regions).
    uint32_t GameMgrStaticPtr = 0U;
    uint32_t SoundMgrStaticPtr = 0U;
    uint32_t GameMgrSetPausePc = 0U;
    uint32_t SoundMgrEnterItemMenuPc = 0U;
    uint32_t SoundMgrExitItemMenuPc = 0U;
    // CullMgr synchronous camera-cut stale-entry clear (all 5 regions).
    uint32_t CullMgrStaticPtr = 0U;
    uint32_t CullMgrVtable = 0U;
    // FieldMap::vtable[3] (FieldMap::calc) original PC for savestate-safe
    // post-base::calc pan tracking before FieldMap::updatePan updates panes.
    uint32_t FieldMapCalcOrigPc = 0U;
    // PlayerAction 178-entry descriptor table in .data (16-byte stride,
    // +0x04 flags bit 0x100 = native silent invulnerability, all 5 regions).
    uint32_t ActionTableAddr = 0U;
};

inline constexpr std::array<AlbwBuildInfo, 5> kAlbwKnownBuilds{{
    // Europe v0 (CTR-P-BZLP, 00040000000EC400)
    {
        AlbwBuildRegion::Europe,
        kAlbwEuNaKrTwSegments,
        {{
            {0x001312BCU, 0xE92D4FF0U},
            {0x00131454U, 0xE12FFF32U},
            {0x00131490U, 0xEB0B2746U},
            {0x001317DCU, 0xE12FFF32U},
            {0x00132148U, 0xE12FFF32U},
            {0x002D4028U, 0xE59005F8U},
            {0x00351BCCU, 0xE5900184U},
            {0x003FB1B0U, 0xE92D40F0U},
            {0x0055A3A0U, 0xE3510000U},
            {0x006E634CU, 0x0055A388U},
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
        0x0066F290U, // StateMgr<Cm_SkipB>::changeState
        0x00712468U, // GameMgr*
        0x00711F50U, // SoundMgr*
        0x0014AE1CU, // GameMgr::setPause
        0x004EC710U, // SoundMgr::enterItemMenu
        0x004EC604U, // SoundMgr::exitItemMenu
        0x0070B928U, // g_CullMgr
        0x006EF67CU, // CullMgr vtable
        0x0044B23CU, // FieldMap::calc (vtable[3])
        0x007111A8U, // PlayerAction descriptor table (178 entries, .data)
    },
    // North America v0 (CTR-P-BZLE, 00040000000EC300)
    {
        AlbwBuildRegion::NorthAmerica,
        kAlbwEuNaKrTwSegments,
        {{
            {0x001312BCU, 0xE92D4FF0U},
            {0x00131454U, 0xE12FFF32U},
            {0x00131490U, 0xEB0B274EU},
            {0x001317DCU, 0xE12FFF32U},
            {0x00132148U, 0xE12FFF32U},
            {0x002D404CU, 0xE59005F8U},
            {0x00351BF0U, 0xE5900184U},
            {0x003FB1D0U, 0xE92D40F0U},
            {0x0055A3C8U, 0xE3510000U},
            {0x006E634CU, 0x0055A3B0U},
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
        0x0066F2B8U, // StateMgr<Cm_SkipB>::changeState
        0x00712468U, // GameMgr*
        0x00711F50U, // SoundMgr*
        0x0014AE1CU, // GameMgr::setPause
        0x004EC738U, // SoundMgr::enterItemMenu
        0x004EC62CU, // SoundMgr::exitItemMenu
        0x0070B928U, // g_CullMgr
        0x006EF67CU, // CullMgr vtable
        0x0044B264U, // FieldMap::calc (vtable[3])
        0x007111A8U, // PlayerAction descriptor table (178 entries, .data)
    },
    // Japan v0 (CTR-P-BZLJ, 00040000000EC200)
    {
        AlbwBuildRegion::Japan,
        kAlbwJpSegments,
        {{
            {0x00131544U, 0xE92D4FF0U},
            {0x001316DCU, 0xE12FFF32U},
            {0x00131718U, 0xEB0B2B98U},
            {0x00131A64U, 0xE12FFF32U},
            {0x001323D0U, 0xE12FFF32U},
            {0x002D53ACU, 0xE59005F8U},
            {0x00352F50U, 0xE5900184U},
            {0x003FC580U, 0xE92D40F0U},
            {0x0055BE98U, 0xE3510000U},
            {0x006E83B0U, 0x0055BE80U},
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
        0x00670FF0U, // StateMgr<Cm_SkipB>::changeState
        0x00714470U, // GameMgr*
        0x00713F58U, // SoundMgr*
        0x0014B0C8U, // GameMgr::setPause
        0x004EDF14U, // SoundMgr::enterItemMenu
        0x004EDE08U, // SoundMgr::exitItemMenu
        0x0070D928U, // g_CullMgr
        0x006F16E0U, // CullMgr vtable
        0x0044C814U, // FieldMap::calc (vtable[3])
        0x007131B0U, // PlayerAction descriptor table (178 entries, .data)
    },
    // Korea v0 (CTR-P-BZLK, 0004000000115800)
    {
        AlbwBuildRegion::Korea,
        kAlbwEuNaKrTwSegments,
        {{
            {0x001312E4U, 0xE92D4FF0U},
            {0x0013147CU, 0xE12FFF32U},
            {0x001314B8U, 0xEB0B27FCU},
            {0x00131804U, 0xE12FFF32U},
            {0x00132170U, 0xE12FFF32U},
            {0x002D42A8U, 0xE59005F8U},
            {0x00351E7CU, 0xE5900184U},
            {0x003FB4B0U, 0xE92D40F0U},
            {0x0055A76CU, 0xE3510000U},
            {0x006E634CU, 0x0055A754U},
        }},
        0x006E6344U, // RenderCameraStereo::vtable[6]
        0x0055A76CU, // RenderCameraStereo::getCamera
        0x00131480U, // Path 1 Pre-Cull LR
        0x001315A8U, // Path 1 Post-Cull LR
        0x00131808U, // Path 2 Pre-Cull LR
        0x00132174U, // Path 2 Post-Cull LR
        0x006F5118U, // sead::LookAtCamera::vtable[4]
        0x0057DE64U, // sead::LookAtCamera::doUpdateMatrix
        0x00121BF4U, // GameCamera call-site LR
        0x00712450U, // EventMgr*
        0x00709DF8U, // StageMgr*
        0x0070FB60U, // PlayerMgr*
        0x00708998U, // CameraMgr*
        0x006C57FCU, // GameCamera vtable
        0x006E3498U, // CameraQuake vtable
        0x0070B728U, // EventFlagMgr*
        0x007142F8U, // UiMgr*
        0x006F1A4CU, // FieldMap vtable
        0x006F1864U, // PauseMenu::vtable[20]
        0x00442F50U, // PauseMenu::calc
        0x0057447CU, // PauseMenu::canTogglePause
        0x00519348U, // UiMgr::openPauseMenu
        0x0051C8F0U, // UiMgr::closePauseMenu
        0x0066CCE8U, // StateMgr<PauseMenu>::changeState
        0x0066D0B4U, // StateMgr<FieldMap>::changeState
        0x0066C880U, // StateMgr<MainSystem>::changeState
        0x0058DC2CU, // UiMgr::canOpenMenu
        0x00290734U, // PlayerMgr::tryUseBell
        0x00446D24U, // FieldMap::placePinAnimated
        0x00448998U, // FieldMap::refreshPinStock
        0x00446AE4U, // FieldMap::savePinsToPlayerData
        0x006EBB10U, // BorderPreloadTrigger::vtable
        0x004C60B4U, // BorderPreloadTrigger::calc
        0x006F2618U, // DungeonMap vtable
        0x00466DB0U, // DungeonMap::resetToPlayerFloor
        0x0066F714U, // StateMgr<Cm_SkipB>::changeState
        0x00712468U, // GameMgr*
        0x00711F50U, // SoundMgr*
        0x0014AE50U, // GameMgr::setPause
        0x004ECAD8U, // SoundMgr::enterItemMenu
        0x004EC9CCU, // SoundMgr::exitItemMenu
        0x0070B928U, // g_CullMgr
        0x006EF67CU, // CullMgr vtable
        0x00000000U, // FieldMap::calc (resolved dynamically from FieldMapVtable+0x0C)
        0x007111A8U, // PlayerAction descriptor table (178 entries, .data)
    },
    // Taiwan v0 (CTR-P-BZLZ, 0004000000115700)
    {
        AlbwBuildRegion::Taiwan,
        kAlbwEuNaKrTwSegments,
        {{
            {0x001312E4U, 0xE92D4FF0U},
            {0x0013147CU, 0xE12FFF32U},
            {0x001314B8U, 0xEB0B278EU},
            {0x00131804U, 0xE12FFF32U},
            {0x00132170U, 0xE12FFF32U},
            {0x002D416CU, 0xE59005F8U},
            {0x00351D18U, 0xE5900184U},
            {0x003FB2F8U, 0xE92D40F0U},
            {0x0055A594U, 0xE3510000U},
            {0x006E634CU, 0x0055A57CU},
        }},
        0x006E6344U, // RenderCameraStereo::vtable[6]
        0x0055A594U, // RenderCameraStereo::getCamera
        0x00131480U, // Path 1 Pre-Cull LR
        0x001315A8U, // Path 1 Post-Cull LR
        0x00131808U, // Path 2 Pre-Cull LR
        0x00132174U, // Path 2 Post-Cull LR
        0x006F5118U, // sead::LookAtCamera::vtable[4]
        0x0057DC8CU, // sead::LookAtCamera::doUpdateMatrix
        0x00121BF4U, // GameCamera call-site LR
        0x00712450U, // EventMgr*
        0x00709DF8U, // StageMgr*
        0x0070FB60U, // PlayerMgr*
        0x00708998U, // CameraMgr*
        0x006C57FCU, // GameCamera vtable
        0x006E3498U, // CameraQuake vtable
        0x0070B728U, // EventFlagMgr*
        0x007142F8U, // UiMgr*
        0x006F1A4CU, // FieldMap vtable
        0x006F1864U, // PauseMenu::vtable[20]
        0x00442DDCU, // PauseMenu::calc
        0x005742A4U, // PauseMenu::canTogglePause
        0x00519170U, // UiMgr::openPauseMenu
        0x0051C718U, // UiMgr::closePauseMenu
        0x0066CB10U, // StateMgr<PauseMenu>::changeState
        0x0066CEDCU, // StateMgr<FieldMap>::changeState
        0x0066C6A8U, // StateMgr<MainSystem>::changeState
        0x0058DA54U, // UiMgr::canOpenMenu
        0x002904F0U, // PlayerMgr::tryUseBell
        0x00446BB8U, // FieldMap::placePinAnimated
        0x0044882CU, // FieldMap::refreshPinStock
        0x00446978U, // FieldMap::savePinsToPlayerData
        0x006EBB10U, // BorderPreloadTrigger::vtable
        0x004C5EDCU, // BorderPreloadTrigger::calc
        0x006F2618U, // DungeonMap vtable
        0x00466C48U, // DungeonMap::resetToPlayerFloor
        0x0066F53CU, // StateMgr<Cm_SkipB>::changeState
        0x00712468U, // GameMgr*
        0x00711F50U, // SoundMgr*
        0x0014AE50U, // GameMgr::setPause
        0x004EC900U, // SoundMgr::enterItemMenu
        0x004EC7F4U, // SoundMgr::exitItemMenu
        0x0070B928U, // g_CullMgr
        0x006EF67CU, // CullMgr vtable
        0x00000000U, // FieldMap::calc (resolved dynamically from FieldMapVtable+0x0C)
        0x007111A8U, // PlayerAction descriptor table (178 entries, .data)
    },
}};

static_assert(StarboardCtr::ValidateBuildSignatureTable(kAlbwKnownBuilds, 6U, true),
              "kAlbwKnownBuilds must have strictly ascending immutable .text/.rodata signatures with >=6 word separation");

} // namespace StarboardTitle

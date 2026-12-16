#pragma once

#include "ctr_title_profile.h"
#include "starboard_title_hooks.h"

namespace StarboardTitle {

inline Sm3dlNativeGame::CtrTitleProfile SelectProfile(std::optional<uint64_t> titleId) {
    auto p = Sm3dlNativeGame::GenericTitleProfile(titleId);
    p.Name = "albw";
    // True 16:9 widescreen top screen + toggleable centered bottom-screen overlay
    // (auto-open on File Select, auto-hidden entering gameplay; Minus toggles Map/Overlay,
    // ZL opens Gear, ZR opens Items, Right-Stick + A taps/drags when docked).
    p.SingleScreen = false;
    p.WidescreenUpperScreen = true;
    p.BottomScreenPictureInPicture = true;
    p.BottomScreenCornerTopRight = true;
    p.FpsCounterTopLeft = true;
    p.BottomScreenCenteredOverlay = true;
    p.BottomScreenAutoHideAfterBoot = true;
    p.BottomScreenOverlayMinBootDraws = 10U;
    p.ZlZrAsShoulders = false;
    p.OverlayZlTab = {80U, 224U, "Gear", 160U, 224U, true};
    p.OverlayZrTab = {240U, 224U, "Items", 160U, 224U, true};
    // Native single-screen HUD extraction: lift Rupees and equipped X/Y/B item
    // badges off the lower screen into a clean horizontal top-right bar during play.
    p.LowerHudMinLowerDraws = 8U;
    // Rupees (N_Rupee_00: [252..320, 0..34]) -> top-right corner of 16:9.
    p.AddLowerHudRegion({252.0F, 0.0F, 320.0F, 34.0F, 72.0F, 36.0F, 0.0F, 0.0F,
                         320.0F, 2.0F, 394.0F, 6.0F, 0.95F, 1.0F, false});
    // B (Sword) slot (P_Bbtn_00: [270..320, 168..215]) -> rightmost button below Rupees.
    p.AddLowerHudRegion({270.0F, 168.0F, 320.0F, 215.0F, 52.0F, 52.0F, 0.0F, 0.0F,
                         317.0F, 172.0F, 394.0F, 37.0F, 1.02F, 1.0F, false});
    // Y item slot (P_Ybtn_00: [252..326, 104..173], 64x64) -> left of B, matched circle diameter.
    p.AddLowerHudRegion({252.0F, 104.0F, 326.0F, 173.0F, 74.0F, 72.0F, 0.0F, 0.0F,
                         324.0F, 107.0F, 356.0F, 39.0F, 0.60F, 1.0F, false});
    // X item slot (P_Xbtn_00: [252..326, 36..107], 64x64) -> left of Y, matched circle diameter.
    p.AddLowerHudRegion({252.0F, 36.0F, 326.0F, 107.0F, 74.0F, 72.0F, 0.0F, 0.0F,
                         324.0F, 42.0F, 316.0F, 39.0F, 0.60F, 1.0F, false});
    p.ReserveItemShortcut = {};
    p.MapCharacterShortcut = {};
    p.MapWorldTabShortcut = false;
    p.RightStickTurnsCamera = false;
    p.CrouchJumpBuffer = false;
    p.ForegroundSpinSlices = 8U;
    return p;
}

inline void RegisterTitleHooks() noexcept {
    StarboardCtr::TitleHooks h{};
    h.Identity.Slug = "albw";
    h.Identity.DisplayName = "A Link Between Worlds";
    h.Identity.AppId = "albw_native_game";
    h.Identity.ConfigFilename = "albw_native_game.json";
    h.Identity.ControlsConfigFilename = "albw_controls.json";
    h.Identity.UiProfile = "albw";
    h.Identity.SwitchRootDir = "sdmc:/switch/albw";
    h.Identity.NroFilename = "albw.nro";
    h.Identity.PluginFilename = "albw_title_aot.so";
    h.Identity.WindowsPluginFilename = "albw_title_aot.dll";
    h.Identity.ProcessManifestFilename = "albw_native_process_manifest.json";
    h.Identity.DefaultUpdaterManifestUrl =
        "https://github.com/starboard-nx/albw-switch/releases/latest/download/albw-switch-release.json";
    h.Identity.PcSetupToolName = "albw-switch-setup";
    h.Identity.GameFontArchive = "EU/RegionBoot.szs";
    h.Identity.GameFontArchiveFallbacks = {"US/RegionBoot.szs", "JP/RegionBoot.szs", {}};
    h.Identity.TitleFontName = "@largest-font";
    h.Identity.TextFontName = "@largest-font";
    h.Identity.SmallFontName = "";
    // Hyrule emerald, parchment, and Triforce gold theme matching ALBW's UI.
    h.MenuTheme.Dim = StarboardCtr::PackRgba32(6, 14, 10, 130);
    h.MenuTheme.Shadow = StarboardCtr::PackRgba32(8, 20, 12, 135);
    h.MenuTheme.Rim = StarboardCtr::PackRgba32(218, 184, 86, 255);
    h.MenuTheme.Panel = StarboardCtr::PackRgba32(22, 54, 34, 246);
    h.MenuTheme.PanelLight = StarboardCtr::PackRgba32(30, 74, 46, 250);
    h.MenuTheme.Button = StarboardCtr::PackRgba32(38, 86, 54, 245);
    h.MenuTheme.ButtonSelected = StarboardCtr::PackRgba32(232, 242, 210, 255);
    h.MenuTheme.SelectRim = StarboardCtr::PackRgba32(236, 196, 76, 255);
    h.MenuTheme.TitleText = StarboardCtr::PackRgba32(248, 224, 126, 255);
    h.MenuTheme.Text = StarboardCtr::PackRgba32(242, 244, 228, 255);
    h.MenuTheme.SelectedText = StarboardCtr::PackRgba32(22, 52, 28, 255);
    h.MenuTheme.NoteText = StarboardCtr::PackRgba32(226, 234, 206, 255);
    h.MenuTheme.AccentOn = StarboardCtr::PackRgba32(52, 178, 76, 255);
    h.MenuTheme.AccentOff = StarboardCtr::PackRgba32(114, 128, 118, 255);
    h.MenuTheme.AccentOther = StarboardCtr::PackRgba32(44, 128, 218, 255);
    h.MenuTheme.UseMarioFontIcons = false;
    h.MenuTheme.BoldGameBodyFont = false;
    h.MenuTheme.TitleDropShadow = true;
    h.SelectProfile = &SelectProfile;
    h.InstallGraphicsDefaults = +[] {};
    h.EnableRightEyeSkip = false;
    h.EnableWidescreenFrustum = false;
    h.Native60Hz = true;
    h.UseNw4cViewMatrixUniforms = false;
    StarboardCtr::SetTitleHooks(h);
}

} // namespace StarboardTitle

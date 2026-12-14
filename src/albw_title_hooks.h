#pragma once

#include "ctr_title_profile.h"
#include "starboard_title_hooks.h"

namespace StarboardTitle {

inline Sm3dlNativeGame::CtrTitleProfile SelectProfile(std::optional<uint64_t> titleId) {
    auto p = Sm3dlNativeGame::GenericTitleProfile(titleId);
    p.Name = "albw";
    // Start Day-1 bring-up in picture-in-picture so the full lower screen is visible.
    p.SingleScreen = false;
    p.BottomScreenPictureInPicture = true;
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
    h.Identity.GameFontArchive = "";
    h.Identity.GameFontArchiveFallbacks = {};
    h.Identity.TitleFontName = "";
    h.Identity.TextFontName = "";
    h.Identity.SmallFontName = "";
    h.SelectProfile = &SelectProfile;
    h.InstallGraphicsDefaults = +[] {};
    h.EnableRightEyeSkip = false;
    h.EnableWidescreenFrustum = false;
    h.UseNw4cViewMatrixUniforms = false;
    StarboardCtr::SetTitleHooks(h);
}

} // namespace StarboardTitle

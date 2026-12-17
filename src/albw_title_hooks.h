#pragma once

#include "ctr_title_profile.h"
#include "starboard_title_hooks.h"

#include <array>

namespace StarboardTitle {

// Strictly sorted DSP waveform fingerprints mapped to generic HD Rumble
// tactile presets (zero game audio data or symbol names).
inline constexpr std::array<StarboardCtr::DspHapticRule, 67> kAlbwDspHaptics{{
    {0x011f4834dd5df845ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.80F, 160U},
    {0x0152c929dd94a170ULL, StarboardCtr::HdRumblePreset::DamageHit, 0.90F, 120U},
    {0x053deca432d69ac5ULL, StarboardCtr::HdRumblePreset::WarpShimmer, 0.72F, 140U},
    {0x07ace18eb5d43f02ULL, StarboardCtr::HdRumblePreset::Explosion, 0.95F, 95U},
    {0x07f84cffde4c42ffULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.80F, 160U},
    {0x0a0a8a33aed01ecaULL, StarboardCtr::HdRumblePreset::WallClink, 0.66F, 55U},
    {0x0f6a0885a3bb821eULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.80F, 160U},
    {0x0fb2d68b267f3ceaULL, StarboardCtr::HdRumblePreset::CrispSnap, 0.58F, 45U},
    {0x10cf0b7dbd170479ULL, StarboardCtr::HdRumblePreset::DamageHit, 0.90F, 120U},
    {0x131f0ecf2fb9f1b3ULL, StarboardCtr::HdRumblePreset::DamageHit, 0.90F, 120U},
    {0x1376f0cee4969727ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.80F, 160U},
    {0x1676352307cd2365ULL, StarboardCtr::HdRumblePreset::HeavyThud, 0.88F, 90U},
    {0x18782c65f5a17152ULL, StarboardCtr::HdRumblePreset::HeavyThud, 0.88F, 90U},
    {0x1c30e6abbf2186e4ULL, StarboardCtr::HdRumblePreset::Explosion, 0.95F, 95U},
    {0x1c737d6d25f12915ULL, StarboardCtr::HdRumblePreset::CrispSnap, 0.58F, 45U},
    {0x1ce45611f477fdc0ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.74F, 55U},
    {0x2251abd4c79f256eULL, StarboardCtr::HdRumblePreset::HeavyThud, 0.88F, 90U},
    {0x35893121f3493db3ULL, StarboardCtr::HdRumblePreset::WallClink, 0.66F, 55U},
    {0x397366aa7e1b5aceULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.74F, 55U},
    {0x3a78860af80d026eULL, StarboardCtr::HdRumblePreset::Explosion, 0.95F, 95U},
    {0x3bfb225ae5ff5a3eULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.74F, 55U},
    {0x3d6d6c225ee6d3a8ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.74F, 55U},
    {0x3ffc6b4652d009e7ULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.80F, 60U},
    {0x44a98a29e97a2a4fULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.74F, 55U},
    {0x4603d75cf6c1bd54ULL, StarboardCtr::HdRumblePreset::CrispSnap, 0.58F, 45U},
    {0x47c029ed61284fbbULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.74F, 55U},
    {0x49ce5baab5de33d6ULL, StarboardCtr::HdRumblePreset::HeavyThud, 0.88F, 90U},
    {0x5377b2959d0eba54ULL, StarboardCtr::HdRumblePreset::DamageHit, 0.90F, 120U},
    {0x53e530f7dead8216ULL, StarboardCtr::HdRumblePreset::WallClink, 0.66F, 55U},
    {0x58c11fb36566a97bULL, StarboardCtr::HdRumblePreset::WarpShimmer, 0.72F, 140U},
    {0x5dae8d0664aee203ULL, StarboardCtr::HdRumblePreset::DamageHit, 0.90F, 120U},
    {0x619a3ddf3f9621c3ULL, StarboardCtr::HdRumblePreset::WallClink, 0.66F, 55U},
    {0x61b4f275b938a1f8ULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.80F, 60U},
    {0x61f4d6af3324579fULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.80F, 160U},
    {0x626da14a6cdfe6b4ULL, StarboardCtr::HdRumblePreset::DamageHit, 0.90F, 120U},
    {0x64136a6e435667b2ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.74F, 55U},
    {0x6422a1e6e30d15bdULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.80F, 60U},
    {0x697c0dffe3899731ULL, StarboardCtr::HdRumblePreset::DamageHit, 0.90F, 120U},
    {0x6cdc2da4f9cb3651ULL, StarboardCtr::HdRumblePreset::CrispSnap, 0.58F, 45U},
    {0x7ac1caa98d0209b5ULL, StarboardCtr::HdRumblePreset::DamageHit, 0.90F, 120U},
    {0x8be73e73a5b0ac99ULL, StarboardCtr::HdRumblePreset::HeavyThud, 0.88F, 90U},
    {0x8d2df33bfa396efbULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.80F, 60U},
    {0x8e2f69af7c3e8e8fULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.80F, 60U},
    {0x8e3e03d05d77be86ULL, StarboardCtr::HdRumblePreset::DamageHit, 0.90F, 120U},
    {0x9bdffc5f960b6ffcULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.80F, 160U},
    {0x9faceca0bb632747ULL, StarboardCtr::HdRumblePreset::CrispSnap, 0.58F, 45U},
    {0xa421fa2060ddecceULL, StarboardCtr::HdRumblePreset::CoinSparkle, 0.48F, 35U},
    {0xa85a5b6a82766a8aULL, StarboardCtr::HdRumblePreset::CrispSnap, 0.58F, 45U},
    {0xaaeb6c7acc46d918ULL, StarboardCtr::HdRumblePreset::DamageHit, 0.90F, 120U},
    {0xb2de4323b10fa3e2ULL, StarboardCtr::HdRumblePreset::CrispSnap, 0.58F, 45U},
    {0xb3393ee9bca28b74ULL, StarboardCtr::HdRumblePreset::WarpShimmer, 0.72F, 140U},
    {0xb4ada02cee3a64f2ULL, StarboardCtr::HdRumblePreset::CoinSparkle, 0.48F, 35U},
    {0xbcf124603fd0e3adULL, StarboardCtr::HdRumblePreset::HeavyThud, 0.88F, 90U},
    {0xc829f67ca3863b91ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.80F, 160U},
    {0xcb77a89fb93151bbULL, StarboardCtr::HdRumblePreset::DamageHit, 0.90F, 120U},
    {0xcf4b9ad95134d310ULL, StarboardCtr::HdRumblePreset::DamageHit, 0.90F, 120U},
    {0xd059e6d0e283a5cbULL, StarboardCtr::HdRumblePreset::CrispSnap, 0.58F, 45U},
    {0xd4d58bc763968031ULL, StarboardCtr::HdRumblePreset::CoinSparkle, 0.48F, 35U},
    {0xdf6431896a3958f8ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.80F, 160U},
    {0xe0de6645e1ff8e28ULL, StarboardCtr::HdRumblePreset::CrispSnap, 0.58F, 45U},
    {0xe11c54692be70768ULL, StarboardCtr::HdRumblePreset::LightTap, 0.42F, 55U},
    {0xe7578d739956f894ULL, StarboardCtr::HdRumblePreset::DamageHit, 0.90F, 120U},
    {0xe85ec592e4a0a072ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.74F, 55U},
    {0xe96780895e75c7bcULL, StarboardCtr::HdRumblePreset::DamageHit, 0.90F, 120U},
    {0xebde7ddc7f8a097cULL, StarboardCtr::HdRumblePreset::HeavyThud, 0.88F, 90U},
    {0xf130ef983ac24c7cULL, StarboardCtr::HdRumblePreset::WallClink, 0.66F, 55U},
    {0xf426b1eee6597f1cULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.74F, 55U},
}};

static_assert([]() constexpr {
    for (size_t i = 1U; i < kAlbwDspHaptics.size(); ++i) {
        if (kAlbwDspHaptics[i - 1U].WaveformHash >= kAlbwDspHaptics[i].WaveformHash) {
            return false;
        }
    }
    return true;
}(), "kAlbwDspHaptics must be strictly sorted ascending by WaveformHash");

inline Sm3dlNativeGame::CtrTitleProfile SelectProfile(std::optional<uint64_t> titleId) {
    auto p = Sm3dlNativeGame::GenericTitleProfile(titleId);
    p.Name = "albw";
    // Link's Awakening (Switch)-inspired 16:9 widescreen layout:
    //  - Top-left safe area (3.75% margin): Energy gauge + Heart containers
    //  - Top-right safe area (3.75% margin): Rupees + compact X / Y / B badges
    //  - Bottom-right (optional): cropped corner minimap (auto-hides during dialogue)
    //  - Centred themed Switch modal: Minus = Map, ZL = Gear, ZR = Items, Start = Menu
    p.WidescreenUpperScreen = true;
    p.BottomScreenPictureInPicture = true;
    p.BottomScreenCornerTopRight = false;
    p.FpsCounterTopLeft = false;
    p.BottomScreenCenteredOverlay = true;
    p.BottomScreenAutoHideAfterBoot = true;
    p.BottomScreenOverlayMinBootDraws = 10U;
    p.ZlZrAsShoulders = false;
    p.OverlayBaseTabLabel = "Map";
    p.OverlayZlTab = {80U, 224U, "Gear", 160U, 224U, true};
    p.OverlayZrTab = {240U, 224U, "Items", 160U, 224U, true};
    p.OverlayStartOpensModal = false;
    p.OverlayStyledModalChrome = true;
    p.FilterSkipsRightEye = true;
    // Cropped corner minimap excludes the bottom [216..240] Gear/Items tab bar
    // while keeping the live map and Rupee/item badges visible in corner mode.
    p.CornerMinimap = {2U, 2U, 318U, 215U, 0.27F, true, true};

    // Upper-screen HUD relocation into the true 16:9 top-left 3.75% safe area.
    // Energy/stamina gauge ([5.0..36.9, 146.9..238.4], height 59.9..91.5 including
    // drop shadow and drain masks) -> top-left corner (16, 9). MinDrawHeight = 45
    // keeps it completely disjoint from heart draws (height <= 34) before the
    // Energy gauge is unlocked.
    p.AddUpperHudRegion({2.0F, 144.0F, 39.0F, 242.0F, 42.0F, 100.0F, 0.0F, 45.0F,
                         7.4F, 152.9F, 16.0F, 9.0F, 0.72F, -1.0F, false, true, true, false});
    // Heart containers (row 1, row 2 above at [202.8..218.8], 3.5px specular glint,
    // and 29.7px pulsing outer halo) -> beside Energy gauge at (40, 22) when unlocked,
    // and automatically flush at x = 16.6 before the Energy gauge is unlocked.
    p.AddUpperHudRegion({2.0F, 196.0F, 198.0F, 246.0F, 196.0F, 42.0F, 0.0F, 0.0F,
                         38.3F, 218.8F, 40.0F, 22.0F, 0.84F, -1.0F, false, true, true, false});

    // Native single-screen HUD extraction: lift Rupees and equipped X/Y/B item
    // badges off the lower screen into a Switch-proportioned top-right cluster
    // flush-right at x = 384 (3.75% safe area).
    p.LowerHudMinLowerDraws = 8U;
    // Rupees (N_Rupee_00: [252..320, 0..34]) -> top-right safe corner (384, 9).
    p.AddLowerHudRegion({252.0F, 0.0F, 320.0F, 34.0F, 72.0F, 36.0F, 0.0F, 0.0F,
                         320.0F, 2.0F, 384.0F, 9.0F, 0.85F, 1.0F, false, true});
    // B (Sword) slot (P_Bbtn_00: [270..320, 168..215]) -> flush-right below Rupees.
    p.AddLowerHudRegion({270.0F, 168.0F, 320.0F, 215.0F, 52.0F, 52.0F, 0.0F, 0.0F,
                         314.4F, 172.0F, 384.0F, 37.0F, 0.92F, 1.0F, false, true});
    // Y item slot (P_Ybtn_00: [252..326, 104..173], 64x64) -> left of B, matched diameter.
    p.AddLowerHudRegion({252.0F, 104.0F, 326.0F, 173.0F, 74.0F, 72.0F, 0.0F, 0.0F,
                         324.0F, 107.0F, 352.0F, 39.0F, 0.54F, 1.0F, false, true});
    // X item slot (P_Xbtn_00: [252..326, 36..107], 64x64) -> left of Y, matched diameter.
    p.AddLowerHudRegion({252.0F, 36.0F, 326.0F, 107.0F, 74.0F, 72.0F, 0.0F, 0.0F,
                         324.0F, 42.0F, 316.0F, 39.0F, 0.54F, 1.0F, false, true});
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
    h.Identity.MinCompatibleShaderRecipeVersion = 2U;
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
    // Hyrule canopy emerald, deep forest slate, and antique Triforce gold theme.
    h.MenuTheme.Dim = StarboardCtr::PackRgba32(4, 10, 7, 154);
    h.MenuTheme.Shadow = StarboardCtr::PackRgba32(2, 8, 5, 170);
    h.MenuTheme.Rim = StarboardCtr::PackRgba32(218, 182, 84, 245);
    h.MenuTheme.Panel = StarboardCtr::PackRgba32(22, 52, 34, 252);
    h.MenuTheme.PanelLight = StarboardCtr::PackRgba32(27, 62, 41, 255);
    h.MenuTheme.Button = StarboardCtr::PackRgba32(30, 68, 44, 255);
    h.MenuTheme.ButtonSelected = StarboardCtr::PackRgba32(38, 86, 56, 255);
    h.MenuTheme.SelectRim = StarboardCtr::PackRgba32(236, 198, 82, 255);
    h.MenuTheme.TitleText = StarboardCtr::PackRgba32(248, 224, 128, 255);
    h.MenuTheme.Text = StarboardCtr::PackRgba32(236, 240, 224, 255);
    h.MenuTheme.SelectedText = StarboardCtr::PackRgba32(255, 252, 238, 255);
    h.MenuTheme.NoteText = StarboardCtr::PackRgba32(188, 206, 178, 255);
    h.MenuTheme.AccentOn = StarboardCtr::PackRgba32(54, 192, 96, 255);
    h.MenuTheme.AccentOff = StarboardCtr::PackRgba32(54, 82, 64, 255);
    h.MenuTheme.AccentOther = StarboardCtr::PackRgba32(228, 184, 70, 255);
    h.MenuTheme.TabInactive = StarboardCtr::PackRgba32(16, 40, 26, 235);
    h.MenuTheme.TabInactiveText = StarboardCtr::PackRgba32(174, 196, 168, 235);
    h.MenuTheme.Divider = StarboardCtr::PackRgba32(218, 182, 84, 62);
    h.MenuTheme.Sidebar = StarboardCtr::PackRgba32(15, 39, 25, 254);
    h.MenuTheme.SidebarActive = StarboardCtr::PackRgba32(31, 74, 48, 255);
    h.MenuTheme.SidebarText = StarboardCtr::PackRgba32(174, 196, 168, 235);
    h.MenuTheme.SidebarActiveText = StarboardCtr::PackRgba32(248, 228, 146, 255);
    h.MenuTheme.FooterBg = StarboardCtr::PackRgba32(16, 40, 26, 255);
    h.MenuTheme.ControlSurface = StarboardCtr::PackRgba32(15, 38, 24, 255);
    h.MenuTheme.ControlSurfaceSelected = StarboardCtr::PackRgba32(22, 54, 35, 255);
    h.MenuTheme.ControlText = StarboardCtr::PackRgba32(244, 236, 204, 255);
    h.MenuTheme.BadgeBg = StarboardCtr::PackRgba32(240, 234, 210, 255);
    h.MenuTheme.BadgeBorder = StarboardCtr::PackRgba32(18, 42, 26, 255);
    h.MenuTheme.ThumbFill = StarboardCtr::PackRgba32(252, 248, 234, 255);
    h.MenuTheme.UseMarioFontIcons = false;
    h.MenuTheme.UseGameTitleFont = false;
    h.MenuTheme.BoldGameBodyFont = false;
    h.MenuTheme.TitleDropShadow = true;
    h.SelectProfile = &SelectProfile;
    h.EnableRightEyeSkip = false;
    h.EnableWidescreenFrustum = false;
    h.Native60Hz = true;
    h.UseNw4cViewMatrixUniforms = false;
    h.ShowMiiSettings = false;
    h.DspHaptics = kAlbwDspHaptics;
    StarboardCtr::SetTitleHooks(h);
}

} // namespace StarboardTitle

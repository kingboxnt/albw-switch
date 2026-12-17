#pragma once

#include "albw_runtime_hooks.h"
#include "albw_texture_cosmetics.h"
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

inline constexpr uint32_t kAlbwHidA = 1U << 0U;
inline constexpr uint32_t kAlbwHidStart = 1U << 3U;

inline constexpr std::array<StarboardCtr::TitleSettingRowSpec, 4> kAlbwSettingsRows{{
    kAlbwDisplayControlSettingRows[0],
    kAlbwDisplayControlSettingRows[1],
    kAlbwCosmeticSettingRows[0],
    kAlbwCosmeticSettingRows[1],
}};

inline void OnAlbwSettingChanged(std::string_view key, int valueIndex) noexcept {
    OnAlbwRuntimeSettingChanged(key, valueIndex);
    OnAlbwCosmeticSettingChanged(key, valueIndex);
}

[[nodiscard]] inline StarboardCtr::TitleSettingsProvider MakeAlbwSettingsProvider() noexcept {
    StarboardCtr::TitleSettingsProvider provider{};
    provider.Rows = kAlbwSettingsRows;
    provider.OnSettingChanged = &OnAlbwSettingChanged;
    return provider;
}

inline Sm3dlNativeGame::CtrTitleProfile SelectProfile(std::optional<uint64_t> titleId) {
    using Sm3dl::Renderer::UiOverlayAnchor;
    using Sm3dl::Renderer::UiOverlayLayoutSpec;
    using Sm3dlNativeGame::CtrTitleProfile;
    using Sm3dlNativeGame::HudDialogReaction;
    using Sm3dlNativeGame::LowerScreenAutoAction;
    using Sm3dlNativeGame::UpperHudAction;

    auto p = Sm3dlNativeGame::GenericTitleProfile(titleId);
    p.Name = "albw";
    // Link's Awakening (Switch)-inspired 16:9 widescreen layout:
    //  - Top-left safe area (3.75% margin): Energy gauge + Heart containers
    //  - Top-right safe area (3.75% margin): compact [X] / [Y] slots + Rupees
    //  - Bottom-right (optional): cropped corner minimap (auto-hides during
    //    dialogue and blank/empty lower screens)
    //  - Non-occluding Switch modals: Minus = centered Map, ZL = left-split Gear,
    //    ZR = right-split Items so upper-screen descriptions remain 100% visible
    p.WidescreenUpperScreen = true;
    p.BottomScreenPictureInPicture = true;
    p.BottomScreenCornerTopRight = false;
    p.FpsCounterTopLeft = false;
    p.BottomScreenCenteredOverlay = true;
    p.BottomScreenAutoHideAfterBoot = true;
    p.BottomScreenOverlayMinBootDraws = 10U;
    p.ZlZrAsShoulders = false;
    p.OverlayBaseTabLabel = "Map";
    p.OverlayBaseLayout = {UiOverlayAnchor::Center, 0.76F, 0.025F, 0.020F, 1.0F};
    p.OverlayBootLayout = {UiOverlayAnchor::Center, 0.76F, 0.025F, 0.020F, 1.0F};
    p.OverlayZlTab = {
        80U, 224U, "Gear", 160U, 224U, true,
        UiOverlayLayoutSpec{UiOverlayAnchor::SplitLeft, 0.72F, 0.025F, 0.020F, 1.0F},
        0U, 212U, 159U, 240U,
        100U, 212U, 220U, 240U,
    };
    p.OverlayZrTab = {
        240U, 224U, "Items", 160U, 224U, true,
        UiOverlayLayoutSpec{UiOverlayAnchor::SplitRight, 0.72F, 0.025F, 0.020F, 1.0F},
        161U, 212U, 320U, 240U,
        100U, 212U, 220U, 240U,
    };
    p.OverlayStartOpensModal = false;
    p.OverlayStyledModalChrome = true;
    p.FilterSkipsRightEye = true;
    // Cropped corner minimap excludes the bottom [216..240] Gear/Items tab bar
    // and auto-hides cleanly when dialogue is active or the lower screen is blank
    // (Title, Opening Story, Cucco Rush, loading fades).
    p.CornerMinimap = {2U, 2U, 318U, 215U, 0.27F, true, true, 8U, true};

    // Upper-screen HUD relocation into the true 16:9 top-left 3.75% safe area
    // (flush to y = 9.0, matching Link's Awakening on Nintendo Switch).
    // Auto-hides cleanly when a top-of-screen dialogue/shop box appears.
    // Energy/stamina gauge full frame, drop shadow, and highlights ([5.0..36.9,
    // 146.9..238.4], height 59.9..91.5) -> top-left corner (16, 9).
    {
        CtrTitleProfile::UpperHudRegion r{};
        r.SrcLeft = 2.0F; r.SrcTop = 144.0F; r.SrcRight = 39.0F; r.SrcBottom = 242.0F;
        r.MaxDrawWidth = 42.0F; r.MaxDrawHeight = 100.0F; r.MinDrawHeight = 45.0F;
        r.AnchorX = 7.4F; r.AnchorY = 152.9F; r.TargetX = 16.0F; r.TargetY = 9.0F;
        r.Scale = 0.65F; r.WideSide = -1.0F;
        r.SuppressDuringWideOverlay = false;
        r.DialogReaction = HudDialogReaction::HideOnTopDialog;
        p.AddUpperHudRegion(r);
    }
    // Energy/stamina gauge drained purple liquid quads ([11.4..29.3, 162.9..222.8],
    // width 16..18, height 0.1..59.9 as stamina depletes).
    {
        CtrTitleProfile::UpperHudRegion r{};
        r.SrcLeft = 9.0F; r.SrcTop = 160.0F; r.SrcRight = 31.0F; r.SrcBottom = 226.0F;
        r.MaxDrawWidth = 22.0F; r.MaxDrawHeight = 66.0F; r.MinDrawWidth = 14.0F;
        r.AnchorX = 7.4F; r.AnchorY = 152.9F; r.TargetX = 16.0F; r.TargetY = 9.0F;
        r.Scale = 0.65F; r.WideSide = -1.0F;
        r.SuppressDuringWideOverlay = false;
        r.DialogReaction = HudDialogReaction::HideOnTopDialog;
        p.AddUpperHudRegion(r);
    }
    // Heart containers row 2 (hearts 11..20, [38.3..182, 202.8..218.8]) -> sits
    // directly beneath row 1 at (37, 22).
    {
        CtrTitleProfile::UpperHudRegion r{};
        r.SrcLeft = 34.0F; r.SrcTop = 196.0F; r.SrcRight = 198.0F; r.SrcBottom = 220.0F;
        r.MaxDrawWidth = 164.0F; r.MaxDrawHeight = 22.0F;
        r.AnchorX = 38.3F; r.AnchorY = 202.8F; r.TargetX = 37.0F; r.TargetY = 22.0F;
        r.Scale = 0.74F; r.WideSide = -1.0F;
        r.SuppressDuringWideOverlay = false;
        r.DialogReaction = HudDialogReaction::HideOnTopDialog;
        p.AddUpperHudRegion(r);
    }
    // Heart containers row 1 (hearts 1..10, specular glint, and pulsing halo,
    // [10.4..182, 211.8..241.8]) -> flush to top safe margin at (37, 9).
    {
        CtrTitleProfile::UpperHudRegion r{};
        r.SrcLeft = 2.0F; r.SrcTop = 210.0F; r.SrcRight = 198.0F; r.SrcBottom = 246.0F;
        r.MaxDrawWidth = 196.0F; r.MaxDrawHeight = 38.0F;
        r.AnchorX = 38.3F; r.AnchorY = 218.8F; r.TargetX = 37.0F; r.TargetY = 9.0F;
        r.Scale = 0.74F; r.WideSide = -1.0F;
        r.SuppressDuringWideOverlay = false;
        r.DialogReaction = HudDialogReaction::HideOnTopDialog;
        p.AddUpperHudRegion(r);
    }
    // Suppress ALBW's transient top-right rolling Rupee counter while the lifted
    // lower-screen Rupee counter is composed in the top-right corner (prevents
    // duplicate Rupee counters and [X]/[Y] flicker on pickup/shopping). Restores
    // automatically if the user turns HUD overlay off.
    {
        CtrTitleProfile::UpperHudRegion r{};
        r.SrcLeft = 270.0F; r.SrcTop = -4.0F; r.SrcRight = 404.0F; r.SrcBottom = 38.0F;
        r.MaxDrawWidth = 136.0F; r.MaxDrawHeight = 42.0F;
        r.Action = UpperHudAction::Suppress;
        r.RequiresLowerHudComposed = true;
        r.SuppressDuringWideOverlay = false;
        p.AddUpperHudRegion(r);
    }

    // Native single-screen HUD extraction (Link's Awakening Switch style):
    // compact [X] and [Y] assignable item circles flush to top-right (384, 9),
    // with compact Rupees tucked cleanly underneath at (384, 40.5). Fixed Sword
    // (B) stays off the overworld HUD and remains visible in the Map/Gear modal.
    p.LowerHudMinLowerDraws = 8U;
    // Y item slot (P_Ybtn_00: [252..326, 104..173], 64x64) -> flush top-right (384, 9).
    {
        CtrTitleProfile::LowerHudRegion r{};
        r.SrcLeft = 252.0F; r.SrcTop = 104.0F; r.SrcRight = 326.0F; r.SrcBottom = 173.0F;
        r.MaxDrawWidth = 74.0F; r.MaxDrawHeight = 72.0F;
        r.AnchorX = 317.5F; r.AnchorY = 107.0F; r.TargetX = 384.0F; r.TargetY = 9.0F;
        r.Scale = 0.48F; r.WideSide = 1.0F;
        r.YieldToUpperUi = true;
        r.YieldGroup = 1U;
        r.DialogReaction = HudDialogReaction::HideOnTopDialog;
        p.AddLowerHudRegion(r);
    }
    // X item slot (P_Xbtn_00: [252..326, 36..107], 64x64) -> directly left of Y (347, 9).
    {
        CtrTitleProfile::LowerHudRegion r{};
        r.SrcLeft = 252.0F; r.SrcTop = 36.0F; r.SrcRight = 326.0F; r.SrcBottom = 107.0F;
        r.MaxDrawWidth = 74.0F; r.MaxDrawHeight = 72.0F;
        r.AnchorX = 317.5F; r.AnchorY = 42.0F; r.TargetX = 347.0F; r.TargetY = 9.0F;
        r.Scale = 0.48F; r.WideSide = 1.0F;
        r.YieldToUpperUi = true;
        r.YieldGroup = 1U;
        r.DialogReaction = HudDialogReaction::HideOnTopDialog;
        p.AddLowerHudRegion(r);
    }
    // Rupees (N_Rupee_00: [252..320, 0..34]) -> compact counter tucked below [X][Y],
    // nudging cleanly down to bottom-right when a top dialogue/shop box opens.
    {
        CtrTitleProfile::LowerHudRegion r{};
        r.SrcLeft = 252.0F; r.SrcTop = 0.0F; r.SrcRight = 320.0F; r.SrcBottom = 34.0F;
        r.MaxDrawWidth = 72.0F; r.MaxDrawHeight = 36.0F;
        r.AnchorX = 320.0F; r.AnchorY = 2.0F; r.TargetX = 384.0F; r.TargetY = 40.5F;
        r.Scale = 0.65F; r.WideSide = 1.0F;
        r.YieldToUpperUi = true;
        r.DialogReaction = HudDialogReaction::NudgeOnTopDialog;
        r.DialogNudgeY = 168.0F;
        p.AddLowerHudRegion(r);
    }

    // Cutscene Skip quick-tap pill: keeps the black lower screen hidden while
    // surfacing a Switch-style "[+ / A] Skip" pill whenever the skip button appears,
    // with Start waking it cleanly on blank-lower cutscenes.
    {
        CtrTitleProfile::LowerQuickTapRule qt{};
        qt.ProbeLeft = 76.0F; qt.ProbeTop = 80.0F; qt.ProbeRight = 244.0F; qt.ProbeBottom = 160.0F;
        qt.MaxDrawWidth = 160.0F; qt.MaxDrawHeight = 72.0F;
        qt.MinTotalDraws = 2U; qt.MaxTotalDraws = 8U;
        qt.RequireNoLowerHudMatch = true;
        qt.TriggerButtonMask = kAlbwHidStart | kAlbwHidA;
        qt.ConsumeTriggerButtons = true;
        qt.TapX = 160U; qt.TapY = 120U;
        qt.HintKeyLabel = "+ / A";
        qt.HintLabel = "Skip";
        qt.WakeButtonMask = kAlbwHidStart;
        qt.WakeTapX = 160U; qt.WakeTapY = 120U;
        qt.EnterStreak = 2U; qt.ExitStreak = 3U;
        p.AddLowerQuickTapRule(qt);
    }

    // Automatic interactive modal for non-gameplay full lower-screen UIs where
    // the X/Y/Rupee gameplay column is absent (Irene's Warp Map, post-Save/Quit
    // File Select, Save/Game Over prompts): opens centered with B passthrough and
    // auto-closes cleanly on exit.
    {
        CtrTitleProfile::LowerScreenAutoModeRule modal{};
        modal.Action = LowerScreenAutoAction::AutoModal;
        modal.MinTexturedDraws = 10U;
        modal.RequireNoLowerHudMatch = true;
        modal.ModalLayout = {UiOverlayAnchor::Center, 0.76F, 0.025F, 0.020F, 1.0F};
        modal.EnterStreak = 4U;
        modal.ExitStreak = 5U;
        p.AddLowerAutoModeRule(modal);
    }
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
    h.Settings = MakeAlbwSettingsProvider();
    h.Cheats = MakeAlbwCheatsProvider();
    h.DspHaptics = kAlbwDspHaptics;
    h.TextureHashAliases = kAlbwTextureHashAliases;
    h.TextureColorTransform = MakeAlbwTextureColorTransformHooks();
    StarboardCtr::SetTitleHooks(h);
}

} // namespace StarboardTitle

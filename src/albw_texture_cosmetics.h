#pragma once

// A Link Between Worlds texture hash aliases and upload-time tunic/cap colour
// cosmetics for starboard-ctr.
//
// Keeps all per-title texture hashes, UV region masks, colour presets, and
// Appearance settings metadata isolated inside the game repository. Operates
// on decoded RGBA8 buffers (both native and HD texture packs) without ever
// modifying the alpha channel.

#include "starboard_title_hooks.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace StarboardTitle {

// Alternate -> canonical 64-bit texture hash aliases.
// Maps the cutscene Blue Mail texture to the gameplay Blue Mail texture so HD
// texture packs that only provide the gameplay variant cover cutscenes too.
inline constexpr std::array<StarboardCtr::TextureHashAlias, 1> kAlbwTextureHashAliases{{
    {0x7CCA6358E167A970ULL, 0xCA0D499E3BA8124EULL},
}};

static_assert([]() constexpr {
    for (size_t i = 0U; i < kAlbwTextureHashAliases.size(); ++i) {
        if (kAlbwTextureHashAliases[i].SourceHash == 0U ||
            kAlbwTextureHashAliases[i].CanonicalHash == 0U) {
            return false;
        }
        if (i > 0U &&
            kAlbwTextureHashAliases[i - 1U].SourceHash >= kAlbwTextureHashAliases[i].SourceHash) {
            return false;
        }
    }
    return true;
}(), "kAlbwTextureHashAliases must be non-zero and strictly sorted ascending by SourceHash");

enum class AlbwColorPreset : uint8_t {
    Default = 0U,
    Green = 1U,
    Blue = 2U,
    Red = 3U,
    Purple = 4U,
    Shadow = 5U,
    White = 6U,
    Gold = 7U,
    Pink = 8U,
    Orange = 9U,
    Cyan = 10U,
    Random = 11U,
    Count = 12U,
};

inline constexpr std::array<StarboardCtr::TitleSettingOption,
                            static_cast<size_t>(AlbwColorPreset::Count)>
    kAlbwColorOptions{{
        {"Default", std::nullopt, 0U},
        {"Classic Green", "green", StarboardCtr::PackRgba32(46U, 158U, 66U, 255U)},
        {"Zora Blue", "blue", StarboardCtr::PackRgba32(48U, 124U, 224U, 255U)},
        {"Goron Red", "red", StarboardCtr::PackRgba32(214U, 58U, 52U, 255U)},
        {"Royal Purple", "purple", StarboardCtr::PackRgba32(142U, 74U, 208U, 255U)},
        {"Shadow", "shadow", StarboardCtr::PackRgba32(52U, 56U, 68U, 255U)},
        {"Hero White", "white", StarboardCtr::PackRgba32(236U, 240U, 244U, 255U)},
        {"Triforce Gold", "gold", StarboardCtr::PackRgba32(232U, 186U, 54U, 255U)},
        {"Fairy Pink", "pink", StarboardCtr::PackRgba32(228U, 108U, 172U, 255U)},
        {"Sunset Orange", "orange", StarboardCtr::PackRgba32(232U, 126U, 44U, 255U)},
        {"Aqua Cyan", "cyan", StarboardCtr::PackRgba32(44U, 196U, 202U, 255U)},
        {"Random", "random", StarboardCtr::PackRgba32(218U, 138U, 224U, 255U)},
    }};

static_assert(kAlbwColorOptions[0].FileValue == std::nullopt &&
                  kAlbwColorOptions[0].SwatchRgba32 == 0U,
              "Default colour option must have no saved FileValue and zero SwatchRgba32");

inline constexpr std::array<StarboardCtr::TitleSettingRowSpec, 2> kAlbwCosmeticSettingRows{{
    {"tunic_color", "tunic_color", "ALBW_TUNIC_COLOR", "Tunic colour",
     "Change Link's tunic colour (works with native and HD textures)", kAlbwColorOptions,
     "Appearance"},
    {"cap_color", "cap_color", "ALBW_CAP_COLOR", "Cap colour",
     "Change Link's cap colour independently from the tunic", kAlbwColorOptions, "Appearance"},
}};

// The settings category those rows are in goes by the hero's name here, and
// carries a pointed cap of our own drawing: its outline, with the tip
// falling behind, and the line of the band.
inline constexpr std::array<float, 26> kAlbwCapIconOutline{
    -0.85F, 0.70F, -0.85F, 0.36F, -0.72F, -0.10F, -0.45F, -0.52F, -0.05F, -0.74F, 0.35F, -0.62F, 0.66F,
    -0.28F, 0.86F, 0.20F,  0.95F,  0.72F, 0.62F,  0.36F,  0.36F,  0.14F,  0.18F,  0.36F, 0.18F,  0.70F,
};
inline constexpr std::array<float, 4> kAlbwCapIconBrim{
    -0.85F, 0.36F, 0.18F, 0.36F,
};
inline constexpr std::array<StarboardCtr::TitleIconPath, 2> kAlbwCapIcon{{
    {kAlbwCapIconOutline, true, false},
    {kAlbwCapIconBrim, false, false},
}};
inline constexpr std::array<StarboardCtr::TitleSettingCategoryStyle, 1> kAlbwSettingCategoryStyles{{
    {"Appearance", "Link", "Choose the colours of Link's tunic and cap", kAlbwCapIcon},
}};

enum class AlbwBaseMail : uint8_t {
    Green = 0U,
    Blue = 1U,
    Red = 2U,
};

enum class AlbwRecolorKind : uint8_t {
    MainModel3D = 0U,
    FlatBody = 1U,
    FlatHead = 2U,
    IconTunic = 3U,
};

struct AlbwRecolorTexture {
    uint64_t Hash = 0U;
    AlbwRecolorKind Kind = AlbwRecolorKind::MainModel3D;
    AlbwBaseMail BaseMail = AlbwBaseMail::Green;
};

// Complete verified table of hero cloth, wall-merge, gear/map icon, and mail
// pickup textures across EUR/USA/JPN releases. Strictly sorted ascending by
// Hash for O(log N) lookup.
inline constexpr std::array<AlbwRecolorTexture, 56> kAlbwRecolorTextures{{
    {0x0093608A42115263ULL, AlbwRecolorKind::FlatBody, AlbwBaseMail::Blue},
    {0x0560890C9A2F0230ULL, AlbwRecolorKind::FlatBody, AlbwBaseMail::Green},
    {0x0B4830CEEC65FBA8ULL, AlbwRecolorKind::MainModel3D, AlbwBaseMail::Red},
    {0x0C3104DFD68CF3E4ULL, AlbwRecolorKind::FlatHead, AlbwBaseMail::Red},
    {0x0E4B5FC7B5F29923ULL, AlbwRecolorKind::FlatHead, AlbwBaseMail::Red},
    {0x103F10C8C61521B7ULL, AlbwRecolorKind::IconTunic, AlbwBaseMail::Green},
    {0x20513FCB868C1B03ULL, AlbwRecolorKind::IconTunic, AlbwBaseMail::Green},
    {0x21C372583FF8399EULL, AlbwRecolorKind::FlatHead, AlbwBaseMail::Green},
    {0x27B7D7B44AE34276ULL, AlbwRecolorKind::IconTunic, AlbwBaseMail::Blue},
    {0x31B85D4414A0C079ULL, AlbwRecolorKind::FlatBody, AlbwBaseMail::Blue},
    {0x40352C59103EE8D3ULL, AlbwRecolorKind::FlatHead, AlbwBaseMail::Green},
    {0x405182E2272ADB9BULL, AlbwRecolorKind::FlatBody, AlbwBaseMail::Red},
    {0x40B2F58123824CA2ULL, AlbwRecolorKind::FlatBody, AlbwBaseMail::Red},
    {0x530826FA251C03EBULL, AlbwRecolorKind::IconTunic, AlbwBaseMail::Green},
    {0x54D36F5545AEB26AULL, AlbwRecolorKind::FlatHead, AlbwBaseMail::Green},
    {0x553E0F8364323F04ULL, AlbwRecolorKind::IconTunic, AlbwBaseMail::Red},
    {0x5875D6CAA469FB9DULL, AlbwRecolorKind::IconTunic, AlbwBaseMail::Red},
    {0x58C918207312E25CULL, AlbwRecolorKind::FlatBody, AlbwBaseMail::Red},
    {0x62A70EE8FBADC7B6ULL, AlbwRecolorKind::FlatBody, AlbwBaseMail::Blue},
    {0x6446565F4AC05920ULL, AlbwRecolorKind::FlatBody, AlbwBaseMail::Green},
    {0x68CD6F5EA4450441ULL, AlbwRecolorKind::IconTunic, AlbwBaseMail::Red},
    {0x75BEB4D080999EEFULL, AlbwRecolorKind::IconTunic, AlbwBaseMail::Blue},
    {0x77ADADE58E0EEE61ULL, AlbwRecolorKind::MainModel3D, AlbwBaseMail::Red},
    {0x7CCA6358E167A970ULL, AlbwRecolorKind::MainModel3D, AlbwBaseMail::Blue},
    {0x7FA65CC68AD0E538ULL, AlbwRecolorKind::MainModel3D, AlbwBaseMail::Green},
    {0x82A5ED0FACD2F29FULL, AlbwRecolorKind::FlatBody, AlbwBaseMail::Red},
    {0x8BA6C0184FC47258ULL, AlbwRecolorKind::FlatHead, AlbwBaseMail::Red},
    {0x92D6B5E768AA8E91ULL, AlbwRecolorKind::IconTunic, AlbwBaseMail::Red},
    {0x9945760350EE11B9ULL, AlbwRecolorKind::IconTunic, AlbwBaseMail::Red},
    {0x997117CE0E7965A1ULL, AlbwRecolorKind::FlatBody, AlbwBaseMail::Blue},
    {0x9F577FF8C313AD65ULL, AlbwRecolorKind::FlatHead, AlbwBaseMail::Blue},
    {0xA3E60626E4B13F47ULL, AlbwRecolorKind::FlatHead, AlbwBaseMail::Green},
    {0xB2486C395F4433C6ULL, AlbwRecolorKind::FlatHead, AlbwBaseMail::Green},
    {0xB5D176EED7604A5FULL, AlbwRecolorKind::FlatBody, AlbwBaseMail::Red},
    {0xBBC34FDF1A81150BULL, AlbwRecolorKind::FlatHead, AlbwBaseMail::Red},
    {0xC32005903F1342F7ULL, AlbwRecolorKind::FlatBody, AlbwBaseMail::Red},
    {0xC9574B59CAF12D5BULL, AlbwRecolorKind::FlatBody, AlbwBaseMail::Blue},
    {0xCA0D499E3BA8124EULL, AlbwRecolorKind::MainModel3D, AlbwBaseMail::Blue},
    {0xCC550DB55FE8A40CULL, AlbwRecolorKind::FlatHead, AlbwBaseMail::Blue},
    {0xCC9EA0A496FC82F2ULL, AlbwRecolorKind::IconTunic, AlbwBaseMail::Blue},
    {0xCD2F0FD690FBB692ULL, AlbwRecolorKind::FlatHead, AlbwBaseMail::Blue},
    {0xD118E43664D0C869ULL, AlbwRecolorKind::IconTunic, AlbwBaseMail::Blue},
    {0xD12615EBCE100E6EULL, AlbwRecolorKind::FlatBody, AlbwBaseMail::Green},
    {0xD3769D513A81DBDCULL, AlbwRecolorKind::FlatHead, AlbwBaseMail::Green},
    {0xD4872FCA1DF66940ULL, AlbwRecolorKind::FlatHead, AlbwBaseMail::Blue},
    {0xD4E5ED5F4648E4DCULL, AlbwRecolorKind::IconTunic, AlbwBaseMail::Blue},
    {0xD5EBA8487FF850DCULL, AlbwRecolorKind::MainModel3D, AlbwBaseMail::Green},
    {0xD8534061E668A368ULL, AlbwRecolorKind::FlatHead, AlbwBaseMail::Red},
    {0xD8915317ACB06735ULL, AlbwRecolorKind::FlatHead, AlbwBaseMail::Blue},
    {0xE1EF7DFD7682CA57ULL, AlbwRecolorKind::FlatHead, AlbwBaseMail::Red},
    {0xE2C2B9DB0726DF63ULL, AlbwRecolorKind::FlatBody, AlbwBaseMail::Blue},
    {0xE3AF933A80D33D5AULL, AlbwRecolorKind::FlatBody, AlbwBaseMail::Green},
    {0xF12BC628451AB39AULL, AlbwRecolorKind::FlatBody, AlbwBaseMail::Green},
    {0xF23CF5D751D955E2ULL, AlbwRecolorKind::IconTunic, AlbwBaseMail::Green},
    {0xF8CFB3C879726A11ULL, AlbwRecolorKind::FlatBody, AlbwBaseMail::Green},
    {0xFAAF14C4F7F044E4ULL, AlbwRecolorKind::FlatHead, AlbwBaseMail::Blue},
}};

static_assert([]() constexpr {
    for (size_t i = 0U; i < kAlbwRecolorTextures.size(); ++i) {
        if (kAlbwRecolorTextures[i].Hash == 0U) {
            return false;
        }
        if (i > 0U && kAlbwRecolorTextures[i - 1U].Hash >= kAlbwRecolorTextures[i].Hash) {
            return false;
        }
    }
    return true;
}(), "kAlbwRecolorTextures must be non-zero and strictly sorted ascending by Hash");

[[nodiscard]] constexpr bool IsAlbwCosmeticSettingKey(std::string_view key) noexcept {
    return key == "tunic_color" || key == "cap_color";
}

[[nodiscard]] inline const AlbwRecolorTexture* FindAlbwRecolorTextureByHash(
    uint64_t hash) noexcept {
    if (hash == 0U) {
        return nullptr;
    }
    const auto it = std::lower_bound(
        kAlbwRecolorTextures.begin(), kAlbwRecolorTextures.end(), hash,
        [](const AlbwRecolorTexture& entry, uint64_t target) noexcept {
            return entry.Hash < target;
        });
    if (it != kAlbwRecolorTextures.end() && it->Hash == hash) {
        return &(*it);
    }
    return nullptr;
}

[[nodiscard]] inline const AlbwRecolorTexture* FindAlbwRecolorTexture(
    uint64_t nativeHash, uint64_t legacyHash) noexcept {
    if (const auto* entry = FindAlbwRecolorTextureByHash(nativeHash)) {
        return entry;
    }
    if (legacyHash != 0U && legacyHash != nativeHash) {
        return FindAlbwRecolorTextureByHash(legacyHash);
    }
    return nullptr;
}

namespace detail {

[[nodiscard]] inline float SmoothStep(float edge0, float edge1, float x) noexcept {
    if (edge1 <= edge0) {
        return x >= edge1 ? 1.0F : 0.0F;
    }
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0F, 1.0F);
    return t * t * (3.0F - 2.0F * t);
}

[[nodiscard]] inline uint8_t FloatToU8(float value) noexcept {
    const float clamped = std::clamp(value, 0.0F, 1.0F);
    return static_cast<uint8_t>(clamped * 255.0F + 0.5F);
}

[[nodiscard]] inline float Rec601Luma(float r, float g, float b) noexcept {
    return 0.299F * r + 0.587F * g + 0.114F * b;
}

struct PureHueRgb {
    float R = 1.0F;
    float G = 0.0F;
    float B = 0.0F;
    float Luma = 0.299F;
};

[[nodiscard]] inline PureHueRgb HueToUnitRgb(float hueDeg) noexcept {
    float h = std::fmod(hueDeg, 360.0F);
    if (h < 0.0F) {
        h += 360.0F;
    }
    const float sector = h / 60.0F;
    const float frac = sector - std::floor(sector);
    const int idx = static_cast<int>(sector) % 6;
    PureHueRgb out{};
    switch (idx) {
    case 0:
        out.R = 1.0F;
        out.G = frac;
        out.B = 0.0F;
        break;
    case 1:
        out.R = 1.0F - frac;
        out.G = 1.0F;
        out.B = 0.0F;
        break;
    case 2:
        out.R = 0.0F;
        out.G = 1.0F;
        out.B = frac;
        break;
    case 3:
        out.R = 0.0F;
        out.G = 1.0F - frac;
        out.B = 1.0F;
        break;
    case 4:
        out.R = frac;
        out.G = 0.0F;
        out.B = 1.0F;
        break;
    default:
        out.R = 1.0F;
        out.G = 0.0F;
        out.B = 1.0F - frac;
        break;
    }
    out.Luma = Rec601Luma(out.R, out.G, out.B);
    return out;
}

struct ResolvedRecolorTarget {
    AlbwColorPreset Preset = AlbwColorPreset::Default;
    PureHueRgb HueRgb{};
    // Saturation of the dyed midtone texel (the texture's own median cloth
    // saturation maps to exactly this value).
    float TargetSat = 0.0F;
    bool Achromatic = false;
    // Rec.601 luma the texture's median cloth texel is dyed to. Lit: Link's
    // 3D model, whose combiner outputs 2 x lighting x texture. Flat: unlit
    // wall-merge and icon art, drawn 1:1.
    float MidLumaLit = 0.29F;
    float MidLumaFlat = 0.45F;
    // Fraction of the midtone kept at black (achromatic dyes only).
    float ShadeLift = 0.0F;
    // < 1 compresses shading about the midtone so bright warm dyes do not
    // sink to brown in the folds.
    float ShadeGamma = 1.0F;

    [[nodiscard]] bool Active() const noexcept { return Preset != AlbwColorPreset::Default; }
};

[[nodiscard]] inline ResolvedRecolorTarget ResolveTarget(AlbwColorPreset preset,
                                                         float randomHue,
                                                         float randomSat) noexcept {
    ResolvedRecolorTarget t{};
    t.Preset = preset;
    float hue = 0.0F;
    switch (preset) {
    case AlbwColorPreset::Default:
    case AlbwColorPreset::Count:
        t.Preset = AlbwColorPreset::Default;
        return t;
    case AlbwColorPreset::Green:
        hue = 131.0F;
        t.TargetSat = 0.85F;
        t.MidLumaLit = 0.29F;
        t.MidLumaFlat = 0.50F;
        break;
    case AlbwColorPreset::Blue:
        hue = 214.0F;
        t.TargetSat = 0.90F;
        t.MidLumaLit = 0.31F;
        t.MidLumaFlat = 0.38F;
        break;
    case AlbwColorPreset::Red:
        hue = 2.0F;
        t.TargetSat = 0.90F;
        t.MidLumaLit = 0.29F;
        t.MidLumaFlat = 0.34F;
        break;
    case AlbwColorPreset::Purple:
        hue = 270.0F;
        t.TargetSat = 0.75F;
        t.MidLumaLit = 0.34F;
        t.MidLumaFlat = 0.39F;
        break;
    case AlbwColorPreset::Shadow:
        hue = 222.0F;
        t.TargetSat = 0.12F;
        t.Achromatic = true;
        t.MidLumaLit = 0.17F;
        t.MidLumaFlat = 0.27F;
        t.ShadeLift = 0.27F;
        break;
    case AlbwColorPreset::White:
        hue = 210.0F;
        t.TargetSat = 0.06F;
        t.Achromatic = true;
        t.MidLumaLit = 0.68F;
        t.MidLumaFlat = 0.82F;
        t.ShadeLift = 0.72F;
        break;
    case AlbwColorPreset::Gold:
        hue = 45.5F;
        t.TargetSat = 0.90F;
        t.MidLumaLit = 0.56F;
        t.MidLumaFlat = 0.68F;
        t.ShadeGamma = 0.80F;
        break;
    case AlbwColorPreset::Pink:
        hue = 328.0F;
        t.TargetSat = 0.60F;
        t.MidLumaLit = 0.52F;
        t.MidLumaFlat = 0.54F;
        t.ShadeGamma = 0.80F;
        break;
    case AlbwColorPreset::Orange:
        hue = 26.0F;
        t.TargetSat = 0.88F;
        t.MidLumaLit = 0.49F;
        t.MidLumaFlat = 0.53F;
        t.ShadeGamma = 0.80F;
        break;
    case AlbwColorPreset::Cyan:
        hue = 182.0F;
        t.TargetSat = 0.82F;
        t.MidLumaLit = 0.52F;
        t.MidLumaFlat = 0.60F;
        t.ShadeGamma = 0.80F;
        break;
    case AlbwColorPreset::Random:
        hue = randomHue;
        t.TargetSat = std::clamp(randomSat, 0.50F, 0.95F);
        t.ShadeGamma = 0.85F;
        break;
    }
    t.HueRgb = HueToUnitRgb(hue);
    if (preset == AlbwColorPreset::Random) {
        // Value ~0.78 on lit cloth and ~0.88 on flat art, the brightness of
        // the game's own Blue and Red Mail, kept clear of neon greens.
        const float protoLuma = (1.0F - t.TargetSat) + t.TargetSat * t.HueRgb.Luma;
        t.MidLumaLit = std::clamp(0.78F * protoLuma, 0.29F, 0.52F);
        t.MidLumaFlat = std::clamp(0.88F * protoLuma, 0.34F, 0.68F);
    }
    return t;
}

[[nodiscard]] inline float ComputeClothMaskWeight(AlbwBaseMail baseMail,
                                                  float hueDeg,
                                                  float sat,
                                                  float val) noexcept {
    // Protect pure dark outlines / near-black pixels from taking colour tints.
    const float valWeight = SmoothStep(0.04F, 0.10F, val);
    if (valWeight <= 0.0F) {
        return 0.0F;
    }

    float hueWeight = 0.0F;
    float satWeight = 0.0F;
    switch (baseMail) {
    case AlbwBaseMail::Green:
        hueWeight = SmoothStep(58.0F, 75.0F, hueDeg) * (1.0F - SmoothStep(160.0F, 178.0F, hueDeg));
        satWeight = SmoothStep(0.16F, 0.28F, sat);
        break;
    case AlbwBaseMail::Blue:
        // Extended lower hue ramp covers both native Blue Mail (~219 deg) and
        // third-party HD Blue Mail repaints (~188-194 deg).
        hueWeight = SmoothStep(165.0F, 183.0F, hueDeg) * (1.0F - SmoothStep(252.0F, 270.0F, hueDeg));
        satWeight = SmoothStep(0.18F, 0.30F, sat);
        break;
    case AlbwBaseMail::Red: {
        const float signedHue = hueDeg >= 180.0F ? (hueDeg - 360.0F) : hueDeg;
        hueWeight =
            SmoothStep(-40.0F, -25.0F, signedHue) * (1.0F - SmoothStep(18.0F, 30.0F, signedHue));
        satWeight = SmoothStep(0.24F, 0.38F, sat);
        break;
    }
    }
    return hueWeight * satWeight * valWeight;
}

// Median Rec.601 luma and HSV saturation of one texture's cloth texels, so a
// dye is laid over the texture's own midtone whatever its art style (dark lit
// 3D cloth, pastel wall-merge art, bright icons, HD replacements).
struct ClothReference {
    float Luma = 0.29F;
    float Sat = 0.85F;
    bool Valid = false;
};

inline void RecolorPixelInPlace(uint8_t* pixel,
                                AlbwBaseMail baseMail,
                                const ResolvedRecolorTarget& target,
                                const ClothReference& ref,
                                float midLuma) noexcept {
    constexpr float kInv255 = 1.0F / 255.0F;
    const float r = static_cast<float>(pixel[0]) * kInv255;
    const float g = static_cast<float>(pixel[1]) * kInv255;
    const float b = static_cast<float>(pixel[2]) * kInv255;

    const float cMax = std::max({r, g, b});
    const float cMin = std::min({r, g, b});
    const float delta = cMax - cMin;
    if (cMax <= 1.0e-4F || delta <= 1.0e-4F) {
        return;
    }

    const float srcSat = delta / cMax;
    float hueDeg = 0.0F;
    if (cMax == r) {
        hueDeg = 60.0F * ((g - b) / delta);
        if (hueDeg < 0.0F) {
            hueDeg += 360.0F;
        }
    } else if (cMax == g) {
        hueDeg = 60.0F * (((b - r) / delta) + 2.0F);
    } else {
        hueDeg = 60.0F * (((r - g) / delta) + 4.0F);
    }

    const float weight = ComputeClothMaskWeight(baseMail, hueDeg, srcSat, cMax);
    if (weight <= 1.0e-4F) {
        return;
    }

    const float srcLuma = Rec601Luma(r, g, b);
    const float relSat = std::clamp(srcSat / ref.Sat, 0.0F, 1.25F);
    const float outSat =
        target.Achromatic ? target.TargetSat
                          : std::clamp(target.TargetSat * (0.45F + 0.55F * relSat), 0.0F, 1.0F);
    float shade = srcLuma / ref.Luma;
    if (target.ShadeGamma != 1.0F) {
        shade = std::pow(shade, target.ShadeGamma);
    }
    const float targetLuma = std::clamp(
        midLuma * (target.ShadeLift + (1.0F - target.ShadeLift) * shade), 0.0F, 1.0F);

    // HsvToRgb(targetHue, outSat, 1.0) = (1 - outSat) + outSat * HsvToRgb(targetHue, 1.0, 1.0).
    const float invSat = 1.0F - outSat;
    const float pr = invSat + outSat * target.HueRgb.R;
    const float pg = invSat + outSat * target.HueRgb.G;
    const float pb = invSat + outSat * target.HueRgb.B;
    const float protoLuma = std::max(1.0e-4F, invSat + outSat * target.HueRgb.Luma);

    float tr = 0.0F;
    float tg = 0.0F;
    float tb = 0.0F;
    if (targetLuma <= protoLuma) {
        const float scale = targetLuma / protoLuma;
        tr = pr * scale;
        tg = pg * scale;
        tb = pb * scale;
    } else {
        // Luminance-preserving highlight roll-off toward white keeps sunlit
        // folds smooth and monotonic without hard channel clipping.
        const float roll = (targetLuma - protoLuma) / std::max(1.0e-4F, 1.0F - protoLuma);
        tr = pr + (1.0F - pr) * roll;
        tg = pg + (1.0F - pg) * roll;
        tb = pb + (1.0F - pb) * roll;
    }

    pixel[0] = FloatToU8(r + (tr - r) * weight);
    pixel[1] = FloatToU8(g + (tg - g) * weight);
    pixel[2] = FloatToU8(b + (tb - b) * weight);
    // pixel[3] (alpha / specular) is intentionally never modified.
}

[[nodiscard]] inline uint64_t SplitMix64(uint64_t x) noexcept {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27U)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31U);
}

[[nodiscard]] inline uint64_t InitialRngSeed() noexcept {
    static std::atomic<uint64_t> sInstanceCounter{1U};
    const uint64_t count = sInstanceCounter.fetch_add(1U, std::memory_order_relaxed);
    const uint64_t ticks = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const uint64_t mixed = SplitMix64(ticks ^ (count * 0x9E3779B97F4A7C15ULL));
    return mixed != 0U ? mixed : 0xD1B54A32D192ED03ULL;
}

} // namespace detail

class AlbwTextureCosmetics {
public:
    AlbwTextureCosmetics() noexcept : mRngState(detail::InitialRngSeed()) {
        const auto [tunicHue, tunicSat] = RollVibrantRandom(0U);
        const auto [capHue, capSat] = RollVibrantRandom(tunicHue);
        mTunicSlot.store(PackSlotState({AlbwColorPreset::Default, tunicHue, tunicSat}),
                         std::memory_order_relaxed);
        mCapSlot.store(PackSlotState({AlbwColorPreset::Default, capHue, capSat}),
                       std::memory_order_relaxed);
    }

    [[nodiscard]] uint64_t Revision() const noexcept {
        return mRevision.load(std::memory_order_acquire);
    }

    [[nodiscard]] AlbwColorPreset TunicPreset() const noexcept {
        return UnpackSlotState(mTunicSlot.load(std::memory_order_acquire)).Preset;
    }

    [[nodiscard]] AlbwColorPreset CapPreset() const noexcept {
        return UnpackSlotState(mCapSlot.load(std::memory_order_acquire)).Preset;
    }

    [[nodiscard]] float TunicRandomHue() const noexcept {
        return static_cast<float>(
                   UnpackSlotState(mTunicSlot.load(std::memory_order_acquire)).RandomHueHundredths) *
               0.01F;
    }

    [[nodiscard]] float TunicRandomSat() const noexcept {
        return static_cast<float>(UnpackSlotState(mTunicSlot.load(std::memory_order_acquire))
                                      .RandomSatTenThousandths) *
               0.0001F;
    }

    [[nodiscard]] float CapRandomHue() const noexcept {
        return static_cast<float>(
                   UnpackSlotState(mCapSlot.load(std::memory_order_acquire)).RandomHueHundredths) *
               0.01F;
    }

    [[nodiscard]] float CapRandomSat() const noexcept {
        return static_cast<float>(UnpackSlotState(mCapSlot.load(std::memory_order_acquire))
                                      .RandomSatTenThousandths) *
               0.0001F;
    }

    void SetTunicPreset(AlbwColorPreset preset) noexcept {
        ApplyPreset(mTunicSlot, SanitizePreset(preset));
    }

    void SetCapPreset(AlbwColorPreset preset) noexcept {
        ApplyPreset(mCapSlot, SanitizePreset(preset));
    }

    void OnSettingChanged(std::string_view key, int valueIndex) noexcept {
        const AlbwColorPreset preset = PresetFromIndex(valueIndex);
        if (key == "tunic_color") {
            SetTunicPreset(preset);
        } else if (key == "cap_color") {
            SetCapPreset(preset);
        }
    }

    void Reset() noexcept {
        SetTunicPreset(AlbwColorPreset::Default);
        SetCapPreset(AlbwColorPreset::Default);
    }

    // Always returns true for every texture in kAlbwRecolorTextures (even when
    // both presets are Default) so GPU backends tag uploaded textures as
    // colour-transform-matched and hot-reload them immediately on change.
    [[nodiscard]] bool MatchesTexture(uint64_t nativeHash, uint64_t legacyHash) const noexcept {
        return FindAlbwRecolorTexture(nativeHash, legacyHash) != nullptr;
    }

    // False when both presets are Default so GPU upload paths skip allocating
    // temporary buffers and regenerating mipmaps while still tagging matched
    // textures for instant hot-reload when a preset changes later.
    [[nodiscard]] bool HasActiveTransform() const noexcept {
        const SlotState tunicState = UnpackSlotState(mTunicSlot.load(std::memory_order_acquire));
        const SlotState capState = UnpackSlotState(mCapSlot.load(std::memory_order_acquire));
        return tunicState.Preset != AlbwColorPreset::Default ||
               capState.Preset != AlbwColorPreset::Default;
    }

    void TransformRgba8(uint64_t nativeHash,
                        uint64_t legacyHash,
                        uint32_t width,
                        uint32_t height,
                        uint8_t* rgba8) const noexcept {
        if (rgba8 == nullptr || width == 0U || height == 0U) {
            return;
        }
        const AlbwRecolorTexture* entry = FindAlbwRecolorTexture(nativeHash, legacyHash);
        if (entry == nullptr) {
            return;
        }

        const SlotState tunicState = UnpackSlotState(mTunicSlot.load(std::memory_order_acquire));
        const SlotState capState = UnpackSlotState(mCapSlot.load(std::memory_order_acquire));

        const detail::ResolvedRecolorTarget tunicTarget = detail::ResolveTarget(
            tunicState.Preset,
            static_cast<float>(tunicState.RandomHueHundredths) * 0.01F,
            static_cast<float>(tunicState.RandomSatTenThousandths) * 0.0001F);
        const detail::ResolvedRecolorTarget capTarget = detail::ResolveTarget(
            capState.Preset,
            static_cast<float>(capState.RandomHueHundredths) * 0.01F,
            static_cast<float>(capState.RandomSatTenThousandths) * 0.0001F);

        const bool isMain = entry->Kind == AlbwRecolorKind::MainModel3D;
        const bool usesTunic = entry->Kind != AlbwRecolorKind::FlatHead;
        const bool usesCap = isMain || entry->Kind == AlbwRecolorKind::FlatHead;
        if (!(usesTunic && tunicTarget.Active()) && !(usesCap && capTarget.Active())) {
            return;
        }
        const detail::ClothReference ref =
            MeasureClothReference(width, height, rgba8, isMain, entry->BaseMail);
        if (!ref.Valid) {
            return;
        }

        switch (entry->Kind) {
        case AlbwRecolorKind::MainModel3D:
            TransformMainModel3D(width, height, rgba8, entry->BaseMail, tunicTarget, capTarget, ref);
            break;
        case AlbwRecolorKind::FlatBody:
        case AlbwRecolorKind::IconTunic:
            TransformWholeTexture(width, height, rgba8, entry->BaseMail, tunicTarget, ref);
            break;
        case AlbwRecolorKind::FlatHead:
            TransformWholeTexture(width, height, rgba8, entry->BaseMail, capTarget, ref);
            break;
        }
    }

private:
    struct SlotState {
        AlbwColorPreset Preset = AlbwColorPreset::Default;
        uint16_t RandomHueHundredths = 21400U;
        uint16_t RandomSatTenThousandths = 7600U;
    };

    [[nodiscard]] static constexpr AlbwColorPreset SanitizePreset(AlbwColorPreset preset) noexcept {
        return static_cast<uint8_t>(preset) < static_cast<uint8_t>(AlbwColorPreset::Count)
                   ? preset
                   : AlbwColorPreset::Default;
    }

    [[nodiscard]] static constexpr AlbwColorPreset PresetFromIndex(int valueIndex) noexcept {
        if (valueIndex < 0 || valueIndex >= static_cast<int>(AlbwColorPreset::Count)) {
            return AlbwColorPreset::Default;
        }
        return static_cast<AlbwColorPreset>(static_cast<uint8_t>(valueIndex));
    }

    [[nodiscard]] static constexpr uint64_t PackSlotState(SlotState s) noexcept {
        return static_cast<uint64_t>(static_cast<uint8_t>(s.Preset)) |
               (static_cast<uint64_t>(s.RandomHueHundredths) << 8U) |
               (static_cast<uint64_t>(s.RandomSatTenThousandths) << 24U);
    }

    [[nodiscard]] static constexpr SlotState UnpackSlotState(uint64_t bits) noexcept {
        SlotState s{};
        const uint8_t rawPreset = static_cast<uint8_t>(bits & 0xFFU);
        s.Preset = rawPreset < static_cast<uint8_t>(AlbwColorPreset::Count)
                       ? static_cast<AlbwColorPreset>(rawPreset)
                       : AlbwColorPreset::Default;
        s.RandomHueHundredths = static_cast<uint16_t>((bits >> 8U) & 0xFFFFU);
        if (s.RandomHueHundredths >= 36000U) {
            s.RandomHueHundredths = static_cast<uint16_t>(s.RandomHueHundredths % 36000U);
        }
        s.RandomSatTenThousandths = static_cast<uint16_t>((bits >> 24U) & 0xFFFFU);
        if (s.RandomSatTenThousandths > 10000U) {
            s.RandomSatTenThousandths = 7600U;
        }
        return s;
    }

    [[nodiscard]] uint64_t NextRandomU64() noexcept {
        uint64_t cur = mRngState.load(std::memory_order_relaxed);
        uint64_t next = 0U;
        do {
            uint64_t x = cur != 0U ? cur : 0x9E3779B97F4A7C15ULL;
            x ^= x >> 12U;
            x ^= x << 25U;
            x ^= x >> 27U;
            next = x;
        } while (!mRngState.compare_exchange_weak(cur, next, std::memory_order_relaxed));
        return next * 0x2545F4914F6CDD1DULL;
    }

    [[nodiscard]] std::pair<uint16_t, uint16_t> RollVibrantRandom(
        uint16_t previousHueHundredths) noexcept {
        const uint64_t r = NextRandomU64();
        uint16_t hueHundredths = static_cast<uint16_t>((r & 0xFFFFFFFFULL) % 36000ULL);
        const int diff = static_cast<int>(hueHundredths) - static_cast<int>(previousHueHundredths);
        const int absDiff = diff < 0 ? -diff : diff;
        const int wrapDiff = absDiff > 18000 ? (36000 - absDiff) : absDiff;
        if (wrapDiff < 2500) {
            // Golden-angle shift ensures consecutive Random picks stay visually distinct.
            hueHundredths = static_cast<uint16_t>((hueHundredths + 13750U) % 36000U);
        }
        // Vibrant non-muddy cloth saturation in [0.64, 0.88].
        const uint16_t satTenThousandths = static_cast<uint16_t>(6400U + ((r >> 32U) % 2401U));
        return {hueHundredths, satTenThousandths};
    }

    void ApplyPreset(std::atomic<uint64_t>& slot, AlbwColorPreset preset) noexcept {
        if (preset == AlbwColorPreset::Random) {
            uint64_t curBits = slot.load(std::memory_order_relaxed);
            SlotState next{};
            do {
                const SlotState prev = UnpackSlotState(curBits);
                next = prev;
                next.Preset = AlbwColorPreset::Random;
                const auto [hueHundredths, satTenThousandths] =
                    RollVibrantRandom(prev.RandomHueHundredths);
                next.RandomHueHundredths = hueHundredths;
                next.RandomSatTenThousandths = satTenThousandths;
            } while (!slot.compare_exchange_weak(curBits, PackSlotState(next),
                                                 std::memory_order_release,
                                                 std::memory_order_relaxed));
            mRevision.fetch_add(1U, std::memory_order_acq_rel);
            return;
        }

        uint64_t curBits = slot.load(std::memory_order_relaxed);
        while (true) {
            const SlotState prev = UnpackSlotState(curBits);
            if (prev.Preset == preset) {
                return;
            }
            SlotState next = prev;
            next.Preset = preset;
            if (slot.compare_exchange_weak(curBits, PackSlotState(next),
                                           std::memory_order_release,
                                           std::memory_order_relaxed)) {
                mRevision.fetch_add(1U, std::memory_order_acq_rel);
                return;
            }
        }
    }

    // Weighted median luma and saturation of the texels the cloth mask
    // selects. On Link's 3D model the alpha channel is a specular mask and the
    // rows above the tunic and the hem trim are skipped; everywhere else alpha
    // is coverage, so fully transparent texels do not count.
    [[nodiscard]] static detail::ClothReference MeasureClothReference(uint32_t width,
                                                                      uint32_t height,
                                                                      const uint8_t* rgba8,
                                                                      bool mainModel3D,
                                                                      AlbwBaseMail baseMail) noexcept {
        constexpr float kInv255 = 1.0F / 255.0F;
        constexpr float kTopSkipV = 0.53125F;
        constexpr float kBeltMinV = 202.0F / 256.0F;
        constexpr float kBeltMaxV = 213.0F / 256.0F;
        std::array<float, 256> lumaHist{};
        std::array<float, 256> satHist{};
        float total = 0.0F;
        const float invHeight = 1.0F / static_cast<float>(height);
        for (uint32_t y = 0U; y < height; ++y) {
            if (mainModel3D) {
                const float v = (static_cast<float>(y) + 0.5F) * invHeight;
                if (v < kTopSkipV || (v >= kBeltMinV && v <= kBeltMaxV)) {
                    continue;
                }
            }
            const uint8_t* px = rgba8 + (static_cast<size_t>(y) * static_cast<size_t>(width) * 4U);
            for (uint32_t x = 0U; x < width; ++x, px += 4U) {
                if (!mainModel3D && px[3] == 0U) {
                    continue;
                }
                const float r = static_cast<float>(px[0]) * kInv255;
                const float g = static_cast<float>(px[1]) * kInv255;
                const float b = static_cast<float>(px[2]) * kInv255;
                const float cMax = std::max({r, g, b});
                const float delta = cMax - std::min({r, g, b});
                if (cMax <= 1.0e-4F || delta <= 1.0e-4F) {
                    continue;
                }
                float hueDeg = 0.0F;
                if (cMax == r) {
                    hueDeg = 60.0F * ((g - b) / delta);
                    if (hueDeg < 0.0F) {
                        hueDeg += 360.0F;
                    }
                } else if (cMax == g) {
                    hueDeg = 60.0F * (((b - r) / delta) + 2.0F);
                } else {
                    hueDeg = 60.0F * (((r - g) / delta) + 4.0F);
                }
                const float sat = delta / cMax;
                const float weight = detail::ComputeClothMaskWeight(baseMail, hueDeg, sat, cMax);
                if (weight <= 1.0e-4F) {
                    continue;
                }
                lumaHist[detail::FloatToU8(detail::Rec601Luma(r, g, b))] += weight;
                satHist[detail::FloatToU8(sat)] += weight;
                total += weight;
            }
        }
        detail::ClothReference ref{};
        if (total <= 0.0F) {
            return ref;
        }
        const auto median = [total](const std::array<float, 256>& hist) noexcept {
            float acc = 0.0F;
            for (size_t i = 0U; i < hist.size(); ++i) {
                acc += hist[i];
                if (acc >= total * 0.5F) {
                    return static_cast<float>(i) * (1.0F / 255.0F);
                }
            }
            return 1.0F;
        };
        ref.Luma = std::clamp(median(lumaHist), 0.06F, 0.90F);
        ref.Sat = std::clamp(median(satHist), 0.20F, 1.0F);
        ref.Valid = true;
        return ref;
    }

    static void TransformWholeTexture(uint32_t width,
                                      uint32_t height,
                                      uint8_t* rgba8,
                                      AlbwBaseMail baseMail,
                                      const detail::ResolvedRecolorTarget& target,
                                      const detail::ClothReference& ref) noexcept {
        const size_t pixelCount = static_cast<size_t>(width) * static_cast<size_t>(height);
        for (size_t i = 0U; i < pixelCount; ++i) {
            detail::RecolorPixelInPlace(rgba8 + (i * 4U), baseMail, target, ref, target.MidLumaFlat);
        }
    }

    static void TransformMainModel3D(uint32_t width,
                                     uint32_t height,
                                     uint8_t* rgba8,
                                     AlbwBaseMail baseMail,
                                     const detail::ResolvedRecolorTarget& tunicTarget,
                                     const detail::ResolvedRecolorTarget& capTarget,
                                     const detail::ClothReference& ref) noexcept {
        constexpr float kTopSkipV = 0.53125F;            // 136 / 256 (hair/face/skin/undershirt)
        constexpr float kCapBandMinV = 152.0F / 256.0F;
        constexpr float kCapBandMinU = 0.5625F;          // 72 / 128
        constexpr float kCapMinV = 168.0F / 256.0F;
        constexpr float kDiagStartV = 200.0F / 256.0F;
        constexpr float kBeltMinV = 202.0F / 256.0F;
        constexpr float kBeltMaxV = 213.0F / 256.0F;

        const float invWidth = 1.0F / static_cast<float>(width);
        const float invHeight = 1.0F / static_cast<float>(height);
        const bool allowCapBand = (baseMail != AlbwBaseMail::Green);

        for (uint32_t y = 0U; y < height; ++y) {
            const float v = (static_cast<float>(y) + 0.5F) * invHeight;
            if (v < kTopSkipV) {
                continue;
            }

            const bool inBeltStrip = (v >= kBeltMinV && v <= kBeltMaxV);
            const bool inCapMainRows = (v >= kCapMinV);
            const bool inCapBandRows = (allowCapBand && v >= kCapBandMinV && v < kCapMinV);
            const bool rowHasTunic = tunicTarget.Active() && !inBeltStrip;
            const bool rowHasCap = capTarget.Active() && (inCapMainRows || inCapBandRows);
            if (!rowHasTunic && !rowHasCap) {
                continue;
            }

            const float splitU =
                (v <= kDiagStartV)
                    ? (71.0F / 128.0F)
                    : ((71.0F + (v * 256.0F - 200.0F) * (19.0F / 55.0F)) / 128.0F);

            uint8_t* const rowPtr =
                rgba8 + (static_cast<size_t>(y) * static_cast<size_t>(width) * 4U);

            for (uint32_t x = 0U; x < width; ++x) {
                const float u = (static_cast<float>(x) + 0.5F) * invWidth;
                if (u < splitU) {
                    if (rowHasTunic) {
                        detail::RecolorPixelInPlace(rowPtr + (static_cast<size_t>(x) * 4U),
                                                    baseMail, tunicTarget, ref,
                                                    tunicTarget.MidLumaLit);
                    }
                } else if (rowHasCap && (inCapMainRows || u >= kCapBandMinU)) {
                    detail::RecolorPixelInPlace(rowPtr + (static_cast<size_t>(x) * 4U),
                                                baseMail, capTarget, ref, capTarget.MidLumaLit);
                }
            }
        }
    }

    std::atomic<uint64_t> mRevision{1U};
    std::atomic<uint64_t> mTunicSlot{0U};
    std::atomic<uint64_t> mCapSlot{0U};
    std::atomic<uint64_t> mRngState{0U};
};

[[nodiscard]] inline AlbwTextureCosmetics& GlobalAlbwTextureCosmetics() noexcept {
    static AlbwTextureCosmetics instance{};
    return instance;
}

inline void OnAlbwCosmeticSettingChanged(std::string_view key, int valueIndex) noexcept {
    GlobalAlbwTextureCosmetics().OnSettingChanged(key, valueIndex);
}

[[nodiscard]] inline StarboardCtr::TextureColorTransformHooks
MakeAlbwTextureColorTransformHooks() noexcept {
    StarboardCtr::TextureColorTransformHooks hooks{};
    hooks.Revision = []() noexcept -> uint64_t {
        return GlobalAlbwTextureCosmetics().Revision();
    };
    hooks.MatchesTexture = [](uint64_t nativeHash, uint64_t legacyHash) noexcept -> bool {
        return GlobalAlbwTextureCosmetics().MatchesTexture(nativeHash, legacyHash);
    };
    hooks.TransformRgba8 = [](uint64_t nativeHash, uint64_t legacyHash, uint32_t width,
                              uint32_t height, uint8_t* rgba8) noexcept {
        GlobalAlbwTextureCosmetics().TransformRgba8(nativeHash, legacyHash, width, height, rgba8);
    };
    hooks.HasActiveTransform = []() noexcept -> bool {
        return GlobalAlbwTextureCosmetics().HasActiveTransform();
    };
    hooks.NeedsLegacyHash = false;
    return hooks;
}

[[nodiscard]] inline StarboardCtr::TitleSettingsProvider
MakeAlbwCosmeticSettingsProvider() noexcept {
    StarboardCtr::TitleSettingsProvider provider{};
    provider.Rows = kAlbwCosmeticSettingRows;
    provider.OnSettingChanged = &OnAlbwCosmeticSettingChanged;
    return provider;
}

} // namespace StarboardTitle

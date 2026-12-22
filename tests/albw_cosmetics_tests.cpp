#include "albw_texture_cosmetics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

using namespace StarboardTitle;

int gFailures = 0;

void Require(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++gFailures;
    }
}

struct Rgba {
    uint8_t R = 0U;
    uint8_t G = 0U;
    uint8_t B = 0U;
    uint8_t A = 255U;

    bool operator==(const Rgba& other) const noexcept = default;
};

Rgba GetPixel(const std::vector<uint8_t>& buf, uint32_t width, uint32_t x, uint32_t y) {
    const size_t off = (static_cast<size_t>(y) * static_cast<size_t>(width) + x) * 4U;
    return {buf[off + 0U], buf[off + 1U], buf[off + 2U], buf[off + 3U]};
}

void SetPixel(std::vector<uint8_t>& buf, uint32_t width, uint32_t x, uint32_t y, Rgba c) {
    const size_t off = (static_cast<size_t>(y) * static_cast<size_t>(width) + x) * 4U;
    buf[off + 0U] = c.R;
    buf[off + 1U] = c.G;
    buf[off + 2U] = c.B;
    buf[off + 3U] = c.A;
}

float Luma(Rgba c) {
    return (0.299F * static_cast<float>(c.R) + 0.587F * static_cast<float>(c.G) +
            0.114F * static_cast<float>(c.B)) /
           255.0F;
}

float Saturation(Rgba c) {
    const float r = static_cast<float>(c.R) / 255.0F;
    const float g = static_cast<float>(c.G) / 255.0F;
    const float b = static_cast<float>(c.B) / 255.0F;
    const float cMax = std::max({r, g, b});
    const float cMin = std::min({r, g, b});
    if (cMax <= 1.0e-4F) {
        return 0.0F;
    }
    return (cMax - cMin) / cMax;
}

float HueDegrees(Rgba c) {
    const float r = static_cast<float>(c.R) / 255.0F;
    const float g = static_cast<float>(c.G) / 255.0F;
    const float b = static_cast<float>(c.B) / 255.0F;
    const float cMax = std::max({r, g, b});
    const float cMin = std::min({r, g, b});
    const float delta = cMax - cMin;
    if (delta <= 1.0e-4F) {
        return 0.0F;
    }
    float h = 0.0F;
    if (cMax == r) {
        h = 60.0F * ((g - b) / delta);
        if (h < 0.0F) {
            h += 360.0F;
        }
    } else if (cMax == g) {
        h = 60.0F * (((b - r) / delta) + 2.0F);
    } else {
        h = 60.0F * (((r - g) / delta) + 4.0F);
    }
    return h;
}

float AngularDistanceDeg(float a, float b) {
    float diff = std::fabs(a - b);
    if (diff > 180.0F) {
        diff = 360.0F - diff;
    }
    return diff;
}

void TestTablesAndMetadata() {
    Require(kAlbwTextureHashAliases.size() == 1U, "expected 1 texture hash alias");
    Require(kAlbwTextureHashAliases[0].SourceHash == 0x7CCA6358E167A970ULL &&
                kAlbwTextureHashAliases[0].CanonicalHash == 0xCA0D499E3BA8124EULL,
            "cutscene Blue Mail aliases to gameplay Blue Mail");

    Require(kAlbwRecolorTextures.size() == 56U, "expected exactly 56 recolour textures");
    size_t mainCount = 0U;
    size_t flatBodyCount = 0U;
    size_t flatHeadCount = 0U;
    size_t iconCount = 0U;
    for (size_t i = 0U; i < kAlbwRecolorTextures.size(); ++i) {
        Require(kAlbwRecolorTextures[i].Hash != 0U, "recolour texture hash must be non-zero");
        if (i > 0U) {
            Require(kAlbwRecolorTextures[i - 1U].Hash < kAlbwRecolorTextures[i].Hash,
                    "kAlbwRecolorTextures must be strictly ascending and duplicate-free");
        }
        switch (kAlbwRecolorTextures[i].Kind) {
        case AlbwRecolorKind::MainModel3D:
            ++mainCount;
            break;
        case AlbwRecolorKind::FlatBody:
            ++flatBodyCount;
            break;
        case AlbwRecolorKind::FlatHead:
            ++flatHeadCount;
            break;
        case AlbwRecolorKind::IconTunic:
            ++iconCount;
            break;
        }
    }
    Require(mainCount == 6U, "expected 6 MainModel3D textures");
    Require(flatBodyCount == 18U, "expected 18 FlatBody textures");
    Require(flatHeadCount == 18U, "expected 18 FlatHead textures");
    Require(iconCount == 14U, "expected 14 IconTunic textures");

    // Verify every known hash across all four categories is discoverable.
    constexpr std::array<uint64_t, 56> kAllExpectedHashes{{
        0x7FA65CC68AD0E538ULL, 0xCA0D499E3BA8124EULL, 0x77ADADE58E0EEE61ULL,
        0xD5EBA8487FF850DCULL, 0x7CCA6358E167A970ULL, 0x0B4830CEEC65FBA8ULL,
        0xE3AF933A80D33D5AULL, 0x6446565F4AC05920ULL, 0xF12BC628451AB39AULL,
        0xF8CFB3C879726A11ULL, 0x0560890C9A2F0230ULL, 0xD12615EBCE100E6EULL,
        0x997117CE0E7965A1ULL, 0x62A70EE8FBADC7B6ULL, 0x31B85D4414A0C079ULL,
        0xC9574B59CAF12D5BULL, 0x0093608A42115263ULL, 0xE2C2B9DB0726DF63ULL,
        0x58C918207312E25CULL, 0xC32005903F1342F7ULL, 0x82A5ED0FACD2F29FULL,
        0xB5D176EED7604A5FULL, 0x405182E2272ADB9BULL, 0x40B2F58123824CA2ULL,
        0x21C372583FF8399EULL, 0xA3E60626E4B13F47ULL, 0xB2486C395F4433C6ULL,
        0x40352C59103EE8D3ULL, 0xD3769D513A81DBDCULL, 0x54D36F5545AEB26AULL,
        0xFAAF14C4F7F044E4ULL, 0xD8915317ACB06735ULL, 0xCD2F0FD690FBB692ULL,
        0xD4872FCA1DF66940ULL, 0x9F577FF8C313AD65ULL, 0xCC550DB55FE8A40CULL,
        0x0E4B5FC7B5F29923ULL, 0x0C3104DFD68CF3E4ULL, 0xD8534061E668A368ULL,
        0x8BA6C0184FC47258ULL, 0xE1EF7DFD7682CA57ULL, 0xBBC34FDF1A81150BULL,
        0x20513FCB868C1B03ULL, 0xD4E5ED5F4648E4DCULL, 0x92D6B5E768AA8E91ULL,
        0x103F10C8C61521B7ULL, 0xD118E43664D0C869ULL, 0x5875D6CAA469FB9DULL,
        0xF23CF5D751D955E2ULL, 0x75BEB4D080999EEFULL, 0x9945760350EE11B9ULL,
        0x530826FA251C03EBULL, 0xCC9EA0A496FC82F2ULL, 0x553E0F8364323F04ULL,
        0x27B7D7B44AE34276ULL, 0x68CD6F5EA4450441ULL,
    }};
    for (uint64_t h : kAllExpectedHashes) {
        Require(FindAlbwRecolorTextureByHash(h) != nullptr,
                "every verified ALBW recolour hash must be present");
    }

    Require(kAlbwColorOptions.size() == 12U, "expected 12 colour options");
    Require(kAlbwColorOptions[0].Name == "Default" &&
                !kAlbwColorOptions[0].FileValue.has_value() &&
                kAlbwColorOptions[0].SwatchRgba32 == 0U,
            "option 0 must be Default with nullopt FileValue and 0 swatch");
    for (size_t i = 1U; i < kAlbwColorOptions.size(); ++i) {
        Require(kAlbwColorOptions[i].FileValue.has_value() &&
                    !kAlbwColorOptions[i].FileValue->empty(),
                "non-default colour option must have non-empty FileValue");
        Require((kAlbwColorOptions[i].SwatchRgba32 >> 24U) == 255U,
                "non-default colour option swatch must be opaque");
    }

    Require(kAlbwCosmeticSettingRows.size() == 2U, "expected 2 cosmetic setting rows");
    Require(kAlbwCosmeticSettingRows[0].Key == "tunic_color" &&
                kAlbwCosmeticSettingRows[0].EnvVar == "ALBW_TUNIC_COLOR" &&
                kAlbwCosmeticSettingRows[0].Category == "Appearance" &&
                kAlbwCosmeticSettingRows[0].Options.size() == 12U,
            "tunic_color setting row matches specification");
    Require(kAlbwCosmeticSettingRows[1].Key == "cap_color" &&
                kAlbwCosmeticSettingRows[1].EnvVar == "ALBW_CAP_COLOR" &&
                kAlbwCosmeticSettingRows[1].Category == "Appearance" &&
                kAlbwCosmeticSettingRows[1].Options.size() == 12U,
            "cap_color setting row matches specification");

    // That category is shown under the hero's name with the cap icon.
    StarboardCtr::TitleSettingsProvider provider{};
    provider.CategoryStyles = kAlbwSettingCategoryStyles;
    Require(StarboardCtr::TitleSettingCategoryLabel(provider, "Appearance") == "Link" &&
                StarboardCtr::TitleSettingCategoryLabel(provider, "Display") == "Display",
            "the Appearance category is shown as Link and the others keep their names");
    const auto* style = StarboardCtr::FindTitleSettingCategoryStyle(provider, "Appearance");
    Require(style != nullptr && style->Icon.size() == 2U && style->Icon[0].Closed && !style->Icon[0].Filled &&
                style->Icon[0].Points.size() % 2U == 0U && style->Icon[1].Points.size() % 2U == 0U,
            "the category icon is an outline and a line");
    for (const StarboardCtr::TitleIconPath& path : style->Icon) {
        for (const float value : path.Points) {
            Require(value >= -1.0F && value <= 1.0F, "icon points stay inside the icon's square");
        }
    }
}

void TestMatchesTextureAndDefaultNoOp() {
    AlbwTextureCosmetics cosmetics{};
    Require(cosmetics.TunicPreset() == AlbwColorPreset::Default &&
                cosmetics.CapPreset() == AlbwColorPreset::Default,
            "cosmetics start at Default");

    // MatchesTexture MUST return true for all 56 hashes even at Default.
    for (const auto& entry : kAlbwRecolorTextures) {
        Require(cosmetics.MatchesTexture(entry.Hash, 0U),
                "MatchesTexture returns true for nativeHash even at Default");
        Require(cosmetics.MatchesTexture(0U, entry.Hash),
                "MatchesTexture falls back to legacyHash when nativeHash is 0");
    }
    Require(!cosmetics.MatchesTexture(0U, 0U), "MatchesTexture returns false for zero hashes");
    Require(!cosmetics.MatchesTexture(0xDEADBEEFCAFEBABEULL, 0U),
            "MatchesTexture returns false for unknown hash");
    Require(!cosmetics.MatchesTexture(0x7FA65CC68AD0E537ULL, 0x7FA65CC68AD0E539ULL),
            "MatchesTexture returns false for off-by-one hashes");

    // Null/zero guards must not crash.
    cosmetics.SetTunicPreset(AlbwColorPreset::Blue);
    cosmetics.TransformRgba8(0x7FA65CC68AD0E538ULL, 0U, 128U, 256U, nullptr);
    std::vector<uint8_t> tiny(16U, 0x5AU);
    cosmetics.TransformRgba8(0x7FA65CC68AD0E538ULL, 0U, 0U, 4U, tiny.data());
    cosmetics.TransformRgba8(0x7FA65CC68AD0E538ULL, 0U, 4U, 0U, tiny.data());
    cosmetics.TransformRgba8(0xDEADBEEFCAFEBABEULL, 0U, 2U, 2U, tiny.data());
    for (uint8_t b : tiny) {
        Require(b == 0x5AU, "null/zero/unknown TransformRgba8 leaves buffer untouched");
    }

    // Default preset must be a 100% bit-exact no-op on every texture kind.
    cosmetics.Reset();
    std::vector<uint8_t> buffer(128U * 256U * 4U);
    for (size_t i = 0U; i < buffer.size(); i += 4U) {
        buffer[i + 0U] = 46U;
        buffer[i + 1U] = 158U;
        buffer[i + 2U] = 66U;
        buffer[i + 3U] = static_cast<uint8_t>((i / 4U) & 0xFFU);
    }
    const std::vector<uint8_t> original = buffer;
    cosmetics.TransformRgba8(0x7FA65CC68AD0E538ULL, 0U, 128U, 256U, buffer.data());
    cosmetics.TransformRgba8(0xE3AF933A80D33D5AULL, 0U, 128U, 256U, buffer.data());
    cosmetics.TransformRgba8(0x21C372583FF8399EULL, 0U, 128U, 256U, buffer.data());
    cosmetics.TransformRgba8(0x20513FCB868C1B03ULL, 0U, 128U, 256U, buffer.data());
    Require(buffer == original, "Default preset is a bit-exact no-op on all texture kinds");
}

void RunMainModel3DResolutionTest(uint32_t width, uint32_t height, uint32_t scale) {
    constexpr uint64_t kGreenMainHash = 0x7FA65CC68AD0E538ULL;
    constexpr Rgba kGreenCloth{46U, 158U, 66U, 0xC3U};
    constexpr Rgba kSkin{246U, 206U, 170U, 0x37U};
    constexpr Rgba kBrownBelt{120U, 74U, 40U, 0x81U};
    constexpr Rgba kGoldTrim{230U, 188U, 56U, 0x55U};

    // Build a synthetic MainModel3D texture filled with Green cloth (and varied
    // specular alpha) everywhere, plus realistic skin/belt/trim regions.
    std::vector<uint8_t> base(static_cast<size_t>(width) * height * 4U);
    for (uint32_t y = 0U; y < height; ++y) {
        for (uint32_t x = 0U; x < width; ++x) {
            const uint8_t specAlpha = static_cast<uint8_t>(((x * 3U) ^ (y * 5U)) & 0xFFU);
            SetPixel(base, width, x, y, {kGreenCloth.R, kGreenCloth.G, kGreenCloth.B, specAlpha});
        }
    }
    // Paint skin/hair samples in top half (v < 0.53125), belt samples in
    // v in [202..213]/256, and gold trim in cap band.
    const uint32_t skinX = 32U * scale;
    const uint32_t skinY = 64U * scale;
    const uint32_t topGreenX = 40U * scale;
    const uint32_t topGreenY = 120U * scale;
    const uint32_t beltBrownX = 30U * scale;
    const uint32_t beltGreenX = 45U * scale;
    const uint32_t beltY = 207U * scale;
    const uint32_t goldTrimX = 96U * scale;
    const uint32_t goldTrimY = 160U * scale;
    const uint32_t tunic180X = 68U * scale;
    const uint32_t cap180X = 73U * scale;
    const uint32_t row180Y = 180U * scale;
    const uint32_t tunic250X = 86U * scale;
    const uint32_t cap250X = 91U * scale;
    const uint32_t row250Y = 250U * scale;

    SetPixel(base, width, skinX, skinY, kSkin);
    SetPixel(base, width, beltBrownX, beltY, kBrownBelt);
    SetPixel(base, width, goldTrimX, goldTrimY, kGoldTrim);

    // 1. Tunic = Blue, Cap = Default.
    {
        AlbwTextureCosmetics cosmetics{};
        cosmetics.SetTunicPreset(AlbwColorPreset::Blue);
        std::vector<uint8_t> buf = base;
        cosmetics.TransformRgba8(kGreenMainHash, 0U, width, height, buf.data());

        // Tunic pixels at both y=180 and diagonal y=250 turn Zora Blue.
        const Rgba t180 = GetPixel(buf, width, tunic180X, row180Y);
        const Rgba t250 = GetPixel(buf, width, tunic250X, row250Y);
        Require(t180.B > t180.G && t180.B > t180.R && AngularDistanceDeg(HueDegrees(t180), 214.0F) < 12.0F,
                "MainModel3D tunic pixel at y=180 shifts to Blue");
        Require(t250.B > t250.G && t250.B > t250.R && AngularDistanceDeg(HueDegrees(t250), 214.0F) < 12.0F,
                "MainModel3D tunic pixel left of diagonal at y=250 shifts to Blue");

        // Cap pixels at both y=180 and y=250 remain bit-exact Green.
        Require(GetPixel(buf, width, cap180X, row180Y) == GetPixel(base, width, cap180X, row180Y),
                "MainModel3D cap pixel at y=180 stays bit-exact when Cap is Default");
        Require(GetPixel(buf, width, cap250X, row250Y) == GetPixel(base, width, cap250X, row250Y),
                "MainModel3D cap pixel right of diagonal at y=250 stays bit-exact when Cap is Default");

        // Hair/skin (v < 0.53125), belt strip (both brown and green pixels!), and gold trim are bit-exact.
        Require(GetPixel(buf, width, skinX, skinY) == kSkin,
                "MainModel3D skin pixel (v < 0.53125) stays bit-exact");
        Require(GetPixel(buf, width, topGreenX, topGreenY) ==
                    GetPixel(base, width, topGreenX, topGreenY),
                "MainModel3D top region (v < 0.53125) is completely skipped");
        Require(GetPixel(buf, width, beltBrownX, beltY) == kBrownBelt,
                "MainModel3D brown belt stays bit-exact");
        Require(GetPixel(buf, width, beltGreenX, beltY) == GetPixel(base, width, beltGreenX, beltY),
                "MainModel3D belt UV cutout stays bit-exact even for green pixels");
        Require(GetPixel(buf, width, goldTrimX, goldTrimY) == kGoldTrim,
                "MainModel3D Green Mail cap trim stays bit-exact");

        // Specular alpha channel must NEVER be modified anywhere in the texture.
        bool alphaExact = true;
        for (size_t i = 3U; i < buf.size(); i += 4U) {
            if (buf[i] != base[i]) {
                alphaExact = false;
                break;
            }
        }
        Require(alphaExact, "MainModel3D specular alpha channel is 100% bit-exact (Tunic=Blue)");
    }

    // 2. Tunic = Default, Cap = Red.
    {
        AlbwTextureCosmetics cosmetics{};
        cosmetics.SetCapPreset(AlbwColorPreset::Red);
        std::vector<uint8_t> buf = base;
        cosmetics.TransformRgba8(kGreenMainHash, 0U, width, height, buf.data());

        // Cap pixels at both y=180 and y=250 turn Goron Red.
        const Rgba c180 = GetPixel(buf, width, cap180X, row180Y);
        const Rgba c250 = GetPixel(buf, width, cap250X, row250Y);
        Require(c180.R > c180.G && c180.R > c180.B && AngularDistanceDeg(HueDegrees(c180), 2.0F) < 12.0F,
                "MainModel3D cap pixel at y=180 shifts to Red");
        Require(c250.R > c250.G && c250.R > c250.B && AngularDistanceDeg(HueDegrees(c250), 2.0F) < 12.0F,
                "MainModel3D cap pixel right of diagonal at y=250 shifts to Red");

        // Tunic pixels stay bit-exact Green.
        Require(GetPixel(buf, width, tunic180X, row180Y) ==
                    GetPixel(base, width, tunic180X, row180Y),
                "MainModel3D tunic pixel at y=180 stays bit-exact when Tunic is Default");
        Require(GetPixel(buf, width, tunic250X, row250Y) ==
                    GetPixel(base, width, tunic250X, row250Y),
                "MainModel3D tunic pixel left of diagonal at y=250 stays bit-exact when Tunic is Default");
        Require(GetPixel(buf, width, goldTrimX, goldTrimY) == kGoldTrim,
                "Green Mail gold cap trim remains untouched when Cap is Red");

        bool alphaExact = true;
        for (size_t i = 3U; i < buf.size(); i += 4U) {
            if (buf[i] != base[i]) {
                alphaExact = false;
                break;
            }
        }
        Require(alphaExact, "MainModel3D specular alpha channel is 100% bit-exact (Cap=Red)");
    }

    // 3. Independent Tunic = Purple AND Cap = Cyan simultaneously.
    {
        AlbwTextureCosmetics cosmetics{};
        cosmetics.SetTunicPreset(AlbwColorPreset::Purple);
        cosmetics.SetCapPreset(AlbwColorPreset::Cyan);
        std::vector<uint8_t> buf = base;
        cosmetics.TransformRgba8(kGreenMainHash, 0U, width, height, buf.data());

        const Rgba t250 = GetPixel(buf, width, tunic250X, row250Y);
        const Rgba c250 = GetPixel(buf, width, cap250X, row250Y);
        Require(AngularDistanceDeg(HueDegrees(t250), 270.0F) < 12.0F,
                "Simultaneous recolour: tunic pixel turns Purple");
        Require(AngularDistanceDeg(HueDegrees(c250), 182.0F) < 12.0F,
                "Simultaneous recolour: cap pixel turns Cyan");
    }
}

void TestBlueAndRedBaseMailMainModel3D() {
    constexpr uint32_t kW = 128U;
    constexpr uint32_t kH = 256U;
    constexpr uint64_t kBlueDemoHash = 0x7CCA6358E167A970ULL;
    constexpr uint64_t kRedMainHash = 0x77ADADE58E0EEE61ULL;

    // Cutscene Blue Mail -> Classic Green tunic + Gold cap (including Blue cap band).
    {
        std::vector<uint8_t> buf(kW * kH * 4U);
        for (uint32_t y = 0U; y < kH; ++y) {
            for (uint32_t x = 0U; x < kW; ++x) {
                SetPixel(buf, kW, x, y, {48U, 124U, 224U, 0xA5U});
            }
        }
        AlbwTextureCosmetics cosmetics{};
        cosmetics.SetTunicPreset(AlbwColorPreset::Green);
        cosmetics.SetCapPreset(AlbwColorPreset::Gold);
        cosmetics.TransformRgba8(kBlueDemoHash, 0U, kW, kH, buf.data());

        const Rgba tunicPx = GetPixel(buf, kW, 40U, 180U);
        const Rgba capPx = GetPixel(buf, kW, 96U, 180U);
        const Rgba capBandPx = GetPixel(buf, kW, 96U, 160U);
        Require(AngularDistanceDeg(HueDegrees(tunicPx), 131.0F) < 12.0F && tunicPx.A == 0xA5U,
                "Blue Mail tunic recolours cleanly to Classic Green");
        Require(AngularDistanceDeg(HueDegrees(capPx), 44.5F) < 12.0F && capPx.A == 0xA5U,
                "Blue Mail cap recolours cleanly to Triforce Gold");
        Require(AngularDistanceDeg(HueDegrees(capBandPx), 44.5F) < 12.0F && capBandPx.A == 0xA5U,
                "Blue Mail cap band (v in [152..168)/256) follows Cap colour");
    }

    // Red Mail -> Aqua Cyan tunic + Royal Purple cap.
    {
        std::vector<uint8_t> buf(kW * kH * 4U);
        for (uint32_t y = 0U; y < kH; ++y) {
            for (uint32_t x = 0U; x < kW; ++x) {
                SetPixel(buf, kW, x, y, {214U, 58U, 52U, 0x4DU});
            }
        }
        AlbwTextureCosmetics cosmetics{};
        cosmetics.SetTunicPreset(AlbwColorPreset::Cyan);
        cosmetics.SetCapPreset(AlbwColorPreset::Purple);
        cosmetics.TransformRgba8(kRedMainHash, 0U, kW, kH, buf.data());

        const Rgba tunicPx = GetPixel(buf, kW, 40U, 180U);
        const Rgba capPx = GetPixel(buf, kW, 96U, 180U);
        const Rgba capBandPx = GetPixel(buf, kW, 96U, 160U);
        Require(AngularDistanceDeg(HueDegrees(tunicPx), 182.0F) < 12.0F && tunicPx.A == 0x4DU,
                "Red Mail tunic recolours cleanly to Aqua Cyan");
        Require(AngularDistanceDeg(HueDegrees(capPx), 270.0F) < 12.0F && capPx.A == 0x4DU,
                "Red Mail cap recolours cleanly to Royal Purple");
        Require(AngularDistanceDeg(HueDegrees(capBandPx), 270.0F) < 12.0F && capBandPx.A == 0x4DU,
                "Red Mail cap band follows Cap colour");
    }
}

void TestShadowAndWhiteContrast() {
    constexpr uint64_t kFlatBodyGreen = 0xE3AF933A80D33D5AULL;
    constexpr Rgba kDarkFold{22U, 82U, 32U, 255U};
    constexpr Rgba kMidFold{46U, 158U, 66U, 255U};
    constexpr Rgba kBrightFold{96U, 212U, 114U, 255U};

    auto runPreset = [&](AlbwColorPreset preset) {
        std::vector<uint8_t> buf(3U * 4U);
        SetPixel(buf, 3U, 0U, 0U, kDarkFold);
        SetPixel(buf, 3U, 1U, 0U, kMidFold);
        SetPixel(buf, 3U, 2U, 0U, kBrightFold);
        AlbwTextureCosmetics cosmetics{};
        cosmetics.SetTunicPreset(preset);
        cosmetics.TransformRgba8(kFlatBodyGreen, 0U, 3U, 1U, buf.data());
        return std::array<Rgba, 3>{GetPixel(buf, 3U, 0U, 0U), GetPixel(buf, 3U, 1U, 0U),
                                   GetPixel(buf, 3U, 2U, 0U)};
    };

    // Shadow: dark charcoal-slate cloth with readable folds, never crushed black.
    {
        const auto [dark, mid, bright] = runPreset(AlbwColorPreset::Shadow);
        Require(Luma(bright) > Luma(mid) + 0.04F && Luma(mid) > Luma(dark) + 0.04F,
                "Shadow preserves clear bright > mid > dark fold contrast");
        Require(std::max({dark.R, dark.G, dark.B}) >= 18U,
                "Shadow dark fold does not crush to pure black");
        Require(Luma(bright) < 0.45F && Saturation(mid) <= 0.22F,
                "Shadow stays dark charcoal-slate with low saturation");
    }

    // Hero White: bright silver-white cloth with crisp folds, never blown-out flat white.
    {
        const auto [dark, mid, bright] = runPreset(AlbwColorPreset::White);
        Require(Luma(bright) > Luma(mid) + 0.04F && Luma(mid) > Luma(dark) + 0.04F,
                "Hero White preserves clear bright > mid > dark fold contrast");
        Require(Luma(dark) > 0.55F && std::min({bright.R, bright.G, bright.B}) < 252U,
                "Hero White lifts luminance without blowing out folds to uniform 255");
        Require(Saturation(mid) <= 0.14F, "Hero White stays clean low-saturation silver-white");
    }
}

void TestFlatBodyFlatHeadAndIconRouting() {
    constexpr uint64_t kFlatBodyGreen = 0xE3AF933A80D33D5AULL;
    constexpr uint64_t kFlatHeadGreen = 0x21C372583FF8399EULL;
    constexpr uint64_t kFlatHeadRed = 0x0E4B5FC7B5F29923ULL;
    constexpr uint64_t kIconTunicGreen = 0x20513FCB868C1B03ULL;

    constexpr Rgba kGreenCloth{46U, 158U, 66U, 255U};
    constexpr Rgba kRedCloth{214U, 58U, 52U, 255U};
    constexpr Rgba kPeachSkin{246U, 210U, 174U, 255U};
    constexpr Rgba kBlondeHair{236U, 196U, 68U, 255U};
    constexpr Rgba kBrownBelt{122U, 78U, 42U, 255U};
    constexpr Rgba kDarkOutline{10U, 8U, 6U, 255U};
    constexpr Rgba kWhiteAccent{242U, 244U, 246U, 200U};

    // FlatBody follows Tunic only and protects brown belt / dark outline / white.
    {
        std::vector<uint8_t> base(4U * 4U);
        SetPixel(base, 4U, 0U, 0U, kGreenCloth);
        SetPixel(base, 4U, 1U, 0U, kBrownBelt);
        SetPixel(base, 4U, 2U, 0U, kDarkOutline);
        SetPixel(base, 4U, 3U, 0U, kWhiteAccent);

        AlbwTextureCosmetics cosmetics{};
        cosmetics.SetCapPreset(AlbwColorPreset::Red);
        std::vector<uint8_t> capOnly = base;
        cosmetics.TransformRgba8(kFlatBodyGreen, 0U, 4U, 1U, capOnly.data());
        Require(capOnly == base, "FlatBody ignores Cap colour changes");

        cosmetics.SetTunicPreset(AlbwColorPreset::Blue);
        std::vector<uint8_t> tunicBlue = base;
        cosmetics.TransformRgba8(kFlatBodyGreen, 0U, 4U, 1U, tunicBlue.data());
        Require(AngularDistanceDeg(HueDegrees(GetPixel(tunicBlue, 4U, 0U, 0U)), 214.0F) < 12.0F,
                "FlatBody follows Tunic colour");
        Require(GetPixel(tunicBlue, 4U, 1U, 0U) == kBrownBelt,
                "FlatBody preserves brown belt bit-exact");
        Require(GetPixel(tunicBlue, 4U, 2U, 0U) == kDarkOutline,
                "FlatBody preserves dark outline bit-exact");
        Require(GetPixel(tunicBlue, 4U, 3U, 0U) == kWhiteAccent,
                "FlatBody preserves white accent and alpha bit-exact");
    }

    // FlatHead follows Cap only and leaves skin & blonde hair untouched.
    {
        std::vector<uint8_t> base(4U * 4U);
        SetPixel(base, 4U, 0U, 0U, kGreenCloth);
        SetPixel(base, 4U, 1U, 0U, kPeachSkin);
        SetPixel(base, 4U, 2U, 0U, kBlondeHair);
        SetPixel(base, 4U, 3U, 0U, kDarkOutline);

        AlbwTextureCosmetics cosmetics{};
        cosmetics.SetTunicPreset(AlbwColorPreset::Purple);
        std::vector<uint8_t> tunicOnly = base;
        cosmetics.TransformRgba8(kFlatHeadGreen, 0U, 4U, 1U, tunicOnly.data());
        Require(tunicOnly == base, "FlatHead ignores Tunic colour changes");

        cosmetics.SetCapPreset(AlbwColorPreset::Pink);
        std::vector<uint8_t> capPink = base;
        cosmetics.TransformRgba8(kFlatHeadGreen, 0U, 4U, 1U, capPink.data());
        Require(AngularDistanceDeg(HueDegrees(GetPixel(capPink, 4U, 0U, 0U)), 328.0F) < 12.0F,
                "FlatHead follows Cap colour");
        Require(GetPixel(capPink, 4U, 1U, 0U) == kPeachSkin,
                "FlatHead preserves peach skin bit-exact");
        Require(GetPixel(capPink, 4U, 2U, 0U) == kBlondeHair,
                "FlatHead preserves blonde hair bit-exact");
        Require(GetPixel(capPink, 4U, 3U, 0U) == kDarkOutline,
                "FlatHead preserves dark outline bit-exact");
    }

    // Red Mail FlatHead also keeps peach skin and blonde hair protected.
    {
        std::vector<uint8_t> base(3U * 4U);
        SetPixel(base, 3U, 0U, 0U, kRedCloth);
        SetPixel(base, 3U, 1U, 0U, kPeachSkin);
        SetPixel(base, 3U, 2U, 0U, kBlondeHair);

        AlbwTextureCosmetics cosmetics{};
        cosmetics.SetCapPreset(AlbwColorPreset::Cyan);
        std::vector<uint8_t> buf = base;
        cosmetics.TransformRgba8(kFlatHeadRed, 0U, 3U, 1U, buf.data());
        Require(AngularDistanceDeg(HueDegrees(GetPixel(buf, 3U, 0U, 0U)), 182.0F) < 12.0F,
                "Red Mail FlatHead cap recolours to Cyan");
        Require(GetPixel(buf, 3U, 1U, 0U) == kPeachSkin,
                "Red Mail FlatHead protects peach skin");
        Require(GetPixel(buf, 3U, 2U, 0U) == kBlondeHair,
                "Red Mail FlatHead protects blonde hair");
    }

    // IconTunic follows Tunic only.
    {
        std::vector<uint8_t> base(2U * 4U);
        SetPixel(base, 2U, 0U, 0U, {46U, 158U, 66U, 0xEEU});
        SetPixel(base, 2U, 1U, 0U, kBrownBelt);

        AlbwTextureCosmetics cosmetics{};
        cosmetics.SetCapPreset(AlbwColorPreset::Gold);
        std::vector<uint8_t> capOnly = base;
        cosmetics.TransformRgba8(kIconTunicGreen, 0U, 2U, 1U, capOnly.data());
        Require(capOnly == base, "IconTunic ignores Cap colour changes");

        cosmetics.SetTunicPreset(AlbwColorPreset::Orange);
        std::vector<uint8_t> tunicOrange = base;
        cosmetics.TransformRgba8(kIconTunicGreen, 0U, 2U, 1U, tunicOrange.data());
        const Rgba px = GetPixel(tunicOrange, 2U, 0U, 0U);
        Require(AngularDistanceDeg(HueDegrees(px), 26.0F) < 12.0F && px.A == 0xEEU,
                "IconTunic follows Tunic colour and preserves alpha");
        Require(GetPixel(tunicOrange, 2U, 1U, 0U) == kBrownBelt,
                "IconTunic preserves non-cloth pixels");
    }
}

void TestAllChromaticPresets() {
    constexpr uint64_t kIconGreen = 0x20513FCB868C1B03ULL;
    constexpr Rgba kMidGreen{46U, 158U, 66U, 0x7FU};

    // A lone cloth texel is its texture's own midtone, so on unlit icon art it
    // must land on the preset's flat midtone luma.
    struct Expectation {
        AlbwColorPreset Preset;
        float ExpectedHue;
        float ExpectedLuma;
    };
    constexpr std::array<Expectation, 8> kExpectations{{
        {AlbwColorPreset::Green, 131.0F, 0.50F},
        {AlbwColorPreset::Blue, 214.0F, 0.38F},
        {AlbwColorPreset::Red, 2.0F, 0.34F},
        {AlbwColorPreset::Purple, 270.0F, 0.39F},
        {AlbwColorPreset::Gold, 44.5F, 0.68F},
        {AlbwColorPreset::Pink, 328.0F, 0.54F},
        {AlbwColorPreset::Orange, 26.0F, 0.53F},
        {AlbwColorPreset::Cyan, 182.0F, 0.60F},
    }};

    for (const auto& exp : kExpectations) {
        AlbwTextureCosmetics cosmetics{};
        cosmetics.SetTunicPreset(exp.Preset);
        std::vector<uint8_t> buf{kMidGreen.R, kMidGreen.G, kMidGreen.B, kMidGreen.A};
        cosmetics.TransformRgba8(kIconGreen, 0U, 1U, 1U, buf.data());
        const Rgba out{buf[0], buf[1], buf[2], buf[3]};
        Require(AngularDistanceDeg(HueDegrees(out), exp.ExpectedHue) < 10.0F,
                "chromatic preset reaches expected target hue");
        Require(std::fabs(Luma(out) - exp.ExpectedLuma) < 0.02F,
                "chromatic preset lands on its calibrated flat midtone luma");
        Require(out.A == kMidGreen.A, "chromatic preset preserves alpha");
    }
}

// Texels measured in the game's own main.0 / main.1 / main.2 (128x256 ETC1A4):
// tunic cloth at the 5th, 50th and 95th luma percentile of each mail.
void TestRealMailClothStaysVivid() {
    struct Mail {
        uint64_t Hash;
        Rgba Shadow;
        Rgba Mid;
        Rgba Bright;
    };
    constexpr std::array<Mail, 3> kMails{{
        {0x7FA65CC68AD0E538ULL, {16U, 32U, 8U, 60U}, {26U, 109U, 18U, 60U}, {29U, 128U, 21U, 60U}},
        {0xCA0D499E3BA8124EULL, {14U, 64U, 154U, 60U}, {15U, 81U, 197U, 60U}, {21U, 87U, 219U, 60U}},
        {0x77ADADE58E0EEE61ULL, {143U, 11U, 36U, 60U}, {187U, 14U, 47U, 60U}, {183U, 26U, 59U, 60U}},
    }};
    struct Dye {
        AlbwColorPreset Preset;
        float Hue;
        float MinValue; // HSV value of the dyed midtone texel
        float MinSat;
    };
    constexpr std::array<Dye, 7> kDyes{{
        {AlbwColorPreset::Orange, 26.0F, 0.78F, 0.84F},
        {AlbwColorPreset::Gold, 45.5F, 0.70F, 0.86F},
        {AlbwColorPreset::Pink, 328.0F, 0.80F, 0.56F},
        {AlbwColorPreset::Cyan, 182.0F, 0.66F, 0.78F},
        {AlbwColorPreset::Red, 2.0F, 0.70F, 0.86F},
        {AlbwColorPreset::Blue, 214.0F, 0.68F, 0.86F},
        {AlbwColorPreset::Purple, 270.0F, 0.70F, 0.70F},
    }};
    constexpr uint32_t kW = 128U;
    constexpr uint32_t kH = 256U;
    for (const Mail& mail : kMails) {
        std::vector<uint8_t> base(kW * kH * 4U);
        for (uint32_t y = 0U; y < kH; ++y) {
            for (uint32_t x = 0U; x < kW; ++x) {
                const Rgba c = (y >= 230U) ? mail.Shadow : ((y >= 220U) ? mail.Bright : mail.Mid);
                SetPixel(base, kW, x, y, c);
            }
        }
        for (const Dye& dye : kDyes) {
            AlbwTextureCosmetics cosmetics{};
            cosmetics.SetTunicPreset(dye.Preset);
            std::vector<uint8_t> buf = base;
            cosmetics.TransformRgba8(mail.Hash, 0U, kW, kH, buf.data());
            const Rgba mid = GetPixel(buf, kW, 30U, 180U);
            const Rgba shadow = GetPixel(buf, kW, 30U, 240U);
            const Rgba bright = GetPixel(buf, kW, 30U, 225U);
            const float value = static_cast<float>(std::max({mid.R, mid.G, mid.B})) / 255.0F;
            Require(AngularDistanceDeg(HueDegrees(mid), dye.Hue) < 6.0F,
                    "real mail midtone takes the dye's hue");
            Require(value >= dye.MinValue && Saturation(mid) >= dye.MinSat,
                    "real mail midtone is dyed vivid, not dark or washed out");
            Require(Luma(bright) > Luma(mid) && Luma(mid) > Luma(shadow) + 0.03F,
                    "real mail folds keep bright > mid > shadow");
            Require(mid.A == 60U, "real mail specular alpha is untouched");
        }
    }
}

void TestRevisionAndRandomBehaviour() {
    AlbwTextureCosmetics cosmetics{};
    uint64_t rev = cosmetics.Revision();
    Require(rev >= 1U, "initial Revision is >= 1");

    // Unknown setting key must not change revision.
    cosmetics.OnSettingChanged("unrelated_setting", 3);
    Require(cosmetics.Revision() == rev, "unknown setting key leaves Revision unchanged");

    // Changing Tunic increments Revision.
    cosmetics.OnSettingChanged("tunic_color", static_cast<int>(AlbwColorPreset::Blue));
    Require(cosmetics.Revision() == rev + 1U && cosmetics.TunicPreset() == AlbwColorPreset::Blue,
            "tunic_color change increments Revision");
    rev = cosmetics.Revision();

    // Redundant non-Random setting is a no-op.
    cosmetics.OnSettingChanged("tunic_color", static_cast<int>(AlbwColorPreset::Blue));
    Require(cosmetics.Revision() == rev, "redundant non-Random setting does not bump Revision");

    // Changing Cap increments Revision.
    cosmetics.OnSettingChanged("cap_color", static_cast<int>(AlbwColorPreset::Gold));
    Require(cosmetics.Revision() == rev + 1U && cosmetics.CapPreset() == AlbwColorPreset::Gold,
            "cap_color change increments Revision");
    rev = cosmetics.Revision();

    // Out-of-range indices safely sanitize to Default.
    cosmetics.OnSettingChanged("tunic_color", -5);
    Require(cosmetics.TunicPreset() == AlbwColorPreset::Default && cosmetics.Revision() == rev + 1U,
            "negative setting index sanitizes to Default");
    rev = cosmetics.Revision();
    cosmetics.OnSettingChanged("cap_color", 999);
    Require(cosmetics.CapPreset() == AlbwColorPreset::Default && cosmetics.Revision() == rev + 1U,
            "oversized setting index sanitizes to Default");
    rev = cosmetics.Revision();

    // Random rolls fresh valid in-range hues and monotonically increments Revision.
    float prevHue = -1000.0F;
    for (int i = 0; i < 32; ++i) {
        cosmetics.OnSettingChanged("tunic_color", static_cast<int>(AlbwColorPreset::Random));
        Require(cosmetics.Revision() == rev + 1U, "Random selection monotonically bumps Revision");
        rev = cosmetics.Revision();

        const float hue = cosmetics.TunicRandomHue();
        const float sat = cosmetics.TunicRandomSat();
        Require(hue >= 0.0F && hue < 360.0F, "Random hue is strictly in [0, 360)");
        Require(sat >= 0.64F && sat <= 0.8801F, "Random saturation is vibrant and in [0.64, 0.88]");
        if (i > 0) {
            Require(AngularDistanceDeg(hue, prevHue) >= 20.0F,
                    "consecutive Random selections stay visually distinct");
        }
        prevHue = hue;

        // Verify the rolled random target actually transforms a cloth pixel cleanly.
        std::vector<uint8_t> px{46U, 158U, 66U, 0x99U};
        cosmetics.TransformRgba8(0x20513FCB868C1B03ULL, 0U, 1U, 1U, px.data());
        Require(px[3] == 0x99U, "Random transform preserves alpha");
        Require(AngularDistanceDeg(HueDegrees({px[0], px[1], px[2], px[3]}), hue) < 12.0F,
                "Random transform applies rolled target hue");
    }
}

void TestGlobalHooksWiring() {
    GlobalAlbwTextureCosmetics().Reset();

    const auto hooks = MakeAlbwTextureColorTransformHooks();
    Require(hooks.Active(), "MakeAlbwTextureColorTransformHooks returns active hooks");
    Require(!hooks.NeedsLegacyHash, "ALBW cosmetics do not require legacy hash");
    Require(hooks.HasActiveTransform != nullptr, "HasActiveTransform callback is wired");
    Require(!hooks.HasActiveTransform(), "HasActiveTransform is false when both presets are Default");
    GlobalAlbwTextureCosmetics().SetTunicPreset(AlbwColorPreset::Red);
    Require(hooks.HasActiveTransform(), "HasActiveTransform is true when tunic preset is non-Default");
    GlobalAlbwTextureCosmetics().Reset();
    Require(!hooks.HasActiveTransform(), "HasActiveTransform returns false after Reset");
    GlobalAlbwTextureCosmetics().SetCapPreset(AlbwColorPreset::Blue);
    Require(hooks.HasActiveTransform(), "HasActiveTransform is true when cap preset is non-Default");
    GlobalAlbwTextureCosmetics().Reset();
    Require(!hooks.HasActiveTransform(), "HasActiveTransform is false again after cap Reset");
    Require(hooks.MatchesTexture(0x7FA65CC68AD0E538ULL, 0U),
            "global MatchesTexture matches verified hash");
    Require(!hooks.MatchesTexture(0x123456789ABCDEF0ULL, 0U),
            "global MatchesTexture rejects unknown hash");

    const auto provider = MakeAlbwCosmeticSettingsProvider();
    Require(provider.Rows.size() == 2U && provider.OnSettingChanged != nullptr,
            "MakeAlbwCosmeticSettingsProvider exposes 2 rows and callback");

    const uint64_t revBefore = hooks.Revision();
    provider.OnSettingChanged("tunic_color", static_cast<int>(AlbwColorPreset::Red));
    Require(hooks.Revision() == revBefore + 1U, "global provider callback bumps hook Revision");

    std::vector<uint8_t> px{46U, 158U, 66U, 0xC0U};
    hooks.TransformRgba8(0x20513FCB868C1B03ULL, 0U, 1U, 1U, px.data());
    Require(px[0] > px[1] && px[0] > px[2] && px[3] == 0xC0U,
            "global TransformRgba8 applies updated tunic preset");

    GlobalAlbwTextureCosmetics().Reset();
}

} // namespace

int main() {
    TestTablesAndMetadata();
    TestMatchesTextureAndDefaultNoOp();
    RunMainModel3DResolutionTest(128U, 256U, 1U);
    RunMainModel3DResolutionTest(512U, 1024U, 4U);
    TestBlueAndRedBaseMailMainModel3D();
    TestShadowAndWhiteContrast();
    TestFlatBodyFlatHeadAndIconRouting();
    TestAllChromaticPresets();
    TestRealMailClothStaysVivid();
    TestRevisionAndRandomBehaviour();
    TestGlobalHooksWiring();

    if (gFailures != 0) {
        std::fprintf(stderr, "albw_cosmetics_tests: %d failure(s)\n", gFailures);
        return EXIT_FAILURE;
    }
    std::printf("albw_cosmetics_tests: all checks passed\n");
    return EXIT_SUCCESS;
}

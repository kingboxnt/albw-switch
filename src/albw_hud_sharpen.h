#pragma once

// The HUD's Rupee count is drawn from the game's font sheet, larger than
// the sheet was made for, so its edges are soft on a TV; a texture pack's
// enlarged copy of the sheet can be soft as well. The sheet's pixels get a
// steeper edge here, in memory, when the texture is uploaded: the game data
// and any texture pack file stay as they are. It rides on the texture colour
// hooks next to the tunic colours.

#include "albw_texture_cosmetics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace StarboardTitle {

// Content hash of the font sheet the HUD digits come from (512 x 1024, alpha
// only), as seen in the North American game.
inline constexpr uint64_t kAlbwHudDigitsTextureHash = 0xD8373A57FACBA0EAULL;
inline constexpr uint32_t kAlbwHudDigitsNativeWidth = 512U;

[[nodiscard]] constexpr bool AlbwIsHudDigitsTexture(uint64_t nativeHash) noexcept {
    return nativeHash == kAlbwHudDigitsTextureHash;
}

// The edge curve: values below `low` go to 0, above `high` to 255, with a
// smooth step between. The glyphs carry a soft rim at well under full
// strength, so the edge sits above the middle: lower, and the rim turns
// solid and every letter gets bold. An enlarged copy has room for a steep
// edge; the sheet at its own size keeps a gentler one against blockiness.
[[nodiscard]] inline std::array<uint8_t, 256> AlbwGlyphEdgeCurve(bool enlarged) noexcept {
    const float low = enlarged ? 0.62F : 0.50F;
    const float high = enlarged ? 0.88F : 0.98F;
    std::array<uint8_t, 256> curve{};
    for (size_t value = 0U; value < curve.size(); ++value) {
        const float t = std::clamp((static_cast<float>(value) / 255.0F - low) / (high - low), 0.0F, 1.0F);
        curve[value] = static_cast<uint8_t>(std::lround(255.0F * t * t * (3.0F - 2.0F * t)));
    }
    return curve;
}

inline void AlbwSharpenGlyphsRgba8(uint32_t width, uint32_t height, uint8_t* rgba8) noexcept {
    if (rgba8 == nullptr || width == 0U || height == 0U) {
        return;
    }
    const auto curve = AlbwGlyphEdgeCurve(width > kAlbwHudDigitsNativeWidth);
    const size_t bytes = static_cast<size_t>(width) * height * 4U;
    for (size_t i = 0U; i < bytes; ++i) {
        rgba8[i] = curve[rgba8[i]];
    }
}

// The title's texture hooks: tunic and cap colours, plus the font sheet.
[[nodiscard]] inline StarboardCtr::TextureColorTransformHooks MakeAlbwTextureHooks() noexcept {
    StarboardCtr::TextureColorTransformHooks hooks = MakeAlbwTextureColorTransformHooks();
    hooks.MatchesTexture = [](uint64_t nativeHash, uint64_t legacyHash) noexcept -> bool {
        return AlbwIsHudDigitsTexture(nativeHash) ||
               GlobalAlbwTextureCosmetics().MatchesTexture(nativeHash, legacyHash);
    };
    hooks.TransformRgba8 = [](uint64_t nativeHash, uint64_t legacyHash, uint32_t width, uint32_t height,
                              uint8_t* rgba8) noexcept {
        if (AlbwIsHudDigitsTexture(nativeHash)) {
            AlbwSharpenGlyphsRgba8(width, height, rgba8);
            return;
        }
        if (GlobalAlbwTextureCosmetics().HasActiveTransform()) {
            GlobalAlbwTextureCosmetics().TransformRgba8(nativeHash, legacyHash, width, height, rgba8);
        }
    };
    // The font sheet is always sharpened, so a transform is always active.
    hooks.HasActiveTransform = []() noexcept -> bool { return true; };
    return hooks;
}

} // namespace StarboardTitle

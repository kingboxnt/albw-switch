#pragma once

// The game's font sheet has a faint rim around every glyph. Drawn several
// times its own size on a TV, that rim fills the gaps in and between the
// letters, so text looks faded into its spaces. The rim is taken off here,
// in memory, when the sheet is uploaded: the game data and any texture pack
// file stay as they are. The edge itself stays a soft ramp (a steep edge
// looked stair-stepped). It rides on the texture colour hooks next to the
// tunic colours.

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

[[nodiscard]] constexpr bool AlbwIsHudDigitsTexture(uint64_t nativeHash) noexcept {
    return nativeHash == kAlbwHudDigitsTextureHash;
}

// The edge curve: values below `kAlbwGlyphRimEnd` (the rim) go to 0, values
// above `kAlbwGlyphFullFrom` to 255, with a smooth step between that keeps
// the stroke's weight (half strength stays near half).
inline constexpr float kAlbwGlyphRimEnd = 0.30F;
inline constexpr float kAlbwGlyphFullFrom = 0.90F;
[[nodiscard]] inline std::array<uint8_t, 256> AlbwGlyphEdgeCurve() noexcept {
    std::array<uint8_t, 256> curve{};
    for (size_t value = 0U; value < curve.size(); ++value) {
        const float t = std::clamp((static_cast<float>(value) / 255.0F - kAlbwGlyphRimEnd) /
                                       (kAlbwGlyphFullFrom - kAlbwGlyphRimEnd),
                                   0.0F, 1.0F);
        curve[value] = static_cast<uint8_t>(std::lround(255.0F * t * t * (3.0F - 2.0F * t)));
    }
    return curve;
}

inline void AlbwSharpenGlyphsRgba8(uint32_t width, uint32_t height, uint8_t* rgba8) noexcept {
    if (rgba8 == nullptr || width == 0U || height == 0U) {
        return;
    }
    static const std::array<uint8_t, 256> curve = AlbwGlyphEdgeCurve();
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
    // The font sheet always loses its rim, so a transform is always active.
    hooks.HasActiveTransform = []() noexcept -> bool { return true; };
    return hooks;
}

} // namespace StarboardTitle

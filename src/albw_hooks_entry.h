#pragma once

// Thin non-template entry point for A Link Between Worlds runtime hooks,
// native overlay, texture cosmetics, and decompressed text patches.
// Keeps albw_title_hooks.h (and therefore sm3dl_native_game.cpp) free of
// ~6,900 lines of template/implementation headers so ALBW runtime edits
// recompile only albw_hooks_runtime.o instead of sm3dl_native_game.o.

#include "starboard_title_hooks.h"

#include <cstdint>
#include <span>
#include <string_view>

namespace StarboardTitle {

void OnAlbwSettingChanged(std::string_view key, int valueIndex) noexcept;
[[nodiscard]] StarboardCtr::TitleSettingsProvider MakeAlbwSettingsProvider() noexcept;
[[nodiscard]] StarboardCtr::TitleCheatsProvider MakeAlbwCheatsProviderOutOfLine() noexcept;
[[nodiscard]] StarboardCtr::TitleNativeOverlayProvider MakeAlbwNativeOverlayProviderOutOfLine() noexcept;
[[nodiscard]] StarboardCtr::CutsceneSkipProvider MakeAlbwCutsceneSkipProviderOutOfLine() noexcept;
[[nodiscard]] StarboardCtr::TextureColorTransformHooks MakeAlbwTextureColorTransformHooksOutOfLine() noexcept;
[[nodiscard]] std::span<const StarboardCtr::TextureHashAlias> AlbwTextureHashAliasesOutOfLine() noexcept;
bool AlbwPatchMessageTextOutOfLine(std::span<uint8_t> data) noexcept;
[[nodiscard]] bool AlbwSuppressInputFrameDelayOutOfLine() noexcept;

} // namespace StarboardTitle

#include "albw_hooks_entry.h"

#include "albw_runtime_hooks.h"
#include "albw_text_patches.h"
#include "albw_texture_cosmetics.h"

#include <array>
#include <string_view>

namespace StarboardTitle {

namespace {

inline constexpr std::array<StarboardCtr::TitleSettingRowSpec, 5> kAlbwSettingsRows{{
    kAlbwDisplayControlSettingRows[0],
    kAlbwDisplayControlSettingRows[1],
    kAlbwDisplayControlSettingRows[2],
    kAlbwCosmeticSettingRows[0],
    kAlbwCosmeticSettingRows[1],
}};

} // namespace

void OnAlbwSettingChanged(std::string_view key, int valueIndex) noexcept {
    OnAlbwRuntimeSettingChanged(key, valueIndex);
    OnAlbwCosmeticSettingChanged(key, valueIndex);
}

StarboardCtr::TitleSettingsProvider MakeAlbwSettingsProvider() noexcept {
    StarboardCtr::TitleSettingsProvider provider{};
    provider.Rows = kAlbwSettingsRows;
    provider.OnSettingChanged = &OnAlbwSettingChanged;
    provider.CategoryStyles = kAlbwSettingCategoryStyles;
    return provider;
}

StarboardCtr::TitleCheatsProvider MakeAlbwCheatsProviderOutOfLine() noexcept {
    return MakeAlbwCheatsProvider();
}

StarboardCtr::TitleNativeOverlayProvider MakeAlbwNativeOverlayProviderOutOfLine() noexcept {
    return MakeAlbwNativeOverlayProvider();
}

StarboardCtr::TextureColorTransformHooks MakeAlbwTextureColorTransformHooksOutOfLine() noexcept {
    return MakeAlbwTextureColorTransformHooks();
}

std::span<const StarboardCtr::TextureHashAlias> AlbwTextureHashAliasesOutOfLine() noexcept {
    return kAlbwTextureHashAliases;
}

bool AlbwPatchMessageTextOutOfLine(std::span<uint8_t> data) noexcept {
    return AlbwPatchMessageText(data);
}

} // namespace StarboardTitle

#pragma once

// Background RomFS BFLIM icon atlas & MSBT asset warmer + RGBA colour helpers
// for the ALBW native single-screen menu and HUD.

#include "albw_menu_catalog.h"
#include "albw_msbt.h"
#include "starboard_title_overlay.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

namespace StarboardTitle {

// ---------------------------------------------------------------------------
// Nintendo-Remake Drawing & HD/4x RomFS Asset Atlas
// ---------------------------------------------------------------------------

namespace detail {

[[nodiscard]] constexpr uint32_t Rgba(uint32_t r, uint32_t g, uint32_t b, uint32_t a = 255U) noexcept {
    return (r & 0xFFU) | ((g & 0xFFU) << 8U) | ((b & 0xFFU) << 16U) | ((a & 0xFFU) << 24U);
}

[[nodiscard]] constexpr uint32_t Fade(uint32_t colour, float alpha) noexcept {
    const float a = static_cast<float>(colour >> 24U) * (alpha < 0.0F ? 0.0F : (alpha > 1.0F ? 1.0F : alpha));
    return (colour & 0x00FFFFFFU) | (static_cast<uint32_t>(a + 0.5F) << 24U);
}

// 2048 x 1024 HD icon atlas (16 x 8 grid of 128 x 128 cells with 1px transparent
// border padding so bilinear filtering never bleeds across cells). Automatically
// reloads when HD texture packs finish indexing or UI upscaling toggles.
struct AlbwIconAtlas {
    static constexpr uint32_t kCell = 128U;
    static constexpr uint32_t kPad = 1U;
    static constexpr uint32_t kMaxIconExtent = kCell - kPad * 2U;
    static constexpr uint32_t kColumns = 16U;
    static constexpr uint32_t kRowCount = 8U;

    struct Entry {
        std::string_view Name{};
        uint16_t Index = 0U;
        uint16_t Width = 0U;
        uint16_t Height = 0U;
    };

    bool Tried = false;
    uint64_t AssetGen = 0U;
    uint32_t Texture = 0U;
    // Authentic RomFS ornamental chrome textures (optional graceful fallback).
    uint32_t WoodTex = 0U;
    uint32_t CollectBgTex = 0U;
    uint32_t DecoCornerLT = 0U;
    uint32_t DecoCornerLB = 0U;
    uint32_t KeySmallTex = 0U;
    uint32_t KeySmallW = 0U;
    uint32_t KeySmallH = 0U;
    uint32_t KeyBossTex = 0U;
    uint32_t KeyBossW = 0U;
    uint32_t KeyBossH = 0U;
    // Crisp 4x MessageFont.bffnt digits '0'..'9' processed with Gm_MainSystemBaseB
    // T_Rupee_00's exact A4 border-strip curve (zero grey halo, pure white core).
    uint32_t RupeeDigitsTex = 0U;
    uint32_t RupeeDigitCellW = 0U;
    uint32_t RupeeDigitCellH = 0U;
    std::array<float, 10> RupeeDigitLeftFrac{};
    std::array<float, 10> RupeeDigitRightFrac{};
    bool Phase1Uploaded = false;
    bool Phase2Uploaded = false;
    std::vector<Entry> Entries;

    [[nodiscard]] const Entry* Find(std::string_view name) const noexcept {
        for (const Entry& entry : Entries) {
            if (entry.Name == name) {
                return &entry;
            }
        }
        return nullptr;
    }
};

inline AlbwIconAtlas& IconAtlas() noexcept {
    static AlbwIconAtlas atlas{};
    return atlas;
}

inline void AddAtlasIcon(AlbwIconAtlas& atlas, std::vector<uint8_t>& pixels, std::string_view archive,
                         std::string_view name, bool trimAlpha = false) {
    if (name.empty() || atlas.Find(name) != nullptr ||
        atlas.Entries.size() >= AlbwIconAtlas::kColumns * AlbwIconAtlas::kRowCount) {
        return;
    }
    char path[96];
    std::snprintf(path, sizeof(path), "timg/%.*s.bflim", static_cast<int>(name.size()), name.data());
    auto image = StarboardCtr::ReadTitleLayoutImage(archive, path, AlbwIconAtlas::kMaxIconExtent);
    if (!image.has_value() || image->Width == 0U || image->Height == 0U ||
        image->Width > AlbwIconAtlas::kMaxIconExtent || image->Height > AlbwIconAtlas::kMaxIconExtent) {
        return;
    }
    if (trimAlpha) {
        StarboardCtr::TrimRgba8AlphaBounds(image->Rgba8, image->Width, image->Height);
        if (image->Width == 0U || image->Height == 0U ||
            image->Width > AlbwIconAtlas::kMaxIconExtent || image->Height > AlbwIconAtlas::kMaxIconExtent) {
            return;
        }
    }
    const uint32_t index = static_cast<uint32_t>(atlas.Entries.size());
    const uint32_t atlasWidth = AlbwIconAtlas::kCell * AlbwIconAtlas::kColumns;
    const uint32_t originX = (index % AlbwIconAtlas::kColumns) * AlbwIconAtlas::kCell + AlbwIconAtlas::kPad;
    const uint32_t originY = (index / AlbwIconAtlas::kColumns) * AlbwIconAtlas::kCell + AlbwIconAtlas::kPad;
    for (uint32_t y = 0U; y < image->Height; ++y) {
        const uint8_t* source = image->Rgba8.data() + static_cast<size_t>(y) * image->Width * 4U;
        uint8_t* target = pixels.data() + (static_cast<size_t>(originY + y) * atlasWidth + originX) * 4U;
        std::copy(source, source + static_cast<size_t>(image->Width) * 4U, target);
    }
    atlas.Entries.push_back({name, static_cast<uint16_t>(index), static_cast<uint16_t>(image->Width),
                             static_cast<uint16_t>(image->Height)});
}

struct AlbwIconAtlasStaging {
    struct Standalone {
        std::vector<uint8_t> Rgba8;
        uint32_t Width = 0U;
        uint32_t Height = 0U;
    };

    std::mutex Mutex;
    std::condition_variable ReadyCv;
    std::atomic<bool> Cancel{false};
    std::thread Worker;
    bool InFlight = false;
    bool Ready = false;
    uint8_t ReadyPhase = 0U; // 1 = fast MSBT + HUD + Items; 2 = full Collect + chrome
    uint64_t AssetGen = 0U;
    std::vector<uint8_t> Pixels;
    std::vector<AlbwIconAtlas::Entry> Entries;
    std::optional<AlbwLocalizedStrings> Strings;
    Standalone Wood{};
    Standalone CollectBg{};
    Standalone DecoCornerLT{};
    Standalone DecoCornerLB{};
    Standalone KeySmall{};
    Standalone KeyBoss{};
    Standalone RupeeDigits{};
    uint32_t RupeeDigitCellW = 0U;
    uint32_t RupeeDigitCellH = 0U;
    std::array<float, 10> RupeeDigitLeftFrac{};
    std::array<float, 10> RupeeDigitRightFrac{};
};

inline AlbwIconAtlasStaging& IconAtlasStaging() noexcept {
    static AlbwIconAtlasStaging* staging = new AlbwIconAtlasStaging();
    return *staging;
}

[[nodiscard]] inline bool IsMenuAssetWarmInFlight() noexcept {
    AlbwIconAtlasStaging& staging = IconAtlasStaging();
    std::lock_guard<std::mutex> lock(staging.Mutex);
    return staging.InFlight || (staging.Ready && !staging.Entries.empty());
}

inline void ShutdownMenuAssetWarmWorker() noexcept {
    AlbwIconAtlasStaging& staging = IconAtlasStaging();
    staging.Cancel.store(true, std::memory_order_relaxed);
    std::thread workerToJoin;
    {
        std::lock_guard<std::mutex> lock(staging.Mutex);
        workerToJoin = std::move(staging.Worker);
    }
    if (workerToJoin.joinable()) {
        workerToJoin.join();
    }
    {
        std::lock_guard<std::mutex> lock(staging.Mutex);
        staging.InFlight = false;
        staging.Ready = false;
    }
    staging.Cancel.store(false, std::memory_order_relaxed);
    staging.ReadyCv.notify_all();
}

inline void DecodeStandaloneTo(AlbwIconAtlasStaging::Standalone& out, std::string_view archive,
                               std::string_view bflimPath, uint32_t maxExtent) {
    const auto img = StarboardCtr::ReadTitleLayoutImage(archive, bflimPath, maxExtent);
    if (img.has_value() && img->Width > 0U && img->Height > 0U) {
        out.Rgba8 = img->Rgba8;
        out.Width = img->Width;
        out.Height = img->Height;
    }
}

// Strips the baked 2-pixel outline halo (nibble 0..8, alpha <= 138) from NW4F
// 2-zone A4 font glyphs and maps the crisp foreground core (139..255) linearly
// to 0..255 pure white, matching Gm_MainSystemBaseB::T_Rupee_00's material
// (blackRGBA=(255,255,255,0), whiteRGBA=(255,255,255,255)) pixel-for-pixel.
inline void StripA4FontOutlineHalo(std::vector<uint8_t>& rgba8) noexcept {
    constexpr uint32_t kOutlineCut = 138U;
    constexpr uint32_t kCoreSpan = 255U - kOutlineCut;
    for (size_t i = 0U; i + 3U < rgba8.size(); i += 4U) {
        const uint32_t a = rgba8[i + 3U];
        uint8_t outA = 0U;
        if (a > kOutlineCut) {
            outA = static_cast<uint8_t>(std::min<uint32_t>(255U, ((a - kOutlineCut) * 255U + kCoreSpan / 2U) / kCoreSpan));
        }
        rgba8[i + 0U] = 255U;
        rgba8[i + 1U] = 255U;
        rgba8[i + 2U] = 255U;
        rgba8[i + 3U] = outA;
    }
}

inline void BuildRupeeDigitStrip(uint8_t regionCode, AlbwIconAtlasStaging::Standalone& outStrip,
                                 uint32_t& outCellW, uint32_t& outCellH,
                                 std::array<float, 10>& outLeftFrac,
                                 std::array<float, 10>& outRightFrac) {
    outStrip = {};
    outCellW = 0U;
    outCellH = 0U;
    outLeftFrac.fill(0.20F);
    outRightFrac.fill(0.75F);
    std::array<std::string_view, 4> archives{
        "EU/RegionBoot.szs", "US/RegionBoot.szs", "JP/RegionBoot.szs", "KR/RegionBoot.szs"};
    if (regionCode == 2U || regionCode == 5U) {
        archives = {"US/RegionBoot.szs", "EU/RegionBoot.szs", "JP/RegionBoot.szs", "KR/RegionBoot.szs"};
    } else if (regionCode == 3U) {
        archives = {"JP/RegionBoot.szs", "EU/RegionBoot.szs", "US/RegionBoot.szs", "KR/RegionBoot.szs"};
    } else if (regionCode == 4U) {
        archives = {"KR/RegionBoot.szs", "EU/RegionBoot.szs", "US/RegionBoot.szs", "JP/RegionBoot.szs"};
    }
    std::string_view fontArchive{};
    std::array<StarboardCtr::TitleOverlayPixels, 10> glyphs{};
    uint32_t maxW = 0U;
    uint32_t maxH = 0U;
    for (const std::string_view cand : archives) {
        auto g0 = StarboardCtr::ReadTitleFontGlyph(cand, "@largest-font", static_cast<uint32_t>('0'), 128U);
        if (g0.has_value() && g0->Width > 0U && g0->Height > 0U) {
            fontArchive = cand;
            glyphs[0] = std::move(*g0);
            maxW = glyphs[0].Width;
            maxH = glyphs[0].Height;
            break;
        }
    }
    if (fontArchive.empty() || maxW == 0U || maxH == 0U) {
        return;
    }
    for (uint32_t d = 1U; d < 10U; ++d) {
        auto g = StarboardCtr::ReadTitleFontGlyph(fontArchive, "@largest-font", static_cast<uint32_t>('0' + d), 128U);
        if (!g.has_value() || g->Width == 0U || g->Height == 0U) {
            return;
        }
        maxW = std::max(maxW, g->Width);
        maxH = std::max(maxH, g->Height);
        glyphs[d] = std::move(*g);
    }
    constexpr uint32_t kPad = 2U;
    const uint32_t cellW = maxW + kPad * 2U;
    const uint32_t cellH = maxH + kPad * 2U;
    const uint32_t stripW = cellW * 10U;
    outStrip.Width = stripW;
    outStrip.Height = cellH;
    outStrip.Rgba8.assign(static_cast<size_t>(stripW) * cellH * 4U, 0U);
    outCellW = cellW;
    outCellH = cellH;
    for (uint32_t d = 0U; d < 10U; ++d) {
        StripA4FontOutlineHalo(glyphs[d].Rgba8);
        uint32_t minVisibleX = glyphs[d].Width;
        uint32_t maxVisibleX = 0U;
        for (uint32_t y = 0U; y < glyphs[d].Height; ++y) {
            const uint8_t* src = glyphs[d].Rgba8.data() + static_cast<size_t>(y) * glyphs[d].Width * 4U;
            uint8_t* dst = outStrip.Rgba8.data() +
                           (static_cast<size_t>(y + kPad) * stripW + d * cellW + kPad) * 4U;
            std::copy(src, src + static_cast<size_t>(glyphs[d].Width) * 4U, dst);
            for (uint32_t x = 0U; x < glyphs[d].Width; ++x) {
                if (src[x * 4U + 3U] >= 64U) {
                    minVisibleX = std::min(minVisibleX, x);
                    maxVisibleX = std::max(maxVisibleX, x + 1U);
                }
            }
        }
        outLeftFrac[d] = minVisibleX < glyphs[d].Width
                             ? static_cast<float>(minVisibleX + kPad) / static_cast<float>(cellW)
                             : 0.22F;
        outRightFrac[d] = maxVisibleX > 0U
                              ? static_cast<float>(maxVisibleX + kPad) / static_cast<float>(cellW)
                              : 0.72F;
    }
}

// Crops transparent margin pixels (leaving a 1 px transparent pad for clean
// bilinear edges) so icons with padded square BFLIM canvases size identically
// to tight HUD icons like II_Rupy_00.
inline void TrimStandaloneAlpha(AlbwIconAtlasStaging::Standalone& img) {
    StarboardCtr::TrimRgba8AlphaBounds(img.Rgba8, img.Width, img.Height);
}

inline void UploadStandaloneFrom(uint32_t& texKey, AlbwIconAtlasStaging::Standalone& src,
                                 uint32_t* outW = nullptr, uint32_t* outH = nullptr) {
    if (!src.Rgba8.empty() && src.Width > 0U && src.Height > 0U) {
        const uint32_t w = src.Width;
        const uint32_t h = src.Height;
        texKey = StarboardCtr::RegisterTitleOverlayTextureMove(texKey, std::move(src.Rgba8), w, h);
        if (outW != nullptr) *outW = w;
        if (outH != nullptr) *outH = h;
    }
    src = {};
}

// Decodes all menu/gear RomFS BFLIM icons and MSBT strings off the render thread
// so the very first Map (-) or Pause Menu (+) open has zero freeze.
// When adoptToGpu is false, only launches the CPU background worker without
// touching GPU texture registration (safe to call eagerly from HandleInput).
inline void WarmMenuAssetsAsync(uint8_t regionCode = 0U, bool waitForReady = false,
                                bool adoptToGpu = true) {
    AlbwIconAtlas& atlas = IconAtlas();
    const uint64_t gen = StarboardCtr::TitleOverlayAssetGeneration();
    const std::string activeLang = StarboardCtr::TitleActiveLanguageCode();
    if (atlas.Tried && atlas.Phase2Uploaded && atlas.AssetGen == gen) {
        if (HasLocalizedStringsFor(activeLang)) {
            return;
        }
        // Language changed after atlas warm: reload MSBT strings asynchronously
        // on the background staging worker so switching languages never stalls
        // the live frame loop.
        AlbwIconAtlasStaging& langStaging = IconAtlasStaging();
        std::thread prevLangWorker;
        bool launchLangWorker = false;
        {
            std::unique_lock<std::mutex> lock(langStaging.Mutex);
            if (langStaging.Ready && langStaging.Strings.has_value() &&
                langStaging.Strings->LoadedLanguage == activeLang) {
                if (!adoptToGpu) {
                    return;
                }
                auto loaded = std::move(*langStaging.Strings);
                langStaging.Strings.reset();
                langStaging.Ready = false;
                lock.unlock();
                AdoptLocalizedStrings(std::move(loaded));
                return;
            }
            if (!langStaging.InFlight) {
                prevLangWorker = std::move(langStaging.Worker);
                langStaging.InFlight = true;
                langStaging.Ready = false;
                langStaging.Cancel.store(false, std::memory_order_relaxed);
                launchLangWorker = true;
            }
        }
        if (launchLangWorker) {
            if (prevLangWorker.joinable()) {
                prevLangWorker.join();
            }
            std::thread spawned([regionCode, activeLang]() {
                AlbwIconAtlasStaging& st = IconAtlasStaging();
                try {
                    std::optional<AlbwLocalizedStrings> loaded;
                    if (!st.Cancel.load(std::memory_order_relaxed)) {
                        loaded = LoadAlbwLocalizedStringsFor(regionCode, activeLang);
                    }
                    std::lock_guard<std::mutex> guard(st.Mutex);
                    if (!st.Cancel.load(std::memory_order_relaxed) && loaded.has_value()) {
                        st.Strings = std::move(loaded);
                        st.Ready = true;
                    }
                    st.InFlight = false;
                } catch (...) {
                    std::lock_guard<std::mutex> guard(st.Mutex);
                    st.InFlight = false;
                }
                st.ReadyCv.notify_all();
            });
            std::lock_guard<std::mutex> lock(langStaging.Mutex);
            langStaging.Worker = std::move(spawned);
        }
        return;
    }

    AlbwIconAtlasStaging& staging = IconAtlasStaging();
    auto adoptIfReady = [&](std::unique_lock<std::mutex>& lock) -> bool {
        if (!staging.Ready || staging.AssetGen != gen) {
            return false;
        }
        const uint32_t width = AlbwIconAtlas::kCell * AlbwIconAtlas::kColumns;
        const uint32_t height = AlbwIconAtlas::kCell * AlbwIconAtlas::kRowCount;
        const uint8_t readyPhase = staging.ReadyPhase;
        std::vector<uint8_t> pixels = std::move(staging.Pixels);
        if (!staging.Entries.empty()) {
            atlas.Entries = std::move(staging.Entries);
        }
        std::optional<AlbwLocalizedStrings> loadedStrings = std::move(staging.Strings);
        AlbwIconAtlasStaging::Standalone wood = std::move(staging.Wood);
        AlbwIconAtlasStaging::Standalone collectBg = std::move(staging.CollectBg);
        AlbwIconAtlasStaging::Standalone decoLT = std::move(staging.DecoCornerLT);
        AlbwIconAtlasStaging::Standalone decoLB = std::move(staging.DecoCornerLB);
        AlbwIconAtlasStaging::Standalone keySmall = std::move(staging.KeySmall);
        AlbwIconAtlasStaging::Standalone keyBoss = std::move(staging.KeyBoss);
        AlbwIconAtlasStaging::Standalone rupeeDigits = std::move(staging.RupeeDigits);
        const uint32_t rupeeDigitCellW = staging.RupeeDigitCellW;
        const uint32_t rupeeDigitCellH = staging.RupeeDigitCellH;
        const auto rupeeDigitLeftFrac = staging.RupeeDigitLeftFrac;
        const auto rupeeDigitRightFrac = staging.RupeeDigitRightFrac;
        staging.Ready = false;
        lock.unlock();

        if (loadedStrings.has_value()) {
            AdoptLocalizedStrings(std::move(*loadedStrings));
        }
        atlas.Tried = true;
        atlas.AssetGen = gen;
        if (readyPhase >= 1U) {
            atlas.Phase1Uploaded = true;
        }
        if (readyPhase >= 2U) {
            atlas.Phase2Uploaded = true;
        }
        UploadStandaloneFrom(atlas.WoodTex, wood);
        UploadStandaloneFrom(atlas.CollectBgTex, collectBg);
        UploadStandaloneFrom(atlas.DecoCornerLT, decoLT);
        UploadStandaloneFrom(atlas.DecoCornerLB, decoLB);
        UploadStandaloneFrom(atlas.KeySmallTex, keySmall, &atlas.KeySmallW, &atlas.KeySmallH);
        UploadStandaloneFrom(atlas.KeyBossTex, keyBoss, &atlas.KeyBossW, &atlas.KeyBossH);
        UploadStandaloneFrom(atlas.RupeeDigitsTex, rupeeDigits);
        if (atlas.RupeeDigitsTex != 0U && rupeeDigitCellW > 0U && rupeeDigitCellH > 0U) {
            atlas.RupeeDigitCellW = rupeeDigitCellW;
            atlas.RupeeDigitCellH = rupeeDigitCellH;
            atlas.RupeeDigitLeftFrac = rupeeDigitLeftFrac;
            atlas.RupeeDigitRightFrac = rupeeDigitRightFrac;
        }
        if (!atlas.Entries.empty() && pixels.size() == static_cast<size_t>(width) * height * 4U) {
            atlas.Texture =
                StarboardCtr::RegisterTitleOverlayTextureMove(atlas.Texture, std::move(pixels), width, height);
        }
        return true;
    };

    std::unique_lock<std::mutex> lock(staging.Mutex);
    if (adoptToGpu && adoptIfReady(lock)) {
        return;
    }
    if (!adoptToGpu && staging.Ready && staging.ReadyPhase >= 2U && staging.AssetGen == gen) {
        return;
    }

    if (!staging.InFlight) {
        std::thread prevWorker = std::move(staging.Worker);
        staging.InFlight = true;
        staging.Ready = false;
        staging.ReadyPhase = 0U;
        staging.AssetGen = gen;
        staging.Cancel.store(false, std::memory_order_relaxed);
        atlas.Phase1Uploaded = false;
        atlas.Phase2Uploaded = false;
        const std::string lang = StarboardCtr::TitleActiveLanguageCode();
        const bool needStrings = !HasLocalizedStringsFor(lang);
        lock.unlock();
        if (prevWorker.joinable()) {
            prevWorker.join();
        }

        std::thread spawned([gen, regionCode, lang, needStrings]() {
            AlbwIconAtlasStaging& st = IconAtlasStaging();
            const auto cancelled = [&st]() noexcept {
                return st.Cancel.load(std::memory_order_relaxed);
            };
            try {
                // Phase 1 (fast): MSBT localized strings, HUD keys/digits, Wood chrome,
                // DestinationIcon, CIS_Rupee_00, and all 20 Items-tab + Bottle icons.
                // Published immediately so opening (+) right after loading a save shows
                // crisp localized icons and descriptions without waiting for Gear icons.
                std::optional<AlbwLocalizedStrings> loadedStrings;
                if (needStrings && !cancelled()) {
                    loadedStrings = LoadAlbwLocalizedStringsFor(regionCode, lang);
                }

                AlbwIconAtlas localAtlas{};
                const uint32_t width = AlbwIconAtlas::kCell * AlbwIconAtlas::kColumns;
                const uint32_t height = AlbwIconAtlas::kCell * AlbwIconAtlas::kRowCount;
                std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4U, 0U);
                constexpr std::string_view kItemArchive = "Archive/Lyt_Common.arc";
                constexpr std::string_view kGearArchive = "Archive/Lyt_Collect.arc";
                constexpr std::string_view kGameArchive = "Archive/Lyt_Game.arc";
                constexpr std::string_view kFieldArchive = "Archive/Lyt_Field.arc";

                for (const AlbwMenuItemSpec& spec : kAlbwMenuItems) {
                    if (cancelled()) break;
                    AddAtlasIcon(localAtlas, pixels, kItemArchive, spec.Icon);
                    if (cancelled()) break;
                    AddAtlasIcon(localAtlas, pixels, kItemArchive, spec.RentedIcon);
                    if (cancelled()) break;
                    AddAtlasIcon(localAtlas, pixels, kItemArchive, spec.UpgradedIcon);
                }
                for (const AlbwBottleContent& content : kAlbwBottleContents) {
                    if (cancelled()) break;
                    AddAtlasIcon(localAtlas, pixels, kItemArchive, content.Icon);
                }
                AlbwIconAtlasStaging::Standalone wood{};
                if (!cancelled()) {
                    DecodeStandaloneTo(wood, kItemArchive, "timg/Wood128_01.bflim", 256U);
                }
                if (!cancelled()) {
                    AddAtlasIcon(localAtlas, pixels, kGameArchive, "II_Warp32_01");
                }
                AlbwIconAtlasStaging::Standalone keySmall{};
                AlbwIconAtlasStaging::Standalone keyBoss{};
                AlbwIconAtlasStaging::Standalone rupeeDigits{};
                uint32_t rupeeDigitCellW = 0U;
                uint32_t rupeeDigitCellH = 0U;
                std::array<float, 10> rupeeDigitLeftFrac{};
                std::array<float, 10> rupeeDigitRightFrac{};
                rupeeDigitLeftFrac.fill(0.20F);
                rupeeDigitRightFrac.fill(0.75F);
                if (!cancelled()) {
                    DecodeStandaloneTo(keySmall, kGameArchive, "timg/KeySmall_00.bflim", 512U);
                    TrimStandaloneAlpha(keySmall);
                }
                if (!cancelled()) {
                    DecodeStandaloneTo(keyBoss, kGameArchive, "timg/KeyBoss_00.bflim", 512U);
                    TrimStandaloneAlpha(keyBoss);
                }
                if (!cancelled()) {
                    BuildRupeeDigitStrip(regionCode, rupeeDigits, rupeeDigitCellW, rupeeDigitCellH,
                                         rupeeDigitLeftFrac, rupeeDigitRightFrac);
                }
                for (const std::string_view icon : {"DestinationIcon"}) {
                    if (cancelled()) break;
                    AddAtlasIcon(localAtlas, pixels, kFieldArchive, icon);
                    // DestinationIcon.bflim is a luminance-alpha glyph (dark cross
                    // interior, white outline) tinted via BFLYT BlackColor/WhiteColor
                    // in Gm_DestinationIcon.bflyt: remap black -> crimson red (228, 28, 24)
                    // and white -> (255, 255, 255) so off-screen rim Xs match the on-map X.
                    if (const auto* entry = localAtlas.Find(icon); entry != nullptr) {
                        const uint32_t atlasW = AlbwIconAtlas::kCell * AlbwIconAtlas::kColumns;
                        const uint32_t ox = (entry->Index % AlbwIconAtlas::kColumns) * AlbwIconAtlas::kCell + AlbwIconAtlas::kPad;
                        const uint32_t oy = (entry->Index / AlbwIconAtlas::kColumns) * AlbwIconAtlas::kCell + AlbwIconAtlas::kPad;
                        for (uint32_t y = 0U; y < entry->Height; ++y) {
                            for (uint32_t x = 0U; x < entry->Width; ++x) {
                                uint8_t* px = pixels.data() + (static_cast<size_t>(oy + y) * atlasW + (ox + x)) * 4U;
                                const uint32_t lum = (static_cast<uint32_t>(px[0]) + px[1] + px[2]) / 3U;
                                px[0] = static_cast<uint8_t>(228U + ((255U - 228U) * lum + 127U) / 255U);
                                px[1] = static_cast<uint8_t>(28U + ((255U - 28U) * lum + 127U) / 255U);
                                px[2] = static_cast<uint8_t>(24U + ((255U - 24U) * lum + 127U) / 255U);
                            }
                        }
                    }
                }
                if (!cancelled()) {
                    AddAtlasIcon(localAtlas, pixels, kGearArchive, "CIS_Rupee_00", true);
                }

                if (!cancelled() &&
                    (!localAtlas.Entries.empty() || loadedStrings.has_value() || !keySmall.Rgba8.empty())) {
                    std::lock_guard<std::mutex> guard(st.Mutex);
                    st.Pixels = pixels;
                    st.Entries = localAtlas.Entries;
                    st.Strings = std::move(loadedStrings);
                    st.Wood = std::move(wood);
                    st.KeySmall = std::move(keySmall);
                    st.KeyBoss = std::move(keyBoss);
                    st.RupeeDigits = std::move(rupeeDigits);
                    st.RupeeDigitCellW = rupeeDigitCellW;
                    st.RupeeDigitCellH = rupeeDigitCellH;
                    st.RupeeDigitLeftFrac = rupeeDigitLeftFrac;
                    st.RupeeDigitRightFrac = rupeeDigitRightFrac;
                    st.AssetGen = gen;
                    st.ReadyPhase = 1U;
                    st.Ready = true;
                    st.ReadyCv.notify_all();
                }

                // Phase 2: remaining Collect/Gear icons, crimson CIS_Base_00, and deco corners.
                // Trim alpha padding on the 6 bottom-capsule counter sprites so icons + counts
                // centre symmetrically inside every octagonal well with zero rim overlap.
                static constexpr std::array<std::string_view, 46U> kCollectIcons{{
                    "CIS_Sword_00", "CIS_Sword_01", "CIS_Sword_02", "CIS_Sword_03",
                    "CIS_PowerUpSword_00",
                    "CIS_Clothese_00", "CIS_Clothese_01", "CIS_Clothese_02",
                    "CIS_Shield_00", "CIS_Shield_01",
                    "CIS_Udewa_00", "CIS_Udewa_01",
                    "CIS_Glove_00", "CIS_Glove_01",
                    "CIS_Boots_00", "CIS_Mizukaki_00", "CIS_SubeSube_00",
                    "CIS_Bee_00", "CIS_Torisetsu_00",
                    "CIS_Pendant_00", "CIS_Pendant_01", "CIS_Pendant_02",
                    "CIS_Kouseki_00", "CIS_Rupee_00",
                    "CIS_Heart_00", "CIS_Heart_01", "CIS_Heart_02", "CIS_Heart_03",
                    "II_Kinsuta32_00",
                    "II_KimoB32_00", "II_KimoP32_00", "II_KimoY32_00",
                    "CIS_KaigaKajiya_00", "CIS_KaigaKajiya_01",
                    "CIS_KaigaZora_00", "CIS_KaigaZora_01",
                    "CIS_KaigaGoron_00", "CIS_KaigaGoron_01",
                    "CIS_KaigaInpa_00", "CIS_KaigaInpa_01",
                    "CIS_KaigaMayple_00", "CIS_KaigaMayple_01",
                    "CIS_KaigaRakucha_00", "CIS_KaigaRakucha_01",
                    "CIS_KaigaSister_00", "CIS_KaigaSister_01",
                }};
                for (const std::string_view icon : kCollectIcons) {
                    if (cancelled()) break;
                    const bool isCapsuleCounter =
                        icon == "CIS_Rupee_00" || icon == "II_Kinsuta32_00" ||
                        icon == "II_KimoB32_00" || icon == "II_KimoP32_00" ||
                        icon == "II_KimoY32_00" || icon == "CIS_Kouseki_00";
                    AddAtlasIcon(localAtlas, pixels, kGearArchive, icon, isCapsuleCounter);
                }
                AlbwIconAtlasStaging::Standalone collectBg{};
                AlbwIconAtlasStaging::Standalone decoLT{};
                AlbwIconAtlasStaging::Standalone decoLB{};
                if (!cancelled()) {
                    DecodeStandaloneTo(collectBg, kGearArchive, "timg/CIS_Base_00.bflim", 1024U);
                }
                if (!cancelled()) {
                    DecodeStandaloneTo(decoLT, kGearArchive, "timg/FR_DecoFrameLT64_02.bflim", 128U);
                }
                if (!cancelled()) {
                    DecodeStandaloneTo(decoLB, kGearArchive, "timg/FR_DecoFrameLB64_02.bflim", 128U);
                }
                StarboardCtr::ReleaseTitleLayoutArchive();

                std::lock_guard<std::mutex> guard(st.Mutex);
                if (!cancelled()) {
                    st.Pixels = std::move(pixels);
                    st.Entries = std::move(localAtlas.Entries);
                    st.CollectBg = std::move(collectBg);
                    st.DecoCornerLT = std::move(decoLT);
                    st.DecoCornerLB = std::move(decoLB);
                    st.AssetGen = gen;
                    st.ReadyPhase = 2U;
                    st.Ready = true;
                }
                st.InFlight = false;
            } catch (...) {
                std::lock_guard<std::mutex> guard(st.Mutex);
                st.InFlight = false;
            }
            st.ReadyCv.notify_all();
        });
        lock.lock();
        staging.Worker = std::move(spawned);

        if (!waitForReady) {
            return;
        }
    }

    if (waitForReady) {
        staging.ReadyCv.wait_for(lock, std::chrono::milliseconds(150), [&]() {
            return staging.Ready || !staging.InFlight;
        });
        if (adoptToGpu) {
            (void)adoptIfReady(lock);
        }
    }
}

inline void EnsureIconAtlas(uint8_t regionCode = 0U, bool waitForReady = false) {
    WarmMenuAssetsAsync(regionCode, waitForReady);
}

inline bool DrawIcon(StarboardCtr::TitleOverlayCanvas& canvas, std::string_view name, float cx, float cy,
                     float size, uint32_t tint = 0xFFFFFFFFU) {
    const AlbwIconAtlas& atlas = IconAtlas();
    const AlbwIconAtlas::Entry* entry = atlas.Texture != 0U ? atlas.Find(name) : nullptr;
    if (entry == nullptr) {
        return false;
    }
    const float atlasWidth = static_cast<float>(AlbwIconAtlas::kCell * AlbwIconAtlas::kColumns);
    const float atlasHeight = static_cast<float>(AlbwIconAtlas::kCell * AlbwIconAtlas::kRowCount);
    const float originX =
        static_cast<float>((entry->Index % AlbwIconAtlas::kColumns) * AlbwIconAtlas::kCell + AlbwIconAtlas::kPad);
    const float originY =
        static_cast<float>((entry->Index / AlbwIconAtlas::kColumns) * AlbwIconAtlas::kCell + AlbwIconAtlas::kPad);
    const float longest = static_cast<float>(std::max(entry->Width, entry->Height));
    const float w = size * static_cast<float>(entry->Width) / longest;
    const float h = size * static_cast<float>(entry->Height) / longest;
    canvas.Image(atlas.Texture, {std::round(cx - w * 0.5F), std::round(cy - h * 0.5F), std::round(w), std::round(h)},
                 originX / atlasWidth, originY / atlasHeight,
                 (originX + static_cast<float>(entry->Width)) / atlasWidth,
                 (originY + static_cast<float>(entry->Height)) / atlasHeight, tint);
    return true;
}

} // namespace detail

} // namespace StarboardTitle

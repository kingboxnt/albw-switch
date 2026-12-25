#pragma once

// A Link Between Worlds overworld/dungeon map projection, minimap source crop,
// edge-pin projection, and objective-lens math (pure host-testable geometry).

#include "albw_menu_catalog.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace StarboardTitle {

// ---------------------------------------------------------------------------
// Map & Minimap Geometry / Tracking
// ---------------------------------------------------------------------------

struct AlbwMapPlacement {
    uint16_t Left = 0U;
    uint16_t Top = 0U;
    uint16_t Right = 320U;
    uint16_t Bottom = 240U;
    float OriginX = 0.0F;
    float OriginY = 0.0F;
    float Scale = 0.0F;
};

inline constexpr uint16_t kAlbwMapPageLeft = 56U;
inline constexpr uint16_t kAlbwMapPageTop = 14U;
inline constexpr uint16_t kAlbwMapPageRight = 233U;
inline constexpr uint16_t kAlbwMapPageBottom = 191U;

inline constexpr uint16_t kAlbwDungeonMapPageLeft = 0U;
inline constexpr uint16_t kAlbwDungeonMapPageTop = 2U;
inline constexpr uint16_t kAlbwDungeonMapPageRight = 250U;
inline constexpr uint16_t kAlbwDungeonMapPageBottom = 204U;

struct AlbwMapCrop {
    float Left = kAlbwMapPageLeft;
    float Top = kAlbwMapPageTop;
    float Right = kAlbwMapPageRight;
    float Bottom = kAlbwMapPageBottom;
};

[[nodiscard]] constexpr bool AlbwIsOverworld(int8_t world) noexcept {
    return world == 0 || world == 1;
}

inline constexpr int8_t kAlbwFirstDungeonWorld = 9;
[[nodiscard]] constexpr bool AlbwIsDungeon(int8_t world) noexcept {
    return world >= kAlbwFirstDungeonWorld;
}

inline constexpr uint16_t kAlbwDungeonRoomMapLeft = 78U;
inline constexpr uint16_t kAlbwDungeonRoomMapTop = 31U;
inline constexpr uint16_t kAlbwDungeonRoomMapRight = 242U;
inline constexpr uint16_t kAlbwDungeonRoomMapBottom = 195U;

// Map scroll bounds on the 320x240 lower screen (stops before X/Y slots at x=252).
inline constexpr uint16_t kAlbwMapScrollLeft = 0U;
inline constexpr uint16_t kAlbwMapScrollTop = 2U;
inline constexpr uint16_t kAlbwMapScrollRight = 250U;
inline constexpr uint16_t kAlbwMapScrollBottom = 206U;
// Fast Travel (WarpMap) centres the same 250x204 scroll horizontally on the
// 320px lower screen (+30 px right of FieldMap's [0..250]) so MapRect and the
// parchment scroll stay pixel-locked with zero shift or resize.
inline constexpr uint16_t kAlbwWarpMapScrollLeft = 30U;
inline constexpr uint16_t kAlbwWarpMapScrollTop = 2U;
inline constexpr uint16_t kAlbwWarpMapScrollRight = 280U;
inline constexpr uint16_t kAlbwWarpMapScrollBottom = 206U;
inline constexpr uint16_t kAlbwMapZoomX = 26U;
inline constexpr uint16_t kAlbwMapZoomY = 22U;
inline constexpr uint16_t kAlbwMapKinstaX = 24U;
inline constexpr uint16_t kAlbwMapKinstaY = 77U;
inline constexpr uint16_t kAlbwMapPinHolderX = 24U;
inline constexpr uint16_t kAlbwMapPinHolderY = 130U;
inline constexpr uint16_t kAlbwMapSwitchX = 250U;
inline constexpr uint16_t kAlbwMapSwitchY = 184U;
inline constexpr uint16_t kAlbwKinstaMapScrollBottom = 208U;

inline constexpr float kAlbwMapCursorSpeed = 155.0F;
inline constexpr double kAlbwMapOpenSeconds = 0.28;
inline constexpr double kAlbwMapCloseSeconds = 0.22;
inline constexpr double kAlbwMinimapGraceSeconds = 1.5;
inline constexpr uint8_t kAlbwMinimapMissingFrames = 4U;
inline constexpr uint8_t kAlbwMinimapHudMissingFrames = 3U;
inline constexpr double kAlbwPictureHoldSeconds = 12.0;
inline constexpr uint8_t kAlbwPictureHoldCleanFrames = 10U;
inline constexpr double kAlbwMinimapFadeSeconds = 0.22;

[[nodiscard]] constexpr AlbwMapCrop AlbwMapTabCropFor(int8_t world, bool warpActive = false,
                                                       bool kinstaActive = false) noexcept {
    if (warpActive) {
        return {kAlbwWarpMapScrollLeft, kAlbwWarpMapScrollTop,
                kAlbwWarpMapScrollRight, kAlbwWarpMapScrollBottom};
    }
    if (!AlbwIsDungeon(world)) {
        return {kAlbwMapScrollLeft, kAlbwMapScrollTop, kAlbwMapScrollRight,
                static_cast<float>(kinstaActive ? kAlbwKinstaMapScrollBottom : kAlbwMapScrollBottom)};
    }
    return {kAlbwDungeonMapPageLeft, kAlbwDungeonMapPageTop,
            kAlbwDungeonMapPageRight, kAlbwDungeonMapPageBottom};
}

inline constexpr uint8_t kAlbwProbeMapPicture = 0U;
inline constexpr uint8_t kAlbwProbeMapPin = 1U;
inline constexpr uint8_t kAlbwProbeMapObjective = 2U;
inline constexpr uint8_t kAlbwProbeLowerShade = 3U;

inline constexpr float kAlbwMapPictureLeft = 17.0F;
inline constexpr float kAlbwMapPictureTop = -24.0F;
inline constexpr float kAlbwMapPictureSize = 256.0F;
inline constexpr float kAlbwMapPictureCentreX = kAlbwMapPictureLeft + kAlbwMapPictureSize * 0.5F;
inline constexpr float kAlbwMapPictureCentreY = kAlbwMapPictureTop + kAlbwMapPictureSize * 0.5F;
inline constexpr float kAlbwMapZoomOutScale = 23.0F / 64.0F;
inline constexpr float kAlbwMapWorldToPanScale = 1.90625F;
inline constexpr float kAlbwMapZoomedInScale = 64.0F / 23.0F;
inline constexpr float kAlbwMapMarkReach = 90.0F;
inline constexpr float kAlbwMapIconSize = 16.0F;
inline constexpr float kAlbwMapPinPointX = 8.0F;
inline constexpr float kAlbwMapPinPointY = 20.0F;
inline constexpr uint8_t kAlbwObjectiveClearFrames = 24U;

enum class AlbwMapMarkKind : uint8_t {
    Pin = 0,
    Objective = 1,
};

struct AlbwMapPoint {
    bool Known = false;
    float X = 0.0F;
    float Y = 0.0F;
};

struct AlbwTrackedObjective {
    bool Known = false;
    float X = 0.0F;
    float Y = 0.0F;
    uint8_t MissingFrames = 0U;
};

struct AlbwMapView {
    float Left = kAlbwMapPictureLeft;
    float Top = kAlbwMapPictureTop;
    float Size = kAlbwMapPictureSize;
    bool Seen = false;
    struct Mark {
        float X = 0.0F;
        float Y = 0.0F;
        AlbwMapMarkKind Kind = AlbwMapMarkKind::Pin;
    };
    static constexpr size_t kMaxMarks = 24U;
    std::array<Mark, kMaxMarks> Marks{};
    uint8_t MarkCount = 0U;

    [[nodiscard]] constexpr bool Zoomed() const noexcept { return Size > kAlbwMapPictureSize * 1.5F; }
    [[nodiscard]] constexpr bool IsZoomTransition() const noexcept {
        return Seen && Size > kAlbwMapPictureSize + 2.0F && Size < kAlbwMapPictureSize * 2.0F - 2.0F;
    }
    [[nodiscard]] constexpr float ZoomProgress() const noexcept {
        const float t = (Size - kAlbwMapPictureSize) / kAlbwMapPictureSize;
        return t < 0.0F ? 0.0F : (t > 1.0F ? 1.0F : t);
    }
    // Continuous world scale from 1.0 (256px) to 8/3 (512px) with zero snap.
    [[nodiscard]] constexpr float Zoom() const noexcept {
        return 1.0F + (kAlbwMapZoomedInScale - 1.0F) * ZoomProgress();
    }
    [[nodiscard]] constexpr float CentreX() const noexcept { return Left + Size * 0.5F; }
    [[nodiscard]] constexpr float CentreY() const noexcept { return Top + Size * 0.5F; }
    [[nodiscard]] constexpr float X(float zoomedOutX) const noexcept {
        return CentreX() + (zoomedOutX - kAlbwMapPictureCentreX) * Zoom();
    }
    [[nodiscard]] constexpr float Y(float zoomedOutY) const noexcept {
        return CentreY() + (zoomedOutY - kAlbwMapPictureCentreY) * Zoom();
    }
};

struct AlbwMinimapSource {
    float Left = 0.0F;
    float Top = 0.0F;
    float Right = 0.0F;
    float Bottom = 0.0F;
};

inline constexpr float kAlbwMinimapZoomedSpan = 4.0F / 3.0F;

// Minimap crop centred on Link across the entire overworld (clamping the
// centre, not the crop box, to [map.Left..map.Right, map.Top..map.Bottom]) so
// Link stays visible in the centre of the circular aperture even in the four
// corners of the map; any out-of-bounds margin is masked cleanly in DrawMinimapWhole.
[[nodiscard]] inline AlbwMinimapSource AlbwMinimapSourceAround(const AlbwMapPlacement& map, bool known,
                                                               float pixelX, float pixelY, float half,
                                                               const AlbwMapView& view = {}) noexcept {
    const float mapWidth = static_cast<float>(map.Right - map.Left);
    const float mapHeight = static_cast<float>(map.Bottom - map.Top);
    float centreX = static_cast<float>(map.Left) + mapWidth * 0.5F;
    float centreY = static_cast<float>(map.Top) + mapHeight * 0.5F;
    float size = std::min(mapWidth, mapHeight);
    if (known && std::isfinite(pixelX) && std::isfinite(pixelY)) {
        centreX = std::clamp(view.X(pixelX), static_cast<float>(map.Left), static_cast<float>(map.Right));
        centreY = std::clamp(view.Y(pixelY), static_cast<float>(map.Top), static_cast<float>(map.Bottom));
        const float span = 1.0F + (kAlbwMinimapZoomedSpan - 1.0F) * view.ZoomProgress();
        size = std::min({half * 2.0F * span, mapWidth, mapHeight});
        AlbwMinimapSource out;
        out.Left = centreX - size * 0.5F;
        out.Top = centreY - size * 0.5F;
        out.Right = out.Left + size;
        out.Bottom = out.Top + size;
        return out;
    }
    const float minLeft = static_cast<float>(map.Left);
    const float maxLeft = std::max(minLeft, static_cast<float>(map.Right) - size);
    const float minTop = static_cast<float>(map.Top);
    const float maxTop = std::max(minTop, static_cast<float>(map.Bottom) - size);
    AlbwMinimapSource out;
    out.Left = std::clamp(centreX - size * 0.5F, minLeft, maxLeft);
    out.Top = std::clamp(centreY - size * 0.5F, minTop, maxTop);
    out.Right = out.Left + size;
    out.Bottom = out.Top + size;
    return out;
}

[[nodiscard]] inline AlbwMinimapSource AlbwMinimapSourceFor(const AlbwMapPlacement& map, float worldX,
                                                            float worldZ, float half,
                                                            const AlbwMapView& view = {}) noexcept {
    return AlbwMinimapSourceAround(map, map.Scale > 0.0F, map.OriginX + worldX * map.Scale,
                                   map.OriginY + worldZ * map.Scale, half, view);
}

// Overworld parchment inner bounds tightened by 1px ([59..230, 17..188]) to
// stay cleanly inside the scroll border at all four edges.
[[nodiscard]] constexpr AlbwMapPlacement AlbwMapPlacementFor(int8_t world) noexcept {
    AlbwMapPlacement map;
    map.Left = 59U;
    map.Top = 17U;
    map.Right = 230U;
    map.Bottom = 188U;
    if (world == 0 || world == 1) {
        map.OriginX = 145.0F;
        map.OriginY = 104.0F;
        map.Scale = kAlbwMapWorldToPanScale * kAlbwMapZoomOutScale;
    } else if (AlbwIsDungeon(world)) {
        map.Left = kAlbwDungeonRoomMapLeft;
        map.Top = kAlbwDungeonRoomMapTop;
        map.Right = kAlbwDungeonRoomMapRight;
        map.Bottom = kAlbwDungeonRoomMapBottom;
    }
    return map;
}

// Reads the map picture and its marks from lower-screen draw probes.
// Requires a genuine pulsing (<15.65px or >16.35px) cross sprite to create a
// new Objective so static 16x16 village/landmark/player icons never produce a
// phantom X, while keeping every confirmed objective in `knownObjectives` live
// even across the brief frames its pulse passes through 16px.
[[nodiscard]] inline AlbwMapView AlbwReadMapViewAround(const StarboardCtr::TitleOverlayInput& input,
                                                       const AlbwMapPlacement& map, bool playerKnown,
                                                       float playerX, float playerY,
                                                       std::span<const AlbwMapPoint> knownObjectives) noexcept {
    AlbwMapView view;
    const size_t count = std::min<size_t>(input.LowerMarkCount, input.LowerMarks.size());
    bool picture = false;
    for (size_t i = 0U; i < count; ++i) {
        const auto& mark = input.LowerMarks[i];
        const float width = mark.Right - mark.Left;
        const float height = mark.Bottom - mark.Top;
        if (mark.Probe == kAlbwProbeMapPicture && std::fabs(width - height) < 2.0F &&
            (!picture || width > view.Size)) {
            view.Left = mark.Left;
            view.Top = mark.Top;
            view.Size = width;
            view.Seen = true;
            picture = true;
        }
    }
    if (!picture) {
        return view;
    }
    const auto matchesKnownObjective = [&](float offX, float offY) noexcept -> bool {
        for (const AlbwMapPoint& obj : knownObjectives) {
            if (obj.Known && std::hypot(offX - obj.X, offY - obj.Y) <= 5.0F) {
                return true;
            }
        }
        return false;
    };
    for (size_t i = 0U; i < count && view.MarkCount < view.Marks.size(); ++i) {
        const auto& mark = input.LowerMarks[i];
        float x = 0.0F;
        float y = 0.0F;
        AlbwMapMarkKind kind = AlbwMapMarkKind::Pin;
        if (mark.Probe == kAlbwProbeMapPin) {
            x = mark.Left + kAlbwMapPinPointX;
            y = mark.Top + kAlbwMapPinPointY;
        } else if (mark.Probe == kAlbwProbeMapObjective) {
            x = 0.5F * (mark.Left + mark.Right);
            y = 0.5F * (mark.Top + mark.Bottom);
            kind = AlbwMapMarkKind::Objective;
            const float drawW = mark.Right - mark.Left;
            const bool onPlayer = playerKnown && std::fabs(x - view.X(playerX)) < 6.0F &&
                                  std::fabs(y - view.Y(playerY)) < 6.0F;
            if (onPlayer) {
                continue;
            }
            const float offX = (x - view.CentreX()) / view.Zoom();
            const float offY = (y - view.CentreY()) / view.Zoom();
            // Never discover a brand-new objective while zoomed in or mid-zoom
            // (small 16x16 village/landmark icons can scale into the probe size
            // range); while zoomed in, only keep tracking confirmed objectives.
            if (view.Zoomed() || view.IsZoomTransition()) {
                if (!matchesKnownObjective(offX, offY)) {
                    continue;
                }
            } else if (drawW > kAlbwMapIconSize - 0.35F && drawW < kAlbwMapIconSize + 0.35F) {
                if (!playerKnown || !matchesKnownObjective(offX, offY)) {
                    continue;
                }
            }
        } else {
            continue;
        }
        if (x < static_cast<float>(map.Left) || x > static_cast<float>(map.Right) ||
            y < static_cast<float>(map.Top) || y > static_cast<float>(map.Bottom)) {
            continue;
        }
        const float offsetX = (x - view.CentreX()) / view.Zoom();
        const float offsetY = (y - view.CentreY()) / view.Zoom();
        if (std::fabs(offsetX) > kAlbwMapMarkReach || std::fabs(offsetY) > kAlbwMapMarkReach) {
            continue;
        }
        view.Marks[view.MarkCount++] = {offsetX, offsetY, kind};
    }
    return view;
}

[[nodiscard]] inline AlbwMapView AlbwReadMapViewAround(const StarboardCtr::TitleOverlayInput& input,
                                                       const AlbwMapPlacement& map, bool playerKnown,
                                                       float playerX, float playerY,
                                                       const AlbwMapPoint& knownObjective = {}) noexcept {
    const std::array<AlbwMapPoint, 1U> single{{knownObjective}};
    return AlbwReadMapViewAround(input, map, playerKnown, playerX, playerY,
                                 knownObjective.Known ? std::span<const AlbwMapPoint>(single)
                                                      : std::span<const AlbwMapPoint>{});
}

[[nodiscard]] inline AlbwMapView AlbwReadMapView(const StarboardCtr::TitleOverlayInput& input,
                                                 const AlbwMapPlacement& map = {}, float worldX = 0.0F,
                                                 float worldZ = 0.0F,
                                                 const AlbwMapPoint& knownObjective = {}) noexcept {
    return AlbwReadMapViewAround(input, map, map.Scale > 0.0F, map.OriginX + worldX * map.Scale,
                                 map.OriginY + worldZ * map.Scale, knownObjective);
}

inline constexpr float kAlbwPlayerIconStep = 24.0F;

[[nodiscard]] inline AlbwMapPoint AlbwFollowPlayerIcon(const StarboardCtr::TitleOverlayInput& input,
                                                       const AlbwMapPlacement& map,
                                                       const AlbwMapPoint& from) noexcept {
    const AlbwMapView view = AlbwReadMapViewAround(input, map, false, 0.0F, 0.0F);
    if (!view.Seen) {
        return from;
    }
    const size_t count = std::min<size_t>(input.LowerMarkCount, input.LowerMarks.size());
    AlbwMapPoint best = from;
    float bestDistance = from.Known ? kAlbwPlayerIconStep : -1.0F;
    bool matched = false;
    size_t candidates = 0U;
    AlbwMapPoint only{};
    for (size_t i = 0U; i < count; ++i) {
        const auto& mark = input.LowerMarks[i];
        if (mark.Probe != kAlbwProbeMapObjective || mark.Right - mark.Left <= kAlbwMapIconSize - 0.05F) {
            continue;
        }
        const float x = 0.5F * (mark.Left + mark.Right);
        const float y = 0.5F * (mark.Top + mark.Bottom);
        if (x < static_cast<float>(map.Left) || x > static_cast<float>(map.Right) ||
            y < static_cast<float>(map.Top) || y > static_cast<float>(map.Bottom)) {
            continue;
        }
        const AlbwMapPoint point{true, kAlbwMapPictureCentreX + (x - view.CentreX()) / view.Zoom(),
                                 kAlbwMapPictureCentreY + (y - view.CentreY()) / view.Zoom()};
        ++candidates;
        only = point;
        if (from.Known) {
            const float distance = std::hypot(point.X - from.X, point.Y - from.Y);
            if (distance <= bestDistance) {
                bestDistance = distance;
                best = point;
                matched = true;
            }
        }
    }
    // Snap immediately when a single player icon exists (e.g. respawn inside a house).
    return (!matched && candidates == 1U) ? only : best;
}

inline constexpr float kAlbwMinimapEdgeRing = 1.0F;
inline constexpr float kAlbwMinimapEdgeFrom = 0.9F;
struct AlbwMinimapMark {
    float X = 0.0F;
    float Y = 0.0F;
    bool OnEdge = false;
};

[[nodiscard]] inline AlbwMinimapMark AlbwPlaceMinimapMark(const AlbwMapView& view, const AlbwMinimapSource& source,
                                                          const AlbwMapView::Mark& mark) noexcept {
    AlbwMinimapMark out;
    const float halfWidth = 0.5F * (source.Right - source.Left);
    const float halfHeight = 0.5F * (source.Bottom - source.Top);
    if (halfWidth <= 0.0F || halfHeight <= 0.0F) {
        return out;
    }
    const float x = view.CentreX() + mark.X * view.Zoom();
    const float y = view.CentreY() + mark.Y * view.Zoom();
    out.X = (x - 0.5F * (source.Left + source.Right)) / halfWidth;
    out.Y = (y - 0.5F * (source.Top + source.Bottom)) / halfHeight;
    const float distance = std::hypot(out.X, out.Y);
    if (distance > kAlbwMinimapEdgeFrom) {
        out.X = out.X / distance * kAlbwMinimapEdgeRing;
        out.Y = out.Y / distance * kAlbwMinimapEdgeRing;
        out.OnEdge = true;
    }
    return out;
}


namespace detail {

struct AlbwMinimapLens {
    bool Shown = false;
    float X = 0.0F;
    float Y = 0.0F;
    float Radius = 0.0F;
    float Edge = 0.0F;
    float SourceLeft = 0.0F;
    float SourceTop = 0.0F;
    float SourceRight = 0.0F;
    float SourceBottom = 0.0F;
};

inline constexpr float kAlbwMinimapLensHalf = 9.0F;

[[nodiscard]] inline AlbwMinimapLens AlbwMinimapLensFor(const AlbwMapView& view, const AlbwMinimapSource& source,
                                                        const AlbwMapView::Mark& mark) noexcept {
    AlbwMinimapLens lens;
    const float half = 0.5F * (source.Right - source.Left);
    if (half <= 0.0F || mark.Kind != AlbwMapMarkKind::Objective) {
        return lens;
    }
    const float x = view.CentreX() + mark.X * view.Zoom();
    const float y = view.CentreY() + mark.Y * view.Zoom();
    const float nx = (x - 0.5F * (source.Left + source.Right)) / half;
    const float ny = (y - 0.5F * (source.Top + source.Bottom)) / half;
    const float distance = std::hypot(nx, ny);
    lens.Radius = kAlbwMinimapLensHalf / half;
    if (distance + lens.Radius <= 1.0F) {
        return lens;
    }
    lens.Shown = true;
    const float placed = std::min(distance, 1.0F);
    lens.X = distance > 0.0F ? nx / distance * placed : 0.0F;
    lens.Y = distance > 0.0F ? ny / distance * placed : 0.0F;
    lens.Edge = std::clamp((distance + lens.Radius - 1.0F) / lens.Radius, 0.0F, 1.0F);
    lens.SourceLeft = x - kAlbwMinimapLensHalf;
    lens.SourceTop = y - kAlbwMinimapLensHalf;
    lens.SourceRight = x + kAlbwMinimapLensHalf;
    lens.SourceBottom = y + kAlbwMinimapLensHalf;
    return lens;
}

} // namespace detail

} // namespace StarboardTitle

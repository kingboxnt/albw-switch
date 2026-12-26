#pragma once

// Native single-screen menu (dedicated live Full Map on - / minimap tap, and
// paused Items / Gear / System menu on +) and circular BOTW-style minimap.
//
// Modular layout:
//   - albw_menu_catalog.h     : inventory IDs, guest snapshot, Items/Gear specs
//   - albw_map_math.h         : map/minimap projection & lens math
//   - albw_menu_assets.h      : async HD/4x RomFS BFLIM icon atlas & MSBT loader
//   - albw_native_menu.h      : menu state, pure input handling, overlay provider
//   - albw_native_menu_draw.cpp : all canvas drawing (compiled as its own TU)

#include "albw_map_math.h"
#include "albw_menu_assets.h"
#include "albw_menu_catalog.h"
#include "albw_msbt.h"
#include "albw_text_patches.h"
#include "starboard_cutscene_skip.h"
#include "starboard_guest_channel.h"
#include "starboard_title_overlay.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace StarboardTitle {

// ---------------------------------------------------------------------------
// Menu State & BotW-Style Split:
//   - (or minimap tap): Dedicated live Full Map (unpaused, HoldsGuest=false)
//   +                 : Paused Menu (HoldsGuest=true, Items | Gear | System)
// ---------------------------------------------------------------------------

enum class AlbwMenuTab : uint8_t {
    Map = 0,
    Items = 1,
    Gear = 2,
    System = 3,
};

inline constexpr int kAlbwSystemOptionCount = 3; // 0=Continue, 1=Settings, 2=Return to Title

// Direct guest actions executed via AlbwRuntimeHooks on the guest thread
// (zero timed button or touch injection).
enum class AlbwMenuActionKind : uint8_t {
    None = 0,
    ZoomInAt = 1,
    ZoomOut = 2,
    PlacePinAt = 3,
    OpenWarp = 4,
    OpenQuitConfirm = 5,
    ClosePinMenu = 6,
    SetPinColor = 7,
    DeletePin = 8,
    OpenKinstaMap = 9,
    CloseKinstaMap = 10,
    ConfirmCutsceneSkip = 11,
};

struct AlbwMenuActionRequest {
    bool Pending = false;
    AlbwMenuActionKind Kind = AlbwMenuActionKind::None;
    float ScreenX = 160.0F;
    float ScreenY = 120.0F;
    uint8_t PinColor = 1U;
    bool Submitted = false;
    uint64_t Seq = 0U;
};
static_assert(std::is_trivially_copyable_v<AlbwMenuActionRequest>,
              "AlbwMenuActionRequest must be trivially copyable for SpscRingQueue");

// Minimal host UI state mirrored lock-free to the guest thread so guest hooks
// never read non-atomic host AlbwMenuState fields across threads.
// Pure aggregate / trivial type: see MakeDefaultAlbwHostMenuMirror().
struct AlbwHostMenuMirror {
    bool MenuOpen;
    AlbwMenuTab MenuTab;
    bool CloseToMinimap;
    bool WantWorldPause;
};
[[nodiscard]] constexpr AlbwHostMenuMirror MakeDefaultAlbwHostMenuMirror() noexcept {
    return {false, AlbwMenuTab::Items, false, false};
}
static_assert(std::is_trivial_v<AlbwHostMenuMirror>,
              "AlbwHostMenuMirror must be trivial for DoubleBufferedSnapshotChannel memcpy");
static_assert(std::is_trivially_copyable_v<AlbwHostMenuMirror>,
              "AlbwHostMenuMirror must be trivially copyable for DoubleBufferedSnapshotChannel");

struct AlbwMenuState {
    bool Open = false;
    AlbwMenuTab Tab = AlbwMenuTab::Items;
    int Cursor = 0;
    int GearCursor = 0;
    int SystemCursor = 0;
    double OpenedAt = 0.0;
    double ChangedAt = 0.0;
    uint8_t ShownY = AlbwInv::kNone;
    uint8_t ShownX = AlbwInv::kNone;
    bool DialogVisible = false;
    bool LowerScreenShown = false;
    bool LowerHudPresent = true;
    uint8_t LowerHudMissingFrames = 0U;
    bool LowerHudDebounced = false;
    bool HideHud = false;
    bool MinimapEnabled = true;
    // Map cursor & player-driven direct touch interaction state.
    float MapCursorX = 0.0F;
    float MapCursorY = 0.0F;
    bool MapTouching = false;
    bool MapLive = false;
    bool MapFinger = false;
    bool PointerWasDown = false;
    double LastSeconds = 0.0;
    double InputSeconds = 0.0;
    bool OpenFromMinimap = false;
    // Minimap visibility, grace & lower picture hold state.
    bool EventGrace = false;
    bool EventDialogLatched = false;
    bool MinimapReenterGuard = false;
    uint8_t MinimapReenterFrames = 0U;
    double SteadyAt = 0.0;
    bool MapOnLower = true;
    uint8_t MapMissingFrames = 0U;
    bool LowerShaded = false;
    bool PictureHeld = false;
    bool HeldMapGone = false;
    bool LowerClean = false;
    double HeldAt = 0.0;
    int HeldWorld = 0;
    uint8_t HeldCleanFrames = 0U;
    bool MinimapWasUp = false;
    double MinimapUpAt = -1000.0;
    bool CloseToMinimap = false;
    bool ClosingToSettings = false;
    bool ClosingToQuitConfirm = false;
    double QuitConfirmAt = 0.0;
    bool WarpOpenedFromMap = false;
    bool WarpPending = false;
    double WarpPendingAt = 0.0;
    bool WarpWasActive = false;
    bool WarpSawInteractive = false;
    bool WarpConfirmedLatched = false;
    bool WarpSelectedActive = false;
    float WarpSelectedX = 0.0F;
    float WarpSelectedY = 0.0F;
    float WarpSlideX = 0.0F;
    float WarpSlideMeasured = 0.0F;
    int16_t WarpLastVane = -1;
    bool WarpCancelTouching = false;
    uint8_t WarpTopUiTailFrames = 0U;
    std::array<char, 96> WarpLastDestName{};
    uint8_t WarpLastDestNameLen = 0U;
    uint8_t PauseCloseHoldFrames = 0U;
    uint8_t MapPictureHoldFrames = 0U;
    bool KinstaTutorialOpened = false;
    double ClosedAt = 0.0;
    [[nodiscard]] std::string_view WarpLastDestText() const noexcept {
        return {WarpLastDestName.data(), WarpLastDestNameLen};
    }
    // Live physical Switch button glyphs synced from Starboard Button Mapping.
    uint32_t BootsGlyph = StarboardCtr::TitleOverlayButton::ZL;
    uint32_t ShieldGlyph = StarboardCtr::TitleOverlayButton::ZR;
    uint32_t ZoomOutGlyph = StarboardCtr::TitleOverlayButton::L;
    uint32_t ZoomInGlyph = StarboardCtr::TitleOverlayButton::R;
    AlbwMapView MapView{};
    AlbwMapPoint Player{};
    AlbwMapPoint Objective{};
    std::array<AlbwTrackedObjective, kAlbwMaxObjectives> Objectives{};
    uint8_t ObjectiveCount = 0U;
    int8_t LastWorld = -1;
    // Smooth minimap crop damping during Kakariko zoom transitions & 1-frame
    // border-crossing discontinuity suppression.
    bool SmoothSourceValid = false;
    AlbwMinimapSource SmoothSource{};
    bool SmoothPaneValid = false;
    float SmoothPaneOriginX = 145.0F;
    float SmoothPaneOriginY = 104.0F;
    float SmoothPaneScaleX = kAlbwMapZoomOutScale;
    float SmoothPaneScaleY = kAlbwMapZoomOutScale;
    int8_t SmoothSourceWorld = -1;
    uint8_t SmoothSourceJumpHold = 0U;
    uint8_t PinMenuTailFrames = 0U;
    float CanvasAspect = 16.0F / 9.0F;
    uint64_t LastSerial = 0U;
    uint32_t StalledFrames = 0U;
};

struct AlbwMenuShared {
    AlbwGuestSnapshot Snapshot = MakeDefaultAlbwGuestSnapshot();
    uint64_t Serial = 0U;
    AlbwSlotRequest Request{};
    AlbwMenuActionRequest Action{};
    bool WarpRejected = false;
    bool ReopenSystemMenu = false;
    // True while the native Pause Menu (Items | Gear | System) wants ALBW's
    // authentic in-guest world pause + 40% BGM ducking (GameMgr::setPause(1)
    // + SoundMgr::enterItemMenu) instead of halting the guest audio thread.
    bool WantWorldPause = false;
    AlbwMenuState Menu{};
};

// Lock-free cross-thread transport between the guest thread (AlbwRuntimeHooks)
// and the host UI thread (MakeAlbwNativeOverlayProvider / CutsceneSkipProvider).
// AlbwMenuShared stays a plain value-copyable host state struct for pure UI
// logic and host unit tests while all cross-thread traffic flows through these
// TSan-clean channels.
struct AlbwMenuTransport {
    StarboardCtr::DoubleBufferedSnapshotChannel<AlbwGuestSnapshot> Snapshots{};
    StarboardCtr::SpscRingQueue<AlbwMenuActionRequest, 16U> Actions{};
    StarboardCtr::SpscRingQueue<AlbwSlotRequest, 8U> SlotRequests{};
    StarboardCtr::DoubleBufferedSnapshotChannel<AlbwHostMenuMirror> HostMenu{};

    std::atomic<uint64_t> ActionQueuedSeq{0U};
    std::atomic<uint64_t> ActionDoneSeq{0U};
    std::atomic<uint8_t> LastQueuedActionKind{0U};

    std::atomic<uint64_t> SlotRequestQueuedSeq{0U};
    std::atomic<uint64_t> SlotRequestDoneSeq{0U};

    std::atomic<bool> WarpRejected{false};
    std::atomic<bool> ReopenSystemMenu{false};
    std::atomic<bool> HostResetRequested{false};

    // --- Guest-thread side ---
    uint64_t PublishSnapshot(const AlbwGuestSnapshot& snapshot) noexcept {
        return Snapshots.Publish(snapshot);
    }

    void NoteGuestStateRestored() noexcept {
        Snapshots.Publish(MakeDefaultAlbwGuestSnapshot());
        Actions.Clear();
        SlotRequests.Clear();
        ActionDoneSeq.store(ActionQueuedSeq.load(std::memory_order_acquire), std::memory_order_release);
        SlotRequestDoneSeq.store(SlotRequestQueuedSeq.load(std::memory_order_acquire), std::memory_order_release);
        WarpRejected.store(false, std::memory_order_release);
        ReopenSystemMenu.store(false, std::memory_order_release);
        HostResetRequested.store(true, std::memory_order_release);
    }

    [[nodiscard]] bool PopAction(AlbwMenuActionRequest& out) noexcept {
        return Actions.Pop(out);
    }

    void MarkActionDone(uint64_t seq) noexcept {
        if (seq != 0U) {
            ActionDoneSeq.store(seq, std::memory_order_release);
        }
    }

    [[nodiscard]] bool PopSlotRequest(AlbwSlotRequest& out) noexcept {
        return SlotRequests.Pop(out);
    }

    void MarkSlotRequestDone(uint64_t seq) noexcept {
        if (seq != 0U) {
            SlotRequestDoneSeq.store(seq, std::memory_order_release);
        }
    }

    [[nodiscard]] AlbwHostMenuMirror LoadHostMenu() const noexcept {
        uint64_t generation = 0U;
        const AlbwHostMenuMirror mirror = HostMenu.Load(&generation);
        // The channel's internal SnapshotT{} is zero-initialized for a trivial
        // aggregate; keep the original default MenuTab before first publish.
        return generation == 0U ? MakeDefaultAlbwHostMenuMirror() : mirror;
    }

    // --- Host-UI-thread side ---
    bool PushAction(AlbwMenuActionRequest req) noexcept {
        if (!req.Pending || req.Kind == AlbwMenuActionKind::None) {
            return false;
        }
        const uint64_t seq = ActionQueuedSeq.load(std::memory_order_relaxed) + 1U;
        req.Seq = seq;
        req.Submitted = true;
        if (!Actions.Push(req)) {
            return false;
        }
        LastQueuedActionKind.store(static_cast<uint8_t>(req.Kind), std::memory_order_relaxed);
        ActionQueuedSeq.store(seq, std::memory_order_release);
        return true;
    }

    bool PushSlotRequest(AlbwSlotRequest req) noexcept {
        if (!req.Pending) {
            return false;
        }
        const uint64_t seq = SlotRequestQueuedSeq.load(std::memory_order_relaxed) + 1U;
        req.Seq = seq;
        req.Submitted = true;
        if (!SlotRequests.Push(req)) {
            return false;
        }
        SlotRequestQueuedSeq.store(seq, std::memory_order_release);
        return true;
    }

    [[nodiscard]] bool HasPendingAction() const noexcept {
        return ActionDoneSeq.load(std::memory_order_acquire) <
               ActionQueuedSeq.load(std::memory_order_relaxed);
    }

    [[nodiscard]] AlbwMenuActionKind PendingActionKind() const noexcept {
        return HasPendingAction()
                   ? static_cast<AlbwMenuActionKind>(LastQueuedActionKind.load(std::memory_order_relaxed))
                   : AlbwMenuActionKind::None;
    }

    [[nodiscard]] bool HasPendingSlotRequest() const noexcept {
        return SlotRequestDoneSeq.load(std::memory_order_acquire) <
               SlotRequestQueuedSeq.load(std::memory_order_relaxed);
    }

    void PublishHostMenu(const AlbwMenuShared& shared) noexcept {
        HostMenu.Publish(
            {shared.Menu.Open, shared.Menu.Tab, shared.Menu.CloseToMinimap, shared.WantWorldPause});
    }

    bool PullGuestToHost(AlbwMenuShared& shared) noexcept {
        if (HostResetRequested.exchange(false, std::memory_order_acq_rel)) {
            shared.Snapshot = MakeDefaultAlbwGuestSnapshot();
            shared.Request = {};
            shared.Action = {};
            shared.WarpRejected = false;
            shared.ReopenSystemMenu = false;
            shared.WantWorldPause = false;
            shared.Menu.Open = false;
            shared.Menu.Objective = {};
            shared.Menu.Objectives = {};
            shared.Menu.ObjectiveCount = 0U;
            PublishHostMenu(shared);
        }
        if (WarpRejected.exchange(false, std::memory_order_acq_rel)) {
            shared.WarpRejected = true;
        }
        if (ReopenSystemMenu.exchange(false, std::memory_order_acq_rel)) {
            shared.ReopenSystemMenu = true;
        }
        const AlbwMenuActionKind inFlight = PendingActionKind();
        if (inFlight != AlbwMenuActionKind::None) {
            shared.Action = {true, inFlight, 0.0F, 0.0F, 0U, true,
                             ActionQueuedSeq.load(std::memory_order_relaxed)};
        } else {
            shared.Action = {};
        }
        shared.Request.Pending = HasPendingSlotRequest();
        shared.Request.Submitted = shared.Request.Pending;

        const uint64_t gen = Snapshots.Generation();
        if (gen != 0U && gen != shared.Menu.LastSerial) {
            AlbwGuestSnapshot latest = MakeDefaultAlbwGuestSnapshot();
            uint64_t readGen = 0U;
            if (Snapshots.TryRead(latest, 8U, &readGen)) {
                shared.Snapshot = latest;
                shared.Serial = readGen;
                shared.Menu.LastSerial = readGen;
                return true;
            }
        }
        return false;
    }

    void PushHostToGuest(AlbwMenuShared& shared) noexcept {
        if (shared.Action.Pending && !shared.Action.Submitted) {
            if (PushAction(shared.Action)) {
                shared.Action.Submitted = true;
                shared.Action.Seq = ActionQueuedSeq.load(std::memory_order_relaxed);
            }
        }
        if (shared.Request.Pending && !shared.Request.Submitted) {
            if (PushSlotRequest(shared.Request)) {
                shared.Request.Submitted = true;
                shared.Request.Seq = SlotRequestQueuedSeq.load(std::memory_order_relaxed);
            }
        }
        PublishHostMenu(shared);
    }

    void ResetAllForTest() noexcept {
        Snapshots.Publish(MakeDefaultAlbwGuestSnapshot());
        Actions.Clear();
        SlotRequests.Clear();
        HostMenu.Publish(MakeDefaultAlbwHostMenuMirror());
        ActionQueuedSeq.store(0U, std::memory_order_relaxed);
        ActionDoneSeq.store(0U, std::memory_order_relaxed);
        LastQueuedActionKind.store(0U, std::memory_order_relaxed);
        SlotRequestQueuedSeq.store(0U, std::memory_order_relaxed);
        SlotRequestDoneSeq.store(0U, std::memory_order_relaxed);
        WarpRejected.store(false, std::memory_order_relaxed);
        ReopenSystemMenu.store(false, std::memory_order_relaxed);
        HostResetRequested.store(false, std::memory_order_relaxed);
    }
};

namespace detail {
inline AlbwMenuShared& MenuShared() noexcept {
    static AlbwMenuShared shared{};
    return shared;
}
inline AlbwMenuTransport& MenuTransport() noexcept {
    static AlbwMenuTransport transport{};
    return transport;
}
inline void ResetMenuStateForTest() noexcept {
    AlbwMenuTransport& transport = MenuTransport();
    transport.ResetAllForTest();
    AlbwMenuShared& shared = MenuShared();
    shared = {};
    shared.Snapshot = MakeDefaultAlbwGuestSnapshot();
    const uint64_t gen = transport.Snapshots.Generation();
    shared.Serial = gen;
    shared.Menu.LastSerial = gen;
}
} // namespace detail

// ---------------------------------------------------------------------------
// Responsive Layout (Maximized Map on -, Rich Framed Pause Menu on +)
// ---------------------------------------------------------------------------

struct AlbwMenuLayout {
    float Width = 1280.0F;
    float Height = 720.0F;
    float S = 1.0F;
    float Pad = 18.0F;
    StarboardCtr::TitleOverlayRect Panel{};
    StarboardCtr::TitleOverlayRect Body{};
    StarboardCtr::TitleOverlayRect Footer{};
    // Top header pills: Close on left, optional Maiamai toggle next to Close,
    // Map/Menu switch on right, optional Bell on Map.
    StarboardCtr::TitleOverlayRect ClosePill{};
    StarboardCtr::TitleOverlayRect MaiamaiPill{};
    StarboardCtr::TitleOverlayRect SwitchPill{};
    StarboardCtr::TitleOverlayRect BellPill{};
    StarboardCtr::TitleOverlayRect KinstaPromptPill{};
    // The 3 pause menu tabs: [0]=Items, [1]=Gear, [2]=System.
    std::array<StarboardCtr::TitleOverlayRect, 3> PauseTabs{};
    // System tab option cards: [0]=Continue, [1]=Settings, [2]=Return to Title.
    std::array<StarboardCtr::TitleOverlayRect, kAlbwSystemOptionCount> SystemCards{};
    AlbwMapCrop MapCrop{};
    StarboardCtr::TitleOverlayRect MapRect{};
    StarboardCtr::TitleOverlayRect Minimap{};
};

[[nodiscard]] inline AlbwMenuLayout AlbwComputeMenuLayout(float width, float height, int8_t world,
                                                          AlbwMenuTab tab = AlbwMenuTab::Map,
                                                          bool warpActive = false,
                                                          bool kinstaActive = false) noexcept {
    AlbwMenuLayout layout;
    layout.Width = width;
    layout.Height = height;
    const float s = height / 720.0F;
    layout.S = s;
    const bool isMap = (tab == AlbwMenuTab::Map);
    layout.Pad = (isMap ? 12.0F : 18.0F) * s;
    const float panelWidth = std::min(width - 40.0F * s, (isMap ? 1180.0F : 1200.0F) * s);
    // Keep a symmetric TV-safe vertical margin (40 px at 720p / 60 px at 1080p)
    // so the gold panel border clears the bottom-left FPS counter pill cleanly.
    const float panelHeight = 640.0F * s;
    layout.Panel = {std::round((width - panelWidth) * 0.5F),
                    std::round((height - panelHeight) * 0.5F), panelWidth, panelHeight};

    const float headerH = (isMap ? 52.0F : 60.0F) * s;
    const bool hasFooter = (tab == AlbwMenuTab::Items || tab == AlbwMenuTab::System);
    const float footerH = hasFooter ? 36.0F * s : 0.0F;
    const float footerGap = hasFooter ? 10.0F * s : 0.0F;
    layout.Body = {layout.Panel.X + layout.Pad, layout.Panel.Y + headerH,
                   layout.Panel.W - layout.Pad * 2.0F,
                   layout.Panel.H - headerH - layout.Pad - footerH - footerGap};
    if (hasFooter) {
        layout.Footer = {layout.Body.X, layout.Body.Y + layout.Body.H + footerGap, layout.Body.W, footerH};
    }

    const float pillH = 34.0F * s;
    const float pillY = layout.Panel.Y + (headerH - pillH) * 0.5F;
    const float sidePillW = 128.0F * s;
    layout.ClosePill = {layout.Panel.X + layout.Pad, pillY, sidePillW, pillH};
    layout.SwitchPill = {layout.Panel.X + layout.Panel.W - layout.Pad - sidePillW, pillY, sidePillW, pillH};
    if (isMap) {
        const float maiamaiW = 176.0F * s;
        layout.MaiamaiPill = {layout.ClosePill.X + layout.ClosePill.W + 12.0F * s, pillY, maiamaiW, pillH};
        const float bellW = 204.0F * s;
        layout.BellPill = {layout.SwitchPill.X - bellW - 12.0F * s, pillY, bellW, pillH};
    }

    const float tabW = 152.0F * s;
    const float tabGap = 12.0F * s;
    const float tabsTotalW = tabW * 3.0F + tabGap * 2.0F;
    const float tabsX = layout.Panel.X + (layout.Panel.W - tabsTotalW) * 0.5F;
    for (size_t i = 0U; i < layout.PauseTabs.size(); ++i) {
        layout.PauseTabs[i] = {tabsX + (tabW + tabGap) * static_cast<float>(i), pillY, tabW, pillH};
    }

    // System tab centered pause-style buttons.
    const float cardW = std::min(440.0F * s, layout.Body.W - 40.0F * s);
    const float cardH = 68.0F * s;
    const float cardGap = 22.0F * s;
    const float totalCardsH = cardH * static_cast<float>(kAlbwSystemOptionCount) +
                              cardGap * static_cast<float>(kAlbwSystemOptionCount - 1);
    const float cardX = layout.Body.X + (layout.Body.W - cardW) * 0.5F;
    const float cardY0 = layout.Body.Y + (layout.Body.H - totalCardsH) * 0.5F;
    for (int i = 0; i < kAlbwSystemOptionCount; ++i) {
        layout.SystemCards[static_cast<size_t>(i)] = {cardX, cardY0 + (cardH + cardGap) * static_cast<float>(i),
                                                      cardW, cardH};
    }

    layout.MapCrop = AlbwMapTabCropFor(world, warpActive, kinstaActive);
    const float sourceWidth = static_cast<float>(layout.MapCrop.Right - layout.MapCrop.Left);
    const float sourceHeight = static_cast<float>(layout.MapCrop.Bottom - layout.MapCrop.Top);
    const float mapH = layout.Body.H;
    const float mapW = std::min(layout.Body.W, std::round(mapH * sourceWidth / sourceHeight));
    layout.MapRect = {std::round(layout.Body.X + (layout.Body.W - mapW) * 0.5F), std::round(layout.Body.Y), mapW,
                      std::round(mapH)};
    const float diameter = std::round(176.0F * s);
    layout.Minimap = {std::round(width * 0.0375F),
                      height - std::round(height * 0.0375F) - diameter - std::round(18.0F * s),
                      diameter, diameter};
    const float promptW = std::round(146.0F * s);
    const float promptH = std::round(44.0F * s);
    layout.KinstaPromptPill = {std::round(width * 0.0375F),
                               height - std::round(height * 0.0375F) - promptH - std::round(18.0F * s),
                               promptW, promptH};
    return layout;
}

[[nodiscard]] constexpr bool AlbwRectContains(const StarboardCtr::TitleOverlayRect& rect, float x,
                                              float y) noexcept {
    return rect.Valid() && x >= rect.X && y >= rect.Y && x < rect.X + rect.W && y < rect.Y + rect.H;
}

inline void AlbwMapPointFromPicture(const AlbwMenuLayout& layout, float x, float y, float* mapX,
                                    float* mapY) noexcept {
    const float u = std::clamp((x - layout.MapRect.X) / layout.MapRect.W, 0.0F, 1.0F);
    const float v = std::clamp((y - layout.MapRect.Y) / layout.MapRect.H, 0.0F, 1.0F);
    *mapX = std::min(static_cast<float>(layout.MapCrop.Left) +
                         u * static_cast<float>(layout.MapCrop.Right - layout.MapCrop.Left),
                     static_cast<float>(layout.MapCrop.Right) - 1.0F);
    *mapY = std::min(static_cast<float>(layout.MapCrop.Top) +
                         v * static_cast<float>(layout.MapCrop.Bottom - layout.MapCrop.Top),
                     static_cast<float>(layout.MapCrop.Bottom) - 1.0F);
}

// Inverts the compact LowerPopupTransform when touching inside the shrunken
// pin-picker callout so every button aligns 1:1 with the cursor or finger.
inline void AlbwInvertLowerPopupTouch(const StarboardCtr::TitleOverlayInput& input, float* touchX,
                                      float* touchY) noexcept {
    if (!input.LowerPopupActive) {
        return;
    }
    const float dstW = input.LowerPopupDstRight - input.LowerPopupDstLeft;
    const float dstH = input.LowerPopupDstBottom - input.LowerPopupDstTop;
    const float srcW = input.LowerPopupSrcRight - input.LowerPopupSrcLeft;
    const float srcH = input.LowerPopupSrcBottom - input.LowerPopupSrcTop;
    if (dstW <= 1.0F || dstH <= 1.0F || srcW <= 1.0F || srcH <= 1.0F) {
        return;
    }
    const float scaleX = dstW / srcW;
    const float scaleY = dstH / srcH;
    const float padL = 80.0F * scaleX;
    const float padR = 80.0F * scaleX;
    const float padT = 80.0F * scaleY;
    const float padB = 80.0F * scaleY;
    if (*touchX >= input.LowerPopupDstLeft - padL && *touchX <= input.LowerPopupDstRight + padR &&
        *touchY >= input.LowerPopupDstTop - padT && *touchY <= input.LowerPopupDstBottom + padB) {
        const float u = (*touchX - input.LowerPopupDstLeft) / dstW;
        const float v = (*touchY - input.LowerPopupDstTop) / dstH;
        *touchX = std::clamp(input.LowerPopupSrcLeft + u * srcW, 0.0F, 319.0F);
        *touchY = std::clamp(input.LowerPopupSrcTop + v * srcH, 0.0F, 239.0F);
    }
}

[[nodiscard]] inline AlbwMapPoint AlbwPlayerOnMap(const AlbwMenuState& menu,
                                                  const AlbwGuestSnapshot& snapshot) noexcept {
    if (AlbwIsDungeon(snapshot.World)) {
        return snapshot.DungeonPlayerValid
                   ? AlbwMapPoint{true, snapshot.DungeonPlayerX, snapshot.DungeonPlayerY}
                   : AlbwMapPoint{};
    }
    const AlbwMapPlacement map = AlbwMapPlacementFor(snapshot.World);
    if (map.Scale > 0.0F && std::isfinite(snapshot.PosX) && std::isfinite(snapshot.PosZ)) {
        return {true, map.OriginX + snapshot.PosX * map.Scale, map.OriginY + snapshot.PosZ * map.Scale};
    }
    return menu.Player;
}

inline void AlbwPlaceMapCursor(AlbwMenuState& menu, const AlbwGuestSnapshot& snapshot,
                               bool warpActive = false) noexcept {
    const AlbwMapCrop crop = AlbwMapTabCropFor(snapshot.World, warpActive);
    const AlbwMapPlacement map = AlbwMapPlacementFor(snapshot.World);
    float x = 0.5F * static_cast<float>(crop.Left + crop.Right);
    float y = 0.5F * static_cast<float>(crop.Top + crop.Bottom);
    if (!warpActive) {
        if (AlbwIsDungeon(snapshot.World)) {
            // In dungeons the interactive controls are the left-column floor
            // selector buttons (3F/2F/1F, x=8..62); start the (A) cursor cleanly
            // on the floor column instead of obscuring Link's icon on the map.
            x = 35.0F;
            y = 112.0F;
        } else {
            x = 0.5F * static_cast<float>(map.Left + map.Right);
            y = 0.5F * static_cast<float>(map.Top + map.Bottom);
            if (snapshot.MapPaneValid && AlbwIsOverworld(snapshot.World) && snapshot.PlayerValid &&
                std::isfinite(snapshot.PosX) && std::isfinite(snapshot.PosZ)) {
                x = 145.0F + snapshot.MapPanePosX + kAlbwMapWorldToPanScale * snapshot.PosX * snapshot.MapPaneScaleX;
                y = 104.0F - snapshot.MapPanePosY + kAlbwMapWorldToPanScale * snapshot.PosZ * snapshot.MapPaneScaleY;
            } else {
                const AlbwMapPoint player = AlbwPlayerOnMap(menu, snapshot);
                if (player.Known) {
                    x = menu.MapView.X(player.X);
                    y = menu.MapView.Y(player.Y);
                }
            }
        }
    }
    menu.MapCursorX = std::clamp(x, static_cast<float>(crop.Left), static_cast<float>(crop.Right) - 1.0F);
    menu.MapCursorY = std::clamp(y, static_cast<float>(crop.Top), static_cast<float>(crop.Bottom) - 1.0F);
}

[[nodiscard]] constexpr std::string_view AlbwButtonTokenName(uint32_t button) noexcept {
    namespace B = StarboardCtr::TitleOverlayButton;
    switch (button) {
    case B::A: return "[A]";
    case B::B: return "[B]";
    case B::X: return "[X]";
    case B::Y: return "[Y]";
    case B::L: return "[L]";
    case B::R: return "[R]";
    case B::ZL: return "[ZL]";
    case B::ZR: return "[ZR]";
    case B::Plus: return "[+]";
    case B::Minus: return "[-]";
    case B::L3: return "[L3]";
    case B::R3: return "[R3]";
    case B::Up: return "[Up]";
    case B::Down: return "[Down]";
    case B::Left: return "[Left]";
    case B::Right: return "[Right]";
    default: return "";
    }
}

// Rewrites MSBT button tokens ([L], [R], [ZL], [ZR]) in Gear/Item descriptions
// in a single pass using the player's live Starboard Button Mapping.
[[nodiscard]] inline std::string AlbwFormatBoundButtonTokens(std::string_view text,
                                                             const AlbwMenuState& menu) {
    if (text.find('[') == std::string_view::npos) {
        return std::string(text);
    }
    std::string out;
    out.reserve(text.size() + 8U);
    for (size_t i = 0U; i < text.size();) {
        if (text[i] == '[') {
            if (text.substr(i, 3U) == "[L]") {
                const auto rep = AlbwButtonTokenName(menu.BootsGlyph);
                out.append(rep.empty() ? "[L]" : rep);
                i += 3U;
                continue;
            }
            if (text.substr(i, 3U) == "[R]") {
                const auto rep = AlbwButtonTokenName(menu.ShieldGlyph);
                out.append(rep.empty() ? "[R]" : rep);
                i += 3U;
                continue;
            }
            if (text.substr(i, 4U) == "[ZL]") {
                const auto rep = AlbwButtonTokenName(menu.ZoomOutGlyph);
                out.append(rep.empty() ? "[ZL]" : rep);
                i += 4U;
                continue;
            }
            if (text.substr(i, 4U) == "[ZR]") {
                const auto rep = AlbwButtonTokenName(menu.ZoomInGlyph);
                out.append(rep.empty() ? "[ZR]" : rep);
                i += 4U;
                continue;
            }
        }
        out.push_back(text[i++]);
    }
    return out;
}

struct AlbwRenderedMapPane {
    float OriginX = 145.0F;
    float OriginY = 104.0F;
    float ScaleX = kAlbwMapZoomOutScale;
    float ScaleY = kAlbwMapZoomOutScale;
};

// Locks the map origin and scale to FieldMap's exact continuous float pane
// coordinates whenever MapPaneValid is available so zoomed-in and zoomed-out
// minimap panning never inherits 1-frame LowerMarks phase jitter; falls back
// to rendered LowerMarks quad coordinates when guest pane state is unavailable.
[[nodiscard]] inline AlbwRenderedMapPane AlbwResolveRenderedMapPane(const AlbwMapView& view,
                                                                    const AlbwGuestSnapshot& snapshot) noexcept {
    AlbwRenderedMapPane pane{};
    if (snapshot.MapPaneValid) {
        if (snapshot.MapZoomState == 0U) {
            pane.OriginX = 145.0F;
            pane.OriginY = 104.0F;
            pane.ScaleX = kAlbwMapZoomOutScale;
            pane.ScaleY = kAlbwMapZoomOutScale;
        } else if (snapshot.MapZoomState == 2U) {
            pane.OriginX = 145.0F + snapshot.MapPanePosX;
            pane.OriginY = 104.0F - snapshot.MapPanePosY;
            pane.ScaleX = 1.0F;
            pane.ScaleY = 1.0F;
        } else {
            // During zoomingIn (1) and zoomingOut (3), FieldMap->mapPane holds
            // the exact continuous pan and scale (23/64..1.0) that PICA renders
            // with; never override it with LowerMarks `view.Zoom()`, whose
            // 256->512 quad mapping overshoots scale mid-zoom and drifts Link.
            pane.OriginX = 145.0F + snapshot.MapPanePosX;
            pane.OriginY = 104.0F - snapshot.MapPanePosY;
            pane.ScaleX = snapshot.MapPaneScaleX;
            pane.ScaleY = snapshot.MapPaneScaleY;
        }
        // Cross-check steady zoom mode against the actually rendered lower-screen
        // FieldMap quad (`view`): on area-border zoom switches, guest MapZoomState
        // can flip 1 frame ahead of the lower texture (256px vs 512px).
        if (view.Seen) {
            if (snapshot.MapZoomState == 2U && view.Size <= kAlbwMapPictureSize + 8.0F) {
                pane.OriginX = view.CentreX();
                pane.OriginY = view.CentreY();
                pane.ScaleX = kAlbwMapZoomOutScale;
                pane.ScaleY = kAlbwMapZoomOutScale;
            } else if (snapshot.MapZoomState == 0U && view.Size > 490.0F) {
                pane.OriginX = view.CentreX();
                pane.OriginY = view.CentreY();
                pane.ScaleX = 1.0F;
                pane.ScaleY = 1.0F;
            }
        }
        return pane;
    }
    const bool steadyZoomedIn = view.Seen && view.Size > 490.0F;
    const bool steadyZoomedOut = view.Seen && view.Size <= kAlbwMapPictureSize + 4.0F;
    if (steadyZoomedIn) {
        pane.OriginX = view.CentreX();
        pane.OriginY = view.CentreY();
        pane.ScaleX = 1.0F;
        pane.ScaleY = 1.0F;
        return pane;
    }
    if (steadyZoomedOut) {
        pane.OriginX = view.CentreX();
        pane.OriginY = view.CentreY();
        pane.ScaleX = kAlbwMapZoomOutScale;
        pane.ScaleY = kAlbwMapZoomOutScale;
        return pane;
    }
    pane.OriginX = 145.0F;
    pane.OriginY = 104.0F;
    pane.ScaleX = kAlbwMapZoomOutScale;
    pane.ScaleY = kAlbwMapZoomOutScale;
    return pane;
}

// Exact minimap source crop: locks onto the rendered FieldMap->mapPane quad
// so Link stays dead-centred across every zoom level & animation with zero jitter.
[[nodiscard]] inline AlbwMinimapSource AlbwMinimapSourceForSnapshot(const AlbwMenuState& menu,
                                                                    const AlbwGuestSnapshot& snapshot,
                                                                    float half) noexcept {
    const AlbwMapPlacement placement = AlbwMapPlacementFor(snapshot.World);
    if (snapshot.MapPaneValid && AlbwIsOverworld(snapshot.World) && snapshot.PlayerValid &&
        std::isfinite(snapshot.PosX) && std::isfinite(snapshot.PosZ)) {
        const AlbwRenderedMapPane pane = AlbwResolveRenderedMapPane(menu.MapView, snapshot);
        const float linkX = pane.OriginX + kAlbwMapWorldToPanScale * snapshot.PosX * pane.ScaleX;
        const float linkY = pane.OriginY + kAlbwMapWorldToPanScale * snapshot.PosZ * pane.ScaleY;
        const float zoomT = std::clamp(
            (pane.ScaleX - kAlbwMapZoomOutScale) / (1.0F - kAlbwMapZoomOutScale), 0.0F, 1.0F);
        const float span = 1.0F + (kAlbwMinimapZoomedSpan - 1.0F) * zoomT;
        const float mapWidth = static_cast<float>(placement.Right - placement.Left);
        const float mapHeight = static_cast<float>(placement.Bottom - placement.Top);
        const float size = std::min({half * 2.0F * span, mapWidth, mapHeight});
        const float cx = std::clamp(linkX, static_cast<float>(placement.Left), static_cast<float>(placement.Right));
        const float cy = std::clamp(linkY, static_cast<float>(placement.Top), static_cast<float>(placement.Bottom));
        return {cx - size * 0.5F, cy - size * 0.5F, cx + size * 0.5F, cy + size * 0.5F};
    }
    if (AlbwIsDungeon(snapshot.World) && snapshot.DungeonPlayerValid &&
        std::isfinite(snapshot.DungeonPlayerX) && std::isfinite(snapshot.DungeonPlayerY)) {
        // Keep the dungeon minimap quite zoomed out (~82% of the full dungeon
        // floor square, vs the cramped overworld minimap crop) while centring
        // around Link and softly clamping extreme-corner overhang to <= 25% of
        // the aperture so the circle stays filled with dungeon rooms.
        constexpr float kDungeonMinimapSpanFraction = 0.82F;
        constexpr float kDungeonMinimapMaxOverhangFraction = 0.25F;
        const float mapWidth = static_cast<float>(placement.Right - placement.Left);
        const float mapHeight = static_cast<float>(placement.Bottom - placement.Top);
        const float baseSpan = std::min(mapWidth, mapHeight);
        const float size = std::min(baseSpan * kDungeonMinimapSpanFraction, baseSpan);
        const float halfSize = size * 0.5F;
        const float maxOverhang = size * kDungeonMinimapMaxOverhangFraction;
        const float midX = 0.5F * static_cast<float>(placement.Left + placement.Right);
        const float midY = 0.5F * static_cast<float>(placement.Top + placement.Bottom);
        const float minCx = std::min(static_cast<float>(placement.Left) + halfSize - maxOverhang, midX);
        const float maxCx = std::max(static_cast<float>(placement.Right) - halfSize + maxOverhang, midX);
        const float minCy = std::min(static_cast<float>(placement.Top) + halfSize - maxOverhang, midY);
        const float maxCy = std::max(static_cast<float>(placement.Bottom) - halfSize + maxOverhang, midY);
        const float cx = std::clamp(snapshot.DungeonPlayerX, minCx, maxCx);
        const float cy = std::clamp(snapshot.DungeonPlayerY, minCy, maxCy);
        return {cx - halfSize, cy - halfSize, cx + halfSize, cy + halfSize};
    }
    const AlbwMapPoint player = AlbwPlayerOnMap(menu, snapshot);
    return AlbwMinimapSourceAround(placement, player.Known, player.X, player.Y, half, menu.MapView);
}

constexpr void AlbwLeaveMapTab(AlbwMenuState& menu) noexcept {
    menu.MapTouching = false;
    menu.MapLive = false;
    menu.MapFinger = false;
}

[[nodiscard]] constexpr int AlbwMoveCursor(int cursor, uint32_t repeated) noexcept {
    namespace B = StarboardCtr::TitleOverlayButton;
    int column = cursor % kAlbwMenuColumns;
    int row = cursor / kAlbwMenuColumns;
    if ((repeated & B::Left) != 0U) column = (column + kAlbwMenuColumns - 1) % kAlbwMenuColumns;
    if ((repeated & B::Right) != 0U) column = (column + 1) % kAlbwMenuColumns;
    if ((repeated & B::Up) != 0U) row = (row + kAlbwMenuRows - 1) % kAlbwMenuRows;
    if ((repeated & B::Down) != 0U) row = (row + 1) % kAlbwMenuRows;
    return row * kAlbwMenuColumns + column;
}

[[nodiscard]] inline bool AlbwMinimapUp(const AlbwMenuShared& shared) noexcept {
    const AlbwMenuState& menu = shared.Menu;
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    const bool alive = snapshot.MaxHp == 0U || snapshot.Hp > 0U;
    // Evaluate event grace using InputSeconds as well so Draw/Visible calls
    // preceding HandleInput on the first frame of a region crossing never drop
    // the minimap for a single frame.
    const bool eventGrace =
        !menu.MinimapReenterGuard &&
        (menu.EventGrace ||
         (snapshot.EventActive && !menu.EventDialogLatched && menu.InputSeconds > 0.0 &&
          (menu.InputSeconds - menu.SteadyAt < kAlbwMinimapGraceSeconds)));
    return menu.MinimapEnabled && !menu.HideHud && snapshot.PlayerValid && alive &&
           !snapshot.PauseMenuActive && !snapshot.KinstaMapActive && !snapshot.KinstaTutorialActive &&
           (!snapshot.EventActive || eventGrace) && !menu.DialogVisible && !menu.LowerScreenShown &&
           (menu.LowerHudPresent || menu.LowerHudDebounced) && menu.MapOnLower && !menu.LowerShaded;
}

[[nodiscard]] inline bool AlbwKinstaTutorialOverlayVisible(const AlbwMenuShared& shared) noexcept {
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    const bool alive = snapshot.MaxHp == 0U || snapshot.Hp > 0U;
    return !shared.Menu.Open && snapshot.PlayerValid && alive && !shared.Menu.LowerScreenShown &&
           (snapshot.KinstaTutorialActive || (snapshot.EventActive && snapshot.KinstaMapOpen));
}

[[nodiscard]] inline bool AlbwWarpDialogHidden(const AlbwMenuShared& shared) noexcept {
    const AlbwMenuState& menu = shared.Menu;
    const bool warpTopStillVisible = shared.Snapshot.WarpTopUiActive || menu.WarpTopUiTailFrames > 0U;
    return menu.Open && menu.Tab == AlbwMenuTab::Map && menu.WarpConfirmedLatched && !warpTopStillVisible;
}

// One host frame of menu input. Pure: everything it reads and writes is in `shared`.
[[nodiscard]] inline StarboardCtr::TitleOverlayInputResult AlbwMenuHandleInputImpl(
    AlbwMenuShared& shared, const StarboardCtr::TitleOverlayInput& input) noexcept {
    namespace B = StarboardCtr::TitleOverlayButton;
    constexpr uint32_t kAllButtons = B::A | B::B | B::X | B::Y | B::L | B::R | B::ZL | B::ZR | B::Plus |
                                     B::Minus | B::Directions;
    AlbwMenuState& menu = shared.Menu;
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    menu.InputSeconds = input.Seconds;
    menu.DialogVisible = input.DialogVisible;
    menu.LowerScreenShown = input.LowerScreenShown;
    menu.LowerHudPresent = input.LowerHudPresent;
    if (!snapshot.PlayerValid) {
        menu.LowerHudMissingFrames = 0U;
        menu.LowerHudDebounced = false;
    } else if (input.LowerHudPresent) {
        menu.LowerHudMissingFrames = 0U;
        menu.LowerHudDebounced = true;
    } else if (menu.LowerHudDebounced && menu.LowerHudMissingFrames < kAlbwMinimapHudMissingFrames) {
        ++menu.LowerHudMissingFrames;
    } else {
        menu.LowerHudDebounced = false;
    }
    menu.HideHud = input.HideHud;
    if (input.GuestPadValid) {
        menu.BootsGlyph = input.GlyphForGuestL;
        menu.ShieldGlyph = input.GlyphForGuestR;
        menu.ZoomOutGlyph = input.GlyphForGuestZl;
        menu.ZoomInGlyph = input.GlyphForGuestZr;
        AlbwTriggersAsShouldersTextFlag().store(
            input.GlyphForGuestL == B::ZL || input.GlyphForGuestR == B::ZR,
            std::memory_order_relaxed);
    }
    const uint32_t zoomPressed = input.GuestPadValid ? input.GuestPressed : input.Pressed;

    const bool pointerPressed = input.PointerDown && !menu.PointerWasDown;
    menu.PointerWasDown = input.PointerDown;

    const AlbwMapPoint playerBefore = menu.Player;
    const AlbwMapView viewBefore = menu.MapView;
    const auto objectiveBefore = menu.Objective;
    const auto objectivesBefore = menu.Objectives;
    const uint8_t objectiveCountBefore = menu.ObjectiveCount;
    {
        const AlbwMapPlacement placement = AlbwMapPlacementFor(snapshot.World);
        const bool dead = snapshot.MaxHp > 0U && snapshot.Hp == 0U;
        if (!snapshot.PlayerValid || dead || snapshot.World < 0) {
            menu.Player = {};
            menu.Objective = {};
            menu.Objectives = {};
            menu.ObjectiveCount = 0U;
            menu.SmoothSourceValid = false;
            menu.SmoothPaneValid = false;
        } else if (AlbwIsDungeon(snapshot.World)) {
            menu.Player = snapshot.DungeonPlayerValid
                              ? AlbwMapPoint{true, snapshot.DungeonPlayerX, snapshot.DungeonPlayerY}
                              : AlbwMapPoint{};
        } else {
            if (AlbwIsOverworld(snapshot.World) && AlbwIsOverworld(menu.LastWorld) &&
                snapshot.World != menu.LastWorld) {
                menu.Objective = {};
                menu.Objectives = {};
                menu.ObjectiveCount = 0U;
                menu.SmoothSourceValid = false;
                menu.SmoothPaneValid = false;
            }
            if (placement.Scale > 0.0F && std::isfinite(snapshot.PosX) && std::isfinite(snapshot.PosZ)) {
                menu.Player = {true, placement.OriginX + snapshot.PosX * placement.Scale,
                               placement.OriginY + snapshot.PosZ * placement.Scale};
            } else {
                menu.Player = AlbwFollowPlayerIcon(input, placement, menu.Player);
            }
        }
        if (snapshot.World != menu.LastWorld) {
            menu.SmoothSourceValid = false;
            menu.SmoothPaneValid = false;
            if (menu.LastWorld >= 0 && (snapshot.EventActive || !menu.MinimapWasUp || menu.LowerShaded)) {
                menu.MinimapReenterGuard = true;
                menu.MinimapReenterFrames = 0U;
                menu.EventDialogLatched = true;
            }
            menu.LastWorld = snapshot.World;
        }
        // Keep legacy single-objective test assignments synced into menu.Objectives.
        if (menu.Objective.Known && menu.ObjectiveCount == 0U) {
            menu.Objectives[0] = {true, menu.Objective.X, menu.Objective.Y, 0U};
            menu.ObjectiveCount = 1U;
        }
        std::array<AlbwMapPoint, kAlbwMaxObjectives> knownPts{};
        size_t knownCount = 0U;
        for (size_t i = 0U; i < menu.ObjectiveCount && i < kAlbwMaxObjectives; ++i) {
            if (menu.Objectives[i].Known) {
                knownPts[knownCount++] = {true, menu.Objectives[i].X, menu.Objectives[i].Y};
            }
        }
        menu.MapView = AlbwReadMapViewAround(input, placement, menu.Player.Known, menu.Player.X, menu.Player.Y,
                                             std::span<const AlbwMapPoint>(knownPts.data(), knownCount));
        const bool steadyZoomedOut =
            menu.MapView.Seen && !menu.MapView.Zoomed() && !menu.MapView.IsZoomTransition() &&
            (!snapshot.MapPaneValid || snapshot.MapZoomState == 0U) && !snapshot.WarpActive &&
            !shared.Action.Pending;
        if (AlbwIsOverworld(snapshot.World) && !menu.MapView.IsZoomTransition() && !snapshot.WarpActive &&
            !snapshot.GuestObjectivesValid) {
            std::array<bool, kAlbwMaxObjectives> seenThisFrame{};
            for (size_t i = 0U; i < menu.MapView.MarkCount; ++i) {
                if (menu.MapView.Marks[i].Kind != AlbwMapMarkKind::Objective) {
                    continue;
                }
                const float mx = menu.MapView.Marks[i].X;
                const float my = menu.MapView.Marks[i].Y;
                bool matched = false;
                for (size_t j = 0U; j < menu.ObjectiveCount && j < kAlbwMaxObjectives; ++j) {
                    if (menu.Objectives[j].Known &&
                        std::hypot(mx - menu.Objectives[j].X, my - menu.Objectives[j].Y) <= 6.0F) {
                        menu.Objectives[j].X = mx;
                        menu.Objectives[j].Y = my;
                        menu.Objectives[j].MissingFrames = 0U;
                        seenThisFrame[j] = true;
                        matched = true;
                        break;
                    }
                }
                if (!matched && steadyZoomedOut && menu.ObjectiveCount < kAlbwMaxObjectives) {
                    const size_t slot = menu.ObjectiveCount++;
                    menu.Objectives[slot] = {true, mx, my, 0U};
                    seenThisFrame[slot] = true;
                }
            }
            if (steadyZoomedOut && menu.Player.Known) {
                const uint8_t clearLimit = snapshot.MapPaneValid ? kAlbwObjectiveClearFrames : uint8_t{1U};
                uint8_t writeIdx = 0U;
                for (size_t j = 0U; j < menu.ObjectiveCount && j < kAlbwMaxObjectives; ++j) {
                    if (!menu.Objectives[j].Known) {
                        continue;
                    }
                    if (!seenThisFrame[j]) {
                        if (menu.Objectives[j].MissingFrames < 255U) {
                            ++menu.Objectives[j].MissingFrames;
                        }
                        if (menu.Objectives[j].MissingFrames >= clearLimit) {
                            continue;
                        }
                    }
                    menu.Objectives[writeIdx++] = menu.Objectives[j];
                }
                for (size_t j = writeIdx; j < kAlbwMaxObjectives; ++j) {
                    menu.Objectives[j] = {};
                }
                menu.ObjectiveCount = writeIdx;
            }
            if (menu.ObjectiveCount > 0U && menu.Objectives[0].Known) {
                menu.Objective = {true, menu.Objectives[0].X, menu.Objectives[0].Y};
            } else {
                menu.Objective = {};
            }
        }
    }
    menu.LowerShaded = false;
    for (size_t i = 0U; i < std::min<size_t>(input.LowerMarkCount, input.LowerMarks.size()); ++i) {
        menu.LowerShaded = menu.LowerShaded || input.LowerMarks[i].Probe == kAlbwProbeLowerShade;
    }
    const bool mapShown = menu.MapView.Seen || AlbwIsDungeon(snapshot.World) || snapshot.World < 0;
    {
        const bool clean = mapShown && !menu.LowerShaded && snapshot.PlayerValid;
        const bool free = !menu.Open && !menu.CloseToMinimap && !input.LowerScreenShown && snapshot.PlayerValid &&
                          menu.MinimapEnabled && !menu.HideHud;
        if (menu.PictureHeld) {
            menu.HeldMapGone = menu.HeldMapGone || !mapShown;
            menu.HeldCleanFrames = clean ? static_cast<uint8_t>(std::min<int>(menu.HeldCleanFrames + 1, 255)) : 0U;
            if (!free || snapshot.World != menu.HeldWorld || input.Seconds - menu.HeldAt > kAlbwPictureHoldSeconds ||
                (clean && (!menu.HeldMapGone || menu.HeldCleanFrames >= kAlbwPictureHoldCleanFrames))) {
                menu.PictureHeld = false;
                menu.HeldMapGone = false;
            }
        } else if (free && menu.LowerClean && !clean) {
            menu.PictureHeld = true;
            menu.HeldMapGone = !mapShown;
            menu.HeldAt = input.Seconds;
            menu.HeldWorld = snapshot.World;
            menu.HeldCleanFrames = 0U;
        }
        menu.LowerClean = clean;
    }
    if (menu.PictureHeld && menu.HeldMapGone) {
        menu.Player = playerBefore;
        menu.MapView = viewBefore;
        menu.Objective = objectiveBefore;
        menu.Objectives = objectivesBefore;
        menu.ObjectiveCount = objectiveCountBefore;
        menu.MapMissingFrames = 0U;
        menu.MapOnLower = true;
    } else if (mapShown) {
        menu.MapMissingFrames = 0U;
        menu.MapOnLower = true;
    } else if (menu.MapMissingFrames < kAlbwMinimapMissingFrames) {
        ++menu.MapMissingFrames;
    } else {
        menu.MapOnLower = false;
    }
    if (input.Blocked) {
        menu.HeldAt = input.Seconds;
        menu.SteadyAt = input.Seconds;
    } else if (!snapshot.EventActive) {
        menu.SteadyAt = input.Seconds;
        menu.EventDialogLatched = false;
    } else if (menu.DialogVisible || menu.LowerShaded) {
        menu.EventDialogLatched = true;
    }
    if (menu.DialogVisible || menu.LowerShaded) {
        menu.MinimapReenterGuard = true;
    }
    menu.EventGrace = snapshot.EventActive && !menu.EventDialogLatched &&
                      (input.Seconds - menu.SteadyAt < kAlbwMinimapGraceSeconds);
    // Track minimap visibility transitions on every host frame (including hidden
    // frames where Draw is not invoked) so MinimapUpAt and frame-counted
    // MinimapReenterGuard suppress 1-5 frame transient pops (e.g. dialogue/sign
    // page turns) regardless of dt.
    const bool minimapOnlyNow = !menu.Open && !menu.CloseToMinimap && AlbwMinimapUp(shared);
    if (menu.Open) {
        menu.MinimapReenterGuard = false;
        menu.MinimapReenterFrames = 0U;
    } else if (!minimapOnlyNow && !menu.CloseToMinimap) {
        if (menu.MinimapWasUp) {
            menu.MinimapReenterGuard = true;
        }
        menu.MinimapReenterFrames = 0U;
    } else if (minimapOnlyNow && menu.MinimapReenterGuard) {
        if (menu.MinimapReenterFrames < 4U) {
            ++menu.MinimapReenterFrames;
        }
        if (menu.MinimapReenterFrames == 3U) {
            menu.MinimapUpAt = input.Seconds;
        }
    }
    menu.MinimapWasUp = menu.Open || menu.CloseToMinimap || minimapOnlyNow;

    StarboardCtr::TitleOverlayInputResult result{};
    result.SuppressLowerPopupTransform = true;
    const bool dead = snapshot.PlayerValid && snapshot.MaxHp > 0U && snapshot.Hp == 0U;
    result.SuppressLowerHud = dead;
    result.HideHud = menu.Open && !AlbwWarpDialogHidden(shared);
    result.SuppressAutoModal = dead;
    result.SuppressSubtitleStrip = snapshot.CutsceneSkipActive;
    if (!dead && !menu.Open && !input.HideHud &&
        (minimapOnlyNow || menu.CloseToMinimap ||
         (AlbwKinstaTutorialOverlayVisible(shared) && !snapshot.KinstaMapOpen))) {
        // Clear bottom-left circular minimap / Maiamai tutorial prompt pill so
        // host status toasts sit cleanly beside it while keeping the FPS pill
        // in its normal bottom-left corner (BottomLeftFpsAvoidWidth stays 0).
        result.BottomLeftAvoidWidth = 238.0F;
    }

    const bool canOpen = snapshot.InGameplay() && !input.DialogVisible && !input.LowerScreenShown &&
                         input.LowerHudPresent && !snapshot.CutsceneSkipActive;
    if (menu.CloseToMinimap && (input.Seconds - menu.ClosedAt >= kAlbwMapCloseSeconds || !canOpen)) {
        menu.CloseToMinimap = false;
    }

    auto initItemsCursor = [&]() noexcept {
        if (!shared.Request.Pending) {
            menu.ShownY = snapshot.SlotY;
            menu.ShownX = snapshot.SlotX;
        }
        const uint8_t curItem = kAlbwMenuItems[static_cast<size_t>(menu.Cursor)].Item;
        if (curItem == AlbwInv::kNone || !snapshot.Owns(curItem)) {
            int fallback = -1;
            for (int i = 0; i < kAlbwMenuCells; ++i) {
                const uint8_t item = kAlbwMenuItems[static_cast<size_t>(i)].Item;
                if (item != AlbwInv::kNone && snapshot.Owns(item)) {
                    if (item == menu.ShownY) {
                        menu.Cursor = i;
                        fallback = -1;
                        break;
                    }
                    if (fallback < 0) {
                        fallback = i;
                    }
                }
            }
            if (fallback >= 0) {
                menu.Cursor = fallback;
            }
        }
    };

    if (!snapshot.PlayerValid) {
        shared.ReopenSystemMenu = false;
        menu.ClosingToQuitConfirm = false;
        menu.WarpPending = false;
        menu.WarpWasActive = false;
        menu.WarpSawInteractive = false;
        if (menu.WarpConfirmedLatched) {
            menu.Open = false;
        }
        menu.WarpConfirmedLatched = false;
        menu.WarpSelectedActive = false;
        menu.WarpSlideX = 0.0F;
        menu.WarpSlideMeasured = 0.0F;
        menu.WarpLastVane = -1;
        menu.WarpOpenedFromMap = false;
        menu.WarpCancelTouching = false;
        menu.WarpTopUiTailFrames = 0U;
        menu.WarpLastDestNameLen = 0U;
        menu.PauseCloseHoldFrames = 0U;
        menu.MapPictureHoldFrames = 0U;
    }
    if (shared.WarpRejected) {
        shared.WarpRejected = false;
        menu.WarpPending = false;
    }
    const bool openWarpActionPending =
        shared.Action.Pending && shared.Action.Kind == AlbwMenuActionKind::OpenWarp;
    const double warpPendingLimit = openWarpActionPending ? 1.50 : 0.65;
    if (menu.WarpPending && (snapshot.WarpActive || (input.Seconds - menu.WarpPendingAt >= warpPendingLimit))) {
        menu.WarpPending = false;
    }
    const bool warpMode = snapshot.WarpActive || menu.WarpPending;
    if (menu.Open && menu.Tab == AlbwMenuTab::Map && !warpMode) {
        if (snapshot.PinMenuActive) {
            menu.PinMenuTailFrames = 14U;
        } else if (menu.PinMenuTailFrames > 0U) {
            --menu.PinMenuTailFrames;
        }
    } else {
        menu.PinMenuTailFrames = 0U;
    }
    result.SuppressLowerPopupTransform =
        !(menu.Open && menu.Tab == AlbwMenuTab::Map && !warpMode &&
          (snapshot.PinMenuActive || menu.PinMenuTailFrames > 0U));
    if (warpMode) {
        result.SuppressAutoModal = true;
    }
    if (snapshot.WarpTopUiActive) {
        menu.WarpTopUiTailFrames = 2U;
    } else if (menu.WarpTopUiTailFrames > 0U) {
        --menu.WarpTopUiTailFrames;
    }
    if (menu.Open && menu.Tab == AlbwMenuTab::Map && !AlbwIsDungeon(snapshot.World)) {
        if (menu.MapView.Seen) {
            menu.MapPictureHoldFrames = 3U;
        } else if (menu.MapPictureHoldFrames > 0U) {
            --menu.MapPictureHoldFrames;
        }
    } else {
        menu.MapPictureHoldFrames = 0U;
    }
    if (snapshot.WarpActive) {
        menu.WarpWasActive = true;
        if (snapshot.WarpMapState == 1U) {
            menu.WarpLastDestNameLen = 0U;
        } else if (snapshot.WarpDestinationNameLen > 0U) {
            const size_t n = std::min<size_t>(snapshot.WarpDestinationNameLen, menu.WarpLastDestName.size() - 1U);
            std::copy_n(snapshot.WarpDestinationName.data(), n, menu.WarpLastDestName.data());
            menu.WarpLastDestName[n] = '\0';
            menu.WarpLastDestNameLen = static_cast<uint8_t>(n);
        }
        if (snapshot.WarpMapState == 1U || snapshot.WarpMapState == 2U) {
            if (!menu.WarpSawInteractive && snapshot.WarpFocusValid) {
                const AlbwMapCrop warpCrop = AlbwMapTabCropFor(snapshot.World, true);
                menu.MapCursorX = std::clamp(snapshot.WarpFocusX,
                                             static_cast<float>(warpCrop.Left),
                                             static_cast<float>(warpCrop.Right) - 1.0F);
                menu.MapCursorY = std::clamp(snapshot.WarpFocusY,
                                             static_cast<float>(warpCrop.Top),
                                             static_cast<float>(warpCrop.Bottom) - 1.0F);
            }
            menu.WarpSawInteractive = true;
        }
        if (menu.WarpSawInteractive && snapshot.WarpConfirmActive) {
            menu.WarpConfirmedLatched = true;
        }
    } else if (!menu.WarpPending && !menu.WarpWasActive) {
        menu.WarpSawInteractive = false;
        menu.WarpConfirmedLatched = false;
        menu.WarpSelectedActive = false;
        if (!menu.Open || menu.Tab != AlbwMenuTab::Map) {
            menu.WarpSlideX = 0.0F;
            menu.WarpSlideMeasured = 0.0F;
        }
        menu.WarpLastVane = -1;
        menu.WarpLastDestNameLen = 0U;
    }
    const bool warpTopStillVisible = snapshot.WarpTopUiActive || menu.WarpTopUiTailFrames > 0U;
    const bool warpHiddenNow = menu.WarpConfirmedLatched && !warpTopStillVisible;

    if (!menu.Open) {
        if (menu.PauseCloseHoldFrames > 0U) {
            if (!snapshot.PlayerValid || input.Blocked || input.HideHud ||
                snapshot.PauseMenuActive || snapshot.WarpActive) {
                menu.PauseCloseHoldFrames = 0U;
            } else {
                --menu.PauseCloseHoldFrames;
            }
        }
        menu.KinstaTutorialOpened = false;
        if (!input.Blocked && snapshot.PlayerValid && !dead && !snapshot.KinstaTutorialActive &&
            !snapshot.EventActive && snapshot.KinstaMapOpen && !shared.Action.Pending) {
            shared.Action = {true, AlbwMenuActionKind::CloseKinstaMap, 0.0F, 0.0F, 0U};
        }
        if (snapshot.WarpActive && !warpHiddenNow && !input.Blocked) {
            menu.Open = true;
            menu.PauseCloseHoldFrames = 0U;
            menu.Tab = AlbwMenuTab::Map;
            menu.OpenedAt = input.Seconds;
            menu.ChangedAt = input.Seconds;
            menu.LastSeconds = input.Seconds;
            menu.OpenFromMinimap = false;
            menu.CloseToMinimap = false;
            menu.WarpOpenedFromMap = false;
            menu.WarpCancelTouching = false;
            menu.WarpSlideX = static_cast<float>(kAlbwWarpMapScrollLeft);
            menu.WarpSlideMeasured = static_cast<float>(kAlbwWarpMapScrollLeft);
            menu.WarpLastVane = snapshot.WarpSelectedVane;
            AlbwLeaveMapTab(menu);
            AlbwPlaceMapCursor(menu, snapshot, true);
            result.HoldsGuest = false;
            result.SwallowButtons = kAllButtons & ~(B::B | B::Directions);
            result.SwallowSticks = true;
            result.SwallowPointer = true;
            result.SuppressAutoModal = true;
            return result;
        }
        if (shared.ReopenSystemMenu && !input.Blocked && snapshot.PlayerValid) {
            shared.ReopenSystemMenu = false;
            menu.Open = true;
            menu.PauseCloseHoldFrames = 0U;
            menu.Tab = AlbwMenuTab::System;
            menu.SystemCursor = 2;
            menu.OpenedAt = input.Seconds;
            menu.ChangedAt = input.Seconds;
            menu.OpenFromMinimap = false;
            menu.CloseToMinimap = false;
            menu.ClosingToSettings = false;
            menu.ClosingToQuitConfirm = false;
            AlbwLeaveMapTab(menu);
            result.HoldsGuest = false;
            result.SwallowButtons = kAllButtons;
            result.SwallowSticks = true;
            result.SwallowPointer = true;
            return result;
        }
        // Mother Maiamai's cave tutorial (cStep_TutorialKinsta) keeps EventActive
        // and DialogVisible true while waiting for the player to toggle the Maiamai
        // Map button on FieldMap. Allow (-) or tapping the bottom-left prompt pill
        // to open our Native Full Map right on the glowing Maiamai icon while
        // passing A/B straight through to her dialogue.
        const bool kinstaTutorialWaiting =
            snapshot.PlayerValid && !dead && snapshot.KinstaTutorialActive &&
            !snapshot.KinstaMapActive && !input.LowerScreenShown;
        if (kinstaTutorialWaiting && !input.Blocked) {
            result.SwallowButtons = B::Minus;
            bool tappedPrompt = false;
            if (pointerPressed) {
                const AlbwMenuLayout layout =
                    AlbwComputeMenuLayout(720.0F * menu.CanvasAspect, 720.0F, snapshot.World);
                tappedPrompt = AlbwRectContains(layout.KinstaPromptPill,
                                                input.PointerX * layout.Width,
                                                input.PointerY * layout.Height);
            }
            if ((input.Pressed & B::Minus) != 0U || tappedPrompt) {
                menu.Open = true;
                menu.PauseCloseHoldFrames = 0U;
                menu.Tab = AlbwMenuTab::Map;
                menu.KinstaTutorialOpened = true;
                menu.OpenedAt = input.Seconds;
                menu.ChangedAt = input.Seconds;
                menu.LastSeconds = input.Seconds;
                AlbwLeaveMapTab(menu);
                menu.MapCursorX = static_cast<float>(kAlbwMapKinstaX);
                menu.MapCursorY = static_cast<float>(kAlbwMapKinstaY);
                menu.OpenFromMinimap = false;
                menu.CloseToMinimap = false;
                result.HoldsGuest = false;
                result.SwallowButtons = kAllButtons;
                result.SwallowSticks = true;
                result.SwallowPointer = true;
                result.SoundEffect = StarboardCtr::UiSfxEvent::Open;
                return result;
            }
            return result;
        }
        if (input.Blocked || !canOpen) {
            return result;
        }
        result.SwallowButtons = B::Plus | B::Minus;
        bool tappedMinimap = false;
        if (pointerPressed && AlbwMinimapUp(shared)) {
            const AlbwMenuLayout layout = AlbwComputeMenuLayout(720.0F * menu.CanvasAspect, 720.0F, snapshot.World);
            const float fx = input.PointerX * layout.Width;
            const float fy = input.PointerY * layout.Height;
            const float r = layout.Minimap.W * 0.5F;
            const float cx = layout.Minimap.X + r;
            const float cy = layout.Minimap.Y + r;
            tappedMinimap = std::hypot(fx - cx, fy - cy) <= r + 8.0F * layout.S;
        }
        const bool openMap = (input.Pressed & B::Minus) != 0U || tappedMinimap;
        const bool openPause = (input.Pressed & B::Plus) != 0U;
        if (openMap || openPause) {
            menu.Open = true;
            menu.PauseCloseHoldFrames = 0U;
            menu.Tab = openMap ? AlbwMenuTab::Map : AlbwMenuTab::Items;
            menu.OpenedAt = input.Seconds;
            menu.ChangedAt = input.Seconds;
            menu.LastSeconds = input.Seconds;
            AlbwLeaveMapTab(menu);
            AlbwPlaceMapCursor(menu, snapshot);
            menu.OpenFromMinimap = (menu.Tab == AlbwMenuTab::Map) && menu.MinimapEnabled && !menu.HideHud;
            menu.CloseToMinimap = false;
            initItemsCursor();
            result.HoldsGuest = false;
            result.SwallowButtons = kAllButtons;
            result.SwallowSticks = true;
            result.SwallowPointer = true;
            result.SoundEffect = StarboardCtr::UiSfxEvent::Open;
            return result;
        }
        // Live corner minimap zoom during overworld gameplay: bound Map In
        // (default R -> 3DS ZR) zooms in centred on Link, bound Map Out
        // (default L -> 3DS ZL) zooms back out (direct FieldMap state calls).
        if (AlbwMinimapUp(shared) && AlbwIsOverworld(snapshot.World) &&
            !menu.MapView.IsZoomTransition() && !shared.Action.Pending) {
            const bool mapZoomed = menu.MapView.Zoomed() || snapshot.MapZoomState == 2U;
            const bool mapZoomedOut = !menu.MapView.Zoomed() && (!snapshot.MapPaneValid || snapshot.MapZoomState == 0U);
            if (mapZoomedOut && (zoomPressed & B::ZR) != 0U) {
                const AlbwMapPoint player = AlbwPlayerOnMap(menu, snapshot);
                const float zx = player.Known ? std::clamp(player.X, 58.0F, 231.0F) : 145.0F;
                const float zy = player.Known ? std::clamp(player.Y, 16.0F, 189.0F) : 104.0F;
                // PinColor=99 signals exact world-space Link centering in ZoomInAt.
                shared.Action = {true, AlbwMenuActionKind::ZoomInAt, zx, zy, 99U};
                result.SwallowButtons |= B::ZR;
            } else if (mapZoomed && (zoomPressed & B::ZL) != 0U) {
                shared.Action = {true, AlbwMenuActionKind::ZoomOut, 0.0F, 0.0F, 0U};
                result.SwallowButtons |= B::ZL;
            }
        }
        return result;
    }

    result.SwallowButtons = warpMode ? (kAllButtons & ~(B::B | B::Directions)) : kAllButtons;
    result.SwallowSticks = true;
    result.SwallowPointer = true;
    result.HoldsGuest = false;
    const float dt = static_cast<float>(std::clamp(input.Seconds - menu.LastSeconds, 0.0, 0.05));
    menu.LastSeconds = input.Seconds;
    menu.MapTouching = false;
    if (input.Blocked) {
        if (menu.ClosingToSettings) {
            menu.ClosingToSettings = false;
            menu.Open = false;
            menu.CloseToMinimap = false;
            AlbwLeaveMapTab(menu);
            result.HoldsGuest = false;
        }
        return result;
    }
    if (menu.ClosingToSettings) {
        // Hold the native menu visually through the 1-frame handoff until
        // Starboard Settings becomes active (input.Blocked == true).
        const bool nativeWorldPause = snapshot.PlayerValid && !snapshot.PauseMenuActive;
        result.HoldsGuest = !nativeWorldPause;
        result.NativeWorldPauseActive = nativeWorldPause;
        return result;
    }
    if (menu.ClosingToQuitConfirm) {
        // Keep the native System menu visible until PauseMenu immediately enters
        // G_CautionWindow_00 (states 4/5/6), with zero artificial delay.
        result.HoldsGuest = false;
        result.SwallowButtons = kAllButtons;
        if (snapshot.QuitCautionActive || (input.Seconds - menu.QuitConfirmAt >= 0.65)) {
            menu.ClosingToQuitConfirm = false;
            menu.Open = false;
            menu.CloseToMinimap = false;
            AlbwLeaveMapTab(menu);
        }
        return result;
    }

    if (menu.WarpWasActive && !snapshot.WarpActive &&
        (!menu.WarpConfirmedLatched || !warpTopStillVisible)) {
        menu.WarpWasActive = false;
        menu.WarpSawInteractive = false;
        menu.WarpCancelTouching = false;
        const bool confirmedFlight = menu.WarpConfirmedLatched;
        menu.WarpConfirmedLatched = false;
        menu.WarpSelectedActive = false;
        menu.WarpLastVane = -1;
        menu.WarpLastDestNameLen = 0U;
        if (!menu.WarpOpenedFromMap || confirmedFlight || snapshot.EventActive || !snapshot.PlayerValid) {
            menu.WarpSlideX = 0.0F;
            menu.WarpSlideMeasured = 0.0F;
            menu.Open = false;
            menu.CloseToMinimap = false;
            menu.WarpOpenedFromMap = false;
            if (confirmedFlight) {
                menu.SmoothSourceValid = false;
                menu.MinimapReenterGuard = true;
                menu.MinimapReenterFrames = 0U;
            }
            AlbwLeaveMapTab(menu);
            result.HoldsGuest = false;
            return result;
        }
        // Returning to Full Map after cancelling Fast Travel: keep WarpSlideX
        // live so the crop smoothly tracks ALBW's scroll slide from 30 -> 0
        // with zero +94 px rightward snap.
        menu.WarpOpenedFromMap = false;
        AlbwPlaceMapCursor(menu, snapshot, false);
    }

    const bool warpSlideLock =
        (snapshot.WarpActive &&
         (snapshot.WarpMapState == 1U || snapshot.WarpMapState == 2U || menu.WarpConfirmedLatched)) ||
        (menu.WarpConfirmedLatched && warpTopStillVisible);
    const bool warpSlideOpening = snapshot.WarpActive && snapshot.WarpMapState == 0U;
    const bool warpSlideClosing =
        (snapshot.WarpActive && snapshot.WarpMapState >= 3U && !menu.WarpConfirmedLatched) ||
        (!snapshot.WarpActive && !menu.WarpPending && menu.WarpSlideX > 0.0F);
    if (menu.Tab == AlbwMenuTab::Map && !AlbwIsDungeon(snapshot.World) &&
        menu.MapView.Seen && !menu.MapView.Zoomed()) {
        if (warpSlideLock) {
            // Once WarpMap enters interactive Wait/Selected states (1/2) or
            // confirmed flight (state 3+ with WarpConfirmedLatched), its scroll
            // stays stationary at [30..280]: lock the crop with zero shift.
            menu.WarpSlideX = static_cast<float>(kAlbwWarpMapScrollLeft);
            menu.WarpSlideMeasured = static_cast<float>(kAlbwWarpMapScrollLeft);
        } else if (warpSlideOpening || warpSlideClosing) {
            const float limit = static_cast<float>(kAlbwWarpMapScrollLeft);
            const float measured =
                std::clamp(menu.MapView.CentreX() - kAlbwMapPictureCentreX, 0.0F, limit);
            // LowerMarks describe the previous lower pass while ScreenRegion draws
            // the current frame's pass: lead by one guest-frame velocity step.
            const float lead = measured - menu.WarpSlideMeasured;
            menu.WarpSlideMeasured = measured;
            if (warpSlideOpening) {
                menu.WarpSlideX =
                    std::max(menu.WarpSlideX, std::clamp(measured + std::max(lead, 0.0F), 0.0F, limit));
            } else {
                menu.WarpSlideX =
                    std::min(menu.WarpSlideX, std::clamp(measured + std::min(lead, 0.0F), 0.0F, limit));
                if (menu.WarpSlideX < 0.25F) {
                    menu.WarpSlideX = 0.0F;
                }
            }
        }
    }
    const bool warpCropActive =
        (menu.Tab == AlbwMenuTab::Map) && !AlbwIsDungeon(snapshot.World) &&
        (warpSlideLock || warpSlideOpening || menu.WarpSlideX > 0.0F);
    AlbwMenuLayout layout =
        AlbwComputeMenuLayout(720.0F * menu.CanvasAspect, 720.0F, snapshot.World, menu.Tab,
                              warpCropActive, snapshot.KinstaMapActive);
    if (warpCropActive) {
        layout.MapCrop.Left = static_cast<float>(kAlbwMapScrollLeft) + menu.WarpSlideX;
        layout.MapCrop.Right = static_cast<float>(kAlbwMapScrollRight) + menu.WarpSlideX;
    }
    const float fingerX = input.PointerX * layout.Width;
    const float fingerY = input.PointerY * layout.Height;

    auto closeMenu = [&](bool allowMinimapFlight, bool closeKinsta = true) noexcept {
        if (menu.Tab == AlbwMenuTab::Map && snapshot.PinMenuOpen) {
            shared.Action = {true, AlbwMenuActionKind::ClosePinMenu, 0.0F, 0.0F, 0U};
        } else if (closeKinsta && menu.Tab == AlbwMenuTab::Map && snapshot.KinstaMapOpen &&
                   !snapshot.KinstaTutorialActive) {
            shared.Action = {true, AlbwMenuActionKind::CloseKinstaMap, 0.0F, 0.0F, 0U};
        }
        const bool holdPauseClose = (menu.Tab != AlbwMenuTab::Map) &&
                                    snapshot.PlayerValid && !snapshot.PauseMenuActive &&
                                    !input.HideHud && !input.Blocked;
        menu.Open = false;
        menu.PauseCloseHoldFrames = holdPauseClose ? 1U : 0U;
        menu.KinstaTutorialOpened = false;
        menu.ClosingToSettings = false;
        menu.ClosingToQuitConfirm = false;
        menu.WarpPending = false;
        menu.WarpWasActive = false;
        menu.WarpSawInteractive = false;
        menu.WarpConfirmedLatched = false;
        menu.WarpSelectedActive = false;
        menu.WarpSlideX = 0.0F;
        menu.WarpSlideMeasured = 0.0F;
        menu.WarpLastVane = -1;
        menu.WarpLastDestNameLen = 0U;
        menu.WarpOpenedFromMap = false;
        menu.WarpCancelTouching = false;
        menu.CloseToMinimap = allowMinimapFlight && (menu.Tab == AlbwMenuTab::Map) &&
                              menu.MinimapEnabled && !menu.HideHud;
        menu.ClosedAt = input.Seconds;
        AlbwLeaveMapTab(menu);
        result.HoldsGuest = false;
    };

    if (menu.Tab == AlbwMenuTab::Map && warpMode) {
        if (!snapshot.PlayerValid) {
            closeMenu(false);
            return result;
        }
        // Once WarpMap confirms a destination (states 3=Pushed, 4=FadeOutIcon,
        // 5=Decided, 6=AddPoint), immediately hide our Fast Travel map overlay
        // and pass all inputs straight through so Irene's flight & any upper
        // prompts are 100% unobstructed. During vane picking (states 1=Wait,
        // 2=Selected), keep our Native Fast Travel Map visible and interactive.
        if (warpHiddenNow) {
            menu.WarpCancelTouching = false;
            result.HoldsGuest = false;
            result.SwallowButtons = 0U;
            result.SwallowSticks = false;
            result.SwallowPointer = false;
            result.SuppressAutoModal = true;
            return result;
        }
        if (snapshot.WarpMapState == 2U) {
            if (!menu.WarpSelectedActive || snapshot.WarpSelectedVane != menu.WarpLastVane) {
                if (snapshot.WarpFocusValid && !menu.MapTouching && !menu.MapFinger &&
                    snapshot.WarpSelectedVane != menu.WarpLastVane) {
                    menu.MapCursorX = std::clamp(snapshot.WarpFocusX,
                                                 static_cast<float>(layout.MapCrop.Left),
                                                 static_cast<float>(layout.MapCrop.Right) - 1.0F);
                    menu.MapCursorY = std::clamp(snapshot.WarpFocusY,
                                                 static_cast<float>(layout.MapCrop.Top),
                                                 static_cast<float>(layout.MapCrop.Bottom) - 1.0F);
                }
                menu.WarpSelectedActive = true;
                menu.WarpLastVane = snapshot.WarpSelectedVane;
                menu.WarpSelectedX = menu.MapCursorX;
                menu.WarpSelectedY = menu.MapCursorY;
            }
        } else {
            menu.WarpSelectedActive = false;
            menu.WarpLastVane = snapshot.WarpSelectedVane;
        }
        if (!input.PointerDown) {
            menu.WarpCancelTouching = false;
        } else if (pointerPressed && AlbwRectContains(layout.ClosePill, fingerX, fingerY)) {
            menu.WarpCancelTouching = true;
        }
        if (menu.WarpCancelTouching) {
            result.GuestTouch = true;
            result.GuestTouchX = 160U;
            result.GuestTouchY = 224U;
            return result;
        }
        // Let B pass cleanly through to ALBW to cancel Fast Travel.
    } else {
        if (menu.Tab == AlbwMenuTab::Map && menu.KinstaTutorialOpened) {
            if (!snapshot.PlayerValid || dead || !snapshot.KinstaTutorialActive) {
                closeMenu(false, false);
                return result;
            }
            if (snapshot.KinstaMapOpen) {
                // Mother Maiamai immediately advances to her explanation dialogue
                // on the upper screen once Gm_KMapLight opens; yield the Full Map
                // cleanly (keeping KinstaMap open for the non-blocking preview card)
                // so her text and A-button advance are 100% unobstructed.
                closeMenu(false, false);
                return result;
            }
        }
        // Close controls:
        //   - On Full Map with native pin edit/removal popup open: B dismisses the
        //     pin popup only, keeping the Map open.
        //   - On Full Map with Maiamai Map overlay open (outside tutorial): B closes
        //     the Maiamai overlay first, keeping the Map open.
        //   - Otherwise B or tapping (B) Close closes either menu.
        //   - On Full Map: - closes back to minimap; + switches to Paused Menu.
        //   - On Paused Menu: + closes back to game; - switches to live Full Map.
        if ((input.Pressed & B::B) != 0U) {
            if (menu.Tab == AlbwMenuTab::Map && snapshot.PinMenuOpen) {
                shared.Action = {true, AlbwMenuActionKind::ClosePinMenu, 0.0F, 0.0F, 0U};
                return result;
            }
            if (menu.Tab == AlbwMenuTab::Map && snapshot.KinstaMapOpen && !menu.KinstaTutorialOpened) {
                shared.Action = {true, AlbwMenuActionKind::CloseKinstaMap, 0.0F, 0.0F, 0U};
                return result;
            }
            closeMenu(!menu.KinstaTutorialOpened, !menu.KinstaTutorialOpened);
            result.SoundEffect = StarboardCtr::UiSfxEvent::Close;
            return result;
        }
        if (pointerPressed && AlbwRectContains(layout.ClosePill, fingerX, fingerY)) {
            closeMenu(!menu.KinstaTutorialOpened, !menu.KinstaTutorialOpened);
            result.SoundEffect = StarboardCtr::UiSfxEvent::Close;
            return result;
        }
        if (menu.Tab == AlbwMenuTab::Map) {
            if ((input.Pressed & B::Minus) != 0U) {
                closeMenu(!menu.KinstaTutorialOpened, !menu.KinstaTutorialOpened);
                result.SoundEffect = StarboardCtr::UiSfxEvent::Close;
                return result;
            }
            if (!menu.KinstaTutorialOpened &&
                ((input.Pressed & B::Plus) != 0U ||
                 (pointerPressed && AlbwRectContains(layout.SwitchPill, fingerX, fingerY)))) {
                if (snapshot.KinstaMapOpen && !snapshot.KinstaTutorialActive) {
                    shared.Action = {true, AlbwMenuActionKind::CloseKinstaMap, 0.0F, 0.0F, 0U};
                }
                menu.Tab = AlbwMenuTab::Items;
                menu.ChangedAt = input.Seconds;
                menu.OpenFromMinimap = false;
                AlbwLeaveMapTab(menu);
                initItemsCursor();
                result.HoldsGuest = false;
                result.SoundEffect = StarboardCtr::UiSfxEvent::Tab;
                return result;
            }
        } else {
            if ((input.Pressed & B::Plus) != 0U) {
                closeMenu(false);
                result.SoundEffect = StarboardCtr::UiSfxEvent::Close;
                return result;
            }
            if ((input.Pressed & B::Minus) != 0U ||
                (pointerPressed && AlbwRectContains(layout.SwitchPill, fingerX, fingerY))) {
                menu.Tab = AlbwMenuTab::Map;
                menu.ChangedAt = input.Seconds;
                menu.OpenFromMinimap = false;
                AlbwLeaveMapTab(menu);
                AlbwPlaceMapCursor(menu, snapshot);
                result.HoldsGuest = false;
                result.SoundEffect = StarboardCtr::UiSfxEvent::Tab;
                return result;
            }
        }

        if (menu.Tab == AlbwMenuTab::Map && !menu.KinstaTutorialOpened &&
            (!snapshot.InGameplay() || input.DialogVisible)) {
            closeMenu(false);
            return result;
        }
    }

    // L / R and tab-pill touch cycle the 3 paused menu pages: Items | Gear | System.
    if (menu.Tab != AlbwMenuTab::Map) {
        const bool left = (input.Pressed & B::L) != 0U;
        const bool right = (input.Pressed & B::R) != 0U;
        int idx = static_cast<int>(menu.Tab) - 1; // 0=Items, 1=Gear, 2=System
        if (left != right) {
            idx = (idx + (right ? 1 : 2)) % 3;
        }
        if (pointerPressed) {
            for (size_t i = 0U; i < layout.PauseTabs.size(); ++i) {
                if (AlbwRectContains(layout.PauseTabs[i], fingerX, fingerY)) {
                    idx = static_cast<int>(i);
                }
            }
        }
        const AlbwMenuTab nextTab = static_cast<AlbwMenuTab>(idx + 1);
        if (nextTab != menu.Tab) {
            menu.Tab = nextTab;
            menu.ChangedAt = input.Seconds;
            menu.OpenFromMinimap = false;
            AlbwLeaveMapTab(menu);
            result.SoundEffect = StarboardCtr::UiSfxEvent::Tab;
        }
    }

    if (menu.Tab == AlbwMenuTab::Items) {
        const int prevCursor = menu.Cursor;
        menu.Cursor = AlbwMoveCursor(menu.Cursor, input.Repeated);
        if (menu.Cursor != prevCursor && result.SoundEffect == StarboardCtr::UiSfxEvent::None) {
            result.SoundEffect = StarboardCtr::UiSfxEvent::Cursor;
        }
        const bool toY = (input.Pressed & B::Y) != 0U;
        const bool toX = (input.Pressed & B::X) != 0U;
        const AlbwMenuItemSpec& spec = kAlbwMenuItems[static_cast<size_t>(menu.Cursor)];
        if (toY != toX && AlbwInv::Assignable(spec.Item) && snapshot.Owns(spec.Item) &&
            ((toY && snapshot.YUnlocked()) || (toX && snapshot.XUnlocked()))) {
            if (AlbwAssignSlot(spec.Item, toX, menu.ShownY, menu.ShownX)) {
                shared.Request.Pending = true;
                shared.Request.Y = menu.ShownY;
                shared.Request.X = menu.ShownX;
                shared.Request.Attempts = 0U;
                shared.Request.Submitted = false;
                shared.Request.Seq = 0U;
                menu.ChangedAt = input.Seconds;
                result.SoundEffect = StarboardCtr::UiSfxEvent::Equip;
            }
        }
    } else if (menu.Tab == AlbwMenuTab::Gear) {
        const int prevGearCursor = menu.GearCursor;
        menu.GearCursor = AlbwMoveCollectCursor(menu.GearCursor, input.Repeated);
        if (menu.GearCursor != prevGearCursor && result.SoundEffect == StarboardCtr::UiSfxEvent::None) {
            result.SoundEffect = StarboardCtr::UiSfxEvent::Cursor;
        }
    } else if (menu.Tab == AlbwMenuTab::System) {
        const int prevSystemCursor = menu.SystemCursor;
        if ((input.Repeated & B::Up) != 0U) {
            menu.SystemCursor = (menu.SystemCursor + kAlbwSystemOptionCount - 1) % kAlbwSystemOptionCount;
        }
        if ((input.Repeated & B::Down) != 0U) {
            menu.SystemCursor = (menu.SystemCursor + 1) % kAlbwSystemOptionCount;
        }
        if (menu.SystemCursor != prevSystemCursor && result.SoundEffect == StarboardCtr::UiSfxEvent::None) {
            result.SoundEffect = StarboardCtr::UiSfxEvent::Cursor;
        }
        bool activate = (input.Pressed & B::A) != 0U;
        if (pointerPressed) {
            for (int i = 0; i < kAlbwSystemOptionCount; ++i) {
                if (AlbwRectContains(layout.SystemCards[static_cast<size_t>(i)], fingerX, fingerY)) {
                    menu.SystemCursor = i;
                    activate = true;
                    break;
                }
            }
        }
        if (activate) {
            if (menu.SystemCursor == 0) {
                // Continue
                closeMenu(false);
                result.SoundEffect = StarboardCtr::UiSfxEvent::Close;
            } else if (menu.SystemCursor == 1) {
                // Starboard Settings: keep the native menu visible until
                // Settings draws on the next frame (zero 1-frame gameplay flash).
                // When ALBW is in gameplay, keep authentic in-guest world pause
                // + 40% ducked BGM running instead of halting host audio.
                menu.ClosingToSettings = true;
                const bool nativeWorldPause = snapshot.PlayerValid && !snapshot.PauseMenuActive;
                result.HoldsGuest = !nativeWorldPause;
                result.NativeWorldPauseActive = nativeWorldPause;
                result.OpenSettingsMenu = true;
            } else if (menu.SystemCursor == 2) {
                // Return to Title directly via ALBW's native save-loss
                // confirmation dialog (G_CautionWindow_00) using guest calls.
                menu.ClosingToQuitConfirm = true;
                menu.QuitConfirmAt = input.Seconds;
                result.HoldsGuest = false;
                shared.Action = {true, AlbwMenuActionKind::OpenQuitConfirm, 0.0F, 0.0F, 0U};
            }
        }
    } else if (menu.Tab == AlbwMenuTab::Map) {
        const AlbwMapCrop crop = layout.MapCrop;
        const bool outdoors = !AlbwIsDungeon(snapshot.World);

        // Irene's Bell Fast Travel shortcut (Y or header Bell pill) seamlessly
        // enters Warp mode right inside our Native Map UI without closing it.
        const bool bellAvailable = !warpMode && !menu.KinstaTutorialOpened && !snapshot.KinstaMapActive &&
                                   outdoors && AlbwIsOverworld(snapshot.World) &&
                                   snapshot.Owns(AlbwInv::kBell) && snapshot.CanFastTravel;
        if (bellAvailable &&
            ((input.Pressed & B::Y) != 0U || (pointerPressed && AlbwRectContains(layout.BellPill, fingerX, fingerY)))) {
            menu.WarpOpenedFromMap = true;
            menu.WarpPending = true;
            menu.WarpSawInteractive = false;
            menu.WarpConfirmedLatched = false;
            menu.WarpSlideX = 0.0F;
            menu.WarpSlideMeasured = 0.0F;
            menu.WarpLastVane = -1;
            menu.WarpPendingAt = input.Seconds;
            AlbwPlaceMapCursor(menu, snapshot, true);
            shared.Action = {true, AlbwMenuActionKind::OpenWarp, 0.0F, 0.0F, 0U};
            result.SuppressAutoModal = true;
            return result;
        }

        // Maiamai Map toggle (direct FieldMap::changeState(4/7), zero timed
        // touch injection): available on the overworld/cave Map once Mother
        // Maiamai has been met or during her cave tutorial. Triggered by
        // BootsGlyph (ZL default / L classic), tapping the Maiamai header pill,
        // or pressing A / tapping the Maiamai icon on the left map margin
        // (plus Y during Mother Maiamai's cave tutorial).
        const bool kinstaAvailable =
            !warpMode && outdoors && !snapshot.PinMenuOpen &&
            (snapshot.KinstaTutorialActive || (snapshot.MotherMaiamaiMet && snapshot.MainSystemStep == 0U));
        const auto onKinstaButton = [](float x, float y) noexcept -> bool {
            return x <= 54.0F && y >= 48.0F && y <= 108.0F;
        };
        if (kinstaAvailable && !shared.Action.Pending) {
            const bool bootsPressed = input.GuestPadValid
                                          ? ((input.GuestPressed & B::L) != 0U)
                                          : ((input.Pressed & menu.BootsGlyph) != 0U);
            bool wantToggleKinsta =
                bootsPressed ||
                (pointerPressed && AlbwRectContains(layout.MaiamaiPill, fingerX, fingerY));
            if (menu.KinstaTutorialOpened && ((input.Pressed & B::Y) != 0U)) {
                wantToggleKinsta = true;
            }
            if (!wantToggleKinsta && ((input.Pressed & B::A) != 0U) &&
                onKinstaButton(menu.MapCursorX, menu.MapCursorY)) {
                wantToggleKinsta = true;
            }
            if (!wantToggleKinsta && pointerPressed && AlbwRectContains(layout.MapRect, fingerX, fingerY)) {
                float px = 0.0F;
                float py = 0.0F;
                AlbwMapPointFromPicture(layout, fingerX, fingerY, &px, &py);
                if (onKinstaButton(px, py)) {
                    wantToggleKinsta = true;
                }
            }
            if (wantToggleKinsta) {
                if (snapshot.KinstaMapOpen && !menu.KinstaTutorialOpened) {
                    shared.Action = {true, AlbwMenuActionKind::CloseKinstaMap, 0.0F, 0.0F, 0U};
                    return result;
                }
                if (!snapshot.KinstaMapActive) {
                    shared.Action = {true, AlbwMenuActionKind::OpenKinstaMap, 0.0F, 0.0F, 0U};
                    return result;
                }
            }
        }

        float moveX = input.StickX;
        float moveY = -input.StickY;
        if (!warpMode && std::fabs(moveX) < 0.08F && std::fabs(moveY) < 0.08F) {
            moveX = ((input.Held & B::Right) != 0U ? 0.65F : 0.0F) - ((input.Held & B::Left) != 0U ? 0.65F : 0.0F);
            moveY = ((input.Held & B::Down) != 0U ? 0.65F : 0.0F) - ((input.Held & B::Up) != 0U ? 0.65F : 0.0F);
        }
        menu.MapCursorX = std::clamp(menu.MapCursorX + moveX * kAlbwMapCursorSpeed * dt,
                                     static_cast<float>(crop.Left), static_cast<float>(crop.Right) - 1.0F);
        menu.MapCursorY = std::clamp(menu.MapCursorY + moveY * kAlbwMapCursorSpeed * dt,
                                     static_cast<float>(crop.Top), static_cast<float>(crop.Bottom) - 1.0F);

        bool touching = false;
        float touchX = menu.MapCursorX;
        float touchY = menu.MapCursorY;
        if (!input.PointerDown) {
            menu.MapFinger = false;
        } else if (pointerPressed) {
            menu.MapFinger = AlbwRectContains(layout.MapRect, fingerX, fingerY);
        }
        if (menu.MapFinger) {
            AlbwMapPointFromPicture(layout, fingerX, fingerY, &menu.MapCursorX, &menu.MapCursorY);
            touchX = menu.MapCursorX;
            touchY = menu.MapCursorY;
            if (!warpMode && snapshot.PinMenuOpen) {
                AlbwInvertLowerPopupTouch(input, &touchX, &touchY);
            }
            touching = true;
        }

        // Direct guest map actions (zero timed touch or button injection):
        //   When Pin Edit popup is open:
        //     L / R : cycle pin colour (Red / Blue / Yellow) directly via PinMenu
        //     X     : delete the selected pin immediately
        //     B     : close the pin edit popup
        //   Otherwise:
        //     Map In (default R -> 3DS ZR)  : zoom in on MapCursor ONLY
        //     Map Out (default L -> 3DS ZL) : zoom out ONLY
        //     X                             : place a pin dead-centre on MapCursor
        //     Hold A                        : direct player-driven pass-through touch
        if (outdoors && !warpMode && !touching && !shared.Action.Pending &&
            !snapshot.KinstaMapActive && !snapshot.KinstaTutorialActive) {
            if (snapshot.PinMenuOpen) {
                if ((input.Pressed & B::X) != 0U) {
                    shared.Action = {true, AlbwMenuActionKind::DeletePin, 0.0F, 0.0F, 0U};
                } else if ((input.Pressed & B::R) != 0U) {
                    const uint8_t nextColor = static_cast<uint8_t>((snapshot.PinMenuColor % 3U) + 1U);
                    shared.Action = {true, AlbwMenuActionKind::SetPinColor, 0.0F, 0.0F, nextColor};
                } else if ((input.Pressed & B::L) != 0U) {
                    const uint8_t prevColor =
                        snapshot.PinMenuColor <= 1U ? 3U : static_cast<uint8_t>(snapshot.PinMenuColor - 1U);
                    shared.Action = {true, AlbwMenuActionKind::SetPinColor, 0.0F, 0.0F, prevColor};
                }
            } else if (!menu.MapView.IsZoomTransition()) {
                const bool mapZoomed = menu.MapView.Zoomed() || snapshot.MapZoomState == 2U;
                const bool mapZoomedOut = !menu.MapView.Zoomed() && (!snapshot.MapPaneValid || snapshot.MapZoomState == 0U);
                if ((input.Pressed & B::X) != 0U) {
                    shared.Action = {true, AlbwMenuActionKind::PlacePinAt,
                                     std::clamp(menu.MapCursorX, 58.0F, 231.0F),
                                     std::clamp(menu.MapCursorY, 16.0F, 189.0F), 1U};
                } else if (mapZoomedOut && (zoomPressed & B::ZR) != 0U) {
                    shared.Action = {true, AlbwMenuActionKind::ZoomInAt,
                                     std::clamp(menu.MapCursorX, 58.0F, 231.0F),
                                     std::clamp(menu.MapCursorY, 16.0F, 189.0F), 0U};
                } else if (mapZoomed && (zoomPressed & B::ZL) != 0U) {
                    shared.Action = {true, AlbwMenuActionKind::ZoomOut, 0.0F, 0.0F, 0U};
                }
            }
        }

        const bool warpConfirmPassA =
            warpMode && snapshot.WarpMapState == 2U && menu.WarpSelectedActive &&
            std::hypot(menu.MapCursorX - menu.WarpSelectedX, menu.MapCursorY - menu.WarpSelectedY) < 12.0F;
        if (warpConfirmPassA) {
            // In WarpMap cState_Selected (2) with cursor still on the chosen
            // Weather Vane (or cycled cleanly via D-Pad), pass native A straight
            // through so WarpMap confirms flight immediately (0x439768).
            result.SwallowButtons = kAllButtons & ~(B::A | B::B | B::Directions);
        }
        if (!touching && !warpConfirmPassA && !warpMode && outdoors &&
            !snapshot.PinMenuOpen && !snapshot.KinstaMapActive && !menu.KinstaTutorialOpened &&
            snapshot.MapSwitchAvailable) {
            const bool shieldHeld = input.GuestPadValid
                                        ? ((input.GuestHeld & B::R) != 0U)
                                        : ((input.Held & menu.ShieldGlyph) != 0U);
            if (shieldHeld) {
                touching = true;
                touchX = static_cast<float>(kAlbwMapSwitchX);
                touchY = static_cast<float>(kAlbwMapSwitchY);
            }
        }
        if (!touching && !warpConfirmPassA && (input.Held & B::A) != 0U) {
            if (!warpMode && snapshot.PinMenuOpen) {
                AlbwInvertLowerPopupTouch(input, &touchX, &touchY);
            }
            touching = true;
        }
        menu.MapTouching = touching;
        if (touching) {
            menu.MapLive = true;
            result.GuestTouch = true;
            result.GuestTouchX = static_cast<uint16_t>(std::lround(touchX));
            result.GuestTouchY = static_cast<uint16_t>(std::lround(touchY));
        }
    }
    return result;
}

[[nodiscard]] inline StarboardCtr::TitleOverlayInputResult AlbwMenuHandleInput(
    AlbwMenuShared& shared, const StarboardCtr::TitleOverlayInput& input) noexcept {
    auto result = AlbwMenuHandleInputImpl(shared, input);
    // Compute HideHud from the post-input menu state so closing Items/Gear/System
    // releases HideHud on the close frame itself (zero stale HideHud frame) and
    // opening the Full Map from the corner minimap keeps HUD visible during the
    // initial bare-gameplay liftoff before the dimming scrim sweeps across.
    const bool mapOpeningLiftoff =
        shared.Menu.Open && shared.Menu.Tab == AlbwMenuTab::Map && shared.Menu.OpenFromMinimap &&
        !shared.Snapshot.WarpActive && !shared.Menu.WarpPending &&
        (input.Seconds - shared.Menu.OpenedAt) < (kAlbwMapOpenSeconds * 0.35);
    result.HideHud = shared.Menu.Open && !mapOpeningLiftoff && !AlbwWarpDialogHidden(shared);
    const bool wantPauseMenuWorldPause =
        shared.Menu.Open && shared.Menu.Tab != AlbwMenuTab::Map &&
        !shared.Menu.ClosingToQuitConfirm && !shared.Snapshot.PauseMenuActive;
    const bool wantSettingsWorldPause =
        (input.SettingsMenuOpen || shared.Menu.ClosingToSettings) &&
        shared.Snapshot.PlayerValid && !shared.Snapshot.PauseMenuActive &&
        !shared.Menu.ClosingToQuitConfirm && !shared.Snapshot.QuitCautionActive;
    shared.WantWorldPause = wantPauseMenuWorldPause || wantSettingsWorldPause;
    if (wantSettingsWorldPause) {
        result.NativeWorldPauseActive = true;
    }
    return result;
}

[[nodiscard]] inline StarboardCtr::TitleOverlayLowerPicture AlbwLowerPictureMode(
    const AlbwMenuShared& shared) noexcept {
    using Mode = StarboardCtr::TitleOverlayLowerPicture;
    if (!shared.Snapshot.PlayerValid) {
        return Mode::AsShown;
    }
    const AlbwMenuState& menu = shared.Menu;
    if (menu.LowerShaded || menu.PictureHeld ||
        (menu.Open && menu.Tab == AlbwMenuTab::Map && !AlbwIsDungeon(shared.Snapshot.World) &&
         ((!menu.MapView.Seen && menu.MapPictureHoldFrames > 0U) ||
          (menu.WarpConfirmedLatched && !shared.Snapshot.WarpActive)))) {
        return Mode::Held;
    }
    return (shared.Snapshot.KinstaTutorialActive ||
            (shared.Snapshot.EventActive && shared.Snapshot.KinstaMapOpen) ||
            (menu.MinimapEnabled && !menu.HideHud))
               ? Mode::Fresh
               : Mode::AsShown;
}

[[nodiscard]] inline bool AlbwDungeonKeysHudVisible(const AlbwMenuShared& shared) noexcept {
    const AlbwMenuState& menu = shared.Menu;
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    const bool alive = snapshot.MaxHp == 0U || snapshot.Hp > 0U;
    // Match the lifted Rupee counter's visibility rules exactly: stay visible
    // through dungeon events and dialogue, hiding whenever the native Full Map,
    // Fast Travel, or Pause Menu (or another lower screen) is open.
    return !menu.Open && menu.PauseCloseHoldFrames == 0U && !menu.HideHud && snapshot.PlayerValid && alive &&
           !snapshot.PauseMenuActive && !menu.LowerScreenShown && !menu.LowerShaded &&
           (menu.LowerHudPresent || menu.LowerHudDebounced) && snapshot.World >= 4 &&
           (snapshot.SmallKeys > 0U || snapshot.HasBossKey);
}

[[nodiscard]] inline bool AlbwOverlayVisible(const AlbwMenuShared& shared) noexcept {
    if (AlbwWarpDialogHidden(shared)) {
        return false;
    }
    return shared.Menu.Open || shared.Menu.CloseToMinimap || shared.Menu.PauseCloseHoldFrames > 0U ||
           shared.Snapshot.WarpTopUiActive || AlbwMinimapUp(shared) ||
           AlbwDungeonKeysHudVisible(shared) || AlbwKinstaTutorialOverlayVisible(shared);
}


namespace detail {

void DrawMenu(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMenuShared& shared, double seconds,
              const AlbwMapCrop* flightCrop = nullptr, float reach = 0.0F);
void DrawMinimap(StarboardCtr::TitleOverlayCanvas& canvas, AlbwMenuShared& shared, double seconds = 0.0);
void DrawMenuFlight(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMenuShared& shared, double seconds,
                    float amount);
void DrawDungeonKeysHud(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMenuShared& shared);
void DrawKinstaTutorialOverlay(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMenuShared& shared,
                               double seconds);

} // namespace detail

[[nodiscard]] inline StarboardCtr::TitleNativeOverlayProvider MakeAlbwNativeOverlayProvider() noexcept {
    StarboardCtr::TitleNativeOverlayProvider provider{};
    provider.HandleInput = [](const StarboardCtr::TitleOverlayInput& input) noexcept
        -> StarboardCtr::TitleOverlayInputResult {
        AlbwMenuShared& shared = detail::MenuShared();
        AlbwMenuTransport& transport = detail::MenuTransport();
        const bool snapshotUpdated = transport.PullGuestToHost(shared);
        // Do not count stall frames while Settings or another host overlay holds
        // the guest paused (fixes minimap disappearing in Starboard Settings).
        if (input.Blocked) {
            shared.Menu.StalledFrames = 0U;
        } else if (!snapshotUpdated) {
            if (!shared.Menu.Open && ++shared.Menu.StalledFrames > 90U) {
                shared.Snapshot.PlayerValid = false;
            }
        } else {
            shared.Menu.StalledFrames = 0U;
        }
        // Start warming menu icons and MSBT strings eagerly on Title / File Select
        // (CPU worker only; GPU texture adoption happens on Draw) so opening (+)
        // or (-) immediately after loading a save is instant.
        if (input.Seconds > 0.0) {
            detail::WarmMenuAssetsAsync(shared.Snapshot.Region, false, false);
        }
        const auto result = AlbwMenuHandleInput(shared, input);
        transport.PushHostToGuest(shared);
        return result;
    };
    provider.Visible = []() noexcept -> bool { return AlbwOverlayVisible(detail::MenuShared()); };
    provider.LowerPicture = []() noexcept { return AlbwLowerPictureMode(detail::MenuShared()); };
    provider.Shutdown = []() noexcept { detail::ShutdownMenuAssetWarmWorker(); };
    provider.Draw = [](StarboardCtr::TitleOverlayCanvas& canvas, double seconds) noexcept {
        AlbwMenuShared& shared = detail::MenuShared();
        if (canvas.Height() > 0.0F) {
            shared.Menu.CanvasAspect = canvas.Width() / canvas.Height();
        }
        const AlbwMenuState& menu = shared.Menu;
        // Start warming the menu icon atlas and MSBT strings in the background
        // as soon as gameplay draws the minimap so opening (-) or (+) is instant.
        if (shared.Snapshot.PlayerValid) {
            detail::WarmMenuAssetsAsync(shared.Snapshot.Region);
        }
        const bool minimapUp = AlbwMinimapUp(shared);
        const bool shown = minimapUp || menu.Open || menu.CloseToMinimap;
        if (shown && !menu.MinimapWasUp) {
            shared.Menu.MinimapUpAt = seconds;
            shared.Menu.MinimapWasUp = true;
        }
        double flight = menu.Open ? 1.0 : 0.0;
        if (menu.Open && menu.Tab == AlbwMenuTab::Map && menu.OpenFromMinimap) {
            flight = std::clamp((seconds - menu.OpenedAt) / kAlbwMapOpenSeconds, 0.0, 1.0);
        } else if (!menu.Open && menu.CloseToMinimap) {
            flight = 1.0 - (seconds - menu.ClosedAt) / kAlbwMapCloseSeconds;
        }
        if (AlbwWarpDialogHidden(shared)) {
            return;
        }
        // Draw Dungeon Keys beneath the translucent Full Map backdrop (same
        // z-plane as the native 3DS Rupees counter right above it) so both
        // fade smoothly together during map flight and never float un-dimmed.
        if (AlbwDungeonKeysHudVisible(shared)) {
            detail::DrawDungeonKeysHud(canvas, shared);
        }
        if ((menu.Open || menu.CloseToMinimap) && flight >= 1.0) {
            detail::DrawMenu(canvas, shared, seconds);
        } else if (!menu.Open && menu.PauseCloseHoldFrames > 0U) {
            detail::DrawMenu(canvas, shared, seconds);
        } else if (menu.Open || (menu.CloseToMinimap && flight > 0.0)) {
            detail::DrawMenuFlight(canvas, shared, seconds, static_cast<float>(std::clamp(flight, 0.0, 1.0)));
        } else {
            if (minimapUp) {
                detail::DrawMinimap(canvas, shared, seconds);
            }
            if (AlbwKinstaTutorialOverlayVisible(shared)) {
                detail::DrawKinstaTutorialOverlay(canvas, shared, seconds);
            }
            if (shared.Snapshot.WarpTopUiActive) {
                const float coverTop = std::round(canvas.Height() * 0.72F);
                canvas.FillRect({0.0F, coverTop, canvas.Width(), canvas.Height() - coverTop},
                                0xF8080A06U);
            }
        }
    };
    return provider;
}

[[nodiscard]] inline StarboardCtr::CutsceneSkipStatus QueryAlbwCutsceneSkipStatus(
    const AlbwMenuShared& shared) noexcept {
    StarboardCtr::CutsceneSkipStatus status{};
    if (shared.Menu.Open || shared.Menu.LowerScreenShown) {
        return status;
    }
    status.Active = shared.Snapshot.CutsceneSkipActive;
    status.Waiting = shared.Snapshot.CutsceneSkipWaiting;
    status.Mode = StarboardCtr::CutsceneSkipTriggerMode::HoldPlus;
    return status;
}

[[nodiscard]] inline bool TriggerAlbwCutsceneSkip(AlbwMenuShared& shared) noexcept {
    if (shared.Menu.Open || shared.Menu.LowerScreenShown ||
        !shared.Snapshot.CutsceneSkipWaiting || shared.Action.Pending) {
        return false;
    }
    shared.Action = {true, AlbwMenuActionKind::ConfirmCutsceneSkip, 0.0F, 0.0F, 0U};
    return true;
}

[[nodiscard]] inline StarboardCtr::CutsceneSkipProvider MakeAlbwCutsceneSkipProvider() noexcept {
    StarboardCtr::CutsceneSkipProvider provider{};
    provider.QueryStatus = [](void*) noexcept -> StarboardCtr::CutsceneSkipStatus {
        const AlbwMenuShared& shared = detail::MenuShared();
        if (shared.Menu.Open || shared.Menu.LowerScreenShown) {
            return {};
        }
        AlbwGuestSnapshot snap = MakeDefaultAlbwGuestSnapshot();
        if (!detail::MenuTransport().Snapshots.TryRead(snap)) {
            snap = shared.Snapshot;
        }
        StarboardCtr::CutsceneSkipStatus status{};
        status.Active = snap.CutsceneSkipActive;
        status.Waiting = snap.CutsceneSkipWaiting;
        status.Mode = StarboardCtr::CutsceneSkipTriggerMode::HoldPlus;
        return status;
    };
    provider.TriggerSkip = [](void*) noexcept -> bool {
        AlbwMenuShared& shared = detail::MenuShared();
        AlbwMenuTransport& transport = detail::MenuTransport();
        AlbwGuestSnapshot snap = MakeDefaultAlbwGuestSnapshot();
        if (!transport.Snapshots.TryRead(snap)) {
            snap = shared.Snapshot;
        }
        if (shared.Menu.Open || shared.Menu.LowerScreenShown ||
            !snap.CutsceneSkipWaiting || transport.HasPendingAction()) {
            return false;
        }
        AlbwMenuActionRequest req{true, AlbwMenuActionKind::ConfirmCutsceneSkip, 0.0F, 0.0F, 0U};
        if (!transport.PushAction(req)) {
            return false;
        }
        req.Submitted = true;
        req.Seq = transport.ActionQueuedSeq.load(std::memory_order_relaxed);
        shared.Action = req;
        return true;
    };
    provider.ConsumePlusWhileActive = true;
    provider.HiddenUntilPressed = true;
    provider.AccentRgba32 = StarboardCtr::kCutsceneSkipAccentGold;
    return provider;
}

struct AlbwChromeLabels {
    std::string_view Items;
    std::string_view Gear;
    std::string_view System;
    std::string_view Map;
    std::string_view Menu;
    std::string_view Close;
    std::string_view Cancel;
    std::string_view Continue;
    std::string_view Settings;
    std::string_view ReturnToTitle;
    std::string_view Rented;
    std::string_view Upgraded;
    std::string_view Bottle;
    std::string_view EquipY;
    std::string_view EquipX;
    std::string_view Confirm;
    std::string_view FastTravel;
    std::string_view Maiamai;
    std::string_view Hyrule;
    std::string_view Lorule;
    std::string_view FlyHere;
    std::string_view SelectWeatherVane;
    std::string_view ZoomIn;
    std::string_view ZoomOut;
    std::string_view PlacePin;
    std::string_view EditPin;
    std::string_view PinColor;
    std::string_view PinDelete;
    std::string_view SelectFloor;
    std::string_view PiecesFmt;
    std::string_view FoundFmt;
    std::string_view HeldFmt;
    std::string_view GreatSpinLearned;
    std::string_view SageRescued;
    std::string_view BannerItemsFallback;
    std::string_view BannerGearFallback;
};

[[nodiscard]] const AlbwChromeLabels& AlbwChromeLabelsForLanguage(std::string_view lang) noexcept;

} // namespace StarboardTitle

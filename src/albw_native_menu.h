#pragma once

// Native single-screen menu (Items / Gear / Map) and circular minimap.
//
// The game keeps its item, gear and map screens on the lower screen. This
// draws them on the one host screen instead, from state read out of guest
// memory, and assigns items to Y / X the way the game's own item screen does
// (a request on the button slot record that the game applies itself on its
// next frame). No guest input is produced anywhere here.
//
// Three callbacks touch this state, all on the host's frame thread:
//  - AlbwRuntimeHooks::Update (after each guest frame) fills the snapshot
//    and applies a queued slot request;
//  - HandleInput / Draw (once per host frame) run the menu.

#include "starboard_title_overlay.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string_view>
#include <vector>

namespace StarboardTitle {

// Inventory table indices (PlayerData item stock, one u32 each).
namespace AlbwInv {
inline constexpr uint8_t kSword = 0U;
inline constexpr uint8_t kShield = 1U;
inline constexpr uint8_t kBombs = 2U;
inline constexpr uint8_t kBoomerang = 3U;
inline constexpr uint8_t kBow = 4U;
inline constexpr uint8_t kHammer = 6U;
inline constexpr uint8_t kSandRod = 7U;
inline constexpr uint8_t kFireRod = 8U;
inline constexpr uint8_t kIceRod = 9U;
inline constexpr uint8_t kTornadoRod = 10U;
inline constexpr uint8_t kHookshot = 11U;
inline constexpr uint8_t kLamp = 12U;
inline constexpr uint8_t kNet = 13U;
inline constexpr uint8_t kHintGlasses = 14U;
inline constexpr uint8_t kBell = 15U;
inline constexpr uint8_t kScootFruit = 16U;
inline constexpr uint8_t kFoulFruit = 17U;
inline constexpr uint8_t kBottleFirst = 18U;
inline constexpr uint8_t kBottleLast = 22U;
inline constexpr uint8_t kBracelet = 23U;
inline constexpr uint8_t kPendantWisdom = 24U;
inline constexpr uint8_t kPendantPower = 25U;
inline constexpr uint8_t kPendantCourage = 26U;
inline constexpr uint8_t kFlippers = 28U;
inline constexpr uint8_t kSmoothGem = 29U;
inline constexpr uint8_t kGlove = 30U;
inline constexpr uint8_t kTunic = 31U;
inline constexpr uint8_t kBoots = 32U;
inline constexpr uint8_t kBeeBadge = 33U;
inline constexpr uint8_t kPouch = 39U;
inline constexpr uint8_t kOreFirst = 40U;
inline constexpr uint8_t kOreLast = 43U;
inline constexpr size_t kCount = 45U;
inline constexpr uint8_t kNone = 0xFFU;
// The game's item screen offers items 1..22 to Y / X; the shield (1) and the
// bell (15) have buttons of their own and are never offered here.
[[nodiscard]] constexpr bool Assignable(uint8_t item) noexcept {
    return item >= kBombs && item <= kBottleLast && item != kBell && item != 5U;
}
} // namespace AlbwInv

// What the game thread last read (AlbwRuntimeHooks::Update).
struct AlbwGuestSnapshot {
    bool PlayerValid = false;
    bool EventActive = false;
    std::array<uint8_t, AlbwInv::kCount> Inventory{};
    uint8_t SlotY = AlbwInv::kNone;
    uint8_t SlotX = AlbwInv::kNone;
    uint16_t Rupees = 0U;
    uint8_t Hp = 0U;
    uint8_t MaxHp = 0U;
    int8_t World = -1;
    int32_t Area = -1;
    float PosX = 0.0F;
    float PosY = 0.0F;
    float PosZ = 0.0F;
    // What each of the five bottles holds (0 = empty), and the collection
    // counters the gear screen shows.
    std::array<uint8_t, 5> Bottles{};
    uint8_t HeartPieces = 0U;
    uint8_t Maiamais = 0U;
    uint8_t MonsterTails = 0U;
    uint8_t MonsterGuts = 0U;
    uint8_t MonsterHorns = 0U;

    [[nodiscard]] constexpr bool Owns(uint8_t item) const noexcept {
        return item < Inventory.size() && Inventory[item] != 0U;
    }
    [[nodiscard]] constexpr bool XUnlocked() const noexcept { return Owns(AlbwInv::kPouch); }
    [[nodiscard]] constexpr bool InGameplay() const noexcept {
        return PlayerValid && !EventActive && (MaxHp == 0U || Hp > 0U);
    }
};

// Y / X as the menu wants them; applied by the game thread.
struct AlbwSlotRequest {
    bool Pending = false;
    uint8_t Y = AlbwInv::kNone;
    uint8_t X = AlbwInv::kNone;
    uint32_t Attempts = 0U;
};

// Pressing `toX ? X : Y` on `item`: the item goes to that button; if it was
// on the other button the two swap. False when nothing changes.
[[nodiscard]] constexpr bool AlbwAssignSlot(uint8_t item, bool toX, uint8_t& slotY, uint8_t& slotX) noexcept {
    uint8_t& target = toX ? slotX : slotY;
    uint8_t& other = toX ? slotY : slotX;
    if (target == item) {
        return false;
    }
    if (other == item) {
        other = target;
    }
    target = item;
    return true;
}

struct AlbwMenuItemSpec {
    uint8_t Item = AlbwInv::kNone;
    std::string_view Name{};
    std::string_view UpgradedName{};
    std::string_view Icon{};
    std::string_view RentedIcon{};
    std::string_view UpgradedIcon{};
};

inline constexpr int kAlbwMenuColumns = 5;
inline constexpr int kAlbwMenuRows = 4;
inline constexpr int kAlbwMenuCells = kAlbwMenuColumns * kAlbwMenuRows;

// The item grid, row by row.
inline constexpr std::array<AlbwMenuItemSpec, kAlbwMenuCells> kAlbwMenuItems{{
    {AlbwInv::kBow, "Bow", "Nice Bow",
     "II_BowA32_00", "II_BowR32_00", "II_Yumi32_02"},
    {AlbwInv::kBoomerang, "Boomerang", "Nice Boomerang",
     "II_BoomerangA32_00", "II_BoomerangR32_00", "II_Bumeran32_01"},
    {AlbwInv::kHookshot, "Hookshot", "Nice Hookshot",
     "II_HookshotA32_00", "II_HookshotR32_00", "II_HookShot32_01"},
    {AlbwInv::kBombs, "Bombs", "Nice Bombs",
     "II_BombS32_00", "II_BombR32_00", "II_Bakudan32_01"},
    {AlbwInv::kHammer, "Hammer", "Nice Hammer",
     "II_HammerA32_00", "II_HammerR32_00", "II_Hanma32_01"},
    {AlbwInv::kFireRod, "Fire Rod", "Nice Fire Rod",
     "II_FireRod32_00", "II_FireRod32_r", "II_FireRod32_01"},
    {AlbwInv::kIceRod, "Ice Rod", "Nice Ice Rod",
     "II_IceRod32_00", "II_IceRod32_r", "II_IceRod32_01"},
    {AlbwInv::kTornadoRod, "Tornado Rod", "Nice Tornado Rod",
     "II_TornadoA32_00", "II_TornadoR32_00", "II_TornadRod32_01"},
    {AlbwInv::kSandRod, "Sand Rod", "Nice Sand Rod",
     "II_RodSandA32_00", "II_RodSandR32_00", "II_SandRod32_01"},
    {AlbwInv::kLamp, "Lamp", "Super Lamp",
     "II_Kantera32_00", "II_Kantera32_00", "II_Kantera32_01"},
    {AlbwInv::kNet, "Net", "Super Net",
     "II_Mushiami32_00", "II_Mushiami32_00", "II_Mushiami32_01"},
    {AlbwInv::kHintGlasses, "Hint Glasses", "Hint Glasses",
     "II_Glass32_00", "II_Glass32_00", "II_Glass32_00"},
    {AlbwInv::kScootFruit, "Scoot Fruit", "Scoot Fruit",
     "II_FruitEscape32_00", "II_FruitEscape32_00", "II_FruitEscape32_00"},
    {AlbwInv::kFoulFruit, "Foul Fruit", "Foul Fruit",
     "II_FruitStop32_00", "II_FruitStop32_00", "II_FruitStop32_00"},
    {},
    {18U, "Bottle", "Bottle", "II_Bin32_00", "II_Bin32_00", "II_Bin32_00"},
    {19U, "Bottle", "Bottle", "II_Bin32_00", "II_Bin32_00", "II_Bin32_00"},
    {20U, "Bottle", "Bottle", "II_Bin32_00", "II_Bin32_00", "II_Bin32_00"},
    {21U, "Bottle", "Bottle", "II_Bin32_00", "II_Bin32_00", "II_Bin32_00"},
    {22U, "Bottle", "Bottle", "II_Bin32_00", "II_Bin32_00", "II_Bin32_00"},
}};

// What a bottle can hold, by the game's own content number: name and icon.
// Content 0 is the empty bottle, which keeps the item's own name and icon.
struct AlbwBottleContent {
    std::string_view Name{};
    std::string_view Icon{};
};

inline constexpr std::array<AlbwBottleContent, 14> kAlbwBottleContents{{
    {"Bottle", "II_Bin32_00"},
    {"Red Potion", "II_BinRed32_00"},
    {"Blue Potion", "II_BinBlue32_00"},
    {"Purple Potion", "II_BinPurple32_00"},
    {"Yellow Potion", "II_BinYellow32_00"},
    {"Fairy", "II_BinYousei32_00"},
    {"Bee", "II_BinBee32_00"},
    {"Golden Bee", "II_BinGoldBee32_00"},
    {"Heart", "II_BinHeart32_00"},
    {"Apple", "II_BinRApple32_00"},
    {"Green Apple", "II_BinGApple32_00"},
    {"Letter in a Bottle", "II_BinMessage32_00"},
    {"Milk", "II_BinMilk32_00"},
    {"Premium Milk", "II_BinJMilk32_00"},
}};

// The content of the bottle that is inventory item `item`; null for an
// empty bottle, an unknown content number, or an item that is no bottle.
[[nodiscard]] constexpr const AlbwBottleContent* AlbwBottleContentFor(const AlbwGuestSnapshot& snapshot,
                                                                     uint8_t item) noexcept {
    if (item < AlbwInv::kBottleFirst || item > AlbwInv::kBottleLast) {
        return nullptr;
    }
    const uint8_t content = snapshot.Bottles[static_cast<size_t>(item - AlbwInv::kBottleFirst)];
    return content != 0U && content < kAlbwBottleContents.size() ? &kAlbwBottleContents[content] : nullptr;
}

// One piece of gear: shown once the inventory value reaches `MinValue`; the
// entry with the highest reached MinValue of an item wins.
struct AlbwGearSpec {
    uint8_t Item = AlbwInv::kNone;
    uint8_t MinValue = 1U;
    std::string_view Name{};
    std::string_view Icon{};
    bool FromItemArchive = false;
};

inline constexpr std::array<AlbwGearSpec, 22> kAlbwGear{{
    {AlbwInv::kSword, 2U, "Forgotten Sword", "CIS_Sword_00", false},
    {AlbwInv::kSword, 3U, "Master Sword", "CIS_Sword_01", false},
    {AlbwInv::kSword, 4U, "Master Sword Lv2", "CIS_Sword_02", false},
    {AlbwInv::kSword, 5U, "Master Sword Lv3", "CIS_Sword_03", false},
    {AlbwInv::kShield, 1U, "Shield", "CIS_Shield_00", false},
    {AlbwInv::kShield, 3U, "Hylian Shield", "CIS_Shield_01", false},
    {AlbwInv::kTunic, 1U, "Green Tunic", "CIS_Clothese_00", false},
    {AlbwInv::kTunic, 3U, "Blue Mail", "CIS_Clothese_01", false},
    {AlbwInv::kTunic, 4U, "Red Mail", "CIS_Clothese_02", false},
    {AlbwInv::kBracelet, 1U, "Ravio's Bracelet", "CIS_Udewa_00", false},
    {AlbwInv::kBracelet, 3U, "Ravio's Bracelet", "CIS_Udewa_01", false},
    {AlbwInv::kGlove, 1U, "Power Glove", "CIS_Glove_00", false},
    {AlbwInv::kGlove, 3U, "Titan's Mitt", "CIS_Glove_01", false},
    {AlbwInv::kBoots, 1U, "Pegasus Boots", "CIS_Boots_00", false},
    {AlbwInv::kFlippers, 1U, "Zora's Flippers", "CIS_Mizukaki_00", false},
    {AlbwInv::kPouch, 1U, "Pouch", "II_Cllect32_00", true},
    {AlbwInv::kBeeBadge, 1U, "Bee Badge", "CIS_Bee_00", false},
    {AlbwInv::kSmoothGem, 1U, "Smooth Gem", "CIS_SubeSube_00", false},
    {AlbwInv::kPendantCourage, 1U, "Pendant of Courage", "CIS_Pendant_02", false},
    {AlbwInv::kPendantWisdom, 1U, "Pendant of Wisdom", "CIS_Pendant_01", false},
    {AlbwInv::kPendantPower, 1U, "Pendant of Power", "CIS_Pendant_00", false},
    {AlbwInv::kOreFirst, 1U, "Master Ore", "CIS_Kouseki_00", false},
}};

// The gear entries to show for a snapshot, in table order (one per item).
[[nodiscard]] inline std::vector<const AlbwGearSpec*> AlbwVisibleGear(const AlbwGuestSnapshot& snapshot) {
    std::vector<const AlbwGearSpec*> out;
    for (size_t i = 0U; i < kAlbwGear.size(); ++i) {
        const AlbwGearSpec& spec = kAlbwGear[i];
        uint8_t value = spec.Item < snapshot.Inventory.size() ? snapshot.Inventory[spec.Item] : 0U;
        if (spec.Item == AlbwInv::kOreFirst) {
            for (uint8_t ore = AlbwInv::kOreFirst + 1U; ore <= AlbwInv::kOreLast; ++ore) {
                value = static_cast<uint8_t>(std::max<uint8_t>(value, snapshot.Inventory[ore]));
            }
        }
        if (value < spec.MinValue) {
            continue;
        }
        if (!out.empty() && out.back()->Item == spec.Item) {
            out.back() = &spec;
        } else {
            out.push_back(&spec);
        }
    }
    return out;
}

// The Gear tab's grid: one cell per kind of gear, in table order, whether
// it is owned yet or not (an empty cell names nothing).
struct AlbwGearSlot {
    const AlbwGearSpec* Spec = nullptr;
    bool Owned = false;
};

inline constexpr int kAlbwGearColumns = 6;

[[nodiscard]] inline std::vector<AlbwGearSlot> AlbwGearSlots(const AlbwGuestSnapshot& snapshot) {
    const auto owned = AlbwVisibleGear(snapshot);
    std::vector<AlbwGearSlot> out;
    for (const AlbwGearSpec& spec : kAlbwGear) {
        if (!out.empty() && out.back().Spec->Item == spec.Item) {
            continue;
        }
        AlbwGearSlot slot{&spec, false};
        for (const AlbwGearSpec* have : owned) {
            if (have->Item == spec.Item) {
                slot = {have, true};
                break;
            }
        }
        out.push_back(slot);
    }
    return out;
}

// Where the game's map picture sits on its lower screen (320 x 240), and how
// world positions land on it.
struct AlbwMapPlacement {
    // The map picture inside the lower screen.
    uint16_t Left = 0U;
    uint16_t Top = 0U;
    uint16_t Right = 320U;
    uint16_t Bottom = 240U;
    // Lower-screen pixel of world (0, 0) and pixels per world unit; Scale 0
    // means the world position cannot be placed (the whole map is shown).
    float OriginX = 0.0F;
    float OriginY = 0.0F;
    float Scale = 0.0F;
};

inline constexpr uint16_t kAlbwMapPageLeft = 56U;
inline constexpr uint16_t kAlbwMapPageTop = 14U;
inline constexpr uint16_t kAlbwMapPageRight = 233U;
inline constexpr uint16_t kAlbwMapPageBottom = 191U;

inline constexpr uint16_t kAlbwDungeonMapPageLeft = 10U;
inline constexpr uint16_t kAlbwDungeonMapPageTop = 8U;
inline constexpr uint16_t kAlbwDungeonMapPageRight = 236U;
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

// Scene groups 0 / 1 are the two overworlds and 2 a house (its lower screen
// keeps the overworld map); the first dungeon reads 9. Seen live: 0, 2, 9.
inline constexpr int8_t kAlbwFirstDungeonWorld = 9;
[[nodiscard]] constexpr bool AlbwIsDungeon(int8_t world) noexcept {
    return world >= kAlbwFirstDungeonWorld;
}

// A dungeon's lower screen: floor buttons on the left, the dungeon's name
// on top, and the room map in a framed box [72..249, 29..197]. The minimap
// takes the largest square inside that box, clear of name and buttons.
inline constexpr uint16_t kAlbwDungeonRoomMapLeft = 78U;
inline constexpr uint16_t kAlbwDungeonRoomMapTop = 31U;
inline constexpr uint16_t kAlbwDungeonRoomMapRight = 242U;
inline constexpr uint16_t kAlbwDungeonRoomMapBottom = 195U;

// The game's map scroll on its lower screen outdoors: the magnifier and the
// pin holder on the rolled paper, then the map picture. All of it is the
// game's own and takes touches.
inline constexpr uint16_t kAlbwMapScrollLeft = 0U;
inline constexpr uint16_t kAlbwMapScrollTop = 2U;
inline constexpr uint16_t kAlbwMapScrollRight = 250U;
inline constexpr uint16_t kAlbwMapScrollBottom = 206U;
// The magnifier (zoom in and out) and the pin holder on that scroll.
inline constexpr uint16_t kAlbwMapZoomX = 26U;
inline constexpr uint16_t kAlbwMapZoomY = 22U;
inline constexpr uint16_t kAlbwMapPinHolderX = 24U;
inline constexpr uint16_t kAlbwMapPinHolderY = 130U;
// Game frames a new pin's touch stays on the holder before it follows the
// pointer, so the game sees the pin taken out.
inline constexpr uint64_t kAlbwMapPinGrabFrames = 2U;
// The pointer's pace over the map, in lower-screen pixels a second.
inline constexpr float kAlbwMapCursorSpeed = 150.0F;
// The time the map takes from the corner minimap to its place in the menu.
inline constexpr double kAlbwMapOpenSeconds = 0.32;
// ... and back into it when the Map tab is closed.
inline constexpr double kAlbwMapCloseSeconds = 0.24;
// A break in play shorter than this leaves the corner minimap up.
inline constexpr double kAlbwMinimapGraceSeconds = 1.5;
// Host frames without the game's map picture before the minimap goes.
inline constexpr uint8_t kAlbwMinimapMissingFrames = 4U;
// The lower screen's picture is kept (AlbwMenuState::PictureHeld) for at
// most this long, and, once the game's lower screen was off its map, until
// the map has been back and bright for this many host frames (the game
// fades it back in over a few).
inline constexpr double kAlbwPictureHoldSeconds = 12.0;
inline constexpr uint8_t kAlbwPictureHoldCleanFrames = 10U;
// The time the minimap takes to come up out of the dark.
inline constexpr double kAlbwMinimapFadeSeconds = 0.22;

[[nodiscard]] constexpr AlbwMapCrop AlbwMapTabCropFor(int8_t world) noexcept {
    // A house (scene group 2) keeps the overworld map on its lower screen.
    if (!AlbwIsDungeon(world)) {
        return {kAlbwMapScrollLeft, kAlbwMapScrollTop, kAlbwMapScrollRight, kAlbwMapScrollBottom};
    }
    return {kAlbwDungeonMapPageLeft, kAlbwDungeonMapPageTop,
            kAlbwDungeonMapPageRight, kAlbwDungeonMapPageBottom};
}

// The draw probes of the title profile, in the order it adds them: the map
// picture, a pin, and the cross on the place to go next.
inline constexpr uint8_t kAlbwProbeMapPicture = 0U;
inline constexpr uint8_t kAlbwProbeMapPin = 1U;
inline constexpr uint8_t kAlbwProbeMapObjective = 2U;
// The shade the game lays over its whole lower screen while a talk or an
// event has it.
inline constexpr uint8_t kAlbwProbeLowerShade = 3U;

// The game's overworld map picture: zoomed out, a 256 px square drawn at
// (17, -24) of the lower screen and seen through the scroll's window; zoomed
// in, the game draws a 512 px picture and slides it under the same window.
// The world's middle is the middle of either picture; the larger one shows
// the world 8/3 as large (seen live: 1.907 px per unit against 0.715).
inline constexpr float kAlbwMapPictureLeft = 17.0F;
inline constexpr float kAlbwMapPictureTop = -24.0F;
inline constexpr float kAlbwMapPictureSize = 256.0F;
inline constexpr float kAlbwMapPictureCentreX = kAlbwMapPictureLeft + kAlbwMapPictureSize * 0.5F;
inline constexpr float kAlbwMapPictureCentreY = kAlbwMapPictureTop + kAlbwMapPictureSize * 0.5F;
inline constexpr float kAlbwMapZoomedInScale = 8.0F / 3.0F;
// Marks further than this from the picture's middle (zoomed-out pixels) are
// not on the map.
inline constexpr float kAlbwMapMarkReach = 90.0F;
// The player's icon on the map is 16 px; the cross swells up to that size.
inline constexpr float kAlbwMapIconSize = 16.0F;
// A pin is a 16 x 32 sprite; the place it marks is 8 px in and 20 px down.
inline constexpr float kAlbwMapPinPointX = 8.0F;
inline constexpr float kAlbwMapPinPointY = 20.0F;

enum class AlbwMapMarkKind : uint8_t {
    Pin = 0,
    Objective = 1,
};

// The game's map as it draws it this frame.
struct AlbwMapView {
    // Where the map picture is (lower-screen pixels).
    float Left = kAlbwMapPictureLeft;
    float Top = kAlbwMapPictureTop;
    float Size = kAlbwMapPictureSize;
    // The game drew the picture this frame (its lower screen is the map).
    bool Seen = false;
    // The pins and crosses the game draws on it, as offsets from the
    // picture's middle in zoomed-out pixels.
    struct Mark {
        float X = 0.0F;
        float Y = 0.0F;
        AlbwMapMarkKind Kind = AlbwMapMarkKind::Pin;
    };
    static constexpr size_t kMaxMarks = 24U;
    std::array<Mark, kMaxMarks> Marks{};
    uint8_t MarkCount = 0U;

    [[nodiscard]] constexpr bool Zoomed() const noexcept { return Size > kAlbwMapPictureSize * 1.5F; }
    // How large the world is shown against the zoomed-out picture.
    [[nodiscard]] constexpr float Zoom() const noexcept { return Zoomed() ? kAlbwMapZoomedInScale : 1.0F; }
    [[nodiscard]] constexpr float CentreX() const noexcept { return Left + Size * 0.5F; }
    [[nodiscard]] constexpr float CentreY() const noexcept { return Top + Size * 0.5F; }
    // A lower-screen pixel of the zoomed-out picture as the pixel that place
    // is on now.
    [[nodiscard]] constexpr float X(float zoomedOutX) const noexcept {
        return CentreX() + (zoomedOutX - kAlbwMapPictureCentreX) * Zoom();
    }
    [[nodiscard]] constexpr float Y(float zoomedOutY) const noexcept {
        return CentreY() + (zoomedOutY - kAlbwMapPictureCentreY) * Zoom();
    }
};

// The source square of the minimap: `half` lower-screen pixels around the
// player where the placement can tell, kept inside the map picture.
// The square of the lower screen the corner minimap shows, in parts of a
// pixel. It is centred on the player wherever they stand, so it may reach
// past the map (the minimap paints that part over).
struct AlbwMinimapSource {
    float Left = 0.0F;
    float Top = 0.0F;
    float Right = 0.0F;
    float Bottom = 0.0F;
};

// How much more of the lower screen the minimap takes while the game's map
// is zoomed in.
inline constexpr float kAlbwMinimapZoomedSpan = 4.0F / 3.0F;

// `known` with (pixelX, pixelY): where the player is on the zoomed-out map
// picture, in lower-screen pixels. Without it the whole map is shown.
[[nodiscard]] inline AlbwMinimapSource AlbwMinimapSourceAround(const AlbwMapPlacement& map, bool known,
                                                               float pixelX, float pixelY, float half,
                                                               const AlbwMapView& view = {}) noexcept {
    const float mapWidth = static_cast<float>(map.Right - map.Left);
    const float mapHeight = static_cast<float>(map.Bottom - map.Top);
    float centreX = static_cast<float>(map.Left) + mapWidth * 0.5F;
    float centreY = static_cast<float>(map.Top) + mapHeight * 0.5F;
    float size = std::min(mapWidth, mapHeight);
    if (known && std::isfinite(pixelX) && std::isfinite(pixelY)) {
        // Where the game shows its map zoomed in (a village), the minimap
        // takes a little more of it, so the player's icon stays near its
        // usual size.
        centreX = view.X(pixelX);
        centreY = view.Y(pixelY);
        size = std::min({half * 2.0F * (view.Zoomed() ? kAlbwMinimapZoomedSpan : 1.0F), mapWidth, mapHeight});
    }
    AlbwMinimapSource out;
    out.Left = centreX - size * 0.5F;
    out.Top = centreY - size * 0.5F;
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

// The map picture of a scene group. Hyrule (0) and Lorule (1) share the exact
// 6x6 overworld grid mapped onto [58..231, 16..189] (173x173 px), centred on
// world (0, 0) at (145.5, 102.5) with 0.715 px/unit. Dungeons/interiors show
// the whole map cleanly inside the circle.
[[nodiscard]] constexpr AlbwMapPlacement AlbwMapPlacementFor(int8_t world) noexcept {
    AlbwMapPlacement map;
    map.Left = 58U;
    map.Top = 16U;
    map.Right = 231U;
    map.Bottom = 189U;
    if (world == 0 || world == 1) {
        map.OriginX = 145.5F;
        map.OriginY = 102.5F;
        map.Scale = 0.715F;
    } else if (AlbwIsDungeon(world)) {
        map.Left = kAlbwDungeonRoomMapLeft;
        map.Top = kAlbwDungeonRoomMapTop;
        map.Right = kAlbwDungeonRoomMapRight;
        map.Bottom = kAlbwDungeonRoomMapBottom;
    }
    return map;
}

// Reads the map picture and its marks out of what the runtime's draw probes
// found on the lower screen. Without a map picture there is nothing to place
// marks on (a dungeon, a loading screen). A mark is on the map only where
// the scroll's window shows it (`map`): the same sprites are also parts of
// the buttons under the scroll. The player's own icon shares the cross's
// texture size, so a full-size one on the player (or on the zoomed-in map,
// where the game holds that icon on the window's edge) is not a cross.
// `playerKnown` with (playerX, playerY): the player's place on the zoomed-out
// picture, whose icon is no mark.
[[nodiscard]] inline AlbwMapView AlbwReadMapViewAround(const StarboardCtr::TitleOverlayInput& input,
                                                       const AlbwMapPlacement& map, bool playerKnown,
                                                       float playerX, float playerY) noexcept {
    AlbwMapView view;
    const size_t count = std::min<size_t>(input.LowerMarkCount, input.LowerMarks.size());
    bool picture = false;
    for (size_t i = 0U; i < count; ++i) {
        const auto& mark = input.LowerMarks[i];
        const float width = mark.Right - mark.Left;
        const float height = mark.Bottom - mark.Top;
        if (mark.Probe == kAlbwProbeMapPicture && std::fabs(width - height) < 2.0F) {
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
            if (mark.Right - mark.Left > kAlbwMapIconSize - 0.05F) {
                const bool onPlayer = playerKnown && std::fabs(x - view.X(playerX)) < 6.0F &&
                                      std::fabs(y - view.Y(playerY)) < 6.0F;
                if (view.Zoomed() || onPlayer || !playerKnown) {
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

[[nodiscard]] inline AlbwMapView AlbwReadMapView(const StarboardCtr::TitleOverlayInput& input,
                                                 const AlbwMapPlacement& map = {}, float worldX = 0.0F,
                                                 float worldZ = 0.0F) noexcept {
    return AlbwReadMapViewAround(input, map, map.Scale > 0.0F, map.OriginX + worldX * map.Scale,
                                 map.OriginY + worldZ * map.Scale);
}

// Where the player is on the zoomed-out map picture, in lower-screen pixels.
struct AlbwMapPoint {
    bool Known = false;
    float X = 0.0F;
    float Y = 0.0F;
};

// The furthest the player's icon moves on the map between two looks at it.
inline constexpr float kAlbwPlayerIconStep = 24.0F;

// Indoors the game keeps the overworld map on its lower screen with its own
// icon for the player on it: that icon, followed from where the player was
// last (`from`), is the player's place. The icon is the full-size 16 px
// sprite; the cross on the place to go next is one only at the top of its
// swell, and does not move.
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
        // Back to the zoomed-out picture's pixels.
        const AlbwMapPoint point{true, kAlbwMapPictureCentreX + (x - view.CentreX()) / view.Zoom(),
                                 kAlbwMapPictureCentreY + (y - view.CentreY()) / view.Zoom()};
        ++candidates;
        only = point;
        if (from.Known) {
            const float distance = std::hypot(point.X - from.X, point.Y - from.Y);
            if (distance <= bestDistance) {
                bestDistance = distance;
                best = point;
            }
        }
    }
    // Nothing to follow from: a single icon on the map is the player's.
    return !from.Known && candidates == 1U ? only : best;
}

// A mark of the map on the round minimap: its offset from the centre in
// radii (X to the right, Y down). A mark the circle would cut off is held on
// a ring just inside the rim, in the direction it lies (BOTW / TOTK style).
inline constexpr float kAlbwMinimapEdgeRing = 1.0F;
// A mark this far out (in radii) would be cut by the circle: it goes onto
// the ring instead.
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

enum class AlbwMenuTab : uint8_t {
    Map = 0,
    Items = 1,
    Gear = 2,
};

// Holding + this long from gameplay goes on to the game's pause screen.
inline constexpr double kAlbwPauseHoldSeconds = 0.6;

// The menu's own state (host frame thread).
struct AlbwMenuState {
    bool Open = false;
    AlbwMenuTab Tab = AlbwMenuTab::Items;
    int Cursor = 0;
    int GearCursor = 0;
    double OpenedAt = 0.0;
    double ChangedAt = 0.0;
    // Y / X as shown while a request is on its way to the game.
    uint8_t ShownY = AlbwInv::kNone;
    uint8_t ShownX = AlbwInv::kNone;
    bool DialogVisible = false;
    bool LowerScreenShown = false;
    bool LowerHudPresent = true;
    // Settings -> Display -> Hide HUD: the minimap goes with the rest.
    bool HideHud = false;
    bool MinimapEnabled = true;
    // + is still down from the press that opened the menu.
    bool PlusHeldSinceOpen = false;
    // That hold went on to the game (its own pause screen) and lasts until
    // the button is let go.
    bool PlusPassThrough = false;
    // The Map tab's pointer on the game's map scroll, in lower-screen pixels.
    float MapCursorX = 0.0F;
    float MapCursorY = 0.0F;
    // The player is touching the game's map this frame (a button held on the
    // pointer, or a finger on the picture).
    bool MapTouching = false;
    // The player has touched the game's map since the tab came up: the game
    // runs, as it does under its own map, until the tab is left.
    bool MapLive = false;
    // X is down and carries a new pin; MapPinSerial is the game frame the
    // hold began on.
    bool MapPinHeld = false;
    uint64_t MapPinSerial = 0U;
    // The finger went down on the map picture and is still on the screen.
    bool MapFinger = false;
    bool PointerWasDown = false;
    double LastSeconds = 0.0;
    // The menu came up on the Map tab with the corner minimap on screen: the
    // map grows out of it.
    bool OpenFromMinimap = false;
    // The corner minimap. A short break in play (the camera sliding to the
    // next area) leaves it up: EventGrace is set while such a break is
    // younger than kAlbwMinimapGraceSeconds. MapOnLower is false once the
    // game's lower screen has stopped being the map (it shows an item, say).
    bool EventGrace = false;
    double SteadyAt = 0.0;
    bool MapOnLower = true;
    uint8_t MapMissingFrames = 0U;
    // The game has its shade over the lower screen: the minimap waits for
    // the map to be bright again instead of showing it dark.
    bool LowerShaded = false;
    // The lower screen's last bright map picture is kept on screen
    // (TitleNativeOverlayProvider::HoldLowerPicture) from the moment the
    // game shades its lower screen or shows something else there: a new
    // item flies into the item screen for a few seconds after a talk, and
    // the minimap goes on showing the map as it was. HeldMapGone: the lower
    // screen was off its map in this hold, so the minimap's view is kept
    // with the picture. LowerClean: last frame's lower screen was a bright
    // map.
    bool PictureHeld = false;
    bool HeldMapGone = false;
    bool LowerClean = false;
    double HeldAt = 0.0;
    int HeldWorld = 0;
    uint8_t HeldCleanFrames = 0U;
    // When the minimap last came up, to bring it in gently.
    bool MinimapWasUp = false;
    double MinimapUpAt = -1000.0;
    // The Map tab was closed with the corner minimap to go back to: the map
    // shrinks into it from ClosedAt.
    bool CloseToMinimap = false;
    double ClosedAt = 0.0;
    // The game's map picture and the marks on it, as last drawn.
    AlbwMapView MapView{};
    // Where the player is on that picture: worked out from where they stand
    // outdoors, read off the game's own icon indoors.
    AlbwMapPoint Player{};
    // The cross on the place to go next, as the game last drew it (the
    // offsets of AlbwMapView::Mark). Zoomed in, the game leaves it out when
    // it is off its window; the minimap's rim still points to it.
    AlbwMapPoint Objective{};
    // Width over height of the picture the menu was last drawn on.
    float CanvasAspect = 16.0F / 9.0F;
    // The snapshot serial at the last HandleInput, to see the game running.
    uint64_t LastSerial = 0U;
    uint32_t StalledFrames = 0U;
};

struct AlbwMenuShared {
    AlbwGuestSnapshot Snapshot{};
    uint64_t Serial = 0U;
    AlbwSlotRequest Request{};
    AlbwMenuState Menu{};
};

namespace detail {
inline AlbwMenuShared& MenuShared() noexcept {
    static AlbwMenuShared shared{};
    return shared;
}
} // namespace detail

// Where the menu's pieces sit on a picture of the given size.
struct AlbwMenuLayout {
    float Width = 1280.0F;
    float Height = 720.0F;
    float S = 1.0F;
    float Pad = 22.0F;
    StarboardCtr::TitleOverlayRect Panel{};
    StarboardCtr::TitleOverlayRect Body{};
    StarboardCtr::TitleOverlayRect Bar{};
    std::array<StarboardCtr::TitleOverlayRect, 3> Tabs{};
    AlbwMapCrop MapCrop{};
    StarboardCtr::TitleOverlayRect MapRect{};
    // The corner minimap's square.
    StarboardCtr::TitleOverlayRect Minimap{};
};

// The Map page is taller than the others: it has no banner under it, and
// the map takes all the height there is.
[[nodiscard]] inline AlbwMenuLayout AlbwComputeMenuLayout(float width, float height, int8_t world,
                                                          AlbwMenuTab tab = AlbwMenuTab::Map) noexcept {
    AlbwMenuLayout layout;
    layout.Width = width;
    layout.Height = height;
    const float s = height / 720.0F;
    layout.S = s;
    layout.Pad = 22.0F * s;
    const float panelWidth = std::min(width - 64.0F * s, 1140.0F * s);
    const float panelHeight = (tab == AlbwMenuTab::Map ? 696.0F : 636.0F) * s;
    layout.Panel = {std::round((width - panelWidth) * 0.5F), std::round(12.0F * s), panelWidth, panelHeight};
    const float tabsHeight = 62.0F * s;
    const float barHeight = 46.0F * s;
    layout.Body = {layout.Panel.X + layout.Pad, layout.Panel.Y + tabsHeight, layout.Panel.W - layout.Pad * 2.0F,
                   layout.Panel.H - tabsHeight - barHeight - layout.Pad - 10.0F * s};
    layout.Bar = {layout.Body.X, layout.Body.Y + layout.Body.H + 10.0F * s, layout.Body.W, barHeight};
    const float pillWidth = 150.0F * s;
    const float pillHeight = 36.0F * s;
    const float pillGap = 12.0F * s;
    const float tabsWidth = pillWidth * 3.0F + pillGap * 2.0F;
    const float tabsX = layout.Panel.X + (layout.Panel.W - tabsWidth) * 0.5F;
    for (size_t i = 0U; i < layout.Tabs.size(); ++i) {
        layout.Tabs[i] = {tabsX + (pillWidth + pillGap) * static_cast<float>(i), layout.Panel.Y + 14.0F * s,
                          pillWidth, pillHeight};
    }
    layout.MapCrop = AlbwMapTabCropFor(world);
    const float sourceWidth = static_cast<float>(layout.MapCrop.Right - layout.MapCrop.Left);
    const float sourceHeight = static_cast<float>(layout.MapCrop.Bottom - layout.MapCrop.Top);
    const float mapH = layout.Body.H;
    const float mapW = std::min(layout.Body.W, std::round(mapH * sourceWidth / sourceHeight));
    layout.MapRect = {std::round(layout.Body.X + (layout.Body.W - mapW) * 0.5F), std::round(layout.Body.Y), mapW,
                      std::round(mapH)};
    const float diameter = std::round(176.0F * s);
    layout.Minimap = {std::round(width * 0.0375F), height - std::round(height * 0.0375F) - diameter, diameter,
                      diameter};
    return layout;
}

[[nodiscard]] constexpr bool AlbwRectContains(const StarboardCtr::TitleOverlayRect& rect, float x,
                                              float y) noexcept {
    return x >= rect.X && y >= rect.Y && x < rect.X + rect.W && y < rect.Y + rect.H;
}

// A point of the map picture as the lower-screen pixel under it, kept on
// the picture.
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

// The player's place on the map picture: the menu's own reading of it, or,
// before the menu has looked, where they stand outdoors.
[[nodiscard]] inline AlbwMapPoint AlbwPlayerOnMap(const AlbwMenuState& menu,
                                                  const AlbwGuestSnapshot& snapshot) noexcept {
    const AlbwMapPlacement map = AlbwMapPlacementFor(snapshot.World);
    if (map.Scale > 0.0F && std::isfinite(snapshot.PosX) && std::isfinite(snapshot.PosZ)) {
        return {true, map.OriginX + snapshot.PosX * map.Scale, map.OriginY + snapshot.PosZ * map.Scale};
    }
    return AlbwIsDungeon(snapshot.World) ? AlbwMapPoint{} : menu.Player;
}

// The pointer starts on the player where the map can place them, else in
// the middle of the map.
inline void AlbwPlaceMapCursor(AlbwMenuState& menu, const AlbwGuestSnapshot& snapshot) noexcept {
    const AlbwMapCrop crop = AlbwMapTabCropFor(snapshot.World);
    const AlbwMapPlacement map = AlbwMapPlacementFor(snapshot.World);
    float x = 0.5F * static_cast<float>(map.Left + map.Right);
    float y = 0.5F * static_cast<float>(map.Top + map.Bottom);
    const AlbwMapPoint player = AlbwPlayerOnMap(menu, snapshot);
    if (player.Known) {
        x = menu.MapView.X(player.X);
        y = menu.MapView.Y(player.Y);
    }
    menu.MapCursorX = std::clamp(x, static_cast<float>(crop.Left), static_cast<float>(crop.Right) - 1.0F);
    menu.MapCursorY = std::clamp(y, static_cast<float>(crop.Top), static_cast<float>(crop.Bottom) - 1.0F);
}

// Leaving the Map tab: nothing of the player's is on the game's map any more.
constexpr void AlbwLeaveMapTab(AlbwMenuState& menu) noexcept {
    menu.MapTouching = false;
    menu.MapLive = false;
    menu.MapPinHeld = false;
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

// One host frame of menu input. Pure: everything it reads and writes is in
// `shared`.
[[nodiscard]] inline StarboardCtr::TitleOverlayInputResult AlbwMenuHandleInput(
    AlbwMenuShared& shared, const StarboardCtr::TitleOverlayInput& input) noexcept {
    namespace B = StarboardCtr::TitleOverlayButton;
    constexpr uint32_t kAllButtons = B::A | B::B | B::X | B::Y | B::L | B::R | B::ZL | B::ZR | B::Plus |
                                     B::Minus | B::Directions;
    AlbwMenuState& menu = shared.Menu;
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    menu.DialogVisible = input.DialogVisible;
    menu.LowerScreenShown = input.LowerScreenShown;
    menu.LowerHudPresent = input.LowerHudPresent;
    menu.HideHud = input.HideHud;
    const AlbwMapPoint playerBefore = menu.Player;
    const AlbwMapView viewBefore = menu.MapView;
    const auto objectiveBefore = menu.Objective;
    {
        const AlbwMapPlacement placement = AlbwMapPlacementFor(snapshot.World);
        if (!snapshot.PlayerValid || AlbwIsDungeon(snapshot.World) || snapshot.World < 0) {
            menu.Player = {};
        } else if (placement.Scale > 0.0F && std::isfinite(snapshot.PosX) && std::isfinite(snapshot.PosZ)) {
            menu.Player = {true, placement.OriginX + snapshot.PosX * placement.Scale,
                           placement.OriginY + snapshot.PosZ * placement.Scale};
        } else {
            menu.Player = AlbwFollowPlayerIcon(input, placement, menu.Player);
        }
        menu.MapView = AlbwReadMapViewAround(input, placement, menu.Player.Known, menu.Player.X, menu.Player.Y);
        if (!snapshot.PlayerValid) {
            menu.Objective = {};
        }
        bool crossSeen = false;
        for (size_t i = 0U; i < menu.MapView.MarkCount; ++i) {
            if (menu.MapView.Marks[i].Kind == AlbwMapMarkKind::Objective) {
                menu.Objective = {true, menu.MapView.Marks[i].X, menu.MapView.Marks[i].Y};
                crossSeen = true;
            }
        }
        if (menu.MapView.Seen && !menu.MapView.Zoomed() && !crossSeen && menu.Player.Known) {
            // The whole map is in view and has no cross on it.
            menu.Objective = {};
        }
    }
    menu.LowerShaded = false;
    for (size_t i = 0U; i < std::min<size_t>(input.LowerMarkCount, input.LowerMarks.size()); ++i) {
        menu.LowerShaded = menu.LowerShaded || input.LowerMarks[i].Probe == kAlbwProbeLowerShade;
    }
    // Outdoors and in houses the game's lower screen is its map, until it
    // shows something else there; a dungeon's is its own.
    const bool mapShown = menu.MapView.Seen || AlbwIsDungeon(snapshot.World) || snapshot.World < 0;
    {
        // The picture from before is kept while the lower screen is shaded
        // or off its map (see PictureHeld).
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
        // The kept picture goes with the view it was taken in.
        menu.Player = playerBefore;
        menu.MapView = viewBefore;
        menu.Objective = objectiveBefore;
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
    if (!snapshot.EventActive) {
        menu.SteadyAt = input.Seconds;
    }
    menu.EventGrace = snapshot.EventActive && input.Seconds - menu.SteadyAt < kAlbwMinimapGraceSeconds;

    StarboardCtr::TitleOverlayInputResult result{};
    const bool canOpen = snapshot.InGameplay() && !input.DialogVisible && !input.LowerScreenShown &&
                         input.LowerHudPresent;
    if ((input.Held & B::Plus) == 0U) {
        menu.PlusHeldSinceOpen = false;
        menu.PlusPassThrough = false;
    }
    if (menu.CloseToMinimap && (input.Seconds - menu.ClosedAt >= kAlbwMapCloseSeconds || !canOpen)) {
        menu.CloseToMinimap = false;
    }
    if (!menu.Open) {
        if (input.Blocked || !canOpen) {
            return result;
        }
        // In gameplay + and - are the menu's: the game never sees them,
        // except a + hold that was handed on to the game's own pause screen.
        result.SwallowButtons = menu.PlusPassThrough ? B::Minus : (B::Plus | B::Minus);
        if ((input.Pressed & (B::Plus | B::Minus)) != 0U) {
            menu.Open = true;
            menu.PlusHeldSinceOpen = (input.Pressed & B::Plus) != 0U;
            menu.Tab = (input.Pressed & B::Minus) != 0U ? AlbwMenuTab::Map : AlbwMenuTab::Items;
            menu.OpenedAt = input.Seconds;
            menu.ChangedAt = input.Seconds;
            menu.LastSeconds = input.Seconds;
            menu.PointerWasDown = input.PointerDown;
            AlbwLeaveMapTab(menu);
            AlbwPlaceMapCursor(menu, snapshot);
            menu.OpenFromMinimap = menu.Tab == AlbwMenuTab::Map && menu.MinimapEnabled && !menu.HideHud;
            menu.CloseToMinimap = false;
            if (!shared.Request.Pending) {
                menu.ShownY = snapshot.SlotY;
                menu.ShownX = snapshot.SlotX;
            }
            // Start on an owned item (preferring Y) if the cursor sat on an empty cell.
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
            // The game goes on under the menu; the player's buttons, sticks
            // and finger are the menu's.
            result.SwallowButtons = kAllButtons;
            result.SwallowSticks = true;
            result.SwallowPointer = true;
        }
        return result;
    }

    result.SwallowButtons = kAllButtons;
    result.SwallowSticks = true;
    result.SwallowPointer = true;
    const float dt = static_cast<float>(std::clamp(input.Seconds - menu.LastSeconds, 0.0, 0.05));
    menu.LastSeconds = input.Seconds;
    const bool pointerPressed = input.PointerDown && !menu.PointerWasDown;
    menu.PointerWasDown = input.PointerDown;
    menu.MapTouching = false;
    if (input.Blocked) {
        return result;
    }
    if (menu.PlusHeldSinceOpen && input.Seconds - menu.OpenedAt >= kAlbwPauseHoldSeconds) {
        // + held on: close and let the game see the held button, which opens
        // its own pause screen (return to title).
        menu.Open = false;
        AlbwLeaveMapTab(menu);
        menu.PlusHeldSinceOpen = false;
        menu.PlusPassThrough = true;
        result.SwallowButtons = kAllButtons & ~B::Plus;
        result.ReleaseButtons = B::Plus;
        return result;
    }
    if ((input.Pressed & B::Plus) != 0U) {
        // + again: the menu's last page is the game's own pause screen
        // (Continue / Quit). The menu closes and the game gets this press.
        menu.Open = false;
        AlbwLeaveMapTab(menu);
        menu.PlusHeldSinceOpen = false;
        menu.PlusPassThrough = true;
        result.SwallowButtons = kAllButtons & ~B::Plus;
        result.ReleaseButtons = B::Plus;
        return result;
    }
    const AlbwMenuLayout layout =
        AlbwComputeMenuLayout(720.0F * menu.CanvasAspect, 720.0F, snapshot.World, menu.Tab);
    const float fingerX = input.PointerX * layout.Width;
    const float fingerY = input.PointerY * layout.Height;
    if ((input.Pressed & (B::B | B::Minus)) != 0U || (pointerPressed && AlbwRectContains(layout.Bar, fingerX, fingerY))) {
        menu.Open = false;
        // The map goes back into the corner minimap it came out of.
        menu.CloseToMinimap = menu.Tab == AlbwMenuTab::Map && menu.MinimapEnabled && !menu.HideHud;
        menu.ClosedAt = input.Seconds;
        AlbwLeaveMapTab(menu);
        // The press that closed the menu is latched away from the game.
        return result;
    }
    if (!snapshot.InGameplay() || input.DialogVisible) {
        // The game went on by itself (a scene change, someone talking): the
        // menu steps out of its way.
        menu.Open = false;
        AlbwLeaveMapTab(menu);
        return result;
    }
    // L / R turn the pages; a finger picks one by its name.
    const bool left = (input.Pressed & B::L) != 0U;
    const bool right = (input.Pressed & B::R) != 0U;
    int tab = static_cast<int>(menu.Tab);
    if (left != right) {
        tab = (tab + (right ? 1 : 2)) % 3;
    }
    if (pointerPressed) {
        for (size_t i = 0U; i < layout.Tabs.size(); ++i) {
            if (AlbwRectContains(layout.Tabs[i], fingerX, fingerY)) {
                tab = static_cast<int>(i);
            }
        }
    }
    if (tab != static_cast<int>(menu.Tab)) {
        menu.Tab = static_cast<AlbwMenuTab>(tab);
        menu.ChangedAt = input.Seconds;
        menu.OpenFromMinimap = false;
        AlbwLeaveMapTab(menu);
    }
    if (menu.Tab == AlbwMenuTab::Items) {
        menu.Cursor = AlbwMoveCursor(menu.Cursor, input.Repeated);
        const bool toY = (input.Pressed & B::Y) != 0U;
        const bool toX = (input.Pressed & B::X) != 0U;
        const AlbwMenuItemSpec& spec = kAlbwMenuItems[static_cast<size_t>(menu.Cursor)];
        if (toY != toX && AlbwInv::Assignable(spec.Item) && snapshot.Owns(spec.Item) &&
            (toY || snapshot.XUnlocked())) {
            if (AlbwAssignSlot(spec.Item, toX, menu.ShownY, menu.ShownX)) {
                shared.Request.Pending = true;
                shared.Request.Y = menu.ShownY;
                shared.Request.X = menu.ShownX;
                shared.Request.Attempts = 0U;
                menu.ChangedAt = input.Seconds;
            }
        }
    } else if (menu.Tab == AlbwMenuTab::Gear) {
        const int count = static_cast<int>(AlbwGearSlots(snapshot).size());
        if (count > 0) {
            constexpr int kGearCols = kAlbwGearColumns;
            menu.GearCursor = std::clamp(menu.GearCursor, 0, count - 1);
            if ((input.Repeated & B::Left) != 0U) {
                menu.GearCursor = (menu.GearCursor + count - 1) % count;
            }
            if ((input.Repeated & B::Right) != 0U) {
                menu.GearCursor = (menu.GearCursor + 1) % count;
            }
            if ((input.Repeated & B::Up) != 0U && menu.GearCursor >= kGearCols) {
                menu.GearCursor -= kGearCols;
            }
            if ((input.Repeated & B::Down) != 0U && menu.GearCursor + kGearCols < count) {
                menu.GearCursor += kGearCols;
            }
        } else {
            menu.GearCursor = 0;
        }
    } else if (menu.Tab == AlbwMenuTab::Map) {
        const AlbwMapCrop crop = layout.MapCrop;
        const bool outdoors = !AlbwIsDungeon(snapshot.World);
        // The pointer: the stick, or the D-pad at a steady pace.
        float moveX = input.StickX;
        float moveY = -input.StickY;
        if (std::fabs(moveX) < 0.08F && std::fabs(moveY) < 0.08F) {
            moveX = ((input.Held & B::Right) != 0U ? 0.6F : 0.0F) - ((input.Held & B::Left) != 0U ? 0.6F : 0.0F);
            moveY = ((input.Held & B::Down) != 0U ? 0.6F : 0.0F) - ((input.Held & B::Up) != 0U ? 0.6F : 0.0F);
        }
        menu.MapCursorX = std::clamp(menu.MapCursorX + moveX * kAlbwMapCursorSpeed * dt,
                                     static_cast<float>(crop.Left), static_cast<float>(crop.Right) - 1.0F);
        menu.MapCursorY = std::clamp(menu.MapCursorY + moveY * kAlbwMapCursorSpeed * dt,
                                     static_cast<float>(crop.Top), static_cast<float>(crop.Bottom) - 1.0F);
        // What the player touches on the game's map this frame, if anything.
        // Every touch lasts exactly as long as their finger or button is down.
        bool touching = false;
        float touchX = menu.MapCursorX;
        float touchY = menu.MapCursorY;
        if (!input.PointerDown) {
            menu.MapFinger = false;
        } else if (pointerPressed) {
            menu.MapFinger = AlbwRectContains(layout.MapRect, fingerX, fingerY);
        }
        if (menu.MapFinger) {
            // A finger on the picture is a finger on the game's map there.
            AlbwMapPointFromPicture(layout, fingerX, fingerY, &menu.MapCursorX, &menu.MapCursorY);
            touchX = menu.MapCursorX;
            touchY = menu.MapCursorY;
            touching = true;
        }
        const bool pinDown = outdoors && (input.Held & B::X) != 0U;
        if (!pinDown) {
            menu.MapPinHeld = false;
        }
        if (!touching) {
            if (pinDown) {
                // X takes a new pin out of the holder and carries it on the
                // pointer; letting go drops it there.
                if (!menu.MapPinHeld) {
                    menu.MapPinHeld = true;
                    menu.MapPinSerial = shared.Serial;
                }
                if (shared.Serial < menu.MapPinSerial + kAlbwMapPinGrabFrames) {
                    touchX = static_cast<float>(kAlbwMapPinHolderX);
                    touchY = static_cast<float>(kAlbwMapPinHolderY);
                }
                touching = true;
            } else if ((input.Held & B::A) != 0U) {
                // A is a finger under the pointer.
                touching = true;
            } else if (outdoors && (input.Held & (B::ZL | B::ZR)) != 0U) {
                // ZL / ZR press the map's magnifier.
                touchX = static_cast<float>(kAlbwMapZoomX);
                touchY = static_cast<float>(kAlbwMapZoomY);
                touching = true;
            }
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

// The corner minimap is up: in play (or in a short break of it), with the
// game's map on its lower screen and nothing of the game's over it.
[[nodiscard]] inline bool AlbwMinimapUp(const AlbwMenuShared& shared) noexcept {
    const AlbwMenuState& menu = shared.Menu;
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    const bool alive = snapshot.MaxHp == 0U || snapshot.Hp > 0U;
    return menu.MinimapEnabled && !menu.HideHud && snapshot.PlayerValid && alive &&
           (!snapshot.EventActive || menu.EventGrace) && !menu.DialogVisible && !menu.LowerScreenShown &&
           menu.LowerHudPresent && menu.MapOnLower && !menu.LowerShaded;
}

// What the runtime does with the lower screen's picture: kept as it was
// while PictureHeld, and otherwise kept up to date all through play, shown
// or not, so that a hold that starts during a talk has the map from before.
[[nodiscard]] inline StarboardCtr::TitleOverlayLowerPicture AlbwLowerPictureMode(
    const AlbwMenuShared& shared) noexcept {
    using Mode = StarboardCtr::TitleOverlayLowerPicture;
    const AlbwMenuState& menu = shared.Menu;
    if (menu.PictureHeld) {
        return Mode::Held;
    }
    return shared.Snapshot.PlayerValid && menu.MinimapEnabled && !menu.HideHud ? Mode::Fresh : Mode::AsShown;
}

[[nodiscard]] inline bool AlbwOverlayVisible(const AlbwMenuShared& shared) noexcept {
    return shared.Menu.Open || shared.Menu.CloseToMinimap || AlbwMinimapUp(shared);
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

namespace detail {

[[nodiscard]] constexpr uint32_t Rgba(uint32_t r, uint32_t g, uint32_t b, uint32_t a = 255U) noexcept {
    return (r & 0xFFU) | ((g & 0xFFU) << 8U) | ((b & 0xFFU) << 16U) | ((a & 0xFFU) << 24U);
}

[[nodiscard]] constexpr uint32_t Fade(uint32_t colour, float alpha) noexcept {
    const float a = static_cast<float>(colour >> 24U) * (alpha < 0.0F ? 0.0F : (alpha > 1.0F ? 1.0F : alpha));
    return (colour & 0x00FFFFFFU) | (static_cast<uint32_t>(a + 0.5F) << 24U);
}

// One texture holding every icon, in 64 x 64 cells.
struct AlbwIconAtlas {
    static constexpr uint32_t kCell = 64U;
    static constexpr uint32_t kColumns = 16U;
    static constexpr uint32_t kRowCount = 8U;

    struct Entry {
        std::string_view Name{};
        uint16_t Index = 0U;
        uint16_t Width = 0U;
        uint16_t Height = 0U;
    };

    bool Tried = false;
    uint32_t Texture = 0U;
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
                         std::string_view name) {
    if (name.empty() || atlas.Find(name) != nullptr ||
        atlas.Entries.size() >= AlbwIconAtlas::kColumns * AlbwIconAtlas::kRowCount) {
        return;
    }
    char path[96];
    std::snprintf(path, sizeof(path), "timg/%.*s.bflim", static_cast<int>(name.size()), name.data());
    const auto image = StarboardCtr::ReadTitleLayoutImage(archive, path);
    if (!image.has_value() || image->Width == 0U || image->Height == 0U ||
        image->Width > AlbwIconAtlas::kCell || image->Height > AlbwIconAtlas::kCell) {
        return;
    }
    const uint32_t index = static_cast<uint32_t>(atlas.Entries.size());
    const uint32_t atlasWidth = AlbwIconAtlas::kCell * AlbwIconAtlas::kColumns;
    const uint32_t originX = (index % AlbwIconAtlas::kColumns) * AlbwIconAtlas::kCell;
    const uint32_t originY = (index / AlbwIconAtlas::kColumns) * AlbwIconAtlas::kCell;
    for (uint32_t y = 0U; y < image->Height; ++y) {
        const uint8_t* source = image->Rgba8.data() + static_cast<size_t>(y) * image->Width * 4U;
        uint8_t* target = pixels.data() + (static_cast<size_t>(originY + y) * atlasWidth + originX) * 4U;
        std::copy(source, source + static_cast<size_t>(image->Width) * 4U, target);
    }
    atlas.Entries.push_back({name, static_cast<uint16_t>(index), static_cast<uint16_t>(image->Width),
                             static_cast<uint16_t>(image->Height)});
}

// Decodes the icons out of the user's own game data, once.
inline void EnsureIconAtlas() {
    AlbwIconAtlas& atlas = IconAtlas();
    if (atlas.Tried) {
        return;
    }
    atlas.Tried = true;
    const uint32_t width = AlbwIconAtlas::kCell * AlbwIconAtlas::kColumns;
    const uint32_t height = AlbwIconAtlas::kCell * AlbwIconAtlas::kRowCount;
    std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4U, 0U);
    constexpr std::string_view kItemArchive = "Archive/Lyt_Common.arc";
    constexpr std::string_view kGearArchive = "Archive/Lyt_Collect.arc";
    for (const AlbwMenuItemSpec& spec : kAlbwMenuItems) {
        AddAtlasIcon(atlas, pixels, kItemArchive, spec.Icon);
        AddAtlasIcon(atlas, pixels, kItemArchive, spec.RentedIcon);
        AddAtlasIcon(atlas, pixels, kItemArchive, spec.UpgradedIcon);
    }
    for (const AlbwBottleContent& content : kAlbwBottleContents) {
        AddAtlasIcon(atlas, pixels, kItemArchive, content.Icon);
    }
    for (const std::string_view part : {"II_KimoB32_00", "II_KimoP32_00", "II_KimoY32_00"}) {
        AddAtlasIcon(atlas, pixels, kItemArchive, part);
    }
    for (const AlbwGearSpec& spec : kAlbwGear) {
        if (spec.FromItemArchive) {
            AddAtlasIcon(atlas, pixels, kItemArchive, spec.Icon);
        }
    }
    for (const AlbwGearSpec& spec : kAlbwGear) {
        if (!spec.FromItemArchive) {
            AddAtlasIcon(atlas, pixels, kGearArchive, spec.Icon);
        }
    }
    AddAtlasIcon(atlas, pixels, kGearArchive, "CIS_Rupee_00");
    for (const std::string_view icon :
         {"CIS_Heart_00", "CIS_Heart_01", "CIS_Heart_02", "CIS_Heart_03", "PT_JamiJami32_02"}) {
        AddAtlasIcon(atlas, pixels, kGearArchive, icon);
    }
    StarboardCtr::ReleaseTitleLayoutArchive();
    if (!atlas.Entries.empty()) {
        atlas.Texture = StarboardCtr::RegisterTitleOverlayTexture(0U, pixels, width, height);
    }
}

// Draws icon `name` centred in a `size` square at (cx, cy); false when the
// icon is not available.
inline bool DrawIcon(StarboardCtr::TitleOverlayCanvas& canvas, std::string_view name, float cx, float cy,
                     float size, uint32_t tint = 0xFFFFFFFFU) {
    const AlbwIconAtlas& atlas = IconAtlas();
    const AlbwIconAtlas::Entry* entry = atlas.Texture != 0U ? atlas.Find(name) : nullptr;
    if (entry == nullptr) {
        return false;
    }
    const float atlasWidth = static_cast<float>(AlbwIconAtlas::kCell * AlbwIconAtlas::kColumns);
    const float atlasHeight = static_cast<float>(AlbwIconAtlas::kCell * AlbwIconAtlas::kRowCount);
    const float originX = static_cast<float>((entry->Index % AlbwIconAtlas::kColumns) * AlbwIconAtlas::kCell);
    const float originY = static_cast<float>((entry->Index / AlbwIconAtlas::kColumns) * AlbwIconAtlas::kCell);
    const float longest = static_cast<float>(std::max(entry->Width, entry->Height));
    const float w = size * static_cast<float>(entry->Width) / longest;
    const float h = size * static_cast<float>(entry->Height) / longest;
    canvas.Image(atlas.Texture, {std::round(cx - w * 0.5F), std::round(cy - h * 0.5F), std::round(w), std::round(h)},
                 originX / atlasWidth, originY / atlasHeight,
                 (originX + static_cast<float>(entry->Width)) / atlasWidth,
                 (originY + static_cast<float>(entry->Height)) / atlasHeight, tint);
    return true;
}

[[nodiscard]] constexpr std::string_view ItemIcon(const AlbwMenuItemSpec& spec, uint8_t value) noexcept {
    return value >= 3U ? spec.UpgradedIcon : (value == 1U ? spec.RentedIcon : spec.Icon);
}

[[nodiscard]] inline const AlbwMenuItemSpec* FindItemSpec(uint8_t item) noexcept {
    for (const AlbwMenuItemSpec& spec : kAlbwMenuItems) {
        if (spec.Item == item) {
            return &spec;
        }
    }
    return nullptr;
}

// The colours of the game's own item, gear and map screens: wood frame with
// gold trim, parchment item grid in a stone border, dark red gear board, and
// the ochre bar its "Close" sits on.
struct MenuPalette {
    uint32_t Dim = Rgba(0, 0, 0, 120);
    uint32_t Panel = Rgba(74, 46, 22, 250);
    uint32_t PanelEdge = Rgba(222, 178, 78, 240);
    uint32_t PanelShade = Rgba(40, 24, 10, 210);
    uint32_t Wood = Rgba(106, 70, 36, 255);
    uint32_t Stone = Rgba(198, 188, 160, 255);
    uint32_t StoneEdge = Rgba(128, 118, 92, 255);
    uint32_t Parchment = Rgba(206, 184, 128, 255);
    uint32_t ParchmentCell = Rgba(232, 215, 166, 255);
    uint32_t GearRed = Rgba(128, 28, 26, 255);
    uint32_t GearSlot = Rgba(86, 14, 16, 255);
    uint32_t GearLine = Rgba(204, 96, 72, 170);
    uint32_t MapEdge = Rgba(226, 150, 58, 255);
    uint32_t Bar = Rgba(208, 162, 64, 255);
    uint32_t BarEdge = Rgba(126, 86, 30, 255);
    uint32_t BarText = Rgba(84, 54, 18, 255);
    uint32_t Accent = Rgba(255, 214, 64);
    uint32_t AccentEdge = Rgba(72, 40, 14);
    uint32_t Text = Rgba(250, 240, 212);
    uint32_t TextSoft = Rgba(214, 196, 160);
};

inline void DrawCentredText(StarboardCtr::TitleOverlayCanvas& canvas, StarboardCtr::TitleOverlayFont font,
                            float size, float cx, float y, uint32_t colour, std::string_view text) {
    const auto measured = canvas.MeasureText(font, size, text);
    canvas.Text(font, size, cx - measured.W * 0.5F, y, colour, text);
}

// The game's cursor: four corner brackets around `rect`.
inline void DrawBrackets(StarboardCtr::TitleOverlayCanvas& canvas, const StarboardCtr::TitleOverlayRect& rect,
                         uint32_t colour, float length, float thickness) {
    const float x0 = rect.X;
    const float y0 = rect.Y;
    const float x1 = rect.X + rect.W;
    const float y1 = rect.Y + rect.H;
    canvas.FillRect({x0, y0, length, thickness}, colour);
    canvas.FillRect({x0, y0, thickness, length}, colour);
    canvas.FillRect({x1 - length, y0, length, thickness}, colour);
    canvas.FillRect({x1 - thickness, y0, thickness, length}, colour);
    canvas.FillRect({x0, y1 - thickness, length, thickness}, colour);
    canvas.FillRect({x0, y1 - length, thickness, length}, colour);
    canvas.FillRect({x1 - length, y1 - thickness, length, thickness}, colour);
    canvas.FillRect({x1 - thickness, y1 - length, thickness, length}, colour);
}

inline void DrawCursor(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                       const StarboardCtr::TitleOverlayRect& cell, float s, double seconds) {
    const float pulse = 0.5F + 0.5F * static_cast<float>(std::sin(seconds * 5.0));
    const float grow = (3.0F + 3.0F * pulse) * s;
    const StarboardCtr::TitleOverlayRect around{cell.X - grow, cell.Y - grow, cell.W + grow * 2.0F,
                                                cell.H + grow * 2.0F};
    const float length = std::min(cell.W, cell.H) * 0.30F;
    // Gold brackets with a dark edge, like the game's own cursor: they read
    // on the parchment as well as on the red gear board.
    const float edge = 2.0F * s;
    DrawBrackets(canvas, {around.X - edge, around.Y - edge, around.W + edge * 2.0F, around.H + edge * 2.0F},
                 palette.AccentEdge, length + edge * 2.0F, 5.0F * s + edge * 2.0F);
    DrawBrackets(canvas, around, palette.Accent, length, 5.0F * s);
}

// Rupee icon and count, as on the game's own screens.
inline void DrawRupees(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette, uint16_t rupees,
                       float x, float cy, float s) {
    char text[16];
    std::snprintf(text, sizeof(text), "%u", static_cast<unsigned>(rupees));
    const bool icon = DrawIcon(canvas, "CIS_Rupee_00", x + 16.0F * s, cy, 34.0F * s);
    canvas.Text(StarboardCtr::TitleOverlayFont::Title, 26.0F * s, x + (icon ? 38.0F : 0.0F) * s, cy - 16.0F * s,
                palette.Text, text);
}

// A Y / X slot box with the item on that button.
inline void DrawSlotBox(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette, uint32_t button,
                        uint8_t item, const AlbwGuestSnapshot& snapshot, float x, float y, float size,
                        bool available) {
    canvas.FillRect({x, y, size, size}, Fade(palette.ParchmentCell, available ? 1.0F : 0.40F), size * 0.16F);
    canvas.StrokeRect({x, y, size, size}, palette.StoneEdge, size * 0.16F, std::max(2.0F, size * 0.035F));
    const AlbwMenuItemSpec* spec = available && item != AlbwInv::kNone ? FindItemSpec(item) : nullptr;
    if (spec != nullptr) {
        const uint8_t value = item < snapshot.Inventory.size() ? snapshot.Inventory[item] : 2U;
        const AlbwBottleContent* bottle = AlbwBottleContentFor(snapshot, item);
        if (bottle == nullptr || !DrawIcon(canvas, bottle->Icon, x + size * 0.5F, y + size * 0.52F, size * 0.72F)) {
            (void)DrawIcon(canvas, ItemIcon(*spec, value == 0U ? 2U : value), x + size * 0.5F, y + size * 0.52F,
                           size * 0.72F);
        }
    }
    canvas.ButtonGlyph(button, x + size * 0.10F, y + size * 0.10F, size * 0.34F, available ? 1.0F : 0.40F);
}

inline void DrawItemsTab(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                         const AlbwMenuShared& shared, const StarboardCtr::TitleOverlayRect& body, float s,
                         double seconds) {
    using StarboardCtr::TitleOverlayFont;
    namespace B = StarboardCtr::TitleOverlayButton;
    const AlbwMenuState& menu = shared.Menu;
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;

    // Left: the parchment item grid in its stone border.
    const float columnWidth = 176.0F * s;
    const StarboardCtr::TitleOverlayRect grid{body.X, body.Y, body.W - columnWidth - 16.0F * s, body.H};
    canvas.FillRect(grid, palette.Stone, 16.0F * s);
    canvas.StrokeRect(grid, palette.StoneEdge, 16.0F * s, 2.0F * s);
    const float inset = 12.0F * s;
    const StarboardCtr::TitleOverlayRect inner{grid.X + inset, grid.Y + inset, grid.W - inset * 2.0F,
                                               grid.H - inset * 2.0F};
    canvas.FillRect(inner, palette.Parchment, 8.0F * s);
    const float line = 3.0F * s;
    const float cellW = (inner.W - line * static_cast<float>(kAlbwMenuColumns + 1)) /
                        static_cast<float>(kAlbwMenuColumns);
    const float cellH = (inner.H - line * static_cast<float>(kAlbwMenuRows + 1)) / static_cast<float>(kAlbwMenuRows);
    const float iconSize = std::min(cellW, cellH) * 0.80F;
    StarboardCtr::TitleOverlayRect cursorCell{};
    for (int index = 0; index < kAlbwMenuCells; ++index) {
        const AlbwMenuItemSpec& spec = kAlbwMenuItems[static_cast<size_t>(index)];
        const float x = inner.X + line + static_cast<float>(index % kAlbwMenuColumns) * (cellW + line);
        const float y = inner.Y + line + static_cast<float>(index / kAlbwMenuColumns) * (cellH + line);
        const uint8_t value = spec.Item < snapshot.Inventory.size() ? snapshot.Inventory[spec.Item] : 0U;
        const bool owned = spec.Item != AlbwInv::kNone && value != 0U;
        canvas.FillRect({x, y, cellW, cellH}, palette.ParchmentCell, 5.0F * s);
        if (owned) {
            // A filled bottle shows what it holds.
            const AlbwBottleContent* bottle = AlbwBottleContentFor(snapshot, spec.Item);
            const bool bottleDrawn =
                bottle != nullptr && DrawIcon(canvas, bottle->Icon, x + cellW * 0.5F, y + cellH * 0.5F, iconSize);
            if (!bottleDrawn && !DrawIcon(canvas, ItemIcon(spec, value), x + cellW * 0.5F, y + cellH * 0.5F, iconSize)) {
                // Only where the game's own picture could not be read.
                DrawCentredText(canvas, TitleOverlayFont::Text, 15.0F * s, x + cellW * 0.5F, y + cellH * 0.40F,
                                palette.BarText, value >= 3U ? spec.UpgradedName : spec.Name);
            }
            if (menu.ShownY == spec.Item) {
                canvas.ButtonGlyph(B::Y, x + cellW - 17.0F * s, y + 17.0F * s, 26.0F * s);
            } else if (menu.ShownX == spec.Item) {
                canvas.ButtonGlyph(B::X, x + cellW - 17.0F * s, y + 17.0F * s, 26.0F * s);
            }
        }
        if (index == menu.Cursor) {
            cursorCell = {x, y, cellW, cellH};
        }
    }
    if (cursorCell.W > 0.0F) {
        DrawCursor(canvas, palette, cursorCell, s, seconds);
    }

    // Right: the wood column with the Rupee count and the Y / X slots.
    const StarboardCtr::TitleOverlayRect column{body.X + body.W - columnWidth, body.Y, columnWidth, body.H};
    canvas.FillRect(column, palette.Wood, 14.0F * s);
    canvas.StrokeRect(column, palette.PanelShade, 14.0F * s, 2.0F * s);
    DrawRupees(canvas, palette, snapshot.Rupees, column.X + 22.0F * s, column.Y + 36.0F * s, s);
    const float slot = 108.0F * s;
    const float slotX = column.X + (column.W - slot) * 0.5F;
    const float slotY = column.Y + 82.0F * s;
    DrawSlotBox(canvas, palette, B::Y, menu.ShownY, snapshot, slotX, slotY, slot, true);
    DrawSlotBox(canvas, palette, B::X, menu.ShownX, snapshot, slotX, slotY + slot + 24.0F * s, slot,
                snapshot.XUnlocked());
}

inline void DrawGearTab(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                        const AlbwMenuShared& shared, const StarboardCtr::TitleOverlayRect& body, float s,
                        double seconds) {
    using StarboardCtr::TitleOverlayFont;
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    const auto gear = AlbwGearSlots(snapshot);
    const int selected = gear.empty() ? -1 : std::clamp(shared.Menu.GearCursor, 0, static_cast<int>(gear.size()) - 1);
    constexpr int kColumns = kAlbwGearColumns;
    // The dark red gear board.
    canvas.FillRect(body, palette.GearRed, 14.0F * s);
    canvas.StrokeRect(body, Fade(palette.PanelEdge, 0.85F), 14.0F * s, 2.0F * s);
    const float pad = 18.0F * s;
    const float gap = 12.0F * s;
    const float footer = 50.0F * s;
    const int rows = std::max(1, (static_cast<int>(gear.size()) + kColumns - 1) / kColumns);
    const float cellWidth = (body.W - pad * 2.0F - gap * static_cast<float>(kColumns - 1)) /
                            static_cast<float>(kColumns);
    const float cellHeight = (body.H - pad * 2.0F - footer - gap * static_cast<float>(rows - 1)) /
                             static_cast<float>(rows);
    const float iconSize = std::min(cellWidth, cellHeight) * 0.84F;
    StarboardCtr::TitleOverlayRect cursorCell{};
    for (size_t i = 0U; i < gear.size(); ++i) {
        const float x = body.X + pad + static_cast<float>(i % kColumns) * (cellWidth + gap);
        const float y = body.Y + pad + static_cast<float>(i / kColumns) * (cellHeight + gap);
        canvas.FillRect({x, y, cellWidth, cellHeight}, palette.GearSlot, 12.0F * s);
        canvas.StrokeRect({x, y, cellWidth, cellHeight}, palette.GearLine, 12.0F * s, 1.5F * s);
        if (gear[i].Owned &&
            !DrawIcon(canvas, gear[i].Spec->Icon, x + cellWidth * 0.5F, y + cellHeight * 0.5F, iconSize)) {
            // Only where the game's own picture could not be read.
            DrawCentredText(canvas, TitleOverlayFont::Text, 15.0F * s, x + cellWidth * 0.5F,
                            y + cellHeight * 0.5F - 10.0F * s, palette.Text, gear[i].Spec->Name);
        }
        if (static_cast<int>(i) == selected) {
            cursorCell = {x, y, cellWidth, cellHeight};
        }
    }
    if (cursorCell.W > 0.0F) {
        DrawCursor(canvas, palette, cursorCell, s, seconds);
    }
    const float footerCy = body.Y + body.H - pad - footer * 0.5F + 6.0F * s;
    DrawRupees(canvas, palette, snapshot.Rupees, body.X + pad + 6.0F * s, footerCy, s);
    // The collection counters, as pictures with a number: heart pieces (the
    // picture itself shows how many), Maiamais and monster parts. One that
    // is still at zero, or whose picture cannot be read, is left out.
    float counterX = body.X + pad + 190.0F * s;
    if (snapshot.HeartPieces >= 1U && snapshot.HeartPieces <= 3U) {
        char name[16];
        std::snprintf(name, sizeof(name), "CIS_Heart_%02u", static_cast<unsigned>(snapshot.HeartPieces));
        if (DrawIcon(canvas, name, counterX + 16.0F * s, footerCy, 34.0F * s)) {
            counterX += 64.0F * s;
        }
    }
    const std::pair<std::string_view, uint8_t> counters[] = {
        {"PT_JamiJami32_02", snapshot.Maiamais},
        {"II_KimoB32_00", snapshot.MonsterTails},
        {"II_KimoP32_00", snapshot.MonsterGuts},
        {"II_KimoY32_00", snapshot.MonsterHorns},
    };
    for (const auto& [icon, count] : counters) {
        if (count == 0U || !DrawIcon(canvas, icon, counterX + 16.0F * s, footerCy, 34.0F * s)) {
            continue;
        }
        char text[8];
        std::snprintf(text, sizeof(text), "%u", static_cast<unsigned>(count));
        canvas.Text(TitleOverlayFont::Title, 26.0F * s, counterX + 38.0F * s, footerCy - 16.0F * s, palette.Text, text);
        counterX += 104.0F * s;
    }
}

// `colour` everywhere on the picture except over `hole` (the game's own
// picture shows there, under everything drawn here).
// `reach` extends the fill past the canvas by that many canvas sizes on
// every side, for a canvas that draws the picture smaller than itself.
inline void FillAround(StarboardCtr::TitleOverlayCanvas& canvas, uint32_t colour,
                       const StarboardCtr::TitleOverlayRect& hole, float width, float height, float reach = 0.0F) {
    const float x0 = -width * reach;
    const float y0 = -height * reach;
    const float x1 = width * (1.0F + reach);
    const float y1 = height * (1.0F + reach);
    const float left = std::clamp(hole.X, x0, x1);
    const float top = std::clamp(hole.Y, y0, y1);
    const float right = std::clamp(hole.X + hole.W, left, x1);
    const float bottom = std::clamp(hole.Y + hole.H, top, y1);
    if (top > y0) canvas.FillRect({x0, y0, x1 - x0, top - y0}, colour);
    if (bottom < y1) canvas.FillRect({x0, bottom, x1 - x0, y1 - bottom}, colour);
    if (left > x0 && bottom > top) canvas.FillRect({x0, top, left - x0, bottom - top}, colour);
    if (right < x1 && bottom > top) canvas.FillRect({right, top, x1 - right, bottom - top}, colour);
}

// A canvas that draws everything smaller, moved and fainter on another: the
// menu on its way out of the corner minimap, or back into it.
class FlightCanvas final : public StarboardCtr::TitleOverlayCanvas {
  public:
    FlightCanvas(StarboardCtr::TitleOverlayCanvas& inner, float scale, float offsetX, float offsetY, float alpha,
                 bool round) noexcept
        : mInner(inner), mScale(scale), mOffsetX(offsetX), mOffsetY(offsetY), mAlpha(alpha), mRound(round) {}

    [[nodiscard]] float Width() const noexcept override { return mInner.Width(); }
    [[nodiscard]] float Height() const noexcept override { return mInner.Height(); }
    void FillRect(const StarboardCtr::TitleOverlayRect& rect, uint32_t colour, float rounding = 0.0F) override {
        mInner.FillRect(Rect(rect), Fade(colour, mAlpha), rounding * mScale);
    }
    void FillRectCorners(const StarboardCtr::TitleOverlayRect& rect, uint32_t colour, float rounding,
                         uint32_t corners) override {
        mInner.FillRectCorners(Rect(rect), Fade(colour, mAlpha), rounding * mScale, corners);
    }
    void StrokeRect(const StarboardCtr::TitleOverlayRect& rect, uint32_t colour, float rounding = 0.0F,
                    float thickness = 1.0F) override {
        mInner.StrokeRect(Rect(rect), Fade(colour, mAlpha), rounding * mScale, thickness * mScale);
    }
    void FillCircle(float cx, float cy, float radius, uint32_t colour) override {
        mInner.FillCircle(X(cx), Y(cy), radius * mScale, Fade(colour, mAlpha));
    }
    void StrokeCircle(float cx, float cy, float radius, uint32_t colour, float thickness = 1.0F) override {
        mInner.StrokeCircle(X(cx), Y(cy), radius * mScale, Fade(colour, mAlpha), thickness * mScale);
    }
    void FillTriangle(float ax, float ay, float bx, float by, float cx, float cy, uint32_t colour) override {
        mInner.FillTriangle(X(ax), Y(ay), X(bx), Y(by), X(cx), Y(cy), Fade(colour, mAlpha));
    }
    [[nodiscard]] StarboardCtr::TitleOverlaySize MeasureText(StarboardCtr::TitleOverlayFont font, float size,
                                                            std::string_view text) override {
        StarboardCtr::TitleOverlaySize measured = mInner.MeasureText(font, size * mScale, text);
        measured.W /= mScale;
        measured.H /= mScale;
        return measured;
    }
    void Text(StarboardCtr::TitleOverlayFont font, float size, float x, float y, uint32_t colour,
              std::string_view text, float wrapWidth = 0.0F) override {
        mInner.Text(font, size * mScale, X(x), Y(y), Fade(colour, mAlpha), text, wrapWidth * mScale);
    }
    void Image(uint32_t texture, const StarboardCtr::TitleOverlayRect& rect, float u0, float v0, float u1, float v1,
               uint32_t tint = 0xFFFFFFFFU) override {
        mInner.Image(texture, Rect(rect), u0, v0, u1, v1, Fade(tint, mAlpha));
    }
    void ButtonGlyph(uint32_t button, float cx, float cy, float size, float alpha = 1.0F) override {
        mInner.ButtonGlyph(button, X(cx), Y(cy), size * mScale, alpha * mAlpha);
    }
    // The game's picture is never fainter: it is what flies.
    void ScreenRegion(const StarboardCtr::TitleOverlayScreenRegion& region) override {
        StarboardCtr::TitleOverlayScreenRegion moved = region;
        moved.Target = Rect(region.Target);
        moved.Round = mRound;
        mInner.ScreenRegion(moved);
    }

  private:
    [[nodiscard]] float X(float x) const noexcept { return mOffsetX + x * mScale; }
    [[nodiscard]] float Y(float y) const noexcept { return mOffsetY + y * mScale; }
    [[nodiscard]] StarboardCtr::TitleOverlayRect Rect(const StarboardCtr::TitleOverlayRect& rect) const noexcept {
        return {X(rect.X), Y(rect.Y), rect.W * mScale, rect.H * mScale};
    }

    StarboardCtr::TitleOverlayCanvas& mInner;
    float mScale;
    float mOffsetX;
    float mOffsetY;
    float mAlpha;
    bool mRound;
};

// The game's map scroll: `source` of its lower screen shown at `target`,
// inside the map's own orange paper edge.
inline void DrawMapPicture(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                           const StarboardCtr::TitleOverlayRect& target, const AlbwMapCrop& source, float s) {
    StarboardCtr::TitleOverlayScreenRegion region;
    region.Target = target;
    region.SourceLeft = source.Left;
    region.SourceTop = source.Top;
    region.SourceRight = source.Right;
    region.SourceBottom = source.Bottom;
    canvas.ScreenRegion(region);
    canvas.StrokeRect({target.X - 3.0F * s, target.Y - 3.0F * s, target.W + 6.0F * s, target.H + 6.0F * s},
                      palette.MapEdge, 0.0F, 6.0F * s);
    canvas.StrokeRect({target.X - 6.0F * s, target.Y - 6.0F * s, target.W + 12.0F * s, target.H + 12.0F * s},
                      palette.PanelShade, 0.0F, 1.5F * s);
}

// What goes over the map: the buttons that stand for the game's own two
// controls on the scroll, and the pointer.
inline void DrawMapPointer(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                           const AlbwMenuLayout& layout, const AlbwMenuShared& shared) {
    namespace B = StarboardCtr::TitleOverlayButton;
    const AlbwMenuState& menu = shared.Menu;
    const float s = layout.S;
    const float cropW = static_cast<float>(layout.MapCrop.Right - layout.MapCrop.Left);
    const float cropH = static_cast<float>(layout.MapCrop.Bottom - layout.MapCrop.Top);
    const auto toX = [&](float mapX) noexcept {
        return layout.MapRect.X + (mapX - static_cast<float>(layout.MapCrop.Left)) / cropW * layout.MapRect.W;
    };
    const auto toY = [&](float mapY) noexcept {
        return layout.MapRect.Y + (mapY - static_cast<float>(layout.MapCrop.Top)) / cropH * layout.MapRect.H;
    };
    // While the map is on its way from the minimap only part of it shows.
    const auto shown = [&](float mapX, float mapY) noexcept {
        return mapX >= layout.MapCrop.Left && mapX <= layout.MapCrop.Right && mapY >= layout.MapCrop.Top &&
               mapY <= layout.MapCrop.Bottom;
    };
    if (!AlbwIsDungeon(shared.Snapshot.World)) {
        const float zoomX = static_cast<float>(kAlbwMapZoomX) + 17.0F;
        const float zoomY = static_cast<float>(kAlbwMapZoomY) + 15.0F;
        const float pinX = static_cast<float>(kAlbwMapPinHolderX) - 12.0F;
        const float pinY = static_cast<float>(kAlbwMapPinHolderY) + 24.0F;
        if (shown(zoomX, zoomY)) canvas.ButtonGlyph(B::ZR, toX(zoomX), toY(zoomY), 26.0F * s);
        if (shown(pinX, pinY)) canvas.ButtonGlyph(B::X, toX(pinX), toY(pinY), 26.0F * s);
    }
    if (menu.MapFinger || !shown(menu.MapCursorX, menu.MapCursorY)) {
        return;
    }
    const float cx = toX(menu.MapCursorX);
    const float cy = toY(menu.MapCursorY);
    const float radius = (menu.MapTouching ? 9.0F : 14.0F) * s;
    canvas.StrokeCircle(cx, cy, radius, palette.AccentEdge, 6.0F * s);
    canvas.StrokeCircle(cx, cy, radius, palette.Accent, 3.0F * s);
    canvas.FillCircle(cx, cy, 4.0F * s, palette.AccentEdge);
    canvas.FillCircle(cx, cy, 2.5F * s, palette.Accent);
    if (!menu.MapTouching) {
        canvas.ButtonGlyph(B::A, cx + 22.0F * s, cy + 22.0F * s, 22.0F * s);
    }
}

// `flightCrop` (the part of the game's map shown) and `reach` (see
// FillAround) are given while the menu is drawn through a FlightCanvas.
inline void DrawMenu(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMenuShared& shared, double seconds,
                     const AlbwMapCrop* flightCrop = nullptr, float reach = 0.0F) {
    using StarboardCtr::TitleOverlayFont;
    namespace B = StarboardCtr::TitleOverlayButton;
    const MenuPalette palette{};
    const AlbwMenuState& menu = shared.Menu;
    const float width = canvas.Width();
    const float height = canvas.Height();
    const float s = height / 720.0F;
    EnsureIconAtlas();

    AlbwMenuLayout layout = AlbwComputeMenuLayout(width, height, shared.Snapshot.World, menu.Tab);
    if (flightCrop != nullptr) {
        layout.MapCrop = *flightCrop;
    }
    const StarboardCtr::TitleOverlayRect& panel = layout.Panel;
    const StarboardCtr::TitleOverlayRect& body = layout.Body;
    const StarboardCtr::TitleOverlayRect& bar = layout.Bar;
    const float pad = layout.Pad;

    // The Map tab shows the game's own picture, which is presented under
    // everything drawn here: paint around it, never over it.
    if (menu.Tab == AlbwMenuTab::Map) {
        const float mapX = layout.MapRect.X;
        const float mapY = layout.MapRect.Y;
        const float mapRight = mapX + layout.MapRect.W;
        const float mapBottom = mapY + layout.MapRect.H;
        FillAround(canvas, palette.Dim, layout.MapRect, width, height, reach);
        // The bands above and below carry the panel's rounded corners.
        namespace Corner = StarboardCtr::TitleOverlayCorner;
        canvas.FillRectCorners({panel.X, panel.Y, panel.W, mapY - panel.Y}, palette.Panel, 20.0F * s, Corner::Top);
        canvas.FillRectCorners({panel.X, mapBottom, panel.W, panel.Y + panel.H - mapBottom}, palette.Panel,
                               20.0F * s, Corner::Bottom);
        canvas.FillRect({panel.X, mapY, mapX - panel.X, layout.MapRect.H}, palette.Panel);
        canvas.FillRect({mapRight, mapY, panel.X + panel.W - mapRight, layout.MapRect.H}, palette.Panel);
    } else {
        canvas.FillRect({0.0F, 0.0F, width, height}, palette.Dim);
        canvas.FillRect(panel, palette.Panel, 20.0F * s);
    }
    canvas.StrokeRect(panel, palette.PanelEdge, 20.0F * s, 3.0F * s);
    canvas.StrokeRect({panel.X + 6.0F * s, panel.Y + 6.0F * s, panel.W - 12.0F * s, panel.H - 12.0F * s},
                      palette.PanelShade, 15.0F * s, 1.5F * s);

    // Tabs: the game's page names on pills, the open one in gold.
    constexpr std::array<std::string_view, 3> kTabs{"Map", "Items", "Gear"};
    const float pillWidth = layout.Tabs[0].W;
    const float pillHeight = layout.Tabs[0].H;
    const float tabsX = layout.Tabs[0].X;
    const float tabsWidth = layout.Tabs[2].X + layout.Tabs[2].W - tabsX;
    const float tabY = layout.Tabs[0].Y;
    for (size_t i = 0U; i < kTabs.size(); ++i) {
        const bool active = static_cast<size_t>(menu.Tab) == i;
        const float x = layout.Tabs[i].X;
        canvas.FillRect({x, tabY, pillWidth, pillHeight}, active ? palette.PanelEdge : palette.Wood,
                        pillHeight * 0.5F);
        if (!active) {
            canvas.StrokeRect({x, tabY, pillWidth, pillHeight}, palette.PanelShade, pillHeight * 0.5F, 1.5F * s);
        }
        DrawCentredText(canvas, TitleOverlayFont::Title, 22.0F * s, x + pillWidth * 0.5F, tabY + 5.0F * s,
                        active ? palette.BarText : palette.TextSoft, kTabs[i]);
    }
    canvas.ButtonGlyph(B::L, tabsX - 30.0F * s, tabY + pillHeight * 0.5F, 30.0F * s);
    canvas.ButtonGlyph(B::R, tabsX + tabsWidth + 30.0F * s, tabY + pillHeight * 0.5F, 30.0F * s);
    {
        // The game's own pause screen (Continue / Quit) is one more press of +.
        constexpr std::string_view kPause = "Pause";
        const float pauseW = 124.0F * s;
        const float pauseX = panel.X + panel.W - pad - pauseW;
        canvas.FillRect({pauseX, tabY, pauseW, pillHeight}, palette.Wood, pillHeight * 0.5F);
        canvas.StrokeRect({pauseX, tabY, pauseW, pillHeight}, palette.PanelShade, pillHeight * 0.5F, 1.5F * s);
        canvas.ButtonGlyph(B::Plus, pauseX + 22.0F * s, tabY + pillHeight * 0.5F, 26.0F * s);
        canvas.Text(TitleOverlayFont::Title, 22.0F * s, pauseX + 42.0F * s, tabY + 5.0F * s, palette.TextSoft, kPause);
    }

    switch (menu.Tab) {
    case AlbwMenuTab::Items:
        DrawItemsTab(canvas, palette, shared, body, s, seconds);
        break;
    case AlbwMenuTab::Gear:
        DrawGearTab(canvas, palette, shared, body, s, seconds);
        break;
    case AlbwMenuTab::Map:
        DrawMapPicture(canvas, palette, layout.MapRect, layout.MapCrop, s);
        DrawMapPointer(canvas, palette, layout, shared);
        break;
    }

    // The game's "Close" bar.
    canvas.FillRect(bar, palette.Bar, 10.0F * s);
    canvas.StrokeRect(bar, palette.BarEdge, 10.0F * s, 2.0F * s);
    const float barCy = bar.Y + bar.H * 0.5F;
    {
        constexpr std::string_view kClose = "Close";
        const float glyph = 28.0F * s;
        const float textW = canvas.MeasureText(TitleOverlayFont::Title, 24.0F * s, kClose).W;
        const float start = bar.X + (bar.W - (glyph + 8.0F * s + textW)) * 0.5F;
        canvas.ButtonGlyph(B::B, start + glyph * 0.5F, barCy, glyph);
        canvas.Text(TitleOverlayFont::Title, 24.0F * s, start + glyph + 8.0F * s, barCy - 15.0F * s, palette.BarText,
                    kClose);
    }
    if (menu.Tab == AlbwMenuTab::Items) {
        // The two buttons an item can go on, without words.
        canvas.ButtonGlyph(B::Y, bar.X + 30.0F * s, barCy, 26.0F * s);
        canvas.ButtonGlyph(B::X, bar.X + 62.0F * s, barCy, 26.0F * s);
    }
    // The wood banner: the game's name for what the cursor is on, or the
    // game's own line for the page over an empty cell.
    std::string_view banner{};
    if (menu.Tab == AlbwMenuTab::Items) {
        banner = "Equip your items.";
        if (menu.Cursor >= 0 && menu.Cursor < kAlbwMenuCells) {
            const AlbwMenuItemSpec& spec = kAlbwMenuItems[static_cast<size_t>(menu.Cursor)];
            const uint8_t value = spec.Item < shared.Snapshot.Inventory.size() ? shared.Snapshot.Inventory[spec.Item] : 0U;
            if (spec.Item != AlbwInv::kNone && value != 0U) {
                const AlbwBottleContent* bottle = AlbwBottleContentFor(shared.Snapshot, spec.Item);
                banner = bottle != nullptr ? bottle->Name : value >= 3U ? spec.UpgradedName : spec.Name;
            }
        }
    } else if (menu.Tab == AlbwMenuTab::Gear) {
        banner = "View your gear.";
        const auto gear = AlbwGearSlots(shared.Snapshot);
        if (!gear.empty()) {
            const AlbwGearSlot& slot =
                gear[static_cast<size_t>(std::clamp(menu.GearCursor, 0, static_cast<int>(gear.size()) - 1))];
            if (slot.Owned) {
                banner = slot.Spec->Name;
            }
        }
    }
    if (!banner.empty()) {
        const float bannerW = 520.0F * s;
        const float bannerH = 44.0F * s;
        const StarboardCtr::TitleOverlayRect rect{std::round((width - bannerW) * 0.5F),
                                                  panel.Y + panel.H + 12.0F * s, bannerW, bannerH};
        canvas.FillRect(rect, Fade(palette.Wood, 0.94F), 12.0F * s);
        canvas.StrokeRect(rect, palette.PanelShade, 12.0F * s, 2.0F * s);
        DrawCentredText(canvas, TitleOverlayFont::Title, 24.0F * s, width * 0.5F, rect.Y + 8.0F * s, palette.Text,
                        banner);
    }
}

// A straight stroke as two triangles.
inline void FillStroke(StarboardCtr::TitleOverlayCanvas& canvas, float ax, float ay, float bx, float by,
                       float thickness, uint32_t colour) {
    const float dx = bx - ax;
    const float dy = by - ay;
    const float length = std::hypot(dx, dy);
    if (length <= 0.0F) {
        return;
    }
    const float nx = -dy / length * thickness * 0.5F;
    const float ny = dx / length * thickness * 0.5F;
    canvas.FillTriangle(ax + nx, ay + ny, bx + nx, by + ny, bx - nx, by - ny, colour);
    canvas.FillTriangle(ax + nx, ay + ny, bx - nx, by - ny, ax - nx, ay - ny, colour);
}

// The part of a disc on the far side of a line: every point of it at least
// `reach` from the centre along (dirX, dirY), a unit vector.
inline void FillDiscBeyond(StarboardCtr::TitleOverlayCanvas& canvas, float cx, float cy, float radius, float dirX,
                           float dirY, float reach, uint32_t colour) {
    if (reach >= radius) {
        return;
    }
    const float half = std::acos(std::clamp(reach / radius, -1.0F, 1.0F));
    const float base = std::atan2(dirY, dirX);
    const int steps = std::max(3, static_cast<int>(std::ceil(half * 12.0F)));
    const auto at = [&](int i) noexcept {
        const float angle = base - half + 2.0F * half * static_cast<float>(i) / static_cast<float>(steps);
        return std::pair<float, float>{cx + std::cos(angle) * radius, cy + std::sin(angle) * radius};
    };
    const auto first = at(0);
    for (int i = 1; i < steps; ++i) {
        const auto b = at(i);
        const auto c = at(i + 1);
        canvas.FillTriangle(first.first, first.second, b.first, b.second, c.first, c.second, colour);
    }
}

// A ring that leaves out `skipHalf` radians either side of `skipAngle`.
inline void StrokeRingExcept(StarboardCtr::TitleOverlayCanvas& canvas, float cx, float cy, float radius,
                             uint32_t colour, float thickness, float skipAngle, float skipHalf) {
    constexpr float kTwoPi = 6.28318530718F;
    const float span = kTwoPi - 2.0F * skipHalf;
    if (span <= 0.0F) {
        return;
    }
    const int steps = std::max(8, static_cast<int>(std::ceil(span * 16.0F)));
    const float start = skipAngle + skipHalf;
    float px = cx + std::cos(start) * radius;
    float py = cy + std::sin(start) * radius;
    for (int i = 1; i <= steps; ++i) {
        const float angle = start + span * static_cast<float>(i) / static_cast<float>(steps);
        const float x = cx + std::cos(angle) * radius;
        const float y = cy + std::sin(angle) * radius;
        FillStroke(canvas, px, py, x, y, thickness, colour);
        px = x;
        py = y;
    }
}

// The game's X where the minimap's rim would cut it: it stays whole, on the
// rim. `Shown` is false while the X is whole on the map by itself.
struct AlbwMinimapLens {
    bool Shown = false;
    // Where the lens is, as AlbwMinimapMark (1 is the rim), and its radius
    // in the same units.
    float X = 0.0F;
    float Y = 0.0F;
    float Radius = 0.0F;
    // 0 while the lens sits exactly over the X it shows, 1 on the rim.
    float Edge = 0.0F;
    // The square of the lower screen in it.
    float SourceLeft = 0.0F;
    float SourceTop = 0.0F;
    float SourceRight = 0.0F;
    float SourceBottom = 0.0F;
};

// Half the side of the lower screen a lens shows: the X at its largest and
// a pixel around it.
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

// A pin whose head the rim hides: a pin head on the rim, coming in as the
// game's own goes out.
inline void DrawMinimapEdgePins(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMapView& view,
                                const AlbwMinimapSource& source, float cx, float cy, float radius, float s) {
    const float half = 0.5F * (source.Right - source.Left);
    if (half <= 0.0F) {
        return;
    }
    for (size_t i = 0U; i < view.MarkCount; ++i) {
        const AlbwMapView::Mark& mark = view.Marks[i];
        if (mark.Kind != AlbwMapMarkKind::Pin) {
            continue;
        }
        const AlbwMinimapMark placed = AlbwPlaceMinimapMark(view, source, mark);
        if (!placed.OnEdge) {
            continue;
        }
        // How far past the rim the pin's point is, in radii.
        const float nx = (view.CentreX() + mark.X * view.Zoom() - 0.5F * (source.Left + source.Right)) / half;
        const float ny = (view.CentreY() + mark.Y * view.Zoom() - 0.5F * (source.Top + source.Bottom)) / half;
        const float alpha = std::clamp((std::hypot(nx, ny) - kAlbwMinimapEdgeFrom) / 0.2F, 0.0F, 1.0F);
        const float x = cx + placed.X * radius;
        const float y = cy + placed.Y * radius;
        canvas.FillCircle(x, y, 8.6F * s, Fade(Rgba(18, 42, 29, 255), alpha));
        canvas.FillCircle(x, y, 7.0F * s, Fade(Rgba(255, 255, 255, 255), alpha));
        canvas.FillCircle(x, y, 5.2F * s, Fade(Rgba(226, 44, 36, 255), alpha));
        canvas.FillCircle(x - 1.6F * s, y - 1.8F * s, 1.6F * s, Fade(Rgba(255, 190, 180, 255), alpha));
    }
}

// The always-on corner minimap: the game's own map picture, centred on the
// player, in a circle with a rim and a north pip. What the rim would cut
// off sits on the rim instead.
inline void DrawMinimapWhole(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMenuShared& shared,
                             bool withLens) {
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    const float width = canvas.Width();
    const float height = canvas.Height();
    const float s = height / 720.0F;
    const StarboardCtr::TitleOverlayRect square = AlbwComputeMenuLayout(width, height, snapshot.World).Minimap;
    const float diameter = square.W;
    const float x = square.X;
    const float y = square.Y;
    const AlbwMapPlacement placement = AlbwMapPlacementFor(snapshot.World);
    const AlbwMapView& view = shared.Menu.MapView;
    const AlbwMapPoint player = AlbwPlayerOnMap(shared.Menu, snapshot);
    const AlbwMinimapSource source =
        AlbwMinimapSourceAround(placement, player.Known, player.X, player.Y, 42.0F, view);
    StarboardCtr::TitleOverlayScreenRegion region;
    region.Target = {x, y, diameter, diameter};
    region.SourceLeft = source.Left;
    region.SourceTop = source.Top;
    region.SourceRight = source.Right;
    region.SourceBottom = source.Bottom;
    region.Round = true;
    canvas.ScreenRegion(region);
    const float radius = diameter * 0.5F;
    const float cx = x + radius;
    const float cy = y + radius;
    const float half = 0.5F * (source.Right - source.Left);

    // Past the edge of the game's map there is nothing to show.
    if (half > 0.0F) {
        constexpr uint32_t kBeyond = Rgba(20, 34, 28, 255);
        const float centreX = 0.5F * (source.Left + source.Right);
        const float centreY = 0.5F * (source.Top + source.Bottom);
        const float scale = radius / half;
        FillDiscBeyond(canvas, cx, cy, radius, -1.0F, 0.0F, (centreX - static_cast<float>(placement.Left)) * scale,
                       kBeyond);
        FillDiscBeyond(canvas, cx, cy, radius, 1.0F, 0.0F, (static_cast<float>(placement.Right) - centreX) * scale,
                       kBeyond);
        FillDiscBeyond(canvas, cx, cy, radius, 0.0F, -1.0F, (centreY - static_cast<float>(placement.Top)) * scale,
                       kBeyond);
        FillDiscBeyond(canvas, cx, cy, radius, 0.0F, 1.0F, (static_cast<float>(placement.Bottom) - centreY) * scale,
                       kBeyond);
    }

    // The game's X that the rim would cut, whole in a lens on the rim.
    AlbwMinimapLens lens;
    bool live = false;
    if (player.Known && withLens) {
        for (size_t i = 0U; i < view.MarkCount; ++i) {
            if (view.Marks[i].Kind == AlbwMapMarkKind::Objective) {
                live = true;
                lens = AlbwMinimapLensFor(view, source, view.Marks[i]);
            }
        }
        // A cross the game is not drawing now (it is off the zoomed-in
        // map's window) is drawn on the rim where it was last seen.
        if (!live && shared.Menu.Objective.Known) {
            const AlbwMapView::Mark remembered{shared.Menu.Objective.X, shared.Menu.Objective.Y,
                                               AlbwMapMarkKind::Objective};
            lens = AlbwMinimapLensFor(view, source, remembered);
            lens.Shown = lens.Shown && lens.Edge >= 1.0F;
        }
    }
    const float lensX = cx + lens.X * radius;
    const float lensY = cy + lens.Y * radius;
    const float lensRadius = std::max(lens.Radius * radius, 15.0F * s * lens.Edge);
    float skipAngle = 0.0F;
    float skipHalf = 0.0F;
    if (lens.Shown && live) {
        StarboardCtr::TitleOverlayScreenRegion glass;
        glass.Target = {lensX - lensRadius, lensY - lensRadius, lensRadius * 2.0F, lensRadius * 2.0F};
        glass.SourceLeft = lens.SourceLeft;
        glass.SourceTop = lens.SourceTop;
        glass.SourceRight = lens.SourceRight;
        glass.SourceBottom = lens.SourceBottom;
        glass.Round = true;
        canvas.ScreenRegion(glass);
    }
    if (lens.Shown) {
        // The rim stops where the lens is on it.
        const float away = std::hypot(lensX - cx, lensY - cy);
        const float cover = lensRadius + 4.0F * s;
        if (away + cover > radius - 4.0F * s && away > 0.0F) {
            const float cosine = (radius * radius + away * away - cover * cover) / (2.0F * radius * away);
            skipHalf = std::acos(std::clamp(cosine, -1.0F, 1.0F));
            skipAngle = std::atan2(lensY - cy, lensX - cx);
        }
    }
    if (skipHalf > 0.0F) {
        StrokeRingExcept(canvas, cx, cy, radius + 2.0F * s, Rgba(4, 10, 7, 155), 6.0F * s, skipAngle, skipHalf);
        StrokeRingExcept(canvas, cx, cy, radius, Rgba(230, 198, 106, 240), 3.0F * s, skipAngle, skipHalf);
        StrokeRingExcept(canvas, cx, cy, radius - 2.0F * s, Rgba(248, 244, 224, 110), 1.0F * s, skipAngle, skipHalf);
    } else {
        canvas.StrokeCircle(cx, cy, radius + 2.0F * s, Rgba(4, 10, 7, 155), 6.0F * s);
        canvas.StrokeCircle(cx, cy, radius, Rgba(230, 198, 106, 240), 3.0F * s);
        canvas.StrokeCircle(cx, cy, radius - 2.0F * s, Rgba(248, 244, 224, 110), 1.0F * s);
    }
    // Subtle gold north pip at the top of the compass ring.
    constexpr float kNorth = -1.57079632679F;
    const float fromNorth = std::fabs(std::remainder(skipAngle - kNorth, 6.28318530718F));
    if (skipHalf <= 0.0F || fromNorth > skipHalf + 0.12F) {
        canvas.FillCircle(cx, cy - radius, 5.5F * s, Rgba(18, 42, 29, 245));
        canvas.StrokeCircle(cx, cy - radius, 5.5F * s, Rgba(236, 204, 108, 245), 1.8F * s);
        canvas.FillCircle(cx, cy - radius, 2.2F * s, Rgba(248, 224, 128, 255));
    }
    if (player.Known) {
        DrawMinimapEdgePins(canvas, view, source, cx, cy, radius, s);
    }
    if (lens.Shown && !live) {
        const float arm = lensRadius * 0.42F;
        canvas.FillCircle(lensX, lensY, lensRadius, Rgba(20, 34, 28, 255));
        FillStroke(canvas, lensX - arm, lensY - arm, lensX + arm, lensY + arm, 6.4F * s, Rgba(255, 255, 255, 255));
        FillStroke(canvas, lensX - arm, lensY + arm, lensX + arm, lensY - arm, 6.4F * s, Rgba(255, 255, 255, 255));
        FillStroke(canvas, lensX - arm, lensY - arm, lensX + arm, lensY + arm, 3.4F * s, Rgba(226, 44, 36, 255));
        FillStroke(canvas, lensX - arm, lensY + arm, lensX + arm, lensY - arm, 3.4F * s, Rgba(226, 44, 36, 255));
    }
    if (lens.Shown) {
        // The lens's own rim comes in as it leaves the X's place for the rim.
        canvas.StrokeCircle(lensX, lensY, lensRadius + 1.0F * s, Fade(Rgba(4, 10, 7, 200), lens.Edge), 3.0F * s);
        canvas.StrokeCircle(lensX, lensY, lensRadius, Fade(Rgba(230, 198, 106, 245), lens.Edge), 2.0F * s);
    }
}

// The minimap after it has been away: it grows into its place, bright from
// the first frame.
inline void DrawMinimap(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMenuShared& shared,
                        double seconds = 0.0) {
    const float rise =
        static_cast<float>(std::clamp((seconds - shared.Menu.MinimapUpAt) / kAlbwMinimapFadeSeconds, 0.0, 1.0));
    if (rise >= 1.0F) {
        DrawMinimapWhole(canvas, shared, true);
        return;
    }
    const float eased = 1.0F - (1.0F - rise) * (1.0F - rise);
    const StarboardCtr::TitleOverlayRect square =
        AlbwComputeMenuLayout(canvas.Width(), canvas.Height(), shared.Snapshot.World).Minimap;
    const float scale = 0.55F + 0.45F * eased;
    FlightCanvas small(canvas, scale, (square.X + 0.5F * square.W) * (1.0F - scale),
                       (square.Y + 0.5F * square.H) * (1.0F - scale), eased, true);
    DrawMinimapWhole(small, shared, false);
}

// The menu on its way out of the corner minimap (`amount` 0) to its place
// (1), or back: the whole menu grows around the map as it flies.
inline void DrawMenuFlight(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMenuShared& shared, double seconds,
                           float amount) {
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    const float width = canvas.Width();
    const float height = canvas.Height();
    const AlbwMenuLayout layout = AlbwComputeMenuLayout(width, height, snapshot.World);
    const float e = amount * amount * (3.0F - 2.0F * amount);
    const AlbwMapPoint player = AlbwPlayerOnMap(shared.Menu, snapshot);
    const AlbwMinimapSource from = AlbwMinimapSourceAround(AlbwMapPlacementFor(snapshot.World), player.Known,
                                                           player.X, player.Y, 42.0F, shared.Menu.MapView);
    const auto mix = [e](float a, float b) noexcept { return a + (b - a) * e; };
    const float scale = mix(layout.Minimap.W, layout.MapRect.W) / layout.MapRect.W;
    const float offsetX = mix(layout.Minimap.X, layout.MapRect.X) - layout.MapRect.X * scale;
    const float offsetY = mix(layout.Minimap.Y, layout.MapRect.Y) - layout.MapRect.Y * scale;
    AlbwMapCrop crop;
    crop.Left = mix(from.Left, layout.MapCrop.Left);
    crop.Top = mix(from.Top, layout.MapCrop.Top);
    crop.Right = mix(from.Right, layout.MapCrop.Right);
    crop.Bottom = mix(from.Bottom, layout.MapCrop.Bottom);
    // In the corner the map is the round minimap; the menu comes in around
    // it once it has left.
    FlightCanvas flight(canvas, scale, offsetX, offsetY, std::clamp((e - 0.08F) / 0.6F, 0.0F, 1.0F), e < 0.04F);
    DrawMenu(flight, shared, seconds, &crop, 4.0F);
    // The minimap's rim stays in the corner, fading: where the map came
    // from, and where it goes back to.
    const float s = height / 720.0F;
    const float radius = layout.Minimap.W * 0.5F;
    const float cx = layout.Minimap.X + radius;
    const float cy = layout.Minimap.Y + radius;
    const float rim = (1.0F - e) * (1.0F - e);
    canvas.StrokeCircle(cx, cy, radius + 2.0F * s, Fade(Rgba(4, 10, 7, 155), rim), 6.0F * s);
    canvas.StrokeCircle(cx, cy, radius, Fade(Rgba(230, 198, 106, 240), rim), 3.0F * s);
}

} // namespace detail

[[nodiscard]] inline StarboardCtr::TitleNativeOverlayProvider MakeAlbwNativeOverlayProvider() noexcept {
    StarboardCtr::TitleNativeOverlayProvider provider{};
    provider.HandleInput = [](const StarboardCtr::TitleOverlayInput& input) noexcept
        -> StarboardCtr::TitleOverlayInputResult {
        AlbwMenuShared& shared = detail::MenuShared();
        // A game that stopped producing frames while the menu is closed
        // (loading, a restored state) has nothing current to show.
        if (shared.Serial == shared.Menu.LastSerial) {
            if (!shared.Menu.Open && ++shared.Menu.StalledFrames > 90U) {
                shared.Snapshot.PlayerValid = false;
            }
        } else {
            shared.Menu.StalledFrames = 0U;
            shared.Menu.LastSerial = shared.Serial;
        }
        return AlbwMenuHandleInput(shared, input);
    };
    provider.Visible = []() noexcept -> bool { return AlbwOverlayVisible(detail::MenuShared()); };
    provider.LowerPicture = []() noexcept { return AlbwLowerPictureMode(detail::MenuShared()); };
    provider.Draw = [](StarboardCtr::TitleOverlayCanvas& canvas, double seconds) noexcept {
        AlbwMenuShared& shared = detail::MenuShared();
        if (canvas.Height() > 0.0F) {
            // A finger is placed on the menu by the shape it was drawn in.
            shared.Menu.CanvasAspect = canvas.Width() / canvas.Height();
        }
        const AlbwMenuState& menu = shared.Menu;
        // The minimap comes up gently after it has been away, but not from
        // behind the menu.
        const bool minimapUp = AlbwMinimapUp(shared);
        const bool shown = minimapUp || menu.Open || menu.CloseToMinimap;
        if (shown && !menu.MinimapWasUp) {
            shared.Menu.MinimapUpAt = seconds;
        }
        shared.Menu.MinimapWasUp = shown;
        // The Map tab flies out of the corner minimap and back into it.
        double flight = menu.Open ? 1.0 : 0.0;
        if (menu.Open && menu.Tab == AlbwMenuTab::Map && menu.OpenFromMinimap) {
            flight = std::clamp((seconds - menu.OpenedAt) / kAlbwMapOpenSeconds, 0.0, 1.0);
        } else if (!menu.Open && menu.CloseToMinimap) {
            flight = 1.0 - (seconds - menu.ClosedAt) / kAlbwMapCloseSeconds;
        }
        if (menu.Open && flight >= 1.0) {
            detail::DrawMenu(canvas, shared, seconds);
        } else if (menu.Open || (flight > 0.0 && flight < 1.0)) {
            detail::DrawMenuFlight(canvas, shared, seconds, static_cast<float>(std::clamp(flight, 0.0, 1.0)));
        } else if (minimapUp) {
            detail::DrawMinimap(canvas, shared, seconds);
        }
    };
    return provider;
}

} // namespace StarboardTitle

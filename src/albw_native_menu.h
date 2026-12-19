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
    uint16_t Left = kAlbwMapPageLeft;
    uint16_t Top = kAlbwMapPageTop;
    uint16_t Right = kAlbwMapPageRight;
    uint16_t Bottom = kAlbwMapPageBottom;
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

[[nodiscard]] constexpr AlbwMapCrop AlbwMapTabCropFor(int8_t world) noexcept {
    // A house (scene group 2) keeps the overworld map on its lower screen.
    if (!AlbwIsDungeon(world)) {
        return {kAlbwMapPageLeft, kAlbwMapPageTop, kAlbwMapPageRight, kAlbwMapPageBottom};
    }
    return {kAlbwDungeonMapPageLeft, kAlbwDungeonMapPageTop,
            kAlbwDungeonMapPageRight, kAlbwDungeonMapPageBottom};
}

// The source square of the minimap: `half` lower-screen pixels around the
// player where the placement can tell, kept inside the map picture.
struct AlbwMinimapSource {
    uint16_t Left = 0U;
    uint16_t Top = 0U;
    uint16_t Right = 0U;
    uint16_t Bottom = 0U;
};

[[nodiscard]] inline AlbwMinimapSource AlbwMinimapSourceFor(const AlbwMapPlacement& map, float worldX,
                                                            float worldZ, float half) noexcept {
    const float mapWidth = static_cast<float>(map.Right - map.Left);
    const float mapHeight = static_cast<float>(map.Bottom - map.Top);
    const float side = std::min({half * 2.0F, mapWidth, mapHeight});
    float centreX = static_cast<float>(map.Left) + mapWidth * 0.5F;
    float centreY = static_cast<float>(map.Top) + mapHeight * 0.5F;
    float size = std::min(mapWidth, mapHeight);
    if (map.Scale > 0.0F && std::isfinite(worldX) && std::isfinite(worldZ)) {
        centreX = map.OriginX + worldX * map.Scale;
        centreY = map.OriginY + worldZ * map.Scale;
        size = side;
    }
    const float left = std::clamp(centreX - size * 0.5F, static_cast<float>(map.Left),
                                  static_cast<float>(map.Right) - size);
    const float top = std::clamp(centreY - size * 0.5F, static_cast<float>(map.Top),
                                 static_cast<float>(map.Bottom) - size);
    AlbwMinimapSource out;
    out.Left = static_cast<uint16_t>(std::lround(left));
    out.Top = static_cast<uint16_t>(std::lround(top));
    out.Right = static_cast<uint16_t>(std::min<long>(std::lround(left + size), map.Right));
    out.Bottom = static_cast<uint16_t>(std::min<long>(std::lround(top + size), map.Bottom));
    return out;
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

enum class AlbwMenuTab : uint8_t {
    Items = 0,
    Gear = 1,
    Map = 2,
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
    // The player opened the game's own lower screen from the Map tab (its
    // touch-only buttons: map pins, zoom, the bell). TouchScreenSeen once the
    // host shows it.
    bool TouchScreen = false;
    bool TouchScreenSeen = false;
    double TouchScreenAt = 0.0;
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

    StarboardCtr::TitleOverlayInputResult result{};
    const bool canOpen = snapshot.InGameplay() && !input.DialogVisible && !input.LowerScreenShown &&
                         input.LowerHudPresent;
    if ((input.Held & B::Plus) == 0U) {
        menu.PlusHeldSinceOpen = false;
        menu.PlusPassThrough = false;
    }
    if (menu.TouchScreen) {
        if (input.LowerScreenShown) {
            menu.TouchScreenSeen = true;
        } else if (menu.TouchScreenSeen || input.Seconds - menu.TouchScreenAt > 1.0) {
            menu.TouchScreen = false;
        }
    }
    if (!menu.Open && menu.TouchScreen && menu.TouchScreenSeen) {
        // The lower screen is up at the player's request: the game runs and
        // gets every button except B, + and -, which put the screen away.
        constexpr uint32_t kCloseButtons = B::B | B::Plus | B::Minus;
        result.SwallowButtons = kCloseButtons;
        if (!input.Blocked && (input.Pressed & kCloseButtons) != 0U) {
            result.ToggleLowerScreen = true;
        }
        return result;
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
            result.HoldsGuest = true;
            result.SwallowButtons = kAllButtons;
        }
        return result;
    }

    result.HoldsGuest = true;
    result.SwallowButtons = kAllButtons;
    if (input.Blocked) {
        return result;
    }
    if (menu.PlusHeldSinceOpen && input.Seconds - menu.OpenedAt >= kAlbwPauseHoldSeconds) {
        // + held on: close and let the game see the held button, which opens
        // its own pause screen (return to title).
        menu.Open = false;
        menu.PlusHeldSinceOpen = false;
        menu.PlusPassThrough = true;
        result.HoldsGuest = false;
        result.SwallowButtons = kAllButtons & ~B::Plus;
        result.ReleaseButtons = B::Plus;
        return result;
    }
    if ((input.Pressed & B::Plus) != 0U) {
        // + again: the menu's last page is the game's own pause screen
        // (Continue / Quit). The menu closes and the game gets this press.
        menu.Open = false;
        menu.PlusHeldSinceOpen = false;
        menu.PlusPassThrough = true;
        result.HoldsGuest = false;
        result.SwallowButtons = kAllButtons & ~B::Plus;
        result.ReleaseButtons = B::Plus;
        return result;
    }
    if ((input.Pressed & (B::B | B::Minus)) != 0U) {
        menu.Open = false;
        // The guest stays held for this frame; the press is latched away.
        return result;
    }
    const bool left = (input.Pressed & (B::L | B::ZL)) != 0U;
    const bool right = (input.Pressed & (B::R | B::ZR)) != 0U;
    if (left != right) {
        const int tab = (static_cast<int>(menu.Tab) + (right ? 1 : 2)) % 3;
        menu.Tab = static_cast<AlbwMenuTab>(tab);
        menu.ChangedAt = input.Seconds;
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
        if ((input.Pressed & B::X) != 0U) {
            // The same switch as Settings -> Display -> Minimap: the runtime
            // stores it and the settings row follows.
            menu.MinimapEnabled = !menu.MinimapEnabled;
            menu.ChangedAt = input.Seconds;
            result.SettingKey = "minimap";
            result.SettingValue = menu.MinimapEnabled ? 1 : 0;
        }
        if ((input.Pressed & B::A) != 0U) {
            // The game's own lower screen, for what only it can do. The
            // player points and presses there; nothing is pressed for them.
            menu.Open = false;
            menu.TouchScreen = true;
            menu.TouchScreenSeen = false;
            menu.TouchScreenAt = input.Seconds;
            result.ToggleLowerScreen = true;
        }
    }
    return result;
}

[[nodiscard]] inline bool AlbwTouchScreenHintVisible(const AlbwMenuShared& shared) noexcept {
    return !shared.Menu.Open && shared.Menu.TouchScreen && shared.Menu.TouchScreenSeen &&
           shared.Menu.LowerScreenShown;
}

[[nodiscard]] inline bool AlbwOverlayVisible(const AlbwMenuShared& shared) noexcept {
    if (shared.Menu.Open || AlbwTouchScreenHintVisible(shared)) {
        return true;
    }
    return shared.Menu.MinimapEnabled && !shared.Menu.HideHud && shared.Snapshot.InGameplay() &&
           !shared.Menu.DialogVisible &&
           !shared.Menu.LowerScreenShown && shared.Menu.LowerHudPresent;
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

struct AlbwMapTabLayout {
    AlbwMapCrop Crop{};
    StarboardCtr::TitleOverlayRect MapRect{};
};

[[nodiscard]] inline AlbwMapTabLayout ComputeMapTabLayout(int8_t world,
                                                          const StarboardCtr::TitleOverlayRect& body,
                                                          float s) noexcept {
    (void)s;
    AlbwMapTabLayout layout;
    layout.Crop = AlbwMapTabCropFor(world);
    const float sourceWidth = static_cast<float>(layout.Crop.Right - layout.Crop.Left);
    const float sourceHeight = static_cast<float>(layout.Crop.Bottom - layout.Crop.Top);
    const float mapH = body.H;
    const float mapW = std::min(body.W, std::round(mapH * sourceWidth / sourceHeight));
    const float originX = std::round(body.X + (body.W - mapW) * 0.5F);
    layout.MapRect = {originX, std::round(body.Y), mapW, std::round(mapH)};
    return layout;
}

inline void DrawMapTab(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                       const AlbwMapTabLayout& layout, float s) {
    StarboardCtr::TitleOverlayScreenRegion region;
    region.Target = layout.MapRect;
    region.SourceLeft = layout.Crop.Left;
    region.SourceTop = layout.Crop.Top;
    region.SourceRight = layout.Crop.Right;
    region.SourceBottom = layout.Crop.Bottom;
    canvas.ScreenRegion(region);
    // The map's own orange paper edge.
    canvas.StrokeRect({layout.MapRect.X - 3.0F * s, layout.MapRect.Y - 3.0F * s, layout.MapRect.W + 6.0F * s,
                       layout.MapRect.H + 6.0F * s},
                      palette.MapEdge, 0.0F, 6.0F * s);
    canvas.StrokeRect({layout.MapRect.X - 6.0F * s, layout.MapRect.Y - 6.0F * s, layout.MapRect.W + 12.0F * s,
                       layout.MapRect.H + 12.0F * s},
                      palette.PanelShade, 0.0F, 1.5F * s);
}

inline void DrawMenu(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMenuShared& shared, double seconds) {
    using StarboardCtr::TitleOverlayFont;
    namespace B = StarboardCtr::TitleOverlayButton;
    const MenuPalette palette{};
    const AlbwMenuState& menu = shared.Menu;
    const float width = canvas.Width();
    const float height = canvas.Height();
    const float s = height / 720.0F;
    EnsureIconAtlas();

    const float panelWidth = std::min(width - 80.0F * s, 960.0F * s);
    const float panelHeight = 566.0F * s;
    const StarboardCtr::TitleOverlayRect panel{std::round((width - panelWidth) * 0.5F),
                                               std::round((height - panelHeight) * 0.5F - 26.0F * s), panelWidth,
                                               panelHeight};
    const float tabsHeight = 62.0F * s;
    const float barHeight = 46.0F * s;
    const float pad = 22.0F * s;
    const StarboardCtr::TitleOverlayRect body{panel.X + pad, panel.Y + tabsHeight, panel.W - pad * 2.0F,
                                              panel.H - tabsHeight - barHeight - pad - 10.0F * s};
    const StarboardCtr::TitleOverlayRect bar{body.X, body.Y + body.H + 10.0F * s, body.W, barHeight};

    const AlbwMapTabLayout mapLayout = ComputeMapTabLayout(shared.Snapshot.World, body, s);
    // The Map tab shows the game's own picture, which is presented under
    // everything drawn here: paint around it, never over it.
    if (menu.Tab == AlbwMenuTab::Map) {
        const float mapX = mapLayout.MapRect.X;
        const float mapY = mapLayout.MapRect.Y;
        const float mapRight = mapX + mapLayout.MapRect.W;
        const float mapBottom = mapY + mapLayout.MapRect.H;
        canvas.FillRect({0.0F, 0.0F, width, mapY}, palette.Dim);
        canvas.FillRect({0.0F, mapBottom, width, height - mapBottom}, palette.Dim);
        canvas.FillRect({0.0F, mapY, mapX, mapLayout.MapRect.H}, palette.Dim);
        canvas.FillRect({mapRight, mapY, width - mapRight, mapLayout.MapRect.H}, palette.Dim);
        // The bands above and below carry the panel's rounded corners.
        namespace Corner = StarboardCtr::TitleOverlayCorner;
        canvas.FillRectCorners({panel.X, panel.Y, panel.W, mapY - panel.Y}, palette.Panel, 20.0F * s, Corner::Top);
        canvas.FillRectCorners({panel.X, mapBottom, panel.W, panel.Y + panel.H - mapBottom}, palette.Panel,
                               20.0F * s, Corner::Bottom);
        canvas.FillRect({panel.X, mapY, mapX - panel.X, mapLayout.MapRect.H}, palette.Panel);
        canvas.FillRect({mapRight, mapY, panel.X + panel.W - mapRight, mapLayout.MapRect.H}, palette.Panel);
    } else {
        canvas.FillRect({0.0F, 0.0F, width, height}, palette.Dim);
        canvas.FillRect(panel, palette.Panel, 20.0F * s);
    }
    canvas.StrokeRect(panel, palette.PanelEdge, 20.0F * s, 3.0F * s);
    canvas.StrokeRect({panel.X + 6.0F * s, panel.Y + 6.0F * s, panel.W - 12.0F * s, panel.H - 12.0F * s},
                      palette.PanelShade, 15.0F * s, 1.5F * s);

    // Tabs: the game's page names on pills, the open one in gold.
    constexpr std::array<std::string_view, 3> kTabs{"Items", "Gear", "Map"};
    const float pillWidth = 150.0F * s;
    const float pillHeight = 36.0F * s;
    const float pillGap = 12.0F * s;
    const float tabsWidth = pillWidth * 3.0F + pillGap * 2.0F;
    const float tabsX = panel.X + (panel.W - tabsWidth) * 0.5F;
    const float tabY = panel.Y + 14.0F * s;
    for (size_t i = 0U; i < kTabs.size(); ++i) {
        const bool active = static_cast<size_t>(menu.Tab) == i;
        const float x = tabsX + (pillWidth + pillGap) * static_cast<float>(i);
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
        DrawMapTab(canvas, palette, mapLayout, s);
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
    if (menu.Tab == AlbwMenuTab::Map) {
        // The round minimap's switch (the same one as in the settings).
        constexpr std::string_view kMinimap = "Minimap";
        const float x = bar.X + 26.0F * s;
        canvas.ButtonGlyph(B::X, x, barCy, 26.0F * s);
        canvas.Text(TitleOverlayFont::Text, 20.0F * s, x + 22.0F * s, barCy - 12.0F * s, palette.BarText, kMinimap);
        const float dotX = x + 22.0F * s + canvas.MeasureText(TitleOverlayFont::Text, 20.0F * s, kMinimap).W +
                           16.0F * s;
        if (menu.MinimapEnabled) {
            canvas.FillCircle(dotX, barCy, 6.0F * s, palette.BarText);
        } else {
            canvas.StrokeCircle(dotX, barCy, 6.0F * s, palette.BarText, 2.0F * s);
        }
        // The game's own map page (its zoom and pins), pointed at with the stick.
        constexpr std::string_view kZoom = "Zoom / Pins";
        const float zoomW = canvas.MeasureText(TitleOverlayFont::Text, 20.0F * s, kZoom).W;
        const float zoomX = bar.X + bar.W - 20.0F * s - zoomW;
        canvas.Text(TitleOverlayFont::Text, 20.0F * s, zoomX, barCy - 12.0F * s, palette.BarText, kZoom);
        canvas.ButtonGlyph(B::A, zoomX - 22.0F * s, barCy, 26.0F * s);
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

// The circular minimap, bottom-left (BOTW/TOTK style): a square of the game's
// own map picture around the player, shown through a circle, with a gold bezel
// and north compass pip drawn over its edge.
// The hint under the game's lower screen while the player has it open.
inline void DrawTouchScreenHint(StarboardCtr::TitleOverlayCanvas& canvas) {
    using StarboardCtr::TitleOverlayFont;
    namespace B = StarboardCtr::TitleOverlayButton;
    const MenuPalette palette{};
    const float width = canvas.Width();
    const float height = canvas.Height();
    const float s = height / 720.0F;
    const float size = 18.0F * s;
    const std::string_view point = "Right Stick: Point";
    const std::string_view touch = "Touch";
    const std::string_view close = "Close";
    const float glyph = 28.0F * s;
    const float gap = 26.0F * s;
    const float wPoint = canvas.MeasureText(TitleOverlayFont::Text, size, point).W;
    const float wTouch = canvas.MeasureText(TitleOverlayFont::Text, size, touch).W;
    const float wClose = canvas.MeasureText(TitleOverlayFont::Text, size, close).W;
    const float inner = wPoint + gap + glyph + 6.0F * s + wTouch + gap + glyph + 6.0F * s + wClose;
    const float barW = inner + 44.0F * s;
    const float barH = 44.0F * s;
    const float barX = std::round((width - barW) * 0.5F);
    const float barY = std::round(height - barH - height * 0.035F);
    canvas.FillRect({barX, barY, barW, barH}, Fade(palette.Panel, 0.92F), barH * 0.5F);
    canvas.StrokeRect({barX, barY, barW, barH}, Fade(palette.PanelEdge, 0.7F), barH * 0.5F, 1.5F * s);
    const float cy = barY + barH * 0.5F;
    const float ty = cy - 11.0F * s;
    float x = barX + 22.0F * s;
    canvas.Text(TitleOverlayFont::Text, size, x, ty, palette.Text, point);
    x += wPoint + gap;
    canvas.ButtonGlyph(B::A, x + glyph * 0.5F, cy, glyph);
    x += glyph + 6.0F * s;
    canvas.Text(TitleOverlayFont::Text, size, x, ty, palette.Text, touch);
    x += wTouch + gap;
    canvas.ButtonGlyph(B::B, x + glyph * 0.5F, cy, glyph);
    x += glyph + 6.0F * s;
    canvas.Text(TitleOverlayFont::Text, size, x, ty, palette.Text, close);
}

inline void DrawMinimap(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMenuShared& shared) {
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    const float width = canvas.Width();
    const float height = canvas.Height();
    const float s = height / 720.0F;
    const float diameter = std::round(176.0F * s);
    const float margin = std::round(height * 0.0375F);
    const float x = std::round(width * 0.0375F);
    const float y = height - margin - diameter;
    const AlbwMinimapSource source =
        AlbwMinimapSourceFor(AlbwMapPlacementFor(snapshot.World), snapshot.PosX, snapshot.PosZ, 42.0F);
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
    canvas.StrokeCircle(cx, cy, radius + 2.0F * s, Rgba(4, 10, 7, 155), 6.0F * s);
    canvas.StrokeCircle(cx, cy, radius, Rgba(230, 198, 106, 240), 3.0F * s);
    canvas.StrokeCircle(cx, cy, radius - 2.0F * s, Rgba(248, 244, 224, 110), 1.0F * s);
    // Subtle gold north pip at the top of the compass ring.
    canvas.FillCircle(cx, cy - radius, 5.5F * s, Rgba(18, 42, 29, 245));
    canvas.StrokeCircle(cx, cy - radius, 5.5F * s, Rgba(236, 204, 108, 245), 1.8F * s);
    canvas.FillCircle(cx, cy - radius, 2.2F * s, Rgba(248, 224, 128, 255));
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
    provider.Draw = [](StarboardCtr::TitleOverlayCanvas& canvas, double seconds) noexcept {
        const AlbwMenuShared& shared = detail::MenuShared();
        if (shared.Menu.Open) {
            detail::DrawMenu(canvas, shared, seconds);
        } else if (AlbwTouchScreenHintVisible(shared)) {
            detail::DrawTouchScreenHint(canvas);
        } else if (AlbwOverlayVisible(shared)) {
            detail::DrawMinimap(canvas, shared);
        }
    };
    return provider;
}

} // namespace StarboardTitle

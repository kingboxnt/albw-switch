#pragma once

// A Link Between Worlds inventory IDs, Items/Gear catalog specs, guest snapshot
// contract, and Collect grid anchor geometry.

#include "albw_msbt.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace StarboardTitle {

// Inventory table indices (PlayerData item stock, one u32 each).
namespace AlbwInv {
inline constexpr uint8_t kSword = 0U;
inline constexpr uint8_t kShield = 1U;
inline constexpr uint8_t kBombs = 2U;
inline constexpr uint8_t kBoomerang = 3U;
inline constexpr uint8_t kBow = 4U;
inline constexpr uint8_t kBowOfLight = 5U;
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
inline constexpr uint8_t kCharm = 27U;
inline constexpr uint8_t kFlippers = 28U;
inline constexpr uint8_t kSmoothGem = 29U;
inline constexpr uint8_t kGlove = 30U;
inline constexpr uint8_t kTunic = 31U;
inline constexpr uint8_t kBoots = 32U;
inline constexpr uint8_t kBeeBadge = 33U;
inline constexpr uint8_t kStaminaScroll = 38U;
inline constexpr uint8_t kPouch = 39U;
inline constexpr uint8_t kOreFirst = 40U;
inline constexpr uint8_t kOreLast = 43U;
inline constexpr uint8_t kGreatSpin = 44U;
inline constexpr size_t kCount = 45U;
inline constexpr uint8_t kNone = 0xFFU;

// Items 2..22 (including Bow of Light in the final battle) can be assigned to
// Y / X; Shield (1) and Irene's Bell (15) have dedicated actions.
[[nodiscard]] constexpr bool Assignable(uint8_t item) noexcept {
    return item >= kBombs && item <= kBottleLast && item != kBell;
}
} // namespace AlbwInv

inline constexpr size_t kAlbwMaxObjectives = 8U;

// Pure aggregate (no default member initializers) so snapshots stay trivial
// for DoubleBufferedSnapshotChannel's raw memcpy serialization.
struct AlbwGuestObjective {
    float WorldX;
    float WorldZ;
};

[[nodiscard]] constexpr AlbwGuestObjective MakeDefaultAlbwGuestObjective() noexcept {
    return {0.0F, 0.0F};
}

// What the game thread last read (AlbwRuntimeHooks::Update).
// Pure aggregate / trivial type: default member initializers would make the
// implicitly-declared default constructor non-trivial and trigger
// -Wclass-memaccess in DoubleBufferedSnapshotChannel. Use
// MakeDefaultAlbwGuestSnapshot() when initialized defaults are needed.
struct AlbwGuestSnapshot {
    bool PlayerValid;
    bool EventActive;
    bool PinMenuOpen;
    bool PinMenuActive;
    uint8_t PinMenuColor;
    bool WarpActive;
    bool WarpConfirmActive;
    bool WarpTopUiActive;
    bool CanFastTravel;
    uint8_t WarpMapState;
    uint8_t WarpUnlockedCount;
    int16_t WarpSelectedVane;
    bool WarpFocusValid;
    float WarpFocusX;
    float WarpFocusY;
    std::array<char, 96> WarpDestinationName;
    uint8_t WarpDestinationNameLen;
    bool QuitCautionActive;
    bool PauseMenuActive;
    bool PauseMenuClosing;
    bool KinstaTutorialActive;
    bool KinstaMapActive;
    bool KinstaMapOpen;
    bool ItemTutorialActive;
    uint8_t MainSystemStep;
    bool CutsceneSkipActive;
    bool CutsceneSkipWaiting;
    bool MapSwitchAvailable;
    bool MapSwitchPeeking;
    bool MapPaneValid;
    uint8_t MapZoomState;
    float MapPanePosX;
    float MapPanePosY;
    float MapPaneScaleX;
    float MapPaneScaleY;
    bool DungeonPlayerValid;
    float DungeonPlayerX;
    float DungeonPlayerY;
    bool GuestObjectivesValid;
    std::array<AlbwGuestObjective, kAlbwMaxObjectives> GuestObjectives;
    uint8_t GuestObjectiveCount;
    std::array<uint8_t, AlbwInv::kCount> Inventory;
    uint8_t SlotY;
    uint8_t SlotX;
    uint16_t Rupees;
    uint8_t SmallKeys;
    bool HasBossKey;
    uint8_t Hp;
    uint8_t MaxHp;
    int8_t World;
    int32_t Area;
    float PosX;
    float PosY;
    float PosZ;
    // Five bottle contents (0 = empty) and collection counters.
    std::array<uint8_t, 5> Bottles;
    uint8_t HeartPieces;
    uint8_t Maiamais;
    uint8_t MaiamaisHeld;
    uint8_t MonsterTails;
    uint8_t MonsterGuts;
    uint8_t MonsterHorns;
    // EventFlagMgr flags verified across EUR / USA / JPN:
    //   SageMask bits: 0=Gulley, 1=Oren, 2=Rosso, 3=Impa, 4=Irene, 5=Osfala, 6=Seres
    //   MonsterSeenMask bits: 0=Tail, 1=Horn, 2=Guts
    uint8_t SageMask;
    uint8_t MonsterSeenMask;
    bool BraceletActive;
    bool MotherMaiamaiMet;
    bool MasterOreSeen;
    uint8_t Region;

    [[nodiscard]] constexpr bool Owns(uint8_t item) const noexcept {
        return item < Inventory.size() && Inventory[item] != 0U;
    }
    [[nodiscard]] constexpr bool XUnlocked() const noexcept { return Owns(AlbwInv::kPouch); }
    [[nodiscard]] constexpr bool YUnlocked() const noexcept {
        if (SlotY != AlbwInv::kNone || XUnlocked()) {
            return true;
        }
        for (uint8_t item = 1U; item < Inventory.size(); ++item) {
            if (AlbwInv::Assignable(item) && Inventory[item] != 0U) {
                return true;
            }
        }
        return false;
    }
    [[nodiscard]] constexpr bool HasGreatSpin() const noexcept {
        return Inventory[AlbwInv::kGreatSpin] >= 3U;
    }
    [[nodiscard]] constexpr bool InGameplay() const noexcept {
        return PlayerValid && !EventActive && (MaxHp == 0U || Hp > 0U);
    }
    [[nodiscard]] std::string_view WarpDestinationText() const noexcept {
        return {WarpDestinationName.data(), WarpDestinationNameLen};
    }
};

// Remaining Master Ore held (total found across inv[40..43] minus ores forged
// into Master Sword Lv2 [2 ores] or Lv3 [4 ores], matching 0x463738).
[[nodiscard]] constexpr uint8_t AlbwMasterOreHeld(const AlbwGuestSnapshot& snapshot) noexcept {
    int total = 0;
    for (uint8_t ore = AlbwInv::kOreFirst; ore <= AlbwInv::kOreLast; ++ore) {
        if (snapshot.Inventory[ore] != 0U) {
            ++total;
        }
    }
    const uint8_t sword = snapshot.Inventory[AlbwInv::kSword];
    const int spent = (sword >= 5U) ? 4 : (sword == 4U ? 2 : 0);
    return static_cast<uint8_t>(std::max(0, total - spent));
}

// Y / X as the menu wants them; applied by the game thread.
struct AlbwSlotRequest {
    bool Pending = false;
    uint8_t Y = AlbwInv::kNone;
    uint8_t X = AlbwInv::kNone;
    uint32_t Attempts = 0U;
    bool Submitted = false;
    uint64_t Seq = 0U;
};
// Restores the exact default values previously carried by the removed default
// member initializers (used at initialization and channel reset sites).
[[nodiscard]] constexpr AlbwGuestSnapshot MakeDefaultAlbwGuestSnapshot() noexcept {
    return {
        .PlayerValid = false,
        .EventActive = false,
        .PinMenuOpen = false,
        .PinMenuActive = false,
        .PinMenuColor = 1U,
        .WarpActive = false,
        .WarpConfirmActive = false,
        .WarpTopUiActive = false,
        .CanFastTravel = true,
        .WarpMapState = 0U,
        .WarpUnlockedCount = 0U,
        .WarpSelectedVane = -1,
        .WarpFocusValid = false,
        .WarpFocusX = 0.0F,
        .WarpFocusY = 0.0F,
        .WarpDestinationName = {},
        .WarpDestinationNameLen = 0U,
        .QuitCautionActive = false,
        .PauseMenuActive = false,
        .PauseMenuClosing = false,
        .KinstaTutorialActive = false,
        .KinstaMapActive = false,
        .KinstaMapOpen = false,
        .ItemTutorialActive = false,
        .MainSystemStep = 0U,
        .CutsceneSkipActive = false,
        .CutsceneSkipWaiting = false,
        .MapSwitchAvailable = false,
        .MapSwitchPeeking = false,
        .MapPaneValid = false,
        .MapZoomState = 0xFFU,
        .MapPanePosX = 0.0F,
        .MapPanePosY = 0.0F,
        .MapPaneScaleX = 0.0F,
        .MapPaneScaleY = 0.0F,
        .DungeonPlayerValid = false,
        .DungeonPlayerX = 0.0F,
        .DungeonPlayerY = 0.0F,
        .GuestObjectivesValid = false,
        .GuestObjectives = {},
        .GuestObjectiveCount = 0U,
        .Inventory = {},
        .SlotY = AlbwInv::kNone,
        .SlotX = AlbwInv::kNone,
        .Rupees = 0U,
        .SmallKeys = 0U,
        .HasBossKey = false,
        .Hp = 0U,
        .MaxHp = 0U,
        .World = -1,
        .Area = -1,
        .PosX = 0.0F,
        .PosY = 0.0F,
        .PosZ = 0.0F,
        .Bottles = {},
        .HeartPieces = 0U,
        .Maiamais = 0U,
        .MaiamaisHeld = 0U,
        .MonsterTails = 0U,
        .MonsterGuts = 0U,
        .MonsterHorns = 0U,
        // EventFlagMgr flags verified across EUR / USA / JPN:
        //   SageMask bits: 0=Gulley, 1=Oren, 2=Rosso, 3=Impa, 4=Irene, 5=Osfala, 6=Seres
        //   MonsterSeenMask bits: 0=Tail, 1=Horn, 2=Guts
        .SageMask = 0U,
        .MonsterSeenMask = 0U,
        .BraceletActive = false,
        .MotherMaiamaiMet = false,
        .MasterOreSeen = false,
        .Region = 0U,
    };
}
static_assert(std::is_trivial_v<AlbwGuestSnapshot>,
              "AlbwGuestSnapshot must be trivial for DoubleBufferedSnapshotChannel memcpy");
static_assert(std::is_trivially_copyable_v<AlbwGuestSnapshot>,
              "AlbwGuestSnapshot must be trivially copyable for DoubleBufferedSnapshotChannel");
static_assert(std::is_trivially_copyable_v<AlbwSlotRequest>,
              "AlbwSlotRequest must be trivially copyable for SpscRingQueue");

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
    std::string_view MsbtKey{};
    bool HasRental = false;
    bool HasLv2 = false;
};

inline constexpr int kAlbwMenuColumns = 5;
inline constexpr int kAlbwMenuRows = 4;
inline constexpr int kAlbwMenuCells = kAlbwMenuColumns * kAlbwMenuRows;

// The 5x4 item grid, matching Gm_MainSystemItemB.bflyt (including Bow of Light).
inline constexpr std::array<AlbwMenuItemSpec, kAlbwMenuCells> kAlbwMenuItems{{
    {AlbwInv::kBow, "Bow", "Nice Bow",
     "II_BowA32_00", "II_BowR32_00", "II_Yumi32_02", "bow", true, true},
    {AlbwInv::kBoomerang, "Boomerang", "Nice Boomerang",
     "II_BoomerangA32_00", "II_BoomerangR32_00", "II_Bumeran32_01", "boomerang", true, true},
    {AlbwInv::kHookshot, "Hookshot", "Nice Hookshot",
     "II_HookshotA32_00", "II_HookshotR32_00", "II_HookShot32_01", "hookshot", true, true},
    {AlbwInv::kBombs, "Bombs", "Nice Bombs",
     "II_BombS32_00", "II_BombR32_00", "II_Bakudan32_01", "bomb", true, true},
    {AlbwInv::kHammer, "Hammer", "Nice Hammer",
     "II_HammerA32_00", "II_HammerR32_00", "II_Hanma32_01", "hammer", true, true},
    {AlbwInv::kFireRod, "Fire Rod", "Nice Fire Rod",
     "II_FireRod32_00", "II_FireRod32_r", "II_FireRod32_01", "firerod", true, true},
    {AlbwInv::kIceRod, "Ice Rod", "Nice Ice Rod",
     "II_IceRod32_00", "II_IceRod32_r", "II_IceRod32_01", "icerod", true, true},
    {AlbwInv::kTornadoRod, "Tornado Rod", "Nice Tornado Rod",
     "II_TornadoA32_00", "II_TornadoR32_00", "II_TornadRod32_01", "tornaderod", true, true},
    {AlbwInv::kSandRod, "Sand Rod", "Nice Sand Rod",
     "II_RodSandA32_00", "II_RodSandR32_00", "II_SandRod32_01", "sandrod", true, true},
    {AlbwInv::kLamp, "Lamp", "Super Lamp",
     "II_Kantera32_00", "II_Kantera32_00", "II_Kantera32_01", "lantern", false, true},
    {AlbwInv::kNet, "Net", "Super Net",
     "II_Mushiami32_00", "II_Mushiami32_00", "II_Mushiami32_01", "net", false, true},
    {AlbwInv::kHintGlasses, "Hint Glasses", "Hint Glasses",
     "II_Glass32_00", "II_Glass32_00", "II_Glass32_00", "hintglass", false, false},
    {AlbwInv::kScootFruit, "Scoot Fruit", "Scoot Fruit",
     "II_FruitEscape32_00", "II_FruitEscape32_00", "II_FruitEscape32_00", "doron", false, false},
    {AlbwInv::kFoulFruit, "Foul Fruit", "Foul Fruit",
     "II_FruitStop32_00", "II_FruitStop32_00", "II_FruitStop32_00", "durian", false, false},
    {AlbwInv::kBowOfLight, "Bow of Light", "Bow of Light",
     "II_BowB32_00", "II_BowB32_00", "II_BowB32_00", "bow_light", false, false},
    {18U, "Bottle", "Bottle", "II_Bin32_00", "II_Bin32_00", "II_Bin32_00", "bottle", false, false},
    {19U, "Bottle", "Bottle", "II_Bin32_00", "II_Bin32_00", "II_Bin32_00", "bottle", false, false},
    {20U, "Bottle", "Bottle", "II_Bin32_00", "II_Bin32_00", "II_Bin32_00", "bottle", false, false},
    {21U, "Bottle", "Bottle", "II_Bin32_00", "II_Bin32_00", "II_Bin32_00", "bottle", false, false},
    {22U, "Bottle", "Bottle", "II_Bin32_00", "II_Bin32_00", "II_Bin32_00", "bottle", false, false},
}};

struct AlbwBottleContent {
    std::string_view Name{};
    std::string_view Icon{};
    std::string_view MsbtKey{};
};

inline constexpr std::array<AlbwBottleContent, 14> kAlbwBottleContents{{
    {"Bottle", "II_Bin32_00", "bottle"},
    {"Red Potion", "II_BinRed32_00", "potshop_red"},
    {"Blue Potion", "II_BinBlue32_00", "potshop_blue"},
    {"Purple Potion", "II_BinPurple32_00", "potshop_purple"},
    {"Yellow Potion", "II_BinYellow32_00", "potshop_yellow"},
    {"Fairy", "II_BinYousei32_00", "fairy"},
    {"Bee", "II_BinBee32_00", "bee"},
    {"Golden Bee", "II_BinGoldBee32_00", "goldenbee"},
    {"Heart", "II_BinHeart32_00", "heart"},
    {"Apple", "II_BinRApple32_00", "apple_red"},
    {"Green Apple", "II_BinGApple32_00", "apple_blue"},
    {"Letter in a Bottle", "II_BinMessage32_00", "message_bottle"},
    {"Milk", "II_BinMilk32_00", "milk"},
    {"Premium Milk", "II_BinJMilk32_00", "milk_matured"},
}};

[[nodiscard]] constexpr const AlbwBottleContent* AlbwBottleContentFor(const AlbwGuestSnapshot& snapshot,
                                                                     uint8_t item) noexcept {
    if (item < AlbwInv::kBottleFirst || item > AlbwInv::kBottleLast) {
        return nullptr;
    }
    const uint8_t content = snapshot.Bottles[static_cast<size_t>(item - AlbwInv::kBottleFirst)];
    return content != 0U && content < kAlbwBottleContents.size() ? &kAlbwBottleContents[content] : nullptr;
}

enum class AlbwItemBadge : uint8_t {
    None = 0,
    Rented = 1,
    Upgraded = 2,
    Bottle = 3,
};

struct AlbwItemDisplayInfo {
    bool Owned = false;
    std::string Name;
    std::string Description;
    std::string_view Icon{};
    AlbwItemBadge Badge = AlbwItemBadge::None;
};

[[nodiscard]] inline AlbwItemDisplayInfo AlbwResolveItemDisplay(const AlbwGuestSnapshot& snapshot,
                                                                const AlbwMenuItemSpec& spec,
                                                                const AlbwLocalizedStrings& strings) {
    AlbwItemDisplayInfo info{};
    const uint8_t value = spec.Item < snapshot.Inventory.size() ? snapshot.Inventory[spec.Item] : 0U;
    if (spec.Item == AlbwInv::kNone || value == 0U) {
        return info;
    }
    info.Owned = true;
    const AlbwBottleContent* bottle = AlbwBottleContentFor(snapshot, spec.Item);
    if (bottle != nullptr) {
        info.Icon = bottle->Icon;
        info.Badge = AlbwItemBadge::Bottle;
        std::string nameLbl = "is_name_";
        nameLbl.append(bottle->MsbtKey);
        std::string descLbl = "is_instruction_";
        descLbl.append(bottle->MsbtKey);
        info.Name = std::string(strings.ItemText(nameLbl, bottle->Name));
        info.Description = std::string(strings.ItemText(descLbl, ""));
        return info;
    }
    const bool isRented = spec.HasRental && value == 1U;
    const bool isLv2 = spec.HasLv2 && value >= 3U;
    info.Icon = isLv2 ? spec.UpgradedIcon : (isRented ? spec.RentedIcon : spec.Icon);
    if (isRented) {
        info.Badge = AlbwItemBadge::Rented;
    } else if (isLv2) {
        info.Badge = AlbwItemBadge::Upgraded;
    } else if (spec.Item >= AlbwInv::kBottleFirst && spec.Item <= AlbwInv::kBottleLast) {
        info.Badge = AlbwItemBadge::Bottle;
    }
    std::string suffix;
    if (isRented) {
        suffix = "_rental";
    } else if (isLv2) {
        suffix = "_lv2";
    }
    std::string nameLbl = "is_name_";
    nameLbl.append(spec.MsbtKey);
    nameLbl.append(suffix);
    std::string descLbl = "is_instruction_";
    descLbl.append(spec.MsbtKey);
    descLbl.append(suffix);
    std::string fallbackName = isRented ? ("Rented " + std::string(spec.Name))
                                        : std::string(isLv2 ? spec.UpgradedName : spec.Name);
    info.Name = std::string(strings.ItemText(nameLbl, fallbackName));
    info.Description = std::string(strings.ItemText(descLbl, ""));
    return info;
}

// ---------------------------------------------------------------------------
// Authentic 26-Slot Collect / Gear Board (100% parity with 3DS Collect screen)
// ---------------------------------------------------------------------------
//   0..8   : Left 3x3 Gear Grid (Sword[+GreatSpin], Tunic, Shield, Bracelet,
//            Glove, Boots, Flippers/SmoothGem, Bee Badge, Stamina Scroll)
//   9..11  : Right Emblem Center: 3 Pendants (Power, Wisdom, Courage/Charm)
//   12..18 : Right Emblem Ring: 7 Sage Portraits (Gulley, Oren, Rosso, Impa,
//            Irene, Osfala, Seres)
//   19..25 : Bottom Selectable Counter Strip: Heart Pieces, Rupees, Maiamais,
//            Monster Tail, Monster Horn, Monster Guts, Master Ore (held count)

inline constexpr int kAlbwCollectSlotCount = 26;

enum class AlbwCollectZone : uint8_t {
    GearGrid = 0,
    Pendant = 1,
    Sage = 2,
    Counter = 3,
};

struct AlbwCollectSlotInfo {
    int Index = 0;
    AlbwCollectZone Zone = AlbwCollectZone::GearGrid;
    bool Visible = false;
    bool ShowGreatSpinBadge = false;
    bool HasCounter = false;
    uint32_t CounterValue = 0U;
    std::string_view Icon{};
    std::string_view DetailIcon{};
    std::string_view FallbackName{};
    std::string_view NameLabel{};
    std::string_view DescLabel{};
    bool FormatMaiamaiHeld = false;
};

[[nodiscard]] inline AlbwCollectSlotInfo AlbwResolveCollectSlot(const AlbwGuestSnapshot& snapshot,
                                                                int index) noexcept {
    AlbwCollectSlotInfo s{};
    s.Index = index;
    switch (index) {
    case 0: { // Sword (+ Great Spin Attack badge when inv[44] >= 3)
        s.Zone = AlbwCollectZone::GearGrid;
        const uint8_t v = snapshot.Inventory[AlbwInv::kSword];
        if (v >= 5U) {
            s.Visible = true; s.Icon = "CIS_Sword_03"; s.FallbackName = "Master Sword Lv3";
            s.NameLabel = "cl_name_masterswordLv3"; s.DescLabel = "cl_instruction_masterswordLv3";
        } else if (v == 4U) {
            s.Visible = true; s.Icon = "CIS_Sword_02"; s.FallbackName = "Master Sword Lv2";
            s.NameLabel = "cl_name_masterswordLv2"; s.DescLabel = "cl_instruction_masterswordLv2";
        } else if (v == 3U) {
            s.Visible = true; s.Icon = "CIS_Sword_01"; s.FallbackName = "Master Sword";
            s.NameLabel = "cl_name_masterswordLv1"; s.DescLabel = "cl_instruction_masterswordLv1";
        } else if (v >= 2U) {
            s.Visible = true; s.Icon = "CIS_Sword_00"; s.FallbackName = "Forgotten Sword";
            s.NameLabel = "cl_name_sword"; s.DescLabel = "cl_instruction_sword";
        }
        s.ShowGreatSpinBadge = s.Visible && snapshot.HasGreatSpin();
        break;
    }
    case 1: { // Tunic / Mail (always visible)
        s.Zone = AlbwCollectZone::GearGrid;
        const uint8_t v = snapshot.Inventory[AlbwInv::kTunic];
        s.Visible = true;
        if (v >= 4U) {
            s.Icon = "CIS_Clothese_02"; s.FallbackName = "Red Mail";
            s.NameLabel = "cl_name_clothesLv4"; s.DescLabel = "cl_instruction_clothesLv4";
        } else if (v == 3U) {
            s.Icon = "CIS_Clothese_01"; s.FallbackName = "Blue Mail";
            s.NameLabel = "cl_name_clothesLv3"; s.DescLabel = "cl_instruction_clothesLv3";
        } else if (v == 2U) {
            s.Icon = "CIS_Clothese_00"; s.FallbackName = "Green Tunic";
            s.NameLabel = "cl_name_clothesLv2"; s.DescLabel = "cl_instruction_clothesLv2";
        } else {
            s.Icon = "CIS_Clothese_00"; s.FallbackName = "Green Tunic";
            s.NameLabel = "cl_name_clothesLv1"; s.DescLabel = "cl_instruction_clothesLv1";
        }
        break;
    }
    case 2: { // Shield
        s.Zone = AlbwCollectZone::GearGrid;
        const uint8_t v = snapshot.Inventory[AlbwInv::kShield];
        if (v >= 3U) {
            s.Visible = true; s.Icon = "CIS_Shield_01"; s.FallbackName = "Hylian Shield";
            s.NameLabel = "cl_name_shieldLv2"; s.DescLabel = "cl_instruction_shieldLv2";
        } else if (v >= 1U) {
            s.Visible = true; s.Icon = "CIS_Shield_00"; s.FallbackName = "Shield";
            s.NameLabel = "cl_name_shieldLv1"; s.DescLabel = "cl_instruction_shieldLv1";
        }
        break;
    }
    case 3: { // Ravio's Bracelet (awakening controlled by EventFlag(250))
        s.Zone = AlbwCollectZone::GearGrid;
        if (snapshot.Owns(AlbwInv::kBracelet)) {
            s.Visible = true;
            const bool awakened = snapshot.BraceletActive || snapshot.Inventory[AlbwInv::kBracelet] >= 3U;
            s.Icon = awakened ? "CIS_Udewa_01" : "CIS_Udewa_00";
            s.FallbackName = "Ravio's Bracelet";
            s.NameLabel = awakened ? "cl_name_bracelet" : "cl_name_emptyBracelet";
            s.DescLabel = awakened ? "cl_instruction_bracelet" : "cl_instruction_emptyBracelet";
        }
        break;
    }
    case 4: { // Power Glove / Titan's Mitt
        s.Zone = AlbwCollectZone::GearGrid;
        const uint8_t v = snapshot.Inventory[AlbwInv::kGlove];
        if (v >= 3U) {
            s.Visible = true; s.Icon = "CIS_Glove_01"; s.FallbackName = "Titan's Mitt";
            s.NameLabel = "cl_name_powerglovesLv2"; s.DescLabel = "cl_instruction_powerglovesLv2";
        } else if (v >= 1U) {
            s.Visible = true; s.Icon = "CIS_Glove_00"; s.FallbackName = "Power Glove";
            s.NameLabel = "cl_name_powerglovesLv1"; s.DescLabel = "cl_instruction_powerglovesLv1";
        }
        break;
    }
    case 5: { // Pegasus Boots
        s.Zone = AlbwCollectZone::GearGrid;
        if (snapshot.Owns(AlbwInv::kBoots)) {
            s.Visible = true; s.Icon = "CIS_Boots_00"; s.FallbackName = "Pegasus Boots";
            s.NameLabel = "cl_name_pegasus"; s.DescLabel = "cl_instruction_pegasus";
        }
        break;
    }
    case 6: { // Shared slot: Zora's Flippers (priority) or Smooth Gem
        s.Zone = AlbwCollectZone::GearGrid;
        if (snapshot.Owns(AlbwInv::kFlippers)) {
            s.Visible = true; s.Icon = "CIS_Mizukaki_00"; s.FallbackName = "Zora's Flippers";
            s.NameLabel = "cl_name_web"; s.DescLabel = "cl_instruction_web";
        } else if (snapshot.Owns(AlbwInv::kSmoothGem)) {
            s.Visible = true; s.Icon = "CIS_SubeSube_00"; s.FallbackName = "Smooth Gem";
            s.NameLabel = "cl_name_stonebeauty"; s.DescLabel = "cl_instruction_stonebeauty";
        }
        break;
    }
    case 7: { // Bee Badge
        s.Zone = AlbwCollectZone::GearGrid;
        if (snapshot.Owns(AlbwInv::kBeeBadge)) {
            s.Visible = true; s.Icon = "CIS_Bee_00"; s.FallbackName = "Bee Badge";
            s.NameLabel = "cl_name_beebadge"; s.DescLabel = "cl_instruction_beebadge";
        }
        break;
    }
    case 8: { // Stamina Scroll
        s.Zone = AlbwCollectZone::GearGrid;
        if (snapshot.Owns(AlbwInv::kStaminaScroll)) {
            s.Visible = true; s.Icon = "CIS_Torisetsu_00"; s.FallbackName = "Stamina Scroll";
            s.NameLabel = "cl_name_ganbari_power_up"; s.DescLabel = "cl_instruction_ganbari_power_up";
        }
        break;
    }
    case 9: { // Pendant of Power (top center)
        s.Zone = AlbwCollectZone::Pendant;
        if (snapshot.Owns(AlbwInv::kPendantPower)) {
            s.Visible = true; s.Icon = "CIS_Pendant_00"; s.FallbackName = "Pendant of Power";
            s.NameLabel = "cl_name_power"; s.DescLabel = "cl_instruction_power";
        }
        break;
    }
    case 10: { // Pendant of Wisdom (bottom left)
        s.Zone = AlbwCollectZone::Pendant;
        if (snapshot.Owns(AlbwInv::kPendantWisdom)) {
            s.Visible = true; s.Icon = "CIS_Pendant_01"; s.FallbackName = "Pendant of Wisdom";
            s.NameLabel = "cl_name_wisdom"; s.DescLabel = "cl_instruction_wisdom";
        }
        break;
    }
    case 11: { // Shared slot: Pendant of Courage or Zelda's Charm (bottom right)
        s.Zone = AlbwCollectZone::Pendant;
        if (snapshot.Owns(AlbwInv::kPendantCourage)) {
            s.Visible = true; s.Icon = "CIS_Pendant_02"; s.FallbackName = "Pendant of Courage";
            s.NameLabel = "cl_name_courage"; s.DescLabel = "cl_instruction_courage";
        } else if (snapshot.Owns(AlbwInv::kCharm)) {
            s.Visible = true; s.Icon = "CIS_Pendant_02"; s.FallbackName = "Zelda's Charm";
            s.NameLabel = "cl_name_charm"; s.DescLabel = "cl_instruction_charm";
        }
        break;
    }
    case 12: // Gulley
    case 13: // Oren
    case 14: // Rosso
    case 15: // Impa
    case 16: // Irene
    case 17: // Osfala
    case 18: { // Seres
        s.Zone = AlbwCollectZone::Sage;
        struct SageDef {
            std::string_view Name;
            std::string_view IconBoard;
            std::string_view IconTall;
            std::string_view NameLbl;
            std::string_view DescLbl;
        };
        static constexpr std::array<SageDef, 7U> kSages{{
            {"Gulley", "CIS_KaigaKajiya_00", "CIS_KaigaKajiya_01",
             "cl_name_painting_blacksmithKid", "cl_instruction_painting_blacksmithKid"},
            {"Oren", "CIS_KaigaZora_00", "CIS_KaigaZora_01",
             "cl_name_painting_zora", "cl_instruction_painting_zora"},
            {"Rosso", "CIS_KaigaGoron_00", "CIS_KaigaGoron_01",
             "cl_name_painting_miner", "cl_instruction_painting_miner"},
            {"Impa", "CIS_KaigaInpa_00", "CIS_KaigaInpa_01",
             "cl_name_painting_inpa", "cl_instruction_painting_inpa"},
            {"Irene", "CIS_KaigaMayple_00", "CIS_KaigaMayple_01",
             "cl_name_painting_maple", "cl_instruction_painting_maple"},
            {"Osfala", "CIS_KaigaRakucha_00", "CIS_KaigaRakucha_01",
             "cl_name_painting_sahaspupil", "cl_instruction_painting_sahaspupil"},
            {"Seres", "CIS_KaigaSister_00", "CIS_KaigaSister_01",
             "cl_name_painting_prestgirl", "cl_instruction_painting_prestgirl"},
        }};
        const size_t idx = static_cast<size_t>(index - 12);
        s.Visible = ((snapshot.SageMask >> idx) & 1U) != 0U;
        s.Icon = kSages[idx].IconBoard;
        s.DetailIcon = kSages[idx].IconTall;
        s.FallbackName = kSages[idx].Name;
        s.NameLabel = kSages[idx].NameLbl;
        s.DescLabel = kSages[idx].DescLbl;
        break;
    }
    case 19: { // Heart Pieces (always visible, 0..3)
        s.Zone = AlbwCollectZone::Counter;
        s.Visible = true;
        s.HasCounter = true;
        s.CounterValue = std::min<uint8_t>(snapshot.HeartPieces, 3U);
        static constexpr std::array<std::string_view, 4U> kHeartIcons{
            "CIS_Heart_00", "CIS_Heart_01", "CIS_Heart_02", "CIS_Heart_03"};
        s.Icon = kHeartIcons[s.CounterValue];
        s.FallbackName = "Piece of Heart";
        s.NameLabel = "cl_name_heartpiece";
        s.DescLabel = "cl_instruction_heartpiece";
        break;
    }
    case 20: { // Rupees (always visible)
        s.Zone = AlbwCollectZone::Counter;
        s.Visible = true;
        s.HasCounter = true;
        s.CounterValue = snapshot.Rupees;
        s.Icon = "CIS_Rupee_00";
        s.FallbackName = "Rupees";
        s.NameLabel = "cl_name_rupee";
        s.DescLabel = "cl_instruction_rupee";
        break;
    }
    case 21: { // Lost Maiamais
        s.Zone = AlbwCollectZone::Counter;
        s.Visible = snapshot.Maiamais > 0U;
        s.HasCounter = true;
        s.CounterValue = snapshot.Maiamais;
        s.Icon = "II_Kinsuta32_00";
        s.FallbackName = "Lost Maiamais";
        s.NameLabel = "cl_name_kinsta";
        if (!snapshot.MotherMaiamaiMet) {
            s.DescLabel = "cl_instruction_kinsta";
        } else if (snapshot.Maiamais >= 100U && snapshot.MaiamaisHeld == 0U) {
            s.DescLabel = "cl_instruction_kinstacomplete";
        } else if (snapshot.MaiamaisHeld > 0U) {
            s.DescLabel = "cl_instruction_kinstaFlagOn_01";
            s.FormatMaiamaiHeld = true;
        } else {
            s.DescLabel = "cl_instruction_kinstaFlagOn_00";
        }
        break;
    }
    case 22: { // Monster Tail (Blue)
        s.Zone = AlbwCollectZone::Counter;
        s.Visible = ((snapshot.MonsterSeenMask & (1U << 0U)) != 0U) || snapshot.MonsterTails > 0U;
        s.HasCounter = true;
        s.CounterValue = snapshot.MonsterTails;
        s.Icon = "II_KimoB32_00";
        s.FallbackName = "Monster Tail";
        s.NameLabel = "cl_name_liver_blue";
        s.DescLabel = "cl_instruction_liver_blue";
        break;
    }
    case 23: { // Monster Horn (Yellow - authentic 3DS order: Blue -> Yellow -> Purple)
        s.Zone = AlbwCollectZone::Counter;
        s.Visible = ((snapshot.MonsterSeenMask & (1U << 1U)) != 0U) || snapshot.MonsterHorns > 0U;
        s.HasCounter = true;
        s.CounterValue = snapshot.MonsterHorns;
        s.Icon = "II_KimoY32_00";
        s.FallbackName = "Monster Horn";
        s.NameLabel = "cl_name_liver_yellow";
        s.DescLabel = "cl_instruction_liver_yellow";
        break;
    }
    case 24: { // Monster Guts (Purple)
        s.Zone = AlbwCollectZone::Counter;
        s.Visible = ((snapshot.MonsterSeenMask & (1U << 2U)) != 0U) || snapshot.MonsterGuts > 0U;
        s.HasCounter = true;
        s.CounterValue = snapshot.MonsterGuts;
        s.Icon = "II_KimoP32_00";
        s.FallbackName = "Monster Guts";
        s.NameLabel = "cl_name_liver_purple";
        s.DescLabel = "cl_instruction_liver_purple";
        break;
    }
    case 25: { // Master Ore (remaining held count)
        s.Zone = AlbwCollectZone::Counter;
        const uint8_t held = AlbwMasterOreHeld(snapshot);
        s.Visible = snapshot.MasterOreSeen || held > 0U;
        s.HasCounter = true;
        s.CounterValue = held;
        s.Icon = "CIS_Kouseki_00";
        s.FallbackName = "Master Ore";
        s.NameLabel = "cl_name_ore";
        s.DescLabel = "cl_instruction_ore";
        break;
    }
    default:
        break;
    }
    if (s.DetailIcon.empty()) {
        s.DetailIcon = s.Icon;
    }
    return s;
}

// Exact normalized center coordinates [0..1] for each of the 26 Collect slots on
// CIS_Base_00 (320x214), derived from Gm_MainSystemCollectContentsB.bflyt
// (P_Base_00 center (0, 14), u = (x + 160) / 320, v = (121 - y) / 214).
inline constexpr std::array<std::pair<float, float>, kAlbwCollectSlotCount> kAlbwCollectSlotAnchors{{
    // 0..8: Left 3x3 Gear Grid
    {0.1125F, 0.1869F}, {0.2531F, 0.1869F}, {0.3875F, 0.1869F},
    {0.1125F, 0.4486F}, {0.2438F, 0.4486F}, {0.3750F, 0.4486F},
    {0.1125F, 0.6308F}, {0.2438F, 0.6308F}, {0.3750F, 0.6308F},
    // 9..11: 3 Pendants triangle
    {0.7281F, 0.3084F}, {0.6563F, 0.4813F}, {0.7969F, 0.4813F},
    // 12..18: 7-Sage Portrait Heptagon Ring around Pendants
    {0.7344F, 0.1262F}, // 12: Gulley (top)
    {0.8875F, 0.2150F}, // 13: Oren (top-right)
    {0.9281F, 0.4486F}, // 14: Rosso (mid-right)
    {0.8125F, 0.6682F}, // 15: Impa (bottom-right)
    {0.6375F, 0.6682F}, // 16: Irene (bottom-left)
    {0.5313F, 0.4486F}, // 17: Osfala (mid-left)
    {0.5844F, 0.2103F}, // 18: Seres (top-left)
    // 19..25: 7 Bottom Counter Slots (measured exact CIS_Base_00 octagonal well centres)
    {0.1031F, 0.8458F}, {0.2598F, 0.8470F}, {0.3886F, 0.8470F},
    {0.5109F, 0.8470F}, {0.6336F, 0.8470F}, {0.7557F, 0.8470F},
    {0.8815F, 0.8470F},
}};

[[nodiscard]] inline int AlbwMoveCollectCursor(int current, uint32_t repeated) noexcept {
    namespace B = StarboardCtr::TitleOverlayButton;
    current = std::clamp(current, 0, kAlbwCollectSlotCount - 1);
    float dx = 0.0F;
    float dy = 0.0F;
    if ((repeated & B::Left) != 0U) dx -= 1.0F;
    if ((repeated & B::Right) != 0U) dx += 1.0F;
    if ((repeated & B::Up) != 0U) dy -= 1.0F;
    if ((repeated & B::Down) != 0U) dy += 1.0F;
    if (dx == 0.0F && dy == 0.0F) {
        return current;
    }
    const auto [cx, cy] = kAlbwCollectSlotAnchors[static_cast<size_t>(current)];
    int best = current;
    float bestScore = 1.0e9F;
    for (int i = 0; i < kAlbwCollectSlotCount; ++i) {
        if (i == current) {
            continue;
        }
        const auto [nx, ny] = kAlbwCollectSlotAnchors[static_cast<size_t>(i)];
        const float vx = nx - cx;
        const float vy = ny - cy;
        const float proj = vx * dx + vy * dy;
        if (proj <= 0.025F) {
            continue;
        }
        const float perp = std::fabs(vx * dy - vy * dx);
        // Prefer slots cleanly aligned along the requested axis while keeping
        // the inner Pendant triangle easily reachable from the Sage ring.
        const float score = proj + perp * 1.05F;
        if (score < bestScore) {
            bestScore = score;
            best = i;
        }
    }
    return best;
}


} // namespace StarboardTitle

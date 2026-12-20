#pragma once

// Native single-screen menu (dedicated live Full Map on - / minimap tap, and
// paused Items / Gear / System menu on +) and circular BOTW-style minimap.
//
// Everything rendered here is driven by guest memory read on the game thread
// and assets decoded from the user's installed game data (HD texture-pack
// aware and 4x upscaled through StarboardCtr::ReadTitleLayoutImage, with
// authentic multi-language MSBT descriptions from LanguageBoot.szs).

#include "albw_msbt.h"
#include "albw_text_patches.h"
#include "starboard_title_overlay.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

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

struct AlbwGuestObjective {
    float WorldX = 0.0F;
    float WorldZ = 0.0F;
};

// What the game thread last read (AlbwRuntimeHooks::Update).
struct AlbwGuestSnapshot {
    bool PlayerValid = false;
    bool EventActive = false;
    bool PinMenuOpen = false;
    uint8_t PinMenuColor = 1U;
    bool WarpActive = false;
    bool WarpConfirmActive = false;
    uint8_t WarpMapState = 0U;
    bool QuitCautionActive = false;
    bool MapPaneValid = false;
    uint8_t MapZoomState = 0xFFU;
    float MapPanePosX = 0.0F;
    float MapPanePosY = 0.0F;
    float MapPaneScaleX = 0.0F;
    float MapPaneScaleY = 0.0F;
    bool GuestObjectivesValid = false;
    std::array<AlbwGuestObjective, kAlbwMaxObjectives> GuestObjectives{};
    uint8_t GuestObjectiveCount = 0U;
    std::array<uint8_t, AlbwInv::kCount> Inventory{};
    uint8_t SlotY = AlbwInv::kNone;
    uint8_t SlotX = AlbwInv::kNone;
    uint16_t Rupees = 0U;
    uint8_t SmallKeys = 0U;
    bool HasBossKey = false;
    uint8_t Hp = 0U;
    uint8_t MaxHp = 0U;
    int8_t World = -1;
    int32_t Area = -1;
    float PosX = 0.0F;
    float PosY = 0.0F;
    float PosZ = 0.0F;
    // Five bottle contents (0 = empty) and collection counters.
    std::array<uint8_t, 5> Bottles{};
    uint8_t HeartPieces = 0U;
    uint8_t Maiamais = 0U;
    uint8_t MaiamaisHeld = 0U;
    uint8_t MonsterTails = 0U;
    uint8_t MonsterGuts = 0U;
    uint8_t MonsterHorns = 0U;
    // EventFlagMgr flags verified across EUR / USA / JPN:
    //   SageMask bits: 0=Gulley, 1=Oren, 2=Rosso, 3=Impa, 4=Irene, 5=Osfala, 6=Seres
    //   MonsterSeenMask bits: 0=Tail, 1=Horn, 2=Guts
    uint8_t SageMask = 0U;
    uint8_t MonsterSeenMask = 0U;
    bool BraceletActive = false;
    bool MotherMaiamaiMet = false;
    bool MasterOreSeen = false;
    uint8_t Region = 0U;

    [[nodiscard]] constexpr bool Owns(uint8_t item) const noexcept {
        return item < Inventory.size() && Inventory[item] != 0U;
    }
    [[nodiscard]] constexpr bool XUnlocked() const noexcept { return Owns(AlbwInv::kPouch); }
    [[nodiscard]] constexpr bool HasGreatSpin() const noexcept {
        return Inventory[AlbwInv::kGreatSpin] >= 3U;
    }
    [[nodiscard]] constexpr bool InGameplay() const noexcept {
        return PlayerValid && !EventActive && (MaxHp == 0U || Hp > 0U);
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
    // 19..25: 7 Bottom Counter Slots (exact 40px CIS_Base_00 capsule grid)
    {0.1031F, 0.8458F}, {0.2625F, 0.8440F}, {0.3875F, 0.8440F},
    {0.5125F, 0.8440F}, {0.6375F, 0.8440F}, {0.7625F, 0.8440F},
    {0.8875F, 0.8440F},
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
inline constexpr uint16_t kAlbwDungeonMapPageTop = 8U;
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
inline constexpr uint16_t kAlbwWarpMapScrollLeft = 16U;
inline constexpr uint16_t kAlbwWarpMapScrollTop = 2U;
inline constexpr uint16_t kAlbwWarpMapScrollRight = 304U;
inline constexpr uint16_t kAlbwWarpMapScrollBottom = 206U;
inline constexpr uint16_t kAlbwMapZoomX = 26U;
inline constexpr uint16_t kAlbwMapZoomY = 22U;
inline constexpr uint16_t kAlbwMapPinHolderX = 24U;
inline constexpr uint16_t kAlbwMapPinHolderY = 130U;

inline constexpr float kAlbwMapCursorSpeed = 155.0F;
inline constexpr double kAlbwMapOpenSeconds = 0.28;
inline constexpr double kAlbwMapCloseSeconds = 0.22;
inline constexpr double kAlbwMinimapGraceSeconds = 1.5;
inline constexpr uint8_t kAlbwMinimapMissingFrames = 4U;
inline constexpr uint8_t kAlbwMinimapHudMissingFrames = 3U;
inline constexpr double kAlbwPictureHoldSeconds = 12.0;
inline constexpr uint8_t kAlbwPictureHoldCleanFrames = 10U;
inline constexpr double kAlbwMinimapFadeSeconds = 0.22;

[[nodiscard]] constexpr AlbwMapCrop AlbwMapTabCropFor(int8_t world, bool warpActive = false) noexcept {
    if (warpActive) {
        return {kAlbwWarpMapScrollLeft, kAlbwWarpMapScrollTop,
                kAlbwWarpMapScrollRight, kAlbwWarpMapScrollBottom};
    }
    if (!AlbwIsDungeon(world)) {
        return {kAlbwMapScrollLeft, kAlbwMapScrollTop, kAlbwMapScrollRight, kAlbwMapScrollBottom};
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
};

struct AlbwMenuActionRequest {
    bool Pending = false;
    AlbwMenuActionKind Kind = AlbwMenuActionKind::None;
    float ScreenX = 160.0F;
    float ScreenY = 120.0F;
    uint8_t PinColor = 1U;
};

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
    uint8_t QuitCautionHoldFrames = 0U;
    double QuitConfirmAt = 0.0;
    int PinPopupCursor = 1;
    bool PinPopupWasOpen = false;
    bool WarpOpenedFromMap = false;
    bool WarpPending = false;
    double WarpPendingAt = 0.0;
    bool WarpWasActive = false;
    bool WarpConfirmedLatched = false;
    bool WarpSelectedActive = false;
    float WarpSelectedX = 0.0F;
    float WarpSelectedY = 0.0F;
    bool WarpCancelTouching = false;
    double ClosedAt = 0.0;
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
    // Smooth minimap crop damping during Kakariko zoom transitions.
    bool SmoothSourceValid = false;
    AlbwMinimapSource SmoothSource{};
    float CanvasAspect = 16.0F / 9.0F;
    uint64_t LastSerial = 0U;
    uint32_t StalledFrames = 0U;
};

struct AlbwMenuShared {
    AlbwGuestSnapshot Snapshot{};
    uint64_t Serial = 0U;
    AlbwSlotRequest Request{};
    AlbwMenuActionRequest Action{};
    bool ReopenSystemMenu = false;
    AlbwMenuState Menu{};
};

namespace detail {
inline AlbwMenuShared& MenuShared() noexcept {
    static AlbwMenuShared shared{};
    return shared;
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
    // Top header pills: Close on left, Map/Menu switch on right, optional Bell on Map.
    StarboardCtr::TitleOverlayRect ClosePill{};
    StarboardCtr::TitleOverlayRect SwitchPill{};
    StarboardCtr::TitleOverlayRect BellPill{};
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
                                                          bool warpActive = false) noexcept {
    AlbwMenuLayout layout;
    layout.Width = width;
    layout.Height = height;
    const float s = height / 720.0F;
    layout.S = s;
    const bool isMap = (tab == AlbwMenuTab::Map);
    layout.Pad = (isMap ? 12.0F : 18.0F) * s;
    const float panelWidth = std::min(width - (isMap ? 40.0F : 56.0F) * s, (isMap ? 1180.0F : 1148.0F) * s);
    const float panelHeight = (isMap ? 704.0F : 696.0F) * s;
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

    layout.MapCrop = AlbwMapTabCropFor(world, warpActive);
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
    const float padL = 56.0F * scaleX;
    const float padR = 28.0F * scaleX;
    const float padT = 28.0F * scaleY;
    const float padB = 24.0F * scaleY;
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
    const AlbwMapPlacement map = AlbwMapPlacementFor(snapshot.World);
    if (map.Scale > 0.0F && std::isfinite(snapshot.PosX) && std::isfinite(snapshot.PosZ)) {
        return {true, map.OriginX + snapshot.PosX * map.Scale, map.OriginY + snapshot.PosZ * map.Scale};
    }
    return AlbwIsDungeon(snapshot.World) ? AlbwMapPoint{} : menu.Player;
}

inline void AlbwPlaceMapCursor(AlbwMenuState& menu, const AlbwGuestSnapshot& snapshot,
                               bool warpActive = false) noexcept {
    const AlbwMapCrop crop = AlbwMapTabCropFor(snapshot.World, warpActive);
    const AlbwMapPlacement map = AlbwMapPlacementFor(snapshot.World);
    float x = 0.5F * static_cast<float>(crop.Left + crop.Right);
    float y = 0.5F * static_cast<float>(crop.Top + crop.Bottom);
    if (!warpActive) {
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

// Exact minimap source crop: locks directly onto FieldMap->mapPane coordinates
// when available so Link stays dead-centred across every zoom level & animation.
[[nodiscard]] inline AlbwMinimapSource AlbwMinimapSourceForSnapshot(const AlbwMenuState& menu,
                                                                    const AlbwGuestSnapshot& snapshot,
                                                                    float half) noexcept {
    const AlbwMapPlacement placement = AlbwMapPlacementFor(snapshot.World);
    if (snapshot.MapPaneValid && AlbwIsOverworld(snapshot.World) && snapshot.PlayerValid &&
        std::isfinite(snapshot.PosX) && std::isfinite(snapshot.PosZ)) {
        const float linkX =
            145.0F + snapshot.MapPanePosX + kAlbwMapWorldToPanScale * snapshot.PosX * snapshot.MapPaneScaleX;
        const float linkY =
            104.0F - snapshot.MapPanePosY + kAlbwMapWorldToPanScale * snapshot.PosZ * snapshot.MapPaneScaleY;
        const float zoomT = std::clamp(
            (snapshot.MapPaneScaleX - kAlbwMapZoomOutScale) / (1.0F - kAlbwMapZoomOutScale), 0.0F, 1.0F);
        const float span = 1.0F + (kAlbwMinimapZoomedSpan - 1.0F) * zoomT;
        const float mapWidth = static_cast<float>(placement.Right - placement.Left);
        const float mapHeight = static_cast<float>(placement.Bottom - placement.Top);
        const float size = std::min({half * 2.0F * span, mapWidth, mapHeight});
        const float cx = std::clamp(linkX, static_cast<float>(placement.Left), static_cast<float>(placement.Right));
        const float cy = std::clamp(linkY, static_cast<float>(placement.Top), static_cast<float>(placement.Bottom));
        return {cx - size * 0.5F, cy - size * 0.5F, cx + size * 0.5F, cy + size * 0.5F};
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

struct AlbwPinPopupLayout {
    StarboardCtr::TitleOverlayRect Card{};
    std::array<StarboardCtr::TitleOverlayRect, 4> Buttons{}; // [0]=Remove, [1]=Red, [2]=Blue, [3]=Yellow
};

[[nodiscard]] inline AlbwPinPopupLayout AlbwComputePinPopupLayout(const AlbwMenuLayout& layout) noexcept {
    AlbwPinPopupLayout p{};
    const float s = layout.S;
    const float cardW = 468.0F * s;
    const float cardH = 196.0F * s;
    const float cx = layout.MapRect.X + layout.MapRect.W * 0.5F;
    const float cy = layout.MapRect.Y + layout.MapRect.H * 0.5F;
    p.Card = {std::round(cx - cardW * 0.5F), std::round(cy - cardH * 0.5F), std::round(cardW), std::round(cardH)};
    const float padX = 22.0F * s;
    const float gap = 12.0F * s;
    const float btnW = (p.Card.W - padX * 2.0F - gap * 3.0F) * 0.25F;
    const float btnH = 88.0F * s;
    const float btnY = std::round(p.Card.Y + 54.0F * s);
    for (size_t i = 0U; i < 4U; ++i) {
        p.Buttons[i] = {std::round(p.Card.X + padX + static_cast<float>(i) * (btnW + gap)), btnY,
                        std::round(btnW), std::round(btnH)};
    }
    return p;
}

[[nodiscard]] inline bool AlbwMinimapUp(const AlbwMenuShared& shared) noexcept {
    const AlbwMenuState& menu = shared.Menu;
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    const bool alive = snapshot.MaxHp == 0U || snapshot.Hp > 0U;
    // Evaluate event grace using InputSeconds as well so Draw/Visible calls
    // preceding HandleInput on the first frame of a region crossing never drop
    // the minimap for a single frame.
    const bool eventGrace =
        menu.EventGrace ||
        (snapshot.EventActive && !menu.EventDialogLatched && menu.InputSeconds > 0.0 &&
         (menu.InputSeconds - menu.SteadyAt < kAlbwMinimapGraceSeconds));
    return menu.MinimapEnabled && !menu.HideHud && snapshot.PlayerValid && alive &&
           (!snapshot.EventActive || eventGrace) && !menu.DialogVisible && !menu.LowerScreenShown &&
           (menu.LowerHudPresent || menu.LowerHudDebounced) && menu.MapOnLower && !menu.LowerShaded;
}

// One host frame of menu input. Pure: everything it reads and writes is in `shared`.
[[nodiscard]] inline StarboardCtr::TitleOverlayInputResult AlbwMenuHandleInput(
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
        if (!snapshot.PlayerValid || dead || AlbwIsDungeon(snapshot.World) || snapshot.World < 0) {
            menu.Player = {};
            if (dead || snapshot.World < 0) {
                menu.Objective = {};
                menu.Objectives = {};
                menu.ObjectiveCount = 0U;
            }
            menu.SmoothSourceValid = false;
        } else {
            if (AlbwIsOverworld(snapshot.World) && AlbwIsOverworld(menu.LastWorld) &&
                snapshot.World != menu.LastWorld) {
                menu.Objective = {};
                menu.Objectives = {};
                menu.ObjectiveCount = 0U;
                menu.SmoothSourceValid = false;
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
        if (AlbwIsOverworld(snapshot.World) && !menu.MapView.IsZoomTransition() && !snapshot.WarpActive) {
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
    // Always suppress the raw 3DS lower popup transform: native Switch UI owns
    // pin editing and removal cleanly.
    result.SuppressLowerPopupTransform = true;

    const bool canOpen = snapshot.InGameplay() && !input.DialogVisible && !input.LowerScreenShown &&
                         input.LowerHudPresent;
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
        menu.WarpConfirmedLatched = false;
        menu.WarpSelectedActive = false;
        menu.WarpOpenedFromMap = false;
        menu.WarpCancelTouching = false;
    }
    if (menu.WarpPending && (snapshot.WarpActive || (input.Seconds - menu.WarpPendingAt >= 0.65))) {
        menu.WarpPending = false;
    }
    const bool warpMode = snapshot.WarpActive || menu.WarpPending;
    if (warpMode) {
        result.SuppressAutoModal = true;
    }
    if (snapshot.WarpActive) {
        menu.WarpWasActive = true;
        if (snapshot.WarpConfirmActive) {
            menu.WarpConfirmedLatched = true;
        }
    } else if (!menu.WarpPending && !menu.WarpWasActive) {
        menu.WarpConfirmedLatched = false;
        menu.WarpSelectedActive = false;
    }
    const bool warpHiddenNow = snapshot.WarpConfirmActive || menu.WarpConfirmedLatched;

    if (!menu.Open) {
        if (snapshot.WarpActive && !warpHiddenNow && !input.Blocked) {
            menu.Open = true;
            menu.Tab = AlbwMenuTab::Map;
            menu.OpenedAt = input.Seconds;
            menu.ChangedAt = input.Seconds;
            menu.LastSeconds = input.Seconds;
            menu.OpenFromMinimap = false;
            menu.CloseToMinimap = false;
            menu.WarpOpenedFromMap = false;
            menu.WarpCancelTouching = false;
            AlbwLeaveMapTab(menu);
            AlbwPlaceMapCursor(menu, snapshot, true);
            result.HoldsGuest = false;
            result.SwallowButtons = kAllButtons & ~B::B;
            result.SwallowSticks = true;
            result.SwallowPointer = true;
            result.SuppressAutoModal = true;
            return result;
        }
        if (shared.ReopenSystemMenu && !input.Blocked && snapshot.PlayerValid) {
            shared.ReopenSystemMenu = false;
            menu.Open = true;
            menu.Tab = AlbwMenuTab::System;
            menu.SystemCursor = 2;
            menu.OpenedAt = input.Seconds;
            menu.ChangedAt = input.Seconds;
            menu.OpenFromMinimap = false;
            menu.CloseToMinimap = false;
            menu.ClosingToSettings = false;
            menu.ClosingToQuitConfirm = false;
            menu.QuitCautionHoldFrames = 0U;
            AlbwLeaveMapTab(menu);
            result.HoldsGuest = true;
            result.SwallowButtons = kAllButtons;
            result.SwallowSticks = true;
            result.SwallowPointer = true;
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
            menu.Tab = openMap ? AlbwMenuTab::Map : AlbwMenuTab::Items;
            menu.OpenedAt = input.Seconds;
            menu.ChangedAt = input.Seconds;
            menu.LastSeconds = input.Seconds;
            AlbwLeaveMapTab(menu);
            AlbwPlaceMapCursor(menu, snapshot);
            menu.OpenFromMinimap = (menu.Tab == AlbwMenuTab::Map) && menu.MinimapEnabled && !menu.HideHud;
            menu.CloseToMinimap = false;
            initItemsCursor();
            result.HoldsGuest = (menu.Tab != AlbwMenuTab::Map);
            result.SwallowButtons = kAllButtons;
            result.SwallowSticks = true;
            result.SwallowPointer = true;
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

    result.SwallowButtons = warpMode ? (kAllButtons & ~B::B) : kAllButtons;
    result.SwallowSticks = true;
    result.SwallowPointer = true;
    result.HoldsGuest = (menu.Tab != AlbwMenuTab::Map) && !menu.ClosingToQuitConfirm;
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
        result.HoldsGuest = true;
        return result;
    }
    if (menu.ClosingToQuitConfirm) {
        // Keep the native System menu visually up until G_CautionWindow_00 has
        // reached steady state 5 and presented for 2 frames so the 3DS pause
        // banner never glimpses on screen.
        result.HoldsGuest = false;
        result.SwallowButtons = kAllButtons;
        if (snapshot.QuitCautionActive) {
            if (menu.QuitCautionHoldFrames < 2U) {
                ++menu.QuitCautionHoldFrames;
            } else {
                menu.ClosingToQuitConfirm = false;
                menu.QuitCautionHoldFrames = 0U;
                menu.Open = false;
                menu.CloseToMinimap = false;
                AlbwLeaveMapTab(menu);
            }
        } else if (input.Seconds - menu.QuitConfirmAt >= 0.65) {
            menu.ClosingToQuitConfirm = false;
            menu.QuitCautionHoldFrames = 0U;
            menu.Open = false;
            menu.CloseToMinimap = false;
            AlbwLeaveMapTab(menu);
        }
        return result;
    }

    if (menu.WarpWasActive && !snapshot.WarpActive) {
        menu.WarpWasActive = false;
        menu.WarpCancelTouching = false;
        const bool confirmedFlight = menu.WarpConfirmedLatched;
        menu.WarpConfirmedLatched = false;
        menu.WarpSelectedActive = false;
        if (!menu.WarpOpenedFromMap || confirmedFlight || snapshot.EventActive || !snapshot.PlayerValid) {
            menu.Open = false;
            menu.CloseToMinimap = false;
            menu.WarpOpenedFromMap = false;
            AlbwLeaveMapTab(menu);
            result.HoldsGuest = false;
            return result;
        }
        menu.WarpOpenedFromMap = false;
        AlbwPlaceMapCursor(menu, snapshot, false);
    }

    const AlbwMenuLayout layout =
        AlbwComputeMenuLayout(720.0F * menu.CanvasAspect, 720.0F, snapshot.World, menu.Tab, warpMode);
    const float fingerX = input.PointerX * layout.Width;
    const float fingerY = input.PointerY * layout.Height;

    auto closeMenu = [&](bool allowMinimapFlight) noexcept {
        if (menu.Tab == AlbwMenuTab::Map && snapshot.PinMenuOpen) {
            shared.Action = {true, AlbwMenuActionKind::ClosePinMenu, 0.0F, 0.0F, 0U};
        }
        menu.Open = false;
        menu.ClosingToSettings = false;
        menu.ClosingToQuitConfirm = false;
        menu.WarpPending = false;
        menu.WarpWasActive = false;
        menu.WarpConfirmedLatched = false;
        menu.WarpSelectedActive = false;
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
            if (!menu.WarpSelectedActive) {
                menu.WarpSelectedActive = true;
                menu.WarpSelectedX = menu.MapCursorX;
                menu.WarpSelectedY = menu.MapCursorY;
            }
        } else {
            menu.WarpSelectedActive = false;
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
        // Close controls:
        //   - On Full Map with native pin edit/removal popup open: B dismisses the
        //     pin popup only, keeping the Map open.
        //   - Otherwise B or tapping (B) Close closes either menu.
        //   - On Full Map: - closes back to minimap; + switches to Paused Menu.
        //   - On Paused Menu: + closes back to game; - switches to live Full Map.
        if ((input.Pressed & B::B) != 0U) {
            if (menu.Tab == AlbwMenuTab::Map && snapshot.PinMenuOpen) {
                shared.Action = {true, AlbwMenuActionKind::ClosePinMenu, 0.0F, 0.0F, 0U};
                return result;
            }
            closeMenu(true);
            return result;
        }
        if (pointerPressed && AlbwRectContains(layout.ClosePill, fingerX, fingerY)) {
            closeMenu(true);
            return result;
        }
        if (menu.Tab == AlbwMenuTab::Map) {
            if ((input.Pressed & B::Minus) != 0U) {
                closeMenu(true);
                return result;
            }
            if ((input.Pressed & B::Plus) != 0U ||
                (pointerPressed && AlbwRectContains(layout.SwitchPill, fingerX, fingerY))) {
                menu.Tab = AlbwMenuTab::Items;
                menu.ChangedAt = input.Seconds;
                menu.OpenFromMinimap = false;
                AlbwLeaveMapTab(menu);
                initItemsCursor();
                result.HoldsGuest = true;
                return result;
            }
        } else {
            if ((input.Pressed & B::Plus) != 0U) {
                closeMenu(false);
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
                return result;
            }
        }

        if (menu.Tab == AlbwMenuTab::Map && (!snapshot.InGameplay() || input.DialogVisible)) {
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
        }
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
        menu.GearCursor = AlbwMoveCollectCursor(menu.GearCursor, input.Repeated);
    } else if (menu.Tab == AlbwMenuTab::System) {
        if ((input.Repeated & B::Up) != 0U) {
            menu.SystemCursor = (menu.SystemCursor + kAlbwSystemOptionCount - 1) % kAlbwSystemOptionCount;
        }
        if ((input.Repeated & B::Down) != 0U) {
            menu.SystemCursor = (menu.SystemCursor + 1) % kAlbwSystemOptionCount;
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
            } else if (menu.SystemCursor == 1) {
                // Starboard Settings: keep the native menu visible until
                // Settings draws on the next frame (zero 1-frame gameplay flash).
                menu.ClosingToSettings = true;
                result.HoldsGuest = true;
                result.OpenSettingsMenu = true;
            } else if (menu.SystemCursor == 2) {
                // Return to Title directly via ALBW's native save-loss
                // confirmation dialog (G_CautionWindow_00) using guest calls;
                // hold the native System menu visually for 1-2 frames until
                // G_CautionWindow_00 is active so the 3DS pause screen never
                // glimpses.
                menu.ClosingToQuitConfirm = true;
                menu.QuitCautionHoldFrames = 0U;
                menu.QuitConfirmAt = input.Seconds;
                result.HoldsGuest = false;
                shared.Action = {true, AlbwMenuActionKind::OpenQuitConfirm, 0.0F, 0.0F, 0U};
            }
        }
    } else if (menu.Tab == AlbwMenuTab::Map) {
        const AlbwMapCrop crop = layout.MapCrop;
        const bool outdoors = !AlbwIsDungeon(snapshot.World);

        // Native Switch Pin Edit / Remove popup while ALBW's PinMenu is active:
        // direct guest struct writes (zero timed input injection).
        if (!warpMode && snapshot.PinMenuOpen) {
            if (!menu.PinPopupWasOpen) {
                menu.PinPopupWasOpen = true;
                menu.PinPopupCursor =
                    (snapshot.PinMenuColor >= 1U && snapshot.PinMenuColor <= 3U)
                        ? static_cast<int>(snapshot.PinMenuColor)
                        : 1;
            }
            if ((input.Repeated & B::Left) != 0U) {
                menu.PinPopupCursor = (menu.PinPopupCursor + 3) % 4;
            }
            if ((input.Repeated & B::Right) != 0U) {
                menu.PinPopupCursor = (menu.PinPopupCursor + 1) % 4;
            }
            if ((input.Pressed & B::X) != 0U) {
                shared.Action = {true, AlbwMenuActionKind::DeletePin, 0.0F, 0.0F, 0U};
                return result;
            }
            if ((input.Pressed & B::A) != 0U) {
                if (menu.PinPopupCursor == 0) {
                    shared.Action = {true, AlbwMenuActionKind::DeletePin, 0.0F, 0.0F, 0U};
                } else {
                    shared.Action = {true, AlbwMenuActionKind::SetPinColor, 0.0F, 0.0F,
                                     static_cast<uint8_t>(menu.PinPopupCursor)};
                }
                return result;
            }
            if (pointerPressed) {
                const AlbwPinPopupLayout popup = AlbwComputePinPopupLayout(layout);
                for (int i = 0; i < 4; ++i) {
                    if (AlbwRectContains(popup.Buttons[static_cast<size_t>(i)], fingerX, fingerY)) {
                        menu.PinPopupCursor = i;
                        if (i == 0) {
                            shared.Action = {true, AlbwMenuActionKind::DeletePin, 0.0F, 0.0F, 0U};
                        } else {
                            shared.Action = {true, AlbwMenuActionKind::SetPinColor, 0.0F, 0.0F,
                                             static_cast<uint8_t>(i)};
                        }
                        return result;
                    }
                }
                if (!AlbwRectContains(popup.Card, fingerX, fingerY)) {
                    shared.Action = {true, AlbwMenuActionKind::ClosePinMenu, 0.0F, 0.0F, 0U};
                }
            }
            return result;
        }
        menu.PinPopupWasOpen = false;

        // Irene's Bell Fast Travel shortcut (Y or header Bell pill) seamlessly
        // enters Warp mode right inside our Native Map UI without closing it.
        const bool bellAvailable = !warpMode && outdoors && AlbwIsOverworld(snapshot.World) &&
                                   snapshot.Owns(AlbwInv::kBell);
        if (bellAvailable &&
            ((input.Pressed & B::Y) != 0U || (pointerPressed && AlbwRectContains(layout.BellPill, fingerX, fingerY)))) {
            menu.WarpOpenedFromMap = true;
            menu.WarpPending = true;
            menu.WarpPendingAt = input.Seconds;
            AlbwPlaceMapCursor(menu, snapshot, true);
            shared.Action = {true, AlbwMenuActionKind::OpenWarp, 0.0F, 0.0F, 0U};
            result.SuppressAutoModal = true;
            return result;
        }

        float moveX = input.StickX;
        float moveY = -input.StickY;
        if (std::fabs(moveX) < 0.08F && std::fabs(moveY) < 0.08F) {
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
        //   Map In (default R -> 3DS ZR)  : zoom in on MapCursor ONLY
        //   Map Out (default L -> 3DS ZL) : zoom out ONLY
        //   X                             : place a pin with needle tip dead-centre on MapCursor
        //   Hold A                        : direct player-driven pass-through touch
        if (outdoors && !warpMode && !touching && !menu.MapView.IsZoomTransition() && !shared.Action.Pending) {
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

        const bool warpConfirmPassA =
            warpMode && snapshot.WarpMapState == 2U && menu.WarpSelectedActive &&
            std::hypot(menu.MapCursorX - menu.WarpSelectedX, menu.MapCursorY - menu.WarpSelectedY) < 12.0F;
        if (warpConfirmPassA) {
            // In WarpMap cState_Selected (2) with cursor still on the chosen
            // Weather Vane, pass native A straight through so WarpMap confirms
            // flight immediately (0x439768); moving cursor away re-enables
            // pass-through touch to select another Weather Vane instead.
            result.SwallowButtons = kAllButtons & ~(B::A | B::B);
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

[[nodiscard]] inline StarboardCtr::TitleOverlayLowerPicture AlbwLowerPictureMode(
    const AlbwMenuShared& shared) noexcept {
    using Mode = StarboardCtr::TitleOverlayLowerPicture;
    const AlbwMenuState& menu = shared.Menu;
    if (menu.PictureHeld) {
        return Mode::Held;
    }
    return shared.Snapshot.PlayerValid && menu.MinimapEnabled && !menu.HideHud ? Mode::Fresh : Mode::AsShown;
}

[[nodiscard]] inline bool AlbwDungeonKeysHudVisible(const AlbwMenuShared& shared) noexcept {
    const AlbwMenuState& menu = shared.Menu;
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    const bool alive = snapshot.MaxHp == 0U || snapshot.Hp > 0U;
    const bool eventGrace =
        menu.EventGrace ||
        (snapshot.EventActive && !menu.EventDialogLatched && menu.InputSeconds > 0.0 &&
         (menu.InputSeconds - menu.SteadyAt < kAlbwMinimapGraceSeconds));
    return !menu.Open && !menu.CloseToMinimap && !menu.HideHud && snapshot.PlayerValid && alive &&
           (!snapshot.EventActive || eventGrace) && !menu.DialogVisible && !menu.LowerScreenShown &&
           (menu.LowerHudPresent || menu.LowerHudDebounced) && AlbwIsDungeon(snapshot.World) &&
           (snapshot.SmallKeys > 0U || snapshot.HasBossKey);
}

[[nodiscard]] inline bool AlbwWarpDialogHidden(const AlbwMenuShared& shared) noexcept {
    const AlbwMenuState& menu = shared.Menu;
    const bool warpMode = (menu.Tab == AlbwMenuTab::Map) && (shared.Snapshot.WarpActive || menu.WarpPending);
    return menu.Open && warpMode && (shared.Snapshot.WarpConfirmActive || menu.WarpConfirmedLatched);
}

[[nodiscard]] inline bool AlbwOverlayVisible(const AlbwMenuShared& shared) noexcept {
    if (AlbwWarpDialogHidden(shared)) {
        return false;
    }
    return shared.Menu.Open || shared.Menu.CloseToMinimap || AlbwMinimapUp(shared) ||
           AlbwDungeonKeysHudVisible(shared);
}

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
    const auto image = StarboardCtr::ReadTitleLayoutImage(archive, path, AlbwIconAtlas::kMaxIconExtent);
    if (!image.has_value() || image->Width == 0U || image->Height == 0U ||
        image->Width > AlbwIconAtlas::kMaxIconExtent || image->Height > AlbwIconAtlas::kMaxIconExtent) {
        return;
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
    uint64_t AssetGen = 0U;
    std::vector<uint8_t> Pixels;
    std::vector<AlbwIconAtlas::Entry> Entries;
    std::optional<AlbwLocalizedStrings> Strings;
    Standalone Wood{};
    Standalone CollectBg{};
    Standalone DecoCornerLT{};
    Standalone DecoCornerLB{};
};

inline AlbwIconAtlasStaging& IconAtlasStaging() noexcept {
    static AlbwIconAtlasStaging* staging = new AlbwIconAtlasStaging();
    return *staging;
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

inline void UploadStandaloneFrom(uint32_t& texKey, AlbwIconAtlasStaging::Standalone& src) {
    if (!src.Rgba8.empty() && src.Width > 0U && src.Height > 0U) {
        texKey = StarboardCtr::RegisterTitleOverlayTexture(texKey, src.Rgba8, src.Width, src.Height);
    }
    src = {};
}

// Decodes all menu/gear RomFS BFLIM icons and MSBT strings off the render thread
// so the very first Map (-) or Pause Menu (+) open has zero freeze.
inline void WarmMenuAssetsAsync(uint8_t regionCode = 0U, bool waitForReady = false) {
    AlbwIconAtlas& atlas = IconAtlas();
    const uint64_t gen = StarboardCtr::TitleOverlayAssetGeneration();
    if (atlas.Tried && atlas.AssetGen == gen) {
        return;
    }

    AlbwIconAtlasStaging& staging = IconAtlasStaging();
    auto adoptIfReady = [&](std::unique_lock<std::mutex>& lock) -> bool {
        if (!staging.Ready || staging.AssetGen != gen) {
            return false;
        }
        const uint32_t width = AlbwIconAtlas::kCell * AlbwIconAtlas::kColumns;
        const uint32_t height = AlbwIconAtlas::kCell * AlbwIconAtlas::kRowCount;
        std::vector<uint8_t> pixels = std::move(staging.Pixels);
        atlas.Entries = std::move(staging.Entries);
        std::optional<AlbwLocalizedStrings> loadedStrings = std::move(staging.Strings);
        AlbwIconAtlasStaging::Standalone wood = std::move(staging.Wood);
        AlbwIconAtlasStaging::Standalone collectBg = std::move(staging.CollectBg);
        AlbwIconAtlasStaging::Standalone decoLT = std::move(staging.DecoCornerLT);
        AlbwIconAtlasStaging::Standalone decoLB = std::move(staging.DecoCornerLB);
        staging.Ready = false;
        lock.unlock();

        if (loadedStrings.has_value()) {
            AdoptLocalizedStrings(std::move(*loadedStrings));
        }
        atlas.Tried = true;
        atlas.AssetGen = gen;
        UploadStandaloneFrom(atlas.WoodTex, wood);
        UploadStandaloneFrom(atlas.CollectBgTex, collectBg);
        UploadStandaloneFrom(atlas.DecoCornerLT, decoLT);
        UploadStandaloneFrom(atlas.DecoCornerLB, decoLB);
        if (!atlas.Entries.empty() && pixels.size() == static_cast<size_t>(width) * height * 4U) {
            atlas.Texture = StarboardCtr::RegisterTitleOverlayTexture(atlas.Texture, pixels, width, height);
        }
        return true;
    };

    std::unique_lock<std::mutex> lock(staging.Mutex);
    if (adoptIfReady(lock)) {
        return;
    }

    if (!staging.InFlight) {
        std::thread prevWorker = std::move(staging.Worker);
        staging.InFlight = true;
        staging.Ready = false;
        staging.AssetGen = gen;
        staging.Cancel.store(false, std::memory_order_relaxed);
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
                for (const std::string_view icon : {"II_KimoB32_00", "II_KimoP32_00", "II_KimoY32_00"}) {
                    if (cancelled()) break;
                    AddAtlasIcon(localAtlas, pixels, kItemArchive, icon);
                }
                AlbwIconAtlasStaging::Standalone wood{};
                if (!cancelled()) {
                    DecodeStandaloneTo(wood, kItemArchive, "timg/Wood128_01.bflim", 256U);
                }
                if (!cancelled()) {
                    AddAtlasIcon(localAtlas, pixels, kGameArchive, "II_Warp32_01");
                }
                for (const std::string_view icon : {"KeySmall_00", "KeyBoss_00"}) {
                    if (cancelled()) break;
                    AddAtlasIcon(localAtlas, pixels, kGameArchive, icon);
                }
                for (const std::string_view icon : {"DestinationIcon", "PinBalloonDeleteOn00", "PinBalloonRed01",
                                                    "PinBalloonBlue01", "PinBalloonYellow01"}) {
                    if (cancelled()) break;
                    AddAtlasIcon(localAtlas, pixels, kFieldArchive, icon);
                }

                static constexpr std::array<std::string_view, 43U> kCollectIcons{{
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
                    AddAtlasIcon(localAtlas, pixels, kGearArchive, icon);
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
                    st.Strings = std::move(loadedStrings);
                    st.Wood = std::move(wood);
                    st.CollectBg = std::move(collectBg);
                    st.DecoCornerLT = std::move(decoLT);
                    st.DecoCornerLB = std::move(decoLB);
                    st.AssetGen = gen;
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
        (void)adoptIfReady(lock);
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

[[nodiscard]] constexpr std::string_view ItemIcon(const AlbwMenuItemSpec& spec, uint8_t value) noexcept {
    return (spec.HasLv2 && value >= 3U) ? spec.UpgradedIcon
                                        : ((spec.HasRental && value == 1U) ? spec.RentedIcon : spec.Icon);
}

[[nodiscard]] inline const AlbwMenuItemSpec* FindItemSpec(uint8_t item) noexcept {
    for (const AlbwMenuItemSpec& spec : kAlbwMenuItems) {
        if (spec.Item == item) {
            return &spec;
        }
    }
    return nullptr;
}

// Nintendo-authentic ALBW palette: rich carved Hyrule wood, Triforce gold trim,
// warm parchment in carved stone bevels, royal crimson Collect board, and deep
// description cards inspired by Gm_MainSystemItemTutorialT / CollectTutorialT.
struct MenuPalette {
    uint32_t Dim = Rgba(6, 10, 8, 138);
    uint32_t Panel = Rgba(64, 40, 20, 248);
    uint32_t PanelInner = Rgba(50, 31, 15, 248);
    uint32_t PanelEdge = Rgba(230, 190, 92, 248);
    uint32_t PanelEdgeSoft = Rgba(212, 172, 82, 130);
    uint32_t PanelShade = Rgba(28, 16, 8, 224);
    uint32_t Wood = Rgba(94, 62, 32, 255);
    uint32_t WoodDark = Rgba(52, 34, 18, 252);
    uint32_t CardBg = Rgba(44, 28, 14, 246);
    uint32_t Stone = Rgba(196, 186, 158, 255);
    uint32_t StoneEdge = Rgba(118, 108, 84, 255);
    uint32_t Parchment = Rgba(202, 180, 126, 255);
    uint32_t ParchmentCell = Rgba(234, 218, 172, 255);
    uint32_t ParchmentSelected = Rgba(248, 236, 196, 255);
    uint32_t GearRed = Rgba(122, 24, 24, 255);
    uint32_t GearSlot = Rgba(74, 14, 16, 236);
    uint32_t GearSlotEmpty = Rgba(58, 12, 14, 192);
    uint32_t GearLine = Rgba(214, 156, 84, 176);
    uint32_t MapEdge = Rgba(226, 156, 62, 255);
    uint32_t BarText = Rgba(64, 38, 12, 255);
    uint32_t Accent = Rgba(255, 218, 72);
    uint32_t AccentEdge = Rgba(62, 34, 10);
    uint32_t Text = Rgba(252, 244, 220);
    uint32_t TextSoft = Rgba(216, 200, 168);
    uint32_t BadgeRented = Rgba(148, 66, 188, 242);
    uint32_t BadgeNice = Rgba(218, 166, 44, 246);
    uint32_t BadgeBottle = Rgba(54, 142, 172, 240);
};

inline void DrawCentredText(StarboardCtr::TitleOverlayCanvas& canvas, StarboardCtr::TitleOverlayFont font,
                            float size, float cx, float y, uint32_t colour, std::string_view text) {
    const auto measured = canvas.MeasureText(font, size, text);
    canvas.Text(font, size, cx - measured.W * 0.5F, y, colour, text);
}

inline void DrawDecoCorners(StarboardCtr::TitleOverlayCanvas& canvas, const StarboardCtr::TitleOverlayRect& r,
                            float cornerSize, float alpha = 0.85F) {
    const AlbwIconAtlas& atlas = IconAtlas();
    const uint32_t tint = Fade(Rgba(255, 240, 196, 255), alpha);
    if (atlas.DecoCornerLT != 0U) {
        canvas.Image(atlas.DecoCornerLT, {r.X, r.Y, cornerSize, cornerSize}, 0.0F, 0.0F, 1.0F, 1.0F, tint);
        canvas.Image(atlas.DecoCornerLT, {r.X + r.W - cornerSize, r.Y, cornerSize, cornerSize}, 1.0F, 0.0F, 0.0F,
                     1.0F, tint);
    }
    if (atlas.DecoCornerLB != 0U) {
        canvas.Image(atlas.DecoCornerLB, {r.X, r.Y + r.H - cornerSize, cornerSize, cornerSize}, 0.0F, 0.0F, 1.0F,
                     1.0F, tint);
        canvas.Image(atlas.DecoCornerLB, {r.X + r.W - cornerSize, r.Y + r.H - cornerSize, cornerSize, cornerSize},
                     1.0F, 0.0F, 0.0F, 1.0F, tint);
    }
}

inline void DrawWoodFill(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                         const StarboardCtr::TitleOverlayRect& rect, float rounding, float s) {
    canvas.FillRect(rect, palette.Wood, rounding);
    const AlbwIconAtlas& atlas = IconAtlas();
    if (atlas.WoodTex != 0U) {
        const float pad = 2.0F * s;
        canvas.Image(atlas.WoodTex, {rect.X + pad, rect.Y + pad, std::max(1.0F, rect.W - pad * 2.0F),
                                     std::max(1.0F, rect.H - pad * 2.0F)},
                     0.0F, 0.0F, 1.0F, 1.0F, Rgba(210, 175, 130, 68));
    }
}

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
    const float grow = (2.5F + 2.5F * pulse) * s;
    const StarboardCtr::TitleOverlayRect around{cell.X - grow, cell.Y - grow, cell.W + grow * 2.0F,
                                                cell.H + grow * 2.0F};
    const float length = std::min(cell.W, cell.H) * 0.30F;
    const float edge = 2.0F * s;
    DrawBrackets(canvas, {around.X - edge, around.Y - edge, around.W + edge * 2.0F, around.H + edge * 2.0F},
                 palette.AccentEdge, length + edge * 2.0F, 4.5F * s + edge * 2.0F);
    DrawBrackets(canvas, around, palette.Accent, length, 4.5F * s);
}

inline void DrawRupees(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette, uint16_t rupees,
                       float x, float cy, float s) {
    char text[16];
    std::snprintf(text, sizeof(text), "%u", static_cast<unsigned>(rupees));
    const bool icon = DrawIcon(canvas, "CIS_Rupee_00", x + 15.0F * s, cy, 32.0F * s);
    canvas.Text(StarboardCtr::TitleOverlayFont::Title, 24.0F * s, x + (icon ? 35.0F : 0.0F) * s, cy - 14.0F * s,
                palette.Text, text);
}

inline void DrawSlotBox(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette, uint32_t button,
                        uint8_t item, const AlbwGuestSnapshot& snapshot, float x, float y, float size,
                        bool available) {
    canvas.FillRect({x, y, size, size}, Fade(palette.ParchmentCell, available ? 1.0F : 0.38F), size * 0.16F);
    canvas.StrokeRect({x, y, size, size}, available ? palette.PanelEdge : palette.StoneEdge, size * 0.16F,
                      std::max(2.0F, size * 0.032F));
    const AlbwMenuItemSpec* spec = available && item != AlbwInv::kNone ? FindItemSpec(item) : nullptr;
    if (spec != nullptr) {
        const uint8_t value = item < snapshot.Inventory.size() ? snapshot.Inventory[item] : 2U;
        const AlbwBottleContent* bottle = AlbwBottleContentFor(snapshot, item);
        const float icx = x + size * 0.54F;
        const float icy = y + size * 0.56F;
        const float isz = size * 0.68F;
        if (bottle == nullptr || !DrawIcon(canvas, bottle->Icon, icx, icy, isz)) {
            (void)DrawIcon(canvas, ItemIcon(*spec, value == 0U ? 2U : value), icx, icy, isz);
        }
    }
    canvas.ButtonGlyph(button, x + size * 0.16F, y + size * 0.16F, size * 0.30F, available ? 1.0F : 0.40F);
}

inline void DrawHeaderPill(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                           const StarboardCtr::TitleOverlayRect& rect, uint32_t button, std::string_view label,
                           float s, std::string_view iconName = {}) {
    canvas.FillRect(rect, palette.WoodDark, rect.H * 0.5F);
    canvas.StrokeRect(rect, palette.PanelEdgeSoft, rect.H * 0.5F, 1.5F * s);
    const float cy = rect.Y + rect.H * 0.5F;
    float tx = rect.X + 18.0F * s;
    canvas.ButtonGlyph(button, tx, cy, 24.0F * s);
    tx += 18.0F * s;
    if (!iconName.empty() && DrawIcon(canvas, iconName, tx + 10.0F * s, cy, 22.0F * s)) {
        tx += 24.0F * s;
    }
    canvas.Text(StarboardCtr::TitleOverlayFont::Title, 19.0F * s, tx, cy - 11.5F * s, palette.Text, label);
}

inline void DrawItemsTab(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                         const AlbwMenuShared& shared, const StarboardCtr::TitleOverlayRect& body, float s,
                         double seconds) {
    using StarboardCtr::TitleOverlayFont;
    namespace B = StarboardCtr::TitleOverlayButton;
    const AlbwMenuState& menu = shared.Menu;
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    const AlbwLocalizedStrings& strings = LocalizedStrings();

    // Left (~63%): Authentic carved-stone & warm parchment 5x4 item grid.
    const float columnWidth = std::round(std::min(378.0F * s, body.W * 0.355F));
    const float gap = 14.0F * s;
    const StarboardCtr::TitleOverlayRect grid{body.X, body.Y, body.W - columnWidth - gap, body.H};
    canvas.FillRect(grid, palette.Stone, 14.0F * s);
    canvas.StrokeRect(grid, palette.StoneEdge, 14.0F * s, 2.5F * s);
    const float inset = 11.0F * s;
    const StarboardCtr::TitleOverlayRect inner{grid.X + inset, grid.Y + inset, grid.W - inset * 2.0F,
                                               grid.H - inset * 2.0F};
    canvas.FillRect(inner, palette.Parchment, 8.0F * s);
    const float line = 3.0F * s;
    const float cellW = (inner.W - line * static_cast<float>(kAlbwMenuColumns + 1)) /
                        static_cast<float>(kAlbwMenuColumns);
    const float cellH = (inner.H - line * static_cast<float>(kAlbwMenuRows + 1)) / static_cast<float>(kAlbwMenuRows);
    const float iconSize = std::min(cellW, cellH) * 0.78F;
    StarboardCtr::TitleOverlayRect cursorCell{};
    for (int index = 0; index < kAlbwMenuCells; ++index) {
        const AlbwMenuItemSpec& spec = kAlbwMenuItems[static_cast<size_t>(index)];
        const float x = inner.X + line + static_cast<float>(index % kAlbwMenuColumns) * (cellW + line);
        const float y = inner.Y + line + static_cast<float>(index / kAlbwMenuColumns) * (cellH + line);
        const uint8_t value = spec.Item < snapshot.Inventory.size() ? snapshot.Inventory[spec.Item] : 0U;
        const bool owned = spec.Item != AlbwInv::kNone && value != 0U;
        const bool selected = (index == menu.Cursor);
        canvas.FillRect({x, y, cellW, cellH}, selected ? palette.ParchmentSelected : palette.ParchmentCell, 6.0F * s);
        if (owned) {
            const AlbwBottleContent* bottle = AlbwBottleContentFor(snapshot, spec.Item);
            const bool bottleDrawn =
                bottle != nullptr && DrawIcon(canvas, bottle->Icon, x + cellW * 0.5F, y + cellH * 0.5F, iconSize);
            if (!bottleDrawn && !DrawIcon(canvas, ItemIcon(spec, value), x + cellW * 0.5F, y + cellH * 0.5F, iconSize)) {
                DrawCentredText(canvas, TitleOverlayFont::Text, 14.0F * s, x + cellW * 0.5F, y + cellH * 0.40F,
                                palette.BarText, value >= 3U ? spec.UpgradedName : spec.Name);
            }
            // Subtle Rented / Nice corner tag so status reads at a glance.
            if (spec.HasRental && value == 1U) {
                canvas.FillCircle(x + 13.0F * s, y + 13.0F * s, 6.5F * s, palette.BadgeRented);
                canvas.StrokeCircle(x + 13.0F * s, y + 13.0F * s, 6.5F * s, palette.Text, 1.2F * s);
            } else if (spec.HasLv2 && value >= 3U) {
                canvas.FillCircle(x + 13.0F * s, y + 13.0F * s, 6.5F * s, palette.BadgeNice);
                canvas.StrokeCircle(x + 13.0F * s, y + 13.0F * s, 6.5F * s, palette.AccentEdge, 1.2F * s);
            }
            if (menu.ShownY == spec.Item) {
                canvas.ButtonGlyph(B::Y, x + cellW - 16.0F * s, y + 16.0F * s, 26.0F * s);
            } else if (menu.ShownX == spec.Item) {
                canvas.ButtonGlyph(B::X, x + cellW - 16.0F * s, y + 16.0F * s, 26.0F * s);
            }
        }
        if (selected) {
            cursorCell = {x, y, cellW, cellH};
        }
    }
    if (cursorCell.W > 0.0F) {
        DrawCursor(canvas, palette, cursorCell, s, seconds);
    }

    // Right (~35%): Carved wood sidebar with Rupees, Y/X slots, and the
    // Nintendo-styled MSBT Description Card.
    const StarboardCtr::TitleOverlayRect column{body.X + body.W - columnWidth, body.Y, columnWidth, body.H};
    DrawWoodFill(canvas, palette, column, 14.0F * s, s);
    canvas.StrokeRect(column, palette.PanelEdgeSoft, 14.0F * s, 1.8F * s);

    const float colPad = 16.0F * s;
    DrawRupees(canvas, palette, snapshot.Rupees, column.X + colPad, column.Y + 30.0F * s, s);
    const float slot = std::round(std::min(108.0F * s, (column.W - colPad * 2.0F - 18.0F * s) * 0.5F));
    const float slotsTotal = slot * 2.0F + 18.0F * s;
    const float slotX = column.X + (column.W - slotsTotal) * 0.5F;
    const float slotY = column.Y + 56.0F * s;
    DrawSlotBox(canvas, palette, B::Y, menu.ShownY, snapshot, slotX, slotY, slot, true);
    DrawSlotBox(canvas, palette, B::X, menu.ShownX, snapshot, slotX + slot + 18.0F * s, slotY, slot,
                snapshot.XUnlocked());

    // Framed MSBT Description Card (inspired by Gm_MainSystemItemTutorialT).
    const float cardY = slotY + slot + 18.0F * s;
    const StarboardCtr::TitleOverlayRect card{column.X + colPad, cardY, column.W - colPad * 2.0F,
                                              column.Y + column.H - colPad - cardY};
    canvas.FillRect(card, palette.CardBg, 12.0F * s);
    canvas.StrokeRect(card, palette.PanelEdge, 12.0F * s, 2.0F * s);
    DrawDecoCorners(canvas, card, 20.0F * s, 0.72F);

    const AlbwMenuItemSpec& curSpec = kAlbwMenuItems[static_cast<size_t>(std::clamp(menu.Cursor, 0, kAlbwMenuCells - 1))];
    const AlbwItemDisplayInfo info = AlbwResolveItemDisplay(snapshot, curSpec, strings);
    if (info.Owned) {
        const float iconBox = 64.0F * s;
        const float iconCx = card.X + 16.0F * s + iconBox * 0.5F;
        const float iconCy = card.Y + 18.0F * s + iconBox * 0.5F;
        canvas.FillRect({card.X + 14.0F * s, card.Y + 16.0F * s, iconBox, iconBox},
                        Fade(palette.Wood, 0.85F), 10.0F * s);
        canvas.StrokeRect({card.X + 14.0F * s, card.Y + 16.0F * s, iconBox, iconBox},
                          palette.PanelEdgeSoft, 10.0F * s, 1.5F * s);
        (void)DrawIcon(canvas, info.Icon, iconCx, iconCy, iconBox * 0.84F);

        const float titleX = card.X + 26.0F * s + iconBox;
        const float titleW = card.X + card.W - 14.0F * s - titleX;
        canvas.Text(TitleOverlayFont::Title, 21.0F * s, titleX, card.Y + 18.0F * s, palette.Accent, info.Name, titleW);

        if (info.Badge != AlbwItemBadge::None) {
            std::string_view badgeText = "Bottle";
            uint32_t badgeCol = palette.BadgeBottle;
            if (info.Badge == AlbwItemBadge::Rented) {
                badgeText = "Rented";
                badgeCol = palette.BadgeRented;
            } else if (info.Badge == AlbwItemBadge::Upgraded) {
                badgeText = "Upgraded";
                badgeCol = palette.BadgeNice;
            }
            const float bw = canvas.MeasureText(TitleOverlayFont::Text, 14.0F * s, badgeText).W + 18.0F * s;
            const StarboardCtr::TitleOverlayRect pill{titleX, card.Y + 52.0F * s, bw, 22.0F * s};
            canvas.FillRect(pill, badgeCol, 11.0F * s);
            DrawCentredText(canvas, TitleOverlayFont::Text, 14.0F * s, pill.X + pill.W * 0.5F, pill.Y + 3.0F * s,
                            info.Badge == AlbwItemBadge::Upgraded ? palette.BarText : palette.Text, badgeText);
        }

        const float divY = card.Y + 92.0F * s;
        canvas.FillRect({card.X + 16.0F * s, divY, card.W - 32.0F * s, 1.5F * s}, palette.PanelEdgeSoft);
        if (!info.Description.empty()) {
            const std::string desc = AlbwFormatBoundButtonTokens(info.Description, menu);
            canvas.Text(TitleOverlayFont::Text, 17.0F * s, card.X + 16.0F * s, divY + 12.0F * s, palette.Text,
                        desc, card.W - 32.0F * s);
        }
    } else {
        const std::string_view prompt =
            !strings.BannerItems.empty() ? std::string_view(strings.BannerItems) : std::string_view("Equip your items.");
        DrawCentredText(canvas, TitleOverlayFont::Title, 20.0F * s, card.X + card.W * 0.5F,
                        card.Y + card.H * 0.44F, palette.TextSoft, prompt);
    }
}

inline void DrawGearTab(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                        const AlbwMenuShared& shared, const StarboardCtr::TitleOverlayRect& body, float s,
                        double seconds) {
    using StarboardCtr::TitleOverlayFont;
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    const AlbwLocalizedStrings& strings = LocalizedStrings();
    const int selected = std::clamp(shared.Menu.GearCursor, 0, kAlbwCollectSlotCount - 1);

    // Cohesive Switch-remake widescreen split matching the Items tab:
    // Left (~65%): Authentic unstretched 320:214 crimson Collect board (CIS_Base_00)
    //              with every icon pixel-aligned to Gm_MainSystemCollectContentsB.bflyt.
    // Right (~35%): Carved wood sidebar with framed MSBT Description Card.
    const float columnGap = 18.0F * s;
    const float columnWidth = std::round(std::clamp(body.W * 0.335F, 320.0F * s, 396.0F * s));
    const float boardW = body.W - columnWidth - columnGap;
    const StarboardCtr::TitleOverlayRect board{body.X, body.Y, boardW, body.H};

    canvas.FillRect(board, palette.GearRed, 14.0F * s);

    // Fit CIS_Base_00 (320x214) cleanly inside the left board with zero distortion.
    const float innerPad = 6.0F * s;
    const float availW = std::max(1.0F, board.W - innerPad * 2.0F);
    const float availH = std::max(1.0F, board.H - innerPad * 2.0F);
    const float px = std::min(availW / 320.0F, availH / 214.0F);
    const float artW = std::round(320.0F * px);
    const float artH = std::round(214.0F * px);
    const StarboardCtr::TitleOverlayRect art{
        std::round(board.X + (board.W - artW) * 0.5F),
        std::round(board.Y + (board.H - artH) * 0.5F),
        artW,
        artH,
    };

    const AlbwIconAtlas& atlas = IconAtlas();
    if (atlas.CollectBgTex != 0U) {
        canvas.Image(atlas.CollectBgTex, art, 0.0F, 0.0F, 1.0F, 1.0F, Rgba(255, 250, 246, 252));
    }
    canvas.StrokeRect(board, palette.PanelEdge, 14.0F * s, 2.2F * s);
    DrawDecoCorners(canvas, board, 24.0F * s, 0.85F);

    StarboardCtr::TitleOverlayRect cursorCell{};
    AlbwCollectSlotInfo selectedInfo{};

    for (int i = 0; i < kAlbwCollectSlotCount; ++i) {
        const AlbwCollectSlotInfo slot = AlbwResolveCollectSlot(snapshot, i);
        const auto [u, v] = kAlbwCollectSlotAnchors[static_cast<size_t>(i)];
        const float cx = art.X + art.W * u;
        const float cy = art.Y + art.H * v;
        float w = 0.0F;
        float h = 0.0F;
        if (slot.Zone == AlbwCollectZone::GearGrid) {
            w = std::round((i < 3 ? 42.0F : 40.0F) * px);
            h = std::round((i < 3 ? 42.0F : 36.0F) * px);
        } else if (slot.Zone == AlbwCollectZone::Pendant) {
            w = std::round(36.0F * px);
            h = std::round(36.0F * px);
        } else if (slot.Zone == AlbwCollectZone::Sage) {
            w = std::round(40.0F * px);
            h = std::round(44.0F * px);
        } else {
            w = std::round((i == 19 ? 46.0F : 34.5F) * px);
            h = std::round((i == 19 ? 42.0F : 16.0F) * px);
        }
        const StarboardCtr::TitleOverlayRect cell{std::round(cx - w * 0.5F), std::round(cy - h * 0.5F), w, h};
        const bool isSel = (i == selected);

        if (slot.Visible) {
            if (slot.Zone == AlbwCollectZone::Counter) {
                char num[16];
                if (i == 19) {
                    const float iconSz = std::round(20.0F * px);
                    (void)DrawIcon(canvas, slot.Icon, cx, cy - 7.5F * px, iconSz);
                    std::snprintf(num, sizeof(num), "%u/4", static_cast<unsigned>(slot.CounterValue));
                    const float numSz = std::max(13.5F * s, 10.5F * px);
                    DrawCentredText(canvas, TitleOverlayFont::Title, numSz, cx + 1.0F * s, cy + 4.0F * px,
                                    Rgba(22, 8, 6, 210), num);
                    DrawCentredText(canvas, TitleOverlayFont::Title, numSz, cx, cy + 3.0F * px, palette.Text, num);
                } else {
                    // Fit Rupees and material counters dead-centre horizontally
                    // and vertically inside the octagonal capsule wells on CIS_Base_00.
                    // Counter sprites carry transparent horizontal padding inside their
                    // square textures (especially the narrow Rupee), so centre using the
                    // visible glyph width rather than the padded quad width.
                    std::snprintf(num, sizeof(num), "%u", static_cast<unsigned>(slot.CounterValue));
                    const float iconSz = std::round(11.0F * px);
                    float iconW = iconSz;
                    if (const AlbwIconAtlas::Entry* entry = atlas.Find(slot.Icon);
                        entry != nullptr && entry->Width > 0U && entry->Height > 0U) {
                        const float longest = static_cast<float>(std::max(entry->Width, entry->Height));
                        iconW = iconSz * static_cast<float>(entry->Width) / longest;
                    }
                    const float visualIconW = (i == 20) ? (iconW * 0.56F) : (iconW * 0.78F);
                    const float numSz = std::max(10.0F * s, 8.2F * px);
                    const auto measured = canvas.MeasureText(TitleOverlayFont::Title, numSz, num);
                    const float textW = measured.W;
                    const float textH = (measured.H > 0.0F) ? measured.H : numSz;
                    const float gap = 2.2F * px;
                    const float totalW = visualIconW + gap + textW;
                    const float startX = cx - totalW * 0.5F;
                    const float textX = startX + visualIconW + gap;
                    const float iconY = (i == 20) ? (cy + 0.9F * px) : cy;
                    const float textY = cy - textH * 0.50F;
                    (void)DrawIcon(canvas, slot.Icon, startX + visualIconW * 0.5F, iconY, iconSz);
                    canvas.Text(TitleOverlayFont::Title, numSz, textX + 1.0F * s, textY + 1.0F * s,
                                Rgba(22, 8, 6, 210), num);
                    canvas.Text(TitleOverlayFont::Title, numSz, textX, textY, palette.Text, num);
                }
            } else {
                const float iconSz = (slot.Zone == AlbwCollectZone::GearGrid)
                                         ? (i < 3 ? 40.0F * px : 35.0F * px)
                                         : ((slot.Zone == AlbwCollectZone::Pendant) ? 33.0F * px : 38.0F * px);
                if (!DrawIcon(canvas, slot.Icon, cx, cy, iconSz)) {
                    DrawCentredText(canvas, TitleOverlayFont::Text, 12.0F * s, cx, cy - 7.0F * s, palette.Text,
                                    slot.FallbackName);
                }
                if (slot.ShowGreatSpinBadge) {
                    (void)DrawIcon(canvas, "CIS_PowerUpSword_00", cx - 13.0F * px, cy - 14.0F * px, 17.0F * px);
                }
            }
        }
        if (isSel) {
            cursorCell = cell;
            selectedInfo = slot;
        }
    }

    if (cursorCell.W > 0.0F) {
        DrawCursor(canvas, palette, cursorCell, s, seconds);
    }

    // Right (~35%): Carved wood sidebar + Nintendo-styled MSBT Description Card.
    const StarboardCtr::TitleOverlayRect column{body.X + body.W - columnWidth, body.Y, columnWidth, body.H};
    DrawWoodFill(canvas, palette, column, 14.0F * s, s);
    canvas.StrokeRect(column, palette.PanelEdgeSoft, 14.0F * s, 1.8F * s);

    const float colPad = 16.0F * s;
    const StarboardCtr::TitleOverlayRect card{column.X + colPad, column.Y + colPad, column.W - colPad * 2.0F,
                                              column.H - colPad * 2.0F};
    canvas.FillRect(card, palette.CardBg, 12.0F * s);
    canvas.StrokeRect(card, palette.PanelEdge, 12.0F * s, 2.0F * s);
    DrawDecoCorners(canvas, card, 20.0F * s, 0.72F);

    if (selectedInfo.Visible) {
        const bool isSage = (selectedInfo.Zone == AlbwCollectZone::Sage);
        const float boxH = std::round((isSage ? 124.0F : 96.0F) * s);
        const float boxW = std::round(isSage ? boxH * 0.80F : boxH);
        const StarboardCtr::TitleOverlayRect preview{
            std::round(card.X + (card.W - boxW) * 0.5F),
            card.Y + 22.0F * s,
            boxW,
            boxH,
        };
        canvas.FillRect(preview, Fade(palette.GearRed, 0.78F), 12.0F * s);
        canvas.StrokeRect(preview, palette.PanelEdgeSoft, 12.0F * s, 1.8F * s);
        (void)DrawIcon(canvas, selectedInfo.DetailIcon, preview.X + preview.W * 0.5F, preview.Y + preview.H * 0.5F,
                       std::min(preview.W, preview.H) * 0.86F);
        if (selectedInfo.ShowGreatSpinBadge) {
            (void)DrawIcon(canvas, "CIS_PowerUpSword_00", preview.X + 20.0F * s, preview.Y + 20.0F * s, 28.0F * s);
        }

        const float titleY = preview.Y + preview.H + 16.0F * s;
        const std::string_view title = strings.GearText(selectedInfo.NameLabel, selectedInfo.FallbackName);
        DrawCentredText(canvas, TitleOverlayFont::Title, 23.0F * s, card.X + card.W * 0.5F, titleY, palette.Accent,
                        title);

        // Optional crisp status pill for counters / Great Spin / Rescued Sages.
        float divY = titleY + 36.0F * s;
        char badgeBuf[32] = {};
        std::string_view badgeText;
        uint32_t badgeCol = palette.Wood;
        if (selectedInfo.HasCounter) {
            if (selected == 19) {
                std::snprintf(badgeBuf, sizeof(badgeBuf), "%u / 4 Pieces",
                              static_cast<unsigned>(selectedInfo.CounterValue));
            } else if (selected == 21) {
                std::snprintf(badgeBuf, sizeof(badgeBuf), "%u / 100 Found",
                              static_cast<unsigned>(selectedInfo.CounterValue));
            } else {
                std::snprintf(badgeBuf, sizeof(badgeBuf), "Held: %u", static_cast<unsigned>(selectedInfo.CounterValue));
            }
            badgeText = badgeBuf;
        } else if (selectedInfo.ShowGreatSpinBadge) {
            badgeText = "Great Spin Learned";
            badgeCol = palette.BadgeNice;
        } else if (isSage) {
            badgeText = "Sage Rescued";
            badgeCol = palette.BadgeBottle;
        }
        if (!badgeText.empty()) {
            const float bw = canvas.MeasureText(TitleOverlayFont::Text, 14.0F * s, badgeText).W + 20.0F * s;
            const StarboardCtr::TitleOverlayRect pill{
                std::round(card.X + (card.W - bw) * 0.5F),
                titleY + 34.0F * s,
                bw,
                24.0F * s,
            };
            canvas.FillRect(pill, badgeCol, 12.0F * s);
            canvas.StrokeRect(pill, palette.PanelEdgeSoft, 12.0F * s, 1.2F * s);
            DrawCentredText(canvas, TitleOverlayFont::Text, 14.0F * s, pill.X + pill.W * 0.5F, pill.Y + 4.0F * s,
                            selectedInfo.ShowGreatSpinBadge ? palette.BarText : palette.Text, badgeText);
            divY = pill.Y + pill.H + 14.0F * s;
        }

        canvas.FillRect({card.X + 18.0F * s, divY, card.W - 36.0F * s, 1.5F * s}, palette.PanelEdgeSoft);

        std::string_view rawDesc = strings.GearText(selectedInfo.DescLabel, "");
        if (!rawDesc.empty()) {
            std::string desc = selectedInfo.FormatMaiamaiHeld
                                   ? AlbwLocalizedStrings::FormatCount(rawDesc, snapshot.MaiamaisHeld)
                                   : std::string(rawDesc);
            desc = AlbwFormatBoundButtonTokens(desc, shared.Menu);
            canvas.Text(TitleOverlayFont::Text, 17.5F * s, card.X + 18.0F * s, divY + 14.0F * s, palette.Text, desc,
                        card.W - 36.0F * s);
        }
    } else {
        const std::string_view prompt =
            !strings.BannerGear.empty() ? std::string_view(strings.BannerGear) : std::string_view("View your gear.");
        DrawCentredText(canvas, TitleOverlayFont::Title, 21.0F * s, card.X + card.W * 0.5F,
                        card.Y + card.H * 0.46F, palette.TextSoft, prompt);
    }
}

inline void DrawSystemTab(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                          const AlbwMenuShared& shared, const AlbwMenuLayout& layout, float s, double seconds) {
    using StarboardCtr::TitleOverlayFont;
    const StarboardCtr::TitleOverlayRect& body = layout.Body;
    DrawWoodFill(canvas, palette, body, 14.0F * s, s);
    canvas.StrokeRect(body, palette.PanelEdgeSoft, 14.0F * s, 2.0F * s);
    DrawDecoCorners(canvas, body, 26.0F * s, 0.78F);

    static constexpr std::array<std::string_view, kAlbwSystemOptionCount> kOptions{{
        "Continue",
        "Settings",
        "Return to Title",
    }};

    const int selected = std::clamp(shared.Menu.SystemCursor, 0, kAlbwSystemOptionCount - 1);
    for (int i = 0; i < kAlbwSystemOptionCount; ++i) {
        const auto& card = layout.SystemCards[static_cast<size_t>(i)];
        const bool isSel = (i == selected);
        canvas.FillRect(card, isSel ? palette.CardBg : palette.WoodDark, 14.0F * s);
        canvas.StrokeRect(card, isSel ? palette.Accent : palette.PanelEdgeSoft, 14.0F * s,
                          isSel ? 2.5F * s : 1.5F * s);
        const float fontSize = 25.0F * s;
        const float textH = canvas.MeasureText(TitleOverlayFont::Title, fontSize, kOptions[static_cast<size_t>(i)]).H;
        const float textY = card.Y + (card.H - textH) * 0.5F;
        DrawCentredText(canvas, TitleOverlayFont::Title, fontSize, card.X + card.W * 0.5F, textY,
                        isSel ? palette.Accent : palette.Text, kOptions[static_cast<size_t>(i)]);
        if (isSel) {
            DrawCursor(canvas, palette, card, s, seconds);
        }
    }
}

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

// A canvas wrapper for smooth corner-minimap <-> full-map flight transitions,
// supporting an explicit 4-component ScreenRegion target so 1:1 round minimap
// morphs smoothly into the wider MapRect with zero aspect jump.
class FlightCanvas final : public StarboardCtr::TitleOverlayCanvas {
  public:
    FlightCanvas(StarboardCtr::TitleOverlayCanvas& inner, float scale, float offsetX, float offsetY, float alpha,
                 bool round, const StarboardCtr::TitleOverlayRect* screenTargetOverride = nullptr) noexcept
        : mInner(inner), mScale(scale), mOffsetX(offsetX), mOffsetY(offsetY), mAlpha(alpha), mRound(round),
          mScreenTargetOverride(screenTargetOverride) {}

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
    void ScreenRegion(const StarboardCtr::TitleOverlayScreenRegion& region) override {
        StarboardCtr::TitleOverlayScreenRegion moved = region;
        moved.Target = (mScreenTargetOverride != nullptr) ? *mScreenTargetOverride : Rect(region.Target);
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
    const StarboardCtr::TitleOverlayRect* mScreenTargetOverride;
};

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
                      palette.MapEdge, 0.0F, 5.0F * s);
    canvas.StrokeRect({target.X - 6.0F * s, target.Y - 6.0F * s, target.W + 12.0F * s, target.H + 12.0F * s},
                      palette.PanelShade, 0.0F, 1.5F * s);
}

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
    const auto shown = [&](float mapX, float mapY) noexcept {
        return mapX >= layout.MapCrop.Left && mapX <= layout.MapCrop.Right && mapY >= layout.MapCrop.Top &&
               mapY <= layout.MapCrop.Bottom;
    };
    const bool warpMode = shared.Snapshot.WarpActive || menu.WarpPending;
    if (!warpMode && !AlbwIsDungeon(shared.Snapshot.World)) {
        const float zoomX = static_cast<float>(kAlbwMapZoomX) + 17.0F;
        const float zoomY = static_cast<float>(kAlbwMapZoomY) + 15.0F;
        const float pinX = static_cast<float>(kAlbwMapPinHolderX) - 12.0F;
        const float pinY = static_cast<float>(kAlbwMapPinHolderY) + 24.0F;
        if (shown(zoomX, zoomY)) {
            canvas.ButtonGlyph(menu.MapView.Zoomed() ? menu.ZoomOutGlyph : menu.ZoomInGlyph,
                               toX(zoomX), toY(zoomY), 26.0F * s);
        }
        if (shown(pinX, pinY)) {
            canvas.ButtonGlyph(B::X, toX(pinX), toY(pinY), 26.0F * s);
        }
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

inline void DrawMenu(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMenuShared& shared, double seconds,
                     const AlbwMapCrop* flightCrop = nullptr, float reach = 0.0F) {
    using StarboardCtr::TitleOverlayFont;
    namespace B = StarboardCtr::TitleOverlayButton;
    const MenuPalette palette{};
    const AlbwMenuState& menu = shared.Menu;
    const float width = canvas.Width();
    const float height = canvas.Height();
    const float s = height / 720.0F;
    EnsureIconAtlas(shared.Snapshot.Region,
                    menu.Tab == AlbwMenuTab::Items || menu.Tab == AlbwMenuTab::Gear);

    const bool warpMode = (menu.Tab == AlbwMenuTab::Map) && (shared.Snapshot.WarpActive || menu.WarpPending);
    if (warpMode && (shared.Snapshot.WarpConfirmActive || menu.WarpConfirmedLatched)) {
        return;
    }
    AlbwMenuLayout layout = AlbwComputeMenuLayout(width, height, shared.Snapshot.World, menu.Tab, warpMode);
    if (flightCrop != nullptr) {
        layout.MapCrop = *flightCrop;
    }
    const StarboardCtr::TitleOverlayRect& panel = layout.Panel;
    const StarboardCtr::TitleOverlayRect& body = layout.Body;

    if (menu.Tab == AlbwMenuTab::Map) {
        const float mapX = layout.MapRect.X;
        const float mapY = layout.MapRect.Y;
        const float mapRight = mapX + layout.MapRect.W;
        const float mapBottom = mapY + layout.MapRect.H;
        // During Fast Travel, use an opaque dark backdrop outside the panel so
        // ALBW's upper-screen 4:3 warp scrim never peeks through the margins.
        const uint32_t dimCol = warpMode ? Rgba(8, 12, 10, 242) : palette.Dim;
        FillAround(canvas, dimCol, layout.MapRect, width, height, reach);
        namespace Corner = StarboardCtr::TitleOverlayCorner;
        canvas.FillRectCorners({panel.X, panel.Y, panel.W, mapY - panel.Y}, palette.Panel, 18.0F * s, Corner::Top);
        canvas.FillRectCorners({panel.X, mapBottom, panel.W, panel.Y + panel.H - mapBottom}, palette.Panel,
                               18.0F * s, Corner::Bottom);
        canvas.FillRect({panel.X, mapY, mapX - panel.X, layout.MapRect.H}, palette.Panel);
        canvas.FillRect({mapRight, mapY, panel.X + panel.W - mapRight, layout.MapRect.H}, palette.Panel);
    } else {
        canvas.FillRect({0.0F, 0.0F, width, height}, palette.Dim);
        canvas.FillRect(panel, palette.Panel, 18.0F * s);
        const AlbwIconAtlas& atlas = IconAtlas();
        if (atlas.WoodTex != 0U) {
            canvas.Image(atlas.WoodTex, {panel.X + 4.0F * s, panel.Y + 4.0F * s, panel.W - 8.0F * s, panel.H - 8.0F * s},
                         0.0F, 0.0F, 1.0F, 1.0F, Rgba(180, 140, 95, 42));
        }
    }
    canvas.StrokeRect(panel, palette.PanelEdge, 18.0F * s, 3.0F * s);
    canvas.StrokeRect({panel.X + 5.0F * s, panel.Y + 5.0F * s, panel.W - 10.0F * s, panel.H - 10.0F * s},
                      palette.PanelShade, 14.0F * s, 1.5F * s);

    // Header bar.
    const bool warpVaneSelected = warpMode && shared.Snapshot.WarpMapState == 2U;
    DrawHeaderPill(canvas, palette, layout.ClosePill, B::B, warpMode ? "Cancel" : "Close", s);
    if (menu.Tab == AlbwMenuTab::Map) {
        if (warpMode) {
            const float titleCx = panel.X + panel.W * 0.5F;
            const auto measured = canvas.MeasureText(TitleOverlayFont::Title, 24.0F * s, "Fast Travel");
            (void)DrawIcon(canvas, "II_Warp32_01", titleCx - measured.W * 0.5F - 20.0F * s,
                           layout.ClosePill.Y + layout.ClosePill.H * 0.5F, 26.0F * s);
            DrawCentredText(canvas, TitleOverlayFont::Title, 24.0F * s, titleCx + 10.0F * s,
                            layout.ClosePill.Y + 3.0F * s, palette.Accent, "Fast Travel");
        } else {
            DrawCentredText(canvas, TitleOverlayFont::Title, 24.0F * s, panel.X + panel.W * 0.5F,
                            layout.ClosePill.Y + 3.0F * s, palette.Accent, "Map");
            DrawHeaderPill(canvas, palette, layout.SwitchPill, B::Plus, "Menu", s);
            if (AlbwIsOverworld(shared.Snapshot.World) && shared.Snapshot.Owns(AlbwInv::kBell)) {
                DrawHeaderPill(canvas, palette, layout.BellPill, B::Y, "Fast Travel", s, "II_Warp32_01");
            }
        }
    } else {
        static constexpr std::array<std::string_view, 3U> kPauseTabs{"Items", "Gear", "System"};
        const float pillH = layout.PauseTabs[0].H;
        const float tabY = layout.PauseTabs[0].Y;
        const float tabsX = layout.PauseTabs[0].X;
        const float tabsW = layout.PauseTabs[2].X + layout.PauseTabs[2].W - tabsX;
        for (size_t i = 0U; i < kPauseTabs.size(); ++i) {
            const bool active = static_cast<size_t>(menu.Tab) == i + 1U;
            const auto& r = layout.PauseTabs[i];
            canvas.FillRect(r, active ? palette.PanelEdge : palette.WoodDark, pillH * 0.5F);
            if (!active) {
                canvas.StrokeRect(r, palette.PanelEdgeSoft, pillH * 0.5F, 1.4F * s);
            }
            DrawCentredText(canvas, TitleOverlayFont::Title, 21.0F * s, r.X + r.W * 0.5F, r.Y + 4.5F * s,
                            active ? palette.BarText : palette.TextSoft, kPauseTabs[i]);
        }
        canvas.ButtonGlyph(B::L, tabsX - 26.0F * s, tabY + pillH * 0.5F, 26.0F * s);
        canvas.ButtonGlyph(B::R, tabsX + tabsW + 26.0F * s, tabY + pillH * 0.5F, 26.0F * s);
        DrawHeaderPill(canvas, palette, layout.SwitchPill, B::Minus, "Map", s);
    }

    switch (menu.Tab) {
    case AlbwMenuTab::Items:
        DrawItemsTab(canvas, palette, shared, body, s, seconds);
        break;
    case AlbwMenuTab::Gear:
        DrawGearTab(canvas, palette, shared, body, s, seconds);
        break;
    case AlbwMenuTab::System:
        DrawSystemTab(canvas, palette, shared, layout, s, seconds);
        break;
    case AlbwMenuTab::Map:
        DrawMapPicture(canvas, palette, layout.MapRect, layout.MapCrop, s);
        if (warpMode || !shared.Snapshot.PinMenuOpen) {
            DrawMapPointer(canvas, palette, layout, shared);
        } else {
            // Native Switch Pin Edit / Remove popup over the map.
            const AlbwPinPopupLayout popup = AlbwComputePinPopupLayout(layout);
            canvas.FillRect(layout.MapRect, Rgba(6, 10, 8, 128), 8.0F * s);
            canvas.FillRect(popup.Card, palette.Panel, 14.0F * s);
            canvas.StrokeRect(popup.Card, palette.PanelEdge, 14.0F * s, 2.6F * s);
            canvas.StrokeRect({popup.Card.X + 4.0F * s, popup.Card.Y + 4.0F * s,
                               popup.Card.W - 8.0F * s, popup.Card.H - 8.0F * s},
                              palette.PanelShade, 11.0F * s, 1.2F * s);
            DrawCentredText(canvas, TitleOverlayFont::Title, 22.0F * s,
                            popup.Card.X + popup.Card.W * 0.5F, popup.Card.Y + 14.0F * s,
                            palette.Accent, "Edit Pin");
            static constexpr std::array<std::string_view, 4U> kPinIcons{
                "PinBalloonDeleteOn00", "PinBalloonRed01", "PinBalloonBlue01", "PinBalloonYellow01"};
            static constexpr std::array<std::string_view, 4U> kPinLabels{
                "Remove", "Red", "Blue", "Yellow"};
            static constexpr std::array<uint32_t, 4U> kPinFallbacks{
                Rgba(214, 58, 52), Rgba(226, 62, 54), Rgba(58, 134, 224), Rgba(234, 194, 48)};
            for (int i = 0; i < 4; ++i) {
                const auto& btn = popup.Buttons[static_cast<size_t>(i)];
                const bool sel = (menu.PinPopupCursor == i);
                const uint32_t bg = sel
                    ? (i == 0 ? Rgba(124, 34, 32, 248) : Rgba(110, 82, 34, 248))
                    : palette.CardBg;
                const uint32_t rim = sel ? palette.Accent : palette.PanelEdgeSoft;
                canvas.FillRect(btn, bg, 10.0F * s);
                canvas.StrokeRect(btn, rim, 10.0F * s, (sel ? 2.6F : 1.3F) * s);
                const float iconCx = btn.X + btn.W * 0.5F;
                const float iconCy = btn.Y + 34.0F * s;
                if (!DrawIcon(canvas, kPinIcons[static_cast<size_t>(i)], iconCx, iconCy, 42.0F * s)) {
                    canvas.FillCircle(iconCx, iconCy, 15.0F * s, kPinFallbacks[static_cast<size_t>(i)]);
                    canvas.StrokeCircle(iconCx, iconCy, 15.0F * s, Rgba(255, 255, 255, 220), 1.8F * s);
                }
                DrawCentredText(canvas, TitleOverlayFont::Text, 15.0F * s, iconCx,
                                btn.Y + btn.H - 25.0F * s, sel ? palette.Text : palette.TextSoft,
                                kPinLabels[static_cast<size_t>(i)]);
            }
            const float hy = popup.Card.Y + popup.Card.H - 24.0F * s;
            float hx = popup.Card.X + 46.0F * s;
            canvas.ButtonGlyph(B::A, hx, hy, 20.0F * s);
            canvas.Text(TitleOverlayFont::Text, 14.5F * s, hx + 16.0F * s, hy - 8.5F * s,
                        palette.TextSoft, "Confirm");
            hx += 136.0F * s;
            canvas.ButtonGlyph(B::X, hx, hy, 20.0F * s);
            canvas.Text(TitleOverlayFont::Text, 14.5F * s, hx + 16.0F * s, hy - 8.5F * s,
                        palette.TextSoft, "Remove");
            hx += 136.0F * s;
            canvas.ButtonGlyph(B::B, hx, hy, 20.0F * s);
            canvas.Text(TitleOverlayFont::Text, 14.5F * s, hx + 16.0F * s, hy - 8.5F * s,
                        palette.TextSoft, "Back");
        }
        // Subtle Switch control hints tucked cleanly into the left/right wood
        // margins outside the map scroll (zero map area lost).
        if (warpMode) {
            const bool confirmReady =
                warpVaneSelected && menu.WarpSelectedActive &&
                std::hypot(menu.MapCursorX - menu.WarpSelectedX, menu.MapCursorY - menu.WarpSelectedY) < 12.0F;
            const float leftW = layout.MapRect.X - panel.X - 20.0F * s;
            const float rightX = layout.MapRect.X + layout.MapRect.W + 12.0F * s;
            const float rightW = panel.X + panel.W - rightX - 12.0F * s;
            if (leftW >= 100.0F * s) {
                const float hx = panel.X + 16.0F * s;
                const float hy = layout.MapRect.Y + layout.MapRect.H - 30.0F * s;
                canvas.ButtonGlyph(B::A, hx + 14.0F * s, hy, 22.0F * s);
                canvas.Text(TitleOverlayFont::Text, 15.0F * s, hx + 32.0F * s, hy - 9.0F * s,
                            confirmReady ? palette.Accent : palette.TextSoft,
                            confirmReady ? "Fly Here" : "Select");
            }
            if (rightW >= 100.0F * s) {
                const float hx = rightX + 6.0F * s;
                const float hy = layout.MapRect.Y + layout.MapRect.H - 30.0F * s;
                canvas.ButtonGlyph(B::B, hx + 14.0F * s, hy, 22.0F * s);
                canvas.Text(TitleOverlayFont::Text, 15.0F * s, hx + 32.0F * s, hy - 9.0F * s, palette.TextSoft,
                            "Cancel");
            }
        } else if (!AlbwIsDungeon(shared.Snapshot.World)) {
            const float leftW = layout.MapRect.X - panel.X - 24.0F * s;
            const float rightX = layout.MapRect.X + layout.MapRect.W + 14.0F * s;
            const float rightW = panel.X + panel.W - rightX - 14.0F * s;
            if (leftW >= 125.0F * s) {
                const float hx = panel.X + 20.0F * s;
                const float hy = layout.MapRect.Y + layout.MapRect.H - 64.0F * s;
                canvas.ButtonGlyph(menu.ZoomInGlyph, hx + 16.0F * s, hy, 24.0F * s);
                canvas.Text(TitleOverlayFont::Text, 15.0F * s, hx + 36.0F * s, hy - 9.0F * s, palette.TextSoft,
                            "Zoom In");
                canvas.ButtonGlyph(menu.ZoomOutGlyph, hx + 16.0F * s, hy + 34.0F * s, 24.0F * s);
                canvas.Text(TitleOverlayFont::Text, 15.0F * s, hx + 36.0F * s, hy + 25.0F * s, palette.TextSoft,
                            "Zoom Out");
            }
            if (rightW >= 125.0F * s) {
                const float hx = rightX + 8.0F * s;
                const float hy = layout.MapRect.Y + layout.MapRect.H - 64.0F * s;
                canvas.ButtonGlyph(B::X, hx + 14.0F * s, hy, 22.0F * s);
                canvas.Text(TitleOverlayFont::Text, 15.0F * s, hx + 32.0F * s, hy - 9.0F * s, palette.TextSoft,
                            "Place Pin");
                canvas.ButtonGlyph(B::A, hx + 14.0F * s, hy + 34.0F * s, 22.0F * s);
                canvas.Text(TitleOverlayFont::Text, 15.0F * s, hx + 32.0F * s, hy + 25.0F * s, palette.TextSoft,
                            "Edit Pin");
            }
        } else {
            const float rightX = layout.MapRect.X + layout.MapRect.W + 14.0F * s;
            const float rightW = panel.X + panel.W - rightX - 14.0F * s;
            if (rightW >= 125.0F * s) {
                const float hx = rightX + 8.0F * s;
                const float hy = layout.MapRect.Y + layout.MapRect.H - 30.0F * s;
                canvas.ButtonGlyph(B::A, hx + 14.0F * s, hy, 22.0F * s);
                canvas.Text(TitleOverlayFont::Text, 15.0F * s, hx + 32.0F * s, hy - 9.0F * s, palette.TextSoft,
                            "Select Floor");
            }
        }
        break;
    }

    // Recessed compact footer legend on Paused Menu pages (zero vertical waste on Map).
    if (layout.Footer.Valid()) {
        const auto& foot = layout.Footer;
        canvas.FillRect(foot, palette.WoodDark, 9.0F * s);
        canvas.StrokeRect(foot, palette.PanelEdgeSoft, 9.0F * s, 1.2F * s);
        const float cy = foot.Y + foot.H * 0.5F;
        float lx = foot.X + 22.0F * s;
        if (menu.Tab == AlbwMenuTab::Items) {
            canvas.ButtonGlyph(B::Y, lx, cy, 22.0F * s);
            canvas.Text(TitleOverlayFont::Text, 16.0F * s, lx + 16.0F * s, cy - 9.5F * s, palette.Text, "Equip Y");
            lx += 108.0F * s;
            const float xAlpha = shared.Snapshot.XUnlocked() ? 1.0F : 0.42F;
            canvas.ButtonGlyph(B::X, lx, cy, 22.0F * s, xAlpha);
            canvas.Text(TitleOverlayFont::Text, 16.0F * s, lx + 16.0F * s, cy - 9.5F * s,
                        Fade(palette.Text, xAlpha), "Equip X");
        } else if (menu.Tab == AlbwMenuTab::System) {
            canvas.ButtonGlyph(B::A, lx, cy, 22.0F * s);
            canvas.Text(TitleOverlayFont::Text, 16.0F * s, lx + 16.0F * s, cy - 9.5F * s, palette.Text, "Confirm");
        }
    }
}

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

inline void FillMinimapOutOfBoundsMask(StarboardCtr::TitleOverlayCanvas& canvas, float cx, float cy,
                                       float radius, float innerL, float innerT, float innerR, float innerB,
                                       bool lorule, float s) {
    const float cTop = cy - radius;
    const float cBot = cy + radius;
    const float cLeft = cx - radius;
    const float cRight = cx + radius;
    if (innerL <= cLeft && innerR >= cRight && innerT <= cTop && innerB >= cBot) {
        return;
    }
    // Clean Zelda parchment/chart backdrop for uncharted margins beyond the
    // overworld map border so Link stays dead-centred in all four corners.
    const uint32_t fillCol = lorule ? Rgba(64, 54, 84, 255) : Rgba(188, 165, 122, 255);
    const uint32_t gridCol = lorule ? Rgba(90, 78, 114, 110) : Rgba(158, 134, 92, 110);
    const uint32_t edgeCol = lorule ? Rgba(148, 126, 178, 220) : Rgba(128, 98, 56, 225);

    auto chordHalf = [&](float y) noexcept -> float {
        const float dy = y - cy;
        const float r2 = radius * radius - dy * dy;
        return r2 > 0.0F ? std::sqrt(r2) : 0.0F;
    };
    auto fillTrap = [&](float x0L, float x0R, float y0, float x1L, float x1R, float y1, uint32_t col) {
        if ((x0R <= x0L && x1R <= x1L) || y1 <= y0) {
            return;
        }
        canvas.FillTriangle(x0L, y0, x0R, y0, x1R, y1, col);
        canvas.FillTriangle(x0L, y0, x1R, y1, x1L, y1, col);
    };

    constexpr int kSteps = 44;
    std::array<float, kSteps + 4> ys{};
    size_t yCount = 0U;
    for (int i = 0; i <= kSteps; ++i) {
        ys[yCount++] = cTop + (cBot - cTop) * (static_cast<float>(i) / static_cast<float>(kSteps));
    }
    if (innerT > cTop + 0.5F && innerT < cBot - 0.5F) ys[yCount++] = innerT;
    if (innerB > cTop + 0.5F && innerB < cBot - 0.5F) ys[yCount++] = innerB;
    std::sort(ys.begin(), ys.begin() + static_cast<std::ptrdiff_t>(yCount));

    for (size_t i = 0U; i + 1U < yCount; ++i) {
        const float y0 = ys[i];
        const float y1 = ys[i + 1U];
        if (y1 - y0 <= 1.0e-3F) continue;
        const float hw0 = chordHalf(y0);
        const float hw1 = chordHalf(y1);
        const float l0 = cx - hw0, r0 = cx + hw0;
        const float l1 = cx - hw1, r1 = cx + hw1;
        const float yMid = 0.5F * (y0 + y1);
        if (yMid < innerT || yMid > innerB) {
            fillTrap(l0, r0, y0, l1, r1, y1, fillCol);
        } else {
            if (innerL > l0 || innerL > l1) {
                fillTrap(l0, std::clamp(innerL, l0, r0), y0, l1, std::clamp(innerL, l1, r1), y1, fillCol);
            }
            if (innerR < r0 || innerR < r1) {
                fillTrap(std::clamp(innerR, l0, r0), r0, y0, std::clamp(innerR, l1, r1), r1, y1, fillCol);
            }
        }
    }

    // Subtle cartography grid lines inside the out-of-bounds parchment margin.
    const float gridStep = 22.0F * s;
    const float gridThick = std::max(1.0F, 1.1F * s);
    for (float gy = cTop + gridStep * 0.5F; gy < cBot; gy += gridStep) {
        const float hw = chordHalf(gy);
        const float gl = cx - hw, gr = cx + hw;
        if (gy < innerT || gy > innerB) {
            FillStroke(canvas, gl, gy, gr, gy, gridThick, gridCol);
        } else {
            if (innerL > gl + 2.0F) FillStroke(canvas, gl, gy, std::min(gr, innerL), gy, gridThick, gridCol);
            if (innerR < gr - 2.0F) FillStroke(canvas, std::max(gl, innerR), gy, gr, gy, gridThick, gridCol);
        }
    }
    for (float gx = cLeft + gridStep * 0.5F; gx < cRight; gx += gridStep) {
        const float dx = gx - cx;
        const float v2 = radius * radius - dx * dx;
        if (v2 <= 0.0F) continue;
        const float vh = std::sqrt(v2);
        const float gt = cy - vh, gb = cy + vh;
        if (gx < innerL || gx > innerR) {
            FillStroke(canvas, gx, gt, gx, gb, gridThick, gridCol);
        } else {
            if (innerT > gt + 2.0F) FillStroke(canvas, gx, gt, gx, std::min(gb, innerT), gridThick, gridCol);
            if (innerB < gb - 2.0F) FillStroke(canvas, gx, std::max(gt, innerB), gx, gb, gridThick, gridCol);
        }
    }

    // Crisp antique chart border along each visible map edge inside the circle.
    const float edgeThick = std::max(1.5F, 1.8F * s);
    if (innerT > cTop && innerT < cBot) {
        const float hw = chordHalf(innerT);
        const float xA = std::max(cx - hw, innerL);
        const float xB = std::min(cx + hw, innerR);
        if (xB > xA) FillStroke(canvas, xA, innerT, xB, innerT, edgeThick, edgeCol);
    }
    if (innerB > cTop && innerB < cBot) {
        const float hw = chordHalf(innerB);
        const float xA = std::max(cx - hw, innerL);
        const float xB = std::min(cx + hw, innerR);
        if (xB > xA) FillStroke(canvas, xA, innerB, xB, innerB, edgeThick, edgeCol);
    }
    if (innerL > cLeft && innerL < cRight) {
        const float dx = innerL - cx;
        const float vh = std::sqrt(std::max(0.0F, radius * radius - dx * dx));
        const float yA = std::max(cy - vh, innerT);
        const float yB = std::min(cy + vh, innerB);
        if (yB > yA) FillStroke(canvas, innerL, yA, innerL, yB, edgeThick, edgeCol);
    }
    if (innerR > cLeft && innerR < cRight) {
        const float dx = innerR - cx;
        const float vh = std::sqrt(std::max(0.0F, radius * radius - dx * dx));
        const float yA = std::max(cy - vh, innerT);
        const float yB = std::min(cy + vh, innerB);
        if (yB > yA) FillStroke(canvas, innerR, yA, innerR, yB, edgeThick, edgeCol);
    }
}

struct AlbwRingSkipArc {
    float Angle = 0.0F;
    float Half = 0.0F;
};

inline void StrokeRingExceptMany(StarboardCtr::TitleOverlayCanvas& canvas, float cx, float cy, float radius,
                                 uint32_t colour, float thickness, std::span<const AlbwRingSkipArc> skips) {
    constexpr float kTwoPi = 6.28318530718F;
    constexpr int kSteps = 96;
    const auto skipped = [&](float angle) noexcept -> bool {
        for (const AlbwRingSkipArc& arc : skips) {
            if (arc.Half > 0.0F && std::fabs(std::remainder(angle - arc.Angle, kTwoPi)) < arc.Half) {
                return true;
            }
        }
        return false;
    };
    for (int i = 0; i < kSteps; ++i) {
        const float a0 = kTwoPi * static_cast<float>(i) / static_cast<float>(kSteps);
        const float a1 = kTwoPi * static_cast<float>(i + 1) / static_cast<float>(kSteps);
        const float mid = 0.5F * (a0 + a1);
        if (skipped(mid)) {
            continue;
        }
        FillStroke(canvas, cx + std::cos(a0) * radius, cy + std::sin(a0) * radius,
                   cx + std::cos(a1) * radius, cy + std::sin(a1) * radius, thickness, colour);
    }
}

inline void DrawMinimapWhole(StarboardCtr::TitleOverlayCanvas& canvas, AlbwMenuShared& shared, bool withLens,
                             double seconds = 0.0) {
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
    const bool useExactPane =
        snapshot.MapPaneValid && AlbwIsOverworld(snapshot.World) && snapshot.PlayerValid &&
        std::isfinite(snapshot.PosX) && std::isfinite(snapshot.PosZ);
    AlbwMinimapSource source = AlbwMinimapSourceForSnapshot(shared.Menu, snapshot, 42.0F);
    // When exact FieldMap->mapPane coordinates are available, lock centreAlpha=1.0
    // so Link stays dead-centred on every single frame zoomed out, mid-zoom, and
    // zoomed in (zero drift or lag); only damp fallback probe-based crops.
    if (!useExactPane && shared.Menu.SmoothSourceValid) {
        const float prevSpan = shared.Menu.SmoothSource.Right - shared.Menu.SmoothSource.Left;
        const float nextSpan = source.Right - source.Left;
        const float prevCx = 0.5F * (shared.Menu.SmoothSource.Left + shared.Menu.SmoothSource.Right);
        const float prevCy = 0.5F * (shared.Menu.SmoothSource.Top + shared.Menu.SmoothSource.Bottom);
        const float nextCx = 0.5F * (source.Left + source.Right);
        const float nextCy = 0.5F * (source.Top + source.Bottom);
        const float jump = std::hypot(nextCx - prevCx, nextCy - prevCy);
        const bool zooming = view.IsZoomTransition() || std::fabs(nextSpan - prevSpan) > 0.75F;
        if (zooming || jump < 48.0F) {
            const float spanAlpha = zooming ? 0.28F : 0.36F;
            const float centreAlpha = zooming ? 1.0F : 0.45F;
            const float smoothSpan = prevSpan + (nextSpan - prevSpan) * spanAlpha;
            const float smoothCx = prevCx + (nextCx - prevCx) * centreAlpha;
            const float smoothCy = prevCy + (nextCy - prevCy) * centreAlpha;
            if (player.Known) {
                const float clampedCx =
                    std::clamp(smoothCx, static_cast<float>(placement.Left), static_cast<float>(placement.Right));
                const float clampedCy =
                    std::clamp(smoothCy, static_cast<float>(placement.Top), static_cast<float>(placement.Bottom));
                source.Left = clampedCx - smoothSpan * 0.5F;
                source.Top = clampedCy - smoothSpan * 0.5F;
            } else {
                const float minLeft = static_cast<float>(placement.Left);
                const float maxLeft = std::max(minLeft, static_cast<float>(placement.Right) - smoothSpan);
                const float minTop = static_cast<float>(placement.Top);
                const float maxTop = std::max(minTop, static_cast<float>(placement.Bottom) - smoothSpan);
                source.Left = std::clamp(smoothCx - smoothSpan * 0.5F, minLeft, maxLeft);
                source.Top = std::clamp(smoothCy - smoothSpan * 0.5F, minTop, maxTop);
            }
            source.Right = source.Left + smoothSpan;
            source.Bottom = source.Top + smoothSpan;
        }
    }
    shared.Menu.SmoothSource = source;
    shared.Menu.SmoothSourceValid = true;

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
    const float span = source.Right - source.Left;
    if ((useExactPane || player.Known) && span > 0.0F) {
        float validLeft = static_cast<float>(placement.Left);
        float validTop = static_cast<float>(placement.Top);
        float validRight = static_cast<float>(placement.Right);
        float validBottom = static_cast<float>(placement.Bottom);
        if (useExactPane) {
            const float relScaleX = snapshot.MapPaneScaleX / kAlbwMapZoomOutScale;
            const float relScaleY = snapshot.MapPaneScaleY / kAlbwMapZoomOutScale;
            validLeft = std::max(validLeft, 145.0F + snapshot.MapPanePosX +
                                                (static_cast<float>(placement.Left) - 145.0F) * relScaleX);
            validTop = std::max(validTop, 104.0F - snapshot.MapPanePosY +
                                              (static_cast<float>(placement.Top) - 104.0F) * relScaleY);
            validRight = std::min(validRight, 145.0F + snapshot.MapPanePosX +
                                                  (static_cast<float>(placement.Right) - 145.0F) * relScaleX);
            validBottom = std::min(validBottom, 104.0F - snapshot.MapPanePosY +
                                                    (static_cast<float>(placement.Bottom) - 104.0F) * relScaleY);
        } else if (view.Seen) {
            validLeft = std::max(validLeft, view.X(static_cast<float>(placement.Left)));
            validTop = std::max(validTop, view.Y(static_cast<float>(placement.Top)));
            validRight = std::min(validRight, view.X(static_cast<float>(placement.Right)));
            validBottom = std::min(validBottom, view.Y(static_cast<float>(placement.Bottom)));
        }
        const float innerL = x + (validLeft - source.Left) / span * diameter;
        const float innerT = y + (validTop - source.Top) / span * diameter;
        const float innerR = x + (validRight - source.Left) / span * diameter;
        const float innerB = y + (validBottom - source.Top) / span * diameter;
        FillMinimapOutOfBoundsMask(canvas, cx, cy, radius, innerL, innerT, innerR, innerB,
                                   snapshot.World == 1, s);
    }

    // Objective rim markers (supports up to 8 simultaneous objectives, both
    // zoomed out AND zoomed in, outdoors only).
    //   - Zoomed IN: authentic DestinationIcon red X directly on the minimap rim
    //     with NO backing circle and NO ring cutout.
    //   - Zoomed OUT: crisp solid parchment medallion with gold border and
    //     authentic DestinationIcon red X centred inside (never empty/hollow).
    struct PlacedObjectiveBadge {
        AlbwMinimapLens Lens{};
        bool ZoomedBareX = false;
        float Bx = 0.0F;
        float By = 0.0F;
        float Brad = 0.0F;
    };
    std::array<PlacedObjectiveBadge, kAlbwMaxObjectives> badges{};
    std::array<AlbwRingSkipArc, kAlbwMaxObjectives> skipArcs{};
    size_t badgeCount = 0U;
    size_t skipArcCount = 0U;
    const bool minimapZoomed = snapshot.MapPaneValid
        ? (snapshot.MapZoomState == 2U || snapshot.MapPaneScaleX > 0.65F)
        : view.Zoomed();
    if ((useExactPane || player.Known) && AlbwIsOverworld(snapshot.World) && span > 0.0F) {
        struct ObjCandidate {
            float X = 0.0F;
            float Y = 0.0F;
        };
        std::array<ObjCandidate, kAlbwMaxObjectives> candidates{};
        size_t candidateCount = 0U;
        const auto addCandidate = [&](float ox, float oy) noexcept {
            for (size_t i = 0U; i < candidateCount; ++i) {
                if (std::hypot(ox - candidates[i].X, oy - candidates[i].Y) <= 6.0F) {
                    return;
                }
            }
            if (candidateCount < kAlbwMaxObjectives) {
                candidates[candidateCount++] = {ox, oy};
            }
        };
        if (snapshot.GuestObjectivesValid) {
            for (size_t i = 0U; i < snapshot.GuestObjectiveCount && i < kAlbwMaxObjectives; ++i) {
                const float relX = kAlbwMapWorldToPanScale * snapshot.GuestObjectives[i].WorldX * kAlbwMapZoomOutScale;
                const float relY = kAlbwMapWorldToPanScale * snapshot.GuestObjectives[i].WorldZ * kAlbwMapZoomOutScale;
                addCandidate(relX, relY);
            }
        } else {
            if (!view.IsZoomTransition()) {
                for (size_t i = 0U; i < view.MarkCount; ++i) {
                    if (view.Marks[i].Kind == AlbwMapMarkKind::Objective) {
                        addCandidate(view.Marks[i].X, view.Marks[i].Y);
                    }
                }
            }
            for (size_t i = 0U; i < shared.Menu.ObjectiveCount && i < kAlbwMaxObjectives; ++i) {
                if (shared.Menu.Objectives[i].Known) {
                    addCandidate(shared.Menu.Objectives[i].X, shared.Menu.Objectives[i].Y);
                }
            }
            if (candidateCount == 0U && shared.Menu.Objective.Known) {
                addCandidate(shared.Menu.Objective.X, shared.Menu.Objective.Y);
            }
        }

        const float half = 0.5F * span;
        const float relScaleX = useExactPane ? (snapshot.MapPaneScaleX / kAlbwMapZoomOutScale) : view.Zoom();
        const float relScaleY = useExactPane ? (snapshot.MapPaneScaleY / kAlbwMapZoomOutScale) : view.Zoom();
        const float originX = useExactPane ? (145.0F + snapshot.MapPanePosX) : view.CentreX();
        const float originY = useExactPane ? (104.0F - snapshot.MapPanePosY) : view.CentreY();
        for (size_t i = 0U; i < candidateCount && badgeCount < kAlbwMaxObjectives; ++i) {
            const float ox = originX + candidates[i].X * relScaleX;
            const float oy = originY + candidates[i].Y * relScaleY;
            const float nx = (ox - 0.5F * (source.Left + source.Right)) / half;
            const float ny = (oy - 0.5F * (source.Top + source.Bottom)) / half;
            const float distance = std::hypot(nx, ny);
            AlbwMinimapLens lens{};
            lens.Radius = kAlbwMinimapLensHalf / half;
            if (distance + (minimapZoomed ? 0.06F : lens.Radius) <= 1.0F) {
                continue;
            }
            lens.Shown = true;
            const float placed = std::min(distance, 1.0F);
            lens.X = distance > 0.0F ? nx / distance * placed : 0.0F;
            lens.Y = distance > 0.0F ? ny / distance * placed : 0.0F;
            lens.Edge = std::clamp((distance + lens.Radius - 1.0F) / std::max(lens.Radius, 0.01F), 0.0F, 1.0F);

            const float bx = cx + lens.X * radius;
            const float by = cy + lens.Y * radius;
            const float brad = std::max(lens.Radius * radius, 14.5F * s * std::max(lens.Edge, 0.85F));
            if (!minimapZoomed) {
                const float away = std::hypot(bx - cx, by - cy);
                const float cover = brad + 4.0F * s;
                AlbwRingSkipArc arc{};
                if (away + cover > radius - 4.0F * s && away > 0.0F) {
                    const float cosine = (radius * radius + away * away - cover * cover) / (2.0F * radius * away);
                    arc.Half = std::acos(std::clamp(cosine, -1.0F, 1.0F));
                    arc.Angle = std::atan2(by - cy, bx - cx);
                    skipArcs[skipArcCount++] = arc;
                }
            }
            badges[badgeCount++] = {lens, minimapZoomed, bx, by, brad};
        }
    }

    if (skipArcCount == 1U && skipArcs[0].Half > 0.0F) {
        StrokeRingExcept(canvas, cx, cy, radius + 2.0F * s, Rgba(4, 10, 7, 155), 6.0F * s,
                         skipArcs[0].Angle, skipArcs[0].Half);
        StrokeRingExcept(canvas, cx, cy, radius, Rgba(230, 198, 106, 240), 3.0F * s,
                         skipArcs[0].Angle, skipArcs[0].Half);
        StrokeRingExcept(canvas, cx, cy, radius - 2.0F * s, Rgba(248, 244, 224, 110), 1.0F * s,
                         skipArcs[0].Angle, skipArcs[0].Half);
    } else if (skipArcCount > 1U) {
        const auto skips = std::span<const AlbwRingSkipArc>(skipArcs.data(), skipArcCount);
        StrokeRingExceptMany(canvas, cx, cy, radius + 2.0F * s, Rgba(4, 10, 7, 155), 6.0F * s, skips);
        StrokeRingExceptMany(canvas, cx, cy, radius, Rgba(230, 198, 106, 240), 3.0F * s, skips);
        StrokeRingExceptMany(canvas, cx, cy, radius - 2.0F * s, Rgba(248, 244, 224, 110), 1.0F * s, skips);
    } else {
        canvas.StrokeCircle(cx, cy, radius + 2.0F * s, Rgba(4, 10, 7, 155), 6.0F * s);
        canvas.StrokeCircle(cx, cy, radius, Rgba(230, 198, 106, 240), 3.0F * s);
        canvas.StrokeCircle(cx, cy, radius - 2.0F * s, Rgba(248, 244, 224, 110), 1.0F * s);
    }

    constexpr float kNorth = -1.57079632679F;
    bool northBlocked = false;
    for (size_t i = 0U; i < skipArcCount; ++i) {
        if (skipArcs[i].Half > 0.0F &&
            std::fabs(std::remainder(skipArcs[i].Angle - kNorth, 6.28318530718F)) <= skipArcs[i].Half + 0.12F) {
            northBlocked = true;
            break;
        }
    }
    if (!northBlocked) {
        canvas.FillCircle(cx, cy - radius, 5.5F * s, Rgba(18, 42, 29, 245));
        canvas.StrokeCircle(cx, cy - radius, 5.5F * s, Rgba(236, 204, 108, 245), 1.8F * s);
        canvas.FillCircle(cx, cy - radius, 2.2F * s, Rgba(248, 224, 128, 255));
    }
    if ((useExactPane || player.Known) && AlbwIsOverworld(snapshot.World)) {
        DrawMinimapEdgePins(canvas, view, source, cx, cy, radius, s);
    }
    const float pulse = 0.5F + 0.5F * static_cast<float>(std::sin(seconds * 5.2));
    const float xPulseScale = 0.94F + 0.10F * pulse;
    const uint32_t discBg = (snapshot.World == 1) ? Rgba(184, 168, 212, 255) : Rgba(226, 206, 156, 255);
    const uint32_t discInner = (snapshot.World == 1) ? Rgba(146, 128, 178, 220) : Rgba(192, 168, 120, 220);
    const auto drawAuthenticX = [&](float xPos, float yPos, float iconSz, float fallbackArm) {
        if (!DrawIcon(canvas, "DestinationIcon", xPos, yPos, iconSz)) {
            FillStroke(canvas, xPos - fallbackArm, yPos - fallbackArm, xPos + fallbackArm, yPos + fallbackArm,
                       6.0F * s, Rgba(255, 255, 255, 255));
            FillStroke(canvas, xPos - fallbackArm, yPos + fallbackArm, xPos + fallbackArm, yPos - fallbackArm,
                       6.0F * s, Rgba(255, 255, 255, 255));
            FillStroke(canvas, xPos - fallbackArm, yPos - fallbackArm, xPos + fallbackArm, yPos + fallbackArm,
                       3.2F * s, Rgba(226, 38, 32, 255));
            FillStroke(canvas, xPos - fallbackArm, yPos + fallbackArm, xPos + fallbackArm, yPos - fallbackArm,
                       3.2F * s, Rgba(226, 38, 32, 255));
        }
    };
    for (size_t i = 0U; i < badgeCount; ++i) {
        const auto& b = badges[i];
        if (b.ZoomedBareX) {
            drawAuthenticX(b.Bx, b.By, 23.0F * s * xPulseScale, 7.2F * s * xPulseScale);
        } else {
            canvas.FillCircle(b.Bx, b.By, b.Brad, discBg);
            canvas.StrokeCircle(b.Bx, b.By, b.Brad - 1.5F * s, discInner, 1.6F * s);
            drawAuthenticX(b.Bx, b.By, b.Brad * 1.48F * xPulseScale, b.Brad * 0.43F * xPulseScale);
            canvas.StrokeCircle(b.Bx, b.By, b.Brad + 1.0F * s, Fade(Rgba(4, 10, 7, 200), b.Lens.Edge), 3.0F * s);
            canvas.StrokeCircle(b.Bx, b.By, b.Brad, Fade(Rgba(230, 198, 106, 245), b.Lens.Edge), 2.0F * s);
        }
    }
    // Subtle (-) button badge tucked at the bottom-right rim of the corner
    // minimap so players immediately see how to open the full map.
    if (withLens) {
        const float badgeX = cx + radius * 0.72F;
        const float badgeY = cy + radius * 0.72F;
        canvas.FillCircle(badgeX, badgeY, 13.5F * s, Rgba(18, 42, 29, 238));
        canvas.StrokeCircle(badgeX, badgeY, 13.5F * s, Rgba(230, 198, 106, 235), 1.8F * s);
        canvas.ButtonGlyph(StarboardCtr::TitleOverlayButton::Minus, badgeX, badgeY, 18.0F * s);
    }
}

inline void DrawMinimap(StarboardCtr::TitleOverlayCanvas& canvas, AlbwMenuShared& shared, double seconds = 0.0) {
    if (shared.Menu.MinimapReenterGuard) {
        if (shared.Menu.MinimapReenterFrames < 3U) {
            return;
        }
        shared.Menu.MinimapReenterGuard = false;
    }
    const float rise =
        static_cast<float>(std::clamp((seconds - shared.Menu.MinimapUpAt) / kAlbwMinimapFadeSeconds, 0.0, 1.0));
    if (rise >= 1.0F) {
        DrawMinimapWhole(canvas, shared, true, seconds);
        return;
    }
    const float eased = 1.0F - (1.0F - rise) * (1.0F - rise);
    const StarboardCtr::TitleOverlayRect square =
        AlbwComputeMenuLayout(canvas.Width(), canvas.Height(), shared.Snapshot.World).Minimap;
    const float scale = 0.55F + 0.45F * eased;
    FlightCanvas small(canvas, scale, (square.X + 0.5F * square.W) * (1.0F - scale),
                       (square.Y + 0.5F * square.H) * (1.0F - scale), eased, true);
    DrawMinimapWhole(small, shared, false, seconds);
}

// Smooth independent 4-component flight morph between the 1:1 corner minimap
// and the maximized MapRect with zero aspect jump or map-edge artifacts.
inline void DrawMenuFlight(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMenuShared& shared, double seconds,
                           float amount) {
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    const float width = canvas.Width();
    const float height = canvas.Height();
    const AlbwMenuLayout layout = AlbwComputeMenuLayout(width, height, snapshot.World, AlbwMenuTab::Map);
    const float e = amount * amount * (3.0F - 2.0F * amount);
    const AlbwMinimapSource from = AlbwMinimapSourceForSnapshot(shared.Menu, snapshot, 42.0F);
    const auto mix = [e](float a, float b) noexcept { return a + (b - a) * e; };
    const StarboardCtr::TitleOverlayRect mapTarget{
        mix(layout.Minimap.X, layout.MapRect.X),
        mix(layout.Minimap.Y, layout.MapRect.Y),
        mix(layout.Minimap.W, layout.MapRect.W),
        mix(layout.Minimap.H, layout.MapRect.H),
    };
    const float scale = mapTarget.H / layout.MapRect.H;
    const float targetCx = mapTarget.X + mapTarget.W * 0.5F;
    const float targetCy = mapTarget.Y + mapTarget.H * 0.5F;
    const float mapCx = layout.MapRect.X + layout.MapRect.W * 0.5F;
    const float mapCy = layout.MapRect.Y + layout.MapRect.H * 0.5F;
    const float offsetX = targetCx - mapCx * scale;
    const float offsetY = targetCy - mapCy * scale;
    AlbwMapCrop crop;
    crop.Left = mix(from.Left, layout.MapCrop.Left);
    crop.Top = mix(from.Top, layout.MapCrop.Top);
    crop.Right = mix(from.Right, layout.MapCrop.Right);
    crop.Bottom = mix(from.Bottom, layout.MapCrop.Bottom);
    const float chromeAlpha = std::clamp((e - 0.12F) / 0.55F, 0.0F, 1.0F);
    FlightCanvas flight(canvas, scale, offsetX, offsetY, chromeAlpha, e < 0.15F, &mapTarget);
    DrawMenu(flight, shared, seconds, &crop, 4.0F);

    const float s = height / 720.0F;
    const float radius = layout.Minimap.W * 0.5F;
    const float cx = layout.Minimap.X + radius;
    const float cy = layout.Minimap.Y + radius;
    const float rim = (1.0F - e) * (1.0F - e);
    canvas.StrokeCircle(cx, cy, radius + 2.0F * s, Fade(Rgba(4, 10, 7, 155), rim), 6.0F * s);
    canvas.StrokeCircle(cx, cy, radius, Fade(Rgba(230, 198, 106, 240), rim), 3.0F * s);
}

// Compact native Switch Dungeon Keys badge tucked cleanly right underneath
// Rupees at top-right (aligned with the relocated Rupee counter's right edge).
inline void DrawDungeonKeysHud(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMenuShared& shared) {
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    const float width = canvas.Width();
    const float height = canvas.Height();
    const float s = height / 720.0F;
    const bool hasSmall = snapshot.SmallKeys > 0U;
    const bool hasBoss = snapshot.HasBossKey;
    if (!hasSmall && !hasBoss) {
        return;
    }
    const std::string countStr = "x" + std::to_string(snapshot.SmallKeys);
    const float fontSize = 21.0F * s;
    const float iconSize = 28.0F * s;
    const float padX = 12.0F * s;
    const float gap = 8.0F * s;
    const float pillH = 38.0F * s;
    float contentW = 0.0F;
    if (hasBoss) {
        contentW += iconSize;
    }
    if (hasBoss && hasSmall) {
        contentW += gap * 1.25F;
    }
    float countW = 0.0F;
    if (hasSmall) {
        countW = canvas.MeasureText(StarboardCtr::TitleOverlayFont::Title, fontSize, countStr).W;
        contentW += iconSize + 4.0F * s + countW;
    }
    const float pillW = std::round(contentW + padX * 2.0F);
    const float rightEdge = width - 46.0F * s;
    const float pillX = std::round(rightEdge - pillW);
    const float pillY = std::round(188.0F * s);
    const StarboardCtr::TitleOverlayRect pill{pillX, pillY, pillW, std::round(pillH)};
    canvas.FillRect(pill, Rgba(22, 16, 10, 212), pillH * 0.45F);
    canvas.StrokeRect(pill, Rgba(230, 194, 96, 224), pillH * 0.45F, 1.8F * s);

    float curX = pill.X + padX;
    const float cy = pill.Y + pill.H * 0.5F;
    if (hasBoss) {
        if (!DrawIcon(canvas, "KeyBoss_00", curX + iconSize * 0.5F, cy, iconSize)) {
            canvas.FillCircle(curX + iconSize * 0.5F, cy, 9.0F * s, Rgba(240, 186, 48, 255));
        }
        curX += iconSize + (hasSmall ? gap * 1.25F : 0.0F);
    }
    if (hasSmall) {
        if (!DrawIcon(canvas, "KeySmall_00", curX + iconSize * 0.5F, cy, iconSize)) {
            canvas.FillCircle(curX + iconSize * 0.5F, cy, 8.0F * s, Rgba(220, 226, 232, 255));
        }
        curX += iconSize + 4.0F * s;
        const float textY = std::round(cy - fontSize * 0.56F);
        canvas.Text(StarboardCtr::TitleOverlayFont::Title, fontSize, curX + 1.5F * s, textY + 1.5F * s,
                    Rgba(10, 8, 4, 210), countStr);
        canvas.Text(StarboardCtr::TitleOverlayFont::Title, fontSize, curX, textY,
                    Rgba(252, 244, 220, 255), countStr);
    }
}

} // namespace detail

[[nodiscard]] inline StarboardCtr::TitleNativeOverlayProvider MakeAlbwNativeOverlayProvider() noexcept {
    StarboardCtr::TitleNativeOverlayProvider provider{};
    provider.HandleInput = [](const StarboardCtr::TitleOverlayInput& input) noexcept
        -> StarboardCtr::TitleOverlayInputResult {
        AlbwMenuShared& shared = detail::MenuShared();
        // Do not count stall frames while Settings or another host overlay holds
        // the guest paused (fixes minimap disappearing in Starboard Settings).
        if (input.Blocked) {
            shared.Menu.StalledFrames = 0U;
        } else if (shared.Serial == shared.Menu.LastSerial) {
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
        if (menu.Open && flight >= 1.0) {
            detail::DrawMenu(canvas, shared, seconds);
        } else if (menu.Open || (flight > 0.0 && flight < 1.0)) {
            detail::DrawMenuFlight(canvas, shared, seconds, static_cast<float>(std::clamp(flight, 0.0, 1.0)));
        } else if (minimapUp) {
            detail::DrawMinimap(canvas, shared, seconds);
        }
        if (AlbwDungeonKeysHudVisible(shared)) {
            detail::DrawDungeonKeysHud(canvas, shared);
        }
    };
    return provider;
}

} // namespace StarboardTitle

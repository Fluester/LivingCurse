#include "lc/core/gear_rework.hpp"

#include <algorithm>
#include <cmath>

namespace lc::core {

const std::vector<RingReworkEntry>& ring_rework_catalog() {
    static const std::vector<RingReworkEntry> kCatalog = {
        {20000, RingPatchKind::Life, "Life Ring", "+15% Max HP; +2 HP/s regen + VIG bonus (cap 3/s)"},
        {20010, RingPatchKind::Chloranthy, "Chloranthy Ring", "Stronger stamina regen; kill stamina burst scales with END (20+END)"},
        {20020, RingPatchKind::Havel, "Havel's Ring", "+22% Equip Load; +4% Phys abs + VIT scaling (+2..6%)"},
        {20030, RingPatchKind::Favor, "Ring of Favor", "+12% HP, +15% Stam, +12% Load; minor SL scaling"},
        {20040, RingPatchKind::SteelProtection, "Ring of Steel Protection", "+6% Phys abs; scales with VIT (+0..3%)"},
        {20170, RingPatchKind::RedTearstone, "Red Tearstone Ring", "<30% HP power surge; lifesteal scales with STR/DEX"},
        {20180, RingPatchKind::BlueTearstone, "Blue Tearstone Ring", "<30% HP defense; regen scales with VIG"},
        {20190, RingPatchKind::Wolf, "Wolf Ring", "Passive Poise scales with VIT & heavy armor (+15..65)"},
        {20200, RingPatchKind::Leo, "Leo Ring", "+12% Phys ATK; scales w/ STR/DEX (+0..5%)"},
        {20380, RingPatchKind::Hornet, "Hornet Ring", "+12% Phys & Crit ATK; scales w/ DEX (+0..6%)"},
        {20390, RingPatchKind::GoldSerpent, "Covetous Gold Serpent", "+12% souls (+25% bonus souls); LCK dmg scaling"},
        {20400, RingPatchKind::SilverSerpent, "Covetous Silver Serpent", "Bonus souls + Heat%/LCK dmg scaling"},
        {20410, RingPatchKind::SunPrincess, "Sun Princess Ring", "+2 HP/s regen + VIG/FTH scaling (+1..3/s)"},
        {20490, RingPatchKind::MagicClutch, "Magic Clutch Ring", "+15% Magic dmg (+0..5% INT/FTH), 50% less phys penalty"},
        {20500, RingPatchKind::LightningClutch, "Lightning Clutch Ring", "+15% Lightning dmg (+0..5% INT/FTH), 50% less phys penalty"},
        {20510, RingPatchKind::FireClutch, "Fire Clutch Ring", "+15% Fire dmg (+0..5% INT/FTH), 50% less phys penalty"},
        {20520, RingPatchKind::DarkClutch, "Dark Clutch Ring", "+15% Dark dmg (+0..5% INT/FTH), 50% less phys penalty"},
        {20540, RingPatchKind::Flynns, "Flynn's Ring", "+12% Phys ATK; extra dmg below 45% Load + DEX"},
        {20660, RingPatchKind::LloydsSword, "Lloyd's Sword Ring", "+12% full-HP atk; scales with SL (+0..5%)"},
        {20670, RingPatchKind::LloydsShield, "Lloyd's Shield Ring", "+8% full-HP def; scales with VIG/VIT (+0..3%)"}
    };
    return kCatalog;
}

const RingReworkEntry* lookup_reworked_ring(int32_t raw_ring_id) noexcept {
    if (raw_ring_id <= 0) {
        return nullptr;
    }
    const int32_t clean_id = raw_ring_id & 0x0FFFFFFF;
    const auto& cat = ring_rework_catalog();
    for (const auto& entry : cat) {
        if (clean_id >= entry.base_ring_id && clean_id <= entry.base_ring_id + 3) {
            return &entry;
        }
    }
    return nullptr;
}

std::string format_ring_rework_line(int32_t raw_ring_id, const std::string& /*lang*/) {
    const RingReworkEntry* e = lookup_reworked_ring(raw_ring_id);
    if (e == nullptr) {
        return {};
    }
    return std::string(e->name_en) + ": " + e->desc_en;
}

bool is_equippable_weapon_id(int32_t row_id) noexcept {
    return row_id >= 1000000 && row_id < 30000000;
}

bool is_shield_tweak(WeaponClassTweak tweak) noexcept {
    return tweak == WeaponClassTweak::SmallShield ||
           tweak == WeaponClassTweak::MediumShield ||
           tweak == WeaponClassTweak::Greatshield;
}

bool is_equippable_protector_id(int32_t row_id) noexcept {
    if (row_id < 100000) {
        return false;
    }
    if (row_id >= 900000 && row_id <= 959999) {
        return false;
    }
    return true;
}

bool is_equippable_ring_id(int32_t row_id) noexcept {
    return row_id >= 20000 && row_id < 30000;
}

UniversalRingCategory classify_universal_ring(int32_t raw_ring_id) noexcept {
    const int32_t clean_id = raw_ring_id & 0x0FFFFFFF;
    if (!is_equippable_ring_id(clean_id)) {
        return UniversalRingCategory::None;
    }
    if (lookup_reworked_ring(clean_id) != nullptr) {
        return UniversalRingCategory::Signature;
    }
    switch (clean_id) {
        case 20150: // Scholar
        case 20160: // Priestess
        case 20450: // Carthus Milkring
        case 20460: // Knight's
        case 20470: // Hunter's
            return UniversalRingCategory::StatRing;
        case 20550: // Prisoner's Chain
            return UniversalRingCategory::PrisonersChain;
        case 20230: case 20231: // Young / Bellowing Dragoncrest
        case 20240: case 20241: // Great Swamp / Witch's
        case 20250: case 20251: // Morne's / Sun's First Born
        case 20270: case 20271: case 20272: // Lingering Dragoncrest
        case 20280: case 20281: case 20282: // Sage
        case 20300: // Dusk Crown
        case 20310: // Saint's
        case 20320: // Deep
        case 20330: // Darkmoon
            return UniversalRingCategory::SpellBoost;
        case 20050: case 20051: case 20052: // Flame Stoneplate
        case 20060: case 20061: case 20062: // Thunder Stoneplate
        case 20070: case 20071: case 20072: // Magic Stoneplate
        case 20080: case 20081: case 20082: // Dark Stoneplate
        case 20090: case 20091:             // Speckled Stoneplate
            return UniversalRingCategory::Stoneplate;
        case 20100: case 20101: // Bloodbite
        case 20110: case 20111: // Poisonbite
        case 20120:             // Cursebite
        case 20130: case 20131: // Fleshbite
        case 21000:             // Chillbite
            return UniversalRingCategory::ResistBite;
        case 20600: // Calamity
            return UniversalRingCategory::Calamity;
        default:
            return UniversalRingCategory::CombatUtility;
    }
}

std::string localized_universal_ring_desc(int32_t raw_ring_id) {
    const int32_t clean_id = raw_ring_id & 0x0FFFFFFF;
    if (const RingReworkEntry* e = lookup_reworked_ring(clean_id); e != nullptr) {
        return e->desc_en;
    }
    const UniversalRingCategory cat = classify_universal_ring(clean_id);
    switch (cat) {
        case UniversalRingCategory::StatRing:
            return "+3 bonus stat (+8 total) + 2% Phys/Spell ATK synergy";
        case UniversalRingCategory::PrisonersChain:
            return "+3 bonus VIG/END/VIT (+8 total), reduced defense penalty";
        case UniversalRingCategory::SpellBoost:
            if (clean_id >= 20280 && clean_id <= 20282) {
                return "Faster casting speed, +4% Spell ATK & +6% Max FP";
            }
            if (clean_id == 20300) {
                return "Lower FP cost, 50% less HP penalty & +4% Spell ATK";
            }
            if (clean_id == 20310 || clean_id == 20320 || clean_id == 20330) {
                return "+10% Max FP, +1 FP/s regen & +4% Spell ATK";
            }
            return "Stronger spell potency & duration (+4% Spell ATK synergy)";
        case UniversalRingCategory::Stoneplate:
            return "Stronger elemental absorption, +3% Max HP & +2% Elem def";
        case UniversalRingCategory::ResistBite:
            return "+35% status resistance & +1 HP/s steady recovery";
        case UniversalRingCategory::Calamity:
            return "+50% bonus souls earned to reward high-risk play";
        case UniversalRingCategory::CombatUtility:
            if (clean_id == 20370) return "Extended bow range & +10% Phys ATK";
            if (clean_id == 20480) return "Stronger guard break & +15% stamina damage";
            if (clean_id >= 20590 && clean_id <= 20593) return "Stronger HP on kill & +5% Max HP";
            if (clean_id == 20610) return "Lower skill FP cost & +6% Max FP";
            if (clean_id == 20620) return "Stronger crit HP restore & +5% Max HP";
            if (clean_id == 20630) return "Stronger crit FP restore & +8% Max FP";
            if (clean_id == 20700) return "Stronger Estus healing & +5% Max HP";
            if (clean_id == 20710) return "Stronger Ashen Estus restore & +8% Max FP";
            if (clean_id == 20720) return "Stronger kick guard-break & +10% stamina damage";
            if (clean_id == 20730) return "Halved defense penalty & +6 stamina recovery";
            if (clean_id == 20750) return "Stronger combo ATK & +8% Phys ATK";
            if (clean_id == 20790) return "Stronger combo heal & +5% Max HP";
            if (clean_id == 20830) return "Stronger backstab reduction & +5% Phys abs";
            if (clean_id >= 20140 && clean_id <= 20142) return "+6% Max HP & +6 stamina recovery";
            if (clean_id == 20210) return "+5% Max HP & +10% souls";
            return "+5% Max HP, +5 stamina recovery & +10% souls";
        case UniversalRingCategory::Signature:
        case UniversalRingCategory::None:
            break;
    }
    return {};
}

WeaponClassTweak classify_weapon_tweak(
    uint8_t weapon_category,
    uint8_t wepmotion_category,
    bool is_catalyst,
    uint8_t guardmotion_category) noexcept {
    if (weapon_category == 13 || weapon_category == 14) {
        return WeaponClassTweak::None;
    }
    if (weapon_category == 12 || wepmotion_category == 47 || wepmotion_category == 48) {
        if (guardmotion_category == 1 || wepmotion_category == 47) {
            return WeaponClassTweak::Greatshield;
        }
        if (guardmotion_category == 2) {
            return WeaponClassTweak::SmallShield;
        }
        return WeaponClassTweak::MediumShield;
    }
    if (weapon_category == 10 || weapon_category == 11 ||
        wepmotion_category == 44 || wepmotion_category == 45 || wepmotion_category == 46) {
        return WeaponClassTweak::Ranged;
    }
    if (is_catalyst || weapon_category == 8 || wepmotion_category == 41) {
        return WeaponClassTweak::Catalyst;
    }
    switch (wepmotion_category) {
        case 20: // Dagger
        case 27: // Rapier / Thrusting Sword
        case 34: // Dagger R1 1H
        case 37: // Dagger R1 1H+2H
        case 86: // Backhand Dagger
        case 235: // Backhand Dagger
            return WeaponClassTweak::Dagger;
        case 25: // Greatsword
        case 26: // Ultra Greatsword
        case 32: // Greataxe
        case 35: // Greathammer
        case 107: // Black Knight Greataxe
        case 163: // DLC Ultra Greatsword
        case 171: // DLC Greathammer
            return WeaponClassTweak::UltraHeavy;
        case 38: // Halberd/Scythe
        case 43: // Whip
        case 50: // Scythe
        case 179: // DLC Scythe
        case 180: // DLC Scythe
        case 232: // Scythe
            return WeaponClassTweak::ShieldPierce;
        case 28: // Curved Sword / Curved GS
        case 29: // Katana
        case 51: // Curved Greatsword
        case 99: // Special Curved Sword
        case 101: // Curved Sword
        case 146: // Claws
        case 151: // Curved Sword
        case 164: // Curved Sword
        case 166: // Curved Greatsword
        case 195: // Curved Greatsword
            return WeaponClassTweak::KatanaOrCurved;
        case 33: // Hammer / Mace
        case 59: // Club
        case 190: // Bonecrunch
        case 191: // Bonecrunch
        case 210: // Club
        case 220: // Club R1
        case 234: // Club
            return WeaponClassTweak::HammerOrMace;
        case 23: // Straight Sword
        case 30: // Axe
        case 36: // Spear
        case 42: // Fist
        case 49: // Torch
        case 102: // Special Straight Sword
        case 103: // Butcher Knife
        case 108: // Halberd R1
        case 177: // Greatlance
        case 252: // Partizan
            return WeaponClassTweak::Standard;
        default:
            break;
    }
    if (weapon_category == 50) {
        return WeaponClassTweak::ShieldPierce;
    }
    switch (weapon_category) {
        case 0:
        case 2:
            return WeaponClassTweak::Dagger;
        case 3:
            return WeaponClassTweak::KatanaOrCurved;
        case 5:
            return WeaponClassTweak::HammerOrMace;
        case 1:
        case 4:
        case 6:
        case 7:
        case 9:
            return WeaponClassTweak::Standard;
        default:
            return WeaponClassTweak::None;
    }
}

float compute_estus_change_rate(
    int32_t upgrade_0_10,
    bool is_ashen,
    float ref_full_heal_rate) noexcept {
    const int32_t upg = std::clamp(upgrade_0_10, 0, 10);
    // Estus: 35%..75% Max HP (+4% per upgrade); Ashen Estus: 40%..80% Max FP (+4% per upgrade)
    const float pct = (is_ashen ? 40.0f : 35.0f) + static_cast<float>(upg) * 4.0f;
    // Match DS3 SpEffectParam sign convention (verified against Divine/Hidden Blessing rows: negative = heal)
    const bool negative_sign = (ref_full_heal_rate <= 0.0f);
    const float mag = (std::abs(ref_full_heal_rate) <= 1.5f && std::abs(ref_full_heal_rate) > 0.01f)
                          ? (pct / 100.0f)
                          : pct;
    return negative_sign ? -mag : mag;
}

float weapon_base_ar_multiplier(WeaponClassTweak tweak) noexcept {
    switch (tweak) {
        case WeaponClassTweak::Dagger:
        case WeaponClassTweak::KatanaOrCurved:
        case WeaponClassTweak::Standard:
            return 1.15f;
        case WeaponClassTweak::HammerOrMace:
            return 1.18f;
        case WeaponClassTweak::ShieldPierce:
            return 1.20f;
        case WeaponClassTweak::UltraHeavy:
        case WeaponClassTweak::Ranged:
            return 1.22f;
        case WeaponClassTweak::Greatshield:
            return 1.25f;
        case WeaponClassTweak::Catalyst:
        case WeaponClassTweak::SmallShield:
        case WeaponClassTweak::MediumShield:
        case WeaponClassTweak::None:
            return 1.0f;
    }
    return 1.0f;
}

int16_t tweak_weapon_base_ar(int16_t base_ar, float mult) noexcept {
    if (base_ar <= 0 || mult <= 1.001f) return base_ar;
    return static_cast<int16_t>(std::clamp(
        static_cast<int32_t>(std::lround(static_cast<double>(base_ar) * static_cast<double>(mult))),
        1, 1500));
}

int16_t tweak_weapon_poise_or_stamina(int16_t base_val) noexcept {
    if (base_val <= 0) return base_val;
    return static_cast<int16_t>(std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(base_val) * 1.40)), 1, 999));
}

int16_t tweak_ultra_stamina_dmg(int16_t base_val) noexcept {
    if (base_val <= 0) return base_val;
    return static_cast<int16_t>(std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(base_val) * 1.35)), 1, 999));
}

int16_t tweak_ultra_base_atk(int16_t base_val) noexcept {
    return tweak_weapon_base_ar(base_val, 1.22f);
}

int16_t tweak_standard_guard_poise(int16_t base_val) noexcept {
    if (base_val <= 0) return base_val;
    return static_cast<int16_t>(std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(base_val) * 1.20)), 1, 999));
}

int16_t tweak_ranged_guard_poise(int16_t base_val) noexcept {
    if (base_val <= 0) return base_val;
    return static_cast<int16_t>(std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(base_val) * 1.25)), 1, 999));
}

int16_t tweak_greatshield_poise_dmg(int16_t base_val) noexcept {
    if (base_val <= 0) return base_val;
    return static_cast<int16_t>(std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(base_val) * 1.35)), 1, 999));
}

int16_t tweak_shield_stability(int16_t base_stab, WeaponClassTweak tier) noexcept {
    if (base_stab <= 0) return base_stab;
    switch (tier) {
        case WeaponClassTweak::SmallShield:
            return static_cast<int16_t>(std::min<int32_t>(68, base_stab + 10));
        case WeaponClassTweak::MediumShield:
            return static_cast<int16_t>(std::min<int32_t>(80, base_stab + 12));
        case WeaponClassTweak::Greatshield:
            return static_cast<int16_t>(std::min<int32_t>(92, base_stab + 14));
        default:
            return base_stab;
    }
}

float tweak_shield_phys_guard(float base_cut, WeaponClassTweak tier) noexcept {
    if (base_cut < 0.0f || base_cut > 100.0f) return base_cut;
    switch (tier) {
        case WeaponClassTweak::SmallShield:
            return std::min(90.0f, base_cut + 12.0f);
        case WeaponClassTweak::MediumShield:
            return std::min(100.0f, base_cut + 10.0f);
        case WeaponClassTweak::Greatshield:
            return (base_cut >= 85.0f) ? 100.0f : std::min(100.0f, base_cut + 10.0f);
        default:
            return base_cut;
    }
}

float tweak_shield_elem_guard(float base_cut, WeaponClassTweak tier) noexcept {
    if (base_cut < 0.0f || base_cut > 100.0f) return base_cut;
    switch (tier) {
        case WeaponClassTweak::SmallShield:
            return std::min(82.0f, base_cut + 15.0f);
        case WeaponClassTweak::MediumShield:
            return std::min(88.0f, base_cut + 18.0f);
        case WeaponClassTweak::Greatshield:
            return std::min(94.0f, base_cut + 20.0f);
        default:
            return base_cut;
    }
}

int16_t tweak_dagger_critical(int16_t base_throw_atk) noexcept {
    // DS3 EquipParamWeapon::throwAtkRate (0x0DC) is BONUS OVER 100 (0 -> 100 Crit, 10 -> 110 Crit).
    if (base_throw_atk < 0) return base_throw_atk;
    return static_cast<int16_t>(std::clamp(static_cast<int32_t>(base_throw_atk) + 30, 30, 100));
}

uint8_t tweak_shield_pierce(uint8_t base_guard_cut_cancel) noexcept {
    return std::max<uint8_t>(base_guard_cut_cancel, 65);
}

int16_t tweak_hammer_guard_poise(int16_t base_val) noexcept {
    if (base_val <= 0) return base_val;
    return static_cast<int16_t>(std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(base_val) * 1.45)), 1, 999));
}

float tweak_catalyst_scaling(float base_correct) noexcept {
    if (base_correct <= 0.0f) return base_correct;
    return std::clamp(base_correct * 1.25f, base_correct, 320.0f);
}

float tweak_favor_stamina_rate(float base_rate) noexcept {
    if (base_rate <= 0.0f) return base_rate;
    // SP_EFFECT_PARAM_ST::maxStaminaCutRate (0x018) is a >1.0 max stamina multiplier in DS3
    return std::clamp(std::max(base_rate * 1.06f, 1.15f), 1.08f, 1.35f);
}

ArmorWeightClass classify_armor_tier(uint8_t protector_category, float weight) noexcept {
    if (protector_category > 3 || weight < 0.0f) {
        return ArmorWeightClass::None;
    }
    // Category: 0=Head, 1=Body, 2=Arms, 3=Legs (0-weight hoods/rags classify as Light)
    if (protector_category == 1) { // Chest / Body
        if (weight >= 12.0f) return ArmorWeightClass::Heavy;
        if (weight >= 6.5f) return ArmorWeightClass::Medium;
        return ArmorWeightClass::Light;
    }
    // Head / Arms / Legs
    if (weight >= 5.5f) return ArmorWeightClass::Heavy;
    if (weight >= 3.0f) return ArmorWeightClass::Medium;
    return ArmorWeightClass::Light;
}

float armor_max_hp_bonus_per_piece(ArmorWeightClass tier) noexcept {
    switch (tier) {
        case ArmorWeightClass::Light:  return 0.03f;
        case ArmorWeightClass::Medium: return 0.05f;
        case ArmorWeightClass::Heavy:  return 0.07f;
        case ArmorWeightClass::None:
        default:                       return 0.0f;
    }
}

float tweak_armor_absorption(float vanilla_cut_rate, float boost_fraction) noexcept {
    // DS3 *DamageCutRate is damage-taken multiplier (e.g. 0.85 = 15% absorption).
    // Boost absorption by boost_fraction (e.g. 0.20 -> 15% * 1.20 = 18% absorption -> cut_rate 0.82).
    if (vanilla_cut_rate <= 0.0f || vanilla_cut_rate > 1.2f) {
        return vanilla_cut_rate;
    }
    const float abs = std::max(0.0f, 1.0f - vanilla_cut_rate);
    const float new_abs = std::min(0.65f, abs * (1.0f + boost_fraction) + (abs < 0.02f ? boost_fraction * 0.15f : 0.0f));
    return std::clamp(1.0f - new_abs, 0.35f, 1.0f);
}

float tweak_heavy_poise(float vanilla_poise) noexcept {
    if (vanilla_poise <= 0.0f) return vanilla_poise;
    return std::min(100.0f, vanilla_poise * 1.55f);
}

int16_t tweak_medium_resist(int16_t vanilla_resist) noexcept {
    if (vanilla_resist <= 0) return vanilla_resist;
    return static_cast<int16_t>(std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(vanilla_resist) * 1.45)), 1, 999));
}

std::string localized_weapon_tweak_desc(WeaponClassTweak tweak, const std::string& /*lang*/) {
    switch (tweak) {
        case WeaponClassTweak::UltraHeavy:
            return "+22% Base AR, +40% poise, +35% guard dmg; STR (>20) scaling";
        case WeaponClassTweak::Dagger:
            return "+15% Base AR, +30 Crit (+130..200 total), -15% stamina; DEX kill refund";
        case WeaponClassTweak::ShieldPierce:
            return "+20% Base AR, 65% shield-pierce; DEX+LCK scaling";
        case WeaponClassTweak::KatanaOrCurved:
            return "+15% Base AR, -15% stamina cost; DEX+LCK scaling";
        case WeaponClassTweak::HammerOrMace:
            return "+18% Base AR, +45% guard-break & poise; STR scaling";
        case WeaponClassTweak::Catalyst:
            return "+25% scaling, +6..16% spell potency; ATT kill FP";
        case WeaponClassTweak::Standard:
            return "+15% Base AR, +20% guard/poise pressure; STR/DEX scaling";
        case WeaponClassTweak::Ranged:
            return "+22% Base AR, +25% poise/stamina dmg, -15% stamina; DEX/STR scaling";
        case WeaponClassTweak::SmallShield:
            return "+10 Stability, +12% Phys, +15% Elem guard, -15% stam; active poise/abs";
        case WeaponClassTweak::MediumShield:
            return "+12 Stability, +10% Phys, +18% Elem guard; active poise/abs";
        case WeaponClassTweak::Greatshield:
            return "+14 Stability, +100% Phys, +20% Elem guard, +25% bash AR, +35% poise dmg";
        case WeaponClassTweak::None:
        default:
            return "Standard class balance";
    }
}

std::string localized_armor_tier_desc(ArmorWeightClass tier) {
    switch (tier) {
        case ArmorWeightClass::Heavy:  return "Heavy (+7% Max HP, +55% poise, +35% phys abs; scales w/ VIT & 2pc/4pc)";
        case ArmorWeightClass::Medium: return "Medium (+5% Max HP, +30% abs, +45% resists; scales w/ Soul Level)";
        case ArmorWeightClass::Light:  return "Light (+3% Max HP, +40% elem abs; stamina/cast scale <40% Load)";
        case ArmorWeightClass::None:
        default:                       return "None";
    }
}

bool ComputedGearScaling::has_any_bonus() const noexcept {
    return max_hp_mult > 1.005f ||
           phys_atk_mult > 1.005f || magic_atk_mult > 1.005f || fire_atk_mult > 1.005f ||
           thunder_atk_mult > 1.005f || dark_atk_mult > 1.005f ||
           phys_cut_mult < 0.995f || elem_cut_mult < 0.995f ||
           hp_regen_per_sec > 0 || stamina_recover_bonus > 0 ||
           poise_bonus > 0 || virtual_dex_cast_speed > 0 ||
           kill_stamina_burst > 0 || kill_fp_restore > 0 ||
           low_hp_lifesteal > 0 || low_hp_regen_per_sec > 0;
}

ComputedGearScaling evaluate_gear_scaling(
    const PlayerAttributes& stats,
    const int32_t rings[4],
    WeaponClassTweak right_wep,
    WeaponClassTweak left_wep,
    const ArmorWeightClass armor_tiers[4],
    double heat_pct,
    bool player_at_full_hp) noexcept {
    ComputedGearScaling out{};
    const int32_t sl = std::clamp(stats.soul_level, 1, 802);
    const int32_t vig = std::clamp(stats.vigor, 1, 99);
    const int32_t att = std::clamp(stats.attunement, 1, 99);
    const int32_t end = std::clamp(stats.endurance, 1, 99);
    const int32_t vit = std::clamp(stats.vitality, 1, 99);
    const int32_t str = std::clamp(stats.strength, 1, 99);
    const int32_t dex = std::clamp(stats.dexterity, 1, 99);
    const int32_t intel = std::clamp(stats.intelligence, 1, 99);
    const int32_t fth = std::clamp(stats.faith, 1, 99);
    const int32_t lck = std::clamp(stats.luck, 1, 99);
    const float load = std::clamp(stats.equip_load_ratio, 0.0f, 1.5f);
    const float max_cas = static_cast<float>(std::max(intel, fth));
    const float cas_frac = std::clamp((max_cas - 10.0f) / 50.0f, 0.0f, 1.0f);
    const float heat_frac = static_cast<float>(std::clamp(heat_pct / 100.0, 0.0, 1.0));

    float max_hp_add = 0.0f;
    for (int i = 0; i < 4; ++i) {
        if (armor_tiers[i] == ArmorWeightClass::Heavy) ++out.heavy_armor_count;
        else if (armor_tiers[i] == ArmorWeightClass::Medium) ++out.medium_armor_count;
        else if (armor_tiers[i] == ArmorWeightClass::Light) ++out.light_armor_count;
        max_hp_add += armor_max_hp_bonus_per_piece(armor_tiers[i]);
    }
    out.max_hp_mult = std::clamp(1.0f + max_hp_add, 1.0f, 1.28f);

    float phys_abs_add = 0.0f;
    float elem_abs_add = 0.0f;
    float phys_atk_add = 0.0f;
    float spell_atk_add = 0.0f;
    int32_t poise_add = 0;
    int32_t cast_add = 0;

    // --- Rings (flat + live stat scaling, anti-double-dip capped) ---
    const bool has_life = player_has_ring(rings, RingPatchKind::Life);
    const bool has_sun = player_has_ring(rings, RingPatchKind::SunPrincess);
    if (has_life) {
        out.hp_regen_per_sec = std::max(out.hp_regen_per_sec, std::clamp(1 + vig / 35, 1, 3));
    }
    if (has_sun) {
        out.hp_regen_per_sec += std::clamp(1 + (vig + fth) / 70, 1, 3);
    }
    if (player_has_ring(rings, RingPatchKind::Chloranthy)) {
        out.kill_stamina_burst += std::clamp(20 + end, 20, 75);
    }
    if (player_has_ring(rings, RingPatchKind::Havel)) {
        phys_abs_add += std::clamp(0.02f + 0.001f * static_cast<float>(std::max(0, vit - 10)), 0.02f, 0.06f);
    }
    if (player_has_ring(rings, RingPatchKind::SteelProtection)) {
        phys_abs_add += std::clamp(0.0008f * static_cast<float>(std::max(0, vit - 10)), 0.0f, 0.03f);
    }
    if (player_has_ring(rings, RingPatchKind::Wolf)) {
        poise_add += std::clamp(15 + std::max(0, vit - 10) / 2 + out.heavy_armor_count * 6, 15, 65);
    }
    if (player_has_ring(rings, RingPatchKind::Favor)) {
        phys_atk_add += std::clamp(0.0003f * static_cast<float>(sl), 0.0f, 0.04f);
    }
    if (player_has_ring(rings, RingPatchKind::RedTearstone)) {
        out.low_hp_lifesteal = std::clamp(10 + (str + dex) / 5, 10, 35);
    }
    if (player_has_ring(rings, RingPatchKind::BlueTearstone)) {
        out.low_hp_regen_per_sec = std::clamp(4 + vig / 16, 4, 8);
    }
    if (player_has_ring(rings, RingPatchKind::GoldSerpent)) {
        phys_atk_add += std::clamp(0.001f * static_cast<float>(std::max(0, lck - 10)), 0.0f, 0.04f);
    }
    if (player_has_ring(rings, RingPatchKind::SilverSerpent)) {
        phys_atk_add += 0.05f * heat_frac + std::clamp(0.0008f * static_cast<float>(std::max(0, lck - 10)), 0.0f, 0.03f);
    }
    if (player_has_ring(rings, RingPatchKind::Flynns) && load < 0.45f) {
        phys_atk_add += std::clamp((0.45f - load) * 0.22f + 0.0008f * static_cast<float>(std::max(0, dex - 10)), 0.0f, 0.10f);
    }
    if (player_has_ring(rings, RingPatchKind::Leo)) {
        phys_atk_add += std::clamp(0.001f * static_cast<float>(std::max(0, std::max(str, dex) - 10)), 0.0f, 0.05f);
    }
    if (player_has_ring(rings, RingPatchKind::Hornet)) {
        phys_atk_add += std::clamp(0.0012f * static_cast<float>(std::max(0, dex - 10)), 0.0f, 0.06f);
    }
    if (player_at_full_hp && player_has_ring(rings, RingPatchKind::LloydsSword)) {
        phys_atk_add += std::clamp(0.0005f * static_cast<float>(sl), 0.0f, 0.05f);
    }
    if (player_at_full_hp && player_has_ring(rings, RingPatchKind::LloydsShield)) {
        phys_abs_add += std::clamp(0.0006f * static_cast<float>(std::max(0, (vig + vit) / 2 - 10)), 0.0f, 0.03f);
    }

    // Clutch rings scale elemental damage moderately with INT/FTH (on top of base 1.15f RAM patch)
    const float clutch_bonus = 0.05f * cas_frac;
    if (player_has_ring(rings, RingPatchKind::MagicClutch))     out.magic_atk_mult   += clutch_bonus;
    if (player_has_ring(rings, RingPatchKind::LightningClutch)) out.thunder_atk_mult += clutch_bonus;
    if (player_has_ring(rings, RingPatchKind::FireClutch))      out.fire_atk_mult    += clutch_bonus;
    if (player_has_ring(rings, RingPatchKind::DarkClutch))      out.dark_atk_mult    += clutch_bonus;

    // --- Weapons (stat scaling by class) ---
    const bool has_cat = (right_wep == WeaponClassTweak::Catalyst || left_wep == WeaponClassTweak::Catalyst);
    switch (right_wep) {
        case WeaponClassTweak::UltraHeavy:
            if (str > 20) {
                const float sf = std::clamp(static_cast<float>(str - 20) / 40.0f, 0.0f, 1.0f);
                phys_atk_add += 0.15f * sf;
                poise_add += static_cast<int32_t>(std::lround(15.0f * sf));
            }
            break;
        case WeaponClassTweak::Dagger:
            out.kill_stamina_burst += std::clamp(12 + dex / 2, 12, 42);
            phys_atk_add += std::clamp(0.0015f * static_cast<float>(std::max(0, dex - 10)), 0.0f, 0.08f);
            break;
        case WeaponClassTweak::ShieldPierce:
        case WeaponClassTweak::KatanaOrCurved: {
            const float df = std::clamp(static_cast<float>(std::max(0, dex - 10)) / 50.0f, 0.0f, 1.0f);
            const float lf = std::clamp(static_cast<float>(std::max(0, lck - 10)) / 40.0f, 0.0f, 1.0f);
            phys_atk_add += 0.07f * df + 0.06f * lf;
            out.stamina_recover_bonus += 3;
            break;
        }
        case WeaponClassTweak::HammerOrMace: {
            const float sf = std::clamp(static_cast<float>(std::max(0, str - 12)) / 45.0f, 0.0f, 1.0f);
            phys_atk_add += 0.10f * sf;
            poise_add += static_cast<int32_t>(std::lround(12.0f * sf));
            break;
        }
        case WeaponClassTweak::Standard: {
            const float bf = std::clamp(static_cast<float>(std::max(0, std::max(str, dex) - 10)) / 50.0f, 0.0f, 1.0f);
            phys_atk_add += 0.07f * bf;
            break;
        }
        case WeaponClassTweak::Ranged: {
            const float rf = std::clamp(static_cast<float>(std::max(0, std::max(str, dex) - 10)) / 50.0f, 0.0f, 1.0f);
            phys_atk_add += 0.08f * rf;
            break;
        }
        case WeaponClassTweak::Catalyst:
        case WeaponClassTweak::SmallShield:
        case WeaponClassTweak::MediumShield:
        case WeaponClassTweak::Greatshield:
        case WeaponClassTweak::None:
            break;
    }
    if (has_cat) {
        spell_atk_add += 0.06f + 0.10f * cas_frac;
        out.kill_fp_restore = std::clamp(5 + att / 2, 5, 30);
    }

    // Active shield synergy (scaled by VIT/STR)
    const float sh_sf = std::clamp(static_cast<float>(std::max(0, std::max(vit, str) - 10)) / 40.0f, 0.0f, 1.0f);
    for (WeaponClassTweak wt : {right_wep, left_wep}) {
        if (wt == WeaponClassTweak::SmallShield) {
            poise_add += 4 + static_cast<int32_t>(std::lround(2.0f * sh_sf));
            phys_abs_add += 0.02f;
        } else if (wt == WeaponClassTweak::MediumShield) {
            poise_add += 6 + static_cast<int32_t>(std::lround(2.0f * sh_sf));
            phys_abs_add += 0.03f;
        } else if (wt == WeaponClassTweak::Greatshield) {
            poise_add += 8 + static_cast<int32_t>(std::lround(2.0f * sh_sf));
            phys_abs_add += 0.05f;
        }
    }

    // Universal ring synergy
    for (int i = 0; i < 4; ++i) {
        switch (classify_universal_ring(rings[i])) {
            case UniversalRingCategory::StatRing:
                phys_atk_add += 0.02f;
                spell_atk_add += 0.02f;
                break;
            case UniversalRingCategory::SpellBoost:
                spell_atk_add += 0.04f;
                break;
            case UniversalRingCategory::Stoneplate:
                elem_abs_add += 0.02f;
                break;
            default:
                break;
        }
    }

    // --- Armor (tier flat + scaling + set-piece milestones, capped to keep armor stats meaningful) ---
    if (out.heavy_armor_count > 0) {
        const float vf = std::clamp(static_cast<float>(std::max(0, vit - 10)) / 40.0f, 0.0f, 1.0f);
        poise_add += out.heavy_armor_count * static_cast<int32_t>(std::lround(2.0f + 4.0f * vf));
        phys_abs_add += static_cast<float>(out.heavy_armor_count) * (0.004f + 0.006f * vf);
        if (out.heavy_armor_count >= 2) { poise_add += 8; phys_abs_add += 0.015f; }
        if (out.heavy_armor_count >= 4) { poise_add += 14; phys_abs_add += 0.025f; }
    }
    if (out.medium_armor_count > 0) {
        const float slf = std::clamp(static_cast<float>(sl) / 120.0f, 0.0f, 1.0f);
        const float bonus = static_cast<float>(out.medium_armor_count) * (0.004f + 0.006f * slf);
        phys_abs_add += bonus;
        elem_abs_add += bonus;
    }
    if (out.light_armor_count > 0) {
        const float inv_load = (load < 0.40f) ? std::clamp((0.40f - load) / 0.30f, 0.0f, 1.0f) : 0.0f;
        elem_abs_add += static_cast<float>(out.light_armor_count) * (0.008f + 0.012f * inv_load);
        if (inv_load > 0.0f) {
            out.stamina_recover_bonus += static_cast<int32_t>(std::lround(2.0f + 8.0f * inv_load));
            cast_add += static_cast<int32_t>(std::lround(10.0f + 20.0f * inv_load + 10.0f * cas_frac));
        } else {
            cast_add += static_cast<int32_t>(std::lround(4.0f * cas_frac));
        }
    }

    out.phys_atk_mult = std::clamp(1.0f + phys_atk_add, 1.0f, 1.24f);
    out.magic_atk_mult = std::clamp(out.magic_atk_mult + spell_atk_add, 1.0f, 1.20f);
    out.fire_atk_mult = std::clamp(out.fire_atk_mult + spell_atk_add, 1.0f, 1.20f);
    out.thunder_atk_mult = std::clamp(out.thunder_atk_mult + spell_atk_add, 1.0f, 1.20f);
    out.dark_atk_mult = std::clamp(out.dark_atk_mult + spell_atk_add, 1.0f, 1.20f);
    out.phys_cut_mult = std::clamp(1.0f - std::min(0.14f, phys_abs_add), 0.86f, 1.0f);
    out.elem_cut_mult = std::clamp(1.0f - std::min(0.16f, elem_abs_add), 0.84f, 1.0f);
    out.poise_bonus = static_cast<int16_t>(std::clamp(poise_add, 0, 120));
    out.stamina_recover_bonus = std::clamp(out.stamina_recover_bonus, 0, 24);
    out.virtual_dex_cast_speed = static_cast<uint8_t>(std::clamp(cast_add, 0, 45));
    const int32_t regen_cap = (has_life && has_sun) ? 2 : 4;
    out.hp_regen_per_sec = std::clamp(out.hp_regen_per_sec, 0, regen_cap);
    return out;
}

bool player_has_ring(const int32_t rings[4], RingPatchKind kind) noexcept {
    for (int i = 0; i < 4; ++i) {
        const auto* e = lookup_reworked_ring(rings[i]);
        if (e != nullptr && e->kind == kind) {
            return true;
        }
    }
    return false;
}

CalcCorrectCurve boost_calc_correct_curve(
    const CalcCorrectCurve& orig,
    CalcGraphKind kind) noexcept {
    CalcCorrectCurve out = orig;
    auto enforce_mono = [&]() {
        for (int i = 1; i <= 4; ++i) {
            out.stage_max_grow[i] = std::max(out.stage_max_grow[i], out.stage_max_grow[i - 1]);
        }
    };
    switch (kind) {
        case CalcGraphKind::VigHp:
            out.stage_max_grow[1] = orig.stage_max_grow[1] * 1.50f;
            out.stage_max_grow[2] = orig.stage_max_grow[2] * 1.48f;
            out.stage_max_grow[3] = orig.stage_max_grow[3] * 1.58f;
            out.stage_max_grow[4] = orig.stage_max_grow[4] * 1.65f;
            enforce_mono();
            break;
        case CalcGraphKind::AttFp:
            out.stage_max_grow[1] = orig.stage_max_grow[1] * 1.50f;
            out.stage_max_grow[2] = orig.stage_max_grow[2] * 1.48f;
            out.stage_max_grow[3] = orig.stage_max_grow[3] * 1.48f;
            out.stage_max_grow[4] = orig.stage_max_grow[4] * 1.50f;
            enforce_mono();
            break;
        case CalcGraphKind::EndStamina:
            for (int i = 1; i <= 4; ++i) {
                out.stage_max_grow[i] = orig.stage_max_grow[i] * 1.35f;
            }
            out.stage_max_val[2] = std::max(out.stage_max_val[2], 60.0f);
            out.stage_max_grow[2] = std::max(out.stage_max_grow[2], out.stage_max_grow[1] * 1.22f);
            out.stage_max_grow[3] = std::max(out.stage_max_grow[3], out.stage_max_grow[2] * 1.10f);
            out.stage_max_grow[4] = std::max(out.stage_max_grow[4], out.stage_max_grow[3] * 1.08f);
            break;
        case CalcGraphKind::WeaponSpellScaling:
            for (int i = 1; i <= 4; ++i) {
                out.stage_max_grow[i] = std::clamp(orig.stage_max_grow[i] * 1.42f, orig.stage_max_grow[i], 195.0f);
            }
            enforce_mono();
            break;
    }
    return out;
}

bool StatMasteryBonuses::has_any_bonus() const noexcept {
    return hp_regen_per_sec > 0 || fp_regen_per_sec > 0 ||
           max_stamina_mult > 1.001f || stamina_recover_bonus > 0 ||
           equip_weight_mult > 1.001f || phys_cut_mult < 0.999f || poise_bonus > 0 ||
           phys_atk_mult > 1.001f ||
           guard_stamina_atk_mult > 1.001f || crit_dmg_mult > 1.001f ||
           cast_speed_dex > 0 || elem_cut_mult < 0.999f ||
           spell_atk_mult > 1.001f || luck_dmg_mult > 1.001f || luck_aux_mult > 1.001f;
}

StatMasteryBonuses evaluate_stat_mastery(const PlayerAttributes& stats) noexcept {
    StatMasteryBonuses m{};
    const int32_t vig = std::clamp(stats.vigor, 1, 99);
    const int32_t att = std::clamp(stats.attunement, 1, 99);
    const int32_t end = std::clamp(stats.endurance, 1, 99);
    const int32_t vit = std::clamp(stats.vitality, 1, 99);
    const int32_t str = std::clamp(stats.strength, 1, 99);
    const int32_t dex = std::clamp(stats.dexterity, 1, 99);
    const int32_t intel = std::clamp(stats.intelligence, 1, 99);
    const int32_t fth = std::clamp(stats.faith, 1, 99);
    const int32_t lck = std::clamp(stats.luck, 1, 99);

    const int32_t max_cas = std::max(intel, fth);
    const int32_t att_over = std::max(0, att - 10);
    const int32_t end_over = std::max(0, end - 10);
    const int32_t vit_over = std::max(0, vit - 10);
    const int32_t str_over = std::max(0, str - 10);
    const int32_t dex_over = std::max(0, dex - 10);
    const int32_t cas_over = std::max(0, max_cas - 10);
    const int32_t lck_over = std::max(0, lck - 10);

    // Combined passive HP regen (Life 2 + GearScaling cap 4 + StatMastery VIG cap 4) <= 10 HP/s
    m.hp_regen_per_sec = (vig >= 12) ? std::clamp(1 + (vig - 12) / 13, 1, 4) : 0;
    m.fp_regen_per_sec = (att >= 10) ? std::clamp(1 + (att - 10) / 9, 1, 5) : 0;
    m.max_stamina_mult = std::clamp(1.08f + static_cast<float>(end_over) * 0.0074f, 1.08f, 1.45f);
    m.stamina_recover_bonus = std::clamp(4 + static_cast<int32_t>(std::lround(static_cast<double>(end_over) * 0.65)), 4, 38);
    m.equip_weight_mult = std::clamp(1.04f + static_cast<float>(vit_over) * 0.0045f, 1.04f, 1.22f);
    m.phys_cut_mult = 1.0f - std::clamp(0.02f + static_cast<float>(vit_over) * 0.0045f, 0.0f, 0.24f);
    m.poise_bonus = static_cast<int16_t>(std::clamp(4 + static_cast<int32_t>(std::lround(static_cast<double>(vit_over) * 0.85)), 0, 55));
    m.phys_atk_mult = std::clamp(
        1.03f + static_cast<float>(str_over) * 0.0055f + static_cast<float>(dex_over) * 0.0055f,
        1.0f, 1.55f);
    m.guard_stamina_atk_mult = 1.0f + std::clamp(0.04f + static_cast<float>(str_over) * 0.0055f, 0.0f, 0.30f);
    m.crit_dmg_mult = 1.0f + std::clamp(0.03f + static_cast<float>(dex_over) * 0.0050f, 0.0f, 0.28f);
    m.cast_speed_dex = static_cast<uint8_t>(std::clamp(4 + att_over / 2 + dex_over / 2, 0, 45));
    m.elem_cut_mult = 1.0f - std::clamp(0.02f + static_cast<float>(cas_over) * 0.0038f, 0.0f, 0.20f);
    m.spell_atk_mult = 1.0f + std::clamp(0.04f + static_cast<float>(cas_over) * 0.0065f, 0.0f, 0.34f);
    m.luck_dmg_mult = 1.0f + std::clamp(static_cast<float>(lck_over) * 0.0035f, 0.0f, 0.18f);
    m.luck_aux_mult = 1.0f + std::clamp(0.05f + static_cast<float>(lck_over) * 0.0065f, 0.0f, 0.38f);
    return m;
}

int32_t normalize_weapon_upgrade_level(int32_t raw_weapon_id, bool is_special_plus5) noexcept {
    if (raw_weapon_id <= 0) {
        return 0;
    }
    const int32_t raw_plus = raw_weapon_id % 100;
    if (is_special_plus5) {
        return std::clamp(raw_plus * 2, 0, 10);
    }
    return std::clamp(raw_plus, 0, 10);
}

} // namespace lc::core

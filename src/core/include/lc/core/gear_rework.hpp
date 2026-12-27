#pragma once

#include "lc/core/world_state.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace lc::core {

enum class RingPatchKind : uint8_t {
    Life = 0,
    Chloranthy,
    Havel,
    Favor,
    SteelProtection,
    RedTearstone,
    BlueTearstone,
    Wolf,
    Leo,
    Hornet,
    GoldSerpent,
    SilverSerpent,
    SunPrincess,
    MagicClutch,
    LightningClutch,
    FireClutch,
    DarkClutch,
    Flynns,
    LloydsSword,
    LloydsShield
};

struct RingReworkEntry {
    int32_t base_ring_id = 0; // Base EquipParamAccessory ID (+0..+3 matched via [base, base+3])
    RingPatchKind kind = RingPatchKind::Life;
    const char* name_en = "";
    const char* desc_en = "";
};

const std::vector<RingReworkEntry>& ring_rework_catalog();
const RingReworkEntry* lookup_reworked_ring(int32_t raw_ring_id) noexcept;
std::string format_ring_rework_line(int32_t raw_ring_id, const std::string& lang);

enum class WeaponClassTweak : uint8_t {
    None = 0,
    UltraHeavy,      // UGS / Greataxe / Greathammer: +40% poise, +35% guard stamina, +22% AR, STR scaling
    Dagger,          // Dagger / Thrusting Sword: +15% AR, +30 crit, -15% stamina, DEX kill refund
    ShieldPierce,    // Scythe / Whip: +20% AR, 65% shield pierce, DEX/LCK scaling
    KatanaOrCurved,  // Katana / Curved Sword: +15% AR, -15% stamina, DEX/LCK scaling
    HammerOrMace,    // Hammer / Mace / Club: +18% AR, +45% guard-break & poise, STR scaling
    Catalyst,        // Staff / Flame / Chime / Talisman: +25% scaling, +6..16% spell potency, ATT kill FP
    Standard,        // Straight Sword / Axe / Spear / Halberd / Fist / Torch: +15% AR, +20% guard/poise
    Ranged,          // Bow / Greatbow / Crossbow: +22% AR, +25% poise/stamina dmg, -15% stamina
    SmallShield,     // Small Shield: +10 stab (cap 68), +12% phys (cap 90%), +15% elem (cap 82%), -15% stam
    MediumShield,    // Medium Shield: +12 stab (cap 80), +10% phys (cap 100%), +18% elem (cap 88%)
    Greatshield      // Greatshield: +14 stab (cap 92), 100% phys (>=85), +20% elem (cap 94%), +25% bash AR
};

enum class ArmorWeightClass : uint8_t {
    None = 0,
    Light,
    Medium,
    Heavy
};

enum class UniversalRingCategory : uint8_t {
    None = 0,
    Signature,
    StatRing,
    PrisonersChain,
    SpellBoost,
    Stoneplate,
    ResistBite,
    Calamity,
    CombatUtility
};

bool is_equippable_weapon_id(int32_t row_id) noexcept;
bool is_shield_tweak(WeaponClassTweak tweak) noexcept;
bool is_equippable_protector_id(int32_t row_id) noexcept;
bool is_equippable_ring_id(int32_t row_id) noexcept;
UniversalRingCategory classify_universal_ring(int32_t raw_ring_id) noexcept;
std::string localized_universal_ring_desc(int32_t raw_ring_id);

WeaponClassTweak classify_weapon_tweak(
    uint8_t weapon_category,
    uint8_t wepmotion_category,
    bool is_catalyst = false,
    uint8_t guardmotion_category = 0) noexcept;

float compute_estus_change_rate(
    int32_t upgrade_0_10,
    bool is_ashen,
    float ref_full_heal_rate = -100.0f) noexcept;

float weapon_base_ar_multiplier(WeaponClassTweak tweak) noexcept;
int16_t tweak_weapon_base_ar(int16_t base_ar, float mult) noexcept;
int16_t tweak_weapon_poise_or_stamina(int16_t base_val) noexcept; // +40% poise
int16_t tweak_ultra_stamina_dmg(int16_t base_val) noexcept;       // +35% guard stamina dmg
int16_t tweak_ultra_base_atk(int16_t base_val) noexcept;          // +22% base atk
int16_t tweak_standard_guard_poise(int16_t base_val) noexcept;    // +20% guard/poise
int16_t tweak_ranged_guard_poise(int16_t base_val) noexcept;      // +25% guard/poise
int16_t tweak_greatshield_poise_dmg(int16_t base_val) noexcept;   // +35% poise dmg
int16_t tweak_shield_stability(int16_t base_stab, WeaponClassTweak tier) noexcept;
float tweak_shield_phys_guard(float base_cut, WeaponClassTweak tier) noexcept;
float tweak_shield_elem_guard(float base_cut, WeaponClassTweak tier) noexcept;
int16_t tweak_dagger_critical(int16_t base_throw_atk) noexcept;   // +30 bonus over 100 (clamp 30..100)
uint8_t tweak_shield_pierce(uint8_t base_guard_cut_cancel) noexcept; // >= 65%
int16_t tweak_hammer_guard_poise(int16_t base_val) noexcept;      // +45%
float tweak_catalyst_scaling(float base_correct) noexcept;        // +25%
float tweak_favor_stamina_rate(float base_rate) noexcept;         // >= 1.15x

ArmorWeightClass classify_armor_tier(uint8_t protector_category, float weight) noexcept;
float armor_max_hp_bonus_per_piece(ArmorWeightClass tier) noexcept;
float tweak_armor_absorption(float vanilla_cut_rate, float boost_fraction) noexcept;
float tweak_heavy_poise(float vanilla_poise) noexcept;
int16_t tweak_medium_resist(int16_t vanilla_resist) noexcept;

std::string localized_weapon_tweak_desc(WeaponClassTweak tweak, const std::string& lang);
std::string localized_armor_tier_desc(ArmorWeightClass tier);

struct ComputedGearScaling {
    float max_hp_mult = 1.0f;   // Armor Max HP bonus: Light +3%/pc, Medium +5%/pc, Heavy +7%/pc
    float phys_atk_mult = 1.0f;
    float magic_atk_mult = 1.0f;
    float fire_atk_mult = 1.0f;
    float thunder_atk_mult = 1.0f;
    float dark_atk_mult = 1.0f;
    float phys_cut_mult = 1.0f; // damage-taken multiplier <= 1.0
    float elem_cut_mult = 1.0f; // damage-taken multiplier <= 1.0
    int32_t hp_regen_per_sec = 0;
    int32_t stamina_recover_bonus = 0;
    int16_t poise_bonus = 0;
    uint8_t virtual_dex_cast_speed = 0;
    int32_t kill_stamina_burst = 0;
    int32_t kill_fp_restore = 0;
    int32_t low_hp_lifesteal = 0;
    int32_t low_hp_regen_per_sec = 0;
    int heavy_armor_count = 0;
    int medium_armor_count = 0;
    int light_armor_count = 0;

    bool has_any_bonus() const noexcept;
};

ComputedGearScaling evaluate_gear_scaling(
    const PlayerAttributes& stats,
    const int32_t rings[4],
    WeaponClassTweak right_wep,
    WeaponClassTweak left_wep,
    const ArmorWeightClass armor_tiers[4],
    double heat_pct,
    bool player_at_full_hp = true) noexcept;

bool player_has_ring(const int32_t rings[4], RingPatchKind kind) noexcept;

enum class CalcGraphKind : uint8_t {
    VigHp = 0,
    AttFp,
    EndStamina,
    WeaponSpellScaling
};

struct CalcCorrectCurve {
    float stage_max_val[5]{};
    float stage_max_grow[5]{};
};

CalcCorrectCurve boost_calc_correct_curve(
    const CalcCorrectCurve& orig,
    CalcGraphKind kind) noexcept;

struct StatMasteryBonuses {
    int32_t hp_regen_per_sec = 0;       // VIG: +1..4 HP/s starting at 12 VIG
    int32_t fp_regen_per_sec = 0;       // ATT: +1..5 FP/s starting at 10 ATT
    float max_stamina_mult = 1.0f;      // END: 1.08x..1.45x max stamina via maxStaminaCutRate
    int32_t stamina_recover_bonus = 0;  // END: +4..38 stamina recovery
    float equip_weight_mult = 1.0f;     // VIT: 1.04x..1.22x equip load via equipWeightChangeRate
    float phys_cut_mult = 1.0f;         // VIT: <= 1.0 (up to 24% phys abs)
    int16_t poise_bonus = 0;            // VIT: +4..55 poise
    float phys_atk_mult = 1.0f;         // STR + DEX: +3% + 0.55%/pt each (up to 1.55x)
    float guard_stamina_atk_mult = 1.0f;// STR: poise/guard pressure (+4%..+30%)
    float crit_dmg_mult = 1.0f;         // DEX: crit dmg (+3%..+28%)
    uint8_t cast_speed_dex = 0;         // ATT + DEX virtual dex cast speed (cap 45)
    float elem_cut_mult = 1.0f;         // INT/FTH: <= 1.0 (+2%..20% elem abs)
    float spell_atk_mult = 1.0f;        // INT/FTH: spell potency (+4%..+34%)
    float luck_dmg_mult = 1.0f;         // LCK: all dmg (+0.35%/pt, up to +18%)
    float luck_aux_mult = 1.0f;         // LCK: bleed/poison aux (+5%..+38%)

    bool has_any_bonus() const noexcept;
};

StatMasteryBonuses evaluate_stat_mastery(const PlayerAttributes& stats) noexcept;

int32_t normalize_weapon_upgrade_level(int32_t raw_weapon_id, bool is_special_plus5) noexcept;

} // namespace lc::core

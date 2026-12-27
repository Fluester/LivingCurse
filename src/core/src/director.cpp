#include "lc/core/director.hpp"
#include "lc/core/adaptation.hpp"
#include "lc/core/localization.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>

namespace lc::core {

namespace {

uint64_t splitmix64_dir(uint64_t x) noexcept {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

std::string to_lower_copy(const std::string& s) {
    std::string out = s;
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

double clamp_heat(double v) noexcept {
    return std::clamp(v, 0.0, 100.0);
}

} // namespace

const char* to_string(EclipseType type) noexcept {
    switch (type) {
        case EclipseType::None: return "none";
        case EclipseType::BloodMoon: return "blood_moon";
        case EclipseType::UnstableAsh: return "unstable_ash";
        case EclipseType::ShadowHunt: return "shadow_hunt";
    }
    return "none";
}

EclipseType eclipse_from_string(const std::string& s) noexcept {
    const std::string low = to_lower_copy(s);
    if (low == "blood_moon" || low == "bloodmoon") return EclipseType::BloodMoon;
    if (low == "unstable_ash" || low == "unstableash") return EclipseType::UnstableAsh;
    if (low == "shadow_hunt" || low == "shadowhunt") return EclipseType::ShadowHunt;
    return EclipseType::None;
}

const char* to_string(KillBuffId id) noexcept {
    switch (id) {
        case KillBuffId::Bloodlust:    return "bloodlust";
        case KillBuffId::SecondWind:   return "second_wind";
        case KillBuffId::CrimsonLeech: return "crimson_leech";
        case KillBuffId::IronWill:     return "iron_will";
        case KillBuffId::Executioner:  return "executioner";
        case KillBuffId::SoulHarvest:  return "soul_harvest";
        case KillBuffId::Unbreakable:  return "unbreakable";
        case KillBuffId::SagesHaste:   return "sages_haste";
        case KillBuffId::AshenWell:    return "ashen_well";
    }
    return "bloodlust";
}

std::string localized_kill_buff_name(KillBuffId id) {
    switch (id) {
        case KillBuffId::Bloodlust:    return "Bloodlust";
        case KillBuffId::SecondWind:   return "Second Wind";
        case KillBuffId::CrimsonLeech: return "Crimson Leech";
        case KillBuffId::IronWill:     return "Iron Will";
        case KillBuffId::Executioner:  return "Executioner";
        case KillBuffId::SoulHarvest:  return "Soul Harvest";
        case KillBuffId::Unbreakable:  return "Unbreakable";
        case KillBuffId::SagesHaste:   return "Sage's Haste";
        case KillBuffId::AshenWell:    return "Ashen Well";
    }
    return "Bloodlust";
}

std::string format_kill_buff_detail(const ActiveKillBuff& kb) {
    const int32_t t = std::clamp(kb.tier, 1, 3);
    switch (kb.id) {
        case KillBuffId::Bloodlust:
            return (t == 1) ? "Bloodlust (+15% ATK)" : (t == 2 ? "Bloodlust (+25% ATK)" : "Bloodlust (+35% ATK)");
        case KillBuffId::SecondWind:
            return (t == 1) ? "Second Wind (+30% Stam)" : (t == 2 ? "Second Wind (+50% Stam)" : "Second Wind (+80% Stam)");
        case KillBuffId::CrimsonLeech:
            return (t == 1) ? "Crimson Leech (35 HP/kill)" : (t == 2 ? "Crimson Leech (60 HP/kill)" : "Crimson Leech (95 HP/kill)");
        case KillBuffId::IronWill:
            return (t == 1) ? "Iron Will (+15% Abs)" : (t == 2 ? "Iron Will (+22% Abs)" : "Iron Will (+30% Abs)");
        case KillBuffId::Executioner:
            return (t == 1) ? "Executioner (+15% Phys)" : (t == 2 ? "Executioner (+25% Phys)" : "Executioner (+35% Phys)");
        case KillBuffId::SoulHarvest:
            return (t == 1) ? "Soul Harvest (+40% Souls)" : (t == 2 ? "Soul Harvest (+70% Souls)" : "Soul Harvest (+110% Souls)");
        case KillBuffId::Unbreakable:
            return (t == 1) ? "Unbreakable (+18% Guard)" : (t == 2 ? "Unbreakable (+28% Guard)" : "Unbreakable (+40% Guard)");
        case KillBuffId::SagesHaste:
            return (t == 1) ? "Sage's Haste (+15% Spell, 4 FP/s)" : (t == 2 ? "Sage's Haste (+25% Spell, 7 FP/s)" : "Sage's Haste (+35% Spell, 11 FP/s)");
        case KillBuffId::AshenWell:
            return (t == 1) ? "Ashen Well (6 FP/s, -20% FP)" : (t == 2 ? "Ashen Well (10 FP/s, -30% FP)" : "Ashen Well (15 FP/s, -40% FP)");
    }
    return "Bloodlust";
}

std::string format_buff_gained_subtext(const std::vector<ActiveKillBuff>& buffs) {
    if (buffs.empty()) {
        return {};
    }
    std::string out = "Gained: ";
    for (size_t i = 0; i < buffs.size(); ++i) {
        if (i > 0) out += " \xC2\xB7 ";
        out += format_kill_buff_detail(buffs[i]);
    }
    const int dur = static_cast<int>(std::lround(buffs.front().duration_sec));
    out += " \xE2\x80\x94 " + std::to_string(dur) + "s";
    return out;
}

int32_t kill_buff_speffect_id(KillBuffId id) noexcept {
    // Unused QWC SpEffectParam rows (refs/Paramdex/DS3/Names/SpEffectParam.txt:89-96)
    switch (id) {
        case KillBuffId::Bloodlust:    return 201;
        case KillBuffId::SecondWind:   return 202;
        case KillBuffId::CrimsonLeech: return 203;
        case KillBuffId::IronWill:     return 206;
        case KillBuffId::Executioner:  return 207;
        case KillBuffId::SoulHarvest:  return 208;
        case KillBuffId::Unbreakable:  return 211;
        case KillBuffId::SagesHaste:   return 212;
        case KillBuffId::AshenWell:    return 221;
    }
    return 201;
}

int32_t kill_buff_donor_icon_speffect_id(KillBuffId id) noexcept {
    // Verified vanilla ring SpEffectParam rows whose iconId renders natively under the stamina bar
    switch (id) {
        case KillBuffId::Bloodlust:    return 112066000; // Lloyd's Sword Ring
        case KillBuffId::SecondWind:   return 112001000; // Chloranthy Ring
        case KillBuffId::CrimsonLeech: return 112041000; // Sun Princess Ring
        case KillBuffId::IronWill:     return 112004000; // Ring of Steel Protection
        case KillBuffId::Executioner:  return 112038000; // Hornet Ring
        case KillBuffId::SoulHarvest:  return 112040000; // Covetous Silver Serpent
        case KillBuffId::Unbreakable:  return 112019000; // Wolf Ring
        case KillBuffId::SagesHaste:   return 112028000; // Sage Ring
        case KillBuffId::AshenWell:    return 112061000; // Farron Ring
    }
    return 112066000;
}

int32_t eclipse_speffect_id(EclipseType type) noexcept {
    switch (type) {
        case EclipseType::ShadowHunt:  return director_speffect::kEclipseShadowHunt;
        case EclipseType::BloodMoon:   return director_speffect::kEclipseBloodMoon;
        case EclipseType::UnstableAsh: return director_speffect::kEclipseUnstableAsh;
        case EclipseType::None:
        default:                       return 0;
    }
}

int32_t eclipse_donor_icon_speffect_id(EclipseType type) noexcept {
    switch (type) {
        case EclipseType::ShadowHunt:  return 112043000; // Skull Ring
        case EclipseType::BloodMoon:   return 112059300; // Ring of the Evil Eye+3
        case EclipseType::UnstableAsh: return 112005000; // Flame Stoneplate Ring
        case EclipseType::None:
        default:                       return 0;
    }
}

std::vector<ActiveKillBuff> roll_bloodsworn_kill_buffs(
    int32_t rank,
    const PlayerBuildProfile& build,
    uint64_t seed) {
    const int32_t r = std::clamp(rank, 1, 5);
    size_t count = 1u;
    int32_t tier = 1;
    float dur = 45.0f;
    switch (r) {
        case 1: count = 1u; tier = 1; dur = 45.0f; break;
        case 2: count = 1u; tier = 2; dur = 55.0f; break;
        case 3: count = 2u; tier = 2; dur = 65.0f; break;
        case 4: count = 2u; tier = 3; dur = 75.0f; break;
        case 5: count = 3u; tier = 3; dur = 90.0f; break;
    }

    std::vector<KillBuffId> pool = {
        KillBuffId::Bloodlust,
        KillBuffId::SecondWind,
        KillBuffId::CrimsonLeech,
        KillBuffId::IronWill,
        KillBuffId::Executioner,
        KillBuffId::SoulHarvest
    };
    if (build.uses_shield || build.is_melee) {
        pool.push_back(KillBuffId::Unbreakable);
    }
    if (build.is_caster) {
        pool.push_back(KillBuffId::SagesHaste);
        pool.push_back(KillBuffId::AshenWell);
    }

    std::vector<ActiveKillBuff> out;
    out.reserve(count);
    uint64_t state = splitmix64_dir(seed ^ static_cast<uint64_t>(r * 7919));
    while (out.size() < count && !pool.empty()) {
        state = splitmix64_dir(state);
        const size_t idx = static_cast<size_t>(state % pool.size());
        const KillBuffId chosen = pool[idx];
        pool.erase(pool.begin() + static_cast<ptrdiff_t>(idx));
        out.push_back({chosen, tier, dur, dur, kill_buff_speffect_id(chosen)});
    }
    return out;
}

ZoneBaseline zone_expected_baseline(uint8_t area, uint8_t block, int32_t player_sl) noexcept {
    // Expected Soul Level & weapon upgrade (+0..+10) for every DS3 + Ariandel + Ringed City map
    switch (area) {
        case 40: return (player_sl >= 45) ? ZoneBaseline{80, 9} : ZoneBaseline{8, 0}; // Untended Graves vs Cemetery of Ash
        case 30: return (block >= 1) ? ZoneBaseline{82, 9} : ZoneBaseline{18, 1}; // Lothric Castle vs High Wall
        case 31: return {28, 3};  // Undead Settlement
        case 33: return {38, 4};  // Road of Sacrifices / Crucifixion Woods
        case 35: return {42, 4};  // Cathedral of the Deep
        case 38: return {50, 5};  // Catacombs / Smouldering Lake
        case 37: return {62, 6};  // Irithyll / Anor Londo
        case 39: return {70, 7};  // Irithyll Dungeon / Profaned Capital
        case 34: return {88, 9};  // Grand Archives
        case 32: return {92, 10}; // Archdragon Peak
        case 41: return {100, 10};// Kiln of the First Flame
        case 45: return {85, 9};  // Painted World of Ariandel
        case 50:                  // Dreg Heap
        case 51: return {100, 10};// The Ringed City
        default: return {50, 5};
    }
}

bool is_eligible_boss_victory_soul_bonus(const std::string& model_id, int32_t character_id) noexcept {
    return is_named_boss(model_id, character_id);
}

ModdedPlayerPower estimate_player_modded_power(
    const PlayerAttributes& stats,
    const int32_t rings[4],
    WeaponClassTweak right_wep,
    WeaponClassTweak left_wep,
    const ArmorWeightClass armor_tiers[4],
    bool stat_scaling_enabled,
    bool gear_rework_enabled,
    const std::vector<int32_t>& active_player_speffects) noexcept {
    ModdedPlayerPower out{1.0f, 1.0f, 1.0f};
    const int32_t vig = std::clamp(stats.vigor, 1, 99);
    const int32_t max_melee = std::max(stats.strength, stats.dexterity);
    const int32_t max_cas = std::max(stats.intelligence, stats.faith);
    const bool has_cat = (right_wep == WeaponClassTweak::Catalyst || left_wep == WeaponClassTweak::Catalyst);

    const StatMasteryBonuses m = stat_scaling_enabled ? evaluate_stat_mastery(stats) : StatMasteryBonuses{};
    const ComputedGearScaling gs = gear_rework_enabled
                                       ? evaluate_gear_scaling(stats, rings, right_wep, left_wep, armor_tiers, 0.0, false)
                                       : ComputedGearScaling{};

    float wep_ar_mult = 1.0f;
    if (gear_rework_enabled) {
        const float r_mult = weapon_base_ar_multiplier(right_wep);
        if (r_mult > 1.001f) {
            wep_ar_mult = r_mult;
        } else if (right_wep == WeaponClassTweak::Catalyst || is_shield_tweak(right_wep)) {
            wep_ar_mult = 1.0f;
        } else {
            wep_ar_mult = 1.15f;
        }
    }
    const float calc_melee = stat_scaling_enabled
                                 ? (1.0f + 0.28f * std::clamp(static_cast<float>(std::max(0, max_melee - 10)) / 50.0f, 0.0f, 1.0f))
                                 : 1.0f;
    const float calc_cas = stat_scaling_enabled
                               ? (1.0f + 0.22f * std::clamp(static_cast<float>(std::max(0, max_cas - 10)) / 50.0f, 0.0f, 1.0f))
                               : 1.0f;
    float off_ring_melee = 1.0f;
    float off_ring_cas = 1.0f;
    if (gear_rework_enabled) {
        for (int i = 0; i < 4; ++i) {
            const auto* re = lookup_reworked_ring(rings[i]);
            if (re != nullptr) {
                if (re->kind == RingPatchKind::Leo ||
                    re->kind == RingPatchKind::Hornet ||
                    re->kind == RingPatchKind::Flynns) {
                    off_ring_melee += 0.06f;
                }
                continue;
            }
            switch (classify_universal_ring(rings[i])) {
                case UniversalRingCategory::StatRing:
                    off_ring_melee += 0.03f;
                    off_ring_cas += 0.03f;
                    break;
                case UniversalRingCategory::SpellBoost:
                    off_ring_cas += 0.07f;
                    break;
                case UniversalRingCategory::CombatUtility:
                    off_ring_melee += 0.04f;
                    break;
                default:
                    break;
            }
        }
    }
    const float melee_dps = wep_ar_mult * calc_melee * m.phys_atk_mult * m.luck_dmg_mult * gs.phys_atk_mult * off_ring_melee;
    const float max_elem_gs = std::max({gs.magic_atk_mult, gs.fire_atk_mult, gs.thunder_atk_mult, gs.dark_atk_mult});
    const float cat_buff = (gear_rework_enabled && has_cat) ? 1.14f : 1.0f;
    const float caster_dps = has_cat
                                 ? (cat_buff * calc_cas * m.spell_atk_mult * m.luck_dmg_mult * max_elem_gs * off_ring_cas)
                                 : 1.0f;
    float dps = std::max({1.0f, melee_dps, caster_dps});

    // Split physical vs elemental EHP relative to vanilla (excludes temporary Bloodsworn Kill Buffs)
    const float calc_hp_mult = stat_scaling_enabled
                                   ? (1.38f + 0.22f * std::clamp(static_cast<float>(std::max(0, vig - 12)) / 38.0f, 0.0f, 1.0f))
                                   : 1.0f;
    const float armor_hp_mult = gear_rework_enabled ? gs.max_hp_mult : 1.0f;
    const float armor_ram_phys_ehp = gear_rework_enabled
                                         ? (1.0f + static_cast<float>(gs.heavy_armor_count) * 0.035f +
                                            static_cast<float>(gs.medium_armor_count) * 0.020f +
                                            static_cast<float>(gs.light_armor_count) * 0.005f)
                                         : 1.0f;
    const float armor_ram_elem_ehp = gear_rework_enabled
                                         ? (1.0f + static_cast<float>(gs.heavy_armor_count) * 0.005f +
                                            static_cast<float>(gs.medium_armor_count) * 0.020f +
                                            static_cast<float>(gs.light_armor_count) * 0.015f)
                                         : 1.0f;
    float shield_phys_ehp = 1.0f;
    float shield_elem_ehp = 1.0f;
    if (gear_rework_enabled) {
        auto apply_sh = [&](WeaponClassTweak wt) {
            if (wt == WeaponClassTweak::SmallShield) { shield_phys_ehp = std::max(shield_phys_ehp, 1.04f); shield_elem_ehp = std::max(shield_elem_ehp, 1.02f); }
            else if (wt == WeaponClassTweak::MediumShield) { shield_phys_ehp = std::max(shield_phys_ehp, 1.06f); shield_elem_ehp = std::max(shield_elem_ehp, 1.03f); }
            else if (wt == WeaponClassTweak::Greatshield) { shield_phys_ehp = std::max(shield_phys_ehp, 1.09f); shield_elem_ehp = std::max(shield_elem_ehp, 1.05f); }
        };
        apply_sh(right_wep);
        apply_sh(left_wep);
    }
    const float combined_phys_cut = std::clamp(m.phys_cut_mult * gs.phys_cut_mult, 0.50f, 1.0f);
    const float combined_elem_cut = std::clamp(m.elem_cut_mult * gs.elem_cut_mult, 0.50f, 1.0f);
    float def_ring_phys = 1.0f;
    float def_ring_elem = 1.0f;
    if (gear_rework_enabled) {
        for (int i = 0; i < 4; ++i) {
            const auto* re = lookup_reworked_ring(rings[i]);
            if (re != nullptr) {
                if (re->kind == RingPatchKind::Life) { def_ring_phys *= 1.08f; def_ring_elem *= 1.08f; }
                else if (re->kind == RingPatchKind::Favor) { def_ring_phys *= 1.07f; def_ring_elem *= 1.07f; }
                else if (re->kind == RingPatchKind::SteelProtection) def_ring_phys *= 1.06f;
                else if (re->kind == RingPatchKind::Havel) def_ring_phys *= 1.04f;
                continue;
            }
            switch (classify_universal_ring(rings[i])) {
                case UniversalRingCategory::Stoneplate:
                    def_ring_phys *= 1.05f;
                    def_ring_elem *= 1.10f;
                    break;
                case UniversalRingCategory::StatRing:
                case UniversalRingCategory::ResistBite:
                case UniversalRingCategory::CombatUtility:
                    def_ring_phys *= 1.04f;
                    def_ring_elem *= 1.04f;
                    break;
                case UniversalRingCategory::PrisonersChain:
                    def_ring_phys *= 1.08f;
                    def_ring_elem *= 1.08f;
                    break;
                default:
                    break;
            }
        }
    }

    // Account for vanilla active weapon/body buffs (strictly EXCLUDING temporary Bloodsworn Kill Buffs 201..221 and mod rows)
    bool has_vanilla_atk_buff = false;
    bool has_vanilla_def_buff = false;
    for (int32_t sid : active_player_speffects) {
        if ((sid >= 201 && sid <= 232) || sid == 311 || sid == 312 || sid == 321) {
            continue;
        }
        if (sid == 103563000 || sid == 103770000 || sid == 130021100 ||
            sid == 102435000 || sid == 102445000 || (sid >= 101400000 && sid <= 101450000)) {
            has_vanilla_atk_buff = true;
        }
        if (sid == 103563000 || sid == 103770000 || sid == 130021100 ||
            sid == 102420000 || sid == 103520000) {
            has_vanilla_def_buff = true;
        }
    }
    if (has_vanilla_atk_buff) dps *= 1.08f;
    const float buff_ehp = has_vanilla_def_buff ? 1.06f : 1.0f;

    out.dps_mult = dps;
    out.ehp_mult = std::max(1.0f, calc_hp_mult * armor_hp_mult * armor_ram_phys_ehp * shield_phys_ehp * def_ring_phys * buff_ehp / combined_phys_cut);
    out.elem_ehp_mult = std::max(1.0f, calc_hp_mult * armor_hp_mult * armor_ram_elem_ehp * shield_elem_ehp * def_ring_elem * buff_ehp / combined_elem_cut);
    return out;
}

GearCompensation evaluate_gear_compensation(const PlayerPowerInput& in) noexcept {
    const ZoneBaseline base = zone_expected_baseline(in.map_area, in.map_block, in.soul_level);
    const float sl_ratio = static_cast<float>(std::max(1, in.soul_level) + 10) /
                           static_cast<float>(base.expected_sl + 10);
    const float upg_ratio = static_cast<float>(std::clamp(in.max_weapon_upgrade, 0, 10) + 2) /
                            static_cast<float>(base.expected_upgrade + 2);
    const float gear_score = 0.88f +
                             0.030f * static_cast<float>(std::clamp(in.equipped_armor_count, 0, 4)) +
                             0.025f * static_cast<float>(std::clamp(in.equipped_ring_count, 0, 4)) +
                             0.020f * static_cast<float>(std::clamp(in.reworked_ring_count, 0, 4)) +
                             0.030f * static_cast<float>(std::clamp(in.max_ring_plus, 0, 3));

    GearCompensation c{};
    c.expected_sl = base.expected_sl;
    c.expected_upgrade = base.expected_upgrade;
    c.power_ratio = 0.45f * sl_ratio + 0.35f * upg_ratio + 0.20f * gear_score;

    const float overlevel_excess = std::max(0.0f, c.power_ratio - 1.0f);
    const float elem_ehp = (in.player_modded_elem_ehp_mult > 0.1f) ? in.player_modded_elem_ehp_mult : in.player_modded_ehp_mult;

    // 100% power-ratio compensation relative to starter baseline (1.25x DPS / 1.35x EHP):
    // eliminates mid/late-game dip across SL1..SL125+ while glass cannons stay at 1.0f.
    c.heat_floor_pct = std::clamp(static_cast<double>(overlevel_excess) * 25.0, 0.0, 25.0);
    c.hp_poise_mult = std::max(1.0f, (in.player_modded_dps_mult / 1.25f) + 0.15f * overlevel_excess);
    c.dmg_mult = std::max(1.0f, in.player_modded_ehp_mult / 1.35f);
    c.elem_dmg_mult = std::max(1.0f, elem_ehp / 1.35f);
    return c;
}

AscendedEnemyScale evaluate_ascended_difficulty(
    double heat_pct,
    bool is_boss,
    bool /*is_nightmare*/,
    const GearCompensation& comp,
    bool boss_phase_surge_active,
    int32_t clear_count) noexcept {
    const float t = static_cast<float>(std::clamp(heat_pct / 100.0, 0.0, 1.0));

    // Locked 0% Heat high-intensity baseline, 100% Heat = ~1.98x of 0% Heat across all builds.
    const float base_hp = is_boss ? 2.38f : 2.18f;
    const float peak_hp = is_boss ? 4.72f : 4.32f;
    float raw_hp = (base_hp + (peak_hp - base_hp) * t) * std::max(1.0f, comp.hp_poise_mult);

    const float base_dmg = is_boss ? 1.92f : 1.85f;
    const float peak_dmg = is_boss ? 3.80f : 3.66f;
    const float heat_dmg = base_dmg + (peak_dmg - base_dmg) * t;
    float raw_dmg = heat_dmg * std::max(1.0f, comp.dmg_mult);
    float raw_elem_dmg = heat_dmg * std::max(1.0f, comp.elem_dmg_mult);

    const float base_poise = is_boss ? 1.40f : 1.35f;
    const float peak_poise = is_boss ? 2.05f : 1.95f;
    const float total_poise = (base_poise + (peak_poise - base_poise) * t) * std::max(1.0f, comp.hp_poise_mult);

    const float guard_stamina = is_boss ? (1.25f + (1.55f - 1.25f) * t)
                                        : (1.25f + (1.50f - 1.25f) * t);
    const float act_spd = is_boss ? (1.12f + (1.28f - 1.12f) * t)
                                  : (1.10f + (1.24f - 1.10f) * t);
    const float rec_spd = is_boss ? (1.18f + (1.36f - 1.18f) * t) : act_spd;

    if (is_boss && boss_phase_surge_active) {
        raw_dmg *= 1.12f;
        raw_elem_dmg *= 1.12f;
    }

    // Gently dampen raw multipliers on NG+ cycles to account for native ClearCountCorrectParam scaling.
    const int32_t ng = std::clamp(clear_count, 0, 7);
    if (ng > 0) {
        const float ng_hp_damp = 1.0f / (1.0f + static_cast<float>(ng) * 0.10f);
        const float ng_dmg_damp = 1.0f / (1.0f + static_cast<float>(ng) * 0.08f);
        raw_hp = std::max(base_hp * 0.65f, raw_hp * ng_hp_damp);
        raw_dmg = std::max(1.20f, raw_dmg * ng_dmg_damp);
        raw_elem_dmg = std::max(1.20f, raw_elem_dmg * ng_dmg_damp);
    }

    AscendedEnemyScale s{};
    s.base_npc_hp_mult = base_hp;
    s.total_hp_mult = raw_hp;
    // DS3 *DamageCutRate is incoming damage multiplier: < 1.0f reduces damage taken (raises EHP)
    if (ng > 0) {
        s.sp_incoming_cut_rate = std::clamp(base_hp / std::max(0.5f, raw_hp), 0.12f, 1.45f);
    } else {
        s.sp_incoming_cut_rate = std::clamp(base_hp / std::max(base_hp, raw_hp), 0.12f, 1.0f);
    }
    s.total_dmg_mult = raw_dmg;
    s.total_elem_dmg_mult = raw_elem_dmg;
    s.total_poise_mult = total_poise;
    // DS3 poiseRate (0x1B8) is incoming poise-damage multiplier: < 1.0f makes enemies harder to stagger
    s.sp_poise_rate = std::clamp(base_poise / std::max(base_poise, total_poise), 0.45f, 1.0f);
    s.guard_stamina_dmg_mult = guard_stamina;
    s.action_speed_mult = act_spd;
    s.recovery_speed_mult = rec_spd;
    return s;
}

HeatTier evaluate_heat_tier(double heat_pct) noexcept {
    const double h = clamp_heat(heat_pct);
    HeatTier t{};
    if (h >= 75.0) {
        const double frac = (h - 75.0) / 25.0;
        t.tier = 3;
        t.speed_bonus = static_cast<float>(0.20 + 0.05 * frac);
        t.soul_multiplier = static_cast<float>(2.00 + 0.50 * frac);
        t.elemental_elites = true;
        t.heightened_aggro = true;
    } else if (h >= 50.0) {
        t.tier = 2;
        t.speed_bonus = 0.15f;
        t.soul_multiplier = 1.50f;
        t.elemental_elites = true;
    } else if (h >= 25.0) {
        t.tier = 1;
        t.speed_bonus = 0.10f;
        t.soul_multiplier = 1.25f;
    } else {
        t.tier = 0;
        t.speed_bonus = 0.0f;
        t.soul_multiplier = 1.00f;
    }
    return t;
}

int32_t compute_heat_bonus_souls(int32_t base_souls, double heat_pct, EclipseType active_eclipse) noexcept {
    if (base_souls <= 0) {
        return 0;
    }
    float mult = evaluate_heat_tier(heat_pct).soul_multiplier;
    if (active_eclipse == EclipseType::ShadowHunt) {
        mult *= 2.0f;
    }
    if (mult <= 1.01f) {
        return 0;
    }
    return std::max(0, static_cast<int32_t>(std::lround(static_cast<double>(base_souls) * static_cast<double>(mult - 1.0f))));
}

int32_t compute_boss_victory_bonus_souls(int32_t base_souls, double heat_pct) noexcept {
    if (base_souls <= 0) {
        return 0;
    }
    const double h = clamp_heat(heat_pct) / 100.0; // 0..1
    const double bonus_pct = 0.50 + 0.70 * h;      // +50% .. +120%
    return std::max(0, static_cast<int32_t>(std::lround(static_cast<double>(base_souls) * bonus_pct)));
}

void AiDirector::reset_all() noexcept {
    heat_pct_ = 0.0;
    gear_heat_floor_pct_ = 0.0;
    active_eclipse_ = EclipseType::None;
    eclipse_remaining_sec_ = 0.0;
    eclipse_cooldown_sec_ = 0.0;
    cursed_surge_remaining_sec_ = 0.0;
    auto_eclipse_timer_sec_ = 0.0;
    boss_phase_grace_sec_ = 0.0;
    no_hit_sec_ = 0.0;
    death_streak_ = 0;
    fog_cutoff_active_ = false;
    boss_phase_surge_active_ = false;
    boss_phase_surge_triggered_ = false;
    boss_attempted_in_zone_ = false;
    fast_kill_streak_ = 0;
    time_since_last_kill_sec_ = 999.0;
    blood_bonds_.clear();
    chased_mobs_.clear();
    pending_detonations_.clear();
}

int32_t AiDirector::blood_bond_stacks(uint64_t chr_ptr) const noexcept {
    const auto it = blood_bonds_.find(chr_ptr);
    return (it == blood_bonds_.end()) ? 0 : it->second.stacks;
}

int32_t AiDirector::max_blood_bond_stacks() const noexcept {
    int32_t best = 0;
    for (const auto& [_, st] : blood_bonds_) {
        if (st.stacks > best) best = st.stacks;
    }
    return best;
}

bool AiDirector::is_mob_chased(uint64_t chr_ptr) const noexcept {
    return chased_mobs_.find(chr_ptr) != chased_mobs_.end();
}

float AiDirector::next_detonation_remaining_sec() const noexcept {
    if (pending_detonations_.empty()) {
        return 0.0f;
    }
    double best = 999.0;
    for (const auto& det : pending_detonations_) {
        const double rem = std::max(0.0, det.delay_sec - det.elapsed_sec);
        if (rem < best) best = rem;
    }
    return static_cast<float>(best);
}

float AiDirector::active_aggro_radius_multiplier(uint64_t chr_ptr) const noexcept {
    float mult = 1.0f;
    if (active_eclipse_ == EclipseType::ShadowHunt) {
        mult *= 2.0f;
    }
    if (!fog_cutoff_active_ && is_mob_chased(chr_ptr)) {
        mult *= 1.5f;
    }
    return mult;
}

bool AiDirector::set_heat(double value, bool safe_zone) noexcept {
    if (safe_zone) {
        return false;
    }
    heat_pct_ = clamp_heat(value);
    return true;
}

void AiDirector::set_gear_heat_floor(double floor_pct) noexcept {
    gear_heat_floor_pct_ = std::clamp(floor_pct, 0.0, 25.0);
}

bool AiDirector::trigger_eclipse(EclipseType type, bool safe_zone, bool bypass_cooldown) noexcept {
    if (safe_zone || type == EclipseType::None) {
        return false;
    }
    if (!bypass_cooldown && (active_eclipse_ != EclipseType::None || eclipse_cooldown_sec_ > 0.0)) {
        return false;
    }
    active_eclipse_ = type;
    eclipse_remaining_sec_ = kEclipseDurationSec;
    eclipse_cooldown_sec_ = kEclipseCooldownSec;
    auto_eclipse_timer_sec_ = 0.0;
    return true;
}

bool AiDirector::trigger_boss_phase_surge(bool safe_zone, const Config& cfg) noexcept {
    if (safe_zone || !cfg.ai_director || boss_phase_surge_triggered_) {
        return false;
    }
    boss_phase_surge_triggered_ = true;
    boss_phase_surge_active_ = true;
    heat_pct_ = clamp_heat(heat_pct_ + 20.0);
    // Keep Unstable Ash strictly off bosses; escalate with BloodMoon intensity
    if (active_eclipse_ == EclipseType::None || active_eclipse_ == EclipseType::UnstableAsh) {
        active_eclipse_ = EclipseType::BloodMoon;
        eclipse_remaining_sec_ = kEclipseDurationSec;
    }
    return true;
}

void AiDirector::on_bonfire_rest() noexcept {
    heat_pct_ = 0.0;
    active_eclipse_ = EclipseType::None;
    eclipse_remaining_sec_ = 0.0;
    cursed_surge_remaining_sec_ = 0.0;
    boss_phase_grace_sec_ = 0.0;
    boss_phase_surge_active_ = false;
    boss_phase_surge_triggered_ = false;
    fog_cutoff_active_ = false;
    no_hit_sec_ = 0.0;
    fast_kill_streak_ = 0;
    time_since_last_kill_sec_ = 999.0;
    blood_bonds_.clear();
    chased_mobs_.clear();
    pending_detonations_.clear();
}

void AiDirector::on_player_hit() noexcept {
    no_hit_sec_ = 0.0;
}

void AiDirector::on_player_death() noexcept {
    heat_pct_ = 0.0;
    active_eclipse_ = EclipseType::None;
    eclipse_remaining_sec_ = 0.0;
    cursed_surge_remaining_sec_ = 0.0;
    boss_phase_grace_sec_ = 0.0;
    boss_phase_surge_active_ = false;
    boss_phase_surge_triggered_ = false;
    fog_cutoff_active_ = false;
    no_hit_sec_ = 0.0;
    death_streak_ = std::min(5, death_streak_ + 1);
    fast_kill_streak_ = 0;
    time_since_last_kill_sec_ = 999.0;
    blood_bonds_.clear();
    chased_mobs_.clear();
    pending_detonations_.clear();
}

void AiDirector::on_nemesis_defeated() noexcept {
    heat_pct_ = clamp_heat(heat_pct_ - kNemesisDefeatHeatDrop);
    death_streak_ = 0;
}

void AiDirector::on_nemesis_defeated(bool safe_zone, const Config& cfg) noexcept {
    heat_pct_ = clamp_heat(heat_pct_ - kNemesisDefeatHeatDrop);
    death_streak_ = 0;
    activate_cursed_surge(safe_zone, cfg);
}

bool AiDirector::activate_cursed_surge(bool safe_zone, const Config& cfg) noexcept {
    if (safe_zone || !cfg.cursed_surge) {
        return false;
    }
    cursed_surge_remaining_sec_ = kCursedSurgeDurationSec;
    return true;
}

void AiDirector::on_boss_fog_cutoff(bool active) noexcept {
    fog_cutoff_active_ = active;
    if (active) {
        boss_attempted_in_zone_ = true;
        boss_phase_grace_sec_ = kBossPhaseGraceSec;
        chased_mobs_.clear();
    } else {
        boss_phase_grace_sec_ = 0.0;
        boss_phase_surge_active_ = false;
        boss_phase_surge_triggered_ = false;
    }
}

void AiDirector::on_zone_changed() noexcept {
    boss_attempted_in_zone_ = false;
    boss_phase_grace_sec_ = 0.0;
    boss_phase_surge_active_ = false;
    boss_phase_surge_triggered_ = false;
    fog_cutoff_active_ = false;
    cursed_surge_remaining_sec_ = 0.0;
    no_hit_sec_ = 0.0;
    chased_mobs_.clear();
    blood_bonds_.clear();
    pending_detonations_.clear();
}

bool AiDirector::on_mob_bypassed(uint64_t chr_ptr, int32_t team_type, bool safe_zone, const Config& cfg) {
    if (safe_zone || !cfg.ai_director || !cfg.anti_cheese) {
        return false;
    }
    if (fog_cutoff_active_ || !is_hostile_team_type(team_type) || team_type == 7) {
        return false;
    }
    if (cfg.relax_runpast_after_boss_attempt && boss_attempted_in_zone_) {
        return false;
    }
    const auto [_, inserted] = chased_mobs_.insert(chr_ptr);
    if (inserted) {
        heat_pct_ = clamp_heat(heat_pct_ + kBypassedMobHeatGain * cfg.heat_gain_rate);
    }
    return inserted;
}

void AiDirector::on_fast_kill_chain(bool safe_zone, const Config& cfg) noexcept {
    if (safe_zone || !cfg.ai_director) {
        return;
    }
    heat_pct_ = clamp_heat(heat_pct_ + kFastKillChainHeatGain * cfg.heat_gain_rate);
}

std::vector<BloodBondTarget> AiDirector::on_enemy_killed(
    const ActorRef& dead_enemy,
    const std::vector<ActorRef>& alive_actors,
    bool safe_zone,
    const Config& cfg) {
    std::vector<BloodBondTarget> bonded;
    if (safe_zone || !cfg.ai_director || !is_hostile_team_type(dead_enemy.team_type)) {
        return bonded;
    }

    death_streak_ = 0;
    chased_mobs_.erase(dead_enemy.chr_ptr);
    blood_bonds_.erase(dead_enemy.chr_ptr);

    if (time_since_last_kill_sec_ <= 8.0) {
        ++fast_kill_streak_;
        if (fast_kill_streak_ >= 2) {
            heat_pct_ = clamp_heat(heat_pct_ + kFastKillChainHeatGain * cfg.heat_gain_rate);
            fast_kill_streak_ = 0;
        }
    } else {
        fast_kill_streak_ = 1;
    }
    time_since_last_kill_sec_ = 0.0;

    if (cfg.blood_bond && dead_enemy.is_elite_or_nemesis) {
        for (const auto& actor : alive_actors) {
            if (actor.chr_ptr == 0 || actor.chr_ptr == dead_enemy.chr_ptr) continue;
            if (!is_hostile_team_type(actor.team_type)) continue;
            if (dead_enemy.pos.distance_to(actor.pos) > kBloodBondRadiusMeters) continue;

            auto& st = blood_bonds_[actor.chr_ptr];
            const int32_t prev = st.stacks;
            if (st.stacks < kBloodBondMaxStacks) {
                st.stacks += 1;
            }
            st.remaining_sec = kBloodBondDurationSec;
            bonded.push_back({actor.chr_ptr, st.stacks, st.stacks > prev});
        }
    }

    // Never schedule Unstable Ash explosions on bosses
    if (cfg.eclipse_events && active_eclipse_ == EclipseType::UnstableAsh && dead_enemy.team_type != 7) {
        AshDetonation det{};
        det.source_chr_ptr = dead_enemy.chr_ptr;
        det.pos = dead_enemy.pos;
        det.radius = kUnstableAshRadiusMeters;
        det.elapsed_sec = 0.0;
        det.delay_sec = kUnstableAshDelaySec;
        pending_detonations_.push_back(det);
    }

    return bonded;
}

void AiDirector::schedule_volatile_detonation(uint64_t source_chr_ptr, const Vec3& pos) {
    AshDetonation det{};
    det.source_chr_ptr = source_chr_ptr;
    det.pos = pos;
    det.radius = kUnstableAshRadiusMeters;
    det.elapsed_sec = 0.0;
    det.delay_sec = kUnstableAshDelaySec;
    pending_detonations_.push_back(det);
}

DirectorTickOutput AiDirector::tick(
    double dt_seconds,
    bool safe_zone,
    bool in_boss_fog_cutoff,
    const Config& cfg) {
    DirectorTickOutput out{};
    const double dt = std::clamp(dt_seconds, 0.0, 5.0);

    if (safe_zone || !cfg.ai_director) {
        out.paused = true;
        out.heat_pct = heat_pct_;
        out.tier = current_tier();
        out.active_eclipse = active_eclipse_;
        out.eclipse_remaining_sec = eclipse_remaining_sec_;
        out.eclipse_cooldown_sec = eclipse_cooldown_sec_;
        out.cursed_surge_remaining_sec = cursed_surge_remaining_sec_;
        out.fog_cutoff_active = fog_cutoff_active_;
        out.boss_phase_surge_active = boss_phase_surge_active_;
        out.death_streak = death_streak_;
        out.pending_detonations = pending_detonations_.size();
        out.blood_bonded_count = blood_bonds_.size();
        out.max_blood_bond_stacks = max_blood_bond_stacks();
        out.chased_mob_count = chased_mobs_.size();
        out.next_detonation_remaining_sec = next_detonation_remaining_sec();
        return out;
    }

    if (in_boss_fog_cutoff) {
        boss_phase_grace_sec_ = kBossPhaseGraceSec;
        if (!fog_cutoff_active_) {
            on_boss_fog_cutoff(true);
        }
    } else if (fog_cutoff_active_) {
        boss_phase_grace_sec_ = std::max(0.0, boss_phase_grace_sec_ - dt);
        if (boss_phase_grace_sec_ <= 0.0) {
            on_boss_fog_cutoff(false);
        }
    }

    time_since_last_kill_sec_ += dt;
    no_hit_sec_ += dt;

    // Momentum-reactive Heat - active across all combat zones (including named bosses!)
    if (heat_pct_ < gear_heat_floor_pct_) {
        heat_pct_ = clamp_heat(gear_heat_floor_pct_);
    }
    double momentum_mult = 1.0;
    if (no_hit_sec_ >= 15.0) {
        momentum_mult *= 1.25;
    }
    if (death_streak_ >= 2) {
        momentum_mult *= 0.65;
    }
    heat_pct_ = clamp_heat(heat_pct_ + kPassiveHeatPerSec * cfg.heat_gain_rate * momentum_mult * dt);

    if (eclipse_cooldown_sec_ > 0.0) {
        eclipse_cooldown_sec_ = std::max(0.0, eclipse_cooldown_sec_ - dt);
    }
    if (cursed_surge_remaining_sec_ > 0.0) {
        cursed_surge_remaining_sec_ = std::max(0.0, cursed_surge_remaining_sec_ - dt);
    }

    if (active_eclipse_ != EclipseType::None) {
        eclipse_remaining_sec_ = std::max(0.0, eclipse_remaining_sec_ - dt);
        if (eclipse_remaining_sec_ <= 0.0) {
            active_eclipse_ = EclipseType::None;
            boss_phase_surge_active_ = false;
            out.eclipse_ended = true;
            if (activate_cursed_surge(false, cfg)) {
                out.cursed_surge_started = true;
            }
        }
    }

    // Periodic automatic Eclipse roll when Heat >= 75% (never Unstable Ash during bosses)
    if (cfg.eclipse_events && active_eclipse_ == EclipseType::None && eclipse_cooldown_sec_ <= 0.0 && heat_pct_ >= 75.0) {
        auto_eclipse_timer_sec_ += dt;
        if (auto_eclipse_timer_sec_ >= 20.0) {
            const int32_t pick = (static_cast<int32_t>(heat_pct_) + fast_kill_streak_) % 3;
            EclipseType next_type =
                (pick == 0) ? EclipseType::BloodMoon :
                (pick == 1) ? EclipseType::UnstableAsh :
                              EclipseType::ShadowHunt;
            if (fog_cutoff_active_ && next_type == EclipseType::UnstableAsh) {
                next_type = EclipseType::BloodMoon;
            }
            if (trigger_eclipse(next_type, false, false)) {
                out.eclipse_started = true;
            }
        }
    } else {
        auto_eclipse_timer_sec_ = 0.0;
    }

    for (auto it = blood_bonds_.begin(); it != blood_bonds_.end();) {
        it->second.remaining_sec -= dt;
        if (it->second.remaining_sec <= 0.0) {
            it = blood_bonds_.erase(it);
        } else {
            ++it;
        }
    }

    for (auto it = pending_detonations_.begin(); it != pending_detonations_.end();) {
        it->elapsed_sec += dt;
        if (it->elapsed_sec + 1e-9 >= it->delay_sec) {
            out.matured_detonations.push_back(*it);
            it = pending_detonations_.erase(it);
        } else {
            ++it;
        }
    }

    out.paused = false;
    out.heat_pct = heat_pct_;
    out.tier = current_tier();
    out.active_eclipse = active_eclipse_;
    out.eclipse_remaining_sec = eclipse_remaining_sec_;
    out.eclipse_cooldown_sec = eclipse_cooldown_sec_;
    out.cursed_surge_remaining_sec = cursed_surge_remaining_sec_;
    out.fog_cutoff_active = fog_cutoff_active_;
    out.boss_phase_surge_active = boss_phase_surge_active_;
    out.death_streak = death_streak_;
    out.pending_detonations = pending_detonations_.size();
    out.blood_bonded_count = blood_bonds_.size();
    out.max_blood_bond_stacks = max_blood_bond_stacks();
    out.chased_mob_count = chased_mobs_.size();
    out.next_detonation_remaining_sec = next_detonation_remaining_sec();
    return out;
}

float AiDirector::eclipse_surge_speed_multiplier() const noexcept {
    if (active_eclipse_ == EclipseType::BloodMoon) {
        return 1.12f;
    }
    if (boss_phase_surge_active_) {
        return 1.08f;
    }
    return 1.0f;
}

float AiDirector::blood_bond_speed_multiplier(uint64_t chr_ptr) const noexcept {
    const int32_t stacks = blood_bond_stacks(chr_ptr);
    if (stacks <= 0) {
        return 1.0f;
    }
    return 1.0f + 0.10f * static_cast<float>(std::min(stacks, kBloodBondMaxStacks));
}

float AiDirector::effective_soul_multiplier() const noexcept {
    float mult = current_tier().soul_multiplier;
    if (active_eclipse_ == EclipseType::ShadowHunt) {
        mult *= 2.0f;
    }
    return mult;
}

} // namespace lc::core

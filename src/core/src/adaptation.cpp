#include "lc/core/adaptation.hpp"

#include <algorithm>
#include <cctype>

namespace lc::core {

namespace {

inline constexpr double kThresholdLow = 0.35;
inline constexpr double kThresholdHigh = 0.80;

float lerp_f(float a, float b, double t) noexcept {
    return static_cast<float>(a + (b - a) * std::clamp(t, 0.0, 1.0));
}

bool is_dark_spell_id(int32_t id) noexcept {
    // Verified Dark spells from refs/Paramdex/DS3/Names/Magic.txt
    switch (id) {
        case 1308000: // Deep Soul
        case 1309000: // Great Deep Soul
        case 1603000: // Affinity
        case 1604000: // Great Soul Dregs
        case 1613000: // Dark Edge
        case 2407000: // Black Serpent
        case 2453000: // Black Flame
        case 2600000: // Dark Orb
        case 2610000: // Black Fire Orb
        case 3554000: // Gnaw
        case 3555000: // Dorhys' Gnawing
        case 3581000: // Vow of Silence
        case 3640000: // Dark Blade
        case 3700000: // Dead Again
        case 3730000: // Lifehunt Scythe
        case 3770000: // Deep Protection
            return true;
        default:
            return false;
    }
}

} // namespace

const char* to_string(EnemyAnimPhase phase) noexcept {
    switch (phase) {
        case EnemyAnimPhase::Idle: return "Idle";
        case EnemyAnimPhase::Windup: return "Windup";
        case EnemyAnimPhase::HitboxRelease: return "HitboxRelease";
        case EnemyAnimPhase::Recovery: return "Recovery";
    }
    return "Idle";
}

DamageType classify_spell_element(
    int32_t magic_id,
    int8_t ez_behavior_type,
    CatalystKind catalyst_fallback) noexcept {
    if (magic_id > 0) {
        if (is_dark_spell_id(magic_id)) {
            return DamageType::Dark;
        }
        if (magic_id >= 1200000 && magic_id <= 1999999) {
            return DamageType::Magic;
        }
        if (magic_id >= 2400000 && magic_id <= 2999999) {
            return DamageType::Fire;
        }
        if (magic_id >= 3500000 && magic_id <= 3999999) {
            return DamageType::Lightning;
        }
    }

    if (ez_behavior_type == 0) return DamageType::Magic;
    if (ez_behavior_type == 1) return DamageType::Lightning;
    if (ez_behavior_type == 2) return DamageType::Fire;

    switch (catalyst_fallback) {
        case CatalystKind::Pyromancy: return DamageType::Fire;
        case CatalystKind::Sorcery:   return DamageType::Magic;
        case CatalystKind::Miracle:   return DamageType::Lightning;
        case CatalystKind::None:      return DamageType::Physical;
    }
    return DamageType::Physical;
}

ThrowableInfo classify_throwable_goods_id(int32_t raw_goods_id) noexcept {
    const int32_t id = raw_goods_id & 0x0FFFFFFF;
    if (id <= 0 || (id >= 150 && id <= 199)) {
        // Strictly exclude invalid IDs and Estus / Ashen Estus flasks
        return {false, DamageType::Physical};
    }
    switch (id) {
        case 292: // Firebomb
        case 297: // Black Firebomb
        case 299: // Rope Firebomb
        case 302: // Rope Black Firebomb
            return {true, DamageType::Fire};
        case 300: // Lightning Urn
            return {true, DamageType::Lightning};
        case 290: // Kukri
        case 310: // Throwing Knife
        case 311: // Poison Throwing Knife
        case 315: // Church Guardian Shiv
        case 296: // Undead Hunter Charm
        case 304: // Duel Charm
            return {true, DamageType::Physical};
        default:
            return {false, DamageType::Physical};
    }
}

bool is_nightmare_preset(const Config& cfg) noexcept {
    if (cfg.preset.size() != 9) {
        return false;
    }
    const char* target = "nightmare";
    for (size_t i = 0; i < 9; ++i) {
        if (std::tolower(static_cast<unsigned char>(cfg.preset[i])) != target[i]) {
            return false;
        }
    }
    return true;
}

float active_boss_baseline_speed(bool is_nightmare) noexcept {
    return is_nightmare ? 1.20f : 1.16f;
}

float cast_or_throw_punish_speed(bool is_nightmare) noexcept {
    return is_nightmare ? 1.58f : 1.50f;
}

float enemy_hp_scale_multiplier(bool is_named_boss, bool /*is_nightmare*/) noexcept {
    // unified 0% Heat baseline floor baked into NpcParam::Hp
    return is_named_boss ? 2.38f : 2.18f;
}

float enemy_damage_scale_multiplier(bool /*is_nightmare*/, bool is_named_boss) noexcept {
    // unified 0% Heat baseline outgoing damage (uncapped in dynamic difficulty scaling)
    return is_named_boss ? 1.92f : 1.85f;
}

float enemy_elem_resist_cut_rate(bool is_nightmare) noexcept {
    return is_nightmare ? 0.50f : 0.60f;
}

bool can_scale_npc_team_type(uint8_t team_type) noexcept {
    // Strictly hostile enemy/boss NPC_PARAM_ST::teamType values only.
    // Never touches friendly NPCs (Firekeeper, Andre, vendors, quest NPCs, player summons).
    switch (team_type) {
        case 6:  // Enemy
        case 7:  // Boss
        case 11: // BloodChild
        case 13: // Dragon
        case 24: // Darkwraiths
        case 33: // Giant crabs / Castle dragons
            return true;
        default:
            return false;
    }
}

bool is_boss_fight_active(const BossActivityInput& in) noexcept {
    if (!in.is_named_boss || in.hp <= 0 || in.max_hp <= 0 || in.player_outside_fog_or_safe) {
        return false;
    }
    if (in.hp < in.max_hp) {
        return true;
    }
    return (in.distance_m <= 20.0f) &&
           (in.in_attack || (in.displacement_from_spawn_m >= 1.25f && in.anim_changed_from_initial));
}

float clamp_combined_anim_speed(float raw_speed, bool punish_active, bool is_nightmare) noexcept {
    const float normal_cap = is_nightmare ? kMaxNormalAnimSpeedNightmare : kMaxNormalAnimSpeedHardcore;
    const float ceiling = punish_active ? kMaxEstusPunishAnimSpeed : normal_cap;
    return std::clamp(raw_speed, kMinAnimSpeed, ceiling);
}

double adaptation_intensity(double metric_score) noexcept {
    if (metric_score <= kThresholdLow) {
        return 0.0;
    }
    return std::clamp((metric_score - kThresholdLow) / (kThresholdHigh - kThresholdLow), 0.0, 1.0);
}

AdaptationDecision evaluate_adaptation(
    const CombatProfile& effective,
    const Config& cfg,
    EnemyAnimPhase phase,
    uint32_t combo_index,
    bool estus_punish_active,
    bool cast_throw_punish_active) {
    AdaptationDecision d{};
    const bool nm = is_nightmare_preset(cfg);
    const float normal_cap = nm ? kMaxNormalAnimSpeedNightmare : kMaxNormalAnimSpeedHardcore;

    const double roll_t = adaptation_intensity(effective.panic_roll);
    const double parry_t = adaptation_intensity(effective.parry_spam);
    const double shield_t = adaptation_intensity(effective.shield_turtle);
    const double bstab_t = adaptation_intensity(effective.backstab_fish);
    const double estus_t = adaptation_intensity(effective.estus_panic);
    const double ranged_t = adaptation_intensity(effective.ranged_kite);
    const double spell_t = adaptation_intensity(effective.spell_spam);
    const double throw_t = adaptation_intensity(effective.throwable_spam);

    if (roll_t > 0.0) d.active_tags.push_back(AdaptationTag::RollCatch);
    if (parry_t > 0.0) d.active_tags.push_back(AdaptationTag::AntiParry);
    if (shield_t > 0.0) {
        d.active_tags.push_back(AdaptationTag::AntiShield);
        d.sp_effects.push_back(speffect::kKnightSlayersRing);
    }
    if (bstab_t > 0.0) {
        d.active_tags.push_back(AdaptationTag::AntiBackstab);
        d.turn_rate_boost = lerp_f(0.35f, 0.75f, bstab_t);
    }
    if (estus_t > 0.0) d.active_tags.push_back(AdaptationTag::EstusPunish);
    if (spell_t > 0.0) d.active_tags.push_back(AdaptationTag::AntiCaster);
    if (throw_t > 0.0) d.active_tags.push_back(AdaptationTag::AntiThrowables);
    if (ranged_t > 0.0 && spell_t <= 0.0 && throw_t <= 0.0) {
        d.active_tags.push_back(AdaptationTag::RangedGapClose);
    }
    if (spell_t > 0.0 || throw_t > 0.0 || ranged_t > 0.0) {
        d.sp_effects.push_back(speffect::kEnemyAdaptedAntiRanged);
    }

    // Adaptive resistances with strict anti-sponge caps and tuned enemy-only SpEffects (5020..5023)
    double dom_share = 0.0;
    const DamageType dom_type = effective.dominant_damage_type(dom_share);
    const double dmg_t = adaptation_intensity(dom_share);
    if (dmg_t > 0.0) {
        d.resist_type = dom_type;
        if (dom_type == DamageType::Physical) {
            const double raw_target = cfg.max_elem_resist_cap * dmg_t;
            d.applied_resist_value = std::min(raw_target, cfg.max_phys_resist_cap);
            if (raw_target > cfg.max_phys_resist_cap) {
                d.aggression_overflow = static_cast<float>(raw_target - cfg.max_phys_resist_cap);
            }
            d.active_tags.push_back(AdaptationTag::ResistPhysical);
            if (dmg_t < 0.25) d.sp_effects.push_back(speffect::kEnemyPhysResistLow);
            else if (dmg_t < 0.55) d.sp_effects.push_back(speffect::kEnemyPhysResistMid);
            else if (dmg_t < 0.85) d.sp_effects.push_back(speffect::kEnemyPhysResistHigh);
            else d.sp_effects.push_back(speffect::kEnemyPhysResistMax);
        } else {
            d.applied_resist_value = std::min(cfg.max_elem_resist_cap * dmg_t, cfg.max_elem_resist_cap);
            const bool high_tier = (dmg_t >= 0.60);
            switch (dom_type) {
                case DamageType::Fire:
                    d.active_tags.push_back(AdaptationTag::ResistFire);
                    d.sp_effects.push_back(speffect::kEnemyAdaptedFire);
                    break;
                case DamageType::Lightning:
                    d.active_tags.push_back(AdaptationTag::ResistLightning);
                    d.sp_effects.push_back(speffect::kEnemyAdaptedLightning);
                    break;
                case DamageType::Magic:
                    d.active_tags.push_back(AdaptationTag::ResistMagic);
                    d.sp_effects.push_back(speffect::kEnemyAdaptedMagic);
                    break;
                case DamageType::Dark:
                    d.active_tags.push_back(AdaptationTag::ResistDark);
                    d.sp_effects.push_back(speffect::kEnemyAdaptedDark);
                    break;
                case DamageType::Bleed:
                    d.active_tags.push_back(AdaptationTag::ResistBleed);
                    d.sp_effects.push_back(high_tier ? speffect::kBloodbiteRing1 : speffect::kBloodbiteRing);
                    break;
                case DamageType::Frost:
                    d.active_tags.push_back(AdaptationTag::ResistFrost);
                    d.sp_effects.push_back(speffect::kSiegbrauFrost);
                    if (high_tier) d.sp_effects.push_back(speffect::kFleshbiteRing1);
                    break;
                case DamageType::Physical:
                    break;
            }
        }
    }

    // 1. Smooth Estus / Cast / Throw Punish (shared ceiling: 1.65x)
    if (estus_punish_active && (phase == EnemyAnimPhase::Recovery || phase == EnemyAnimPhase::Idle)) {
        const double intensity = std::max(0.5, estus_t);
        d.anim_speed = lerp_f(1.48f, kMaxEstusPunishAnimSpeed, intensity);
        d.speed_reason = "estus_punish";
        return d;
    }
    if (cast_throw_punish_active &&
        (phase == EnemyAnimPhase::Idle || phase == EnemyAnimPhase::Recovery || phase == EnemyAnimPhase::Windup)) {
        d.anim_speed = std::min(cast_or_throw_punish_speed(nm), kMaxEstusPunishAnimSpeed);
        d.speed_reason = "cast_throw_punish";
        return d;
    }

    // 2. Attack phase modulation (sharper roll-catch: 0.58x-0.65x windup -> 1.40x-1.52x snap release)
    if (phase == EnemyAnimPhase::Windup) {
        if (parry_t > 0.0) {
            // Deterministic alternating anti-parry (no RNG casino)
            if ((combo_index % 2u) == 0u) {
                d.anim_speed = 0.58f;
                d.speed_reason = "anti_parry_feint";
            } else {
                d.anim_speed = nm ? 1.32f : 1.26f;
                d.speed_reason = "anti_parry_snap";
            }
        } else if (roll_t > 0.0) {
            d.anim_speed = lerp_f(0.65f, 0.58f, roll_t);
            d.speed_reason = "roll_catch_windup";
        }
    } else if (phase == EnemyAnimPhase::HitboxRelease) {
        if (roll_t > 0.0 || parry_t > 0.0) {
            const double t = std::max(roll_t, parry_t * 0.75);
            d.anim_speed = std::min(lerp_f(nm ? 1.48f : 1.40f, normal_cap, t), normal_cap);
            d.speed_reason = "roll_catch_release";
        }
    } else if (phase == EnemyAnimPhase::Recovery) {
        if (bstab_t > 0.0 || estus_t > 0.0 || spell_t > 0.0 || throw_t > 0.0 || roll_t > 0.0) {
            const double rec_t = std::max({bstab_t, estus_t, spell_t, throw_t, roll_t * 0.8});
            d.anim_speed = lerp_f(1.25f, 1.40f, rec_t);
            d.speed_reason = "tight_recovery";
        } else if (d.aggression_overflow > 0.0f) {
            d.anim_speed = std::min(1.30f, 1.0f + d.aggression_overflow * 0.8f);
            d.speed_reason = "aggression_overflow";
        }
    }

    return d;
}

float combine_enemy_anim_speed(
    EnemyAnimPhase phase,
    float decision_speed,
    float asc_speed,
    float eclipse_or_surge_mult,
    float extra_actor_mult,
    bool punish_active,
    bool is_nightmare) noexcept {
    if (phase == EnemyAnimPhase::Idle && !punish_active) {
        return 1.0f;
    }
    const float base = (decision_speed < 1.0f)
                           ? decision_speed
                           : std::max(decision_speed, asc_speed);
    const float raw = base * std::max(1.0f, eclipse_or_surge_mult) * std::max(1.0f, extra_actor_mult);
    return clamp_combined_anim_speed(raw, punish_active, is_nightmare);
}

bool can_enemy_receive_estus_punish(
    float distance_m,
    float dy_abs_m,
    int32_t anim_id,
    EnemyAnimPhase phase,
    int32_t hp,
    int32_t max_hp,
    bool is_locked) noexcept {
    if (distance_m > 14.0f || dy_abs_m > 3.5f) {
        return false;
    }
    const bool is_idle_anim = (anim_id == 0 || anim_id == 700 || anim_id == 701 || anim_id == 702);
    const bool engaged = is_locked || (max_hp > 0 && hp < max_hp) || (phase != EnemyAnimPhase::Idle);
    if (is_idle_anim && !engaged) {
        return false;
    }
    return true;
}

} // namespace lc::core

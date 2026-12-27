#include "lc/core/profiler.hpp"

#include <algorithm>
#include <cmath>

namespace lc::core {

const char* to_string(DamageType type) noexcept {
    switch (type) {
        case DamageType::Physical: return "physical";
        case DamageType::Fire: return "fire";
        case DamageType::Lightning: return "lightning";
        case DamageType::Dark: return "dark";
        case DamageType::Magic: return "magic";
        case DamageType::Bleed: return "bleed";
        case DamageType::Frost: return "frost";
    }
    return "physical";
}

double CombatProfile::damage_share(DamageType type) const noexcept {
    switch (type) {
        case DamageType::Physical: return dmg_physical;
        case DamageType::Fire: return dmg_fire;
        case DamageType::Lightning: return dmg_lightning;
        case DamageType::Dark: return dmg_dark;
        case DamageType::Magic: return dmg_magic;
        case DamageType::Bleed: return dmg_bleed;
        case DamageType::Frost: return dmg_frost;
    }
    return 0.0;
}

DamageType CombatProfile::dominant_damage_type(double& out_share) const noexcept {
    DamageType best_type = DamageType::Physical;
    double best_val = dmg_physical;

    auto check = [&](DamageType t, double v) {
        if (v > best_val) {
            best_val = v;
            best_type = t;
        }
    };
    check(DamageType::Fire, dmg_fire);
    check(DamageType::Lightning, dmg_lightning);
    check(DamageType::Dark, dmg_dark);
    check(DamageType::Magic, dmg_magic);
    check(DamageType::Bleed, dmg_bleed);
    check(DamageType::Frost, dmg_frost);

    out_share = best_val;
    return best_type;
}

nlohmann::json profile_to_json(const CombatProfile& p) {
    return {
        {"panic_roll", p.panic_roll},
        {"roll_dir_back", p.roll_dir_back},
        {"roll_dir_left", p.roll_dir_left},
        {"roll_dir_right", p.roll_dir_right},
        {"shield_turtle", p.shield_turtle},
        {"parry_spam", p.parry_spam},
        {"backstab_fish", p.backstab_fish},
        {"estus_panic", p.estus_panic},
        {"ranged_kite", p.ranged_kite},
        {"spell_spam", p.spell_spam},
        {"throwable_spam", p.throwable_spam},
        {"dmg_physical", p.dmg_physical},
        {"dmg_fire", p.dmg_fire},
        {"dmg_lightning", p.dmg_lightning},
        {"dmg_dark", p.dmg_dark},
        {"dmg_magic", p.dmg_magic},
        {"dmg_bleed", p.dmg_bleed},
        {"dmg_frost", p.dmg_frost},
        {"combat_seconds", p.combat_seconds},
        {"updated_at", p.updated_at}
    };
}

void CombatProfiler::set_tuning(double adaptation_speed, double decay_rate) noexcept {
    adaptation_speed_ = std::clamp(adaptation_speed, 0.1, 3.0);
    decay_rate_ = std::clamp(decay_rate, 0.0, 5.0);
}

void CombatProfiler::load_global(const CombatProfile& profile) {
    global_ = profile;
    dirty_ = false;
}

void CombatProfiler::load_bosses(const std::unordered_map<int32_t, BossProfile>& bosses) {
    bosses_ = bosses;
}

void CombatProfiler::clear_all() {
    global_ = CombatProfile{};
    bosses_.clear();
    dirty_ = true;
}

BossProfile& CombatProfiler::ensure_boss(int32_t boss_id) {
    auto& bp = bosses_[boss_id];
    bp.boss_id = boss_id;
    return bp;
}

void CombatProfiler::update_ema(double& target, double sample, double alpha) noexcept {
    const double clamped_sample = std::clamp(sample, 0.0, 1.0);
    const double clamped_alpha = std::clamp(alpha, 0.0, 1.0);
    target = std::clamp((1.0 - clamped_alpha) * target + clamped_alpha * clamped_sample, 0.0, 1.0);
}

void CombatProfiler::normalize_damage_shares(CombatProfile& p) noexcept {
    const double sum = p.dmg_physical + p.dmg_fire + p.dmg_lightning +
                       p.dmg_dark + p.dmg_magic + p.dmg_bleed + p.dmg_frost;
    if (sum > 1e-9) {
        p.dmg_physical /= sum;
        p.dmg_fire /= sum;
        p.dmg_lightning /= sum;
        p.dmg_dark /= sum;
        p.dmg_magic /= sum;
        p.dmg_bleed /= sum;
        p.dmg_frost /= sum;
    }
}

void CombatProfiler::decay_profile(CombatProfile& p, double dt_seconds, double lambda, uint32_t observed_mask) noexcept {
    if (lambda <= 0.0 || dt_seconds <= 0.0) {
        return;
    }
    const double factor = std::exp(-lambda * dt_seconds);
    if ((observed_mask & metric_bit(CombatMetric::PanicRoll)) == 0) p.panic_roll *= factor;
    if ((observed_mask & metric_bit(CombatMetric::ShieldTurtle)) == 0) p.shield_turtle *= factor;
    if ((observed_mask & metric_bit(CombatMetric::ParrySpam)) == 0) p.parry_spam *= factor;
    if ((observed_mask & metric_bit(CombatMetric::BackstabFish)) == 0) p.backstab_fish *= factor;
    if ((observed_mask & metric_bit(CombatMetric::EstusPanic)) == 0) p.estus_panic *= factor;
    if ((observed_mask & metric_bit(CombatMetric::RangedKite)) == 0) p.ranged_kite *= factor;
    if ((observed_mask & metric_bit(CombatMetric::SpellSpam)) == 0) p.spell_spam *= factor;
    if ((observed_mask & metric_bit(CombatMetric::ThrowableSpam)) == 0) p.throwable_spam *= factor;
}

void CombatProfiler::record_style_event(CombatMetric metric, double sample_0_1, int32_t boss_id, int64_t now_unix) {
    const double alpha_g = kAlphaGlobalBase * adaptation_speed_;
    const double alpha_b = kAlphaBossBase * adaptation_speed_;

    auto apply = [&](CombatProfile& p, double alpha) {
        switch (metric) {
            case CombatMetric::PanicRoll: update_ema(p.panic_roll, sample_0_1, alpha); break;
            case CombatMetric::ShieldTurtle: update_ema(p.shield_turtle, sample_0_1, alpha); break;
            case CombatMetric::ParrySpam: update_ema(p.parry_spam, sample_0_1, alpha); break;
            case CombatMetric::BackstabFish: update_ema(p.backstab_fish, sample_0_1, alpha); break;
            case CombatMetric::EstusPanic: update_ema(p.estus_panic, sample_0_1, alpha); break;
            case CombatMetric::RangedKite: update_ema(p.ranged_kite, sample_0_1, alpha); break;
            case CombatMetric::SpellSpam: update_ema(p.spell_spam, sample_0_1, alpha); break;
            case CombatMetric::ThrowableSpam: update_ema(p.throwable_spam, sample_0_1, alpha); break;
        }
        p.updated_at = now_unix;
    };

    apply(global_, alpha_g);
    if (boss_id > 0) {
        apply(ensure_boss(boss_id).profile, alpha_b);
    }
    dirty_ = true;
}

void CombatProfiler::record_spell_cast(DamageType school, int32_t boss_id, int64_t now_unix) {
    // fast in-fight ramp: 2-3 casts cross the 0.35 adaptation threshold mid-fight.
    const double alpha_style_g = std::clamp(0.18 * adaptation_speed_, 0.06, 0.50);
    const double alpha_style_b = std::clamp(0.30 * adaptation_speed_, 0.12, 0.65);
    const double alpha_elem_g = std::clamp(0.22 * adaptation_speed_, 0.08, 0.55);
    const double alpha_elem_b = std::clamp(0.34 * adaptation_speed_, 0.14, 0.70);

    auto apply = [&](CombatProfile& p, double a_style, double a_elem) {
        update_ema(p.spell_spam, 1.0, a_style);
        update_ema(p.ranged_kite, 1.0, a_style * 0.5);
        if (school != DamageType::Physical) {
            update_ema(p.dmg_physical, 0.0, a_elem);
            update_ema(p.dmg_fire, school == DamageType::Fire ? 1.0 : 0.0, a_elem);
            update_ema(p.dmg_lightning, school == DamageType::Lightning ? 1.0 : 0.0, a_elem);
            update_ema(p.dmg_dark, school == DamageType::Dark ? 1.0 : 0.0, a_elem);
            update_ema(p.dmg_magic, school == DamageType::Magic ? 1.0 : 0.0, a_elem);
            update_ema(p.dmg_bleed, school == DamageType::Bleed ? 1.0 : 0.0, a_elem);
            update_ema(p.dmg_frost, school == DamageType::Frost ? 1.0 : 0.0, a_elem);
            normalize_damage_shares(p);
        }
        p.updated_at = now_unix;
    };

    apply(global_, alpha_style_g, alpha_elem_g);
    if (boss_id > 0) {
        apply(ensure_boss(boss_id).profile, alpha_style_b, alpha_elem_b);
    }
    dirty_ = true;
}

void CombatProfiler::record_throwable_use(DamageType elem, int32_t boss_id, int64_t now_unix) {
    // fast in-fight ramp: 2-3 bombs/knives cross 0.35 mid-fight.
    const double alpha_style_g = std::clamp(0.18 * adaptation_speed_, 0.06, 0.50);
    const double alpha_style_b = std::clamp(0.30 * adaptation_speed_, 0.12, 0.65);
    const double alpha_elem_g = std::clamp(0.22 * adaptation_speed_, 0.08, 0.55);
    const double alpha_elem_b = std::clamp(0.34 * adaptation_speed_, 0.14, 0.70);

    auto apply = [&](CombatProfile& p, double a_style, double a_elem) {
        update_ema(p.throwable_spam, 1.0, a_style);
        update_ema(p.ranged_kite, 1.0, a_style * 0.5);
        if (elem != DamageType::Physical) {
            update_ema(p.dmg_physical, 0.0, a_elem);
            update_ema(p.dmg_fire, elem == DamageType::Fire ? 1.0 : 0.0, a_elem);
            update_ema(p.dmg_lightning, elem == DamageType::Lightning ? 1.0 : 0.0, a_elem);
            update_ema(p.dmg_dark, elem == DamageType::Dark ? 1.0 : 0.0, a_elem);
            update_ema(p.dmg_magic, elem == DamageType::Magic ? 1.0 : 0.0, a_elem);
            update_ema(p.dmg_bleed, elem == DamageType::Bleed ? 1.0 : 0.0, a_elem);
            update_ema(p.dmg_frost, elem == DamageType::Frost ? 1.0 : 0.0, a_elem);
            normalize_damage_shares(p);
        }
        p.updated_at = now_unix;
    };

    apply(global_, alpha_style_g, alpha_elem_g);
    if (boss_id > 0) {
        apply(ensure_boss(boss_id).profile, alpha_style_b, alpha_elem_b);
    }
    dirty_ = true;
}

void CombatProfiler::record_roll_direction(bool back, bool left, bool right, int32_t boss_id, int64_t now_unix) {
    const double alpha_g = kAlphaGlobalBase * adaptation_speed_;
    const double alpha_b = kAlphaBossBase * adaptation_speed_;

    auto apply = [&](CombatProfile& p, double alpha) {
        update_ema(p.roll_dir_back, back ? 1.0 : 0.0, alpha);
        update_ema(p.roll_dir_left, left ? 1.0 : 0.0, alpha);
        update_ema(p.roll_dir_right, right ? 1.0 : 0.0, alpha);
        const double sum = p.roll_dir_back + p.roll_dir_left + p.roll_dir_right;
        if (sum > 1e-9) {
            p.roll_dir_back /= sum;
            p.roll_dir_left /= sum;
            p.roll_dir_right /= sum;
        }
        p.updated_at = now_unix;
    };

    apply(global_, alpha_g);
    if (boss_id > 0) {
        apply(ensure_boss(boss_id).profile, alpha_b);
    }
    dirty_ = true;
}

void CombatProfiler::record_damage_dealt(DamageType type, double amount, int32_t boss_id, int64_t now_unix) {
    if (amount <= 0.0) {
        return;
    }
    const double alpha_g = kAlphaGlobalBase * adaptation_speed_;
    const double alpha_b = kAlphaBossBase * adaptation_speed_;

    auto apply = [&](CombatProfile& p, double alpha) {
        update_ema(p.dmg_physical, type == DamageType::Physical ? 1.0 : 0.0, alpha);
        update_ema(p.dmg_fire, type == DamageType::Fire ? 1.0 : 0.0, alpha);
        update_ema(p.dmg_lightning, type == DamageType::Lightning ? 1.0 : 0.0, alpha);
        update_ema(p.dmg_dark, type == DamageType::Dark ? 1.0 : 0.0, alpha);
        update_ema(p.dmg_magic, type == DamageType::Magic ? 1.0 : 0.0, alpha);
        update_ema(p.dmg_bleed, type == DamageType::Bleed ? 1.0 : 0.0, alpha);
        update_ema(p.dmg_frost, type == DamageType::Frost ? 1.0 : 0.0, alpha);
        normalize_damage_shares(p);
        p.updated_at = now_unix;
    };

    apply(global_, alpha_g);
    if (boss_id > 0) {
        apply(ensure_boss(boss_id).profile, alpha_b);
    }
    dirty_ = true;
}

void CombatProfiler::tick_active_decay(
    double dt_seconds,
    bool in_combat,
    bool safe_zone,
    int32_t boss_id,
    uint32_t observed_metric_mask,
    int64_t now_unix) {
    // Hard anti-AFK rule: zero decay outside active combat or inside safe zones.
    if (!in_combat || safe_zone || dt_seconds <= 0.0) {
        return;
    }

    decay_profile(global_, dt_seconds, kLambdaGlobalBase * decay_rate_, observed_metric_mask);
    global_.combat_seconds += dt_seconds;
    global_.updated_at = now_unix;

    if (boss_id > 0) {
        auto& bp = ensure_boss(boss_id);
        decay_profile(bp.profile, dt_seconds, kLambdaBossBase * decay_rate_, observed_metric_mask);
        bp.profile.combat_seconds += dt_seconds;
        bp.profile.updated_at = now_unix;
    }
    dirty_ = true;
}

bool CombatProfiler::set_metric_by_name(const std::string& name, double value, int32_t boss_id, int64_t now_unix) {
    const double v = std::clamp(value, 0.0, 1.0);
    auto set_on = [&](CombatProfile& p) -> bool {
        if (name == "panic_roll") p.panic_roll = v;
        else if (name == "roll_dir_back") p.roll_dir_back = v;
        else if (name == "roll_dir_left") p.roll_dir_left = v;
        else if (name == "roll_dir_right") p.roll_dir_right = v;
        else if (name == "shield_turtle") p.shield_turtle = v;
        else if (name == "parry_spam") p.parry_spam = v;
        else if (name == "backstab_fish") p.backstab_fish = v;
        else if (name == "estus_panic") p.estus_panic = v;
        else if (name == "ranged_kite") p.ranged_kite = v;
        else if (name == "spell_spam") p.spell_spam = v;
        else if (name == "throwable_spam") p.throwable_spam = v;
        else if (name == "dmg_physical") p.dmg_physical = v;
        else if (name == "dmg_fire") p.dmg_fire = v;
        else if (name == "dmg_lightning") p.dmg_lightning = v;
        else if (name == "dmg_dark") p.dmg_dark = v;
        else if (name == "dmg_magic") p.dmg_magic = v;
        else if (name == "dmg_bleed") p.dmg_bleed = v;
        else if (name == "dmg_frost") p.dmg_frost = v;
        else return false;
        p.updated_at = now_unix;
        return true;
    };

    if (boss_id > 0) {
        auto& bp = ensure_boss(boss_id);
        if (!set_on(bp.profile)) {
            return false;
        }
    } else {
        if (!set_on(global_)) {
            return false;
        }
    }
    dirty_ = true;
    return true;
}

void CombatProfiler::register_boss_encounter(int32_t boss_id, const std::string& boss_name, bool increment_attempt, int64_t now_unix) {
    if (boss_id <= 0) {
        return;
    }
    auto& bp = ensure_boss(boss_id);
    if (!boss_name.empty()) {
        bp.boss_name = boss_name;
    }
    if (increment_attempt) {
        ++bp.attempts;
    }
    bp.profile.updated_at = now_unix;
    dirty_ = true;
}

CombatProfile CombatProfiler::effective_profile(int32_t boss_id) const {
    if (boss_id <= 0) {
        return global_;
    }
    const auto it = bosses_.find(boss_id);
    if (it == bosses_.end()) {
        return global_;
    }

    const CombatProfile& b = it->second.profile;
    const bool boss_has_data =
        b.panic_roll > 0.0 || b.shield_turtle > 0.0 || b.parry_spam > 0.0 ||
        b.backstab_fish > 0.0 || b.estus_panic > 0.0 || b.ranged_kite > 0.0 ||
        b.spell_spam > 0.0 || b.throwable_spam > 0.0 ||
        b.dmg_physical > 0.0 || b.dmg_fire > 0.0 || b.dmg_lightning > 0.0 ||
        b.dmg_dark > 0.0 || b.dmg_magic > 0.0 || b.dmg_bleed > 0.0 || b.dmg_frost > 0.0;
    if (!boss_has_data) {
        return global_;
    }

    auto blend = [](double g, double bv) {
        return std::clamp(kGlobalBlendWeight * g + kBossBlendWeight * bv, 0.0, 1.0);
    };

    CombatProfile out{};
    out.panic_roll = blend(global_.panic_roll, b.panic_roll);
    out.roll_dir_back = blend(global_.roll_dir_back, b.roll_dir_back);
    out.roll_dir_left = blend(global_.roll_dir_left, b.roll_dir_left);
    out.roll_dir_right = blend(global_.roll_dir_right, b.roll_dir_right);
    out.shield_turtle = blend(global_.shield_turtle, b.shield_turtle);
    out.parry_spam = blend(global_.parry_spam, b.parry_spam);
    out.backstab_fish = blend(global_.backstab_fish, b.backstab_fish);
    out.estus_panic = blend(global_.estus_panic, b.estus_panic);
    out.ranged_kite = blend(global_.ranged_kite, b.ranged_kite);
    out.spell_spam = blend(global_.spell_spam, b.spell_spam);
    out.throwable_spam = blend(global_.throwable_spam, b.throwable_spam);
    out.dmg_physical = blend(global_.dmg_physical, b.dmg_physical);
    out.dmg_fire = blend(global_.dmg_fire, b.dmg_fire);
    out.dmg_lightning = blend(global_.dmg_lightning, b.dmg_lightning);
    out.dmg_dark = blend(global_.dmg_dark, b.dmg_dark);
    out.dmg_magic = blend(global_.dmg_magic, b.dmg_magic);
    out.dmg_bleed = blend(global_.dmg_bleed, b.dmg_bleed);
    out.dmg_frost = blend(global_.dmg_frost, b.dmg_frost);
    out.combat_seconds = b.combat_seconds;
    out.updated_at = std::max(global_.updated_at, b.updated_at);
    return out;
}

} // namespace lc::core

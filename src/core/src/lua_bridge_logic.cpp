#include "lc/core/lua_bridge_logic.hpp"
#include "lc/core/adaptation.hpp"

#include <algorithm>
#include <cmath>

namespace lc::core {

double LuaWeightMultipliers::max_multiplier() const noexcept {
    return std::max({gap_closer, anti_backstab, forward_combo, anti_parry, estus_punish});
}

double query_lua_bias(
    const CombatProfile& effective,
    const std::string& metric_name,
    bool safe_zone,
    bool module_enabled) noexcept {
    if (safe_zone || !module_enabled) {
        return 0.0;
    }

    double val = 0.0;
    if (metric_name == "panic_roll") val = effective.panic_roll;
    else if (metric_name == "roll_dir_back") val = effective.roll_dir_back;
    else if (metric_name == "roll_dir_left") val = effective.roll_dir_left;
    else if (metric_name == "roll_dir_right") val = effective.roll_dir_right;
    else if (metric_name == "shield_turtle") val = effective.shield_turtle;
    else if (metric_name == "parry_spam") val = effective.parry_spam;
    else if (metric_name == "backstab_fish") val = effective.backstab_fish;
    else if (metric_name == "estus_panic") val = effective.estus_panic;
    else if (metric_name == "ranged_kite") val = effective.ranged_kite;
    else if (metric_name == "spell_spam") val = effective.spell_spam;
    else if (metric_name == "throwable_spam") val = effective.throwable_spam;
    else if (metric_name == "dmg_physical") val = effective.dmg_physical;
    else if (metric_name == "dmg_fire") val = effective.dmg_fire;
    else if (metric_name == "dmg_lightning") val = effective.dmg_lightning;
    else if (metric_name == "dmg_dark") val = effective.dmg_dark;
    else if (metric_name == "dmg_magic") val = effective.dmg_magic;
    else if (metric_name == "dmg_bleed") val = effective.dmg_bleed;
    else if (metric_name == "dmg_frost") val = effective.dmg_frost;
    else return 0.0;

    return std::clamp(val, 0.0, 1.0);
}

LuaWeightMultipliers compute_lua_weight_multipliers(
    const CombatProfile& effective,
    double heat_norm,
    bool estus_punish_active,
    bool safe_zone,
    bool module_enabled) noexcept {
    LuaWeightMultipliers out{};
    if (safe_zone || !module_enabled) {
        return out;
    }

    const double h = std::clamp(heat_norm, 0.0, 1.0);

    // SPEC §3.4 exact multiplier ranges
    if (effective.ranged_kite >= 0.35) {
        const double intensity = adaptation_intensity(effective.ranged_kite);
        out.gap_closer = 1.6 + 0.6 * intensity; // 1.6x..2.2x
    }
    if (h >= 0.5) {
        out.gap_closer += 0.15 * h;
    }

    if (effective.backstab_fish >= 0.35) {
        const double intensity = adaptation_intensity(effective.backstab_fish);
        out.anti_backstab = 1.8 + 0.6 * intensity; // 1.8x..2.4x
    }

    if (effective.roll_dir_back >= 0.45) {
        out.forward_combo = 1.7;
    }

    if (effective.parry_spam >= 0.35) {
        out.anti_parry = 1.8;
    }

    if (estus_punish_active) {
        out.estus_punish = 2.5;
    }

    return out;
}

std::vector<int32_t> apply_act_weights(
    const std::vector<int32_t>& base_weights,
    const LuaWeightMultipliers& mults) {
    std::vector<int32_t> out = base_weights;
    for (size_t i = 0; i < out.size(); ++i) {
        if (out[i] <= 0) {
            continue;
        }
        double m = 1.0;
        if (i == 0) {
            m = std::max(mults.gap_closer, mults.estus_punish);
        } else if (i == 1) {
            m = mults.anti_backstab;
        } else if (i == 2) {
            m = mults.forward_combo;
        } else if (i == 3) {
            m = mults.anti_parry;
        }
        const int32_t scaled = static_cast<int32_t>(std::lround(static_cast<double>(out[i]) * m));
        out[i] = std::clamp(scaled, 1, 1000);
    }
    return out;
}

} // namespace lc::core

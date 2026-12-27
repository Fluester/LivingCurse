#pragma once

#include "lc/core/profiler.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace lc::core {

struct LuaWeightMultipliers {
    double gap_closer = 1.0;
    double anti_backstab = 1.0;
    double forward_combo = 1.0;
    double anti_parry = 1.0;
    double estus_punish = 1.0;

    double max_multiplier() const noexcept;
};

double query_lua_bias(
    const CombatProfile& effective,
    const std::string& metric_name,
    bool safe_zone,
    bool module_enabled) noexcept;

LuaWeightMultipliers compute_lua_weight_multipliers(
    const CombatProfile& effective,
    double heat_norm,
    bool estus_punish_active,
    bool safe_zone,
    bool module_enabled) noexcept;

std::vector<int32_t> apply_act_weights(
    const std::vector<int32_t>& base_weights,
    const LuaWeightMultipliers& mults);

} // namespace lc::core

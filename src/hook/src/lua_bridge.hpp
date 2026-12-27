#pragma once

#include "aob_scanner.hpp"
#include "lc/core/profiler.hpp"

#include <cstdint>

namespace lc::hook {

struct LuaBridgeTelemetry {
    bool installed = false;
    bool module_enabled = true;
    size_t states_hooked = 0;
    uint64_t bias_calls = 0;
    uint64_t weight_adjusts = 0;
    bool wrapper_attached = false;
    float last_mult = 1.0f;
};

class LuaBridge {
public:
    static LuaBridge& instance() noexcept;

    bool install(const ResolvedAddresses& addrs);
    void update_context(
        const lc::core::CombatProfile& global_profile,
        const lc::core::CombatProfile& boss_profile,
        int32_t active_boss_id,
        double heat_norm,
        bool estus_punish_active,
        bool safe_zone,
        bool module_enabled);

    void request_probe();
    LuaBridgeTelemetry get_telemetry() const;
};

} // namespace lc::hook

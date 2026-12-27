#pragma once

#include "adaptation_runtime.hpp"
#include "lc/core/affix.hpp"
#include "lc/core/config.hpp"
#include "lc/core/world_state.hpp"

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace lc::hook {

struct AffixTelemetry {
    std::string target_affix_label;
    size_t affixed_active_count = 0;
};

struct ActiveAffixInfo {
    uintptr_t chr_ptr = 0;
    std::vector<lc::core::MobAffix> affixes;
};

class AffixRuntime {
public:
    void reset();

    void tick(
        const lc::core::WorldStateSnapshot& snap,
        const lc::core::Config& cfg,
        const std::unordered_map<uintptr_t, int32_t>& nemesis_ranks,
        const std::unordered_map<uintptr_t, std::vector<lc::core::MobAffix>>& nemesis_affixes,
        std::vector<SpEffectRequest>& out_speffects,
        std::vector<std::pair<uintptr_t, lc::core::Vec3>>& out_volatile_deaths);

    std::vector<lc::core::MobAffix> affixes_for(uintptr_t chr_ptr) const;
    std::string format_affixes_for(uintptr_t chr_ptr, const std::string& lang) const;
    std::string boss_affixes_label_for(uintptr_t boss_chr, const std::string& lang) const;
    float speed_multiplier_for(uintptr_t chr_ptr) const;
    std::vector<ActiveAffixInfo> get_active_affixed() const;
    AffixTelemetry get_telemetry() const;

private:
    struct TrackedAffixActor {
        uint64_t seed = 0;
        std::vector<lc::core::MobAffix> affixes;
        bool base_fx_applied = false;
        bool enraged_active = false;
        bool enraged_fx_applied = false;
        bool is_nemesis = false;
        bool is_boss = false;
        int32_t nemesis_rank = 0;
        int32_t max_hp = 0;
        uint64_t last_guard_break_ms = 0;
        uint64_t last_attack_ms = 0;
        uint64_t last_status_hit_ms = 0;
        uint64_t last_ironclad_fx_ms = 0;
        lc::core::Vec3 last_pos{};
    };

    mutable std::mutex mutex_;
    std::unordered_map<uintptr_t, TrackedAffixActor> actors_;
    std::unordered_set<uintptr_t> logged_assigned_;
    int32_t prev_player_hp_ = 0;
    int32_t prev_player_stamina_ = 0;
    AffixTelemetry telemetry_{};
};

} // namespace lc::hook

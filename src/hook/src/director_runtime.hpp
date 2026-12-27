#pragma once

#include "adaptation_runtime.hpp"
#include "lc/core/config.hpp"
#include "lc/core/director.hpp"
#include "lc/core/gear_rework.hpp"
#include "lc/core/nemesis.hpp"
#include "lc/core/world_state.hpp"

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace lc::hook {

struct OverheadCountdownTag {
    uintptr_t source_chr_ptr = 0;
    lc::core::Vec3 pos{};
    float head_height = 1.65f;
    float remaining_sec = 0.0f;
};

struct DirectorHudState {
    double heat_pct = 0.0;
    int32_t heat_tier = 0;
    float soul_multiplier = 1.0f;
    lc::core::EclipseType active_eclipse = lc::core::EclipseType::None;
    std::string eclipse_label;
    float eclipse_remaining_sec = 0.0f;
    bool fog_cutoff_active = false;
    size_t chased_mob_count = 0;
    size_t blood_bonded_count = 0;
    int32_t max_blood_bond_stacks = 0;
    size_t pending_detonations = 0;
    float next_detonation_sec = 0.0f;
    float cursed_surge_remaining_sec = 0.0f;
    std::string cursed_surge_label;
    bool boss_phase_surge_active = false;
    bool paused = true;
    lc::core::ComputedGearScaling gear_scaling{};
    lc::core::StatMasteryBonuses stat_mastery{};
    lc::core::GearCompensation gear_comp{};
    lc::core::PlayerPowerInput power_input{};
    lc::core::AscendedEnemyScale mob_scale{};
    lc::core::AscendedEnemyScale boss_scale{};
};

class DirectorRuntime {
public:
    void reset();

    void tick(
        const lc::core::WorldStateSnapshot& snap,
        const lc::core::Config& cfg,
        double dt_seconds,
        std::vector<SpEffectRequest>& out_speffects,
        BannerState& out_banner,
        bool& out_has_banner,
        bool active_boss_fight = false);

    void on_nemesis_defeated();
    void on_nemesis_defeated(
        const lc::core::WorldStateSnapshot& snap,
        const lc::core::Config& cfg,
        int32_t defeated_rank,
        const lc::core::CombatProfile& profile,
        BannerState& out_banner,
        bool& out_has_banner);
    void register_volatile_death(uintptr_t chr_ptr, const lc::core::Vec3& pos);

    bool ipc_set_heat(double value, const lc::core::WorldStateSnapshot& snap);
    bool ipc_trigger_eclipse(
        const std::string& type_name,
        const lc::core::WorldStateSnapshot& snap,
        const lc::core::Config& cfg,
        BannerState& out_banner);
    bool ipc_kill_nearest_hostile(const lc::core::WorldStateSnapshot& snap);

    std::vector<int32_t> drain_pending_souls(size_t max_count);
    std::vector<SpEffectRequest> drain_pending_speffects(size_t max_count);

    float global_speed_multiplier(const lc::core::Config& cfg) const;
    float action_speed_for(bool is_boss, bool is_recovery, const lc::core::Config& cfg) const;
    float blood_bond_speed_multiplier(uintptr_t chr_ptr) const;
    std::vector<OverheadCountdownTag> get_pending_countdowns() const;
    DirectorHudState get_hud_state() const;

private:
    struct TrackedActor {
        int32_t character_id = 0;
        int32_t team_type = 0;
        int32_t last_hp = 0;
        int32_t max_hp = 0;
        lc::core::Vec3 pos{};
        float min_dist_seen = 999.0f;
        bool took_damage = false;
        bool bypass_reported = false;
        bool is_elite = false;
        bool is_named_boss = false;
        bool elemental_applied = false;
        int32_t blood_bond_fx_stacks = 0;
    };

    void refresh_player_passive_speffects(
        const lc::core::WorldStateSnapshot& snap,
        const lc::core::Config& cfg,
        uint64_t now_ms,
        std::vector<SpEffectRequest>& out_speffects);

    void handle_enemy_death(
        uintptr_t dead_ptr,
        const TrackedActor& dead,
        const lc::core::WorldStateSnapshot& snap,
        const lc::core::Config& cfg,
        std::vector<SpEffectRequest>& out_speffects);

    void handle_matured_detonations(
        const std::vector<lc::core::AshDetonation>& detonations,
        const lc::core::WorldStateSnapshot& snap);

    mutable std::mutex mutex_;
    lc::core::AiDirector director_;
    std::unordered_map<uintptr_t, TrackedActor> tracked_;
    std::vector<int32_t> pending_souls_;
    std::vector<SpEffectRequest> pending_speffects_;

    std::string prev_map_id_;
    int32_t prev_player_hp_ = 0;
    int32_t prev_player_max_hp_ = 0;
    bool prev_player_was_full_hp_ = false;
    bool prev_bonfire_resting_ = false;
    bool prev_fog_cutoff_ = false;
    std::string last_passive_log_map_;
    double tick_accum_sec_ = 0.0;
    uint64_t last_load_or_rest_ms_ = 0;
    uint64_t last_surge_regen_ms_ = 0;
    uint64_t last_tearstone_regen_ms_ = 0;
    uint64_t last_light_perk_ms_ = 0;
    uint64_t last_gear_scale_fx_ms_ = 0;
    uint64_t last_stat_mastery_fx_ms_ = 0;
    uint64_t last_director_sp_update_ms_ = 0;
    uint64_t last_countdown_audio_ms_ = 0;
    lc::core::ComputedGearScaling last_gear_scaling_{};
    lc::core::StatMasteryBonuses last_stat_mastery_{};
    lc::core::GearCompensation last_gear_comp_{};
    lc::core::PlayerPowerInput last_power_input_{};
    lc::core::AscendedEnemyScale last_mob_scale_{};
    lc::core::AscendedEnemyScale last_boss_scale_{};
    int32_t last_clear_count_ = 0;
    std::vector<lc::core::ActiveKillBuff> active_kill_buffs_;
    DirectorHudState hud_{};
};

} // namespace lc::hook

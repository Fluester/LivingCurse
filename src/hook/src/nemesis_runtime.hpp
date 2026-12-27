#pragma once

#include "adaptation_runtime.hpp"
#include "aob_scanner.hpp"
#include "lc/core/config.hpp"
#include "lc/core/database.hpp"
#include "lc/core/nemesis.hpp"
#include "lc/core/world_state.hpp"

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace lc::hook {

struct NemesisHudState {
    bool visible = false;
    std::string display_name;
    std::string title;
    std::string traits_line;
    std::string affixes_line;
    int32_t rank = 1;
    int32_t hp = 0;
    int32_t max_hp = 0;
    float scale = 1.0f;
    float distance = 0.0f;
    size_t active_total = 0;
};

class NemesisRuntime {
public:
    void init(lc::core::Database& db);
    void reload_from_db(lc::core::Database& db);
    void clear();

    void tick(
        const lc::core::WorldStateSnapshot& snap,
        const lc::core::Config& cfg,
        lc::core::Database& db,
        const lc::core::CombatProfile& losing_profile,
        std::vector<SpEffectRequest>& out_speffects,
        BannerState& out_banner,
        bool& out_has_banner,
        bool* out_nemesis_defeated = nullptr,
        int32_t* out_defeated_rank = nullptr,
        float off_comp = 1.0f,
        bool shadow_hunt_active = false,
        double heat_pct = 0.0);

    bool promote_nearest_hostile(
        const lc::core::WorldStateSnapshot& snap,
        const lc::core::Config& cfg,
        lc::core::Database& db,
        const lc::core::CombatProfile& losing_profile,
        BannerState& out_banner);

    bool kill_nearest_nemesis(const lc::core::WorldStateSnapshot& snap);

    std::vector<int32_t> drain_pending_souls(size_t max_count);
    std::vector<SpEffectRequest> drain_pending_speffects(size_t max_count);

    NemesisHudState get_hud_state() const;
    size_t active_count() const;
    std::optional<lc::core::NemesisRecord> first_active_in_map(uint8_t area, uint8_t block) const;

    struct ActiveBloodswornInfo {
        uintptr_t chr_ptr = 0;
        int32_t npc_param_id = 0;
        std::string display_name;
        int32_t rank = 1;
        std::string traits_line;
        std::string status_tag; // "[Healing]", "[Fire Surge]", etc.
        std::vector<lc::core::MobAffix> affixes;
        bool is_engaged = false;
    };

    std::unordered_map<uintptr_t, int32_t> active_ranks_map() const;
    std::unordered_map<uintptr_t, std::vector<lc::core::MobAffix>> active_affixes_map() const;
    std::vector<ActiveBloodswornInfo> get_active_bloodsworn(const std::string& lang) const;
    bool is_active_bloodsworn(uintptr_t chr_ptr) const;
    bool has_hunter_trait_for(uintptr_t chr_ptr) const;
    float speed_multiplier_for(uintptr_t chr_ptr) const;
    void set_hud_affixes_line(const std::string& line);

private:
    struct InitialSpawn {
        lc::core::Vec3 pos{};
        int32_t npc_param_id = 0;
        uint8_t area = 0;
        uint8_t block = 0;
    };

    struct MaterializedNemesis {
        lc::core::NemesisRecord record{};
        uint32_t handle = 0;
        int32_t base_max_hp = 0;
        int32_t boosted_max_hp = 0;
        float applied_scale = 1.0f;
        int32_t current_hp = 0;
        lc::core::Vec3 spawn_pos{};
        lc::core::Vec3 last_pos{};
        float last_distance = 999.0f;
        uint64_t last_attack_ms = 0;
        uint64_t last_rank_fx_ms = 0;
        uint64_t last_damaged_by_player_ms = 0;
        bool is_engaged = false;
        bool sighting_banner_shown = false;
        bool team_infighting_applied = false;
        bool in_bloodsworn_clash = false;
        int32_t orig_team_type = 6;
        int32_t clash_team_type = 0;

        // Crimson Flask (interruptible Estus-style heal + 18.0s cooldown)
        int32_t flask_charges_left = 1;
        bool heal_channel_active = false;
        uint64_t heal_channel_start_ms = 0;
        uint64_t last_flask_ms = 0;
        int32_t heal_channel_start_hp = 0;
        int32_t heal_channel_dmg_taken = 0;

        // Spellblade mid-range elemental surge
        uint64_t spellblade_next_ms = 0;
        bool spellblade_channel_active = false;
        uint64_t spellblade_channel_start_ms = 0;

        std::vector<std::pair<uint64_t, int32_t>> recent_hits;
        uint64_t last_poise_surge_ms = 0;
        uint64_t poise_surge_until_ms = 0;

        std::string status_tag;
        uint64_t status_tag_until_ms = 0;
    };

    void try_materialize_record(
        const lc::core::ActorSnapshot& actor,
        const lc::core::NemesisRecord& match,
        const lc::core::WorldStateSnapshot& snap,
        const lc::core::Config& cfg,
        std::vector<SpEffectRequest>& out_speffects,
        uint64_t now_ms,
        float off_comp = 1.0f,
        double heat_pct = 0.0);

    mutable std::mutex mutex_;
    lc::core::NemesisRegistry registry_;
    std::unordered_map<uintptr_t, InitialSpawn> initial_spawns_;
    std::unordered_map<uintptr_t, MaterializedNemesis> materialized_;
    std::vector<int32_t> pending_souls_;
    std::vector<SpEffectRequest> pending_speffects_;

    std::string prev_map_id_;
    bool prev_bonfire_resting_ = false;
    uint64_t zone_enter_ms_ = 0;
    uint64_t last_hunt_attempt_ms_ = 0;
    uint64_t last_offscreen_clash_ms_ = 0;
    uint64_t last_player_death_ms_ = 0;
    uint64_t last_player_offensive_action_ms_ = 0;
    int32_t prev_player_hp_ = 0;
    int32_t prev_player_fp_ = -1;
    lc::core::DeathPromotionLatch death_latch_{};
    lc::core::LastAttackerInfo last_attacker_{};
    NemesisHudState hud_{};
};

} // namespace lc::hook

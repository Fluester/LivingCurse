#pragma once

#include "aob_scanner.hpp"
#include "lc/core/adaptation.hpp"
#include "lc/core/config.hpp"
#include "lc/core/database.hpp"
#include "lc/core/localization.hpp"
#include "lc/core/profiler.hpp"
#include "lc/core/world_state.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace lc::hook {

struct ProfilerTelemetry {
    lc::core::CombatProfile global{};
    int32_t active_boss_id = 0;
    std::string active_tae_phase = "Idle";
    float active_anim_speed = 1.0f;
    bool estus_punish_active = false;
    bool cast_throw_punish_active = false;
    bool in_combat = false;
    std::string dominant_dmg = "none";
    double dominant_dmg_share = 0.0;
};

struct SpEffectRequest {
    uintptr_t target_chr = 0;
    int32_t sp_effect_id = 0;
    uintptr_t source_chr = 0;
};

enum class BannerStyle : uint8_t {
    Standard = 0,
    BloodswornInvader = 1,
    BuffGained = 2
};

struct BannerState {
    std::string text;
    std::string subtext;
    uint64_t start_ms = 0;
    uint64_t duration_ms = 0;
    BannerStyle style = BannerStyle::Standard;
};

class AdaptationRuntime {
public:
    void init(const std::filesystem::path& db_path, const lc::core::Config& cfg);
    void switch_database(const std::filesystem::path& db_path, const lc::core::Config& cfg);
    bool has_active_boss_fight() const;

    void tick(
        const lc::core::WorldStateSnapshot& snap,
        const ResolvedAddresses& addrs,
        const lc::core::Config& cfg,
        double dt_seconds,
        float director_speed_multiplier = 1.0f,
        const std::function<float(uintptr_t)>& per_actor_speed_mult = nullptr,
        const std::function<bool(uintptr_t)>& has_hunter_trait = nullptr,
        const std::function<std::string(uintptr_t)>& boss_affixes_label = nullptr,
        const std::function<float(bool, bool)>& ascended_speed_fn = nullptr,
        const std::function<bool(uintptr_t)>& is_bloodsworn_fn = nullptr);

    bool set_profile_metric(const std::string& name, double value, int32_t boss_id);
    void clear_db();

    ProfilerTelemetry get_telemetry() const;
    BannerState get_active_banner() const;
    void set_banner(const BannerState& banner);
    lc::core::Database& database() noexcept { return db_; }
    lc::core::CombatProfile global_profile_copy() const;
    lc::core::CombatProfile effective_profile_copy(int32_t boss_id) const;
    void queue_external_speffects(const std::vector<SpEffectRequest>& reqs);

    // Drained safely on DX11 Present (main render thread) to avoid races inside DS3 SpecialEffect lists.
    std::vector<SpEffectRequest> drain_pending_speffects(size_t max_count);

private:
    struct TrackedEnemy {
        int32_t last_anim_id = -1;
        uint32_t combo_index = 0;
        float last_speed = 1.0f;
        lc::core::EnemyAnimPhase last_phase = lc::core::EnemyAnimPhase::Idle;
        int32_t last_hp = 0;
        float last_bleed = 0.0f;
        float last_frost = 0.0f;
        bool hp_synced_to_npc_param = false;
        std::unordered_map<int32_t, uint64_t> applied_speffects_ms;
    };

    void save_if_dirty(bool force = false);
    bool is_estus_anim(const lc::core::PlayerSnapshot& p) const noexcept;
    bool is_spell_cast_anim(const lc::core::PlayerSnapshot& p) const noexcept;
    bool is_throw_or_item_anim(const lc::core::PlayerSnapshot& p) const noexcept;
    void queue_speffect(uintptr_t target_chr, int32_t id, uintptr_t source_chr, TrackedEnemy& te, uint64_t now_ms, const std::string& model_id);

    mutable std::mutex mutex_;
    lc::core::Database db_;
    lc::core::CombatProfiler profiler_;
    std::unordered_map<uintptr_t, TrackedEnemy> enemies_;
    std::vector<SpEffectRequest> pending_speffects_;

    std::string last_player_anim_name_;
    int32_t last_player_anim_id_ = -1;
    bool last_player_iframes_ = false;
    bool last_player_parry_ = false;
    int32_t last_player_hp_ = 0;
    int32_t last_player_fp_ = -1;
    int32_t last_quick_item_id_ = -1;
    int32_t last_quick_item_count_ = -1;
    bool last_cast_anim_ = false;
    bool last_throw_anim_ = false;
    uint64_t last_cast_event_ms_ = 0;
    uint64_t last_throw_event_ms_ = 0;
    uint64_t last_backstab_event_ms_ = 0;
    lc::core::DamageType last_ranged_elem_ = lc::core::DamageType::Physical;
    uint64_t last_damage_taken_ms_ = 0;
    uint64_t last_damage_dealt_ms_ = 0;
    uint64_t estus_punish_until_ms_ = 0;
    uint64_t cast_throw_punish_until_ms_ = 0;
    uint64_t last_combat_ms_ = 0;
    uint64_t last_db_save_ms_ = 0;
    bool was_safe_zone_ = true;

    bool pending_roll_dir_ = false;
    uint64_t roll_start_ms_ = 0;
    lc::core::Vec3 roll_start_pos_{};
    lc::core::Vec3 roll_target_pos_{};
    double guard_accum_sec_ = 0.0;
    int32_t last_player_stamina_ = 0;

    struct BossSpawnTrack {
        lc::core::Vec3 initial_pos{};
        int32_t initial_anim_id = -1;
        bool initialized = false;
        bool engaged = false;
    };

    std::unordered_map<int32_t, std::string> announced_boss_sigs_;
    std::unordered_map<uintptr_t, BossSpawnTrack> boss_tracks_;
    int32_t sticky_boss_id_ = 0;
    uint64_t last_boss_seen_ms_ = 0;
    lc::core::BannerQueue banner_queue_{};
    ProfilerTelemetry telemetry_{};
    ResolvedAddresses last_addrs_{};
};

} // namespace lc::hook

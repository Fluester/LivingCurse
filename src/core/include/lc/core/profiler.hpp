#pragma once

#include "lc/core/config.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>

#include <nlohmann/json.hpp>

namespace lc::core {

enum class CombatMetric : uint32_t {
    PanicRoll = 0,
    ShieldTurtle = 1,
    ParrySpam = 2,
    BackstabFish = 3,
    EstusPanic = 4,
    RangedKite = 5,
    SpellSpam = 6,
    ThrowableSpam = 7
};

inline constexpr uint32_t metric_bit(CombatMetric m) noexcept {
    return 1u << static_cast<uint32_t>(m);
}

enum class DamageType : uint32_t {
    Physical = 0,
    Fire = 1,
    Lightning = 2,
    Dark = 3,
    Magic = 4,
    Bleed = 5,
    Frost = 6
};

const char* to_string(DamageType type) noexcept;

struct CombatProfile {
    double panic_roll = 0.0;
    double roll_dir_back = 0.33;
    double roll_dir_left = 0.33;
    double roll_dir_right = 0.33;
    double shield_turtle = 0.0;
    double parry_spam = 0.0;
    double backstab_fish = 0.0;
    double estus_panic = 0.0;
    double ranged_kite = 0.0;
    double spell_spam = 0.0;
    double throwable_spam = 0.0;

    double dmg_physical = 0.0;
    double dmg_fire = 0.0;
    double dmg_lightning = 0.0;
    double dmg_dark = 0.0;
    double dmg_magic = 0.0;
    double dmg_bleed = 0.0;
    double dmg_frost = 0.0;

    double combat_seconds = 0.0;
    int64_t updated_at = 0;

    double damage_share(DamageType type) const noexcept;
    DamageType dominant_damage_type(double& out_share) const noexcept;
};

struct BossProfile {
    int32_t boss_id = 0;
    std::string boss_name;
    int32_t attempts = 0;
    CombatProfile profile{};
};

nlohmann::json profile_to_json(const CombatProfile& p);

class CombatProfiler {
public:
    static constexpr double kAlphaGlobalBase = 0.05;
    static constexpr double kAlphaBossBase = 0.22;
    static constexpr double kLambdaGlobalBase = 0.0015;
    static constexpr double kLambdaBossBase = 0.006;
    static constexpr double kGlobalBlendWeight = 0.30;
    static constexpr double kBossBlendWeight = 0.70;

    void set_tuning(double adaptation_speed, double decay_rate) noexcept;

    void load_global(const CombatProfile& profile);
    void load_bosses(const std::unordered_map<int32_t, BossProfile>& bosses);
    void clear_all();

    void record_style_event(CombatMetric metric, double sample_0_1, int32_t boss_id = 0, int64_t now_unix = 0);
    void record_spell_cast(DamageType school, int32_t boss_id = 0, int64_t now_unix = 0);
    void record_throwable_use(DamageType elem, int32_t boss_id = 0, int64_t now_unix = 0);
    void record_roll_direction(bool back, bool left, bool right, int32_t boss_id = 0, int64_t now_unix = 0);
    void record_damage_dealt(DamageType type, double amount, int32_t boss_id = 0, int64_t now_unix = 0);

    // Strictly performs ZERO decay if !in_combat || safe_zone || dt_seconds <= 0.0.
    void tick_active_decay(
        double dt_seconds,
        bool in_combat,
        bool safe_zone,
        int32_t boss_id = 0,
        uint32_t observed_metric_mask = 0,
        int64_t now_unix = 0);

    bool set_metric_by_name(const std::string& name, double value, int32_t boss_id = 0, int64_t now_unix = 0);

    void register_boss_encounter(int32_t boss_id, const std::string& boss_name, bool increment_attempt, int64_t now_unix = 0);

    CombatProfile effective_profile(int32_t boss_id = 0) const;

    const CombatProfile& global_profile() const noexcept { return global_; }
    const std::unordered_map<int32_t, BossProfile>& boss_profiles() const noexcept { return bosses_; }
    bool is_dirty() const noexcept { return dirty_; }
    void mark_clean() noexcept { dirty_ = false; }

private:
    BossProfile& ensure_boss(int32_t boss_id);
    static void update_ema(double& target, double sample, double alpha) noexcept;
    static void normalize_damage_shares(CombatProfile& p) noexcept;
    static void decay_profile(CombatProfile& p, double dt_seconds, double lambda, uint32_t observed_mask) noexcept;

    double adaptation_speed_ = 1.0;
    double decay_rate_ = 1.0;
    CombatProfile global_{};
    std::unordered_map<int32_t, BossProfile> bosses_;
    bool dirty_ = false;
};

} // namespace lc::core

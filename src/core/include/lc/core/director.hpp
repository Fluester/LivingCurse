#pragma once

#include "lc/core/config.hpp"
#include "lc/core/gear_rework.hpp"
#include "lc/core/world_state.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace lc::core {

enum class EclipseType : int32_t {
    None = 0,
    BloodMoon = 1,
    UnstableAsh = 2,
    ShadowHunt = 3
};

const char* to_string(EclipseType type) noexcept;
EclipseType eclipse_from_string(const std::string& s) noexcept;

enum class KillBuffId : uint8_t {
    Bloodlust = 0,
    SecondWind = 1,
    CrimsonLeech = 2,
    IronWill = 3,
    Executioner = 4,
    SoulHarvest = 5,
    Unbreakable = 6,
    SagesHaste = 7,
    AshenWell = 8
};

struct PlayerBuildProfile {
    bool is_caster = false;
    bool uses_shield = false;
    bool is_melee = true;
};

struct ActiveKillBuff {
    KillBuffId id = KillBuffId::Bloodlust;
    int32_t tier = 1;           // 1..3
    float duration_sec = 45.0f; // 45, 55, 65, 75, 90
    float remaining_sec = 45.0f;
    int32_t sp_effect_id = 0;   // Unused QWC row 201..208, 211
};

const char* to_string(KillBuffId id) noexcept;
std::string localized_kill_buff_name(KillBuffId id);
std::string format_kill_buff_detail(const ActiveKillBuff& kb);
std::string format_buff_gained_subtext(const std::vector<ActiveKillBuff>& buffs);
int32_t kill_buff_speffect_id(KillBuffId id) noexcept;
int32_t kill_buff_donor_icon_speffect_id(KillBuffId id) noexcept;
int32_t eclipse_speffect_id(EclipseType type) noexcept;
int32_t eclipse_donor_icon_speffect_id(EclipseType type) noexcept;

std::vector<ActiveKillBuff> roll_bloodsworn_kill_buffs(
    int32_t rank,
    const PlayerBuildProfile& build,
    uint64_t seed);

namespace director_speffect {
inline constexpr int32_t kBloodBondRedEyes = 10800;
inline constexpr int32_t kBloodBondPoise = 5361;
inline constexpr int32_t kBloodBondSacredOath = 103563000;
inline constexpr int32_t kBloodMoonEvilEye3 = 112059300;
inline constexpr int32_t kEliteElementalArc = 102435000;
inline constexpr int32_t kLightArmorPerk = 232;
inline constexpr int32_t kGearStatScalingBuff = 222;
inline constexpr int32_t kStatMasteryBuff = 231;
// Unused QWC SpEffectParam rows for native Eclipse HUD status icons (refs/Paramdex/DS3/Names/SpEffectParam.txt)
inline constexpr int32_t kEclipseShadowHunt = 311;  // donor icon: 112043000 (Skull Ring)
inline constexpr int32_t kEclipseBloodMoon = 312;   // donor icon: 112059300 (Evil Eye+3)
inline constexpr int32_t kEclipseUnstableAsh = 321; // donor icon: 112005000 (Flame Stoneplate Ring)
} // namespace director_speffect

struct ZoneBaseline {
    int32_t expected_sl = 50;
    int32_t expected_upgrade = 5;
};

ZoneBaseline zone_expected_baseline(uint8_t area, uint8_t block, int32_t player_sl = 0) noexcept;
bool is_eligible_boss_victory_soul_bonus(const std::string& model_id, int32_t character_id) noexcept;

struct ModdedPlayerPower {
    float dps_mult = 1.25f;
    float ehp_mult = 1.30f;
    float elem_ehp_mult = 1.30f;
};

// Estimates permanent/equipped Living Curse player power relative to vanilla.
// Intentionally EXCLUDES temporary Bloodsworn Kill Buffs so kill buffs always feel rewarding.
ModdedPlayerPower estimate_player_modded_power(
    const PlayerAttributes& stats,
    const int32_t rings[4],
    WeaponClassTweak right_wep,
    WeaponClassTweak left_wep,
    const ArmorWeightClass armor_tiers[4],
    bool stat_scaling_enabled = true,
    bool gear_rework_enabled = true,
    const std::vector<int32_t>& active_player_speffects = {}) noexcept;

struct PlayerPowerInput {
    uint8_t map_area = 0;
    uint8_t map_block = 0;
    int32_t soul_level = 10;
    int32_t max_weapon_upgrade = 0;   // normalized 0..10
    int32_t equipped_armor_count = 0; // 0..4
    int32_t equipped_ring_count = 0;  // 0..4
    int32_t reworked_ring_count = 0;  // 0..4
    int32_t max_ring_plus = 0;        // 0..3
    float player_modded_dps_mult = 1.25f;
    float player_modded_ehp_mult = 1.30f;
    float player_modded_elem_ehp_mult = 1.30f;
};

struct GearCompensation {
    float power_ratio = 1.0f;
    float hp_poise_mult = 1.0f;  // uncapped, 90% compensated from offense growth + 20% overlevel
    float dmg_mult = 1.0f;       // uncapped physical damage comp (glass cannons stay 1.0f)
    float elem_dmg_mult = 1.0f;  // uncapped elemental damage comp (no VIT/Heavy/Steel inflation)
    double heat_floor_pct = 0.0; // 0.0 .. 25.0
    int32_t expected_sl = 10;
    int32_t expected_upgrade = 0;
};

GearCompensation evaluate_gear_compensation(const PlayerPowerInput& in) noexcept;

struct AscendedEnemyScale {
    float total_hp_mult = 2.05f;
    float base_npc_hp_mult = 2.05f;       // Baked into NpcParam::Hp (0% Heat floor)
    float sp_incoming_cut_rate = 1.0f;    // <= 1.0f in SpEffectParam (*DamageCutRate), floor 0.25f
    float total_dmg_mult = 1.65f;         // > 1.0f in SpEffectParam (physAtkPowerRate), UNCAPPED
    float total_elem_dmg_mult = 1.65f;    // > 1.0f in SpEffectParam (magic/fire/thunder/darkAtkPowerRate), UNCAPPED
    float total_poise_mult = 1.30f;
    float sp_poise_rate = 1.0f;           // <= 1.0f in SpEffectParam (poiseRate 0x1B8: lower = harder to stagger)
    float guard_stamina_dmg_mult = 1.25f; // >= 1.0f in SpEffectParam (staminaAttackRate 0x0C8)
    float action_speed_mult = 1.10f;
    float recovery_speed_mult = 1.10f;
};

AscendedEnemyScale evaluate_ascended_difficulty(
    double heat_pct,
    bool is_boss,
    bool is_nightmare,
    const GearCompensation& comp = {},
    bool boss_phase_surge_active = false,
    int32_t clear_count = 0) noexcept;

struct HeatTier {
    int32_t tier = 0;               // 0..3
    float speed_bonus = 0.0f;       // 0.00, 0.10, 0.15, 0.20..0.25
    float soul_multiplier = 1.0f;   // 1.00, 1.25, 1.50, 2.00..2.50
    bool elemental_elites = false;  // true at >= 50%
    bool heightened_aggro = false;  // true at >= 75%
};

HeatTier evaluate_heat_tier(double heat_pct) noexcept;
int32_t compute_heat_bonus_souls(int32_t base_souls, double heat_pct, EclipseType active_eclipse) noexcept;
int32_t compute_boss_victory_bonus_souls(int32_t base_souls, double heat_pct) noexcept;

struct BloodBondTarget {
    uint64_t chr_ptr = 0;
    int32_t new_stacks = 0; // Strictly 1..2
    bool stack_applied = false;
};

struct AshDetonation {
    uint64_t source_chr_ptr = 0;
    Vec3 pos{};
    float radius = 4.5f;
    double elapsed_sec = 0.0;
    double delay_sec = 2.0;
};

struct DirectorTickOutput {
    bool paused = false;
    double heat_pct = 0.0;
    HeatTier tier{};
    EclipseType active_eclipse = EclipseType::None;
    double eclipse_remaining_sec = 0.0;
    double eclipse_cooldown_sec = 0.0;
    bool eclipse_started = false;
    bool eclipse_ended = false;
    bool cursed_surge_started = false;
    double cursed_surge_remaining_sec = 0.0;
    bool fog_cutoff_active = false;
    bool boss_phase_surge_active = false;
    int32_t death_streak = 0;
    std::vector<AshDetonation> matured_detonations;
    size_t pending_detonations = 0;
    size_t blood_bonded_count = 0;
    int32_t max_blood_bond_stacks = 0;
    size_t chased_mob_count = 0;
    float next_detonation_remaining_sec = 0.0f;
};

struct ActorRef {
    uint64_t chr_ptr = 0;
    int32_t team_type = 0;
    Vec3 pos{};
    bool is_elite_or_nemesis = false;
};

class AiDirector {
public:
    static constexpr double kEclipseDurationSec = 45.0;
    static constexpr double kEclipseCooldownSec = 240.0;
    static constexpr double kCursedSurgeDurationSec = 35.0;
    static constexpr double kBossPhaseGraceSec = 12.0;
    static constexpr double kBloodBondDurationSec = 10.0;
    static constexpr int32_t kBloodBondMaxStacks = 2;
    static constexpr float kBloodBondRadiusMeters = 12.0f;
    static constexpr double kUnstableAshDelaySec = 2.0;
    static constexpr float kUnstableAshRadiusMeters = 4.5f;
    static constexpr double kPassiveHeatPerSec = 0.4;
    static constexpr double kFastKillChainHeatGain = 3.0;
    static constexpr double kBypassedMobHeatGain = 4.0;
    static constexpr double kNemesisDefeatHeatDrop = 25.0;

    void reset_all() noexcept;

    double heat_pct() const noexcept { return heat_pct_; }
    HeatTier current_tier() const noexcept { return evaluate_heat_tier(heat_pct_); }
    EclipseType active_eclipse() const noexcept { return active_eclipse_; }
    double eclipse_remaining_sec() const noexcept { return eclipse_remaining_sec_; }
    double eclipse_cooldown_sec() const noexcept { return eclipse_cooldown_sec_; }
    bool cursed_surge_active() const noexcept { return cursed_surge_remaining_sec_ > 0.0; }
    double cursed_surge_remaining_sec() const noexcept { return cursed_surge_remaining_sec_; }
    bool fog_cutoff_active() const noexcept { return fog_cutoff_active_; }
    bool boss_phase_surge_active() const noexcept { return boss_phase_surge_active_; }
    bool boss_attempted_in_zone() const noexcept { return boss_attempted_in_zone_; }
    int32_t death_streak() const noexcept { return death_streak_; }
    double no_hit_seconds() const noexcept { return no_hit_sec_; }
    size_t pending_detonation_count() const noexcept { return pending_detonations_.size(); }
    const std::vector<AshDetonation>& pending_detonations() const noexcept { return pending_detonations_; }
    size_t chased_mob_count() const noexcept { return chased_mobs_.size(); }
    size_t blood_bonded_count() const noexcept { return blood_bonds_.size(); }
    int32_t blood_bond_stacks(uint64_t chr_ptr) const noexcept;
    int32_t max_blood_bond_stacks() const noexcept;
    bool is_mob_chased(uint64_t chr_ptr) const noexcept;
    float next_detonation_remaining_sec() const noexcept;
    float active_aggro_radius_multiplier(uint64_t chr_ptr) const noexcept;

    bool set_heat(double value, bool safe_zone) noexcept;
    void set_gear_heat_floor(double floor_pct) noexcept;
    double gear_heat_floor() const noexcept { return gear_heat_floor_pct_; }
    bool trigger_eclipse(EclipseType type, bool safe_zone, bool bypass_cooldown = true) noexcept;
    bool trigger_boss_phase_surge(bool safe_zone, const Config& cfg) noexcept;

    void on_bonfire_rest() noexcept;
    void on_player_hit() noexcept;
    void on_player_death() noexcept;
    void on_nemesis_defeated() noexcept;
    void on_nemesis_defeated(bool safe_zone, const Config& cfg) noexcept;
    bool activate_cursed_surge(bool safe_zone, const Config& cfg) noexcept;
    void on_boss_fog_cutoff(bool active) noexcept;
    void on_zone_changed() noexcept;

    bool on_mob_bypassed(uint64_t chr_ptr, int32_t team_type, bool safe_zone, const Config& cfg);
    void on_fast_kill_chain(bool safe_zone, const Config& cfg) noexcept;

    std::vector<BloodBondTarget> on_enemy_killed(
        const ActorRef& dead_enemy,
        const std::vector<ActorRef>& alive_actors,
        bool safe_zone,
        const Config& cfg);

    void schedule_volatile_detonation(uint64_t source_chr_ptr, const Vec3& pos);

    DirectorTickOutput tick(
        double dt_seconds,
        bool safe_zone,
        bool in_boss_fog_cutoff,
        const Config& cfg);

    float eclipse_surge_speed_multiplier() const noexcept;
    float blood_bond_speed_multiplier(uint64_t chr_ptr) const noexcept;
    float effective_soul_multiplier() const noexcept;

private:
    struct BloodBondState {
        int32_t stacks = 0;
        double remaining_sec = 0.0;
    };

    double heat_pct_ = 0.0;
    double gear_heat_floor_pct_ = 0.0;
    EclipseType active_eclipse_ = EclipseType::None;
    double eclipse_remaining_sec_ = 0.0;
    double eclipse_cooldown_sec_ = 0.0;
    double cursed_surge_remaining_sec_ = 0.0;
    double auto_eclipse_timer_sec_ = 0.0;
    double boss_phase_grace_sec_ = 0.0;
    double no_hit_sec_ = 0.0;
    int32_t death_streak_ = 0;
    bool fog_cutoff_active_ = false;
    bool boss_phase_surge_active_ = false;
    bool boss_phase_surge_triggered_ = false;
    bool boss_attempted_in_zone_ = false;
    int32_t fast_kill_streak_ = 0;
    double time_since_last_kill_sec_ = 999.0;

    std::unordered_map<uint64_t, BloodBondState> blood_bonds_;
    std::unordered_set<uint64_t> chased_mobs_;
    std::vector<AshDetonation> pending_detonations_;
};

} // namespace lc::core

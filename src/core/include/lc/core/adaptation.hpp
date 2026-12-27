#pragma once

#include "lc/core/config.hpp"
#include "lc/core/localization.hpp"
#include "lc/core/profiler.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace lc::core {

enum class EnemyAnimPhase {
    Idle,
    Windup,
    HitboxRelease,
    Recovery
};

const char* to_string(EnemyAnimPhase phase) noexcept;

// Verified vanilla SpEffect IDs from refs/Paramdex/DS3/Names/SpEffectParam.txt
namespace speffect {
inline constexpr int32_t kKnightSlayersRing = 112048000;
// Verified non-overlapping vanilla SpEffect IDs for ENEMIES (refs/Paramdex/DS3/Names/SpEffectParam.txt)
// Explicitly excludes Ring of Steel Protection (112004000..300) and Wolf Ring (112019000..300) patched for player!
inline constexpr int32_t kEnemyPhysResistLow = 112009000;  // Speckled Stoneplate Ring
inline constexpr int32_t kEnemyPhysResistMid = 112009100;  // Speckled Stoneplate Ring+1
inline constexpr int32_t kEnemyPhysResistHigh = 112083000; // Dragonscale Ring
inline constexpr int32_t kEnemyPhysResistMax = 103770000;  // Deep Protection (timed 60s)
inline constexpr int32_t kFlameStoneplate1 = 112005100;
inline constexpr int32_t kFlameStoneplate2 = 112005200;
inline constexpr int32_t kRedBugPellet = 3920;
inline constexpr int32_t kThunderStoneplate1 = 112006100;
inline constexpr int32_t kThunderStoneplate2 = 112006200;
inline constexpr int32_t kYellowBugPellet = 3930;
inline constexpr int32_t kMagicStoneplate1 = 112007100;
inline constexpr int32_t kMagicStoneplate2 = 112007200;
inline constexpr int32_t kBlueBugPellet = 3910;
inline constexpr int32_t kDarkStoneplate1 = 112008100;
inline constexpr int32_t kDarkStoneplate2 = 112008200;
inline constexpr int32_t kBlackBugPellet = 3940;
inline constexpr int32_t kBloodbiteRing = 112010000;
inline constexpr int32_t kBloodbiteRing1 = 112010100;
inline constexpr int32_t kSiegbrauFrost = 3901;
inline constexpr int32_t kFleshbiteRing1 = 112013100;

// Unused vanilla logic-judgment SpEffect rows (refs/Paramdex/DS3/Names/SpEffectParam.txt:366-371)
// Patched & restored cleanly in RAM by ParamPatcher - zero overlap with player rings or buffs!
inline constexpr int32_t kEnemyAdaptedFire = 5020;       // ~40% HC / ~50% NM Fire absorption
inline constexpr int32_t kEnemyAdaptedMagic = 5021;      // ~40% HC / ~50% NM Magic absorption
inline constexpr int32_t kEnemyAdaptedLightning = 5022;  // ~40% HC / ~50% NM Lightning absorption
inline constexpr int32_t kEnemyAdaptedDark = 5023;       // ~40% HC / ~50% NM Dark absorption
inline constexpr int32_t kEnemyAdaptedAntiRanged = 5024; // Anti-caster/throwable ranged mitigation
inline constexpr int32_t kEnemyDifficultyDamage = 5025;  // Live regular enemy Director scaling (DMG/Def/Poise/Guard)
inline constexpr int32_t kBossDifficultyDamage = 237;   // Unused QWC gray-2 row: live named boss Director scaling (DMG/Def/Poise/Guard)
} // namespace speffect

enum class CatalystKind {
    None,
    Sorcery,
    Pyromancy,
    Miracle
};

struct ThrowableInfo {
    bool is_throwable = false;
    DamageType element = DamageType::Physical;
};

DamageType classify_spell_element(
    int32_t magic_id,
    int8_t ez_behavior_type = -1,
    CatalystKind catalyst_fallback = CatalystKind::None) noexcept;

ThrowableInfo classify_throwable_goods_id(int32_t raw_goods_id) noexcept;

bool is_nightmare_preset(const Config& cfg) noexcept;
float active_boss_baseline_speed(bool is_nightmare) noexcept;
float cast_or_throw_punish_speed(bool is_nightmare) noexcept;
float enemy_hp_scale_multiplier(bool is_named_boss, bool is_nightmare) noexcept;
float enemy_damage_scale_multiplier(bool is_nightmare, bool is_named_boss = false) noexcept;
float enemy_elem_resist_cut_rate(bool is_nightmare) noexcept;
bool can_scale_npc_team_type(uint8_t team_type) noexcept;

struct AdaptationDecision {
    float anim_speed = 1.0f;
    float turn_rate_boost = 0.0f;
    float aggression_overflow = 0.0f;
    double applied_resist_value = 0.0;
    std::optional<DamageType> resist_type{};
    std::vector<int32_t> sp_effects;
    std::vector<AdaptationTag> active_tags;
    const char* speed_reason = "normal";
};

inline constexpr float kMinAnimSpeed = 0.58f;
inline constexpr float kMaxNormalAnimSpeedHardcore = 1.55f;
inline constexpr float kMaxNormalAnimSpeedNightmare = 1.58f;
inline constexpr float kMaxNormalAnimSpeed = kMaxNormalAnimSpeedHardcore;
inline constexpr float kMaxEstusPunishAnimSpeed = 1.65f;
inline constexpr float kMaxHardcoreOutgoingDamage = 2.05f;
inline constexpr float kMaxNightmareOutgoingDamage = 2.25f;

struct BossActivityInput {
    bool is_named_boss = false;
    int32_t hp = 0;
    int32_t max_hp = 0;
    float distance_m = 999.0f;
    float displacement_from_spawn_m = 0.0f;
    bool in_attack = false;
    bool anim_changed_from_initial = false;
    bool player_outside_fog_or_safe = false;
};

bool is_boss_fight_active(const BossActivityInput& in) noexcept;

float clamp_combined_anim_speed(float raw_speed, bool punish_active, bool is_nightmare = false) noexcept;
float combine_enemy_anim_speed(
    EnemyAnimPhase phase,
    float decision_speed,
    float asc_speed,
    float eclipse_or_surge_mult,
    float extra_actor_mult,
    bool punish_active,
    bool is_nightmare) noexcept;
bool can_enemy_receive_estus_punish(
    float distance_m,
    float dy_abs_m,
    int32_t anim_id,
    EnemyAnimPhase phase,
    int32_t hp,
    int32_t max_hp,
    bool is_locked) noexcept;
double adaptation_intensity(double metric_score) noexcept;

AdaptationDecision evaluate_adaptation(
    const CombatProfile& effective,
    const Config& cfg,
    EnemyAnimPhase phase,
    uint32_t combo_index,
    bool estus_punish_active,
    bool cast_throw_punish_active = false);

} // namespace lc::core

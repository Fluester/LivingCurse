#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace lc::core {

enum class MobAffix : uint8_t {
    Vampiric = 0,
    Enraged = 1,
    Elemental = 2,
    GuardBreaker = 3,
    Volatile = 4,
    Bloodletter = 5,
    Frostbound = 6,
    Ironclad = 7,
    Relentless = 8,
    Siphoning = 9
};

inline constexpr size_t kTotalAffixCount = 10;

namespace affix_speffect {
inline constexpr int32_t kIronclad = 5031;       // +25% physical absorption + 45 poise
inline constexpr int32_t kSiphoningDebuff = 236; // Unused QWC gray-1 row: brief 4s stamina regen slowdown on player
inline constexpr int32_t kBloodletterHit = 5032; // Cloned from vanilla Bleed 2 (6401)
inline constexpr int32_t kFrostboundHit = 5033;  // Cloned from vanilla Frostbite 2 (6701)
} // namespace affix_speffect

const char* to_string(MobAffix affix) noexcept;
MobAffix affix_from_string(const std::string& s) noexcept;
std::string localized_affix_name(MobAffix affix, const std::string& lang);
std::string format_affix_list(const std::vector<MobAffix>& affixes, const std::string& lang);

std::vector<MobAffix> assign_affixes(
    uint64_t seed,
    bool is_elite,
    bool is_nemesis,
    int32_t nemesis_rank,
    bool is_nightmare,
    bool is_boss = false,
    bool is_regular_mob = false);

inline constexpr int32_t kRegularMobMinMaxHp = 60;
inline constexpr int32_t kEliteMinMaxHp = 220;
inline constexpr uint64_t kGuardBreakerCooldownMs = 650ULL;
inline constexpr uint64_t kVampiricAttackWindowMs = 300ULL;
inline constexpr float kVampiricMaxReachMeters = 3.5f;
inline constexpr int32_t kSiphoningFpDrain = 12;
inline constexpr float kBloodletterBleedDelta = 38.0f;
inline constexpr float kFrostboundFrostDelta = 38.0f;

int32_t resolve_unscaled_mob_hp(
    int32_t live_max_hp,
    int32_t unscaled_param_hp,
    bool enemy_scaling_enabled,
    bool is_nightmare) noexcept;
bool is_regular_mob_affix_eligible(int32_t max_hp) noexcept;
bool is_elite_max_hp(int32_t max_hp) noexcept;
int32_t vampiric_heal_amount(int32_t damage_to_player) noexcept;
bool is_enraged_active(int32_t hp, int32_t max_hp) noexcept;
bool can_trigger_guard_breaker(uint64_t now_ms, uint64_t last_trigger_ms) noexcept;
bool can_vampiric_heal(bool actor_is_attacking, uint64_t now_ms, uint64_t last_attack_ms, float distance_m) noexcept;
float affix_speed_multiplier(const std::vector<MobAffix>& affixes, bool enraged_active) noexcept;
std::vector<int32_t> affix_base_speffects(const std::vector<MobAffix>& affixes, uint64_t seed);
std::vector<int32_t> affix_enraged_speffects();

} // namespace lc::core

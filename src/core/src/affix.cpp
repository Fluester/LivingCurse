#include "lc/core/affix.hpp"
#include "lc/core/adaptation.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace lc::core {

namespace {

uint64_t splitmix64(uint64_t x) noexcept {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

inline constexpr int32_t kSpRedEyes = 10800;
inline constexpr int32_t kSpEmber = 3290;
inline constexpr int32_t kSpCrimsonAura = 11521;
inline constexpr int32_t kSpDarkAura = 12610;
inline constexpr int32_t kSpIceAura = 101313000; // Frozen Weapon VFX
inline constexpr int32_t kSpFlameArc = 102435000;
inline constexpr int32_t kSpSacredOath = 103563000;
inline constexpr int32_t kSpEnemyPoise = 5361; // Non-overlapping Poise Damage Level Change
inline constexpr int32_t kSpStompPoise = 6340; // Weapon Art - Stomp
inline constexpr int32_t kSpKnightSlayer = 112048000;

} // namespace

const char* to_string(MobAffix affix) noexcept {
    switch (affix) {
        case MobAffix::Vampiric:     return "vampiric";
        case MobAffix::Enraged:      return "enraged";
        case MobAffix::Elemental:    return "elemental";
        case MobAffix::GuardBreaker: return "guard_breaker";
        case MobAffix::Volatile:     return "volatile";
        case MobAffix::Bloodletter:  return "bloodletter";
        case MobAffix::Frostbound:   return "frostbound";
        case MobAffix::Ironclad:     return "ironclad";
        case MobAffix::Relentless:   return "relentless";
        case MobAffix::Siphoning:    return "siphoning";
    }
    return "vampiric";
}

MobAffix affix_from_string(const std::string& s) noexcept {
    if (s == "enraged")       return MobAffix::Enraged;
    if (s == "elemental")     return MobAffix::Elemental;
    if (s == "guard_breaker") return MobAffix::GuardBreaker;
    if (s == "volatile")      return MobAffix::Volatile;
    if (s == "bloodletter")   return MobAffix::Bloodletter;
    if (s == "frostbound")    return MobAffix::Frostbound;
    if (s == "ironclad")      return MobAffix::Ironclad;
    if (s == "relentless")    return MobAffix::Relentless;
    if (s == "siphoning")     return MobAffix::Siphoning;
    return MobAffix::Vampiric;
}

std::string localized_affix_name(MobAffix affix, const std::string& /*lang*/) {
    switch (affix) {
        case MobAffix::Vampiric:     return "Vampiric";
        case MobAffix::Enraged:      return "Enraged";
        case MobAffix::Elemental:    return "Elemental";
        case MobAffix::GuardBreaker: return "Guard-Breaker";
        case MobAffix::Volatile:     return "Volatile";
        case MobAffix::Bloodletter:  return "Bloodletter";
        case MobAffix::Frostbound:   return "Frostbound";
        case MobAffix::Ironclad:     return "Ironclad";
        case MobAffix::Relentless:   return "Relentless";
        case MobAffix::Siphoning:    return "Siphoning";
    }
    return "Cursed";
}

std::string format_affix_list(const std::vector<MobAffix>& affixes, const std::string& lang) {
    std::string out;
    for (size_t i = 0; i < affixes.size(); ++i) {
        if (i > 0) {
            out += " \xC2\xB7 "; // '·'
        }
        out += localized_affix_name(affixes[i], lang);
    }
    return out;
}

std::vector<MobAffix> assign_affixes(
    uint64_t seed,
    bool is_elite,
    bool is_nemesis,
    int32_t nemesis_rank,
    bool is_nightmare,
    bool is_boss,
    bool is_regular_mob) {
    std::vector<MobAffix> result;
    const uint64_t h1 = splitmix64(seed);
    const uint64_t roll_pct = h1 % 100ULL;

    size_t target_count = 0;
    if (is_boss) {
        target_count = is_nightmare ? 2u : 1u;
    } else if (is_nemesis) {
        const int32_t r = std::clamp(nemesis_rank, 1, 5);
        if (r == 1) target_count = 1u;
        else if (r == 2 || r == 3) target_count = 2u;
        else if (r == 4) target_count = 3u;
        else target_count = is_nightmare ? 4u : 3u;
    } else if (is_elite) {
        const uint64_t chance = is_nightmare ? 85ULL : 55ULL;
        if (roll_pct < chance) {
            const uint64_t second_roll = splitmix64(h1 ^ 0x12345678ULL) % 100ULL;
            target_count = (second_roll < 35ULL) ? 2u : 1u;
        }
    } else if (is_regular_mob) {
        const uint64_t chance = is_nightmare ? 50ULL : 25ULL;
        if (roll_pct < chance) {
            target_count = 1u;
        }
    }

    if (target_count == 0) {
        return result;
    }

    const std::array<MobAffix, 10> full_pool = {
        MobAffix::Vampiric,
        MobAffix::Enraged,
        MobAffix::Elemental,
        MobAffix::GuardBreaker,
        MobAffix::Volatile,
        MobAffix::Bloodletter,
        MobAffix::Frostbound,
        MobAffix::Ironclad,
        MobAffix::Relentless,
        MobAffix::Siphoning
    };

    const std::array<MobAffix, 8> boss_pool = {
        MobAffix::Enraged,
        MobAffix::Elemental,
        MobAffix::GuardBreaker,
        MobAffix::Bloodletter,
        MobAffix::Frostbound,
        MobAffix::Ironclad,
        MobAffix::Relentless,
        MobAffix::Siphoning
    };

    uint64_t state = h1 ^ 0xA5A5A5A5ULL;
    const std::array<MobAffix, 9> regular_pool = {
        MobAffix::Enraged,
        MobAffix::Elemental,
        MobAffix::GuardBreaker,
        MobAffix::Volatile,
        MobAffix::Bloodletter,
        MobAffix::Frostbound,
        MobAffix::Ironclad,
        MobAffix::Relentless,
        MobAffix::Siphoning
    };
    // Restrict Vampiric strictly to Elites & Bloodsworns (never regular mobs).
    const bool use_regular_pool = is_regular_mob && !is_elite && !is_nemesis && !is_boss;
    const MobAffix* pool_ptr = is_boss ? boss_pool.data()
                             : use_regular_pool ? regular_pool.data()
                             : full_pool.data();
    const size_t pool_size = is_boss ? boss_pool.size()
                           : use_regular_pool ? regular_pool.size()
                           : full_pool.size();

    while (result.size() < target_count && result.size() < pool_size) {
        state = splitmix64(state);
        size_t idx = static_cast<size_t>(state % pool_size);
        for (size_t step = 0; step < pool_size; ++step) {
            const MobAffix cand = pool_ptr[(idx + step) % pool_size];
            if (std::find(result.begin(), result.end(), cand) == result.end()) {
                result.push_back(cand);
                break;
            }
        }
    }
    return result;
}

int32_t resolve_unscaled_mob_hp(
    int32_t live_max_hp,
    int32_t unscaled_param_hp,
    bool enemy_scaling_enabled,
    bool is_nightmare) noexcept {
    if (unscaled_param_hp > 0) {
        return unscaled_param_hp;
    }
    if (enemy_scaling_enabled) {
        const float mult = enemy_hp_scale_multiplier(false, is_nightmare);
        if (mult > 0.0f) {
            return std::max(1, static_cast<int32_t>(std::lround(static_cast<double>(live_max_hp) / mult)));
        }
    }
    return live_max_hp;
}

bool is_regular_mob_affix_eligible(int32_t max_hp) noexcept {
    return max_hp >= kRegularMobMinMaxHp;
}

bool is_elite_max_hp(int32_t max_hp) noexcept {
    return max_hp >= kEliteMinMaxHp;
}

int32_t vampiric_heal_amount(int32_t damage_to_player) noexcept {
    if (damage_to_player <= 0) {
        return 0;
    }
    return std::max(1, static_cast<int32_t>(std::lround(static_cast<double>(damage_to_player) * 0.12)));
}

bool is_enraged_active(int32_t hp, int32_t max_hp) noexcept {
    if (hp <= 0 || max_hp <= 0) {
        return false;
    }
    return static_cast<int64_t>(hp) * 100LL <= static_cast<int64_t>(max_hp) * 40LL;
}

bool can_trigger_guard_breaker(uint64_t now_ms, uint64_t last_trigger_ms) noexcept {
    if (last_trigger_ms == 0) {
        return true;
    }
    return (now_ms >= last_trigger_ms) && ((now_ms - last_trigger_ms) >= kGuardBreakerCooldownMs);
}

bool can_vampiric_heal(bool actor_is_attacking, uint64_t now_ms, uint64_t last_attack_ms, float distance_m) noexcept {
    if (distance_m > kVampiricMaxReachMeters) {
        return false;
    }
    if (actor_is_attacking) {
        return true;
    }
    return (last_attack_ms > 0) && (now_ms >= last_attack_ms) && ((now_ms - last_attack_ms) <= kVampiricAttackWindowMs);
}

float affix_speed_multiplier(const std::vector<MobAffix>& affixes, bool enraged_active) noexcept {
    float mult = 1.0f;
    if (std::find(affixes.begin(), affixes.end(), MobAffix::Relentless) != affixes.end()) {
        mult *= 1.15f;
    }
    if (enraged_active && std::find(affixes.begin(), affixes.end(), MobAffix::Enraged) != affixes.end()) {
        mult *= 1.08f;
    }
    return mult;
}

std::vector<int32_t> affix_base_speffects(const std::vector<MobAffix>& affixes, uint64_t seed) {
    std::vector<int32_t> out;
    for (MobAffix a : affixes) {
        switch (a) {
            case MobAffix::Vampiric:
                out.push_back(kSpCrimsonAura);
                break;
            case MobAffix::Elemental: {
                const uint64_t pick = splitmix64(seed) % 3ULL;
                if (pick == 0) out.push_back(kSpFlameArc);
                else if (pick == 1) out.push_back(kSpSacredOath);
                else out.push_back(kSpDarkAura);
                break;
            }
            case MobAffix::GuardBreaker:
                out.push_back(kSpKnightSlayer);
                break;
            case MobAffix::Bloodletter:
                out.push_back(kSpCrimsonAura);
                break;
            case MobAffix::Frostbound:
                out.push_back(kSpIceAura);
                break;
            case MobAffix::Ironclad:
                out.push_back(affix_speffect::kIronclad);
                break;
            case MobAffix::Siphoning:
                out.push_back(kSpDarkAura);
                break;
            case MobAffix::Relentless:
            case MobAffix::Enraged:
            case MobAffix::Volatile:
                break;
        }
    }
    return out;
}

std::vector<int32_t> affix_enraged_speffects() {
    return {kSpRedEyes, kSpEmber, kSpEnemyPoise, kSpStompPoise, kSpSacredOath};
}

} // namespace lc::core

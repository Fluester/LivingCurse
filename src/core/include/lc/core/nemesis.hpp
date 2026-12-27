#pragma once

#include "lc/core/affix.hpp"
#include "lc/core/profiler.hpp"
#include "lc/core/world_state.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace lc::core {

enum class NemesisTrait : int32_t {
    Unbreakable = 0,
    Hunter = 1,
    Bloodthirsty = 2,
    Elemental = 3,
    Relentless = 4
};

const char* to_string(NemesisTrait trait) noexcept;
NemesisTrait nemesis_trait_from_string(const std::string& s) noexcept;

// Verified non-overlapping vanilla SpEffect IDs for Bloodsworn auras, rank buffs, and traits (refs/Paramdex/DS3)
namespace nemesis_speffect {
inline constexpr int32_t kAuraRedEyes = 10800;
inline constexpr int32_t kAuraEmber = 3290;
inline constexpr int32_t kAuraCrimsonBoss = 11521;
inline constexpr int32_t kAuraDarkness = 12610;
inline constexpr int32_t kShaderMadPhantom = 112056000; // Untrue Dark / dark invader look fallback

inline constexpr int32_t kRankBuff1 = 5026; // +65% dmg, 28% abs, +65 poise, 0.62 poiseRate
inline constexpr int32_t kRankBuff2 = 5027; // +95% dmg, 33% abs, +90 poise, 0.56 poiseRate
inline constexpr int32_t kRankBuff3 = 5028; // +125% dmg, 38% abs, +115 poise, 0.50 poiseRate
inline constexpr int32_t kRankBuff4 = 5029; // +160% dmg, 43% abs, +140 poise, 0.46 poiseRate
inline constexpr int32_t kRankBuff5 = 5030; // +200% dmg, 48% abs, +165 poise, 0.42 poiseRate
inline constexpr int32_t kPoiseSurge = 5034; // Cloned from 5360: 3.5s anti-stunlock poise surge

inline constexpr int32_t kBuffSacredOath = 103563000;
inline constexpr int32_t kBuffDeepProtection = 103770000;

inline constexpr int32_t kTraitUnbreakable = 5361;          // Poise Damage Level Change
inline constexpr int32_t kTraitBloodthirsty1 = kAuraRedEyes; // No Evil Eye+2 ring effect (prevents heal cross-talk!)
inline constexpr int32_t kTraitBloodthirsty2 = 2180;        // Carthus Rouge
inline constexpr int32_t kTraitElemental = 102435000;       // Carthus Flame Arc
inline constexpr int32_t kTraitRelentless = 112048000;      // Knight Slayer's Ring
} // namespace nemesis_speffect

struct NemesisRecord {
    std::string nemesis_key;
    int32_t map_id = 0;
    int32_t block_id = 0;
    int32_t npc_param_id = 0;
    float spawn_x = 0.0f;
    float spawn_y = 0.0f;
    float spawn_z = 0.0f;
    std::string display_name;
    std::string title;
    int32_t rank = 1;
    int32_t kills_on_player = 1;
    std::vector<NemesisTrait> traits;
    std::vector<MobAffix> affixes;
    bool is_spellblade = false;
    DamageType spellblade_element = DamageType::Fire;
    std::string counter_damage_type = "physical";
    std::string counter_style_metric = "panic_roll";
    bool active = true;
    int64_t created_at = 0;
    int64_t updated_at = 0;
};

struct BloodswornClashResult {
    NemesisRecord winner{};
    std::string loser_key;
    std::string loser_name;
};

std::string make_nemesis_key(uint8_t map_area, uint8_t map_block, int32_t npc_param_id, const Vec3& spawn_pos);

struct LastAttackerInfo {
    bool valid = false;
    uint64_t chr_ptr = 0;
    uint32_t handle = 0;
    uint8_t map_area = 0;
    uint8_t map_block = 0;
    int32_t npc_param_id = 0;
    int32_t max_hp = 0;
    Vec3 pos{};
    uint64_t timestamp_ms = 0;
};

// Bulletproof killer attribution (14m attack/cast anim priority, 12m nearest non-boss fallback)
std::optional<LastAttackerInfo> select_last_attacker(
    const WorldStateSnapshot& snap,
    uint64_t now_ms) noexcept;

// Death/gravity/fade/transition freeze & genuine slay verification
bool should_freeze_bloodsworn_death_checks(
    bool in_world,
    bool is_loading,
    bool is_fading,
    int32_t player_hp,
    uint64_t now_ms,
    uint64_t last_player_death_ms,
    uint64_t last_map_transition_ms) noexcept;

bool is_genuine_bloodsworn_slay(
    bool player_alive,
    bool is_fading,
    bool damaged_by_player_recently,
    float distance_to_player_m,
    bool verified_bloodsworn_clash) noexcept;

// Mini-Boss Rank 1..5 scaling
enum class ZoneTier : uint8_t {
    Early = 0,
    Mid = 1,
    Late = 2
};

ZoneTier classify_zone_tier(uint8_t map_area, uint8_t map_block, int32_t player_sl = 0) noexcept;
const char* to_string(ZoneTier tier) noexcept;
int32_t bloodsworn_zone_rank_soul_floor(ZoneTier tier, int32_t rank) noexcept;

inline constexpr uint64_t kBloodswornPoiseSurgeDurationMs = 3500ULL;
inline constexpr uint64_t kBloodswornPoiseSurgeCooldownMs = 6000ULL;
inline constexpr float kBloodswornPoiseSurgeSpeedMult = 1.14f;

double nemesis_hp_multiplier(int32_t rank) noexcept;
int32_t nemesis_min_hp_floor(int32_t rank) noexcept;
int32_t compute_bloodsworn_max_hp(int32_t base_max_hp, int32_t rank, float off_comp = 1.0f, double heat_pct = 0.0) noexcept;
double nemesis_damage_multiplier(int32_t rank) noexcept;
float nemesis_absorption_cut_rate(int32_t rank) noexcept;
int16_t nemesis_poise_bonus(int32_t rank) noexcept;
float nemesis_poise_cut_rate(int32_t rank) noexcept;
int32_t nemesis_status_resist_bonus(int32_t rank) noexcept;
float nemesis_status_resist_rate(int32_t rank) noexcept;
bool should_trigger_bloodsworn_poise_surge(
    int32_t hits_in_1800ms,
    int32_t dmg_in_2000ms,
    int32_t max_hp,
    uint64_t now_ms,
    uint64_t last_surge_ms) noexcept;
float nemesis_speed_multiplier(int32_t rank) noexcept;
size_t nemesis_target_affix_count(int32_t rank, bool is_nightmare) noexcept;
int32_t nemesis_flask_charges(int32_t rank) noexcept;
int32_t nemesis_rank_speffect_id(int32_t rank) noexcept;
float nemesis_scale_multiplier(int32_t rank, double cfg_max_scale) noexcept;
int32_t zone_expected_kill_souls(uint8_t map_area, uint8_t map_block, int32_t player_sl) noexcept;
int32_t compute_revenge_souls(
    int32_t base_souls,
    int32_t rank,
    uint8_t map_area = 0,
    uint8_t map_block = 0,
    int32_t player_sl = 0,
    bool shadow_hunt_active = false,
    bool has_serpent_ring = false) noexcept;

// Player-first clash attribution: if the player damaged the dying Bloodsworn within 5s,
// ALWAYS credit the player rather than letting a nearby surviving Bloodsworn devour it.
bool should_credit_player_bloodsworn_kill(
    bool player_damaged_within_5s,
    bool other_bloodsworn_within_10m,
    bool in_clash) noexcept;

// Guaranteed single-promotion-per-death latch (resets only after >= 2.0s alive & non-fading)
struct DeathPromotionLatch {
    bool promotion_handled_for_current_death = false;
    uint64_t alive_since_ms = 0;

    void reset() noexcept {
        promotion_handled_for_current_death = false;
        alive_since_ms = 0;
    }

    void update_alive_state(int32_t player_hp, bool is_fading, uint64_t now_ms) noexcept;
    bool try_consume_death_promotion(int32_t player_hp, bool killer_is_alive) noexcept;
};

// Crimson Flask (interruptible Estus-style heal + 18.0s per-Bloodsworn cooldown)
inline constexpr uint64_t kBloodswornFlaskCooldownMs = 18000ULL;
bool should_start_bloodsworn_heal(
    int32_t hp,
    int32_t max_hp,
    int32_t charges_left,
    uint64_t now_ms = 0,
    uint64_t last_flask_ms = 0) noexcept;
bool is_bloodsworn_heal_interrupted(int32_t dmg_during_channel, int32_t max_hp) noexcept;
int32_t bloodsworn_heal_amount(int32_t max_hp) noexcept;

// Spellblade mid-range elemental surge
bool can_spellblade_surge_hit_player(float dist_m, bool player_is_iframes) noexcept;
int32_t spellblade_surge_damage(int32_t rank, bool is_nightmare) noexcept;

// Cross-zone hunt vessel eligibility
bool is_eligible_hunt_vessel(int32_t max_hp, int32_t team_type, int32_t hp, float dist_m, bool is_boss) noexcept;

bool has_trait(const NemesisRecord& rec, NemesisTrait trait) noexcept;
std::vector<int32_t> nemesis_sp_effects(const NemesisRecord& rec);
void generate_nemesis_identity(const std::string& key, const std::string& lang, std::string& out_name, std::string& out_title);
DamageType pick_spellblade_element(const std::string& key) noexcept;
bool roll_is_spellblade(const std::string& key, int32_t rank, const std::vector<NemesisTrait>& traits) noexcept;

class NemesisRegistry {
public:
    void load(const std::vector<NemesisRecord>& records);
    void clear();

    NemesisRecord promote_killer(
        uint8_t map_area,
        uint8_t map_block,
        int32_t npc_param_id,
        const Vec3& spawn_pos,
        const CombatProfile& losing_profile,
        const std::string& lang,
        int64_t now_unix,
        float tolerance_meters = 2.0f,
        bool is_nightmare = false);

    std::optional<NemesisRecord> match_spawn(
        uint8_t map_area,
        uint8_t map_block,
        int32_t npc_param_id,
        const Vec3& spawn_pos,
        float tolerance_meters = 2.0f) const;

    std::optional<NemesisRecord> mark_defeated(const std::string& nemesis_key, int64_t now_unix);
    std::optional<NemesisRecord> pick_cross_zone_hunter(uint8_t current_area, uint8_t current_block) const;
    std::optional<NemesisRecord> relocate_for_hunt(
        const std::string& nemesis_key,
        uint8_t new_area,
        uint8_t new_block,
        int32_t new_npc_param_id,
        const Vec3& new_pos,
        int64_t now_unix);

    std::optional<BloodswornClashResult> resolve_bloodsworn_absorption(
        const std::string& winner_key,
        const std::string& loser_key,
        int64_t now_unix);

    std::optional<BloodswornClashResult> resolve_offscreen_clash(
        uint64_t seed,
        int64_t now_unix);

    std::vector<NemesisRecord> active_in_map(uint8_t map_area, uint8_t map_block) const;
    std::vector<NemesisRecord> all_active() const;
    size_t active_count() const noexcept;
    size_t total_count() const noexcept { return records_.size(); }

private:
    std::unordered_map<std::string, NemesisRecord> records_;
};

} // namespace lc::core

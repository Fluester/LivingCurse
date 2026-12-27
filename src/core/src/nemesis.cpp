#include "lc/core/nemesis.hpp"
#include "lc/core/adaptation.hpp"
#include "lc/core/localization.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace lc::core {

namespace {

int32_t quantize_1_5m(float v) noexcept {
    return static_cast<int32_t>(std::lround(static_cast<double>(v) / 1.5));
}

uint64_t fnv1a_64(const std::string& s) noexcept {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

std::string pick_dominant_style_metric(const CombatProfile& p) {
    struct Entry { const char* name; double val; };
    const Entry entries[] = {
        {"panic_roll", p.panic_roll},
        {"shield_turtle", p.shield_turtle},
        {"parry_spam", p.parry_spam},
        {"backstab_fish", p.backstab_fish},
        {"estus_panic", p.estus_panic},
        {"ranged_kite", p.ranged_kite},
        {"spell_spam", p.spell_spam},
        {"throwable_spam", p.throwable_spam}
    };
    const char* best = "panic_roll";
    double best_val = -1.0;
    for (const auto& e : entries) {
        if (e.val > best_val) {
            best_val = e.val;
            best = e.name;
        }
    }
    return best;
}

NemesisTrait pick_next_trait(const NemesisRecord& rec) noexcept {
    const std::array<NemesisTrait, 5> base_order = {
        NemesisTrait::Unbreakable,
        NemesisTrait::Hunter,
        NemesisTrait::Bloodthirsty,
        NemesisTrait::Elemental,
        NemesisTrait::Relentless
    };
    const size_t start = static_cast<size_t>(fnv1a_64(rec.nemesis_key) % base_order.size());
    for (size_t i = 0; i < base_order.size(); ++i) {
        const NemesisTrait candidate = base_order[(start + i) % base_order.size()];
        if (!has_trait(rec, candidate)) {
            return candidate;
        }
    }
    return NemesisTrait::Unbreakable;
}

bool anim_contains_ci(const std::string& hay, const char* needle) noexcept {
    const size_t nlen = std::strlen(needle);
    if (nlen == 0 || hay.size() < nlen) return false;
    for (size_t i = 0; i + nlen <= hay.size(); ++i) {
        bool ok = true;
        for (size_t j = 0; j < nlen; ++j) {
            char a = hay[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
            if (a != b) { ok = false; break; }
        }
        if (ok) return true;
    }
    return false;
}

bool is_attack_or_cast_anim(const ActorSnapshot& a) noexcept {
    if (a.anim_id >= 3000 && a.anim_id < 5000) {
        return true;
    }
    return anim_contains_ci(a.anim_name, "Attack") ||
           anim_contains_ci(a.anim_name, "Magic") ||
           anim_contains_ci(a.anim_name, "Cast") ||
           anim_contains_ci(a.anim_name, "Throw");
}

} // namespace

std::optional<LastAttackerInfo> select_last_attacker(
    const WorldStateSnapshot& snap,
    uint64_t now_ms) noexcept {
    const ActorSnapshot* best_atk = nullptr;
    float best_atk_dist = 28.001f;
    const ActorSnapshot* best_near = nullptr;
    float best_near_dist = 12.001f;

    for (const auto& a : snap.nearby_hostiles) {
        if (!is_hostile_team_type(a.team_type) || a.team_type == 7 ||
            is_named_boss(a.model_id, a.character_id)) {
            continue;
        }
        if (a.chr_ptr == 0 || a.max_hp <= 0 || a.hp <= 0) {
            continue;
        }
        if (is_attack_or_cast_anim(a) && a.distance <= 28.0f && a.distance < best_atk_dist) {
            best_atk_dist = a.distance;
            best_atk = &a;
        }
        if (a.distance <= 12.0f && a.distance < best_near_dist) {
            best_near_dist = a.distance;
            best_near = &a;
        }
    }

    const ActorSnapshot* chosen = (best_atk != nullptr) ? best_atk : best_near;
    if (chosen == nullptr) {
        return std::nullopt;
    }

    LastAttackerInfo info{};
    info.valid = true;
    info.chr_ptr = chosen->chr_ptr;
    info.handle = chosen->handle;
    info.map_area = snap.map_id.area;
    info.map_block = snap.map_id.block;
    info.npc_param_id = chosen->character_id;
    info.max_hp = chosen->max_hp;
    info.pos = chosen->pos;
    info.timestamp_ms = now_ms;
    return info;
}

bool should_freeze_bloodsworn_death_checks(
    bool in_world,
    bool is_loading,
    bool is_fading,
    int32_t player_hp,
    uint64_t now_ms,
    uint64_t last_player_death_ms,
    uint64_t last_map_transition_ms) noexcept {
    if (!in_world || is_loading || is_fading || player_hp <= 0) {
        return true;
    }
    if (last_player_death_ms > 0 && now_ms >= last_player_death_ms &&
        (now_ms - last_player_death_ms) <= 6000ULL) {
        return true;
    }
    if (last_map_transition_ms > 0 && now_ms >= last_map_transition_ms &&
        (now_ms - last_map_transition_ms) <= 3000ULL) {
        return true;
    }
    return false;
}

bool is_genuine_bloodsworn_slay(
    bool player_alive,
    bool is_fading,
    bool damaged_by_player_recently,
    float distance_to_player_m,
    bool verified_bloodsworn_clash) noexcept {
    if (verified_bloodsworn_clash) {
        return true;
    }
    if (!player_alive || is_fading) {
        return false;
    }
    return damaged_by_player_recently ||
           (std::isfinite(distance_to_player_m) && distance_to_player_m <= 14.0f);
}

const char* to_string(NemesisTrait trait) noexcept {
    switch (trait) {
        case NemesisTrait::Unbreakable: return "unbreakable";
        case NemesisTrait::Hunter: return "hunter";
        case NemesisTrait::Bloodthirsty: return "bloodthirsty";
        case NemesisTrait::Elemental: return "elemental";
        case NemesisTrait::Relentless: return "relentless";
    }
    return "unbreakable";
}

NemesisTrait nemesis_trait_from_string(const std::string& s) noexcept {
    if (s == "hunter") return NemesisTrait::Hunter;
    if (s == "bloodthirsty") return NemesisTrait::Bloodthirsty;
    if (s == "elemental") return NemesisTrait::Elemental;
    if (s == "relentless") return NemesisTrait::Relentless;
    return NemesisTrait::Unbreakable;
}

std::string make_nemesis_key(uint8_t map_area, uint8_t map_block, int32_t npc_param_id, const Vec3& spawn_pos) {
    char buf[128]{};
    std::snprintf(
        buf,
        sizeof(buf),
        "%u:%u:%d:%d:%d:%d",
        static_cast<unsigned>(map_area),
        static_cast<unsigned>(map_block),
        npc_param_id,
        quantize_1_5m(spawn_pos.x),
        quantize_1_5m(spawn_pos.y),
        quantize_1_5m(spawn_pos.z));
    return std::string(buf);
}

ZoneTier classify_zone_tier(uint8_t map_area, uint8_t map_block, int32_t player_sl) noexcept {
    switch (map_area) {
        case 40: return (player_sl >= 45) ? ZoneTier::Late : ZoneTier::Early;
        case 30: return (map_block >= 1) ? ZoneTier::Late : ZoneTier::Early;
        case 31:
        case 33:
            return ZoneTier::Early;
        case 35:
        case 37:
        case 38:
        case 39:
            return ZoneTier::Mid;
        case 32:
        case 34:
        case 41:
        case 45:
        case 50:
        case 51:
            return ZoneTier::Late;
        default:
            return ZoneTier::Mid;
    }
}

const char* to_string(ZoneTier tier) noexcept {
    switch (tier) {
        case ZoneTier::Early: return "early";
        case ZoneTier::Mid:   return "mid";
        case ZoneTier::Late:  return "late";
    }
    return "mid";
}

int32_t bloodsworn_zone_rank_soul_floor(ZoneTier tier, int32_t rank) noexcept {
    const int32_t r = std::clamp(rank, 1, 5) - 1;
    static constexpr int32_t kEarly[5] = {1250, 2500, 4500, 7500, 12000};
    static constexpr int32_t kMid[5]   = {4000, 8000, 14000, 23000, 36000};
    static constexpr int32_t kLate[5]  = {10000, 20000, 35000, 55000, 85000};
    switch (tier) {
        case ZoneTier::Early: return kEarly[r];
        case ZoneTier::Mid:   return kMid[r];
        case ZoneTier::Late:  return kLate[r];
    }
    return kMid[r];
}

// Unscaled-vanilla-base Mini-boss Rank 1..5 scaling (no Director 5025 double-stack):
//   R1: 4.00x vanilla HP (floor 1450), +65% dmg, 28% abs, +65 poise,  0.62 poiseRate, 1.16x speed
//   R2: 5.20x vanilla HP (floor 2200), +95% dmg, 33% abs, +90 poise,  0.56 poiseRate, 1.20x speed
//   R3: 6.50x vanilla HP (floor 3200), +125% dmg, 38% abs, +115 poise, 0.50 poiseRate, 1.25x speed
//   R4: 8.00x vanilla HP (floor 4400), +160% dmg, 43% abs, +140 poise, 0.46 poiseRate, 1.30x speed
//   R5: 9.60x vanilla HP (floor 5800), +200% dmg, 48% abs, +165 poise, 0.42 poiseRate, 1.35x speed
double nemesis_hp_multiplier(int32_t rank) noexcept {
    switch (std::clamp(rank, 1, 5)) {
        case 1: return 4.00;
        case 2: return 5.20;
        case 3: return 6.50;
        case 4: return 8.00;
        case 5: return 9.60;
        default: return 4.00;
    }
}

int32_t nemesis_min_hp_floor(int32_t rank) noexcept {
    switch (std::clamp(rank, 1, 5)) {
        case 1: return 1450;
        case 2: return 2200;
        case 3: return 3200;
        case 4: return 4400;
        case 5: return 5800;
        default: return 1450;
    }
}

int32_t compute_bloodsworn_max_hp(int32_t base_max_hp, int32_t rank, float off_comp, double heat_pct) noexcept {
    const int32_t safe_base = std::max(1, base_max_hp);
    const double comp = static_cast<double>(std::clamp(off_comp, 1.0f, 2.50f));
    const double heat_mult = 1.0 + 0.65 * std::clamp(heat_pct / 100.0, 0.0, 1.0);
    const int32_t scaled = std::max(safe_base + 1, static_cast<int32_t>(std::lround(static_cast<double>(safe_base) * nemesis_hp_multiplier(rank))));
    const int32_t base_hp = std::max(nemesis_min_hp_floor(rank), scaled);
    return std::max(1, static_cast<int32_t>(std::lround(static_cast<double>(base_hp) * comp * heat_mult)));
}

double nemesis_damage_multiplier(int32_t rank) noexcept {
    switch (std::clamp(rank, 1, 5)) {
        case 1: return 1.65;
        case 2: return 1.95;
        case 3: return 2.25;
        case 4: return 2.60;
        case 5: return 3.00;
        default: return 1.65;
    }
}

float nemesis_absorption_cut_rate(int32_t rank) noexcept {
    switch (std::clamp(rank, 1, 5)) {
        case 1: return 0.72f;
        case 2: return 0.67f;
        case 3: return 0.62f;
        case 4: return 0.57f;
        case 5: return 0.52f;
        default: return 0.72f;
    }
}

int16_t nemesis_poise_bonus(int32_t rank) noexcept {
    switch (std::clamp(rank, 1, 5)) {
        case 1: return 65;
        case 2: return 90;
        case 3: return 115;
        case 4: return 140;
        case 5: return 165;
        default: return 65;
    }
}

float nemesis_poise_cut_rate(int32_t rank) noexcept {
    switch (std::clamp(rank, 1, 5)) {
        case 1: return 0.62f;
        case 2: return 0.56f;
        case 3: return 0.50f;
        case 4: return 0.46f;
        case 5: return 0.42f;
        default: return 0.62f;
    }
}

int32_t nemesis_status_resist_bonus(int32_t rank) noexcept {
    switch (std::clamp(rank, 1, 5)) {
        case 1: return 90;
        case 2: return 130;
        case 3: return 175;
        case 4: return 225;
        case 5: return 280;
        default: return 90;
    }
}

float nemesis_status_resist_rate(int32_t rank) noexcept {
    switch (std::clamp(rank, 1, 5)) {
        case 1: return 1.35f;
        case 2: return 1.50f;
        case 3: return 1.70f;
        case 4: return 1.90f;
        case 5: return 2.15f;
        default: return 1.35f;
    }
}

bool should_trigger_bloodsworn_poise_surge(
    int32_t hits_in_1800ms,
    int32_t dmg_in_2000ms,
    int32_t max_hp,
    uint64_t now_ms,
    uint64_t last_surge_ms) noexcept {
    if (last_surge_ms > 0 && (now_ms < last_surge_ms || (now_ms - last_surge_ms) < kBloodswornPoiseSurgeCooldownMs)) {
        return false;
    }
    if (hits_in_1800ms >= 2) {
        return true;
    }
    if (max_hp > 0 && dmg_in_2000ms > 0) {
        return static_cast<int64_t>(dmg_in_2000ms) * 100LL >= static_cast<int64_t>(max_hp) * 15LL;
    }
    return false;
}

float nemesis_speed_multiplier(int32_t rank) noexcept {
    switch (std::clamp(rank, 1, 5)) {
        case 1: return 1.16f;
        case 2: return 1.20f;
        case 3: return 1.25f;
        case 4: return 1.30f;
        case 5: return 1.35f;
        default: return 1.16f;
    }
}

size_t nemesis_target_affix_count(int32_t rank, bool is_nightmare) noexcept {
    switch (std::clamp(rank, 1, 5)) {
        case 1: return 1u;
        case 2:
        case 3: return 2u;
        case 4: return 3u;
        case 5: return is_nightmare ? 4u : 3u;
        default: return 1u;
    }
}

int32_t nemesis_flask_charges(int32_t rank) noexcept {
    switch (std::clamp(rank, 1, 5)) {
        case 1:
        case 2: return 1;
        case 3:
        case 4: return 2;
        case 5: return 3;
        default: return 1;
    }
}

int32_t nemesis_rank_speffect_id(int32_t rank) noexcept {
    switch (std::clamp(rank, 1, 5)) {
        case 1: return nemesis_speffect::kRankBuff1;
        case 2: return nemesis_speffect::kRankBuff2;
        case 3: return nemesis_speffect::kRankBuff3;
        case 4: return nemesis_speffect::kRankBuff4;
        case 5: return nemesis_speffect::kRankBuff5;
        default: return nemesis_speffect::kRankBuff1;
    }
}

float nemesis_scale_multiplier(int32_t rank, double cfg_max_scale) noexcept {
    const int32_t r = std::clamp(rank, 1, 5);
    const float raw = 1.12f + 0.02f * static_cast<float>(r - 1);
    const float hard_cap = static_cast<float>(std::min(cfg_max_scale, 1.20));
    return std::clamp(raw, 1.0f, std::max(1.0f, hard_cap));
}

int32_t zone_expected_kill_souls(uint8_t map_area, uint8_t map_block, int32_t player_sl) noexcept {
    int32_t zone_base = 120;
    switch (map_area) {
        case 40: zone_base = (player_sl >= 45) ? 1200 : 100; break;            // Untended Graves vs Cemetery of Ash
        case 30: zone_base = (map_block >= 1) ? 1100 : 120; break;         // Lothric Castle vs High Wall
        case 31: zone_base = 200; break;                                   // Undead Settlement
        case 33: zone_base = 300; break;                                   // Road of Sacrifices
        case 35: zone_base = 400; break;                                   // Cathedral of the Deep
        case 38: zone_base = 520; break;                                   // Catacombs / Smouldering Lake
        case 37: zone_base = 700; break;                                   // Irithyll / Anor Londo
        case 39: zone_base = 850; break;                                   // Irithyll Dungeon / Profaned Capital
        case 34: zone_base = 1300; break;                                  // Grand Archives
        case 32: zone_base = 1500; break;                                  // Archdragon Peak
        case 41: zone_base = 1650; break;                                  // Kiln of the First Flame
        case 45: zone_base = 1450; break;                                  // Painted World of Ariandel
        case 50:
        case 51: zone_base = 1800; break;                                  // Dreg Heap / Ringed City
        default: zone_base = 450; break;
    }
    const int32_t sl_base = std::max(0, player_sl) * 10;
    return std::max({40, zone_base, sl_base});
}

int32_t compute_revenge_souls(
    int32_t base_souls,
    int32_t rank,
    uint8_t map_area,
    uint8_t map_block,
    int32_t player_sl,
    bool shadow_hunt_active,
    bool has_serpent_ring) noexcept {
    const int32_t r = std::clamp(rank, 1, 5);
    int32_t base = std::max(1, base_souls);
    int32_t floor_val = 0;
    if (map_area > 0 || player_sl > 0) {
        base = std::max(base, zone_expected_kill_souls(map_area, map_block, player_sl));
        floor_val = bloodsworn_zone_rank_soul_floor(classify_zone_tier(map_area, map_block, player_sl), r);
    }
    double mult = 2.5;
    switch (r) {
        case 1: mult = 2.5; break;
        case 2: mult = 4.5; break;
        case 3: mult = 7.5; break;
        case 4: mult = 11.5; break;
        case 5: mult = 17.0; break;
    }
    int32_t total = std::max({1, floor_val, static_cast<int32_t>(std::lround(static_cast<double>(base) * mult))});
    if (shadow_hunt_active) {
        total = total * 2;
    }
    if (has_serpent_ring) {
        total = static_cast<int32_t>(std::lround(static_cast<double>(total) * 1.25));
    }
    return total;
}

bool should_credit_player_bloodsworn_kill(
    bool player_damaged_within_5s,
    bool other_bloodsworn_within_10m,
    bool in_clash) noexcept {
    if (player_damaged_within_5s) {
        return true;
    }
    return !(in_clash && other_bloodsworn_within_10m);
}

void DeathPromotionLatch::update_alive_state(int32_t player_hp, bool is_fading, uint64_t now_ms) noexcept {
    if (player_hp > 0 && !is_fading) {
        if (alive_since_ms == 0) {
            alive_since_ms = now_ms;
        } else if (now_ms >= alive_since_ms && (now_ms - alive_since_ms) >= 2000ULL) {
            promotion_handled_for_current_death = false;
        }
    } else {
        alive_since_ms = 0;
    }
}

bool DeathPromotionLatch::try_consume_death_promotion(int32_t player_hp, bool killer_is_alive) noexcept {
    if (player_hp > 0 || promotion_handled_for_current_death) {
        return false;
    }
    promotion_handled_for_current_death = true;
    alive_since_ms = 0;
    return killer_is_alive;
}

bool should_start_bloodsworn_heal(
    int32_t hp,
    int32_t max_hp,
    int32_t charges_left,
    uint64_t now_ms,
    uint64_t last_flask_ms) noexcept {
    if (hp <= 0 || max_hp <= 0 || charges_left <= 0) {
        return false;
    }
    if (last_flask_ms > 0 && (now_ms < last_flask_ms || (now_ms - last_flask_ms) < kBloodswornFlaskCooldownMs)) {
        return false;
    }
    return static_cast<int64_t>(hp) * 100LL <= static_cast<int64_t>(max_hp) * 35LL;
}

bool is_bloodsworn_heal_interrupted(int32_t dmg_during_channel, int32_t max_hp) noexcept {
    if (max_hp <= 0 || dmg_during_channel <= 0) {
        return false;
    }
    return static_cast<int64_t>(dmg_during_channel) * 100LL >= static_cast<int64_t>(max_hp) * 15LL;
}

int32_t bloodsworn_heal_amount(int32_t max_hp) noexcept {
    if (max_hp <= 0) {
        return 0;
    }
    return std::max(1, static_cast<int32_t>(std::lround(static_cast<double>(max_hp) * 0.40)));
}

bool can_spellblade_surge_hit_player(float dist_m, bool player_is_iframes) noexcept {
    return (dist_m <= 8.5f) && !player_is_iframes;
}

int32_t spellblade_surge_damage(int32_t rank, bool is_nightmare) noexcept {
    const int32_t r = std::clamp(rank, 1, 5);
    const int32_t base = is_nightmare ? 115 : 90;
    const int32_t step = is_nightmare ? 28 : 22;
    return base + step * (r - 1);
}

bool is_eligible_hunt_vessel(int32_t max_hp, int32_t team_type, int32_t hp, float dist_m, bool is_boss) noexcept {
    if (is_boss || !is_hostile_team_type(team_type) || team_type == 7) {
        return false;
    }
    if (max_hp < 140 || hp < max_hp) {
        return false;
    }
    return dist_m >= 14.0f && dist_m <= 28.0f;
}

bool has_trait(const NemesisRecord& rec, NemesisTrait trait) noexcept {
    return std::find(rec.traits.begin(), rec.traits.end(), trait) != rec.traits.end();
}

DamageType pick_spellblade_element(const std::string& key) noexcept {
    switch (fnv1a_64(key + ":sb") % 4ULL) {
        case 0: return DamageType::Fire;
        case 1: return DamageType::Magic;
        case 2: return DamageType::Lightning;
        default: return DamageType::Dark;
    }
}

bool roll_is_spellblade(const std::string& key, int32_t rank, const std::vector<NemesisTrait>& traits) noexcept {
    if (rank >= 3) {
        if (!traits.empty() && traits.front() == NemesisTrait::Unbreakable && (fnv1a_64(key) % 100ULL) < 25ULL) {
            return false; // Pure melee Unbreakable juggernaut exception
        }
        return true;
    }
    return (fnv1a_64(key + ":archetype") % 100ULL) < 40ULL;
}

std::vector<int32_t> nemesis_sp_effects(const NemesisRecord& rec) {
    std::vector<int32_t> effects;
    // Dedicated Rank 1..5 mini-boss buff row (RAM-patched by ParamPatcher)
    effects.push_back(nemesis_rank_speffect_id(rec.rank));

    // Phantom visual shader / aura progression (NO unsafe model swaps)
    effects.push_back(nemesis_speffect::kAuraRedEyes);
    if (rec.rank >= 2) effects.push_back(nemesis_speffect::kAuraEmber);
    if (rec.rank >= 3) effects.push_back(nemesis_speffect::kAuraCrimsonBoss);
    if (rec.rank >= 4) effects.push_back(nemesis_speffect::kAuraDarkness);

    effects.push_back(nemesis_speffect::kBuffSacredOath);
    if (rec.rank >= 3) effects.push_back(nemesis_speffect::kBuffDeepProtection);

    for (const auto t : rec.traits) {
        switch (t) {
            case NemesisTrait::Unbreakable:
                effects.push_back(nemesis_speffect::kTraitUnbreakable);
                break;
            case NemesisTrait::Bloodthirsty:
                effects.push_back(nemesis_speffect::kTraitBloodthirsty1);
                effects.push_back(nemesis_speffect::kTraitBloodthirsty2);
                break;
            case NemesisTrait::Elemental:
                effects.push_back(nemesis_speffect::kTraitElemental);
                break;
            case NemesisTrait::Relentless:
                effects.push_back(nemesis_speffect::kTraitRelentless);
                break;
            case NemesisTrait::Hunter:
                break;
        }
    }

    // Counter-damage resistance using enemy-only rows (5020..5023)
    if (rec.counter_damage_type == "fire") effects.push_back(speffect::kEnemyAdaptedFire);
    else if (rec.counter_damage_type == "lightning") effects.push_back(speffect::kEnemyAdaptedLightning);
    else if (rec.counter_damage_type == "magic") effects.push_back(speffect::kEnemyAdaptedMagic);
    else if (rec.counter_damage_type == "dark") effects.push_back(speffect::kEnemyAdaptedDark);
    else if (rec.counter_damage_type == "bleed") effects.push_back(speffect::kBloodbiteRing1);
    else if (rec.counter_damage_type == "frost") effects.push_back(speffect::kSiegbrauFrost);
    else effects.push_back(speffect::kEnemyPhysResistHigh);

    return effects;
}

void generate_nemesis_identity(const std::string& key, const std::string& /*lang*/, std::string& out_name, std::string& out_title) {
    static constexpr std::array<const char*, 8> kNamesEn = {
        "Rotted Hollow", "Morgan of the Wall", "Karn the Restless", "Voren the Crimson",
        "Darkmore Ash", "Tarn the Unkindled", "Rain the Accursed", "Sale the Bloodied"
    };
    static constexpr std::array<const char*, 8> kTitlesEn = {
        "Ash-Slayer", "Undead Executioner", "Light-Eater", "Bringer of Decay",
        "Shadow of the High Wall", "Blood Herald", "Tomb Warden", "Soul Hunter"
    };

    const uint64_t h = fnv1a_64(key);
    out_name = kNamesEn[static_cast<size_t>(h % kNamesEn.size())];
    out_title = kTitlesEn[static_cast<size_t>((h >> 16) % kTitlesEn.size())];
}

void NemesisRegistry::load(const std::vector<NemesisRecord>& records) {
    records_.clear();
    for (const auto& rec : records) {
        if (!rec.nemesis_key.empty()) {
            records_[rec.nemesis_key] = rec;
        }
    }
}

void NemesisRegistry::clear() {
    records_.clear();
}

NemesisRecord NemesisRegistry::promote_killer(
    uint8_t map_area,
    uint8_t map_block,
    int32_t npc_param_id,
    const Vec3& spawn_pos,
    const CombatProfile& losing_profile,
    const std::string& lang,
    int64_t now_unix,
    float tolerance_meters,
    bool is_nightmare) {
    if (auto existing = match_spawn(map_area, map_block, npc_param_id, spawn_pos, tolerance_meters)) {
        auto& rec = records_[existing->nemesis_key];
        rec.kills_on_player += 1;
        rec.rank = std::min(5, rec.rank + 1);
        if (static_cast<int32_t>(rec.traits.size()) < rec.rank) {
            rec.traits.push_back(pick_next_trait(rec));
        }
        // Persistent additive affixes: NEVER re-roll or overwrite existing affixes!
        const size_t target_count = nemesis_target_affix_count(rec.rank, is_nightmare);
        if (rec.affixes.size() < target_count) {
            const auto candidates = assign_affixes(
                fnv1a_64(rec.nemesis_key) ^ (static_cast<uint64_t>(rec.rank) * 2654435761ULL),
                false, true, 5, true);
            for (MobAffix cand : candidates) {
                if (rec.affixes.size() >= target_count) break;
                if (std::find(rec.affixes.begin(), rec.affixes.end(), cand) == rec.affixes.end()) {
                    rec.affixes.push_back(cand);
                }
            }
            // Fallback sweep over all 10 affixes if candidate set overlapped completely
            for (int32_t ai = 0; ai < 10 && rec.affixes.size() < target_count; ++ai) {
                const MobAffix cand = static_cast<MobAffix>(ai);
                if (std::find(rec.affixes.begin(), rec.affixes.end(), cand) == rec.affixes.end()) {
                    rec.affixes.push_back(cand);
                }
            }
        }
        rec.is_spellblade = rec.is_spellblade || roll_is_spellblade(rec.nemesis_key, rec.rank, rec.traits);
        if (rec.is_spellblade) {
            rec.spellblade_element = pick_spellblade_element(rec.nemesis_key);
        }
        double dom_share = 0.0;
        rec.counter_damage_type = to_string(losing_profile.dominant_damage_type(dom_share));
        rec.counter_style_metric = pick_dominant_style_metric(losing_profile);
        rec.updated_at = now_unix;
        return rec;
    }

    NemesisRecord rec{};
    rec.nemesis_key = make_nemesis_key(map_area, map_block, npc_param_id, spawn_pos);
    rec.map_id = map_area;
    rec.block_id = map_block;
    rec.npc_param_id = npc_param_id;
    rec.spawn_x = spawn_pos.x;
    rec.spawn_y = spawn_pos.y;
    rec.spawn_z = spawn_pos.z;
    rec.rank = 1;
    rec.kills_on_player = 1;
    rec.active = true;
    rec.created_at = now_unix;
    rec.updated_at = now_unix;

    double dom_share = 0.0;
    rec.counter_damage_type = to_string(losing_profile.dominant_damage_type(dom_share));
    rec.counter_style_metric = pick_dominant_style_metric(losing_profile);
    generate_nemesis_identity(rec.nemesis_key, lang, rec.display_name, rec.title);
    rec.traits.push_back(pick_next_trait(rec));
    rec.affixes = assign_affixes(fnv1a_64(rec.nemesis_key), false, true, rec.rank, is_nightmare);
    rec.is_spellblade = roll_is_spellblade(rec.nemesis_key, rec.rank, rec.traits);
    rec.spellblade_element = pick_spellblade_element(rec.nemesis_key);

    records_[rec.nemesis_key] = rec;
    return rec;
}

std::optional<NemesisRecord> NemesisRegistry::match_spawn(
    uint8_t map_area,
    uint8_t map_block,
    int32_t npc_param_id,
    const Vec3& spawn_pos,
    float tolerance_meters) const {
    const NemesisRecord* best = nullptr;
    float best_dist = tolerance_meters + 0.001f;

    for (const auto& [key, rec] : records_) {
        if (!rec.active) continue;
        if (rec.map_id != static_cast<int32_t>(map_area)) continue;
        if (rec.block_id != static_cast<int32_t>(map_block)) continue;
        if (rec.npc_param_id != npc_param_id) continue;

        const Vec3 stored{rec.spawn_x, rec.spawn_y, rec.spawn_z};
        const float d = stored.distance_to(spawn_pos);
        if (d <= tolerance_meters && d < best_dist) {
            best_dist = d;
            best = &rec;
        }
    }

    if (best != nullptr) {
        return *best;
    }
    return std::nullopt;
}

std::optional<NemesisRecord> NemesisRegistry::mark_defeated(const std::string& nemesis_key, int64_t now_unix) {
    auto it = records_.find(nemesis_key);
    if (it == records_.end()) {
        return std::nullopt;
    }
    it->second.active = false;
    it->second.updated_at = now_unix;
    return it->second;
}

std::optional<NemesisRecord> NemesisRegistry::pick_cross_zone_hunter(uint8_t current_area, uint8_t current_block) const {
    const NemesisRecord* best = nullptr;
    for (const auto& [_, rec] : records_) {
        if (!rec.active) continue;
        if (rec.map_id == static_cast<int32_t>(current_area) && rec.block_id == static_cast<int32_t>(current_block)) {
            continue;
        }
        if (best == nullptr || rec.rank > best->rank ||
            (rec.rank == best->rank && rec.updated_at > best->updated_at)) {
            best = &rec;
        }
    }
    if (best != nullptr) {
        return *best;
    }
    return std::nullopt;
}

std::optional<NemesisRecord> NemesisRegistry::relocate_for_hunt(
    const std::string& nemesis_key,
    uint8_t new_area,
    uint8_t new_block,
    int32_t new_npc_param_id,
    const Vec3& new_pos,
    int64_t now_unix) {
    auto it = records_.find(nemesis_key);
    if (it == records_.end() || !it->second.active) {
        return std::nullopt;
    }
    it->second.map_id = new_area;
    it->second.block_id = new_block;
    it->second.npc_param_id = new_npc_param_id;
    it->second.spawn_x = new_pos.x;
    it->second.spawn_y = new_pos.y;
    it->second.spawn_z = new_pos.z;
    it->second.updated_at = now_unix;
    return it->second;
}

std::optional<BloodswornClashResult> NemesisRegistry::resolve_bloodsworn_absorption(
    const std::string& winner_key,
    const std::string& loser_key,
    int64_t now_unix) {
    if (winner_key == loser_key) {
        return std::nullopt;
    }
    auto wit = records_.find(winner_key);
    auto lit = records_.find(loser_key);
    if (wit == records_.end() || lit == records_.end() || !wit->second.active || !lit->second.active) {
        return std::nullopt;
    }

    auto& w = wit->second;
    const auto& l = lit->second;
    const std::string loser_name = l.display_name;

    // Absorb unique affixes (capped at 4)
    for (MobAffix a : l.affixes) {
        if (w.affixes.size() >= 4u) break;
        if (std::find(w.affixes.begin(), w.affixes.end(), a) == w.affixes.end()) {
            w.affixes.push_back(a);
        }
    }
    w.rank = std::min(5, w.rank + 1);
    if (static_cast<int32_t>(w.traits.size()) < w.rank) {
        w.traits.push_back(pick_next_trait(w));
    }
    if (!w.is_spellblade && l.is_spellblade) {
        w.is_spellblade = true;
        w.spellblade_element = l.spellblade_element;
    }
    w.updated_at = now_unix;

    BloodswornClashResult res{};
    res.winner = w;
    res.loser_key = loser_key;
    res.loser_name = loser_name;

    records_.erase(lit);
    return res;
}

std::optional<BloodswornClashResult> NemesisRegistry::resolve_offscreen_clash(
    uint64_t seed,
    int64_t now_unix) {
    auto active = all_active();
    if (active.size() < 2u) {
        return std::nullopt;
    }
    std::sort(active.begin(), active.end(), [](const NemesisRecord& a, const NemesisRecord& b) {
        return a.nemesis_key < b.nemesis_key;
    });
    const size_t i1 = static_cast<size_t>(seed % active.size());
    size_t i2 = static_cast<size_t>((seed >> 16) % active.size());
    if (i2 == i1) {
        i2 = (i1 + 1u) % active.size();
    }

    const auto& a = active[i1];
    const auto& b = active[i2];
    const uint64_t wa = static_cast<uint64_t>(a.rank * 2 + static_cast<int32_t>(a.affixes.size()) + 1);
    const uint64_t wb = static_cast<uint64_t>(b.rank * 2 + static_cast<int32_t>(b.affixes.size()) + 1);
    const uint64_t roll = (seed >> 32) % (wa + wb);
    const bool a_wins = (roll < wa);
    return resolve_bloodsworn_absorption(
        a_wins ? a.nemesis_key : b.nemesis_key,
        a_wins ? b.nemesis_key : a.nemesis_key,
        now_unix);
}

std::vector<NemesisRecord> NemesisRegistry::active_in_map(uint8_t map_area, uint8_t map_block) const {
    std::vector<NemesisRecord> out;
    for (const auto& [k, rec] : records_) {
        if (rec.active && rec.map_id == static_cast<int32_t>(map_area) &&
            rec.block_id == static_cast<int32_t>(map_block)) {
            out.push_back(rec);
        }
    }
    return out;
}

std::vector<NemesisRecord> NemesisRegistry::all_active() const {
    std::vector<NemesisRecord> out;
    for (const auto& [k, rec] : records_) {
        if (rec.active) {
            out.push_back(rec);
        }
    }
    return out;
}

size_t NemesisRegistry::active_count() const noexcept {
    size_t c = 0;
    for (const auto& [k, rec] : records_) {
        if (rec.active) ++c;
    }
    return c;
}

} // namespace lc::core

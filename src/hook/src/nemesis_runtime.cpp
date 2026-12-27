#include "nemesis_runtime.hpp"
#include "audio_cues.hpp"
#include "game_reader.hpp"
#include "logger.hpp"
#include "param_patcher.hpp"
#include "tae_reader.hpp"

#include "lc/core/adaptation.hpp"
#include "lc/core/localization.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <windows.h>

namespace lc::hook {

namespace {

int64_t unix_now_sec() noexcept {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

std::string format_traits_line(const lc::core::NemesisRecord& rec, const std::string& lang) {
    std::string out;
    for (size_t i = 0; i < rec.traits.size(); ++i) {
        if (i > 0) out += " \xC2\xB7 ";
        out += lc::core::localized_trait_name(rec.traits[i], lang);
    }
    return out;
}

const char* spellblade_elem_label(lc::core::DamageType dt) noexcept {
    switch (dt) {
        case lc::core::DamageType::Magic:     return "Magic";
        case lc::core::DamageType::Lightning: return "Lightning";
        case lc::core::DamageType::Dark:      return "Dark";
        case lc::core::DamageType::Fire:
        default:                              return "Fire";
    }
}

bool is_player_offensive_action(const lc::core::PlayerSnapshot& p, int32_t prev_fp) noexcept {
    if (p.anim_id >= 3000 && p.anim_id < 5000) {
        return true;
    }
    if (prev_fp >= 0 && p.fp >= 0 && (prev_fp - p.fp) >= 3) {
        return true;
    }
    const char* needles[] = {"Attack", "Magic", "Cast", "Throw", "Slash", "Thrust"};
    for (const char* n : needles) {
        const size_t nlen = std::strlen(n);
        if (p.anim_name.size() < nlen) continue;
        for (size_t i = 0; i + nlen <= p.anim_name.size(); ++i) {
            bool ok = true;
            for (size_t j = 0; j < nlen; ++j) {
                char a = p.anim_name[i + j];
                char b = n[j];
                if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
                if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
                if (a != b) { ok = false; break; }
            }
            if (ok) return true;
        }
    }
    return false;
}

bool is_nightmare_nem(const lc::core::Config& cfg) noexcept {
    return lc::core::is_nightmare_preset(cfg);
}

constexpr uint64_t kHealChannelMs = 1600ULL;
constexpr uint64_t kSpellbladeTelegraphMs = 1300ULL;
constexpr uint64_t kHuntDelayMs = 25000ULL;
constexpr uint64_t kOffscreenClashCooldownMs = 180000ULL;
constexpr uint64_t kKillerWindowMs = 6000ULL;
constexpr uint64_t kRankFxReapplyMs = 40000ULL;
constexpr int32_t kFactionDarkwraith = 24;  // Mutually hostile to Enemy (6) & Host (1)
constexpr int32_t kFactionBloodChild = 11;  // Distinct hostile faction for 3+ way clashes

} // namespace

void NemesisRuntime::init(lc::core::Database& db) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string err;
    const auto all = db.load_all_nemeses(err);
    if (!err.empty()) {
        JsonlLogger::instance().log("WARN", "Nemesis", "nemeses_load_warn", {{"error", err}});
        return;
    }
    registry_.load(all);
    hud_.active_total = registry_.active_count();
    JsonlLogger::instance().log("INFO", "Nemesis", "nemeses_loaded", {
        {"total", all.size()},
        {"active", registry_.active_count()}
    });
}

void NemesisRuntime::reload_from_db(lc::core::Database& db) {
    clear();
    init(db);
}

void NemesisRuntime::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    registry_.clear();
    initial_spawns_.clear();
    materialized_.clear();
    pending_souls_.clear();
    pending_speffects_.clear();
    prev_map_id_.clear();
    prev_bonfire_resting_ = false;
    zone_enter_ms_ = 0;
    last_hunt_attempt_ms_ = 0;
    last_offscreen_clash_ms_ = 0;
    last_player_death_ms_ = 0;
    last_player_offensive_action_ms_ = 0;
    prev_player_hp_ = 0;
    prev_player_fp_ = -1;
    death_latch_.reset();
    last_attacker_ = {};
    hud_ = {};
}

void NemesisRuntime::try_materialize_record(
    const lc::core::ActorSnapshot& actor,
    const lc::core::NemesisRecord& match,
    const lc::core::WorldStateSnapshot& snap,
    const lc::core::Config& cfg,
    std::vector<SpEffectRequest>& out_speffects,
    uint64_t now_ms,
    float off_comp,
    double heat_pct) {
    const auto ptr = static_cast<uintptr_t>(actor.chr_ptr);
    // Stop double-scaling: ALWAYS compute Bloodsworn HP from UNSCALED vanilla NpcParam HP.
    const int32_t unscaled_param = ParamPatcher::instance().query_npc_unscaled_hp(actor.character_id);
    const int32_t vanilla_base_hp = lc::core::resolve_unscaled_mob_hp(
        actor.max_hp, unscaled_param, cfg.enemy_scaling, is_nightmare_nem(cfg));
    const int32_t boosted_max = lc::core::compute_bloodsworn_max_hp(vanilla_base_hp, match.rank, off_comp, heat_pct);

    const auto hp_ok = write_enemy_hp_boost(ptr, boosted_max, boosted_max);

    const auto fx = lc::core::nemesis_sp_effects(match);
    for (int32_t sid : fx) {
        out_speffects.push_back({ptr, sid, static_cast<uintptr_t>(snap.player.chr_ptr)});
    }
    if (!match.affixes.empty()) {
        const auto afx = lc::core::affix_base_speffects(match.affixes, static_cast<uint64_t>(actor.character_id));
        for (int32_t sid : afx) {
            out_speffects.push_back({ptr, sid, static_cast<uintptr_t>(snap.player.chr_ptr)});
        }
    }

    MaterializedNemesis inst{};
    inst.record = match;
    inst.handle = actor.handle;
    inst.base_max_hp = vanilla_base_hp;
    inst.boosted_max_hp = boosted_max;
    inst.applied_scale = 1.0f;
    inst.current_hp = boosted_max;
    inst.spawn_pos = actor.pos;
    inst.last_pos = actor.pos;
    inst.last_distance = actor.distance;
    inst.last_rank_fx_ms = now_ms;
    inst.orig_team_type = actor.team_type;
    inst.flask_charges_left = lc::core::nemesis_flask_charges(match.rank);
    inst.spellblade_next_ms = now_ms + 8000ULL;
    materialized_[ptr] = inst;

    char ptr_buf[32]{};
    std::snprintf(ptr_buf, sizeof(ptr_buf), "0x%llX", static_cast<unsigned long long>(ptr));
    JsonlLogger::instance().log("INFO", "Nemesis", "nemesis_spawned", {
        {"chr_ptr", ptr_buf},
        {"key", match.nemesis_key},
        {"name", match.display_name},
        {"rank", match.rank},
        {"vanilla_base_hp", vanilla_base_hp},
        {"live_actor_max_hp", actor.max_hp},
        {"boosted_hp", boosted_max},
        {"off_comp", off_comp},
        {"hp_written", hp_ok},
        {"flasks", inst.flask_charges_left},
        {"spellblade", match.is_spellblade},
        {"affixes", match.affixes.size()}
    });
    AudioCues::instance().play(AudioCue::BloodswornToll, cfg);
}

void NemesisRuntime::tick(
    const lc::core::WorldStateSnapshot& snap,
    const lc::core::Config& cfg,
    lc::core::Database& db,
    const lc::core::CombatProfile& losing_profile,
    std::vector<SpEffectRequest>& out_speffects,
    BannerState& out_banner,
    bool& out_has_banner,
    bool* out_nemesis_defeated,
    int32_t* out_defeated_rank,
    float off_comp,
    bool shadow_hunt_active,
    double heat_pct) {
    std::lock_guard<std::mutex> lock(mutex_);
    out_has_banner = false;
    if (out_nemesis_defeated != nullptr) *out_nemesis_defeated = false;
    if (out_defeated_rank != nullptr) *out_defeated_rank = 1;

    const uint64_t now_ms = GetTickCount64();
    const int64_t now_unix = unix_now_sec();
    const bool nm = is_nightmare_nem(cfg);

    // Track map change & bonfire rest for cross-zone pursuit and off-screen clashes
    const std::string cur_map = snap.map_id.format();
    bool trigger_offscreen_clash = false;
    if (snap.map_id.is_valid() && !prev_map_id_.empty() && cur_map != prev_map_id_) {
        zone_enter_ms_ = now_ms;
        last_hunt_attempt_ms_ = now_ms;
        materialized_.clear();
        initial_spawns_.clear();
        trigger_offscreen_clash = true;
    } else if (zone_enter_ms_ == 0 && snap.in_world) {
        zone_enter_ms_ = now_ms;
    }
    if (snap.map_id.is_valid()) {
        prev_map_id_ = cur_map;
    }
    if (snap.is_bonfire_resting && !prev_bonfire_resting_) {
        trigger_offscreen_clash = true;
    }
    prev_bonfire_resting_ = snap.is_bonfire_resting;

    // Off-screen Bloodsworn clash (35% chance, 180s CD)
    if (cfg.nemesis_system && trigger_offscreen_clash &&
        registry_.active_count() >= 2u &&
        (last_offscreen_clash_ms_ == 0 || (now_ms - last_offscreen_clash_ms_) >= kOffscreenClashCooldownMs)) {
        last_offscreen_clash_ms_ = now_ms;
        const uint64_t seed = static_cast<uint64_t>(now_ms) ^ (static_cast<uint64_t>(now_unix) * 2654435761ULL);
        if ((seed % 100ULL) < 35ULL) {
            if (auto clash = registry_.resolve_offscreen_clash(seed, now_unix)) {
                std::string err;
                db.delete_nemesis(clash->loser_key, err);
                db.save_nemesis(clash->winner, err);
                // Keep off-screen clash logic and JSONL telemetry without banner
                JsonlLogger::instance().log("INFO", "Nemesis", "offscreen_clash", {
                    {"winner", clash->winner.display_name},
                    {"winner_rank", clash->winner.rank},
                    {"loser", clash->loser_name}
                });
            }
        }
    }

    if (lc::core::is_safe_zone(snap) || !cfg.nemesis_system) {
        hud_.visible = false;
        hud_.active_total = registry_.active_count();
        prev_player_hp_ = snap.player.hp;
        return;
    }

    bool boss_active = false;
    std::unordered_map<uintptr_t, uint32_t> live_handles;
    live_handles.reserve(snap.nearby_hostiles.size());
    for (const auto& actor : snap.nearby_hostiles) {
        live_handles[static_cast<uintptr_t>(actor.chr_ptr)] = actor.handle;
        if (lc::core::is_named_boss(actor.model_id, actor.character_id) && actor.distance <= 30.0f) {
            boss_active = true;
        }
        if (!lc::core::is_hostile_team_type(actor.team_type) || actor.team_type == 7) {
            continue;
        }
        const auto ptr = static_cast<uintptr_t>(actor.chr_ptr);
        if (initial_spawns_.find(ptr) == initial_spawns_.end()) {
            initial_spawns_[ptr] = {actor.pos, actor.character_id, snap.map_id.area, snap.map_id.block};
        }
    }
    // Evict stale materialized entries whose recycled heap address now belongs to a different handle.
    for (auto it = materialized_.begin(); it != materialized_.end();) {
        const auto hit = live_handles.find(it->first);
        if (hit != live_handles.end() && it->second.handle != 0 && hit->second != 0 &&
            hit->second != it->second.handle) {
            it = materialized_.erase(it);
        } else {
            ++it;
        }
    }

    // Update single-promotion-per-death latch and track player offensive actions for clash attribution
    death_latch_.update_alive_state(snap.player.hp, snap.is_fading, now_ms);
    if (snap.player.hp > 0 && is_player_offensive_action(snap.player, prev_player_fp_)) {
        last_player_offensive_action_ms_ = now_ms;
    }
    prev_player_fp_ = snap.player.fp;

    // 100% Reliable Killer Attribution (14m attack/cast anim priority, 12m nearest living non-boss fallback, 6.0s window)
    if (prev_player_hp_ > 0 && snap.player.hp < prev_player_hp_) {
        if (auto atk = lc::core::select_last_attacker(snap, now_ms)) {
            const auto sp_it = initial_spawns_.find(static_cast<uintptr_t>(atk->chr_ptr));
            if (sp_it != initial_spawns_.end()) {
                atk->map_area = sp_it->second.area;
                atk->map_block = sp_it->second.block;
                atk->npc_param_id = sp_it->second.npc_param_id;
                atk->pos = sp_it->second.pos;
            }
            last_attacker_ = *atk;
        }
    }

    // Guaranteed single promotion per player death (strict hp > 0 guard - never promote dead mobs!)
    if (snap.player.hp <= 0) {
        if (prev_player_hp_ > 0) {
            last_player_death_ms_ = now_ms;
        }
        bool killer_valid_and_alive = false;
        if (last_attacker_.valid && (now_ms - last_attacker_.timestamp_ms) <= kKillerWindowMs) {
            int32_t khp = 0;
            int32_t kmax = 0;
            killer_valid_and_alive = read_enemy_hp(static_cast<uintptr_t>(last_attacker_.chr_ptr), khp, kmax) && (khp > 0);
        }
        if (death_latch_.try_consume_death_promotion(snap.player.hp, killer_valid_and_alive)) {
            const auto promoted = registry_.promote_killer(
                last_attacker_.map_area,
                last_attacker_.map_block,
                last_attacker_.npc_param_id,
                last_attacker_.pos,
                losing_profile,
                cfg.language,
                now_unix,
                2.0f,
                nm);
            std::string err;
            db.save_nemesis(promoted, err);
            out_banner = {
                lc::core::format_nemesis_risen_banner(promoted, cfg.language),
                lc::core::format_bloodsworn_banner_subtext(promoted),
                now_ms,
                5200ULL,
                BannerStyle::BloodswornInvader
            };
            out_has_banner = true;
            AudioCues::instance().play(AudioCue::BloodswornToll, cfg);
            JsonlLogger::instance().log("INFO", "Nemesis", "nemesis_promoted", {
                {"key", promoted.nemesis_key},
                {"name", promoted.display_name},
                {"rank", promoted.rank},
                {"spellblade", promoted.is_spellblade},
                {"affixes", promoted.affixes.size()}
            });
        }
        last_attacker_ = {};
    }
    prev_player_hp_ = snap.player.hp;

    // 1. Spawn matching active Bloodsworns in this map
    if (registry_.active_count() > 0) {
        for (const auto& actor : snap.nearby_hostiles) {
            if (!lc::core::is_hostile_team_type(actor.team_type) || actor.team_type == 7) {
                continue;
            }
            const auto ptr = static_cast<uintptr_t>(actor.chr_ptr);
            if (materialized_.find(ptr) != materialized_.end()) {
                continue;
            }
            const auto sp_it = initial_spawns_.find(ptr);
            const lc::core::Vec3 spawn_pos = (sp_it != initial_spawns_.end()) ? sp_it->second.pos : actor.pos;
            auto match = registry_.match_spawn(snap.map_id.area, snap.map_id.block, actor.character_id, spawn_pos, 2.0f);
            if (match.has_value()) {
                try_materialize_record(actor, *match, snap, cfg, out_speffects, now_ms, off_comp, heat_pct);
            }
        }
    }

    // 2. Cross-Zone Pursuit (Bloodsworn Hunt after 25s on a new map outside boss arenas)
    if (!boss_active && registry_.active_count() > 0 &&
        (now_ms - zone_enter_ms_) >= kHuntDelayMs &&
        (now_ms - last_hunt_attempt_ms_) >= 15000ULL) {
        last_hunt_attempt_ms_ = now_ms;
        if (auto hunter = registry_.pick_cross_zone_hunter(snap.map_id.area, snap.map_id.block)) {
            for (const auto& actor : snap.nearby_hostiles) {
                const auto ptr = static_cast<uintptr_t>(actor.chr_ptr);
                if (materialized_.find(ptr) != materialized_.end()) continue;
                const bool is_boss = lc::core::is_named_boss(actor.model_id, actor.character_id);
                const int32_t unscaled_vessel_hp = lc::core::resolve_unscaled_mob_hp(
                    actor.max_hp,
                    ParamPatcher::instance().query_npc_unscaled_hp(actor.character_id),
                    cfg.enemy_scaling,
                    nm);
                const bool full_hp = (actor.max_hp > 0 && actor.hp >= actor.max_hp);
                if (!full_hp || !lc::core::is_eligible_hunt_vessel(unscaled_vessel_hp, actor.team_type, unscaled_vessel_hp, actor.distance, is_boss)) {
                    continue;
                }
                if (auto moved = registry_.relocate_for_hunt(
                        hunter->nemesis_key, snap.map_id.area, snap.map_id.block,
                        actor.character_id, actor.pos, now_unix)) {
                    std::string err;
                    db.save_nemesis(*moved, err);
                    try_materialize_record(actor, *moved, snap, cfg, out_speffects, now_ms, off_comp, heat_pct);
                    auto mit = materialized_.find(ptr);
                    if (mit != materialized_.end()) {
                        mit->second.sighting_banner_shown = true;
                    }
                    out_banner = {
                        lc::core::format_bloodsworn_invaded_title(*moved),
                        lc::core::format_bloodsworn_banner_subtext(*moved),
                        now_ms,
                        5200ULL,
                        BannerStyle::BloodswornInvader
                    };
                    out_has_banner = true;
                    JsonlLogger::instance().log("INFO", "Nemesis", "cross_zone_hunt", {
                        {"name", moved->display_name},
                        {"rank", moved->rank},
                        {"map_id", cur_map}
                    });
                    break;
                }
            }
        }
    }

    // 3. True Bloodsworn vs. Bloodsworn Infighting (within 32m -> enforce mutually hostile factions; restore on end)
    for (auto& [ptr, inst] : materialized_) {
        inst.in_bloodsworn_clash = false;
    }
    if (materialized_.size() >= 2u) {
        std::vector<std::pair<uintptr_t, lc::core::Vec3>> positions;
        for (const auto& a : snap.nearby_hostiles) {
            const auto ptr = static_cast<uintptr_t>(a.chr_ptr);
            if (materialized_.find(ptr) != materialized_.end()) {
                positions.push_back({ptr, a.pos});
            }
        }
        for (size_t i = 0; i < positions.size(); ++i) {
            for (size_t j = i + 1; j < positions.size(); ++j) {
                const float d = positions[i].second.distance_to(positions[j].second);
                if (d <= 32.0f) {
                    auto& inst_a = materialized_[positions[i].first];
                    auto& inst_b = materialized_[positions[j].first];
                    inst_a.in_bloodsworn_clash = true;
                    inst_b.in_bloodsworn_clash = true;
                    const int32_t target_team = (j % 2u == 1u) ? kFactionDarkwraith : kFactionBloodChild;
                    inst_b.clash_team_type = target_team;
                    inst_b.team_infighting_applied = write_enemy_team_type(positions[j].first, target_team);
                } else if (d > 36.0f) {
                    // Separated beyond clash range; flags already cleared above.
                    continue;
                }
            }
        }
    }
    for (auto& [ptr, inst] : materialized_) {
        if (inst.team_infighting_applied && !inst.in_bloodsworn_clash) {
            if (lc::core::is_hostile_team_type(inst.orig_team_type)) {
                write_enemy_team_type(ptr, inst.orig_team_type);
            }
            inst.team_infighting_applied = false;
            inst.clash_team_type = 0;
        }
    }

    // 4. Monitor deaths (FROZEN during death/gravity/fade/map transitions!), absorption, Flasks, Spellblade & HUD
    const bool freeze_deaths = lc::core::should_freeze_bloodsworn_death_checks(
        snap.in_world, snap.is_loading, snap.is_fading, snap.player.hp,
        now_ms, last_player_death_ms_, zone_enter_ms_);

    NemesisHudState next_hud{};
    next_hud.active_total = registry_.active_count();
    float best_dist = 34.0f + 0.001f;
    bool best_is_locked = false;

    for (auto it = materialized_.begin(); it != materialized_.end();) {
        const uintptr_t ptr = it->first;
        int32_t cur_hp = 0;
        int32_t cur_max = 0;
        if (!read_enemy_hp(ptr, cur_hp, cur_max)) {
            // World unload / pointer gone: clear RAM tracking ONLY, NEVER deactivate in SQLite!
            it = materialized_.erase(it);
            continue;
        }

        if (freeze_deaths) {
            ++it;
            continue;
        }

        if (cur_hp <= 0) {
            // Check player-first clash attribution BEFORE allowing a surviving Bloodsworn to devour.
            const bool player_dmg_5s = (it->second.last_damaged_by_player_ms > 0) &&
                                       ((now_ms - it->second.last_damaged_by_player_ms) <= 5000ULL);
            uintptr_t survivor_ptr = 0;
            bool other_within_10m = false;
            if (it->second.in_bloodsworn_clash) {
                for (const auto& [other_ptr, other_inst] : materialized_) {
                    if (other_ptr != ptr && other_inst.current_hp > 0) {
                        const float od = other_inst.last_pos.distance_to(it->second.last_pos);
                        if (od <= 10.0f) {
                            other_within_10m = true;
                            survivor_ptr = other_ptr;
                            break;
                        }
                    }
                }
            }
            const bool credit_player = lc::core::should_credit_player_bloodsworn_kill(
                player_dmg_5s, other_within_10m, it->second.in_bloodsworn_clash);
            if (!credit_player && survivor_ptr != 0) {
                auto& surv = materialized_[survivor_ptr];
                if (auto clash = registry_.resolve_bloodsworn_absorption(
                        surv.record.nemesis_key, it->second.record.nemesis_key, now_unix)) {
                    std::string err;
                    db.delete_nemesis(clash->loser_key, err);
                    db.save_nemesis(clash->winner, err);
                    surv.record = clash->winner;
                    const int32_t new_max = lc::core::compute_bloodsworn_max_hp(surv.base_max_hp, surv.record.rank, off_comp, heat_pct);
                    surv.boosted_max_hp = new_max;
                    surv.flask_charges_left = lc::core::nemesis_flask_charges(surv.record.rank);
                    surv.last_rank_fx_ms = now_ms;
                    write_enemy_hp_boost(survivor_ptr, new_max, new_max);
                    out_speffects.push_back({survivor_ptr, lc::core::nemesis_rank_speffect_id(surv.record.rank), static_cast<uintptr_t>(snap.player.chr_ptr)});
                    // Keep absorption logic and JSONL telemetry without banner
                    JsonlLogger::instance().log("INFO", "Nemesis", "bloodsworn_devoured", {
                        {"winner", clash->winner.display_name},
                        {"rank", clash->winner.rank},
                        {"loser", clash->loser_name}
                    });
                }
                it = materialized_.erase(it);
                next_hud.active_total = registry_.active_count();
                continue;
            }

            const bool damaged_recently = (it->second.last_damaged_by_player_ms > 0) &&
                                          ((now_ms - it->second.last_damaged_by_player_ms) <= 10000ULL);
            if (!lc::core::is_genuine_bloodsworn_slay(
                    snap.player.hp > 0, snap.is_fading, damaged_recently, it->second.last_distance, false)) {
                // World unload / gravity / offscreen zeroing: NEVER delete Bloodsworn from SQLite!
                it = materialized_.erase(it);
                continue;
            }

            const auto defeated = registry_.mark_defeated(it->second.record.nemesis_key, now_unix);
            if (defeated.has_value()) {
                std::string err;
                db.save_nemesis(*defeated, err);

                const int32_t npc_souls = ParamPatcher::instance().query_npc_get_soul(it->second.record.npc_param_id);
                const int32_t base_souls = (npc_souls > 0) ? npc_souls : std::max(40, it->second.base_max_hp / 2);
                const bool has_serpent =
                    lc::core::player_has_ring(snap.player.rings, lc::core::RingPatchKind::SilverSerpent) ||
                    lc::core::player_has_ring(snap.player.rings, lc::core::RingPatchKind::GoldSerpent);
                const auto ztier = lc::core::classify_zone_tier(snap.map_id.area, snap.map_id.block, snap.player.attrs.soul_level);
                const int32_t bonus_souls = lc::core::compute_revenge_souls(
                    base_souls, defeated->rank, snap.map_id.area, snap.map_id.block,
                    snap.player.attrs.soul_level, shadow_hunt_active, has_serpent);
                pending_souls_.push_back(bonus_souls);

                out_banner = {
                    lc::core::format_bloodsworn_vanquished_title(defeated->rank),
                    defeated->display_name + " (+" + std::to_string(bonus_souls) + " souls)",
                    now_ms,
                    4800ULL,
                    BannerStyle::BuffGained
                };
                out_has_banner = true;
                if (out_nemesis_defeated != nullptr) *out_nemesis_defeated = true;
                if (out_defeated_rank != nullptr) *out_defeated_rank = defeated->rank;
                JsonlLogger::instance().log("INFO", "Nemesis", "nemesis_defeated", {
                    {"key", defeated->nemesis_key},
                    {"name", defeated->display_name},
                    {"zone_tier", lc::core::to_string(ztier)},
                    {"rank", defeated->rank},
                    {"base_souls", base_souls},
                    {"bonus_souls", bonus_souls},
                    {"final_souls", bonus_souls},
                    {"shadow_hunt", shadow_hunt_active},
                    {"serpent_ring", has_serpent}
                });
            }
            it = materialized_.erase(it);
            next_hud.active_total = registry_.active_count();
            continue;
        }

        auto& inst = it->second;
        if (cur_hp < inst.current_hp && !snap.is_fading && snap.player.hp > 0) {
            if (!inst.in_bloodsworn_clash) {
                inst.last_damaged_by_player_ms = now_ms;
            } else {
                // During Bloodsworn-vs-Bloodsworn clashes, only credit player damage if the player
                // actively attacked/cast/threw within the last 1.2s (never merely standing <14m away).
                const bool player_attacked_recently =
                    (last_player_offensive_action_ms_ > 0) &&
                    (now_ms >= last_player_offensive_action_ms_) &&
                    ((now_ms - last_player_offensive_action_ms_) <= 1200ULL);
                if (player_attacked_recently && (inst.last_distance <= 14.0f || snap.locked_target_ptr == ptr)) {
                    inst.last_damaged_by_player_ms = now_ms;
                }
            }
        }
        if (inst.heal_channel_active && cur_hp < inst.current_hp) {
            inst.heal_channel_dmg_taken += (inst.current_hp - cur_hp);
        }
        // Anti-stunlock Crimson Poise Surge: 2+ hits in 1.8s OR >=15% Max HP lost in 2.0s (6.0s CD)
        if (cur_hp < inst.current_hp && !snap.is_fading && snap.player.hp > 0) {
            const int32_t hit_dmg = inst.current_hp - cur_hp;
            inst.recent_hits.emplace_back(now_ms, hit_dmg);
            while (!inst.recent_hits.empty() && now_ms >= inst.recent_hits.front().first &&
                   (now_ms - inst.recent_hits.front().first) > 2000ULL) {
                inst.recent_hits.erase(inst.recent_hits.begin());
            }
            int32_t hits_1800 = 0;
            int32_t dmg_2000 = 0;
            for (const auto& [ts, dmg] : inst.recent_hits) {
                dmg_2000 += dmg;
                if (now_ms >= ts && (now_ms - ts) <= 1800ULL) {
                    ++hits_1800;
                }
            }
            const int32_t surge_max_hp = std::max(cur_max, inst.boosted_max_hp);
            if (lc::core::should_trigger_bloodsworn_poise_surge(
                    hits_1800, dmg_2000, surge_max_hp, now_ms, inst.last_poise_surge_ms)) {
                inst.last_poise_surge_ms = now_ms;
                inst.poise_surge_until_ms = now_ms + lc::core::kBloodswornPoiseSurgeDurationMs;
                inst.status_tag = "[Poise Surge]";
                inst.status_tag_until_ms = now_ms + lc::core::kBloodswornPoiseSurgeDurationMs;
                out_speffects.push_back({ptr, lc::core::nemesis_speffect::kPoiseSurge, static_cast<uintptr_t>(snap.player.chr_ptr)});
                out_speffects.push_back({ptr, 3290, static_cast<uintptr_t>(snap.player.chr_ptr)});
                JsonlLogger::instance().log("INFO", "Nemesis", "nemesis_poise_surge", {
                    {"name", inst.record.display_name},
                    {"rank", inst.record.rank},
                    {"hits_recent", hits_1800},
                    {"dmg_recent", dmg_2000},
                    {"max_hp", surge_max_hp}
                });
            }
        }
        // Keep Rank SpEffect alive and maintain mini-boss max HP floor if DS3 resets it
        if (cur_max > 0 && cur_max < inst.boosted_max_hp) {
            const float ratio = std::clamp(static_cast<float>(cur_hp) / static_cast<float>(cur_max), 0.05f, 1.0f);
            const int32_t synced_hp = std::max(1, static_cast<int32_t>(std::lround(inst.boosted_max_hp * ratio)));
            write_enemy_hp_boost(ptr, inst.boosted_max_hp, synced_hp);
            cur_hp = synced_hp;
            cur_max = inst.boosted_max_hp;
        }
        if ((now_ms - inst.last_rank_fx_ms) >= kRankFxReapplyMs) {
            inst.last_rank_fx_ms = now_ms;
            out_speffects.push_back({ptr, lc::core::nemesis_rank_speffect_id(inst.record.rank), static_cast<uintptr_t>(snap.player.chr_ptr)});
        }
        inst.current_hp = cur_hp;

        if (!inst.status_tag.empty() && now_ms >= inst.status_tag_until_ms &&
            !inst.heal_channel_active && !inst.spellblade_channel_active) {
            inst.status_tag.clear();
        }

        const int32_t eff_max_hp = std::max(cur_max, inst.boosted_max_hp);

        // Update combat state, Sighting Banner, Crimson Flask, Spellblade, and HUD
        for (const auto& actor : snap.nearby_hostiles) {
            if (static_cast<uintptr_t>(actor.chr_ptr) != ptr) {
                continue;
            }
            inst.last_pos = actor.pos;
            inst.last_distance = actor.distance;
            // Use overhead invader nameplate only; no sighting banner
            const bool in_atk = read_enemy_tae_window(actor).in_attack;
            if (in_atk) inst.last_attack_ms = now_ms;
            const bool recently_attacked = (inst.last_attack_ms > 0) && ((now_ms - inst.last_attack_ms) <= 4000ULL);
            const bool moved_from_spawn = (actor.pos.distance_to(inst.spawn_pos) >= 0.65f);
            inst.is_engaged = (actor.hp < actor.max_hp) || actor.is_locked ||
                              moved_from_spawn || in_atk || recently_attacked;

            // --- Crimson Flask (interruptible 1.6s heal at <= 35% HP, strict 18.0s cooldown) ---
            if (inst.heal_channel_active) {
                if (lc::core::is_bloodsworn_heal_interrupted(inst.heal_channel_dmg_taken, eff_max_hp)) {
                    inst.heal_channel_active = false;
                    inst.last_flask_ms = now_ms;
                    inst.flask_charges_left = std::max(0, inst.flask_charges_left - 1);
                    inst.status_tag = "Heal Interrupted!";
                    inst.status_tag_until_ms = now_ms + 1400ULL;
                    JsonlLogger::instance().log("INFO", "Nemesis", "flask_interrupted", {{"name", inst.record.display_name}});
                } else if ((now_ms - inst.heal_channel_start_ms) >= kHealChannelMs) {
                    const int32_t heal = lc::core::bloodsworn_heal_amount(eff_max_hp);
                    write_enemy_hp_only(ptr, std::min(eff_max_hp, cur_hp + heal));
                    inst.heal_channel_active = false;
                    inst.last_flask_ms = now_ms;
                    inst.flask_charges_left = std::max(0, inst.flask_charges_left - 1);
                    inst.status_tag.clear();
                    JsonlLogger::instance().log("INFO", "Nemesis", "flask_completed", {
                        {"name", inst.record.display_name},
                        {"heal", heal},
                        {"charges_left", inst.flask_charges_left}
                    });
                }
            } else if (inst.is_engaged && lc::core::should_start_bloodsworn_heal(
                           cur_hp, eff_max_hp, inst.flask_charges_left, now_ms, inst.last_flask_ms)) {
                inst.heal_channel_active = true;
                inst.heal_channel_start_ms = now_ms;
                inst.heal_channel_start_hp = cur_hp;
                inst.heal_channel_dmg_taken = 0;
                inst.status_tag = "[Healing]";
                inst.status_tag_until_ms = now_ms + kHealChannelMs + 300ULL;
                out_speffects.push_back({ptr, 3290, static_cast<uintptr_t>(snap.player.chr_ptr)});
                AudioCues::instance().play(AudioCue::CountdownTick, cfg);
            }

            // --- Spellblade Mid-Range Elemental Surge (11-15s CD, 1.3s telegraph, i-frame dodgable) ---
            if (inst.record.is_spellblade && inst.is_engaged && !inst.heal_channel_active) {
                if (inst.spellblade_channel_active) {
                    if ((now_ms - inst.spellblade_channel_start_ms) >= kSpellbladeTelegraphMs) {
                        inst.spellblade_channel_active = false;
                        inst.spellblade_next_ms = now_ms + (nm ? 11000ULL : 14000ULL);
                        inst.status_tag.clear();
                        const bool player_dodging = snap.player.is_iframes;
                        const float pdy = std::fabs(snap.player.pos.y - actor.pos.y);
                        if (pdy <= 3.5f && lc::core::can_spellblade_surge_hit_player(actor.distance, player_dodging)) {
                            const bool has_tears = std::find(
                                snap.player.active_speffects.begin(),
                                snap.player.active_speffects.end(),
                                103520000) != snap.player.active_speffects.end();
                            const auto sm = lc::core::evaluate_stat_mastery(snap.player.attrs);
                            const float elem_cut = std::clamp(sm.elem_cut_mult, 0.50f, 1.0f);
                            const int32_t raw_dmg = lc::core::spellblade_surge_damage(inst.record.rank, nm);
                            const int32_t scaled_dmg = std::max(1, static_cast<int32_t>(std::lround(
                                static_cast<double>(raw_dmg) * static_cast<double>(elem_cut))));
                            int32_t dealt = 0;
                            apply_blast_damage_safe(
                                static_cast<uintptr_t>(snap.player.chr_ptr),
                                snap.player.team_type,
                                true,
                                scaled_dmg,
                                dealt,
                                has_tears ? 1 : 0);
                            JsonlLogger::instance().log("INFO", "Nemesis", "spellblade_surge_hit", {
                                {"name", inst.record.display_name},
                                {"element", spellblade_elem_label(inst.record.spellblade_element)},
                                {"damage", dealt}
                            });
                        }
                    }
                } else if (actor.distance <= 14.0f && now_ms >= inst.spellblade_next_ms) {
                    inst.spellblade_channel_active = true;
                    inst.spellblade_channel_start_ms = now_ms;
                    inst.status_tag = std::string("[") + spellblade_elem_label(inst.record.spellblade_element) + " Surge]";
                    inst.status_tag_until_ms = now_ms + kSpellbladeTelegraphMs + 300ULL;
                    out_speffects.push_back({ptr, 3290, static_cast<uintptr_t>(snap.player.chr_ptr)});
                    AudioCues::instance().play(AudioCue::CountdownWarn, cfg);
                }
            }

            if (actor.is_locked || (!best_is_locked && actor.distance <= best_dist)) {
                best_is_locked = actor.is_locked;
                best_dist = actor.distance;
                next_hud.visible = true;
                next_hud.display_name = inst.record.display_name;
                next_hud.title = inst.record.title;
                next_hud.traits_line = format_traits_line(inst.record, cfg.language);
                next_hud.rank = inst.record.rank;
                next_hud.hp = cur_hp;
                next_hud.max_hp = eff_max_hp;
                next_hud.scale = inst.applied_scale;
                next_hud.distance = actor.distance;
            }
            break;
        }
        ++it;
    }

    hud_ = next_hud;
}

bool NemesisRuntime::promote_nearest_hostile(
    const lc::core::WorldStateSnapshot& snap,
    const lc::core::Config& cfg,
    lc::core::Database& db,
    const lc::core::CombatProfile& losing_profile,
    BannerState& out_banner) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (lc::core::is_safe_zone(snap)) {
        return false;
    }

    const lc::core::ActorSnapshot* target = nullptr;
    for (const auto& actor : snap.nearby_hostiles) {
        if (lc::core::is_hostile_team_type(actor.team_type) && actor.team_type != 7) {
            target = &actor;
            break;
        }
    }
    if (target == nullptr) {
        return false;
    }

    const auto ptr = static_cast<uintptr_t>(target->chr_ptr);
    const auto sp_it = initial_spawns_.find(ptr);
    const lc::core::Vec3 spawn_pos = (sp_it != initial_spawns_.end()) ? sp_it->second.pos : target->pos;

    const auto promoted = registry_.promote_killer(
        snap.map_id.area, snap.map_id.block, target->character_id, spawn_pos,
        losing_profile, cfg.language, unix_now_sec(), 2.0f, is_nightmare_nem(cfg));

    std::string err;
    db.save_nemesis(promoted, err);
    hud_.active_total = registry_.active_count();
    out_banner = {
        lc::core::format_nemesis_risen_banner(promoted, cfg.language),
        lc::core::format_bloodsworn_banner_subtext(promoted),
        GetTickCount64(),
        5200ULL,
        BannerStyle::BloodswornInvader
    };
    return true;
}

bool NemesisRuntime::kill_nearest_nemesis(const lc::core::WorldStateSnapshot& snap) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (lc::core::is_safe_zone(snap) || materialized_.empty()) {
        return false;
    }
    uintptr_t best_ptr = 0;
    float best_dist = 100000.0f;
    for (const auto& actor : snap.nearby_hostiles) {
        const auto ptr = static_cast<uintptr_t>(actor.chr_ptr);
        if (materialized_.find(ptr) != materialized_.end() && actor.distance < best_dist) {
            best_dist = actor.distance;
            best_ptr = ptr;
        }
    }
    if (best_ptr == 0) {
        best_ptr = materialized_.begin()->first;
    }
    return kill_enemy_for_test(best_ptr);
}

std::vector<int32_t> NemesisRuntime::drain_pending_souls(size_t max_count) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<int32_t> out;
    const size_t n = std::min(max_count, pending_souls_.size());
    if (n > 0) {
        out.assign(pending_souls_.begin(), pending_souls_.begin() + static_cast<ptrdiff_t>(n));
        pending_souls_.erase(pending_souls_.begin(), pending_souls_.begin() + static_cast<ptrdiff_t>(n));
    }
    return out;
}

std::vector<SpEffectRequest> NemesisRuntime::drain_pending_speffects(size_t max_count) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<SpEffectRequest> out;
    const size_t n = std::min(max_count, pending_speffects_.size());
    if (n > 0) {
        out.assign(pending_speffects_.begin(), pending_speffects_.begin() + static_cast<ptrdiff_t>(n));
        pending_speffects_.erase(pending_speffects_.begin(), pending_speffects_.begin() + static_cast<ptrdiff_t>(n));
    }
    return out;
}

NemesisHudState NemesisRuntime::get_hud_state() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return hud_;
}

size_t NemesisRuntime::active_count() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return registry_.active_count();
}

std::optional<lc::core::NemesisRecord> NemesisRuntime::first_active_in_map(uint8_t area, uint8_t block) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto list = registry_.active_in_map(area, block);
    if (list.empty()) return std::nullopt;
    return list.front();
}

std::unordered_map<uintptr_t, int32_t> NemesisRuntime::active_ranks_map() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::unordered_map<uintptr_t, int32_t> out;
    for (const auto& [ptr, inst] : materialized_) {
        out[ptr] = inst.record.rank;
    }
    return out;
}

std::unordered_map<uintptr_t, std::vector<lc::core::MobAffix>> NemesisRuntime::active_affixes_map() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::unordered_map<uintptr_t, std::vector<lc::core::MobAffix>> out;
    for (const auto& [ptr, inst] : materialized_) {
        out[ptr] = inst.record.affixes;
    }
    return out;
}

std::vector<NemesisRuntime::ActiveBloodswornInfo> NemesisRuntime::get_active_bloodsworn(const std::string& lang) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<ActiveBloodswornInfo> out;
    out.reserve(materialized_.size());
    for (const auto& [ptr, inst] : materialized_) {
        ActiveBloodswornInfo info{};
        info.chr_ptr = ptr;
        info.npc_param_id = inst.record.npc_param_id;
        info.display_name = inst.record.display_name;
        info.rank = inst.record.rank;
        info.traits_line = format_traits_line(inst.record, lang);
        info.status_tag = inst.status_tag;
        info.affixes = inst.record.affixes;
        info.is_engaged = inst.is_engaged;
        out.push_back(std::move(info));
    }
    return out;
}

bool NemesisRuntime::is_active_bloodsworn(uintptr_t chr_ptr) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return materialized_.find(chr_ptr) != materialized_.end();
}

bool NemesisRuntime::has_hunter_trait_for(uintptr_t chr_ptr) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = materialized_.find(chr_ptr);
    if (it == materialized_.end()) return false;
    return lc::core::has_trait(it->second.record, lc::core::NemesisTrait::Hunter);
}

float NemesisRuntime::speed_multiplier_for(uintptr_t chr_ptr) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = materialized_.find(chr_ptr);
    if (it == materialized_.end()) return 1.0f;
    float mult = lc::core::nemesis_speed_multiplier(it->second.record.rank);
    if (GetTickCount64() < it->second.poise_surge_until_ms) {
        mult *= lc::core::kBloodswornPoiseSurgeSpeedMult;
    }
    return mult;
}

void NemesisRuntime::set_hud_affixes_line(const std::string& line) {
    std::lock_guard<std::mutex> lock(mutex_);
    hud_.affixes_line = line;
}

} // namespace lc::hook

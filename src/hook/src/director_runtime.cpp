#include "director_runtime.hpp"
#include "audio_cues.hpp"
#include "game_reader.hpp"
#include "logger.hpp"
#include "param_patcher.hpp"

#include "lc/core/affix.hpp"
#include "lc/core/gear_rework.hpp"
#include "lc/core/localization.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <unordered_set>
#include <windows.h>

namespace lc::hook {

namespace {

constexpr int32_t kBloodMoonMeleeHealHp = 12;
constexpr int32_t kShadowHuntStaminaBurst = 35;
constexpr int32_t kChloranthyStaminaBurst = 35;
constexpr int32_t kDaggerKillStaminaBurst = 20;
constexpr int32_t kRedTearstoneLifestealHp = 14;
constexpr int32_t kUnstableAshBlastDamage = 55;
constexpr int32_t kFogDoorAnimId = 60060;
constexpr int32_t kEliteHpThreshold = lc::core::kEliteMinMaxHp;
constexpr int32_t kTimedVfxBloodBond = 3920; // Timed Red Bug Pellet VFX (reverts cleanly, no permanent ring stacks)
constexpr int32_t kVolatileTelegraphEmber = 3290;

bool is_nightmare_cfg(const lc::core::Config& cfg) noexcept {
    if (cfg.preset.size() != 9) return false;
    const char* n = "nightmare";
    for (size_t i = 0; i < 9; ++i) {
        if (std::tolower(static_cast<unsigned char>(cfg.preset[i])) != n[i]) return false;
    }
    return true;
}

} // namespace

void DirectorRuntime::reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    director_.reset_all();
    tracked_.clear();
    pending_souls_.clear();
    pending_speffects_.clear();
    prev_map_id_.clear();
    prev_player_hp_ = 0;
    prev_player_max_hp_ = 0;
    prev_player_was_full_hp_ = false;
    prev_bonfire_resting_ = false;
    prev_fog_cutoff_ = false;
    last_passive_log_map_.clear();
    tick_accum_sec_ = 0.0;
    last_load_or_rest_ms_ = 0;
    last_surge_regen_ms_ = 0;
    last_tearstone_regen_ms_ = 0;
    last_light_perk_ms_ = 0;
    last_gear_scale_fx_ms_ = 0;
    last_stat_mastery_fx_ms_ = 0;
    last_director_sp_update_ms_ = 0;
    last_countdown_audio_ms_ = 0;
    last_gear_scaling_ = {};
    last_stat_mastery_ = {};
    last_gear_comp_ = {};
    last_power_input_ = {};
    last_mob_scale_ = {};
    last_boss_scale_ = {};
    active_kill_buffs_.clear();
    hud_ = {};
}

void DirectorRuntime::handle_enemy_death(
    uintptr_t dead_ptr,
    const TrackedActor& dead,
    const lc::core::WorldStateSnapshot& snap,
    const lc::core::Config& cfg,
    std::vector<SpEffectRequest>& out_speffects) {
    const bool safe_zone = lc::core::is_safe_zone(snap);
    if (safe_zone || !cfg.ai_director) {
        return;
    }

    lc::core::ActorRef dead_ref{};
    dead_ref.chr_ptr = static_cast<uint64_t>(dead_ptr);
    dead_ref.team_type = dead.team_type;
    dead_ref.pos = dead.pos;
    dead_ref.is_elite_or_nemesis = dead.is_elite;

    const bool nightmare = is_nightmare_cfg(cfg);
    std::vector<lc::core::ActorRef> alive;
    alive.reserve(snap.nearby_hostiles.size());
    for (const auto& a : snap.nearby_hostiles) {
        if (static_cast<uintptr_t>(a.chr_ptr) == dead_ptr || a.hp <= 0) {
            continue;
        }
        const int32_t unscaled_hp = lc::core::resolve_unscaled_mob_hp(
            a.max_hp,
            ParamPatcher::instance().query_npc_unscaled_hp(a.character_id),
            cfg.enemy_scaling,
            nightmare);
        alive.push_back({static_cast<uint64_t>(a.chr_ptr), a.team_type, a.pos, unscaled_hp >= kEliteHpThreshold});
    }

    const auto bonded = director_.on_enemy_killed(dead_ref, alive, safe_zone, cfg);
    for (const auto& b : bonded) {
        const auto target_ptr = static_cast<uintptr_t>(b.chr_ptr);
        auto& tr = tracked_[target_ptr];
        if (b.stack_applied && tr.blood_bond_fx_stacks < b.new_stacks) {
            tr.blood_bond_fx_stacks = b.new_stacks;
            // Timed VFX only - actual Blood Bond speed buff (+10%/stack, max 2) expires strictly at 10.0s in Core!
            out_speffects.push_back({target_ptr, kTimedVfxBloodBond, static_cast<uintptr_t>(snap.player.chr_ptr)});
        }
        char pbuf[32]{};
        std::snprintf(pbuf, sizeof(pbuf), "0x%llX", static_cast<unsigned long long>(target_ptr));
        JsonlLogger::instance().log("INFO", "Director", "blood_bond_applied", {
            {"chr_ptr", pbuf},
            {"stacks", b.new_stacks},
            {"max_cap", lc::core::AiDirector::kBloodBondMaxStacks},
            {"duration_sec", lc::core::AiDirector::kBloodBondDurationSec}
        });
    }

    if (director_.active_eclipse() == lc::core::EclipseType::UnstableAsh) {
        out_speffects.push_back({dead_ptr, kVolatileTelegraphEmber, static_cast<uintptr_t>(snap.player.chr_ptr)});
        char pbuf[32]{};
        std::snprintf(pbuf, sizeof(pbuf), "0x%llX", static_cast<unsigned long long>(dead_ptr));
        JsonlLogger::instance().log("INFO", "Director", "unstable_ash_armed", {
            {"source_chr", pbuf},
            {"delay_sec", lc::core::AiDirector::kUnstableAshDelaySec},
            {"radius_m", lc::core::AiDirector::kUnstableAshRadiusMeters},
            {"pos_x", dead.pos.x},
            {"pos_y", dead.pos.y},
            {"pos_z", dead.pos.z}
        });
    }

    // Wire Heat soul multiplier (+ Named-Boss-only victory bonus + Serpent Ring bonus) using real NpcParam::getSoul
    const int32_t npc_souls = ParamPatcher::instance().query_npc_get_soul(dead.character_id);
    const bool used_npc_param = (npc_souls > 0);
    const int32_t base_souls = used_npc_param ? npc_souls : std::max(15, dead.max_hp / 2);
    int32_t heat_bonus = dead.is_named_boss
                             ? lc::core::compute_boss_victory_bonus_souls(base_souls, director_.heat_pct())
                             : lc::core::compute_heat_bonus_souls(base_souls, director_.heat_pct(), director_.active_eclipse());
    if (cfg.gear_rework && (lc::core::player_has_ring(snap.player.rings, lc::core::RingPatchKind::GoldSerpent) ||
                            lc::core::player_has_ring(snap.player.rings, lc::core::RingPatchKind::SilverSerpent))) {
        heat_bonus = static_cast<int32_t>(static_cast<double>(heat_bonus) * 1.25);
    }
    if (heat_bonus > 0) {
        pending_souls_.push_back(heat_bonus);
        JsonlLogger::instance().log("INFO", "Director", dead.is_named_boss ? "boss_victory_soul_bonus" : "heat_soul_bonus", {
            {"npc_param_id", dead.character_id},
            {"soul_source", used_npc_param ? "NpcParam" : "fallback"},
            {"base_souls", base_souls},
            {"bonus_souls", heat_bonus},
            {"heat_pct", director_.heat_pct()},
            {"eclipse", lc::core::to_string(director_.active_eclipse())}
        });
    }

    // Active CrimsonLeech kill heal
    for (const auto& kb : active_kill_buffs_) {
        if (kb.id == lc::core::KillBuffId::CrimsonLeech && kb.remaining_sec > 0.0f) {
            const int32_t leech = (kb.tier == 1) ? 35 : (kb.tier == 2 ? 60 : 95);
            write_player_hp_heal(static_cast<uintptr_t>(snap.player.chr_ptr), leech);
            break;
        }
    }

    // Shadow Hunt stamina surge + dynamic stat-scaled kill bursts (Chloranthy END, Dagger DEX, Catalyst ATT)
    int32_t stamina_burst = 0;
    if (director_.active_eclipse() == lc::core::EclipseType::ShadowHunt) {
        stamina_burst += kShadowHuntStaminaBurst;
    }
    if (cfg.gear_rework) {
        if (last_gear_scaling_.kill_stamina_burst > 0) {
            stamina_burst += last_gear_scaling_.kill_stamina_burst;
        } else {
            if (lc::core::player_has_ring(snap.player.rings, lc::core::RingPatchKind::Chloranthy)) {
                stamina_burst += kChloranthyStaminaBurst;
            }
            if (ParamPatcher::instance().query_weapon_tweak(snap.player.right_hand_weapon_id) == lc::core::WeaponClassTweak::Dagger) {
                stamina_burst += kDaggerKillStaminaBurst;
            }
        }
        if (last_gear_scaling_.kill_fp_restore > 0) {
            write_player_fp_restore(static_cast<uintptr_t>(snap.player.chr_ptr), last_gear_scaling_.kill_fp_restore);
        }
    }
    if (stamina_burst > 0) {
        write_player_stamina_burst(static_cast<uintptr_t>(snap.player.chr_ptr), stamina_burst);
    }
}

void DirectorRuntime::refresh_player_passive_speffects(
    const lc::core::WorldStateSnapshot& snap,
    const lc::core::Config& cfg,
    uint64_t now_ms,
    std::vector<SpEffectRequest>& out_speffects) {
    if (!snap.in_world || snap.is_loading || snap.is_fading || snap.player.hp <= 0 || snap.player.chr_ptr == 0) {
        return;
    }

    const auto player_ptr = static_cast<uintptr_t>(snap.player.chr_ptr);
    const bool at_full_hp = (snap.player.max_hp > 0 && snap.player.hp >= snap.player.max_hp);
    const bool within_load_rest = (last_load_or_rest_ms_ > 0 && now_ms >= last_load_or_rest_ms_ &&
                                   (now_ms - last_load_or_rest_ms_) <= 10000ULL);
    if (prev_player_max_hp_ > 0 && snap.player.max_hp > prev_player_max_hp_ &&
        (prev_player_was_full_hp_ || within_load_rest)) {
        const int32_t delta_hp = snap.player.max_hp - snap.player.hp;
        if (delta_hp > 0) {
            write_player_hp_heal(player_ptr, delta_hp);
        }
    }
    prev_player_max_hp_ = snap.player.max_hp;
    prev_player_was_full_hp_ = at_full_hp;

    if (cfg.stat_scaling_overhaul) {
        last_stat_mastery_ = lc::core::evaluate_stat_mastery(snap.player.attrs);
        hud_.stat_mastery = last_stat_mastery_;
        if (last_stat_mastery_.has_any_bonus() && (now_ms - last_stat_mastery_fx_ms_) >= 4000ULL) {
            if (ParamPatcher::instance().configure_stat_mastery_speffect(last_stat_mastery_)) {
                last_stat_mastery_fx_ms_ = now_ms;
                out_speffects.push_back({
                    player_ptr,
                    lc::core::director_speffect::kStatMasteryBuff,
                    player_ptr
                });
            }
        }
    } else {
        last_stat_mastery_ = {};
        hud_.stat_mastery = {};
    }

    if (cfg.gear_rework) {
        const auto rw = ParamPatcher::instance().query_weapon_tweak(snap.player.right_hand_weapon_id);
        const auto lw = ParamPatcher::instance().query_weapon_tweak(snap.player.left_hand_weapon_id);
        lc::core::ArmorWeightClass at[4]{};
        for (int i = 0; i < 4; ++i) {
            at[i] = ParamPatcher::instance().query_armor_class(snap.player.armor_ids[i]);
        }
        last_gear_scaling_ = lc::core::evaluate_gear_scaling(
            snap.player.attrs, snap.player.rings, rw, lw, at, director_.heat_pct(), at_full_hp);
        hud_.gear_scaling = last_gear_scaling_;
        if (last_gear_scaling_.has_any_bonus() && (now_ms - last_gear_scale_fx_ms_) >= 4000ULL) {
            if (ParamPatcher::instance().configure_gear_stat_scaling_speffect(last_gear_scaling_)) {
                last_gear_scale_fx_ms_ = now_ms;
                out_speffects.push_back({
                    player_ptr,
                    lc::core::director_speffect::kGearStatScalingBuff,
                    player_ptr
                });
            }
        }
    } else {
        last_gear_scaling_ = {};
        hud_.gear_scaling = {};
    }
    if (last_gear_scaling_.has_any_bonus() || last_stat_mastery_.has_any_bonus()) {
        const std::string mstr = snap.map_id.format();
        if (mstr != last_passive_log_map_ && snap.map_id.is_valid()) {
            last_passive_log_map_ = mstr;
            JsonlLogger::instance().log("INFO", "Director", "player_passive_speffects_active", {
                {"map_id", mstr},
                {"safe_zone", lc::core::is_safe_zone(snap)},
                {"stat_mastery_231", last_stat_mastery_.has_any_bonus()},
                {"gear_scaling_222", last_gear_scaling_.has_any_bonus()},
                {"max_hp_mult", last_gear_scaling_.max_hp_mult},
                {"max_stamina_mult", last_stat_mastery_.max_stamina_mult},
                {"equip_weight_mult", last_stat_mastery_.equip_weight_mult}
            });
        }
    }
}

void DirectorRuntime::handle_matured_detonations(
    const std::vector<lc::core::AshDetonation>& detonations,
    const lc::core::WorldStateSnapshot& snap) {
    const bool has_tears = std::find(
        snap.player.active_speffects.begin(),
        snap.player.active_speffects.end(),
        103520000) != snap.player.active_speffects.end();
    const float elem_cut = std::clamp(last_gear_scaling_.elem_cut_mult, 0.50f, 1.0f);

    for (const auto& det : detonations) {
        int32_t hostiles_hit = 0;
        int32_t friendly_damaged = 0; // Always strictly 0
        int32_t player_dmg = 0;

        const float pdist = snap.player.pos.distance_to(det.pos);
        const float pdy = std::fabs(snap.player.pos.y - det.pos.y);
        if (pdist <= det.radius && pdy <= 3.5f) {
            const int32_t scaled_blast = std::max(1, static_cast<int32_t>(std::lround(
                static_cast<double>(kUnstableAshBlastDamage) * static_cast<double>(elem_cut))));
            apply_blast_damage_safe(
                static_cast<uintptr_t>(snap.player.chr_ptr),
                snap.player.team_type,
                true,
                scaled_blast,
                player_dmg,
                has_tears ? 1 : 0);
        }

        for (const auto& a : snap.nearby_hostiles) {
            if (static_cast<uint64_t>(a.chr_ptr) == det.source_chr_ptr || a.hp <= 0) {
                continue;
            }
            if (a.pos.distance_to(det.pos) > det.radius) {
                continue;
            }
            if (!lc::core::is_hostile_team_type(a.team_type)) {
                continue;
            }
            int32_t dealt = 0;
            if (apply_blast_damage_safe(static_cast<uintptr_t>(a.chr_ptr), a.team_type, false, kUnstableAshBlastDamage, dealt) && dealt > 0) {
                ++hostiles_hit;
            }
        }

        char pbuf[32]{};
        std::snprintf(pbuf, sizeof(pbuf), "0x%llX", static_cast<unsigned long long>(det.source_chr_ptr));
        JsonlLogger::instance().log("INFO", "Director", "unstable_ash_detonation", {
            {"source_chr", pbuf},
            {"radius_m", det.radius},
            {"hostiles_hit", hostiles_hit},
            {"player_damage", player_dmg},
            {"friendly_damaged", friendly_damaged},
            {"pos_x", det.pos.x},
            {"pos_y", det.pos.y},
            {"pos_z", det.pos.z}
        });
    }
}

void DirectorRuntime::tick(
    const lc::core::WorldStateSnapshot& snap,
    const lc::core::Config& cfg,
    double dt_seconds,
    std::vector<SpEffectRequest>& out_speffects,
    BannerState& out_banner,
    bool& out_has_banner,
    bool active_boss_fight) {
    std::lock_guard<std::mutex> lock(mutex_);
    out_has_banner = false;

    const uint64_t now_ms = GetTickCount64();
    const bool nm = is_nightmare_cfg(cfg);
    const bool safe_zone = lc::core::is_safe_zone(snap);
    const std::string cur_map = snap.map_id.format();
    if (snap.is_loading || snap.is_bonfire_resting) {
        last_load_or_rest_ms_ = now_ms;
    }
    if (!prev_map_id_.empty() && cur_map != prev_map_id_ && snap.map_id.is_valid()) {
        director_.on_zone_changed();
        tracked_.clear();
        prev_fog_cutoff_ = false;
        last_load_or_rest_ms_ = now_ms;
    }
    if (snap.map_id.is_valid()) {
        prev_map_id_ = cur_map;
    }

    // Reset Heat on bonfire rest or player death
    if (snap.is_bonfire_resting && !prev_bonfire_resting_) {
        director_.on_bonfire_rest();
        JsonlLogger::instance().log("INFO", "Director", "heat_reset", {{"reason", "bonfire_rest"}});
    }
    prev_bonfire_resting_ = snap.is_bonfire_resting;

    if (prev_player_hp_ > 0 && snap.player.hp < prev_player_hp_) {
        director_.on_player_hit();
    }
    if (prev_player_hp_ > 0 && snap.player.hp <= 0) {
        director_.on_player_death();
        active_kill_buffs_.clear();
        JsonlLogger::instance().log("INFO", "Director", "heat_reset", {{"reason", "player_death"}});
    }
    prev_player_hp_ = snap.player.hp;

    // Keep silent player stat mastery (231) & gear/armor HP (222) refreshed even in Firelink / safe zones.
    refresh_player_passive_speffects(snap, cfg, now_ms, out_speffects);

    if (safe_zone || !cfg.ai_director) {
        const auto paused_out = director_.tick(0.0, true, false, cfg);
        hud_.paused = true;
        hud_.heat_pct = paused_out.heat_pct;
        hud_.heat_tier = paused_out.tier.tier;
        hud_.soul_multiplier = paused_out.tier.soul_multiplier;
        hud_.active_eclipse = paused_out.active_eclipse;
        hud_.eclipse_label = lc::core::localized_eclipse_name(paused_out.active_eclipse, cfg.language);
        hud_.eclipse_remaining_sec = static_cast<float>(paused_out.eclipse_remaining_sec);
        hud_.fog_cutoff_active = paused_out.fog_cutoff_active;
        hud_.chased_mob_count = paused_out.chased_mob_count;
        hud_.blood_bonded_count = paused_out.blood_bonded_count;
        hud_.max_blood_bond_stacks = paused_out.max_blood_bond_stacks;
        hud_.pending_detonations = paused_out.pending_detonations;
        hud_.next_detonation_sec = paused_out.next_detonation_remaining_sec;
        hud_.cursed_surge_remaining_sec = static_cast<float>(paused_out.cursed_surge_remaining_sec);
        hud_.cursed_surge_label = lc::core::localized_cursed_surge_name(cfg.language);
        return;
    }

    // Track enemy HP deltas, melee Blood Moon lifesteal, bypassed mobs, and deaths every frame
    std::unordered_set<uintptr_t> alive_ptrs;
    bool boss_near_fog = false;
    for (const auto& a : snap.nearby_hostiles) {
        if (!lc::core::is_hostile_team_type(a.team_type)) {
            continue;
        }
        const auto ptr = static_cast<uintptr_t>(a.chr_ptr);
        alive_ptrs.insert(ptr);

        // Engaged named boss detection + Boss Phase Surge (< 50% HP) - NEVER triggers on dormant kneeling bosses!
        const bool named_boss = lc::core::is_eligible_boss_victory_soul_bonus(a.model_id, a.character_id);
        if (named_boss && (active_boss_fight || (a.max_hp > 0 && a.hp < a.max_hp))) {
            boss_near_fog = true;
            if (a.max_hp > 0 && a.hp > 0 && a.hp * 2 <= a.max_hp &&
                director_.trigger_boss_phase_surge(false, cfg)) {
                if (ParamPatcher::instance().configure_eclipse_icon_speffect(
                        lc::core::EclipseType::BloodMoon, static_cast<float>(director_.eclipse_remaining_sec()))) {
                    out_speffects.push_back({
                        static_cast<uintptr_t>(snap.player.chr_ptr),
                        lc::core::eclipse_speffect_id(lc::core::EclipseType::BloodMoon),
                        static_cast<uintptr_t>(snap.player.chr_ptr)
                    });
                }
                out_banner = {"BOSS PHASE SURGE \xE2\x80\x94 The Director intensifies the duel", {}, GetTickCount64(), 4500ULL, BannerStyle::Standard};
                out_has_banner = true;
                AudioCues::instance().play(AudioCue::EclipsePulse, cfg);
                JsonlLogger::instance().log("INFO", "Director", "boss_phase_surge", {
                    {"character_id", a.character_id},
                    {"hp", a.hp},
                    {"max_hp", a.max_hp},
                    {"heat_pct", director_.heat_pct()}
                });
            }
        }

        auto& tr = tracked_[ptr];
        const bool is_new = (tr.max_hp == 0);
        if (!is_new && a.hp < tr.last_hp) {
            tr.took_damage = true;
            if (director_.active_eclipse() == lc::core::EclipseType::BloodMoon && a.distance <= 4.5f) {
                write_player_hp_heal(static_cast<uintptr_t>(snap.player.chr_ptr), kBloodMoonMeleeHealHp);
            }
            if (cfg.gear_rework && a.distance <= 4.5f && snap.player.max_hp > 0 &&
                snap.player.hp * 100 <= snap.player.max_hp * 30 &&
                lc::core::player_has_ring(snap.player.rings, lc::core::RingPatchKind::RedTearstone)) {
                const int32_t ls = (last_gear_scaling_.low_hp_lifesteal > 0)
                                       ? last_gear_scaling_.low_hp_lifesteal
                                       : kRedTearstoneLifestealHp;
                write_player_hp_heal(static_cast<uintptr_t>(snap.player.chr_ptr), ls);
            }
        }
        const int32_t unscaled_hp = lc::core::resolve_unscaled_mob_hp(
            a.max_hp,
            ParamPatcher::instance().query_npc_unscaled_hp(a.character_id),
            cfg.enemy_scaling,
            nm);
        tr.character_id = a.character_id;
        tr.team_type = a.team_type;
        tr.last_hp = a.hp;
        tr.max_hp = std::max(tr.max_hp, a.max_hp);
        tr.pos = a.pos;
        tr.is_elite = (unscaled_hp >= kEliteHpThreshold || named_boss);
        tr.is_named_boss = named_boss;
        if (a.distance < tr.min_dist_seen) {
            tr.min_dist_seen = a.distance;
        }

        // Apply Blood Bond fx expiration reset
        if (director_.blood_bond_stacks(static_cast<uint64_t>(ptr)) == 0) {
            tr.blood_bond_fx_stacks = 0;
        }

        // Apply elemental buff SpEffect to elites at Heat >= 50%
        if (director_.current_tier().elemental_elites && tr.is_elite && !tr.elemental_applied) {
            tr.elemental_applied = true;
            out_speffects.push_back({ptr, lc::core::director_speffect::kEliteElementalArc, static_cast<uintptr_t>(snap.player.chr_ptr)});
        }

        // Detect run-past bypassed mob (seen <= 8m, ran past > 14m without damaging it)
        if (!is_new && !tr.bypass_reported && !tr.took_damage && a.team_type != 7 &&
            tr.min_dist_seen <= 8.0f && a.distance >= 14.0f) {
            tr.bypass_reported = true;
            if (director_.on_mob_bypassed(static_cast<uint64_t>(ptr), a.team_type, false, cfg)) {
                char pbuf[32]{};
                std::snprintf(pbuf, sizeof(pbuf), "0x%llX", static_cast<unsigned long long>(ptr));
                JsonlLogger::instance().log("INFO", "Director", "mob_bypassed", {
                    {"chr_ptr", pbuf},
                    {"distance", a.distance},
                    {"heat_pct", director_.heat_pct()},
                    {"chased_count", director_.chased_mob_count()}
                });
            }
        }
    }

    // Check previously tracked actors for death (HP <= 0)
    for (auto it = tracked_.begin(); it != tracked_.end();) {
        if (alive_ptrs.find(it->first) != alive_ptrs.end()) {
            ++it;
            continue;
        }
        int32_t cur_hp = 0;
        int32_t cur_max = 0;
        if (read_enemy_hp(it->first, cur_hp, cur_max) && cur_hp <= 0) {
            handle_enemy_death(it->first, it->second, snap, cfg, out_speffects);
        }
        it = tracked_.erase(it);
    }

    // Fog-wall cutoff check (entering fog door anim OR living boss within 18m)
    const bool in_fog_cutoff = (snap.player.anim_id == kFogDoorAnimId) || boss_near_fog;
    if (in_fog_cutoff != prev_fog_cutoff_) {
        const size_t cleared = in_fog_cutoff ? director_.chased_mob_count() : 0;
        director_.on_boss_fog_cutoff(in_fog_cutoff);
        prev_fog_cutoff_ = in_fog_cutoff;
        JsonlLogger::instance().log("INFO", "Director", "fog_wall_cutoff", {
            {"active", in_fog_cutoff},
            {"reason", (snap.player.anim_id == kFogDoorAnimId) ? "fog_door_anim" : (boss_near_fog ? "boss_proximity" : "left_arena")},
            {"chased_cleared", cleared},
            {"map_id", cur_map}
        });
    }

    // Decay active build-aware kill buffs & apply Blue Tearstone emergency regen + Light Armor roll perk
    for (auto it = active_kill_buffs_.begin(); it != active_kill_buffs_.end();) {
        it->remaining_sec -= static_cast<float>(dt_seconds);
        if (it->remaining_sec <= 0.0f) it = active_kill_buffs_.erase(it);
        else ++it;
    }

    // Balanced Gear-, Upgrade- & Stat-Aware AI Director Compensation
    if (snap.in_world) {
        lc::core::PlayerPowerInput pi{};
        pi.map_area = snap.map_id.area;
        pi.map_block = snap.map_id.block;
        pi.soul_level = snap.player.attrs.soul_level;
        int32_t max_upg = 0;
        for (int s = 0; s < 3; ++s) {
            for (int32_t wid : {snap.player.left_weapons[s], snap.player.right_weapons[s]}) {
                if (wid > 0) {
                    const bool is_sp = ParamPatcher::instance().query_weapon_is_special_plus5(wid);
                    max_upg = std::max(max_upg, lc::core::normalize_weapon_upgrade_level(wid, is_sp));
                }
            }
        }
        pi.max_weapon_upgrade = max_upg;
        for (int i = 0; i < 4; ++i) {
            if (snap.player.armor_ids[i] > 0) ++pi.equipped_armor_count;
            const int32_t rid = snap.player.rings[i];
            if (rid > 0) {
                ++pi.equipped_ring_count;
                if (const auto* re = lc::core::lookup_reworked_ring(rid); re != nullptr) {
                    ++pi.reworked_ring_count;
                    const int32_t plus = (rid & 0x0FFFFFFF) - re->base_ring_id;
                    pi.max_ring_plus = std::max(pi.max_ring_plus, std::clamp(plus, 0, 3));
                }
            }
        }
        last_power_input_ = pi;
        // Split buff-aware compensation using permanent/equipped Living Curse power (excludes temp KillBuffs)
        const auto rw_p = ParamPatcher::instance().query_weapon_tweak(snap.player.right_hand_weapon_id);
        const auto lw_p = ParamPatcher::instance().query_weapon_tweak(snap.player.left_hand_weapon_id);
        lc::core::ArmorWeightClass at_p[4]{};
        for (int i = 0; i < 4; ++i) {
            at_p[i] = ParamPatcher::instance().query_armor_class(snap.player.armor_ids[i]);
        }
        const auto modded_pow = lc::core::estimate_player_modded_power(
            snap.player.attrs, snap.player.rings, rw_p, lw_p, at_p,
            cfg.stat_scaling_overhaul, cfg.gear_rework, snap.player.active_speffects);
        last_power_input_.player_modded_dps_mult = modded_pow.dps_mult;
        last_power_input_.player_modded_ehp_mult = modded_pow.ehp_mult;
        last_power_input_.player_modded_elem_ehp_mult = modded_pow.elem_ehp_mult;

        last_gear_comp_ = lc::core::evaluate_gear_compensation(last_power_input_);
        last_clear_count_ = snap.clear_count;
        director_.set_gear_heat_floor(last_gear_comp_.heat_floor_pct);
        last_mob_scale_ = lc::core::evaluate_ascended_difficulty(
            director_.heat_pct(), false, nm, last_gear_comp_, false, last_clear_count_);
        last_boss_scale_ = lc::core::evaluate_ascended_difficulty(
            director_.heat_pct(), true, nm, last_gear_comp_, director_.boss_phase_surge_active(), last_clear_count_);
        hud_.power_input = last_power_input_;
        hud_.gear_comp = last_gear_comp_;
        hud_.mob_scale = last_mob_scale_;
        hud_.boss_scale = last_boss_scale_;

        if (cfg.enemy_scaling && (now_ms - last_director_sp_update_ms_) >= 1500ULL) {
            last_director_sp_update_ms_ = now_ms;
            ParamPatcher::instance().configure_director_enemy_speffects(last_mob_scale_, last_boss_scale_);
            ParamPatcher::instance().configure_bloodsworn_rank_speffects(
                last_gear_comp_.dmg_mult, last_gear_comp_.elem_dmg_mult, director_.heat_pct());
        }
    }

    if (cfg.gear_rework && snap.player.max_hp > 0 && snap.player.hp > 0 &&
        snap.player.hp * 100 <= snap.player.max_hp * 30 &&
        lc::core::player_has_ring(snap.player.rings, lc::core::RingPatchKind::BlueTearstone) &&
        (now_ms - last_tearstone_regen_ms_) >= 1000ULL) {
        last_tearstone_regen_ms_ = now_ms;
        const int32_t regen = (last_gear_scaling_.low_hp_regen_per_sec > 0)
                                  ? std::min<int32_t>(last_gear_scaling_.low_hp_regen_per_sec, 8)
                                  : 8;
        write_player_hp_heal(static_cast<uintptr_t>(snap.player.chr_ptr), regen);
    }
    if (cfg.gear_rework && snap.player.is_iframes && (now_ms - last_light_perk_ms_) >= 8000ULL) {
        const auto chest = ParamPatcher::instance().query_armor_class(snap.player.armor_ids[1]);
        if (chest == lc::core::ArmorWeightClass::Light && ParamPatcher::instance().configure_light_armor_perk_speffect()) {
            last_light_perk_ms_ = now_ms;
            out_speffects.push_back({
                static_cast<uintptr_t>(snap.player.chr_ptr),
                lc::core::director_speffect::kLightArmorPerk,
                static_cast<uintptr_t>(snap.player.chr_ptr)
            });
        }
    }


    // Subtle procedural audio countdown ticks during 2.0s Volatile / Unstable Ash countdown
    if (director_.pending_detonation_count() > 0 && cfg.audio_cues) {
        const float rem = director_.next_detonation_remaining_sec();
        const uint64_t interval = (rem <= 0.65f) ? 280ULL : 550ULL;
        if ((now_ms - last_countdown_audio_ms_) >= interval) {
            last_countdown_audio_ms_ = now_ms;
            AudioCues::instance().play(rem <= 0.55f ? AudioCue::CountdownWarn : AudioCue::CountdownTick, cfg);
        }
    }

    // 2 Hz AI Director background tick
    tick_accum_sec_ += dt_seconds;
    if (tick_accum_sec_ >= 0.5) {
        const double step_dt = tick_accum_sec_;
        tick_accum_sec_ = 0.0;

        const auto out = director_.tick(step_dt, false, in_fog_cutoff, cfg);

        if (!out.matured_detonations.empty()) {
            handle_matured_detonations(out.matured_detonations, snap);
        }

        if (out.eclipse_started) {
            // Native DS3 status icon below stamina bar (rows 311/312/321) + lower-center DS3 banner
            if (ParamPatcher::instance().configure_eclipse_icon_speffect(
                    out.active_eclipse, static_cast<float>(out.eclipse_remaining_sec))) {
                out_speffects.push_back({
                    static_cast<uintptr_t>(snap.player.chr_ptr),
                    lc::core::eclipse_speffect_id(out.active_eclipse),
                    static_cast<uintptr_t>(snap.player.chr_ptr)
                });
            }
            out_banner = {
                lc::core::format_eclipse_banner(out.active_eclipse, cfg.language),
                {},
                GetTickCount64(),
                6500ULL,
                BannerStyle::BloodswornInvader
            };
            out_has_banner = true;
            AudioCues::instance().play(AudioCue::EclipsePulse, cfg);
            JsonlLogger::instance().log("INFO", "Director", "eclipse_started", {
                {"type", lc::core::to_string(out.active_eclipse)},
                {"heat_pct", out.heat_pct},
                {"duration_sec", out.eclipse_remaining_sec},
                {"auto", true}
            });
        } else if (out.eclipse_ended) {
            JsonlLogger::instance().log("INFO", "Director", "eclipse_ended", {
                {"cooldown_sec", out.eclipse_cooldown_sec}
            });
            if (out.cursed_surge_started && cfg.cursed_surge) {
                const bool left_cat = ParamPatcher::instance().query_weapon_catalyst(snap.player.left_hand_weapon_id) != lc::core::CatalystKind::None;
                const bool right_cat = ParamPatcher::instance().query_weapon_catalyst(snap.player.right_hand_weapon_id) != lc::core::CatalystKind::None;
                const bool has_shield = ParamPatcher::instance().query_is_shield(snap.player.left_hand_weapon_id) ||
                                        ParamPatcher::instance().query_is_shield(snap.player.right_hand_weapon_id);
                lc::core::PlayerBuildProfile build{};
                build.is_caster = left_cat || right_cat;
                build.uses_shield = has_shield;
                build.is_melee = !build.is_caster || (snap.player.right_hand_weapon_id > 0 && !right_cat);
                const uint64_t seed = GetTickCount64() ^ 0xE1C1195EULL;
                const auto rolled = lc::core::roll_bloodsworn_kill_buffs(1, build, seed);
                for (const auto& kb : rolled) {
                    ParamPatcher::instance().configure_player_kill_buff_speffect(kb);
                    out_speffects.push_back({
                        static_cast<uintptr_t>(snap.player.chr_ptr),
                        kb.sp_effect_id,
                        static_cast<uintptr_t>(snap.player.chr_ptr)
                    });
                    active_kill_buffs_.push_back(kb);
                }
                out_banner = {
                    "ECLIPSE SURVIVED",
                    lc::core::format_buff_gained_subtext(rolled),
                    GetTickCount64(),
                    5000ULL,
                    BannerStyle::BuffGained
                };
                out_has_banner = true;
                JsonlLogger::instance().log("INFO", "Director", "eclipse_survival_buff", {
                    {"buff_count", rolled.size()},
                    {"toast", out_banner.subtext}
                });
            }
        }

        hud_.paused = false;
        hud_.heat_pct = out.heat_pct;
        hud_.heat_tier = out.tier.tier;
        hud_.soul_multiplier = director_.effective_soul_multiplier();
        hud_.active_eclipse = out.active_eclipse;
        hud_.eclipse_label = lc::core::localized_eclipse_name(out.active_eclipse, cfg.language);
        hud_.eclipse_remaining_sec = static_cast<float>(out.eclipse_remaining_sec);
        hud_.fog_cutoff_active = out.fog_cutoff_active;
        hud_.chased_mob_count = out.chased_mob_count;
        hud_.blood_bonded_count = out.blood_bonded_count;
        hud_.max_blood_bond_stacks = out.max_blood_bond_stacks;
        hud_.pending_detonations = out.pending_detonations;
        hud_.next_detonation_sec = out.next_detonation_remaining_sec;
        hud_.cursed_surge_remaining_sec = static_cast<float>(out.cursed_surge_remaining_sec);
        hud_.cursed_surge_label = lc::core::localized_cursed_surge_name(cfg.language);
        hud_.boss_phase_surge_active = out.boss_phase_surge_active;
    }
}

void DirectorRuntime::on_nemesis_defeated() {
    std::lock_guard<std::mutex> lock(mutex_);
    const double before = director_.heat_pct();
    director_.on_nemesis_defeated();
    hud_.heat_pct = director_.heat_pct();
    hud_.heat_tier = director_.current_tier().tier;
    JsonlLogger::instance().log("INFO", "Director", "heat_drop_nemesis", {
        {"before", before},
        {"after", director_.heat_pct()}
    });
}

void DirectorRuntime::on_nemesis_defeated(
    const lc::core::WorldStateSnapshot& snap,
    const lc::core::Config& cfg,
    int32_t defeated_rank,
    const lc::core::CombatProfile& profile,
    BannerState& out_banner,
    bool& out_has_banner) {
    std::lock_guard<std::mutex> lock(mutex_);
    const double before = director_.heat_pct();
    const bool safe_zone = lc::core::is_safe_zone(snap);
    director_.on_nemesis_defeated(safe_zone, cfg);
    hud_.heat_pct = director_.heat_pct();
    hud_.heat_tier = director_.current_tier().tier;
    hud_.cursed_surge_remaining_sec = static_cast<float>(director_.cursed_surge_remaining_sec());
    hud_.cursed_surge_label = lc::core::localized_cursed_surge_name(cfg.language);

    if (!safe_zone && cfg.cursed_surge) {
        // Detect player build so non-casters NEVER roll caster-only buffs!
        const bool left_cat = ParamPatcher::instance().query_weapon_catalyst(snap.player.left_hand_weapon_id) != lc::core::CatalystKind::None;
        const bool right_cat = ParamPatcher::instance().query_weapon_catalyst(snap.player.right_hand_weapon_id) != lc::core::CatalystKind::None;
        const bool has_shield = ParamPatcher::instance().query_is_shield(snap.player.left_hand_weapon_id) ||
                                ParamPatcher::instance().query_is_shield(snap.player.right_hand_weapon_id);
        lc::core::PlayerBuildProfile build{};
        build.is_caster = left_cat || right_cat || profile.spell_spam >= 0.15;
        build.uses_shield = has_shield || profile.shield_turtle >= 0.20;
        build.is_melee = !build.is_caster || (snap.player.right_hand_weapon_id > 0 && !right_cat);

        const uint64_t seed = GetTickCount64() ^ (static_cast<uint64_t>(defeated_rank) * 2654435761ULL);
        const auto rolled = lc::core::roll_bloodsworn_kill_buffs(defeated_rank, build, seed);
        std::vector<std::string> names;
        for (const auto& kb : rolled) {
            ParamPatcher::instance().configure_player_kill_buff_speffect(kb);
            pending_speffects_.push_back({
                static_cast<uintptr_t>(snap.player.chr_ptr),
                kb.sp_effect_id,
                static_cast<uintptr_t>(snap.player.chr_ptr)
            });
            active_kill_buffs_.push_back(kb);
            names.push_back(lc::core::localized_kill_buff_name(kb.id));
        }

        // Distinct DS3 Ember-Restored-style ash-gold buff banner (active status stays on native icons below stamina bar)
        out_banner = {
            lc::core::format_bloodsworn_vanquished_title(defeated_rank),
            lc::core::format_buff_gained_subtext(rolled),
            GetTickCount64(),
            5000ULL,
            BannerStyle::BuffGained
        };
        out_has_banner = true;
        JsonlLogger::instance().log("INFO", "Director", "bloodsworn_kill_buffs", {
            {"rank", defeated_rank},
            {"is_caster", build.is_caster},
            {"uses_shield", build.uses_shield},
            {"buff_count", rolled.size()},
            {"toast", out_banner.subtext}
        });
    }
    JsonlLogger::instance().log("INFO", "Director", "heat_drop_nemesis", {
        {"before", before},
        {"after", director_.heat_pct()}
    });
}

bool DirectorRuntime::ipc_set_heat(double value, const lc::core::WorldStateSnapshot& snap) {
    std::lock_guard<std::mutex> lock(mutex_);
    const bool safe_zone = lc::core::is_safe_zone(snap);
    const bool ok = director_.set_heat(value, safe_zone);
    if (ok) {
        hud_.heat_pct = director_.heat_pct();
        hud_.heat_tier = director_.current_tier().tier;
        hud_.soul_multiplier = director_.effective_soul_multiplier();
    }
    JsonlLogger::instance().log(ok ? "INFO" : "WARN", "Director", "set_heat", {
        {"requested", value},
        {"heat_pct", director_.heat_pct()},
        {"tier", director_.current_tier().tier},
        {"blocked_safe_zone", safe_zone},
        {"ok", ok}
    });
    return ok;
}

bool DirectorRuntime::ipc_trigger_eclipse(
    const std::string& type_name,
    const lc::core::WorldStateSnapshot& snap,
    const lc::core::Config& cfg,
    BannerState& out_banner) {
    std::lock_guard<std::mutex> lock(mutex_);
    const bool safe_zone = lc::core::is_safe_zone(snap);
    const auto type = lc::core::eclipse_from_string(type_name);
    const bool ok = director_.trigger_eclipse(type, safe_zone, true);
    if (ok) {
        hud_.active_eclipse = type;
        hud_.eclipse_label = lc::core::localized_eclipse_name(type, cfg.language);
        hud_.eclipse_remaining_sec = static_cast<float>(director_.eclipse_remaining_sec());
        hud_.soul_multiplier = director_.effective_soul_multiplier();
        if (ParamPatcher::instance().configure_eclipse_icon_speffect(
                type, static_cast<float>(director_.eclipse_remaining_sec()))) {
            pending_speffects_.push_back({
                static_cast<uintptr_t>(snap.player.chr_ptr),
                lc::core::eclipse_speffect_id(type),
                static_cast<uintptr_t>(snap.player.chr_ptr)
            });
        }
        out_banner = {
            lc::core::format_eclipse_banner(type, cfg.language),
            {},
            GetTickCount64(),
            6500ULL,
            BannerStyle::BloodswornInvader
        };
        AudioCues::instance().play(AudioCue::EclipsePulse, cfg);
    }
    JsonlLogger::instance().log(ok ? "INFO" : "WARN", "Director", "eclipse_triggered", {
        {"type", lc::core::to_string(type)},
        {"duration_sec", director_.eclipse_remaining_sec()},
        {"blocked_safe_zone", safe_zone},
        {"ok", ok}
    });
    return ok;
}

bool DirectorRuntime::ipc_kill_nearest_hostile(const lc::core::WorldStateSnapshot& snap) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (lc::core::is_safe_zone(snap)) {
        return false;
    }
    for (const auto& a : snap.nearby_hostiles) {
        if (lc::core::is_hostile_team_type(a.team_type) && a.team_type != 7) {
            return kill_enemy_for_test(static_cast<uintptr_t>(a.chr_ptr));
        }
    }
    return false;
}

std::vector<int32_t> DirectorRuntime::drain_pending_souls(size_t max_count) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<int32_t> out;
    const size_t n = std::min(max_count, pending_souls_.size());
    if (n > 0) {
        out.assign(pending_souls_.begin(), pending_souls_.begin() + static_cast<ptrdiff_t>(n));
        pending_souls_.erase(pending_souls_.begin(), pending_souls_.begin() + static_cast<ptrdiff_t>(n));
    }
    return out;
}

std::vector<SpEffectRequest> DirectorRuntime::drain_pending_speffects(size_t max_count) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<SpEffectRequest> out;
    const size_t n = std::min(max_count, pending_speffects_.size());
    if (n > 0) {
        out.assign(pending_speffects_.begin(), pending_speffects_.begin() + static_cast<ptrdiff_t>(n));
        pending_speffects_.erase(pending_speffects_.begin(), pending_speffects_.begin() + static_cast<ptrdiff_t>(n));
    }
    return out;
}

void DirectorRuntime::register_volatile_death(uintptr_t chr_ptr, const lc::core::Vec3& pos) {
    std::lock_guard<std::mutex> lock(mutex_);
    director_.schedule_volatile_detonation(static_cast<uint64_t>(chr_ptr), pos);
}

float DirectorRuntime::global_speed_multiplier(const lc::core::Config& /*cfg*/) const {
    std::lock_guard<std::mutex> lock(mutex_);
    // Strictly returns Eclipse BloodMoon / Boss Phase Surge multiplier (1.12x or 1.0x), never Heat speed bonus.
    return director_.eclipse_surge_speed_multiplier();
}

float DirectorRuntime::action_speed_for(bool is_boss, bool is_recovery, const lc::core::Config& cfg) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto s = lc::core::evaluate_ascended_difficulty(
        director_.heat_pct(), is_boss, is_nightmare_cfg(cfg), last_gear_comp_,
        is_boss && director_.boss_phase_surge_active(), last_clear_count_);
    return is_recovery ? s.recovery_speed_mult : s.action_speed_mult;
}

float DirectorRuntime::blood_bond_speed_multiplier(uintptr_t chr_ptr) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return director_.blood_bond_speed_multiplier(static_cast<uint64_t>(chr_ptr));
}

std::vector<OverheadCountdownTag> DirectorRuntime::get_pending_countdowns() const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto& list = director_.pending_detonations();
    std::vector<OverheadCountdownTag> out;
    out.reserve(list.size());
    for (const auto& det : list) {
        const float rem = static_cast<float>(std::max(0.0, det.delay_sec - det.elapsed_sec));
        if (rem > 0.0f) {
            out.push_back({static_cast<uintptr_t>(det.source_chr_ptr), det.pos, 1.65f, rem});
        }
    }
    return out;
}

DirectorHudState DirectorRuntime::get_hud_state() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return hud_;
}

} // namespace lc::hook

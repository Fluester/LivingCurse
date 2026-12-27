#include "affix_runtime.hpp"
#include "game_reader.hpp"
#include "logger.hpp"
#include "param_patcher.hpp"
#include "tae_reader.hpp"

#include "lc/core/adaptation.hpp"
#include "lc/core/localization.hpp"

#include <algorithm>
#include <cstdio>
#include <unordered_set>
#include <windows.h>

namespace lc::hook {

namespace {

uint64_t make_actor_seed(const lc::core::MapId& map_id, const lc::core::ActorSnapshot& a) noexcept {
    uint64_t s = (static_cast<uint64_t>(map_id.area) << 40) |
                 (static_cast<uint64_t>(map_id.block) << 32) |
                 static_cast<uint64_t>(static_cast<uint32_t>(a.character_id));
    s ^= (static_cast<uint64_t>(a.handle) * 2654435761ULL);
    return s;
}

bool has_affix(const std::vector<lc::core::MobAffix>& list, lc::core::MobAffix a) noexcept {
    return std::find(list.begin(), list.end(), a) != list.end();
}

} // namespace

void AffixRuntime::reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    actors_.clear();
    logged_assigned_.clear();
    prev_player_hp_ = 0;
    prev_player_stamina_ = 0;
    telemetry_ = {};
}

void AffixRuntime::tick(
    const lc::core::WorldStateSnapshot& snap,
    const lc::core::Config& cfg,
    const std::unordered_map<uintptr_t, int32_t>& nemesis_ranks,
    const std::unordered_map<uintptr_t, std::vector<lc::core::MobAffix>>& nemesis_affixes,
    std::vector<SpEffectRequest>& out_speffects,
    std::vector<std::pair<uintptr_t, lc::core::Vec3>>& out_volatile_deaths) {
    std::lock_guard<std::mutex> lock(mutex_);
    out_volatile_deaths.clear();

    if (lc::core::is_safe_zone(snap) || !cfg.affixes) {
        telemetry_ = {};
        prev_player_hp_ = snap.player.hp;
        prev_player_stamina_ = snap.player.stamina;
        return;
    }

    const bool nightmare = lc::core::is_nightmare_preset(cfg);
    const int32_t player_dmg_taken = (prev_player_hp_ > 0 && snap.player.hp < prev_player_hp_)
                                         ? (prev_player_hp_ - snap.player.hp)
                                         : 0;
    const int32_t player_stamina_lost = (prev_player_stamina_ > 0 && snap.player.stamina < prev_player_stamina_)
                                            ? (prev_player_stamina_ - snap.player.stamina)
                                            : 0;
    prev_player_hp_ = snap.player.hp;
    prev_player_stamina_ = snap.player.stamina;

    std::unordered_set<uintptr_t> alive_ptrs;
    size_t affixed_count = 0;
    std::string target_label;
    const uint64_t now_ms = GetTickCount64();

    for (const auto& a : snap.nearby_hostiles) {
        if (!lc::core::is_hostile_team_type(a.team_type) || a.hp <= 0) {
            continue;
        }
        const auto ptr = static_cast<uintptr_t>(a.chr_ptr);
        alive_ptrs.insert(ptr);

        const auto nem_it = nemesis_ranks.find(ptr);
        const bool is_nemesis = (nem_it != nemesis_ranks.end());
        const int32_t nem_rank = is_nemesis ? nem_it->second : 0;
        const bool is_boss = lc::core::is_named_boss(a.model_id, a.character_id);
        const int32_t unscaled_hp = lc::core::resolve_unscaled_mob_hp(
            a.max_hp,
            ParamPatcher::instance().query_npc_unscaled_hp(a.character_id),
            cfg.enemy_scaling,
            nightmare);
        const bool is_elite = !is_boss && lc::core::is_elite_max_hp(unscaled_hp);
        const bool is_regular = !is_boss && !is_elite && lc::core::is_regular_mob_affix_eligible(unscaled_hp);

        auto& tr = actors_[ptr];
        const bool newly_assigned = (tr.seed == 0) || (is_nemesis && !tr.is_nemesis);
        const auto stored_it = nemesis_affixes.find(ptr);
        if (newly_assigned) {
            tr.seed = make_actor_seed(snap.map_id, a);
            tr.is_nemesis = is_nemesis;
            tr.is_boss = is_boss;
            tr.nemesis_rank = nem_rank;
            tr.max_hp = a.max_hp;
            if (is_nemesis && stored_it != nemesis_affixes.end() && !stored_it->second.empty()) {
                tr.affixes = stored_it->second;
            } else {
                tr.affixes = lc::core::assign_affixes(
                    tr.seed, is_elite, is_nemesis, nem_rank, nightmare, is_boss, is_regular);
            }
            tr.base_fx_applied = false;
            if (!tr.affixes.empty() && logged_assigned_.insert(ptr).second) {
                char pbuf[32]{};
                std::snprintf(pbuf, sizeof(pbuf), "0x%llX", static_cast<unsigned long long>(ptr));
                JsonlLogger::instance().log("INFO", "Affix", "affix_assigned", {
                    {"chr_ptr", pbuf},
                    {"character_id", a.character_id},
                    {"is_nemesis", is_nemesis},
                    {"is_boss", is_boss},
                    {"affixes", lc::core::format_affix_list(tr.affixes, cfg.language)}
                });
            }
        } else if (is_nemesis && stored_it != nemesis_affixes.end() &&
                   stored_it->second.size() > tr.affixes.size()) {
            // Sync absorbed affixes after Bloodsworn devoured another Bloodsworn
            tr.affixes = stored_it->second;
            tr.base_fx_applied = false;
        }

        tr.last_pos = a.pos;
        tr.max_hp = std::max(tr.max_hp, a.max_hp);
        if (tr.affixes.empty()) {
            continue;
        }
        ++affixed_count;

        if (!tr.base_fx_applied) {
            tr.base_fx_applied = true;
            tr.last_ironclad_fx_ms = now_ms;
            for (int32_t sid : lc::core::affix_base_speffects(tr.affixes, tr.seed)) {
                out_speffects.push_back({ptr, sid, static_cast<uintptr_t>(snap.player.chr_ptr)});
            }
        } else if (has_affix(tr.affixes, lc::core::MobAffix::Ironclad) &&
                   (now_ms - tr.last_ironclad_fx_ms) >= 50000ULL) {
            tr.last_ironclad_fx_ms = now_ms;
            out_speffects.push_back({ptr, lc::core::affix_speffect::kIronclad, static_cast<uintptr_t>(snap.player.chr_ptr)});
        }

        const bool in_attack = read_enemy_tae_window(a).in_attack;
        if (in_attack) {
            tr.last_attack_ms = now_ms;
        }

        const bool attributed_hit = (player_dmg_taken > 0) &&
                                    lc::core::can_vampiric_heal(in_attack, now_ms, tr.last_attack_ms, a.distance);

        // Vampiric (belt-and-suspenders: strictly Elites & Bloodsworns, never regular trash mobs)
        if (attributed_hit && (tr.is_nemesis || is_elite) && has_affix(tr.affixes, lc::core::MobAffix::Vampiric)) {
            const int32_t heal = lc::core::vampiric_heal_amount(player_dmg_taken);
            if (heal > 0) {
                write_enemy_hp_only(ptr, std::min(tr.max_hp, a.hp + heal));
            }
        }

        // Bloodletter / Frostbound / Siphoning hit triggers (debounced 500ms)
        if (attributed_hit && (now_ms - tr.last_status_hit_ms) >= 500ULL) {
            bool fired = false;
            const auto player_ptr = static_cast<uintptr_t>(snap.player.chr_ptr);
            if (has_affix(tr.affixes, lc::core::MobAffix::Bloodletter)) {
                int32_t g_cur = 0, g_max = 0;
                read_player_status_gauge(player_ptr, false, g_cur, g_max);
                out_speffects.push_back({
                    player_ptr,
                    lc::core::affix_speffect::kBloodletterHit,
                    ptr
                });
                JsonlLogger::instance().log("INFO", "Affix", "affix_status_applied", {
                    {"affix", "bloodletter"},
                    {"sp_effect_id", lc::core::affix_speffect::kBloodletterHit},
                    {"cur", g_cur},
                    {"max", g_max}
                });
                fired = true;
            }
            if (has_affix(tr.affixes, lc::core::MobAffix::Frostbound)) {
                int32_t g_cur = 0, g_max = 0;
                read_player_status_gauge(player_ptr, true, g_cur, g_max);
                out_speffects.push_back({
                    player_ptr,
                    lc::core::affix_speffect::kFrostboundHit,
                    ptr
                });
                JsonlLogger::instance().log("INFO", "Affix", "affix_status_applied", {
                    {"affix", "frostbound"},
                    {"sp_effect_id", lc::core::affix_speffect::kFrostboundHit},
                    {"cur", g_cur},
                    {"max", g_max}
                });
                fired = true;
            }
            if (has_affix(tr.affixes, lc::core::MobAffix::Siphoning)) {
                write_player_fp_drain(player_ptr, lc::core::kSiphoningFpDrain);
                out_speffects.push_back({
                    player_ptr,
                    lc::core::affix_speffect::kSiphoningDebuff,
                    ptr
                });
                fired = true;
            }
            if (fired) {
                tr.last_status_hit_ms = now_ms;
            }
        }

        // Enraged
        if (has_affix(tr.affixes, lc::core::MobAffix::Enraged)) {
            const bool active = lc::core::is_enraged_active(a.hp, tr.max_hp);
            tr.enraged_active = active;
            if (active && !tr.enraged_fx_applied) {
                tr.enraged_fx_applied = true;
                for (int32_t sid : lc::core::affix_enraged_speffects()) {
                    out_speffects.push_back({ptr, sid, static_cast<uintptr_t>(snap.player.chr_ptr)});
                }
            }
        }

        // Guard-Breaker (0.65s per-enemy cooldown)
        if (snap.player.is_guarding && player_stamina_lost > 0 && a.distance <= 4.5f &&
            has_affix(tr.affixes, lc::core::MobAffix::GuardBreaker) &&
            lc::core::can_trigger_guard_breaker(now_ms, tr.last_guard_break_ms)) {
            tr.last_guard_break_ms = now_ms;
            write_player_stamina_drain(static_cast<uintptr_t>(snap.player.chr_ptr), 18);
        }

        const std::string formatted = lc::core::format_affix_list(tr.affixes, cfg.language);
        if (snap.nearest_hostile.has_value() && static_cast<uintptr_t>(snap.nearest_hostile->chr_ptr) == ptr) {
            target_label = formatted;
        }
    }

    // Detect deaths of Volatile-affixed non-boss enemies
    for (auto it = actors_.begin(); it != actors_.end();) {
        if (alive_ptrs.find(it->first) != alive_ptrs.end()) {
            ++it;
            continue;
        }
        int32_t cur_hp = 0;
        int32_t cur_max = 0;
        if (!it->second.is_boss &&
            has_affix(it->second.affixes, lc::core::MobAffix::Volatile) &&
            read_enemy_hp(it->first, cur_hp, cur_max) && cur_hp <= 0) {
            out_volatile_deaths.emplace_back(it->first, it->second.last_pos);
        }
        logged_assigned_.erase(it->first);
        it = actors_.erase(it);
    }

    telemetry_.affixed_active_count = affixed_count;
    telemetry_.target_affix_label = std::move(target_label);
}

std::vector<ActiveAffixInfo> AffixRuntime::get_active_affixed() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<ActiveAffixInfo> out;
    out.reserve(actors_.size());
    for (const auto& [ptr, tr] : actors_) {
        if (!tr.affixes.empty()) {
            out.push_back({ptr, tr.affixes});
        }
    }
    return out;
}

std::vector<lc::core::MobAffix> AffixRuntime::affixes_for(uintptr_t chr_ptr) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = actors_.find(chr_ptr);
    return (it == actors_.end()) ? std::vector<lc::core::MobAffix>{} : it->second.affixes;
}

std::string AffixRuntime::format_affixes_for(uintptr_t chr_ptr, const std::string& lang) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = actors_.find(chr_ptr);
    if (it == actors_.end() || it->second.affixes.empty()) {
        return {};
    }
    return lc::core::format_affix_list(it->second.affixes, lang);
}

std::string AffixRuntime::boss_affixes_label_for(uintptr_t boss_chr, const std::string& lang) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = actors_.find(boss_chr);
    if (it == actors_.end() || !it->second.is_boss || it->second.affixes.empty()) {
        return {};
    }
    return lc::core::format_affix_list(it->second.affixes, lang);
}

float AffixRuntime::speed_multiplier_for(uintptr_t chr_ptr) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = actors_.find(chr_ptr);
    if (it != actors_.end() && !it->second.affixes.empty()) {
        return lc::core::affix_speed_multiplier(it->second.affixes, it->second.enraged_active);
    }
    return 1.0f;
}

AffixTelemetry AffixRuntime::get_telemetry() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return telemetry_;
}

} // namespace lc::hook

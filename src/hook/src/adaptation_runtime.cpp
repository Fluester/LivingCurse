#include "adaptation_runtime.hpp"
#include "game_reader.hpp"
#include "logger.hpp"
#include "param_patcher.hpp"
#include "tae_reader.hpp"

#include "lc/core/localization.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <windows.h>

namespace lc::hook {

namespace {

int64_t now_unix_sec() noexcept {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

bool is_timed_speffect(int32_t id) noexcept {
    return id == lc::core::speffect::kRedBugPellet ||
           id == lc::core::speffect::kYellowBugPellet ||
           id == lc::core::speffect::kBlueBugPellet ||
           id == lc::core::speffect::kBlackBugPellet ||
           id == lc::core::speffect::kSiegbrauFrost ||
           id == lc::core::speffect::kEnemyPhysResistMax ||
           id == lc::core::speffect::kEnemyAdaptedFire ||
           id == lc::core::speffect::kEnemyAdaptedMagic ||
           id == lc::core::speffect::kEnemyAdaptedLightning ||
           id == lc::core::speffect::kEnemyAdaptedDark ||
           id == lc::core::speffect::kEnemyAdaptedAntiRanged ||
           id == lc::core::speffect::kEnemyDifficultyDamage ||
           id == lc::core::speffect::kBossDifficultyDamage ||
           id == lc::core::nemesis_speffect::kRankBuff1 ||
           id == lc::core::nemesis_speffect::kRankBuff2 ||
           id == lc::core::nemesis_speffect::kRankBuff3 ||
           id == lc::core::nemesis_speffect::kRankBuff4 ||
           id == lc::core::nemesis_speffect::kRankBuff5;
}

bool str_contains_ci(const std::string& hay, const char* needle) noexcept {
    const size_t nlen = std::strlen(needle);
    if (nlen == 0 || hay.size() < nlen) {
        return false;
    }
    for (size_t i = 0; i + nlen <= hay.size(); ++i) {
        bool ok = true;
        for (size_t j = 0; j < nlen; ++j) {
            char a = hay[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
            if (a != b) {
                ok = false;
                break;
            }
        }
        if (ok) {
            return true;
        }
    }
    return false;
}

std::string tags_signature(const std::vector<lc::core::AdaptationTag>& tags) {
    std::string sig;
    for (const auto t : tags) {
        sig += std::to_string(static_cast<int>(t)) + ",";
    }
    return sig;
}

float wrap_angle(float a) noexcept {
    constexpr float kPi = 3.14159265f;
    while (a > kPi) a -= 2.0f * kPi;
    while (a < -kPi) a += 2.0f * kPi;
    return a;
}

} // namespace

void AdaptationRuntime::init(const std::filesystem::path& db_path, const lc::core::Config& cfg) {
    std::lock_guard<std::mutex> lock(mutex_);
    profiler_.set_tuning(cfg.adaptation_speed, cfg.decay_rate);

    std::string err;
    if (!db_.open(db_path, err)) {
        JsonlLogger::instance().log("ERROR", "Core", "db_open_failed", {
            {"path", db_path.string()},
            {"error", err}
        });
        return;
    }

    const auto global = db_.load_global_profile(err);
    if (!err.empty()) {
        JsonlLogger::instance().log("WARN", "Core", "db_load_global_warn", {{"error", err}});
    } else {
        profiler_.load_global(global);
    }

    const auto bosses = db_.load_all_boss_profiles(err);
    if (!err.empty()) {
        JsonlLogger::instance().log("WARN", "Core", "db_load_bosses_warn", {{"error", err}});
    } else {
        profiler_.load_bosses(bosses);
    }

    telemetry_.global = profiler_.global_profile();
    last_db_save_ms_ = GetTickCount64();

    JsonlLogger::instance().log("INFO", "Core", "db_loaded", {
        {"path", db_path.string()},
        {"boss_count", bosses.size()},
        {"global_profile", lc::core::profile_to_json(profiler_.global_profile())}
    });
}

void AdaptationRuntime::switch_database(const std::filesystem::path& db_path, const lc::core::Config& cfg) {
    std::lock_guard<std::mutex> lock(mutex_);
    save_if_dirty(true);
    db_.close();
    profiler_.clear_all();
    enemies_.clear();
    pending_speffects_.clear();
    announced_boss_sigs_.clear();
    boss_tracks_.clear();
    sticky_boss_id_ = 0;
    banner_queue_.clear();
    estus_punish_until_ms_ = 0;
    cast_throw_punish_until_ms_ = 0;
    profiler_.set_tuning(cfg.adaptation_speed, cfg.decay_rate);

    std::string err;
    if (!db_.open(db_path, err)) {
        JsonlLogger::instance().log("ERROR", "Core", "db_open_failed", {
            {"path", db_path.string()},
            {"error", err}
        });
        return;
    }
    const auto global = db_.load_global_profile(err);
    if (err.empty()) {
        profiler_.load_global(global);
    }
    const auto bosses = db_.load_all_boss_profiles(err);
    if (err.empty()) {
        profiler_.load_bosses(bosses);
    }
    telemetry_.global = profiler_.global_profile();
    telemetry_.active_boss_id = 0;
    last_db_save_ms_ = GetTickCount64();
    JsonlLogger::instance().log("INFO", "Core", "character_db_switched", {
        {"path", db_path.string()},
        {"boss_count", bosses.size()}
    });
}

bool AdaptationRuntime::has_active_boss_fight() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return telemetry_.active_boss_id > 0;
}

bool AdaptationRuntime::is_estus_anim(const lc::core::PlayerSnapshot& p) const noexcept {
    // Strictly match Estus / Ashen Estus drinking animations (exclude resins, blossoms, firebombs, generic UseItem)
    if (str_contains_ci(p.anim_name, "Estus") || str_contains_ci(p.anim_name, "Drink")) {
        return true;
    }
    return (p.anim_id >= 50110 && p.anim_id <= 50125) ||
           (p.anim_id >= 40000 && p.anim_id <= 40020);
}

bool AdaptationRuntime::is_spell_cast_anim(const lc::core::PlayerSnapshot& p) const noexcept {
    if (is_estus_anim(p) || p.anim_name.empty()) {
        return false;
    }
    return str_contains_ci(p.anim_name, "Magic") ||
           str_contains_ci(p.anim_name, "Spell") ||
           str_contains_ci(p.anim_name, "Cast") ||
           str_contains_ci(p.anim_name, "Pyro") ||
           str_contains_ci(p.anim_name, "Miracle") ||
           str_contains_ci(p.anim_name, "Flame") ||
           str_contains_ci(p.anim_name, "Sorcery") ||
           str_contains_ci(p.anim_name, "Talisman") ||
           str_contains_ci(p.anim_name, "Chime") ||
           str_contains_ci(p.anim_name, "Staff");
}

bool AdaptationRuntime::is_throw_or_item_anim(const lc::core::PlayerSnapshot& p) const noexcept {
    if (is_estus_anim(p) || p.anim_name.empty()) {
        return false;
    }
    return str_contains_ci(p.anim_name, "Throw") ||
           str_contains_ci(p.anim_name, "Bomb") ||
           str_contains_ci(p.anim_name, "Knife") ||
           str_contains_ci(p.anim_name, "UseItem") ||
           str_contains_ci(p.anim_name, "Item") ||
           str_contains_ci(p.anim_name, "Toss");
}

namespace {

lc::core::DamageType detect_active_buff_element(const std::vector<int32_t>& active_fx) noexcept {
    // Verified vanilla weapon-buff SpEffects from refs/Paramdex/DS3
    for (int32_t id : active_fx) {
        if (id == 102435000 || id == 102400000 || id == 3300 || id == 3310) return lc::core::DamageType::Fire;
        if (id == 103560000 || id == 3320 || id == 3330) return lc::core::DamageType::Lightning;
        if (id == 103550000 || id == 3350) return lc::core::DamageType::Dark;
        if (id == 101300000 || id == 101310000 || id == 101320000 || id == 3340) return lc::core::DamageType::Magic;
    }
    return lc::core::DamageType::Physical;
}

} // namespace

void AdaptationRuntime::queue_speffect(
    uintptr_t target_chr,
    int32_t id,
    uintptr_t source_chr,
    TrackedEnemy& te,
    uint64_t now_ms,
    const std::string& model_id) {
    if (id <= 0 || target_chr == 0) {
        return;
    }
    const auto it = te.applied_speffects_ms.find(id);
    if (it != te.applied_speffects_ms.end()) {
        if (!is_timed_speffect(id)) {
            return;
        }
        const uint64_t refresh_ms = (id == lc::core::speffect::kEnemyDifficultyDamage ||
                                     id == lc::core::speffect::kBossDifficultyDamage)
                                        ? 15000ULL
                                        : 50000ULL;
        if ((now_ms - it->second) < refresh_ms) {
            return;
        }
    }

    te.applied_speffects_ms[id] = now_ms;
    pending_speffects_.push_back({target_chr, id, source_chr});

    char ptr_buf[32]{};
    std::snprintf(ptr_buf, sizeof(ptr_buf), "0x%llX", static_cast<unsigned long long>(target_chr));
    JsonlLogger::instance().log("INFO", "Core", "speffect_applied", {
        {"chr_ptr", ptr_buf},
        {"model_id", model_id},
        {"sp_effect_id", id}
    });
}

void AdaptationRuntime::save_if_dirty(bool force) {
    if (!db_.is_open() || !profiler_.is_dirty()) {
        return;
    }
    const uint64_t now_ms = GetTickCount64();
    if (!force && (now_ms - last_db_save_ms_) < 5000ULL) {
        return;
    }

    std::string err;
    const bool ok_g = db_.save_global_profile(profiler_.global_profile(), err);
    bool ok_b = true;
    for (const auto& [id, bp] : profiler_.boss_profiles()) {
        std::string berr;
        if (!db_.save_boss_profile(bp, berr)) {
            ok_b = false;
            err = berr;
        }
    }

    if (ok_g && ok_b) {
        profiler_.mark_clean();
        last_db_save_ms_ = now_ms;
        JsonlLogger::instance().log("INFO", "Core", "db_saved", {
            {"boss_count", profiler_.boss_profiles().size()},
            {"global_panic_roll", profiler_.global_profile().panic_roll},
            {"global_dmg_fire", profiler_.global_profile().dmg_fire}
        });
    } else {
        JsonlLogger::instance().log("WARN", "Core", "db_save_failed", {{"error", err}});
    }
}

void AdaptationRuntime::tick(
    const lc::core::WorldStateSnapshot& snap,
    const ResolvedAddresses& addrs,
    const lc::core::Config& cfg,
    double dt_seconds,
    float director_speed_multiplier,
    const std::function<float(uintptr_t)>& per_actor_speed_mult,
    const std::function<bool(uintptr_t)>& has_hunter_trait,
    const std::function<std::string(uintptr_t)>& boss_affixes_label,
    const std::function<float(bool, bool)>& ascended_speed_fn,
    const std::function<bool(uintptr_t)>& is_bloodsworn_fn) {
    std::lock_guard<std::mutex> lock(mutex_);
    last_addrs_ = addrs;
    profiler_.set_tuning(cfg.adaptation_speed, cfg.decay_rate);

    const uint64_t now_ms = GetTickCount64();
    const int64_t unix_now = now_unix_sec();
    const bool safe_zone = lc::core::is_safe_zone(snap);

    if (safe_zone || !cfg.adaptive_ai_level_a) {
        // Hard pause in safe zones: restore any modulated enemy speed, clear queued SpEffects, flush dirty DB.
        if (!was_safe_zone_) {
            for (const auto& [ptr, te] : enemies_) {
                if (std::fabs(te.last_speed - 1.0f) > 0.02f) {
                    write_enemy_anim_speed(ptr, 1.0f);
                }
            }
            enemies_.clear();
            pending_speffects_.clear();
            announced_boss_sigs_.clear();
            boss_tracks_.clear();
            sticky_boss_id_ = 0;
            save_if_dirty(true);
            was_safe_zone_ = true;
        }
        telemetry_.global = profiler_.global_profile();
        telemetry_.active_boss_id = 0;
        telemetry_.active_tae_phase = "Idle";
        telemetry_.active_anim_speed = 1.0f;
        telemetry_.estus_punish_active = false;
        telemetry_.cast_throw_punish_active = false;
        telemetry_.in_combat = false;
        double dom_share = 0.0;
        telemetry_.dominant_dmg = lc::core::to_string(profiler_.global_profile().dominant_damage_type(dom_share));
        telemetry_.dominant_dmg_share = dom_share;
        return;
    }

    was_safe_zone_ = false;

    // Identify nearest ENGAGED real named boss within 35m (sticky across 12s multi-phase transitions).
    // Strictly excludes Ravenous Crystal Lizard, generic high-HP mobs, and dormant/kneeling bosses!
    int32_t active_boss_id = 0;
    const lc::core::ActorSnapshot* active_boss = nullptr;
    if (snap.player.hp <= 0) {
        boss_tracks_.clear();
        sticky_boss_id_ = 0;
    }
    std::unordered_set<uintptr_t> seen_boss_ptrs;
    for (const auto& actor : snap.nearby_hostiles) {
        if (!lc::core::is_named_boss(actor.model_id, actor.character_id) || actor.distance > 35.0f) {
            continue;
        }
        const auto ptr = static_cast<uintptr_t>(actor.chr_ptr);
        seen_boss_ptrs.insert(ptr);
        auto& bt = boss_tracks_[ptr];
        if (!bt.initialized) {
            bt.initialized = true;
            bt.initial_pos = actor.pos;
            bt.initial_anim_id = actor.anim_id;
            bt.engaged = false;
        }
        if (!bt.engaged) {
            const lc::core::BossActivityInput bi{
                true,
                actor.hp,
                actor.max_hp,
                actor.distance,
                actor.pos.distance_to(bt.initial_pos),
                read_enemy_tae_window(actor).in_attack,
                (bt.initial_anim_id != -1 && actor.anim_id != -1 && actor.anim_id != bt.initial_anim_id),
                safe_zone
            };
            if (lc::core::is_boss_fight_active(bi)) {
                bt.engaged = true;
            }
        }
        if (bt.engaged && active_boss == nullptr) {
            active_boss_id = actor.character_id / 100;
            if (active_boss_id <= 0) {
                active_boss_id = 2240;
            }
            active_boss = &actor;
            sticky_boss_id_ = active_boss_id;
            last_boss_seen_ms_ = now_ms;
        }
    }
    for (auto it = boss_tracks_.begin(); it != boss_tracks_.end();) {
        if (seen_boss_ptrs.find(it->first) == seen_boss_ptrs.end()) {
            it = boss_tracks_.erase(it);
        } else {
            ++it;
        }
    }
    if (active_boss_id == 0 && sticky_boss_id_ != 0 &&
        snap.player.hp > 0 && (now_ms - last_boss_seen_ms_) <= 12000ULL) {
        active_boss_id = sticky_boss_id_;
    } else if (active_boss_id == 0) {
        sticky_boss_id_ = 0;
    }

    // Track player damage taken & true combat state (no AFK decay next to idle wall-occluded mobs)
    if (last_player_hp_ > 0 && snap.player.hp < last_player_hp_) {
        last_damage_taken_ms_ = now_ms;
        last_combat_ms_ = now_ms;
    }
    const int32_t stamina_lost = (last_player_stamina_ > 0 && snap.player.stamina < last_player_stamina_)
                                     ? (last_player_stamina_ - snap.player.stamina)
                                     : 0;
    last_player_hp_ = snap.player.hp;
    last_player_stamina_ = snap.player.stamina;

    uint32_t observed_mask = 0;
    bool enemy_attacking_close = false;
    for (const auto& a : snap.nearby_hostiles) {
        if (a.distance <= 10.0f && read_enemy_tae_window(a).in_attack) {
            enemy_attacking_close = true;
            last_combat_ms_ = now_ms;
            break;
        }
    }
    const bool enemy_close = snap.nearest_hostile.has_value() && snap.nearest_hostile->distance <= 12.0f;
    const bool in_combat = ((now_ms - last_damage_taken_ms_) <= 8000ULL) ||
                           ((now_ms - last_damage_dealt_ms_) <= 8000ULL) ||
                           enemy_attacking_close;

    // Organic ShieldTurtle profiling (holding guard within 4.5m or losing stamina while blocking)
    if (snap.player.is_guarding && snap.nearest_hostile.has_value() && snap.nearest_hostile->distance <= 4.5f) {
        guard_accum_sec_ += dt_seconds;
        if (guard_accum_sec_ >= 0.75 || stamina_lost > 0) {
            guard_accum_sec_ = 0.0;
            profiler_.record_style_event(lc::core::CombatMetric::ShieldTurtle, 1.0, active_boss_id, unix_now);
            observed_mask |= lc::core::metric_bit(lc::core::CombatMetric::ShieldTurtle);
            last_combat_ms_ = now_ms;
        }
    } else {
        guard_accum_sec_ = 0.0;
    }

    // Real combat event detection
    const bool new_parry = snap.player.is_parry && !last_player_parry_;
    if (new_parry && enemy_close) {
        profiler_.record_style_event(lc::core::CombatMetric::ParrySpam, 1.0, active_boss_id, unix_now);
        observed_mask |= lc::core::metric_bit(lc::core::CombatMetric::ParrySpam);
    }

    const lc::core::ActorSnapshot* priority_target = lc::core::select_priority_target(snap);
    const bool new_roll = snap.player.is_iframes && !last_player_iframes_;
    if (new_roll && priority_target != nullptr && priority_target->distance <= 8.0f) {
        pending_roll_dir_ = true;
        roll_start_ms_ = now_ms;
        roll_start_pos_ = snap.player.pos;
        roll_target_pos_ = priority_target->pos;
        const TaeAttackWindow tae = read_enemy_tae_window(*priority_target);
        if (tae.in_attack && tae.phase == lc::core::EnemyAnimPhase::Windup && tae.anim_time <= 0.25f) {
            profiler_.record_style_event(lc::core::CombatMetric::PanicRoll, 1.0, active_boss_id, unix_now);
            observed_mask |= lc::core::metric_bit(lc::core::CombatMetric::PanicRoll);
        }
    }

    // Organic Roll Direction profiling via dot/cross product 150ms into dodge
    if (pending_roll_dir_ && (now_ms - roll_start_ms_) >= 150ULL) {
        pending_roll_dir_ = false;
        const float dx = snap.player.pos.x - roll_start_pos_.x;
        const float dz = snap.player.pos.z - roll_start_pos_.z;
        const float dlen = std::sqrt(dx * dx + dz * dz);
        const float tx = roll_target_pos_.x - roll_start_pos_.x;
        const float tz = roll_target_pos_.z - roll_start_pos_.z;
        const float tlen = std::sqrt(tx * tx + tz * tz);
        if (dlen > 0.2f && tlen > 0.2f) {
            const float ndx = dx / dlen;
            const float ndz = dz / dlen;
            const float ntx = tx / tlen;
            const float ntz = tz / tlen;
            const float dot = ndx * ntx + ndz * ntz;
            const float cross_y = ntx * ndz - ntz * ndx;
            const bool is_back = (dot < -0.35f);
            const bool is_right = (!is_back && cross_y > 0.0f);
            const bool is_left = (!is_back && cross_y <= 0.0f);
            profiler_.record_roll_direction(is_back, is_left, is_right, active_boss_id, unix_now);
        }
    }

    const bool estus_now = is_estus_anim(snap.player);
    const bool estus_was = str_contains_ci(last_player_anim_name_, "Estus") ||
                           str_contains_ci(last_player_anim_name_, "Drink") ||
                           (last_player_anim_id_ >= 50110 && last_player_anim_id_ <= 50125) ||
                           (last_player_anim_id_ >= 40000 && last_player_anim_id_ <= 40020);
    if (estus_now && !estus_was) {
        const bool panic_window = ((now_ms - last_damage_taken_ms_) <= 2500ULL) ||
                                  (snap.nearest_hostile.has_value() && snap.nearest_hostile->distance < 8.0f);
        if (panic_window) {
            profiler_.record_style_event(lc::core::CombatMetric::EstusPanic, 1.0, active_boss_id, unix_now);
            observed_mask |= lc::core::metric_bit(lc::core::CombatMetric::EstusPanic);
        }
        if (panic_window || (snap.nearest_hostile.has_value() && snap.nearest_hostile->distance <= 20.0f &&
                             profiler_.effective_profile(active_boss_id).estus_panic >= 0.35)) {
            estus_punish_until_ms_ = now_ms + 2500ULL;
            JsonlLogger::instance().log("INFO", "TAE", "estus_punish", {
                {"trigger", panic_window ? "panic_estus" : "adaptive_estus_read"},
                {"anim_id", snap.player.anim_id},
                {"anim_name", snap.player.anim_name},
                {"duration_ms", 2500}
            });
        }
    }

    last_player_iframes_ = snap.player.is_iframes;
    last_player_parry_ = snap.player.is_parry;
    last_player_anim_id_ = snap.player.anim_id;
    last_player_anim_name_ = snap.player.anim_name;

    // Multi-signal Spell Cast Detection (FP drop >= 3 OR cast anim, across BOTH left & right catalysts)
    const bool hostile_in_punish_range = snap.nearest_hostile.has_value() && snap.nearest_hostile->distance <= 18.0f;
    lc::core::CatalystKind catalyst = ParamPatcher::instance().query_weapon_catalyst(snap.player.left_hand_weapon_id);
    if (catalyst == lc::core::CatalystKind::None) {
        catalyst = ParamPatcher::instance().query_weapon_catalyst(snap.player.right_hand_weapon_id);
    }
    const bool cast_anim_now = is_spell_cast_anim(snap.player);
    const int32_t fp_drop = (last_player_fp_ > 0 && snap.player.fp >= 0) ? (last_player_fp_ - snap.player.fp) : 0;
    const bool fp_cast_signal = (fp_drop >= 3) &&
                                (snap.player.active_spell_id > 0 || catalyst != lc::core::CatalystKind::None || cast_anim_now);
    const bool anim_cast_signal = cast_anim_now && !last_cast_anim_;
    if ((fp_cast_signal || anim_cast_signal) && (now_ms - last_cast_event_ms_) >= 450ULL) {
        const int8_t ez_type = ParamPatcher::instance().query_magic_behavior_type(snap.player.active_spell_id);
        const lc::core::DamageType school = lc::core::classify_spell_element(snap.player.active_spell_id, ez_type, catalyst);
        if (school != lc::core::DamageType::Physical) {
            last_cast_event_ms_ = now_ms;
            last_ranged_elem_ = school;
            last_combat_ms_ = now_ms;
            profiler_.record_spell_cast(school, active_boss_id, unix_now);
            observed_mask |= lc::core::metric_bit(lc::core::CombatMetric::SpellSpam) |
                             lc::core::metric_bit(lc::core::CombatMetric::RangedKite);
            if (hostile_in_punish_range) {
                cast_throw_punish_until_ms_ = now_ms + 2500ULL;
                JsonlLogger::instance().log("INFO", "TAE", "cast_throw_punish", {
                    {"trigger", fp_cast_signal ? "spell_fp_drop" : "spell_anim"},
                    {"school", lc::core::to_string(school)},
                    {"active_spell_id", snap.player.active_spell_id},
                    {"fp_drop", fp_drop},
                    {"duration_ms", 2500}
                });
            }
        }
    }

    // Multi-signal Throwable / Bomb Detection (strictly excludes Estus/Ashen Estus)
    const bool throw_anim_now = is_throw_or_item_anim(snap.player);
    const lc::core::ThrowableInfo ti = lc::core::classify_throwable_goods_id(snap.player.active_quick_item_id);
    const bool count_drop = ti.is_throwable &&
                            snap.player.active_quick_item_id == last_quick_item_id_ &&
                            last_quick_item_count_ > 0 &&
                            snap.player.active_quick_item_count >= 0 &&
                            snap.player.active_quick_item_count < last_quick_item_count_;
    const bool anim_throw_signal = ti.is_throwable && throw_anim_now && !last_throw_anim_;
    if ((count_drop || anim_throw_signal) && (now_ms - last_throw_event_ms_) >= 450ULL) {
        last_throw_event_ms_ = now_ms;
        last_ranged_elem_ = ti.element;
        last_combat_ms_ = now_ms;
        profiler_.record_throwable_use(ti.element, active_boss_id, unix_now);
        observed_mask |= lc::core::metric_bit(lc::core::CombatMetric::ThrowableSpam) |
                         lc::core::metric_bit(lc::core::CombatMetric::RangedKite);
        if (hostile_in_punish_range) {
            cast_throw_punish_until_ms_ = now_ms + 2500ULL;
            JsonlLogger::instance().log("INFO", "TAE", "cast_throw_punish", {
                {"trigger", count_drop ? "throwable_count_drop" : "throwable_anim"},
                {"element", lc::core::to_string(ti.element)},
                {"goods_id", snap.player.active_quick_item_id},
                {"duration_ms", 2500}
            });
        }
    }

    last_player_fp_ = snap.player.fp;
    last_quick_item_id_ = snap.player.active_quick_item_id;
    last_quick_item_count_ = snap.player.active_quick_item_count;
    last_cast_anim_ = cast_anim_now;
    last_throw_anim_ = throw_anim_now;

    // Backstab cone check: gated strictly on active combat, engaged enemy, and 1500ms cooldown
    // (stops idle hollows from falsely spiking BackstabFish = 0.99 behind their backs).
    if (in_combat && !safe_zone && snap.nearest_hostile.has_value() && snap.nearest_hostile->distance < 2.2f) {
        const auto& t = *snap.nearest_hostile;
        const bool engaged = t.is_locked || (t.max_hp > 0 && t.hp < t.max_hp) ||
                             read_enemy_tae_window(t).in_attack;
        if (engaged && (last_backstab_event_ms_ == 0 || (now_ms - last_backstab_event_ms_) >= 1500ULL)) {
            const float dx = snap.player.pos.x - t.pos.x;
            const float dz = snap.player.pos.z - t.pos.z;
            const float angle_to_player = std::atan2(dx, dz);
            const float diff = std::fabs(wrap_angle(angle_to_player - t.yaw));
            // Rear cone is centered around pi radians (+/- 55°)
            if (diff > 2.18f) {
                last_backstab_event_ms_ = now_ms;
                profiler_.record_style_event(lc::core::CombatMetric::BackstabFish, 1.0, active_boss_id, unix_now);
                observed_mask |= lc::core::metric_bit(lc::core::CombatMetric::BackstabFish);
            }
        }
    }

    // Combat-only active decay
    profiler_.tick_active_decay(dt_seconds, in_combat, false, active_boss_id, observed_mask, unix_now);

    const bool estus_punish_active = (now_ms < estus_punish_until_ms_);
    const bool cast_throw_punish_active = (now_ms < cast_throw_punish_until_ms_);
    const bool nm = lc::core::is_nightmare_preset(cfg);
    const lc::core::CombatProfile eff_mob = profiler_.effective_profile(0);

    std::unordered_set<uintptr_t> seen_ptrs;
    std::string hud_phase = "Idle";
    float hud_speed = 1.0f;

    for (const auto& actor : snap.nearby_hostiles) {
        if (!lc::core::is_hostile_team_type(actor.team_type)) {
            continue;
        }
        const auto ptr = static_cast<uintptr_t>(actor.chr_ptr);
        seen_ptrs.insert(ptr);
        auto& te = enemies_[ptr];

        // Track player damage dealt to enemy (bleed/frost + ranged spell/throw + active buff + EquipParamWeapon element)
        if (te.last_hp > 0 && actor.hp < te.last_hp) {
            const float dealt = static_cast<float>(te.last_hp - actor.hp);
            last_damage_dealt_ms_ = now_ms;
            last_combat_ms_ = now_ms;
            const bool recent_ranged = ((now_ms - last_cast_event_ms_) <= 2200ULL) ||
                                       ((now_ms - last_throw_event_ms_) <= 2200ULL);
            if (actor.distance > 4.5f) {
                profiler_.record_style_event(lc::core::CombatMetric::RangedKite, 1.0, active_boss_id, unix_now);
                observed_mask |= lc::core::metric_bit(lc::core::CombatMetric::RangedKite);
            }
            if (actor.bleed_buildup > te.last_bleed + 1.0f) {
                profiler_.record_damage_dealt(lc::core::DamageType::Bleed, dealt, active_boss_id, unix_now);
            } else if (actor.frost_buildup > te.last_frost + 1.0f) {
                profiler_.record_damage_dealt(lc::core::DamageType::Frost, dealt, active_boss_id, unix_now);
            } else if ((recent_ranged || actor.distance > 4.5f) && last_ranged_elem_ != lc::core::DamageType::Physical) {
                profiler_.record_damage_dealt(last_ranged_elem_, dealt, active_boss_id, unix_now);
            } else if (actor.distance > 4.5f && ti.is_throwable) {
                profiler_.record_damage_dealt(ti.element, dealt, active_boss_id, unix_now);
                if ((now_ms - last_throw_event_ms_) > 600ULL) {
                    profiler_.record_throwable_use(ti.element, active_boss_id, unix_now);
                    last_throw_event_ms_ = now_ms;
                }
            } else if (actor.distance > 4.5f && catalyst != lc::core::CatalystKind::None) {
                const int8_t ez_type = ParamPatcher::instance().query_magic_behavior_type(snap.player.active_spell_id);
                const lc::core::DamageType school = lc::core::classify_spell_element(snap.player.active_spell_id, ez_type, catalyst);
                profiler_.record_damage_dealt(school, dealt, active_boss_id, unix_now);
                if ((now_ms - last_cast_event_ms_) > 600ULL) {
                    profiler_.record_spell_cast(school, active_boss_id, unix_now);
                    last_cast_event_ms_ = now_ms;
                }
            } else {
                lc::core::DamageType dtype = detect_active_buff_element(snap.player.active_speffects);
                if (dtype == lc::core::DamageType::Physical) {
                    dtype = ParamPatcher::instance().query_weapon_element(snap.player.right_hand_weapon_id);
                }
                profiler_.record_damage_dealt(dtype, dealt, active_boss_id, unix_now);
            }
        }
        te.last_hp = actor.hp;
        te.last_bleed = actor.bleed_buildup;
        te.last_frost = actor.frost_buildup;

        const bool is_named = lc::core::is_named_boss(actor.model_id, actor.character_id);
        if (is_named) {
            const auto btit = boss_tracks_.find(ptr);
            if (btit == boss_tracks_.end() || !btit->second.engaged) {
                // Dormant/kneeling named boss: skip adaptation writes and SpEffects until the fight starts.
                continue;
            }
        }
        const bool is_boss = is_named;
        lc::core::CombatProfile eff = is_boss ? profiler_.effective_profile(active_boss_id) : eff_mob;
        // Wire Nemesis Hunter trait -> forces TAE roll-catch modulation
        if (has_hunter_trait && has_hunter_trait(ptr)) {
            eff.panic_roll = std::max(eff.panic_roll, 0.70);
        }
        const TaeAttackWindow tae = read_enemy_tae_window(actor);

        if (actor.anim_id != te.last_anim_id && tae.in_attack) {
            ++te.combo_index;
        }
        te.last_anim_id = actor.anim_id;

        const bool is_estus_here = estus_punish_active &&
                                     lc::core::can_enemy_receive_estus_punish(
                                         actor.distance,
                                         std::fabs(actor.pos.y - snap.player.pos.y),
                                         actor.anim_id,
                                         tae.phase,
                                         actor.hp,
                                         actor.max_hp,
                                         actor.is_locked);
        const bool is_cast_punish_here = cast_throw_punish_active && actor.distance <= 18.0f;
        const lc::core::AdaptationDecision decision =
            lc::core::evaluate_adaptation(eff, cfg, tae.phase, te.combo_index, is_estus_here, is_cast_punish_here);

        // Enemy-only Director scaling SpEffect (237 for bosses, 5025 for regular hostiles)
        // Skip active Bloodsworns to eliminate double-stacking on top of Rank 5026..5030 & Bloodsworn HP.
        const bool is_bs = (is_bloodsworn_fn && is_bloodsworn_fn(ptr));
        if (cfg.enemy_scaling && !is_bs) {
            if (!te.hp_synced_to_npc_param) {
                te.hp_synced_to_npc_param = true;
                if (actor.hp == actor.max_hp && actor.max_hp > 0) {
                    const int32_t target_hp = ParamPatcher::instance().query_npc_base_hp(actor.character_id);
                    if (target_hp > actor.max_hp) {
                        write_enemy_hp_boost(ptr, target_hp, target_hp);
                    }
                }
            }
            const int32_t dmg_sp = is_boss ? lc::core::speffect::kBossDifficultyDamage : lc::core::speffect::kEnemyDifficultyDamage;
            queue_speffect(ptr, dmg_sp, static_cast<uintptr_t>(snap.player.chr_ptr), te, now_ms, actor.model_id);
        }

        // Apply verified vanilla SpEffects safely (queued for DX11 Present thread)
        for (int32_t sid : decision.sp_effects) {
            queue_speffect(ptr, sid, static_cast<uintptr_t>(snap.player.chr_ptr), te, now_ms, actor.model_id);
        }

        // Calibrated 0%-100% Heat speed curve (1.14x..1.28x mob, 1.16x..1.30x boss, 1.22x..1.38x boss rec)
        // Strictly separated from Eclipse/BloodMoon/PhaseSurge multiplier (never double-multiplies Heat).
        // Idle non-punished enemies always stay at 1.0f.
        const bool is_rec = (tae.phase == lc::core::EnemyAnimPhase::Recovery);
        const float asc_speed = ascended_speed_fn
                                    ? ascended_speed_fn(is_boss, is_rec)
                                    : (is_boss ? lc::core::active_boss_baseline_speed(nm) : 1.14f);
        const float extra_mult = per_actor_speed_mult ? per_actor_speed_mult(ptr) : 1.0f;
        const float combined_speed = lc::core::combine_enemy_anim_speed(
            tae.phase,
            decision.anim_speed,
            asc_speed,
            director_speed_multiplier,
            extra_mult,
            is_estus_here || is_cast_punish_here,
            nm);
        const bool should_write_speed =
            (std::fabs(combined_speed - te.last_speed) > 0.02f) ||
            (std::fabs(combined_speed - 1.0f) > 0.02f &&
             (tae.in_attack || estus_punish_active || is_cast_punish_here || is_boss || director_speed_multiplier > 1.05f));
        if (should_write_speed && actor.distance <= 20.0f) {
            write_enemy_anim_speed(ptr, combined_speed);
            if (std::fabs(combined_speed - te.last_speed) > 0.04f || tae.phase != te.last_phase) {
                char ptr_buf[32]{};
                std::snprintf(ptr_buf, sizeof(ptr_buf), "0x%llX", static_cast<unsigned long long>(ptr));
                JsonlLogger::instance().log("INFO", "TAE", "anim_speed_switch", {
                    {"chr_ptr", ptr_buf},
                    {"model_id", actor.model_id},
                    {"anim_id", actor.anim_id},
                    {"phase", lc::core::to_string(tae.phase)},
                    {"source", tae.source},
                    {"speed", combined_speed},
                    {"director_mult", director_speed_multiplier},
                    {"reason", decision.speed_reason},
                    {"combo_index", te.combo_index}
                });
            }
            te.last_speed = combined_speed;
        }
        te.last_phase = tae.phase;

        // Anti-backstab gentle yaw assist during combo transitions
        if (decision.turn_rate_boost > 0.0f && tae.in_attack && tae.phase == lc::core::EnemyAnimPhase::Recovery && actor.distance < 3.5f) {
            const float dx = snap.player.pos.x - actor.pos.x;
            const float dz = snap.player.pos.z - actor.pos.z;
            const float target_yaw = std::atan2(dx, dz);
            const float delta = wrap_angle(target_yaw - actor.yaw);
            const float step = std::clamp(delta, -0.08f * (1.0f + decision.turn_rate_boost), 0.08f * (1.0f + decision.turn_rate_boost));
            write_enemy_yaw(ptr, wrap_angle(actor.yaw + step));
        }

        if (snap.nearest_hostile.has_value() && actor.chr_ptr == snap.nearest_hostile->chr_ptr) {
            hud_phase = lc::core::to_string(tae.phase);
            hud_speed = combined_speed;
        }
    }

    // Prune vanished actors from tracking map
    for (auto it = enemies_.begin(); it != enemies_.end();) {
        if (seen_ptrs.find(it->first) == seen_ptrs.end()) {
            it = enemies_.erase(it);
        } else {
            ++it;
        }
    }

    // Boss Adaptation Banner (only when enabled in INI/F8 and real named boss is actively engaged)
    if (cfg.boss_adaptation_banner && active_boss != nullptr && active_boss_id > 0) {
        const lc::core::CombatProfile eff_boss = profiler_.effective_profile(active_boss_id);
        const auto boss_decision = lc::core::evaluate_adaptation(eff_boss, cfg, lc::core::EnemyAnimPhase::Idle, 0, false);
        if (!boss_decision.active_tags.empty()) {
            const std::string boss_afx = boss_affixes_label ? boss_affixes_label(static_cast<uintptr_t>(active_boss->chr_ptr)) : std::string{};
            const std::string sig = tags_signature(boss_decision.active_tags) + "|" + boss_afx;
            if (announced_boss_sigs_[active_boss_id] != sig) {
                announced_boss_sigs_[active_boss_id] = sig;
                const std::string bname = lc::core::localized_boss_name(active_boss->model_id, active_boss->character_id, cfg.language);
                std::string banner = lc::core::format_boss_adaptation_banner(bname, boss_decision.active_tags, cfg.language);
                if (!boss_afx.empty()) {
                    banner += "  [" + boss_afx + "]";
                }
                profiler_.register_boss_encounter(active_boss_id, bname, false, unix_now);
                banner_queue_.push({banner, {}, now_ms, 8000ULL, lc::core::CoreBannerStyle::Standard}, now_ms);
                JsonlLogger::instance().log("INFO", "Hook", "boss_adaptation_banner", {
                    {"boss_id", active_boss_id},
                    {"model_id", active_boss->model_id},
                    {"language", cfg.language},
                    {"text", banner}
                });
            }
        }
    }

    // Update overlay telemetry cache
    telemetry_.global = profiler_.global_profile();
    telemetry_.active_boss_id = active_boss_id;
    telemetry_.active_tae_phase = hud_phase;
    telemetry_.active_anim_speed = hud_speed;
    telemetry_.estus_punish_active = estus_punish_active;
    telemetry_.cast_throw_punish_active = cast_throw_punish_active;
    telemetry_.in_combat = in_combat;
    double dom_share = 0.0;
    telemetry_.dominant_dmg = lc::core::to_string(profiler_.global_profile().dominant_damage_type(dom_share));
    telemetry_.dominant_dmg_share = dom_share;

    save_if_dirty(false);
}

bool AdaptationRuntime::set_profile_metric(const std::string& name, double value, int32_t boss_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!profiler_.set_metric_by_name(name, value, boss_id, now_unix_sec())) {
        return false;
    }
    telemetry_.global = profiler_.global_profile();
    double dom_share = 0.0;
    telemetry_.dominant_dmg = lc::core::to_string(profiler_.global_profile().dominant_damage_type(dom_share));
    telemetry_.dominant_dmg_share = dom_share;
    announced_boss_sigs_.clear(); // Allow re-announcing boss banner on updated metric
    save_if_dirty(true);
    return true;
}

void AdaptationRuntime::clear_db() {
    std::lock_guard<std::mutex> lock(mutex_);
    profiler_.clear_all();
    enemies_.clear();
    pending_speffects_.clear();
    announced_boss_sigs_.clear();
    boss_tracks_.clear();
    sticky_boss_id_ = 0;
    banner_queue_.clear();
    estus_punish_until_ms_ = 0;
    cast_throw_punish_until_ms_ = 0;
    last_cast_event_ms_ = 0;
    last_throw_event_ms_ = 0;
    last_ranged_elem_ = lc::core::DamageType::Physical;

    std::string err;
    if (db_.is_open() && !db_.clear_all(err)) {
        JsonlLogger::instance().log("WARN", "Core", "db_clear_failed", {{"error", err}});
    } else {
        profiler_.mark_clean();
        JsonlLogger::instance().log("INFO", "Core", "db_cleared");
    }
    telemetry_.global = profiler_.global_profile();
}

ProfilerTelemetry AdaptationRuntime::get_telemetry() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return telemetry_;
}

BannerState AdaptationRuntime::get_active_banner() const {
    std::lock_guard<std::mutex> lock(mutex_);
    const uint64_t now_ms = GetTickCount64();
    const lc::core::BannerEntry e = const_cast<lc::core::BannerQueue&>(banner_queue_).active(now_ms);
    BannerState out{};
    out.text = e.text;
    out.subtext = e.subtext;
    out.start_ms = e.start_ms;
    out.duration_ms = e.duration_ms;
    out.style = static_cast<BannerStyle>(e.style);
    return out;
}

void AdaptationRuntime::set_banner(const BannerState& banner) {
    std::lock_guard<std::mutex> lock(mutex_);
    const uint64_t now_ms = GetTickCount64();
    banner_queue_.push(
        {banner.text, banner.subtext, banner.start_ms, banner.duration_ms,
         static_cast<lc::core::CoreBannerStyle>(banner.style)},
        now_ms);
}

lc::core::CombatProfile AdaptationRuntime::global_profile_copy() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return profiler_.global_profile();
}

lc::core::CombatProfile AdaptationRuntime::effective_profile_copy(int32_t boss_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return profiler_.effective_profile(boss_id);
}

void AdaptationRuntime::queue_external_speffects(const std::vector<SpEffectRequest>& reqs) {
    std::lock_guard<std::mutex> lock(mutex_);
    pending_speffects_.insert(pending_speffects_.end(), reqs.begin(), reqs.end());
}

std::vector<SpEffectRequest> AdaptationRuntime::drain_pending_speffects(size_t max_count) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<SpEffectRequest> batch;
    const size_t n = std::min(max_count, pending_speffects_.size());
    if (n > 0) {
        batch.assign(pending_speffects_.begin(), pending_speffects_.begin() + static_cast<ptrdiff_t>(n));
        pending_speffects_.erase(pending_speffects_.begin(), pending_speffects_.begin() + static_cast<ptrdiff_t>(n));
    }
    return batch;
}

} // namespace lc::hook

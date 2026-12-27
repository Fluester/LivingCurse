#include "adaptation_runtime.hpp"
#include "affix_runtime.hpp"
#include "aob_scanner.hpp"
#include "audio_cues.hpp"
#include "crash_handler.hpp"
#include "director_runtime.hpp"
#include "game_reader.hpp"
#include "ipc_poller.hpp"
#include "logger.hpp"
#include "lua_bridge.hpp"
#include "msg_patcher.hpp"
#include "nemesis_runtime.hpp"
#include "overlay.hpp"
#include "param_patcher.hpp"
#include "test_input.hpp"

#include "lc/core/affix.hpp"
#include "lc/core/config.hpp"
#include "lc/core/version.hpp"
#include "lc/core/world_state.hpp"

#include <atomic>
#include <unordered_map>
#include <windows.h>

namespace {

std::atomic<bool> g_shutdown{false};
HANDLE g_worker_thread = nullptr;
// Heap-allocated so process-exit teardown (lpReserved != nullptr) never triggers
// static-destructor sqlite3_close() or mutex hangs.
lc::hook::AdaptationRuntime* g_adaptation_runtime = nullptr;
lc::hook::NemesisRuntime* g_nemesis_runtime = nullptr;
lc::hook::DirectorRuntime* g_director_runtime = nullptr;
lc::hook::AffixRuntime* g_affix_runtime = nullptr;

DWORD WINAPI worker_thread_proc(LPVOID param) {
    auto* self_module = static_cast<HMODULE>(param);

    g_adaptation_runtime = new lc::hook::AdaptationRuntime();
    g_nemesis_runtime = new lc::hook::NemesisRuntime();
    g_director_runtime = new lc::hook::DirectorRuntime();
    g_affix_runtime = new lc::hook::AffixRuntime();

    const std::filesystem::path project_root = lc::hook::resolve_project_root(self_module);
    const std::filesystem::path logs_dir = project_root / L"logs";
    const std::filesystem::path log_file = logs_dir / L"living_curse.jsonl";
    const std::filesystem::path config_file = project_root / L"config" / L"living_curse.ini";
    const std::filesystem::path ipc_file = project_root / L"runtime" / L"ipc_commands.json";
    std::string active_char_db_name = "living_curse_default.db";
    const std::filesystem::path db_file = project_root / L"runtime" / active_char_db_name;

    std::error_code ec;
    std::filesystem::create_directories(logs_dir, ec);
    std::filesystem::create_directories(project_root / L"runtime", ec);
    std::filesystem::create_directories(project_root / L"config", ec);

    lc::hook::install_crash_handler(logs_dir);
    lc::hook::JsonlLogger::instance().init(log_file);

    const lc::core::Config cfg = lc::core::load_config_from_file(config_file);

    lc::hook::JsonlLogger::instance().log(
        "INFO",
        "Hook",
        "startup",
        {
            {"version", lc::core::version_string()},
            {"pid", GetCurrentProcessId()},
            {"project_root", project_root.string()},
            {"language", cfg.language},
            {"preset", cfg.preset},
            {"enable_test_ipc", cfg.enable_test_ipc}
        });

    // Initialize SQLite persistence and load profiles + Nemeses before entering game loop
    g_adaptation_runtime->init(db_file, cfg);
    g_nemesis_runtime->init(g_adaptation_runtime->database());

    // Scan AOB signatures
    lc::hook::ResolvedAddresses addrs{};
    for (int attempt = 0; attempt < 6; ++attempt) {
        addrs = lc::hook::scan_addresses();
        if (addrs.all_required_resolved()) {
            break;
        }
        Sleep(500);
    }

    const bool aobs_ok = addrs.all_required_resolved();
    lc::hook::JsonlLogger::instance().log(
        aobs_ok ? "INFO" : "WARN",
        "AOB",
        "scan_complete",
        addrs.to_json());

    // Install Lua 5.0.2 AI Bridge BEFORE DS3 finishes loading saves / AI scripts
    // (Skipped completely when disabled so standalone installs leave .text untouched if Arxan objects.)
    if (cfg.adaptive_ai_level_b_lua) {
        lc::hook::LuaBridge::instance().install(addrs);
    } else {
        lc::hook::JsonlLogger::instance().log("INFO", "Lua", "bridge_skipped_by_config", {
            {"adaptive_ai_level_b_lua", false}
        });
    }

    // Wait for DX11 modules before installing Present/ResizeBuffers hooks
    for (int wait = 0; wait < 60 && !g_shutdown.load(); ++wait) {
        if (GetModuleHandleW(L"d3d11.dll") != nullptr && GetModuleHandleW(L"dxgi.dll") != nullptr) {
            break;
        }
        Sleep(250);
    }

    lc::hook::OverlaySharedState init_state{};
    init_state.config = cfg;
    lc::hook::install_dx11_hook(init_state, g_adaptation_runtime, g_nemesis_runtime, g_director_runtime, &addrs);
    if (cfg.enable_test_ipc) {
        lc::hook::install_test_input_hook();
    }

    // Main 20 Hz telemetry, adaptive AI & IPC loop
    bool has_prev_state = false;
    bool prev_safe = true;
    lc::core::SafeZoneReason prev_reason = lc::core::SafeZoneReason::NotInWorld;
    std::string prev_map;
    bool prev_in_world = false;
    uint32_t tick = 0;
    uint64_t last_tick_ms = GetTickCount64();

    while (!g_shutdown.load()) {
        const uint64_t now_ms = GetTickCount64();
        const double dt = (now_ms > last_tick_ms) ? (static_cast<double>(now_ms - last_tick_ms) / 1000.0) : 0.05;
        last_tick_ms = now_ms;

        const lc::core::Config cur_cfg = lc::hook::get_overlay_config();
        lc::core::WorldStateSnapshot snap = lc::hook::read_world_state(addrs);

        // Per-character SQLite DB scoping so New Game never inherits prior character's Bloodsworns/profile
        if (snap.in_world && !snap.player.character_name.empty()) {
            const std::string want_db = lc::core::make_character_db_filename(snap.player.character_name);
            if (want_db != active_char_db_name) {
                active_char_db_name = want_db;
                g_adaptation_runtime->switch_database(project_root / L"runtime" / want_db, cur_cfg);
                g_nemesis_runtime->reload_from_db(g_adaptation_runtime->database());
            }
        }

        // Apply or restore in-memory Ring/Weapon/Armor reworks, CalcCorrectGraph boosts, and Enemy/Boss scaling
        if (snap.in_world) {
            lc::hook::ParamPatcher::instance().apply_or_restore(
                addrs,
                cur_cfg.gear_rework,
                cur_cfg.enemy_scaling,
                lc::core::is_nightmare_preset(cur_cfg),
                cur_cfg.stat_scaling_overhaul,
                cur_cfg.cursed_surge);
            lc::hook::MsgPatcher::instance().apply_or_restore(addrs, cur_cfg.gear_rework);
            snap.player.attrs.equip_load_ratio =
                lc::hook::ParamPatcher::instance().compute_player_equip_load_ratio(snap.player);
        }

        const float dir_speed_mult = g_director_runtime->global_speed_multiplier(cur_cfg);
        auto extra_speed_fn = [](uintptr_t chr_ptr) -> float {
            return g_director_runtime->blood_bond_speed_multiplier(chr_ptr) *
                   g_affix_runtime->speed_multiplier_for(chr_ptr) *
                   g_nemesis_runtime->speed_multiplier_for(chr_ptr);
        };
        auto hunter_fn = [](uintptr_t chr_ptr) -> bool {
            return g_nemesis_runtime->has_hunter_trait_for(chr_ptr);
        };
        auto boss_afx_fn = [&cur_cfg](uintptr_t chr_ptr) -> std::string {
            return g_affix_runtime->boss_affixes_label_for(chr_ptr, cur_cfg.language);
        };
        auto asc_speed_fn = [&cur_cfg](bool is_boss, bool is_recovery) -> float {
            return g_director_runtime->action_speed_for(is_boss, is_recovery, cur_cfg);
        };
        auto is_bs_fn = [](uintptr_t chr_ptr) -> bool {
            return g_nemesis_runtime->is_active_bloodsworn(chr_ptr);
        };
        g_adaptation_runtime->tick(snap, addrs, cur_cfg, dt, dir_speed_mult, extra_speed_fn, hunter_fn, boss_afx_fn, asc_speed_fn, is_bs_fn);

        const auto pre_dir_hud = g_director_runtime->get_hud_state();
        const float bs_off_comp = std::clamp(pre_dir_hud.gear_comp.hp_poise_mult, 1.0f, 2.50f);
        const bool shadow_hunt_active = (pre_dir_hud.active_eclipse == lc::core::EclipseType::ShadowHunt);

        std::vector<lc::hook::SpEffectRequest> nem_fx;
        lc::hook::BannerState nem_banner{};
        bool has_nem_banner = false;
        bool nemesis_defeated = false;
        int32_t defeated_rank = 1;
        g_nemesis_runtime->tick(
            snap, cur_cfg, g_adaptation_runtime->database(),
            g_adaptation_runtime->global_profile_copy(), nem_fx, nem_banner, has_nem_banner,
            &nemesis_defeated, &defeated_rank, bs_off_comp, shadow_hunt_active, pre_dir_hud.heat_pct);
        if (!nem_fx.empty()) {
            g_adaptation_runtime->queue_external_speffects(nem_fx);
        }
        if (nemesis_defeated) {
            lc::hook::BannerState surge_banner{};
            bool has_surge_banner = false;
            g_director_runtime->on_nemesis_defeated(
                snap, cur_cfg, defeated_rank, g_adaptation_runtime->global_profile_copy(),
                surge_banner, has_surge_banner);
            if (has_nem_banner && has_surge_banner) {
                if (!surge_banner.subtext.empty()) {
                    nem_banner.subtext += " \xC2\xB7 " + surge_banner.subtext;
                }
                g_adaptation_runtime->set_banner(nem_banner);
            } else if (has_nem_banner) {
                g_adaptation_runtime->set_banner(nem_banner);
            } else if (has_surge_banner) {
                g_adaptation_runtime->set_banner(surge_banner);
            }
        } else if (has_nem_banner) {
            g_adaptation_runtime->set_banner(nem_banner);
        }

        // Mob / Boss Affixes tick (10 affixes on regular mobs, elites, Bloodsworns & bosses)
        std::vector<lc::hook::SpEffectRequest> affix_fx;
        std::vector<std::pair<uintptr_t, lc::core::Vec3>> volatile_deaths;
        g_affix_runtime->tick(
            snap, cur_cfg, g_nemesis_runtime->active_ranks_map(),
            g_nemesis_runtime->active_affixes_map(), affix_fx, volatile_deaths);
        if (!affix_fx.empty()) {
            g_adaptation_runtime->queue_external_speffects(affix_fx);
        }
        for (const auto& [vptr, vpos] : volatile_deaths) {
            g_director_runtime->register_volatile_death(vptr, vpos);
            g_adaptation_runtime->queue_external_speffects({{vptr, 3290, static_cast<uintptr_t>(snap.player.chr_ptr)}});
        }
        g_nemesis_runtime->set_hud_affixes_line(g_affix_runtime->get_telemetry().target_affix_label);

        std::vector<lc::hook::SpEffectRequest> dir_fx;
        lc::hook::BannerState dir_banner{};
        bool has_dir_banner = false;
        g_director_runtime->tick(
            snap, cur_cfg, dt, dir_fx, dir_banner, has_dir_banner,
            g_adaptation_runtime->has_active_boss_fight());
        if (!dir_fx.empty()) {
            g_adaptation_runtime->queue_external_speffects(dir_fx);
        }
        if (has_dir_banner) {
            g_adaptation_runtime->set_banner(dir_banner);
        }

        const auto tel = g_adaptation_runtime->get_telemetry();
        const auto dir_hud = g_director_runtime->get_hud_state();
        const auto sz_reason = lc::core::evaluate_safe_zone(snap);
        const bool is_safe = (sz_reason != lc::core::SafeZoneReason::None);

        lc::hook::LuaBridge::instance().update_context(
            g_adaptation_runtime->global_profile_copy(),
            g_adaptation_runtime->effective_profile_copy(tel.active_boss_id),
            tel.active_boss_id,
            dir_hud.heat_pct / 100.0,
            tel.estus_punish_active,
            is_safe,
            cur_cfg.adaptive_ai_level_b_lua);

        std::vector<lc::hook::OverheadEnemyTag> overhead_tags;
        std::vector<lc::hook::OverheadCountdownTag> overhead_countdowns;
        if (!is_safe) {
            const auto bs_list = g_nemesis_runtime->get_active_bloodsworn(cur_cfg.language);
            const auto fx_list = g_affix_runtime->get_active_affixed();
            std::unordered_map<uintptr_t, const lc::hook::NemesisRuntime::ActiveBloodswornInfo*> bs_map;
            bs_map.reserve(bs_list.size());
            for (const auto& b : bs_list) {
                bs_map.emplace(b.chr_ptr, &b);
            }
            std::unordered_map<uintptr_t, const std::vector<lc::core::MobAffix>*> fx_map;
            fx_map.reserve(fx_list.size());
            for (const auto& f : fx_list) {
                fx_map.emplace(f.chr_ptr, &f.affixes);
            }
            overhead_tags.reserve(bs_list.size() + fx_list.size());
            for (const auto& a : snap.nearby_hostiles) {
                if (a.hp <= 0 || a.team_type == 7 || !lc::core::is_hostile_team_type(a.team_type) ||
                    lc::core::is_named_boss(a.model_id, a.character_id)) {
                    continue;
                }
                const auto ptr = static_cast<uintptr_t>(a.chr_ptr);
                const auto bs_it = bs_map.find(ptr);
                const auto fx_it = fx_map.find(ptr);
                if (bs_it == bs_map.end() && fx_it == fx_map.end()) {
                    continue;
                }
                lc::hook::OverheadEnemyTag tag{};
                tag.chr_ptr = ptr;
                tag.handle = a.handle;
                tag.fallback_pos = a.pos;
                tag.head_height = lc::hook::ParamPatcher::instance().query_npc_head_height(a.character_id);
                tag.is_locked = a.is_locked;
                if (bs_it != bs_map.end()) {
                    tag.is_bloodsworn = true;
                    tag.name = bs_it->second->display_name;
                    tag.rank = bs_it->second->rank;
                    tag.traits_line = bs_it->second->traits_line;
                    tag.status_tag = bs_it->second->status_tag;
                    tag.is_engaged = bs_it->second->is_engaged;
                }
                if (fx_it != fx_map.end() && !fx_it->second->empty()) {
                    tag.has_affix = true;
                    tag.primary_affix = fx_it->second->front();
                    tag.affixes_line = lc::core::format_affix_list(*fx_it->second, cur_cfg.language);
                }
                overhead_tags.push_back(std::move(tag));
            }
            overhead_countdowns = g_director_runtime->get_pending_countdowns();
        }

        lc::hook::update_overlay_snapshot(
            snap.in_world,
            is_safe,
            snap.player.pos,
            g_adaptation_runtime->get_active_banner(),
            overhead_tags,
            overhead_countdowns);

        const auto reason = lc::core::evaluate_safe_zone(snap);
        const bool safe = (reason != lc::core::SafeZoneReason::None);
        const std::string map_str = snap.map_id.format();

        if (!has_prev_state ||
            safe != prev_safe ||
            reason != prev_reason ||
            map_str != prev_map ||
            snap.in_world != prev_in_world) {
            lc::hook::JsonlLogger::instance().log("INFO", "Hook", "safe_zone_changed", {
                {"in_world", snap.in_world},
                {"safe_zone", safe},
                {"reason", lc::core::to_string(reason)},
                {"map_id", map_str},
                {"hostile_count", snap.hostile_count}
            });
            has_prev_state = true;
            prev_safe = safe;
            prev_reason = reason;
            prev_map = map_str;
            prev_in_world = snap.in_world;
        }

        if ((tick % 5) == 0 && cur_cfg.enable_test_ipc) {
            lc::hook::poll_ipc_commands(ipc_file, snap, *g_adaptation_runtime, *g_nemesis_runtime, *g_director_runtime);
        }
        if ((tick % 10) == 0) {
            lc::hook::JsonlLogger::instance().flush_if_dirty();
        }

        ++tick;
        Sleep(50);
    }

    return 0;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        g_worker_thread = CreateThread(nullptr, 0, worker_thread_proc, hModule, 0, nullptr);
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        g_shutdown.store(true, std::memory_order_release);
        if (lpReserved == nullptr) {
            // Dynamic unload (FreeLibrary): avoid blocking indefinitely under Loader Lock.
            lc::hook::AudioCues::instance().shutdown();
            bool worker_exited = true;
            if (g_worker_thread != nullptr) {
                worker_exited = (WaitForSingleObject(g_worker_thread, 1500) == WAIT_OBJECT_0);
                CloseHandle(g_worker_thread);
                g_worker_thread = nullptr;
            }
            if (worker_exited) {
                lc::hook::uninstall_dx11_hook();
                if (g_adaptation_runtime != nullptr) {
                    g_adaptation_runtime->database().close();
                }
                lc::hook::JsonlLogger::instance().flush();
            }
        }
    }
    return TRUE;
}

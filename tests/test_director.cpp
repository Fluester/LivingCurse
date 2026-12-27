#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "lc/core/config.hpp"
#include "lc/core/director.hpp"
#include "lc/core/ipc.hpp"
#include "lc/core/localization.hpp"
#include "lc/core/nemesis.hpp"

using lc::core::ActorRef;
using lc::core::AiDirector;
using lc::core::Config;
using lc::core::EclipseType;
using lc::core::Vec3;

TEST_CASE("Heat tiers evaluate speed, soul multiplier, and flags accurately", "[director]") {
    const auto t0 = lc::core::evaluate_heat_tier(0.0);
    REQUIRE(t0.tier == 0);
    REQUIRE(t0.speed_bonus == Catch::Approx(0.0f));
    REQUIRE(t0.soul_multiplier == Catch::Approx(1.0f));
    REQUIRE_FALSE(t0.elemental_elites);

    const auto t1 = lc::core::evaluate_heat_tier(25.0);
    REQUIRE(t1.tier == 1);
    REQUIRE(t1.speed_bonus == Catch::Approx(0.10f));
    REQUIRE(t1.soul_multiplier == Catch::Approx(1.25f));
    REQUIRE_FALSE(t1.elemental_elites);

    const auto t2 = lc::core::evaluate_heat_tier(50.0);
    REQUIRE(t2.tier == 2);
    REQUIRE(t2.speed_bonus == Catch::Approx(0.15f));
    REQUIRE(t2.soul_multiplier == Catch::Approx(1.50f));
    REQUIRE(t2.elemental_elites);
    REQUIRE_FALSE(t2.heightened_aggro);

    const auto t3a = lc::core::evaluate_heat_tier(75.0);
    REQUIRE(t3a.tier == 3);
    REQUIRE(t3a.speed_bonus == Catch::Approx(0.20f));
    REQUIRE(t3a.soul_multiplier == Catch::Approx(2.00f));
    REQUIRE(t3a.heightened_aggro);

    const auto t3b = lc::core::evaluate_heat_tier(100.0);
    REQUIRE(t3b.tier == 3);
    REQUIRE(t3b.speed_bonus == Catch::Approx(0.25f));
    REQUIRE(t3b.soul_multiplier == Catch::Approx(2.50f));
}

TEST_CASE("AiDirector Heat gains, resets, and Nemesis defeat drop", "[director]") {
    AiDirector dir;
    Config cfg{};
    cfg.heat_gain_rate = 1.0;

    // Passive +0.4%/s over 50s with momentum bonus (1.25x after 15s no-hit) -> 23.55%
    for (int i = 0; i < 100; ++i) {
        dir.tick(0.5, false, false, cfg);
    }
    REQUIRE(dir.heat_pct() == Catch::Approx(23.55).margin(0.05));

    // Fast kill chain adds +3%
    dir.on_fast_kill_chain(false, cfg);
    REQUIRE(dir.heat_pct() == Catch::Approx(26.55).margin(0.05));

    // Bypassed mob adds +4%
    REQUIRE(dir.on_mob_bypassed(0x1001, 6, false, cfg));
    REQUIRE_FALSE(dir.on_mob_bypassed(0x1001, 6, false, cfg)); // duplicate ignored
    REQUIRE(dir.heat_pct() == Catch::Approx(30.55).margin(0.05));

    // Nemesis defeat drops Heat by 25%
    dir.on_nemesis_defeated();
    REQUIRE(dir.heat_pct() == Catch::Approx(5.55).margin(0.05));

    // Bonfire & player death reset to 0%
    REQUIRE(dir.set_heat(80.0, false));
    dir.on_bonfire_rest();
    REQUIRE(dir.heat_pct() == Catch::Approx(0.0));

    REQUIRE(dir.set_heat(65.0, false));
    dir.on_player_death();
    REQUIRE(dir.heat_pct() == Catch::Approx(0.0));
}

TEST_CASE("Safe-zone strictly suppresses Heat, Eclipse, Blood Bond, and ticking", "[safety]") {
    AiDirector dir;
    Config cfg{};

    REQUIRE_FALSE(dir.set_heat(85.0, true));
    REQUIRE(dir.heat_pct() == Catch::Approx(0.0));
    REQUIRE_FALSE(dir.trigger_eclipse(EclipseType::BloodMoon, true));
    REQUIRE(dir.active_eclipse() == EclipseType::None);

    const auto out = dir.tick(5.0, true, false, cfg);
    REQUIRE(out.paused);
    REQUIRE(dir.heat_pct() == Catch::Approx(0.0));
    REQUIRE_FALSE(dir.on_mob_bypassed(0x2001, 6, true, cfg));

    ActorRef dead{0x10, 6, Vec3{0, 0, 0}, true};
    ActorRef ally{0x11, 6, Vec3{2, 0, 0}, false};
    REQUIRE(dir.on_enemy_killed(dead, {ally}, true, cfg).empty());
    REQUIRE(dir.blood_bonded_count() == 0);
}

TEST_CASE("Blood Bond enforces hard 2-stack ceiling, hostile filter, and 10s expiry", "[bloodbond]") {
    AiDirector dir;
    Config cfg{};
    cfg.blood_bond = true;

    const ActorRef survivor{0x200, 6, Vec3{2.0f, 0.0f, 0.0f}, false};
    const ActorRef far_hostile{0x201, 6, Vec3{15.0f, 0.0f, 0.0f}, false}; // > 12m
    const ActorRef friendly_npc{0x202, 1, Vec3{1.0f, 0.0f, 0.0f}, false}; // friendly TeamType 1

    const std::vector<ActorRef> alive{survivor, far_hostile, friendly_npc};

    // Kill 4 elites next to survivor -> survivor must NEVER exceed 2 stacks!
    for (uint64_t id = 1; id <= 4; ++id) {
        ActorRef dead{id, 6, Vec3{0.0f, 0.0f, 0.0f}, true};
        const auto bonded = dir.on_enemy_killed(dead, alive, false, cfg);
        REQUIRE(bonded.size() == 1);
        REQUIRE(bonded[0].chr_ptr == survivor.chr_ptr);
        REQUIRE(bonded[0].new_stacks <= AiDirector::kBloodBondMaxStacks);
    }

    REQUIRE(dir.blood_bond_stacks(survivor.chr_ptr) == 2);
    REQUIRE(dir.max_blood_bond_stacks() == 2);
    REQUIRE(dir.blood_bond_stacks(far_hostile.chr_ptr) == 0);
    REQUIRE(dir.blood_bond_stacks(friendly_npc.chr_ptr) == 0);

    // Expires after 10s
    dir.tick(5.0, false, false, cfg);
    REQUIRE(dir.blood_bond_stacks(survivor.chr_ptr) == 2);
    dir.tick(5.0, false, false, cfg);
    REQUIRE(dir.blood_bond_stacks(survivor.chr_ptr) == 0);
}

TEST_CASE("Run-past anti-cheese and boss fog-wall cutoff behave correctly", "[anticheese]") {
    AiDirector dir;
    Config cfg{};
    cfg.anti_cheese = true;
    cfg.relax_runpast_after_boss_attempt = true;

    REQUIRE(dir.on_mob_bypassed(0x300, 6, false, cfg));
    REQUIRE(dir.is_mob_chased(0x300));
    REQUIRE(dir.chased_mob_count() == 1);
    REQUIRE(dir.active_aggro_radius_multiplier(0x300) == Catch::Approx(1.5f));

    // Friendly NPC and Boss ignored
    REQUIRE_FALSE(dir.on_mob_bypassed(0x301, 1, false, cfg));
    REQUIRE_FALSE(dir.on_mob_bypassed(0x302, 7, false, cfg));

    // Entering boss fog clears all chased mobs immediately
    dir.on_boss_fog_cutoff(true);
    REQUIRE(dir.fog_cutoff_active());
    REQUIRE(dir.chased_mob_count() == 0);
    REQUIRE_FALSE(dir.is_mob_chased(0x300));

    // Leaving fog with relax_runpast_after_boss_attempt keeps run-past relaxed until zone change
    dir.on_boss_fog_cutoff(false);
    REQUIRE_FALSE(dir.on_mob_bypassed(0x305, 6, false, cfg));

    // Changing zone resets boss-attempt flag
    dir.on_zone_changed();
    REQUIRE(dir.on_mob_bypassed(0x305, 6, false, cfg));
}

TEST_CASE("Eclipse events enforce 45s duration, 240s cooldown, Shadow Hunt 2x souls, and Unstable Ash 2.0s delay", "[eclipse]") {
    AiDirector dir;
    Config cfg{};
    cfg.eclipse_events = true;

    REQUIRE(lc::core::eclipse_from_string("blood_moon") == EclipseType::BloodMoon);
    REQUIRE(lc::core::eclipse_from_string("unstable_ash") == EclipseType::UnstableAsh);
    REQUIRE(lc::core::eclipse_from_string("shadow_hunt") == EclipseType::ShadowHunt);
    REQUIRE(std::string(lc::core::to_string(EclipseType::UnstableAsh)) == "unstable_ash");

    // Blood Moon: +12% surge speed, 45s duration, 240s cooldown
    REQUIRE(dir.set_heat(50.0, false));
    REQUIRE(dir.trigger_eclipse(EclipseType::BloodMoon, false, false));
    REQUIRE(dir.active_eclipse() == EclipseType::BloodMoon);
    REQUIRE(dir.eclipse_remaining_sec() == Catch::Approx(45.0));
    REQUIRE(dir.eclipse_cooldown_sec() == Catch::Approx(240.0));
    REQUIRE(dir.eclipse_surge_speed_multiplier() == Catch::Approx(1.12f));
    // Non-bypass trigger blocked during active/cooldown
    REQUIRE_FALSE(dir.trigger_eclipse(EclipseType::ShadowHunt, false, false));

    // Advance 45s -> Eclipse ends, cooldown still active (~195s)
    bool ended = false;
    for (int i = 0; i < 45; ++i) {
        if (dir.tick(1.0, false, false, cfg).eclipse_ended) {
            ended = true;
        }
    }
    REQUIRE(ended);
    REQUIRE(dir.active_eclipse() == EclipseType::None);
    REQUIRE(dir.eclipse_cooldown_sec() == Catch::Approx(195.0).margin(0.5));

    // Shadow Hunt (bypass cooldown for IPC test): doubles souls & aggro radius
    REQUIRE(dir.set_heat(50.0, false));
    REQUIRE(dir.trigger_eclipse(EclipseType::ShadowHunt, false, true));
    REQUIRE(dir.effective_soul_multiplier() == Catch::Approx(1.50f * 2.0f));
    REQUIRE(dir.active_aggro_radius_multiplier(0x999) == Catch::Approx(2.0f));

    // Unstable Ash: exact 2.0s detonation delay
    REQUIRE(dir.trigger_eclipse(EclipseType::UnstableAsh, false, true));
    ActorRef dead{0x777, 6, Vec3{5.0f, 1.0f, -3.0f}, false};
    dir.on_enemy_killed(dead, {}, false, cfg);
    REQUIRE(dir.pending_detonation_count() == 1);

    auto o1 = dir.tick(1.0, false, false, cfg);
    REQUIRE(o1.matured_detonations.empty());
    REQUIRE(o1.pending_detonations == 1);
    REQUIRE(o1.next_detonation_remaining_sec == Catch::Approx(1.0f).margin(0.05f));

    auto o2 = dir.tick(1.0, false, false, cfg);
    REQUIRE(o2.matured_detonations.size() == 1);
    REQUIRE(o2.matured_detonations[0].source_chr_ptr == 0x777);
    REQUIRE(o2.matured_detonations[0].radius == Catch::Approx(4.5f));
    REQUIRE(o2.pending_detonations == 0);
}

TEST_CASE("localization and IPC command parsing", "[i18n][ipc]") {
    REQUIRE(lc::core::format_eclipse_banner(EclipseType::BloodMoon, "en").find("Blood Moon") != std::string::npos);
    REQUIRE(lc::core::format_eclipse_banner(EclipseType::UnstableAsh, "en").find("Unstable Ash") != std::string::npos);
    REQUIRE(lc::core::format_eclipse_banner(EclipseType::ShadowHunt, "en").find("Shadow Hunt") != std::string::npos);

    std::string err;
    const auto cmds = lc::core::parse_ipc_commands(
        R"([{"command":"set_heat","args":{"value":80}},{"command":"trigger_eclipse","args":{"type":"blood_moon"}},{"command":"kill_nearest_hostile"}])",
        err);
    REQUIRE(err.empty());
    REQUIRE(cmds.size() == 3);
    REQUIRE(cmds[0].type == lc::core::IpcCommandType::SetHeat);
    REQUIRE(cmds[1].type == lc::core::IpcCommandType::TriggerEclipse);
    REQUIRE(cmds[2].type == lc::core::IpcCommandType::KillNearestHostile);
}

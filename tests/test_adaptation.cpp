#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "lc/core/adaptation.hpp"
#include "lc/core/config.hpp"
#include "lc/core/database.hpp"
#include "lc/core/localization.hpp"
#include "lc/core/profiler.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>

TEST_CASE("Profiler EMA learning rates and boss blending", "[profiler]") {
    lc::core::CombatProfiler prof;
    prof.set_tuning(1.0, 1.0);

    // 1 event on global (alpha=0.05) and boss 2240 (alpha=0.22)
    prof.record_style_event(lc::core::CombatMetric::PanicRoll, 1.0, 2240, 100);
    REQUIRE(prof.global_profile().panic_roll == Catch::Approx(0.05));
    REQUIRE(prof.boss_profiles().at(2240).profile.panic_roll == Catch::Approx(0.22));

    // Effective blend: 0.30 * global + 0.70 * boss
    const auto eff_boss = prof.effective_profile(2240);
    REQUIRE(eff_boss.panic_roll == Catch::Approx(0.30 * 0.05 + 0.70 * 0.22));

    // Regular mob uses 1.0 * global
    const auto eff_mob = prof.effective_profile(0);
    REQUIRE(eff_mob.panic_roll == Catch::Approx(0.05));

    // Empty boss entry created by register_boss_encounter must inherit 1.0 * global (no dilution)
    prof.register_boss_encounter(3160, "Dancer", false, 100);
    REQUIRE(prof.effective_profile(3160).panic_roll == Catch::Approx(0.05));

    // Multiple events push boss fast past threshold 0.80
    for (int i = 0; i < 12; ++i) {
        prof.record_style_event(lc::core::CombatMetric::PanicRoll, 1.0, 2240, 101 + i);
    }
    REQUIRE(prof.boss_profiles().at(2240).profile.panic_roll > 0.80);
}

TEST_CASE("Active combat-only decay strictly pauses during AFK and safe zones", "[decay]") {
    lc::core::CombatProfiler prof;
    prof.set_tuning(1.0, 1.0);
    REQUIRE(prof.set_metric_by_name("panic_roll", 0.80, 0, 1));
    REQUIRE(prof.set_metric_by_name("panic_roll", 0.80, 2240, 1));

    // 600s AFK (in_combat = false) -> ZERO decay
    prof.tick_active_decay(600.0, false, false, 2240, 0, 601);
    REQUIRE(prof.global_profile().panic_roll == Catch::Approx(0.80));
    REQUIRE(prof.boss_profiles().at(2240).profile.panic_roll == Catch::Approx(0.80));

    // 600s in safe zone (even if in_combat flag were true) -> ZERO decay
    prof.tick_active_decay(600.0, true, true, 2240, 0, 1201);
    REQUIRE(prof.global_profile().panic_roll == Catch::Approx(0.80));
    REQUIRE(prof.boss_profiles().at(2240).profile.panic_roll == Catch::Approx(0.80));

    // 100s active combat -> exponential decay e^(-lambda * dt)
    prof.tick_active_decay(100.0, true, false, 2240, 0, 1301);
    REQUIRE(prof.global_profile().panic_roll == Catch::Approx(0.80 * std::exp(-0.0015 * 100.0)));
    REQUIRE(prof.boss_profiles().at(2240).profile.panic_roll == Catch::Approx(0.80 * std::exp(-0.006 * 100.0)));
    REQUIRE(prof.global_profile().combat_seconds == Catch::Approx(100.0));
}

TEST_CASE("Adaptation engine enforces anti-sponge caps and overflow", "[adaptation]") {
    lc::core::Config cfg{};
    lc::core::CombatProfile p{};

    // Unified adaptation caps: physical 0.30, elemental 0.50
    p.dmg_physical = 1.0;
    auto phys = lc::core::evaluate_adaptation(p, cfg, lc::core::EnemyAnimPhase::Recovery, 0, false);
    REQUIRE(phys.applied_resist_value == Catch::Approx(0.30));
    REQUIRE(phys.aggression_overflow > 0.15f);
    REQUIRE(std::find(phys.sp_effects.begin(), phys.sp_effects.end(), lc::core::speffect::kEnemyPhysResistMax) != phys.sp_effects.end());

    // Fire elemental reaches 0.50 and picks tuned enemy-only kEnemyAdaptedFire (5020)
    p.dmg_physical = 0.0;
    p.dmg_fire = 1.0;
    auto fire = lc::core::evaluate_adaptation(p, cfg, lc::core::EnemyAnimPhase::Idle, 0, false);
    REQUIRE(fire.applied_resist_value == Catch::Approx(0.50));
    REQUIRE(fire.aggression_overflow == Catch::Approx(0.0f));
    REQUIRE(std::find(fire.sp_effects.begin(), fire.sp_effects.end(), lc::core::speffect::kEnemyAdaptedFire) != fire.sp_effects.end());
}

TEST_CASE("TAE roll-catch, deterministic anti-parry, anti-shield, and Estus punish", "[adaptation]") {
    lc::core::Config cfg{};
    lc::core::CombatProfile p{};
    p.panic_roll = 0.85;
    p.shield_turtle = 0.80;

    auto windup = lc::core::evaluate_adaptation(p, cfg, lc::core::EnemyAnimPhase::Windup, 0, false);
    auto release = lc::core::evaluate_adaptation(p, cfg, lc::core::EnemyAnimPhase::HitboxRelease, 0, false);
    auto recov = lc::core::evaluate_adaptation(p, cfg, lc::core::EnemyAnimPhase::Recovery, 0, false);

    REQUIRE(windup.anim_speed == Catch::Approx(0.58f));
    REQUIRE(release.anim_speed == Catch::Approx(1.58f));
    REQUIRE(recov.anim_speed == Catch::Approx(1.37f)); // rec_t = roll_t * 0.8 = 0.8 -> lerp(1.25, 1.40, 0.8)
    REQUIRE(std::find(windup.sp_effects.begin(), windup.sp_effects.end(), lc::core::speffect::kKnightSlayersRing) != windup.sp_effects.end());

    // Deterministic alternating anti-parry
    p.parry_spam = 0.75;
    auto p0 = lc::core::evaluate_adaptation(p, cfg, lc::core::EnemyAnimPhase::Windup, 0, false);
    auto p1 = lc::core::evaluate_adaptation(p, cfg, lc::core::EnemyAnimPhase::Windup, 1, false);
    auto p2 = lc::core::evaluate_adaptation(p, cfg, lc::core::EnemyAnimPhase::Windup, 2, false);
    REQUIRE(p0.anim_speed == Catch::Approx(0.58f));
    REQUIRE(p1.anim_speed == Catch::Approx(1.32f));
    REQUIRE(p2.anim_speed == Catch::Approx(0.58f));

    // Smooth Estus punish recovery speedup (beatable ceiling <= 1.65x)
    p.estus_panic = 0.80;
    auto ep = lc::core::evaluate_adaptation(p, cfg, lc::core::EnemyAnimPhase::Recovery, 0, true);
    REQUIRE(ep.anim_speed >= 1.48f);
    REQUIRE(ep.anim_speed <= 1.65f);
}

TEST_CASE("SQLite database persists global and boss profiles across reopen", "[sqlite]") {
    const auto tmp = std::filesystem::temp_directory_path() / "lc_test_persist_test.db";
    std::error_code ec;
    std::filesystem::remove(tmp, ec);

    std::string err;
    {
        lc::core::Database db;
        REQUIRE(db.open(tmp, err));

        lc::core::CombatProfile g{};
        g.panic_roll = 0.82;
        g.dmg_fire = 0.77;
        g.combat_seconds = 42.5;
        g.updated_at = 1700000000;
        REQUIRE(db.save_global_profile(g, err));

        lc::core::BossProfile bp{};
        bp.boss_id = 2240;
        bp.boss_name = "Vordt";
        bp.attempts = 3;
        bp.profile.shield_turtle = 0.91;
        bp.profile.updated_at = 1700000100;
        REQUIRE(db.save_boss_profile(bp, err));
        db.close();
    }

    {
        lc::core::Database db;
        REQUIRE(db.open(tmp, err));
        const auto g = db.load_global_profile(err);
        REQUIRE(err.empty());
        REQUIRE(g.panic_roll == Catch::Approx(0.82));
        REQUIRE(g.dmg_fire == Catch::Approx(0.77));
        REQUIRE(g.combat_seconds == Catch::Approx(42.5));

        const auto bosses = db.load_all_boss_profiles(err);
        REQUIRE(err.empty());
        REQUIRE(bosses.count(2240) == 1);
        REQUIRE(bosses.at(2240).attempts == 3);
        REQUIRE(bosses.at(2240).profile.shield_turtle == Catch::Approx(0.91));

        REQUIRE(db.clear_all(err));
        const auto g2 = db.load_global_profile(err);
        REQUIRE(g2.panic_roll == Catch::Approx(0.0));
        REQUIRE(db.load_all_boss_profiles(err).empty());
    }

    std::filesystem::remove(tmp, ec);
}

TEST_CASE("Localization formats English boss adaptation banners", "[i18n]") {
    const auto vordt_en = lc::core::localized_boss_name("2240", 224000, "en");
    REQUIRE(vordt_en == "Vordt of the Boreal Valley");
    REQUIRE(lc::core::localized_boss_name("2240", 224000, "legacy_uk") == "Vordt of the Boreal Valley");

    const std::vector<lc::core::AdaptationTag> tags = {
        lc::core::AdaptationTag::RollCatch,
        lc::core::AdaptationTag::ResistFire
    };
    const auto b_vordt = lc::core::format_boss_adaptation_banner(vordt_en, tags, "en");
    const auto b_pontiff = lc::core::format_boss_adaptation_banner(
        lc::core::localized_boss_name("5140", 514000, "en"), tags, "en");

    REQUIRE(b_vordt == "Vordt of the Boreal Valley adapted: Roll-Catching · Fire Resistance");
    REQUIRE(b_pontiff == "Pontiff Sulyvahn adapted: Roll-Catching · Fire Resistance");
}

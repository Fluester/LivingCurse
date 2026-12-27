#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "lc/core/database.hpp"
#include "lc/core/localization.hpp"
#include "lc/core/nemesis.hpp"

#include <algorithm>
#include <filesystem>

TEST_CASE("Nemesis spawn key quantizes to 1.5m grid and matches within 2.0m", "[nemesis]") {
    const lc::core::Vec3 spawn{-32.90f, 34.10f, -17.10f};
    const auto key1 = lc::core::make_nemesis_key(30, 0, 110011, spawn);
    REQUIRE(key1 == "30:0:110011:-22:23:-11");

    lc::core::NemesisRegistry reg;
    lc::core::CombatProfile p{};
    p.dmg_fire = 0.85;
    p.panic_roll = 0.75;
    const auto rec = reg.promote_killer(30, 0, 110011, spawn, p, "en", 1000);
    REQUIRE(rec.rank == 1);
    REQUIRE(rec.active);
    REQUIRE(rec.counter_damage_type == "fire");
    REQUIRE(rec.counter_style_metric == "panic_roll");
    REQUIRE(rec.traits.size() == 1);

    // Exact match
    REQUIRE(reg.match_spawn(30, 0, 110011, spawn).has_value());
    // Drifted 1.90m (inside 2.0m tolerance)
    REQUIRE(reg.match_spawn(30, 0, 110011, {-31.00f, 34.10f, -17.10f}).has_value());
    // Drifted 2.15m (outside 2.0m tolerance)
    REQUIRE(!reg.match_spawn(30, 0, 110011, {-30.75f, 34.10f, -17.10f}).has_value());
    // Wrong npcParamId / map
    REQUIRE(!reg.match_spawn(30, 0, 110012, spawn).has_value());
    REQUIRE(!reg.match_spawn(31, 0, 110011, spawn).has_value());
}

TEST_CASE("Nemesis rank 1..5 progression, unique traits, and hard 1.20x scale cap", "[nemesis]") {
    lc::core::NemesisRegistry reg;
    lc::core::CombatProfile p{};
    const lc::core::Vec3 spawn{-32.9f, 34.1f, -17.1f};

    lc::core::NemesisRecord cur{};
    for (int i = 0; i < 6; ++i) {
        cur = reg.promote_killer(30, 0, 110011, spawn, p, "en", 1000 + i);
    }

    REQUIRE(cur.rank == 5);
    REQUIRE(cur.kills_on_player == 6);
    REQUIRE(cur.traits.size() == 5);
    REQUIRE(lc::core::nemesis_hp_multiplier(1) == Catch::Approx(4.00));
    REQUIRE(lc::core::nemesis_hp_multiplier(5) == Catch::Approx(9.60));
    REQUIRE(lc::core::nemesis_damage_multiplier(1) == Catch::Approx(1.65));
    REQUIRE(lc::core::nemesis_damage_multiplier(5) == Catch::Approx(3.00));
    REQUIRE(lc::core::nemesis_poise_cut_rate(1) == Catch::Approx(0.62f));
    REQUIRE(lc::core::nemesis_poise_cut_rate(5) == Catch::Approx(0.42f));

    // Scale hard ceiling <= 1.20 even if cfg requested 2.0
    REQUIRE(lc::core::nemesis_scale_multiplier(1, 1.20) == Catch::Approx(1.12f));
    REQUIRE(lc::core::nemesis_scale_multiplier(5, 2.00) == Catch::Approx(1.20f));
    REQUIRE(lc::core::nemesis_scale_multiplier(5, 1.15) == Catch::Approx(1.15f));

    // Stacked auras at rank 5
    const auto fx = lc::core::nemesis_sp_effects(cur);
    REQUIRE(std::find(fx.begin(), fx.end(), lc::core::nemesis_speffect::kAuraRedEyes) != fx.end());
    REQUIRE(std::find(fx.begin(), fx.end(), lc::core::nemesis_speffect::kAuraEmber) != fx.end());
    REQUIRE(std::find(fx.begin(), fx.end(), lc::core::nemesis_speffect::kAuraCrimsonBoss) != fx.end());
    REQUIRE(std::find(fx.begin(), fx.end(), lc::core::nemesis_speffect::kAuraDarkness) != fx.end());

    // Revenge payout and defeat
    REQUIRE(lc::core::compute_revenge_souls(200, 1) == 500);
    REQUIRE(lc::core::compute_revenge_souls(200, 2) == 900);
    REQUIRE(lc::core::compute_revenge_souls(200, 5) == 3400);

    const auto defeated = reg.mark_defeated(cur.nemesis_key, 2000);
    REQUIRE(defeated.has_value());
    REQUIRE(!defeated->active);
    REQUIRE(reg.active_count() == 0);
    REQUIRE(!reg.match_spawn(30, 0, 110011, spawn).has_value());
}

TEST_CASE("SQLite persists Nemesis records across reopen", "[sqlite]") {
    const auto tmp = std::filesystem::temp_directory_path() / "lc_test_nemesis_test.db";
    std::error_code ec;
    std::filesystem::remove(tmp, ec);

    std::string err;
    lc::core::NemesisRecord saved{};
    {
        lc::core::NemesisRegistry reg;
        lc::core::CombatProfile p{};
        p.dmg_lightning = 0.90;
        saved = reg.promote_killer(30, 0, 110011, {-32.9f, 34.1f, -17.1f}, p, "en", 1700000000);
        saved = reg.promote_killer(30, 0, 110011, {-32.9f, 34.1f, -17.1f}, p, "en", 1700000010);

        lc::core::Database db;
        REQUIRE(db.open(tmp, err));
        REQUIRE(db.save_nemesis(saved, err));
    }

    {
        lc::core::Database db;
        REQUIRE(db.open(tmp, err));
        const auto all = db.load_all_nemeses(err);
        REQUIRE(err.empty());
        REQUIRE(all.size() == 1);
        REQUIRE(all[0].nemesis_key == saved.nemesis_key);
        REQUIRE(all[0].rank == 2);
        REQUIRE(all[0].traits.size() == 2);
        REQUIRE(all[0].active);
        REQUIRE(all[0].counter_damage_type == "lightning");

        const auto b_rev = lc::core::format_nemesis_revenge_banner(all[0], 500, "en");
        const auto b_en = lc::core::format_nemesis_risen_banner(all[0], "en");
        REQUIRE(b_rev.find("VENGEANCE CLAIMED") != std::string::npos);
        REQUIRE(b_rev.find("+500 souls") != std::string::npos);
        REQUIRE(b_en.find("BLOODSWORN RISEN") != std::string::npos);
    }

    std::filesystem::remove(tmp, ec);
}

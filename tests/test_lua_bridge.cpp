#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "lc/core/config.hpp"
#include "lc/core/ipc.hpp"
#include "lc/core/lua_bridge_logic.hpp"
#include "lc/core/profiler.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

using lc::core::CombatProfile;
using lc::core::Config;

TEST_CASE("query_lua_bias maps all metrics, clamps, and suppresses in safe zones", "[lua]") {
    CombatProfile p{};
    p.panic_roll = 0.72;
    p.roll_dir_back = 0.55;
    p.roll_dir_left = 0.25;
    p.roll_dir_right = 0.20;
    p.shield_turtle = 0.40;
    p.parry_spam = 0.85;
    p.backstab_fish = 0.60;
    p.estus_panic = 0.90;
    p.ranged_kite = 1.25; // should clamp to 1.0
    p.spell_spam = 0.68;
    p.throwable_spam = 0.44;
    p.dmg_physical = 0.15;
    p.dmg_fire = 0.85;
    p.dmg_lightning = 0.10;
    p.dmg_dark = 0.05;
    p.dmg_magic = 0.12;
    p.dmg_bleed = 0.30;
    p.dmg_frost = 0.20;

    REQUIRE(lc::core::query_lua_bias(p, "panic_roll", false, true) == Catch::Approx(0.72));
    REQUIRE(lc::core::query_lua_bias(p, "roll_dir_back", false, true) == Catch::Approx(0.55));
    REQUIRE(lc::core::query_lua_bias(p, "roll_dir_left", false, true) == Catch::Approx(0.25));
    REQUIRE(lc::core::query_lua_bias(p, "roll_dir_right", false, true) == Catch::Approx(0.20));
    REQUIRE(lc::core::query_lua_bias(p, "shield_turtle", false, true) == Catch::Approx(0.40));
    REQUIRE(lc::core::query_lua_bias(p, "parry_spam", false, true) == Catch::Approx(0.85));
    REQUIRE(lc::core::query_lua_bias(p, "backstab_fish", false, true) == Catch::Approx(0.60));
    REQUIRE(lc::core::query_lua_bias(p, "estus_panic", false, true) == Catch::Approx(0.90));
    REQUIRE(lc::core::query_lua_bias(p, "ranged_kite", false, true) == Catch::Approx(1.0));
    REQUIRE(lc::core::query_lua_bias(p, "spell_spam", false, true) == Catch::Approx(0.68));
    REQUIRE(lc::core::query_lua_bias(p, "throwable_spam", false, true) == Catch::Approx(0.44));
    REQUIRE(lc::core::query_lua_bias(p, "dmg_fire", false, true) == Catch::Approx(0.85));
    REQUIRE(lc::core::query_lua_bias(p, "dmg_physical", false, true) == Catch::Approx(0.15));
    REQUIRE(lc::core::query_lua_bias(p, "dmg_lightning", false, true) == Catch::Approx(0.10));
    REQUIRE(lc::core::query_lua_bias(p, "dmg_dark", false, true) == Catch::Approx(0.05));
    REQUIRE(lc::core::query_lua_bias(p, "dmg_magic", false, true) == Catch::Approx(0.12));
    REQUIRE(lc::core::query_lua_bias(p, "dmg_bleed", false, true) == Catch::Approx(0.30));
    REQUIRE(lc::core::query_lua_bias(p, "dmg_frost", false, true) == Catch::Approx(0.20));
    REQUIRE(lc::core::query_lua_bias(p, "unknown_metric", false, true) == Catch::Approx(0.0));

    // Safe-zone and module-disabled strictly return 0.0
    REQUIRE(lc::core::query_lua_bias(p, "parry_spam", true, true) == Catch::Approx(0.0));
    REQUIRE(lc::core::query_lua_bias(p, "parry_spam", false, false) == Catch::Approx(0.0));
}

TEST_CASE("compute_lua_weight_multipliers matches SPEC 3.4 exact ranges", "[lua]") {
    CombatProfile p{};
    p.ranged_kite = 0.80;   // intensity = 1.0 -> gap_closer = 2.2
    p.backstab_fish = 0.80; // intensity = 1.0 -> anti_backstab = 2.4
    p.roll_dir_back = 0.50; // >= 0.45 -> forward_combo = 1.7
    p.parry_spam = 0.40;    // >= 0.35 -> anti_parry = 1.8

    const auto m = lc::core::compute_lua_weight_multipliers(p, 0.0, true, false, true);
    REQUIRE(m.gap_closer == Catch::Approx(2.2));
    REQUIRE(m.anti_backstab == Catch::Approx(2.4));
    REQUIRE(m.forward_combo == Catch::Approx(1.7));
    REQUIRE(m.anti_parry == Catch::Approx(1.8));
    REQUIRE(m.estus_punish == Catch::Approx(2.5));

    // High heat adds +0.15 * heat_norm to gap_closer
    const auto mh = lc::core::compute_lua_weight_multipliers(p, 1.0, false, false, true);
    REQUIRE(mh.gap_closer == Catch::Approx(2.35));
    REQUIRE(mh.estus_punish == Catch::Approx(1.0));

    // Safe zone / module disabled resets all to 1.0
    const auto ms = lc::core::compute_lua_weight_multipliers(p, 1.0, true, true, true);
    REQUIRE(ms.max_multiplier() == Catch::Approx(1.0));
    const auto md = lc::core::compute_lua_weight_multipliers(p, 1.0, true, false, false);
    REQUIRE(md.max_multiplier() == Catch::Approx(1.0));
}

TEST_CASE("apply_act_weights scales positive slots and preserves zeros", "[lua]") {
    lc::core::LuaWeightMultipliers m{};
    m.gap_closer = 2.0;
    m.anti_backstab = 2.0;
    m.forward_combo = 1.7;
    m.anti_parry = 1.8;
    m.estus_punish = 2.5;

    const std::vector<int32_t> base{20, 0, 10, 500, 15};
    const auto out = lc::core::apply_act_weights(base, m);
    REQUIRE(out.size() == 5);
    REQUIRE(out[0] == 50);   // 20 * max(2.0, 2.5) = 50
    REQUIRE(out[1] == 0);    // zero preserved
    REQUIRE(out[2] == 17);   // 10 * 1.7 = 17
    REQUIRE(out[3] == 900);  // 500 * 1.8 = 900
    REQUIRE(out[4] == 15);   // untouched slot

    // Clamp at 1000
    const auto clamped = lc::core::apply_act_weights({600}, m);
    REQUIRE(clamped[0] == 1000);
}

TEST_CASE("save_config_to_file round-trips cleanly and clamps safety limits", "[config]") {
    const std::filesystem::path tmp = std::filesystem::temp_directory_path() / "lc_test_roundtrip.ini";
    Config cfg{};
    cfg.language = "en";
    cfg.preset = "Custom";
    cfg.enable_test_ipc = false;
    cfg.adaptive_ai_level_b_lua = true;
    cfg.eclipse_events = false;
    cfg.adaptation_speed = 1.35;
    cfg.decay_rate = 0.75;
    cfg.max_elem_resist_cap = 0.48;
    cfg.max_phys_resist_cap = 0.90; // must clamp to 0.30
    cfg.heat_gain_rate = 1.25;
    cfg.nemesis_max_scale = 2.50;   // must clamp to 1.20
    cfg.relax_runpast_after_boss_attempt = true;

    REQUIRE(lc::core::save_config_to_file(tmp, cfg));
    {
        std::ifstream saved(tmp);
        std::string contents((std::istreambuf_iterator<char>(saved)), std::istreambuf_iterator<char>());
        REQUIRE(contents.find("nemesis_max_scale") == std::string::npos);
    }
    const Config loaded = lc::core::load_config_from_file(tmp);
    std::error_code ec;
    std::filesystem::remove(tmp, ec);

    REQUIRE(loaded.language == "en");
    REQUIRE(loaded.preset == "Nightmare");
    REQUIRE(loaded.enable_test_ipc == false);
    REQUIRE(loaded.adaptive_ai_level_b_lua == true);
    REQUIRE(loaded.eclipse_events == true);
    REQUIRE(loaded.adaptation_speed == Catch::Approx(1.50));
    REQUIRE(loaded.decay_rate == Catch::Approx(0.60));
    REQUIRE(loaded.max_elem_resist_cap == Catch::Approx(0.50));
    REQUIRE(loaded.max_phys_resist_cap == Catch::Approx(0.30));
    REQUIRE(loaded.heat_gain_rate == Catch::Approx(1.40));
    REQUIRE(loaded.nemesis_max_scale == Catch::Approx(1.20));
    REQUIRE(loaded.relax_runpast_after_boss_attempt == false);
}

TEST_CASE("IPC ignores removed toggle_config_menu and parses probe_lua_bridge", "[ipc]") {
    std::string err;
    const auto cmds = lc::core::parse_ipc_commands(
        R"([{"command":"toggle_config_menu","args":{"visible":true}},{"command":"probe_lua_bridge"}])",
        err);
    REQUIRE(err.empty());
    REQUIRE(cmds.size() == 2);
    REQUIRE(cmds[0].type == lc::core::IpcCommandType::Unknown); // F8 removed
    REQUIRE(cmds[1].type == lc::core::IpcCommandType::ProbeLuaBridge);
}

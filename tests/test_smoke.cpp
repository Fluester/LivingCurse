#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "lc/core/config.hpp"
#include "lc/core/database.hpp"
#include "lc/core/version.hpp"

#include <filesystem>
#include <fstream>
#include <sqlite3.h>

TEST_CASE("Core version string is valid", "[core][smoke]") {
    REQUIRE(lc::core::kModName == "LivingCurse");
    REQUIRE(lc::core::version_string() == "1.0.0");
}

TEST_CASE("Config loads unified ini cleanly", "[core][config]") {
    const std::filesystem::path ini_path = std::filesystem::path(LC_REPO_ROOT) / "config" / "living_curse.ini";
    REQUIRE(std::filesystem::exists(ini_path));

    const lc::core::Config cfg = lc::core::load_config_from_file(ini_path);
    REQUIRE(cfg.language == "en");
    REQUIRE(cfg.preset == "Nightmare");
    REQUIRE(cfg.enable_test_ipc == false);
    REQUIRE(cfg.adaptive_ai_level_a == true);
    REQUIRE(cfg.adaptive_ai_level_b_lua == false);
    REQUIRE(cfg.nemesis_system == true);
    REQUIRE(cfg.ai_director == true);
    REQUIRE(cfg.eclipse_events == true);
    REQUIRE(cfg.blood_bond == true);
    REQUIRE(cfg.anti_cheese == true);
    REQUIRE(cfg.affixes == true);
    REQUIRE(cfg.gear_rework == true);
    REQUIRE(cfg.stat_scaling_overhaul == true);
    REQUIRE(cfg.enemy_scaling == true);
    REQUIRE(cfg.cursed_surge == true);
    REQUIRE(cfg.audio_cues == true);
    REQUIRE(cfg.audio_volume == Catch::Approx(0.60));
    REQUIRE(cfg.adaptation_speed == Catch::Approx(1.50));
    REQUIRE(cfg.decay_rate == Catch::Approx(0.60));
    REQUIRE(cfg.max_elem_resist_cap == Catch::Approx(0.50));
    REQUIRE(cfg.max_phys_resist_cap == Catch::Approx(0.30));
    REQUIRE(cfg.heat_gain_rate == Catch::Approx(1.40));
    REQUIRE(cfg.relax_runpast_after_boss_attempt == false);
}

TEST_CASE("Config falls back to unified defaults when file is missing", "[core][config]") {
    const lc::core::Config cfg = lc::core::load_config_from_file(
        std::filesystem::path(LC_REPO_ROOT) / "config" / "nonexistent_test.ini");
    REQUIRE(cfg.preset == "Nightmare");
    REQUIRE(cfg.nemesis_max_scale == Catch::Approx(1.20));
    REQUIRE(cfg.max_phys_resist_cap == Catch::Approx(0.30));
}

TEST_CASE("Config ignores legacy preset and module toggles", "[core][config]") {
    const std::filesystem::path tmp = std::filesystem::temp_directory_path() / "lc_test_test.ini";
    {
        std::ofstream out(tmp);
        out << "[General]\n"
            << "preset = Hardcore\n"
            << "language = uk\n"
            << "[Modules]\n"
            << "stat_scaling_overhaul = false\n"
            << "gear_rework = false\n"
            << "[Tuning]\n"
            << "nemesis_max_scale = 2.50\n"
            << "max_phys_resist_cap = 0.80\n";
    }

    const lc::core::Config cfg = lc::core::load_config_from_file(tmp);
    std::error_code ec;
    std::filesystem::remove(tmp, ec);

    REQUIRE(cfg.language == "en");
    REQUIRE(cfg.preset == "Nightmare");
    REQUIRE(cfg.stat_scaling_overhaul == true);
    REQUIRE(cfg.gear_rework == true);
    REQUIRE(cfg.adaptation_speed == Catch::Approx(1.50));
    REQUIRE(cfg.decay_rate == Catch::Approx(0.60));
    REQUIRE(cfg.max_elem_resist_cap == Catch::Approx(0.50));
    REQUIRE(cfg.heat_gain_rate == Catch::Approx(1.40));
    REQUIRE(cfg.max_phys_resist_cap == Catch::Approx(0.30));
    REQUIRE(cfg.nemesis_max_scale == Catch::Approx(1.20));
}

TEST_CASE("SQLite3 links and works in memory", "[core][sqlite]") {
    sqlite3* db = nullptr;
    REQUIRE(sqlite3_open(":memory:", &db) == SQLITE_OK);
    REQUIRE(db != nullptr);

    char* err = nullptr;
    const int rc = sqlite3_exec(db, "CREATE TABLE smoke(id INTEGER PRIMARY KEY);", nullptr, nullptr, &err);
    if (err != nullptr) {
        sqlite3_free(err);
    }
    REQUIRE(rc == SQLITE_OK);
    REQUIRE(sqlite3_close(db) == SQLITE_OK);
}

TEST_CASE("Database and config support non-ASCII Unicode paths and recover corrupt DBs", "[core][sqlite][config]") {
    const std::filesystem::path uni_dir = std::filesystem::temp_directory_path() / L"lc_тест_日本語";
    std::error_code ec;
    std::filesystem::remove_all(uni_dir, ec);
    std::filesystem::create_directories(uni_dir, ec);

    // 1. Config round-trip on Unicode path
    const std::filesystem::path ini_path = uni_dir / L"настройки.ini";
    lc::core::Config cfg{};
    cfg.audio_volume = 0.42;
    REQUIRE(lc::core::save_config_to_file(ini_path, cfg));
    const lc::core::Config loaded_cfg = lc::core::load_config_from_file(ini_path);
    REQUIRE(loaded_cfg.preset == "Nightmare");
    REQUIRE(loaded_cfg.audio_volume == Catch::Approx(0.42));

    // 2. SQLite Database open/save/load on Unicode path
    const std::filesystem::path db_path = uni_dir / L"профиль.db";
    std::string err;
    {
        lc::core::Database db;
        REQUIRE(db.open(db_path, err));
        lc::core::CombatProfile p{};
        p.panic_roll = 0.55;
        p.combat_seconds = 123.0;
        REQUIRE(db.save_global_profile(p, err));
        const lc::core::CombatProfile back = db.load_global_profile(err);
        REQUIRE(err.empty());
        REQUIRE(back.panic_roll == Catch::Approx(0.55));
        REQUIRE(back.combat_seconds == Catch::Approx(123.0));
    }

    // 3. Corrupt DB auto-recovery: rename to .corrupt and recreate cleanly
    {
        std::ofstream garbage(db_path, std::ios::binary | std::ios::trunc);
        garbage << "NOT A VALID SQLITE DATABASE FILE AT ALL 1234567890";
    }
    {
        lc::core::Database db;
        REQUIRE(db.open(db_path, err));
        const std::filesystem::path corrupt_backup = std::filesystem::path(db_path.wstring() + L".corrupt");
        REQUIRE(std::filesystem::exists(corrupt_backup));
        const lc::core::CombatProfile fresh = db.load_global_profile(err);
        REQUIRE(err.empty());
        REQUIRE(fresh.combat_seconds == Catch::Approx(0.0));
    }

    std::filesystem::remove_all(uni_dir, ec);
}

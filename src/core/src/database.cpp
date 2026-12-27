#include "lc/core/database.hpp"

#include <cctype>
#include <cstdio>
#include <nlohmann/json.hpp>
#include <sqlite3.h>

namespace lc::core {

namespace {

constexpr const char* kSchemaSql = R"sql(
PRAGMA journal_mode=WAL;
PRAGMA synchronous=NORMAL;

CREATE TABLE IF NOT EXISTS global_profile (
    id INTEGER PRIMARY KEY CHECK (id = 1),
    panic_roll REAL NOT NULL DEFAULT 0.0,
    roll_dir_back REAL NOT NULL DEFAULT 0.33,
    roll_dir_left REAL NOT NULL DEFAULT 0.33,
    roll_dir_right REAL NOT NULL DEFAULT 0.33,
    shield_turtle REAL NOT NULL DEFAULT 0.0,
    parry_spam REAL NOT NULL DEFAULT 0.0,
    backstab_fish REAL NOT NULL DEFAULT 0.0,
    estus_panic REAL NOT NULL DEFAULT 0.0,
    ranged_kite REAL NOT NULL DEFAULT 0.0,
    spell_spam REAL NOT NULL DEFAULT 0.0,
    throwable_spam REAL NOT NULL DEFAULT 0.0,
    dmg_physical REAL NOT NULL DEFAULT 0.0,
    dmg_fire REAL NOT NULL DEFAULT 0.0,
    dmg_lightning REAL NOT NULL DEFAULT 0.0,
    dmg_dark REAL NOT NULL DEFAULT 0.0,
    dmg_magic REAL NOT NULL DEFAULT 0.0,
    dmg_bleed REAL NOT NULL DEFAULT 0.0,
    dmg_frost REAL NOT NULL DEFAULT 0.0,
    combat_seconds REAL NOT NULL DEFAULT 0.0,
    updated_at INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE IF NOT EXISTS boss_profiles (
    boss_id INTEGER PRIMARY KEY,
    boss_name TEXT NOT NULL,
    attempts INTEGER NOT NULL DEFAULT 0,
    panic_roll REAL NOT NULL DEFAULT 0.0,
    roll_dir_back REAL NOT NULL DEFAULT 0.33,
    roll_dir_left REAL NOT NULL DEFAULT 0.33,
    roll_dir_right REAL NOT NULL DEFAULT 0.33,
    shield_turtle REAL NOT NULL DEFAULT 0.0,
    parry_spam REAL NOT NULL DEFAULT 0.0,
    backstab_fish REAL NOT NULL DEFAULT 0.0,
    estus_panic REAL NOT NULL DEFAULT 0.0,
    ranged_kite REAL NOT NULL DEFAULT 0.0,
    spell_spam REAL NOT NULL DEFAULT 0.0,
    throwable_spam REAL NOT NULL DEFAULT 0.0,
    dmg_physical REAL NOT NULL DEFAULT 0.0,
    dmg_fire REAL NOT NULL DEFAULT 0.0,
    dmg_lightning REAL NOT NULL DEFAULT 0.0,
    dmg_dark REAL NOT NULL DEFAULT 0.0,
    dmg_magic REAL NOT NULL DEFAULT 0.0,
    dmg_bleed REAL NOT NULL DEFAULT 0.0,
    dmg_frost REAL NOT NULL DEFAULT 0.0,
    updated_at INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE IF NOT EXISTS nemeses (
    nemesis_key TEXT PRIMARY KEY,
    map_id INTEGER NOT NULL,
    block_id INTEGER NOT NULL,
    npc_param_id INTEGER NOT NULL,
    spawn_x REAL NOT NULL,
    spawn_y REAL NOT NULL,
    spawn_z REAL NOT NULL,
    display_name TEXT NOT NULL,
    title TEXT NOT NULL,
    rank INTEGER NOT NULL DEFAULT 1,
    kills_on_player INTEGER NOT NULL DEFAULT 1,
    traits_json TEXT NOT NULL,
    counter_damage_type TEXT NOT NULL,
    counter_style_metric TEXT NOT NULL,
    affixes_json TEXT NOT NULL DEFAULT '[]',
    archetype TEXT NOT NULL DEFAULT 'melee',
    spellblade_element TEXT NOT NULL DEFAULT 'fire',
    active INTEGER NOT NULL DEFAULT 1,
    created_at INTEGER NOT NULL,
    updated_at INTEGER NOT NULL
);

INSERT OR IGNORE INTO global_profile (id, updated_at) VALUES (1, 0);
)sql";

bool exec_sql(sqlite3* db, const char* sql, std::string& out_error) {
    char* err = nullptr;
    const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
        out_error = err ? err : sqlite3_errmsg(db);
        if (err) sqlite3_free(err);
        return false;
    }
    return true;
}

} // namespace

std::string make_character_db_filename(const std::string& character_name) {
    size_t b = 0;
    size_t e = character_name.size();
    while (b < e && std::isspace(static_cast<unsigned char>(character_name[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(character_name[e - 1]))) --e;
    if (b >= e) {
        return "living_curse_default.db";
    }
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = b; i < e; ++i) {
        h ^= static_cast<unsigned char>(character_name[i]);
        h *= 1099511628211ULL;
    }
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "living_curse_%016llx.db", static_cast<unsigned long long>(h));
    return std::string(buf);
}

Database::~Database() {
    close();
}

bool Database::open(const std::filesystem::path& db_path, std::string& out_error) {
    out_error.clear();
    close();

    std::error_code ec;
    if (db_path.has_parent_path()) {
        std::filesystem::create_directories(db_path.parent_path(), ec);
    }

    auto try_open_and_init = [&](bool& out_corrupt) -> bool {
        out_corrupt = false;
        const std::wstring wpath = db_path.wstring();
        const int rc = sqlite3_open16(wpath.c_str(), &db_);
        if (rc != SQLITE_OK) {
            out_corrupt = (rc == SQLITE_CORRUPT || rc == SQLITE_NOTADB);
            out_error = db_ ? sqlite3_errmsg(db_) : "sqlite3_open16 failed";
            close();
            return false;
        }
        sqlite3_busy_timeout(db_, 1000);

        // Quick integrity check so corrupt files are detected and recovered automatically
        sqlite3_stmt* chk = nullptr;
        const int chk_prep = sqlite3_prepare_v2(db_, "PRAGMA quick_check;", -1, &chk, nullptr);
        if (chk_prep == SQLITE_CORRUPT || chk_prep == SQLITE_NOTADB) {
            out_corrupt = true;
            out_error = sqlite3_errmsg(db_);
            close();
            return false;
        }
        if (chk_prep == SQLITE_OK && chk != nullptr) {
            const int step_rc = sqlite3_step(chk);
            if (step_rc == SQLITE_CORRUPT || step_rc == SQLITE_NOTADB) {
                out_corrupt = true;
            } else if (step_rc == SQLITE_ROW) {
                const auto* txt = sqlite3_column_text(chk, 0);
                if (txt == nullptr || std::string(reinterpret_cast<const char*>(txt)) != "ok") {
                    out_corrupt = true;
                }
            }
            sqlite3_finalize(chk);
            if (out_corrupt) {
                out_error = "sqlite quick_check failed";
                close();
                return false;
            }
        }

        if (!exec_sql(db_, kSchemaSql, out_error)) {
            const int err_code = sqlite3_errcode(db_);
            out_corrupt = (err_code == SQLITE_CORRUPT || err_code == SQLITE_NOTADB ||
                           out_error.find("not a database") != std::string::npos ||
                           out_error.find("malformed") != std::string::npos);
            close();
            return false;
        }

        // Backwards-compatible column migrations for older databases
        constexpr const char* kMigrations[] = {
            "ALTER TABLE global_profile ADD COLUMN spell_spam REAL NOT NULL DEFAULT 0.0;",
            "ALTER TABLE global_profile ADD COLUMN throwable_spam REAL NOT NULL DEFAULT 0.0;",
            "ALTER TABLE boss_profiles ADD COLUMN spell_spam REAL NOT NULL DEFAULT 0.0;",
            "ALTER TABLE boss_profiles ADD COLUMN throwable_spam REAL NOT NULL DEFAULT 0.0;",
            "ALTER TABLE nemeses ADD COLUMN affixes_json TEXT NOT NULL DEFAULT '[]';",
            "ALTER TABLE nemeses ADD COLUMN archetype TEXT NOT NULL DEFAULT 'melee';",
            "ALTER TABLE nemeses ADD COLUMN spellblade_element TEXT NOT NULL DEFAULT 'fire';"
        };
        for (const char* mig : kMigrations) {
            std::string mig_err;
            if (!exec_sql(db_, mig, mig_err)) {
                if (mig_err.find("duplicate column name") == std::string::npos) {
                    const int err_code = sqlite3_errcode(db_);
                    out_corrupt = (err_code == SQLITE_CORRUPT || err_code == SQLITE_NOTADB);
                    out_error = mig_err;
                    close();
                    return false;
                }
            }
        }
        return true;
    };

    bool corrupt = false;
    if (try_open_and_init(corrupt)) {
        return true;
    }

    if (corrupt && std::filesystem::exists(db_path, ec)) {
        std::filesystem::path corrupt_path = db_path;
        corrupt_path += L".corrupt";
        std::filesystem::remove(corrupt_path, ec);
        std::filesystem::rename(db_path, corrupt_path, ec);
        if (ec) {
            // Fall back to removing the corrupt DB if rename failed
            ec.clear();
            std::filesystem::remove(db_path, ec);
        }
        std::filesystem::path wal_path = db_path;
        wal_path += L"-wal";
        std::filesystem::path shm_path = db_path;
        shm_path += L"-shm";
        std::filesystem::remove(wal_path, ec);
        std::filesystem::remove(shm_path, ec);

        out_error.clear();
        bool retry_corrupt = false;
        return try_open_and_init(retry_corrupt);
    }

    return false;
}

void Database::close() noexcept {
    if (db_ != nullptr) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

CombatProfile Database::load_global_profile(std::string& out_error) const {
    out_error.clear();
    CombatProfile p{};
    if (!db_) {
        out_error = "database not open";
        return p;
    }

    constexpr const char* sql =
        "SELECT panic_roll, roll_dir_back, roll_dir_left, roll_dir_right, "
        "shield_turtle, parry_spam, backstab_fish, estus_panic, ranged_kite, "
        "dmg_physical, dmg_fire, dmg_lightning, dmg_dark, dmg_magic, dmg_bleed, dmg_frost, "
        "combat_seconds, updated_at, spell_spam, throwable_spam FROM global_profile WHERE id = 1;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        out_error = sqlite3_errmsg(db_);
        return p;
    }

    if (sqlite3_step(stmt) == SQLITE_ROW) {
        p.panic_roll = sqlite3_column_double(stmt, 0);
        p.roll_dir_back = sqlite3_column_double(stmt, 1);
        p.roll_dir_left = sqlite3_column_double(stmt, 2);
        p.roll_dir_right = sqlite3_column_double(stmt, 3);
        p.shield_turtle = sqlite3_column_double(stmt, 4);
        p.parry_spam = sqlite3_column_double(stmt, 5);
        p.backstab_fish = sqlite3_column_double(stmt, 6);
        p.estus_panic = sqlite3_column_double(stmt, 7);
        p.ranged_kite = sqlite3_column_double(stmt, 8);
        p.dmg_physical = sqlite3_column_double(stmt, 9);
        p.dmg_fire = sqlite3_column_double(stmt, 10);
        p.dmg_lightning = sqlite3_column_double(stmt, 11);
        p.dmg_dark = sqlite3_column_double(stmt, 12);
        p.dmg_magic = sqlite3_column_double(stmt, 13);
        p.dmg_bleed = sqlite3_column_double(stmt, 14);
        p.dmg_frost = sqlite3_column_double(stmt, 15);
        p.combat_seconds = sqlite3_column_double(stmt, 16);
        p.updated_at = sqlite3_column_int64(stmt, 17);
        p.spell_spam = sqlite3_column_double(stmt, 18);
        p.throwable_spam = sqlite3_column_double(stmt, 19);
    }

    sqlite3_finalize(stmt);
    return p;
}

bool Database::save_global_profile(const CombatProfile& p, std::string& out_error) {
    out_error.clear();
    if (!db_) {
        out_error = "database not open";
        return false;
    }

    constexpr const char* sql =
        "INSERT OR REPLACE INTO global_profile ("
        "id, panic_roll, roll_dir_back, roll_dir_left, roll_dir_right, "
        "shield_turtle, parry_spam, backstab_fish, estus_panic, ranged_kite, "
        "dmg_physical, dmg_fire, dmg_lightning, dmg_dark, dmg_magic, dmg_bleed, dmg_frost, "
        "combat_seconds, updated_at, spell_spam, throwable_spam"
        ") VALUES (1, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        out_error = sqlite3_errmsg(db_);
        return false;
    }

    sqlite3_bind_double(stmt, 1, p.panic_roll);
    sqlite3_bind_double(stmt, 2, p.roll_dir_back);
    sqlite3_bind_double(stmt, 3, p.roll_dir_left);
    sqlite3_bind_double(stmt, 4, p.roll_dir_right);
    sqlite3_bind_double(stmt, 5, p.shield_turtle);
    sqlite3_bind_double(stmt, 6, p.parry_spam);
    sqlite3_bind_double(stmt, 7, p.backstab_fish);
    sqlite3_bind_double(stmt, 8, p.estus_panic);
    sqlite3_bind_double(stmt, 9, p.ranged_kite);
    sqlite3_bind_double(stmt, 10, p.dmg_physical);
    sqlite3_bind_double(stmt, 11, p.dmg_fire);
    sqlite3_bind_double(stmt, 12, p.dmg_lightning);
    sqlite3_bind_double(stmt, 13, p.dmg_dark);
    sqlite3_bind_double(stmt, 14, p.dmg_magic);
    sqlite3_bind_double(stmt, 15, p.dmg_bleed);
    sqlite3_bind_double(stmt, 16, p.dmg_frost);
    sqlite3_bind_double(stmt, 17, p.combat_seconds);
    sqlite3_bind_int64(stmt, 18, p.updated_at);
    sqlite3_bind_double(stmt, 19, p.spell_spam);
    sqlite3_bind_double(stmt, 20, p.throwable_spam);

    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        out_error = sqlite3_errmsg(db_);
        return false;
    }
    return true;
}

std::unordered_map<int32_t, BossProfile> Database::load_all_boss_profiles(std::string& out_error) const {
    out_error.clear();
    std::unordered_map<int32_t, BossProfile> result;
    if (!db_) {
        out_error = "database not open";
        return result;
    }

    constexpr const char* sql =
        "SELECT boss_id, boss_name, attempts, panic_roll, roll_dir_back, roll_dir_left, roll_dir_right, "
        "shield_turtle, parry_spam, backstab_fish, estus_panic, ranged_kite, "
        "dmg_physical, dmg_fire, dmg_lightning, dmg_dark, dmg_magic, dmg_bleed, dmg_frost, updated_at, "
        "spell_spam, throwable_spam FROM boss_profiles;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        out_error = sqlite3_errmsg(db_);
        return result;
    }

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        BossProfile bp{};
        bp.boss_id = sqlite3_column_int(stmt, 0);
        const auto* nm = sqlite3_column_text(stmt, 1);
        bp.boss_name = nm ? reinterpret_cast<const char*>(nm) : "";
        bp.attempts = sqlite3_column_int(stmt, 2);
        bp.profile.panic_roll = sqlite3_column_double(stmt, 3);
        bp.profile.roll_dir_back = sqlite3_column_double(stmt, 4);
        bp.profile.roll_dir_left = sqlite3_column_double(stmt, 5);
        bp.profile.roll_dir_right = sqlite3_column_double(stmt, 6);
        bp.profile.shield_turtle = sqlite3_column_double(stmt, 7);
        bp.profile.parry_spam = sqlite3_column_double(stmt, 8);
        bp.profile.backstab_fish = sqlite3_column_double(stmt, 9);
        bp.profile.estus_panic = sqlite3_column_double(stmt, 10);
        bp.profile.ranged_kite = sqlite3_column_double(stmt, 11);
        bp.profile.dmg_physical = sqlite3_column_double(stmt, 12);
        bp.profile.dmg_fire = sqlite3_column_double(stmt, 13);
        bp.profile.dmg_lightning = sqlite3_column_double(stmt, 14);
        bp.profile.dmg_dark = sqlite3_column_double(stmt, 15);
        bp.profile.dmg_magic = sqlite3_column_double(stmt, 16);
        bp.profile.dmg_bleed = sqlite3_column_double(stmt, 17);
        bp.profile.dmg_frost = sqlite3_column_double(stmt, 18);
        bp.profile.updated_at = sqlite3_column_int64(stmt, 19);
        bp.profile.spell_spam = sqlite3_column_double(stmt, 20);
        bp.profile.throwable_spam = sqlite3_column_double(stmt, 21);
        result[bp.boss_id] = std::move(bp);
    }

    sqlite3_finalize(stmt);
    return result;
}

bool Database::save_boss_profile(const BossProfile& bp, std::string& out_error) {
    out_error.clear();
    if (!db_) {
        out_error = "database not open";
        return false;
    }

    constexpr const char* sql =
        "INSERT OR REPLACE INTO boss_profiles ("
        "boss_id, boss_name, attempts, panic_roll, roll_dir_back, roll_dir_left, roll_dir_right, "
        "shield_turtle, parry_spam, backstab_fish, estus_panic, ranged_kite, "
        "dmg_physical, dmg_fire, dmg_lightning, dmg_dark, dmg_magic, dmg_bleed, dmg_frost, updated_at, "
        "spell_spam, throwable_spam"
        ") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        out_error = sqlite3_errmsg(db_);
        return false;
    }

    const auto& p = bp.profile;
    sqlite3_bind_int(stmt, 1, bp.boss_id);
    sqlite3_bind_text(stmt, 2, bp.boss_name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, bp.attempts);
    sqlite3_bind_double(stmt, 4, p.panic_roll);
    sqlite3_bind_double(stmt, 5, p.roll_dir_back);
    sqlite3_bind_double(stmt, 6, p.roll_dir_left);
    sqlite3_bind_double(stmt, 7, p.roll_dir_right);
    sqlite3_bind_double(stmt, 8, p.shield_turtle);
    sqlite3_bind_double(stmt, 9, p.parry_spam);
    sqlite3_bind_double(stmt, 10, p.backstab_fish);
    sqlite3_bind_double(stmt, 11, p.estus_panic);
    sqlite3_bind_double(stmt, 12, p.ranged_kite);
    sqlite3_bind_double(stmt, 13, p.dmg_physical);
    sqlite3_bind_double(stmt, 14, p.dmg_fire);
    sqlite3_bind_double(stmt, 15, p.dmg_lightning);
    sqlite3_bind_double(stmt, 16, p.dmg_dark);
    sqlite3_bind_double(stmt, 17, p.dmg_magic);
    sqlite3_bind_double(stmt, 18, p.dmg_bleed);
    sqlite3_bind_double(stmt, 19, p.dmg_frost);
    sqlite3_bind_int64(stmt, 20, p.updated_at);
    sqlite3_bind_double(stmt, 21, p.spell_spam);
    sqlite3_bind_double(stmt, 22, p.throwable_spam);

    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        out_error = sqlite3_errmsg(db_);
        return false;
    }
    return true;
}

bool Database::clear_all(std::string& out_error) {
    out_error.clear();
    if (!db_) {
        out_error = "database not open";
        return false;
    }
    return exec_sql(
        db_,
        "DELETE FROM boss_profiles; DELETE FROM nemeses; DELETE FROM global_profile; "
        "INSERT INTO global_profile (id, updated_at) VALUES (1, 0);",
        out_error);
}

std::vector<NemesisRecord> Database::load_all_nemeses(std::string& out_error) const {
    out_error.clear();
    std::vector<NemesisRecord> result;
    if (!db_) {
        out_error = "database not open";
        return result;
    }

    constexpr const char* sql =
        "SELECT nemesis_key, map_id, block_id, npc_param_id, spawn_x, spawn_y, spawn_z, "
        "display_name, title, rank, kills_on_player, traits_json, counter_damage_type, "
        "counter_style_metric, active, created_at, updated_at, "
        "affixes_json, archetype, spellblade_element FROM nemeses;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        out_error = sqlite3_errmsg(db_);
        return result;
    }

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        NemesisRecord rec{};
        auto txt = [&](int col) -> std::string {
            const auto* p = sqlite3_column_text(stmt, col);
            return p ? reinterpret_cast<const char*>(p) : "";
        };
        rec.nemesis_key = txt(0);
        rec.map_id = sqlite3_column_int(stmt, 1);
        rec.block_id = sqlite3_column_int(stmt, 2);
        rec.npc_param_id = sqlite3_column_int(stmt, 3);
        rec.spawn_x = static_cast<float>(sqlite3_column_double(stmt, 4));
        rec.spawn_y = static_cast<float>(sqlite3_column_double(stmt, 5));
        rec.spawn_z = static_cast<float>(sqlite3_column_double(stmt, 6));
        rec.display_name = txt(7);
        rec.title = txt(8);
        rec.rank = sqlite3_column_int(stmt, 9);
        rec.kills_on_player = sqlite3_column_int(stmt, 10);
        const std::string traits_raw = txt(11);
        try {
            const auto arr = nlohmann::json::parse(traits_raw);
            if (arr.is_array()) {
                for (const auto& item : arr) {
                    if (item.is_string()) {
                        rec.traits.push_back(nemesis_trait_from_string(item.get<std::string>()));
                    }
                }
            }
        } catch (...) {
        }
        rec.counter_damage_type = txt(12);
        rec.counter_style_metric = txt(13);
        rec.active = (sqlite3_column_int(stmt, 14) != 0);
        rec.created_at = sqlite3_column_int64(stmt, 15);
        rec.updated_at = sqlite3_column_int64(stmt, 16);
        const std::string affixes_raw = txt(17);
        try {
            const auto arr = nlohmann::json::parse(affixes_raw);
            if (arr.is_array()) {
                for (const auto& item : arr) {
                    if (item.is_string()) {
                        rec.affixes.push_back(affix_from_string(item.get<std::string>()));
                    }
                }
            }
        } catch (...) {
        }
        rec.is_spellblade = (txt(18) == "spellblade");
        const std::string sb_el = txt(19);
        if (sb_el == "magic") rec.spellblade_element = DamageType::Magic;
        else if (sb_el == "lightning") rec.spellblade_element = DamageType::Lightning;
        else if (sb_el == "dark") rec.spellblade_element = DamageType::Dark;
        else rec.spellblade_element = DamageType::Fire;
        result.push_back(std::move(rec));
    }

    sqlite3_finalize(stmt);
    return result;
}

bool Database::save_nemesis(const NemesisRecord& rec, std::string& out_error) {
    out_error.clear();
    if (!db_) {
        out_error = "database not open";
        return false;
    }

    nlohmann::json traits_arr = nlohmann::json::array();
    for (const auto t : rec.traits) {
        traits_arr.push_back(to_string(t));
    }
    const std::string traits_json = traits_arr.dump();

    nlohmann::json affixes_arr = nlohmann::json::array();
    for (const auto a : rec.affixes) {
        affixes_arr.push_back(to_string(a));
    }
    const std::string affixes_json = affixes_arr.dump();
    const char* archetype_str = rec.is_spellblade ? "spellblade" : "melee";
    const char* sb_elem_str = to_string(rec.spellblade_element);

    constexpr const char* sql =
        "INSERT OR REPLACE INTO nemeses ("
        "nemesis_key, map_id, block_id, npc_param_id, spawn_x, spawn_y, spawn_z, "
        "display_name, title, rank, kills_on_player, traits_json, counter_damage_type, "
        "counter_style_metric, active, created_at, updated_at, affixes_json, archetype, spellblade_element"
        ") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        out_error = sqlite3_errmsg(db_);
        return false;
    }

    sqlite3_bind_text(stmt, 1, rec.nemesis_key.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, rec.map_id);
    sqlite3_bind_int(stmt, 3, rec.block_id);
    sqlite3_bind_int(stmt, 4, rec.npc_param_id);
    sqlite3_bind_double(stmt, 5, rec.spawn_x);
    sqlite3_bind_double(stmt, 6, rec.spawn_y);
    sqlite3_bind_double(stmt, 7, rec.spawn_z);
    sqlite3_bind_text(stmt, 8, rec.display_name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 9, rec.title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 10, rec.rank);
    sqlite3_bind_int(stmt, 11, rec.kills_on_player);
    sqlite3_bind_text(stmt, 12, traits_json.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 13, rec.counter_damage_type.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 14, rec.counter_style_metric.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 15, rec.active ? 1 : 0);
    sqlite3_bind_int64(stmt, 16, rec.created_at);
    sqlite3_bind_int64(stmt, 17, rec.updated_at);
    sqlite3_bind_text(stmt, 18, affixes_json.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 19, archetype_str, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 20, sb_elem_str, -1, SQLITE_STATIC);

    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        out_error = sqlite3_errmsg(db_);
        return false;
    }
    return true;
}

bool Database::delete_nemesis(const std::string& nemesis_key, std::string& out_error) {
    out_error.clear();
    if (!db_) {
        out_error = "database not open";
        return false;
    }
    constexpr const char* sql = "DELETE FROM nemeses WHERE nemesis_key = ?;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        out_error = sqlite3_errmsg(db_);
        return false;
    }
    sqlite3_bind_text(stmt, 1, nemesis_key.c_str(), -1, SQLITE_TRANSIENT);
    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        out_error = sqlite3_errmsg(db_);
        return false;
    }
    return true;
}

} // namespace lc::core

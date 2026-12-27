#pragma once

#include "lc/core/nemesis.hpp"
#include "lc/core/profiler.hpp"

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

struct sqlite3;

namespace lc::core {

std::string make_character_db_filename(const std::string& character_name);

class Database {
public:
    Database() = default;
    ~Database();

    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    bool open(const std::filesystem::path& db_path, std::string& out_error);
    void close() noexcept;
    bool is_open() const noexcept { return db_ != nullptr; }

    CombatProfile load_global_profile(std::string& out_error) const;
    bool save_global_profile(const CombatProfile& p, std::string& out_error);

    std::unordered_map<int32_t, BossProfile> load_all_boss_profiles(std::string& out_error) const;
    bool save_boss_profile(const BossProfile& bp, std::string& out_error);

    std::vector<NemesisRecord> load_all_nemeses(std::string& out_error) const;
    bool save_nemesis(const NemesisRecord& rec, std::string& out_error);
    bool delete_nemesis(const std::string& nemesis_key, std::string& out_error);

    bool clear_all(std::string& out_error);

protected:
    sqlite3* db_ = nullptr;
};

} // namespace lc::core

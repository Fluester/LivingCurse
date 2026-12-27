#pragma once

#include <filesystem>
#include <string>

namespace lc::core {

struct Config {
    // [General]
    std::string language = "en";
    std::string preset = "Nightmare";
    bool enable_test_ipc = false;

    // [Modules] (unified single-preset experience)
    bool adaptive_ai_level_a = true;
    bool adaptive_ai_level_b_lua = false;
    bool nemesis_system = true;
    bool ai_director = true;
    bool eclipse_events = true;
    bool blood_bond = true;
    bool anti_cheese = true;
    bool affixes = true;
    bool gear_rework = true;
    bool stat_scaling_overhaul = true;
    bool enemy_scaling = true;
    bool cursed_surge = true;
    bool audio_cues = true;
    bool boss_adaptation_banner = true;

    // [Tuning] (locked unified tuning)
    double adaptation_speed = 1.50;
    double decay_rate = 0.60;
    double max_elem_resist_cap = 0.50;
    double max_phys_resist_cap = 0.30;
    double heat_gain_rate = 1.40;
    double nemesis_max_scale = 1.20;
    double audio_volume = 0.60;
    bool relax_runpast_after_boss_attempt = false;
};

void apply_preset(Config& cfg);
void clamp_safety_limits(Config& cfg) noexcept;
Config load_config_from_file(const std::filesystem::path& path);
bool save_config_to_file(const std::filesystem::path& path, const Config& cfg);

} // namespace lc::core

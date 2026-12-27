#include "lc/core/config.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <mini/ini.h>

namespace lc::core {

namespace {

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool parse_bool(const std::string& raw, bool fallback) {
    const std::string val = to_lower(raw);
    if (val == "true" || val == "1" || val == "yes" || val == "on") {
        return true;
    }
    if (val == "false" || val == "0" || val == "no" || val == "off") {
        return false;
    }
    return fallback;
}

double parse_double(const std::string& raw, double fallback) {
    if (raw.empty()) {
        return fallback;
    }
    char* end = nullptr;
    const double parsed = std::strtod(raw.c_str(), &end);
    if (end == raw.c_str()) {
        return fallback;
    }
    return parsed;
}

void read_string(const mINI::INIStructure& ini, const char* section, const char* key, std::string& out) {
    if (ini.has(section) && ini.get(section).has(key)) {
        const std::string& val = ini.get(section).get(key);
        if (!val.empty()) {
            out = val;
        }
    }
}

void read_bool(const mINI::INIStructure& ini, const char* section, const char* key, bool& out) {
    if (ini.has(section) && ini.get(section).has(key)) {
        out = parse_bool(ini.get(section).get(key), out);
    }
}

void read_double(const mINI::INIStructure& ini, const char* section, const char* key, double& out) {
    if (ini.has(section) && ini.get(section).has(key)) {
        out = parse_double(ini.get(section).get(key), out);
    }
}

} // namespace

void apply_preset(Config& cfg) {
    // unified single-preset experience
    cfg.preset = "Nightmare";
    cfg.adaptation_speed = 1.50;
    cfg.decay_rate = 0.60;
    cfg.max_elem_resist_cap = 0.50;
    cfg.max_phys_resist_cap = 0.30;
    cfg.heat_gain_rate = 1.40;
    cfg.audio_volume = 0.60;
    cfg.relax_runpast_after_boss_attempt = false;
    clamp_safety_limits(cfg);
}

void clamp_safety_limits(Config& cfg) noexcept {
    cfg.language = "en"; // English-only mod
    cfg.preset = "Nightmare";

    // Force all core gameplay modules on in the unified experience
    cfg.adaptive_ai_level_a = true;
    cfg.nemesis_system = true;
    cfg.ai_director = true;
    cfg.eclipse_events = true;
    cfg.blood_bond = true;
    cfg.anti_cheese = true;
    cfg.affixes = true;
    cfg.gear_rework = true;
    cfg.stat_scaling_overhaul = true;
    cfg.enemy_scaling = true;
    cfg.cursed_surge = true;
    cfg.audio_cues = true;
    cfg.boss_adaptation_banner = true;

    cfg.adaptation_speed = std::clamp(cfg.adaptation_speed, 0.1, 3.0);
    cfg.decay_rate = std::clamp(cfg.decay_rate, 0.0, 5.0);
    cfg.max_elem_resist_cap = std::clamp(cfg.max_elem_resist_cap, 0.0, 0.50);
    cfg.max_phys_resist_cap = std::clamp(cfg.max_phys_resist_cap, 0.0, 0.30);
    cfg.heat_gain_rate = std::clamp(cfg.heat_gain_rate, 0.0, 3.0);
    cfg.nemesis_max_scale = std::clamp(cfg.nemesis_max_scale, 1.0, 1.20);
    cfg.audio_volume = std::clamp(cfg.audio_volume, 0.0, 1.0);
}

Config load_config_from_file(const std::filesystem::path& path) {
    Config cfg{};
    apply_preset(cfg);

    // Open via std::filesystem::path directly so non-ASCII/Unicode Windows paths work.
    std::ifstream in(path);
    if (!in.is_open()) {
        return cfg;
    }

    auto trim = [](std::string s) -> std::string {
        size_t b = 0;
        while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
        size_t e = s.size();
        while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
        return s.substr(b, e - b);
    };

    mINI::INIStructure ini;
    std::string section;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        // Strip UTF-8 BOM on first line if present
        if (line.size() >= 3 &&
            static_cast<unsigned char>(line[0]) == 0xEF &&
            static_cast<unsigned char>(line[1]) == 0xBB &&
            static_cast<unsigned char>(line[2]) == 0xBF) {
            line.erase(0, 3);
        }
        line = trim(line);
        if (line.empty() || line[0] == ';' || line[0] == '#') {
            continue;
        }
        if (line.front() == '[' && line.back() == ']') {
            section = trim(line.substr(1, line.size() - 2));
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos || section.empty()) {
            continue;
        }
        const std::string key = trim(line.substr(0, eq));
        std::string val = line.substr(eq + 1);
        const size_t comment_pos = val.find_first_of(";#");
        if (comment_pos != std::string::npos) {
            val = val.substr(0, comment_pos);
        }
        val = trim(val);
        if (!key.empty()) {
            ini[section][key] = val;
        }
    }

    // Legacy INI preset/language/F8 module toggle keys are intentionally ignored
    // so existing players cleanly inherit the unified preset.
    (void)&read_string;
    read_bool(ini, "General", "enable_test_ipc", cfg.enable_test_ipc);
    read_bool(ini, "Modules", "adaptive_ai_level_b_lua", cfg.adaptive_ai_level_b_lua);
    read_double(ini, "Tuning", "audio_volume", cfg.audio_volume);

    clamp_safety_limits(cfg);
    return cfg;
}

bool save_config_to_file(const std::filesystem::path& path, const Config& cfg) {
    Config safe = cfg;
    clamp_safety_limits(safe);

    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }

    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }

    auto fmt_bool = [](bool b) -> const char* { return b ? "true" : "false"; };

    out << std::fixed << std::setprecision(2);
    out << "[General]\n";
    out << "language = " << safe.language << "\n";
    out << "preset = " << safe.preset << "\n";
    out << "enable_test_ipc = " << fmt_bool(safe.enable_test_ipc) << "\n\n";

    out << "[Modules]\n";
    out << "adaptive_ai_level_a = " << fmt_bool(safe.adaptive_ai_level_a) << "\n";
    out << "adaptive_ai_level_b_lua = " << fmt_bool(safe.adaptive_ai_level_b_lua) << "\n";
    out << "nemesis_system = " << fmt_bool(safe.nemesis_system) << "\n";
    out << "ai_director = " << fmt_bool(safe.ai_director) << "\n";
    out << "eclipse_events = " << fmt_bool(safe.eclipse_events) << "\n";
    out << "blood_bond = " << fmt_bool(safe.blood_bond) << "\n";
    out << "anti_cheese = " << fmt_bool(safe.anti_cheese) << "\n";
    out << "affixes = " << fmt_bool(safe.affixes) << "\n";
    out << "gear_rework = " << fmt_bool(safe.gear_rework) << "\n";
    out << "stat_scaling_overhaul = " << fmt_bool(safe.stat_scaling_overhaul) << "\n";
    out << "enemy_scaling = " << fmt_bool(safe.enemy_scaling) << "\n";
    out << "audio_cues = " << fmt_bool(safe.audio_cues) << "\n";
    out << "boss_adaptation_banner = " << fmt_bool(safe.boss_adaptation_banner) << "\n\n";

    out << "[Tuning]\n";
    out << "adaptation_speed = " << safe.adaptation_speed << "\n";
    out << "decay_rate = " << safe.decay_rate << "\n";
    out << "max_elem_resist_cap = " << safe.max_elem_resist_cap << "\n";
    out << "max_phys_resist_cap = " << safe.max_phys_resist_cap << "\n";
    out << "heat_gain_rate = " << safe.heat_gain_rate << "\n";
    out << "audio_volume = " << safe.audio_volume << "\n";
    out << "relax_runpast_after_boss_attempt = " << fmt_bool(safe.relax_runpast_after_boss_attempt) << "\n";

    out.flush();
    return out.good();
}

} // namespace lc::core

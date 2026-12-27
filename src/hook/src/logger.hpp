#pragma once

#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string_view>

#include <nlohmann/json.hpp>
#include <windows.h>

namespace lc::hook {

std::filesystem::path resolve_project_root(HMODULE self_module);

class JsonlLogger {
public:
    static JsonlLogger& instance();

    void init(const std::filesystem::path& log_path);
    void log(
        std::string_view level,
        std::string_view module,
        std::string_view event,
        const nlohmann::json& data = nlohmann::json::object());
    void flush();
    void flush_if_dirty();

private:
    JsonlLogger() = default;

    std::mutex mutex_;
    std::ofstream file_;
    std::chrono::steady_clock::time_point last_flush_{};
    bool dirty_{false};
};

} // namespace lc::hook

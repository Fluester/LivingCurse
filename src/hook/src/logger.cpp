#include "logger.hpp"

#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <string>

namespace lc::hook {

namespace {

std::string utc_timestamp_iso8601() {
    using namespace std::chrono;
    const auto now = system_clock::now();
    const auto ms = duration_cast<milliseconds>(now.time_since_epoch()) % 1000;
    const std::time_t tt = system_clock::to_time_t(now);
    std::tm utc_tm{};
    gmtime_s(&utc_tm, &tt);

    std::ostringstream oss;
    oss << std::put_time(&utc_tm, "%Y-%m-%dT%H:%M:%S")
        << '.' << std::setfill('0') << std::setw(3) << ms.count() << 'Z';
    return oss.str();
}

} // namespace

std::filesystem::path resolve_project_root(HMODULE self_module) {
    wchar_t module_path[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(self_module, module_path, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        const std::filesystem::path dll_dir = std::filesystem::path(module_path).parent_path();
        std::error_code ec;

        // 1. Standalone / installed layout: <GameDir>\LivingCurse\LivingCurse.Hook.dll
        if (std::filesystem::exists(dll_dir / L"config" / L"living_curse.ini", ec) ||
            std::filesystem::is_directory(dll_dir / L"config", ec)) {
            return dll_dir;
        }

        // 2. Dev / me3 layout: <RepoRoot>\build\<Config>\LivingCurse.Hook.dll
        std::filesystem::path dir = dll_dir;
        for (int depth = 0; depth < 4 && !dir.empty(); ++depth) {
            if (std::filesystem::exists(dir / L"living_curse.me3", ec) ||
                std::filesystem::exists(dir / L"env_config.json", ec) ||
                std::filesystem::exists(dir / L"config" / L"living_curse.ini", ec)) {
                return dir;
            }
            const auto parent = dir.parent_path();
            if (parent == dir) {
                break;
            }
            dir = parent;
        }

        // 3. Portable fallback: directory containing LivingCurse.Hook.dll
        return dll_dir;
    }

    std::error_code ec;
    return std::filesystem::current_path(ec);
}

JsonlLogger& JsonlLogger::instance() {
    // Heap-allocated leaky singleton so process-exit teardown never destroys mutex/stream.
    static auto* inst = new JsonlLogger();
    return *inst;
}

void JsonlLogger::init(const std::filesystem::path& log_path) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (file_.is_open()) {
        return;
    }

    std::error_code ec;
    if (log_path.has_parent_path()) {
        std::filesystem::create_directories(log_path.parent_path(), ec);
    }

    try {
        file_.open(log_path, std::ios::out | std::ios::app | std::ios::binary);
    } catch (...) {
        file_.close();
    }
}

void JsonlLogger::log(
    std::string_view level,
    std::string_view module,
    std::string_view event,
    const nlohmann::json& data) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!file_.is_open()) {
        return;
    }

    nlohmann::json entry = {
        {"ts", utc_timestamp_iso8601()},
        {"level", level},
        {"module", module},
        {"event", event},
        {"data", data.is_null() ? nlohmann::json::object() : data}
    };

    try {
        const std::string line = entry.dump();
        file_.write(line.data(), static_cast<std::streamsize>(line.size()));
        file_.put('\n');
        dirty_ = true;

        const bool urgent = (level == "WARN" || level == "ERROR" || level == "CRITICAL");
        const auto now = std::chrono::steady_clock::now();
        if (urgent || last_flush_.time_since_epoch().count() == 0 ||
            (now - last_flush_) >= std::chrono::milliseconds(500)) {
            file_.flush();
            dirty_ = false;
            last_flush_ = now;
        }
    } catch (...) {
        // Never let logging throw across game boundaries.
    }
}

void JsonlLogger::flush() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (file_.is_open()) {
        try {
            file_.flush();
            dirty_ = false;
            last_flush_ = std::chrono::steady_clock::now();
        } catch (...) {
        }
    }
}

void JsonlLogger::flush_if_dirty() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (file_.is_open() && dirty_) {
        const auto now = std::chrono::steady_clock::now();
        if (last_flush_.time_since_epoch().count() == 0 ||
            (now - last_flush_) >= std::chrono::milliseconds(500)) {
            try {
                file_.flush();
                dirty_ = false;
                last_flush_ = now;
            } catch (...) {
            }
        }
    }
}

} // namespace lc::hook

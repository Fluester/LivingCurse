#include "ipc_poller.hpp"
#include "logger.hpp"
#include "lua_bridge.hpp"
#include "overlay.hpp"
#include "test_input.hpp"

#include "lc/core/ipc.hpp"

#include <fstream>
#include <sstream>

namespace lc::hook {

void poll_ipc_commands(
    const std::filesystem::path& ipc_file,
    const lc::core::WorldStateSnapshot& snapshot,
    AdaptationRuntime& runtime,
    NemesisRuntime& nemesis_runtime,
    DirectorRuntime& director_runtime) {
    std::error_code ec;
    if (!std::filesystem::exists(ipc_file, ec)) {
        return;
    }

    std::string content;
    {
        std::ifstream in(ipc_file);
        if (!in.is_open()) {
            return;
        }
        std::ostringstream oss;
        oss << in.rdbuf();
        content = oss.str();
    }

    // Remove immediately after reading so commands run at most once.
    std::filesystem::remove(ipc_file, ec);

    std::string err;
    const auto commands = lc::core::parse_ipc_commands(content, err);
    if (!err.empty()) {
        JsonlLogger::instance().log("WARN", "IPC", "parse_error", {{"error", err}});
        return;
    }

    for (const auto& cmd : commands) {
        switch (cmd.type) {
            case lc::core::IpcCommandType::DumpState: {
                JsonlLogger::instance().log("INFO", "IPC", "state_dump", lc::core::snapshot_to_json(snapshot));
                JsonlLogger::instance().log("INFO", "IPC", "command_executed", {{"command", cmd.raw_name}});
                JsonlLogger::instance().flush();
                break;
            }
            case lc::core::IpcCommandType::CaptureScreenshot: {
                std::filesystem::path shot_path = ipc_file.parent_path().parent_path() / L"logs" / L"screenshot.bmp";
                if (cmd.args.contains("path") && cmd.args["path"].is_string()) {
                    shot_path = cmd.args["path"].get<std::string>();
                }
                request_screenshot(shot_path);
                JsonlLogger::instance().log("INFO", "IPC", "command_executed", {
                    {"command", cmd.raw_name},
                    {"path", shot_path.string()}
                });
                break;
            }
            case lc::core::IpcCommandType::SendGamepad: {
                const uint16_t buttons = cmd.args.value("buttons", static_cast<uint16_t>(0x1000));
                const int16_t lx = cmd.args.value("lx", static_cast<int16_t>(0));
                const int16_t ly = cmd.args.value("ly", static_cast<int16_t>(0));
                const uint32_t duration_ms = cmd.args.value("duration_ms", static_cast<uint32_t>(150));
                inject_gamepad_pulse(buttons, lx, ly, duration_ms);
                JsonlLogger::instance().log("INFO", "IPC", "command_executed", {
                    {"command", cmd.raw_name},
                    {"buttons", buttons},
                    {"duration_ms", duration_ms}
                });
                break;
            }
            case lc::core::IpcCommandType::SetProfileMetric: {
                const std::string metric = cmd.args.value("metric", std::string{});
                const double value = cmd.args.value("value", 0.0);
                const int32_t boss_id = cmd.args.value("boss_id", 0);
                const bool ok = runtime.set_profile_metric(metric, value, boss_id);
                JsonlLogger::instance().log(ok ? "INFO" : "WARN", "IPC", "command_executed", {
                    {"command", cmd.raw_name},
                    {"metric", metric},
                    {"value", value},
                    {"boss_id", boss_id},
                    {"ok", ok}
                });
                break;
            }
            case lc::core::IpcCommandType::ClearDb: {
                nemesis_runtime.clear();
                director_runtime.reset();
                runtime.clear_db();
                JsonlLogger::instance().log("INFO", "IPC", "command_executed", {
                    {"command", cmd.raw_name},
                    {"ok", true}
                });
                break;
            }
            case lc::core::IpcCommandType::PromoteNearestNemesis: {
                BannerState b{};
                const bool ok = nemesis_runtime.promote_nearest_hostile(
                    snapshot, get_overlay_config(), runtime.database(), runtime.global_profile_copy(), b);
                if (ok) {
                    runtime.set_banner(b);
                }
                JsonlLogger::instance().log(ok ? "INFO" : "WARN", "IPC", "command_executed", {
                    {"command", cmd.raw_name},
                    {"ok", ok}
                });
                break;
            }
            case lc::core::IpcCommandType::KillNearestNemesis: {
                const bool ok = nemesis_runtime.kill_nearest_nemesis(snapshot);
                JsonlLogger::instance().log(ok ? "INFO" : "WARN", "IPC", "command_executed", {
                    {"command", cmd.raw_name},
                    {"ok", ok}
                });
                break;
            }
            case lc::core::IpcCommandType::KillNearestHostile: {
                const bool ok = director_runtime.ipc_kill_nearest_hostile(snapshot);
                JsonlLogger::instance().log(ok ? "INFO" : "WARN", "IPC", "command_executed", {
                    {"command", cmd.raw_name},
                    {"ok", ok}
                });
                break;
            }
            case lc::core::IpcCommandType::TriggerEclipse: {
                const std::string type_name = cmd.args.value("type", std::string{"blood_moon"});
                BannerState b{};
                const bool ok = director_runtime.ipc_trigger_eclipse(type_name, snapshot, get_overlay_config(), b);
                if (ok) {
                    runtime.set_banner(b);
                }
                JsonlLogger::instance().log(ok ? "INFO" : "WARN", "IPC", "command_executed", {
                    {"command", cmd.raw_name},
                    {"type", type_name},
                    {"blocked_safe_zone", lc::core::is_safe_zone(snapshot)},
                    {"ok", ok}
                });
                break;
            }
            case lc::core::IpcCommandType::SetHeat: {
                const double value = cmd.args.value("value", 0.0);
                const bool ok = director_runtime.ipc_set_heat(value, snapshot);
                JsonlLogger::instance().log(ok ? "INFO" : "WARN", "IPC", "command_executed", {
                    {"command", cmd.raw_name},
                    {"value", value},
                    {"blocked_safe_zone", lc::core::is_safe_zone(snapshot)},
                    {"ok", ok}
                });
                break;
            }
            case lc::core::IpcCommandType::ProbeLuaBridge: {
                LuaBridge::instance().request_probe();
                JsonlLogger::instance().log("INFO", "IPC", "command_executed", {
                    {"command", cmd.raw_name},
                    {"requested", true}
                });
                break;
            }
            case lc::core::IpcCommandType::Unknown:
            default: {
                JsonlLogger::instance().log("WARN", "IPC", "unknown_command", {{"command", cmd.raw_name}});
                break;
            }
        }
    }
}

} // namespace lc::hook

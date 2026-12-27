#include "lc/core/ipc.hpp"

namespace lc::core {

IpcCommandType parse_ipc_command_type(const std::string& name) noexcept {
    if (name == "set_profile_metric") return IpcCommandType::SetProfileMetric;
    if (name == "trigger_eclipse") return IpcCommandType::TriggerEclipse;
    if (name == "set_heat") return IpcCommandType::SetHeat;
    if (name == "toggle_debug_overlay") return IpcCommandType::Unknown;
    if (name == "dump_state") return IpcCommandType::DumpState;
    if (name == "clear_db") return IpcCommandType::ClearDb;
    if (name == "capture_screenshot") return IpcCommandType::CaptureScreenshot;
    if (name == "send_gamepad") return IpcCommandType::SendGamepad;
    if (name == "promote_nearest_nemesis") return IpcCommandType::PromoteNearestNemesis;
    if (name == "kill_nearest_nemesis") return IpcCommandType::KillNearestNemesis;
    if (name == "kill_nearest_hostile") return IpcCommandType::KillNearestHostile;
    if (name == "toggle_config_menu") return IpcCommandType::Unknown;
    if (name == "probe_lua_bridge") return IpcCommandType::ProbeLuaBridge;
    return IpcCommandType::Unknown;
}

namespace {

bool parse_single_command(const nlohmann::json& obj, IpcCommand& out, std::string& out_error) {
    if (!obj.is_object()) {
        out_error = "IPC command entry must be a JSON object";
        return false;
    }
    if (!obj.contains("command") || !obj["command"].is_string()) {
        out_error = "IPC command object missing string field 'command'";
        return false;
    }

    out.raw_name = obj["command"].get<std::string>();
    out.type = parse_ipc_command_type(out.raw_name);
    if (obj.contains("args") && obj["args"].is_object()) {
        out.args = obj["args"];
    } else {
        out.args = nlohmann::json::object();
    }
    return true;
}

} // namespace

std::vector<IpcCommand> parse_ipc_commands(const std::string& json_text, std::string& out_error) {
    out_error.clear();
    std::vector<IpcCommand> result;

    nlohmann::json doc;
    try {
        doc = nlohmann::json::parse(json_text);
    } catch (const std::exception& ex) {
        out_error = ex.what();
        return result;
    }

    if (doc.is_array()) {
        for (const auto& item : doc) {
            IpcCommand cmd;
            if (!parse_single_command(item, cmd, out_error)) {
                result.clear();
                return result;
            }
            result.push_back(std::move(cmd));
        }
        return result;
    }

    if (doc.is_object()) {
        IpcCommand cmd;
        if (!parse_single_command(doc, cmd, out_error)) {
            return result;
        }
        result.push_back(std::move(cmd));
        return result;
    }

    out_error = "IPC payload must be a JSON object or array";
    return result;
}

} // namespace lc::core

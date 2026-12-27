#pragma once

#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace lc::core {

enum class IpcCommandType {
    Unknown,
    SetProfileMetric,
    TriggerEclipse,
    SetHeat,
    ToggleDebugOverlay,
    DumpState,
    ClearDb,
    CaptureScreenshot,
    SendGamepad,
    PromoteNearestNemesis,
    KillNearestNemesis,
    KillNearestHostile,
    ToggleConfigMenu,
    ProbeLuaBridge
};

struct IpcCommand {
    IpcCommandType type = IpcCommandType::Unknown;
    std::string raw_name;
    nlohmann::json args = nlohmann::json::object();
};

IpcCommandType parse_ipc_command_type(const std::string& name) noexcept;
std::vector<IpcCommand> parse_ipc_commands(const std::string& json_text, std::string& out_error);

} // namespace lc::core

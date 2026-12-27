#pragma once

#include "adaptation_runtime.hpp"
#include "director_runtime.hpp"
#include "nemesis_runtime.hpp"
#include "lc/core/world_state.hpp"

#include <filesystem>

namespace lc::hook {

void poll_ipc_commands(
    const std::filesystem::path& ipc_file,
    const lc::core::WorldStateSnapshot& snapshot,
    AdaptationRuntime& runtime,
    NemesisRuntime& nemesis_runtime,
    DirectorRuntime& director_runtime);

} // namespace lc::hook

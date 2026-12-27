#pragma once

#include "adaptation_runtime.hpp"
#include "affix_runtime.hpp"
#include "aob_scanner.hpp"
#include "director_runtime.hpp"
#include "lua_bridge.hpp"
#include "nemesis_runtime.hpp"
#include "param_patcher.hpp"
#include "lc/core/config.hpp"
#include "lc/core/world_state.hpp"

#include <filesystem>

namespace lc::hook {

struct OverheadEnemyTag {
    uintptr_t chr_ptr = 0;
    uint32_t handle = 0;
    lc::core::Vec3 fallback_pos{};
    float head_height = 1.95f;
    bool is_bloodsworn = false;
    bool is_locked = false;
    bool is_engaged = false;
    std::string name;
    int32_t rank = 1;
    std::string traits_line;
    std::string status_tag;
    std::string affixes_line;
    lc::core::MobAffix primary_affix = lc::core::MobAffix::Vampiric;
    bool has_affix = false;
};

struct OverlaySharedState {
    lc::core::Config config{};
    bool in_world = false;
    bool is_safe_zone = true;
    lc::core::Vec3 player_pos{};
    BannerState banner{};
    std::vector<OverheadEnemyTag> overhead_tags;
    std::vector<OverheadCountdownTag> overhead_countdowns;
};

bool install_dx11_hook(
    const OverlaySharedState& initial_state,
    AdaptationRuntime* runtime,
    NemesisRuntime* nemesis_runtime,
    DirectorRuntime* director_runtime,
    const ResolvedAddresses* addrs);
void uninstall_dx11_hook() noexcept;
void update_overlay_snapshot(
    bool in_world,
    bool is_safe_zone,
    const lc::core::Vec3& player_pos,
    const BannerState& banner,
    const std::vector<OverheadEnemyTag>& overhead_tags,
    const std::vector<OverheadCountdownTag>& overhead_countdowns);
lc::core::Config get_overlay_config();
void request_screenshot(const std::filesystem::path& output_path);

} // namespace lc::hook

#pragma once

#include "lc/core/world_state.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace lc::core {

struct CameraFrame {
    Vec3 right{1.0f, 0.0f, 0.0f};
    Vec3 up{0.0f, 1.0f, 0.0f};
    Vec3 forward{0.0f, 0.0f, 1.0f};
    Vec3 pos{0.0f, 0.0f, 0.0f};
    float fov_y_rad = 0.7504916f; // ~43 deg DS3 default vertical FOV
    float aspect = 16.0f / 9.0f;
    float near_clip = 0.1f;
    bool valid = false;
};

struct ViewportRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

struct ProjectedPoint {
    float x = 0.0f;
    float y = 0.0f;
    float clip_w = 0.0f;
    bool visible = false;
};

struct ScreenLabelBox {
    float cx = 0.0f;
    float bottom_y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    float depth = 0.0f;
    size_t index = 0;
};

ViewportRect compute_active_viewport(
    float display_w,
    float display_h,
    float target_aspect = 16.0f / 9.0f) noexcept;

ProjectedPoint project_world_to_screen(
    const CameraFrame& cam,
    const ViewportRect& vp,
    const Vec3& world_pos,
    float margin_px = 0.0f) noexcept;

float compute_distance_alpha(
    float distance_m,
    float fade_start_m,
    float max_dist_m) noexcept;

void resolve_overhead_label_overlaps(
    std::vector<ScreenLabelBox>& boxes,
    float vp_top_y,
    float pad_y = 4.0f);

bool passes_vertical_floor_filter(
    float enemy_y,
    float player_y,
    bool is_locked,
    float max_dy_m = 4.0f) noexcept;

bool should_draw_custom_invader_hp_bar(
    bool is_locked,
    int32_t hp,
    int32_t max_hp) noexcept;

bool should_show_elite_overhead(
    bool is_locked,
    int32_t hp,
    int32_t max_hp) noexcept;

bool should_show_bloodsworn_overhead(
    bool is_locked,
    int32_t hp,
    int32_t max_hp,
    bool is_engaged,
    float distance_m,
    float max_visible_dist_m = 34.0f) noexcept;

} // namespace lc::core

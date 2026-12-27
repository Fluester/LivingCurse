#include "lc/core/projection.hpp"

#include <algorithm>
#include <cmath>

namespace lc::core {

namespace {

constexpr float kDefaultAspect = 16.0f / 9.0f;

float dot3(const Vec3& a, const Vec3& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

bool boxes_overlap(const ScreenLabelBox& a, const ScreenLabelBox& b) noexcept {
    const float a_left = a.cx - a.w * 0.5f - 2.0f;
    const float a_right = a.cx + a.w * 0.5f + 2.0f;
    const float b_left = b.cx - b.w * 0.5f - 2.0f;
    const float b_right = b.cx + b.w * 0.5f + 2.0f;
    if (a_right <= b_left || b_right <= a_left) {
        return false;
    }
    const float a_top = a.bottom_y - a.h;
    const float b_top = b.bottom_y - b.h;
    return (a_top < b.bottom_y) && (b_top < a.bottom_y);
}

} // namespace

ViewportRect compute_active_viewport(
    float display_w,
    float display_h,
    float target_aspect) noexcept {
    if (display_w <= 0.0f || display_h <= 0.0f) {
        return {};
    }
    const float aspect = (std::isfinite(target_aspect) && target_aspect > 0.1f)
                             ? target_aspect
                             : kDefaultAspect;
    const float display_aspect = display_w / display_h;

    if (display_aspect > aspect + 0.001f) {
        // Ultrawide pillarbox
        const float w = display_h * aspect;
        return {(display_w - w) * 0.5f, 0.0f, w, display_h};
    }
    if (display_aspect < aspect - 0.001f) {
        // 16:10 / 4:3 letterbox
        const float h = display_w / aspect;
        return {0.0f, (display_h - h) * 0.5f, display_w, h};
    }
    return {0.0f, 0.0f, display_w, display_h};
}

ProjectedPoint project_world_to_screen(
    const CameraFrame& cam,
    const ViewportRect& vp,
    const Vec3& world_pos,
    float margin_px) noexcept {
    ProjectedPoint out{};
    if (!cam.valid || vp.w <= 1.0f || vp.h <= 1.0f) {
        return out;
    }
    if (!std::isfinite(cam.fov_y_rad) || cam.fov_y_rad <= 0.05f || cam.fov_y_rad >= 3.0f) {
        return out;
    }

    // DS3 1.15.2.0 binary-verified camera transform (0x1406C5C80 / 0x14004BA40 / 0x1406C73B0)
    const Vec3 d{
        world_pos.x - cam.pos.x,
        world_pos.y - cam.pos.y,
        world_pos.z - cam.pos.z
    };
    const float vx = dot3(d, cam.right);
    const float vy = dot3(d, cam.up);
    const float vz = dot3(d, cam.forward);

    out.clip_w = vz;
    if (!std::isfinite(vz) || vz <= 0.01f) {
        return out;
    }

    const float tan_half = std::tan(cam.fov_y_rad * 0.5f);
    if (!std::isfinite(tan_half) || tan_half <= 0.001f) {
        return out;
    }

    const float y_scale = 1.0f / tan_half;
    const float proj_aspect = (std::isfinite(cam.aspect) && cam.aspect > 0.25f && cam.aspect < 4.5f)
                                  ? cam.aspect
                                  : (vp.w / vp.h);
    const float x_scale = y_scale / proj_aspect;

    const float ndc_x = (vx * x_scale) / vz;
    const float ndc_y = (vy * y_scale) / vz;
    if (!std::isfinite(ndc_x) || !std::isfinite(ndc_y)) {
        return out;
    }

    const float sx = vp.x + (ndc_x * 0.5f + 0.5f) * vp.w;
    const float sy = vp.y + (-ndc_y * 0.5f + 0.5f) * vp.h;

    out.x = sx;
    out.y = sy;
    out.visible = (sx >= vp.x - margin_px && sx <= vp.x + vp.w + margin_px &&
                   sy >= vp.y - margin_px && sy <= vp.y + vp.h + margin_px);
    return out;
}

float compute_distance_alpha(
    float distance_m,
    float fade_start_m,
    float max_dist_m) noexcept {
    if (!std::isfinite(distance_m) || distance_m < 0.0f) {
        return 0.0f;
    }
    if (max_dist_m <= fade_start_m) {
        return (distance_m <= max_dist_m) ? 1.0f : 0.0f;
    }
    if (distance_m <= fade_start_m) {
        return 1.0f;
    }
    if (distance_m >= max_dist_m) {
        return 0.0f;
    }
    return 1.0f - (distance_m - fade_start_m) / (max_dist_m - fade_start_m);
}

void resolve_overhead_label_overlaps(
    std::vector<ScreenLabelBox>& boxes,
    float vp_top_y,
    float pad_y) {
    if (boxes.size() < 2) {
        return;
    }
    std::sort(boxes.begin(), boxes.end(), [](const ScreenLabelBox& a, const ScreenLabelBox& b) {
        return a.depth < b.depth;
    });

    const float min_top = vp_top_y + 4.0f;
    for (size_t i = 1; i < boxes.size(); ++i) {
        for (int iter = 0; iter < 12; ++iter) {
            bool moved = false;
            for (size_t j = 0; j < i; ++j) {
                if (boxes_overlap(boxes[i], boxes[j])) {
                    const float target_bottom = boxes[j].bottom_y - boxes[j].h - pad_y;
                    if (target_bottom < boxes[i].bottom_y) {
                        boxes[i].bottom_y = target_bottom;
                        moved = true;
                    }
                }
            }
            if (boxes[i].bottom_y - boxes[i].h < min_top) {
                boxes[i].bottom_y = min_top + boxes[i].h;
                break;
            }
            if (!moved) {
                break;
            }
        }
    }
}

bool passes_vertical_floor_filter(
    float enemy_y,
    float player_y,
    bool is_locked,
    float max_dy_m) noexcept {
    if (!std::isfinite(enemy_y) || !std::isfinite(player_y)) {
        return false;
    }
    if (is_locked) {
        return true;
    }
    return std::fabs(enemy_y - player_y) <= max_dy_m;
}

bool should_draw_custom_invader_hp_bar(
    bool is_locked,
    int32_t hp,
    int32_t max_hp) noexcept {
    return (!is_locked) && (max_hp > 0) && (hp >= max_hp);
}

bool should_show_elite_overhead(
    bool is_locked,
    int32_t hp,
    int32_t max_hp) noexcept {
    return (max_hp > 0 && hp > 0) && (is_locked || hp < max_hp);
}

bool should_show_bloodsworn_overhead(
    bool is_locked,
    int32_t hp,
    int32_t max_hp,
    bool /*is_engaged*/,
    float distance_m,
    float max_visible_dist_m) noexcept {
    if (hp <= 0 || max_hp <= 0) {
        return false;
    }
    if (is_locked || hp < max_hp) {
        return true;
    }
    return std::isfinite(distance_m) && distance_m <= max_visible_dist_m;
}

} // namespace lc::core

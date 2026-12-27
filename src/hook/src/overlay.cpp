#include "overlay.hpp"
#include "game_reader.hpp"
#include "logger.hpp"
#include "test_input.hpp"

#include "lc/core/localization.hpp"
#include "lc/core/projection.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

#include <MinHook.h>
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

namespace lc::hook {

namespace {

using PresentFn = HRESULT(__stdcall*)(IDXGISwapChain*, UINT, UINT);
using ResizeBuffersFn = HRESULT(__stdcall*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);

PresentFn g_orig_present = nullptr;
ResizeBuffersFn g_orig_resize_buffers = nullptr;
PresentFn g_vtable_orig_present = nullptr;
ResizeBuffersFn g_vtable_orig_resize_buffers = nullptr;
IDXGISwapChain* g_hooked_swap_chain = nullptr;
void** g_orig_vtable = nullptr;
void* g_shadow_vtable[48]{};

ID3D11Device* g_device = nullptr;
ID3D11DeviceContext* g_context = nullptr;
ID3D11RenderTargetView* g_rtv = nullptr;
UINT g_bb_width = 0;
UINT g_bb_height = 0;
HWND g_hwnd = nullptr;
bool g_imgui_ready = false;

thread_local bool g_drawn_this_frame = false;
thread_local bool g_resizing_via_vtable = false;

std::mutex g_state_mutex;
OverlaySharedState g_shared_state{};
AdaptationRuntime* g_runtime = nullptr;
NemesisRuntime* g_nemesis_runtime = nullptr;
DirectorRuntime* g_director_runtime = nullptr;
ResolvedAddresses g_addrs{};
ImFont* g_font_ui = nullptr;
ImFont* g_font_banner = nullptr;
std::mutex g_shot_mutex;
std::filesystem::path g_pending_shot_path;
std::atomic<int> g_shot_frames_remaining{0};
std::atomic<int> g_overhead_rendered_count{0};
std::atomic<bool> g_logged_camera_ready{false};

struct FrameRenderStats {
    bool rtv_ok = false;
    int cmd_lists = 0;
    int vtx_count = 0;
    float display_w = 0.0f;
    float display_h = 0.0f;
};
FrameRenderStats g_last_stats{};

void create_render_target(IDXGISwapChain* swap_chain) {
    if (g_device == nullptr || swap_chain == nullptr) {
        return;
    }
    ID3D11Texture2D* back_buffer = nullptr;
    if (SUCCEEDED(swap_chain->GetBuffer(0, IID_PPV_ARGS(&back_buffer))) && back_buffer != nullptr) {
        D3D11_TEXTURE2D_DESC bb_desc{};
        back_buffer->GetDesc(&bb_desc);
        g_bb_width = bb_desc.Width;
        g_bb_height = bb_desc.Height;
        g_device->CreateRenderTargetView(back_buffer, nullptr, &g_rtv);
        back_buffer->Release();
    }
}

void release_render_target() {
    if (g_rtv != nullptr) {
        g_rtv->Release();
        g_rtv = nullptr;
    }
}

void save_backbuffer_bmp(IDXGISwapChain* swap_chain, const std::filesystem::path& path) {
    if (g_device == nullptr || g_context == nullptr || swap_chain == nullptr) {
        return;
    }
    ID3D11Texture2D* back_buffer = nullptr;
    if (FAILED(swap_chain->GetBuffer(0, IID_PPV_ARGS(&back_buffer))) || back_buffer == nullptr) {
        JsonlLogger::instance().log("ERROR", "Hook", "screenshot_getbuffer_failed");
        return;
    }

    D3D11_TEXTURE2D_DESC desc{};
    back_buffer->GetDesc(&desc);

    D3D11_TEXTURE2D_DESC stage_desc = desc;
    stage_desc.BindFlags = 0;
    stage_desc.MiscFlags = 0;
    stage_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    stage_desc.Usage = D3D11_USAGE_STAGING;
    stage_desc.SampleDesc.Count = 1;
    stage_desc.SampleDesc.Quality = 0;

    ID3D11Texture2D* staging = nullptr;
    ID3D11Texture2D* resolve_tex = nullptr;
    HRESULT hr = g_device->CreateTexture2D(&stage_desc, nullptr, &staging);
    if (FAILED(hr) || staging == nullptr) {
        back_buffer->Release();
        JsonlLogger::instance().log("ERROR", "Hook", "screenshot_staging_failed", {{"hr", hr}});
        return;
    }

    if (desc.SampleDesc.Count > 1) {
        D3D11_TEXTURE2D_DESC res_desc = stage_desc;
        res_desc.CPUAccessFlags = 0;
        res_desc.Usage = D3D11_USAGE_DEFAULT;
        if (SUCCEEDED(g_device->CreateTexture2D(&res_desc, nullptr, &resolve_tex)) && resolve_tex != nullptr) {
            g_context->ResolveSubresource(resolve_tex, 0, back_buffer, 0, desc.Format);
            g_context->CopyResource(staging, resolve_tex);
        }
    } else {
        g_context->CopyResource(staging, back_buffer);
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    hr = g_context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped);
    if (SUCCEEDED(hr)) {
        const uint32_t w = desc.Width;
        const uint32_t h = desc.Height;
        const bool is_bgra = (desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM ||
                              desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
                              desc.Format == DXGI_FORMAT_B8G8R8X8_UNORM);
        const uint32_t row_bytes = w * 4;
        const uint32_t pixel_bytes = row_bytes * h;

        #pragma pack(push, 1)
        struct BmpHeader {
            uint16_t bfType = 0x4D42;
            uint32_t bfSize = 0;
            uint16_t bfReserved1 = 0;
            uint16_t bfReserved2 = 0;
            uint32_t bfOffBits = 54;
            uint32_t biSize = 40;
            int32_t biWidth = 0;
            int32_t biHeight = 0; // negative = top-down
            uint16_t biPlanes = 1;
            uint16_t biBitCount = 32;
            uint32_t biCompression = 0;
            uint32_t biSizeImage = 0;
            int32_t biXPelsPerMeter = 0;
            int32_t biYPelsPerMeter = 0;
            uint32_t biClrUsed = 0;
            uint32_t biClrImportant = 0;
        };
        #pragma pack(pop)

        BmpHeader hdr{};
        hdr.bfSize = static_cast<uint32_t>(sizeof(BmpHeader)) + pixel_bytes;
        hdr.biWidth = static_cast<int32_t>(w);
        hdr.biHeight = -static_cast<int32_t>(h);
        hdr.biSizeImage = pixel_bytes;

        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);

        std::ofstream out(path, std::ios::binary);
        if (out.is_open()) {
            out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
            std::vector<uint8_t> line(row_bytes);
            const auto* src_base = static_cast<const uint8_t*>(mapped.pData);
            for (uint32_t y = 0; y < h; ++y) {
                const uint8_t* src = src_base + static_cast<size_t>(y) * mapped.RowPitch;
                if (is_bgra) {
                    std::memcpy(line.data(), src, row_bytes);
                    for (uint32_t x = 0; x < w; ++x) {
                        line[x * 4 + 3] = 255;
                    }
                } else {
                    for (uint32_t x = 0; x < w; ++x) {
                        line[x * 4 + 0] = src[x * 4 + 2]; // B
                        line[x * 4 + 1] = src[x * 4 + 1]; // G
                        line[x * 4 + 2] = src[x * 4 + 0]; // R
                        line[x * 4 + 3] = 255;
                    }
                }
                out.write(reinterpret_cast<const char*>(line.data()), row_bytes);
            }
            out.close();
            JsonlLogger::instance().log("INFO", "Hook", "screenshot_saved", {
                {"path", path.string()},
                {"width", w},
                {"height", h},
                {"dxgi_format", static_cast<int>(desc.Format)},
                {"rtv_ok", g_last_stats.rtv_ok},
                {"cmd_lists", g_last_stats.cmd_lists},
                {"vtx_count", g_last_stats.vtx_count},
                {"display_w", g_last_stats.display_w},
                {"display_h", g_last_stats.display_h}
            });
        } else {
            JsonlLogger::instance().log("ERROR", "Hook", "screenshot_open_failed", {{"path", path.string()}});
        }
        g_context->Unmap(staging, 0);
    }

    if (resolve_tex != nullptr) {
        resolve_tex->Release();
    }
    staging->Release();
    back_buffer->Release();
}

struct AffixRgb {
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

AffixRgb affix_tint(lc::core::MobAffix a) noexcept {
    switch (a) {
        case lc::core::MobAffix::Vampiric:     return {228, 128, 134}; // muted crimson-rose
        case lc::core::MobAffix::Enraged:      return {238, 118, 92};  // ember-red
        case lc::core::MobAffix::Elemental:    return {232, 206, 132}; // pale arcane-gold
        case lc::core::MobAffix::GuardBreaker: return {214, 184, 138}; // steel-ochre
        case lc::core::MobAffix::Volatile:     return {248, 166, 84};  // bright ember-orange
        case lc::core::MobAffix::Bloodletter:  return {214, 72, 86};   // deep crimson
        case lc::core::MobAffix::Frostbound:   return {154, 212, 238}; // pale frost-blue
        case lc::core::MobAffix::Ironclad:     return {192, 198, 206}; // brushed steel
        case lc::core::MobAffix::Relentless:   return {242, 186, 112}; // bright amber
        case lc::core::MobAffix::Siphoning:    return {184, 146, 224}; // muted abyssal violet
    }
    return {208, 200, 188};
}

void draw_shadowed_text(
    ImDrawList* dl,
    ImFont* font,
    float size,
    const ImVec2& pos,
    uint8_t r,
    uint8_t g,
    uint8_t b,
    float alpha,
    const char* text) {
    const int a_fg = static_cast<int>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f);
    const int a_s1 = static_cast<int>(std::clamp(alpha, 0.0f, 1.0f) * 235.0f);
    const int a_s2 = static_cast<int>(std::clamp(alpha, 0.0f, 1.0f) * 150.0f);
    dl->AddText(font, size, ImVec2(pos.x + 2.0f, pos.y + 2.0f), IM_COL32(0, 0, 0, a_s2), text);
    dl->AddText(font, size, ImVec2(pos.x + 1.0f, pos.y + 1.0f), IM_COL32(0, 0, 0, a_s1), text);
    dl->AddText(font, size, pos, IM_COL32(r, g, b, a_fg), text);
}

void draw_invader_hp_bar(
    ImDrawList* dl,
    float cx,
    float top_y,
    float width,
    float height,
    float ratio,
    float alpha) {
    const float a = std::clamp(alpha, 0.0f, 1.0f);
    const float x0 = std::floor(cx - width * 0.5f);
    const float y0 = std::floor(top_y);
    const float x1 = x0 + width;
    const float y1 = y0 + height;
    const float clamped_r = std::clamp(ratio, 0.0f, 1.0f);

    // 1px dark outline + dark trough + DS3 crimson fill + subtle top sheen
    dl->AddRectFilled(ImVec2(x0 - 1.0f, y0 - 1.0f), ImVec2(x1 + 1.0f, y1 + 1.0f),
                      IM_COL32(14, 12, 12, static_cast<int>(230.0f * a)));
    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1),
                      IM_COL32(28, 16, 15, static_cast<int>(215.0f * a)));
    if (clamped_r > 0.0f) {
        const float fill_x1 = x0 + width * clamped_r;
        dl->AddRectFilled(ImVec2(x0, y0), ImVec2(fill_x1, y1),
                          IM_COL32(150, 28, 24, static_cast<int>(245.0f * a)));
        dl->AddRectFilled(ImVec2(x0, y0), ImVec2(fill_x1, y0 + 1.0f),
                          IM_COL32(194, 58, 48, static_cast<int>(155.0f * a)));
    }
}

void render_overhead_labels(const OverlaySharedState& st) {
    g_overhead_rendered_count.store(0);
    if (!st.in_world || st.is_safe_zone) {
        return;
    }
    if (st.overhead_tags.empty() && st.overhead_countdowns.empty()) {
        return;
    }

    lc::core::CameraFrame cam{};
    if (!read_active_camera(g_addrs, cam) || !cam.valid) {
        static bool s_logged_cam_fail = false;
        if (!s_logged_cam_fail) {
            s_logged_cam_fail = true;
            JsonlLogger::instance().log("WARN", "Hook", "camera_read_failed", {
                {"field_area_addr", g_addrs.field_area},
                {"tags_count", st.overhead_tags.size()}
            });
        }
        return;
    }

    const ImGuiIO& io = ImGui::GetIO();
    const lc::core::ViewportRect vp = lc::core::compute_active_viewport(io.DisplaySize.x, io.DisplaySize.y, cam.aspect);
    if (vp.w <= 1.0f || vp.h <= 1.0f) {
        return;
    }

    lc::core::Vec3 player_pos = st.player_pos;
    read_player_world_pos_live(g_addrs, player_pos);
    const uint32_t live_locked_handle = read_locked_handle_live(g_addrs);

    // 60 FPS UAF-safe live {pos, hp, max_hp} from WorldChrMan
    std::vector<uintptr_t> alive_reqs;
    alive_reqs.reserve(st.overhead_tags.size());
    for (const auto& t : st.overhead_tags) {
        alive_reqs.push_back(t.chr_ptr);
    }
    std::unordered_map<uintptr_t, LiveActorState> live_alive_states;
    read_live_actor_states(g_addrs, alive_reqs, live_alive_states, false);

    std::vector<uintptr_t> cd_reqs;
    cd_reqs.reserve(st.overhead_countdowns.size());
    for (const auto& c : st.overhead_countdowns) {
        if (c.source_chr_ptr != 0) {
            cd_reqs.push_back(c.source_chr_ptr);
        }
    }
    std::unordered_map<uintptr_t, LiveActorState> live_cd_states;
    if (!cd_reqs.empty()) {
        read_live_actor_states(g_addrs, cd_reqs, live_cd_states, true);
    }

    ImFont* font_main = g_font_ui ? g_font_ui : ImGui::GetFont();
    ImFont* font_sub = g_font_ui ? g_font_ui : ImGui::GetFont();

    enum class DrawKind { Elite, Bloodsworn, Countdown };
    struct DrawItem {
        DrawKind kind = DrawKind::Elite;
        float alpha = 1.0f;
        float proj_x = 0.0f;
        float proj_y = 0.0f;
        float clip_w = 0.0f;
        float head_height = 1.95f;
        bool draw_hp_bar = false;
        float bar_w = 104.0f;
        float bar_h = 4.0f;
        float bar_gap = 7.0f;
        float hp_ratio = 1.0f;
        float line_gap = 1.0f;
        float size_top = 12.5f;
        float size_main = 15.5f;
        ImVec2 sz_top{};
        ImVec2 sz_main{};
        std::string top_line;
        std::string main_line;
        AffixRgb tint{238, 198, 194};
    };

    std::vector<DrawItem> items;
    std::vector<lc::core::ScreenLabelBox> boxes;
    items.reserve(st.overhead_tags.size() + st.overhead_countdowns.size());
    boxes.reserve(st.overhead_tags.size() + st.overhead_countdowns.size());

    auto push_item = [&](DrawItem item) {
        const float text_w = std::max(item.sz_main.x, item.sz_top.x);
        const float w = item.draw_hp_bar ? std::max(text_w, item.bar_w) : text_w;
        float h = item.sz_main.y;
        if (!item.top_line.empty()) {
            h += item.line_gap + item.sz_top.y;
        }
        if (item.draw_hp_bar) {
            h += item.bar_gap + item.bar_h;
        }
        lc::core::ScreenLabelBox box{};
        box.cx = item.proj_x;
        box.bottom_y = item.draw_hp_bar ? (item.proj_y + 2.0f) : (item.proj_y - 10.0f);
        box.w = w;
        box.h = h;
        box.depth = item.clip_w;
        box.index = items.size();
        items.push_back(std::move(item));
        boxes.push_back(box);
    };

    for (const auto& t : st.overhead_tags) {
        const auto st_it = live_alive_states.find(t.chr_ptr);
        if (st_it == live_alive_states.end()) {
            continue;
        }
        const LiveActorState& live = st_it->second;
        const bool is_locked = (live_locked_handle != 0 && t.handle == live_locked_handle);

        const float max_dy = t.is_bloodsworn ? 6.5f : 4.0f;
        if (!lc::core::passes_vertical_floor_filter(live.pos.y, player_pos.y, is_locked, max_dy)) {
            continue;
        }

        const float dist = player_pos.distance_to(live.pos);
        float alpha = 0.0f;
        bool draw_bar = false;
        if (t.is_bloodsworn) {
            if (!lc::core::should_show_bloodsworn_overhead(
                    is_locked, live.hp, live.max_hp, t.is_engaged, dist, 34.0f)) {
                continue;
            }
            alpha = lc::core::compute_distance_alpha(dist, 28.0f, 34.0f);
            draw_bar = lc::core::should_draw_custom_invader_hp_bar(is_locked, live.hp, live.max_hp);
        } else {
            if (!lc::core::should_show_elite_overhead(is_locked, live.hp, live.max_hp)) {
                continue;
            }
            alpha = lc::core::compute_distance_alpha(dist, 15.0f, 20.0f);
            draw_bar = false;
        }
        if (alpha <= 0.02f) {
            continue;
        }

        const lc::core::Vec3 anchor{live.pos.x, live.pos.y + t.head_height, live.pos.z};
        const auto proj = lc::core::project_world_to_screen(cam, vp, anchor, 0.0f);
        if (!proj.visible) {
            continue;
        }

        const float hp_ratio = (live.max_hp > 0)
                                   ? std::clamp(static_cast<float>(live.hp) / static_cast<float>(live.max_hp), 0.0f, 1.0f)
                                   : 0.0f;

        DrawItem item{};
        item.alpha = alpha;
        item.proj_x = proj.x;
        item.proj_y = proj.y;
        item.clip_w = proj.clip_w;
        item.head_height = t.head_height;
        item.draw_hp_bar = draw_bar;
        item.hp_ratio = hp_ratio;

        if (t.is_bloodsworn) {
            item.kind = DrawKind::Bloodsworn;
            char name_buf[192]{};
            std::snprintf(name_buf, sizeof(name_buf), "%s [R%d]", t.name.c_str(), t.rank);
            item.main_line = name_buf;
            item.top_line = t.traits_line;
            if (!t.affixes_line.empty()) {
                if (!item.top_line.empty()) item.top_line += " \xC2\xB7 ";
                item.top_line += t.affixes_line;
            }
            if (!t.status_tag.empty()) {
                if (!item.top_line.empty()) item.top_line += "  ";
                item.top_line += t.status_tag;
            }
            item.bar_w = 114.0f;
            item.bar_h = 4.0f;
            item.bar_gap = 7.0f;
            item.size_top = 12.5f;
            item.size_main = 15.5f;
            item.line_gap = 1.0f;
            item.sz_main = font_main->CalcTextSizeA(item.size_main, 420.0f, 0.0f, item.main_line.c_str());
            item.sz_top = item.top_line.empty() ? ImVec2(0.0f, 0.0f)
                                                : font_sub->CalcTextSizeA(item.size_top, 420.0f, 0.0f, item.top_line.c_str());
        } else if (t.has_affix && !t.affixes_line.empty()) {
            item.kind = DrawKind::Elite;
            item.main_line = t.affixes_line;
            item.bar_w = 104.0f;
            item.bar_h = 4.0f;
            item.bar_gap = 7.0f;
            item.size_main = 14.0f;
            item.tint = affix_tint(t.primary_affix);
            item.sz_main = font_main->CalcTextSizeA(item.size_main, 360.0f, 0.0f, item.main_line.c_str());
        } else {
            continue;
        }
        push_item(std::move(item));
    }

    for (const auto& c : st.overhead_countdowns) {
        lc::core::Vec3 pos = c.pos;
        if (c.source_chr_ptr != 0) {
            const auto cit = live_cd_states.find(c.source_chr_ptr);
            if (cit != live_cd_states.end()) {
                pos = cit->second.pos;
            }
        }
        if (!lc::core::passes_vertical_floor_filter(pos.y, player_pos.y, false, 4.0f)) {
            continue;
        }
        const float dist = player_pos.distance_to(pos);
        const float alpha = lc::core::compute_distance_alpha(dist, 12.0f, 16.0f);
        if (alpha <= 0.02f) {
            continue;
        }
        const lc::core::Vec3 anchor{pos.x, pos.y + c.head_height, pos.z};
        const auto proj = lc::core::project_world_to_screen(cam, vp, anchor, 0.0f);
        if (!proj.visible) {
            continue;
        }
        DrawItem item{};
        item.kind = DrawKind::Countdown;
        item.alpha = alpha;
        item.proj_x = proj.x;
        item.proj_y = proj.y;
        item.clip_w = proj.clip_w;
        item.head_height = c.head_height;
        item.draw_hp_bar = false;
        char cbuf[32]{};
        std::snprintf(cbuf, sizeof(cbuf), "%.1fs", c.remaining_sec);
        item.main_line = cbuf;
        item.size_main = 16.0f;
        item.sz_main = font_main->CalcTextSizeA(item.size_main, 160.0f, 0.0f, item.main_line.c_str());
        push_item(std::move(item));
    }

    if (items.empty()) {
        return;
    }

    lc::core::resolve_overhead_label_overlaps(boxes, vp.y, 4.0f);
    const float min_top = vp.y + 4.0f;
    for (auto& b : boxes) {
        if (b.bottom_y - b.h < min_top) {
            b.bottom_y = min_top + b.h;
        }
    }

    if (!g_logged_camera_ready.exchange(true)) {
        JsonlLogger::instance().log("INFO", "Hook", "camera_projection_ready", {
            {"cam_pos", {cam.pos.x, cam.pos.y, cam.pos.z}},
            {"fov_y", cam.fov_y_rad},
            {"aspect", cam.aspect},
            {"vp", {vp.x, vp.y, vp.w, vp.h}},
            {"projected_count", items.size()}
        });
    }

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    for (const auto& box : boxes) {
        const auto& it = items[box.index];
        const float a = std::clamp(it.alpha, 0.0f, 1.0f);
        float cursor_bottom = box.bottom_y;

        if (it.draw_hp_bar) {
            const float bar_top = cursor_bottom - it.bar_h;
            draw_invader_hp_bar(dl, box.cx, bar_top, it.bar_w, it.bar_h, it.hp_ratio, a);
            cursor_bottom = bar_top - it.bar_gap;
        }

        const float main_y = std::floor(cursor_bottom - it.sz_main.y);
        const ImVec2 main_pos(std::floor(box.cx - it.sz_main.x * 0.5f), main_y);

        if (it.kind == DrawKind::Bloodsworn) {
            draw_shadowed_text(dl, font_main, it.size_main, main_pos, 238, 198, 194, a, it.main_line.c_str());
            if (!it.top_line.empty()) {
                const ImVec2 top_pos(std::floor(box.cx - it.sz_top.x * 0.5f),
                                     std::floor(main_y - it.line_gap - it.sz_top.y));
                draw_shadowed_text(dl, font_sub, it.size_top, top_pos, 204, 194, 180, a, it.top_line.c_str());
            }
        } else if (it.kind == DrawKind::Countdown) {
            draw_shadowed_text(dl, font_main, it.size_main, main_pos, 255, 146, 72, a, it.main_line.c_str());
        } else {
            draw_shadowed_text(dl, font_main, it.size_main, main_pos, it.tint.r, it.tint.g, it.tint.b, a, it.main_line.c_str());
        }
    }
    g_overhead_rendered_count.store(static_cast<int>(items.size()));
}

void render_lower_center_banner(const BannerState& banner) {
    if (banner.text.empty() || banner.duration_ms == 0) {
        return;
    }
    const uint64_t now_ms = GetTickCount64();
    if (now_ms < banner.start_ms) {
        return;
    }
    const uint64_t elapsed = now_ms - banner.start_ms;
    if (elapsed >= banner.duration_ms) {
        return;
    }

    const bool is_ribbon = (banner.style == BannerStyle::BloodswornInvader || banner.style == BannerStyle::BuffGained);
    const uint64_t fade_in_ms = is_ribbon ? 350ULL : 450ULL;
    const uint64_t fade_out_ms = is_ribbon ? 750ULL : 950ULL;

    float alpha = 1.0f;
    if (elapsed < fade_in_ms) {
        alpha = static_cast<float>(elapsed) / static_cast<float>(fade_in_ms);
    } else if (banner.duration_ms > fade_out_ms && elapsed > (banner.duration_ms - fade_out_ms)) {
        alpha = static_cast<float>(banner.duration_ms - elapsed) / static_cast<float>(fade_out_ms);
    }
    alpha = std::clamp(alpha, 0.0f, 1.0f);

    const ImGuiIO& io = ImGui::GetIO();
    const lc::core::ViewportRect vp = lc::core::compute_active_viewport(io.DisplaySize.x, io.DisplaySize.y, 16.0f / 9.0f);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImFont* font = g_font_banner ? g_font_banner : ImGui::GetFont();
    ImFont* font_sub = g_font_ui ? g_font_ui : ImGui::GetFont();

    // Vanilla DS3 invader/summon toast placement: lower-center third of active 16:9 viewport
    const float cx = vp.x + vp.w * 0.5f;
    const float center_y = vp.y + vp.h * 0.72f;

    const bool is_buff = (banner.style == BannerStyle::BuffGained);
    const float main_sz_px = g_font_banner ? (is_ribbon ? 19.0f : 18.0f) : 17.0f;
    const float sub_sz_px = 13.5f;
    const float max_text_w = vp.w * 0.50f;
    auto fit_banner_line = [&](ImFont* f, float px, const std::string& raw) -> std::string {
        if (raw.empty()) return {};
        if (f->CalcTextSizeA(px, 4096.0f, 0.0f, raw.c_str()).x <= max_text_w) {
            return raw;
        }
        size_t max_chars = raw.size();
        while (max_chars > 8u) {
            max_chars -= 4u;
            const std::string cand = lc::core::ellipsize_text(raw, max_chars);
            if (f->CalcTextSizeA(px, 4096.0f, 0.0f, cand.c_str()).x <= max_text_w) {
                return cand;
            }
        }
        return lc::core::ellipsize_text(raw, 8u);
    };
    const std::string draw_main = fit_banner_line(font, main_sz_px, banner.text);
    const std::string draw_sub = fit_banner_line(font_sub, sub_sz_px, banner.subtext);
    const bool has_sub = !draw_sub.empty();
    const ImVec2 main_sz = font->CalcTextSizeA(main_sz_px, max_text_w, 0.0f, draw_main.c_str());
    const ImVec2 sub_sz = has_sub
                              ? font_sub->CalcTextSizeA(sub_sz_px, max_text_w, 0.0f, draw_sub.c_str())
                              : ImVec2(0.0f, 0.0f);

    const float line_gap = has_sub ? 3.0f : 0.0f;
    const float pad_y = has_sub ? 8.0f : 11.0f;
    const float total_h = std::clamp(main_sz.y + line_gap + sub_sz.y + pad_y * 2.0f, 44.0f, 56.0f);
    const float top_y = std::floor(center_y - total_h * 0.5f);
    const float bot_y = top_y + total_h;

    // Compact horizontal footprint (~46%-54% of active viewport width including gradient wings)
    const float target_total_w = std::clamp(std::max(main_sz.x, sub_sz.x) + 180.0f, vp.w * 0.46f, vp.w * 0.54f);
    const float fade_wing = target_total_w * 0.24f;
    const float inner_half = std::max(80.0f, target_total_w * 0.5f - fade_wing);

    const ImU32 bg_mid = IM_COL32(12, 10, 10, static_cast<int>(184.0f * alpha));
    const ImU32 bg_edge = IM_COL32(12, 10, 10, 0);

    dl->AddRectFilledMultiColor(
        ImVec2(cx - inner_half - fade_wing, top_y), ImVec2(cx - inner_half, bot_y),
        bg_edge, bg_mid, bg_mid, bg_edge);
    dl->AddRectFilled(
        ImVec2(cx - inner_half, top_y), ImVec2(cx + inner_half, bot_y), bg_mid);
    dl->AddRectFilledMultiColor(
        ImVec2(cx + inner_half, top_y), ImVec2(cx + inner_half + fade_wing, bot_y),
        bg_mid, bg_edge, bg_edge, bg_mid);

    const ImU32 line_mid = is_buff
                               ? IM_COL32(212, 174, 96, static_cast<int>(208.0f * alpha))
                               : is_ribbon
                                     ? IM_COL32(176, 42, 34, static_cast<int>(214.0f * alpha))
                                     : IM_COL32(178, 168, 152, static_cast<int>(180.0f * alpha));
    const ImU32 line_edge = is_buff
                                ? IM_COL32(212, 174, 96, 0)
                                : is_ribbon
                                      ? IM_COL32(176, 42, 34, 0)
                                      : IM_COL32(178, 168, 152, 0);
    auto draw_hairline = [&](float y) {
        dl->AddRectFilledMultiColor(
            ImVec2(cx - inner_half - fade_wing, y), ImVec2(cx - inner_half, y + 1.0f),
            line_edge, line_mid, line_mid, line_edge);
        dl->AddRectFilled(
            ImVec2(cx - inner_half, y), ImVec2(cx + inner_half, y + 1.0f), line_mid);
        dl->AddRectFilledMultiColor(
            ImVec2(cx + inner_half, y), ImVec2(cx + inner_half + fade_wing, y + 1.0f),
            line_mid, line_edge, line_edge, line_mid);
    };
    draw_hairline(top_y);
    draw_hairline(bot_y - 1.0f);

    const ImU32 shadow_col = IM_COL32(0, 0, 0, static_cast<int>(232.0f * alpha));
    const ImU32 main_col = is_buff
                               ? IM_COL32(236, 200, 122, static_cast<int>(255.0f * alpha))
                               : is_ribbon
                                     ? IM_COL32(230, 198, 192, static_cast<int>(255.0f * alpha))
                                     : IM_COL32(220, 212, 198, static_cast<int>(255.0f * alpha));
    const float text_block_h = main_sz.y + line_gap + sub_sz.y;
    const ImVec2 main_pos(std::floor(cx - main_sz.x * 0.5f), std::floor(center_y - text_block_h * 0.5f));
    dl->AddText(font, main_sz_px, ImVec2(main_pos.x + 1.5f, main_pos.y + 1.5f), shadow_col, draw_main.c_str());
    dl->AddText(font, main_sz_px, main_pos, main_col, draw_main.c_str());

    if (has_sub) {
        const ImU32 sub_col = is_buff
                                  ? IM_COL32(234, 228, 214, static_cast<int>(246.0f * alpha))
                                  : IM_COL32(206, 194, 182, static_cast<int>(240.0f * alpha));
        const ImVec2 sub_pos(std::floor(cx - sub_sz.x * 0.5f), std::floor(main_pos.y + main_sz.y + line_gap));
        dl->AddText(font_sub, sub_sz_px, ImVec2(sub_pos.x + 1.5f, sub_pos.y + 1.5f), shadow_col, draw_sub.c_str());
        dl->AddText(font_sub, sub_sz_px, sub_pos, sub_col, draw_sub.c_str());
    }
}

HRESULT __stdcall vtable_hook_present(IDXGISwapChain* swap_chain, UINT sync_interval, UINT flags);
HRESULT __stdcall vtable_hook_resize_buffers(
    IDXGISwapChain* swap_chain, UINT buffer_count, UINT width, UINT height,
    DXGI_FORMAT new_format, UINT swap_chain_flags);

bool seh_install_shadow_vtable(IDXGISwapChain* swap_chain) noexcept {
    __try {
        void** orig_vtbl = *reinterpret_cast<void***>(swap_chain);
        if (orig_vtbl == nullptr || orig_vtbl == g_shadow_vtable) {
            return false;
        }
        std::memcpy(g_shadow_vtable, orig_vtbl, sizeof(g_shadow_vtable));
        g_vtable_orig_present = reinterpret_cast<PresentFn>(orig_vtbl[8]);
        g_vtable_orig_resize_buffers = reinterpret_cast<ResizeBuffersFn>(orig_vtbl[13]);
        if (g_vtable_orig_present == nullptr || g_vtable_orig_resize_buffers == nullptr) {
            return false;
        }
        g_shadow_vtable[8] = reinterpret_cast<void*>(&vtable_hook_present);
        g_shadow_vtable[13] = reinterpret_cast<void*>(&vtable_hook_resize_buffers);
        g_orig_vtable = orig_vtbl;
        *reinterpret_cast<void***>(swap_chain) = g_shadow_vtable;
        g_hooked_swap_chain = swap_chain;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void seh_restore_shadow_vtable() noexcept {
    __try {
        if (g_hooked_swap_chain != nullptr && g_orig_vtable != nullptr) {
            if (*reinterpret_cast<void***>(g_hooked_swap_chain) == g_shadow_vtable) {
                *reinterpret_cast<void***>(g_hooked_swap_chain) = g_orig_vtable;
            }
        }
        g_hooked_swap_chain = nullptr;
        g_orig_vtable = nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void render_overlay_on_present(IDXGISwapChain* swap_chain) {
    // Handle DXGI swapchain recreation cleanly (e.g. fullscreen/borderless transitions or Alt-Tab)
    if (g_imgui_ready && g_hooked_swap_chain != nullptr && swap_chain != g_hooked_swap_chain) {
        release_render_target();
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        if (g_context != nullptr) {
            g_context->Release();
            g_context = nullptr;
        }
        if (g_device != nullptr) {
            g_device->Release();
            g_device = nullptr;
        }
        g_font_ui = nullptr;
        g_font_banner = nullptr;
        g_hooked_swap_chain = nullptr;
        g_orig_vtable = nullptr;
        g_imgui_ready = false;
    }

    if (!g_imgui_ready) {
        if (SUCCEEDED(swap_chain->GetDevice(IID_PPV_ARGS(&g_device))) && g_device != nullptr) {
            g_device->GetImmediateContext(&g_context);

            DXGI_SWAP_CHAIN_DESC desc{};
            swap_chain->GetDesc(&desc);
            g_hwnd = desc.OutputWindow;
            set_test_input_game_hwnd(g_hwnd);

            create_render_target(swap_chain);

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.IniFilename = nullptr;

            // Load Souls serif font (Georgia) with middle-dot and em/en-dash glyphs
            static ImVector<ImWchar> glyph_ranges;
            ImFontGlyphRangesBuilder builder;
            builder.AddRanges(io.Fonts->GetGlyphRangesDefault());
            builder.AddText("\xC2\xB7\xE2\x80\x94\xE2\x80\x93"); // · - -
            builder.BuildRanges(&glyph_ranges);

            const char* font_path = "C:\\Windows\\Fonts\\georgia.ttf";
            bool font_loaded = false;
            if (GetFileAttributesA(font_path) != INVALID_FILE_ATTRIBUTES) {
                g_font_ui = io.Fonts->AddFontFromFileTTF(font_path, 15.0f, nullptr, glyph_ranges.Data);
                g_font_banner = io.Fonts->AddFontFromFileTTF(font_path, 20.0f, nullptr, glyph_ranges.Data);
                font_loaded = (g_font_ui != nullptr && g_font_banner != nullptr);
            }
            if (!font_loaded) {
                g_font_ui = io.Fonts->AddFontDefault();
                g_font_banner = g_font_ui;
            }
            io.FontDefault = g_font_ui;

            ImGui_ImplWin32_Init(g_hwnd);
            ImGui_ImplDX11_Init(g_device, g_context);

            // Per-instance shadow vtable so overlays draw BEFORE dxgi!Present
            // (captures cleanly in Discord / OBS DXGI capture; ZERO WndProc or user32 hooks).
            const bool vt_ok = seh_install_shadow_vtable(swap_chain);
            JsonlLogger::instance().log(vt_ok ? "INFO" : "WARN", "Hook", "dx11_vtable_hook_installed", {
                {"ok", vt_ok},
                {"swap_chain", reinterpret_cast<uintptr_t>(swap_chain)},
                {"bb_width", g_bb_width},
                {"bb_height", g_bb_height}
            });

            g_imgui_ready = true;
            JsonlLogger::instance().log("INFO", "Hook", "imgui_initialized", {
                {"hwnd", reinterpret_cast<uintptr_t>(g_hwnd)},
                {"serif_font_loaded", font_loaded}
            });
            JsonlLogger::instance().flush();
        }
    }

    if (g_imgui_ready) {
        // Safely execute queued ApplySpEffect and AddSouls calls on the main render thread
        if (g_runtime != nullptr) {
            const auto reqs = g_runtime->drain_pending_speffects(4);
            for (const auto& r : reqs) {
                invoke_apply_sp_effect(g_addrs, r.target_chr, r.sp_effect_id, r.source_chr);
            }
        }
        if (g_nemesis_runtime != nullptr) {
            const auto souls_batch = g_nemesis_runtime->drain_pending_souls(4);
            for (int32_t amt : souls_batch) {
                const bool ok = invoke_add_souls(g_addrs, amt);
                JsonlLogger::instance().log(ok ? "INFO" : "WARN", "Nemesis", "add_souls_executed", {
                    {"amount", amt},
                    {"ok", ok}
                });
            }
        }

        if (g_director_runtime != nullptr) {
            const auto dir_souls = g_director_runtime->drain_pending_souls(4);
            for (int32_t amt : dir_souls) {
                const bool ok = invoke_add_souls(g_addrs, amt);
                JsonlLogger::instance().log(ok ? "INFO" : "WARN", "Director", "add_souls_executed", {
                    {"amount", amt},
                    {"ok", ok}
                });
            }
            const auto dir_fx = g_director_runtime->drain_pending_speffects(4);
            for (const auto& r : dir_fx) {
                invoke_apply_sp_effect(g_addrs, r.target_chr, r.sp_effect_id, r.source_chr);
            }
        }

        if (g_rtv == nullptr) {
            create_render_target(swap_chain);
        }
        g_last_stats = {};
        g_last_stats.rtv_ok = (g_rtv != nullptr);

        OverlaySharedState st;
        {
            std::lock_guard<std::mutex> lock(g_state_mutex);
            st = g_shared_state;
        }

        const uint64_t now_ms = GetTickCount64();
        const bool show_banner = !st.banner.text.empty() && st.banner.duration_ms > 0 &&
                                 now_ms >= st.banner.start_ms &&
                                 (now_ms - st.banner.start_ms) < st.banner.duration_ms;
        const bool show_overhead = st.in_world && !st.is_safe_zone &&
                                   (!st.overhead_tags.empty() || !st.overhead_countdowns.empty());

        if (g_rtv != nullptr && (show_banner || show_overhead)) {
            ImGui_ImplDX11_NewFrame();
            ImGui_ImplWin32_NewFrame();
            ImGuiIO& io = ImGui::GetIO();
            if (g_bb_width > 0 && g_bb_height > 0) {
                io.DisplaySize.x = static_cast<float>(g_bb_width);
                io.DisplaySize.y = static_cast<float>(g_bb_height);
            }
            ImGui::NewFrame();

            if (show_overhead) {
                render_overhead_labels(st);
            } else {
                g_overhead_rendered_count.store(0);
            }
            if (show_banner) {
                render_lower_center_banner(st.banner);
            }

            ImGui::Render();
            ImDrawData* draw_data = ImGui::GetDrawData();
            if (draw_data != nullptr) {
                g_last_stats.cmd_lists = draw_data->CmdListsCount;
                g_last_stats.vtx_count = draw_data->TotalVtxCount;
                g_last_stats.display_w = draw_data->DisplaySize.x;
                g_last_stats.display_h = draw_data->DisplaySize.y;
            }

            ID3D11RenderTargetView* prev_rtv = nullptr;
            ID3D11DepthStencilView* prev_dsv = nullptr;
            g_context->OMGetRenderTargets(1, &prev_rtv, &prev_dsv);
            g_context->OMSetRenderTargets(1, &g_rtv, nullptr);
            ImGui_ImplDX11_RenderDrawData(draw_data);
            g_context->OMSetRenderTargets(1, &prev_rtv, prev_dsv);
            if (prev_rtv != nullptr) {
                prev_rtv->Release();
            }
            if (prev_dsv != nullptr) {
                prev_dsv->Release();
            }
        }

        int rem = g_shot_frames_remaining.load(std::memory_order_acquire);
        if (rem > 0) {
            if (g_shot_frames_remaining.compare_exchange_strong(rem, rem - 1) && (rem - 1) == 0) {
                std::filesystem::path shot_path;
                {
                    std::lock_guard<std::mutex> lock(g_shot_mutex);
                    shot_path = g_pending_shot_path;
                }
                if (!shot_path.empty()) {
                    save_backbuffer_bmp(swap_chain, shot_path);
                }
            }
        }
    }
}

HRESULT __stdcall vtable_hook_present(IDXGISwapChain* swap_chain, UINT sync_interval, UINT flags) {
    render_overlay_on_present(swap_chain);
    g_drawn_this_frame = true;
    return g_vtable_orig_present(swap_chain, sync_interval, flags);
}

HRESULT __stdcall vtable_hook_resize_buffers(
    IDXGISwapChain* swap_chain,
    UINT buffer_count,
    UINT width,
    UINT height,
    DXGI_FORMAT new_format,
    UINT swap_chain_flags) {
    release_render_target();
    g_resizing_via_vtable = true;
    const HRESULT hr = g_vtable_orig_resize_buffers(swap_chain, buffer_count, width, height, new_format, swap_chain_flags);
    g_resizing_via_vtable = false;
    if (SUCCEEDED(hr) && g_imgui_ready) {
        create_render_target(swap_chain);
    }
    return hr;
}

HRESULT __stdcall hook_present(IDXGISwapChain* swap_chain, UINT sync_interval, UINT flags) {
    if (!g_drawn_this_frame) {
        render_overlay_on_present(swap_chain);
    }
    g_drawn_this_frame = false;
    return g_orig_present(swap_chain, sync_interval, flags);
}

HRESULT __stdcall hook_resize_buffers(
    IDXGISwapChain* swap_chain,
    UINT buffer_count,
    UINT width,
    UINT height,
    DXGI_FORMAT new_format,
    UINT swap_chain_flags) {
    if (g_resizing_via_vtable) {
        return g_orig_resize_buffers(swap_chain, buffer_count, width, height, new_format, swap_chain_flags);
    }
    release_render_target();
    const HRESULT hr = g_orig_resize_buffers(swap_chain, buffer_count, width, height, new_format, swap_chain_flags);
    if (SUCCEEDED(hr) && g_imgui_ready) {
        create_render_target(swap_chain);
    }
    return hr;
}

} // namespace

bool install_dx11_hook(
    const OverlaySharedState& initial_state,
    AdaptationRuntime* runtime,
    NemesisRuntime* nemesis_runtime,
    DirectorRuntime* director_runtime,
    const ResolvedAddresses* addrs) {
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        g_shared_state = initial_state;
        g_runtime = runtime;
        g_nemesis_runtime = nemesis_runtime;
        g_director_runtime = director_runtime;
        if (addrs != nullptr) {
            g_addrs = *addrs;
        }
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"LivingCurseDummyDX11";
    RegisterClassExW(&wc);

    HWND dummy_hwnd = CreateWindowExW(
        0,
        wc.lpszClassName,
        L"",
        WS_OVERLAPPEDWINDOW,
        0, 0, 100, 100,
        nullptr, nullptr, wc.hInstance, nullptr);
    if (dummy_hwnd == nullptr) {
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return false;
    }

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 1;
    sd.BufferDesc.Width = 100;
    sd.BufferDesc.Height = 100;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = dummy_hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    IDXGISwapChain* dummy_sc = nullptr;
    ID3D11Device* dummy_dev = nullptr;
    ID3D11DeviceContext* dummy_ctx = nullptr;
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;

    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &fl, 1, D3D11_SDK_VERSION,
        &sd, &dummy_sc, &dummy_dev, nullptr, &dummy_ctx);
    if (FAILED(hr)) {
        hr = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &fl, 1, D3D11_SDK_VERSION,
            &sd, &dummy_sc, &dummy_dev, nullptr, &dummy_ctx);
    }

    if (FAILED(hr) || dummy_sc == nullptr) {
        DestroyWindow(dummy_hwnd);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        JsonlLogger::instance().log("ERROR", "Hook", "dx11_dummy_failed", {{"hr", hr}});
        return false;
    }

    void** vtable = *reinterpret_cast<void***>(dummy_sc);
    void* present_target = vtable[8];
    void* resize_target = vtable[13];

    dummy_sc->Release();
    dummy_ctx->Release();
    dummy_dev->Release();
    DestroyWindow(dummy_hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);

    const MH_STATUS mh_st = MH_Initialize();
    if (mh_st != MH_OK && mh_st != MH_ERROR_ALREADY_INITIALIZED) {
        JsonlLogger::instance().log("ERROR", "Hook", "minhook_init_failed");
        return false;
    }

    if (MH_CreateHook(present_target, &hook_present, reinterpret_cast<void**>(&g_orig_present)) != MH_OK ||
        MH_CreateHook(resize_target, &hook_resize_buffers, reinterpret_cast<void**>(&g_orig_resize_buffers)) != MH_OK) {
        JsonlLogger::instance().log("ERROR", "Hook", "dx11_create_hook_failed");
        return false;
    }

    if (MH_EnableHook(present_target) != MH_OK || MH_EnableHook(resize_target) != MH_OK) {
        JsonlLogger::instance().log("ERROR", "Hook", "dx11_enable_hook_failed");
        return false;
    }

    char p_buf[32]{};
    char r_buf[32]{};
    std::snprintf(p_buf, sizeof(p_buf), "0x%p", present_target);
    std::snprintf(r_buf, sizeof(r_buf), "0x%p", resize_target);
    JsonlLogger::instance().log("INFO", "Hook", "dx11_hook_installed", {
        {"present_addr", p_buf},
        {"resize_buffers_addr", r_buf}
    });
    return true;
}

void uninstall_dx11_hook() noexcept {
    seh_restore_shadow_vtable();
    MH_DisableHook(MH_ALL_HOOKS);
    MH_Uninitialize();
}

void update_overlay_snapshot(
    bool in_world,
    bool is_safe_zone,
    const lc::core::Vec3& player_pos,
    const BannerState& banner,
    const std::vector<OverheadEnemyTag>& overhead_tags,
    const std::vector<OverheadCountdownTag>& overhead_countdowns) {
    std::lock_guard<std::mutex> lock(g_state_mutex);
    g_shared_state.in_world = in_world;
    g_shared_state.is_safe_zone = is_safe_zone;
    g_shared_state.player_pos = player_pos;
    g_shared_state.banner = banner;
    g_shared_state.overhead_tags = overhead_tags;
    g_shared_state.overhead_countdowns = overhead_countdowns;
}

lc::core::Config get_overlay_config() {
    std::lock_guard<std::mutex> lock(g_state_mutex);
    return g_shared_state.config;
}

void request_screenshot(const std::filesystem::path& output_path) {
    {
        std::lock_guard<std::mutex> lock(g_shot_mutex);
        g_pending_shot_path = output_path;
    }
    g_shot_frames_remaining.store(4, std::memory_order_release);
}

} // namespace lc::hook

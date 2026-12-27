#include "test_input.hpp"
#include "logger.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>

#include <MinHook.h>

namespace lc::hook {

namespace {

#pragma pack(push, 1)
struct LcXInputGamepad {
    uint16_t wButtons;
    uint8_t bLeftTrigger;
    uint8_t bRightTrigger;
    int16_t sThumbLX;
    int16_t sThumbLY;
    int16_t sThumbRX;
    int16_t sThumbRY;
};

struct LcXInputState {
    uint32_t dwPacketNumber;
    LcXInputGamepad Gamepad;
};
#pragma pack(pop)

using XInputGetStateFn = DWORD(WINAPI*)(DWORD, LcXInputState*);
using GetForegroundWindowFn = HWND(WINAPI*)();

XInputGetStateFn g_orig_xinput_get_state = nullptr;
GetForegroundWindowFn g_orig_get_foreground_window = nullptr;

std::atomic<HWND> g_game_hwnd{nullptr};
std::atomic<uint64_t> g_expire_ms{0};
std::atomic<uint16_t> g_buttons{0};
std::atomic<int16_t> g_lx{0};
std::atomic<int16_t> g_ly{0};
std::atomic<uint32_t> g_packet_seq{1};
std::atomic<bool> g_was_pressed{false};
std::atomic<bool> g_virtual_pad_connected{false};

DWORD WINAPI hook_xinput_get_state(DWORD dwUserIndex, LcXInputState* pState) {
    if (dwUserIndex == 0 && pState != nullptr) {
        if (g_virtual_pad_connected.load(std::memory_order_acquire)) {
            const bool pressed = (GetTickCount64() < g_expire_ms.load(std::memory_order_acquire));
            const bool prev = g_was_pressed.exchange(pressed, std::memory_order_relaxed);
            if (pressed != prev) {
                g_packet_seq.fetch_add(1, std::memory_order_relaxed);
            }
            std::memset(pState, 0, sizeof(*pState));
            pState->dwPacketNumber = g_packet_seq.load(std::memory_order_relaxed);
            if (pressed) {
                pState->Gamepad.wButtons = g_buttons.load(std::memory_order_relaxed);
                pState->Gamepad.sThumbLX = g_lx.load(std::memory_order_relaxed);
                pState->Gamepad.sThumbLY = g_ly.load(std::memory_order_relaxed);
            }
            return ERROR_SUCCESS;
        }
    }
    return g_orig_xinput_get_state ? g_orig_xinput_get_state(dwUserIndex, pState) : ERROR_DEVICE_NOT_CONNECTED;
}

HWND WINAPI hook_get_foreground_window() {
    HWND real_fg = g_orig_get_foreground_window ? g_orig_get_foreground_window() : nullptr;
    HWND game = g_game_hwnd.load(std::memory_order_relaxed);
    if (game != nullptr && (real_fg == nullptr || GetTickCount64() < g_expire_ms.load(std::memory_order_acquire))) {
        return game;
    }
    return real_fg;
}

} // namespace

bool install_test_input_hook() {
    const MH_STATUS init_st = MH_Initialize();
    if (init_st != MH_OK && init_st != MH_ERROR_ALREADY_INITIALIZED) {
        JsonlLogger::instance().log("ERROR", "Hook", "test_input_minhook_init_failed");
        return false;
    }

    HMODULE xinput_mod = GetModuleHandleW(L"xinput1_3.dll");
    if (xinput_mod == nullptr) {
        xinput_mod = LoadLibraryW(L"xinput1_3.dll");
    }
    void* xinput_target = xinput_mod ? reinterpret_cast<void*>(GetProcAddress(xinput_mod, "XInputGetState")) : nullptr;

    HMODULE user32_mod = GetModuleHandleW(L"user32.dll");
    void* fg_target = user32_mod ? reinterpret_cast<void*>(GetProcAddress(user32_mod, "GetForegroundWindow")) : nullptr;

    bool xinput_ok = false;
    if (xinput_target != nullptr) {
        if (MH_CreateHook(xinput_target, &hook_xinput_get_state, reinterpret_cast<void**>(&g_orig_xinput_get_state)) == MH_OK &&
            MH_EnableHook(xinput_target) == MH_OK) {
            xinput_ok = true;
        }
    }

    bool fg_ok = false;
    if (fg_target != nullptr) {
        if (MH_CreateHook(fg_target, &hook_get_foreground_window, reinterpret_cast<void**>(&g_orig_get_foreground_window)) == MH_OK &&
            MH_EnableHook(fg_target) == MH_OK) {
            fg_ok = true;
        }
    }

    char xi_buf[32]{};
    char fg_buf[32]{};
    std::snprintf(xi_buf, sizeof(xi_buf), "0x%p", xinput_target);
    std::snprintf(fg_buf, sizeof(fg_buf), "0x%p", fg_target);
    JsonlLogger::instance().log("INFO", "Hook", "test_input_hook_installed", {
        {"xinput_hooked", xinput_ok},
        {"xinput_addr", xi_buf},
        {"get_foreground_hooked", fg_ok},
        {"get_foreground_addr", fg_buf}
    });

    return xinput_ok;
}

void set_test_input_game_hwnd(HWND hwnd) noexcept {
    g_game_hwnd.store(hwnd, std::memory_order_relaxed);
}

void inject_gamepad_pulse(uint16_t buttons, int16_t lx, int16_t ly, uint32_t duration_ms) noexcept {
    g_buttons.store(buttons, std::memory_order_relaxed);
    g_lx.store(lx, std::memory_order_relaxed);
    g_ly.store(ly, std::memory_order_relaxed);
    g_packet_seq.fetch_add(1, std::memory_order_relaxed);
    g_was_pressed.store(true, std::memory_order_relaxed);
    g_expire_ms.store(GetTickCount64() + static_cast<uint64_t>(duration_ms), std::memory_order_release);
    g_virtual_pad_connected.store(true, std::memory_order_release);
}

} // namespace lc::hook

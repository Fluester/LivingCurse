#pragma once

#include <cstdint>
#include <windows.h>

namespace lc::hook {

bool install_test_input_hook();
void set_test_input_game_hwnd(HWND hwnd) noexcept;
void inject_gamepad_pulse(uint16_t buttons, int16_t lx, int16_t ly, uint32_t duration_ms) noexcept;

} // namespace lc::hook

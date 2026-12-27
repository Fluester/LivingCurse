#include "safe_memory.hpp"

#include <cstring>
#include <windows.h>

namespace lc::hook {

bool is_valid_user_ptr(uintptr_t addr) noexcept {
    return addr >= 0x10000ULL && addr <= 0x00007FFFFFFFFFFFULL;
}

bool safe_read_bytes(uintptr_t addr, void* dst, size_t len) noexcept {
    if (dst == nullptr || len == 0 || !is_valid_user_ptr(addr)) {
        return false;
    }
    if (!is_valid_user_ptr(addr + len - 1)) {
        return false;
    }

    __try {
        std::memcpy(dst, reinterpret_cast<const void*>(addr), len);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool safe_write_bytes(uintptr_t addr, const void* src, size_t len) noexcept {
    if (src == nullptr || len == 0 || !is_valid_user_ptr(addr)) {
        return false;
    }
    if (!is_valid_user_ptr(addr + len - 1)) {
        return false;
    }

    __try {
        std::memcpy(reinterpret_cast<void*>(addr), src, len);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

} // namespace lc::hook

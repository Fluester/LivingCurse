#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>

namespace lc::hook {

bool is_valid_user_ptr(uintptr_t addr) noexcept;
bool safe_read_bytes(uintptr_t addr, void* dst, size_t len) noexcept;
bool safe_write_bytes(uintptr_t addr, const void* src, size_t len) noexcept;

template <typename T>
inline bool safe_read(uintptr_t addr, T& out) noexcept {
    return safe_read_bytes(addr, &out, sizeof(T));
}

template <typename T>
inline bool safe_write(uintptr_t addr, const T& val) noexcept {
    return safe_write_bytes(addr, &val, sizeof(T));
}

template <typename T>
inline bool safe_read_chain(uintptr_t base, std::initializer_list<uintptr_t> offsets, T& out) noexcept {
    uintptr_t cur = base;
    size_t idx = 0;
    for (uintptr_t off : offsets) {
        if (!is_valid_user_ptr(cur)) {
            return false;
        }
        const bool is_last = (idx + 1 == offsets.size());
        if (is_last) {
            return safe_read<T>(cur + off, out);
        }
        uintptr_t next = 0;
        if (!safe_read<uintptr_t>(cur + off, next)) {
            return false;
        }
        cur = next;
        ++idx;
    }
    return false;
}

} // namespace lc::hook

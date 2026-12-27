#pragma once

#include "aob_scanner.hpp"

#include <cstddef>

namespace lc::hook {

struct MsgPatchStats {
    bool applied = false;
    size_t fmg_slots_patched = 0;
    size_t ring_entries_patched = 0;
    size_t weapon_entries_patched = 0;
    size_t armor_entries_patched = 0;
};

class MsgPatcher {
public:
    static MsgPatcher& instance() noexcept;

    bool apply_or_restore(const ResolvedAddresses& addrs, bool enable_gear_rework);
    MsgPatchStats stats() const noexcept;
};

} // namespace lc::hook

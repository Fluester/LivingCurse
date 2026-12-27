#include "msg_patcher.hpp"
#include "logger.hpp"
#include "param_patcher.hpp"
#include "safe_memory.hpp"

#include "lc/core/fmg_patcher.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <windows.h>

namespace lc::hook {

namespace {

// Verified MsgRepository layout on DS3 1.15.2.0 (RVA 0x2354090 / 0x2354120)
constexpr uintptr_t kMsgRepoCategories = 0x08;
constexpr uintptr_t kMsgRepoNumCategories = 0x10;
constexpr uintptr_t kMsgRepoNumSlots = 0x14;
constexpr size_t kMaxFmgReadBytes = 16u * 1024u * 1024u;

constexpr int kMaxGroupAttempts = 3;
constexpr uint64_t kRetryIntervalMs = 2000ULL;

// Verified DS3 1.15.2.0 cat0 FMG slot IDs (shared with Catch2 via lc/core/fmg_patcher.hpp)
//   Weapons: 21/25 (218/222, 258/262)  |  Protectors: 22/26 (219/223, 259/263)  |  Rings: 23/27 (220/224, 260/264)
constexpr const std::array<uint32_t, 8>& kTargetRingFmgSlots = lc::core::kRingFmgSlots;
constexpr const std::array<uint32_t, 8>& kTargetWeaponFmgSlots = lc::core::kWeaponFmgSlots;
constexpr const std::array<uint32_t, 8>& kTargetArmorFmgSlots = lc::core::kArmorFmgSlots;

struct PatchedSlot {
    uintptr_t slot_addr = 0;
    uintptr_t orig_ptr = 0;
    uintptr_t patched_ptr = 0;
    size_t entries_patched = 0;
    std::unique_ptr<uint8_t[]> owned_buffer;
};

std::mutex g_mutex;
std::vector<PatchedSlot> g_patched_slots;
std::vector<std::unique_ptr<uint8_t[]>> g_retired_buffers; // Never freed mid-frame to avoid UI UAF
std::unordered_set<uint32_t> g_logged_skipped_slots;
bool g_rings_patched = false;
bool g_weapons_patched = false;
bool g_armors_patched = false;
int g_ring_attempts = 0;
int g_weapon_attempts = 0;
int g_armor_attempts = 0;
uint64_t g_last_ring_attempt_ms = 0;
uint64_t g_last_weapon_attempt_ms = 0;
uint64_t g_last_armor_attempt_ms = 0;
bool g_logged_unavailable = false;
MsgPatchStats g_stats{};

void log_slot_skipped_once(const char* group_name, uint32_t slot_id, const char* reason, int extra_size = -1, int extra_ver = -1) {
    if (!g_logged_skipped_slots.insert(slot_id).second) {
        return;
    }
    nlohmann::json data = {{"group", group_name}, {"slot_id", slot_id}, {"reason", reason}};
    if (extra_size >= 0) data["size"] = extra_size;
    if (extra_ver >= 0) data["version"] = extra_ver;
    JsonlLogger::instance().log("DEBUG", "Core", "msg_fmg_slot_skipped", data);
}

void reset_attempt_state_locked() noexcept {
    g_rings_patched = false;
    g_weapons_patched = false;
    g_armors_patched = false;
    g_ring_attempts = 0;
    g_weapon_attempts = 0;
    g_armor_attempts = 0;
    g_last_ring_attempt_ms = 0;
    g_last_weapon_attempt_ms = 0;
    g_last_armor_attempt_ms = 0;
    g_logged_skipped_slots.clear();
}

void restore_all_locked() {
    size_t restored = 0;
    for (auto& ps : g_patched_slots) {
        uintptr_t cur = 0;
        if (safe_read<uintptr_t>(ps.slot_addr, cur) && cur == ps.patched_ptr) {
            if (safe_write<uintptr_t>(ps.slot_addr, ps.orig_ptr)) {
                ++restored;
            }
        }
        if (ps.owned_buffer) {
            g_retired_buffers.push_back(std::move(ps.owned_buffer));
        }
    }
    g_patched_slots.clear();
    reset_attempt_state_locked();
    g_stats = {};
    JsonlLogger::instance().log("INFO", "Core", "msg_fmg_restored", {
        {"slots_restored", restored}
    });
}

size_t patch_fmg_group_locked(
    const char* group_name,
    uintptr_t cat0,
    uint32_t num_slots,
    const std::array<uint32_t, 8>& slots,
    const std::unordered_map<int32_t, std::u16string>& appends,
    size_t& out_slots_patched) {
    out_slots_patched = 0;
    if (appends.empty()) {
        return 0;
    }
    size_t total_entries = 0;
    for (uint32_t slot_id : slots) {
        if (slot_id >= num_slots) {
            log_slot_skipped_once(group_name, slot_id, "slot_oob");
            continue;
        }
        const uintptr_t slot_addr = cat0 + static_cast<uintptr_t>(slot_id) * sizeof(uintptr_t);
        uintptr_t fmg_ptr = 0;
        if (!safe_read<uintptr_t>(slot_addr, fmg_ptr) || !is_valid_user_ptr(fmg_ptr)) {
            continue;
        }

        uint8_t hdr[0x28]{};
        if (!safe_read_bytes(fmg_ptr, hdr, sizeof(hdr))) {
            log_slot_skipped_once(group_name, slot_id, "hdr_read_fail");
            continue;
        }
        const uint8_t big_endian = hdr[0x01];
        const uint8_t version = hdr[0x02];
        uint32_t file_size = 0;
        std::memcpy(&file_size, hdr + 0x04, sizeof(file_size));
        if (big_endian != 0 || version != 2 || file_size < 0x28 || file_size > kMaxFmgReadBytes) {
            log_slot_skipped_once(group_name, slot_id, "bad_hdr", static_cast<int>(file_size), static_cast<int>(version));
            continue;
        }

        std::vector<uint8_t> raw(file_size);
        if (!safe_read_bytes(fmg_ptr, raw.data(), raw.size())) {
            log_slot_skipped_once(group_name, slot_id, "body_read_fail");
            continue;
        }

        auto cloned = lc::core::clone_and_append_fmg_v2(
            raw.data(),
            raw.size(),
            static_cast<uint64_t>(fmg_ptr),
            appends,
            /*relocate_for_live_ram=*/true);
        if (!cloned.ok || cloned.entries_patched == 0 || !cloned.buffer) {
            log_slot_skipped_once(
                group_name, slot_id, cloned.ok ? "no_matching_ids" : "validate_failed",
                static_cast<int>(file_size));
            continue;
        }

        const uintptr_t new_ptr = reinterpret_cast<uintptr_t>(cloned.buffer.get());
        if (!safe_write<uintptr_t>(slot_addr, new_ptr)) {
            continue;
        }

        total_entries += cloned.entries_patched;
        ++out_slots_patched;
        g_patched_slots.push_back({
            slot_addr,
            fmg_ptr,
            new_ptr,
            cloned.entries_patched,
            std::move(cloned.buffer)
        });
    }
    return total_entries;
}

bool resolve_cat0(const ResolvedAddresses& addrs, uintptr_t& out_cat0, uint32_t& out_num_slots) noexcept {
    out_cat0 = 0;
    out_num_slots = 0;
    if (addrs.msg_repository == 0) {
        return false;
    }

    uintptr_t msg_repo = 0;
    if (!safe_read<uintptr_t>(addrs.msg_repository, msg_repo) || !is_valid_user_ptr(msg_repo)) {
        return false;
    }

    uintptr_t categories = 0;
    uint32_t num_categories = 0;
    uint32_t num_slots = 0;
    if (!safe_read<uintptr_t>(msg_repo + kMsgRepoCategories, categories) || !is_valid_user_ptr(categories) ||
        !safe_read<uint32_t>(msg_repo + kMsgRepoNumCategories, num_categories) ||
        !safe_read<uint32_t>(msg_repo + kMsgRepoNumSlots, num_slots)) {
        return false;
    }
    if (num_categories < 1 || num_categories > 64 || num_slots < 32 || num_slots > 2048) {
        return false;
    }

    uintptr_t cat0 = 0;
    if (!safe_read<uintptr_t>(categories, cat0) || !is_valid_user_ptr(cat0)) {
        return false;
    }

    out_cat0 = cat0;
    out_num_slots = num_slots;
    return true;
}

} // namespace

MsgPatcher& MsgPatcher::instance() noexcept {
    static MsgPatcher s;
    return s;
}

bool MsgPatcher::apply_or_restore(const ResolvedAddresses& addrs, bool enable_gear_rework) {
    std::lock_guard<std::mutex> lock(g_mutex);

    if (!enable_gear_rework) {
        if (g_rings_patched || g_weapons_patched || g_armors_patched || !g_patched_slots.empty()) {
            restore_all_locked();
        }
        return true;
    }

    uintptr_t cat0 = 0;
    uint32_t num_slots = 0;
    if (!resolve_cat0(addrs, cat0, num_slots)) {
        if (!g_logged_unavailable) {
            g_logged_unavailable = true;
            JsonlLogger::instance().log("WARN", "Core", "msg_repo_unavailable", {
                {"msg_repo_sym", addrs.msg_repository}
            });
        }
        return false;
    }

    // If already patched, verify the game hasn't reloaded MsgRepository with fresh FMG pointers
    if (!g_patched_slots.empty()) {
        uintptr_t cur = 0;
        const auto& first = g_patched_slots.front();
        if (!safe_read<uintptr_t>(first.slot_addr, cur) || cur != first.patched_ptr) {
            for (auto& ps : g_patched_slots) {
                if (ps.owned_buffer) {
                    g_retired_buffers.push_back(std::move(ps.owned_buffer));
                }
            }
            g_patched_slots.clear();
            reset_attempt_state_locked();
            g_stats = {};
        }
    }

    const uint64_t now_ms = GetTickCount64();
    const bool rings_done = g_rings_patched || g_ring_attempts >= kMaxGroupAttempts;
    const bool weapons_done = g_weapons_patched || g_weapon_attempts >= kMaxGroupAttempts;
    const bool armors_done = g_armors_patched || g_armor_attempts >= kMaxGroupAttempts;
    if (rings_done && weapons_done && armors_done) {
        return !g_patched_slots.empty();
    }

    bool any_new = false;
    if (!rings_done && (g_last_ring_attempt_ms == 0 || (now_ms - g_last_ring_attempt_ms) >= kRetryIntervalMs)) {
        g_last_ring_attempt_ms = now_ms;
        ++g_ring_attempts;
        size_t s = 0;
        auto ring_appends = ParamPatcher::instance().build_ring_fmg_appends();
        if (ring_appends.empty()) {
            ring_appends = lc::core::build_reworked_ring_fmg_appends();
        }
        const size_t n = patch_fmg_group_locked("rings", cat0, num_slots, kTargetRingFmgSlots, ring_appends, s);
        if (s > 0) {
            g_rings_patched = true;
            g_stats.ring_entries_patched = n;
            any_new = true;
        }
    }
    if (!weapons_done && (g_last_weapon_attempt_ms == 0 || (now_ms - g_last_weapon_attempt_ms) >= kRetryIntervalMs)) {
        const auto wep_appends = ParamPatcher::instance().build_weapon_fmg_appends();
        if (!wep_appends.empty()) {
            g_last_weapon_attempt_ms = now_ms;
            ++g_weapon_attempts;
            size_t s = 0;
            const size_t n = patch_fmg_group_locked("weapons", cat0, num_slots, kTargetWeaponFmgSlots, wep_appends, s);
            if (s > 0) {
                g_weapons_patched = true;
                g_stats.weapon_entries_patched = n;
                any_new = true;
            }
        }
    }
    if (!armors_done && (g_last_armor_attempt_ms == 0 || (now_ms - g_last_armor_attempt_ms) >= kRetryIntervalMs)) {
        const auto armor_appends = ParamPatcher::instance().build_armor_fmg_appends();
        if (!armor_appends.empty()) {
            g_last_armor_attempt_ms = now_ms;
            ++g_armor_attempts;
            size_t s = 0;
            const size_t n = patch_fmg_group_locked("armors", cat0, num_slots, kTargetArmorFmgSlots, armor_appends, s);
            if (s > 0) {
                g_armors_patched = true;
                g_stats.armor_entries_patched = n;
                any_new = true;
            }
        }
    }

    if (g_patched_slots.empty()) {
        return false;
    }

    g_stats.applied = true;
    g_stats.fmg_slots_patched = g_patched_slots.size();

    if (any_new) {
        JsonlLogger::instance().log("INFO", "Core", "msg_fmg_patched", {
            {"fmg_slots_patched", g_stats.fmg_slots_patched},
            {"ring_entries_patched", g_stats.ring_entries_patched},
            {"weapon_entries_patched", g_stats.weapon_entries_patched},
            {"armor_entries_patched", g_stats.armor_entries_patched}
        });
    }
    return true;
}

MsgPatchStats MsgPatcher::stats() const noexcept {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_stats;
}

} // namespace lc::hook

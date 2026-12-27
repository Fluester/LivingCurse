#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace lc::core {

// Verified DS3 1.15.2.0 MsgRepository category-0 FMG slot IDs (item.msgbnd):
//   Goods: 20/24 (217/221, 257/261) - intentionally excluded from equipment patches
//   Weapons: 21/25 (218/222, 258/262)
//   Protectors (Armor): 22/26 (219/223, 259/263)
//   Accessories (Rings): 23/27 (220/224, 260/264)
inline constexpr std::array<uint32_t, 8> kRingFmgSlots = {
    112u, 23u, 220u, 260u, // AccessoryInfo
    109u, 27u, 224u, 264u  // AccessoryCaption
};
inline constexpr std::array<uint32_t, 8> kWeaponFmgSlots = {
    110u, 21u, 218u, 258u, // WeaponInfo
    100u, 25u, 222u, 262u  // WeaponCaption
};
inline constexpr std::array<uint32_t, 8> kArmorFmgSlots = {
    114u, 22u, 219u, 259u, // ProtectorInfo
    106u, 26u, 223u, 263u  // ProtectorCaption
};

struct FmgHeaderInfo {
    uint32_t file_size = 0;
    uint32_t group_count = 0;
    uint32_t string_count = 0;
    uint64_t string_offsets_rel = 0;
    bool was_relocated = false;
};

struct FmgCloneResult {
    bool ok = false;
    size_t entries_patched = 0;
    std::unique_ptr<uint8_t[]> buffer;
    size_t buffer_size = 0;
};

bool validate_fmg_v2(
    const uint8_t* data,
    size_t available_bytes,
    uint64_t live_base_addr,
    FmgHeaderInfo& out_info) noexcept;

std::optional<std::u16string> fmg_lookup_string(
    const uint8_t* data,
    size_t size,
    int32_t msg_id,
    uint64_t live_base_addr = 0);

FmgCloneResult clone_and_append_fmg_v2(
    const uint8_t* src_data,
    size_t src_size,
    uint64_t src_live_base_addr,
    const std::unordered_map<int32_t, std::u16string>& appends,
    bool relocate_for_live_ram);

std::u16string utf8_to_u16_fmg(std::string_view s);
std::unordered_map<int32_t, std::u16string> build_reworked_ring_fmg_appends();

std::vector<uint8_t> build_synthetic_fmg_v2(
    const std::vector<std::pair<int32_t, std::u16string>>& entries);

} // namespace lc::core

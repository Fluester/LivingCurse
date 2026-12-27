#include "lc/core/fmg_patcher.hpp"
#include "lc/core/gear_rework.hpp"

#include <algorithm>
#include <cstring>
#include <string_view>

namespace lc::core {

namespace {

inline constexpr size_t kFmgHeaderSize = 0x28;
inline constexpr size_t kFmgGroupStride = 0x10;
inline constexpr size_t kFmgOffsetStride = 0x08;
inline constexpr uint32_t kMaxFmgFileSize = 32u * 1024u * 1024u;
inline constexpr uint32_t kMaxFmgGroups = 100000u;
inline constexpr uint32_t kMaxFmgStrings = 200000u;
inline constexpr std::u16string_view kLivingCurseTag = u"[Living Curse]";
inline constexpr std::u16string_view kLivingCursePrefix = u"\n[Living Curse] ";
inline constexpr std::u16string_view kLivingCurseNullPrefix = u"[Living Curse] ";

template <typename T>
T read_le(const uint8_t* base, size_t offset) noexcept {
    T v{};
    std::memcpy(&v, base + offset, sizeof(T));
    return v;
}

template <typename T>
void write_le(uint8_t* base, size_t offset, T v) noexcept {
    std::memcpy(base + offset, &v, sizeof(T));
}

bool find_msg_offset_index(
    const uint8_t* data,
    const FmgHeaderInfo& info,
    int32_t msg_id,
    uint32_t& out_index) noexcept {
    if (info.group_count == 0) {
        return false;
    }
    int64_t lo = 0;
    int64_t hi = static_cast<int64_t>(info.group_count) - 1;
    while (lo <= hi) {
        const int64_t mid = lo + (hi - lo) / 2;
        const size_t goff = kFmgHeaderSize + static_cast<size_t>(mid) * kFmgGroupStride;
        const uint32_t offset_index = read_le<uint32_t>(data, goff + 0x00);
        const int32_t first_id = read_le<int32_t>(data, goff + 0x04);
        const int32_t last_id = read_le<int32_t>(data, goff + 0x08);
        if (first_id > last_id) {
            break; // fall through to linear scan
        }
        if (msg_id < first_id) {
            hi = mid - 1;
        } else if (msg_id > last_id) {
            lo = mid + 1;
        } else {
            const uint64_t rel_idx = static_cast<uint64_t>(offset_index) +
                                     static_cast<uint64_t>(static_cast<int64_t>(msg_id) - static_cast<int64_t>(first_id));
            if (rel_idx >= info.string_count) {
                return false;
            }
            out_index = static_cast<uint32_t>(rel_idx);
            return true;
        }
    }
    // Linear fallback for FMGs containing empty or unsorted/adjacent groups that DS3 accepts natively
    for (uint32_t i = 0; i < info.group_count; ++i) {
        const size_t goff = kFmgHeaderSize + static_cast<size_t>(i) * kFmgGroupStride;
        const uint32_t offset_index = read_le<uint32_t>(data, goff + 0x00);
        const int32_t first_id = read_le<int32_t>(data, goff + 0x04);
        const int32_t last_id = read_le<int32_t>(data, goff + 0x08);
        if (first_id > last_id) {
            continue;
        }
        if (msg_id >= first_id && msg_id <= last_id) {
            const uint64_t rel_idx = static_cast<uint64_t>(offset_index) +
                                     static_cast<uint64_t>(static_cast<int64_t>(msg_id) - static_cast<int64_t>(first_id));
            if (rel_idx >= info.string_count) {
                return false;
            }
            out_index = static_cast<uint32_t>(rel_idx);
            return true;
        }
    }
    return false;
}

bool read_utf16_z(
    const uint8_t* data,
    uint32_t file_size,
    uint64_t str_rel_off,
    std::u16string& out) noexcept {
    out.clear();
    if (str_rel_off == 0 || str_rel_off >= file_size || (str_rel_off & 1u) != 0) {
        return false;
    }
    size_t pos = static_cast<size_t>(str_rel_off);
    const size_t limit = static_cast<size_t>(file_size);
    while (pos + 2 <= limit) {
        uint16_t ch = 0;
        std::memcpy(&ch, data + pos, sizeof(ch));
        if (ch == 0) {
            return true;
        }
        out.push_back(static_cast<char16_t>(ch));
        pos += 2;
    }
    return false;
}

std::u16string ascii_utf8_to_u16(std::string_view s) {
    std::u16string out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c < 0x80u) {
            out.push_back(static_cast<char16_t>(c));
            ++i;
        } else if ((c & 0xE0u) == 0xC0u && i + 1 < s.size()) {
            const uint32_t cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3Fu);
            out.push_back(static_cast<char16_t>(cp));
            i += 2;
        } else if ((c & 0xF0u) == 0xE0u && i + 2 < s.size()) {
            const uint32_t cp = ((c & 0x0Fu) << 12) |
                                ((static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 6) |
                                (static_cast<unsigned char>(s[i + 2]) & 0x3Fu);
            out.push_back(static_cast<char16_t>(cp));
            i += 3;
        } else {
            out.push_back(u'?');
            ++i;
        }
    }
    return out;
}

} // namespace

std::u16string utf8_to_u16_fmg(std::string_view s) {
    return ascii_utf8_to_u16(s);
}

bool validate_fmg_v2(
    const uint8_t* data,
    size_t available_bytes,
    uint64_t live_base_addr,
    FmgHeaderInfo& out_info) noexcept {
    out_info = {};
    if (data == nullptr || available_bytes < kFmgHeaderSize) {
        return false;
    }

    const uint8_t big_endian = data[0x01];
    const uint8_t version = data[0x02];
    if (big_endian != 0 || version != 2) {
        return false;
    }

    const uint32_t file_size = read_le<uint32_t>(data, 0x04);
    const uint32_t group_count = read_le<uint32_t>(data, 0x0C);
    const uint32_t string_count = read_le<uint32_t>(data, 0x10);
    const uint64_t offsets_raw = read_le<uint64_t>(data, 0x18);

    if (file_size < kFmgHeaderSize || file_size > available_bytes || file_size > kMaxFmgFileSize) {
        return false;
    }
    if (group_count == 0 || group_count > kMaxFmgGroups) {
        return false;
    }
    if (string_count == 0 || string_count > kMaxFmgStrings) {
        return false;
    }

    const uint64_t groups_end = static_cast<uint64_t>(kFmgHeaderSize) +
                                static_cast<uint64_t>(group_count) * kFmgGroupStride;
    if (groups_end > file_size) {
        return false;
    }

    uint64_t offsets_rel = 0;
    bool was_relocated = false;
    if (offsets_raw >= kFmgHeaderSize && offsets_raw < file_size) {
        offsets_rel = offsets_raw;
        was_relocated = false;
    } else if (live_base_addr != 0 &&
               offsets_raw >= live_base_addr + kFmgHeaderSize &&
               offsets_raw < live_base_addr + file_size) {
        offsets_rel = offsets_raw - live_base_addr;
        was_relocated = true;
    } else {
        return false;
    }

    const uint64_t offsets_end = offsets_rel + static_cast<uint64_t>(string_count) * kFmgOffsetStride;
    if (offsets_end > file_size || offsets_rel < groups_end) {
        return false;
    }

    // Allow empty/unsorted/adjacent groups (DS3's native FMG lookup handles them);
    // still enforce strict bounds safety on every valid group span.
    for (uint32_t i = 0; i < group_count; ++i) {
        const size_t goff = kFmgHeaderSize + static_cast<size_t>(i) * kFmgGroupStride;
        const uint32_t offset_index = read_le<uint32_t>(data, goff + 0x00);
        const int32_t first_id = read_le<int32_t>(data, goff + 0x04);
        const int32_t last_id = read_le<int32_t>(data, goff + 0x08);
        if (first_id > last_id) {
            continue;
        }
        const uint64_t span = static_cast<uint64_t>(static_cast<int64_t>(last_id) - static_cast<int64_t>(first_id)) + 1u;
        if (static_cast<uint64_t>(offset_index) + span > string_count) {
            return false;
        }
    }

    out_info.file_size = file_size;
    out_info.group_count = group_count;
    out_info.string_count = string_count;
    out_info.string_offsets_rel = offsets_rel;
    out_info.was_relocated = was_relocated;
    return true;
}

std::optional<std::u16string> fmg_lookup_string(
    const uint8_t* data,
    size_t size,
    int32_t msg_id,
    uint64_t live_base_addr) {
    FmgHeaderInfo info{};
    if (!validate_fmg_v2(data, size, live_base_addr, info)) {
        return std::nullopt;
    }
    uint32_t idx = 0;
    if (!find_msg_offset_index(data, info, msg_id, idx)) {
        return std::nullopt;
    }
    const size_t entry_off = static_cast<size_t>(info.string_offsets_rel) + static_cast<size_t>(idx) * kFmgOffsetStride;
    const uint64_t str_rel = read_le<uint64_t>(data, entry_off);
    if (str_rel == 0) {
        return std::nullopt;
    }
    std::u16string text;
    if (!read_utf16_z(data, info.file_size, str_rel, text)) {
        return std::nullopt;
    }
    return text;
}

FmgCloneResult clone_and_append_fmg_v2(
    const uint8_t* src_data,
    size_t src_size,
    uint64_t src_live_base_addr,
    const std::unordered_map<int32_t, std::u16string>& appends,
    bool relocate_for_live_ram) {
    FmgCloneResult result{};
    FmgHeaderInfo info{};
    if (!validate_fmg_v2(src_data, src_size, src_live_base_addr, info)) {
        return result;
    }

    struct PendingPatch {
        uint32_t offset_index = 0;
        std::u16string new_text;
    };

    std::vector<int32_t> sorted_ids;
    sorted_ids.reserve(appends.size());
    for (const auto& [id, _] : appends) {
        sorted_ids.push_back(id);
    }
    std::sort(sorted_ids.begin(), sorted_ids.end());

    std::vector<PendingPatch> patches;
    for (int32_t msg_id : sorted_ids) {
        uint32_t idx = 0;
        if (!find_msg_offset_index(src_data, info, msg_id, idx)) {
            continue;
        }
        const size_t entry_off = static_cast<size_t>(info.string_offsets_rel) + static_cast<size_t>(idx) * kFmgOffsetStride;
        const uint64_t str_rel = read_le<uint64_t>(src_data, entry_off);
        const auto& suffix = appends.at(msg_id);
        if (str_rel == 0) {
            // Standard DS3 weapons and ~96% of armor pieces have NULL *Info entries;
            // allocate a new string cleanly without a leading newline.
            std::u16string combined;
            combined.reserve(kLivingCurseNullPrefix.size() + suffix.size());
            combined.append(kLivingCurseNullPrefix);
            combined.append(suffix);
            patches.push_back({idx, std::move(combined)});
            continue;
        }
        std::u16string existing;
        if (!read_utf16_z(src_data, info.file_size, str_rel, existing)) {
            continue;
        }
        if (existing.find(kLivingCurseTag) != std::u16string::npos) {
            continue;
        }
        std::u16string combined;
        if (existing.empty()) {
            combined.reserve(kLivingCurseNullPrefix.size() + suffix.size());
            combined.append(kLivingCurseNullPrefix);
        } else {
            combined.reserve(existing.size() + kLivingCursePrefix.size() + suffix.size());
            combined.append(existing);
            combined.append(kLivingCursePrefix);
        }
        combined.append(suffix);
        patches.push_back({idx, std::move(combined)});
    }

    if (patches.empty()) {
        result.ok = true;
        result.entries_patched = 0;
        return result;
    }

    // Copy original FMG verbatim so all untouched strings keep exact original offsets & bytes
    std::vector<uint8_t> work(src_data, src_data + info.file_size);

    // 4-byte align before appending new UTF-16LE strings
    while ((work.size() % 4u) != 0) {
        work.push_back(0);
    }

    for (const auto& p : patches) {
        const uint64_t new_rel_off = static_cast<uint64_t>(work.size());
        const size_t byte_len = (p.new_text.size() + 1u) * sizeof(char16_t);
        work.resize(work.size() + byte_len, 0);
        if (!p.new_text.empty()) {
            std::memcpy(work.data() + new_rel_off, p.new_text.data(), p.new_text.size() * sizeof(char16_t));
        }
        // Null terminator already zero-filled by resize()

        const size_t entry_off = static_cast<size_t>(info.string_offsets_rel) + static_cast<size_t>(p.offset_index) * kFmgOffsetStride;
        write_le<uint64_t>(work.data(), entry_off, new_rel_off);
    }

    if (work.size() > kMaxFmgFileSize) {
        return result;
    }

    write_le<uint32_t>(work.data(), 0x04, static_cast<uint32_t>(work.size()));

    // Allocate fixed-address buffer so live [0x18] pointer never moves
    auto buf = std::make_unique<uint8_t[]>(work.size());
    std::memcpy(buf.get(), work.data(), work.size());

    const uint64_t offsets_field = relocate_for_live_ram
                                       ? static_cast<uint64_t>(reinterpret_cast<uintptr_t>(buf.get()) + info.string_offsets_rel)
                                       : info.string_offsets_rel;
    write_le<uint64_t>(buf.get(), 0x18, offsets_field);

    result.ok = true;
    result.entries_patched = patches.size();
    result.buffer_size = work.size();
    result.buffer = std::move(buf);
    return result;
}

std::unordered_map<int32_t, std::u16string> build_reworked_ring_fmg_appends() {
    std::unordered_map<int32_t, std::u16string> out;
    const auto& cat = ring_rework_catalog();
    out.reserve(cat.size() * 4u);
    for (const auto& entry : cat) {
        const std::u16string desc_u16 = utf8_to_u16_fmg(entry.desc_en);
        for (int32_t v = 0; v <= 3; ++v) {
            out.emplace(entry.base_ring_id + v, desc_u16);
        }
    }
    return out;
}

std::vector<uint8_t> build_synthetic_fmg_v2(
    const std::vector<std::pair<int32_t, std::u16string>>& entries) {
    auto sorted = entries;
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
        return a.first < b.first;
    });

    struct Group {
        uint32_t offset_index = 0;
        int32_t first_id = 0;
        int32_t last_id = 0;
    };

    std::vector<Group> groups;
    std::vector<std::optional<std::u16string>> strings;
    for (const auto& [id, text] : sorted) {
        if (groups.empty() || id != groups.back().last_id + 1) {
            groups.push_back({static_cast<uint32_t>(strings.size()), id, id});
        } else {
            groups.back().last_id = id;
        }
        if (text.empty()) {
            strings.push_back(std::nullopt);
        } else {
            strings.push_back(text);
        }
    }

    const uint32_t group_count = static_cast<uint32_t>(groups.size());
    const uint32_t string_count = static_cast<uint32_t>(strings.size());
    const size_t offsets_rel = kFmgHeaderSize + static_cast<size_t>(group_count) * kFmgGroupStride;
    const size_t str_data_rel = offsets_rel + static_cast<size_t>(string_count) * kFmgOffsetStride;

    std::vector<uint8_t> out(str_data_rel, 0);
    out[0x01] = 0; // little-endian
    out[0x02] = 2; // FMG v2
    out[0x08] = 1;
    write_le<uint32_t>(out.data(), 0x0C, group_count);
    write_le<uint32_t>(out.data(), 0x10, string_count);
    write_le<uint32_t>(out.data(), 0x14, 0xFFu);
    write_le<uint64_t>(out.data(), 0x18, static_cast<uint64_t>(offsets_rel));

    for (uint32_t i = 0; i < group_count; ++i) {
        const size_t goff = kFmgHeaderSize + static_cast<size_t>(i) * kFmgGroupStride;
        write_le<uint32_t>(out.data(), goff + 0x00, groups[i].offset_index);
        write_le<int32_t>(out.data(), goff + 0x04, groups[i].first_id);
        write_le<int32_t>(out.data(), goff + 0x08, groups[i].last_id);
    }

    for (uint32_t i = 0; i < string_count; ++i) {
        if (!strings[i].has_value()) {
            continue; // offset stays 0 (absent string)
        }
        const uint64_t rel = static_cast<uint64_t>(out.size());
        const auto& s = *strings[i];
        out.resize(out.size() + (s.size() + 1u) * sizeof(char16_t), 0);
        std::memcpy(out.data() + rel, s.data(), s.size() * sizeof(char16_t));
        write_le<uint64_t>(out.data(), offsets_rel + static_cast<size_t>(i) * kFmgOffsetStride, rel);
    }

    write_le<uint32_t>(out.data(), 0x04, static_cast<uint32_t>(out.size()));
    return out;
}

} // namespace lc::core

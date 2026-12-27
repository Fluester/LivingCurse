#include "aob_scanner.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <windows.h>

namespace lc::hook {

namespace {

struct SectionRange {
    const uint8_t* start = nullptr;
    size_t size = 0;

    bool contains(uintptr_t addr) const noexcept {
        const auto base = reinterpret_cast<uintptr_t>(start);
        return start != nullptr && addr >= base && addr < (base + size);
    }
};

struct PatternByte {
    uint8_t value = 0;
    bool wildcard = false;
};

std::vector<PatternByte> parse_pattern(std::string_view pattern) {
    std::vector<PatternByte> out;
    size_t i = 0;
    while (i < pattern.size()) {
        while (i < pattern.size() && (pattern[i] == ' ' || pattern[i] == '\t')) {
            ++i;
        }
        if (i >= pattern.size()) {
            break;
        }
        size_t end = i;
        while (end < pattern.size() && pattern[end] != ' ' && pattern[end] != '\t') {
            ++end;
        }
        const std::string_view tok = pattern.substr(i, end - i);
        if (tok == "?" || tok == "??") {
            out.push_back({0, true});
        } else {
            char tmp[8]{};
            const size_t copy_len = tok.size() < 7 ? tok.size() : 7;
            std::memcpy(tmp, tok.data(), copy_len);
            const unsigned long val = std::strtoul(tmp, nullptr, 16);
            out.push_back({static_cast<uint8_t>(val & 0xFFu), false});
        }
        i = end;
    }
    return out;
}

namespace {

bool seh_match_pattern(const uint8_t* data, size_t offset, const PatternByte* pat, size_t pat_len) noexcept {
    __try {
        for (size_t j = 0; j < pat_len; ++j) {
            if (!pat[j].wildcard && data[offset + j] != pat[j].value) {
                return false;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool seh_read_i32(uintptr_t addr, int32_t& out) noexcept {
    __try {
        std::memcpy(&out, reinterpret_cast<const void*>(addr), sizeof(out));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool seh_copy_cstr(const char* src, char* dst, size_t cap, size_t& out_len) noexcept {
    out_len = 0;
    if (src == nullptr || dst == nullptr || cap == 0) {
        return false;
    }
    __try {
        const size_t n = strnlen(src, cap);
        if (n == 0 || n >= cap) {
            return false;
        }
        std::memcpy(dst, src, n);
        dst[n] = '\0';
        out_len = n;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool seh_read_module_size(uintptr_t module_base, uint32_t& out_size) noexcept {
    out_size = 0;
    if (module_base == 0) {
        return false;
    }
    __try {
        auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(module_base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
            return false;
        }
        auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(module_base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) {
            return false;
        }
        out_size = static_cast<uint32_t>(nt->OptionalHeader.SizeOfImage);
        return out_size > 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool seh_find_section(uintptr_t module_base, const char* target_name, SectionRange& out) noexcept {
    out = {};
    if (module_base == 0 || target_name == nullptr) {
        return false;
    }
    __try {
        auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(module_base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
            return false;
        }
        auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(module_base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) {
            return false;
        }
        const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
        for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
            char name[9]{};
            std::memcpy(name, sec[i].Name, 8);
            if (std::strcmp(name, target_name) == 0) {
                out = {
                    reinterpret_cast<const uint8_t*>(module_base + sec[i].VirtualAddress),
                    static_cast<size_t>(sec[i].Misc.VirtualSize)
                };
                return true;
            }
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

} // namespace

uintptr_t find_pattern_first(const SectionRange& sec, std::string_view pattern_str) {
    if (sec.start == nullptr || sec.size == 0) {
        return 0;
    }
    const auto pat = parse_pattern(pattern_str);
    if (pat.empty() || pat.size() > sec.size) {
        return 0;
    }

    const size_t limit = sec.size - pat.size();
    const uint8_t* data = sec.start;
    for (size_t i = 0; i <= limit; ++i) {
        if (seh_match_pattern(data, i, pat.data(), pat.size())) {
            return reinterpret_cast<uintptr_t>(data + i);
        }
    }
    return 0;
}

std::vector<uintptr_t> find_pattern_all(const SectionRange& sec, std::string_view pattern_str, size_t max_hits) {
    std::vector<uintptr_t> hits;
    if (sec.start == nullptr || sec.size == 0) {
        return hits;
    }
    const auto pat = parse_pattern(pattern_str);
    if (pat.empty() || pat.size() > sec.size) {
        return hits;
    }

    const size_t limit = sec.size - pat.size();
    const uint8_t* data = sec.start;
    for (size_t i = 0; i <= limit; ++i) {
        if (seh_match_pattern(data, i, pat.data(), pat.size())) {
            hits.push_back(reinterpret_cast<uintptr_t>(data + i));
            if (hits.size() >= max_hits) {
                break;
            }
        }
    }
    return hits;
}

uintptr_t resolve_rip_relative(uintptr_t instr_addr, int disp_offset = 3, int instr_len = 7) noexcept {
    if (instr_addr == 0) {
        return 0;
    }
    int32_t disp = 0;
    if (!seh_read_i32(instr_addr + disp_offset, disp)) {
        return 0;
    }
    return static_cast<uintptr_t>(static_cast<intptr_t>(instr_addr) + instr_len + disp);
}

SectionRange find_section(uintptr_t module_base, const char* target_name) {
    SectionRange out{};
    seh_find_section(module_base, target_name, out);
    return out;
}

std::unordered_map<std::string, uintptr_t> scan_fd4_singletons(
    const SectionRange& text,
    const SectionRange& rdata,
    const SectionRange& data) {
    std::unordered_map<std::string, uintptr_t> result;

    // Ground truth from refs/TGA-DS3/resources/include/tga/fd4_singleton.h
    constexpr std::string_view kFd4NullCheck =
        "48 8B ?? ?? ?? ?? ?? "
        "48 85 ?? "
        "75 26 "
        "4C 8D 0D ?? ?? ?? ?? "
        "4C 8D 05 ?? ?? ?? ?? "
        "BA B1 00 00 00 "
        "48 8D 0D ?? ?? ?? ?? "
        "E8";

    const auto hits = find_pattern_all(text, kFd4NullCheck, 0x4000);
    for (uintptr_t candidate : hits) {
        const uintptr_t static_addr = resolve_rip_relative(candidate, 3, 7);
        if (!data.contains(static_addr)) {
            continue;
        }
        const uintptr_t filepath_addr = resolve_rip_relative(candidate, 34, 38);
        if (!rdata.contains(filepath_addr)) {
            continue;
        }
        char filepath[256]{};
        size_t fp_len = 0;
        if (!seh_copy_cstr(reinterpret_cast<const char*>(filepath_addr), filepath, sizeof(filepath), fp_len) ||
            fp_len < 14) {
            continue;
        }
        if (std::strcmp(filepath + fp_len - 14, "FD4Singleton.h") != 0) {
            continue;
        }

        const uintptr_t name_addr = resolve_rip_relative(candidate, 15, 19);
        if (!rdata.contains(name_addr)) {
            continue;
        }
        char full_name[256]{};
        size_t name_len = 0;
        if (!seh_copy_cstr(reinterpret_cast<const char*>(name_addr), full_name, sizeof(full_name), name_len)) {
            continue;
        }

        const char* colon = std::strrchr(full_name, ':');
        const char* simple_name = colon ? (colon + 1) : full_name;
        result.emplace(simple_name, static_addr);
    }

    return result;
}

nlohmann::json entry_json(uintptr_t module_base, uintptr_t addr) {
    char addr_buf[32]{};
    char rva_buf[32]{};
    std::snprintf(addr_buf, sizeof(addr_buf), "0x%llX", static_cast<unsigned long long>(addr));
    const uintptr_t rva = (addr != 0 && addr >= module_base) ? (addr - module_base) : 0;
    std::snprintf(rva_buf, sizeof(rva_buf), "0x%llX", static_cast<unsigned long long>(rva));
    return {
        {"resolved", addr != 0},
        {"addr", addr_buf},
        {"rva", rva_buf}
    };
}

} // namespace

nlohmann::json ResolvedAddresses::to_json() const {
    char base_buf[32]{};
    std::snprintf(base_buf, sizeof(base_buf), "0x%llX", static_cast<unsigned long long>(module_base));

    return {
        {"module_base", base_buf},
        {"all_required_resolved", all_required_resolved()},
        {"symbols", {
            {"WorldChrMan", entry_json(module_base, world_chr_man)},
            {"WorldChrMan_FD4", entry_json(module_base, world_chr_man_fd4)},
            {"GameDataMan", entry_json(module_base, game_data_man)},
            {"GameMan", entry_json(module_base, game_man)},
            {"FieldArea", entry_json(module_base, field_area)},
            {"LockTgtMan", entry_json(module_base, lock_tgt_man)},
            {"MenuMan", entry_json(module_base, menu_man)},
            {"NewMenuSystem", entry_json(module_base, new_menu_system)},
            {"SprjRemo", entry_json(module_base, sprj_remo)},
            {"SprjFade", entry_json(module_base, sprj_fade)},
            {"SprjEventFlagMan", entry_json(module_base, sprj_event_flag_man)},
            {"SoloParamRepository", entry_json(module_base, solo_param_repo)},
            {"SprjLuaEventMan", entry_json(module_base, sprj_lua_event_man)},
            {"CSRegulationManager", entry_json(module_base, cs_regulation_man)},
            {"MsgRepository", entry_json(module_base, msg_repository)},
            {"ApplySpEffect", entry_json(module_base, apply_sp_effect)},
            {"AddSouls", entry_json(module_base, add_souls)},
            {"luaopen_base", entry_json(module_base, luaopen_base)},
            {"lua_close", entry_json(module_base, lua_close)},
            {"luaL_openlib", entry_json(module_base, luaL_openlib)},
            {"luaL_loadbuffer", entry_json(module_base, luaL_loadbuffer)},
            {"lua_pcall", entry_json(module_base, lua_pcall)},
            {"lua_gettop", entry_json(module_base, lua_gettop)},
            {"lua_settop", entry_json(module_base, lua_settop)},
            {"lua_pushnumber", entry_json(module_base, lua_pushnumber)},
            {"lua_pushboolean", entry_json(module_base, lua_pushboolean)},
            {"lua_tonumber", entry_json(module_base, lua_tonumber)},
            {"lua_tostring", entry_json(module_base, lua_tostring)}
        }}
    };
}

ResolvedAddresses scan_addresses() {
    ResolvedAddresses out{};
    HMODULE mod = GetModuleHandleW(nullptr);
    if (mod == nullptr) {
        // AddSouls function entry (verified RVA 0x5A5410 on 1.15.2.0)
    return out;
    }

    out.module_base = reinterpret_cast<uintptr_t>(mod);
    if (!seh_read_module_size(out.module_base, out.module_size)) {
        return out;
    }

    const SectionRange text = find_section(out.module_base, ".text");
    const SectionRange rdata = find_section(out.module_base, ".rdata");
    const SectionRange data = find_section(out.module_base, ".data");

    // 1. FD4Singleton reflection scan (1.15.0 / 1.15.2 resilient)
    const auto fd4 = scan_fd4_singletons(text, rdata, data);
    auto lookup_fd4 = [&fd4](const char* name) -> uintptr_t {
        const auto it = fd4.find(name);
        return (it != fd4.end()) ? it->second : 0;
    };

    out.world_chr_man_fd4 = lookup_fd4("WorldChrMan");
    out.sprj_remo = lookup_fd4("SprjRemo");
    out.sprj_fade = lookup_fd4("SprjFade");
    out.sprj_event_flag_man = lookup_fd4("SprjEventFlagMan");
    out.solo_param_repo = lookup_fd4("SoloParamRepository");
    out.sprj_lua_event_man = lookup_fd4("SprjLuaEventMan");
    out.cs_regulation_man = lookup_fd4("CSRegulationManager");
    if (out.cs_regulation_man == 0) {
        out.cs_regulation_man = resolve_rip_relative(find_pattern_first(
            text, "48 8B 0D ?? ?? ?? ?? 48 85 C9 74 0B 4C 8B C0 48 8B D7"));
    }

    // 2. Direct AOB patterns verified against DarkSoulsIII.exe 1.15.2.0
    out.world_chr_man = resolve_rip_relative(find_pattern_first(
        text, "48 8B 1D ?? ?? ?? ?? 48 8B F9 48 85 DB ?? ?? 8B 11 85 D2 ?? ?? 8D"));
    if (out.world_chr_man == 0) {
        out.world_chr_man = out.world_chr_man_fd4;
    }

    out.game_data_man = resolve_rip_relative(find_pattern_first(
        text, "48 8B 05 ?? ?? ?? ?? 48 85 C0 ?? ?? 48 8B 40 ?? C3"));

    out.game_man = resolve_rip_relative(find_pattern_first(
        text, "48 8B ?? ?? ?? ?? 04 89 48 28 C3"));

    out.field_area = resolve_rip_relative(find_pattern_first(
        text, "48 8B 0D ?? ?? ?? ?? 48 85 C9 74 26 44 8B"));

    out.lock_tgt_man = resolve_rip_relative(find_pattern_first(
        text, "48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 0F 84 ?? ?? ?? ?? C7"));

    out.menu_man = resolve_rip_relative(find_pattern_first(
        text, "48 8B 0D ?? ?? ?? ?? 33 C0 48 39 81 ?? ?? ?? ?? 0F 95 C0 C3"));

    out.new_menu_system = resolve_rip_relative(find_pattern_first(
        text, "48 8B 05 ?? ?? ?? ?? 48 85 C0 74 ?? 80 B8 ?? ?? ?? ?? ?? 0F 95 C0 C3"));

    // MsgRepository (verified 1 unique hit at RVA 0x8F836F -> static RVA 0x47972A0 on 1.15.2.0)
    const uintptr_t msg_repo_hit = find_pattern_first(
        text, "44 8B F8 44 0F B6 A7 ?? ?? ?? ?? 48 8B 1D ?? ?? ?? ?? 48 85 DB 75");
    if (msg_repo_hit != 0) {
        out.msg_repository = resolve_rip_relative(msg_repo_hit + 11, 3, 7);
    }

    // ApplySpEffect function entry
    out.apply_sp_effect = find_pattern_first(
        text,
        "48 8B C4 48 81 EC 88 00 00 00 F3 0F 10 05 ?? ?? ?? ?? C6 40 C0 00 C7 40 B8 00 00 00 00 C6 40 B0 00 C7 40 C8 00 00 80 3F");
    if (out.apply_sp_effect == 0) {
        const uintptr_t inner = find_pattern_first(text, "C6 40 B0 00 C7");
        if (inner > 0x1D) {
            out.apply_sp_effect = inner - 0x1D;
        }
    }

    // AddSouls function entry (verified RVA 0x5A5410 on 1.15.2.0)
    out.add_souls = find_pattern_first(
        text,
        "48 89 5C 24 ?? 48 89 74 24 ?? 57 48 83 EC ?? 8B DA 48 8B F9 E8 ?? ?? ?? ?? 8D 14 18");

    // Lua 5.0.2 C-API (11 unique AOBs verified on DarkSoulsIII.exe 1.15.2.0)
    out.luaopen_base = find_pattern_first(
        text, "40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 4C 8D 05 ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? 45 33 C9");
    out.lua_close = find_pattern_first(
        text, "48 89 5C 24 08 57 48 83 EC 20 48 8B 59 20 48 8B 5B 68 48 8B CB 48 8B 53 38 E8 ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 33 FF");
    out.luaL_openlib = find_pattern_first(
        text, "48 89 5C 24 18 48 89 6C 24 20 57 41 56 41 57 48 83 EC 20 41 83 CF FF 41 8B E9 4D 8B");
    out.luaL_loadbuffer = find_pattern_first(
        text, "48 83 EC 38 48 89 54 24 20 4C 89 44 24 28 4C 8D 44 24 20 48 8D 15 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 83 C4 38 C3");
    out.lua_pcall = find_pattern_first(
        text, "40 53 48 83 EC 40 45 8B D8 8B DA 4C 8B D1 45 85 C9 75 04 33 C0 EB 0C 41 8B D1 E8");
    out.lua_gettop = find_pattern_first(
        text, "48 8B 41 10 48 2B 41 18 48 C1 F8 04 C3");
    out.lua_settop = find_pattern_first(
        text, "85 D2 78 41 4C 63 C2 48 8B 51 18 49 C1 E0 04 49 03 D0 48 39 51 10 73 21 45 33 C9");
    out.lua_pushnumber = find_pattern_first(
        text, "48 8B 41 10 F2 0F 11 48 08 C7 00 03 00 00 00 48 83 41 10 10 C3");
    out.lua_pushboolean = find_pattern_first(
        text, "4C 8B 41 10 33 C0 85 D2 0F 95 C0 41 C7 00 01 00 00 00 41 89 40 08 48 83 41 10 10 C3");
    out.lua_tonumber = find_pattern_first(
        text, "48 83 EC 38 E8 ?? ?? ?? ?? 48 85 C0 74 21 83 38 03 74 12 48 8D 54 24 20 48 8B C8 E8 ?? ?? ?? ?? 48 85 C0 74 0A F2 0F 10 40 08");
    out.lua_tostring = find_pattern_first(
        text, "48 89 5C 24 08 57 48 83 EC 20 48 8B F9 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 75 0B 48 8B 5C 24 30 48 83 C4 20 5F C3 83 38 04");

    return out;
}

} // namespace lc::hook

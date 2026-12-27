#pragma once

#include <cstdint>
#include <string>

#include <nlohmann/json.hpp>

namespace lc::hook {

struct ResolvedAddresses {
    uintptr_t module_base = 0;
    uint32_t module_size = 0;

    uintptr_t world_chr_man = 0;
    uintptr_t world_chr_man_fd4 = 0;
    uintptr_t game_data_man = 0;
    uintptr_t game_man = 0;
    uintptr_t field_area = 0;
    uintptr_t lock_tgt_man = 0;
    uintptr_t menu_man = 0;
    uintptr_t new_menu_system = 0;
    uintptr_t sprj_remo = 0;
    uintptr_t sprj_fade = 0;
    uintptr_t sprj_event_flag_man = 0;
    uintptr_t solo_param_repo = 0;
    uintptr_t sprj_lua_event_man = 0;
    uintptr_t cs_regulation_man = 0;
    uintptr_t msg_repository = 0;
    uintptr_t apply_sp_effect = 0;
    uintptr_t add_souls = 0;

    // Lua 5.0.2 C-API (verified unique AOBs on DarkSoulsIII.exe 1.15.2.0)
    uintptr_t luaopen_base = 0;
    uintptr_t lua_close = 0;
    uintptr_t luaL_openlib = 0;
    uintptr_t luaL_loadbuffer = 0;
    uintptr_t lua_pcall = 0;
    uintptr_t lua_gettop = 0;
    uintptr_t lua_settop = 0;
    uintptr_t lua_pushnumber = 0;
    uintptr_t lua_pushboolean = 0;
    uintptr_t lua_tonumber = 0;
    uintptr_t lua_tostring = 0;

    bool lua_api_resolved() const noexcept {
        return luaopen_base != 0 &&
               lua_close != 0 &&
               luaL_openlib != 0 &&
               luaL_loadbuffer != 0 &&
               lua_pcall != 0 &&
               lua_gettop != 0 &&
               lua_settop != 0 &&
               lua_pushnumber != 0 &&
               lua_pushboolean != 0 &&
               lua_tonumber != 0 &&
               lua_tostring != 0;
    }

    bool all_required_resolved() const noexcept {
        return world_chr_man != 0 &&
               game_data_man != 0 &&
               game_man != 0 &&
               field_area != 0 &&
               lock_tgt_man != 0 &&
               apply_sp_effect != 0 &&
               add_souls != 0 &&
               lua_api_resolved();
    }

    nlohmann::json to_json() const;
};

ResolvedAddresses scan_addresses();

} // namespace lc::hook

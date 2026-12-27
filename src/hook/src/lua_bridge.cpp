#include "lua_bridge.hpp"
#include "logger.hpp"

#include "lc/core/lua_bridge_logic.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_set>

#include <windows.h>
#include <MinHook.h>

namespace lc::hook {

namespace {

using LuaCFunction = int(__cdecl*)(void* L);
struct LuaLReg {
    const char* name;
    LuaCFunction func;
};

using LuaOpenBaseFn = int(__fastcall*)(void* L);
using LuaCloseFn = void(__fastcall*)(void* L);
using LuaLOpenLibFn = void(__fastcall*)(void* L, const char* libname, const LuaLReg* l, int nup);
using LuaLLoadBufferFn = int(__fastcall*)(void* L, const char* buff, size_t size, const char* name);
using LuaPCallFn = int(__fastcall*)(void* L, int nargs, int nresults, int errfunc);
using LuaGetTopFn = int(__fastcall*)(void* L);
using LuaSetTopFn = void(__fastcall*)(void* L, int idx);
using LuaPushNumberFn = void(__fastcall*)(void* L, double n);
using LuaPushBooleanFn = void(__fastcall*)(void* L, int b);
using LuaToNumberFn = double(__fastcall*)(void* L, int idx);
using LuaToStringFn = const char*(__fastcall*)(void* L, int idx);

LuaOpenBaseFn g_orig_luaopen_base = nullptr;
LuaCloseFn g_orig_lua_close = nullptr;
LuaPCallFn g_orig_lua_pcall = nullptr;
LuaLOpenLibFn g_fn_openlib = nullptr;
LuaLLoadBufferFn g_fn_loadbuffer = nullptr;
LuaGetTopFn g_fn_gettop = nullptr;
LuaSetTopFn g_fn_settop = nullptr;
LuaPushNumberFn g_fn_pushnumber = nullptr;
LuaPushBooleanFn g_fn_pushboolean = nullptr;
LuaToNumberFn g_fn_tonumber = nullptr;
LuaToStringFn g_fn_tostring = nullptr;

std::mutex g_ctx_mutex;
lc::core::CombatProfile g_global_profile{};
lc::core::CombatProfile g_boss_profile{};
int32_t g_active_boss_id = 0;
double g_heat_norm = 0.0;
bool g_estus_punish = false;
bool g_safe_zone = true;
bool g_module_enabled = true;

std::mutex g_state_mutex;
std::unordered_set<void*> g_registered_states;
std::unordered_set<void*> g_wrapped_states;

std::atomic<bool> g_installed{false};
std::atomic<bool> g_probe_requested{false};
std::atomic<bool> g_wrapper_attached{false};
std::atomic<uint64_t> g_bias_calls{0};
std::atomic<uint64_t> g_weight_adjusts{0};
std::atomic<float> g_last_mult{1.0f};
std::atomic<uint64_t> g_last_bias_log_ms{0};
std::atomic<uint64_t> g_last_adjust_log_ms{0};
std::atomic<uint64_t> g_pcall_counter{0};

thread_local bool g_in_lua_bridge = false;

// Strictly Lua 5.0.2 syntax: NO '#' length operator, NO '...' varargs!
constexpr const char* kLuaWrapperScript = R"LC(
if LivingCurse and not _LC_WRAPPER_INIT then
    _LC_WRAPPER_INIT = true
    _LC_ApplyWeights = function(actPerArr, eid)
        if not LivingCurse then return 1.0 end
        local rk = LivingCurse.GetBias(eid, "ranged_kite") or 0
        local bf = LivingCurse.GetBias(eid, "backstab_fish") or 0
        local rb = LivingCurse.GetBias(eid, "roll_dir_back") or 0
        local ps = LivingCurse.GetBias(eid, "parry_spam") or 0
        local heat = LivingCurse.GetHeat() or 0
        local ep = LivingCurse.IsEstusPunish()

        local m1 = 1.0
        local m2 = 1.0
        local m3 = 1.0
        local m4 = 1.0
        if rk >= 0.35 then
            local t = (rk - 0.35) / 0.45
            if t > 1.0 then t = 1.0 end
            m1 = 1.6 + 0.6 * t
        end
        if heat >= 0.5 then
            m1 = m1 + 0.15 * heat
        end
        if ep and m1 < 2.5 then
            m1 = 2.5
        end
        if bf >= 0.35 then
            local t = (bf - 0.35) / 0.45
            if t > 1.0 then t = 1.0 end
            m2 = 1.8 + 0.6 * t
        end
        if rb >= 0.45 then
            m3 = 1.7
        end
        if ps >= 0.35 then
            m4 = 1.8
        end

        local maxm = m1
        if m2 > maxm then maxm = m2 end
        if m3 > maxm then maxm = m3 end
        if m4 > maxm then maxm = m4 end

        local modified = false
        if type(actPerArr) == "table" and maxm > 1.01 then
            if type(actPerArr[1]) == "number" and actPerArr[1] > 0 then
                local nv = math.floor(actPerArr[1] * m1 + 0.5)
                if nv ~= actPerArr[1] then actPerArr[1] = nv; modified = true end
            end
            if type(actPerArr[2]) == "number" and actPerArr[2] > 0 then
                local nv = math.floor(actPerArr[2] * m2 + 0.5)
                if nv ~= actPerArr[2] then actPerArr[2] = nv; modified = true end
            end
            if type(actPerArr[3]) == "number" and actPerArr[3] > 0 then
                local nv = math.floor(actPerArr[3] * m3 + 0.5)
                if nv ~= actPerArr[3] then actPerArr[3] = nv; modified = true end
            end
            if type(actPerArr[4]) == "number" and actPerArr[4] > 0 then
                local nv = math.floor(actPerArr[4] * m4 + 0.5)
                if nv ~= actPerArr[4] then actPerArr[4] = nv; modified = true end
            end
        end
        return maxm, modified
    end

    _LC_RunProbe = function(eid)
        if not LivingCurse then return end
        local sample = {20, 15, 10, 25}
        local mult, modified = _LC_ApplyWeights(sample, eid or 0)
        local rk = LivingCurse.GetBias(eid or 0, "ranged_kite") or 0
        local ps = LivingCurse.GetBias(eid or 0, "parry_spam") or 0
        local ht = LivingCurse.GetHeat() or 0
        local globals = ""
        local checks = {"Common_Battle_Activate", "SelectGoal", "Goal", "REGISTER_GOAL", "RegisterTableGoal"}
        local i = 1
        while checks[i] do
            local nm = checks[i]
            if _G and _G[nm] ~= nil then
                if globals ~= "" then globals = globals .. "," end
                globals = globals .. nm
            end
            i = i + 1
        end
        if globals == "" then globals = "none" end
        local detail = "w=[" .. tostring(sample[1]) .. "," .. tostring(sample[2]) .. "," .. tostring(sample[3]) .. "," .. tostring(sample[4]) .. "] rk=" .. tostring(rk) .. " ps=" .. tostring(ps) .. " heat=" .. tostring(ht) .. " globals=" .. globals
        LivingCurse.LogProbe(detail)
        if modified then
            LivingCurse.LogWeightAdjust("_LC_RunProbe", eid or 0, mult, detail)
        end
    end
end

if type(Common_Battle_Activate) == "function" and not _LC_WRAPPED_CBA then
    _LC_WRAPPED_CBA = true
    local _orig_cba = Common_Battle_Activate
    Common_Battle_Activate = function(ai, goal, actPerArr, actFuncArr, atkAfterFunc, defFuncParamTbl)
        local eid = 0
        if ai and type(ai.GetNpcThinkParamID) == "function" then
            local ok, v = pcall(ai.GetNpcThinkParamID, ai)
            if ok and type(v) == "number" then eid = v end
        end
        local mult, modified = _LC_ApplyWeights(actPerArr, eid)
        if modified then
            LivingCurse.LogWeightAdjust("Common_Battle_Activate", eid, mult, "live_selector")
        end
        return _orig_cba(ai, goal, actPerArr, actFuncArr, atkAfterFunc, defFuncParamTbl)
    end
    LivingCurse.LogProbe("wrapped:Common_Battle_Activate")
end

if type(SelectGoal) == "function" and not _LC_WRAPPED_SG then
    _LC_WRAPPED_SG = true
    local _orig_sg = SelectGoal
    SelectGoal = function(ai, goal, actPerArr, actFuncArr, atkAfterFunc, defFuncParamTbl)
        local eid = 0
        local mult, modified = _LC_ApplyWeights(actPerArr, eid)
        if modified then
            LivingCurse.LogWeightAdjust("SelectGoal", eid, mult, "live_selector")
        end
        return _orig_sg(ai, goal, actPerArr, actFuncArr, atkAfterFunc, defFuncParamTbl)
    end
    LivingCurse.LogProbe("wrapped:SelectGoal")
end
)LC";

int __cdecl lc_lua_get_bias(void* L) {
    const int32_t entity_id = static_cast<int32_t>(g_fn_tonumber(L, 1));
    const char* metric_c = g_fn_tostring(L, 2);
    const std::string metric = metric_c ? std::string(metric_c) : std::string{};

    lc::core::CombatProfile profile{};
    bool safe = true;
    bool enabled = false;
    {
        std::lock_guard<std::mutex> lock(g_ctx_mutex);
        safe = g_safe_zone;
        enabled = g_module_enabled;
        if (entity_id > 0 && g_active_boss_id > 0 && (entity_id / 100 == g_active_boss_id || entity_id == g_active_boss_id)) {
            profile = g_boss_profile;
        } else {
            profile = g_global_profile;
        }
    }

    const double val = lc::core::query_lua_bias(profile, metric, safe, enabled);
    const uint64_t calls = ++g_bias_calls;

    const uint64_t now_ms = GetTickCount64();
    uint64_t prev = g_last_bias_log_ms.load();
    if (calls <= 4 || (now_ms - prev) >= 1500ULL) {
        if (g_last_bias_log_ms.compare_exchange_weak(prev, now_ms) || calls <= 4) {
            JsonlLogger::instance().log("INFO", "Lua", "get_bias", {
                {"entity_id", entity_id},
                {"metric", metric},
                {"value", val},
                {"safe_zone", safe},
                {"calls_total", calls}
            });
        }
    }

    g_fn_pushnumber(L, val);
    return 1;
}

int __cdecl lc_lua_get_heat(void* L) {
    double val = 0.0;
    {
        std::lock_guard<std::mutex> lock(g_ctx_mutex);
        val = (g_safe_zone || !g_module_enabled) ? 0.0 : g_heat_norm;
    }
    g_fn_pushnumber(L, val);
    return 1;
}

int __cdecl lc_lua_is_estus_punish(void* L) {
    int active = 0;
    {
        std::lock_guard<std::mutex> lock(g_ctx_mutex);
        active = (!g_safe_zone && g_module_enabled && g_estus_punish) ? 1 : 0;
    }
    g_fn_pushboolean(L, active);
    return 1;
}

int __cdecl lc_lua_log_weight_adjust(void* L) {
    const char* fn_c = g_fn_tostring(L, 1);
    const int32_t entity_id = static_cast<int32_t>(g_fn_tonumber(L, 2));
    const double mult = g_fn_tonumber(L, 3);
    const char* detail_c = g_fn_tostring(L, 4);

    const uint64_t count = ++g_weight_adjusts;
    g_last_mult.store(static_cast<float>(mult));

    const uint64_t now_ms = GetTickCount64();
    uint64_t prev = g_last_adjust_log_ms.load();
    if (count <= 4 || (now_ms - prev) >= 1000ULL) {
        if (g_last_adjust_log_ms.compare_exchange_weak(prev, now_ms) || count <= 4) {
            JsonlLogger::instance().log("INFO", "Lua", "weight_adjusted", {
                {"fn", fn_c ? fn_c : "unknown"},
                {"entity_id", entity_id},
                {"mult", mult},
                {"detail", detail_c ? detail_c : ""},
                {"adjusts_total", count}
            });
        }
    }
    return 0;
}

int __cdecl lc_lua_log_probe(void* L) {
    const char* summary_c = g_fn_tostring(L, 1);
    const std::string summary = summary_c ? std::string(summary_c) : std::string{};
    if (summary.rfind("wrapped:", 0) == 0) {
        g_wrapper_attached.store(true);
    }
    JsonlLogger::instance().log("INFO", "Lua", "lua_probe", {{"summary", summary}});
    return 0;
}

const LuaLReg kLivingCurseRegs[] = {
    {"GetBias", &lc_lua_get_bias},
    {"GetHeat", &lc_lua_get_heat},
    {"IsEstusPunish", &lc_lua_is_estus_punish},
    {"LogWeightAdjust", &lc_lua_log_weight_adjust},
    {"LogProbe", &lc_lua_log_probe},
    {nullptr, nullptr}
};

void run_lua_chunk_safe(void* L, const char* code, size_t len, const char* chunk_name) {
    if (L == nullptr || g_fn_loadbuffer == nullptr || g_orig_lua_pcall == nullptr) {
        return;
    }
    const int saved_top = g_fn_gettop(L);
    const int load_rc = g_fn_loadbuffer(L, code, len, chunk_name);
    if (load_rc == 0) {
        const int call_rc = g_orig_lua_pcall(L, 0, 0, 0);
        if (call_rc != 0) {
            const char* err = g_fn_tostring(L, -1);
            JsonlLogger::instance().log("WARN", "Lua", "chunk_exec_error", {
                {"chunk", chunk_name},
                {"rc", call_rc},
                {"error", err ? err : "unknown"}
            });
        }
    } else {
        const char* err = g_fn_tostring(L, -1);
        JsonlLogger::instance().log("WARN", "Lua", "chunk_load_error", {
            {"chunk", chunk_name},
            {"rc", load_rc},
            {"error", err ? err : "unknown"}
        });
    }
    g_fn_settop(L, saved_top);
}

void ensure_state_registered(void* L, const char* source) {
    if (L == nullptr || g_fn_openlib == nullptr || g_in_lua_bridge) {
        return;
    }
    bool need_reg = false;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        need_reg = (g_registered_states.insert(L).second);
    }
    if (!need_reg) {
        return;
    }

    g_in_lua_bridge = true;
    const int saved_top = g_fn_gettop(L);
    g_fn_openlib(L, "LivingCurse", kLivingCurseRegs, 0);
    g_fn_settop(L, saved_top);
    run_lua_chunk_safe(L, kLuaWrapperScript, std::strlen(kLuaWrapperScript), "LivingCurseWrapper");
    g_in_lua_bridge = false;

    size_t total = 0;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        total = g_registered_states.size();
    }
    JsonlLogger::instance().log("INFO", "Lua", "state_registered", {
        {"source", source},
        {"states_hooked", total}
    });
}

int __fastcall hook_luaopen_base(void* L) {
    const int ret = g_orig_luaopen_base(L);
    if (!g_in_lua_bridge && L != nullptr) {
        ensure_state_registered(L, "luaopen_base");
    }
    return ret;
}

void __fastcall hook_lua_close(void* L) {
    if (L != nullptr) {
        bool removed = false;
        size_t remaining = 0;
        {
            std::lock_guard<std::mutex> lock(g_state_mutex);
            removed = (g_registered_states.erase(L) > 0);
            g_wrapped_states.erase(L);
            remaining = g_registered_states.size();
        }
        if (removed) {
            JsonlLogger::instance().log("INFO", "Lua", "state_closed", {
                {"states_remaining", remaining}
            });
        }
    }
    if (g_orig_lua_close != nullptr) {
        g_orig_lua_close(L);
    }
}

int __fastcall hook_lua_pcall(void* L, int nargs, int nresults, int errfunc) {
    if (g_in_lua_bridge || L == nullptr) {
        return g_orig_lua_pcall(L, nargs, nresults, errfunc);
    }

    ensure_state_registered(L, "lua_pcall");
    const int ret = g_orig_lua_pcall(L, nargs, nresults, errfunc);

    if (ret == 0) {
        const uint64_t n = ++g_pcall_counter;
        const bool do_probe = g_probe_requested.exchange(false);
        if (do_probe || (n % 32ULL) == 0) {
            g_in_lua_bridge = true;
            if ((n % 32ULL) == 0 && !g_wrapper_attached.load()) {
                run_lua_chunk_safe(L, kLuaWrapperScript, std::strlen(kLuaWrapperScript), "LivingCurseWrapperRetry");
            }
            if (do_probe) {
                int32_t boss_id = 0;
                {
                    std::lock_guard<std::mutex> lock(g_ctx_mutex);
                    boss_id = g_active_boss_id * 100;
                }
                char probe_buf[128]{};
                std::snprintf(probe_buf, sizeof(probe_buf),
                    "if _LC_RunProbe then _LC_RunProbe(%d) end", boss_id);
                run_lua_chunk_safe(L, probe_buf, std::strlen(probe_buf), "LivingCurseProbe");
            }
            g_in_lua_bridge = false;
        }
    }

    return ret;
}

} // namespace

LuaBridge& LuaBridge::instance() noexcept {
    static LuaBridge s;
    return s;
}

bool LuaBridge::install(const ResolvedAddresses& addrs) {
    if (g_installed.load()) {
        return true;
    }
    if (!addrs.lua_api_resolved()) {
        JsonlLogger::instance().log("WARN", "Lua", "bridge_skipped_missing_aobs");
        return false;
    }

    g_fn_openlib = reinterpret_cast<LuaLOpenLibFn>(addrs.luaL_openlib);
    g_fn_loadbuffer = reinterpret_cast<LuaLLoadBufferFn>(addrs.luaL_loadbuffer);
    g_fn_gettop = reinterpret_cast<LuaGetTopFn>(addrs.lua_gettop);
    g_fn_settop = reinterpret_cast<LuaSetTopFn>(addrs.lua_settop);
    g_fn_pushnumber = reinterpret_cast<LuaPushNumberFn>(addrs.lua_pushnumber);
    g_fn_pushboolean = reinterpret_cast<LuaPushBooleanFn>(addrs.lua_pushboolean);
    g_fn_tonumber = reinterpret_cast<LuaToNumberFn>(addrs.lua_tonumber);
    g_fn_tostring = reinterpret_cast<LuaToStringFn>(addrs.lua_tostring);

    const MH_STATUS mh_st = MH_Initialize();
    if (mh_st != MH_OK && mh_st != MH_ERROR_ALREADY_INITIALIZED) {
        JsonlLogger::instance().log("ERROR", "Lua", "minhook_init_failed");
        return false;
    }

    auto* target_open = reinterpret_cast<void*>(addrs.luaopen_base);
    auto* target_close = reinterpret_cast<void*>(addrs.lua_close);
    auto* target_pcall = reinterpret_cast<void*>(addrs.lua_pcall);

    if (MH_CreateHook(target_open, &hook_luaopen_base, reinterpret_cast<void**>(&g_orig_luaopen_base)) != MH_OK ||
        MH_CreateHook(target_close, &hook_lua_close, reinterpret_cast<void**>(&g_orig_lua_close)) != MH_OK ||
        MH_CreateHook(target_pcall, &hook_lua_pcall, reinterpret_cast<void**>(&g_orig_lua_pcall)) != MH_OK) {
        JsonlLogger::instance().log("ERROR", "Lua", "create_hook_failed");
        return false;
    }

    if (MH_EnableHook(target_open) != MH_OK ||
        MH_EnableHook(target_close) != MH_OK ||
        MH_EnableHook(target_pcall) != MH_OK) {
        JsonlLogger::instance().log("ERROR", "Lua", "enable_hook_failed");
        return false;
    }

    g_installed.store(true);
    JsonlLogger::instance().log("INFO", "Lua", "bridge_installed", {
        {"luaopen_base", addrs.luaopen_base},
        {"lua_close", addrs.lua_close},
        {"lua_pcall", addrs.lua_pcall}
    });
    return true;
}

void LuaBridge::update_context(
    const lc::core::CombatProfile& global_profile,
    const lc::core::CombatProfile& boss_profile,
    int32_t active_boss_id,
    double heat_norm,
    bool estus_punish_active,
    bool safe_zone,
    bool module_enabled) {
    std::lock_guard<std::mutex> lock(g_ctx_mutex);
    g_global_profile = global_profile;
    g_boss_profile = boss_profile;
    g_active_boss_id = active_boss_id;
    g_heat_norm = std::clamp(heat_norm, 0.0, 1.0);
    g_estus_punish = estus_punish_active;
    g_safe_zone = safe_zone;
    g_module_enabled = module_enabled;
}

void LuaBridge::request_probe() {
    g_probe_requested.store(true);
}

LuaBridgeTelemetry LuaBridge::get_telemetry() const {
    LuaBridgeTelemetry out{};
    out.installed = g_installed.load();
    {
        std::lock_guard<std::mutex> lock(g_ctx_mutex);
        out.module_enabled = g_module_enabled;
    }
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        out.states_hooked = g_registered_states.size();
    }
    out.bias_calls = g_bias_calls.load();
    out.weight_adjusts = g_weight_adjusts.load();
    out.wrapper_attached = g_wrapper_attached.load();
    out.last_mult = g_last_mult.load();
    return out;
}

} // namespace lc::hook

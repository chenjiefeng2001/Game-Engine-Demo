/**
 * @file ScriptAPI.cpp
 * @brief 脚本 → 引擎 稳定 API 边界实现（API Contract v2 · 分域）
 *
 * v2 分域布局（ownership 在无债期建立，防止 Engine God Object）：
 *   Engine.api_version      = 2.1
 *   Engine.log.{info,warn,error}(msg)
 *   Engine.time.now()       -> seconds (reset origin via ResetClockOrigin)
 *   Engine.random(lo,hi)    -> number (per-VM deterministic SplitMix64)
 *
 *   （input/entity/transform 三域由 GameplayAPI::RegisterDomains 注册，
 *     见 GameplayAPI.cpp —— 本文件保持基础域）
 *
 * 边界规则：
 *   - 每个注册函数体内部完成 C++ ↔ Lua 栈的全部转换
 *   - 函数不得抛出 C++ 异常穿越 Lua 边界（统一走 lua_error 语义）
 *   - 新增接口 = 对应域表加一行 + 静态函数；破坏性变更须递增 api_version
 */

#include "Engine/Scripting/ScriptAPI.h"
#include "Engine/Scripting/LuaEngine.h"
#include "Engine/Core/Log.h"

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <string>

namespace Engine {
namespace Scripting {
namespace ScriptAPI {

namespace {

    Logger s_Log("ScriptAPI");

    std::string s_HudMsg;
    bool s_HudDirty = false;
    std::mutex s_HudMutex;
    thread_local std::string t_HudSnapshot;

    int64_t SteadyNowNs() {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }
    std::atomic<int64_t> s_ClockOriginNs{SteadyNowNs()};

    int L_LogInfo(lua_State* L) {
        if (lua_gettop(L) < 1 || !lua_isstring(L, 1)) return 0;
        s_Log.Info("[script] {}", lua_tostring(L, 1));
        return 0;
    }

    int L_LogWarn(lua_State* L) {
        if (lua_gettop(L) < 1 || !lua_isstring(L, 1)) return 0;
        s_Log.Warn("[script] {}", lua_tostring(L, 1));
        return 0;
    }

    int L_LogError(lua_State* L) {
        if (lua_gettop(L) < 1 || !lua_isstring(L, 1)) return 0;
        s_Log.Error("[script] {}", lua_tostring(L, 1));
        return 0;
    }

    int L_TimeNow(lua_State* L) {
        lua_pushnumber(L, TimeNowSeconds());
        return 1;
    }

    int L_Random(lua_State* L) {
        auto* engine =
            static_cast<LuaEngine*>(lua_touserdata(L, lua_upvalueindex(1)));
        if (!engine) return luaL_error(L, "Engine.random is unavailable");
        const int top = lua_gettop(L);
        double lo = 0.0;
        double hi = 1.0;
        if (top >= 2) {
            lo = luaL_checknumber(L, 1);
            hi = luaL_checknumber(L, 2);
        } else if (top == 1) {
            hi = luaL_checknumber(L, 1);
        }
        if (!std::isfinite(lo) || !std::isfinite(hi)) {
            return luaL_error(L, "random bounds must be finite");
        }
        const double low = lo <= hi ? lo : hi;
        const double high = lo <= hi ? hi : lo;
        if (!std::isfinite(high - low)) {
            return luaL_error(L, "random bounds are too large");
        }
        const double unit = engine->NextRandomDouble();
        lua_pushnumber(L, low + (high - low) * unit);
        return 1;
    }

    int L_UiText(lua_State* L) {
        if (lua_gettop(L) >= 1 && lua_isstring(L, 1)) {
            const std::string message = lua_tostring(L, 1);
            SetHudText(message);
            s_Log.Info("[ui] {}", message);
        }
        return 0;
    }

} // namespace

void ResetClockOrigin() { s_ClockOriginNs.store(SteadyNowNs()); }

double TimeNowSeconds() {
    const int64_t origin = s_ClockOriginNs.load();
    return static_cast<double>(SteadyNowNs() - origin) / 1e9;
}

int64_t TimeNowMicros() {
    const int64_t origin = s_ClockOriginNs.load();
    return (SteadyNowNs() - origin) / 1000;
}

double GetApiVersion() { return 2.1; }

void SetHudText(const std::string& msg) {
    std::lock_guard<std::mutex> lock(s_HudMutex);
    s_HudMsg = msg;
    s_HudDirty = true;
}
const char* GetHudText() {
    std::lock_guard<std::mutex> lock(s_HudMutex);
    if (!s_HudDirty) return nullptr;
    t_HudSnapshot = s_HudMsg;
    return t_HudSnapshot.c_str();
}
void ClearHudText() {
    std::lock_guard<std::mutex> lock(s_HudMutex);
    s_HudDirty = false;
}
bool HasHudText() {
    std::lock_guard<std::mutex> lock(s_HudMutex);
    return s_HudDirty;
}
void Reset() {
    std::lock_guard<std::mutex> lock(s_HudMutex);
    s_HudMsg.clear();
    s_HudDirty = false;
}

void RegisterAll(LuaEngine& engine) {
    lua_State* L = engine.GetState();
    if (!L) return;

    // Engine 根表（幂等重建）
    lua_newtable(L);

    // ── Engine.log 子域 ──
    lua_newtable(L);
    lua_pushlightuserdata(L, &engine);
    lua_pushcclosure(L, L_LogInfo, 1);
    lua_setfield(L, -2, "info");
    lua_pushcclosure(L, L_LogWarn, 0);
    lua_setfield(L, -2, "warn");
    lua_pushcclosure(L, L_LogError, 0);
    lua_setfield(L, -2, "error");
    lua_setfield(L, -2, "log");

    // ── Engine.time 子域 ──
    lua_newtable(L);
    lua_pushcclosure(L, L_TimeNow, 0);
    lua_setfield(L, -2, "now");
    lua_setfield(L, -2, "time");

    // ── 基础函数（upvalue 绑定 per-VM 确定性 RNG）──
    lua_pushlightuserdata(L, &engine);
    lua_pushcclosure(L, L_Random, 1);
    lua_setfield(L, -2, "random");

    // ── Engine.ui 子域 ──
    lua_newtable(L);
    lua_pushcclosure(L, L_UiText, 0);
    lua_setfield(L, -2, "text");
    lua_setfield(L, -2, "ui");

    lua_pushnumber(L, GetApiVersion());   // API Contract v2.1：M005 ui.text + M001 entity.find
    lua_setfield(L, -2, "api_version");

    lua_setglobal(L, "Engine");
}

}} // namespace ScriptAPI
} // namespace Engine

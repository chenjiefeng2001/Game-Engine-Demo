#include "Engine/Scripting/LuaCoroutineScheduler.h"
#include "Engine/Scripting/LuaEngine.h"
#include "Engine/Core/Log.h"

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include <algorithm>
#include <cmath>
#include <string>

namespace Engine { namespace Scripting {

namespace {
    Logger s_Log("LuaCoroutines");
    constexpr double kWaitEpsilonSeconds = 1e-9;

    LuaCoroutineScheduler* SchedulerFromUpvalue(lua_State* L) {
        return static_cast<LuaCoroutineScheduler*>(
            lua_touserdata(L, lua_upvalueindex(1)));
    }

    int YieldContinuation(lua_State*, int, lua_KContext) { return 0; }

    std::string ErrorObjectToString(lua_State* L, int index) {
        const int type = lua_type(L, index);
        if (type == LUA_TSTRING || type == LUA_TNUMBER) {
            size_t length = 0;
            const char* text = lua_tolstring(L, index, &length);
            if (text) return std::string(text, length);
        }
        return std::string("(error object is ") + lua_typename(L, type) + ")";
    }
}

int LuaCoroutineScheduler::LuaStart(lua_State* L) {
    auto* self = SchedulerFromUpvalue(L);
    if (!self) {
        lua_pushnil(L);
        lua_pushliteral(L, "coroutine scheduler unavailable");
        return 2;
    }
    return self->StartFromLua(L);
}

int LuaCoroutineScheduler::LuaCancel(lua_State* L) {
    auto* self = SchedulerFromUpvalue(L);
    return self ? self->CancelFromLua(L) : 0;
}

int LuaCoroutineScheduler::LuaCount(lua_State* L) {
    auto* self = SchedulerFromUpvalue(L);
    return self ? self->CountFromLua(L) : 0;
}

int LuaCoroutineScheduler::LuaYield(lua_State* L) {
    auto* self = SchedulerFromUpvalue(L);
    return self ? self->YieldFromLua(L) : 0;
}

int LuaCoroutineScheduler::LuaWait(lua_State* L) {
    auto* self = SchedulerFromUpvalue(L);
    return self ? self->WaitFromLua(L)
                : luaL_error(L, "coroutine scheduler unavailable");
}

int LuaCoroutineScheduler::LuaWaitFixed(lua_State* L) {
    auto* self = SchedulerFromUpvalue(L);
    return self ? self->WaitFixedFromLua(L)
                : luaL_error(L, "coroutine scheduler unavailable");
}

int LuaCoroutineScheduler::LuaOn(lua_State* L) {
    auto* self = SchedulerFromUpvalue(L);
    return self ? self->OnFromLua(L)
                : luaL_error(L, "coroutine scheduler unavailable");
}

int LuaCoroutineScheduler::LuaOff(lua_State* L) {
    auto* self = SchedulerFromUpvalue(L);
    return self ? self->OffFromLua(L) : 0;
}

int LuaCoroutineScheduler::LuaEmit(lua_State* L) {
    auto* self = SchedulerFromUpvalue(L);
    return self ? self->EmitFromLua(L)
                : luaL_error(L, "coroutine scheduler unavailable");
}

LuaCoroutineScheduler::LuaCoroutineScheduler(LuaEngine& engine)
    : m_Engine(engine) {}

LuaCoroutineScheduler::~LuaCoroutineScheduler() { Clear(); }

bool LuaCoroutineScheduler::Install() {
    return Install(Config{});
}

bool LuaCoroutineScheduler::Install(const Config& config) {
    m_Config = config;
    if (m_Config.maxCoroutines == 0) m_Config.maxCoroutines = 1;
    if (m_Config.maxResumesPerTick == 0) m_Config.maxResumesPerTick = 1;
    if (!m_Engine.IsInitialized()) return false;
    lua_State* L = m_Engine.GetState();
    if (!L) return false;

    lua_getglobal(L, "Engine");
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setglobal(L, "Engine");
    }

    // Root-level scheduling helpers (U2.7).
    auto setRootClosure = [&](const char* name, lua_CFunction fn) {
        lua_pushlightuserdata(L, this);
        lua_pushcclosure(L, fn, 1);
        lua_setfield(L, -2, name);
    };
    setRootClosure("wait", &LuaCoroutineScheduler::LuaWait);
    setRootClosure("waitFixed", &LuaCoroutineScheduler::LuaWaitFixed);
    setRootClosure("on", &LuaCoroutineScheduler::LuaOn);
    setRootClosure("off", &LuaCoroutineScheduler::LuaOff);
    setRootClosure("emit", &LuaCoroutineScheduler::LuaEmit);

    lua_newtable(L);
    auto setCoroutineClosure = [&](const char* name, lua_CFunction fn) {
        lua_pushlightuserdata(L, this);
        lua_pushcclosure(L, fn, 1);
        lua_setfield(L, -2, name);
    };
    setCoroutineClosure("start", &LuaCoroutineScheduler::LuaStart);
    setCoroutineClosure("cancel", &LuaCoroutineScheduler::LuaCancel);
    setCoroutineClosure("count", &LuaCoroutineScheduler::LuaCount);
    setCoroutineClosure("yield", &LuaCoroutineScheduler::LuaYield);
    lua_setfield(L, -2, "coroutine");

    lua_pop(L, 1);
    m_Installed = true;
    return true;
}

int LuaCoroutineScheduler::StartFromLua(lua_State* L) {
    if (!m_Installed || !m_Engine.IsInitialized()) {
        lua_pushnil(L);
        lua_pushliteral(L, "coroutine scheduler unavailable");
        return 2;
    }
    if (lua_gettop(L) < 1 || !lua_isfunction(L, 1)) {
        lua_pushnil(L);
        lua_pushliteral(L, "coroutine start expects a function");
        return 2;
    }
    if (m_Entries.size() >= m_Config.maxCoroutines) {
        const std::string message =
            "coroutine quota exceeded (max " +
            std::to_string(m_Config.maxCoroutines) + ")";
        lua_pushnil(L);
        lua_pushlstring(L, message.data(), message.size());
        return 2;
    }
    const int nargs = lua_gettop(L) - 1;
    lua_State* thread = lua_newthread(L);
    if (!thread) {
        lua_pushnil(L);
        lua_pushliteral(L, "failed to create coroutine thread");
        return 2;
    }
    // Pop the thread object from L into a registry reference; L's stack then
    // contains exactly the function and its arguments.
    const int threadRef = luaL_ref(L, LUA_REGISTRYINDEX);
    if (!lua_checkstack(thread, nargs + 1)) {
        luaL_unref(L, LUA_REGISTRYINDEX, threadRef);
        lua_pushnil(L);
        lua_pushliteral(L, "coroutine stack overflow");
        return 2;
    }
    lua_xmove(L, thread, nargs + 1);

    Entry entry;
    entry.id = m_NextId++;
    entry.threadRef = threadRef;
    entry.thread = thread;
    entry.pendingArgs = nargs;
    const uint64_t id = entry.id;
    m_Entries.emplace(id, entry);
    m_Queue.push_back(id);
    m_Stats.started++;
    lua_pushinteger(L, static_cast<lua_Integer>(id));
    return 1;
}

int LuaCoroutineScheduler::CancelFromLua(lua_State* L) {
    if (lua_gettop(L) < 1 || !lua_isinteger(L, 1)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const lua_Integer raw = lua_tointeger(L, 1);
    if (raw <= 0) {
        lua_pushboolean(L, 0);
        return 1;
    }
    lua_pushboolean(L, Cancel(static_cast<uint64_t>(raw)) ? 1 : 0);
    return 1;
}

int LuaCoroutineScheduler::CountFromLua(lua_State* L) {
    lua_pushinteger(L, static_cast<lua_Integer>(m_Entries.size()));
    return 1;
}

int LuaCoroutineScheduler::YieldFromLua(lua_State* L) {
    if (!lua_isyieldable(L)) {
        return luaL_error(L, "attempt to yield from outside a coroutine");
    }
    return lua_yield(L, lua_gettop(L));
}

int LuaCoroutineScheduler::WaitFromLua(lua_State* L) {
    if (m_CurrentCoroutineId == 0) {
        return luaL_error(
            L, "Engine.wait must be called inside a managed coroutine");
    }
    const double seconds = luaL_optnumber(L, 1, 0.0);
    if (!std::isfinite(seconds) || seconds < 0.0) {
        return luaL_error(
            L, "Engine.wait requires a finite non-negative duration");
    }
    bool valid = false;
    {
        // Keep the STL iterator scoped: lua_yieldk/luaL_error use longjmp and
        // must never skip a debug-iterator destructor.
        auto it = m_Entries.find(m_CurrentCoroutineId);
        if (it != m_Entries.end() && it->second.thread == L) {
            it->second.waitKind = WaitKind::Seconds;
            it->second.waitDeadlineSeconds = m_TimeAccumulator + seconds;
            valid = true;
        }
    }
    if (!valid) {
        return luaL_error(
            L, "Engine.wait must be called inside a managed coroutine");
    }
    return lua_yieldk(L, 0, 0, &YieldContinuation);
}

int LuaCoroutineScheduler::WaitFixedFromLua(lua_State* L) {
    if (m_CurrentCoroutineId == 0) {
        return luaL_error(
            L, "Engine.waitFixed must be called inside a managed coroutine");
    }
    const lua_Integer steps = luaL_checkinteger(L, 1);
    if (steps < 0 || steps > 1000000) {
        return luaL_error(
            L, "Engine.waitFixed requires steps in [0, 1000000]");
    }
    bool valid = false;
    {
        auto it = m_Entries.find(m_CurrentCoroutineId);
        if (it != m_Entries.end() && it->second.thread == L) {
            it->second.waitKind = WaitKind::FixedSteps;
            it->second.waitTargetFixedStep =
                m_FixedStepCounter + static_cast<uint64_t>(steps);
            valid = true;
        }
    }
    if (!valid) {
        return luaL_error(
            L, "Engine.waitFixed must be called inside a managed coroutine");
    }
    return lua_yieldk(L, 0, 0, &YieldContinuation);
}

int LuaCoroutineScheduler::OnFromLua(lua_State* L) {
    const char* eventName = luaL_checkstring(L, 1);
    if (!eventName || !*eventName) {
        return luaL_error(L, "Engine.on requires a non-empty event name");
    }
    if (!lua_isfunction(L, 2)) {
        return luaL_error(L, "Engine.on requires a handler function");
    }
    lua_pushvalue(L, 2);
    const int reference = luaL_ref(L, LUA_REGISTRYINDEX);
    EventSubscription subscription;
    subscription.id = m_NextEventId++;
    subscription.functionRef = reference;
    m_EventHandlers[eventName].push_back(subscription);
    lua_pushinteger(L, static_cast<lua_Integer>(subscription.id));
    return 1;
}

int LuaCoroutineScheduler::OffFromLua(lua_State* L) {
    const char* eventName = luaL_checkstring(L, 1);
    const lua_Integer rawId = luaL_checkinteger(L, 2);
    if (!eventName || rawId <= 0) {
        lua_pushboolean(L, 0);
        return 1;
    }
    auto it = m_EventHandlers.find(eventName);
    if (it == m_EventHandlers.end()) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const uint64_t id = static_cast<uint64_t>(rawId);
    bool removed = false;
    auto& handlers = it->second;
    for (auto hit = handlers.begin(); hit != handlers.end();) {
        if (hit->id == id) {
            if (m_Engine.IsInitialized() && hit->functionRef >= 0) {
                luaL_unref(L, LUA_REGISTRYINDEX, hit->functionRef);
            }
            hit = handlers.erase(hit);
            removed = true;
        } else {
            ++hit;
        }
    }
    if (handlers.empty()) m_EventHandlers.erase(it);
    lua_pushboolean(L, removed ? 1 : 0);
    return 1;
}

int LuaCoroutineScheduler::EmitFromLua(lua_State* L) {
    const int top = lua_gettop(L);
    const char* eventName = luaL_checkstring(L, 1);
    if (!eventName || !*eventName) {
        return luaL_error(L, "Engine.emit requires a non-empty event name");
    }
    auto it = m_EventHandlers.find(eventName);
    if (it == m_EventHandlers.end() || it->second.empty()) {
        lua_pushinteger(L, 0);
        return 1;
    }
    const int argc = top - 1;
    if (!lua_checkstack(L, argc + 4)) {
        return luaL_error(L, "stack overflow in Engine.emit");
    }
    // Copy subscriptions: handlers may register/unregister during emit.
    const std::vector<EventSubscription> subscriptions = it->second;
    int invoked = 0;
    for (const auto& subscription : subscriptions) {
        bool stillRegistered = false;
        const auto current = m_EventHandlers.find(eventName);
        if (current != m_EventHandlers.end()) {
            for (const auto& candidate : current->second) {
                if (candidate.id == subscription.id &&
                    candidate.functionRef == subscription.functionRef) {
                    stillRegistered = true;
                    break;
                }
            }
        }
        if (!stillRegistered) continue;
        const int base = lua_gettop(L);
        lua_rawgeti(L, LUA_REGISTRYINDEX, subscription.functionRef);
        for (int arg = 2; arg <= top; ++arg) lua_pushvalue(L, arg);
        const int status = lua_pcall(L, argc, 0, 0);
        if (status != LUA_OK) {
            m_LastError = ErrorObjectToString(L, -1);
            s_Log.Warn("Event {} handler {} failed: {}", eventName,
                       subscription.id, m_LastError);
            lua_pop(L, 1);
        }
        lua_settop(L, base);
        ++invoked;
    }
    lua_pushinteger(L, invoked);
    return 1;
}

void LuaCoroutineScheduler::ReleaseEntry(uint64_t id) {
    auto it = m_Entries.find(id);
    if (it == m_Entries.end()) return;
    // Copy the scalar fields before any Lua call that could re-enter.
    const int threadRef = it->second.threadRef;
    if (m_Engine.IsInitialized() && threadRef >= 0) {
        luaL_unref(m_Engine.GetState(), LUA_REGISTRYINDEX, threadRef);
    }
    m_Entries.erase(id);
}

void LuaCoroutineScheduler::ReleaseEvents() {
    if (m_Engine.IsInitialized()) {
        lua_State* L = m_Engine.GetState();
        for (auto& [name, handlers] : m_EventHandlers) {
            (void)name;
            for (const auto& subscription : handlers) {
                if (subscription.functionRef >= 0) {
                    luaL_unref(L, LUA_REGISTRYINDEX,
                               subscription.functionRef);
                }
            }
        }
    }
    m_EventHandlers.clear();
}

bool LuaCoroutineScheduler::Cancel(uint64_t id) {
    auto it = m_Entries.find(id);
    if (it == m_Entries.end()) return false;
    m_Queue.erase(std::remove(m_Queue.begin(), m_Queue.end(), id),
                  m_Queue.end());
    ReleaseEntry(id);
    m_Stats.cancelled++;
    return true;
}

void LuaCoroutineScheduler::Clear() {
    if (m_Engine.IsInitialized()) {
        lua_State* L = m_Engine.GetState();
        for (const auto& [id, entry] : m_Entries) {
            (void)id;
            if (entry.threadRef >= 0) {
                luaL_unref(L, LUA_REGISTRYINDEX, entry.threadRef);
            }
        }
    }
    m_Entries.clear();
    m_Queue.clear();
    ReleaseEvents();
    m_CurrentCoroutineId = 0;
    m_NextEventId = 1;
    m_TimeAccumulator = 0.0;
    m_FixedStepCounter = 0;
    m_Installed = false;
}

void LuaCoroutineScheduler::Shutdown() {
    Clear();
    m_ErrorCallback = nullptr;
}

uint32_t LuaCoroutineScheduler::Tick(float dt, uint32_t maxResumes) {
    if (!m_Installed || !m_Engine.IsInitialized()) return 0;
    if (dt > 0.0f) m_TimeAccumulator += static_cast<double>(dt);
    const uint32_t limit = maxResumes > 0
                               ? maxResumes
                               : m_Config.maxResumesPerTick;
    if (limit == 0 || m_Queue.empty()) return 0;
    lua_State* L = m_Engine.GetState();
    size_t toScan = m_Queue.size();
    uint32_t resumedCount = 0;

    while (toScan > 0 && resumedCount < limit && !m_Queue.empty()) {
        --toScan;
        const uint64_t id = m_Queue.front();
        m_Queue.pop_front();
        auto it = m_Entries.find(id);
        if (it == m_Entries.end()) continue;

        bool ready = true;
        switch (it->second.waitKind) {
            case WaitKind::None:
                break;
            case WaitKind::Seconds:
                ready = m_TimeAccumulator + kWaitEpsilonSeconds >=
                        it->second.waitDeadlineSeconds;
                break;
            case WaitKind::FixedSteps:
                ready = m_FixedStepCounter >=
                        it->second.waitTargetFixedStep;
                break;
        }
        if (!ready) {
            m_Queue.push_back(id);
            continue;
        }
        it->second.waitKind = WaitKind::None;

        lua_rawgeti(L, LUA_REGISTRYINDEX, it->second.threadRef);
        lua_State* thread = lua_tothread(L, -1);
        lua_pop(L, 1);
        if (!thread) {
            ReleaseEntry(id);
            m_Stats.failed++;
            resumedCount++;
            continue;
        }

        const int nargs = it->second.firstResume
                              ? it->second.pendingArgs
                              : 0;
        int nresults = 0;
        std::string error;
        m_CurrentCoroutineId = id;
        const auto result = m_Engine.ResumeThread(
            thread, nargs, nresults, error,
            m_Config.resumeInstructionBudget);
        m_CurrentCoroutineId = 0;
        it = m_Entries.find(id);
        if (it == m_Entries.end()) continue;
        it->second.firstResume = false;
        it->second.resumes++;
        m_Stats.resumed++;
        resumedCount++;

        switch (result) {
            case LuaEngine::LuaThreadResumeResult::Completed:
                lua_settop(thread, 0);
                m_Stats.completed++;
                ReleaseEntry(id);
                break;
            case LuaEngine::LuaThreadResumeResult::Yielded:
                lua_settop(thread, 0);
                m_Stats.yielded++;
                m_Queue.push_back(id);
                break;
            default:
                lua_settop(thread, 0);
                m_Stats.failed++;
                m_LastError = error;
                s_Log.Warn("Coroutine {} failed: {}", id, error);
                if (m_ErrorCallback) {
                    try {
                        m_ErrorCallback(id, error);
                    } catch (...) {
                    }
                }
                ReleaseEntry(id);
                break;
        }
    }
    return resumedCount;
}

void LuaCoroutineScheduler::AdvanceFixedStep(uint32_t steps) {
    m_FixedStepCounter += steps;
}

LuaCoroutineScheduler::Stats LuaCoroutineScheduler::GetStats() const {
    Stats stats = m_Stats;
    stats.active = m_Entries.size();
    stats.pending = m_Queue.size();
    return stats;
}

void LuaCoroutineScheduler::ResetStats() { m_Stats = Stats{}; }

void LuaCoroutineScheduler::SetErrorCallback(
    std::function<void(uint64_t id, const std::string& error)> callback) {
    m_ErrorCallback = std::move(callback);
}

}} // namespace Engine::Scripting

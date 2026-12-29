#include "Engine/Scripting/LuaEngine.h"
#include "Engine/Core/Log.h"

// ============================================================
// Lua 脚本引擎实现
// ============================================================

#ifdef ENGINE_ENABLE_LUA

extern "C" {
    #include <lua.h>
    #include <lauxlib.h>
    #include <lualib.h>
}

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <utility>

namespace Engine { namespace Scripting {

    namespace {
        Logger s_Log("LuaEngine");
        const char s_BudgetRegistryKey = 0;

        std::string CopyStackString(lua_State* L, int index) {
            const int absIndex = lua_absindex(L, index);
            const int type = lua_type(L, absIndex);
            if (type != LUA_TSTRING && type != LUA_TNUMBER) return {};
            size_t length = 0;
            const char* text = lua_tolstring(L, absIndex, &length);
            return text ? std::string(text, length) : std::string();
        }

        std::string DescribeErrorObject(lua_State* L, int index) {
            const int absIndex = lua_absindex(L, index);
            const int type = lua_type(L, absIndex);
            if (type == LUA_TSTRING || type == LUA_TNUMBER) {
                return CopyStackString(L, absIndex);
            }
            return std::string("(error object is ") +
                   lua_typename(L, type) + ")";
        }

        LuaError CaptureError(lua_State* L, int index) {
            LuaError error;
            error.message = DescribeErrorObject(L, index);
            const size_t newline = error.message.find('\n');
            if (newline != std::string::npos) {
                error.traceback = error.message;
                error.message = error.message.substr(0, newline);
            }
            return error;
        }

        LuaError BudgetError() {
            LuaError error;
            error.message = "instruction budget exceeded (possible infinite loop)";
            return error;
        }

        int TracebackHandler(lua_State* L) {
            const std::string message = DescribeErrorObject(L, 1);
            luaL_traceback(L, L, message.c_str(), 1);
            return 1;
        }

        int LuaPrint(lua_State* L) {
            const int nargs = lua_gettop(L);
            std::string msg;
            for (int i = 1; i <= nargs; ++i) {
                if (i > 1) msg += "\t";
                size_t length = 0;
                const char* text = luaL_tolstring(L, i, &length);
                if (text) msg.append(text, length);
                lua_pop(L, 1);
            }
            s_Log.Info("[Lua] {}", msg);
            return 0;
        }

        int LuaErrorCFunc(lua_State* L) {
            const int type = lua_type(L, 1);
            std::string msg;
            if (type == LUA_TSTRING || type == LUA_TNUMBER) {
                size_t length = 0;
                const char* text = lua_tolstring(L, 1, &length);
                if (text) msg.assign(text, length);
            } else {
                msg = std::string("(") + lua_typename(L, type) + ")";
            }
            s_Log.Error("[Lua] {}", msg);
            return 0;
        }

        int64_t GetFileModifiedTime(const std::string& path) {
            std::error_code ec;
            auto ftime = std::filesystem::last_write_time(path, ec);
            if (ec) return 0;
            return std::chrono::duration_cast<std::chrono::nanoseconds>(
                       ftime.time_since_epoch()).count();
        }

        int64_t SteadyNowNs() {
            return std::chrono::duration_cast<std::chrono::nanoseconds>(
                       std::chrono::steady_clock::now().time_since_epoch())
                .count();
        }

        constexpr uint64_t kProfileSampleInterval = 1000;

        void ApplySandboxGlobals(lua_State* L) {
            for (const char* g : { "io", "package", "debug", "dofile",
                                   "loadfile", "load", "require" }) {
                lua_pushnil(L);
                lua_setglobal(L, g);
            }
            if (lua_getglobal(L, "os") == LUA_TTABLE) {
                for (const char* f : { "execute", "remove", "rename", "exit",
                                       "tmpname", "getenv", "setlocale" }) {
                    lua_pushstring(L, f);
                    lua_pushnil(L);
                    lua_settable(L, -3);
                }
            }
            lua_pop(L, 1);
            if (lua_getglobal(L, "string") == LUA_TTABLE) {
                lua_pushstring(L, "dump");
                lua_pushnil(L);
                lua_settable(L, -3);
            }
            lua_pop(L, 1);
        }
    }

    LuaEngine::LuaEngine() = default;
    LuaEngine::~LuaEngine() { Shutdown(); }

    LuaError LuaEngine::MemoryQuotaError() const {
        LuaError error;
        error.message = "memory budget exceeded (limit: " +
                        std::to_string(m_MemoryLimitBytes) + " bytes)";
        return error;
    }

    bool LuaEngine::HandleMemoryQuotaFailure(int base, bool notifyErrorCallback) {
        if (!m_MemoryExceeded) return false;
        m_LastError = MemoryQuotaError();
        lua_settop(m_State, base);
        if (notifyErrorCallback && m_ErrorCallback) {
            try { m_ErrorCallback(m_LastError); } catch (...) {}
        }
        return true;
    }

    void* LuaEngine::LuaAlloc(void* ud, void* ptr, size_t osize, size_t nsize) {
        auto* self = static_cast<LuaEngine*>(ud);
        if (!self) return nullptr;
        const size_t oldSize = ptr ? osize : 0;
        if (nsize == 0) {
            std::free(ptr);
            if (self->m_MemoryUsedBytes >= oldSize) {
                self->m_MemoryUsedBytes -= oldSize;
            } else {
                self->m_MemoryUsedBytes = 0;
            }
            return nullptr;
        }
        if (self->m_MemoryLimitBytes > 0) {
            const size_t withoutOld =
                self->m_MemoryUsedBytes >= oldSize
                    ? self->m_MemoryUsedBytes - oldSize
                    : 0;
            if (nsize > std::numeric_limits<size_t>::max() - withoutOld ||
                withoutOld + nsize > self->m_MemoryLimitBytes) {
                self->m_MemoryExceeded = true;
                return nullptr;
            }
        }
        void* next = std::realloc(ptr, nsize);
        if (!next) return nullptr;
        if (self->m_MemoryUsedBytes >= oldSize) {
            self->m_MemoryUsedBytes =
                self->m_MemoryUsedBytes - oldSize + nsize;
        } else {
            self->m_MemoryUsedBytes = nsize;
        }
        self->m_TotalAllocatedBytes += nsize;
        if (self->m_MemoryUsedBytes > self->m_PeakMemoryBytes) {
            self->m_PeakMemoryBytes = self->m_MemoryUsedBytes;
        }
        return next;
    }

    int LuaEngine::StepGarbageCollection(int budgetKb) {
        if (!m_State) return -1;
        if (budgetKb < 0) budgetKb = 0;
        const int result = lua_gc(m_State, LUA_GCSTEP, budgetKb);
        ++m_GcStepCount;
        if (result == 1) ++m_GcCycleCount;
        return result;
    }

    void LuaEngine::CollectGarbage() {
        if (m_State) lua_gc(m_State, LUA_GCCOLLECT, 0);
    }

    bool LuaEngine::Init() {
        if (m_State) { s_Log.Warn("Lua engine already initialized"); return true; }
        m_MemoryUsedBytes = 0;
        m_PeakMemoryBytes = 0;
        m_TotalAllocatedBytes = 0;
        m_MemoryExceeded = false;
        m_GcStepCount = 0;
        m_GcCycleCount = 0;
        m_State = lua_newstate(&LuaEngine::LuaAlloc, this);
        if (!m_State) { s_Log.Error("Failed to create Lua state"); return false; }
        lua_atpanic(m_State, PanicHandler);
        lua_pushlightuserdata(m_State, this);
        lua_rawsetp(m_State, LUA_REGISTRYINDEX, &s_BudgetRegistryKey);
        m_BudgetActive = false;
        m_BudgetExceeded = false;
        m_ScopeBudgetEnabled = false;
        m_ScopeBudgetRemaining = 0;
        m_ScopeState = nullptr;
        m_HookCountInterval = 0;
        SetupBaseAPI();
        s_Log.Info("Lua engine initialized (sandbox={}, budget={}, memory_limit={})",
                   m_SandboxEnabled ? "on" : "off",
                   m_InstructionBudget > 0 ? std::to_string(m_InstructionBudget) : "unlimited",
                   m_MemoryLimitBytes > 0 ? std::to_string(m_MemoryLimitBytes) : "unlimited");
        return true;
    }

    void LuaEngine::Shutdown() {
        if (m_State) {
            lua_sethook(m_State, nullptr, 0, 0);
            lua_close(m_State);
            m_State = nullptr;
        }
        m_BudgetActive = false;
        m_BudgetExceeded = false;
        m_MemoryUsedBytes = 0;
        m_PeakMemoryBytes = 0;
        m_TotalAllocatedBytes = 0;
        m_MemoryExceeded = false;
        m_GcStepCount = 0;
        m_GcCycleCount = 0;
        m_ScopeBudgetEnabled = false;
        m_ScopeBudgetRemaining = 0;
        m_ScopeState = nullptr;
        m_HookCountInterval = 0;
        m_Profiling = false;
        m_ProfileStacks.clear();
        m_ProfileEntries.clear();
        m_ProfileTotalInstructions = 0;
        m_ProfileTopLevelInstructions = 0;
        m_DebugLineHook = nullptr;
        m_Functions.clear();
        m_FunctionOwners.clear();
        m_WatchedScripts.clear();
    }

    void LuaEngine::Update(float dt) {
        if (!m_State) return;
        m_WatchTimer += dt;
        if (m_WatchTimer >= m_WatchInterval) {
            m_WatchTimer = 0.0f;
            for (size_t index = 0; index < m_WatchedScripts.size(); ++index) {
                auto& watch = m_WatchedScripts[index];
                if (!watch.autoReload) continue;
                const int64_t newTime = GetFileModifiedTime(watch.path);
                if (newTime == 0 || newTime == watch.lastModified) continue;
                watch.lastModified = newTime;
                const std::string path = watch.path;
                const auto onReload = watch.onReload;
                s_Log.Info("Script changed, reloading: {}", path);
                if (RunFile(path)) {
                    if (onReload) onReload();
                } else {
                    s_Log.Error("Failed to reload script: {}", path);
                }
            }
        }
    }

    bool LuaEngine::RunFile(const std::string& filePath) {
        if (!m_State) {
            m_LastError = LuaError{};
            m_LastError.message = "Lua engine not initialized";
            return false;
        }
        ResetMemoryQuotaFlag();
        std::error_code ec;
        if (!std::filesystem::exists(filePath, ec) || ec) {
            m_LastError = LuaError{};
            m_LastError.message = "File not found: " + filePath;
            s_Log.Error("{}", m_LastError.message);
            if (m_ErrorCallback) {
                try { m_ErrorCallback(m_LastError); } catch (...) {}
            }
            return false;
        }
        const int base = lua_gettop(m_State);
        lua_pushcfunction(m_State, TracebackHandler);
        const int msgh = base + 1;
        int result = luaL_loadfile(m_State, filePath.c_str());
        if (result != LUA_OK) {
            if (HandleMemoryQuotaFailure(base, true)) return false;
            m_LastError = CaptureError(m_State, -1);
            lua_settop(m_State, base);
            if (m_ErrorCallback) {
                try { m_ErrorCallback(m_LastError); } catch (...) {}
            }
            return false;
        }
        const bool budgeted = EnterBudget();
        result = lua_pcall(m_State, 0, 0, msgh);
        const bool exceeded = budgeted && m_BudgetExceeded;
        if (budgeted) ExitBudget();
        if (exceeded) {
            m_LastError = BudgetError();
            lua_settop(m_State, base);
            if (m_ErrorCallback) {
                try { m_ErrorCallback(m_LastError); } catch (...) {}
            }
            return false;
        }
        if (HandleMemoryQuotaFailure(base, true)) return false;
        if (result != LUA_OK) {
            m_LastError = CaptureError(m_State, -1);
            lua_settop(m_State, base);
            if (m_ErrorCallback) {
                try { m_ErrorCallback(m_LastError); } catch (...) {}
            }
            return false;
        }
        lua_settop(m_State, base);
        return true;
    }

    bool LuaEngine::RunString(const std::string& luaCode) {
        return RunBuffer("(string)", luaCode.c_str(), luaCode.size());
    }

    bool LuaEngine::RunBuffer(const std::string& name, const char* buffer, size_t size) {
        if (!m_State || (!buffer && size > 0)) {
            m_LastError = LuaError{};
            m_LastError.message =
                !m_State ? "Lua engine not initialized"
                         : "Lua buffer is null but size is non-zero";
            return false;
        }
        ResetMemoryQuotaFlag();
        const int base = lua_gettop(m_State);
        lua_pushcfunction(m_State, TracebackHandler);
        const int msgh = base + 1;
        int result = luaL_loadbuffer(m_State, buffer ? buffer : "", size, name.c_str());
        if (result != LUA_OK) {
            if (HandleMemoryQuotaFailure(base, true)) return false;
            m_LastError = CaptureError(m_State, -1);
            lua_settop(m_State, base);
            if (m_ErrorCallback) {
                try { m_ErrorCallback(m_LastError); } catch (...) {}
            }
            return false;
        }
        const bool budgeted = EnterBudget();
        result = lua_pcall(m_State, 0, 0, msgh);
        const bool exceeded = budgeted && m_BudgetExceeded;
        if (budgeted) ExitBudget();
        if (exceeded) {
            m_LastError = BudgetError();
            lua_settop(m_State, base);
            if (m_ErrorCallback) {
                try { m_ErrorCallback(m_LastError); } catch (...) {}
            }
            return false;
        }
        if (HandleMemoryQuotaFailure(base, true)) return false;
        if (result != LUA_OK) {
            m_LastError = CaptureError(m_State, -1);
            lua_settop(m_State, base);
            if (m_ErrorCallback) {
                try { m_ErrorCallback(m_LastError); } catch (...) {}
            }
            return false;
        }
        lua_settop(m_State, base);
        return true;
    }

    bool LuaEngine::CallFunctionVoid(const std::string& name) {
        if (!m_State) {
            m_LastError = LuaError{};
            m_LastError.message = "Lua engine not initialized";
            return false;
        }
        ResetMemoryQuotaFlag();
        const int base = lua_gettop(m_State);
        lua_pushcfunction(m_State, TracebackHandler);
        const int msgh = base + 1;
        lua_getglobal(m_State, name.c_str());
        if (!lua_isfunction(m_State, -1)) {
            lua_settop(m_State, base);
            return false;
        }
        const bool budgeted = EnterBudget();
        const int result = lua_pcall(m_State, 0, 0, msgh);
        const bool exceeded = budgeted && m_BudgetExceeded;
        if (budgeted) ExitBudget();
        if (exceeded) {
            m_LastError = BudgetError();
            lua_settop(m_State, base);
            if (m_ErrorCallback) {
                try { m_ErrorCallback(m_LastError); } catch (...) {}
            }
            return false;
        }
        if (HandleMemoryQuotaFailure(base, true)) return false;
        if (result != LUA_OK) {
            m_LastError = CaptureError(m_State, -1);
            lua_settop(m_State, base);
            return false;
        }
        lua_settop(m_State, base);
        return true;
    }

    bool LuaEngine::HasFunction(const std::string& name) const {
        if (!m_State) return false;
        lua_getglobal(m_State, name.c_str());
        const bool ok = lua_isfunction(m_State, -1);
        lua_pop(m_State, 1);
        return ok;
    }

    bool LuaEngine::CallFunctionVoidWithArg(const std::string& name, double arg) {
        if (!m_State) {
            m_LastError = LuaError{};
            m_LastError.message = "Lua engine not initialized";
            return false;
        }
        ResetMemoryQuotaFlag();
        const int base = lua_gettop(m_State);
        lua_pushcfunction(m_State, TracebackHandler);
        const int msgh = base + 1;
        lua_getglobal(m_State, name.c_str());
        if (!lua_isfunction(m_State, -1)) {
            lua_settop(m_State, base);
            return false;
        }
        lua_pushnumber(m_State, arg);
        const bool budgeted = EnterBudget();
        const int result = lua_pcall(m_State, 1, 0, msgh);
        const bool exceeded = budgeted && m_BudgetExceeded;
        if (budgeted) ExitBudget();
        if (exceeded) {
            m_LastError = BudgetError();
            lua_settop(m_State, base);
            if (m_ErrorCallback) {
                try { m_ErrorCallback(m_LastError); } catch (...) {}
            }
            return false;
        }
        if (HandleMemoryQuotaFailure(base, true)) return false;
        if (result != LUA_OK) {
            m_LastError = CaptureError(m_State, -1);
            lua_settop(m_State, base);
            return false;
        }
        lua_settop(m_State, base);
        return true;
    }


    int LuaEngine::CallFunctionInt(const std::string& name, int arg1) {
        if (!m_State) return 0;
        ResetMemoryQuotaFlag();
        const int base = lua_gettop(m_State);
        lua_pushcfunction(m_State, TracebackHandler);
        const int msgh = base + 1;
        lua_getglobal(m_State, name.c_str());
        if (!lua_isfunction(m_State, -1)) {
            lua_settop(m_State, base);
            return 0;
        }
        lua_pushinteger(m_State, arg1);
        const bool budgeted = EnterBudget();
        const int result = lua_pcall(m_State, 1, 1, msgh);
        const bool exceeded = budgeted && m_BudgetExceeded;
        if (budgeted) ExitBudget();
        if (exceeded) {
            m_LastError = BudgetError();
            lua_settop(m_State, base);
            return 0;
        }
        if (result != LUA_OK) {
            m_LastError = CaptureError(m_State, -1);
            lua_settop(m_State, base);
            return 0;
        }
        const int value = static_cast<int>(lua_tointeger(m_State, -1));
        lua_settop(m_State, base);
        return value;
    }

    double LuaEngine::CallFunctionDouble(const std::string& name, double arg1) {
        if (!m_State) return 0.0;
        ResetMemoryQuotaFlag();
        const int base = lua_gettop(m_State);
        lua_pushcfunction(m_State, TracebackHandler);
        const int msgh = base + 1;
        lua_getglobal(m_State, name.c_str());
        if (!lua_isfunction(m_State, -1)) {
            lua_settop(m_State, base);
            return 0.0;
        }
        lua_pushnumber(m_State, arg1);
        const bool budgeted = EnterBudget();
        const int result = lua_pcall(m_State, 1, 1, msgh);
        const bool exceeded = budgeted && m_BudgetExceeded;
        if (budgeted) ExitBudget();
        if (exceeded) {
            m_LastError = BudgetError();
            lua_settop(m_State, base);
            return 0.0;
        }
        if (result != LUA_OK) {
            m_LastError = CaptureError(m_State, -1);
            lua_settop(m_State, base);
            return 0.0;
        }
        const double value = static_cast<double>(lua_tonumber(m_State, -1));
        lua_settop(m_State, base);
        return value;
    }

    std::string LuaEngine::CallFunctionString(const std::string& name, const std::string& arg1) {
        if (!m_State) return {};
        ResetMemoryQuotaFlag();
        const int base = lua_gettop(m_State);
        lua_pushcfunction(m_State, TracebackHandler);
        const int msgh = base + 1;
        lua_getglobal(m_State, name.c_str());
        if (!lua_isfunction(m_State, -1)) {
            lua_settop(m_State, base);
            return {};
        }
        lua_pushlstring(m_State, arg1.data(), arg1.size());
        const bool budgeted = EnterBudget();
        const int result = lua_pcall(m_State, 1, 1, msgh);
        const bool exceeded = budgeted && m_BudgetExceeded;
        if (budgeted) ExitBudget();
        if (exceeded) {
            m_LastError = BudgetError();
            lua_settop(m_State, base);
            return {};
        }
        if (result != LUA_OK) {
            m_LastError = CaptureError(m_State, -1);
            lua_settop(m_State, base);
            return {};
        }
        const std::string value = CopyStackString(m_State, -1);
        lua_settop(m_State, base);
        return value;
    }

    LuaEngine::LuaThreadResumeResult LuaEngine::ResumeThread(
        lua_State* thread, int nargs, int& outResults, std::string& outError,
        uint64_t instructionBudgetOverride) {
        outResults = 0;
        outError.clear();
        if (!m_State || !thread) {
            outError = "Lua engine or thread is not initialized";
            return LuaThreadResumeResult::Error;
        }
        ResetMemoryQuotaFlag();
        const uint64_t budget = instructionBudgetOverride > 0
                                    ? instructionBudgetOverride
                                    : m_InstructionBudget;
        BeginExecution(thread, budget);
        int nresults = 0;
        const int status = lua_resume(thread, m_State, nargs, &nresults);
        outResults = nresults;
        const bool exceeded = budget > 0 && m_BudgetExceeded;
        const bool memoryExceeded = m_MemoryExceeded;
        EndExecution(thread, status != LUA_YIELD);
        if (exceeded) {
            outError = BudgetError().message;
            return LuaThreadResumeResult::BudgetExceeded;
        }
        if (memoryExceeded) {
            outError = MemoryQuotaError().message;
            return LuaThreadResumeResult::MemoryExceeded;
        }
        if (status == LUA_YIELD) return LuaThreadResumeResult::Yielded;
        if (status == LUA_OK) return LuaThreadResumeResult::Completed;
        LuaError error = CaptureError(thread, -1);
        outError = error.message;
        return LuaThreadResumeResult::Error;
    }

    void LuaEngine::RegisterFunction(const std::string& name, std::function<int(lua_State*)> func) {
        if (!m_State) return;
        auto storedFunc = std::make_shared<std::function<int(lua_State*)>>(std::move(func));
        m_FunctionOwners.push_back(storedFunc);
        m_Functions[name] = storedFunc;
        lua_pushlightuserdata(m_State, storedFunc.get());
        lua_pushcclosure(m_State, [](lua_State* L) -> int {
            auto* fp = static_cast<std::function<int(lua_State*)>*>(lua_touserdata(L, lua_upvalueindex(1)));
            return fp ? (*fp)(L) : 0;
        }, 1);
        lua_setglobal(m_State, name.c_str());
    }

    void LuaEngine::RegisterSimpleFunction(const std::string& name, std::function<void()> func) {
        RegisterFunction(name, [f = std::move(func)](lua_State*) -> int { f(); return 0; });
    }

    void LuaEngine::SetGlobal(const std::string& name, int v) {
        if (!m_State) return;
        lua_pushinteger(m_State, v);
        lua_setglobal(m_State, name.c_str());
    }
    void LuaEngine::SetGlobal(const std::string& name, double v) {
        if (!m_State) return;
        lua_pushnumber(m_State, v);
        lua_setglobal(m_State, name.c_str());
    }
    void LuaEngine::SetGlobal(const std::string& name, const std::string& v) {
        if (!m_State) return;
        lua_pushlstring(m_State, v.data(), v.size());
        lua_setglobal(m_State, name.c_str());
    }
    void LuaEngine::SetGlobal(const std::string& name, bool v) {
        if (!m_State) return;
        lua_pushboolean(m_State, v);
        lua_setglobal(m_State, name.c_str());
    }

    int LuaEngine::GetGlobalInt(const std::string& name, int d) const {
        if (!m_State) return d;
        lua_getglobal(m_State, name.c_str());
        const bool nil = lua_isnil(m_State, -1);
        const int v = static_cast<int>(lua_tointeger(m_State, -1));
        lua_pop(m_State, 1);
        return nil ? d : v;
    }
    double LuaEngine::GetGlobalDouble(const std::string& name, double d) const {
        if (!m_State) return d;
        lua_getglobal(m_State, name.c_str());
        const bool nil = lua_isnil(m_State, -1);
        const double v = lua_tonumber(m_State, -1);
        lua_pop(m_State, 1);
        return nil ? d : v;
    }
    std::string LuaEngine::GetGlobalString(const std::string& name, const std::string& d) const {
        if (!m_State) return d;
        lua_getglobal(m_State, name.c_str());
        const int type = lua_type(m_State, -1);
        if (type != LUA_TSTRING && type != LUA_TNUMBER) {
            lua_pop(m_State, 1);
            return d;
        }
        const std::string value = CopyStackString(m_State, -1);
        lua_pop(m_State, 1);
        return value;
    }
    bool LuaEngine::GetGlobalBool(const std::string& name, bool d) const {
        if (!m_State) return d;
        lua_getglobal(m_State, name.c_str());
        const bool nil = lua_isnil(m_State, -1);
        const bool v = lua_toboolean(m_State, -1) != 0;
        lua_pop(m_State, 1);
        return nil ? d : v;
    }

    void LuaEngine::WatchScript(const std::string& filePath, bool autoReload) {
        ScriptWatchEntry e;
        e.path = filePath;
        e.name = std::filesystem::path(filePath).filename().string();
        e.lastModified = GetFileModifiedTime(filePath);
        e.autoReload = autoReload;
        for (auto& w : m_WatchedScripts) {
            if (w.path == filePath) {
                w.autoReload = autoReload;
                w.lastModified = e.lastModified;
                return;
            }
        }
        m_WatchedScripts.push_back(e);
        s_Log.Info("Watching script: {}", filePath);
    }

    bool LuaEngine::ReloadScript(const std::string& filePath) { return RunFile(filePath); }

    void LuaEngine::ApplySandbox() {
        if (!m_State) return;
        ApplySandboxGlobals(m_State);
    }

    void LuaEngine::DispatchHook(lua_State* L, lua_Debug* ar) {
        if (!L || !ar) return;
        lua_rawgetp(L, LUA_REGISTRYINDEX, &s_BudgetRegistryKey);
        auto* self = static_cast<LuaEngine*>(lua_touserdata(L, -1));
        lua_pop(L, 1);
        if (!self) return;

        switch (ar->event) {
            case LUA_HOOKCOUNT: {
                const int interval = self->m_HookCountInterval > 0
                                         ? self->m_HookCountInterval
                                         : 1;
                if (self->m_Profiling) {
                    self->m_ProfileTotalInstructions +=
                        static_cast<uint64_t>(interval);
                    auto it = self->m_ProfileStacks.find(L);
                    if (it != self->m_ProfileStacks.end() &&
                        !it->second.empty()) {
                        it->second.back().selfInstructions +=
                            static_cast<uint64_t>(interval);
                    } else {
                        self->m_ProfileTopLevelInstructions +=
                            static_cast<uint64_t>(interval);
                    }
                }
                if (self->m_ScopeBudgetEnabled) {
                    if (self->m_BudgetExceeded) {
                        self->ArmHook(L);
                        luaL_error(
                            L,
                            "instruction budget exceeded (possible infinite loop)");
                    }
                    const uint64_t step = static_cast<uint64_t>(interval);
                    self->m_ScopeBudgetRemaining =
                        self->m_ScopeBudgetRemaining > step
                            ? self->m_ScopeBudgetRemaining - step
                            : 0;
                    if (self->m_ScopeBudgetRemaining == 0) {
                        self->m_BudgetExceeded = true;
                        self->ArmHook(L);
                        luaL_error(
                            L,
                            "instruction budget exceeded (possible infinite loop)");
                    }
                    self->ArmHook(L);
                }
                break;
            }
            case LUA_HOOKCALL:
                if (self->m_Profiling) self->OnProfileCall(L, ar);
                break;
            case LUA_HOOKTAILCALL:
                if (self->m_Profiling) {
                    self->OnProfileReturn(L);
                    self->OnProfileCall(L, ar);
                }
                break;
            case LUA_HOOKRET:
                if (self->m_Profiling) self->OnProfileReturn(L);
                break;
            case LUA_HOOKLINE:
                if (self->m_DebugLineHook) {
                    if (!self->m_DebugLineHook(L, ar)) {
                        luaL_error(L, "debugger disconnected");
                    }
                }
                break;
            default:
                break;
        }
    }

    void LuaEngine::ArmHook(lua_State* L) {
        if (!L) return;
        int mask = 0;
        const bool budgeted = m_ScopeBudgetEnabled && L == m_ScopeState;
        const bool needsCount = m_Profiling || budgeted;
        if (m_Profiling) {
            mask |= LUA_MASKCALL | LUA_MASKRET;
        }
        if (needsCount) mask |= LUA_MASKCOUNT;
        if (m_DebugLineHook) mask |= LUA_MASKLINE;
        if (mask == 0) {
            lua_sethook(L, nullptr, 0, 0);
            m_HookCountInterval = 0;
            return;
        }
        int count = 0;
        if (needsCount) {
            if (budgeted && m_BudgetExceeded) {
                count = 1;
            } else {
                uint64_t interval = kProfileSampleInterval;
                if (!m_Profiling) {
                    interval = m_ScopeBudgetRemaining > 0
                                   ? m_ScopeBudgetRemaining
                                   : kProfileSampleInterval;
                } else if (budgeted) {
                    interval = std::min<uint64_t>(
                        interval, m_ScopeBudgetRemaining > 0
                                      ? m_ScopeBudgetRemaining
                                      : 1);
                }
                count = static_cast<int>(std::min<uint64_t>(
                    interval, static_cast<uint64_t>(INT_MAX)));
                if (count <= 0) count = 1;
            }
            m_HookCountInterval = count;
        }
        lua_sethook(L, DispatchHook, mask, count);
    }

    void LuaEngine::BeginExecution(lua_State* L, uint64_t budget) {
        m_BudgetActive = true;
        m_BudgetExceeded = false;
        m_ScopeBudgetEnabled = budget > 0;
        m_ScopeBudgetRemaining = budget;
        m_ScopeState = L;
        ArmHook(L);
    }

    void LuaEngine::EndExecution(lua_State* L, bool unwindProfile) {
        if (L) lua_sethook(L, nullptr, 0, 0);
        if (m_Profiling && unwindProfile) UnwindProfileStack(L);
        m_BudgetActive = false;
        m_ScopeBudgetEnabled = false;
        m_ScopeBudgetRemaining = 0;
        m_ScopeState = nullptr;
        m_HookCountInterval = 0;
    }

    bool LuaEngine::EnterBudget() {
        if (!m_State) return false;
        if (m_BudgetActive) return false;
        if (m_InstructionBudget == 0 && !m_Profiling && !m_DebugLineHook)
            return false;
        BeginExecution(m_State, m_InstructionBudget);
        return true;
    }

    void LuaEngine::ExitBudget() { EndExecution(m_State, true); }

    void LuaEngine::SetInstructionBudget(uint64_t instructions) {
        m_InstructionBudget = instructions;
    }

    // ── Profiler (U2.4) ──────────────────────────────────────

    void LuaEngine::OnProfileCall(lua_State* L, lua_Debug* ar) {
        if (!m_Profiling || !ar) return;
        lua_Debug info = *ar;
        if (!lua_getinfo(L, "nSl", &info)) return;
        std::string key;
        if (info.name && info.name[0]) {
            key = info.name;
        } else if (info.what && std::string(info.what) == "main") {
            key = "main chunk";
        } else if (info.what && info.what[0] == 'C') {
            key = "[C function]";
        } else {
            key = std::string(info.short_src ? info.short_src : "?") + ":" +
                  std::to_string(info.linedefined);
        }
        std::string source = info.source ? info.source : "";
        if (!source.empty() && source[0] == '@') source.erase(0, 1);
        ProfileFrame frame;
        frame.key = std::move(key);
        frame.source = std::move(source);
        frame.lineDefined = info.linedefined;
        frame.startNs = static_cast<uint64_t>(SteadyNowNs());
        m_ProfileStacks[L].push_back(std::move(frame));
    }

    void LuaEngine::OnProfileReturn(lua_State* L) {
        if (!m_Profiling) return;
        auto it = m_ProfileStacks.find(L);
        if (it == m_ProfileStacks.end() || it->second.empty()) return;
        ProfileFrame frame = std::move(it->second.back());
        it->second.pop_back();
        const uint64_t now = static_cast<uint64_t>(SteadyNowNs());
        const uint64_t totalNs =
            now > frame.startNs ? now - frame.startNs : 0;
        const uint64_t selfNs =
            totalNs > frame.childNanos ? totalNs - frame.childNanos : 0;
        const uint64_t totalInstr =
            frame.selfInstructions + frame.childInstructions;
        ProfileAggregate& aggregate = m_ProfileEntries[frame.key];
        if (aggregate.source.empty() && frame.source != "=[C]") {
            aggregate.source = frame.source;
            aggregate.lineDefined = frame.lineDefined;
        }
        aggregate.calls += 1;
        aggregate.selfInstructions += frame.selfInstructions;
        aggregate.totalInstructions += totalInstr;
        aggregate.selfNanos += selfNs;
        aggregate.totalNanos += totalNs;
        if (!it->second.empty()) {
            it->second.back().childInstructions += totalInstr;
            it->second.back().childNanos += totalNs;
        }
    }

    void LuaEngine::UnwindProfileStack(lua_State* L) {
        if (!L || !m_Profiling) return;
        for (;;) {
            auto it = m_ProfileStacks.find(L);
            if (it == m_ProfileStacks.end() || it->second.empty()) break;
            OnProfileReturn(L);
        }
        m_ProfileStacks.erase(L);
    }

    void LuaEngine::StartProfiling() {
        m_ProfileEntries.clear();
        m_ProfileStacks.clear();
        m_ProfileTotalInstructions = 0;
        m_ProfileTopLevelInstructions = 0;
        m_ProfileStartNs = static_cast<uint64_t>(SteadyNowNs());
        m_ProfileEndNs = 0;
        m_Profiling = true;
    }

    void LuaEngine::StopProfiling() {
        if (m_Profiling) {
            // Close any frames still open on suspended threads.
            std::vector<lua_State*> threads;
            threads.reserve(m_ProfileStacks.size());
            for (const auto& [thread, stack] : m_ProfileStacks) {
                (void)stack;
                threads.push_back(thread);
            }
            for (lua_State* thread : threads) UnwindProfileStack(thread);
            m_ProfileEndNs = static_cast<uint64_t>(SteadyNowNs());
        }
        m_Profiling = false;
    }

    void LuaEngine::ResetProfiling() {
        m_ProfileEntries.clear();
        m_ProfileStacks.clear();
        m_ProfileTotalInstructions = 0;
        m_ProfileTopLevelInstructions = 0;
        m_ProfileStartNs = static_cast<uint64_t>(SteadyNowNs());
        m_ProfileEndNs = 0;
    }

    LuaProfileSnapshot LuaEngine::GetProfileSnapshot() const {
        LuaProfileSnapshot snapshot;
        const uint64_t now = static_cast<uint64_t>(SteadyNowNs());
        const uint64_t start = m_ProfileStartNs;
        const uint64_t end = m_Profiling ? now : m_ProfileEndNs;
        snapshot.elapsedNanos = end > start ? end - start : 0;
        snapshot.totalInstructions =
            m_ProfileTotalInstructions + m_ProfileTopLevelInstructions;
        snapshot.sampleInterval = kProfileSampleInterval;
        snapshot.entries.reserve(m_ProfileEntries.size());
        for (const auto& [function, aggregate] : m_ProfileEntries) {
            LuaProfileEntry entry;
            entry.function = function;
            entry.source = aggregate.source;
            entry.lineDefined = aggregate.lineDefined;
            entry.calls = aggregate.calls;
            entry.selfInstructions = aggregate.selfInstructions;
            entry.totalInstructions = aggregate.totalInstructions;
            entry.selfNanos = aggregate.selfNanos;
            entry.totalNanos = aggregate.totalNanos;
            snapshot.totalCalls += entry.calls;
            snapshot.entries.push_back(std::move(entry));
        }
        std::sort(snapshot.entries.begin(), snapshot.entries.end(),
                  [](const LuaProfileEntry& a, const LuaProfileEntry& b) {
                      if (a.totalInstructions != b.totalInstructions)
                          return a.totalInstructions > b.totalInstructions;
                      if (a.selfNanos != b.selfNanos)
                          return a.selfNanos > b.selfNanos;
                      return a.function < b.function;
                  });
        return snapshot;
    }

    void LuaEngine::EnableSandbox(bool enable) {
        m_SandboxEnabled = enable;
        if (enable && m_State) ApplySandbox();
    }

    void LuaEngine::ResetGlobalState() {
        if (!m_State) return;
        std::vector<int> keyRefs;
        lua_rawgeti(m_State, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
        lua_pushnil(m_State);
        while (lua_next(m_State, -2)) {
            lua_pop(m_State, 1);
            lua_pushvalue(m_State, -1);
            keyRefs.push_back(luaL_ref(m_State, LUA_REGISTRYINDEX));
        }
        lua_pop(m_State, 1);
        lua_rawgeti(m_State, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
        for (const int ref : keyRefs) {
            lua_rawgeti(m_State, LUA_REGISTRYINDEX, ref);
            lua_pushnil(m_State);
            lua_settable(m_State, -3);
            luaL_unref(m_State, LUA_REGISTRYINDEX, ref);
        }
        lua_pop(m_State, 1);
        SetupBaseAPI();
    }

    int LuaEngine::PanicHandler(lua_State* L) {
        const int type = lua_type(L, -1);
        std::string message;
        if (type == LUA_TSTRING || type == LUA_TNUMBER) {
            size_t length = 0;
            const char* text = lua_tolstring(L, -1, &length);
            if (text) message.assign(text, length);
        } else {
            message = std::string("(") + lua_typename(L, type) + ")";
        }
        s_Log.Error("Lua panic: {}", message);
        return 0;
    }

    void LuaEngine::SetupBaseAPI() {
        // Base library is re-opened directly (not via luaL_requiref) because
        // ResetGlobalState wipes the global table itself, which is also the
        // base module table registered under _LOADED["_G"].
        lua_pushcfunction(m_State, luaopen_base);
        lua_pushliteral(m_State, LUA_GNAME);
        lua_call(m_State, 1, 0);

        struct StdLibEntry { const char* name; lua_CFunction open; bool sandboxSafe; };
        static const StdLibEntry kLibs[] = {
            { "package",   luaopen_package,   false },
            { "coroutine", luaopen_coroutine, true  },
            { "table",     luaopen_table,     true  },
            { "io",        luaopen_io,        false },
            { "os",        luaopen_os,        true  },
            { "string",    luaopen_string,    true  },
            { "math",      luaopen_math,      true  },
            { "utf8",      luaopen_utf8,      true  },
            { "debug",     luaopen_debug,     false },
        };
        for (const StdLibEntry& lib : kLibs) {
            if (m_SandboxEnabled && !lib.sandboxSafe) continue;
            luaL_requiref(m_State, lib.name, lib.open, 1);
            lua_pop(m_State, 1);
        }

        lua_register(m_State, "print", LuaPrint);
        lua_register(m_State, "log_error", LuaErrorCFunc);
        SetGlobal("ENGINE_VERSION", 1.0);
        if (!RunString(R"(
            function clamp(v, mn, mx)
                if v < mn then return mn end
                if v > mx then return mx end
                return v
            end
            function lerp(a, b, t) return a + (b - a) * t end
        )")) {
            s_Log.Error("Failed to install Lua helper functions: {}",
                        m_LastError.message);
        }

        if (m_SandboxEnabled) ApplySandbox();
    }

    void LuaEngine::CheckStack(int slots) const {
        if (m_State) lua_checkstack(m_State, slots);
    }
    bool LuaEngine::LoadLuaLibrary(const std::string& p, const std::string& n) {
        return RunFile(p + "/" + n + ".lua");
    }

}}

#else

namespace Engine { namespace Scripting {

    namespace { Logger s_Log("LuaEngine"); }

    LuaEngine::LuaEngine() = default;
    LuaEngine::~LuaEngine() { Shutdown(); }

    bool LuaEngine::Init() {
        s_Log.Warn("Lua support not enabled. Set ENGINE_ENABLE_LUA to enable.");
        return false;
    }
    void LuaEngine::Shutdown() {}
    void LuaEngine::Update(float) {}
    bool LuaEngine::RunFile(const std::string&) { return false; }
    bool LuaEngine::RunString(const std::string&) { return false; }
    bool LuaEngine::RunBuffer(const std::string&, const char*, size_t) { return false; }
    bool LuaEngine::CallFunctionVoid(const std::string&) { return false; }
    bool LuaEngine::CallFunctionVoidWithArg(const std::string&, double) { return false; }
    bool LuaEngine::HasFunction(const std::string&) const { return false; }
    int LuaEngine::CallFunctionInt(const std::string&, int) { return 0; }
    double LuaEngine::CallFunctionDouble(const std::string&, double) { return 0.0; }
    std::string LuaEngine::CallFunctionString(const std::string&, const std::string&) { return ""; }
    void LuaEngine::RegisterFunction(const std::string&, std::function<int(lua_State*)>) {}
    void LuaEngine::RegisterSimpleFunction(const std::string&, std::function<void()>) {}
    void LuaEngine::SetGlobal(const std::string&, int) {}
    void LuaEngine::SetGlobal(const std::string&, double) {}
    void LuaEngine::SetGlobal(const std::string&, const std::string&) {}
    void LuaEngine::SetGlobal(const std::string&, bool) {}
    int LuaEngine::GetGlobalInt(const std::string&, int d) const { return d; }
    double LuaEngine::GetGlobalDouble(const std::string&, double d) const { return d; }
    std::string LuaEngine::GetGlobalString(const std::string&, const std::string& d) const { return d; }
    bool LuaEngine::GetGlobalBool(const std::string&, bool d) const { return d; }
    void LuaEngine::WatchScript(const std::string&, bool) {}
    bool LuaEngine::ReloadScript(const std::string&) { return false; }
    void LuaEngine::ResetGlobalState() {}
    void LuaEngine::SetInstructionBudget(uint64_t) {}
    int LuaEngine::StepGarbageCollection(int) { return -1; }
    void LuaEngine::CollectGarbage() {}
    void LuaEngine::EnableSandbox(bool enable) { m_SandboxEnabled = enable; }
    void LuaEngine::ApplySandbox() {}
    void LuaEngine::DispatchHook(lua_State*, lua_Debug*) {}
    bool LuaEngine::EnterBudget() { return false; }
    void LuaEngine::ExitBudget() {}
    void LuaEngine::BeginExecution(lua_State*, uint64_t) {}
    void LuaEngine::EndExecution(lua_State*, bool) {}
    void LuaEngine::ArmHook(lua_State*) {}
    void LuaEngine::OnProfileCall(lua_State*, lua_Debug*) {}
    void LuaEngine::OnProfileReturn(lua_State*) {}
    void LuaEngine::UnwindProfileStack(lua_State*) {}
    void LuaEngine::StartProfiling() {}
    void LuaEngine::StopProfiling() {}
    void LuaEngine::ResetProfiling() {}
    LuaProfileSnapshot LuaEngine::GetProfileSnapshot() const { return {}; }
    void* LuaEngine::LuaAlloc(void*, void*, size_t, size_t) { return nullptr; }
    LuaError LuaEngine::MemoryQuotaError() const { return LuaError{}; }
    bool LuaEngine::HandleMemoryQuotaFailure(int, bool) { return false; }
    LuaEngine::LuaThreadResumeResult LuaEngine::ResumeThread(
        lua_State*, int, int& outResults, std::string& outError,
        uint64_t) {
        outResults = 0;
        outError = "Lua support is not enabled";
        return LuaThreadResumeResult::Error;
    }
    int LuaEngine::PanicHandler(lua_State*) { return 0; }
    void LuaEngine::SetupBaseAPI() {}
    void LuaEngine::CheckStack(int) const {}
    bool LuaEngine::LoadLuaLibrary(const std::string&, const std::string&) { return false; }

}}

#endif // ENGINE_ENABLE_LUA

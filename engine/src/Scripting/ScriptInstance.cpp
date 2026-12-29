/**
 * @file ScriptInstance.cpp
 * @brief 脚本实例实现 — 生命周期 / 持久状态 / 热重载（Scripting MVP · S3/S4）
 *
 * Reload 的 _PERSIST 保留协议（S4）：
 *   1. 把当前全局 _PERSIST 存入注册表（ref）
 *   2. 重新执行脚本文件
 *   3. 若新代码未定义 _PERSIST -> 从 ref 恢复旧表；若新代码显式定义了
 *      新表 -> 旧表让位（数据迁移由脚本自行负责，MVP 不做深合并）
 *
 * 脚本首载建议写法：`_PERSIST = _PERSIST or {}`
 */

#include "Engine/Scripting/ScriptInstance.h"
#include "Engine/Scripting/LuaEngine.h"
#include "Engine/Scripting/LuaCoroutineScheduler.h"
#include "Engine/Scripting/ScriptAPI.h"
#include "Engine/Scripting/GameplayAPI.h"
#include "Engine/Core/Log.h"

#include <chrono>

extern "C" {
#include <cstdio>
#include <lua.h>
#include <lauxlib.h>
}

namespace Engine {
namespace Scripting {

namespace {
    Logger s_Log("ScriptInstance");

    constexpr const char* kPersistKey = "_PERSIST";

    uint64_t SteadyMicros() {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now().time_since_epoch())
                .count());
    }
}

ScriptInstance::~ScriptInstance() { Shutdown(); }

bool ScriptInstance::IsValid() const {
    return m_Loaded && m_Lua && m_Lua->IsInitialized();
}

bool ScriptInstance::Initialize(const std::string& scriptPath, const Config& config) {
    Shutdown();
    m_LastError.clear();
    m_OnCreateCount.store(0);
    m_OnDestroyCount.store(0);
    m_OnDestroyCalled.store(false);
    m_Profile = ProfileStats{};
    m_HasOnCreate = false;
    m_HasOnUpdate = false;
    m_HasOnFixed = false;
    m_HasOnDestroy = false;

    m_Lua = std::make_unique<LuaEngine>();
    m_Lua->EnableSandbox(config.sandbox);
    m_Lua->SetMemoryLimitBytes(config.memoryLimitBytes);
    if (!m_Lua->Init()) {
        m_LastError = m_Lua->GetLastError().message;
        if (m_LastError.empty()) m_LastError = "Lua engine initialization failed";
        m_Lua->Shutdown();
        m_Lua.reset();
        return false;
    }

    // S2：注册稳定 API 边界（在脚本执行前就位）—— 基础域 + gameplay 三域
    ScriptAPI::RegisterAll(*m_Lua);
    GameplayAPI::RegisterDomains(*m_Lua);

    // S5：指令预算 —— 死循环由 debug hook 中止，pcall 捕获
    m_Lua->SetInstructionBudget(config.instructionBudget);
    m_Lua->SetRandomSeed(config.randomSeed);
    m_GcStepBudgetKb = config.gcStepBudgetKb;

    // U2.3: install the bounded, deterministic coroutine scheduler before the
    // top-level chunk runs so scripts can start managed coroutines in OnCreate.
    m_Coroutines = std::make_unique<LuaCoroutineScheduler>(*m_Lua);
    LuaCoroutineScheduler::Config coroutineConfig;
    coroutineConfig.maxCoroutines = config.maxCoroutines;
    coroutineConfig.maxResumesPerTick = config.maxCoroutineResumesPerTick;
    coroutineConfig.resumeInstructionBudget = config.coroutineResumeBudget;
    if (!m_Coroutines->Install(coroutineConfig)) {
        m_LastError = "failed to install coroutine scheduler";
        m_Coroutines.reset();
        m_Lua->Shutdown();
        m_Lua.reset();
        return false;
    }

    m_Path = scriptPath;
    m_PluginId = config.pluginId;
    m_PluginVersion = config.pluginVersion;
    if (!m_PluginId.empty()) m_Lua->SetGlobal("plugin_id", m_PluginId);
    if (!m_PluginVersion.empty()) {
        m_Lua->SetGlobal("plugin_version", m_PluginVersion);
    }
    if (!m_Lua->RunFile(m_Path)) {
        // Ensure memory quota / instruction budget failures surface the same
        // LastError text that standalone LuaEngine calls report.
        m_LastError = m_Lua->GetLastError().message;
        s_Log.Error("Load failed: {} ({})", m_Path, m_LastError);
        m_Loaded = false;
        m_Coroutines->Shutdown();
        m_Coroutines.reset();
        m_Lua->Shutdown();
        m_Lua.reset();
        return false;
    }

    m_Loaded = true;
    RefreshCallbackCache();

    s_Log.Info("Script loaded: {}", scriptPath);
    return true;
}

void ScriptInstance::RefreshCallbackCache() {
    if (!m_Lua || !m_Lua->IsInitialized()) {
        m_HasOnCreate = false;
        m_HasOnUpdate = false;
        m_HasOnFixed = false;
        m_HasOnDestroy = false;
        return;
    }
    m_HasOnCreate = m_Lua->HasFunction("OnCreate");
    m_HasOnUpdate = m_Lua->HasFunction("OnUpdate");
    m_HasOnFixed = m_Lua->HasFunction("OnFixedUpdate");
    m_HasOnDestroy = m_Lua->HasFunction("OnDestroy");
}

void ScriptInstance::Shutdown() {
    if (m_Loaded) OnDestroy();
    m_Loaded = false;
    if (m_Coroutines) {
        m_Coroutines->Shutdown();
        m_Coroutines.reset();
    }
    if (m_Lua) m_Lua->Shutdown();
    m_Lua.reset();
}

bool ScriptInstance::OnCreate() {
    if (!IsValid()) return false;
    if (!m_HasOnCreate) return true;
    m_OnCreateCount.fetch_add(1);
    const uint64_t started = SteadyMicros();
    const bool ok = m_Lua->CallFunctionVoid("OnCreate");
    const uint64_t elapsed = SteadyMicros() - started;
    m_Profile.createCalls++;
    m_Profile.createMicros += elapsed;
    m_Profile.lastCreateMicros = elapsed;
    if (!ok) {
        m_LastError = m_Lua->GetLastError().message;
        s_Log.Error("OnCreate: {}", m_LastError);
        return false;
    }
    return true;
}

bool ScriptInstance::OnUpdate(float dt) {
    if (!IsValid()) return false;
    const uint64_t allocatedStart = m_Lua->GetTotalAllocatedBytes();
    const uint64_t instructionsStart =
        m_Lua->GetProfiledInstructionCount();
    if (m_HasOnUpdate) {
        const uint64_t started = SteadyMicros();
        const bool ok = m_Lua->CallFunctionVoidWithArg("OnUpdate", dt);
        const uint64_t elapsed = SteadyMicros() - started;
        m_Profile.updateCalls++;
        m_Profile.updateMicros += elapsed;
        m_Profile.lastUpdateMicros = elapsed;
        if (!ok) {
            m_LastError = m_Lua->GetLastError().message;
            s_Log.Error("OnUpdate: {}", m_LastError);
            return false;
        }
    }
    if (m_Coroutines) m_Coroutines->Tick(dt);
    if (m_Lua && m_GcStepBudgetKb > 0) {
        m_Lua->StepGarbageCollection(m_GcStepBudgetKb);
    }
    m_Profile.lastFrameAllocatedBytes =
        m_Lua->GetTotalAllocatedBytes() - allocatedStart;
    m_Profile.lastFrameInstructions =
        m_Lua->GetProfiledInstructionCount() - instructionsStart;
    return true;
}

bool ScriptInstance::OnFixedUpdate(float fixedDt) {
    if (!IsValid()) return false;
    if (m_HasOnFixed) {
        const uint64_t started = SteadyMicros();
        const bool ok = m_Lua->CallFunctionVoidWithArg("OnFixedUpdate", fixedDt);
        const uint64_t elapsed = SteadyMicros() - started;
        m_Profile.fixedUpdateCalls++;
        m_Profile.fixedUpdateMicros += elapsed;
        m_Profile.lastFixedUpdateMicros = elapsed;
        if (!ok) {
            m_LastError = m_Lua->GetLastError().message;
            s_Log.Error("OnFixedUpdate: {}", m_LastError);
            return false;
        }
    }
    if (m_Coroutines) m_Coroutines->AdvanceFixedStep(1);
    return true;
}

void ScriptInstance::OnDestroy() {
    if (!m_Lua || !m_Lua->IsInitialized()) return;
    if (m_OnDestroyCalled.exchange(true)) return;
    const uint64_t started = SteadyMicros();
    if (m_HasOnDestroy) {
        m_OnDestroyCount.fetch_add(1);
        m_Profile.destroyCalls++;
    }
    const bool ok = m_Lua->CallFunctionVoid("OnDestroy");
    const uint64_t elapsed = SteadyMicros() - started;
    if (m_HasOnDestroy) {
        m_Profile.destroyMicros += elapsed;
        m_Profile.lastDestroyMicros = elapsed;
    }
    if (!ok) {
        m_LastError = m_Lua->GetLastError().message;
        s_Log.Debug("OnDestroy: {}", m_LastError);
    }
}

ScriptInstance::ProfileStats ScriptInstance::GetProfileStats() const {
    ProfileStats stats = m_Profile;
    if (m_Lua) {
        stats.totalAllocatedBytes = m_Lua->GetTotalAllocatedBytes();
        stats.memoryUsedBytes = m_Lua->GetMemoryUsedBytes();
        stats.peakMemoryBytes = m_Lua->GetPeakMemoryBytes();
        stats.gcSteps = m_Lua->GetGcStepCount();
    }
    return stats;
}

void ScriptInstance::StartProfiling() {
    if (m_Lua) {
        m_Lua->StartProfiling();
        m_Profile = ProfileStats{};
    }
}

void ScriptInstance::StopProfiling() {
    if (m_Lua) m_Lua->StopProfiling();
}

bool ScriptInstance::IsProfiling() const {
    return m_Lua && m_Lua->IsProfiling();
}

bool ScriptInstance::Execute(const std::string& luaCode) {
    if (!IsValid()) {
        m_LastError = "script instance is not valid";
        return false;
    }
    const bool ok = m_Lua->RunString(luaCode);
    if (ok) {
        m_LastError.clear();
        RefreshCallbackCache();
    } else {
        m_LastError = m_Lua->GetLastError().message;
    }
    return ok;
}

bool ScriptInstance::Reload() {
    if (!IsValid() || m_Path.empty()) return false;
    lua_State* L = m_Lua->GetState();

    // ── S4 step1: 暂存旧 _PERSIST 到注册表 ──
    lua_getglobal(L, kPersistKey);
    const int persistRef = luaL_ref(L, LUA_REGISTRYINDEX);   // 弹出并存引用

    // U2.3: old coroutine threads reference pre-reload closures; drop them
    // before wiping globals so they can never resume stale bytecode.
    if (m_Coroutines) m_Coroutines->Clear();

    // ── S4 step2: 清空瞬态全局（干净重建语义）并恢复基础环境 + API 边界 ──
    m_Lua->ResetGlobalState();
    ScriptAPI::RegisterAll(*m_Lua);
    GameplayAPI::RegisterDomains(*m_Lua);
    if (m_Coroutines) m_Coroutines->Install(m_Coroutines->GetConfig());
    if (!m_PluginId.empty()) m_Lua->SetGlobal("plugin_id", m_PluginId);
    if (!m_PluginVersion.empty()) {
        m_Lua->SetGlobal("plugin_version", m_PluginVersion);
    }

    // ── S4 step3: 在执行新代码【前】恢复持久表 ──
    //     使脚本文档化的 `_PERSIST = _PERSIST or {}` 首载/热载兼容模式自然成立：
    //     新代码读到旧数据继续累积；首载时为空表从零开始。
    lua_rawgeti(L, LUA_REGISTRYINDEX, persistRef);
    lua_setglobal(L, kPersistKey);
    luaL_unref(L, LUA_REGISTRYINDEX, persistRef);

    // ── S4 step4: 执行新代码 ──
    const bool ok = m_Lua->RunFile(m_Path);
    if (!ok) {
        m_LastError = m_Lua->GetLastError().message;
        s_Log.Error("Reload failed: {} ({})", m_Path, m_LastError);
        // Fail closed: never leave a half-reset VM marked valid.
        m_Loaded = false;
        if (m_Coroutines) {
            m_Coroutines->Shutdown();
            m_Coroutines.reset();
        }
        m_Lua->Shutdown();
        m_Lua.reset();
        RefreshCallbackCache();
        return false;
    }

    m_LastError.clear();
    RefreshCallbackCache();

    s_Log.Info("Script reloaded (persist preserved): {}", m_Path);
    return true;
}

}} // namespace Scripting

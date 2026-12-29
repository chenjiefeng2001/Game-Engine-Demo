#pragma once

/**
 * @file LuaScriptPluginHost.h
 * @brief Hot-reloadable Lua script plugin host (U3.3b).
 *
 * Script plugins are plugins/<dir>/plugin.json with `"kind":"script"` and a
 * plugin-local `.lua` entry. Each plugin runs in its own hardened ScriptInstance
 * (sandbox, instruction/memory quota, incremental GC, deterministic seed and
 * coroutine scheduler quotas) and supports enable / disable,
 * OnCreate/OnUpdate/OnFixedUpdate/OnDestroy lifecycle and hot reload with
 * _PERSIST state preserved. Config mirrors ScriptInstance::Config so plugin
 * hosts do not silently drop runtime limits.
 */

#include "Engine/Scripting/PluginSystem.h"
#include "Engine/Scripting/ScriptInstance.h"

#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace Engine { namespace Scripting {

    class LuaScriptPluginHost {
    public:
        struct Config {
            size_t memoryLimitBytes = 16ull * 1024ull * 1024ull;
            uint64_t instructionBudget = 1000000ull;
            bool sandbox = true;
            int gcStepBudgetKb = 16;
            uint32_t maxCoroutines = 32;
            uint64_t randomSeed = 0x9E3779B97F4A7C15ull;
            uint32_t maxCoroutineResumesPerTick = 64;
            uint64_t coroutineResumeBudget = 0;
        };

        struct ScriptPluginRecord {
            Engine::Plugin::PluginRecord record;
            bool enabled = true;
            bool running = false;
            uint64_t updateCalls = 0;
            uint64_t reloadCount = 0;
        };

        LuaScriptPluginHost();
        explicit LuaScriptPluginHost(const Config& config);
        ~LuaScriptPluginHost();

        LuaScriptPluginHost(const LuaScriptPluginHost&) = delete;
        LuaScriptPluginHost& operator=(const LuaScriptPluginHost&) = delete;

        /// Scans plugin subdirectories for kind=script manifests, validates the
        /// dependency DAG and loads plugins in topological order. IDs reserved
        /// by another plugin kind are rejected as duplicate plugin ids.
        void LoadFromDirectory(
            const std::string& directory,
            const std::set<std::string>& reservedPluginIds = {});

        /// Reloads the plugin Lua file while preserving _PERSIST state.
        bool ReloadPlugin(const std::string& id, std::string* error = nullptr);

        /// Starts/stops a loaded script plugin without removing its record.
        bool SetEnabled(const std::string& id, bool enabled,
                        std::string* error = nullptr);

        /// Calls OnUpdate(dt) on every enabled running plugin; errors are
        /// isolated per plugin and recorded in the plugin diagnostic.
        void Update(float dt);
        void UpdateFixed(float fixedDt);

        void Shutdown();

        std::vector<ScriptPluginRecord> GetRecords() const;
        ScriptPluginRecord* FindRecord(const std::string& id);
        ScriptInstance* GetInstance(const std::string& id);
        bool WriteReportJson(const std::string& path,
                             std::string* error = nullptr) const;

    private:
        struct Entry {
            ScriptPluginRecord record;
            ScriptInstance instance;
        };

        bool StartEntry(Entry& entry, std::string* error);
        void StopEntry(Entry& entry);
        Entry* FindEntryLocked(const std::string& id);

        Config m_Config;
        std::vector<std::unique_ptr<Entry>> m_Entries;
        std::unordered_map<std::string, size_t> m_ById;
        mutable std::recursive_mutex m_Mutex;
        int m_LoadOrder = 0;
    };

}} // namespace Engine::Scripting

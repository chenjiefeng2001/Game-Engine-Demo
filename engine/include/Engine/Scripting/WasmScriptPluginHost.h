#pragma once

/**
 * @file WasmScriptPluginHost.h
 * @brief Hot-reloadable WASM script plugin host.
 *
 * WASM plugins use plugins/<dir>/plugin.json with `"kind":"wasm"` and a
 * plugin-local `.wasm` entry. Each plugin runs in an isolated hardened
 * WasmScriptInstance (memory/instruction quotas, explicit `nova` gameplay
 * imports), supports dependency DAG ordering, enable/disable, lifecycle calls,
 * reload and report JSON generation. Config forwards the same runtime
 * knobs as WasmConfig (deterministic random seed and opt-in WASI file/network
 * policy) so plugin hosts do not silently drop hardening settings.
 */

#include "Engine/Scripting/PluginSystem.h"
#include "Engine/Wasm/WasmScriptInstance.h"

#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace Engine { namespace Scripting {

    class WasmScriptPluginHost {
    public:
        struct Config {
            size_t memoryLimitBytes = 16ull * 1024ull * 1024ull;
            uint64_t instructionFuel = 1000000ull;
            uint32_t stackBytes = 64u * 1024u;
            size_t maxModuleBytes = 4ull * 1024ull * 1024ull;
            uint64_t randomSeed = 0x9E3779B97F4A7C15ull;
            bool enableWasi = false;
            std::string wasiPreopenDir;
            bool enableWasiNetwork = false;
            std::vector<std::string> wasiAddrPool;
            std::vector<std::string> wasiNsLookup;
        };

        struct ScriptPluginRecord {
            Engine::Plugin::PluginRecord record;
            bool enabled = true;
            bool running = false;
            uint64_t updateCalls = 0;
            uint64_t reloadCount = 0;
        };

        WasmScriptPluginHost();
        explicit WasmScriptPluginHost(const Config& config);
        ~WasmScriptPluginHost();

        WasmScriptPluginHost(const WasmScriptPluginHost&) = delete;
        WasmScriptPluginHost& operator=(const WasmScriptPluginHost&) = delete;

        void LoadFromDirectory(
            const std::string& directory,
            const std::set<std::string>& reservedPluginIds = {});
        bool ReloadPlugin(const std::string& id, std::string* error = nullptr);
        bool SetEnabled(const std::string& id, bool enabled,
                        std::string* error = nullptr);
        void Update(float dt);
        void UpdateFixed(float fixedDt);
        void Shutdown();

        std::vector<ScriptPluginRecord> GetRecords() const;
        ScriptPluginRecord* FindRecord(const std::string& id);
        Engine::Wasm::WasmScriptInstance* GetInstance(const std::string& id);
        bool WriteReportJson(const std::string& path,
                             std::string* error = nullptr) const;

    private:
        struct Entry {
            ScriptPluginRecord record;
            Engine::Wasm::WasmScriptInstance instance;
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

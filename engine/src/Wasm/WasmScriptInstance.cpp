#include "Engine/Wasm/WasmScriptInstance.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <vector>

namespace Engine { namespace Wasm {

    WasmScriptInstance::WasmScriptInstance() = default;

    WasmScriptInstance::~WasmScriptInstance() { Shutdown(); }

    bool WasmScriptInstance::Initialize(const std::string& scriptPath,
                                        const Config& config) {
        Shutdown();
        m_Config = config;
        m_Path = scriptPath;
        m_LastError.clear();
        m_OnCreateCount.store(0, std::memory_order_relaxed);
        m_OnDestroyCount.store(0, std::memory_order_relaxed);

        WasmConfig runtimeConfig;
        runtimeConfig.memoryLimitBytes = config.memoryLimitBytes;
        runtimeConfig.instructionFuel = config.instructionFuel;
        runtimeConfig.stackBytes = config.stackBytes;
        runtimeConfig.maxModuleBytes = config.maxModuleBytes;
        runtimeConfig.randomSeed = config.randomSeed;
        runtimeConfig.pluginId = config.pluginId;
        runtimeConfig.pluginVersion = config.pluginVersion;
        runtimeConfig.enableWasi = config.enableWasi;
        runtimeConfig.wasiPreopenDir = config.wasiPreopenDir;
        runtimeConfig.enableWasiNetwork = config.enableWasiNetwork;
        runtimeConfig.wasiAddrPool = config.wasiAddrPool;
        runtimeConfig.wasiNsLookup = config.wasiNsLookup;
        m_Runtime = std::make_unique<WasmRuntime>(runtimeConfig);

        if (!LoadFile()) {
            Shutdown();
            return false;
        }

        m_Loaded = true;
        m_HasOnCreate = m_Runtime->HasExport("OnCreate");
        m_HasOnUpdate = m_Runtime->HasExport("OnUpdate");
        m_HasOnFixed = m_Runtime->HasExport("OnFixedUpdate");
        m_HasOnDestroy = m_Runtime->HasExport("OnDestroy");
        return true;
    }

    bool WasmScriptInstance::Initialize(const std::string& scriptPath) {
        return Initialize(scriptPath, Config{});
    }

    bool WasmScriptInstance::LoadFile() {
        if (!m_Runtime) {
            m_LastError = "wasm runtime is not initialized";
            return false;
        }
        std::ifstream stream(m_Path, std::ios::binary);
        if (!stream) {
            m_LastError = "cannot open wasm script: " + m_Path;
            return false;
        }
        stream.seekg(0, std::ios::end);
        const auto end = stream.tellg();
        if (end < 0) {
            m_LastError = "cannot determine wasm script size: " + m_Path;
            return false;
        }
        const auto size = static_cast<uint64_t>(end);
        if (size > m_Config.maxModuleBytes) {
            m_LastError = "wasm script exceeds maxModuleBytes";
            return false;
        }
        stream.seekg(0, std::ios::beg);
        std::vector<uint8_t> bytes(static_cast<size_t>(size));
        if (size > 0) {
            stream.read(reinterpret_cast<char*>(bytes.data()),
                        static_cast<std::streamsize>(size));
            if (!stream) {
                m_LastError = "failed to read wasm script: " + m_Path;
                return false;
            }
        }
        std::string error;
        const auto status = m_Runtime->Load(bytes, &error);
        if (status != WasmStatus::Ok) {
            m_LastError = std::string("wasm load failed (") +
                          WasmStatusName(status) + "): " + error;
            return false;
        }
        return true;
    }

    void WasmScriptInstance::Shutdown() {
        if (m_Loaded)
            OnDestroy();
        if (m_Runtime) {
            m_Runtime->Unload();
            m_Runtime.reset();
        }
        m_Loaded = false;
        m_HasOnCreate = false;
        m_HasOnUpdate = false;
        m_HasOnFixed = false;
        m_HasOnDestroy = false;
        m_OnDestroyCalled = false;
    }

    bool WasmScriptInstance::Invoke(const char* exportName,
                                    std::initializer_list<int32_t> args,
                                    bool required) {
        if (!m_Loaded || !m_Runtime || !m_Runtime->IsLoaded()) {
            m_LastError = "wasm script is not loaded";
            return false;
        }
        if (!m_Runtime->HasExport(exportName)) {
            if (required) {
                m_LastError = std::string("missing wasm export: ") + exportName;
                return false;
            }
            return true;
        }
        const auto result = m_Runtime->CallI32(exportName, args);
        if (!result.Ok()) {
            m_LastError = std::string(exportName) + ": " +
                          WasmStatusName(result.status) +
                          (result.error.empty() ? "" : " (" + result.error + ")");
            return false;
        }
        if (required && result.returnValue != 0) {
            m_LastError = std::string(exportName) + " returned " +
                          std::to_string(result.returnValue);
            return false;
        }
        return true;
    }

    bool WasmScriptInstance::OnCreate() {
        if (!m_Loaded) {
            m_LastError = "wasm script is not loaded";
            return false;
        }
        if (!m_HasOnCreate) return true;
        if (!Invoke("OnCreate", {}, true)) return false;
        m_OnCreateCount.fetch_add(1, std::memory_order_relaxed);
        return true;
    }

    bool WasmScriptInstance::OnUpdate(float dt) {
        if (!m_Loaded) {
            m_LastError = "wasm script is not loaded";
            return false;
        }
        if (!std::isfinite(dt) || dt < 0.0f) {
            m_LastError = "invalid OnUpdate delta";
            return false;
        }
        // Missing OnUpdate is a successful no-op, matching the Lua
        // ScriptInstance contract; only declared exports are invoked.
        if (!m_HasOnUpdate) return true;
        const double micros = std::round(static_cast<double>(dt) * 1e6);
        const int32_t dtMicros = static_cast<int32_t>(std::clamp(
            micros, 0.0, static_cast<double>(std::numeric_limits<int32_t>::max())));
        return Invoke("OnUpdate", {dtMicros}, true);
    }

    bool WasmScriptInstance::OnFixedUpdate(float fixedDt) {
        if (!m_Loaded) {
            m_LastError = "wasm script is not loaded";
            return false;
        }
        if (!std::isfinite(fixedDt) || fixedDt < 0.0f) {
            m_LastError = "invalid OnFixedUpdate delta";
            return false;
        }
        // Missing OnFixedUpdate is a successful no-op, matching the Lua
        // ScriptInstance contract; only declared exports are invoked.
        if (!m_HasOnFixed) return true;
        const double micros = std::round(static_cast<double>(fixedDt) * 1e6);
        const int32_t dtMicros = static_cast<int32_t>(std::clamp(
            micros, 0.0, static_cast<double>(std::numeric_limits<int32_t>::max())));
        return Invoke("OnFixedUpdate", {dtMicros}, true);
    }

    void WasmScriptInstance::OnDestroy() {
        if (!m_Loaded || m_OnDestroyCalled) return;
        m_OnDestroyCalled = true;
        if (!m_HasOnDestroy) return;
        m_OnDestroyCount.fetch_add(1, std::memory_order_relaxed);
        (void)Invoke("OnDestroy", {}, true);
    }

    bool WasmScriptInstance::Reload() {
        if (m_Path.empty()) {
            m_LastError = "wasm script path is empty";
            return false;
        }
        return Initialize(m_Path, m_Config);
    }

    bool WasmScriptInstance::IsValid() const {
        return m_Loaded && m_Runtime && m_Runtime->IsLoaded();
    }

}} // namespace Engine::Wasm

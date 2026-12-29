#pragma once

/**
 * @file WasmScriptInstance.h
 * @brief Hardened WASM scene-script instance (lifecycle + Gameplay host ABI).
 *
 * Optional guest exports (all return i32; 0 = success, non-zero = error):
 *   OnCreate() -> i32
 *   OnUpdate(dt_micros: i32) -> i32
 *   OnFixedUpdate(dt_micros: i32) -> i32
 *   OnDestroy() -> i32 (return value ignored)
 * A missing export is a successful no-op: a module may declare only
 * OnFixedUpdate without OnCreate/OnUpdate and still load.
 *
 * Host imports are the explicit `nova` allowlist exposed by WasmRuntime:
 * `entity_find/spawn/destroy`, `transform_get/set_position`, rotation, scale,
 * `transform_translate`, `component_add/has/get/remove`,
 * `component_property_kind`, `component_get/set_number`,
 * `component_get/set_bool`, `component_get/set_string`, `log`, `log_warn`,
 * `log_error`, `ui_text`, `time_now_micros` (i64), `random_u32`,
 * `api_version_tenths` (21 for API Contract 2.1), `plugin_info(field,index)`
 * (field 0=id, 1=version; index<0 returns byte length, else byte value or -1),
 * `input_is_down`. On 64-bit x64/AArch64 builds compiled with
 * `NOVA_WASM_HOST_FLOAT_ABI` (WAMR upstream assembly trampoline: MASM on
 * MSVC Windows, GAS on SysV/AArch64), the explicit allowlist also exposes
 * floating point arguments/returns: `time_now_seconds_f64() -> f64`,
 * `random_f64() -> f64`, `random_f32() -> f32`,
 * `transform_translate_f64(handle, dx, dy, dz) -> i32`,
 * `transform_translate_f32(handle, dx, dy, dz) -> i32` (finite values only).
 * Component handles are entity-scoped and invalidated by component removal or
 * entity destruction. `component_get_number` writes an 8-byte IEEE-754 double
 * into the guest buffer; `component_get_bool` writes a 4-byte i32 (0/1);
 * `component_get_string` writes a NUL-terminated UTF-8 string truncated to the
 * supplied buffer and returns the full byte length (-1 on failure). Number
 * setters read an 8-byte finite double from guest memory. Every call receives
 * a fresh Fuel quota and linear memory is capped by Config::memoryLimitBytes.
 *
 * WASI preview1 is opt-in via Config::enableWasi (file access is restricted
 * to wasiPreopenDir). Socket imports additionally require
 * Config::enableWasiNetwork and must match wasiAddrPool (host names also need
 * wasiNsLookup); all other imports fail at load time.
 */

#include "Engine/Wasm/WasmRuntime.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

namespace Engine { namespace Wasm {

    class WasmScriptInstance {
    public:
        struct Config {
            size_t memoryLimitBytes = 16ull * 1024ull * 1024ull;
            uint64_t instructionFuel = 1000000ull;
            uint32_t stackBytes = 64u * 1024u;
            size_t maxModuleBytes = 4ull * 1024ull * 1024ull;
            uint64_t randomSeed = 0x9E3779B97F4A7C15ull;
            std::string pluginId;
            std::string pluginVersion;
            bool enableWasi = false;
            std::string wasiPreopenDir;
            bool enableWasiNetwork = false;
            std::vector<std::string> wasiAddrPool;
            std::vector<std::string> wasiNsLookup;
        };

        WasmScriptInstance();
        ~WasmScriptInstance();

        WasmScriptInstance(const WasmScriptInstance&) = delete;
        WasmScriptInstance& operator=(const WasmScriptInstance&) = delete;

        bool Initialize(const std::string& scriptPath, const Config& config);
        bool Initialize(const std::string& scriptPath);
        void Shutdown();

        bool OnCreate();
        bool OnUpdate(float dt);
        bool OnFixedUpdate(float fixedDt);
        void OnDestroy();

        /// Re-reads the same script path into a fresh instance (no Lua
        /// _PERSIST equivalent; linear memory is intentionally not retained).
        bool Reload();

        bool IsValid() const;
        bool HasOnUpdate() const { return m_HasOnUpdate; }
        const std::string& GetPath() const { return m_Path; }
        const std::string& GetLastError() const { return m_LastError; }
        const Config& GetConfig() const { return m_Config; }
        WasmRuntime* GetRuntime() const { return m_Runtime.get(); }
        uint32_t GetOnCreateCount() const { return m_OnCreateCount.load(); }
        uint32_t GetOnDestroyCount() const { return m_OnDestroyCount.load(); }

    private:
        bool Invoke(const char* exportName, std::initializer_list<int32_t> args,
                    bool required);
        bool LoadFile();

        std::unique_ptr<WasmRuntime> m_Runtime;
        Config m_Config;
        std::string m_Path;
        std::string m_LastError;
        bool m_Loaded = false;
        bool m_HasOnCreate = false;
        bool m_HasOnUpdate = false;
        bool m_HasOnFixed = false;
        bool m_HasOnDestroy = false;
        bool m_OnDestroyCalled = false;
        std::atomic<uint32_t> m_OnCreateCount{0};
        std::atomic<uint32_t> m_OnDestroyCount{0};
    };

}} // namespace Engine::Wasm

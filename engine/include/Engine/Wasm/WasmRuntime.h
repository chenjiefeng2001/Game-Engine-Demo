#pragma once

/**
 * @file WasmRuntime.h
 * @brief Minimal hardened WAMR host boundary (U3.2).
 *
 * One instance owns at most one loaded wasm module and one linear-memory
 * instance. Every host -> guest call gets a fresh instruction fuel budget;
 * linear memory is capped by memoryLimitBytes (64 KiB page granularity).
 * Host imports are limited to the explicit `nova` allowlist registered by this
 * runtime; WASI preview1 imports are rejected unless the caller opts in via
 * WasmConfig::enableWasi, and file access is restricted to wasiPreopenDir.
 * WASI socket imports additionally require enableWasiNetwork plus matching
 * wasiAddrPool / wasiNsLookup entries. libc-builtin imports remain disabled
 * at build time and fail closed.
 */

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Engine { namespace Wasm {

    enum class WasmStatus : uint8_t {
        Ok = 0,
        InvalidArgument,
        RuntimeUnavailable,
        LoadFailed,
        InstantiateFailed,
        MemoryLimitExceeded,
        FunctionNotFound,
        InvalidSignature,
        Trap,
        FuelExceeded,
        InvalidState,
    };

    const char* WasmStatusName(WasmStatus status) noexcept;

    struct WasmConfig {
        /// Hard linear-memory cap. Effective max pages = floor(bytes / 64 KiB).
        size_t memoryLimitBytes = 16ull * 1024ull * 1024ull;
        /// Per-call instruction fuel (1 .. 2,000,000,000).
        uint64_t instructionFuel = 1000000ull;
        /// Guest operand stack allocated for each execution environment.
        uint32_t stackBytes = 64u * 1024u;
        /// Module binary size cap.
        size_t maxModuleBytes = 4ull * 1024ull * 1024ull;
        /// Deterministic SplitMix64 seed for the `nova.random_u32` host import.
        /// Reset on every successful module load.
        uint64_t randomSeed = 0x9E3779B97F4A7C15ull;
        /// Optional script-plugin metadata exposed to `nova.plugin_info`.
        std::string pluginId;
        std::string pluginVersion;
        /// Opt-in WASI preview1 support. When true only
        /// `wasi_snapshot_preview1` imports are accepted alongside `nova`;
        /// file access is limited to wasiPreopenDir (when non-empty).
        bool enableWasi = false;
        std::string wasiPreopenDir;
        /// Opt-in WASI socket imports. Endpoints must match wasiAddrPool
        /// ("ADDRESS/MASK" entries); host names additionally require
        /// wasiNsLookup entries. Empty lists deny all endpoints.
        bool enableWasiNetwork = false;
        std::vector<std::string> wasiAddrPool;
        std::vector<std::string> wasiNsLookup;
    };

    struct WasmCallResult {
        WasmStatus status = WasmStatus::Ok;
        std::string error;
        int32_t returnValue = 0;
        uint64_t fuelConsumed = 0;

        bool Ok() const noexcept { return status == WasmStatus::Ok; }
    };

    class WasmRuntime {
    public:
        explicit WasmRuntime(const WasmConfig& config = WasmConfig{});
        ~WasmRuntime();

        WasmRuntime(const WasmRuntime&) = delete;
        WasmRuntime& operator=(const WasmRuntime&) = delete;

        /// Validates and loads/instantiates a wasm binary. Any previously
        /// loaded module is unloaded first; failure leaves the runtime unloaded.
        WasmStatus LoadBytes(const uint8_t* bytes, size_t size,
                             std::string* error = nullptr);
        WasmStatus Load(const std::vector<uint8_t>& bytes,
                        std::string* error = nullptr);

        void Unload();
        bool IsLoaded() const noexcept;
        bool HasExport(std::string_view exportName) const noexcept;

        /// Calls an exported function whose parameters and optional single
        /// result are all i32. Fuel is charged per call.
        WasmCallResult CallI32(std::string_view exportName,
                               std::span<const int32_t> args = {});
        WasmCallResult CallI32(std::string_view exportName,
                               std::initializer_list<int32_t> args);

        uint64_t MemorySizeBytes() const noexcept;
        uint32_t MemoryPages() const noexcept;

        bool ReadMemory(uint32_t offset, void* dst, size_t size,
                        std::string* error = nullptr) const;
        bool WriteMemory(uint32_t offset, const void* src, size_t size,
                         std::string* error = nullptr);

        const WasmConfig& Config() const noexcept;
        uint64_t TotalFuelConsumed() const noexcept;
        uint64_t HostCallCount() const noexcept;

        /// Process-wide diagnostics for resource-lifecycle/leak tests.
        static uint64_t LiveInstanceCount() noexcept;
        static uint64_t LiveModuleCount() noexcept;
        static uint64_t RuntimeAllocationCount() noexcept;
        static uint64_t RuntimeAllocatedBytes() noexcept;
        static uint64_t LiveLinearMemoryBytes() noexcept;
        static const char* EngineVersion() noexcept;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_Impl;
    };

    /// Fixed-size pool of independent WasmRuntime instances loaded from the
    /// same module bytes. Leases are exclusive; callers may execute isolated
    /// modules concurrently on different instances. Gameplay host imports share
    /// the process-wide GameplayAPI scene and remain caller-serialized.
    class WasmRuntimePool {
        struct Impl;
    public:
        struct Config {
            WasmConfig runtime;
            size_t instanceCount = 4;
        };

        class Lease {
        public:
            Lease() noexcept = default;
            ~Lease();
            Lease(Lease&& other) noexcept;
            Lease& operator=(Lease&& other) noexcept;
            Lease(const Lease&) = delete;
            Lease& operator=(const Lease&) = delete;

            explicit operator bool() const noexcept;
            WasmRuntime* Get() const noexcept;
            WasmRuntime* operator->() const noexcept;
            WasmRuntime& operator*() const noexcept;
            void Reset() noexcept;

        private:
            friend class WasmRuntimePool;
            Lease(std::shared_ptr<Impl> impl, size_t index,
                  WasmRuntime* runtime) noexcept;
            std::shared_ptr<Impl> m_Impl;
            size_t m_Index = 0;
            WasmRuntime* m_Runtime = nullptr;
        };

        WasmRuntimePool();
        explicit WasmRuntimePool(const Config& config);
        ~WasmRuntimePool();

        WasmRuntimePool(const WasmRuntimePool&) = delete;
        WasmRuntimePool& operator=(const WasmRuntimePool&) = delete;

        WasmStatus LoadBytes(const uint8_t* bytes, size_t size,
                             std::string* error = nullptr);
        WasmStatus Load(const std::vector<uint8_t>& bytes,
                        std::string* error = nullptr);
        void Unload();
        bool IsLoaded() const noexcept;
        size_t InstanceCount() const noexcept;
        size_t AvailableCount() const noexcept;
        const Config& GetConfig() const noexcept;

        /// Blocks until an instance is free; returns an empty lease when the
        /// pool is not loaded or instanceCount is invalid.
        Lease Acquire();
        /// Non-blocking acquire; returns an empty lease when all are busy.
        Lease TryAcquire();
        WasmCallResult CallI32(std::string_view exportName,
                               std::span<const int32_t> args = {});
        WasmCallResult CallI32(std::string_view exportName,
                               std::initializer_list<int32_t> args);

    private:
        std::shared_ptr<Impl> m_Impl;
    };

}} // namespace Engine::Wasm

#include "Engine/Wasm/WasmRuntime.h"

#include "Engine/Core/Log.h"
#include "Engine/Scripting/GameplayAPI.h"
#include "Engine/Scripting/ScriptAPI.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <new>

// The vendored WAMR library is linked statically; suppress dllimport on the
// public API declarations for this translation unit.
#define WASM_RUNTIME_API_EXTERN
extern "C" {
#include <wasm_export.h>
}

namespace Engine { namespace Wasm {

    namespace {

        constexpr uint64_t kPageBytes = 64ull * 1024ull;
        constexpr uint64_t kMaxFuel = 2000000000ull;
        constexpr uint64_t kAllocMagic = 0x4E4F56415741534Dull; // NOVAWASM

        std::atomic<uint64_t> g_LiveInstances{0};
        std::atomic<uint64_t> g_LiveModules{0};
        std::atomic<uint64_t> g_TotalModulesLoaded{0};
        std::atomic<uint64_t> g_LiveRuntimeAllocations{0};
        std::atomic<uint64_t> g_LiveRuntimeAllocatedBytes{0};
        std::atomic<uint64_t> g_LiveLinearMemoryBytes{0};

        struct alignas(std::max_align_t) AllocationHeader {
            uint64_t magic;
            uint64_t size;
            uint32_t usage;
            uint32_t padding;
        };

        void TrackAllocation(mem_alloc_usage_t usage, uint64_t size) {
            g_LiveRuntimeAllocations.fetch_add(1, std::memory_order_relaxed);
            g_LiveRuntimeAllocatedBytes.fetch_add(size,
                                                  std::memory_order_relaxed);
            if (usage == Alloc_For_LinearMemory) {
                g_LiveLinearMemoryBytes.fetch_add(size,
                                                  std::memory_order_relaxed);
            }
        }

        void UntrackAllocation(mem_alloc_usage_t usage, uint64_t size) {
            g_LiveRuntimeAllocations.fetch_sub(1, std::memory_order_relaxed);
            g_LiveRuntimeAllocatedBytes.fetch_sub(size,
                                                  std::memory_order_relaxed);
            if (usage == Alloc_For_LinearMemory) {
                g_LiveLinearMemoryBytes.fetch_sub(size,
                                                  std::memory_order_relaxed);
            }
        }

        void* NovaWasmMalloc(mem_alloc_usage_t usage, unsigned int size) {
            if (static_cast<size_t>(size) >
                std::numeric_limits<size_t>::max() -
                    sizeof(AllocationHeader)) {
                return nullptr;
            }
            auto* header = static_cast<AllocationHeader*>(
                std::malloc(sizeof(AllocationHeader) + size));
            if (!header) return nullptr;
            header->magic = kAllocMagic;
            header->size = size;
            header->usage = static_cast<uint32_t>(usage);
            header->padding = 0;
            std::memset(header + 1, 0, size);
            TrackAllocation(usage, size);
            return header + 1;
        }

        void NovaWasmFree(mem_alloc_usage_t usage, void* ptr) {
            if (!ptr) return;
            auto* header =
                static_cast<AllocationHeader*>(ptr) - 1;
            if (header->magic != kAllocMagic) {
                std::free(ptr);
                return;
            }
            header->magic = 0;
            UntrackAllocation(static_cast<mem_alloc_usage_t>(header->usage),
                              header->size);
            std::free(header);
            (void)usage;
        }

        void* NovaWasmRealloc(mem_alloc_usage_t usage, bool /*full_size_mmaped*/,
                              void* ptr, unsigned int size) {
            if (!ptr) return NovaWasmMalloc(usage, size);
            if (size == 0) {
                NovaWasmFree(usage, ptr);
                return nullptr;
            }
            auto* old_header =
                static_cast<AllocationHeader*>(ptr) - 1;
            if (old_header->magic != kAllocMagic) return nullptr;
            void* fresh = NovaWasmMalloc(usage, size);
            if (!fresh) return nullptr;
            std::memcpy(fresh, ptr,
                        static_cast<size_t>(std::min<uint64_t>(
                            old_header->size, size)));
            NovaWasmFree(static_cast<mem_alloc_usage_t>(old_header->usage),
                         ptr);
            return fresh;
        }

        struct HostBinding {
            std::atomic<uint64_t>* calls = nullptr;
            uint64_t* randomState = nullptr;
            const std::string* pluginId = nullptr;
            const std::string* pluginVersion = nullptr;
        };

        HostBinding* GetHostBinding(wasm_exec_env_t exec_env) {
            return static_cast<HostBinding*>(
                wasm_runtime_get_user_data(exec_env));
        }

        void CountHostCall(wasm_exec_env_t exec_env) {
            if (auto* binding = GetHostBinding(exec_env);
                binding && binding->calls) {
                binding->calls->fetch_add(1, std::memory_order_relaxed);
            }
        }

        int32_t HostNovaProbe(wasm_exec_env_t exec_env, int32_t value) {
            CountHostCall(exec_env);
            return value * 2 + 3;
        }

        bool ReadFloat3(const void* ptr, int32_t byteLength, float out[3]) {
            if (!ptr || byteLength < static_cast<int32_t>(sizeof(float) * 3))
                return false;
            float values[3];
            std::memcpy(values, ptr, sizeof(values));
            if (!std::isfinite(values[0]) || !std::isfinite(values[1]) ||
                !std::isfinite(values[2])) {
                return false;
            }
            out[0] = values[0];
            out[1] = values[1];
            out[2] = values[2];
            return true;
        }

        bool WriteFloat3(void* ptr, int32_t byteLength, float x, float y,
                         float z) {
            if (!ptr || byteLength < static_cast<int32_t>(sizeof(float) * 3))
                return false;
            const float values[3] = {x, y, z};
            std::memcpy(ptr, values, sizeof(values));
            return true;
        }

        bool ReadDouble(const void* ptr, int32_t byteLength, double& out) {
            if (!ptr || byteLength < static_cast<int32_t>(sizeof(double)))
                return false;
            double value = 0.0;
            std::memcpy(&value, ptr, sizeof(value));
            if (!std::isfinite(value)) return false;
            out = value;
            return true;
        }

        bool WriteDouble(void* ptr, int32_t byteLength, double value) {
            if (!ptr || byteLength < static_cast<int32_t>(sizeof(double)))
                return false;
            std::memcpy(ptr, &value, sizeof(value));
            return true;
        }

        bool WriteI32(void* ptr, int32_t byteLength, int32_t value) {
            if (!ptr || byteLength < static_cast<int32_t>(sizeof(int32_t)))
                return false;
            std::memcpy(ptr, &value, sizeof(value));
            return true;
        }

        // WAMR validates that `$` points to a NUL-terminated string inside
        // guest linear memory. Bound the host-side copy so a guest cannot force
        // unbounded allocations/log lines from a large string literal.
        std::string GuestString(const char* value, size_t maxBytes = 1024) {
            if (!value) return {};
            size_t length = 0;
            while (length < maxBytes && value[length] != '\0') ++length;
            return std::string(value, length);
        }

        bool GuestStringExact(const char* value, size_t maxBytes,
                              std::string& out) {
            out.clear();
            if (!value) return true;
            size_t length = 0;
            // WAMR validated value is NUL-terminated inside guest memory; byte
            // maxBytes is only inspected when all earlier bytes were non-NUL.
            while (length <= maxBytes && value[length] != '\0') ++length;
            if (length > maxBytes) return false;
            out.assign(value, length);
            return true;
        }

        int32_t HostNovaEntityFind(wasm_exec_env_t exec_env, const char* name) {
            CountHostCall(exec_env);
            return static_cast<int32_t>(
                Engine::Scripting::GameplayAPI::HandleFindByName(
                    GuestString(name)));
        }

        int32_t HostNovaEntitySpawn(wasm_exec_env_t exec_env, const char* name) {
            CountHostCall(exec_env);
            return static_cast<int32_t>(
                Engine::Scripting::GameplayAPI::HandleSpawn(GuestString(name)));
        }

        int32_t HostNovaEntityDestroy(wasm_exec_env_t exec_env,
                                      int32_t handle) {
            CountHostCall(exec_env);
            return Engine::Scripting::GameplayAPI::HandleDestroy(
                       static_cast<uint32_t>(handle))
                       ? 1
                       : 0;
        }

        int32_t HostNovaTransformGetPosition(wasm_exec_env_t exec_env,
                                             int32_t handle, void* out,
                                             int32_t byteLength) {
            CountHostCall(exec_env);
            float x = 0.0f, y = 0.0f, z = 0.0f;
            if (!Engine::Scripting::GameplayAPI::HandleGetPosition(
                    static_cast<uint32_t>(handle), x, y, z)) {
                return 0;
            }
            return WriteFloat3(out, byteLength, x, y, z) ? 1 : 0;
        }

        int32_t HostNovaTransformSetPosition(wasm_exec_env_t exec_env,
                                             int32_t handle, const void* in,
                                             int32_t byteLength) {
            CountHostCall(exec_env);
            float v[3] = {0.0f, 0.0f, 0.0f};
            if (!ReadFloat3(in, byteLength, v) ||
                !Engine::Scripting::GameplayAPI::HandleSetPosition(
                    static_cast<uint32_t>(handle), v[0], v[1], v[2])) {
                return 0;
            }
            return 1;
        }

        int32_t HostNovaTransformTranslate(wasm_exec_env_t exec_env,
                                           int32_t handle, const void* in,
                                           int32_t byteLength) {
            CountHostCall(exec_env);
            float v[3] = {0.0f, 0.0f, 0.0f};
            if (!ReadFloat3(in, byteLength, v) ||
                !Engine::Scripting::GameplayAPI::HandleTranslate(
                    static_cast<uint32_t>(handle), v[0], v[1], v[2])) {
                return 0;
            }
            return 1;
        }

        int32_t HostNovaTransformGetRotation(wasm_exec_env_t exec_env,
                                             int32_t handle, void* out,
                                             int32_t byteLength) {
            CountHostCall(exec_env);
            float x = 0.0f, y = 0.0f, z = 0.0f;
            if (!Engine::Scripting::GameplayAPI::HandleGetRotation(
                    static_cast<uint32_t>(handle), x, y, z)) {
                return 0;
            }
            return WriteFloat3(out, byteLength, x, y, z) ? 1 : 0;
        }

        int32_t HostNovaTransformSetRotation(wasm_exec_env_t exec_env,
                                             int32_t handle, const void* in,
                                             int32_t byteLength) {
            CountHostCall(exec_env);
            float v[3] = {0.0f, 0.0f, 0.0f};
            if (!ReadFloat3(in, byteLength, v) ||
                !Engine::Scripting::GameplayAPI::HandleSetRotation(
                    static_cast<uint32_t>(handle), v[0], v[1], v[2])) {
                return 0;
            }
            return 1;
        }

        int32_t HostNovaTransformGetScale(wasm_exec_env_t exec_env,
                                          int32_t handle, void* out,
                                          int32_t byteLength) {
            CountHostCall(exec_env);
            float x = 0.0f, y = 0.0f, z = 0.0f;
            if (!Engine::Scripting::GameplayAPI::HandleGetScale(
                    static_cast<uint32_t>(handle), x, y, z)) {
                return 0;
            }
            return WriteFloat3(out, byteLength, x, y, z) ? 1 : 0;
        }

        int32_t HostNovaTransformSetScale(wasm_exec_env_t exec_env,
                                          int32_t handle, const void* in,
                                          int32_t byteLength) {
            CountHostCall(exec_env);
            float v[3] = {0.0f, 0.0f, 0.0f};
            if (!ReadFloat3(in, byteLength, v) ||
                !Engine::Scripting::GameplayAPI::HandleSetScale(
                    static_cast<uint32_t>(handle), v[0], v[1], v[2])) {
                return 0;
            }
            return 1;
        }

        int32_t HostNovaLog(wasm_exec_env_t exec_env, const char* message) {
            CountHostCall(exec_env);
            Engine::Log::Info("[wasm] {}", GuestString(message));
            return 1;
        }

        int32_t HostNovaLogWarn(wasm_exec_env_t exec_env, const char* message) {
            CountHostCall(exec_env);
            Engine::Log::Warn("[wasm] {}", GuestString(message));
            return 1;
        }

        int32_t HostNovaLogError(wasm_exec_env_t exec_env,
                                 const char* message) {
            CountHostCall(exec_env);
            Engine::Log::Error("[wasm] {}", GuestString(message));
            return 1;
        }

        int32_t HostNovaUiText(wasm_exec_env_t exec_env, const char* message) {
            CountHostCall(exec_env);
            Engine::Scripting::ScriptAPI::SetHudText(GuestString(message));
            return 1;
        }

        int64_t HostNovaTimeNowMicros(wasm_exec_env_t exec_env) {
            CountHostCall(exec_env);
            return Engine::Scripting::ScriptAPI::TimeNowMicros();
        }

        uint64_t NextRandomBits(wasm_exec_env_t exec_env) {
            auto* binding = GetHostBinding(exec_env);
            if (!binding || !binding->randomState) return 0;
            uint64_t& state = *binding->randomState;
            state += 0x9E3779B97F4A7C15ull;
            uint64_t z = state;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            z ^= z >> 31;
            return z;
        }

        int32_t HostNovaRandomU32(wasm_exec_env_t exec_env) {
            CountHostCall(exec_env);
            return static_cast<int32_t>(
                static_cast<uint32_t>(NextRandomBits(exec_env)));
        }

#if defined(NOVA_WASM_HOST_FLOAT_ABI)
        double HostNovaTimeNowSecondsF64(wasm_exec_env_t exec_env) {
            CountHostCall(exec_env);
            return Engine::Scripting::ScriptAPI::TimeNowSeconds();
        }

        double HostNovaRandomF64(wasm_exec_env_t exec_env) {
            CountHostCall(exec_env);
            return static_cast<double>(NextRandomBits(exec_env) >> 11) *
                   (1.0 / 9007199254740992.0);
        }

        float HostNovaRandomF32(wasm_exec_env_t exec_env) {
            CountHostCall(exec_env);
            return static_cast<float>(
                       static_cast<double>(NextRandomBits(exec_env) >> 40) *
                       (1.0 / 16777216.0));
        }

        int32_t HostNovaTransformTranslateF64(wasm_exec_env_t exec_env,
                                              int32_t handle, double dx,
                                              double dy, double dz) {
            CountHostCall(exec_env);
            if (!std::isfinite(dx) || !std::isfinite(dy) ||
                !std::isfinite(dz)) {
                return 0;
            }
            const float fx = static_cast<float>(dx);
            const float fy = static_cast<float>(dy);
            const float fz = static_cast<float>(dz);
            if (!std::isfinite(fx) || !std::isfinite(fy) ||
                !std::isfinite(fz)) {
                return 0;
            }
            return Engine::Scripting::GameplayAPI::HandleTranslate(
                       static_cast<uint32_t>(handle), fx, fy, fz)
                       ? 1
                       : 0;
        }

        int32_t HostNovaTransformTranslateF32(wasm_exec_env_t exec_env,
                                              int32_t handle, float dx,
                                              float dy, float dz) {
            CountHostCall(exec_env);
            if (!std::isfinite(dx) || !std::isfinite(dy) ||
                !std::isfinite(dz)) {
                return 0;
            }
            return Engine::Scripting::GameplayAPI::HandleTranslate(
                       static_cast<uint32_t>(handle), dx, dy, dz)
                       ? 1
                       : 0;
        }
#endif

        int32_t HostNovaApiVersionTenths(wasm_exec_env_t exec_env) {
            CountHostCall(exec_env);
            return static_cast<int32_t>(
                std::lround(Engine::Scripting::ScriptAPI::GetApiVersion() *
                            10.0));
        }

        int32_t HostNovaPluginInfo(wasm_exec_env_t exec_env, int32_t field,
                                   int32_t index) {
            CountHostCall(exec_env);
            auto* binding = GetHostBinding(exec_env);
            if (!binding) return -1;
            const std::string* value =
                field == 0 ? binding->pluginId
                           : field == 1 ? binding->pluginVersion : nullptr;
            if (!value) return -1;
            if (index < 0) {
                if (value->size() >
                    static_cast<size_t>(
                        std::numeric_limits<int32_t>::max())) {
                    return std::numeric_limits<int32_t>::max();
                }
                return static_cast<int32_t>(value->size());
            }
            const auto position = static_cast<size_t>(index);
            if (position >= value->size()) return -1;
            return static_cast<int32_t>(
                static_cast<unsigned char>((*value)[position]));
        }

        int32_t HostNovaInputIsDown(wasm_exec_env_t exec_env,
                                    const char* keyName) {
            CountHostCall(exec_env);
            return Engine::Scripting::GameplayAPI::InputIsKeyDown(
                       GuestString(keyName, 64))
                       ? 1
                       : 0;
        }

        int32_t HostNovaComponentAdd(wasm_exec_env_t exec_env,
                                     int32_t entityHandle,
                                     const char* typeName) {
            CountHostCall(exec_env);
            return Engine::Scripting::GameplayAPI::ComponentAdd(
                       static_cast<uint32_t>(entityHandle),
                       GuestString(typeName, 128))
                       ? 1
                       : 0;
        }

        int32_t HostNovaComponentHas(wasm_exec_env_t exec_env,
                                     int32_t entityHandle,
                                     const char* typeName) {
            CountHostCall(exec_env);
            return Engine::Scripting::GameplayAPI::ComponentHas(
                       static_cast<uint32_t>(entityHandle),
                       GuestString(typeName, 128))
                       ? 1
                       : 0;
        }

        int32_t HostNovaComponentGet(wasm_exec_env_t exec_env,
                                     int32_t entityHandle,
                                     const char* typeName) {
            CountHostCall(exec_env);
            return static_cast<int32_t>(
                Engine::Scripting::GameplayAPI::ComponentGet(
                    static_cast<uint32_t>(entityHandle),
                    GuestString(typeName, 128)));
        }

        int32_t HostNovaComponentRemove(wasm_exec_env_t exec_env,
                                        int32_t entityHandle,
                                        const char* typeName) {
            CountHostCall(exec_env);
            return Engine::Scripting::GameplayAPI::ComponentRemove(
                       static_cast<uint32_t>(entityHandle),
                       GuestString(typeName, 128))
                       ? 1
                       : 0;
        }

        int32_t HostNovaComponentPropertyKind(wasm_exec_env_t exec_env,
                                              int32_t componentHandle,
                                              const char* propName) {
            CountHostCall(exec_env);
            return static_cast<int32_t>(
                Engine::Scripting::GameplayAPI::ComponentPropertyKindOf(
                    static_cast<uint32_t>(componentHandle),
                    GuestString(propName, 128)));
        }

        int32_t HostNovaComponentGetNumber(wasm_exec_env_t exec_env,
                                           int32_t componentHandle,
                                           const char* propName, void* out,
                                           int32_t byteLength) {
            CountHostCall(exec_env);
            double value = 0.0;
            if (!Engine::Scripting::GameplayAPI::ComponentGetNumber(
                    static_cast<uint32_t>(componentHandle),
                    GuestString(propName, 128), value)) {
                return 0;
            }
            return WriteDouble(out, byteLength, value) ? 1 : 0;
        }

        int32_t HostNovaComponentSetNumber(wasm_exec_env_t exec_env,
                                           int32_t componentHandle,
                                           const char* propName, const void* in,
                                           int32_t byteLength) {
            CountHostCall(exec_env);
            double value = 0.0;
            if (!ReadDouble(in, byteLength, value) ||
                !Engine::Scripting::GameplayAPI::ComponentSetNumber(
                    static_cast<uint32_t>(componentHandle),
                    GuestString(propName, 128), value)) {
                return 0;
            }
            return 1;
        }

        int32_t HostNovaComponentGetBool(wasm_exec_env_t exec_env,
                                         int32_t componentHandle,
                                         const char* propName, void* out,
                                         int32_t byteLength) {
            CountHostCall(exec_env);
            bool value = false;
            if (!Engine::Scripting::GameplayAPI::ComponentGetBool(
                    static_cast<uint32_t>(componentHandle),
                    GuestString(propName, 128), value)) {
                return 0;
            }
            return WriteI32(out, byteLength, value ? 1 : 0) ? 1 : 0;
        }

        int32_t HostNovaComponentSetBool(wasm_exec_env_t exec_env,
                                         int32_t componentHandle,
                                         const char* propName, int32_t value) {
            CountHostCall(exec_env);
            return Engine::Scripting::GameplayAPI::ComponentSetBool(
                       static_cast<uint32_t>(componentHandle),
                       GuestString(propName, 128), value != 0)
                       ? 1
                       : 0;
        }

        int32_t HostNovaComponentGetString(wasm_exec_env_t exec_env,
                                           int32_t componentHandle,
                                           const char* propName, void* out,
                                           int32_t byteLength) {
            CountHostCall(exec_env);
            std::string value;
            if (!Engine::Scripting::GameplayAPI::ComponentGetString(
                    static_cast<uint32_t>(componentHandle),
                    GuestString(propName, 128), value)) {
                return -1;
            }
            if (byteLength < 0) return -1;
            if (byteLength > 0) {
                if (!out) return -1;
                const size_t capacity = static_cast<size_t>(byteLength);
                const size_t copy = std::min(value.size(), capacity - 1);
                if (copy > 0) std::memcpy(out, value.data(), copy);
                static_cast<char*>(out)[copy] = '\0';
            }
            if (value.size() >
                static_cast<size_t>(std::numeric_limits<int32_t>::max())) {
                return std::numeric_limits<int32_t>::max();
            }
            return static_cast<int32_t>(value.size());
        }

        int32_t HostNovaComponentSetString(wasm_exec_env_t exec_env,
                                           int32_t componentHandle,
                                           const char* propName,
                                           const char* value) {
            CountHostCall(exec_env);
            std::string text;
            if (!GuestStringExact(value, 1024, text)) return 0;
            return Engine::Scripting::GameplayAPI::ComponentSetString(
                       static_cast<uint32_t>(componentHandle),
                       GuestString(propName, 128), text)
                       ? 1
                       : 0;
        }

        // Explicit allowlist: only module "nova" and these symbols are
        // visible. NativeSymbol names/signatures are static storage required
        // by WAMR. Pointer/string args are validated by WAMR against guest
        // linear memory before the native function receives them.
        NativeSymbol s_NovaNativeSymbols[] = {
            {"probe", reinterpret_cast<void*>(&HostNovaProbe), "(i)i",
             nullptr},
            {"entity_find", reinterpret_cast<void*>(&HostNovaEntityFind),
             "($)i", nullptr},
            {"entity_spawn", reinterpret_cast<void*>(&HostNovaEntitySpawn),
             "($)i", nullptr},
            {"entity_destroy",
             reinterpret_cast<void*>(&HostNovaEntityDestroy), "(i)i", nullptr},
            {"transform_get_position",
             reinterpret_cast<void*>(&HostNovaTransformGetPosition),
             "(i*~)i", nullptr},
            {"transform_set_position",
             reinterpret_cast<void*>(&HostNovaTransformSetPosition),
             "(i*~)i", nullptr},
            {"transform_translate",
             reinterpret_cast<void*>(&HostNovaTransformTranslate), "(i*~)i",
             nullptr},
            {"transform_get_rotation",
             reinterpret_cast<void*>(&HostNovaTransformGetRotation),
             "(i*~)i", nullptr},
            {"transform_set_rotation",
             reinterpret_cast<void*>(&HostNovaTransformSetRotation),
             "(i*~)i", nullptr},
            {"transform_get_scale",
             reinterpret_cast<void*>(&HostNovaTransformGetScale), "(i*~)i",
             nullptr},
            {"transform_set_scale",
             reinterpret_cast<void*>(&HostNovaTransformSetScale), "(i*~)i",
             nullptr},
            {"log", reinterpret_cast<void*>(&HostNovaLog), "($)i", nullptr},
            {"log_warn", reinterpret_cast<void*>(&HostNovaLogWarn), "($)i",
             nullptr},
            {"log_error", reinterpret_cast<void*>(&HostNovaLogError), "($)i",
             nullptr},
            {"ui_text", reinterpret_cast<void*>(&HostNovaUiText), "($)i",
             nullptr},
            {"time_now_micros",
             reinterpret_cast<void*>(&HostNovaTimeNowMicros), "()I", nullptr},
            {"random_u32", reinterpret_cast<void*>(&HostNovaRandomU32), "()i",
             nullptr},
#if defined(NOVA_WASM_HOST_FLOAT_ABI)
            {"time_now_seconds_f64",
             reinterpret_cast<void*>(&HostNovaTimeNowSecondsF64), "()F",
             nullptr},
            {"random_f64", reinterpret_cast<void*>(&HostNovaRandomF64), "()F",
             nullptr},
            {"random_f32", reinterpret_cast<void*>(&HostNovaRandomF32), "()f",
             nullptr},
            {"transform_translate_f64",
             reinterpret_cast<void*>(&HostNovaTransformTranslateF64),
             "(iFFF)i", nullptr},
            {"transform_translate_f32",
             reinterpret_cast<void*>(&HostNovaTransformTranslateF32),
             "(ifff)i", nullptr},
#endif
            {"api_version_tenths",
             reinterpret_cast<void*>(&HostNovaApiVersionTenths), "()i",
             nullptr},
            {"plugin_info", reinterpret_cast<void*>(&HostNovaPluginInfo),
             "(ii)i", nullptr},
            {"input_is_down", reinterpret_cast<void*>(&HostNovaInputIsDown),
             "($)i", nullptr},
            {"component_add",
             reinterpret_cast<void*>(&HostNovaComponentAdd), "(i$)i", nullptr},
            {"component_has",
             reinterpret_cast<void*>(&HostNovaComponentHas), "(i$)i", nullptr},
            {"component_get",
             reinterpret_cast<void*>(&HostNovaComponentGet), "(i$)i", nullptr},
            {"component_remove",
             reinterpret_cast<void*>(&HostNovaComponentRemove), "(i$)i",
             nullptr},
            {"component_property_kind",
             reinterpret_cast<void*>(&HostNovaComponentPropertyKind),
             "(i$)i", nullptr},
            {"component_get_number",
             reinterpret_cast<void*>(&HostNovaComponentGetNumber),
             "(i$*~)i", nullptr},
            {"component_set_number",
             reinterpret_cast<void*>(&HostNovaComponentSetNumber),
             "(i$*~)i", nullptr},
            {"component_get_bool",
             reinterpret_cast<void*>(&HostNovaComponentGetBool), "(i$*~)i",
             nullptr},
            {"component_set_bool",
             reinterpret_cast<void*>(&HostNovaComponentSetBool), "(i$i)i",
             nullptr},
            {"component_get_string",
             reinterpret_cast<void*>(&HostNovaComponentGetString),
             "(i$*~)i", nullptr},
            {"component_set_string",
             reinterpret_cast<void*>(&HostNovaComponentSetString), "(i$$)i",
             nullptr},
        };

        struct WamrRuntimeState {
            bool initialized = false;
            ~WamrRuntimeState() {
                if (initialized) {
                    wasm_runtime_destroy();
                    initialized = false;
                }
            }
        };

        std::once_flag g_WamrInitOnce;
        WamrRuntimeState* g_WamrState = nullptr;

        bool EnsureWamrRuntime() {
            std::call_once(g_WamrInitOnce, []() {
                static WamrRuntimeState state;
                RuntimeInitArgs args;
                std::memset(&args, 0, sizeof(args));
                args.mem_alloc_type = Alloc_With_Allocator;
                args.mem_alloc_option.allocator.malloc_func =
                    reinterpret_cast<void*>(&NovaWasmMalloc);
                args.mem_alloc_option.allocator.realloc_func =
                    reinterpret_cast<void*>(&NovaWasmRealloc);
                args.mem_alloc_option.allocator.free_func =
                    reinterpret_cast<void*>(&NovaWasmFree);
                args.running_mode = Mode_Interp;
                args.native_module_name = "nova";
                args.native_symbols = s_NovaNativeSymbols;
                args.n_native_symbols = static_cast<uint32_t>(
                    sizeof(s_NovaNativeSymbols) /
                    sizeof(s_NovaNativeSymbols[0]));
                state.initialized = wasm_runtime_full_init(&args);
                g_WamrState = &state;
            });
            return g_WamrState && g_WamrState->initialized;
        }

        void SetError(std::string* error, std::string message) {
            if (error) *error = std::move(message);
        }

        bool ReadU32Leb(const uint8_t* data, size_t size, size_t& pos,
                        uint32_t& out) {
            uint32_t result = 0;
            uint32_t shift = 0;
            for (int i = 0; i < 5; ++i) {
                if (pos >= size) return false;
                const uint8_t byte = data[pos++];
                if (shift == 28 && (byte & 0xF0u) != 0) return false;
                result |= static_cast<uint32_t>(byte & 0x7Fu) << shift;
                if ((byte & 0x80u) == 0) {
                    out = result;
                    return true;
                }
                shift += 7;
            }
            return false;
        }

        struct PrecheckResult {
            bool ok = true;
            bool memoryLimitExceeded = false;
            std::string error;
        };

        // Minimal wasm binary pre-scan: validates header/section framing and
        // enforces the linear-memory quota before WAMR allocates linear memory.
        PrecheckResult PrecheckModule(const uint8_t* bytes, size_t size,
                                      uint32_t maxPages) {
            PrecheckResult result;
            // AOT magic ("\0aot") is recognized explicitly so a precompiled
            // module gets a deterministic "not supported" diagnostic instead
            // of a generic framing error. This build is interpreter-only
            // because AOT/Fast-JIT do not implement instruction metering,
            // which backs the per-call fuel limit.
            if (size >= 4 && bytes[0] == 0x00 && bytes[1] == 0x61 &&
                bytes[2] == 0x6f && bytes[3] == 0x74) {
                result.ok = false;
                result.error =
                    "AOT modules are not supported by this interpreter-only "
                    "build; load a .wasm module";
                return result;
            }
            if (size < 8 || bytes[0] != 0x00 || bytes[1] != 0x61 ||
                bytes[2] != 0x73 || bytes[3] != 0x6D) {
                result.ok = false;
                result.error = "invalid wasm magic or truncated header";
                return result;
            }
            const uint32_t version = static_cast<uint32_t>(bytes[4]) |
                                     (static_cast<uint32_t>(bytes[5]) << 8) |
                                     (static_cast<uint32_t>(bytes[6]) << 16) |
                                     (static_cast<uint32_t>(bytes[7]) << 24);
            if (version != 1) {
                result.ok = false;
                result.error = "unsupported wasm binary version";
                return result;
            }
            size_t pos = 8;
            while (pos < size) {
                const uint8_t sectionId = bytes[pos++];
                uint32_t sectionSize = 0;
                if (!ReadU32Leb(bytes, size, pos, sectionSize) ||
                    sectionSize > size - pos) {
                    result.ok = false;
                    result.error = "invalid wasm section framing";
                    return result;
                }
                const size_t sectionEnd = pos + sectionSize;
                if (sectionId == 5) {
                    size_t cursor = pos;
                    uint32_t count = 0;
                    if (!ReadU32Leb(bytes, sectionEnd, cursor, count) ||
                        count > 1) {
                        result.ok = false;
                        result.error =
                            "invalid or unsupported wasm memory section";
                        return result;
                    }
                    for (uint32_t i = 0; i < count; ++i) {
                        uint32_t flags = 0;
                        uint32_t minPages = 0;
                        if (!ReadU32Leb(bytes, sectionEnd, cursor, flags) ||
                            !ReadU32Leb(bytes, sectionEnd, cursor, minPages)) {
                            result.ok = false;
                            result.error = "truncated wasm memory limits";
                            return result;
                        }
                        if (flags > 1u) {
                            result.ok = false;
                            result.error =
                                "unsupported wasm memory limit flags";
                            return result;
                        }
                        if (flags & 1u) {
                            uint32_t maxModulePages = 0;
                            if (!ReadU32Leb(bytes, sectionEnd, cursor,
                                            maxModulePages) ||
                                maxModulePages < minPages) {
                                result.ok = false;
                                result.error = "invalid wasm memory maximum";
                                return result;
                            }
                        }
                        if (minPages > maxPages) {
                            result.ok = false;
                            result.memoryLimitExceeded = true;
                            result.error =
                                "wasm initial memory exceeds memory quota";
                            return result;
                        }
                    }
                }
                pos = sectionEnd;
            }
            return result;
        }

    } // namespace

    const char* WasmStatusName(WasmStatus status) noexcept {
        switch (status) {
            case WasmStatus::Ok: return "Ok";
            case WasmStatus::InvalidArgument: return "InvalidArgument";
            case WasmStatus::RuntimeUnavailable: return "RuntimeUnavailable";
            case WasmStatus::LoadFailed: return "LoadFailed";
            case WasmStatus::InstantiateFailed: return "InstantiateFailed";
            case WasmStatus::MemoryLimitExceeded:
                return "MemoryLimitExceeded";
            case WasmStatus::FunctionNotFound: return "FunctionNotFound";
            case WasmStatus::InvalidSignature: return "InvalidSignature";
            case WasmStatus::Trap: return "Trap";
            case WasmStatus::FuelExceeded: return "FuelExceeded";
            case WasmStatus::InvalidState: return "InvalidState";
        }
        return "Unknown";
    }

    struct WasmRuntime::Impl {
        explicit Impl(const WasmConfig& inConfig) : config(inConfig) {}

        WasmConfig config;
        bool configValid = false;
        bool loaded = false;
        bool runtimeReady = false;
        uint32_t effectiveMaxPages = 0;
        wasm_module_t module = nullptr;
        wasm_module_inst_t instance = nullptr;
        wasm_exec_env_t execEnv = nullptr;
        std::vector<uint8_t> moduleBytes;
        std::atomic<uint64_t> hostCalls{0};
        uint64_t randomState = 0x9E3779B97F4A7C15ull;
        HostBinding hostBinding;
        uint64_t totalFuelConsumed = 0;
    };

    WasmRuntime::WasmRuntime(const WasmConfig& config)
        : m_Impl(std::make_unique<Impl>(config)) {
        m_Impl->hostBinding.calls = &m_Impl->hostCalls;
        m_Impl->randomState = config.randomSeed;
        m_Impl->hostBinding.randomState = &m_Impl->randomState;
        m_Impl->hostBinding.pluginId = &m_Impl->config.pluginId;
        m_Impl->hostBinding.pluginVersion = &m_Impl->config.pluginVersion;
        const bool fuelValid =
            config.instructionFuel > 0 && config.instructionFuel <= kMaxFuel;
        const bool stackValid =
            config.stackBytes >= 16u * 1024u &&
            config.stackBytes <= 4u * 1024u * 1024u;
        const bool moduleValid =
            config.maxModuleBytes >= 8 &&
            config.maxModuleBytes <= 64ull * 1024ull * 1024ull;
        const uint64_t pages = config.memoryLimitBytes / kPageBytes;
        const bool memoryValid = pages >= 1 && pages <= 65536;
        m_Impl->configValid =
            fuelValid && stackValid && moduleValid && memoryValid;
        if (memoryValid) m_Impl->effectiveMaxPages = static_cast<uint32_t>(pages);
        m_Impl->runtimeReady = EnsureWamrRuntime();
    }

    WasmRuntime::~WasmRuntime() { Unload(); }

    WasmStatus WasmRuntime::LoadBytes(const uint8_t* bytes, size_t size,
                                      std::string* error) {
        if (!m_Impl->configValid) {
            SetError(error, "invalid wasm runtime configuration");
            return WasmStatus::InvalidArgument;
        }
        if (!m_Impl->runtimeReady) {
            SetError(error, "WAMR runtime unavailable");
            return WasmStatus::RuntimeUnavailable;
        }
        if (!bytes || size == 0) {
            SetError(error, "empty wasm module");
            return WasmStatus::InvalidArgument;
        }
        if (size > m_Impl->config.maxModuleBytes ||
            size > static_cast<size_t>(std::numeric_limits<uint32_t>::max())) {
            SetError(error, "wasm module exceeds maxModuleBytes");
            return WasmStatus::InvalidArgument;
        }

        if (m_Impl->loaded) Unload();

        const PrecheckResult pre =
            PrecheckModule(bytes, size, m_Impl->effectiveMaxPages);
        if (!pre.ok) {
            SetError(error, pre.error);
            return pre.memoryLimitExceeded
                       ? WasmStatus::MemoryLimitExceeded
                       : WasmStatus::LoadFailed;
        }

        m_Impl->randomState = m_Impl->config.randomSeed;
        m_Impl->moduleBytes.assign(bytes, bytes + size);
        char errorBuf[256] = {0};
        wasm_module_t module = wasm_runtime_load(
            m_Impl->moduleBytes.data(),
            static_cast<uint32_t>(m_Impl->moduleBytes.size()), errorBuf,
            static_cast<uint32_t>(sizeof(errorBuf)));
        if (!module) {
            m_Impl->moduleBytes.clear();
            SetError(error, errorBuf[0] ? errorBuf : "wasm load failed");
            return WasmStatus::LoadFailed;
        }
        m_Impl->module = module;
        g_LiveModules.fetch_add(1, std::memory_order_relaxed);
        g_TotalModulesLoaded.fetch_add(1, std::memory_order_relaxed);

        // Fail closed on every non-linked import. WAMR's loader only warns and
        // defers the failure when a symbol is missing; our contract requires
        // rejected imports to fail at load time.
        const int32_t importCount = wasm_runtime_get_import_count(module);
        if (importCount < 0) {
            wasm_runtime_unload(module);
            m_Impl->module = nullptr;
            m_Impl->moduleBytes.clear();
            g_LiveModules.fetch_sub(1, std::memory_order_relaxed);
            SetError(error, "failed to inspect wasm imports");
            return WasmStatus::LoadFailed;
        }
        for (int32_t i = 0; i < importCount; ++i) {
            wasm_import_t info;
            std::memset(&info, 0, sizeof(info));
            wasm_runtime_get_import_type(module, i, &info);
            const bool isNova =
                info.module_name &&
                std::strcmp(info.module_name, "nova") == 0;
            const bool isWasi =
                info.module_name &&
                std::strcmp(info.module_name, "wasi_snapshot_preview1") == 0;
            const bool isWasiSocket =
                isWasi && info.name && std::strncmp(info.name, "sock_", 5) == 0;
            const bool allowed =
                info.linked &&
                (isNova ||
                 (m_Impl->config.enableWasi && isWasi &&
                  (!isWasiSocket || m_Impl->config.enableWasiNetwork)));
            if (!allowed) {
                std::string rejected = "wasm import not allowed";
                if (info.module_name) {
                    rejected += ": ";
                    rejected += info.module_name;
                    rejected += ".";
                }
                rejected += info.name ? info.name : "<unknown>";
                wasm_runtime_unload(module);
                m_Impl->module = nullptr;
                m_Impl->moduleBytes.clear();
                g_LiveModules.fetch_sub(1, std::memory_order_relaxed);
                SetError(error, std::move(rejected));
                return WasmStatus::LoadFailed;
            }
        }

        // Keep dir pointer alive through instantiate (WAMR stores it in the
        // module's WASI arguments and consumes it during instantiation).
        const char* wasiDirs[1] = {nullptr};
        std::vector<const char*> wasiAddrPtrs;
        std::vector<const char*> wasiNsPtrs;
        if (m_Impl->config.enableWasi) {
            uint32_t dirCount = 0;
            if (!m_Impl->config.wasiPreopenDir.empty()) {
                wasiDirs[0] = m_Impl->config.wasiPreopenDir.c_str();
                dirCount = 1;
            }
            wasm_runtime_set_wasi_args_ex(
                module, wasiDirs, dirCount, nullptr, 0, nullptr, 0,
                nullptr, 0, -1, -1, -1);
            wasiAddrPtrs.reserve(m_Impl->config.wasiAddrPool.size());
            for (const auto& entry : m_Impl->config.wasiAddrPool)
                wasiAddrPtrs.push_back(entry.c_str());
            wasiNsPtrs.reserve(m_Impl->config.wasiNsLookup.size());
            for (const auto& entry : m_Impl->config.wasiNsLookup)
                wasiNsPtrs.push_back(entry.c_str());
            wasm_runtime_set_wasi_addr_pool(
                module, wasiAddrPtrs.empty() ? nullptr : wasiAddrPtrs.data(),
                static_cast<uint32_t>(wasiAddrPtrs.size()));
            wasm_runtime_set_wasi_ns_lookup_pool(
                module, wasiNsPtrs.empty() ? nullptr : wasiNsPtrs.data(),
                static_cast<uint32_t>(wasiNsPtrs.size()));
        }

        InstantiationArgs args;
        std::memset(&args, 0, sizeof(args));
        args.default_stack_size = m_Impl->config.stackBytes;
        args.host_managed_heap_size = 0;
        args.max_memory_pages = m_Impl->effectiveMaxPages;

        errorBuf[0] = '\0';
        wasm_module_inst_t instance = wasm_runtime_instantiate_ex(
            module, &args, errorBuf, static_cast<uint32_t>(sizeof(errorBuf)));
        if (!instance) {
            wasm_runtime_unload(module);
            m_Impl->module = nullptr;
            m_Impl->moduleBytes.clear();
            g_LiveModules.fetch_sub(1, std::memory_order_relaxed);
            SetError(error, errorBuf[0] ? errorBuf : "wasm instantiate failed");
            return WasmStatus::InstantiateFailed;
        }

        const wasm_memory_inst_t memory =
            wasm_runtime_get_default_memory(instance);
        if (memory) {
            const uint64_t memBytes =
                static_cast<uint64_t>(wasm_memory_get_cur_page_count(memory)) *
                wasm_memory_get_bytes_per_page(memory);
            if (memBytes > m_Impl->config.memoryLimitBytes) {
                wasm_runtime_deinstantiate(instance);
                wasm_runtime_unload(module);
                m_Impl->module = nullptr;
                m_Impl->moduleBytes.clear();
                g_LiveModules.fetch_sub(1, std::memory_order_relaxed);
                SetError(error, "wasm linear memory exceeds memory quota");
                return WasmStatus::MemoryLimitExceeded;
            }
        }

        wasm_exec_env_t execEnv =
            wasm_runtime_create_exec_env(instance, m_Impl->config.stackBytes);
        if (!execEnv) {
            wasm_runtime_deinstantiate(instance);
            wasm_runtime_unload(module);
            m_Impl->module = nullptr;
            m_Impl->moduleBytes.clear();
            g_LiveModules.fetch_sub(1, std::memory_order_relaxed);
            SetError(error, "wasm execution environment creation failed");
            return WasmStatus::InstantiateFailed;
        }
        wasm_runtime_set_user_data(execEnv, &m_Impl->hostBinding);

        m_Impl->module = module;
        m_Impl->instance = instance;
        m_Impl->execEnv = execEnv;
        m_Impl->loaded = true;
        g_LiveInstances.fetch_add(1, std::memory_order_relaxed);
        return WasmStatus::Ok;
    }

    WasmStatus WasmRuntime::Load(const std::vector<uint8_t>& bytes,
                                 std::string* error) {
        return LoadBytes(bytes.data(), bytes.size(), error);
    }

    void WasmRuntime::Unload() {
        if (!m_Impl) return;
        if (m_Impl->execEnv) {
            wasm_runtime_destroy_exec_env(m_Impl->execEnv);
            m_Impl->execEnv = nullptr;
        }
        if (m_Impl->instance) {
            wasm_runtime_deinstantiate(m_Impl->instance);
            m_Impl->instance = nullptr;
            g_LiveInstances.fetch_sub(1, std::memory_order_relaxed);
        }
        if (m_Impl->module) {
            wasm_runtime_unload(m_Impl->module);
            m_Impl->module = nullptr;
            g_LiveModules.fetch_sub(1, std::memory_order_relaxed);
        }
        m_Impl->moduleBytes.clear();
        m_Impl->loaded = false;
    }

    bool WasmRuntime::IsLoaded() const noexcept {
        return m_Impl && m_Impl->loaded;
    }

    bool WasmRuntime::HasExport(std::string_view exportName) const noexcept {
        if (!m_Impl || !m_Impl->loaded || !m_Impl->instance ||
            exportName.empty()) {
            return false;
        }
        const std::string name(exportName);
        return wasm_runtime_lookup_function(m_Impl->instance, name.c_str()) !=
               nullptr;
    }

    WasmCallResult WasmRuntime::CallI32(std::string_view exportName,
                                        std::span<const int32_t> args) {
        WasmCallResult result;
        if (!m_Impl->loaded || !m_Impl->instance || !m_Impl->execEnv) {
            result.status = WasmStatus::InvalidState;
            result.error = "no wasm module is loaded";
            return result;
        }
        if (exportName.empty()) {
            result.status = WasmStatus::InvalidArgument;
            result.error = "empty wasm export name";
            return result;
        }
        const std::string name(exportName);
        wasm_function_inst_t function =
            wasm_runtime_lookup_function(m_Impl->instance, name.c_str());
        if (!function) {
            result.status = WasmStatus::FunctionNotFound;
            result.error = "export not found: " + name;
            return result;
        }

        const uint32_t paramCount =
            wasm_func_get_param_count(function, m_Impl->instance);
        const uint32_t resultCount =
            wasm_func_get_result_count(function, m_Impl->instance);
        if (paramCount > 32 || resultCount > 1) {
            result.status = WasmStatus::InvalidSignature;
            result.error = "unsupported wasm function arity";
            return result;
        }
        wasm_valkind_t paramKinds[32] = {0};
        wasm_valkind_t resultKinds[1] = {WASM_I32};
        if (paramCount > 0) {
            wasm_func_get_param_types(function, m_Impl->instance, paramKinds);
        }
        if (resultCount == 1) {
            wasm_func_get_result_types(function, m_Impl->instance,
                                       resultKinds);
        }
        for (uint32_t i = 0; i < paramCount; ++i) {
            if (paramKinds[i] != WASM_I32) {
                result.status = WasmStatus::InvalidSignature;
                result.error = "only i32 wasm parameters are supported";
                return result;
            }
        }
        if (resultCount == 1 && resultKinds[0] != WASM_I32) {
            result.status = WasmStatus::InvalidSignature;
            result.error = "only an i32 wasm result is supported";
            return result;
        }
        if (args.size() != paramCount) {
            result.status = WasmStatus::InvalidArgument;
            result.error = "wasm argument count mismatch";
            return result;
        }

        std::vector<uint32_t> argv(std::max<size_t>(2, paramCount), 0);
        for (uint32_t i = 0; i < paramCount; ++i) {
            argv[i] = static_cast<uint32_t>(args[i]);
        }

        const int fuel = static_cast<int>(m_Impl->config.instructionFuel);
        wasm_runtime_clear_exception(m_Impl->instance);
        wasm_runtime_set_user_data(m_Impl->execEnv, &m_Impl->hostBinding);
        wasm_runtime_set_instruction_count_limit(m_Impl->execEnv, fuel);
        const bool ok = wasm_runtime_call_wasm(
            m_Impl->execEnv, function, paramCount, argv.data());
        const int remaining =
            wasm_runtime_get_instruction_count_left(m_Impl->execEnv);
        uint64_t consumed = 0;
        if (remaining >= 0 && remaining <= fuel) {
            consumed = static_cast<uint64_t>(fuel - remaining);
        }
        result.fuelConsumed = consumed;
        m_Impl->totalFuelConsumed += consumed;

        if (ok) {
            if (resultCount == 1) {
                result.returnValue = static_cast<int32_t>(argv[0]);
            }
            result.status = WasmStatus::Ok;
            return result;
        }

        const char* exception =
            wasm_runtime_get_exception(m_Impl->instance);
        const std::string message =
            exception ? exception : "wasm call trapped";
        wasm_runtime_clear_exception(m_Impl->instance);
        const bool fuelExceeded =
            remaining == 0 ||
            message.find("instruction limit exceeded") != std::string::npos;
        result.status = fuelExceeded ? WasmStatus::FuelExceeded
                                     : WasmStatus::Trap;
        result.error = message;
        return result;
    }

    WasmCallResult WasmRuntime::CallI32(std::string_view exportName,
                                        std::initializer_list<int32_t> args) {
        return CallI32(exportName,
                       std::span<const int32_t>(args.begin(), args.size()));
    }

    uint64_t WasmRuntime::MemorySizeBytes() const noexcept {
        if (!m_Impl || !m_Impl->loaded || !m_Impl->instance) return 0;
        const wasm_memory_inst_t memory =
            wasm_runtime_get_default_memory(m_Impl->instance);
        if (!memory) return 0;
        return static_cast<uint64_t>(
                   wasm_memory_get_cur_page_count(memory)) *
               wasm_memory_get_bytes_per_page(memory);
    }

    uint32_t WasmRuntime::MemoryPages() const noexcept {
        if (!m_Impl || !m_Impl->loaded || !m_Impl->instance) return 0;
        const wasm_memory_inst_t memory =
            wasm_runtime_get_default_memory(m_Impl->instance);
        return memory ? wasm_memory_get_cur_page_count(memory) : 0;
    }

    bool WasmRuntime::ReadMemory(uint32_t offset, void* dst, size_t size,
                                 std::string* error) const {
        if (!m_Impl || !m_Impl->loaded || !m_Impl->instance) {
            SetError(error, "no wasm module is loaded");
            return false;
        }
        if (!dst && size > 0) {
            SetError(error, "null destination buffer");
            return false;
        }
        const uint64_t memBytes = MemorySizeBytes();
        if (offset > memBytes || size > memBytes - offset) {
            SetError(error, "wasm memory read out of bounds");
            return false;
        }
        if (size == 0) return true;
        const void* native =
            wasm_runtime_addr_app_to_native(m_Impl->instance, offset);
        if (!native) {
            SetError(error, "wasm memory address translation failed");
            return false;
        }
        std::memcpy(dst, native, size);
        return true;
    }

    bool WasmRuntime::WriteMemory(uint32_t offset, const void* src,
                                  size_t size, std::string* error) {
        if (!m_Impl || !m_Impl->loaded || !m_Impl->instance) {
            SetError(error, "no wasm module is loaded");
            return false;
        }
        if (!src && size > 0) {
            SetError(error, "null source buffer");
            return false;
        }
        const uint64_t memBytes = MemorySizeBytes();
        if (offset > memBytes || size > memBytes - offset) {
            SetError(error, "wasm memory write out of bounds");
            return false;
        }
        if (size == 0) return true;
        void* native =
            wasm_runtime_addr_app_to_native(m_Impl->instance, offset);
        if (!native) {
            SetError(error, "wasm memory address translation failed");
            return false;
        }
        std::memcpy(native, src, size);
        return true;
    }

    const WasmConfig& WasmRuntime::Config() const noexcept {
        return m_Impl->config;
    }

    uint64_t WasmRuntime::TotalFuelConsumed() const noexcept {
        return m_Impl ? m_Impl->totalFuelConsumed : 0;
    }

    uint64_t WasmRuntime::HostCallCount() const noexcept {
        return m_Impl ? m_Impl->hostCalls.load(std::memory_order_relaxed) : 0;
    }

    uint64_t WasmRuntime::LiveInstanceCount() noexcept {
        return g_LiveInstances.load(std::memory_order_relaxed);
    }

    uint64_t WasmRuntime::LiveModuleCount() noexcept {
        return g_LiveModules.load(std::memory_order_relaxed);
    }

    uint64_t WasmRuntime::RuntimeAllocationCount() noexcept {
        return g_LiveRuntimeAllocations.load(std::memory_order_relaxed);
    }

    uint64_t WasmRuntime::RuntimeAllocatedBytes() noexcept {
        return g_LiveRuntimeAllocatedBytes.load(std::memory_order_relaxed);
    }

    uint64_t WasmRuntime::LiveLinearMemoryBytes() noexcept {
        return g_LiveLinearMemoryBytes.load(std::memory_order_relaxed);
    }

    const char* WasmRuntime::EngineVersion() noexcept {
        return "WAMR 2.4.3 (interpreter, instruction metering)";
    }

    struct WasmRuntimePool::Impl {
        Config config;
        std::mutex lifecycleMutex;
        mutable std::mutex mutex;
        std::condition_variable cv;
        std::vector<std::unique_ptr<WasmRuntime>> runtimes;
        std::vector<bool> leased;
        bool loaded = false;

        void Release(size_t index) noexcept {
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (index < leased.size()) leased[index] = false;
            }
            cv.notify_one();
        }

        void Unload() {
            std::vector<std::unique_ptr<WasmRuntime>> retired;
            {
                std::unique_lock<std::mutex> lock(mutex);
                loaded = false;
                cv.notify_all();
                cv.wait(lock, [this] {
                    for (bool busy : leased) {
                        if (busy) return false;
                    }
                    return true;
                });
                retired.swap(runtimes);
                leased.clear();
            }
            cv.notify_all();
            retired.clear();
        }
    };

    WasmRuntimePool::Lease::Lease(std::shared_ptr<Impl> impl, size_t index,
                                  WasmRuntime* runtime) noexcept
        : m_Impl(std::move(impl)), m_Index(index), m_Runtime(runtime) {}

    WasmRuntimePool::Lease::~Lease() { Reset(); }

    WasmRuntimePool::Lease::Lease(Lease&& other) noexcept
        : m_Impl(std::move(other.m_Impl)),
          m_Index(other.m_Index),
          m_Runtime(other.m_Runtime) {
        other.m_Index = 0;
        other.m_Runtime = nullptr;
    }

    WasmRuntimePool::Lease& WasmRuntimePool::Lease::operator=(
        Lease&& other) noexcept {
        if (this != &other) {
            Reset();
            m_Impl = std::move(other.m_Impl);
            m_Index = other.m_Index;
            m_Runtime = other.m_Runtime;
            other.m_Index = 0;
            other.m_Runtime = nullptr;
        }
        return *this;
    }

    WasmRuntimePool::Lease::operator bool() const noexcept {
        return m_Impl != nullptr && m_Runtime != nullptr;
    }

    WasmRuntime* WasmRuntimePool::Lease::Get() const noexcept {
        return m_Runtime;
    }

    WasmRuntime* WasmRuntimePool::Lease::operator->() const noexcept {
        return m_Runtime;
    }

    WasmRuntime& WasmRuntimePool::Lease::operator*() const noexcept {
        return *m_Runtime;
    }

    void WasmRuntimePool::Lease::Reset() noexcept {
        if (m_Impl) {
            if (m_Runtime) m_Impl->Release(m_Index);
        }
        m_Impl.reset();
        m_Index = 0;
        m_Runtime = nullptr;
    }

    WasmRuntimePool::WasmRuntimePool() : WasmRuntimePool(Config{}) {}

    WasmRuntimePool::WasmRuntimePool(const Config& config)
        : m_Impl(std::make_shared<Impl>()) {
        m_Impl->config = config;
    }

    WasmRuntimePool::~WasmRuntimePool() {
        if (m_Impl) {
            std::lock_guard<std::mutex> lifecycle(m_Impl->lifecycleMutex);
            m_Impl->Unload();
        }
    }

    WasmStatus WasmRuntimePool::LoadBytes(const uint8_t* bytes, size_t size,
                                          std::string* error) {
        if (!m_Impl) {
            SetError(error, "wasm pool unavailable");
            return WasmStatus::InvalidState;
        }
        std::lock_guard<std::mutex> lifecycle(m_Impl->lifecycleMutex);
        const size_t count = m_Impl->config.instanceCount;
        if (count == 0 || count > 32) {
            SetError(error, "invalid wasm pool instance count");
            return WasmStatus::InvalidArgument;
        }
        m_Impl->Unload();
        std::vector<std::unique_ptr<WasmRuntime>> created;
        created.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            auto runtime =
                std::make_unique<WasmRuntime>(m_Impl->config.runtime);
            std::string instanceError;
            const WasmStatus status =
                runtime->LoadBytes(bytes, size, &instanceError);
            if (status != WasmStatus::Ok) {
                SetError(error, instanceError.empty()
                                    ? "wasm pool instance load failed"
                                    : instanceError);
                created.clear();
                return status;
            }
            created.push_back(std::move(runtime));
        }
        {
            std::lock_guard<std::mutex> lock(m_Impl->mutex);
            m_Impl->runtimes = std::move(created);
            m_Impl->leased.assign(count, false);
            m_Impl->loaded = true;
        }
        m_Impl->cv.notify_all();
        return WasmStatus::Ok;
    }

    WasmStatus WasmRuntimePool::Load(const std::vector<uint8_t>& bytes,
                                     std::string* error) {
        return LoadBytes(bytes.data(), bytes.size(), error);
    }

    void WasmRuntimePool::Unload() {
        if (!m_Impl) return;
        std::lock_guard<std::mutex> lifecycle(m_Impl->lifecycleMutex);
        m_Impl->Unload();
    }

    bool WasmRuntimePool::IsLoaded() const noexcept {
        if (!m_Impl) return false;
        std::lock_guard<std::mutex> lock(m_Impl->mutex);
        return m_Impl->loaded;
    }

    size_t WasmRuntimePool::InstanceCount() const noexcept {
        return m_Impl ? m_Impl->config.instanceCount : 0;
    }

    size_t WasmRuntimePool::AvailableCount() const noexcept {
        if (!m_Impl) return 0;
        std::lock_guard<std::mutex> lock(m_Impl->mutex);
        if (!m_Impl->loaded) return 0;
        size_t available = 0;
        for (bool busy : m_Impl->leased) {
            if (!busy) ++available;
        }
        return available;
    }

    const WasmRuntimePool::Config& WasmRuntimePool::GetConfig() const noexcept {
        return m_Impl->config;
    }

    WasmRuntimePool::Lease WasmRuntimePool::Acquire() {
        if (!m_Impl) return {};
        std::unique_lock<std::mutex> lock(m_Impl->mutex);
        m_Impl->cv.wait(lock, [this] {
            return !m_Impl->loaded ||
                   std::find(m_Impl->leased.begin(), m_Impl->leased.end(),
                             false) != m_Impl->leased.end();
        });
        if (!m_Impl->loaded) return {};
        for (size_t i = 0; i < m_Impl->leased.size(); ++i) {
            if (!m_Impl->leased[i]) {
                m_Impl->leased[i] = true;
                return Lease(m_Impl, i, m_Impl->runtimes[i].get());
            }
        }
        return {};
    }

    WasmRuntimePool::Lease WasmRuntimePool::TryAcquire() {
        if (!m_Impl) return {};
        std::lock_guard<std::mutex> lock(m_Impl->mutex);
        if (!m_Impl->loaded) return {};
        for (size_t i = 0; i < m_Impl->leased.size(); ++i) {
            if (!m_Impl->leased[i]) {
                m_Impl->leased[i] = true;
                return Lease(m_Impl, i, m_Impl->runtimes[i].get());
            }
        }
        return {};
    }

    WasmCallResult WasmRuntimePool::CallI32(
        std::string_view exportName, std::span<const int32_t> args) {
        Lease lease = Acquire();
        WasmCallResult result;
        if (!lease) {
            result.status = WasmStatus::InvalidState;
            result.error = "wasm runtime pool is not loaded";
            return result;
        }
        return lease->CallI32(exportName, args);
    }

    WasmCallResult WasmRuntimePool::CallI32(
        std::string_view exportName, std::initializer_list<int32_t> args) {
        return CallI32(exportName,
                       std::span<const int32_t>(args.begin(), args.size()));
    }

}} // namespace Engine::Wasm

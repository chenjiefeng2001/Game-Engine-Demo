#pragma once

/**
 * @file LuaEngine.h
 * @brief Lua 脚本引擎 — C++ 与 Lua 的双向绑定系统
 *
 * 架构设计（参考 Unreal Python Scripting + Unity C# Scripting）：
 *
 *   1. 注册 C++ 类型到 Lua 环境（通过模板和元表实现）
 *   2. 从 Lua 脚本调用 C++ 函数
 *   3. 从 C++ 调用 Lua 脚本函数
 *   4. 支持热重载（脚本修改后自动重新加载）
 *   5. 沙箱执行（限制 Lua 脚本的 OS 调用）
 *
 * 使用示例：
 * @code
 *   LuaEngine engine;
 *   engine.Init();
 *
 *   // 注册 C++ 函数到 Lua
 *   engine.RegisterFunction("print", [](const std::string& msg) {
 *       Log::Info("[Lua] {}", msg);
 *   });
 *
 *   // 执行 Lua 脚本
 *   engine.RunScript("scripts/test.lua");
 *
 *   // 调用 Lua 函数
 *   auto result = engine.CallFunction<int>("add", 1, 2);
 * @endcode
 */

#include "Engine/Types.h"
#include "Engine/Scripting/LuaProfiler.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <functional>
#include <unordered_map>
#include <memory>
#include <utility>

// Lua 头文件（项目需包含 Lua 源码路径）
struct lua_State;
struct lua_Debug;

namespace Engine { namespace Scripting {

    // ============================================================
    // Lua 值类型
    // ============================================================
    enum class LuaValueType : uint8_t {
        Nil,
        Boolean,
        Number,
        String,
        Table,
        Function,
        UserData,
        LightUserData,
        Thread
    };

    // ============================================================
    // Lua 脚本错误
    // ============================================================
    struct LuaError {
        std::string message;
        std::string traceback;
        int         line = 0;
    };

    // ============================================================
    // 脚本文件监视（支持热重载）
    // ============================================================
    struct ScriptWatchEntry {
        std::string path;
        std::string name;
        int64_t     lastModified = 0;
        bool        autoReload  = true;
        std::function<void()> onReload;
    };

    // ============================================================
    // Lua 引擎
    // ============================================================
    class LuaEngine {
    public:
        LuaEngine();
        ~LuaEngine();

        LuaEngine(const LuaEngine&) = delete;
        LuaEngine& operator=(const LuaEngine&) = delete;

        // ── 生命周期 ──
        /** 初始化 Lua 虚拟机，注册基础 API */
        bool Init();

        /** 关闭引擎，释放所有资源 */
        void Shutdown();

        /** 每帧更新（检查脚本热重载） */
        void Update(float dt);

        bool IsInitialized() const { return m_State != nullptr; }

        // ── 脚本执行 ──
        /** 从文件加载并执行 Lua 脚本 */
        bool RunFile(const std::string& filePath);

        /** 从字符串加载并执行 Lua 脚本 */
        bool RunString(const std::string& luaCode);

        /** 执行脚本缓冲区（带文件名标记用于错误报告） */
        bool RunBuffer(const std::string& name, const char* buffer, size_t size);

        // ── Lua 函数调用 ──
        /** 调用无返回值的 Lua 函数 */
        bool CallFunctionVoid(const std::string& name);

        /** 调用带单个数值参数、无返回值的 Lua 函数（生命周期回调 OnUpdate(dt) 等） */
        bool CallFunctionVoidWithArg(const std::string& name, double arg);

        /** 全局环境中是否存在该函数（生命周期回调按需调用） */
        bool HasFunction(const std::string& name) const;

        /** 调用返回整数的 Lua 函数 */
        int CallFunctionInt(const std::string& name, int arg1 = 0);

        /** 调用返回浮点数的 Lua 函数 */
        double CallFunctionDouble(const std::string& name, double arg1 = 0.0);

        /** 调用返回字符串的 Lua 函数 */
        std::string CallFunctionString(const std::string& name,
                                        const std::string& arg1 = "");

        // ── C++ 函数注册 ──
        /** 注册一个 C++ 函数到 Lua 全局环境 */
        void RegisterFunction(const std::string& name,
                              std::function<int(lua_State*)> func);

        /** 注册一个简单 C++ 函数（自动包装） */
        void RegisterSimpleFunction(const std::string& name,
                                     std::function<void()> func);

        // ── 全局变量 ──
        void SetGlobal(const std::string& name, int value);
        void SetGlobal(const std::string& name, double value);
        void SetGlobal(const std::string& name, const std::string& value);
        void SetGlobal(const std::string& name, bool value);

        int  GetGlobalInt(const std::string& name, int defaultVal = 0) const;
        double GetGlobalDouble(const std::string& name, double defaultVal = 0.0) const;
        std::string GetGlobalString(const std::string& name,
                                     const std::string& defaultVal = "") const;
        bool GetGlobalBool(const std::string& name, bool defaultVal = false) const;

        // ── 热重载 ──
        /** 注册一个脚本文件用于热重载监视 */
        void WatchScript(const std::string& filePath, bool autoReload = true);

        /** 手动触发指定脚本重载 */
        bool ReloadScript(const std::string& filePath);

        /** 设置文件修改检查间隔（秒，默认 1.0） */
        void SetWatchInterval(float interval) { m_WatchInterval = interval; }

        // ── 沙箱 ──
        /** 启用沙箱（Init 前设置则 Init 时生效；已初始化时立即剥离危险全局） */
        void EnableSandbox(bool enable);
        bool IsSandboxEnabled() const { return m_SandboxEnabled; }

        // ── 每 VM 确定性随机数（SplitMix64）──
        void SetRandomSeed(uint64_t seed) { m_RngState = seed; }
        double NextRandomDouble() {
            m_RngState += 0x9E3779B97F4A7C15ull;
            uint64_t z = m_RngState;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            z ^= z >> 31;
            return static_cast<double>(z >> 11) *
                   (1.0 / 9007199254740992.0);
        }

        // ── S4 热重载支撑 ──
        /// 清空全局环境（含 Engine.* 等全部注册物），随后恢复基础环境；
        /// 调用方（如 ScriptInstance::Reload）须重新执行 ScriptAPI::RegisterAll
        void ResetGlobalState();

        // ── 执行预算（S5 错误隔离：防脚本死循环）──
        /**
         * @brief 设置单次调用的 VM 指令预算
         * @param instructions 每次 pcall 允许的最大 VM 指令数；0 = 不限制
         *        超限时通过 debug hook 抛出 Lua 错误，由 pcall 捕获 —— 引擎不受影响
         * @note  必须在 Init 之后调用
         */
        void SetInstructionBudget(uint64_t instructions);
        uint64_t GetInstructionBudget() const { return m_InstructionBudget; }

        // ── 内存配额（U2.1）──
        /// 设置 VM 堆内存上限（字节）；0 = 不限制。超限后分配失败，当前调用失败关闭。
        void SetMemoryLimitBytes(size_t bytes) { m_MemoryLimitBytes = bytes; }
        size_t GetMemoryLimitBytes() const { return m_MemoryLimitBytes; }
        size_t GetMemoryUsedBytes() const { return m_MemoryUsedBytes; }
        size_t GetPeakMemoryBytes() const { return m_PeakMemoryBytes; }
        bool IsMemoryQuotaExceeded() const { return m_MemoryExceeded; }
        uint64_t GetTotalAllocatedBytes() const { return m_TotalAllocatedBytes; }

        // ── 增量 GC 控制（U2.6）──
        /// Runs one bounded incremental GC step (budget in KB). Returns 1 when
        /// a collection cycle finished, 0 otherwise, -1 when uninitialized.
        int StepGarbageCollection(int budgetKb = 64);
        void CollectGarbage();
        uint64_t GetGcStepCount() const { return m_GcStepCount; }
        uint64_t GetGcCycleCount() const { return m_GcCycleCount; }

        /// 供调度器恢复协程线程时使用（带指令/内存配额检查）。
        enum class LuaThreadResumeResult {
            Completed,
            Yielded,
            Error,
            BudgetExceeded,
            MemoryExceeded
        };
        LuaThreadResumeResult ResumeThread(lua_State* thread, int nargs,
                                           int& outResults,
                                           std::string& outError,
                                           uint64_t instructionBudgetOverride = 0);

        // ── 性能分析（U2.4）──
        /// Starts or restarts sampling; per-call snapshots are deterministic
        /// because instruction counts use a fixed hook interval.
        void StartProfiling();
        void StopProfiling();
        void ResetProfiling();
        bool IsProfiling() const { return m_Profiling; }
        LuaProfileSnapshot GetProfileSnapshot() const;
        uint64_t GetProfiledInstructionCount() const {
            return m_ProfileTotalInstructions + m_ProfileTopLevelInstructions;
        }

        // ── 调试行钩子（U2.4 DAP）──
        /// Called on each line event; returning false aborts the call with a
        /// debugger error. The callback runs on the VM thread and may block.
        using DebugLineHook = std::function<bool(lua_State* L, lua_Debug* ar)>;
        void SetDebugLineHook(DebugLineHook hook) {
            m_DebugLineHook = std::move(hook);
        }
        bool HasDebugLineHook() const { return static_cast<bool>(m_DebugLineHook); }

        // ── 调试 ──
        /** 获取栈顶错误信息 */
        LuaError GetLastError() const { return m_LastError; }

        /** 设置错误回调 */
        using ErrorCallback = std::function<void(const LuaError& error)>;
        void SetErrorCallback(ErrorCallback cb) { m_ErrorCallback = std::move(cb); }

        /** 获取底层 lua_State 指针（仅供高级使用） */
        lua_State* GetState() { return m_State; }

    private:
        // 私有辅助
        static int PanicHandler(lua_State* L);
        void SetupBaseAPI();
        void CheckStack(int slots) const;
        bool LoadLuaLibrary(const std::string& path, const std::string& name);

        // ── S5 隔离设施 ──
        void ApplySandbox();                      ///< 剥离危险全局（os.execute/io/require...）
        struct ProfileFrame {
            std::string key;
            std::string source;
            int lineDefined = 0;
            uint64_t startNs = 0;
            uint64_t selfInstructions = 0;
            uint64_t childInstructions = 0;
            uint64_t childNanos = 0;
        };
        struct ProfileAggregate {
            std::string source;
            int lineDefined = 0;
            uint64_t calls = 0;
            uint64_t selfInstructions = 0;
            uint64_t totalInstructions = 0;
            uint64_t selfNanos = 0;
            uint64_t totalNanos = 0;
        };

        static void DispatchHook(lua_State* L, lua_Debug* ar);
        static void* LuaAlloc(void* ud, void* ptr, size_t osize, size_t nsize);
        bool EnterBudget();                       ///< pcall 前挂 hook
        void ExitBudget();                        ///< pcall 后摘 hook
        void BeginExecution(lua_State* L, uint64_t budget);
        void EndExecution(lua_State* L, bool unwindProfile = true);
        void ArmHook(lua_State* L);
        void OnProfileCall(lua_State* L, lua_Debug* ar);
        void OnProfileReturn(lua_State* L);
        void UnwindProfileStack(lua_State* L);
        void ResetMemoryQuotaFlag() { m_MemoryExceeded = false; }
        LuaError MemoryQuotaError() const;
        bool HandleMemoryQuotaFailure(int base, bool notifyErrorCallback);


        // Lua 状态
        lua_State* m_State = nullptr;

        // 注册的 C++ 函数（保持引用避免 GC）
        // shared_ptr keeps each registered std::function alive for the
        // lua lightuserdata upvalue that points at it (RegisterFunction).
        // m_FunctionOwners keeps replaced functions alive until lua_close so
        // old Lua closures still referencing their upvalue cannot dangle.
        std::unordered_map<std::string,
                           std::shared_ptr<std::function<int(lua_State*)>>>
            m_Functions;
        std::vector<std::shared_ptr<std::function<int(lua_State*)>>>
            m_FunctionOwners;

        // 热重载
        std::vector<ScriptWatchEntry> m_WatchedScripts;
        float m_WatchTimer = 0.0f;
        float m_WatchInterval = 1.0f;

        // 沙箱
        bool m_SandboxEnabled = false;

        // 执行预算
        // 内存配额（U2.1）
        size_t m_MemoryLimitBytes = 64ull * 1024ull * 1024ull;
        size_t m_MemoryUsedBytes = 0;
        size_t m_PeakMemoryBytes = 0;
        uint64_t m_TotalAllocatedBytes = 0;
        bool m_MemoryExceeded = false;
        uint64_t m_GcStepCount = 0;
        uint64_t m_GcCycleCount = 0;

        // Hook / budget scope state (U2.4 unified dispatcher)
        bool m_ScopeBudgetEnabled = false;
        uint64_t m_ScopeBudgetRemaining = 0;
        lua_State* m_ScopeState = nullptr;
        int m_HookCountInterval = 0;

        // Profiler state (U2.4)
        bool m_Profiling = false;
        uint64_t m_ProfileStartNs = 0;
        uint64_t m_ProfileEndNs = 0;
        uint64_t m_ProfileTotalInstructions = 0;
        uint64_t m_ProfileTopLevelInstructions = 0;
        uint64_t m_ProfileSampleInterval = 1000;
        std::unordered_map<lua_State*, std::vector<ProfileFrame>> m_ProfileStacks;
        std::unordered_map<std::string, ProfileAggregate> m_ProfileEntries;

        // Debugger line hook (U2.4 DAP)
        DebugLineHook m_DebugLineHook;

        uint64_t m_InstructionBudget = 0;   ///< 0 = 不限制
        bool m_BudgetActive = false;
        bool m_BudgetExceeded = false;

        // 每 VM 确定性随机数状态
        uint64_t m_RngState = 0x9E3779B97F4A7C15ull;

        // 错误
        mutable LuaError m_LastError;
        ErrorCallback m_ErrorCallback;
    };

}} // namespace Engine::Scripting
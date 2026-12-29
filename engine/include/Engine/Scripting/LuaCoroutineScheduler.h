#pragma once

/**
 * @file LuaCoroutineScheduler.h
 * @brief Deterministic Lua coroutine scheduler with per-tick quotas (U2.3).
 *
 * Scripts start managed coroutines through `Engine.coroutine.start(fn, ...)`.
 * Each tick resumes a bounded number of coroutines once in FIFO order
 * (round-robin), applies the LuaEngine instruction/memory quota to every
 * resume, and isolates errors so one failing coroutine cannot break the VM.
 * All coroutine references are released on Clear/Shutdown/Reload.
 */

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <unordered_map>

struct lua_State;

namespace Engine { namespace Scripting {

    class LuaEngine;

    class LuaCoroutineScheduler {
    public:
        struct Config {
            uint32_t maxCoroutines = 64;
            uint32_t maxResumesPerTick = 64;
            /// Per-resume VM instruction budget; 0 inherits LuaEngine's budget.
            uint64_t resumeInstructionBudget = 0;
        };

        struct Stats {
            uint64_t started = 0;
            uint64_t resumed = 0;
            uint64_t yielded = 0;
            uint64_t completed = 0;
            uint64_t failed = 0;
            uint64_t cancelled = 0;
            size_t active = 0;
            size_t pending = 0;
        };

        explicit LuaCoroutineScheduler(LuaEngine& engine);
        ~LuaCoroutineScheduler();

        LuaCoroutineScheduler(const LuaCoroutineScheduler&) = delete;
        LuaCoroutineScheduler& operator=(const LuaCoroutineScheduler&) = delete;

        /// Installs `Engine.coroutine.{start,cancel,count,yield}` into the VM.
        bool Install();
        bool Install(const Config& config);

        /// Advances frame time and resumes up to maxResumes (0 =
        /// Config::maxResumesPerTick) ready coroutines once each in FIFO order.
        /// Coroutines blocked in Engine.wait/waitFixed rotate in place.
        uint32_t Tick(float dt, uint32_t maxResumes = 0);

        /// Advances the deterministic fixed-step counter used by waitFixed.
        void AdvanceFixedStep(uint32_t steps = 1);
        double GetScheduledTimeSeconds() const { return m_TimeAccumulator; }
        uint64_t GetFixedStepCount() const { return m_FixedStepCounter; }

        /// Cancels a queued or suspended coroutine. Returns false if unknown.
        bool Cancel(uint64_t id);

        /// Releases every coroutine reference and clears pending work.
        void Clear();

        /// Same as Clear() and drops the Engine.coroutine table reference.
        void Shutdown();

        bool IsInstalled() const { return m_Installed; }
        size_t ActiveCount() const { return m_Entries.size(); }
        size_t PendingCount() const { return m_Queue.size(); }
        Stats GetStats() const;
        void ResetStats();
        const Config& GetConfig() const { return m_Config; }

        void SetErrorCallback(
            std::function<void(uint64_t id, const std::string& error)> callback);
        const std::string& GetLastError() const { return m_LastError; }

    private:
        enum class WaitKind { None, Seconds, FixedSteps };

        struct Entry {
            uint64_t id = 0;
            int threadRef = -1;
            lua_State* thread = nullptr;
            int pendingArgs = 0;
            bool firstResume = true;
            uint64_t resumes = 0;
            WaitKind waitKind = WaitKind::None;
            double waitDeadlineSeconds = 0.0;
            uint64_t waitTargetFixedStep = 0;
        };

        struct EventSubscription {
            uint64_t id = 0;
            int functionRef = -1;
        };

        void ReleaseEntry(uint64_t id);
        void ReleaseEvents();
        int StartFromLua(lua_State* L);
        int CancelFromLua(lua_State* L);
        int CountFromLua(lua_State* L);
        int YieldFromLua(lua_State* L);
        int WaitFromLua(lua_State* L);
        int WaitFixedFromLua(lua_State* L);
        int OnFromLua(lua_State* L);
        int OffFromLua(lua_State* L);
        int EmitFromLua(lua_State* L);
        static int LuaStart(lua_State* L);
        static int LuaCancel(lua_State* L);
        static int LuaCount(lua_State* L);
        static int LuaYield(lua_State* L);
        static int LuaWait(lua_State* L);
        static int LuaWaitFixed(lua_State* L);
        static int LuaOn(lua_State* L);
        static int LuaOff(lua_State* L);
        static int LuaEmit(lua_State* L);

        LuaEngine& m_Engine;
        Config m_Config;
        bool m_Installed = false;
        uint64_t m_NextId = 1;
        uint64_t m_CurrentCoroutineId = 0;
        std::unordered_map<uint64_t, Entry> m_Entries;
        std::deque<uint64_t> m_Queue;
        std::unordered_map<std::string, std::vector<EventSubscription>>
            m_EventHandlers;
        uint64_t m_NextEventId = 1;
        double m_TimeAccumulator = 0.0;
        uint64_t m_FixedStepCounter = 0;
        Stats m_Stats;
        std::string m_LastError;
        std::function<void(uint64_t, const std::string&)> m_ErrorCallback;
    };

}} // namespace Engine::Scripting

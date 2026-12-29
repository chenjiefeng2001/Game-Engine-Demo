#pragma once

/**
 * @file LuaDebugSession.h
 * @brief Transport-agnostic Debug Adapter Protocol (DAP) session for Lua (U2.4).
 *
 * The session installs a line hook on a LuaEngine and implements a resumable
 * debugger: when a breakpoint/step/pause trigger fires, the VM thread blocks
 * inside the hook while the DAP host inspects heap-copied snapshots (stack
 * frames, locals, globals) and sends continue/next/stepIn/stepOut/disconnect.
 *
 * Wire format is handled by Feed()/DrainRawOutput() using DAP's
 * `Content-Length: N\r\n\r\n<json>` framing; hosts can bridge those bytes to
 * stdio or a TCP socket. Requests/responses/events follow DAP base protocol.
 *
 * Lifecycle: attach before starting the script call; call NotifyExecutionFinished
 * after the worker call returns, then dispose. Disconnect while paused detaches
 * and lets the script run to completion without further stops.
 */

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

struct lua_State;
struct lua_Debug;

namespace Engine { namespace Scripting {

    class LuaEngine;

    struct LuaDebugVariable {
        std::string name;
        std::string value;
        std::string type;
    };

    struct LuaDebugFrameSnapshot {
        int id = 0;
        int depth = 0;
        int line = 0;
        int localsRef = 0;
        std::string name;
        std::string source;
        std::vector<LuaDebugVariable> locals;
    };

    struct LuaDebugStopInfo {
        std::string reason;
        std::string source;
        int line = 0;
        int depth = 0;
        int globalsRef = 0;
        std::vector<LuaDebugFrameSnapshot> frames;
        std::map<int, std::vector<LuaDebugVariable>> variables;
    };

    class LuaDebugSession {
    public:
        explicit LuaDebugSession(LuaEngine& engine,
                                 std::string adapterId = "nova-lua");
        ~LuaDebugSession();

        LuaDebugSession(const LuaDebugSession&) = delete;
        LuaDebugSession& operator=(const LuaDebugSession&) = delete;

        /// Feeds arbitrary byte chunks of framed DAP messages. Partial frames
        /// are buffered; each complete request is handled synchronously.
        void Feed(const std::string& rawBytes);

        /// Returns and removes queued outgoing DAP JSON bodies (unframed).
        std::vector<std::string> DrainMessages();

        /// Returns and removes queued outgoing DAP frames (Content-Length framed).
        std::string DrainRawOutput();

        /// Blocks until at least one outgoing message is queued or timeout.
        bool WaitForMessage(std::chrono::milliseconds timeout);

        /// Frames one JSON body using the DAP Content-Length header.
        static std::string FrameJson(const std::string& jsonBody);

        bool IsPaused() const;
        bool IsDetached() const;
        std::string GetStopReason() const;
        LuaDebugStopInfo GetStopInfo() const;

        /// Host calls this after the debuggee VM call returns so the line hook
        /// can be removed safely and a terminated event is emitted.
        void NotifyExecutionFinished();

        /// Emits a DAP `output` event (category: console/stdout/stderr).
        void PublishOutput(const std::string& category,
                           const std::string& text);

        /// Disables further pauses and wakes a paused worker to continue.
        void Detach();

        /// Optional hook used by a DAP host to start the debuggee after the
        /// client acknowledges configurationDone.
        void SetConfigurationDoneCallback(std::function<void()> callback);
        std::string GetScriptPath() const;

        const std::string& GetAdapterId() const { return m_AdapterId; }

    private:
        enum class StepMode { None, Next, In, Out };

        struct Breakpoint {
            int line = 0;
            std::string condition;
        };

        bool OnLineHook(lua_State* L, lua_Debug* ar);
        void HandleRequestBody(const std::string& body);
        LuaDebugStopInfo CaptureStop(lua_State* L, const std::string& source,
                                     int line, int depth,
                                     const std::string& reason) const;
        bool BreakpointHitLocked(lua_State* L,
                                 const std::string& normalizedSource,
                                 int line);
        bool EvaluateConditions(lua_State* L, int frameId,
                                const std::vector<std::string>& conditions);
        bool EvaluateExpression(lua_State* L, int frameId,
                                const std::string& expression,
                                std::string* outValue, std::string* outType);

        static int CountLuaFrames(lua_State* L);
        static std::string NormalizeSource(const std::string& raw);
        static std::string NormalizePath(const std::string& path);
        static bool PathsMatch(const std::string& a, const std::string& b);
        static void DescribeValue(lua_State* L, int index,
                                  LuaDebugVariable* out);

        int64_t NextSeqLocked() { return m_Seq++; }
        void PushBodyLocked(const std::string& body);
        void PushResponseLocked(int64_t requestSeq, const std::string& command,
                                bool success,
                                const std::string& message,
                                const std::string& bodyJson);
        void PushEventLocked(const std::string& event,
                             const std::string& bodyJson);

        LuaEngine& m_Engine;
        std::string m_AdapterId;

        mutable std::mutex m_Mutex;
        std::condition_variable m_Cv;
        std::deque<std::string> m_Outgoing;
        std::string m_InputBuffer;
        int64_t m_Seq = 1;

        bool m_Initialized = false;
        bool m_Configured = false;
        bool m_Detached = false;
        bool m_Paused = false;
        bool m_ResumeRequested = false;
        bool m_PauseRequested = false;
        bool m_StopOnEntry = false;
        bool m_EntryStopDelivered = false;
        std::string m_ScriptPath;
        StepMode m_StepMode = StepMode::None;
        int m_StepStartDepth = 0;
        std::map<std::string, std::vector<Breakpoint>> m_Breakpoints;
        std::string m_StopReason;
        LuaDebugStopInfo m_StopInfo;

        // Worker-executed evaluate/watch requests while paused.
        bool m_EvaluatePending = false;
        bool m_EvaluateDone = false;
        int m_EvaluateFrameId = 0;
        std::string m_EvaluateExpression;
        bool m_EvaluateSuccess = false;
        std::string m_EvaluateResult;
        std::string m_EvaluateType;
        std::function<void()> m_ConfigurationDoneCallback;
    };

}} // namespace Engine::Scripting

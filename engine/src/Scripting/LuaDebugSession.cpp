#include "Engine/Scripting/LuaDebugSession.h"
#include "Engine/Scripting/LuaEngine.h"
#include "Engine/Core/Log.h"

#include <nlohmann/json.hpp>

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <utility>

namespace Engine { namespace Scripting {

namespace {
    Logger s_Log("LuaDebugSession");

    std::string Basename(const std::string& path) {
        const auto slash = path.find_last_of("/\\");
        return slash == std::string::npos ? path : path.substr(slash + 1);
    }
}

LuaDebugSession::LuaDebugSession(LuaEngine& engine, std::string adapterId)
    : m_Engine(engine), m_AdapterId(std::move(adapterId)) {
    m_Engine.SetDebugLineHook(
        [this](lua_State* L, lua_Debug* ar) { return OnLineHook(L, ar); });
}

LuaDebugSession::~LuaDebugSession() {
    Detach();
    m_Engine.SetDebugLineHook(nullptr);
}

std::string LuaDebugSession::FrameJson(const std::string& jsonBody) {
    return "Content-Length: " + std::to_string(jsonBody.size()) +
           "\r\n\r\n" + jsonBody;
}

void LuaDebugSession::PushBodyLocked(const std::string& body) {
    m_Outgoing.push_back(body);
    m_Cv.notify_all();
}

void LuaDebugSession::PushResponseLocked(
    int64_t requestSeq, const std::string& command, bool success,
    const std::string& message, const std::string& bodyJson) {
    nlohmann::json msg;
    msg["seq"] = NextSeqLocked();
    msg["type"] = "response";
    msg["request_seq"] = requestSeq;
    msg["success"] = success;
    msg["command"] = command;
    if (!message.empty()) msg["message"] = message;
    if (!bodyJson.empty()) {
        auto parsed = nlohmann::json::parse(bodyJson, nullptr, false);
        if (!parsed.is_discarded()) msg["body"] = std::move(parsed);
    }
    PushBodyLocked(msg.dump());
}

void LuaDebugSession::PushEventLocked(const std::string& event,
                                      const std::string& bodyJson) {
    nlohmann::json msg;
    msg["seq"] = NextSeqLocked();
    msg["type"] = "event";
    msg["event"] = event;
    if (!bodyJson.empty()) {
        auto parsed = nlohmann::json::parse(bodyJson, nullptr, false);
        if (!parsed.is_discarded()) msg["body"] = std::move(parsed);
    }
    PushBodyLocked(msg.dump());
}

void LuaDebugSession::Feed(const std::string& rawBytes) {
    m_InputBuffer.append(rawBytes);
    for (;;) {
        size_t headerEnd = m_InputBuffer.find("\r\n\r\n");
        size_t separatorLength = 4;
        if (headerEnd == std::string::npos) {
            headerEnd = m_InputBuffer.find("\n\n");
            separatorLength = 2;
        }
        if (headerEnd == std::string::npos) return;

        const std::string header = m_InputBuffer.substr(0, headerEnd);
        int contentLength = -1;
        size_t lineStart = 0;
        while (lineStart <= header.size()) {
            const size_t lineEnd = header.find('\n', lineStart);
            std::string line = lineEnd == std::string::npos
                                   ? header.substr(lineStart)
                                   : header.substr(lineStart,
                                                   lineEnd - lineStart);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const auto colon = line.find(':');
            if (colon != std::string::npos) {
                std::string name = line.substr(0, colon);
                std::transform(name.begin(), name.end(), name.begin(),
                               [](unsigned char c) {
                                   return static_cast<char>(std::tolower(c));
                               });
                if (name == "content-length") {
                    try {
                        contentLength =
                            std::stoi(line.substr(colon + 1));
                    } catch (...) {
                        contentLength = -1;
                    }
                }
            }
            if (lineEnd == std::string::npos) break;
            lineStart = lineEnd + 1;
        }
        const size_t messageStart = headerEnd + separatorLength;
        if (contentLength < 0 ||
            m_InputBuffer.size() < messageStart +
                                        static_cast<size_t>(contentLength)) {
            if (contentLength < 0) {
                m_InputBuffer.erase(0, messageStart);
                continue;
            }
            return;
        }
        const std::string body =
            m_InputBuffer.substr(messageStart,
                                 static_cast<size_t>(contentLength));
        m_InputBuffer.erase(0, messageStart +
                                    static_cast<size_t>(contentLength));
        HandleRequestBody(body);
    }
}

std::vector<std::string> LuaDebugSession::DrainMessages() {
    std::lock_guard<std::mutex> lock(m_Mutex);
    std::vector<std::string> drained;
    drained.reserve(m_Outgoing.size());
    while (!m_Outgoing.empty()) {
        drained.push_back(std::move(m_Outgoing.front()));
        m_Outgoing.pop_front();
    }
    return drained;
}

std::string LuaDebugSession::DrainRawOutput() {
    std::lock_guard<std::mutex> lock(m_Mutex);
    std::string output;
    while (!m_Outgoing.empty()) {
        output += FrameJson(m_Outgoing.front());
        m_Outgoing.pop_front();
    }
    return output;
}

bool LuaDebugSession::WaitForMessage(std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lock(m_Mutex);
    return m_Cv.wait_for(lock, timeout,
                         [this] { return !m_Outgoing.empty(); });
}

bool LuaDebugSession::IsPaused() const {
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Paused;
}

bool LuaDebugSession::IsDetached() const {
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Detached;
}

std::string LuaDebugSession::GetStopReason() const {
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_StopReason;
}

LuaDebugStopInfo LuaDebugSession::GetStopInfo() const {
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_StopInfo;
}

void LuaDebugSession::NotifyExecutionFinished() {
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Paused = false;
        m_ResumeRequested = false;
        PushEventLocked("terminated", "{}");
    }
    m_Engine.SetDebugLineHook(nullptr);
}

void LuaDebugSession::PublishOutput(const std::string& category,
                                    const std::string& text) {
    std::lock_guard<std::mutex> lock(m_Mutex);
    nlohmann::json body;
    body["category"] = category;
    body["output"] = text;
    PushEventLocked("output", body.dump());
}

void LuaDebugSession::Detach() {
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Detached = true;
        m_PauseRequested = false;
        m_StepMode = StepMode::None;
        if (m_Paused) m_ResumeRequested = true;
    }
    m_Cv.notify_all();
}

void LuaDebugSession::SetConfigurationDoneCallback(
    std::function<void()> callback) {
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_ConfigurationDoneCallback = std::move(callback);
}

std::string LuaDebugSession::GetScriptPath() const {
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_ScriptPath;
}

std::string LuaDebugSession::NormalizeSource(const std::string& raw) {
    if (raw.empty()) return raw;
    size_t start = 0;
    if (raw[0] == '@' || raw[0] == '=') start = 1;
    std::string path = raw.substr(start);
    std::replace(path.begin(), path.end(), '\\', '/');
    return path;
}

std::string LuaDebugSession::NormalizePath(const std::string& pathIn) {
    std::string path = NormalizeSource(pathIn);
    std::replace(path.begin(), path.end(), '\\', '/');
#ifdef _WIN32
    std::transform(path.begin(), path.end(), path.begin(),
                   [](unsigned char c) {
                       return static_cast<char>(std::tolower(c));
                   });
#endif
    return path;
}

bool LuaDebugSession::PathsMatch(const std::string& a,
                                 const std::string& b) {
    if (a.empty() || b.empty()) return false;
    if (a == b) return true;
    if (a.size() < b.size() &&
        b.compare(b.size() - a.size(), a.size(), a) == 0 &&
        b[b.size() - a.size() - 1] == '/') {
        return true;
    }
    if (b.size() < a.size() &&
        a.compare(a.size() - b.size(), b.size(), b) == 0 &&
        a[a.size() - b.size() - 1] == '/') {
        return true;
    }
    return false;
}

bool LuaDebugSession::BreakpointHitLocked(
    lua_State* L, const std::string& normalizedSource, int line) {
    if (line <= 0) return false;
    for (const auto& [path, breakpoints] : m_Breakpoints) {
        if (path != normalizedSource &&
            !PathsMatch(path, normalizedSource)) {
            continue;
        }
        std::vector<std::string> conditions;
        bool unconditional = false;
        for (const auto& breakpoint : breakpoints) {
            if (breakpoint.line != line) continue;
            if (breakpoint.condition.empty()) {
                unconditional = true;
                break;
            }
            conditions.push_back(breakpoint.condition);
        }
        if (unconditional) return true;
        if (!conditions.empty() &&
            EvaluateConditions(L, 0, conditions)) {
            return true;
        }
    }
    return false;
}

namespace {

bool IsUnsafeExpression(const std::string& expression) {
    if (expression.empty() || expression.size() > 512) return true;
    std::string word;
    auto isUnsafeWord = [](const std::string& token) {
        return token == "while" || token == "repeat" || token == "for" ||
               token == "goto" || token == "do" || token == "function";
    };
    for (const char ch : expression) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (std::isalnum(c) || ch == '_') {
            word.push_back(static_cast<char>(std::tolower(c)));
        } else {
            if (isUnsafeWord(word)) return true;
            word.clear();
        }
    }
    return isUnsafeWord(word);
}

int PushEvaluationEnvironment(lua_State* L, int frameId) {
    lua_Debug ar;
    const int level = frameId > 0 ? frameId - 1 : 0;
    if (!lua_getstack(L, level, &ar)) return -1;
    lua_newtable(L);
    const int envIndex = lua_absindex(L, -1);
    lua_newtable(L);
    lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, envIndex);
    lua_Debug localAr = ar;
    for (int i = 1; i <= 64; ++i) {
        const char* name = lua_getlocal(L, &localAr, i);
        if (!name) break;
        if (name[0] == '(') {
            lua_pop(L, 1);
            continue;
        }
        lua_setfield(L, envIndex, name);
    }
    return envIndex;
}

bool RunEvaluationChunk(lua_State* L, int envIndex,
                        const std::string& expression, int nresults,
                        int* outStatus) {
    const std::string code = "return (" + expression + ")";
    if (luaL_loadstring(L, code.c_str()) != LUA_OK) {
        if (outStatus) *outStatus = LUA_ERRSYNTAX;
        return false;
    }
    const char* upvalueName = lua_getupvalue(L, -1, 1);
    if (upvalueName) lua_pop(L, 1);
    lua_pushvalue(L, envIndex);
    if (!lua_setupvalue(L, -2, 1)) lua_pop(L, 1);
    const int status = lua_pcall(L, 0, nresults, 0);
    if (outStatus) *outStatus = status;
    return status == LUA_OK;
}

} // namespace

bool LuaDebugSession::EvaluateConditions(
    lua_State* L, int frameId, const std::vector<std::string>& conditions) {
    if (!L) return false;
    for (const auto& condition : conditions) {
        if (condition.empty()) return true;
        if (IsUnsafeExpression(condition)) continue;
        const int base = lua_gettop(L);
        const int envIndex = PushEvaluationEnvironment(L, frameId);
        if (envIndex < 0) {
            lua_settop(L, base);
            continue;
        }
        bool truthy = false;
        int status = LUA_OK;
        if (RunEvaluationChunk(L, envIndex, condition, 1, &status)) {
            truthy = lua_toboolean(L, -1) != 0;
        } else {
            s_Log.Warn("Breakpoint condition failed: {} ({})",
                       condition,
                       status == LUA_ERRRUN ? "runtime error"
                                            : "syntax error");
        }
        lua_settop(L, base);
        if (truthy) return true;
    }
    return false;
}

bool LuaDebugSession::EvaluateExpression(
    lua_State* L, int frameId, const std::string& expression,
    std::string* outValue, std::string* outType) {
    if (!L || IsUnsafeExpression(expression)) return false;
    const int base = lua_gettop(L);
    const int envIndex = PushEvaluationEnvironment(L, frameId);
    if (envIndex < 0) {
        lua_settop(L, base);
        return false;
    }
    int status = LUA_OK;
    if (!RunEvaluationChunk(L, envIndex, expression, 1, &status)) {
        lua_settop(L, base);
        return false;
    }
    LuaDebugVariable value;
    DescribeValue(L, -1, &value);
    if (outValue) *outValue = value.value;
    if (outType) *outType = value.type;
    lua_settop(L, base);
    return true;
}

int LuaDebugSession::CountLuaFrames(lua_State* L) {
    int count = 0;
    lua_Debug ar;
    for (int level = 0; lua_getstack(L, level, &ar); ++level) {
        lua_Debug info = ar;
        if (!lua_getinfo(L, "S", &info)) continue;
        if (info.what && info.what[0] == 'C') continue;
        ++count;
    }
    return count;
}

void LuaDebugSession::DescribeValue(lua_State* L, int index,
                                    LuaDebugVariable* out) {
    if (!out) return;
    const int absIndex = lua_absindex(L, index);
    switch (lua_type(L, absIndex)) {
        case LUA_TNIL:
            out->type = "nil";
            out->value = "nil";
            break;
        case LUA_TBOOLEAN:
            out->type = "boolean";
            out->value = lua_toboolean(L, absIndex) ? "true" : "false";
            break;
        case LUA_TNUMBER:
            if (lua_isinteger(L, absIndex)) {
                out->type = "integer";
                out->value =
                    std::to_string(lua_tointeger(L, absIndex));
            } else {
                out->type = "number";
                char buffer[64];
                std::snprintf(buffer, sizeof(buffer), "%.14g",
                              static_cast<double>(
                                  lua_tonumber(L, absIndex)));
                out->value = buffer;
            }
            break;
        case LUA_TSTRING: {
            out->type = "string";
            size_t length = 0;
            const char* text = lua_tolstring(L, absIndex, &length);
            out->value = text ? std::string(text, std::min<size_t>(length, 256))
                              : std::string();
            break;
        }
        case LUA_TTABLE:
            out->type = "table";
            out->value = "{table}";
            break;
        case LUA_TFUNCTION:
            out->type = "function";
            out->value = "<function>";
            break;
        case LUA_TTHREAD:
            out->type = "thread";
            out->value = "<thread>";
            break;
        default:
            out->type = "userdata";
            out->value = "<userdata>";
            break;
    }
}

bool LuaDebugSession::OnLineHook(lua_State* L, lua_Debug* ar) {
    if (!L || !ar) return true;
    lua_Debug info = *ar;
    if (!lua_getinfo(L, "Sl", &info)) return true;
    const int line = info.currentline > 0 ? info.currentline : ar->currentline;
    const std::string source = NormalizeSource(info.source ? info.source : "");
    const int depth = CountLuaFrames(L);
    const std::string normalizedSource = NormalizePath(source);

    bool shouldPause = false;
    std::string reason;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_Detached || !m_Initialized || !m_Configured) return true;
        if (m_StopOnEntry && !m_EntryStopDelivered) {
            shouldPause = true;
            reason = "entry";
            m_EntryStopDelivered = true;
        } else if (m_StepMode != StepMode::None) {
            bool stepHit = false;
            switch (m_StepMode) {
                case StepMode::Next:
                    stepHit = depth <= m_StepStartDepth;
                    break;
                case StepMode::In:
                    stepHit = true;
                    break;
                case StepMode::Out:
                    stepHit = depth < m_StepStartDepth;
                    break;
                case StepMode::None:
                    break;
            }
            if (stepHit) {
                shouldPause = true;
                reason = "step";
                m_StepMode = StepMode::None;
            }
        }
        if (!shouldPause && m_PauseRequested) {
            shouldPause = true;
            reason = "pause";
            m_PauseRequested = false;
        }
        if (!shouldPause &&
            BreakpointHitLocked(L, normalizedSource, line)) {
            shouldPause = true;
            reason = "breakpoint";
        }
        if (!shouldPause) return true;
    }

    LuaDebugStopInfo snapshot =
        CaptureStop(L, source, line, depth, reason);
    {
        std::unique_lock<std::mutex> lock(m_Mutex);
        if (m_Detached) return true;
        m_StopReason = reason;
        m_StopInfo = std::move(snapshot);
        m_Paused = true;
        m_ResumeRequested = false;
        nlohmann::json stopBody;
        stopBody["reason"] = reason;
        stopBody["threadId"] = 1;
        stopBody["allThreadsStopped"] = true;
        PushEventLocked("stopped", stopBody.dump());
        m_Cv.wait(lock, [this] {
            return m_ResumeRequested || m_Detached || m_EvaluatePending;
        });
        while (m_EvaluatePending && !m_Detached) {
            const std::string expression = m_EvaluateExpression;
            const int frameId = m_EvaluateFrameId;
            m_EvaluatePending = false;
            lock.unlock();
            std::string value;
            std::string type;
            const bool ok =
                EvaluateExpression(L, frameId, expression, &value, &type);
            lock.lock();
            m_EvaluateSuccess = ok;
            m_EvaluateResult = std::move(value);
            m_EvaluateType = std::move(type);
            m_EvaluateDone = true;
            m_Cv.notify_all();
            m_Cv.wait(lock, [this] {
                return m_ResumeRequested || m_Detached || m_EvaluatePending;
            });
        }
        m_EvaluatePending = false;
        m_Paused = false;
        m_ResumeRequested = false;
    }
    return true;
}

LuaDebugStopInfo LuaDebugSession::CaptureStop(
    lua_State* L, const std::string& source, int line, int depth,
    const std::string& reason) const {
    LuaDebugStopInfo info;
    info.reason = reason;
    info.source = source;
    info.line = line;
    info.depth = depth;

    int luaIndex = 0;
    lua_Debug ar;
    for (int level = 0; lua_getstack(L, level, &ar); ++level) {
        lua_Debug frameInfo = ar;
        if (!lua_getinfo(L, "Sln", &frameInfo)) continue;
        if (frameInfo.what && frameInfo.what[0] == 'C') continue;

        LuaDebugFrameSnapshot frame;
        frame.id = level + 1;
        frame.depth = depth - luaIndex;
        ++luaIndex;
        if (frameInfo.name && frameInfo.name[0]) {
            frame.name = frameInfo.name;
        } else if (frameInfo.what &&
                   std::string(frameInfo.what) == "main") {
            frame.name = "main chunk";
        } else {
            frame.name = "function";
        }
        frame.source = NormalizeSource(
            frameInfo.source
                ? frameInfo.source
                : (frameInfo.short_src ? frameInfo.short_src : ""));
        frame.line = frameInfo.currentline > 0 ? frameInfo.currentline : line;
        if (level == 0) {
            if (!source.empty()) frame.source = source;
            if (line > 0) frame.line = line;
        }

        lua_Debug localAr = ar;
        lua_Debug infoCopy = ar;
        if (lua_getinfo(L, "S", &infoCopy)) {
            for (int i = 1; i <= 64; ++i) {
                const char* localName = lua_getlocal(L, &localAr, i);
                if (!localName) break;
                LuaDebugVariable variable;
                variable.name = localName;
                DescribeValue(L, -1, &variable);
                lua_pop(L, 1);
                if (!variable.name.empty() && variable.name[0] == '(') {
                    continue;
                }
                frame.locals.push_back(std::move(variable));
            }
        }
        frame.localsRef = 1000 + frame.id;
        info.variables[frame.localsRef] = frame.locals;
        info.frames.push_back(std::move(frame));
    }

    std::vector<LuaDebugVariable> globals;
    lua_pushglobaltable(L);
    lua_pushnil(L);
    while (lua_next(L, -2)) {
        if (lua_type(L, -2) == LUA_TSTRING) {
            LuaDebugVariable variable;
            variable.name = lua_tostring(L, -2);
            DescribeValue(L, -1, &variable);
            globals.push_back(std::move(variable));
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    std::sort(globals.begin(), globals.end(),
              [](const LuaDebugVariable& a, const LuaDebugVariable& b) {
                  return a.name < b.name;
              });
    info.globalsRef = 100000;
    info.variables[info.globalsRef] = std::move(globals);
    return info;
}

void LuaDebugSession::HandleRequestBody(const std::string& body) {
    auto request = nlohmann::json::parse(body, nullptr, false);
    if (request.is_discarded() || !request.is_object()) return;
    const int64_t requestSeq = request.value("seq", int64_t{0});
    const std::string command = request.value("command", std::string());
    nlohmann::json arguments = nlohmann::json::object();
    if (request.contains("arguments") && request["arguments"].is_object()) {
        arguments = request["arguments"];
    }

    std::unique_lock<std::mutex> lock(m_Mutex);
    auto respond = [&](bool success, const std::string& message,
                       const nlohmann::json& bodyJson = nlohmann::json()) {
        PushResponseLocked(requestSeq, command, success, message,
                           bodyJson.is_null() ? std::string()
                                              : bodyJson.dump());
    };

    if (command == "initialize") {
        m_Initialized = true;
        nlohmann::json capabilities;
        capabilities["supportsConfigurationDoneRequest"] = true;
        capabilities["supportsConditionalBreakpoints"] = true;
        capabilities["supportsHitConditionalBreakpoints"] = false;
        capabilities["supportsFunctionBreakpoints"] = false;
        capabilities["supportsEvaluateForHovers"] = false;
        capabilities["supportsStepBack"] = false;
        capabilities["supportsSetVariable"] = false;
        capabilities["supportsRestartRequest"] = false;
        capabilities["exceptionBreakpointFilters"] =
            nlohmann::json::array();
        nlohmann::json responseBody;
        responseBody["capabilities"] = std::move(capabilities);
        respond(true, "", responseBody);
        PushEventLocked("initialized", "{}");
        return;
    }
    if (command == "launch" || command == "attach") {
        std::string program;
        if (arguments.contains("program") &&
            arguments["program"].is_string()) {
            program = arguments["program"].get<std::string>();
        } else if (arguments.contains("script") &&
                   arguments["script"].is_string()) {
            program = arguments["script"].get<std::string>();
        }
        if (program.empty()) {
            respond(false, "launch requires a program path");
            return;
        }
        m_ScriptPath = program;
        m_StopOnEntry = arguments.value("stopOnEntry", false);
        m_EntryStopDelivered = false;
        respond(true, "");
        return;
    }
    if (command == "setBreakpoints") {
        std::string path;
        if (arguments.contains("source") &&
            arguments["source"].is_object() &&
            arguments["source"].contains("path") &&
            arguments["source"]["path"].is_string()) {
            path = arguments["source"]["path"].get<std::string>();
        }
        if (path.empty()) {
            respond(false, "setBreakpoints requires source.path");
            return;
        }
        const std::string normalized = NormalizePath(path);
        std::vector<Breakpoint> breakpoints;
        nlohmann::json verified = nlohmann::json::array();
        const auto& requested =
            arguments.contains("breakpoints") &&
                    arguments["breakpoints"].is_array()
                ? arguments["breakpoints"]
                : nlohmann::json::array();
        int id = 1;
        for (const auto& bp : requested) {
            const int line = bp.value("line", 0);
            std::string condition;
            if (bp.contains("condition") && bp["condition"].is_string()) {
                condition = bp["condition"].get<std::string>();
            }
            const bool conditionValid =
                condition.empty() || !IsUnsafeExpression(condition);
            nlohmann::json entry;
            entry["id"] = id++;
            entry["verified"] = line > 0 && conditionValid;
            entry["line"] = line;
            if (!conditionValid) {
                entry["message"] = "invalid or unsupported condition";
            }
            nlohmann::json source;
            source["path"] = path;
            entry["source"] = source;
            verified.push_back(std::move(entry));
            if (line > 0 && conditionValid) {
                breakpoints.push_back(Breakpoint{line, std::move(condition)});
            }
        }
        if (breakpoints.empty()) {
            m_Breakpoints.erase(normalized);
        } else {
            m_Breakpoints[normalized] = std::move(breakpoints);
        }
        nlohmann::json responseBody;
        responseBody["breakpoints"] = std::move(verified);
        respond(true, "", responseBody);
        return;
    }
    if (command == "configurationDone") {
        m_Configured = true;
        respond(true, "");
        const auto callback = m_ConfigurationDoneCallback;
        if (callback) {
            lock.unlock();
            try {
                callback();
            } catch (...) {
            }
        }
        return;
    }
    if (command == "setExceptionBreakpoints") {
        nlohmann::json responseBody;
        responseBody["breakpoints"] = nlohmann::json::array();
        respond(true, "", responseBody);
        return;
    }
    if (command == "threads") {
        nlohmann::json threads = nlohmann::json::array();
        nlohmann::json thread;
        thread["id"] = 1;
        thread["name"] = "main";
        threads.push_back(std::move(thread));
        nlohmann::json responseBody;
        responseBody["threads"] = std::move(threads);
        respond(true, "", responseBody);
        return;
    }
    if (command == "stackTrace") {
        if (!m_Paused) {
            respond(false, "debuggee is not paused");
            return;
        }
        const int startFrame = std::max(0, arguments.value("startFrame", 0));
        const int levels = std::max(0, arguments.value("levels", 0));
        const int total =
            static_cast<int>(m_StopInfo.frames.size());
        nlohmann::json stackFrames = nlohmann::json::array();
        int end = total;
        if (levels > 0) end = std::min(total, startFrame + levels);
        for (int i = startFrame; i < end; ++i) {
            const auto& frame = m_StopInfo.frames[static_cast<size_t>(i)];
            nlohmann::json item;
            item["id"] = frame.id;
            item["name"] = frame.name;
            item["line"] = frame.line;
            item["column"] = 1;
            nlohmann::json source;
            source["name"] = Basename(frame.source);
            source["path"] = frame.source;
            item["source"] = std::move(source);
            stackFrames.push_back(std::move(item));
        }
        nlohmann::json responseBody;
        responseBody["stackFrames"] = std::move(stackFrames);
        responseBody["totalFrames"] = total;
        respond(true, "", responseBody);
        return;
    }
    if (command == "scopes") {
        if (!m_Paused) {
            respond(false, "debuggee is not paused");
            return;
        }
        const int frameId = arguments.value("frameId", 0);
        const LuaDebugFrameSnapshot* frame = nullptr;
        for (const auto& candidate : m_StopInfo.frames) {
            if (candidate.id == frameId) {
                frame = &candidate;
                break;
            }
        }
        if (!frame) {
            respond(false, "unknown frameId");
            return;
        }
        nlohmann::json scopes = nlohmann::json::array();
        nlohmann::json locals;
        locals["name"] = "Locals";
        locals["presentationHint"] = "locals";
        locals["variablesReference"] = frame->localsRef;
        locals["expensive"] = false;
        scopes.push_back(std::move(locals));
        nlohmann::json globals;
        globals["name"] = "Globals";
        globals["variablesReference"] = m_StopInfo.globalsRef;
        globals["expensive"] = false;
        scopes.push_back(std::move(globals));
        nlohmann::json responseBody;
        responseBody["scopes"] = std::move(scopes);
        respond(true, "", responseBody);
        return;
    }
    if (command == "variables") {
        const int reference = arguments.value("variablesReference", 0);
        const auto it = m_StopInfo.variables.find(reference);
        if (it == m_StopInfo.variables.end()) {
            respond(false, "unknown variablesReference");
            return;
        }
        nlohmann::json variables = nlohmann::json::array();
        for (const auto& variable : it->second) {
            nlohmann::json item;
            item["name"] = variable.name;
            item["value"] = variable.value;
            item["type"] = variable.type;
            item["variablesReference"] = 0;
            variables.push_back(std::move(item));
        }
        nlohmann::json responseBody;
        responseBody["variables"] = std::move(variables);
        respond(true, "", responseBody);
        return;
    }
    if (command == "pause") {
        m_PauseRequested = true;
        respond(true, "");
        return;
    }
    if (command == "continue") {
        nlohmann::json responseBody;
        responseBody["allThreadsContinued"] = true;
        respond(true, "", responseBody);
        if (m_Paused) {
            m_StepMode = StepMode::None;
            m_ResumeRequested = true;
            nlohmann::json continued;
            continued["threadId"] = 1;
            continued["allThreadsContinued"] = true;
            PushEventLocked("continued", continued.dump());
            m_Cv.notify_all();
        }
        return;
    }
    if (command == "next" || command == "stepIn" || command == "stepOut") {
        if (!m_Paused) {
            respond(false, "debuggee is not paused");
            return;
        }
        if (command == "next") m_StepMode = StepMode::Next;
        else if (command == "stepIn") m_StepMode = StepMode::In;
        else m_StepMode = StepMode::Out;
        m_StepStartDepth = m_StopInfo.depth;
        m_ResumeRequested = true;
        respond(true, "");
        m_Cv.notify_all();
        return;
    }
    if (command == "disconnect") {
        m_Detached = true;
        m_PauseRequested = false;
        m_StepMode = StepMode::None;
        respond(true, "");
        if (m_Paused) {
            m_ResumeRequested = true;
            m_Cv.notify_all();
        }
        return;
    }
    if (command == "evaluate") {
        if (!m_Paused) {
            respond(false, "debuggee is not paused");
            return;
        }
        const std::string expression =
            arguments.value("expression", std::string());
        if (expression.empty()) {
            respond(false, "evaluate requires an expression");
            return;
        }
        int frameId = arguments.value("frameId", 0);
        if (frameId == 0 && !m_StopInfo.frames.empty()) {
            frameId = m_StopInfo.frames[0].id;
        }
        m_EvaluateExpression = expression;
        m_EvaluateFrameId = frameId;
        m_EvaluatePending = true;
        m_EvaluateDone = false;
        m_Cv.notify_all();
        m_Cv.wait(lock, [this] {
            return m_EvaluateDone || m_Detached;
        });
        if (!m_EvaluateDone) {
            respond(false, "debugger detached");
            return;
        }
        if (!m_EvaluateSuccess) {
            respond(false, "evaluation failed");
            return;
        }
        nlohmann::json responseBody;
        responseBody["result"] = m_EvaluateResult;
        responseBody["type"] = m_EvaluateType;
        responseBody["variablesReference"] = 0;
        respond(true, "", responseBody);
        return;
    }
    respond(false, "unsupported command: " + command);
}

}} // namespace Engine::Scripting

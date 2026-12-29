#include "Engine/Scripting/LuaTypeStubs.h"
#include "Engine/Scripting/ScriptAPI.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

namespace Engine { namespace Scripting { namespace LuaTypeStubs {

namespace {

    LuaApiStubEntry EngineMember(
        const std::string& domain, const std::string& name,
        std::vector<LuaApiParameter> parameters, std::string returnType,
        std::string summary) {
        LuaApiStubEntry entry;
        entry.kind = LuaApiStubKind::EngineMember;
        entry.domain = domain;
        entry.name = name;
        entry.parameters = std::move(parameters);
        entry.returnType = std::move(returnType);
        entry.summary = std::move(summary);
        return entry;
    }

    LuaApiStubEntry GlobalFunction(
        const std::string& name, std::vector<LuaApiParameter> parameters,
        std::string returnType, std::string summary) {
        LuaApiStubEntry entry;
        entry.kind = LuaApiStubKind::GlobalFunction;
        entry.name = name;
        entry.parameters = std::move(parameters);
        entry.returnType = std::move(returnType);
        entry.summary = std::move(summary);
        return entry;
    }

    LuaApiStubEntry LifecycleCallback(
        const std::string& name, std::vector<LuaApiParameter> parameters,
        std::string summary) {
        LuaApiStubEntry entry;
        entry.kind = LuaApiStubKind::LifecycleCallback;
        entry.name = name;
        entry.parameters = std::move(parameters);
        entry.summary = std::move(summary);
        return entry;
    }

    std::string ClassNameForDomain(const std::string& domain) {
        if (domain == "Engine") return "EngineAPI";
        std::string suffix = domain;
        if (suffix.rfind("Engine.", 0) == 0) suffix = suffix.substr(7);
        std::string className = "Engine";
        bool upper = true;
        for (const char ch : suffix) {
            if (ch == '.') {
                upper = true;
                continue;
            }
            const unsigned char c = static_cast<unsigned char>(ch);
            if (upper) {
                className.push_back(
                    static_cast<char>(std::toupper(c)));
                upper = false;
            } else {
                className.push_back(ch);
            }
        }
        return className;
    }

    std::string FormatFunType(const LuaApiStubEntry& entry) {
        std::ostringstream out;
        out << "fun(";
        bool first = true;
        for (const auto& parameter : entry.parameters) {
            if (!first) out << ", ";
            first = false;
            if (parameter.name == "...") {
                out << "...";
            } else {
                out << parameter.name;
                if (parameter.optional) out << "?";
                out << ": " << parameter.type;
            }
        }
        out << ")";
        if (!entry.returnType.empty()) out << ": " << entry.returnType;
        return out.str();
    }

    std::string FormatCallableParameters(const LuaApiStubEntry& entry) {
        std::ostringstream out;
        bool first = true;
        for (const auto& parameter : entry.parameters) {
            if (!first) out << ", ";
            first = false;
            out << parameter.name;
        }
        return out.str();
    }

    std::string FormatSignature(const LuaApiStubEntry& entry) {
        std::ostringstream out;
        out << "(";
        bool first = true;
        for (const auto& parameter : entry.parameters) {
            if (!first) out << ", ";
            first = false;
            if (parameter.name == "...") {
                out << "...";
            } else {
                out << parameter.name;
                if (parameter.optional) out << "?";
                out << ": " << parameter.type;
            }
        }
        out << ")";
        if (!entry.returnType.empty()) out << " -> " << entry.returnType;
        return out.str();
    }

} // namespace

double GetApiVersion() { return ScriptAPI::GetApiVersion(); }

const std::vector<LuaApiStubEntry>& GetManifest() {
    static const std::vector<LuaApiStubEntry> manifest = {
        // ── Lua base helpers installed by LuaEngine::SetupBaseAPI ──
        GlobalFunction("print", {{"...", "any", false}}, "",
            "Logs values to the engine log, tab-separated."),
        GlobalFunction("log_error", {{"value", "any", false}}, "",
            "Logs an error value to the engine log."),
        GlobalFunction("clamp", {
            {"v", "number", false},
            {"mn", "number", false},
            {"mx", "number", false}},
            "number", "Clamps v into [mn, mx]."),
        GlobalFunction("lerp", {
            {"a", "number", false},
            {"b", "number", false},
            {"t", "number", false}},
            "number", "Linearly interpolates from a to b by t."),

        // ── Engine root ──
        LuaApiStubEntry{LuaApiStubKind::EngineConstant, "Engine", "api_version",
            {}, "", "Scripting API contract version.", "number"},

        EngineMember("Engine", "random", {
            {"low", "number", true},
            {"high", "number", true}},
            "number",
            "Deterministic per-VM random number. random() -> [0,1), "
            "random(high) -> [0,high), random(low, high) -> [low,high)."),

        // ── Engine.log ──
        EngineMember("Engine.log", "info",
            {{"msg", "string", false}}, "", "Writes an info line to the engine log."),
        EngineMember("Engine.log", "warn",
            {{"msg", "string", false}}, "", "Writes a warning line to the engine log."),
        EngineMember("Engine.log", "error",
            {{"msg", "string", false}}, "", "Writes an error line to the engine log."),

        // ── Engine.time ──
        EngineMember("Engine.time", "now", {}, "number",
            "Seconds since the engine clock origin."),

        // ── Engine.ui ──
        EngineMember("Engine.ui", "text",
            {{"message", "string", false}}, "",
            "Pushes a HUD text message for the next rendered frame."),

        // ── Engine.input ──
        EngineMember("Engine.input", "is_down",
            {{"key", "string", false}}, "boolean",
            "True when the named key is currently held."),

        // ── Engine.entity ──
        EngineMember("Engine.entity", "spawn",
            {{"name", "string", false}}, "integer|nil",
            "Spawns a scene entity and returns its stable handle."),
        EngineMember("Engine.entity", "find",
            {{"name", "string", false}}, "integer|nil",
            "Finds the lowest live handle with the given name."),
        EngineMember("Engine.entity", "destroy",
            {{"handle", "integer", false}}, "boolean",
            "Destroys an entity and invalidates its handles."),

        // ── Engine.transform ──
        EngineMember("Engine.transform", "get_position",
            {{"handle", "integer", false}}, "number, number, number",
            "Returns the entity world position x, y, z (nil when stale)."),
        EngineMember("Engine.transform", "set_position",
            {{"handle", "integer", false},
             {"x", "number", false},
             {"y", "number", false},
             {"z", "number", false}},
            "boolean", "Sets the entity world position."),
        EngineMember("Engine.transform", "translate",
            {{"handle", "integer", false},
             {"dx", "number", false},
             {"dy", "number", false},
             {"dz", "number", false}},
            "boolean", "Translates the entity by dx, dy, dz."),
        EngineMember("Engine.transform", "get_rotation",
            {{"handle", "integer", false}}, "number, number, number",
            "Returns the entity Euler rotation x, y, z in degrees."),
        EngineMember("Engine.transform", "set_rotation",
            {{"handle", "integer", false},
             {"x", "number", false},
             {"y", "number", false},
             {"z", "number", false}},
            "boolean", "Sets the entity Euler rotation in degrees."),
        EngineMember("Engine.transform", "get_scale",
            {{"handle", "integer", false}}, "number, number, number",
            "Returns the entity local scale x, y, z."),
        EngineMember("Engine.transform", "set_scale",
            {{"handle", "integer", false},
             {"x", "number", false},
             {"y", "number", false},
             {"z", "number", false}},
            "boolean", "Sets the entity local scale."),

        // ── Engine.component ──
        EngineMember("Engine.component", "add",
            {{"entity", "integer", false},
             {"type", "string", false}},
            "boolean", "Adds a component by registered type name."),
        EngineMember("Engine.component", "has",
            {{"entity", "integer", false},
             {"type", "string", false}},
            "boolean", "Checks whether the entity has the component type."),
        EngineMember("Engine.component", "get",
            {{"entity", "integer", false},
             {"type", "string", false}},
            "integer|nil", "Returns a stable component handle or nil."),
        EngineMember("Engine.component", "remove",
            {{"entity", "integer", false},
             {"type", "string", false}},
            "boolean", "Removes a component and invalidates its handle."),
        EngineMember("Engine.component", "get_number",
            {{"component", "integer", false},
             {"property", "string", false}},
            "number|nil", "Reads a Float or Int component property."),
        EngineMember("Engine.component", "set_number",
            {{"component", "integer", false},
             {"property", "string", false},
             {"value", "number", false}},
            "boolean", "Writes a Float or Int component property."),
        EngineMember("Engine.component", "get_bool",
            {{"component", "integer", false},
             {"property", "string", false}},
            "boolean|nil", "Reads a Bool component property."),
        EngineMember("Engine.component", "set_bool",
            {{"component", "integer", false},
             {"property", "string", false},
             {"value", "boolean", false}},
            "boolean", "Writes a Bool component property."),
        EngineMember("Engine.component", "get_string",
            {{"component", "integer", false},
             {"property", "string", false}},
            "string|nil", "Reads a String component property."),
        EngineMember("Engine.component", "set_string",
            {{"component", "integer", false},
             {"property", "string", false},
             {"value", "string", false}},
            "boolean", "Writes a String component property."),

        // ── Deterministic scheduling + event bus (U2.7) ──
        EngineMember("Engine", "wait", {
            {"seconds", "number", false}},
            "",
            "Suspends the current managed coroutine until frame time advances "
            "by at least seconds."),
        EngineMember("Engine", "waitFixed", {
            {"steps", "integer", false}},
            "",
            "Suspends the current managed coroutine for a fixed number of "
            "OnFixedUpdate steps."),
        EngineMember("Engine", "on", {
            {"eventName", "string", false},
            {"handler", "function", false}},
            "integer",
            "Registers an event handler and returns its subscription id."),
        EngineMember("Engine", "off", {
            {"eventName", "string", false},
            {"subscriptionId", "integer", false}},
            "boolean",
            "Unregisters an event handler subscription."),
        EngineMember("Engine", "emit", {
            {"eventName", "string", false},
            {"...", "any", false}},
            "integer",
            "Synchronously invokes handlers in subscription order and returns "
            "the invoked count; handler errors are isolated."),

        // ── Engine.coroutine (managed scheduler, U2.3) ──
        EngineMember("Engine.coroutine", "start", {
            {"fn", "function", false},
            {"...", "any", false}},
            "integer|nil, string|nil",
            "Starts a managed coroutine queued for the next frame tick; "
            "returns its id or nil plus a quota error."),
        EngineMember("Engine.coroutine", "cancel",
            {{"id", "integer", false}}, "boolean",
            "Cancels a queued or suspended managed coroutine."),
        EngineMember("Engine.coroutine", "count", {}, "integer",
            "Number of active managed coroutines."),
        EngineMember("Engine.coroutine", "yield", {
            {"...", "any", false}},
            "...",
            "Yields from the current managed coroutine until its next tick."),

        // ── Lifecycle callbacks (optional script entry points) ──
        LifecycleCallback("OnCreate", {},
            "Called once after the script loads."),
        LifecycleCallback("OnUpdate", {{"dt", "number", false}},
            "Called once per rendered frame with delta seconds."),
        LifecycleCallback("OnFixedUpdate", {{"fixedDt", "number", false}},
            "Called once per fixed simulation step."),
        LifecycleCallback("OnDestroy", {},
            "Called before the script instance shuts down or reloads."),
    };
    return manifest;
}

std::string Build() {
    const auto& manifest = GetManifest();
    std::map<std::string, std::vector<const LuaApiStubEntry*>> domainMembers;
    std::vector<const LuaApiStubEntry*> roots;
    std::vector<const LuaApiStubEntry*> constants;
    std::vector<const LuaApiStubEntry*> globals;
    std::vector<const LuaApiStubEntry*> callbacks;
    std::vector<std::string> domains;

    for (const auto& entry : manifest) {
        switch (entry.kind) {
            case LuaApiStubKind::EngineMember:
                domainMembers[entry.domain].push_back(&entry);
                if (std::find(domains.begin(), domains.end(), entry.domain) ==
                    domains.end()) {
                    domains.push_back(entry.domain);
                }
                break;
            case LuaApiStubKind::EngineConstant:
                constants.push_back(&entry);
                break;
            case LuaApiStubKind::GlobalFunction:
                globals.push_back(&entry);
                break;
            case LuaApiStubKind::LifecycleCallback:
                callbacks.push_back(&entry);
                break;
        }
    }

    std::ostringstream out;
    out << "---@meta\n";
    out << "---@diagnostic disable: duplicate-set-field, unused-local\n";
    out << "--- Nova scripting API type stubs (API Contract v"
        << GetApiVersion() << ").\n";
    out << "--- Generated by Engine::Scripting::LuaTypeStubs::Build(); do not edit by hand.\n";
    out << "--- Keep the manifest in LuaTypeStubs.cpp authoritative; exported to "
           ".nova/types/engine_api.d.lua per project.\n\n";

    // Subdomain classes first (excluding the root EngineAPI).
    for (const auto& domain : domains) {
        if (domain == "Engine") continue;
        out << "---@class " << ClassNameForDomain(domain) << "\n";
        for (const auto* entry : domainMembers[domain]) {
            out << "--- " << entry->summary << "\n";
            out << "---@field " << entry->name << " " << FormatFunType(*entry) << "\n";
        }
        out << ClassNameForDomain(domain) << " = {}\n\n";
    }

    // Root Engine table.
    out << "---@class EngineAPI\n";
    for (const auto* entry : constants) {
        out << "--- " << entry->summary << "\n";
        out << "---@field " << entry->name << " " << entry->constantType << "\n";
    }
    for (const auto* entry : domainMembers["Engine"]) {
        out << "--- " << entry->summary << "\n";
        out << "---@field " << entry->name << " " << FormatFunType(*entry) << "\n";
    }
    for (const auto& domain : domains) {
        if (domain == "Engine") continue;
        std::string fieldName = domain;
        if (fieldName.rfind("Engine.", 0) == 0) fieldName = fieldName.substr(7);
        const auto dot = fieldName.find('.');
        if (dot != std::string::npos) continue; // only direct children of Engine
        out << "---@field " << fieldName << " "
            << ClassNameForDomain(domain) << "\n";
    }
    out << "---@type EngineAPI\n";
    out << "Engine = {}\n\n";

    // Documented Engine function signatures for hover/details.
    out << "---@class NovaScriptApiReference\n";
    out << "NovaScriptApiReference = {}\n\n";
    for (const auto& domain : domains) {
        for (const auto* entry : domainMembers[domain]) {
            const std::string qualified =
                domain == "Engine" ? "Engine." + entry->name
                                   : domain + "." + entry->name;
            out << "--- `" << qualified << FormatSignature(*entry) << "`\n";
            out << "--- " << entry->summary << "\n";
            if (!entry->returnType.empty()) {
                out << "---@return " << entry->returnType << "\n";
            }
            out << "-- luacheck: ignore\n";
            out << "-- " << qualified << "\n";
        }
    }
    out << "\n";

    // Global helpers.
    for (const auto* entry : globals) {
        out << "--- " << entry->summary << "\n";
        for (const auto& parameter : entry->parameters) {
            if (parameter.name == "...") {
                out << "---@param ... " << parameter.type << "\n";
            } else {
                out << "---@param " << parameter.name;
                if (parameter.optional) out << "?";
                out << " " << parameter.type << "\n";
            }
        }
        if (!entry->returnType.empty()) {
            out << "---@return " << entry->returnType << "\n";
        }
        out << "function " << entry->name << "("
            << FormatCallableParameters(*entry) << ") end\n\n";
    }

    // Lifecycle callbacks.
    for (const auto* entry : callbacks) {
        out << "--- " << entry->summary << "\n";
        for (const auto& parameter : entry->parameters) {
            out << "---@param " << parameter.name << " " << parameter.type << "\n";
        }
        out << "function " << entry->name << "("
            << FormatCallableParameters(*entry) << ") end\n\n";
    }

    out << "--- Persistent table preserved across hot reloads.\n";
    out << "---@type table\n";
    out << "_PERSIST = _PERSIST or {}\n";

    return out.str();
}

bool WriteProjectTypes(const std::string& projectRoot, std::string* error) {
    if (error) error->clear();
    if (projectRoot.empty()) {
        if (error) *error = "project root is empty";
        return false;
    }
    const std::filesystem::path target =
        std::filesystem::path(projectRoot) / ".nova" / "types" /
        "engine_api.d.lua";
    return WriteFile(target.string(), error);
}

bool WriteFile(const std::string& path, std::string* error) {
    if (error) error->clear();
    if (path.empty()) {
        if (error) *error = "stub output path is empty";
        return false;
    }
    const std::filesystem::path target(path);
    std::error_code ec;
    if (target.has_parent_path()) {
        std::filesystem::create_directories(target.parent_path(), ec);
        if (ec) {
            if (error) *error = "failed to create stub directory: " + ec.message();
            return false;
        }
    }
    const std::filesystem::path temp = target.string() + ".tmp";
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        if (!file) {
            if (error) *error = "failed to open stub temp file for writing";
            return false;
        }
        const std::string content = Build();
        file.write(content.data(), static_cast<std::streamsize>(content.size()));
        if (!file.good()) {
            if (error) *error = "failed to write stub temp file";
            return false;
        }
    }
    std::filesystem::remove(target, ec);
    ec.clear();
    std::filesystem::rename(temp, target, ec);
    if (ec) {
        std::filesystem::remove(temp, ec);
        if (error) *error = "failed to replace stub file: " + ec.message();
        return false;
    }
    return true;
}

}}}

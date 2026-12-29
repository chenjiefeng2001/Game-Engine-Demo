#include "EditorScriptHost.h"

#include "Engine/Scripting/LuaEngine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <vector>

// Minimal Lua C API surface used by the recording bindings. Declared here
// instead of including lua.hpp so the bridge does not depend on the lua
// include layout; the symbols resolve from the engine's static lua library.
struct lua_State;
extern "C" {
int lua_type(lua_State* L, int idx);
double lua_tonumberx(lua_State* L, int idx, int* isnum);
const char* lua_tolstring(lua_State* L, int idx, size_t* len);
}

namespace editor_bridge {

namespace {

constexpr int kLuaTypeNumber = 3;
constexpr int kLuaTypeString = 4;
constexpr size_t kEditorScriptMemoryLimitBytes = 16ull * 1024ull * 1024ull;
constexpr size_t kMaxEditorScriptErrorBytes = 8192;
constexpr size_t kMaxEditorLogMessageBytes = 8192;

std::string TruncateUtf8(const std::string& value, size_t maxBytes) {
    if (value.size() <= maxBytes) return value;
    size_t cut = maxBytes;
    // Never split a UTF-8 multi-byte sequence: back up over continuation bytes
    // and the lead byte that starts the incomplete sequence.
    while (cut > 0 && (static_cast<unsigned char>(value[cut]) & 0xC0) == 0x80) {
        --cut;
    }
    if (cut > 0) {
        const unsigned char lead = static_cast<unsigned char>(value[cut - 1]);
        size_t sequence = 1;
        if ((lead & 0xF8) == 0xF0) sequence = 4;
        else if ((lead & 0xF0) == 0xE0) sequence = 3;
        else if ((lead & 0xE0) == 0xC0) sequence = 2;
        if (cut - 1 + sequence > maxBytes) --cut;
    }
    return value.substr(0, cut) + "\n...[truncated]";
}

bool ArgString(lua_State* L, int idx, std::string* out) {
    if (lua_type(L, idx) != kLuaTypeString) return false;
    size_t length = 0;
    const char* text = lua_tolstring(L, idx, &length);
    if (!text) return false;
    out->assign(text, length);
    return true;
}

bool ArgNumber(lua_State* L, int idx, double* out) {
    if (lua_type(L, idx) != kLuaTypeNumber) return false;
    int isnum = 0;
    const double value = lua_tonumberx(L, idx, &isnum);
    if (!isnum || !std::isfinite(value)) return false;
    *out = value;
    return true;
}

} // namespace

bool EditorScriptHost::Execute(const std::string& absolutePath,
                               const std::string& seedName, double seedX,
                               double seedY, double seedZ,
                               const std::string& seedChunk,
                               std::vector<EditorScriptOp>* ops,
                               std::string* error,
                               EditorScriptProfile* profile) {
    if (ops) ops->clear();
    if (error) error->clear();
    if (profile) *profile = {};
    if (absolutePath.empty()) {
        if (error) *error = "script path is empty";
        return false;
    }
    {
        std::string extension =
            std::filesystem::path(absolutePath).extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
                       [](unsigned char c) {
                           return static_cast<char>(std::tolower(c));
                       });
        if (extension != ".lua") {
            if (error) *error = "editor script must be a .lua file";
            return false;
        }
    }

    constexpr size_t kMaxEditorScriptOps = 512;
    std::vector<EditorScriptOp> recorded;
    recorded.reserve(64);
    bool opOverflow = false;
    auto recordOp = [&recorded, &opOverflow](EditorScriptOp op) {
        if (recorded.size() >= kMaxEditorScriptOps) {
            opOverflow = true;
            return;
        }
        recorded.push_back(std::move(op));
    };
    Engine::Scripting::LuaEngine engine;
    engine.EnableSandbox(true);
    engine.SetMemoryLimitBytes(kEditorScriptMemoryLimitBytes);
    if (!engine.Init()) {
        if (error) *error = "lua engine failed to initialize";
        return false;
    }
    engine.SetInstructionBudget(1000000);
    engine.StartProfiling();
    const auto started = std::chrono::steady_clock::now();
    auto finishProfile = [&]() {
        engine.StopProfiling();
        if (!profile) return;
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - started);
        profile->elapsedMicros = static_cast<uint64_t>(elapsed.count());
        profile->instructions = engine.GetProfiledInstructionCount();
        profile->memoryPeakBytes = engine.GetPeakMemoryBytes();
        profile->allocatedBytes = engine.GetTotalAllocatedBytes();
    };

    if (!seedName.empty()) {
        engine.SetGlobal("editor_selected_name", seedName);
        engine.SetGlobal("editor_selected_x", seedX);
        engine.SetGlobal("editor_selected_y", seedY);
        engine.SetGlobal("editor_selected_z", seedZ);
    }
    engine.RegisterFunction("editor_select", [&](lua_State* L) {
        std::string name;
        if (ArgString(L, 1, &name)) {
            EditorScriptOp op;
            op.kind = "select";
            op.name = name;
            recordOp(std::move(op));
        }
        return 0;
    });
    engine.RegisterFunction("editor_set_position",
                            [&](lua_State* L) {
        std::string name;
        double x = 0, y = 0, z = 0;
        if (ArgString(L, 1, &name) && ArgNumber(L, 2, &x) &&
            ArgNumber(L, 3, &y) && ArgNumber(L, 4, &z)) {
            EditorScriptOp op;
            op.kind = "setPosition";
            op.name = name;
            op.x = x;
            op.y = y;
            op.z = z;
            recordOp(std::move(op));
        }
        return 0;
    });
    engine.RegisterFunction("editor_move_selected",
                            [&](lua_State* L) {
        double dx = 0, dy = 0, dz = 0;
        if (ArgNumber(L, 1, &dx) && ArgNumber(L, 2, &dy) &&
            ArgNumber(L, 3, &dz)) {
            EditorScriptOp op;
            op.kind = "moveSelected";
            op.x = dx;
            op.y = dy;
            op.z = dz;
            recordOp(std::move(op));
        }
        return 0;
    });
    engine.RegisterFunction("editor_frame_selected", [&](lua_State* L) {
        EditorScriptOp op;
        op.kind = "frameSelected";
        recordOp(std::move(op));
        return 0;
    });
    engine.RegisterFunction("editor_create_entity",
                            [&](lua_State* L) {
        std::string name;
        if (ArgString(L, 1, &name) && !name.empty()) {
            EditorScriptOp op;
            op.kind = "createEntity";
            op.name = name;
            recordOp(std::move(op));
        }
        return 0;
    });
    engine.RegisterFunction("editor_delete_entity",
                            [&](lua_State* L) {
        std::string name;
        if (ArgString(L, 1, &name) && !name.empty()) {
            EditorScriptOp op;
            op.kind = "deleteEntity";
            op.name = name;
            recordOp(std::move(op));
        }
        return 0;
    });
    engine.RegisterFunction("editor_log", [&](lua_State* L) {
        std::string message;
        if (ArgString(L, 1, &message)) {
            EditorScriptOp op;
            op.kind = "log";
            op.message = TruncateUtf8(message, kMaxEditorLogMessageBytes);
            recordOp(std::move(op));
        }
        return 0;
    });

    if (!seedChunk.empty() && !engine.RunString(seedChunk)) {
        if (error) *error = "script snapshot seed failed";
        finishProfile();
        engine.Shutdown();
        return false;
    }
    if (!engine.RunFile(absolutePath)) {
        const auto& last = engine.GetLastError();
        if (error) {
            *error = last.message.empty()
                         ? "script execution failed"
                         : TruncateUtf8(last.message,
                                        kMaxEditorScriptErrorBytes);
        }
        finishProfile();
        engine.Shutdown();
        return false;
    }
    if (opOverflow) {
        if (error) {
            *error = "editor script exceeded operation limit (512)";
        }
        finishProfile();
        engine.Shutdown();
        return false;
    }

    finishProfile();
    engine.Shutdown();
    if (ops) *ops = std::move(recorded);
    return true;
}

} // namespace editor_bridge

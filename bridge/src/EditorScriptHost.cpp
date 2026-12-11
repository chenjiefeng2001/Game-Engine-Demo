#include "EditorScriptHost.h"

#include "Engine/Scripting/LuaEngine.h"

#include <cmath>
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

bool ArgString(lua_State* L, int idx, std::string* out) {
    if (lua_type(L, idx) != kLuaTypeString) return false;
    const char* text = lua_tolstring(L, idx, nullptr);
    if (!text) return false;
    *out = text;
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
                               std::string* error) {
    if (ops) ops->clear();
    if (error) error->clear();
    if (absolutePath.empty()) {
        if (error) *error = "script path is empty";
        return false;
    }

    std::vector<EditorScriptOp> recorded;
    Engine::Scripting::LuaEngine engine;
    engine.EnableSandbox(true);
    if (!engine.Init()) {
        if (error) *error = "lua engine failed to initialize";
        return false;
    }
    engine.SetInstructionBudget(1000000);

    if (!seedName.empty()) {
        engine.SetGlobal("editor_selected_name", seedName);
        engine.SetGlobal("editor_selected_x", seedX);
        engine.SetGlobal("editor_selected_y", seedY);
        engine.SetGlobal("editor_selected_z", seedZ);
    }
    engine.RegisterFunction("editor_select", [&recorded](lua_State* L) {
        std::string name;
        if (ArgString(L, 1, &name)) {
            EditorScriptOp op;
            op.kind = "select";
            op.name = name;
            recorded.push_back(std::move(op));
        }
        return 0;
    });
    engine.RegisterFunction("editor_set_position",
                            [&recorded](lua_State* L) {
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
            recorded.push_back(std::move(op));
        }
        return 0;
    });
    engine.RegisterFunction("editor_move_selected",
                            [&recorded](lua_State* L) {
        double dx = 0, dy = 0, dz = 0;
        if (ArgNumber(L, 1, &dx) && ArgNumber(L, 2, &dy) &&
            ArgNumber(L, 3, &dz)) {
            EditorScriptOp op;
            op.kind = "moveSelected";
            op.x = dx;
            op.y = dy;
            op.z = dz;
            recorded.push_back(std::move(op));
        }
        return 0;
    });
    engine.RegisterFunction("editor_frame_selected", [&recorded](lua_State* L) {
        EditorScriptOp op;
        op.kind = "frameSelected";
        recorded.push_back(std::move(op));
        return 0;
    });
    engine.RegisterFunction("editor_create_entity",
                            [&recorded](lua_State* L) {
        std::string name;
        if (ArgString(L, 1, &name) && !name.empty()) {
            EditorScriptOp op;
            op.kind = "createEntity";
            op.name = name;
            recorded.push_back(std::move(op));
        }
        return 0;
    });
    engine.RegisterFunction("editor_delete_entity",
                            [&recorded](lua_State* L) {
        std::string name;
        if (ArgString(L, 1, &name) && !name.empty()) {
            EditorScriptOp op;
            op.kind = "deleteEntity";
            op.name = name;
            recorded.push_back(std::move(op));
        }
        return 0;
    });
    engine.RegisterFunction("editor_log", [&recorded](lua_State* L) {
        std::string message;
        if (ArgString(L, 1, &message)) {
            EditorScriptOp op;
            op.kind = "log";
            op.message = message;
            recorded.push_back(std::move(op));
        }
        return 0;
    });

    if (!seedChunk.empty() && !engine.RunString(seedChunk)) {
        if (error) *error = "script snapshot seed failed";
        engine.Shutdown();
        return false;
    }
    if (!engine.RunFile(absolutePath)) {
        const auto& last = engine.GetLastError();
        if (error) {
            *error = last.message.empty() ? "script execution failed"
                                          : last.message;
        }
        engine.Shutdown();
        return false;
    }

    engine.Shutdown();
    if (ops) *ops = std::move(recorded);
    return true;
}

} // namespace editor_bridge

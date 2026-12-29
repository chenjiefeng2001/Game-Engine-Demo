#pragma once

// Editor script host (v1.52): runs a Lua editor script in a fresh sandboxed
// LuaEngine and records the editor operations it requests instead of
// applying them. The managed editor owns the document, so recorded ops are
// returned as JSON and applied there as one undoable transaction; a script
// error discards every recorded op.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Engine {
namespace Scripting {
class LuaEngine;
}
} // namespace Engine

namespace editor_bridge {

struct EditorScriptOp {
    std::string kind;    // "select" | "setPosition" | "moveSelected" | "frameSelected" |
                         // "createEntity" | "deleteEntity" | "log"
    std::string name;    // select / setPosition target node name
    std::string message; // log payload
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

struct EditorScriptProfile {
    uint64_t elapsedMicros = 0;
    uint64_t instructions = 0;
    size_t memoryPeakBytes = 0;
    uint64_t allocatedBytes = 0;
};

class EditorScriptHost {
public:
    EditorScriptHost() = default;
    ~EditorScriptHost() = default;

    EditorScriptHost(const EditorScriptHost&) = delete;
    EditorScriptHost& operator=(const EditorScriptHost&) = delete;

    // Executes the script at `absolutePath` in a fresh sandboxed Lua state
    // with an instruction budget. When `seedName` is non-empty the primary
    // selection is exposed read-only as editor_selected_name/x/y/z globals
    // so scripts can branch on it (they still cannot query back otherwise).
    // On success `ops` holds the recorded editor operations in call order;
    // on failure `error` describes why and no ops are reported.
    bool Execute(const std::string& absolutePath,
                 const std::string& seedName, double seedX, double seedY,
                 double seedZ, const std::string& seedChunk,
                 std::vector<EditorScriptOp>* ops, std::string* error,
                 EditorScriptProfile* profile = nullptr);
};

} // namespace editor_bridge

#pragma once

/**
 * @file MaterialGraphSerialization.h
 * @brief Deterministic JSON serialization and clipboard copy/paste for
 *        material graphs (9.415).
 *
 * Serialization writes schema version 1 with string node kinds and stable
 * field ordering, and validates before emitting. Deserialization is strict:
 * wrong types, unknown kinds, invalid graph structure or cycles are rejected
 * without touching the output graph. Clipboard operations copy selected nodes
 * plus links fully inside the selection, then paste with remapped ids and a
 * canvas offset, rolling back on any failure.
 */

#include "Engine/Types.h"
#include "Engine/Editor/MaterialGraph/MaterialGraph.h"

#include <glm/glm.hpp>
#include <nlohmann/json_fwd.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Engine {
namespace MaterialGraph {

const char* MaterialNodeKindName(MaterialNodeKind kind);

bool ParseMaterialNodeKind(const std::string& name, MaterialNodeKind& outKind);

bool SerializeMaterialGraphToJson(const MaterialGraph& graph, nlohmann::json& outJson);


bool DeserializeMaterialGraphFromJson(const nlohmann::json& json, MaterialGraph& outGraph);

bool SerializeMaterialGraphToText(const MaterialGraph& graph, std::string& outText);

bool DeserializeMaterialGraphFromText(const std::string& text, MaterialGraph& outGraph);

bool SaveMaterialGraphToFile(const MaterialGraph& graph, const std::string& path);

bool LoadMaterialGraphFromFile(const std::string& path, MaterialGraph& outGraph);

    // ── Clipboard subgraph copy/paste ────────────────────────────────────

    struct MaterialGraphClipboard {
        MaterialGraph graph;
        bool empty = true;

        void Clear() {
            graph = MaterialGraph{};
            empty = true;
        }
    };

    /// Copies the requested node ids and every link whose endpoints are both
    /// in the selection. Missing ids or empty selection fail closed.
bool CopyMaterialNodesToClipboard( const MaterialGraph& source, const std::vector<uint32>& nodeIds, MaterialGraphClipboard& outClipboard);

    /// Pastes a clipboard subgraph into @p target with remapped ids and a
    /// position offset. All-or-nothing: any failure restores @p target.
bool PasteMaterialGraphClipboard( const MaterialGraphClipboard& clipboard, MaterialGraph& target, const Vec2& offset, std::vector<uint32>& outNewNodeIds);

} // namespace MaterialGraph
} // namespace Engine

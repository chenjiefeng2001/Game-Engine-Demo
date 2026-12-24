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
#include <nlohmann/json.hpp>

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

    inline const char* MaterialNodeKindName(MaterialNodeKind kind) {
        switch (kind) {
            case MaterialNodeKind::Output: return "Output";
            case MaterialNodeKind::ConstantFloat: return "ConstantFloat";
            case MaterialNodeKind::Color: return "Color";
            case MaterialNodeKind::VectorParameter: return "VectorParameter";
            case MaterialNodeKind::UV: return "UV";
            case MaterialNodeKind::TextureSample: return "TextureSample";
            case MaterialNodeKind::Time: return "Time";
            case MaterialNodeKind::Panner: return "Panner";
            case MaterialNodeKind::Add: return "Add";
            case MaterialNodeKind::Subtract: return "Subtract";
            case MaterialNodeKind::Multiply: return "Multiply";
            case MaterialNodeKind::Divide: return "Divide";
            case MaterialNodeKind::Lerp: return "Lerp";
            case MaterialNodeKind::Clamp: return "Clamp";
            case MaterialNodeKind::OneMinus: return "OneMinus";
            case MaterialNodeKind::Power: return "Power";
            case MaterialNodeKind::Sine: return "Sine";
            case MaterialNodeKind::Dot: return "Dot";
            case MaterialNodeKind::Normalize: return "Normalize";
            case MaterialNodeKind::Count: break;
        }
        return "";
    }

    inline bool ParseMaterialNodeKind(const std::string& name,
                                      MaterialNodeKind& outKind) {
        for (uint32 i = 0;
             i < static_cast<uint32>(MaterialNodeKind::Count); ++i) {
            const MaterialNodeKind kind = static_cast<MaterialNodeKind>(i);
            if (name == MaterialNodeKindName(kind)) {
                outKind = kind;
                return true;
            }
        }
        return false;
    }

    inline bool SerializeMaterialGraphToJson(const MaterialGraph& graph,
                                             nlohmann::json& outJson) {
        std::vector<MaterialGraphIssue> issues;
        if (!ValidateMaterialGraph(graph, issues)) return false;
        nlohmann::json json = nlohmann::json::object();
        json["version"] = 1;
        json["nextNodeId"] = graph.nextNodeId;
        json["nextLinkId"] = graph.nextLinkId;

        nlohmann::json nodes = nlohmann::json::array();
        for (const MaterialNode& node : graph.nodes) {
            nlohmann::json entry = nlohmann::json::object();
            entry["id"] = node.id;
            entry["kind"] = MaterialNodeKindName(node.kind);
            entry["name"] = node.name;
            entry["position"] = nlohmann::json::array({node.position.x,
                                                       node.position.y});
            entry["values"] = nlohmann::json::array(
                {node.values[0], node.values[1], node.values[2],
                 node.values[3]});
            entry["texturePath"] = node.texturePath;
            entry["enabled"] = node.enabled;
            nodes.push_back(std::move(entry));
        }
        json["nodes"] = std::move(nodes);

        nlohmann::json links = nlohmann::json::array();
        for (const MaterialLink& link : graph.links) {
            nlohmann::json entry = nlohmann::json::object();
            entry["id"] = link.id;
            entry["fromNode"] = link.fromNode;
            entry["fromOutput"] = link.fromOutput;
            entry["toNode"] = link.toNode;
            entry["toInput"] = link.toInput;
            links.push_back(std::move(entry));
        }
        json["links"] = std::move(links);
        outJson = std::move(json);
        return true;
    }

    namespace SerializationDetail {

        inline bool ReadUnsigned(const nlohmann::json& parent,
                                 const char* key, uint32& out) {
            if (!parent.contains(key) || !parent[key].is_number_unsigned())
                return false;
            const uint64 value = parent[key].get<uint64>();
            if (value > 0xFFFFFFFFull) return false;
            out = static_cast<uint32>(value);
            return true;
        }

        inline bool ReadFiniteFloat(const nlohmann::json& value,
                                    float32& out) {
            if (!value.is_number()) return false;
            const double number = value.get<double>();
            if (!std::isfinite(number)) return false;
            if (number < -3.4e38 || number > 3.4e38) return false;
            out = static_cast<float32>(number);
            return true;
        }

    } // namespace SerializationDetail

    inline bool DeserializeMaterialGraphFromJson(const nlohmann::json& json,
                                                 MaterialGraph& outGraph) {
        using namespace SerializationDetail;
        if (!json.is_object()) return false;
        if (!json.contains("version") || !json["version"].is_number_integer())
            return false;
        if (json["version"].get<int64>() != 1) return false;
        if (!json.contains("nodes") || !json["nodes"].is_array()) return false;
        if (!json.contains("links") || !json["links"].is_array()) return false;
        if (json["nodes"].size() > 100000 || json["links"].size() > 200000)
            return false;

        MaterialGraph result;
        if (!ReadUnsigned(json, "nextNodeId", result.nextNodeId) ||
            result.nextNodeId == 0)
            return false;
        if (!ReadUnsigned(json, "nextLinkId", result.nextLinkId) ||
            result.nextLinkId == 0)
            return false;

        for (const nlohmann::json& entry : json["nodes"]) {
            if (!entry.is_object()) return false;
            MaterialNode node;
            if (!ReadUnsigned(entry, "id", node.id) || node.id == 0)
                return false;
            if (!entry.contains("kind") || !entry["kind"].is_string())
                return false;
            if (!ParseMaterialNodeKind(entry["kind"].get<std::string>(),
                                       node.kind))
                return false;
            if (!entry.contains("name") || !entry["name"].is_string())
                return false;
            node.name = entry["name"].get<std::string>();
            if (node.name.size() > 128) return false;
            if (!entry.contains("position") || !entry["position"].is_array() ||
                entry["position"].size() != 2)
                return false;
            if (!ReadFiniteFloat(entry["position"][0], node.position.x) ||
                !ReadFiniteFloat(entry["position"][1], node.position.y))
                return false;
            if (!entry.contains("values") || !entry["values"].is_array() ||
                entry["values"].size() != 4)
                return false;
            for (uint32 i = 0; i < 4; ++i) {
                if (!ReadFiniteFloat(entry["values"][i], node.values[i]))
                    return false;
            }
            if (!entry.contains("texturePath") ||
                !entry["texturePath"].is_string())
                return false;
            node.texturePath = entry["texturePath"].get<std::string>();
            if (!entry.contains("enabled") || !entry["enabled"].is_boolean())
                return false;
            node.enabled = entry["enabled"].get<bool>();
            result.nodes.push_back(std::move(node));
        }

        for (const nlohmann::json& entry : json["links"]) {
            if (!entry.is_object()) return false;
            MaterialLink link;
            if (!ReadUnsigned(entry, "id", link.id) || link.id == 0)
                return false;
            if (!ReadUnsigned(entry, "fromNode", link.fromNode) ||
                !ReadUnsigned(entry, "fromOutput", link.fromOutput) ||
                !ReadUnsigned(entry, "toNode", link.toNode) ||
                !ReadUnsigned(entry, "toInput", link.toInput))
                return false;
            result.links.push_back(link);
        }

        std::vector<MaterialGraphIssue> issues;
        if (!ValidateMaterialGraph(result, issues)) return false;
        outGraph = std::move(result);
        return true;
    }

    inline bool SerializeMaterialGraphToText(const MaterialGraph& graph,
                                             std::string& outText) {
        nlohmann::json json;
        if (!SerializeMaterialGraphToJson(graph, json)) return false;
        outText = json.dump(2) + "\n";
        return true;
    }

    inline bool DeserializeMaterialGraphFromText(const std::string& text,
                                                MaterialGraph& outGraph) {
        if (text.empty()) return false;
        nlohmann::json json;
        try {
            json = nlohmann::json::parse(text);
        } catch (const nlohmann::json::exception&) {
            return false;
        }
        return DeserializeMaterialGraphFromJson(json, outGraph);
    }

    inline bool SaveMaterialGraphToFile(const MaterialGraph& graph,
                                        const std::string& path) {
        if (path.empty()) return false;
        std::string text;
        if (!SerializeMaterialGraphToText(graph, text)) return false;
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        if (!file.is_open()) return false;
        file.write(text.data(), static_cast<std::streamsize>(text.size()));
        return file.good();
    }

    inline bool LoadMaterialGraphFromFile(const std::string& path,
                                          MaterialGraph& outGraph) {
        if (path.empty()) return false;
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open()) return false;
        std::string text((std::istreambuf_iterator<char>(file)),
                         std::istreambuf_iterator<char>());
        if (!file.good() && !file.eof()) return false;
        return DeserializeMaterialGraphFromText(text, outGraph);
    }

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
    inline bool CopyMaterialNodesToClipboard(
        const MaterialGraph& source, const std::vector<uint32>& nodeIds,
        MaterialGraphClipboard& outClipboard) {
        if (nodeIds.empty()) return false;
        std::unordered_set<uint32> selected;
        for (uint32 id : nodeIds) {
            if (!FindMaterialNode(source, id)) return false;
            selected.insert(id);
        }
        MaterialGraph result;
        result.nextNodeId = 1;
        result.nextLinkId = 1;
        // Preserve source node order for deterministic output.
        for (const MaterialNode& node : source.nodes) {
            if (!selected.count(node.id)) continue;
            MaterialNode copy = node;
            copy.id = result.nextNodeId++;
            result.nodes.push_back(std::move(copy));
        }
        if (result.nodes.empty()) return false;
        // Map old id -> new id by position (same order).
        std::unordered_map<uint32, uint32> idMap;
        size_t copiedIndex = 0;
        for (const MaterialNode& node : source.nodes) {
            if (selected.count(node.id))
                idMap[node.id] = result.nodes[copiedIndex++].id;
        }
        for (const MaterialLink& link : source.links) {
            if (!selected.count(link.fromNode) ||
                !selected.count(link.toNode))
                continue;
            MaterialLink copy = link;
            copy.id = result.nextLinkId++;
            copy.fromNode = idMap[link.fromNode];
            copy.toNode = idMap[link.toNode];
            result.links.push_back(copy);
        }
        outClipboard.graph = std::move(result);
        outClipboard.empty = false;
        return true;
    }

    /// Pastes a clipboard subgraph into @p target with remapped ids and a
    /// position offset. All-or-nothing: any failure restores @p target.
    inline bool PasteMaterialGraphClipboard(
        const MaterialGraphClipboard& clipboard, MaterialGraph& target,
        const Vec2& offset, std::vector<uint32>& outNewNodeIds) {
        if (clipboard.empty || !std::isfinite(offset.x) ||
            !std::isfinite(offset.y))
            return false;
        std::vector<MaterialGraphIssue> issues;
        if (!ValidateMaterialGraph(clipboard.graph, issues)) return false;
        if (FindMaterialOutputNode(clipboard.graph) &&
            FindMaterialOutputNode(target))
            return false;

        MaterialGraph backup = target;
        std::unordered_map<uint32, uint32> idMap;
        std::vector<uint32> created;
        for (const MaterialNode& sourceNode : clipboard.graph.nodes) {
            if (target.nextNodeId == 0) {
                target = std::move(backup);
                return false;
            }
            const uint32 newId = target.nextNodeId++;
            MaterialNode copy = sourceNode;
            copy.id = newId;
            copy.position.x += offset.x;
            copy.position.y += offset.y;
            if (!std::isfinite(copy.position.x) ||
                !std::isfinite(copy.position.y)) {
                target = std::move(backup);
                return false;
            }
            target.nodes.push_back(std::move(copy));
            idMap[sourceNode.id] = newId;
            created.push_back(newId);
        }
        for (const MaterialLink& sourceLink : clipboard.graph.links) {
            const auto fromIt = idMap.find(sourceLink.fromNode);
            const auto toIt = idMap.find(sourceLink.toNode);
            if (fromIt == idMap.end() || toIt == idMap.end()) {
                target = std::move(backup);
                return false;
            }
            if (AddMaterialLink(target, fromIt->second, sourceLink.fromOutput,
                                toIt->second, sourceLink.toInput) == 0) {
                target = std::move(backup);
                return false;
            }
        }
        // System clipboard id counters restart per paste; validate result.
        if (!ValidateMaterialGraph(target, issues)) {
            target = std::move(backup);
            return false;
        }
        outNewNodeIds = std::move(created);
        return true;
    }

} // namespace MaterialGraph
} // namespace Engine

#pragma once

/**
 * @file MaterialGraph.h
 * @brief PBR material node graph data model, descriptors and DAG validation
 *        (9.413).
 *
 * Pure C++ model with no ImGui/GL dependency. Nodes carry a stable kind,
 * identifier, canvas position and a small set of typed parameters. Pins are
 * described by each node kind; links connect output slots to input slots.
 * Every mutating helper validates before touching the graph and returns a
 * falsy value / leaves the graph untouched on failure (Fail-Closed).
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <queue>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Engine {
namespace MaterialGraph {

    // ── Types ────────────────────────────────────────────────────────────

    enum class MaterialValueType : uint8 {
        Float = 0,
        Vec2,
        Vec3,
        Vec4,
        Color,
        Texture2D,
        Bool
    };

    inline const char* MaterialValueTypeName(MaterialValueType type) {
        switch (type) {
            case MaterialValueType::Float: return "Float";
            case MaterialValueType::Vec2: return "Vec2";
            case MaterialValueType::Vec3: return "Vec3";
            case MaterialValueType::Vec4: return "Vec4";
            case MaterialValueType::Color: return "Color";
            case MaterialValueType::Texture2D: return "Texture2D";
            case MaterialValueType::Bool: return "Bool";
        }
        return "Unknown";
    }

    inline bool IsNumericMaterialType(MaterialValueType type) {
        return type == MaterialValueType::Float ||
               type == MaterialValueType::Vec2 ||
               type == MaterialValueType::Vec3 ||
               type == MaterialValueType::Vec4 ||
               type == MaterialValueType::Color ||
               type == MaterialValueType::Bool;
    }

    /// Numeric/vector/color pins convert through component splat/truncate;
    /// texture pins only connect to texture pins.
    inline bool AreMaterialTypesCompatible(MaterialValueType from,
                                           MaterialValueType to) {
        if (from == to) return true;
        return IsNumericMaterialType(from) && IsNumericMaterialType(to);
    }

    enum class MaterialNodeKind : uint8 {
        Output = 0,
        ConstantFloat,
        Color,
        VectorParameter,
        UV,
        TextureSample,
        Time,
        Panner,
        Add,
        Subtract,
        Multiply,
        Divide,
        Lerp,
        Clamp,
        OneMinus,
        Power,
        Sine,
        Dot,
        Normalize,
        Noise,
        Fract,
        Fresnel,
        Checker,
        Abs,
        Saturate,
        Step,
        ComponentMask,
        Swizzle,
        Min,
        Max,
        Append,
        Count
    };

    struct MaterialPinDesc {
        const char* name = "";
        MaterialValueType type = MaterialValueType::Float;
        bool optional = false;
    };

    struct MaterialNodeDesc {
        MaterialNodeKind kind = MaterialNodeKind::Output;
        const char* name = "";
        const char* category = "";
        std::vector<MaterialPinDesc> inputs;
        std::vector<MaterialPinDesc> outputs;
    };

    inline const MaterialNodeDesc& GetMaterialNodeDesc(MaterialNodeKind kind) {
        static const std::vector<MaterialNodeDesc> kDescs = [] {
            std::vector<MaterialNodeDesc> d;
            d.resize(static_cast<size_t>(MaterialNodeKind::Count));
            const auto set = [&](MaterialNodeKind k, const char* name,
                                 const char* category,
                                 std::vector<MaterialPinDesc> inputs,
                                 std::vector<MaterialPinDesc> outputs) {
                MaterialNodeDesc& desc = d[static_cast<size_t>(k)];
                desc.kind = k;
                desc.name = name;
                desc.category = category;
                desc.inputs = std::move(inputs);
                desc.outputs = std::move(outputs);
            };
            set(MaterialNodeKind::Output, "Material Output", "Output",
                {{"BaseColor", MaterialValueType::Color, false},
                 {"Metallic", MaterialValueType::Float, true},
                 {"Roughness", MaterialValueType::Float, true},
                 {"Normal", MaterialValueType::Vec3, true},
                 {"Emissive", MaterialValueType::Color, true},
                 {"AO", MaterialValueType::Float, true},
                 {"Alpha", MaterialValueType::Float, true}},
                {});
            set(MaterialNodeKind::ConstantFloat, "Constant", "Input",
                {}, {{"Value", MaterialValueType::Float, false}});
            set(MaterialNodeKind::Color, "Color", "Input",
                {}, {{"Color", MaterialValueType::Color, false}});
            set(MaterialNodeKind::VectorParameter, "Vector Parameter", "Input",
                {}, {{"Value", MaterialValueType::Vec4, false}});
            set(MaterialNodeKind::UV, "Texture Coordinate", "Input",
                {}, {{"UV", MaterialValueType::Vec2, false}});
            set(MaterialNodeKind::TextureSample, "Texture Sample", "Texture",
                {{"UV", MaterialValueType::Vec2, true}},
                {{"Color", MaterialValueType::Color, false},
                 {"Alpha", MaterialValueType::Float, false}});
            set(MaterialNodeKind::Time, "Time", "Input",
                {}, {{"Seconds", MaterialValueType::Float, false}});
            set(MaterialNodeKind::Panner, "Panner", "Coordinates",
                {{"UV", MaterialValueType::Vec2, true}},
                {{"UV", MaterialValueType::Vec2, false}});
            set(MaterialNodeKind::Add, "Add", "Math",
                {{"A", MaterialValueType::Vec4, false},
                 {"B", MaterialValueType::Vec4, false}},
                {{"Result", MaterialValueType::Vec4, false}});
            set(MaterialNodeKind::Subtract, "Subtract", "Math",
                {{"A", MaterialValueType::Vec4, false},
                 {"B", MaterialValueType::Vec4, false}},
                {{"Result", MaterialValueType::Vec4, false}});
            set(MaterialNodeKind::Multiply, "Multiply", "Math",
                {{"A", MaterialValueType::Vec4, false},
                 {"B", MaterialValueType::Vec4, false}},
                {{"Result", MaterialValueType::Vec4, false}});
            set(MaterialNodeKind::Divide, "Divide", "Math",
                {{"A", MaterialValueType::Vec4, false},
                 {"B", MaterialValueType::Vec4, false}},
                {{"Result", MaterialValueType::Vec4, false}});
            set(MaterialNodeKind::Lerp, "Lerp", "Math",
                {{"A", MaterialValueType::Vec4, false},
                 {"B", MaterialValueType::Vec4, false},
                 {"Alpha", MaterialValueType::Float, false}},
                {{"Result", MaterialValueType::Vec4, false}});
            set(MaterialNodeKind::Clamp, "Clamp", "Math",
                {{"In", MaterialValueType::Vec4, false}},
                {{"Result", MaterialValueType::Vec4, false}});
            set(MaterialNodeKind::OneMinus, "One Minus", "Math",
                {{"In", MaterialValueType::Vec4, false}},
                {{"Result", MaterialValueType::Vec4, false}});
            set(MaterialNodeKind::Power, "Power", "Math",
                {{"Base", MaterialValueType::Vec4, false}},
                {{"Result", MaterialValueType::Vec4, false}});
            set(MaterialNodeKind::Sine, "Sine", "Math",
                {{"In", MaterialValueType::Vec4, false}},
                {{"Result", MaterialValueType::Vec4, false}});
            set(MaterialNodeKind::Dot, "Dot", "Math",
                {{"A", MaterialValueType::Vec4, false},
                 {"B", MaterialValueType::Vec4, false}},
                {{"Result", MaterialValueType::Float, false}});
            set(MaterialNodeKind::Normalize, "Normalize", "Math",
                {{"In", MaterialValueType::Vec3, false}},
                {{"Result", MaterialValueType::Vec3, false}});
            set(MaterialNodeKind::Noise, "Noise", "Procedural",
                {{"UV", MaterialValueType::Vec2, true}},
                {{"Value", MaterialValueType::Float, false}});
            set(MaterialNodeKind::Fract, "Fract", "Math",
                {{"In", MaterialValueType::Vec4, false}},
                {{"Result", MaterialValueType::Vec4, false}});
            set(MaterialNodeKind::Fresnel, "Fresnel", "Procedural",
                {{"Normal", MaterialValueType::Vec3, true}},
                {{"Value", MaterialValueType::Float, false}});
            set(MaterialNodeKind::Checker, "Checker", "Procedural",
                {{"UV", MaterialValueType::Vec2, true}},
                {{"Value", MaterialValueType::Float, false},
                 {"Color", MaterialValueType::Color, false}});
            set(MaterialNodeKind::Abs, "Abs", "Math",
                {{"In", MaterialValueType::Vec4, false}},
                {{"Result", MaterialValueType::Vec4, false}});
            set(MaterialNodeKind::Saturate, "Saturate", "Math",
                {{"In", MaterialValueType::Vec4, false}},
                {{"Result", MaterialValueType::Vec4, false}});
            set(MaterialNodeKind::Step, "Step", "Math",
                {{"In", MaterialValueType::Vec4, false}},
                {{"Result", MaterialValueType::Vec4, false}});
            set(MaterialNodeKind::ComponentMask, "Component Mask", "Math",
                {{"In", MaterialValueType::Vec4, false}},
                {{"Result", MaterialValueType::Vec4, false}});
            set(MaterialNodeKind::Swizzle, "Swizzle", "Math",
                {{"In", MaterialValueType::Vec4, false}},
                {{"Result", MaterialValueType::Vec4, false}});
            set(MaterialNodeKind::Min, "Min", "Math",
                {{"A", MaterialValueType::Vec4, false},
                 {"B", MaterialValueType::Vec4, false}},
                {{"Result", MaterialValueType::Vec4, false}});
            set(MaterialNodeKind::Max, "Max", "Math",
                {{"A", MaterialValueType::Vec4, false},
                 {"B", MaterialValueType::Vec4, false}},
                {{"Result", MaterialValueType::Vec4, false}});
            set(MaterialNodeKind::Append, "Append", "Math",
                {{"A", MaterialValueType::Vec3, false},
                 {"B", MaterialValueType::Float, false}},
                {{"Result", MaterialValueType::Vec4, false}});
            return d;
        }();
        const size_t index = static_cast<size_t>(kind);
        if (index >= kDescs.size())
            return kDescs[static_cast<size_t>(MaterialNodeKind::Output)];
        return kDescs[index];
    }

    // ── Data model ───────────────────────────────────────────────────────

    struct MaterialNode {
        uint32 id = 0;
        MaterialNodeKind kind = MaterialNodeKind::Output;
        std::string name;
        Vec2 position{0.0f, 0.0f};
        /// Generic per-kind parameters:
        ///  ConstantFloat: values[0]
        ///  Color / VectorParameter: values[0..3]
        ///  UV: values[0..1] scale, values[2..3] offset
        ///  TextureSample: values[0..1] tile, values[2] output selector
        ///  Panner: values[0..1] speed
        ///  Clamp: values[0] min, values[1] max
        ///  Power: values[0] exponent
        ///  Noise: values[0] scale
        ///  Fresnel: values[0] exponent
        ///  Checker: values[0] scale (cells per UV unit)
        ///  Step: values[0] edge threshold
        ///  ComponentMask: values[0..3] X/Y/Z/W enable (0 or 1)
        ///  Swizzle: values[0..3] output channel selectors (0=X..3=W)
        float32 values[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        std::string texturePath;
        bool enabled = true;
    };

    struct MaterialLink {
        uint32 id = 0;
        uint32 fromNode = 0;
        uint32 fromOutput = 0;
        uint32 toNode = 0;
        uint32 toInput = 0;
    };

    struct MaterialGraph {
        std::vector<MaterialNode> nodes;
        std::vector<MaterialLink> links;
        uint32 nextNodeId = 1;
        uint32 nextLinkId = 1;

        void Clear() {
            nodes.clear();
            links.clear();
            nextNodeId = 1;
            nextLinkId = 1;
        }
    };

    enum class MaterialIssueSeverity : uint8 { Warning = 0, Error = 1 };

    struct MaterialGraphIssue {
        MaterialIssueSeverity severity = MaterialIssueSeverity::Error;
        std::string code;
        uint32 nodeId = 0;
        uint32 linkId = 0;
        std::string message;
    };

    // ── Queries ──────────────────────────────────────────────────────────

    inline const MaterialNode* FindMaterialNode(const MaterialGraph& graph,
                                                uint32 id) {
        for (const MaterialNode& node : graph.nodes)
            if (node.id == id) return &node;
        return nullptr;
    }

    inline MaterialNode* FindMaterialNode(MaterialGraph& graph, uint32 id) {
        for (MaterialNode& node : graph.nodes)
            if (node.id == id) return &node;
        return nullptr;
    }

    inline const MaterialLink* FindMaterialLink(const MaterialGraph& graph,
                                                uint32 id) {
        for (const MaterialLink& link : graph.links)
            if (link.id == id) return &link;
        return nullptr;
    }

    inline const MaterialLink* FindMaterialInputLink(const MaterialGraph& graph,
                                                     uint32 toNode,
                                                     uint32 toInput) {
        for (const MaterialLink& link : graph.links) {
            if (link.toNode == toNode && link.toInput == toInput) return &link;
        }
        return nullptr;
    }

    inline const MaterialNode* FindMaterialOutputNode(const MaterialGraph& graph) {
        for (const MaterialNode& node : graph.nodes)
            if (node.kind == MaterialNodeKind::Output) return &node;
        return nullptr;
    }

    inline bool IsFiniteMaterialNodeParams(const MaterialNode& node) {
        if (!std::isfinite(node.position.x) || !std::isfinite(node.position.y))
            return false;
        for (float32 v : node.values)
            if (!std::isfinite(v)) return false;
        return true;
    }

    // ── Validation ───────────────────────────────────────────────────────

    /// Validates structure, pins, type compatibility, single-input occupancy,
    /// output node uniqueness and DAG acyclicity. Returns true when there are
    /// no Error-severity issues; warnings are still appended to @p issues.
    inline bool ValidateMaterialGraph(const MaterialGraph& graph,
                                      std::vector<MaterialGraphIssue>& issues) {
        issues.clear();
        const auto addError = [&](const std::string& code, uint32 nodeId,
                                  uint32 linkId, const std::string& message) {
            issues.push_back({MaterialIssueSeverity::Error, code, nodeId,
                              linkId, message});
        };
        const auto addWarning = [&](const std::string& code, uint32 nodeId,
                                    uint32 linkId, const std::string& message) {
            issues.push_back({MaterialIssueSeverity::Warning, code, nodeId,
                              linkId, message});
        };

        std::unordered_set<uint32> nodeIds;
        uint32 outputCount = 0;
        for (const MaterialNode& node : graph.nodes) {
            if (node.id == 0) {
                addError("node.id.zero", 0, 0, "Node id must be non-zero.");
            } else if (!nodeIds.insert(node.id).second) {
                addError("node.id.duplicate", node.id, 0,
                         "Duplicate node id.");
            }
            if (static_cast<uint8>(node.kind) >=
                static_cast<uint8>(MaterialNodeKind::Count)) {
                addError("node.kind.invalid", node.id, 0,
                         "Node kind is out of range.");
            }
            if (!IsFiniteMaterialNodeParams(node)) {
                addError("node.params.nonfinite", node.id, 0,
                         "Node position/values contain non-finite numbers.");
            }
            if (node.kind == MaterialNodeKind::Output) ++outputCount;
            if (node.kind == MaterialNodeKind::TextureSample &&
                node.texturePath.empty()) {
                addWarning("node.texture.empty", node.id, 0,
                           "Texture Sample has no texture path.");
            }
        }
        if (outputCount > 1) {
            addError("graph.output.multiple", 0, 0,
                     "Material graph has more than one Output node.");
        }
        if (graph.nextNodeId == 0 || graph.nextLinkId == 0) {
            addError("graph.idCounter.zero", 0, 0,
                     "Next id counters must be non-zero.");
        }
        for (const MaterialNode& node : graph.nodes) {
            if (node.id >= graph.nextNodeId) {
                addError("graph.idCounter.stale", node.id, 0,
                         "nextNodeId must be greater than every node id.");
            }
        }

        std::unordered_set<uint32> linkIds;
        std::unordered_set<uint64> occupiedInputs;
        for (const MaterialLink& link : graph.links) {
            if (link.id == 0) {
                addError("link.id.zero", 0, 0, "Link id must be non-zero.");
            } else if (!linkIds.insert(link.id).second) {
                addError("link.id.duplicate", 0, link.id,
                         "Duplicate link id.");
            }
            if (link.id >= graph.nextLinkId) {
                addError("graph.idCounter.stale", 0, link.id,
                         "nextLinkId must be greater than every link id.");
            }
            const MaterialNode* from = FindMaterialNode(graph, link.fromNode);
            const MaterialNode* to = FindMaterialNode(graph, link.toNode);
            if (!from || !to) {
                addError("link.node.missing", 0, link.id,
                         "Link references a missing node.");
                continue;
            }
            const MaterialNodeDesc& fromDesc =
                GetMaterialNodeDesc(from->kind);
            const MaterialNodeDesc& toDesc = GetMaterialNodeDesc(to->kind);
            if (link.fromOutput >= fromDesc.outputs.size()) {
                addError("link.output.range", from->id, link.id,
                         "Link output pin is out of range.");
                continue;
            }
            if (link.toInput >= toDesc.inputs.size()) {
                addError("link.input.range", to->id, link.id,
                         "Link input pin is out of range.");
                continue;
            }
            if (link.fromNode == link.toNode) {
                addError("link.self", from->id, link.id,
                         "A node cannot link to itself.");
            }
            const uint64 key = (static_cast<uint64>(link.toNode) << 32) |
                               static_cast<uint64>(link.toInput);
            if (!occupiedInputs.insert(key).second) {
                addError("link.input.occupied", to->id, link.id,
                         "Input pin already has an incoming link.");
            }
            if (!AreMaterialTypesCompatible(
                    fromDesc.outputs[link.fromOutput].type,
                    toDesc.inputs[link.toInput].type)) {
                addError("link.type.incompatible", from->id, link.id,
                         "Output pin type is incompatible with input pin.");
            }
        }

        // Cycle detection via Kahn's algorithm over all nodes.
        std::unordered_map<uint32, uint32> indegree;
        std::unordered_map<uint32, std::vector<uint32>> adjacency;
        for (const MaterialNode& node : graph.nodes) indegree[node.id] = 0;
        for (const MaterialLink& link : graph.links) {
            if (!nodeIds.count(link.fromNode) || !nodeIds.count(link.toNode))
                continue;
            adjacency[link.fromNode].push_back(link.toNode);
            ++indegree[link.toNode];
        }
        std::queue<uint32> ready;
        for (const MaterialNode& node : graph.nodes)
            if (indegree[node.id] == 0) ready.push(node.id);
        size_t visited = 0;
        while (!ready.empty()) {
            const uint32 id = ready.front();
            ready.pop();
            ++visited;
            for (uint32 next : adjacency[id]) {
                if (--indegree[next] == 0) ready.push(next);
            }
        }
        if (visited != graph.nodes.size()) {
            addError("graph.cycle", 0, 0,
                     "Material graph contains a cycle.");
        }
        return std::none_of(issues.begin(), issues.end(),
                            [](const MaterialGraphIssue& issue) {
                                return issue.severity ==
                                       MaterialIssueSeverity::Error;
                            });
    }

    inline bool HasMaterialGraphErrors(const std::vector<MaterialGraphIssue>& issues) {
        return std::any_of(issues.begin(), issues.end(),
                           [](const MaterialGraphIssue& issue) {
                               return issue.severity ==
                                      MaterialIssueSeverity::Error;
                           });
    }

    // ── Mutations ────────────────────────────────────────────────────────

    inline bool SetMaterialNodePosition(MaterialGraph& graph, uint32 nodeId,
                                        const Vec2& position) {
        if (!std::isfinite(position.x) || !std::isfinite(position.y))
            return false;
        MaterialNode* node = FindMaterialNode(graph, nodeId);
        if (!node) return false;
        node->position = position;
        return true;
    }

    inline bool SetMaterialNodeValue(MaterialGraph& graph, uint32 nodeId,
                                     uint32 valueIndex, float32 value) {
        if (valueIndex >= 4 || !std::isfinite(value)) return false;
        MaterialNode* node = FindMaterialNode(graph, nodeId);
        if (!node) return false;
        node->values[valueIndex] = value;
        return true;
    }

    inline bool SetMaterialNodeValues(MaterialGraph& graph, uint32 nodeId,
                                      const float32 values[4]) {
        if (!values) return false;
        for (uint32 i = 0; i < 4; ++i)
            if (!std::isfinite(values[i])) return false;
        MaterialNode* node = FindMaterialNode(graph, nodeId);
        if (!node) return false;
        for (uint32 i = 0; i < 4; ++i) node->values[i] = values[i];
        return true;
    }

    inline bool SetMaterialNodeTexturePath(MaterialGraph& graph, uint32 nodeId,
                                           const std::string& path) {
        MaterialNode* node = FindMaterialNode(graph, nodeId);
        if (!node || node->kind != MaterialNodeKind::TextureSample) return false;
        node->texturePath = path;
        return true;
    }

    inline bool SetMaterialNodeEnabled(MaterialGraph& graph, uint32 nodeId,
                                       bool enabled) {
        MaterialNode* node = FindMaterialNode(graph, nodeId);
        if (!node) return false;
        node->enabled = enabled;
        return true;
    }

    inline bool SetMaterialNodeName(MaterialGraph& graph, uint32 nodeId,
                                    const std::string& name) {
        if (name.size() > 128) return false;
        MaterialNode* node = FindMaterialNode(graph, nodeId);
        if (!node) return false;
        node->name = name;
        return true;
    }

    /// Adds a node, assigning a monotonically increasing id. Fails closed for
    /// invalid kind, non-finite position, or a second Output node.
    inline uint32 AddMaterialNode(MaterialGraph& graph, MaterialNodeKind kind,
                                  const Vec2& position,
                                  const std::string& name = "") {
        if (static_cast<uint8>(kind) >=
            static_cast<uint8>(MaterialNodeKind::Count))
            return 0;
        if (!std::isfinite(position.x) || !std::isfinite(position.y))
            return 0;
        if (kind == MaterialNodeKind::Output &&
            FindMaterialOutputNode(graph) != nullptr)
            return 0;
        if (graph.nextNodeId == 0) return 0;
        const uint32 id = graph.nextNodeId++;
        MaterialNode node;
        node.id = id;
        node.kind = kind;
        node.position = position;
        node.name = name.empty() ? GetMaterialNodeDesc(kind).name : name;
        // Sane deterministic defaults.
        switch (kind) {
            case MaterialNodeKind::ConstantFloat:
                node.values[0] = 1.0f;
                break;
            case MaterialNodeKind::Color:
                node.values[0] = node.values[1] = node.values[2] = 1.0f;
                node.values[3] = 1.0f;
                break;
            case MaterialNodeKind::VectorParameter:
                node.values[3] = 1.0f;
                break;
            case MaterialNodeKind::UV:
                node.values[0] = node.values[1] = 1.0f;
                break;
            case MaterialNodeKind::TextureSample:
                node.values[0] = node.values[1] = 1.0f;
                break;
            case MaterialNodeKind::Clamp:
                node.values[0] = 0.0f;
                node.values[1] = 1.0f;
                break;
            case MaterialNodeKind::Power:
                node.values[0] = 2.0f;
                break;
            case MaterialNodeKind::Noise:
                node.values[0] = 1.0f;
                break;
            case MaterialNodeKind::Fresnel:
                node.values[0] = 5.0f;
                break;
            case MaterialNodeKind::Checker:
                node.values[0] = 4.0f;
                break;
            case MaterialNodeKind::Step:
                node.values[0] = 0.5f;
                break;
            case MaterialNodeKind::ComponentMask:
                node.values[0] = node.values[1] = node.values[2] =
                    node.values[3] = 1.0f;
                break;
            case MaterialNodeKind::Swizzle:
                node.values[0] = 0.0f;
                node.values[1] = 1.0f;
                node.values[2] = 2.0f;
                node.values[3] = 3.0f;
                break;
            default:
                break;
        }
        graph.nodes.push_back(std::move(node));
        return id;
    }

    inline bool RemoveMaterialNode(MaterialGraph& graph, uint32 nodeId) {
        auto it = std::find_if(graph.nodes.begin(), graph.nodes.end(),
                               [&](const MaterialNode& node) {
                                   return node.id == nodeId;
                               });
        if (it == graph.nodes.end()) return false;
        graph.links.erase(
            std::remove_if(graph.links.begin(), graph.links.end(),
                           [&](const MaterialLink& link) {
                               return link.fromNode == nodeId ||
                                      link.toNode == nodeId;
                           }),
            graph.links.end());
        graph.nodes.erase(it);
        return true;
    }

    inline bool CanConnectMaterialPins(const MaterialGraph& graph,
                                       uint32 fromNode, uint32 fromOutput,
                                       uint32 toNode, uint32 toInput,
                                       std::string* outReason = nullptr) {
        const auto fail = [&](const char* reason) {
            if (outReason) *outReason = reason;
            return false;
        };
        const MaterialNode* from = FindMaterialNode(graph, fromNode);
        const MaterialNode* to = FindMaterialNode(graph, toNode);
        if (!from || !to) return fail("Node does not exist.");
        if (fromNode == toNode) return fail("Cannot link a node to itself.");
        const MaterialNodeDesc& fromDesc = GetMaterialNodeDesc(from->kind);
        const MaterialNodeDesc& toDesc = GetMaterialNodeDesc(to->kind);
        if (fromOutput >= fromDesc.outputs.size())
            return fail("Output pin out of range.");
        if (toInput >= toDesc.inputs.size())
            return fail("Input pin out of range.");
        if (!AreMaterialTypesCompatible(fromDesc.outputs[fromOutput].type,
                                        toDesc.inputs[toInput].type))
            return fail("Pin types are incompatible.");
        if (FindMaterialInputLink(graph, toNode, toInput) != nullptr)
            return fail("Input pin is already connected.");
        // Reject a link that would create a cycle: toNode must not already
        // reach fromNode.
        std::unordered_map<uint32, std::vector<uint32>> adjacency;
        for (const MaterialLink& link : graph.links)
            adjacency[link.fromNode].push_back(link.toNode);
        std::unordered_set<uint32> seen;
        std::vector<uint32> stack{toNode};
        while (!stack.empty()) {
            const uint32 current = stack.back();
            stack.pop_back();
            if (current == fromNode) return fail("Link would create a cycle.");
            if (!seen.insert(current).second) continue;
            auto it = adjacency.find(current);
            if (it != adjacency.end())
                stack.insert(stack.end(), it->second.begin(), it->second.end());
        }
        if (outReason) outReason->clear();
        return true;
    }

    /// Adds a validated link. Fails closed (returns 0) on any invalid pin,
    /// occupied input, incompatibility, or cycle.
    inline uint32 AddMaterialLink(MaterialGraph& graph, uint32 fromNode,
                                  uint32 fromOutput, uint32 toNode,
                                  uint32 toInput) {
        if (!CanConnectMaterialPins(graph, fromNode, fromOutput, toNode, toInput))
            return 0;
        if (graph.nextLinkId == 0) return 0;
        MaterialLink link;
        link.id = graph.nextLinkId++;
        link.fromNode = fromNode;
        link.fromOutput = fromOutput;
        link.toNode = toNode;
        link.toInput = toInput;
        graph.links.push_back(link);
        return link.id;
    }

    inline bool RemoveMaterialLink(MaterialGraph& graph, uint32 linkId) {
        auto it = std::find_if(graph.links.begin(), graph.links.end(),
                               [&](const MaterialLink& link) {
                                   return link.id == linkId;
                               });
        if (it == graph.links.end()) return false;
        graph.links.erase(it);
        return true;
    }

    inline bool DisconnectMaterialInput(MaterialGraph& graph, uint32 toNode,
                                        uint32 toInput) {
        const MaterialLink* link = FindMaterialInputLink(graph, toNode, toInput);
        if (!link) return false;
        return RemoveMaterialLink(graph, link->id);
    }

    /// Rebuilds a graph with fresh deterministic ids and prunes invalid links,
    /// used by editing commands and paste operations.
    inline bool CloneMaterialGraphClean(const MaterialGraph& source,
                                        MaterialGraph& outGraph) {
        std::vector<MaterialGraphIssue> issues;
        if (!ValidateMaterialGraph(source, issues)) return false;
        MaterialGraph result;
        result.nextNodeId = 1;
        result.nextLinkId = 1;
        std::unordered_map<uint32, uint32> idMap;
        for (const MaterialNode& node : source.nodes) {
            MaterialNode copy = node;
            copy.id = result.nextNodeId++;
            idMap[node.id] = copy.id;
            result.nodes.push_back(std::move(copy));
        }
        for (const MaterialLink& link : source.links) {
            const auto fromIt = idMap.find(link.fromNode);
            const auto toIt = idMap.find(link.toNode);
            if (fromIt == idMap.end() || toIt == idMap.end()) continue;
            MaterialLink copy = link;
            copy.id = result.nextLinkId++;
            copy.fromNode = fromIt->second;
            copy.toNode = toIt->second;
            result.links.push_back(copy);
        }
        outGraph = std::move(result);
        return true;
    }

} // namespace MaterialGraph
} // namespace Engine

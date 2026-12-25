#include "Engine/Editor/ShaderGraph/ShaderNodes.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>
#include <imgui.h>

namespace Engine {
namespace ShaderGraph {

    // ══════════════════════════════════════════════════════════════
    // ShaderGraph implementation
    // ══════════════════════════════════════════════════════════════
    uint32 ShaderGraph::AddNode(std::unique_ptr<ShaderNode> node) {
        uint32 id = m_NextNodeId++;
        node->SetId(id); // 修复：将新分配的 ID 写回节点，确保 node->GetId() 与 map key 一致
        // 同步更新所有引脚的 nodeId
        for (auto& pin : node->GetInputPins()) {
            pin.nodeId = id;
        }
        for (auto& pin : node->GetOutputPins()) {
            pin.nodeId = id;
        }
        m_Nodes[id] = std::move(node);
        return id;
    }

    bool ShaderGraph::RemoveNode(uint32 nodeId) {
        // Remove all links connected to this node
        m_Links.erase(std::remove_if(m_Links.begin(), m_Links.end(),
            [nodeId](const NodeLink& link) {
                return link.outputNodeId == nodeId || link.inputNodeId == nodeId;
            }), m_Links.end());
        return m_Nodes.erase(nodeId) > 0;
    }

    ShaderNode* ShaderGraph::GetNode(uint32 nodeId) {
        auto it = m_Nodes.find(nodeId);
        return it != m_Nodes.end() ? it->second.get() : nullptr;
    }

    const ShaderNode* ShaderGraph::GetNode(uint32 nodeId) const {
        auto it = m_Nodes.find(nodeId);
        return it != m_Nodes.end() ? it->second.get() : nullptr;
    }

    uint32 ShaderGraph::AddLink(uint32 outputNodeId, uint32 outputPinId,
                                uint32 inputNodeId, uint32 inputPinId) {
        NodeLink link;
        link.id = m_NextLinkId++;
        link.outputNodeId = outputNodeId;
        link.outputPinId = outputPinId;
        link.inputNodeId = inputNodeId;
        link.inputPinId = inputPinId;
        m_Links.push_back(link);

        // Mark pins as connected
        auto* outNode = GetNode(outputNodeId);
        auto* inNode = GetNode(inputNodeId);
        if (outNode) {
            for (auto& pin : outNode->GetOutputPins()) {
                if (pin.id == outputPinId) { pin.isConnected = true; break; }
            }
        }
        if (inNode) {
            for (auto& pin : inNode->GetInputPins()) {
                if (pin.id == inputPinId) { pin.isConnected = true; break; }
            }
        }
        return link.id;
    }

    bool ShaderGraph::RemoveLink(uint32 linkId) {
        auto it = std::find_if(m_Links.begin(), m_Links.end(),
            [linkId](const NodeLink& l) { return l.id == linkId; });
        if (it == m_Links.end()) return false;

        // Unmark pins
        auto* outNode = GetNode(it->outputNodeId);
        if (outNode) {
            for (auto& pin : outNode->GetOutputPins()) {
                if (pin.id == it->outputPinId) {
                    pin.isConnected = false;
                    // Check if another link uses this pin
                    for (auto& other : m_Links) {
                        if (other.id != linkId && other.outputPinId == pin.id) {
                            pin.isConnected = true; break;
                        }
                    }
                    break;
                }
            }
        }
        auto* inNode = GetNode(it->inputNodeId);
        if (inNode) {
            for (auto& pin : inNode->GetInputPins()) {
                if (pin.id == it->inputPinId) { pin.isConnected = false; break; }
            }
        }
        m_Links.erase(it);
        return true;
    }

    std::vector<uint32> ShaderGraph::TopologicalSort(std::vector<CompileError>* outErrors) const {
        std::vector<uint32> result;
        std::unordered_map<uint32, int> inDegree;

        // Initialize in-degrees
        for (const auto& pair : m_Nodes) {
            inDegree[pair.first] = 0;
        }
        for (const auto& link : m_Links) {
            inDegree[link.inputNodeId]++;
        }

        // Kahn's algorithm
        std::vector<uint32> queue;
        for (const auto& pair : inDegree) {
            if (pair.second == 0) queue.push_back(pair.first);
        }

        while (!queue.empty()) {
            uint32 nodeId = queue.back();
            queue.pop_back();
            result.push_back(nodeId);

            for (const auto& link : m_Links) {
                if (link.outputNodeId == nodeId) {
                    if (--inDegree[link.inputNodeId] == 0) {
                        queue.push_back(link.inputNodeId);
                    }
                }
            }
        }

        // Check for cycles
        if (outErrors && result.size() < m_Nodes.size()) {
            CompileError err;
            err.severity = CompileError::Error;
            err.message = "Graph contains a cycle — topological sort incomplete";
            outErrors->push_back(err);
        }

        return result;
    }

    bool ShaderGraph::HasCycles() const {
        std::vector<uint32> sorted = const_cast<ShaderGraph*>(this)->TopologicalSort(nullptr);
        return sorted.size() < m_Nodes.size();
    }

    std::vector<uint32> ShaderGraph::GetNodeInputs(uint32 nodeId) const {
        std::vector<uint32> inputs;
        for (const auto& link : m_Links) {
            if (link.inputNodeId == nodeId) inputs.push_back(link.outputNodeId);
        }
        return inputs;
    }

    std::vector<uint32> ShaderGraph::GetNodeOutputs(uint32 nodeId) const {
        std::vector<uint32> outputs;
        for (const auto& link : m_Links) {
            if (link.outputNodeId == nodeId) outputs.push_back(link.inputNodeId);
        }
        return outputs;
    }

    std::vector<uint32> ShaderGraph::FindPath(uint32 fromNodeId, uint32 toNodeId) const {
        // BFS shortest path
        std::unordered_map<uint32, uint32> parent;
        std::vector<uint32> queue;
        std::unordered_set<uint32> visited;

        queue.push_back(fromNodeId);
        visited.insert(fromNodeId);

        size_t head = 0;
        while (head < queue.size()) {
            uint32 cur = queue[head++];
            if (cur == toNodeId) break;
            for (const auto& link : m_Links) {
                if (link.outputNodeId == cur && visited.find(link.inputNodeId) == visited.end()) {
                    queue.push_back(link.inputNodeId);
                    visited.insert(link.inputNodeId);
                    parent[link.inputNodeId] = cur;
                }
            }
        }

        std::vector<uint32> path;
        uint32 cur = toNodeId;
        while (cur != fromNodeId && parent.find(cur) != parent.end()) {
            path.push_back(cur);
            cur = parent[cur];
        }
        if (cur == fromNodeId) {
            path.push_back(fromNodeId);
            std::reverse(path.begin(), path.end());
        }
        return path;
    }

    bool ShaderGraph::HasPathTo(uint32 fromNodeId, uint32 toNodeId, std::unordered_set<uint32>& visited) const {
        if (fromNodeId == toNodeId) return true;
        visited.insert(fromNodeId);

        for (const auto& link : m_Links) {
            if (link.outputNodeId == fromNodeId && visited.find(link.inputNodeId) == visited.end()) {
                if (HasPathTo(link.inputNodeId, toNodeId, visited)) return true;
            }
        }
        return false;
    }

    bool ShaderGraph::CanConnectPins(const Pin& outPin, const Pin& inPin, std::string& outReason) const {
        // 1. Direction check
        if (outPin.direction != PinDirection::Output || inPin.direction != PinDirection::Input) {
            outReason = "Must connect Output → Input";
            return false;
        }
        // 2. Same node check
        if (outPin.nodeId == inPin.nodeId) {
            outReason = "Cannot connect a node to itself";
            return false;
        }
        // 3. Type compatibility
        if (!CanAutoConvert(outPin.type, inPin.type)) {
            outReason = std::string("Type mismatch: ") + PinTypeName(outPin.type) + " → " + PinTypeName(inPin.type);
            return false;
        }
        // 4. DAG check — no cycles
        auto it = m_Nodes.find(outPin.nodeId);
        if (it != m_Nodes.end()) {
            std::unordered_set<uint32> visited;
            if (HasPathTo(inPin.nodeId, outPin.nodeId, visited)) {
                outReason = "Connection would create a cycle";
                return false;
            }
        }
        return true;
    }

    uint32 ShaderGraph::ReplaceLink(uint32 outputNodeId, uint32 outputPinId, uint32 inputNodeId, uint32 inputPinId) {
        // Check if input pin already has a connection
        for (auto it = m_Links.begin(); it != m_Links.end(); ) {
            if (it->inputPinId == inputPinId) {
                it = m_Links.erase(it);
            } else {
                ++it;
            }
        }
        return AddLink(outputNodeId, outputPinId, inputNodeId, inputPinId);
    }

    bool ShaderGraph::RemoveLinkByPins(uint32 outputNodeId, uint32 outputPinId, uint32 inputNodeId, uint32 inputPinId) {
        for (auto it = m_Links.begin(); it != m_Links.end(); ++it) {
            if (it->outputNodeId == outputNodeId && it->outputPinId == outputPinId &&
                it->inputNodeId == inputNodeId && it->inputPinId == inputPinId) {
                // Unmark pins
                auto* outNode = GetNode(outputNodeId);
                if (outNode) {
                    for (auto& pin : outNode->GetOutputPins()) {
                        if (pin.id == outputPinId) { pin.isConnected = false; break; }
                    }
                }
                auto* inNode = GetNode(inputNodeId);
                if (inNode) {
                    for (auto& pin : inNode->GetInputPins()) {
                        if (pin.id == inputPinId) { pin.isConnected = false; break; }
                    }
                }
                m_Links.erase(it);
                MarkDirty();
                return true;
            }
        }
        return false;
    }

    void ShaderGraph::Clear() {
        m_Nodes.clear();
        m_Links.clear();
        m_Properties.clear();
        m_MasterNodeId = 0;
        m_GraphStack.clear();
        MarkDirty();
    }

    std::vector<CompileError> ShaderGraph::Validate() const {
        std::vector<CompileError> errors;
        TopologicalSort(&errors);
        return errors;
    }

    // Node identity on disk is the factory type name ("Add", ...),
    // matched against GetNodeFactoryList at load. Pins are re-created
    // with fresh ids by the factory, so links are remapped by pin
    // order (input/output index), never by serialized pin id. A node
    // renamed away from its type name resolves by pin signature
    // (category + pin names/types in order); signature-identical
    // sibling types (Add/Subtract/...) then resolve to the first
    // factory match — exact for the overwhelmingly common unrenamed
    // case, which covers undo snapshots and saved graphs.
    std::string ShaderGraph::ToJSON() const {
        const auto writePinValue = [](const PinValue& v) {
            return nlohmann::json{{"f", {v.f[0], v.f[1], v.f[2], v.f[3]}},
                                  {"b", v.b},
                                  {"texturePath", v.texturePath}};
        };
        const auto pinSignature = [](const ShaderNode& node) {
            std::string sig =
                std::to_string(static_cast<int>(node.GetCategory()));
            for (const auto& p : node.GetInputPins()) {
                sig += "|i:";
                sig += p.name;
                sig += ':';
                sig += std::to_string(static_cast<int>(p.type));
            }
            for (const auto& p : node.GetOutputPins()) {
                sig += "|o:";
                sig += p.name;
                sig += ':';
                sig += std::to_string(static_cast<int>(p.type));
            }
            return sig;
        };
        const auto factoryList = GetNodeFactoryList();
        const auto resolveTypeName = [&](const ShaderNode& node) {
            if (dynamic_cast<const PropertyNode*>(&node))
                return std::string("Property");
            for (const auto& f : factoryList)
                if (node.GetName() == f.name)
                    return std::string(f.name);
            const std::string sig = pinSignature(node);
            for (const auto& f : factoryList) {
                auto probe = f.factory(0);
                if (probe && pinSignature(*probe) == sig)
                    return std::string(f.name);
            }
            return node.GetName();
        };

        nlohmann::json root;
        root["version"] = 1;
        root["masterNodeId"] = m_MasterNodeId;
        nlohmann::json props = nlohmann::json::array();
        for (const auto& p : m_Properties) {
            props.push_back({{"name", p.name},
                             {"type", static_cast<int>(p.type)},
                             {"tooltip", p.tooltip},
                             {"value", writePinValue(p.value)}});
        }
        root["properties"] = props;

        nlohmann::json nodes = nlohmann::json::array();
        for (const auto& [id, node] : m_Nodes) {
            nlohmann::json entry;
            entry["id"] = id;
            entry["type"] = resolveTypeName(*node);
            entry["name"] = node->GetName();
            entry["category"] = static_cast<int>(node->GetCategory());
            entry["posX"] = node->GetPosX();
            entry["posY"] = node->GetPosY();
            entry["sizeX"] = node->GetSizeX();
            entry["sizeY"] = node->GetSizeY();
            entry["collapsed"] = node->IsCollapsed();
            if (const auto* propNode =
                    dynamic_cast<const PropertyNode*>(node.get())) {
                entry["propertyName"] = propNode->m_PropertyName;
                entry["propertyType"] =
                    node->GetOutputPins().empty()
                        ? 0
                        : static_cast<int>(node->GetOutputPins()[0].type);
            }
            if (const auto* customNode =
                    dynamic_cast<const CustomHLSLNode*>(node.get())) {
                entry["hlslCode"] = customNode->GetHLSLCode();
            }
            if (const auto* subgraphNode =
                    dynamic_cast<const SubgraphRefNode*>(node.get())) {
                entry["subgraphPath"] = subgraphNode->GetSubgraphPath();
            }
            const auto writePins = [&](const std::vector<Pin>& pins) {
                nlohmann::json arr = nlohmann::json::array();
                for (const auto& pin : pins) {
                    arr.push_back({{"id", pin.id},
                                   {"default",
                                    writePinValue(pin.defaultValue)}});
                }
                return arr;
            };
            entry["inputs"] = writePins(node->GetInputPins());
            entry["outputs"] = writePins(node->GetOutputPins());
            nodes.push_back(entry);
        }
        root["nodes"] = nodes;

        nlohmann::json links = nlohmann::json::array();
        for (const auto& link : m_Links) {
            links.push_back({{"id", link.id},
                             {"outputNodeId", link.outputNodeId},
                             {"outputPinId", link.outputPinId},
                             {"inputNodeId", link.inputNodeId},
                             {"inputPinId", link.inputPinId}});
        }
        root["links"] = links;
        return root.dump();
    }

    bool ShaderGraph::FromJSON(const std::string& jsonText) {
        nlohmann::json root;
        try {
            root = nlohmann::json::parse(jsonText);
        } catch (...) {
            return false;
        }
        if (!root.is_object())
            return false;
        if (root.contains("version")) {
            if (!root["version"].is_number_integer() ||
                root["version"].get<int>() > 1)
                return false;
        }

        const auto readPinValue = [](const nlohmann::json& v,
                                     PinValue& out) {
            if (v.contains("f") && v["f"].is_array()) {
                for (size_t k = 0; k < 4 && k < v["f"].size(); ++k)
                    if (v["f"][k].is_number())
                        out.f[k] = v["f"][k].get<float>();
            }
            if (v.contains("b") && v["b"].is_boolean())
                out.b = v["b"].get<bool>();
            if (v.contains("texturePath") &&
                v["texturePath"].is_string())
                out.texturePath = v["texturePath"].get<std::string>();
        };

        // Stage everything locally: any structural failure (unknown
        // type, malformed entry) rejects the whole load untouched.
        std::unordered_map<uint32, std::unique_ptr<ShaderNode>> newNodes;
        std::unordered_map<uint32, uint32> pinRemap;
        uint32 maxNodeId = 0;
        if (root.contains("nodes")) {
            if (!root["nodes"].is_array())
                return false;
            const auto factoryList = GetNodeFactoryList();
            for (const auto& entry : root["nodes"]) {
                if (!entry.is_object() || !entry.contains("id") ||
                    !entry.contains("type") ||
                    !entry["type"].is_string())
                    return false;
                const uint32 oldId = entry["id"].get<uint32>();
                const std::string type = entry["type"].get<std::string>();
                std::unique_ptr<ShaderNode> node;
                if (type == "Property") {
                    if (!entry.contains("propertyName") ||
                        !entry["propertyName"].is_string())
                        return false;
                    int ptype = 0;
                    if (entry.contains("propertyType") &&
                        entry["propertyType"].is_number_integer())
                        ptype = entry["propertyType"].get<int>();
                    if (ptype < 0 ||
                        ptype >= static_cast<int>(PinType::Count))
                        return false;
                    node = std::make_unique<PropertyNode>(
                        oldId, entry["propertyName"].get<std::string>(),
                        static_cast<PinType>(ptype));
                } else {
                    for (const auto& f : factoryList) {
                        if (type == f.name) {
                            node = f.factory(oldId);
                            break;
                        }
                    }
                    if (!node)
                        return false;
                }
                if (entry.contains("name") &&
                    entry["name"].is_string())
                    node->SetName(entry["name"].get<std::string>());
                if (entry.contains("hlslCode") &&
                    entry["hlslCode"].is_string())
                    node->SetHLSLCode(entry["hlslCode"].get<std::string>());
                if (entry.contains("subgraphPath") &&
                    entry["subgraphPath"].is_string())
                    node->SetSubgraphPath(
                        entry["subgraphPath"].get<std::string>());
                const auto readFloat = [&](const char* key, float& out) {
                    if (entry.contains(key) && entry[key].is_number())
                        out = entry[key].get<float>();
                };
                float px = node->GetPosX(), py = node->GetPosY();
                float sx = node->GetSizeX(), sy = node->GetSizeY();
                readFloat("posX", px);
                readFloat("posY", py);
                readFloat("sizeX", sx);
                readFloat("sizeY", sy);
                node->SetPosition(px, py);
                node->SetSize(sx, sy);
                if (entry.contains("collapsed") &&
                    entry["collapsed"].is_boolean())
                    node->SetCollapsed(entry["collapsed"].get<bool>());

                const auto applyPins =
                    [&](const char* key, std::vector<Pin>& pins) {
                        if (!entry.contains(key) ||
                            !entry[key].is_array())
                            return;
                        const auto& arr = entry[key];
                        const size_t n =
                            std::min(arr.size(), pins.size());
                        for (size_t i = 0; i < n; ++i) {
                            const auto& pe = arr[i];
                            if (!pe.is_object())
                                continue;
                            if (pe.contains("id") &&
                                pe["id"].is_number())
                                pinRemap[pe["id"].get<uint32>()] =
                                    pins[i].id;
                            if (pe.contains("default") &&
                                pe["default"].is_object()) {
                                PinValue v;
                                readPinValue(pe["default"], v);
                                pins[i].defaultValue = v;
                            }
                        }
                    };
                applyPins("inputs", node->GetInputPins());
                applyPins("outputs", node->GetOutputPins());

                if (newNodes.count(oldId))
                    return false;
                maxNodeId = std::max(maxNodeId, oldId);
                newNodes[oldId] = std::move(node);
            }
        }

        std::vector<NodeLink> newLinks;
        uint32 maxLinkId = 0;
        if (root.contains("links")) {
            if (!root["links"].is_array())
                return false;
            for (const auto& le : root["links"]) {
                if (!le.is_object())
                    continue;
                NodeLink link{};
                const auto getU32 = [&](const char* key, uint32& out) {
                    if (!le.contains(key) || !le[key].is_number())
                        return false;
                    out = le[key].get<uint32_t>();
                    return true;
                };
                if (!getU32("id", link.id) ||
                    !getU32("outputNodeId", link.outputNodeId) ||
                    !getU32("outputPinId", link.outputPinId) ||
                    !getU32("inputNodeId", link.inputNodeId) ||
                    !getU32("inputPinId", link.inputPinId))
                    continue;
                const auto outIt = pinRemap.find(link.outputPinId);
                const auto inIt = pinRemap.find(link.inputPinId);
                if (outIt == pinRemap.end() || inIt == pinRemap.end())
                    continue;
                if (!newNodes.count(link.outputNodeId) ||
                    !newNodes.count(link.inputNodeId))
                    continue;
                link.outputPinId = outIt->second;
                link.inputPinId = inIt->second;
                maxLinkId = std::max(maxLinkId, link.id);
                newLinks.push_back(link);
            }
        }

        std::vector<BlackboardProperty> newProps;
        if (root.contains("properties") &&
            root["properties"].is_array()) {
            for (const auto& pe : root["properties"]) {
                if (!pe.is_object() || !pe.contains("name") ||
                    !pe["name"].is_string())
                    continue;
                BlackboardProperty prop;
                prop.name = pe["name"].get<std::string>();
                if (pe.contains("type") &&
                    pe["type"].is_number_integer()) {
                    const int t = pe["type"].get<int>();
                    if (t >= 0 &&
                        t < static_cast<int>(PinType::Count))
                        prop.type = static_cast<PinType>(t);
                }
                if (pe.contains("tooltip") &&
                    pe["tooltip"].is_string())
                    prop.tooltip = pe["tooltip"].get<std::string>();
                if (pe.contains("value") &&
                    pe["value"].is_object())
                    readPinValue(pe["value"], prop.value);
                newProps.push_back(prop);
            }
        }

        uint32 masterId = 0;
        if (root.contains("masterNodeId") &&
            root["masterNodeId"].is_number())
            masterId = root["masterNodeId"].get<uint32_t>();
        if (masterId != 0 && !newNodes.count(masterId))
            masterId = 0;

        Clear();
        m_Nodes = std::move(newNodes);
        m_Links = std::move(newLinks);
        m_Properties = std::move(newProps);
        m_MasterNodeId = masterId;
        m_NextNodeId = maxNodeId + 1;
        m_NextLinkId = maxLinkId + 1;
        for (const auto& link : m_Links) {
            if (auto* outNode = GetNode(link.outputNodeId)) {
                for (auto& pin : outNode->GetOutputPins())
                    if (pin.id == link.outputPinId)
                        pin.isConnected = true;
            }
            if (auto* inNode = GetNode(link.inputNodeId)) {
                for (auto& pin : inNode->GetInputPins())
                    if (pin.id == link.inputPinId)
                        pin.isConnected = true;
            }
        }
        MarkDirty();
        return true;
    }

    bool ShaderGraph::SaveToFile(const std::string& path) const {
        std::ofstream out(path, std::ios::trunc);
        if (!out)
            return false;
        out << ToJSON();
        return out.good();
    }

    bool ShaderGraph::LoadFromFile(const std::string& path) {
        std::ifstream in(path);
        if (!in)
            return false;
        const std::string text((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
        return FromJSON(text);
    }

    // ══════════════════════════════════════════════════════════════
    // Node implementations
    // ══════════════════════════════════════════════════════════════

    // ── Master Nodes ──
    PBRMasterNode::PBRMasterNode(uint32 id) : ShaderNode(id, "PBR Master", NodeCategory::Master) {
        AddInputPin("Albedo",     PinType::Color,         {1.0f, 1.0f, 1.0f, 1.0f});
        AddInputPin("Normal",     PinType::Float3);
        AddInputPin("Metallic",   PinType::Float);
        AddInputPin("Roughness",  PinType::Float);
        AddInputPin("AO",         PinType::Float,         {1.0f, 0, 0, 0});
        AddInputPin("Emissive",   PinType::Color);
        AddInputPin("Opacity",    PinType::Float,         {1.0f, 0, 0, 0});
        AddInputPin("PositionOffset", PinType::Float3);
        m_SizeY = 250.0f;
    }

    std::string PBRMasterNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& pinOutputs) const {
        std::stringstream ss;
        ss << "// PBR Master Stack\n";
        auto getInput = [&](int idx, const char* defaultVal) -> std::string {
            if (idx < (int)m_InputPins.size()) {
                auto it = pinOutputs.find(m_InputPins[idx].id);
                if (it != pinOutputs.end()) return it->second;
            }
            return defaultVal;
        };
        ss << "float3 albedo = " << getInput(0, "float3(1,1,1)") << ";\n";
        ss << "float3 normal = " << getInput(1, "IN.normalWS") << ";\n";
        ss << "float metallic = " << getInput(2, "0.0") << ";\n";
        ss << "float roughness = " << getInput(3, "0.5") << ";\n";
        ss << "float ao = " << getInput(4, "1.0") << ";\n";
        ss << "float3 emissive = " << getInput(5, "float3(0,0,0)") << ";\n";
        ss << "float opacity = " << getInput(6, "1.0") << ";\n";
        ss << "float3 posOffset = " << getInput(7, "float3(0,0,0)") << ";\n\n";
        ss << "// Standard PBR lighting\n";
        ss << "float3 lightDir = normalize(float3(1, 2, 1));\n";
        ss << "float NdotL = max(dot(normal, lightDir), 0);\n";
        ss << "float3 halfVec = normalize(lightDir + normalize(IN.viewDir));\n";
        ss << "float NdotH = max(dot(normal, halfVec), 0);\n";
        ss << "float NdotV = max(dot(normal, normalize(IN.viewDir)), 0);\n";
        ss << "float smoothness = 1 - roughness;\n";
        ss << "float spec = pow(NdotH, 4 / (smoothness * smoothness + 0.001));\n";
        ss << "float3 diffuse = albedo * (1 - metallic) * (1 / PI);\n";
        ss << "float3 specColor = lerp(float3(0.04,0.04,0.04), albedo, metallic);\n";
        ss << "OUT.albedo = (diffuse + specColor * spec) * NdotL * ao + emissive;\n";
        ss << "OUT.normal = normal;\n";
        ss << "OUT.opacity = opacity;\n";
        return ss.str();
    }

    UnlitMasterNode::UnlitMasterNode(uint32 id) : ShaderNode(id, "Unlit Master", NodeCategory::Master) {
        AddInputPin("Color",      PinType::Color, {1.0f, 1.0f, 1.0f, 1.0f});
        AddInputPin("Opacity",    PinType::Float, {1.0f, 0, 0, 0});
        AddInputPin("PositionOffset", PinType::Float3);
        m_SizeY = 150.0f;
    }

    std::string UnlitMasterNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& pinOutputs) const {
        std::stringstream ss;
        ss << "// Unlit Master Stack\n";
        auto getInput = [&](int idx, const char* defaultVal) -> std::string {
            if (idx < (int)m_InputPins.size()) {
                auto it = pinOutputs.find(m_InputPins[idx].id);
                if (it != pinOutputs.end()) return it->second;
            }
            return defaultVal;
        };
        ss << "float4 color = " << getInput(0, "float4(1,1,1,1)") << ";\n";
        ss << "OUT.albedo = color.rgb;\n";
        ss << "OUT.opacity = " << getInput(1, "1.0") << ";\n";
        return ss.str();
    }

    // ── Math Nodes ──
    #define IMPL_BINARY_MATH_NODE(ClassName, op) \
    void ClassName::InitPins() { \
        AddInputPin("A", PinType::DynamicVector); \
        AddInputPin("B", PinType::DynamicVector); \
        AddOutputPin("Out", PinType::DynamicVector); \
    } \
    std::string ClassName::GenerateHLSL(const std::unordered_map<uint32, std::string>& pinOutputs) const { \
        auto itA = pinOutputs.find(m_InputPins[0].id); \
        auto itB = pinOutputs.find(m_InputPins[1].id); \
        std::string a = itA != pinOutputs.end() ? itA->second : "0"; \
        std::string b = itB != pinOutputs.end() ? itB->second : "0"; \
        std::stringstream ss; \
        ss << "(" << a << " " op " " << b << ")"; \
        return ss.str(); \
    }

    IMPL_BINARY_MATH_NODE(AddNode,      "+")
    IMPL_BINARY_MATH_NODE(SubtractNode, "-")
    IMPL_BINARY_MATH_NODE(MultiplyNode, "*")
    IMPL_BINARY_MATH_NODE(DivideNode,   "/")

    void PowerNode::InitPins() { AddInputPin("A", PinType::DynamicVector); AddInputPin("Exponent", PinType::Float, {1.0f,0,0,0}); AddOutputPin("Out", PinType::DynamicVector); }
    std::string PowerNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& p) const {
        auto itA = p.find(m_InputPins[0].id); auto itB = p.find(m_InputPins[1].id);
        std::string a = itA != p.end() ? itA->second : "0";
        std::string b = itB != p.end() ? itB->second : "1";
        return "pow(" + a + ", " + b + ")";
    }

    void SquareRootNode::InitPins() { AddInputPin("In", PinType::DynamicVector); AddOutputPin("Out", PinType::DynamicVector); }
    std::string SquareRootNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& p) const {
        auto it = p.find(m_InputPins[0].id); return "sqrt(" + (it != p.end() ? it->second : "0") + ")";
    }

    void AbsoluteNode::InitPins() { AddInputPin("In", PinType::DynamicVector); AddOutputPin("Out", PinType::DynamicVector); }
    std::string AbsoluteNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& p) const {
        auto it = p.find(m_InputPins[0].id); return "abs(" + (it != p.end() ? it->second : "0") + ")";
    }

    void NegateNode::InitPins() { AddInputPin("In", PinType::DynamicVector); AddOutputPin("Out", PinType::DynamicVector); }
    std::string NegateNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& p) const {
        auto it = p.find(m_InputPins[0].id); return "-(" + (it != p.end() ? it->second : "0") + ")";
    }

    void ClampNode::InitPins() { AddInputPin("In", PinType::DynamicVector); AddInputPin("Min", PinType::Float, {0.0f,0,0,0}); AddInputPin("Max", PinType::Float, {1.0f,0,0,0}); AddOutputPin("Out", PinType::DynamicVector); }
    std::string ClampNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& p) const {
        auto it = p.find(m_InputPins[0].id); auto it2 = p.find(m_InputPins[1].id); auto it3 = p.find(m_InputPins[2].id);
        return "clamp(" + (it != p.end() ? it->second : "0") + ", " + (it2 != p.end() ? it2->second : "0") + ", " + (it3 != p.end() ? it3->second : "1") + ")";
    }

    void LerpNode::InitPins() { AddInputPin("A", PinType::DynamicVector); AddInputPin("B", PinType::DynamicVector); AddInputPin("T", PinType::Float, {0.5f,0,0,0}); AddOutputPin("Out", PinType::DynamicVector); }
    std::string LerpNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& p) const {
        auto a = p.find(m_InputPins[0].id); auto b = p.find(m_InputPins[1].id); auto t = p.find(m_InputPins[2].id);
        return "lerp(" + (a != p.end() ? a->second : "0") + ", " + (b != p.end() ? b->second : "0") + ", " + (t != p.end() ? t->second : "0.5") + ")";
    }

    void FresnelNode::InitPins() { AddInputPin("Normal", PinType::Float3); AddInputPin("ViewDir", PinType::Float3); AddInputPin("Power", PinType::Float, {3.0f,0,0,0}); AddOutputPin("Out", PinType::Float); }
    std::string FresnelNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& p) const {
        auto n = p.find(m_InputPins[0].id); auto v = p.find(m_InputPins[1].id); auto pw = p.find(m_InputPins[2].id);
        return "pow(1.0 - max(dot(normalize(" + (n != p.end() ? n->second : "IN.normalWS") + "), normalize(" + (v != p.end() ? v->second : "IN.viewDir") + ")), 0), " + (pw != p.end() ? pw->second : "3") + ")";
    }

    void SaturateNode::InitPins() { AddInputPin("In", PinType::DynamicVector); AddOutputPin("Out", PinType::DynamicVector); }
    std::string SaturateNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& p) const {
        auto it = p.find(m_InputPins[0].id); return "saturate(" + (it != p.end() ? it->second : "0") + ")";
    }

    void OneMinusNode::InitPins() { AddInputPin("In", PinType::DynamicVector); AddOutputPin("Out", PinType::DynamicVector); }
    std::string OneMinusNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& p) const {
        auto it = p.find(m_InputPins[0].id); return "(1.0 - " + (it != p.end() ? it->second : "0") + ")";
    }

    void RemapNode::InitPins() { AddInputPin("In", PinType::Float); AddInputPin("InMin", PinType::Float, {-1.0f,0,0,0}); AddInputPin("InMax", PinType::Float, {1.0f,0,0,0}); AddInputPin("OutMin", PinType::Float, {0.0f,0,0,0}); AddInputPin("OutMax", PinType::Float, {1.0f,0,0,0}); AddOutputPin("Out", PinType::Float); }
    std::string RemapNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& p) const {
        auto in = p.find(m_InputPins[0].id); auto imin = p.find(m_InputPins[1].id); auto imax = p.find(m_InputPins[2].id);
        auto omin = p.find(m_InputPins[3].id); auto omax = p.find(m_InputPins[4].id);
        std::string a = in != p.end() ? in->second : "0", b = imin != p.end() ? imin->second : "-1", c = imax != p.end() ? imax->second : "1";
        std::string d = omin != p.end() ? omin->second : "0", e = omax != p.end() ? omax->second : "1";
        return "(" + d + " + (" + a + " - " + b + ") / (" + c + " - " + b + ") * (" + e + " - " + d + "))";
    }

    // ── Vector Nodes ──
    void DotNode::InitPins() { AddInputPin("A", PinType::Float3); AddInputPin("B", PinType::Float3); AddOutputPin("Out", PinType::Float); }
    std::string DotNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& p) const {
        auto a = p.find(m_InputPins[0].id); auto b = p.find(m_InputPins[1].id);
        return "dot(" + (a != p.end() ? a->second : "0") + ", " + (b != p.end() ? b->second : "0") + ")";
    }

    void CrossNode::InitPins() { AddInputPin("A", PinType::Float3); AddInputPin("B", PinType::Float3); AddOutputPin("Out", PinType::Float3); }
    std::string CrossNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& p) const {
        auto a = p.find(m_InputPins[0].id); auto b = p.find(m_InputPins[1].id);
        return "cross(" + (a != p.end() ? a->second : "float3(0,0,0)") + ", " + (b != p.end() ? b->second : "float3(0,0,0)") + ")";
    }

    void NormalizeNode::InitPins() { AddInputPin("In", PinType::Float3); AddOutputPin("Out", PinType::Float3); }
    std::string NormalizeNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& p) const {
        auto in = p.find(m_InputPins[0].id); return "normalize(" + (in != p.end() ? in->second : "float3(0,0,0)") + ")";
    }

    void DistanceNode::InitPins() { AddInputPin("A", PinType::Float3); AddInputPin("B", PinType::Float3); AddOutputPin("Out", PinType::Float); }
    std::string DistanceNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& p) const {
        auto a = p.find(m_InputPins[0].id); auto b = p.find(m_InputPins[1].id);
        return "distance(" + (a != p.end() ? a->second : "float3(0,0,0)") + ", " + (b != p.end() ? b->second : "float3(0,0,0)") + ")";
    }

    void LengthNode::InitPins() { AddInputPin("In", PinType::Float3); AddOutputPin("Out", PinType::Float); }
    std::string LengthNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& p) const {
        auto in = p.find(m_InputPins[0].id); return "length(" + (in != p.end() ? in->second : "float3(0,0,0)") + ")";
    }

    // ── Input Nodes ──
    void TimeNode::InitPins() { AddOutputPin("Time", PinType::Float); }
    std::string TimeNode::GenerateHLSL(const std::unordered_map<uint32, std::string>&) const { return "IN.time"; }

    void UVNode::InitPins() { AddOutputPin("UV", PinType::Float2); }
    std::string UVNode::GenerateHLSL(const std::unordered_map<uint32, std::string>&) const { return "IN.uv"; }

    void PositionNode::InitPins() { AddOutputPin("Position", PinType::Float3); }
    std::string PositionNode::GenerateHLSL(const std::unordered_map<uint32, std::string>&) const { return "IN.positionWS"; }

    void NormalNode::InitPins() { AddOutputPin("Normal", PinType::Float3); }
    std::string NormalNode::GenerateHLSL(const std::unordered_map<uint32, std::string>&) const { return "IN.normalWS"; }

    void ViewDirNode::InitPins() { AddOutputPin("ViewDir", PinType::Float3); }
    std::string ViewDirNode::GenerateHLSL(const std::unordered_map<uint32, std::string>&) const { return "IN.viewDir"; }

    void TangentNode::InitPins() { AddOutputPin("Tangent", PinType::Float3); }
    std::string TangentNode::GenerateHLSL(const std::unordered_map<uint32, std::string>&) const { return "IN.tangentWS"; }

    // ── Art Nodes ──
    ColorNode::ColorNode(uint32 id) : ShaderNode(id, "Color", NodeCategory::Art) {
        PinValue def; def.f[0] = 1; def.f[1] = 1; def.f[2] = 1; def.f[3] = 1;
        AddInputPin("RGBA", PinType::Color, def);
        AddOutputPin("Out", PinType::Color);
    }
    std::string ColorNode::GenerateHLSL(const std::unordered_map<uint32, std::string>&) const {
        auto& c = m_InputPins[0].defaultValue.f;
        std::stringstream ss; ss << "float4(" << c[0] << ", " << c[1] << ", " << c[2] << ", " << c[3] << ")";
        return ss.str();
    }

    FloatNode::FloatNode(uint32 id) : ShaderNode(id, "Float", NodeCategory::Art) {
        AddInputPin("Value", PinType::Float);
        AddOutputPin("Out", PinType::Float);
    }
    std::string FloatNode::GenerateHLSL(const std::unordered_map<uint32, std::string>&) const {
        std::stringstream ss; ss << m_InputPins[0].defaultValue.f[0];
        return ss.str();
    }

    Vector2Node::Vector2Node(uint32 id) : ShaderNode(id, "Vector 2", NodeCategory::Art) {
        AddInputPin("XY", PinType::Float2);
        AddOutputPin("Out", PinType::Float2);
    }
    std::string Vector2Node::GenerateHLSL(const std::unordered_map<uint32, std::string>&) const {
        auto& v = m_InputPins[0].defaultValue.f;
        std::stringstream ss; ss << "float2(" << v[0] << ", " << v[1] << ")";
        return ss.str();
    }

    Vector3Node::Vector3Node(uint32 id) : ShaderNode(id, "Vector 3", NodeCategory::Art) {
        AddInputPin("XYZ", PinType::Float3);
        AddOutputPin("Out", PinType::Float3);
    }
    std::string Vector3Node::GenerateHLSL(const std::unordered_map<uint32, std::string>&) const {
        auto& v = m_InputPins[0].defaultValue.f;
        std::stringstream ss; ss << "float3(" << v[0] << ", " << v[1] << ", " << v[2] << ")";
        return ss.str();
    }

    Vector4Node::Vector4Node(uint32 id) : ShaderNode(id, "Vector 4", NodeCategory::Art) {
        AddInputPin("XYZW", PinType::Float4);
        AddOutputPin("Out", PinType::Float4);
    }
    std::string Vector4Node::GenerateHLSL(const std::unordered_map<uint32, std::string>&) const {
        auto& v = m_InputPins[0].defaultValue.f;
        std::stringstream ss; ss << "float4(" << v[0] << ", " << v[1] << ", " << v[2] << ", " << v[3] << ")";
        return ss.str();
    }

    GradientNode::GradientNode(uint32 id) : ShaderNode(id, "Gradient", NodeCategory::Art) {
        PinValue t; t.f[0] = 0.5f;
        AddInputPin("T", PinType::Float, t);
        PinValue a; a.f[0] = 0.0f; a.f[1] = 0.0f; a.f[2] = 0.0f; a.f[3] = 1.0f;
        AddInputPin("Color A", PinType::Color, a);
        PinValue b; b.f[0] = 1.0f; b.f[1] = 1.0f; b.f[2] = 1.0f; b.f[3] = 1.0f;
        AddInputPin("Color B", PinType::Color, b);
        AddOutputPin("Out", PinType::Color);
        m_SizeY = 110.0f;
    }
    std::string GradientNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& p) const {
        const auto colorExpr = [&](size_t index) -> std::string {
            auto it = p.find(m_InputPins[index].id);
            if (it != p.end()) return it->second;
            const float* c = m_InputPins[index].defaultValue.f;
            std::stringstream ss; ss << "float4(" << c[0] << ", " << c[1] << ", " << c[2] << ", " << c[3] << ")";
            return ss.str();
        };
        auto tIt = p.find(m_InputPins[0].id);
        std::string t = tIt != p.end()
                            ? tIt->second
                            : std::to_string(m_InputPins[0].defaultValue.f[0]);
        return "lerp(" + colorExpr(1) + ", " + colorExpr(2) + ", saturate(" + t + "))";
    }

    // ── Texture Node ──
    SampleTexture2DNode::SampleTexture2DNode(uint32 id) : ShaderNode(id, "Sample Texture 2D", NodeCategory::Texture) {
        AddInputPin("UV", PinType::Float2);
        AddInputPin("Texture", PinType::Texture2D);
        AddOutputPin("RGBA", PinType::Color);
        AddOutputPin("R", PinType::Float);
        AddOutputPin("G", PinType::Float);
        AddOutputPin("B", PinType::Float);
        AddOutputPin("A", PinType::Float);
        m_SizeY = 180.0f;
    }

    std::string SampleTexture2DNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& pinOutputs) const {
        auto uvIt = pinOutputs.find(m_InputPins[0].id);
        std::string uv = uvIt != pinOutputs.end() ? uvIt->second : "IN.uv";
        std::stringstream ss;
        ss << "SAMPLE_TEXTURE2D(_MainTex, sampler_MainTex, " << uv << ")";
        return ss.str();
    }

    std::string SampleTexture2DNode::GeneratePropertyDecl() const {
        return "Texture2D _MainTex;\nSamplerState sampler_MainTex;\n";
    }

    TexelSizeNode::TexelSizeNode(uint32 id) : ShaderNode(id, "Texel Size", NodeCategory::Texture) {
        AddInputPin("Texture", PinType::Texture2D);
        AddOutputPin("Texel Size", PinType::Float2);
    }
    std::string TexelSizeNode::GenerateHLSL(const std::unordered_map<uint32, std::string>&) const {
        return "_MainTex_TexelSize.xy";
    }
    std::string TexelSizeNode::GeneratePropertyDecl() const {
        return "float4 _MainTex_TexelSize = float4(1.0 / 1024.0, 1.0 / 1024.0, 1024.0, 1024.0);\n";
    }

    // ── Noise Node ──
    void NoiseNode::InitPins() { AddInputPin("UV", PinType::Float2); AddInputPin("Scale", PinType::Float, {1.0f,0,0,0}); AddOutputPin("Out", PinType::Float); }
    std::string NoiseNode::GenerateHLSL(const std::unordered_map<uint32, std::string>& p) const {
        auto uv = p.find(m_InputPins[0].id); auto sc = p.find(m_InputPins[1].id);
        std::string u = uv != p.end() ? uv->second : "IN.uv";
        std::string s = sc != p.end() ? sc->second : "1.0";
        std::stringstream ss;
        ss << "((sin(" << u << ".x * " << s << " * 12.9898 + " << u << ".y * " << s << " * 78.233) * 43758.5453 - floor(sin(" << u << ".x * " << s << " * 12.9898 + " << u << ".y * " << s << " * 78.233) * 43758.5453))";
        return ss.str();
    }

    // ── Reroute: single pass-through input/output ──
    RerouteNode::RerouteNode(uint32 id)
        : ShaderNode(id, "Reroute", NodeCategory::Reroute) {
        AddInputPin("In", PinType::DynamicVector);
        AddOutputPin("Out", PinType::DynamicVector);
        m_SizeX = 80.0f;
        m_SizeY = 60.0f;
    }
    std::string RerouteNode::GenerateHLSL(
        const std::unordered_map<uint32, std::string>& pinOutputs) const {
        if (m_InputPins.empty()) return "0";
        auto it = pinOutputs.find(m_InputPins[0].id);
        return it != pinOutputs.end() ? it->second : "0";
    }
    std::unique_ptr<ShaderNode> RerouteNode::Clone(uint32 newId) const {
        auto copy = std::make_unique<RerouteNode>(newId);
        CopyShaderPinDefaults(*this, *copy);
        return copy;
    }

    // ── Custom HLSL: comment-declared pins + return expression body ──
    namespace {
        std::string TrimShaderCodeLine(const std::string& line) {
            const size_t begin = line.find_first_not_of(" \t\r\n");
            if (begin == std::string::npos) return {};
            const size_t end = line.find_last_not_of(" \t\r\n");
            return line.substr(begin, end - begin + 1);
        }

        PinType ShaderPinTypeFromName(const std::string& token) {
            std::string lower = token;
            std::transform(lower.begin(), lower.end(), lower.begin(),
                           [](unsigned char c) {
                               return static_cast<char>(std::tolower(c));
                           });
            if (lower == "float") return PinType::Float;
            if (lower == "float2" || lower == "vec2") return PinType::Float2;
            if (lower == "float3" || lower == "vec3") return PinType::Float3;
            if (lower == "float4" || lower == "vec4") return PinType::Float4;
            if (lower == "color") return PinType::Color;
            if (lower == "texture2d") return PinType::Texture2D;
            if (lower == "samplerstate") return PinType::SamplerState;
            if (lower == "bool" || lower == "boolean") return PinType::Boolean;
            return PinType::DynamicVector;
        }
    } // namespace

    CustomHLSLNode::CustomHLSLNode(uint32 id)
        : ShaderNode(id, "Custom HLSL", NodeCategory::CustomHLSL) {
        m_SizeX = 220.0f;
        m_SizeY = 160.0f;
        ParsePins();
    }
    void CustomHLSLNode::ParsePins() {
        m_InputPins.clear();
        m_OutputPins.clear();
        std::istringstream stream(m_HLSLCode);
        std::string line;
        while (std::getline(stream, line)) {
            const std::string trimmed = TrimShaderCodeLine(line);
            if (trimmed.rfind("//", 0) != 0) continue;
            const std::string body = TrimShaderCodeLine(trimmed.substr(2));
            const bool isInput = body.rfind("@input", 0) == 0;
            const bool isOutput = body.rfind("@output", 0) == 0;
            if (!isInput && !isOutput) continue;
            std::istringstream directive(body);
            std::string tag, typeToken, name;
            if (!(directive >> tag >> typeToken >> name)) continue;
            if (name.empty()) continue;
            const PinType type = ShaderPinTypeFromName(typeToken);
            if (isInput)
                AddInputPin(name, type);
            else
                AddOutputPin(name, type);
        }
    }
    std::string CustomHLSLNode::GenerateHLSL(
        const std::unordered_map<uint32, std::string>& pinOutputs) const {
        std::string expression;
        std::istringstream stream(m_HLSLCode);
        std::string line;
        while (std::getline(stream, line)) {
            const std::string trimmed = TrimShaderCodeLine(line);
            if (trimmed.empty() || trimmed.rfind("//", 0) == 0) continue;
            if (trimmed.rfind("return", 0) == 0 &&
                (trimmed.size() == 6 || std::isspace(
                                            static_cast<unsigned char>(
                                                trimmed[6])))) {
                expression = TrimShaderCodeLine(trimmed.substr(6));
                while (!expression.empty() && expression.back() == ';')
                    expression.pop_back();
                expression = TrimShaderCodeLine(expression);
            }
        }
        if (expression.empty()) return "0";
        std::unordered_map<std::string, std::string> substitutions;
        for (const Pin& pin : m_InputPins) {
            auto it = pinOutputs.find(pin.id);
            substitutions[pin.name] =
                it != pinOutputs.end() ? it->second : "0";
        }
        if (substitutions.empty()) return expression;
        std::string result;
        result.reserve(expression.size());
        size_t i = 0;
        while (i < expression.size()) {
            const unsigned char ch =
                static_cast<unsigned char>(expression[i]);
            if (std::isalpha(ch) || ch == '_') {
                size_t j = i + 1;
                while (j < expression.size()) {
                    const unsigned char next =
                        static_cast<unsigned char>(expression[j]);
                    if (!std::isalnum(next) && next != '_') break;
                    ++j;
                }
                const std::string token = expression.substr(i, j - i);
                auto sub = substitutions.find(token);
                result += sub != substitutions.end() ? sub->second : token;
                i = j;
            } else {
                result.push_back(expression[i]);
                ++i;
            }
        }
        return result;
    }
    std::string CustomHLSLNode::GeneratePropertyDecl() const { return ""; }
    std::unique_ptr<ShaderNode> CustomHLSLNode::Clone(uint32 newId) const {
        auto copy = std::make_unique<CustomHLSLNode>(newId);
        copy->SetHLSLCode(m_HLSLCode);
        CopyShaderPinDefaults(*this, *copy);
        return copy;
    }
    void CustomHLSLNode::DrawInlineContent() {
        static char buffer[4096] = {};
        static std::string lastCode;
        if (lastCode != m_HLSLCode) {
            std::strncpy(buffer, m_HLSLCode.c_str(), sizeof(buffer) - 1);
            buffer[sizeof(buffer) - 1] = '\0';
            lastCode = m_HLSLCode;
        }
        if (ImGui::InputTextMultiline("##CustomHLSLCode", buffer,
                                      sizeof(buffer), ImVec2(200.0f, 100.0f))) {
            SetHLSLCode(buffer);
            lastCode = m_HLSLCode;
        }
    }

    // ── Subgraph reference: pass-through with referenced graph path ──
    SubgraphRefNode::SubgraphRefNode(uint32 id)
        : ShaderNode(id, "Subgraph", NodeCategory::SubgraphRef) {
        AddInputPin("In", PinType::DynamicVector);
        AddOutputPin("Out", PinType::DynamicVector);
        m_SizeX = 140.0f;
        m_SizeY = 70.0f;
    }
    std::string SubgraphRefNode::GenerateHLSL(
        const std::unordered_map<uint32, std::string>& pinOutputs) const {
        if (m_InputPins.empty()) return "0";
        auto it = pinOutputs.find(m_InputPins[0].id);
        return it != pinOutputs.end() ? it->second : "0";
    }
    std::unique_ptr<ShaderNode> SubgraphRefNode::Clone(uint32 newId) const {
        auto copy = std::make_unique<SubgraphRefNode>(newId);
        copy->SetSubgraphPath(m_SubgraphPath);
        CopyShaderPinDefaults(*this, *copy);
        return copy;
    }

}} // namespace Engine::ShaderGraph
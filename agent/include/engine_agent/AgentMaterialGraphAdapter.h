#pragma once

/**
 * @file AgentMaterialGraphAdapter.h
 * @brief Material graph agent adapter (AI-4 / 9.455).
 *
 * Wraps the existing pure MaterialGraph model/compiler/preview:
 *   - validated DAG node/link mutation (fail-closed, cycles/pin errors reject)
 *   - hot compile returning exact MaterialGraphIssue (incl. nodeId)
 *   - deterministic auto-repair for missing output/texture-path/links using
 *     exact error node/link ids, bounded iterations, fail-closed rollback
 *   - deterministic CPU material preview for before/after comparison
 */

#include "Engine/Editor/MaterialGraph/MaterialGraph.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphCompiler.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphPreview.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace engine_agent {

using Engine::MaterialGraph::MaterialCompiledShader;
using Engine::MaterialGraph::MaterialGraph;
using Engine::MaterialGraph::MaterialGraphIssue;
using Engine::MaterialGraph::MaterialIssueSeverity;
using Engine::MaterialGraph::MaterialLink;
using Engine::MaterialGraph::MaterialNode;
using Engine::MaterialGraph::MaterialNodeKind;
using Engine::MaterialGraph::MaterialPreviewImage;
using Engine::MaterialGraph::MaterialPreviewSettings;

class AgentMaterialGraphAdapter {
public:
    static constexpr const char* kDefaultTexturePath =
        "assets/textures/agent_default_white.png";

    AgentMaterialGraphAdapter() = default;
    explicit AgentMaterialGraphAdapter(MaterialGraph graph)
        : m_Graph(std::move(graph)) {}

    const MaterialGraph& Graph() const { return m_Graph; }

    bool SetGraph(const MaterialGraph& graph) {
        MaterialGraph probe = graph;
        std::vector<MaterialGraphIssue> issues;
        if (!Engine::MaterialGraph::ValidateMaterialGraph(probe, issues))
            return false;
        m_Graph = std::move(probe);
        return true;
    }

    uint32 AddNode(MaterialNodeKind kind, const Engine::Vec2& position,
                   const std::string& name = "") {
        MaterialGraph backup = m_Graph;
        const uint32 id =
            Engine::MaterialGraph::AddMaterialNode(m_Graph, kind, position,
                                                   name);
        if (id == 0) m_Graph = std::move(backup);
        return id;
    }

    bool RemoveNode(uint32 nodeId) {
        MaterialGraph backup = m_Graph;
        if (!Engine::MaterialGraph::RemoveMaterialNode(m_Graph, nodeId)) {
            m_Graph = std::move(backup);
            return false;
        }
        return true;
    }

    uint32 AddLink(uint32 fromNode, uint32 fromOutput, uint32 toNode,
                   uint32 toInput) {
        MaterialGraph backup = m_Graph;
        const uint32 id = Engine::MaterialGraph::AddMaterialLink(
            m_Graph, fromNode, fromOutput, toNode, toInput);
        if (id == 0) m_Graph = std::move(backup);
        return id;
    }

    bool RemoveLink(uint32 linkId) {
        MaterialGraph backup = m_Graph;
        if (!Engine::MaterialGraph::RemoveMaterialLink(m_Graph, linkId)) {
            m_Graph = std::move(backup);
            return false;
        }
        return true;
    }

    bool SetNodeValues(uint32 nodeId,
                       const std::array<float, 4>& values) {
        const float raw[4] = {values[0], values[1], values[2], values[3]};
        return Engine::MaterialGraph::SetMaterialNodeValues(m_Graph, nodeId,
                                                            raw);
    }

    bool SetTexturePath(uint32 nodeId, const std::string& path) {
        return Engine::MaterialGraph::SetMaterialNodeTexturePath(
            m_Graph, nodeId, path);
    }

    bool Validate(std::vector<MaterialGraphIssue>* outIssues = nullptr) const {
        std::vector<MaterialGraphIssue> issues;
        const bool ok =
            Engine::MaterialGraph::ValidateMaterialGraph(m_Graph, issues);
        if (outIssues) *outIssues = std::move(issues);
        return ok;
    }

    bool Compile(MaterialCompiledShader& outShader) const {
        return Engine::MaterialGraph::CompileMaterialGraphToGlsl(m_Graph,
                                                                  outShader);
    }

    bool RenderPreview(const MaterialPreviewSettings& settings,
                       MaterialPreviewImage& outImage,
                       std::vector<MaterialGraphIssue>* outIssues = nullptr)
        const {
        const auto sampleTexture = [](const std::string&, const Engine::Vec2&,
                                      Engine::Vec4& outColor) {
            outColor = Engine::Vec4(0.5f, 0.5f, 0.5f, 1.0f);
            return true;
        };
        return Engine::MaterialGraph::RenderMaterialGraphPreview(
            m_Graph, settings, sampleTexture, outImage, outIssues);
    }

    /**
     * Bounded compile-repair loop. Repairs exact node ids reported by the
     * compiler (missing texture path / missing output / invalid link); any
     * unrecognized error stops and leaves the graph untouched from the last
     * committed repair step? For safety the entire attempt is rolled back on
     * failure so callers never observe a half-repaired graph.
     */
    bool AutoRepairCompile(std::vector<uint32>* outRepairedNodeIds = nullptr,
                           MaterialCompiledShader* outShader = nullptr,
                           int maxIterations = 8) {
        if (maxIterations <= 0 || maxIterations > 64) return false;
        MaterialGraph original = m_Graph;
        std::vector<uint32> repaired;
        MaterialCompiledShader shader;
        bool success = false;
        for (int iteration = 0; iteration < maxIterations; ++iteration) {
            if (Compile(shader)) {
                success = true;
                break;
            }
            const MaterialGraphIssue* error = nullptr;
            for (const auto& issue : shader.issues) {
                if (issue.severity == MaterialIssueSeverity::Error) {
                    error = &issue;
                    break;
                }
            }
            if (!error) break;
            if (error->code == "compile.output.missing") {
                if (Engine::MaterialGraph::FindMaterialOutputNode(m_Graph) !=
                    nullptr) {
                    break;
                }
                const uint32 id = AddNode(MaterialNodeKind::Output,
                                          Engine::Vec2(0.0f, 0.0f));
                if (id == 0) break;
                repaired.push_back(id);
                continue;
            }
            if (error->code == "compile.texture.missingPath" &&
                error->nodeId != 0) {
                if (!SetTexturePath(error->nodeId, kDefaultTexturePath))
                    break;
                repaired.push_back(error->nodeId);
                continue;
            }
            if (error->code == "compile.link.invalid" &&
                error->linkId != 0) {
                if (!RemoveLink(error->linkId)) break;
                continue;
            }
            break;
        }
        if (!success) {
            m_Graph = std::move(original);
            return false;
        }
        if (outRepairedNodeIds) *outRepairedNodeIds = std::move(repaired);
        if (outShader) *outShader = std::move(shader);
        return true;
    }

private:
    MaterialGraph m_Graph;
};

}  // namespace engine_agent

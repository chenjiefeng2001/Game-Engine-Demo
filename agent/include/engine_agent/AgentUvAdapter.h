#pragma once

/**
 * @file AgentUvAdapter.h
 * @brief UV & material graph agent adapters (AI-4 / 9.455).
 *
 * UV adapter wraps the existing pure UV pipeline:
 *   Analyze (stretch/overlap diagnostics) -> Unwrap projection -> Pack ->
 *   verify thresholds; pinned vertices are respected/protected and all
 *   operations fail closed without partially mutating the document.
 */

#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Editor/EditorUvDiagnostics.h"
#include "Engine/Editor/EditorUvDocument.h"
#include "Engine/Editor/EditorUvLayoutTools.h"
#include "Engine/Editor/EditorUvSelection.h"
#include "Engine/Editor/EditorUvUnwrap.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace engine_agent {

using Engine::Mesh;
using Engine::UvDocument;
using Engine::UvDiagnostics;

enum class AgentUvProjection : uint8_t {
    Box,
    PlanarX,
    PlanarY,
    PlanarZ,
    CylindricalX,
    CylindricalY,
    CylindricalZ,
    SphericalX,
    SphericalY,
    SphericalZ
};

struct AgentUvMetrics {
    uint32 degenerateFaces = 0;
    uint32 overlappingFaces = 0;
    float maxAreaDistortion = 0.0f;
    float maxAngleDistortionDegrees = 0.0f;
    float maxOverlapFraction = 0.0f;
};

inline bool AgentUvMetricsWithin(const AgentUvMetrics& metrics,
                                 float maxAreaDistortion = 1.0f,
                                 float maxAngleDistortionDegrees = 15.0f,
                                 float maxOverlapFraction = 1e-4f) {
    if (!std::isfinite(maxAreaDistortion) || maxAreaDistortion < 0.0f ||
        !std::isfinite(maxAngleDistortionDegrees) ||
        maxAngleDistortionDegrees < 0.0f ||
        !std::isfinite(maxOverlapFraction) || maxOverlapFraction < 0.0f) {
        return false;
    }
    return metrics.degenerateFaces == 0 && metrics.overlappingFaces == 0 &&
           metrics.maxAreaDistortion <= maxAreaDistortion &&
           metrics.maxAngleDistortionDegrees <= maxAngleDistortionDegrees &&
           metrics.maxOverlapFraction <= maxOverlapFraction;
}

class AgentUvAdapter {
public:
    AgentUvAdapter(Mesh& mesh, UvDocument& doc)
        : m_Mesh(mesh), m_Doc(doc), m_Selection(doc) {}

    bool IsValid() const {
        return Engine::ValidateUvDocumentForMesh(m_Mesh, m_Doc);
    }

    bool Analyze(AgentUvMetrics& out) const {
        UvDiagnostics diagnostics;
        if (!Engine::ComputeUvDiagnostics(m_Mesh, m_Doc, diagnostics))
            return false;
        out.degenerateFaces = diagnostics.degenerateFaces;
        out.overlappingFaces = diagnostics.overlappingFaces;
        out.maxAreaDistortion = diagnostics.maxAreaDistortion;
        out.maxAngleDistortionDegrees =
            diagnostics.maxAngleDistortionDegrees;
        out.maxOverlapFraction = diagnostics.maxOverlapFraction;
        return true;
    }

    bool Unwrap(AgentUvProjection projection, float tileSize = 1.0f) {
        if (!IsValid() || !m_Selection.PinnedVertices().empty())
            return false;
        if (!std::isfinite(tileSize) || tileSize <= 0.0f) return false;
        UvDocument backup = m_Doc;
        bool ok = false;
        switch (projection) {
            case AgentUvProjection::Box:
                ok = Engine::ProjectBoxUvDocument(m_Mesh, m_Doc, tileSize);
                break;
            case AgentUvProjection::PlanarX:
                ok = Engine::ProjectPlanarUvDocument(
                    m_Mesh, m_Doc, Engine::UvProjectionAxis::X, tileSize);
                break;
            case AgentUvProjection::PlanarY:
                ok = Engine::ProjectPlanarUvDocument(
                    m_Mesh, m_Doc, Engine::UvProjectionAxis::Y, tileSize);
                break;
            case AgentUvProjection::PlanarZ:
                ok = Engine::ProjectPlanarUvDocument(
                    m_Mesh, m_Doc, Engine::UvProjectionAxis::Z, tileSize);
                break;
            case AgentUvProjection::CylindricalX:
                ok = Engine::ProjectCylindricalUvDocument(
                    m_Mesh, m_Doc, Engine::UvProjectionAxis::X, tileSize);
                break;
            case AgentUvProjection::CylindricalY:
                ok = Engine::ProjectCylindricalUvDocument(
                    m_Mesh, m_Doc, Engine::UvProjectionAxis::Y, tileSize);
                break;
            case AgentUvProjection::CylindricalZ:
                ok = Engine::ProjectCylindricalUvDocument(
                    m_Mesh, m_Doc, Engine::UvProjectionAxis::Z, tileSize);
                break;
            case AgentUvProjection::SphericalX:
                ok = Engine::ProjectSphericalUvDocument(
                    m_Mesh, m_Doc, Engine::UvProjectionAxis::X, tileSize);
                break;
            case AgentUvProjection::SphericalY:
                ok = Engine::ProjectSphericalUvDocument(
                    m_Mesh, m_Doc, Engine::UvProjectionAxis::Y, tileSize);
                break;
            case AgentUvProjection::SphericalZ:
                ok = Engine::ProjectSphericalUvDocument(
                    m_Mesh, m_Doc, Engine::UvProjectionAxis::Z, tileSize);
                break;
            default:
                ok = false;
                break;
        }
        if (!ok) m_Doc = std::move(backup);
        return ok;
    }

    bool Pack(float padding = 0.01f, bool allowRotation = false) {
        if (!IsValid() || !m_Selection.PinnedVertices().empty())
            return false;
        UvDocument backup = m_Doc;
        if (!Engine::PackUvIslands(m_Mesh, m_Doc, padding, nullptr,
                                   allowRotation)) {
            m_Doc = std::move(backup);
            return false;
        }
        return true;
    }

    /**
     * Repair pipeline: Unwrap + Pack, verify thresholds, commit only when the
     * final diagnostics pass (fail-closed restore on any failure).
     */
    bool Repair(AgentUvProjection projection, float padding,
                AgentUvMetrics* outMetrics = nullptr,
                float maxAreaDistortion = 1.0f,
                float maxAngleDistortionDegrees = 15.0f,
                float maxOverlapFraction = 1e-4f) {
        if (!IsValid() || !m_Selection.PinnedVertices().empty()) return false;
        UvDocument backup = m_Doc;
        if (!Unwrap(projection) || !Pack(padding)) {
            m_Doc = std::move(backup);
            return false;
        }
        AgentUvMetrics metrics;
        if (!Analyze(metrics) ||
            !AgentUvMetricsWithin(metrics, maxAreaDistortion,
                                  maxAngleDistortionDegrees,
                                  maxOverlapFraction)) {
            m_Doc = std::move(backup);
            return false;
        }
        if (outMetrics) *outMetrics = metrics;
        return true;
    }

    bool PinVertices(const std::vector<uint32>& indices) {
        if (!IsValid() || indices.empty()) return false;
        for (uint32 index : indices) {
            if (index >= m_Doc.uvs.size()) return false;
        }
        m_Selection.SetMode(Engine::UvSelectionMode::Vertex);
        if (!m_Selection.SelectVertices(indices, false)) return false;
        return m_Selection.PinSelectedVertices();
    }

    void ClearPins() { m_Selection.ClearPinned(); }
    const std::vector<uint32>& PinnedVertices() const {
        return m_Selection.PinnedVertices();
    }

    bool AlignUnpinned(Engine::UvAlignAxis axis, Engine::UvAlignMode mode) {
        if (!IsValid()) return false;
        if (!m_Selection.SetMode(Engine::UvSelectionMode::Vertex))
            return false;
        if (!m_Selection.SelectAll()) return false;
        return Engine::AlignUvSelection(m_Selection, axis, mode);
    }

    bool WriteToMesh(uint32 channel) {
        if (!IsValid() || channel >= Engine::kUvChannelCount) return false;
        std::vector<Engine::Vertex3D> vertices = m_Mesh.GetVertices();
        if (vertices.size() != m_Doc.uvs.size()) return false;
        for (size_t i = 0; i < vertices.size(); ++i) {
            if (!std::isfinite(m_Doc.uvs[i].x) ||
                !std::isfinite(m_Doc.uvs[i].y)) {
                return false;
            }
            Engine::SetVertexUvChannel(vertices[i], channel, m_Doc.uvs[i]);
        }
        m_Mesh.SetVertices(vertices);
        m_Doc.channel = channel;
        return true;
    }

private:
    Mesh& m_Mesh;
    UvDocument& m_Doc;
    Engine::UvSelectionController m_Selection;
};

}  // namespace engine_agent

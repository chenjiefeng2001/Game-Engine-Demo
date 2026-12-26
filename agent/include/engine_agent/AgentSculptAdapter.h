#pragma once

/**
 * @file AgentSculptAdapter.h
 * @brief Sculpt mesh agent adapter (AI-4 / 9.457).
 *
 * Wraps the existing pure sculpt modules (EditorSculptMesh, EditorSculptBrush,
 * EditorSculptStroke, EditorSculptCompositing, EditorSculptSerialization):
 *   - engine Mesh <-> sculpt mesh import/export
 *   - validated brush and stroke application with normal recomputation
 *   - mask paint/clear/invert/blur/grow/shrink and vertex locking
 *   - smooth, subdivision, decimation and symmetry operations
 *   - diagnostics via DiagnoseSculptMesh
 * All mutations operate on validated copies and commit only on success.
 */

#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Editor/Sculpt/EditorSculptBrush.h"
#include "Engine/Editor/Sculpt/EditorSculptCompositing.h"
#include "Engine/Editor/Sculpt/EditorSculptMesh.h"
#include "Engine/Editor/Sculpt/EditorSculptSerialization.h"
#include "Engine/Editor/Sculpt/EditorSculptStroke.h"
#include "Engine/Editor/EditorMeshEdit.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace engine_agent {

using Engine::Mesh;
using Engine::Vec3;
using Engine::Sculpt::EditorSculptMesh;
using Engine::Sculpt::SculptBrushParams;
using Engine::Sculpt::SculptBrushType;
using Engine::Sculpt::SculptIssue;
using Engine::Sculpt::SculptStroke;
using Engine::Sculpt::SculptStrokePoint;
using Engine::Sculpt::SculptVertex;

class AgentSculptAdapter {
public:
    AgentSculptAdapter() = default;

    const EditorSculptMesh& GetMesh() const { return m_Mesh; }
    bool IsValid() const { return m_Mesh.IsValid(); }

    bool SetMesh(const EditorSculptMesh& mesh) {
        if (!mesh.IsValid()) return false;
        m_Mesh = mesh;
        return true;
    }

    bool ImportMesh(const Mesh& source, const std::string& name = {}) {
        if (!Engine::ValidateMeshIndices(source) ||
            source.GetVertices().empty() || source.GetIndices().empty()) {
            return false;
        }
        EditorSculptMesh working;
        working.name = name.empty() ? "SculptMesh" : name;
        working.vertices.reserve(source.GetVertices().size());
        bool needsNormals = false;
        for (const Engine::Vertex3D& vertex : source.GetVertices()) {
            if (!std::isfinite(vertex.position.x) ||
                !std::isfinite(vertex.position.y) ||
                !std::isfinite(vertex.position.z) ||
                !std::isfinite(vertex.normal.x) ||
                !std::isfinite(vertex.normal.y) ||
                !std::isfinite(vertex.normal.z)) {
                return false;
            }
            SculptVertex sculptVertex;
            sculptVertex.position = vertex.position;
            sculptVertex.normal = vertex.normal;
            sculptVertex.mask = 0.0f;
            sculptVertex.locked = false;
            if (Vec3::Length(sculptVertex.normal) <= 1e-8f)
                needsNormals = true;
            working.vertices.push_back(sculptVertex);
        }
        working.triangles = source.GetIndices();
        if (!working.IsValid()) return false;
        if (needsNormals) Engine::Sculpt::ComputeSculptNormals(working);
        m_Mesh = std::move(working);
        return true;
    }

    bool ExportMesh(Mesh& outMesh) const {
        return Engine::Sculpt::ConvertSculptMeshToEngineMesh(m_Mesh, outMesh);
    }

    bool ApplyBrush(const SculptBrushParams& params) {
        if (!m_Mesh.IsValid() || !ValidateBrush(params)) return false;
        EditorSculptMesh working = m_Mesh;
        Engine::Sculpt::ApplySculptBrush(working, params);
        Engine::Sculpt::ComputeSculptNormals(working);
        if (!working.IsValid()) return false;
        m_Mesh = std::move(working);
        return true;
    }

    bool ApplyStroke(const SculptStroke& stroke) {
        if (!m_Mesh.IsValid() || stroke.points.empty()) return false;
        for (const SculptStrokePoint& point : stroke.points) {
            if (!std::isfinite(point.time) || !ValidateBrush(point.brush))
                return false;
        }
        EditorSculptMesh working = m_Mesh;
        if (!Engine::Sculpt::ApplySculptStroke(working, stroke) ||
            !working.IsValid()) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

    bool PaintMask(const Vec3& center, float32 radius, float32 value) {
        if (!m_Mesh.IsValid() || !IsFinite(center) ||
            !std::isfinite(radius) || radius <= 0.0f ||
            !std::isfinite(value)) {
            return false;
        }
        EditorSculptMesh working = m_Mesh;
        if (!Engine::Sculpt::PaintSculptMask(working, center, radius, value) ||
            !working.IsValid()) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

    bool ClearMask() {
        if (!m_Mesh.IsValid()) return false;
        EditorSculptMesh working = m_Mesh;
        Engine::Sculpt::ClearSculptMask(working);
        if (!working.IsValid()) return false;
        m_Mesh = std::move(working);
        return true;
    }

    bool InvertMask() {
        if (!m_Mesh.IsValid()) return false;
        EditorSculptMesh working = m_Mesh;
        if (!Engine::Sculpt::InvertSculptMask(working) || !working.IsValid())
            return false;
        m_Mesh = std::move(working);
        return true;
    }

    bool BlurMask(int iterations) {
        if (!m_Mesh.IsValid() || iterations <= 0 || iterations > 64)
            return false;
        EditorSculptMesh working = m_Mesh;
        if (!Engine::Sculpt::BlurSculptMask(working, iterations) ||
            !working.IsValid()) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

    bool GrowMask(int iterations, float32 strength = 1.0f) {
        if (!m_Mesh.IsValid() || iterations <= 0 || iterations > 64)
            return false;
        EditorSculptMesh working = m_Mesh;
        if (!Engine::Sculpt::GrowSculptMask(working, iterations, strength) ||
            !working.IsValid()) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

    bool ShrinkMask(int iterations, float32 strength = 1.0f) {
        if (!m_Mesh.IsValid() || iterations <= 0 || iterations > 64)
            return false;
        EditorSculptMesh working = m_Mesh;
        if (!Engine::Sculpt::ShrinkSculptMask(working, iterations, strength) ||
            !working.IsValid()) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

    bool SetLocked(const std::vector<uint32>& indices, bool locked) {
        if (!m_Mesh.IsValid() || indices.empty()) return false;
        for (uint32 index : indices) {
            if (index >= m_Mesh.vertices.size()) return false;
        }
        EditorSculptMesh working = m_Mesh;
        for (uint32 index : indices)
            working.vertices[index].locked = locked;
        if (!working.IsValid()) return false;
        m_Mesh = std::move(working);
        return true;
    }

    bool Smooth(int iterations) {
        if (!m_Mesh.IsValid() || iterations <= 0 || iterations > 64)
            return false;
        EditorSculptMesh working = m_Mesh;
        if (!Engine::Sculpt::SmoothSculptMesh(working, iterations) ||
            !working.IsValid()) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

    bool Subdivide(int iterations) {
        if (!m_Mesh.IsValid() || iterations <= 0 || iterations > 3)
            return false;
        EditorSculptMesh working = m_Mesh;
        if (!Engine::Sculpt::SubdivideSculptMesh(working, iterations) ||
            !working.IsValid()) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

    bool Decimate(float32 cellSize) {
        if (!m_Mesh.IsValid() || !std::isfinite(cellSize) || cellSize <= 0.0f)
            return false;
        EditorSculptMesh working = m_Mesh;
        if (!Engine::Sculpt::DecimateSculptMesh(working, cellSize) ||
            !working.IsValid()) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

    bool Symmetrize(int32 axis, bool keepPositive = true,
                    float32 epsilon = 1e-4f) {
        if (!m_Mesh.IsValid() || axis < 0 || axis > 2 ||
            !std::isfinite(epsilon) || epsilon <= 0.0f) {
            return false;
        }
        EditorSculptMesh working = m_Mesh;
        if (!Engine::Sculpt::SymmetrizeSculptMesh(working, axis, keepPositive,
                                                  epsilon) ||
            !working.IsValid()) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

    bool RecomputeNormals() {
        if (!m_Mesh.IsValid()) return false;
        EditorSculptMesh working = m_Mesh;
        Engine::Sculpt::ComputeSculptNormals(working);
        if (!working.IsValid()) return false;
        m_Mesh = std::move(working);
        return true;
    }

    std::vector<SculptIssue> Diagnose() const {
        return Engine::Sculpt::DiagnoseSculptMesh(m_Mesh);
    }

private:
    static bool IsFinite(const Vec3& value) {
        return std::isfinite(value.x) && std::isfinite(value.y) &&
               std::isfinite(value.z);
    }

    static bool ValidateBrush(const SculptBrushParams& params) {
        if (static_cast<uint8>(params.type) >
            static_cast<uint8>(SculptBrushType::Crease)) {
            return false;
        }
        if (!IsFinite(params.center) || !IsFinite(params.grabDelta) ||
            !IsFinite(params.flattenNormal)) {
            return false;
        }
        if (!std::isfinite(params.radius) || params.radius <= 0.0f ||
            !std::isfinite(params.strength) ||
            !std::isfinite(params.falloff)) {
            return false;
        }
        if ((params.mirrorMask & ~7u) != 0u) return false;
        return true;
    }

    EditorSculptMesh m_Mesh;
};

}  // namespace engine_agent

#pragma once

/**
 * @file AgentProceduralMeshAdapter.h
 * @brief Procedural mesh agent adapter (AI-4 / 9.457).
 *
 * Wraps the existing runtime Mesh primitives and EditorMesh* pure modules
 * (analysis, cleanup, origin, proportional editing, component separation and
 * common edit operations) with fail-closed agent operations:
 *   - validated cube/sphere/plane/cylinder primitive generation
 *   - deterministic statistics and health analysis
 *   - cleanup, origin centering, transform bake, normal recalculation
 *   - proportional translation and face subdivide/extrude/bevel/symmetrize
 *   - loose component split/removal
 * All mutating operations run on copies and commit only when the result is a
 * valid finite mesh.
 */

#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Editor/EditorMeshAnalysis.h"
#include "Engine/Editor/EditorMeshCleanup.h"
#include "Engine/Editor/EditorMeshComponents.h"
#include "Engine/Editor/EditorMeshEdit.h"
#include "Engine/Editor/EditorMeshOrigin.h"
#include "Engine/Editor/EditorMeshProportional.h"

#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace engine_agent {

using Engine::Mat4;
using Engine::Mesh;
using Engine::MeshCleanupOptions;
using Engine::MeshCleanupReport;
using Engine::MeshStatistics;
using Engine::ProportionalFalloff;
using Engine::Vec3;

class AgentProceduralMeshAdapter {
public:
    AgentProceduralMeshAdapter() = default;

    const Mesh& GetMesh() const { return m_Mesh; }
    bool IsValid() const { return IsUsableMesh(m_Mesh); }

    bool SetMesh(const Mesh& mesh) {
        if (!IsUsableMesh(mesh)) return false;
        m_Mesh = mesh;
        return true;
    }

    bool CreateCube(float32 size) {
        if (!std::isfinite(size) || size <= 0.0f) return false;
        return AdoptMesh(Mesh::CreateCube(size));
    }

    bool CreateSphere(float32 radius, int32 segments) {
        if (!std::isfinite(radius) || radius <= 0.0f || segments < 3 ||
            segments > 256) {
            return false;
        }
        return AdoptMesh(Mesh::CreateSphere(radius, segments));
    }

    bool CreatePlane(float32 width, float32 height) {
        if (!std::isfinite(width) || width <= 0.0f ||
            !std::isfinite(height) || height <= 0.0f) {
            return false;
        }
        return AdoptMesh(Mesh::CreatePlane(width, height));
    }

    bool CreateCylinder(float32 radius, float32 height, int32 segments) {
        if (!std::isfinite(radius) || radius <= 0.0f ||
            !std::isfinite(height) || height <= 0.0f || segments < 3 ||
            segments > 256) {
            return false;
        }
        return AdoptMesh(Mesh::CreateCylinder(radius, height, segments));
    }

    bool Analyze(MeshStatistics& outStats) const {
        if (!IsUsableMesh(m_Mesh)) return false;
        MeshStatistics stats;
        if (!Engine::ComputeMeshStatistics(m_Mesh, stats)) return false;
        outStats = stats;
        return true;
    }

    bool Cleanup(const MeshCleanupOptions& options,
                 MeshCleanupReport* outReport = nullptr) {
        if (!IsUsableMesh(m_Mesh)) return false;
        Mesh working = m_Mesh;
        MeshCleanupReport report;
        if (!Engine::CleanupMesh(working, options, &report) ||
            !IsUsableMesh(working)) {
            return false;
        }
        m_Mesh = std::move(working);
        if (outReport) *outReport = report;
        return true;
    }

    bool CenterToOrigin(Vec3* outCenter = nullptr) {
        if (!IsUsableMesh(m_Mesh)) return false;
        Vec3 center;
        if (!Engine::ComputeMeshBoundsCenter(m_Mesh, center)) return false;
        Mesh working = m_Mesh;
        if (!Engine::ShiftMeshToLocalOrigin(working, center) ||
            !IsUsableMesh(working)) {
            return false;
        }
        m_Mesh = std::move(working);
        if (outCenter) *outCenter = center;
        return true;
    }

    bool BakeTransform(const Mat4& transform) {
        if (!IsUsableMesh(m_Mesh)) return false;
        Mesh working = m_Mesh;
        if (!Engine::BakeTransformIntoMesh(working, transform) ||
            !IsUsableMesh(working)) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

    bool ProportionalTranslate(const std::vector<uint32>& selected,
                               const Vec3& delta, float32 radius,
                               ProportionalFalloff falloff,
                               bool connectedOnly = false) {
        if (!IsUsableMesh(m_Mesh) || selected.empty()) return false;
        Mesh working = m_Mesh;
        if (!Engine::ApplyMeshProportionalTranslation(
                working, selected, delta, radius, falloff, connectedOnly) ||
            !IsUsableMesh(working)) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

    bool RecalculateNormals() {
        if (!IsUsableMesh(m_Mesh)) return false;
        Mesh working = m_Mesh;
        if (!Engine::RecalculateMeshNormals(working) ||
            !IsUsableMesh(working)) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

    bool SubdivideFaces(const std::vector<uint32>& faces) {
        if (!IsUsableMesh(m_Mesh) || faces.empty()) return false;
        Mesh working = m_Mesh;
        if (!Engine::SubdivideMeshFaces(working, faces) ||
            !IsUsableMesh(working)) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

    bool ExtrudeFaces(const std::vector<uint32>& faces, const Vec3& offset) {
        if (!IsUsableMesh(m_Mesh) || faces.empty()) return false;
        Mesh working = m_Mesh;
        if (!Engine::ExtrudeMeshFaces(working, faces, offset) ||
            !IsUsableMesh(working)) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

    bool ExtrudeFacesAlongNormals(const std::vector<uint32>& faces,
                                  float32 distance) {
        if (!IsUsableMesh(m_Mesh) || faces.empty()) return false;
        Mesh working = m_Mesh;
        if (!Engine::ExtrudeMeshFacesAlongNormals(working, faces, distance) ||
            !IsUsableMesh(working)) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

    bool BevelFaces(const std::vector<uint32>& faces, float32 insetFraction,
                    float32 depth, uint32 segments = 1u) {
        if (!IsUsableMesh(m_Mesh) || faces.empty()) return false;
        Mesh working = m_Mesh;
        if (!Engine::BevelMeshFaces(working, faces, insetFraction, depth,
                                    segments) ||
            !IsUsableMesh(working)) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

    bool Symmetrize(int32 axis, bool keepPositive = true,
                    float32 epsilon = 1e-4f) {
        if (!IsUsableMesh(m_Mesh) || axis < 0 || axis > 2)
            return false;
        Mesh working = m_Mesh;
        if (!Engine::SymmetrizeMesh(working, axis, keepPositive, epsilon) ||
            !IsUsableMesh(working)) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

    bool SplitComponents(std::vector<Mesh>& outParts) const {
        if (!IsUsableMesh(m_Mesh)) return false;
        std::vector<Mesh> parts;
        if (!Engine::SplitMeshIntoComponents(m_Mesh, parts) || parts.empty())
            return false;
        outParts = std::move(parts);
        return true;
    }

    bool RemoveSmallComponents(uint32 minVertices) {
        if (!IsUsableMesh(m_Mesh)) return false;
        Mesh working = m_Mesh;
        if (!Engine::RemoveSmallMeshComponents(working, minVertices) ||
            !IsUsableMesh(working)) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

    bool KeepLargestComponent() {
        if (!IsUsableMesh(m_Mesh)) return false;
        Mesh working = m_Mesh;
        if (!Engine::KeepLargestMeshComponent(working) ||
            !IsUsableMesh(working)) {
            return false;
        }
        m_Mesh = std::move(working);
        return true;
    }

private:
    static bool IsUsableMesh(const Mesh& mesh) {
        if (!Engine::ValidateMeshIndices(mesh) ||
            mesh.GetVertices().empty()) {
            return false;
        }
        for (const Engine::Vertex3D& vertex : mesh.GetVertices()) {
            if (!Engine::IsFiniteVec3(vertex.position)) return false;
        }
        return true;
    }

    bool AdoptMesh(const Mesh& mesh) {
        if (!IsUsableMesh(mesh)) return false;
        m_Mesh = mesh;
        return true;
    }

    Mesh m_Mesh;
};

}  // namespace engine_agent

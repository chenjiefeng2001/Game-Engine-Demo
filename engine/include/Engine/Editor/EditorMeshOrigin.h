#pragma once

/**
 * @file EditorMeshOrigin.h
 * @brief Mesh origin/bounds helpers (9.497).
 */

#include "Engine/Editor/EditorMeshEdit.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace Engine {

    /// Computes the axis-aligned bounds center of all mesh vertices.
    /// Rejects invalid indices, empty vertices or non-finite positions;
    /// @p outCenter is untouched on failure.
    inline bool ComputeMeshBoundsCenter(const Mesh& mesh, Vec3& outCenter) {
        if (!ValidateMeshIndices(mesh) || mesh.GetVertices().empty())
            return false;
        const std::vector<Vertex3D>& vertices = mesh.GetVertices();
        Vec3 minP = vertices.front().position;
        Vec3 maxP = minP;
        for (const Vertex3D& vertex : vertices) {
            if (!IsFiniteVec3(vertex.position)) return false;
            minP.x = (std::min)(minP.x, vertex.position.x);
            minP.y = (std::min)(minP.y, vertex.position.y);
            minP.z = (std::min)(minP.z, vertex.position.z);
            maxP.x = (std::max)(maxP.x, vertex.position.x);
            maxP.y = (std::max)(maxP.y, vertex.position.y);
            maxP.z = (std::max)(maxP.z, vertex.position.z);
        }
        const Vec3 center((minP.x + maxP.x) * 0.5f,
                          (minP.y + maxP.y) * 0.5f,
                          (minP.z + maxP.z) * 0.5f);
        if (!IsFiniteVec3(center)) return false;
        outCenter = center;
        return true;
    }

    /// Shifts all mesh vertices by -@p localOrigin (moving the mesh's local
    /// origin to @p localOrigin) while preserving attributes/flags/materials/
    /// spans. Rejects invalid/empty mesh or non-finite origin/result;
    /// @p mesh is untouched on failure.
    inline bool ShiftMeshToLocalOrigin(Mesh& mesh, const Vec3& localOrigin) {
        if (!ValidateMeshIndices(mesh) || mesh.GetVertices().empty() ||
            !IsFiniteVec3(localOrigin))
            return false;
        std::vector<Vertex3D> vertices = mesh.GetVertices();
        for (Vertex3D& vertex : vertices) {
            vertex.position = Vec3(vertex.position.x - localOrigin.x,
                                   vertex.position.y - localOrigin.y,
                                   vertex.position.z - localOrigin.z);
            if (!IsFiniteVec3(vertex.position)) return false;
        }
        Mesh result = mesh;
        result.SetVertices(std::move(vertices));
        if (!ValidateMeshIndices(result)) return false;
        mesh = std::move(result);
        return true;
    }

    /// Bakes @p transform into every mesh vertex: positions by the full
    /// matrix, normals/tangents by the inverse-transpose linear part
    /// (delegated to TransformMeshVertices). Indices, flags, materials and
    /// spans are untouched. Rejects invalid/empty meshes and non-finite or
    /// singular transforms; @p mesh is untouched on failure.
    inline bool BakeTransformIntoMesh(Mesh& mesh, const Mat4& transform) {
        if (!ValidateMeshIndices(mesh) || mesh.GetVertices().empty())
            return false;
        std::vector<uint32> vertices;
        vertices.reserve(mesh.GetVertices().size());
        for (uint32 v = 0; v < static_cast<uint32>(mesh.GetVertices().size());
             ++v)
            vertices.push_back(v);
        return TransformMeshVertices(mesh, vertices, transform);
    }

    /// True when @p transform equals the identity matrix within @p epsilon.
    inline bool IsIdentityMat4(const Mat4& transform, float epsilon = 1e-6f) {
        if (!std::isfinite(epsilon) || epsilon < 0.0f) return false;
        for (float value : transform.data) {
            if (!std::isfinite(value)) return false;
        }
        for (int row = 0; row < 4; ++row) {
            for (int col = 0; col < 4; ++col) {
                const float expected = (row == col) ? 1.0f : 0.0f;
                if (std::fabs(transform.data[col * 4 + row] - expected) >
                    epsilon)
                    return false;
            }
        }
        return true;
    }

    /// Computes the local-space translation that compensates for shifting
    /// mesh vertices by -@p localOrigin: linear part of @p localMatrix times
    /// @p localOrigin (translation component ignored). Rejects non-finite
    /// inputs/result; @p outShift is untouched on failure.
    inline bool ComputeMeshOriginLocalShift(const Mat4& localMatrix,
                                            const Vec3& localOrigin,
                                            Vec3& outShift) {
        if (!IsFiniteVec3(localOrigin)) return false;
        for (float value : localMatrix.data) {
            if (!std::isfinite(value)) return false;
        }
        const float* m = localMatrix.data;
        const Vec3 shift(
            m[0] * localOrigin.x + m[4] * localOrigin.y +
                m[8] * localOrigin.z,
            m[1] * localOrigin.x + m[5] * localOrigin.y +
                m[9] * localOrigin.z,
            m[2] * localOrigin.x + m[6] * localOrigin.y +
                m[10] * localOrigin.z);
        if (!IsFiniteVec3(shift)) return false;
        outShift = shift;
        return true;
    }

} // namespace Engine

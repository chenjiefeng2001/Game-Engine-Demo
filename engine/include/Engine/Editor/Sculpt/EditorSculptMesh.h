#pragma once

/**
 * @file EditorSculptMesh.h
 * @brief Pure sculpt mesh document (9.434).
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Engine {
namespace Sculpt {

    struct SculptVertex {
        Vec3 position{0, 0, 0};
        Vec3 normal{0, 1, 0};
        float32 mask = 0.0f;
        bool locked = false;
    };

    struct EditorSculptMesh {
        std::vector<SculptVertex> vertices;
        std::vector<uint32> triangles; // 3 per triangle
        std::string name = "SculptMesh";

        bool IsValid() const {
            if (vertices.empty()) return false;
            if (triangles.size() % 3 != 0) return false;
            for (const SculptVertex& v : vertices) {
                if (!std::isfinite(v.position.x) || !std::isfinite(v.position.y) ||
                    !std::isfinite(v.position.z) || !std::isfinite(v.normal.x) ||
                    !std::isfinite(v.normal.y) || !std::isfinite(v.normal.z) ||
                    !std::isfinite(v.mask))
                    return false;
            }
            for (uint32 idx : triangles) {
                if (idx >= vertices.size()) return false;
            }
            return true;
        }

        size_t TriangleCount() const { return triangles.size() / 3; }
    };

    inline void ComputeSculptNormals(EditorSculptMesh& mesh) {
        for (SculptVertex& v : mesh.vertices) v.normal = Vec3(0, 0, 0);
        for (size_t i = 0; i + 2 < mesh.triangles.size(); i += 3) {
            const uint32 i0 = mesh.triangles[i];
            const uint32 i1 = mesh.triangles[i + 1];
            const uint32 i2 = mesh.triangles[i + 2];
            if (i0 >= mesh.vertices.size() || i1 >= mesh.vertices.size() ||
                i2 >= mesh.vertices.size())
                continue;
            const Vec3 e1 = mesh.vertices[i1].position - mesh.vertices[i0].position;
            const Vec3 e2 = mesh.vertices[i2].position - mesh.vertices[i0].position;
            const Vec3 n = Vec3::Cross(e1, e2);
            mesh.vertices[i0].normal += n;
            mesh.vertices[i1].normal += n;
            mesh.vertices[i2].normal += n;
        }
        for (SculptVertex& v : mesh.vertices) {
            const float32 len = Vec3::Length(v.normal);
            if (len > 1e-8f) v.normal = v.normal * (1.0f / len);
            else v.normal = Vec3(0, 1, 0);
        }
    }

    inline void RecomputeSculptBounds(const EditorSculptMesh& mesh, Vec3& minOut,
                                      Vec3& maxOut) {
        if (mesh.vertices.empty()) {
            minOut = maxOut = Vec3(0, 0, 0);
            return;
        }
        minOut = maxOut = mesh.vertices[0].position;
        for (const SculptVertex& v : mesh.vertices) {
            minOut.x = (std::min)(minOut.x, v.position.x);
            minOut.y = (std::min)(minOut.y, v.position.y);
            minOut.z = (std::min)(minOut.z, v.position.z);
            maxOut.x = (std::max)(maxOut.x, v.position.x);
            maxOut.y = (std::max)(maxOut.y, v.position.y);
            maxOut.z = (std::max)(maxOut.z, v.position.z);
        }
    }

} // namespace Sculpt
} // namespace Engine

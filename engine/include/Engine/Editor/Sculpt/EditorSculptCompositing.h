#pragma once

/**
 * @file EditorSculptCompositing.h
 * @brief Stroke compositing helpers (9.437).
 */

#include "Engine/Editor/Sculpt/EditorSculptMesh.h"
#include "Engine/Editor/Sculpt/EditorSculptStroke.h"
#include "Engine/Core/Renderer/Mesh.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Engine {
namespace Sculpt {

    inline bool ApplySculptStroke(EditorSculptMesh& mesh,
                                  const SculptStroke& stroke) {
        if (stroke.points.empty()) return false;
        for (const SculptStrokePoint& point : stroke.points) {
            ApplySculptBrush(mesh, point.brush);
        }
        ComputeSculptNormals(mesh);
        return mesh.IsValid();
    }

    inline bool SmoothSculptMesh(EditorSculptMesh& mesh, int iterations) {
        if (iterations <= 0) return false;
        for (int iter = 0; iter < iterations; ++iter) {
            std::vector<Vec3> newPositions = mesh.vertices.size() > 0
                                                 ? std::vector<Vec3>(mesh.vertices.size())
                                                 : std::vector<Vec3>();
            for (size_t i = 0; i < mesh.vertices.size(); ++i) newPositions[i] = mesh.vertices[i].position;
            // simple box smoothing toward average of all vertices in radius
            for (size_t i = 0; i < mesh.vertices.size(); ++i) {
                Vec3 sum = mesh.vertices[i].position;
                int count = 1;
                for (size_t j = 0; j < mesh.vertices.size(); ++j) {
                    if (i == j) continue;
                    if (Vec3::Length(mesh.vertices[j].position - mesh.vertices[i].position) < 0.5f) {
                        sum += mesh.vertices[j].position;
                        ++count;
                    }
                }
                newPositions[i] = sum * (1.0f / static_cast<float>(count));
            }
            for (size_t i = 0; i < mesh.vertices.size(); ++i) {
                if (!mesh.vertices[i].locked) mesh.vertices[i].position = newPositions[i];
            }
        }
        ComputeSculptNormals(mesh);
        return true;
    }

    /// Converts a sculpt mesh into an engine mesh: positions and normals are
    /// copied from the sculpt vertices, indices from the sculpt triangles and
    /// all other per-vertex attributes take their engine defaults. Rejects
    /// invalid sculpt meshes or sculpt meshes without triangles (an engine
    /// mesh requires non-empty vertices and indices); @p outMesh is left
    /// untouched on failure.
    inline bool ConvertSculptMeshToEngineMesh(const EditorSculptMesh& sculpt,
                                              Engine::Mesh& outMesh) {
        if (!sculpt.IsValid() || sculpt.triangles.empty()) return false;
        std::vector<Engine::Vertex3D> vertices;
        vertices.reserve(sculpt.vertices.size());
        for (const SculptVertex& vertex : sculpt.vertices) {
            Engine::Vertex3D converted;
            converted.position = vertex.position;
            converted.normal = vertex.normal;
            vertices.push_back(converted);
        }
        Engine::Mesh converted(vertices, sculpt.triangles);
        if (!converted.IsValid()) return false;
        outMesh.SetVertices(vertices);
        outMesh.SetIndices(sculpt.triangles);
        return outMesh.IsValid();
    }

} // namespace Sculpt
} // namespace Engine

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
#include <map>
#include <vector>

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

    /// Loop-subdivides a sculpt mesh in place (multires-style resolution
    /// increase): each triangle becomes four, shared edge midpoints are
    /// created once in deterministic edge-key order, original vertices use
    /// the standard Loop boundary/interior weights and normals are recomputed.
    /// Midpoint mask is the clamped average of its endpoints and midpoint
    /// locked is the OR of endpoints (protected regions stay protected).
    /// Accepts iterations 1..3 with a 250k vertex / 500k triangle guard.
    /// Rejects invalid meshes, empty triangle lists, non-manifold/degenerate
    /// topology or non-finite results; mesh is untouched on failure.
    inline bool SubdivideSculptMesh(EditorSculptMesh& mesh, int iterations = 1) {
        constexpr int kMaxIterations = 3;
        constexpr size_t kMaxVertices = 250000u;
        constexpr size_t kMaxTriangles = 500000u;
        if (!mesh.IsValid() || mesh.triangles.empty()) return false;
        if (iterations <= 0 || iterations > kMaxIterations) return false;

        EditorSculptMesh result = mesh;
        for (int iter = 0; iter < iterations; ++iter) {
            const size_t vertexCount = result.vertices.size();
            const size_t faceCount = result.triangles.size() / 3u;
            if (faceCount == 0u) return false;
            if (vertexCount + faceCount * 3u > kMaxVertices ||
                faceCount > kMaxTriangles / 4u)
                return false;

            struct EdgeInfo {
                uint32 a = 0;
                uint32 b = 0;
                std::vector<uint32> opposite;
                uint32 midpoint = 0;
            };
            std::map<uint64, EdgeInfo> edges;
            for (size_t face = 0; face < faceCount; ++face) {
                for (uint32 e = 0; e < 3u; ++e) {
                    const uint32 a = result.triangles[face * 3u + e];
                    const uint32 b = result.triangles[face * 3u + (e + 1u) % 3u];
                    const uint32 c = result.triangles[face * 3u + (e + 2u) % 3u];
                    if (a == b || b == c || a == c) return false;
                    const uint64 key =
                        (static_cast<uint64>((std::min)(a, b)) << 32) |
                        static_cast<uint64>((std::max)(a, b));
                    auto it = edges.find(key);
                    if (it == edges.end()) {
                        EdgeInfo info;
                        info.a = (std::min)(a, b);
                        info.b = (std::max)(a, b);
                        info.opposite.push_back(c);
                        edges.emplace(key, std::move(info));
                    } else {
                        if (it->second.opposite.size() >= 2u) return false;
                        it->second.opposite.push_back(c);
                    }
                }
            }

            std::vector<std::vector<uint32>> neighbors(vertexCount);
            std::vector<std::vector<uint32>> boundaryNeighbors(vertexCount);
            for (const auto& entry : edges) {
                const EdgeInfo& edge = entry.second;
                neighbors[edge.a].push_back(edge.b);
                neighbors[edge.b].push_back(edge.a);
                if (edge.opposite.size() == 1u) {
                    boundaryNeighbors[edge.a].push_back(edge.b);
                    boundaryNeighbors[edge.b].push_back(edge.a);
                }
            }

            std::vector<SculptVertex> newVertices = result.vertices;
            for (size_t i = 0; i < vertexCount; ++i) {
                const Vec3& p = result.vertices[i].position;
                Vec3 updated = p;
                if (boundaryNeighbors[i].size() >= 2u) {
                    const Vec3& n0 =
                        result.vertices[boundaryNeighbors[i][0]].position;
                    const Vec3& n1 =
                        result.vertices[boundaryNeighbors[i][1]].position;
                    updated = Vec3(0.75f * p.x + 0.125f * (n0.x + n1.x),
                                   0.75f * p.y + 0.125f * (n0.y + n1.y),
                                   0.75f * p.z + 0.125f * (n0.z + n1.z));
                } else if (boundaryNeighbors[i].size() == 1u) {
                    const Vec3& n0 =
                        result.vertices[boundaryNeighbors[i][0]].position;
                    updated = Vec3(0.75f * p.x + 0.25f * n0.x,
                                   0.75f * p.y + 0.25f * n0.y,
                                   0.75f * p.z + 0.25f * n0.z);
                } else if (!neighbors[i].empty()) {
                    const float32 n = static_cast<float32>(neighbors[i].size());
                    float32 beta = 3.0f / 16.0f;
                    if (neighbors[i].size() != 3u) {
                        const float32 inner =
                            0.375f + 0.25f *
                                std::cos(6.28318530717958647692f / n);
                        beta = (0.625f - inner * inner) / n;
                    }
                    Vec3 sum(0.0f, 0.0f, 0.0f);
                    for (uint32 nb : neighbors[i]) {
                        const Vec3& q = result.vertices[nb].position;
                        sum.x += q.x;
                        sum.y += q.y;
                        sum.z += q.z;
                    }
                    updated = Vec3(
                        (1.0f - n * beta) * p.x + beta * sum.x,
                        (1.0f - n * beta) * p.y + beta * sum.y,
                        (1.0f - n * beta) * p.z + beta * sum.z);
                }
                if (!std::isfinite(updated.x) || !std::isfinite(updated.y) ||
                    !std::isfinite(updated.z))
                    return false;
                newVertices[i].position = updated;
            }

            for (auto& entry : edges) {
                EdgeInfo& edge = entry.second;
                const SculptVertex& va = result.vertices[edge.a];
                const SculptVertex& vb = result.vertices[edge.b];
                Vec3 pos;
                if (edge.opposite.size() == 2u) {
                    const Vec3& c = result.vertices[edge.opposite[0]].position;
                    const Vec3& d = result.vertices[edge.opposite[1]].position;
                    pos = Vec3(0.375f * (va.position.x + vb.position.x) +
                                   0.125f * (c.x + d.x),
                               0.375f * (va.position.y + vb.position.y) +
                                   0.125f * (c.y + d.y),
                               0.375f * (va.position.z + vb.position.z) +
                                   0.125f * (c.z + d.z));
                } else {
                    pos = Vec3(0.5f * (va.position.x + vb.position.x),
                               0.5f * (va.position.y + vb.position.y),
                               0.5f * (va.position.z + vb.position.z));
                }
                if (!std::isfinite(pos.x) || !std::isfinite(pos.y) ||
                    !std::isfinite(pos.z))
                    return false;
                SculptVertex created;
                created.position = pos;
                created.normal = Vec3(0.0f, 1.0f, 0.0f);
                created.mask =
                    std::clamp(0.5f * (va.mask + vb.mask), 0.0f, 1.0f);
                created.locked = va.locked || vb.locked;
                edge.midpoint = static_cast<uint32>(newVertices.size());
                newVertices.push_back(created);
            }

            std::vector<uint32> newTriangles;
            newTriangles.reserve(result.triangles.size() * 4u);
            for (size_t face = 0; face < faceCount; ++face) {
                const uint32 a = result.triangles[face * 3u];
                const uint32 b = result.triangles[face * 3u + 1u];
                const uint32 c = result.triangles[face * 3u + 2u];
                auto edgeKey = [](uint32 x, uint32 y) {
                    return (static_cast<uint64>((std::min)(x, y)) << 32) |
                           static_cast<uint64>((std::max)(x, y));
                };
                const auto ab = edges.find(edgeKey(a, b));
                const auto bc = edges.find(edgeKey(b, c));
                const auto ca = edges.find(edgeKey(c, a));
                if (ab == edges.end() || bc == edges.end() || ca == edges.end())
                    return false;
                const uint32 mab = ab->second.midpoint;
                const uint32 mbc = bc->second.midpoint;
                const uint32 mca = ca->second.midpoint;
                const uint32 faces[4][3] = {{a, mab, mca},
                                            {b, mbc, mab},
                                            {c, mca, mbc},
                                            {mab, mbc, mca}};
                for (const auto& tri : faces) {
                    newTriangles.push_back(tri[0]);
                    newTriangles.push_back(tri[1]);
                    newTriangles.push_back(tri[2]);
                }
            }

            EditorSculptMesh next;
            next.name = result.name;
            next.vertices = std::move(newVertices);
            next.triangles = std::move(newTriangles);
            ComputeSculptNormals(next);
            if (!next.IsValid()) return false;
            result = std::move(next);
        }
        mesh = std::move(result);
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

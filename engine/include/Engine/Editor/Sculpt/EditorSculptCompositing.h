#pragma once

/**
 * @file EditorSculptCompositing.h
 * @brief Stroke compositing helpers (9.437).
 */

#include "Engine/Editor/Sculpt/EditorSculptMesh.h"
#include "Engine/Editor/Sculpt/EditorSculptStroke.h"
#include "Engine/Core/Renderer/Mesh.h"

#include <algorithm>
#include <array>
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

    /// Vertex-clustering decimation for sculpt meshes: vertices sharing a
    /// cell of size @p cellSize collapse onto the lowest-index representative
    /// in that cell; the representative keeps its position, averages the
    /// merged masks (clamped 0..1) and ORs locked flags. Degenerate triangles
    /// are dropped, unreferenced vertices are compacted, remaining triangles
    /// are rewound to the compacted ids in deterministic order and normals are
    /// recomputed. Rejects invalid meshes, non-positive/non-finite cell size,
    /// no actual merge or a result with no faces; mesh is untouched on failure.
    inline bool DecimateSculptMesh(EditorSculptMesh& mesh, float32 cellSize) {
        if (!mesh.IsValid() || mesh.triangles.empty() ||
            !std::isfinite(cellSize) || cellSize <= 0.0f)
            return false;
        const size_t vertexCount = mesh.vertices.size();
        std::map<std::array<int64, 3>, uint32> cells;
        std::vector<uint32> rep(vertexCount, 0u);
        std::vector<float32> maskSum(vertexCount, 0.0f);
        std::vector<uint32> maskCount(vertexCount, 0u);
        std::vector<bool> lockedOr(vertexCount, false);
        bool merged = false;
        for (size_t i = 0; i < vertexCount; ++i) {
            const Vec3& p = mesh.vertices[i].position;
            const float32 qx = p.x / cellSize;
            const float32 qy = p.y / cellSize;
            const float32 qz = p.z / cellSize;
            if (!std::isfinite(qx) || !std::isfinite(qy) ||
                !std::isfinite(qz) || std::fabs(qx) > 1e12f ||
                std::fabs(qy) > 1e12f || std::fabs(qz) > 1e12f)
                return false;
            const std::array<int64, 3> key = {
                static_cast<int64>(std::floor(qx)),
                static_cast<int64>(std::floor(qy)),
                static_cast<int64>(std::floor(qz))};
            auto it = cells.find(key);
            uint32 representative = 0u;
            if (it == cells.end()) {
                representative = static_cast<uint32>(i);
                cells.emplace(key, representative);
                maskSum[representative] = mesh.vertices[i].mask;
                maskCount[representative] = 1u;
                lockedOr[representative] = mesh.vertices[i].locked;
            } else {
                representative = it->second;
                merged = true;
                maskSum[representative] += mesh.vertices[i].mask;
                maskCount[representative] += 1u;
                lockedOr[representative] =
                    lockedOr[representative] || mesh.vertices[i].locked;
            }
            rep[i] = representative;
        }
        if (!merged) return false;

        std::vector<uint32> compactRep(vertexCount, 0xFFFFFFFFu);
        std::vector<SculptVertex> vertices;
        vertices.reserve(vertexCount);
        std::vector<uint32> remappedTriangles;
        remappedTriangles.reserve(mesh.triangles.size());
        for (size_t i = 0; i < vertexCount; ++i) {
            if (rep[i] != static_cast<uint32>(i)) continue;
            if (maskSum[i] <= 0.0f || maskCount[i] == 0u) {
                // Representative with count zero cannot happen, but keep the
                // averaging explicit and finite.
                maskSum[i] = mesh.vertices[i].mask;
                maskCount[i] = 1u;
            }
            SculptVertex v = mesh.vertices[i];
            v.mask = std::clamp(maskSum[i] / static_cast<float32>(maskCount[i]),
                                0.0f, 1.0f);
            if (!std::isfinite(v.mask)) return false;
            v.locked = lockedOr[i];
            compactRep[i] = static_cast<uint32>(vertices.size());
            vertices.push_back(v);
        }
        // Drop degenerate triangles and compact away vertices only used by
        // dropped triangles.
        std::vector<uint32> mapped;
        mapped.reserve(mesh.triangles.size());
        for (size_t t = 0; t + 2 < mesh.triangles.size(); t += 3) {
            const uint32 a = rep[mesh.triangles[t]];
            const uint32 b = rep[mesh.triangles[t + 1]];
            const uint32 c = rep[mesh.triangles[t + 2]];
            if (a == b || b == c || a == c) continue;
            mapped.push_back(a);
            mapped.push_back(b);
            mapped.push_back(c);
        }
        if (mapped.empty()) return false;
        std::vector<bool> used(vertices.size(), false);
        for (uint32 oldRep : mapped)
            used[compactRep[oldRep]] = true;
        std::vector<uint32> finalIndex(vertices.size(), 0xFFFFFFFFu);
        std::vector<SculptVertex> compactVertices;
        for (size_t i = 0; i < vertices.size(); ++i) {
            if (!used[i]) continue;
            finalIndex[i] = static_cast<uint32>(compactVertices.size());
            compactVertices.push_back(vertices[i]);
        }
        std::vector<uint32> finalTriangles;
        finalTriangles.reserve(mapped.size());
        for (size_t t = 0; t + 2 < mapped.size(); t += 3) {
            const uint32 a = finalIndex[compactRep[mapped[t]]];
            const uint32 b = finalIndex[compactRep[mapped[t + 1]]];
            const uint32 c = finalIndex[compactRep[mapped[t + 2]]];
            if (a == b || b == c || a == c) continue;
            finalTriangles.push_back(a);
            finalTriangles.push_back(b);
            finalTriangles.push_back(c);
        }
        if (finalTriangles.empty()) return false;
        EditorSculptMesh result;
        result.name = mesh.name;
        result.vertices = std::move(compactVertices);
        result.triangles = std::move(finalTriangles);
        ComputeSculptNormals(result);
        if (!result.IsValid()) return false;
        mesh = std::move(result);
        return true;
    }

    /// Symmetrizes a sculpt mesh across the plane perpendicular to @p axis
    /// (0=X,1=Y,2=Z). Faces fully on the kept side (positive when
    /// @p keepPositive) survive, vertices within @p epsilon of the plane snap
    /// onto it and are shared by original and mirrored faces, and an off-plane
    /// mirrored vertex copy (preserving mask/locked and negating the axis
    /// normal) is appended for the reversed-winding mirrored faces. Normals are
    /// recomputed. Invalid input, no kept face or invalid output leaves the
    /// mesh untouched.
    inline bool SymmetrizeSculptMesh(EditorSculptMesh& mesh, int axis,
                                     bool keepPositive = true,
                                     float32 epsilon = 1e-4f) {
        if (!mesh.IsValid() || mesh.triangles.empty() || axis < 0 || axis > 2 ||
            !std::isfinite(epsilon) || epsilon <= 0.0f)
            return false;
        const auto getCoord = [axis](const Vec3& p) {
            return axis == 0 ? p.x : (axis == 1 ? p.y : p.z);
        };
        const auto setCoord = [axis](Vec3& p, float32 value) {
            if (axis == 0) p.x = value;
            else if (axis == 1) p.y = value;
            else p.z = value;
        };
        std::vector<SculptVertex> vertices = mesh.vertices;
        for (SculptVertex& vertex : vertices) {
            if (std::fabs(getCoord(vertex.position)) <= epsilon)
                setCoord(vertex.position, 0.0f);
        }
        const float32 sign = keepPositive ? 1.0f : -1.0f;
        const size_t sourceVertexCount = vertices.size();
        std::vector<uint32> keptTriangles;
        std::vector<uint8> used(sourceVertexCount, 0u);
        for (size_t i = 0; i + 2 < mesh.triangles.size(); i += 3) {
            const uint32 a = mesh.triangles[i];
            const uint32 b = mesh.triangles[i + 1];
            const uint32 c = mesh.triangles[i + 2];
            if (a >= sourceVertexCount || b >= sourceVertexCount ||
                c >= sourceVertexCount)
                return false;
            bool keep = true;
            for (uint32 corner : {a, b, c}) {
                if (getCoord(vertices[corner].position) * sign < -epsilon) {
                    keep = false;
                    break;
                }
            }
            if (!keep) continue;
            keptTriangles.push_back(a);
            keptTriangles.push_back(b);
            keptTriangles.push_back(c);
            used[a] = used[b] = used[c] = 1u;
        }
        if (keptTriangles.empty()) return false;
        EditorSculptMesh result;
        result.name = mesh.name;
        std::vector<int32> mapped(sourceVertexCount, -1);
        std::vector<int32> mirrored(sourceVertexCount, -1);
        for (size_t i = 0; i < sourceVertexCount; ++i) {
            if (used[i] == 0u) continue;
            mapped[i] = static_cast<int32>(result.vertices.size());
            result.vertices.push_back(vertices[i]);
        }
        for (size_t i = 0; i < sourceVertexCount; ++i) {
            if (used[i] == 0u) continue;
            SculptVertex vertex = vertices[i];
            const float32 coord = getCoord(vertex.position);
            if (std::fabs(coord) <= epsilon) {
                mirrored[i] = mapped[i];
                continue;
            }
            setCoord(vertex.position, -coord);
            setCoord(vertex.normal, -getCoord(vertex.normal));
            mirrored[i] = static_cast<int32>(result.vertices.size());
            result.vertices.push_back(vertex);
        }
        for (size_t i = 0; i + 2 < keptTriangles.size(); i += 3) {
            const uint32 a = keptTriangles[i];
            const uint32 b = keptTriangles[i + 1];
            const uint32 c = keptTriangles[i + 2];
            result.triangles.push_back(static_cast<uint32>(mapped[a]));
            result.triangles.push_back(static_cast<uint32>(mapped[b]));
            result.triangles.push_back(static_cast<uint32>(mapped[c]));
            result.triangles.push_back(static_cast<uint32>(mirrored[a]));
            result.triangles.push_back(static_cast<uint32>(mirrored[c]));
            result.triangles.push_back(static_cast<uint32>(mirrored[b]));
        }
        ComputeSculptNormals(result);
        if (!result.IsValid()) return false;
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

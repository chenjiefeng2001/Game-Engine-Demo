#pragma once

/**
 * @file EditorMeshEdit.h
 * @brief Pure native mesh-edit topology/vertex operations (9.336).
 *
 * Operates on the session runtime Mesh data (matching the managed bridge
 * mesh-edit semantics): move selected vertices, delete faces/vertices,
 * extrude selected faces and split selected edges. Every mutating helper
 * validates all inputs first and leaves the mesh untouched on rejection.
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Editor/EditorDefs.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Engine {

    struct MeshGeometryData {
        std::vector<Vertex3D> vertices;
        std::vector<uint32> indices;
        std::vector<MeshSpan> spans;
        std::vector<uint8_t> vertexFlags;
    };

    inline MeshGeometryData CaptureMeshGeometry(const Mesh& mesh) {
        MeshGeometryData data;
        data.vertices = mesh.GetVertices();
        data.indices = mesh.GetIndices();
        data.spans = mesh.GetSpans();
        data.vertexFlags = mesh.GetVertexFlags();
        return data;
    }

    inline void RestoreMeshGeometry(Mesh& mesh, const MeshGeometryData& data) {
        mesh.SetVertices(data.vertices);
        mesh.SetIndices(data.indices);
        mesh.SetSpans(data.spans);
        mesh.SetVertexFlags(data.vertexFlags);
    }

    inline bool IsFiniteVec3(const Vec3& v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }

    inline bool ValidateMeshIndices(const Mesh& mesh) {
        const auto& vertices = mesh.GetVertices();
        const auto& indices = mesh.GetIndices();
        if (indices.size() % 3 != 0) return false;
        for (uint32 index : indices) {
            if (index >= vertices.size()) return false;
        }
        return true;
    }

    inline uint32 MeshTriangleVertex(const std::vector<uint32>& indices,
                                     size_t face, size_t corner) {
        if (face * 3 + corner >= indices.size()) return 0xFFFFFFFFu;
        return indices[face * 3 + corner];
    }

    /// Vertex indices affected by one picked sub-element hit.
    inline std::vector<uint32> MeshVertexIndicesForElement(
        const Mesh& mesh, SelectionMode mode, uint32 index, uint32 triangle) {
        std::vector<uint32> result;
        const auto& indices = mesh.GetIndices();
        const auto& vertices = mesh.GetVertices();
        if (mode == SelectionMode::Vertex) {
            if (index < vertices.size()) result.push_back(index);
            return result;
        }
        if (mode == SelectionMode::Edge) {
            const size_t face = index / 3;
            const size_t edge = index % 3;
            if (face >= indices.size() / 3) return result;
            const uint32 a = MeshTriangleVertex(indices, face, edge);
            const uint32 b = MeshTriangleVertex(indices, face, (edge + 1) % 3);
            if (a < vertices.size()) result.push_back(a);
            if (b < vertices.size() && b != a) result.push_back(b);
            return result;
        }
        if (mode == SelectionMode::Face) {
            const size_t face = triangle;
            if (face >= indices.size() / 3) return result;
            for (size_t c = 0; c < 3; ++c) {
                const uint32 v = MeshTriangleVertex(indices, face, c);
                if (v < vertices.size() &&
                    std::find(result.begin(), result.end(), v) == result.end())
                    result.push_back(v);
            }
        }
        return result;
    }

    /// Face indices removed/deleted by one picked sub-element hit.
    inline std::vector<uint32> MeshFaceIndicesForElement(
        const Mesh& mesh, SelectionMode mode, uint32 index, uint32 triangle) {
        std::vector<uint32> result;
        const auto& indices = mesh.GetIndices();
        const size_t faceCount = indices.size() / 3;
        if (mode == SelectionMode::Face) {
            if (triangle < faceCount) result.push_back(triangle);
            return result;
        }
        if (mode == SelectionMode::Edge) {
            const size_t face = index / 3;
            const size_t edge = index % 3;
            if (face >= faceCount) return result;
            const uint32 a = MeshTriangleVertex(indices, face, edge);
            const uint32 b = MeshTriangleVertex(indices, face, (edge + 1) % 3);
            for (size_t f = 0; f < faceCount; ++f) {
                const uint32 c0 = indices[f * 3];
                const uint32 c1 = indices[f * 3 + 1];
                const uint32 c2 = indices[f * 3 + 2];
                const bool hasA = c0 == a || c1 == a || c2 == a;
                const bool hasB = c0 == b || c1 == b || c2 == b;
                if (hasA && hasB) result.push_back(static_cast<uint32>(f));
            }
        }
        return result;
    }

    /// Endpoints of the single edge represented by an edge-mode hit.
    inline bool MeshEdgeEndpointsForElement(const Mesh& mesh, uint32 index,
                                            uint32& outA, uint32& outB) {
        const auto& indices = mesh.GetIndices();
        const auto& vertices = mesh.GetVertices();
        const size_t face = index / 3;
        const size_t edge = index % 3;
        if (face >= indices.size() / 3) return false;
        const uint32 a = MeshTriangleVertex(indices, face, edge);
        const uint32 b = MeshTriangleVertex(indices, face, (edge + 1) % 3);
        if (a >= vertices.size() || b >= vertices.size() || a == b)
            return false;
        outA = a;
        outB = b;
        return true;
    }

    inline bool MoveMeshVertices(Mesh& mesh, const std::vector<uint32>& indices,
                                 const Vec3& delta) {
        if (indices.empty() || !IsFiniteVec3(delta)) return false;
        const auto& vertices = mesh.GetVertices();
        std::vector<uint32> unique;
        unique.reserve(indices.size());
        for (uint32 index : indices) {
            if (index >= vertices.size()) return false;
            if (std::find(unique.begin(), unique.end(), index) == unique.end())
                unique.push_back(index);
        }
        std::vector<Vertex3D> updated = vertices;
        for (uint32 index : unique) {
            updated[index].position.x += delta.x;
            updated[index].position.y += delta.y;
            updated[index].position.z += delta.z;
        }
        mesh.SetVertices(std::move(updated));
        return true;
    }

    inline bool DeleteMeshFaces(Mesh& mesh, const std::vector<uint32>& faces) {
        if (faces.empty() || !ValidateMeshIndices(mesh)) return false;
        const auto& oldIndices = mesh.GetIndices();
        const size_t faceCount = oldIndices.size() / 3;
        std::unordered_set<uint32> dead;
        for (uint32 face : faces) {
            if (face >= faceCount) return false;
            dead.insert(face);
        }
        std::vector<uint32> kept;
        kept.reserve(oldIndices.size());
        for (size_t f = 0; f < faceCount; ++f) {
            if (dead.count(static_cast<uint32>(f)) != 0) continue;
            kept.push_back(oldIndices[f * 3]);
            kept.push_back(oldIndices[f * 3 + 1]);
            kept.push_back(oldIndices[f * 3 + 2]);
        }
        mesh.SetIndices(std::move(kept));
        mesh.SetSpans({});
        return true;
    }

    inline bool DeleteMeshVertices(Mesh& mesh,
                                   const std::vector<uint32>& vertices) {
        if (vertices.empty() || !ValidateMeshIndices(mesh)) return false;
        const auto& oldVertices = mesh.GetVertices();
        const auto& oldIndices = mesh.GetIndices();
        std::unordered_set<uint32> dead;
        for (uint32 vertex : vertices) {
            if (vertex >= oldVertices.size()) return false;
            dead.insert(vertex);
        }
        std::vector<int64_t> remap(oldVertices.size(), -1);
        std::vector<Vertex3D> keptVertices;
        keptVertices.reserve(oldVertices.size() - dead.size());
        for (size_t i = 0; i < oldVertices.size(); ++i) {
            if (dead.count(static_cast<uint32>(i)) != 0) continue;
            remap[i] = static_cast<int64_t>(keptVertices.size());
            keptVertices.push_back(oldVertices[i]);
        }
        std::vector<uint32> keptIndices;
        for (size_t f = 0; f + 2 < oldIndices.size(); f += 3) {
            const int64_t a = remap[oldIndices[f]];
            const int64_t b = remap[oldIndices[f + 1]];
            const int64_t c = remap[oldIndices[f + 2]];
            if (a < 0 || b < 0 || c < 0) continue;
            keptIndices.push_back(static_cast<uint32>(a));
            keptIndices.push_back(static_cast<uint32>(b));
            keptIndices.push_back(static_cast<uint32>(c));
        }
        mesh.SetVertices(std::move(keptVertices));
        mesh.SetIndices(std::move(keptIndices));
        mesh.SetSpans({});
        mesh.SetVertexFlags({});
        return true;
    }

    inline bool ExtrudeMeshFaces(Mesh& mesh, const std::vector<uint32>& faces,
                                 const Vec3& offset) {
        if (faces.empty() || !IsFiniteVec3(offset) ||
            !ValidateMeshIndices(mesh))
            return false;
        const auto& oldIndices = mesh.GetIndices();
        const size_t faceCount = oldIndices.size() / 3;
        std::vector<uint32> uniqueFaces;
        for (uint32 face : faces) {
            if (face >= faceCount) return false;
            if (std::find(uniqueFaces.begin(), uniqueFaces.end(), face) ==
                uniqueFaces.end())
                uniqueFaces.push_back(face);
        }
        std::sort(uniqueFaces.begin(), uniqueFaces.end());
        std::vector<Vertex3D> vertices = mesh.GetVertices();
        std::vector<uint32> indices = oldIndices;
        for (uint32 face : uniqueFaces) {
            const uint32 a = oldIndices[face * 3];
            const uint32 b = oldIndices[face * 3 + 1];
            const uint32 c = oldIndices[face * 3 + 2];
            const uint32 na = static_cast<uint32>(vertices.size());
            for (uint32 src : {a, b, c}) {
                Vertex3D nv = vertices[src];
                nv.position.x += offset.x;
                nv.position.y += offset.y;
                nv.position.z += offset.z;
                vertices.push_back(nv);
            }
            const auto addSide = [&](uint32 x, uint32 y, uint32 nx,
                                     uint32 ny) {
                indices.push_back(x);
                indices.push_back(y);
                indices.push_back(ny);
                indices.push_back(x);
                indices.push_back(ny);
                indices.push_back(nx);
            };
            indices.push_back(na);
            indices.push_back(na + 1);
            indices.push_back(na + 2);
            addSide(a, b, na, na + 1);
            addSide(b, c, na + 1, na + 2);
            addSide(c, a, na + 2, na);
        }
        mesh.SetVertices(std::move(vertices));
        mesh.SetIndices(std::move(indices));
        mesh.SetSpans({});
        return true;
    }

    inline bool SplitMeshEdges(
        Mesh& mesh, const std::vector<std::pair<uint32, uint32>>& edges) {
        if (edges.empty() || !ValidateMeshIndices(mesh)) return false;
        const auto& oldVertices = mesh.GetVertices();
        const auto& oldIndices = mesh.GetIndices();
        const uint64_t vertCount = oldVertices.size();
        std::unordered_set<uint64_t> wanted;
        const auto edgeKey = [](uint32 x, uint32 y) -> uint64_t {
            return (static_cast<uint64_t>((std::min)(x, y)) << 32) |
                   (std::max)(x, y);
        };
        for (const auto& edge : edges) {
            const uint32 a = edge.first;
            const uint32 b = edge.second;
            if (a == b || a >= vertCount || b >= vertCount) return false;
            wanted.insert(edgeKey(a, b));
        }
        struct SplitPlan {
            uint32 a;
            uint32 b;
        };
        std::vector<SplitPlan> plan;
        std::unordered_map<uint64_t, uint32> midpointOf;
        std::vector<uint32> newIndices;
        newIndices.reserve(oldIndices.size() + plan.size() * 9);
        const size_t faceCount = oldIndices.size() / 3;
        for (size_t f = 0; f < faceCount; ++f) {
            const uint32 c[3] = {oldIndices[f * 3], oldIndices[f * 3 + 1],
                                 oldIndices[f * 3 + 2]};
            int32_t mids[3] = {-1, -1, -1};
            int splits = 0;
            for (int e = 0; e < 3; ++e) {
                const uint32 a = c[e];
                const uint32 b = c[(e + 1) % 3];
                const uint64_t key = edgeKey(a, b);
                if (wanted.count(key) == 0) continue;
                const auto it = midpointOf.find(key);
                if (it != midpointOf.end()) {
                    mids[e] = static_cast<int32_t>(it->second);
                } else {
                    const uint32 newIndex =
                        static_cast<uint32>(vertCount + plan.size());
                    midpointOf[key] = newIndex;
                    plan.push_back({a, b});
                    mids[e] = static_cast<int32_t>(newIndex);
                }
                ++splits;
            }
            const auto tri = [&](uint32 x, uint32 y, uint32 z) {
                newIndices.push_back(x);
                newIndices.push_back(y);
                newIndices.push_back(z);
            };
            if (splits == 0) {
                tri(c[0], c[1], c[2]);
            } else if (splits == 3) {
                tri(c[0], static_cast<uint32>(mids[0]),
                    static_cast<uint32>(mids[2]));
                tri(static_cast<uint32>(mids[0]), c[1],
                    static_cast<uint32>(mids[1]));
                tri(static_cast<uint32>(mids[1]), c[2],
                    static_cast<uint32>(mids[2]));
                tri(static_cast<uint32>(mids[0]),
                    static_cast<uint32>(mids[1]),
                    static_cast<uint32>(mids[2]));
            } else if (splits == 1) {
                const int k = mids[0] >= 0 ? 0 : (mids[1] >= 0 ? 1 : 2);
                const uint32 a = c[k];
                const uint32 b = c[(k + 1) % 3];
                const uint32 cc = c[(k + 2) % 3];
                tri(a, static_cast<uint32>(mids[k]), cc);
                tri(static_cast<uint32>(mids[k]), b, cc);
            } else {
                const int u = mids[0] < 0 ? 0 : (mids[1] < 0 ? 1 : 2);
                const uint32 cc = c[u];
                const uint32 aa = c[(u + 1) % 3];
                const uint32 bb = c[(u + 2) % 3];
                const uint32 m0 = static_cast<uint32>(mids[(u + 1) % 3]);
                const uint32 m1 = static_cast<uint32>(mids[(u + 2) % 3]);
                tri(cc, aa, m0);
                tri(m0, bb, m1);
                tri(m0, m1, cc);
            }
        }
        if (plan.empty()) return false;
        std::vector<Vertex3D> vertices = oldVertices;
        for (const SplitPlan& p : plan) {
            Vertex3D nv = oldVertices[p.a];
            const Vertex3D& va = oldVertices[p.a];
            const Vertex3D& vb = oldVertices[p.b];
            nv.position.x = (va.position.x + vb.position.x) * 0.5f;
            nv.position.y = (va.position.y + vb.position.y) * 0.5f;
            nv.position.z = (va.position.z + vb.position.z) * 0.5f;
            float nx = va.normal.x + vb.normal.x;
            float ny = va.normal.y + vb.normal.y;
            float nz = va.normal.z + vb.normal.z;
            const float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (nl > 1e-9f) {
                nv.normal.x = nx / nl;
                nv.normal.y = ny / nl;
                nv.normal.z = nz / nl;
            }
            nv.texCoord.x = (va.texCoord.x + vb.texCoord.x) * 0.5f;
            nv.texCoord.y = (va.texCoord.y + vb.texCoord.y) * 0.5f;
            vertices.push_back(nv);
        }
        mesh.SetVertices(std::move(vertices));
        mesh.SetIndices(std::move(newIndices));
        mesh.SetSpans({});
        return true;
    }

} // namespace Engine

#pragma once

/**
 * @file EditorMeshSelectionTools.h
 * @brief Mainstream mesh edit selection predicates (9.448).
 *
 * Pure topology helpers for boundary, non-manifold, loose geometry and
 * face filters by normal/area. All functions validate input and return
 * deterministic sorted element ids without mutating the mesh.
 */

#include "Engine/Editor/EditorMeshEdit.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Engine {

    struct MeshSelectionElements {
        std::vector<uint32> vertices;
        std::vector<uint32> edges;
        std::vector<uint32> faces;

        const std::vector<uint32>& ForMode(SelectionMode mode) const {
            if (mode == SelectionMode::Vertex) return vertices;
            if (mode == SelectionMode::Edge) return edges;
            if (mode == SelectionMode::Face) return faces;
            static const std::vector<uint32> empty;
            return empty;
        }
    };

    namespace MeshSelectionDetail {
        inline uint64 EdgeKey(uint32 a, uint32 b) {
            return (static_cast<uint64>((std::min)(a, b)) << 32) |
                   static_cast<uint64>((std::max)(a, b));
        }

        inline void SortUnique(std::vector<uint32>& values) {
            std::sort(values.begin(), values.end());
            values.erase(std::unique(values.begin(), values.end()),
                         values.end());
        }

        struct EdgeUse {
            uint32 count = 0;
            uint32 firstEdgeId = 0;
            uint32 firstFace = 0;
        };
    } // namespace MeshSelectionDetail

    /// Selects boundary elements: edges used by exactly one triangle, their
    /// endpoint vertices and adjacent faces. Returns false on invalid mesh or
    /// when the mesh has no boundary.
    inline bool FindMeshBoundarySelection(const Mesh& mesh,
                                           MeshSelectionElements& out) {
        if (!ValidateMeshIndices(mesh)) return false;
        const std::vector<uint32>& indices = mesh.GetIndices();
        if (indices.empty()) return false;
        std::map<uint64, MeshSelectionDetail::EdgeUse> edges;
        const size_t faceCount = indices.size() / 3u;
        for (size_t face = 0; face < faceCount; ++face) {
            for (uint32 e = 0; e < 3u; ++e) {
                const uint32 a = indices[face * 3 + e];
                const uint32 b = indices[face * 3 + (e + 1) % 3];
                if (a == b) return false;
                const uint64 key = MeshSelectionDetail::EdgeKey(a, b);
                auto it = edges.find(key);
                if (it == edges.end()) {
                    MeshSelectionDetail::EdgeUse use;
                    use.count = 1;
                    use.firstEdgeId =
                        static_cast<uint32>(face * 3 + e);
                    use.firstFace = static_cast<uint32>(face);
                    edges.emplace(key, use);
                } else {
                    ++it->second.count;
                }
            }
        }
        MeshSelectionElements result;
        for (const auto& entry : edges) {
            const MeshSelectionDetail::EdgeUse& use = entry.second;
            if (use.count != 1u) continue;
            const uint32 a = static_cast<uint32>(entry.first >> 32);
            const uint32 b = static_cast<uint32>(entry.first & 0xFFFFFFFFu);
            result.edges.push_back(use.firstEdgeId);
            result.vertices.push_back(a);
            result.vertices.push_back(b);
            result.faces.push_back(use.firstFace);
        }
        MeshSelectionDetail::SortUnique(result.vertices);
        MeshSelectionDetail::SortUnique(result.edges);
        MeshSelectionDetail::SortUnique(result.faces);
        if (result.vertices.empty() && result.edges.empty() &&
            result.faces.empty())
            return false;
        out = std::move(result);
        return true;
    }

    /// Selects non-manifold elements: edges shared by more than two
    /// triangles, their endpoint vertices, incident faces and loose (face
    /// unreferenced) vertices. Boundary edges are handled separately by
    /// SelectMeshBoundaryElements. Returns false when none are found.
    inline bool FindMeshNonManifoldSelection(const Mesh& mesh,
                                              MeshSelectionElements& out) {
        if (!ValidateMeshIndices(mesh)) return false;
        const std::vector<uint32>& indices = mesh.GetIndices();
        const size_t vertexCount = mesh.GetVertices().size();
        if (indices.empty()) return false;
        std::map<uint64, MeshSelectionDetail::EdgeUse> edges;
        const size_t faceCount = indices.size() / 3u;
        std::vector<bool> referenced(vertexCount, false);
        for (size_t face = 0; face < faceCount; ++face) {
            for (uint32 e = 0; e < 3u; ++e) {
                const uint32 a = indices[face * 3 + e];
                const uint32 b = indices[face * 3 + (e + 1) % 3];
                referenced[a] = true;
                referenced[b] = true;
                const uint64 key = MeshSelectionDetail::EdgeKey(a, b);
                auto it = edges.find(key);
                if (it == edges.end()) {
                    MeshSelectionDetail::EdgeUse use;
                    use.count = 1;
                    use.firstEdgeId = static_cast<uint32>(face * 3 + e);
                    use.firstFace = static_cast<uint32>(face);
                    edges.emplace(key, use);
                } else {
                    ++it->second.count;
                }
            }
        }
        MeshSelectionElements result;
        for (const auto& entry : edges) {
            const MeshSelectionDetail::EdgeUse& use = entry.second;
            if (use.count <= 2u) continue;
            const uint32 a = static_cast<uint32>(entry.first >> 32);
            const uint32 b = static_cast<uint32>(entry.first & 0xFFFFFFFFu);
            result.edges.push_back(use.firstEdgeId);
            result.vertices.push_back(a);
            result.vertices.push_back(b);
        }
        for (size_t face = 0; face < faceCount; ++face) {
            bool incidentToNonManifold = false;
            for (uint32 e = 0; e < 3u; ++e) {
                const uint32 a = indices[face * 3 + e];
                const uint32 b = indices[face * 3 + (e + 1) % 3];
                const auto it = edges.find(
                    MeshSelectionDetail::EdgeKey(a, b));
                if (it != edges.end() && it->second.count > 2u) {
                    incidentToNonManifold = true;
                    break;
                }
            }
            if (incidentToNonManifold)
                result.faces.push_back(static_cast<uint32>(face));
        }
        for (size_t v = 0; v < vertexCount; ++v) {
            if (!referenced[v]) result.vertices.push_back(static_cast<uint32>(v));
        }
        MeshSelectionDetail::SortUnique(result.vertices);
        MeshSelectionDetail::SortUnique(result.edges);
        MeshSelectionDetail::SortUnique(result.faces);
        if (result.vertices.empty() && result.edges.empty() &&
            result.faces.empty())
            return false;
        out = std::move(result);
        return true;
    }

    /// Selects vertices not referenced by any triangle. Faces/edge lists are
    /// empty because this mesh representation stores only triangle faces.
    inline bool FindMeshLooseSelection(const Mesh& mesh,
                                        MeshSelectionElements& out) {
        if (!ValidateMeshIndices(mesh)) return false;
        const size_t vertexCount = mesh.GetVertices().size();
        if (vertexCount == 0) return false;
        std::vector<bool> referenced(vertexCount, false);
        for (uint32 index : mesh.GetIndices()) referenced[index] = true;
        MeshSelectionElements result;
        for (size_t v = 0; v < vertexCount; ++v) {
            if (!referenced[v]) result.vertices.push_back(static_cast<uint32>(v));
        }
        if (result.vertices.empty()) return false;
        out = std::move(result);
        return true;
    }

    /// Selects sharp edges: boundary edges (when @p includeBoundary) and
    /// edges whose adjacent triangle normals differ by at least
    /// @p thresholdDegrees (dihedral angle). Outputs edge ids (first
    /// incident triangle * 3 + edge), endpoint vertices and incident faces.
    /// Invalid mesh/threshold returns false.
    inline bool FindMeshSharpEdges(const Mesh& mesh, float thresholdDegrees,
                                   MeshSelectionElements& out,
                                   bool includeBoundary = true) {
        if (!ValidateMeshIndices(mesh) ||
            !std::isfinite(thresholdDegrees) || thresholdDegrees < 0.0f ||
            thresholdDegrees > 180.0f)
            return false;
        const std::vector<uint32>& indices = mesh.GetIndices();
        if (indices.empty()) return false;
        struct EdgeFaces {
            uint32 a = 0;
            uint32 b = 0;
            uint32 firstEdgeId = 0;
            std::vector<uint32> faces;
        };
        std::map<uint64, EdgeFaces> edges;
        const size_t faceCount = indices.size() / 3u;
        for (size_t face = 0; face < faceCount; ++face) {
            for (uint32 e = 0; e < 3u; ++e) {
                const uint32 a = indices[face * 3 + e];
                const uint32 b = indices[face * 3 + (e + 1) % 3];
                if (a == b) return false;
                const uint64 key = MeshSelectionDetail::EdgeKey(a, b);
                auto it = edges.find(key);
                if (it == edges.end()) {
                    EdgeFaces entry;
                    entry.a = a;
                    entry.b = b;
                    entry.firstEdgeId =
                        static_cast<uint32>(face * 3 + e);
                    entry.faces.push_back(static_cast<uint32>(face));
                    edges.emplace(key, std::move(entry));
                } else if (it->second.faces.size() < 4u) {
                    it->second.faces.push_back(static_cast<uint32>(face));
                }
            }
        }
        MeshSelectionElements result;
        for (const auto& entry : edges) {
            const EdgeFaces& edge = entry.second;
            bool sharp = false;
            if (edge.faces.size() == 1u) {
                sharp = includeBoundary;
            } else if (edge.faces.size() >= 2u) {
                Vec3 firstNormal;
                if (!ComputeMeshFaceNormal(mesh, edge.faces[0], firstNormal))
                    continue;
                const float thresholdCos =
                    std::cos(thresholdDegrees * 3.14159265358979323846f /
                             180.0f);
                for (size_t i = 1; i < edge.faces.size(); ++i) {
                    Vec3 normal;
                    if (!ComputeMeshFaceNormal(mesh, edge.faces[i], normal))
                        continue;
                    const float dot =
                        (std::max)(-1.0f, (std::min)(1.0f,
                                                     Vec3::Dot(firstNormal,
                                                               normal)));
                    // Angle >= threshold <=> cos(angle) <= cos(threshold).
                    if (dot <= thresholdCos + 1e-5f) {
                        sharp = true;
                        break;
                    }
                }
            }
            if (!sharp) continue;
            result.edges.push_back(edge.firstEdgeId);
            result.vertices.push_back(edge.a);
            result.vertices.push_back(edge.b);
            for (uint32 face : edge.faces) result.faces.push_back(face);
        }
        MeshSelectionDetail::SortUnique(result.vertices);
        MeshSelectionDetail::SortUnique(result.edges);
        MeshSelectionDetail::SortUnique(result.faces);
        if (result.edges.empty()) return false;
        out = std::move(result);
        return true;
    }

    /// Selects the connected flat region containing @p seedFace: faces are
    /// traversed across shared edges while the dihedral angle between
    /// adjacent face normals stays within @p maxAngleDegrees. Degenerate
    /// faces are skipped; invalid mesh/seed/angle returns false.
    inline bool FindMeshLinkedFlatFaces(const Mesh& mesh, uint32 seedFace,
                                        float maxAngleDegrees,
                                        std::vector<uint32>& outFaces) {
        if (!ValidateMeshIndices(mesh) ||
            !std::isfinite(maxAngleDegrees) || maxAngleDegrees < 0.0f ||
            maxAngleDegrees > 180.0f)
            return false;
        const std::vector<uint32>& indices = mesh.GetIndices();
        const size_t faceCount = indices.size() / 3u;
        if (seedFace >= faceCount) return false;
        Vec3 seedNormal;
        if (!ComputeMeshFaceNormal(mesh, seedFace, seedNormal)) return false;
        std::map<uint64, std::vector<uint32>> edgeFaces;
        for (size_t face = 0; face < faceCount; ++face) {
            for (uint32 e = 0; e < 3u; ++e) {
                const uint32 a = indices[face * 3 + e];
                const uint32 b = indices[face * 3 + (e + 1) % 3];
                edgeFaces[MeshSelectionDetail::EdgeKey(a, b)].push_back(
                    static_cast<uint32>(face));
            }
        }
        const float thresholdCos =
            std::cos(maxAngleDegrees * 3.14159265358979323846f / 180.0f);
        std::vector<Vec3> normals(faceCount);
        std::vector<uint8> hasNormal(faceCount, 0);
        const auto faceNormal = [&](uint32 face, Vec3& out) {
            if (face >= faceCount) return false;
            if (hasNormal[face] == 0) {
                if (!ComputeMeshFaceNormal(mesh, face, normals[face]))
                    return false;
                hasNormal[face] = 1;
            }
            out = normals[face];
            return true;
        };
        std::vector<uint32> queue;
        queue.push_back(seedFace);
        std::vector<uint32> result;
        std::unordered_set<uint32> visited;
        visited.insert(seedFace);
        normals[seedFace] = seedNormal;
        hasNormal[seedFace] = 1;
        size_t head = 0;
        while (head < queue.size()) {
            const uint32 face = queue[head++];
            result.push_back(face);
            Vec3 currentNormal;
            if (!faceNormal(face, currentNormal)) continue;
            for (uint32 e = 0; e < 3u; ++e) {
                const uint32 a = indices[face * 3 + e];
                const uint32 b = indices[face * 3 + (e + 1) % 3];
                const auto it =
                    edgeFaces.find(MeshSelectionDetail::EdgeKey(a, b));
                if (it == edgeFaces.end()) continue;
                for (uint32 neighbor : it->second) {
                    if (neighbor == face || visited.count(neighbor) != 0)
                        continue;
                    Vec3 neighborNormal;
                    if (!faceNormal(neighbor, neighborNormal)) continue;
                    const float dot =
                        (std::max)(-1.0f,
                                   (std::min)(1.0f, Vec3::Dot(currentNormal,
                                                              neighborNormal)));
                    if (dot >= thresholdCos - 1e-5f) {
                        visited.insert(neighbor);
                        queue.push_back(neighbor);
                    }
                }
            }
        }
        MeshSelectionDetail::SortUnique(result);
        outFaces = std::move(result);
        return true;
    }

    /// Selects faces whose geometric normal lies within @p maxAngleDegrees
    /// of @p referenceNormal. Invalid mesh/normal/angle returns false.
    inline bool FindMeshFacesByNormal(const Mesh& mesh,
                                        const Vec3& referenceNormal,
                                        float maxAngleDegrees,
                                        std::vector<uint32>& outFaces) {
        if (!ValidateMeshIndices(mesh) || !IsFiniteVec3(referenceNormal) ||
            !std::isfinite(maxAngleDegrees) || maxAngleDegrees < 0.0f ||
            maxAngleDegrees > 180.0f)
            return false;
        const float refLength = Vec3::Length(referenceNormal);
        if (refLength <= 1e-8f) return false;
        const Vec3 reference(referenceNormal.x / refLength,
                             referenceNormal.y / refLength,
                             referenceNormal.z / refLength);
        const float threshold = std::cos(maxAngleDegrees *
                                         3.14159265358979323846f / 180.0f);
        std::vector<uint32> faces;
        const size_t faceCount = mesh.GetIndices().size() / 3u;
        for (size_t face = 0; face < faceCount; ++face) {
            Vec3 normal;
            if (!ComputeMeshFaceNormal(mesh, static_cast<uint32>(face),
                                       normal))
                continue;
            const float dot = Vec3::Dot(normal, reference);
            if (dot >= threshold - 1e-6f)
                faces.push_back(static_cast<uint32>(face));
        }
        if (faces.empty()) return false;
        outFaces = std::move(faces);
        return true;
    }

    /// Selects faces with triangle area in the inclusive range
    /// [@p minArea, @p maxArea]. Invalid bounds/mesh returns false.
    inline bool FindMeshFacesByArea(const Mesh& mesh, float minArea,
                                      float maxArea,
                                      std::vector<uint32>& outFaces) {
        if (!ValidateMeshIndices(mesh) || !std::isfinite(minArea) ||
            !std::isfinite(maxArea) || minArea < 0.0f || maxArea < minArea)
            return false;
        std::vector<uint32> faces;
        const std::vector<uint32>& indices = mesh.GetIndices();
        const std::vector<Vertex3D>& vertices = mesh.GetVertices();
        const size_t faceCount = indices.size() / 3u;
        for (size_t face = 0; face < faceCount; ++face) {
            const Vec3& p0 = vertices[indices[face * 3]].position;
            const Vec3& p1 = vertices[indices[face * 3 + 1]].position;
            const Vec3& p2 = vertices[indices[face * 3 + 2]].position;
            const Vec3 cross =
                Vec3::Cross(Vec3(p1.x - p0.x, p1.y - p0.y, p1.z - p0.z),
                            Vec3(p2.x - p0.x, p2.y - p0.y, p2.z - p0.z));
            const float area = 0.5f * Vec3::Length(cross);
            if (!std::isfinite(area)) continue;
            if (area >= minArea - 1e-6f && area <= maxArea + 1e-6f)
                faces.push_back(static_cast<uint32>(face));
        }
        if (faces.empty()) return false;
        outFaces = std::move(faces);
        return true;
    }

    /// Selects all triangle faces belonging to material slot
    /// @p materialIndex via mesh spans (clamped to valid index bounds).
    /// Outputs sorted unique face indices; invalid mesh, empty spans or no
    /// matching span returns false and leaves @p outFaces untouched.
    inline bool FindMeshFacesByMaterial(const Mesh& mesh, uint32 materialIndex,
                                        std::vector<uint32>& outFaces) {
        if (!ValidateMeshIndices(mesh)) return false;
        const std::vector<MeshSpan>& spans = mesh.GetSpans();
        const size_t indexCount = mesh.GetIndices().size();
        if (spans.empty() || indexCount < 3u) return false;
        std::vector<uint32> faces;
        for (const MeshSpan& span : spans) {
            if (span.materialIndex != materialIndex) continue;
            const uint64 begin = span.firstIndex;
            const uint64 end =
                (std::min)(static_cast<uint64>(span.firstIndex) +
                               static_cast<uint64>(span.indexCount),
                           static_cast<uint64>(indexCount));
            for (uint64 index = begin; index + 2 < end; index += 3)
                faces.push_back(static_cast<uint32>(index / 3));
        }
        if (faces.empty()) return false;
        MeshSelectionDetail::SortUnique(faces);
        outFaces = std::move(faces);
        return true;
    }

    /// Finds interior faces: faces whose every edge is used by at least
    /// three faces (fully surrounded geometry such as duplicated walls or
    /// hidden internal sheets). Outputs faces ascending; vertices are the
    /// unique corners and edges the unique member edges of those faces.
    /// Rejects invalid/empty meshes and meshes without interior faces;
    /// @p out is untouched on failure.
    inline bool FindMeshInteriorFaces(const Mesh& mesh,
                                       MeshSelectionElements& out) {
        if (!ValidateMeshIndices(mesh)) return false;
        const std::vector<uint32>& indices = mesh.GetIndices();
        if (indices.empty()) return false;
        const size_t faceCount = indices.size() / 3u;
        std::map<uint64, uint32> edgeUses;
        for (size_t face = 0; face < faceCount; ++face) {
            for (uint32 e = 0; e < 3u; ++e) {
                const uint32 a = indices[face * 3u + e];
                const uint32 b = indices[face * 3u + (e + 1u) % 3u];
                if (a == b) return false;
                ++edgeUses[MeshSelectionDetail::EdgeKey(a, b)];
            }
        }
        MeshSelectionElements result;
        for (size_t face = 0; face < faceCount; ++face) {
            bool interior = true;
            for (uint32 e = 0; e < 3u && interior; ++e) {
                const uint32 a = indices[face * 3u + e];
                const uint32 b = indices[face * 3u + (e + 1u) % 3u];
                auto it = edgeUses.find(MeshSelectionDetail::EdgeKey(a, b));
                if (it == edgeUses.end() || it->second < 3u) interior = false;
            }
            if (!interior) continue;
            const uint32 f = static_cast<uint32>(face);
            result.faces.push_back(f);
            for (uint32 e = 0; e < 3u; ++e) {
                const uint32 a = indices[face * 3u + e];
                const uint32 b = indices[face * 3u + (e + 1u) % 3u];
                result.vertices.push_back(a);
                result.vertices.push_back(b);
                result.edges.push_back(f * 3u + e);
            }
        }
        if (result.faces.empty()) return false;
        MeshSelectionDetail::SortUnique(result.vertices);
        MeshSelectionDetail::SortUnique(result.edges);
        MeshSelectionDetail::SortUnique(result.faces);
        out = std::move(result);
        return true;
    }

    /// Finds the geometrically shortest edge path between two vertices
    /// (weighted by Euclidean edge length) using deterministic Dijkstra.
    /// Returns false for invalid mesh/indices, non-finite vertex positions,
    /// or disconnected vertices; @p outPath is untouched on failure.
    inline bool FindMeshShortestVertexPath(const Mesh& mesh,
                                           uint32 startVertex,
                                           uint32 endVertex,
                                           std::vector<uint32>& outPath) {
        if (!ValidateMeshIndices(mesh) || mesh.GetVertices().empty())
            return false;
        const std::vector<Vertex3D>& vertices = mesh.GetVertices();
        if (startVertex >= vertices.size() || endVertex >= vertices.size())
            return false;
        for (const Vertex3D& vertex : vertices) {
            if (!std::isfinite(vertex.position.x) ||
                !std::isfinite(vertex.position.y) ||
                !std::isfinite(vertex.position.z))
                return false;
        }
        if (startVertex == endVertex) {
            outPath.assign(1u, startVertex);
            return true;
        }
        const std::vector<uint32>& indices = mesh.GetIndices();
        const size_t vertexCount = vertices.size();
        std::vector<std::vector<uint32>> adjacency(vertexCount);
        const size_t faceCount = indices.size() / 3u;
        for (size_t face = 0; face < faceCount; ++face) {
            for (uint32 edge = 0; edge < 3u; ++edge) {
                const uint32 a = indices[face * 3u + edge];
                const uint32 b = indices[face * 3u + (edge + 1u) % 3u];
                if (a == b) continue;
                adjacency[a].push_back(b);
                adjacency[b].push_back(a);
            }
        }
        for (std::vector<uint32>& neighbors : adjacency) {
            std::sort(neighbors.begin(), neighbors.end());
            neighbors.erase(std::unique(neighbors.begin(), neighbors.end()),
                            neighbors.end());
        }
        const float kInf = std::numeric_limits<float>::infinity();
        std::vector<float> distance(vertexCount, kInf);
        std::vector<uint32> previous(vertexCount, 0xFFFFFFFFu);
        using QueueEntry = std::pair<float, uint32>;
        std::priority_queue<QueueEntry, std::vector<QueueEntry>,
                            std::greater<QueueEntry>>
            open;
        distance[startVertex] = 0.0f;
        open.push({0.0f, startVertex});
        while (!open.empty()) {
            const QueueEntry top = open.top();
            open.pop();
            const float d = top.first;
            const uint32 u = top.second;
            if (d > distance[u] + 1e-6f) continue;
            for (uint32 v : adjacency[u]) {
                const Vec3& pu = vertices[u].position;
                const Vec3& pv = vertices[v].position;
                const float dx = pv.x - pu.x;
                const float dy = pv.y - pu.y;
                const float dz = pv.z - pu.z;
                const float weight = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (!std::isfinite(weight)) return false;
                const float candidate = d + weight;
                const bool better = candidate < distance[v] - 1e-6f;
                const bool tieBetter =
                    std::fabs(candidate - distance[v]) <= 1e-6f &&
                    u < previous[v];
                if (better || tieBetter) {
                    distance[v] = candidate;
                    previous[v] = u;
                    open.push({candidate, v});
                }
            }
        }
        if (!std::isfinite(distance[endVertex]) ||
            previous[endVertex] == 0xFFFFFFFFu)
            return false;
        std::vector<uint32> path;
        uint32 cursor = endVertex;
        while (true) {
            path.push_back(cursor);
            if (cursor == startVertex) break;
            cursor = previous[cursor];
            if (cursor == 0xFFFFFFFFu ||
                path.size() > vertexCount)
                return false;
        }
        if (path.back() != startVertex) return false;
        std::reverse(path.begin(), path.end());
        outPath = std::move(path);
        return true;
    }

    /// Deterministically selects a seeded fraction of elements in @p mode
    /// (Vertex/Edge/Face; Object rejected): each candidate id is hashed with
    /// @p seed using a stable integer mixer and kept when its 32-bit hash is
    /// below `fraction * 2^32`, so for a fixed seed a lower fraction is always
    /// a subset of a higher fraction. @p fraction must be finite in (0, 1].
    /// Edge ids follow the first-incident corner id convention of the other
    /// selection tools. Invalid inputs or an empty selection return false
    /// without touching @p out; output ids are sorted and unique.
    inline bool FindMeshRandomSelection(const Mesh& mesh, SelectionMode mode,
                                        float32 fraction, uint32 seed,
                                        MeshSelectionElements& out) {
        if (!ValidateMeshIndices(mesh) || !std::isfinite(fraction) ||
            fraction <= 0.0f || fraction > 1.0f)
            return false;
        const std::vector<uint32>& indices = mesh.GetIndices();
        const size_t vertexCount = mesh.GetVertices().size();
        if (indices.empty() || vertexCount == 0u) return false;
        std::vector<uint32> candidates;
        if (mode == SelectionMode::Vertex) {
            candidates.reserve(vertexCount);
            for (uint32 i = 0; i < static_cast<uint32>(vertexCount); ++i)
                candidates.push_back(i);
        } else if (mode == SelectionMode::Face) {
            const size_t faceCount = indices.size() / 3u;
            candidates.reserve(faceCount);
            for (uint32 i = 0; i < static_cast<uint32>(faceCount); ++i)
                candidates.push_back(i);
        } else if (mode == SelectionMode::Edge) {
            std::map<uint64, uint32> edges;
            const size_t faceCount = indices.size() / 3u;
            for (size_t face = 0; face < faceCount; ++face) {
                for (uint32 e = 0; e < 3u; ++e) {
                    const uint32 a = indices[face * 3 + e];
                    const uint32 b = indices[face * 3 + (e + 1) % 3];
                    if (a == b) continue;
                    const uint64 key = MeshSelectionDetail::EdgeKey(a, b);
                    if (edges.find(key) == edges.end())
                        edges.emplace(key, static_cast<uint32>(face * 3 + e));
                }
            }
            for (const auto& entry : edges) candidates.push_back(entry.second);
            std::sort(candidates.begin(), candidates.end());
        } else {
            return false;
        }
        if (candidates.empty()) return false;
        const uint64 threshold =
            fraction >= 1.0f
                ? 0x100000000ull
                : static_cast<uint64>(static_cast<double>(fraction) *
                                      4294967296.0);
        const auto hashId = [seed](uint32 id) {
            uint32 h = seed ^ (id * 0x9e3779b9u);
            h ^= h >> 16;
            h *= 0x7feb352du;
            h ^= h >> 15;
            h *= 0x846ca68bu;
            h ^= h >> 16;
            return h;
        };
        MeshSelectionElements result;
        if (mode == SelectionMode::Vertex) {
            for (uint32 id : candidates)
                if (static_cast<uint64>(hashId(id)) < threshold)
                    result.vertices.push_back(id);
            if (result.vertices.empty()) return false;
        } else if (mode == SelectionMode::Edge) {
            for (uint32 id : candidates)
                if (static_cast<uint64>(hashId(id)) < threshold)
                    result.edges.push_back(id);
            if (result.edges.empty()) return false;
        } else {
            for (uint32 id : candidates)
                if (static_cast<uint64>(hashId(id)) < threshold)
                    result.faces.push_back(id);
            if (result.faces.empty()) return false;
        }
        out = std::move(result);
        return true;
    }

} // namespace Engine

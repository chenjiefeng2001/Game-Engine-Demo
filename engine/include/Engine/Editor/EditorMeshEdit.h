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
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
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

    // 9.358: per-face material coverage derived from runtime MeshSpan ranges,
    // and span rebuilding after topology edits so material slots survive
    // deletion/extrusion/split/bevel when the input mesh carried spans.
    struct MeshFaceMaterial {
        bool covered = false;
        uint32 materialIndex = 0xFFFFFFFFu;
        uint32 spanIndex = 0xFFFFFFFFu;
    };

    inline std::vector<MeshFaceMaterial> CaptureMeshFaceMaterials(
        const Mesh& mesh) {
        const auto& indices = mesh.GetIndices();
        const size_t faceCount =
            indices.size() % 3 == 0 ? indices.size() / 3 : 0;
        std::vector<MeshFaceMaterial> faces(faceCount);
        if (faceCount == 0) return faces;
        const auto& spans = mesh.GetSpans();
        for (size_t spanIndex = 0; spanIndex < spans.size(); ++spanIndex) {
            const MeshSpan& span = spans[spanIndex];
            if (span.indexCount == 0 || (span.firstIndex % 3) != 0 ||
                (span.indexCount % 3) != 0)
                continue;
            const uint64 end =
                static_cast<uint64>(span.firstIndex) + span.indexCount;
            if (end > indices.size()) continue;
            const size_t firstFace = span.firstIndex / 3;
            const size_t lastFace = static_cast<size_t>(end / 3);
            for (size_t face = firstFace;
                 face < lastFace && face < faces.size(); ++face) {
                faces[face].covered = true;
                faces[face].materialIndex = span.materialIndex;
                faces[face].spanIndex = static_cast<uint32>(spanIndex);
            }
        }
        return faces;
    }

    inline bool SameMeshSpanMetadata(const MeshSpan& a, const MeshSpan& b) {
        return a.materialIndex == b.materialIndex &&
               a.nodeName == b.nodeName &&
               a.sourceTransform == b.sourceTransform;
    }

    inline std::vector<MeshSpan> RebuildMeshSpansFromFaceMaterials(
        const std::vector<MeshFaceMaterial>& faces,
        const std::vector<MeshSpan>& sourceSpans) {
        std::vector<MeshSpan> spans;
        for (size_t face = 0; face < faces.size(); ++face) {
            if (!faces[face].covered) continue;
            MeshSpan span;
            span.firstIndex = static_cast<uint32>(face * 3);
            span.indexCount = 3u;
            span.materialIndex = faces[face].materialIndex;
            if (faces[face].spanIndex < sourceSpans.size()) {
                const MeshSpan& source = sourceSpans[faces[face].spanIndex];
                span.nodeName = source.nodeName;
                span.sourceTransform = source.sourceTransform;
            }
            if (!spans.empty() &&
                static_cast<uint64>(spans.back().firstIndex) +
                        spans.back().indexCount ==
                    span.firstIndex &&
                SameMeshSpanMetadata(spans.back(), span)) {
                spans.back().indexCount += 3u;
            } else {
                spans.push_back(std::move(span));
            }
        }
        return spans;
    }

    inline void AppendFaceMaterials(std::vector<MeshFaceMaterial>& out,
                                    const MeshFaceMaterial& material,
                                    size_t count) {
        out.insert(out.end(), count, material);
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

    /// Unit geometric normal of a triangle face; degenerate/out-of-range
    /// faces are rejected so callers can validate all-or-nothing.
    inline bool ComputeMeshFaceNormal(const Mesh& mesh, uint32 face,
                                      Vec3& outNormal) {
        const auto& indices = mesh.GetIndices();
        const auto& vertices = mesh.GetVertices();
        if (face >= indices.size() / 3) return false;
        const uint32 i0 = indices[face * 3];
        const uint32 i1 = indices[face * 3 + 1];
        const uint32 i2 = indices[face * 3 + 2];
        if (i0 >= vertices.size() || i1 >= vertices.size() ||
            i2 >= vertices.size())
            return false;
        const Vec3& a = vertices[i0].position;
        const Vec3& b = vertices[i1].position;
        const Vec3& c = vertices[i2].position;
        const Vec3 n = Vec3::Cross(Vec3(b.x - a.x, b.y - a.y, b.z - a.z),
                                   Vec3(c.x - a.x, c.y - a.y, c.z - a.z));
        const float len = Vec3::Length(n);
        if (!std::isfinite(len) || len <= 1e-8f) return false;
        outNormal = Vec3(n.x / len, n.y / len, n.z / len);
        return true;
    }

    /// Edge loop through @p seedA/@p seedB mirroring the managed
    /// MeshTopology.FindEdgeLoop face-strip walk and ordering exactly.
    /// Unknown seeds pass through alone (the later split then rejects them).
    inline std::vector<std::pair<uint32, uint32>> FindMeshEdgeLoop(
        const Mesh& mesh, uint32 seedA, uint32 seedB) {
        std::vector<std::pair<uint32, uint32>> result;
        if (!ValidateMeshIndices(mesh)) return result;
        const auto& indices = mesh.GetIndices();
        const auto edgeKey = [](uint32 x, uint32 y) -> uint64_t {
            return (static_cast<uint64_t>((std::min)(x, y)) << 32) |
                   (std::max)(x, y);
        };
        const auto makeEdge = [](uint32 x, uint32 y) {
            return std::make_pair((std::min)(x, y), (std::max)(x, y));
        };
        std::unordered_map<uint64_t, std::vector<uint32>> byEdge;
        const size_t faceCount = indices.size() / 3;
        for (size_t f = 0; f < faceCount; ++f) {
            for (int e = 0; e < 3; ++e) {
                const uint32 a = indices[f * 3 + static_cast<size_t>(e)];
                const uint32 b =
                    indices[f * 3 + static_cast<size_t>((e + 1) % 3)];
                byEdge[edgeKey(a, b)].push_back(static_cast<uint32>(f));
            }
        }
        const std::pair<uint32, uint32> seedKey = makeEdge(seedA, seedB);
        const auto seedIt = byEdge.find(edgeKey(seedKey.first, seedKey.second));
        if (seedIt == byEdge.end() || seedIt->second.empty()) {
            result.push_back(seedKey);
            return result;
        }
        const std::vector<uint32> seedFaces = seedIt->second;
        const auto walk = [&](uint32 startFace, uint32 exitVertex) {
            std::vector<std::pair<uint32, uint32>> path;
            std::unordered_set<uint32> seenFaces{startFace};
            uint32 currentFace = startFace;
            uint32 vertex = exitVertex;
            std::pair<uint32, uint32> entryEdge = seedKey;
            while (true) {
                const uint32 corners[3] = {
                    indices[currentFace * 3],
                    indices[currentFace * 3 + 1],
                    indices[currentFace * 3 + 2]};
                uint32 third = 0xFFFFFFFFu;
                bool foundThird = false;
                for (uint32 c : corners) {
                    if (c != entryEdge.first && c != entryEdge.second) {
                        third = c;
                        foundThird = true;
                        break;
                    }
                }
                if (!foundThird) break;
                const std::pair<uint32, uint32> exitEdge =
                    makeEdge(vertex, third);
                path.push_back(exitEdge);
                const auto nextIt =
                    byEdge.find(edgeKey(exitEdge.first, exitEdge.second));
                if (nextIt == byEdge.end()) break;
                int64_t nextFace = -1;
                for (uint32 candidate : nextIt->second) {
                    if (candidate != currentFace) {
                        nextFace = static_cast<int64_t>(candidate);
                        break;
                    }
                }
                if (nextFace < 0 ||
                    seenFaces.count(static_cast<uint32>(nextFace)) != 0)
                    break;
                seenFaces.insert(static_cast<uint32>(nextFace));
                vertex = third;
                entryEdge = exitEdge;
                currentFace = static_cast<uint32>(nextFace);
            }
            return path;
        };
        auto forward = walk(seedFaces[0], seedKey.second);
        auto backward = walk(seedFaces.size() > 1 ? seedFaces[1] : seedFaces[0],
                             seedKey.first);
        std::reverse(backward.begin(), backward.end());
        result.reserve(backward.size() + 1 + forward.size());
        result.insert(result.end(), backward.begin(), backward.end());
        result.push_back(seedKey);
        result.insert(result.end(), forward.begin(), forward.end());
        return result;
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
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const auto oldFaceMaterials = CaptureMeshFaceMaterials(mesh);
        std::unordered_set<uint32> dead;
        for (uint32 face : faces) {
            if (face >= faceCount) return false;
            dead.insert(face);
        }
        std::vector<uint32> kept;
        kept.reserve(oldIndices.size());
        std::vector<MeshFaceMaterial> keptFaceMaterials;
        keptFaceMaterials.reserve(faceCount);
        for (size_t f = 0; f < faceCount; ++f) {
            if (dead.count(static_cast<uint32>(f)) != 0) continue;
            kept.push_back(oldIndices[f * 3]);
            kept.push_back(oldIndices[f * 3 + 1]);
            kept.push_back(oldIndices[f * 3 + 2]);
            keptFaceMaterials.push_back(oldFaceMaterials[f]);
        }
        mesh.SetIndices(std::move(kept));
        mesh.SetSpans(hadSpans
                          ? RebuildMeshSpansFromFaceMaterials(keptFaceMaterials, oldSpans)
                          : std::vector<MeshSpan>{});
        return true;
    }

    inline bool DeleteMeshVertices(Mesh& mesh,
                                   const std::vector<uint32>& vertices) {
        if (vertices.empty() || !ValidateMeshIndices(mesh)) return false;
        const auto& oldVertices = mesh.GetVertices();
        const auto& oldIndices = mesh.GetIndices();
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const auto oldFaceMaterials = CaptureMeshFaceMaterials(mesh);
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
        std::vector<MeshFaceMaterial> keptFaceMaterials;
        keptFaceMaterials.reserve(oldIndices.size() / 3);
        for (size_t f = 0; f + 2 < oldIndices.size(); f += 3) {
            const int64_t a = remap[oldIndices[f]];
            const int64_t b = remap[oldIndices[f + 1]];
            const int64_t c = remap[oldIndices[f + 2]];
            if (a < 0 || b < 0 || c < 0) continue;
            keptIndices.push_back(static_cast<uint32>(a));
            keptIndices.push_back(static_cast<uint32>(b));
            keptIndices.push_back(static_cast<uint32>(c));
            keptFaceMaterials.push_back(oldFaceMaterials[f / 3]);
        }
        mesh.SetVertices(std::move(keptVertices));
        mesh.SetIndices(std::move(keptIndices));
        mesh.SetSpans(hadSpans
                          ? RebuildMeshSpansFromFaceMaterials(keptFaceMaterials, oldSpans)
                          : std::vector<MeshSpan>{});
        mesh.SetVertexFlags({});
        return true;
    }

    inline bool ExtrudeMeshFaceList(Mesh& mesh,
                                    const std::vector<uint32>& uniqueFaces,
                                    const std::vector<Vec3>& offsets) {
        if (uniqueFaces.size() != offsets.size()) return false;
        const auto& oldIndices = mesh.GetIndices();
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const auto oldFaceMaterials = CaptureMeshFaceMaterials(mesh);
        std::vector<MeshFaceMaterial> newFaceMaterials = oldFaceMaterials;
        std::vector<Vertex3D> vertices = mesh.GetVertices();
        std::vector<uint32> indices = oldIndices;
        for (size_t index = 0; index < uniqueFaces.size(); ++index) {
            const uint32 face = uniqueFaces[index];
            const Vec3& offset = offsets[index];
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
            if (face < oldFaceMaterials.size())
                AppendFaceMaterials(newFaceMaterials, oldFaceMaterials[face], 7);
        }
        mesh.SetVertices(std::move(vertices));
        mesh.SetIndices(std::move(indices));
        mesh.SetSpans(hadSpans
                          ? RebuildMeshSpansFromFaceMaterials(newFaceMaterials, oldSpans)
                          : std::vector<MeshSpan>{});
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
        return ExtrudeMeshFaceList(
            mesh, uniqueFaces, std::vector<Vec3>(uniqueFaces.size(), offset));
    }

    /// Extrudes every selected face along its own geometric normal (scaled by
    /// @p distance), so multi-face selections with different orientations no
    /// longer share the primary face's uniform offset. All-or-nothing: a
    /// degenerate selected face rejects before any mutation.
    inline bool ExtrudeMeshFacesAlongNormals(Mesh& mesh,
                                             const std::vector<uint32>& faces,
                                             float distance) {
        if (faces.empty() || !std::isfinite(distance) ||
            !ValidateMeshIndices(mesh))
            return false;
        const size_t faceCount = mesh.GetIndices().size() / 3;
        std::vector<uint32> uniqueFaces;
        for (uint32 face : faces) {
            if (face >= faceCount) return false;
            if (std::find(uniqueFaces.begin(), uniqueFaces.end(), face) ==
                uniqueFaces.end())
                uniqueFaces.push_back(face);
        }
        std::sort(uniqueFaces.begin(), uniqueFaces.end());
        std::vector<Vec3> offsets;
        offsets.reserve(uniqueFaces.size());
        for (uint32 face : uniqueFaces) {
            Vec3 normal;
            if (!ComputeMeshFaceNormal(mesh, face, normal)) return false;
            offsets.push_back(
                Vec3(normal.x * distance, normal.y * distance,
                     normal.z * distance));
        }
        return ExtrudeMeshFaceList(mesh, uniqueFaces, offsets);
    }

    /// Midpoint vertex for subdivision: every attribute is the average of the
    /// two endpoints (tangent handedness keeps the first endpoint's sign).
    inline Vertex3D MidpointMeshVertex(const Vertex3D& a, const Vertex3D& b) {
        Vertex3D out = a;
        out.position = Vec3((a.position.x + b.position.x) * 0.5f,
                            (a.position.y + b.position.y) * 0.5f,
                            (a.position.z + b.position.z) * 0.5f);
        out.normal = Vec3((a.normal.x + b.normal.x) * 0.5f,
                          (a.normal.y + b.normal.y) * 0.5f,
                          (a.normal.z + b.normal.z) * 0.5f);
        out.texCoord = Vec2((a.texCoord.x + b.texCoord.x) * 0.5f,
                            (a.texCoord.y + b.texCoord.y) * 0.5f);
        out.tangent = Vec4((a.tangent.x + b.tangent.x) * 0.5f,
                           (a.tangent.y + b.tangent.y) * 0.5f,
                           (a.tangent.z + b.tangent.z) * 0.5f, a.tangent.w);
        out.color = Vec4((a.color.x + b.color.x) * 0.5f,
                         (a.color.y + b.color.y) * 0.5f,
                         (a.color.z + b.color.z) * 0.5f,
                         (a.color.w + b.color.w) * 0.5f);
        out.uv1 = Vec2((a.uv1.x + b.uv1.x) * 0.5f,
                       (a.uv1.y + b.uv1.y) * 0.5f);
        out.uv2 = Vec2((a.uv2.x + b.uv2.x) * 0.5f,
                       (a.uv2.y + b.uv2.y) * 0.5f);
        return out;
    }

    /// Face subdivision (standard editor "subdivide"): every selected triangle
    /// becomes four triangles through its edge midpoints. Midpoints are shared
    /// between selected faces that share an edge, so the selection stays
    /// watertight and no duplicate vertices appear. Edges bordering an
    /// unselected face are split on the selected side only: the neighbour
    /// keeps its original edge (a T-junction by design, matching the minimal
    /// non-destructive behaviour). Face materials are inherited by all four
    /// children and spans are rebuilt from them. All-or-nothing.
    inline bool SubdivideMeshFaces(Mesh& mesh, const std::vector<uint32>& faces) {
        if (faces.empty() || !ValidateMeshIndices(mesh)) return false;
        const std::vector<uint32> oldIndices = mesh.GetIndices();
        const size_t faceCount = oldIndices.size() / 3;
        std::vector<uint32> selected;
        for (uint32 face : faces) {
            if (face >= faceCount) return false;
            if (std::find(selected.begin(), selected.end(), face) ==
                selected.end())
                selected.push_back(face);
        }
        std::sort(selected.begin(), selected.end());

        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);

        std::vector<Vertex3D> vertices = mesh.GetVertices();
        std::unordered_map<uint64, uint32> midpointCache;
        const auto midpoint = [&](uint32 x, uint32 y) {
            const uint64 key =
                (static_cast<uint64>((std::min)(x, y)) << 32) |
                static_cast<uint64>((std::max)(x, y));
            const auto cached = midpointCache.find(key);
            if (cached != midpointCache.end()) return cached->second;
            const uint32 index = static_cast<uint32>(vertices.size());
            vertices.push_back(MidpointMeshVertex(vertices[x], vertices[y]));
            midpointCache.emplace(key, index);
            return index;
        };

        std::vector<uint32> indices;
        indices.reserve(oldIndices.size() * 4);
        std::vector<MeshFaceMaterial> faceMaterials;
        faceMaterials.reserve(faceCount * 4);
        size_t cursor = 0;
        for (size_t face = 0; face < faceCount; ++face) {
            const MeshFaceMaterial material = face < oldFaceMaterials.size()
                                                  ? oldFaceMaterials[face]
                                                  : MeshFaceMaterial{};
            const bool isSelected =
                cursor < selected.size() && selected[cursor] == face;
            if (isSelected) ++cursor;
            const uint32 a = oldIndices[face * 3];
            const uint32 b = oldIndices[face * 3 + 1];
            const uint32 c = oldIndices[face * 3 + 2];
            if (!isSelected) {
                indices.push_back(a);
                indices.push_back(b);
                indices.push_back(c);
                faceMaterials.push_back(material);
                continue;
            }
            const uint32 ab = midpoint(a, b);
            const uint32 bc = midpoint(b, c);
            const uint32 ca = midpoint(c, a);
            // Winding matches the parent triangle for all four children.
            const uint32 children[4][3] = {
                {a, ab, ca}, {ab, b, bc}, {ca, bc, c}, {ab, bc, ca}};
            for (const auto& child : children) {
                indices.push_back(child[0]);
                indices.push_back(child[1]);
                indices.push_back(child[2]);
                faceMaterials.push_back(material);
            }
        }

        mesh.SetVertices(std::move(vertices));
        mesh.SetIndices(std::move(indices));
        mesh.SetSpans(hadSpans ? RebuildMeshSpansFromFaceMaterials(
                                    faceMaterials, oldSpans)
                              : std::vector<MeshSpan>{});
        return true;
    }

    /// Assigns @p materialIndex to every selected face and rebuilds the spans
    /// from the resulting per-face materials; span metadata (node name and
    /// source transform) is inherited from the span that covered the face
    /// before. Faces that were not covered gain a span. All-or-nothing.
    inline bool AssignMeshFaceMaterial(Mesh& mesh,
                                       const std::vector<uint32>& faces,
                                       uint32 materialIndex) {
        if (faces.empty() || !ValidateMeshIndices(mesh)) return false;
        const size_t faceCount = mesh.GetIndices().size() / 3;
        std::vector<uint32> selected;
        for (uint32 face : faces) {
            if (face >= faceCount) return false;
            if (std::find(selected.begin(), selected.end(), face) ==
                selected.end())
                selected.push_back(face);
        }
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        std::vector<MeshFaceMaterial> faceMaterials =
            CaptureMeshFaceMaterials(mesh);
        for (uint32 face : selected) {
            faceMaterials[face].covered = true;
            faceMaterials[face].materialIndex = materialIndex;
        }
        mesh.SetSpans(
            RebuildMeshSpansFromFaceMaterials(faceMaterials, oldSpans));
        return true;
    }

    /// Flips the winding of every selected face and negates the normal (and
    /// tangent handedness) of vertices that are used ONLY by flipped faces:
    /// shared vertices keep their average normal so neighbouring faces stay
    /// lit consistently. Duplicate face indices are collapsed; invalid input
    /// leaves the mesh untouched.
    inline bool FlipMeshFaces(Mesh& mesh, const std::vector<uint32>& faces) {
        if (faces.empty() || !ValidateMeshIndices(mesh)) return false;
        std::vector<uint32> indices = mesh.GetIndices();
        const size_t faceCount = indices.size() / 3;
        std::vector<uint32> selected;
        for (uint32 face : faces) {
            if (face >= faceCount) return false;
            if (std::find(selected.begin(), selected.end(), face) ==
                selected.end())
                selected.push_back(face);
        }
        std::sort(selected.begin(), selected.end());
        for (uint32 face : selected) {
            std::swap(indices[face * 3 + 1], indices[face * 3 + 2]);
        }

        // A vertex is exclusive when every face referencing it is flipped.
        std::vector<bool> flipped(mesh.GetVertices().size(), true);
        std::vector<bool> seen(mesh.GetVertices().size(), false);
        size_t cursor = 0;
        for (size_t face = 0; face < faceCount; ++face) {
            const bool isFlipped =
                cursor < selected.size() && selected[cursor] == face;
            if (isFlipped) ++cursor;
            for (size_t corner = 0; corner < 3; ++corner) {
                const uint32 v = indices[face * 3 + corner];
                if (v >= flipped.size()) continue;
                seen[v] = true;
                if (!isFlipped) flipped[v] = false;
            }
        }

        std::vector<Vertex3D> vertices = mesh.GetVertices();
        for (size_t v = 0; v < vertices.size(); ++v) {
            if (!seen[v] || !flipped[v]) continue;
            vertices[v].normal.x = -vertices[v].normal.x;
            vertices[v].normal.y = -vertices[v].normal.y;
            vertices[v].normal.z = -vertices[v].normal.z;
            vertices[v].tangent.w = -vertices[v].tangent.w;
        }

        mesh.SetVertices(std::move(vertices));
        mesh.SetIndices(std::move(indices));
        return true;
    }

    /// Applies a vertex remap to the whole mesh: indices are rewritten,
    /// triangles that become degenerate are dropped, unreferenced vertices
    /// are compacted away (vertex flags follow), and spans are rebuilt from
    /// the surviving face materials.
    inline void ApplyMeshVertexRemap(
        Mesh& mesh, const std::unordered_map<uint32, uint32>& remap) {
        const std::vector<Vertex3D> oldVertices = mesh.GetVertices();
        const std::vector<uint8_t> oldFlags = mesh.GetVertexFlags();
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);

        const std::vector<uint32> oldIndices = mesh.GetIndices();
        std::vector<uint32> indices;
        indices.reserve(oldIndices.size());
        std::vector<MeshFaceMaterial> faceMaterials;
        const size_t faceCount = oldIndices.size() / 3;
        for (size_t face = 0; face < faceCount; ++face) {
            uint32 corner[3] = {oldIndices[face * 3], oldIndices[face * 3 + 1],
                                oldIndices[face * 3 + 2]};
            for (uint32& index : corner) {
                const auto it = remap.find(index);
                if (it != remap.end()) index = it->second;
            }
            if (corner[0] == corner[1] || corner[1] == corner[2] ||
                corner[0] == corner[2])
                continue; // degenerate after the merge: drop the face
            indices.push_back(corner[0]);
            indices.push_back(corner[1]);
            indices.push_back(corner[2]);
            faceMaterials.push_back(face < oldFaceMaterials.size()
                                        ? oldFaceMaterials[face]
                                        : MeshFaceMaterial{});
        }

        // Compact: only vertices still referenced by an index survive.
        std::unordered_map<uint32, uint32> compact;
        std::vector<Vertex3D> newVertices;
        std::vector<uint8_t> newFlags;
        newVertices.reserve(indices.size());
        for (uint32& index : indices) {
            const auto it = compact.find(index);
            if (it != compact.end()) {
                index = it->second;
                continue;
            }
            const uint32 next = static_cast<uint32>(newVertices.size());
            compact.emplace(index, next);
            newVertices.push_back(oldVertices[index]);
            if (!oldFlags.empty()) {
                newFlags.push_back(index < oldFlags.size() ? oldFlags[index] : 0u);
            }
            index = next;
        }

        mesh.SetVertices(std::move(newVertices));
        mesh.SetIndices(std::move(indices));
        if (!oldFlags.empty()) mesh.SetVertexFlags(std::move(newFlags));
        mesh.SetSpans(hadSpans ? RebuildMeshSpansFromFaceMaterials(
                                    faceMaterials, oldSpans)
                              : std::vector<MeshSpan>{});
    }

    /// Welds selected vertices that lie within @p threshold of each other
    /// ("merge by distance"): the first vertex of a cluster survives, every
    /// index is remapped, triangles that become degenerate (two equal
    /// corners) are removed, unreferenced vertices are compacted away and
    /// spans are rebuilt from the surviving face materials. Vertex flags
    /// follow their vertices. All-or-nothing on invalid input.
    inline bool MergeMeshVerticesByDistance(Mesh& mesh,
                                            const std::vector<uint32>& vertices,
                                            float threshold) {
        if (vertices.empty() || !std::isfinite(threshold) ||
            threshold <= 0.0f || !ValidateMeshIndices(mesh))
            return false;
        const std::vector<Vertex3D> oldVertices = mesh.GetVertices();
        for (uint32 v : vertices) {
            if (v >= oldVertices.size()) return false;
        }

        // Cluster the selected vertices: each maps to the first selected
        // vertex within the threshold (order-independent for the survivor,
        // which is the lowest selected index seen first in list order).
        std::unordered_map<uint32, uint32> remap;
        std::vector<uint32> representatives;
        const float thresholdSq = threshold * threshold;
        for (uint32 v : vertices) {
            if (remap.count(v)) continue;
            uint32 target = v;
            for (uint32 rep : representatives) {
                const float dx = oldVertices[v].position.x - oldVertices[rep].position.x;
                const float dy = oldVertices[v].position.y - oldVertices[rep].position.y;
                const float dz = oldVertices[v].position.z - oldVertices[rep].position.z;
                if (dx * dx + dy * dy + dz * dz <= thresholdSq) {
                    target = rep;
                    break;
                }
            }
            remap[v] = target;
            if (target == v) representatives.push_back(v);
        }

        ApplyMeshVertexRemap(mesh, remap);
        return true;
    }

    /// Collapses selected edges: both endpoints weld into the lower vertex
    /// index, degenerate triangles are dropped, vertices are compacted and
    /// spans rebuilt. Edge ids follow MeshEdgeEndpointsForElement
    /// (triangle * 3 + edge). All-or-nothing on invalid input.
    inline bool CollapseMeshEdges(Mesh& mesh, const std::vector<uint32>& edges) {
        if (edges.empty() || !ValidateMeshIndices(mesh)) return false;
        const size_t vertexCount = mesh.GetVertices().size();
        std::vector<uint32> parent(vertexCount);
        for (uint32 i = 0; i < vertexCount; ++i) parent[i] = i;
        const auto find = [&parent](uint32 x) {
            while (parent[x] != x) {
                parent[x] = parent[parent[x]];
                x = parent[x];
            }
            return x;
        };
        for (uint32 edge : edges) {
            uint32 a = 0, b = 0;
            if (!MeshEdgeEndpointsForElement(mesh, edge, a, b)) return false;
            const uint32 rootA = find(a);
            const uint32 rootB = find(b);
            if (rootA == rootB) continue;
            if (rootA < rootB) parent[rootB] = rootA;
            else parent[rootA] = rootB;
        }
        std::unordered_map<uint32, uint32> remap;
        for (uint32 v = 0; v < vertexCount; ++v) {
            const uint32 root = find(v);
            if (root != v) remap[v] = root;
        }
        if (!remap.empty()) ApplyMeshVertexRemap(mesh, remap);
        return true;
    }

    /// Dissolves vertices: each selected vertex and its incident triangles
    /// are removed and the ring hole is filled with a triangle fan. The ring
    /// must be a single closed oriented loop (a manifold interior vertex);
    /// non-manifold rings, faces containing two selected vertices or
    /// out-of-range indices reject the whole edit. Fan faces inherit the
    /// material of the first removed incident face. Unreferenced vertices are
    /// compacted afterwards.
    inline bool DissolveMeshVertices(Mesh& mesh,
                                     const std::vector<uint32>& vertices) {
        if (vertices.empty() || !ValidateMeshIndices(mesh)) return false;
        const size_t vertexCount = mesh.GetVertices().size();
        std::vector<uint32> selected;
        for (uint32 v : vertices) {
            if (v >= vertexCount) return false;
            if (std::find(selected.begin(), selected.end(), v) ==
                selected.end())
                selected.push_back(v);
        }
        std::sort(selected.begin(), selected.end());

        // A face containing two selected vertices would invalidate the other
        // vertex's ring while it is dissolved.
        const std::vector<uint32> baseIndices = mesh.GetIndices();
        for (size_t face = 0; face + 2 < baseIndices.size(); face += 3) {
            int hits = 0;
            for (int corner = 0; corner < 3; ++corner) {
                if (std::binary_search(selected.begin(), selected.end(),
                                       baseIndices[face + corner]))
                    ++hits;
            }
            if (hits > 1) return false;
        }

        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        // Descending order keeps the still-to-process lower indices valid.
        for (auto it = selected.rbegin(); it != selected.rend(); ++it) {
            const uint32 v = *it;
            const std::vector<uint32> indices = mesh.GetIndices();
            const auto faceMaterials = CaptureMeshFaceMaterials(mesh);
            std::vector<uint32> incident;
            std::unordered_map<uint32, uint32> next;
            std::unordered_set<uint32> targets;
            for (size_t face = 0; face + 2 < indices.size(); face += 3) {
                const uint32 c0 = indices[face];
                const uint32 c1 = indices[face + 1];
                const uint32 c2 = indices[face + 2];
                if (c0 != v && c1 != v && c2 != v) continue;
                incident.push_back(static_cast<uint32>(face / 3));
                uint32 from = 0, to = 0;
                if (c0 == v) { from = c1; to = c2; }
                else if (c1 == v) { from = c2; to = c0; }
                else { from = c0; to = c1; }
                if (!next.emplace(from, to).second) return false;
                if (!targets.insert(to).second) return false;
            }
            if (incident.size() < 3 || next.size() != incident.size())
                return false;
            for (const auto& [from, to] : next) {
                (void)to;
                if (!targets.count(from)) return false;
            }
            // Walk the single loop; it must close on itself.
            std::vector<uint32> ring;
            uint32 cursor = next.begin()->first;
            for (size_t i = 0; i < next.size(); ++i) {
                ring.push_back(cursor);
                const auto step = next.find(cursor);
                if (step == next.end()) return false;
                cursor = step->second;
            }
            if (cursor != ring.front()) return false;

            MeshFaceMaterial fanMaterial{};
            if (!incident.empty() && incident[0] < faceMaterials.size())
                fanMaterial = faceMaterials[incident[0]];
            std::unordered_set<uint32> incidentSet(incident.begin(),
                                                   incident.end());
            std::vector<uint32> newIndices;
            std::vector<MeshFaceMaterial> newMaterials;
            for (size_t face = 0; face + 2 < indices.size(); face += 3) {
                if (incidentSet.count(static_cast<uint32>(face / 3))) continue;
                newIndices.push_back(indices[face]);
                newIndices.push_back(indices[face + 1]);
                newIndices.push_back(indices[face + 2]);
                newMaterials.push_back(face / 3 < faceMaterials.size()
                                           ? faceMaterials[face / 3]
                                           : MeshFaceMaterial{});
            }
            for (size_t i = 1; i + 1 < ring.size(); ++i) {
                newIndices.push_back(ring[0]);
                newIndices.push_back(ring[i]);
                newIndices.push_back(ring[i + 1]);
                newMaterials.push_back(fanMaterial);
            }
            mesh.SetIndices(std::move(newIndices));
            mesh.SetSpans(hadSpans
                              ? RebuildMeshSpansFromFaceMaterials(newMaterials,
                                                                 oldSpans)
                              : std::vector<MeshSpan>{});
        }
        // The dissolved vertices are unreferenced now: the empty remap still
        // compacts them away and keeps the spans consistent.
        ApplyMeshVertexRemap(mesh, {});
        return true;
    }

    /// UV projection axis for PlanarProjectMeshUvs.
    enum class UvProjectionAxis : uint8 { X = 0, Y = 1, Z = 2 };

    /// UV of a world-space position on the plane perpendicular to @p axis
    /// (0/X -> (z,y), 1/Y -> (x,z), 2/Z -> (x,y)), scaled by @p scale.
    inline Vec2 UvFromPosition(const Vec3& position, int axis, float scale) {
        switch (axis) {
            case 0: return Vec2(position.z * scale, position.y * scale);
            case 1: return Vec2(position.x * scale, position.z * scale);
            default: return Vec2(position.x * scale, position.y * scale);
        }
    }

    /// Box/cube UV projection (standard editor "box mapping"): every
    /// referenced vertex's UV comes from the two axes perpendicular to its
    /// dominant normal axis, scaled by 1/@p tileSize (world units per UV
    /// tile). Degenerate normals fall back to the Z projection; shared
    /// vertices are projected once from their own normal. All-or-nothing.
    inline bool BoxProjectMeshUvs(Mesh& mesh, float tileSize = 1.0f) {
        if (!ValidateMeshIndices(mesh) || !std::isfinite(tileSize) ||
            tileSize <= 0.0f)
            return false;
        const std::vector<uint32> indices = mesh.GetIndices();
        if (indices.empty()) return false;
        std::vector<Vertex3D> vertices = mesh.GetVertices();
        const float scale = 1.0f / tileSize;
        for (uint32 index : indices) {
            Vertex3D& v = vertices[index];
            const float ax = std::fabs(v.normal.x);
            const float ay = std::fabs(v.normal.y);
            const float az = std::fabs(v.normal.z);
            int axis = 2;
            if (ax + ay + az > 0.0f && ax >= ay && ax >= az)
                axis = 0;
            else if (ax + ay + az > 0.0f && ay >= ax && ay >= az)
                axis = 1;
            v.texCoord = UvFromPosition(v.position, axis, scale);
        }
        mesh.SetVertices(std::move(vertices));
        return true;
    }

    /// Planar UV projection along a fixed axis: every referenced vertex is
    /// projected onto the plane perpendicular to @p axis and scaled by
    /// 1/@p tileSize. Complements BoxProjectMeshUvs for flat surfaces.
    inline bool PlanarProjectMeshUvs(Mesh& mesh, UvProjectionAxis axis,
                                     float tileSize = 1.0f) {
        if (!ValidateMeshIndices(mesh) || !std::isfinite(tileSize) ||
            tileSize <= 0.0f)
            return false;
        const std::vector<uint32> indices = mesh.GetIndices();
        if (indices.empty()) return false;
        std::vector<Vertex3D> vertices = mesh.GetVertices();
        const float scale = 1.0f / tileSize;
        const int axisIndex = static_cast<int>(axis);
        if (axisIndex < 0 || axisIndex > 2) return false;
        for (uint32 index : indices)
            vertices[index].texCoord =
                UvFromPosition(vertices[index].position, axisIndex, scale);
        mesh.SetVertices(std::move(vertices));
        return true;
    }

    /// Duplicates the selected faces: each selected triangle is appended with
    /// its own copy of the three corners, so the copy is detached from the
    /// original geometry (standard editor "duplicate faces"). Duplicates
    /// inherit the parent's material; spans are rebuilt. All-or-nothing.
    inline bool DuplicateMeshFaces(Mesh& mesh, const std::vector<uint32>& faces) {
        if (faces.empty() || !ValidateMeshIndices(mesh)) return false;
        std::vector<uint32> indices = mesh.GetIndices();
        const size_t faceCount = indices.size() / 3;
        std::vector<uint32> selected;
        for (uint32 face : faces) {
            if (face >= faceCount) return false;
            if (std::find(selected.begin(), selected.end(), face) ==
                selected.end())
                selected.push_back(face);
        }
        std::sort(selected.begin(), selected.end());

        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);
        std::vector<Vertex3D> vertices = mesh.GetVertices();
        std::vector<MeshFaceMaterial> faceMaterials;
        faceMaterials.reserve(faceCount + selected.size());
        for (size_t face = 0; face < faceCount; ++face) {
            faceMaterials.push_back(face < oldFaceMaterials.size()
                                        ? oldFaceMaterials[face]
                                        : MeshFaceMaterial{});
        }
        for (uint32 face : selected) {
            const uint32 base = static_cast<uint32>(vertices.size());
            for (int corner = 0; corner < 3; ++corner)
                vertices.push_back(vertices[indices[face * 3 + corner]]);
            indices.push_back(base);
            indices.push_back(base + 1);
            indices.push_back(base + 2);
            faceMaterials.push_back(face < oldFaceMaterials.size()
                                        ? oldFaceMaterials[face]
                                        : MeshFaceMaterial{});
        }

        mesh.SetVertices(std::move(vertices));
        mesh.SetIndices(std::move(indices));
        mesh.SetSpans(oldSpans.empty()
                          ? std::vector<MeshSpan>{}
                          : RebuildMeshSpansFromFaceMaterials(faceMaterials,
                                                              oldSpans));
        return true;
    }

    /// Face bevel/chamfer: replaces each selected triangle with a shrunk inner
    /// cap plus three rim bands. Inner positions move toward the face centroid
    /// by @p insetFraction (strictly between 0 and 1) and offset along the
    /// face normal by @p depth. @p segments (1..16) subdivides the rim into
    /// that many bands using a quarter-ellipse inset/depth profile; segments=1
    /// keeps the original single chamfer band. Outer vertices/edges are
    /// untouched, so neighbouring faces stay connected. All-or-nothing.
    inline bool BevelMeshFaces(Mesh& mesh, const std::vector<uint32>& faces,
                               float insetFraction, float depth,
                               uint32 segments = 1u) {
        if (faces.empty() || !std::isfinite(insetFraction) ||
            !std::isfinite(depth) || insetFraction <= 0.0f ||
            insetFraction >= 1.0f || segments == 0u || segments > 16u ||
            !ValidateMeshIndices(mesh))
            return false;
        const auto& oldVertices = mesh.GetVertices();
        const auto& oldIndices = mesh.GetIndices();
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const auto oldFaceMaterials = CaptureMeshFaceMaterials(mesh);
        const size_t faceCount = oldIndices.size() / 3;
        std::vector<uint32> uniqueFaces;
        for (uint32 face : faces) {
            if (face >= faceCount) return false;
            if (std::find(uniqueFaces.begin(), uniqueFaces.end(), face) ==
                uniqueFaces.end())
                uniqueFaces.push_back(face);
        }
        std::sort(uniqueFaces.begin(), uniqueFaces.end());
        std::vector<Vec3> normals;
        normals.reserve(uniqueFaces.size());
        for (uint32 face : uniqueFaces) {
            Vec3 normal;
            if (!ComputeMeshFaceNormal(mesh, face, normal)) return false;
            normals.push_back(normal);
        }
        const std::unordered_set<uint32> selected(uniqueFaces.begin(),
                                                  uniqueFaces.end());
        std::vector<uint32> indices;
        indices.reserve(oldIndices.size() +
                        uniqueFaces.size() * (3u + 18u * segments));
        std::vector<MeshFaceMaterial> newFaceMaterials;
        newFaceMaterials.reserve(
            faceCount - uniqueFaces.size() +
            uniqueFaces.size() * (1u + 6u * segments));
        for (size_t f = 0; f < faceCount; ++f) {
            if (selected.count(static_cast<uint32>(f)) != 0) continue;
            indices.push_back(oldIndices[f * 3]);
            indices.push_back(oldIndices[f * 3 + 1]);
            indices.push_back(oldIndices[f * 3 + 2]);
            newFaceMaterials.push_back(oldFaceMaterials[f]);
        }
        constexpr float kHalfPi = 1.5707963267948966f;
        std::vector<Vertex3D> vertices = oldVertices;
        for (size_t i = 0; i < uniqueFaces.size(); ++i) {
            const uint32 face = uniqueFaces[i];
            const uint32 corners[3] = {oldIndices[face * 3],
                                       oldIndices[face * 3 + 1],
                                       oldIndices[face * 3 + 2]};
            const Vec3& pa = oldVertices[corners[0]].position;
            const Vec3& pb = oldVertices[corners[1]].position;
            const Vec3& pc = oldVertices[corners[2]].position;
            const Vec3 outerPos[3] = {pa, pb, pc};
            const Vec3 centroid((pa.x + pb.x + pc.x) / 3.0f,
                                (pa.y + pb.y + pc.y) / 3.0f,
                                (pa.z + pb.z + pc.z) / 3.0f);
            const Vec3& normal = normals[i];
            Vec3 innerPos[3];
            for (int k = 0; k < 3; ++k) {
                const Vec3& p = outerPos[k];
                innerPos[k] = Vec3(
                    p.x + (centroid.x - p.x) * insetFraction + normal.x * depth,
                    p.y + (centroid.y - p.y) * insetFraction + normal.y * depth,
                    p.z + (centroid.z - p.z) * insetFraction + normal.z * depth);
            }
            std::vector<std::array<uint32, 3>> rings;
            rings.reserve(segments);
            for (uint32 ring = 1; ring <= segments; ++ring) {
                const uint32 base = static_cast<uint32>(vertices.size());
                const float t = static_cast<float>(ring) /
                                static_cast<float>(segments);
                const float insetScale =
                    ring == segments ? 1.0f : std::sin(t * kHalfPi);
                const float depthScale =
                    ring == segments ? 1.0f : 1.0f - std::cos(t * kHalfPi);
                for (int k = 0; k < 3; ++k) {
                    Vertex3D nv = oldVertices[corners[k]];
                    const Vec3& p = outerPos[k];
                    if (ring == segments) {
                        const Vec3& q = innerPos[k];
                        nv.position = q;
                    } else {
                        nv.position.x =
                            p.x + (centroid.x - p.x) * insetFraction * insetScale +
                            normal.x * depth * depthScale;
                        nv.position.y =
                            p.y + (centroid.y - p.y) * insetFraction * insetScale +
                            normal.y * depth * depthScale;
                        nv.position.z =
                            p.z + (centroid.z - p.z) * insetFraction * insetScale +
                            normal.z * depth * depthScale;
                    }
                    vertices.push_back(nv);
                }
                rings.push_back({base, base + 1, base + 2});
            }
            const auto& cap = rings.back();
            indices.push_back(cap[0]);
            indices.push_back(cap[1]);
            indices.push_back(cap[2]);
            const auto addSide = [&](uint32 x, uint32 y, uint32 nx,
                                     uint32 ny) {
                indices.push_back(x);
                indices.push_back(y);
                indices.push_back(ny);
                indices.push_back(x);
                indices.push_back(ny);
                indices.push_back(nx);
            };
            std::array<uint32, 3> prev = {corners[0], corners[1], corners[2]};
            for (const auto& ring : rings) {
                addSide(prev[0], prev[1], ring[0], ring[1]);
                addSide(prev[1], prev[2], ring[1], ring[2]);
                addSide(prev[2], prev[0], ring[2], ring[0]);
                prev = ring;
            }
            AppendFaceMaterials(newFaceMaterials, oldFaceMaterials[face],
                                1u + 6u * segments);
        }
        mesh.SetVertices(std::move(vertices));
        mesh.SetIndices(std::move(indices));
        mesh.SetSpans(hadSpans
                          ? RebuildMeshSpansFromFaceMaterials(newFaceMaterials, oldSpans)
                          : std::vector<MeshSpan>{});
        return true;
    }

    inline bool SplitMeshEdges(
        Mesh& mesh, const std::vector<std::pair<uint32, uint32>>& edges) {
        if (edges.empty() || !ValidateMeshIndices(mesh)) return false;
        const auto& oldVertices = mesh.GetVertices();
        const auto& oldIndices = mesh.GetIndices();
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const auto oldFaceMaterials = CaptureMeshFaceMaterials(mesh);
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
        std::vector<MeshFaceMaterial> newFaceMaterials;
        newFaceMaterials.reserve(oldIndices.size() / 3 * 2 + plan.size());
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
            const MeshFaceMaterial faceMaterial = oldFaceMaterials[f];
            const auto tri = [&](uint32 x, uint32 y, uint32 z) {
                newIndices.push_back(x);
                newIndices.push_back(y);
                newIndices.push_back(z);
                newFaceMaterials.push_back(faceMaterial);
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
        mesh.SetSpans(hadSpans
                          ? RebuildMeshSpansFromFaceMaterials(newFaceMaterials, oldSpans)
                          : std::vector<MeshSpan>{});
        return true;
    }

    /// Loop cut: walks the edge loop through the seed edge (raw index
    /// topology, matching managed MeshTopology.FindEdgeLoop) and splits every
    /// edge on it in one all-or-nothing transaction.
    inline bool LoopCutMeshEdges(Mesh& mesh, uint32 seedA, uint32 seedB) {
        if (!ValidateMeshIndices(mesh)) return false;
        const size_t vertexCount = mesh.GetVertices().size();
        if (seedA == seedB || seedA >= vertexCount || seedB >= vertexCount)
            return false;
        const auto loop = FindMeshEdgeLoop(mesh, seedA, seedB);
        if (loop.empty()) return false;
        return SplitMeshEdges(mesh, loop);
    }

    /// Applies a 4x4 transform to the selected vertices only: positions are
    /// transformed, normals by the inverse-transpose (renormalised), tangent
    /// xyz likewise. Non-finite matrices or indices reject. All-or-nothing.
    inline bool TransformMeshVertices(Mesh& mesh,
                                      const std::vector<uint32>& vertices,
                                      const Mat4& transform) {
        if (vertices.empty() || !ValidateMeshIndices(mesh)) return false;
        const std::vector<Vertex3D> oldVertices = mesh.GetVertices();
        for (float value : transform.data) {
            if (!std::isfinite(value)) return false;
        }
        std::vector<uint32> selected;
        for (uint32 v : vertices) {
            if (v >= oldVertices.size()) return false;
            if (std::find(selected.begin(), selected.end(), v) ==
                selected.end())
                selected.push_back(v);
        }
        std::vector<Vertex3D> verticesOut = oldVertices;
        const auto& m = transform.data;
        // Column-major: element (row, col) is data[col * 4 + row]. The 3x3
        // linear part and its cofactor matrix (= det * inverse-transpose)
        // transform positions and normals respectively.
        const float a = m[0], b = m[4], c = m[8];
        const float d = m[1], e = m[5], f = m[9];
        const float g = m[2], h = m[6], i = m[10];
        const float det = a * (e * i - f * h) - b * (d * i - f * g) +
                          c * (d * h - e * g);
        if (!std::isfinite(det) || std::fabs(det) < 1e-12f) return false;
        const float c00 = e * i - f * h;
        const float c01 = -(b * i - c * h);
        const float c02 = b * f - c * e;
        const float c10 = -(d * i - f * g);
        const float c11 = a * i - c * g;
        const float c12 = -(a * f - c * d);
        const float c20 = d * h - e * g;
        const float c21 = -(a * h - b * g);
        const float c22 = a * e - b * d;
        const float invDet = 1.0f / det;
        for (uint32 index : selected) {
            Vertex3D& v = verticesOut[index];
            const float x = v.position.x, y = v.position.y, z = v.position.z;
            v.position = Vec3(a * x + b * y + c * z + m[12],
                              d * x + e * y + f * z + m[13],
                              g * x + h * y + i * z + m[14]);
            const float nx = v.normal.x, ny = v.normal.y, nz = v.normal.z;
            v.normal = Vec3((c00 * nx + c01 * ny + c02 * nz) * invDet,
                            (c10 * nx + c11 * ny + c12 * nz) * invDet,
                            (c20 * nx + c21 * ny + c22 * nz) * invDet);
            const float length = std::sqrt(v.normal.x * v.normal.x +
                                          v.normal.y * v.normal.y +
                                          v.normal.z * v.normal.z);
            if (length > 1e-8f) {
                v.normal.x /= length;
                v.normal.y /= length;
                v.normal.z /= length;
            }
            const float tx = v.tangent.x, ty = v.tangent.y, tz = v.tangent.z;
            v.tangent.x = c00 * tx + c01 * ty + c02 * tz;
            v.tangent.y = c10 * tx + c11 * ty + c12 * tz;
            v.tangent.z = c20 * tx + c21 * ty + c22 * tz;
        }
        mesh.SetVertices(std::move(verticesOut));
        return true;
    }

    /// Recomputes every vertex normal from its incident faces
    /// (area-weighted triangle normals, then normalised). Vertices without a
    /// usable contribution keep their previous normal. All-or-nothing.
    inline bool RecalculateMeshNormals(Mesh& mesh) {
        if (!ValidateMeshIndices(mesh)) return false;
        const std::vector<Vertex3D> vertices = mesh.GetVertices();
        const std::vector<uint32> indices = mesh.GetIndices();
        if (indices.empty()) return false;
        std::vector<Vec3> accumulated(vertices.size(), Vec3(0.0f, 0.0f, 0.0f));
        for (size_t face = 0; face + 2 < indices.size(); face += 3) {
            const uint32 a = indices[face];
            const uint32 b = indices[face + 1];
            const uint32 c = indices[face + 2];
            const Vec3& pa = vertices[a].position;
            const Vec3& pb = vertices[b].position;
            const Vec3& pc = vertices[c].position;
            const float ux = pb.x - pa.x, uy = pb.y - pa.y, uz = pb.z - pa.z;
            const float vx = pc.x - pa.x, vy = pc.y - pa.y, vz = pc.z - pa.z;
            const Vec3 normal(uy * vz - uz * vy, uz * vx - ux * vz,
                              ux * vy - uy * vx);
            for (uint32 index : {a, b, c}) {
                accumulated[index].x += normal.x;
                accumulated[index].y += normal.y;
                accumulated[index].z += normal.z;
            }
        }
        std::vector<Vertex3D> updated = vertices;
        for (size_t v = 0; v < updated.size(); ++v) {
            const Vec3& sum = accumulated[v];
            const float length =
                std::sqrt(sum.x * sum.x + sum.y * sum.y + sum.z * sum.z);
            if (length <= 1e-8f) continue; // keep the previous normal
            updated[v].normal = Vec3(sum.x / length, sum.y / length,
                                     sum.z / length);
        }
        mesh.SetVertices(std::move(updated));
        return true;
    }

    /// Makes face winding consistent across each connected manifold shell and
    /// orients closed shells outward (positive signed volume), then
    /// recalculates vertex normals from the corrected winding. Open shells
    /// keep the seed face orientation while making all adjacent faces
    /// consistent. Rejects invalid meshes, non-finite positions, degenerate
    /// faces, non-manifold edges (>2 incident faces) and non-orientable
    /// conflicts without modifying the mesh; @p outFlippedFaces optionally
    /// reports how many faces were reversed. Idempotent on already-correct
    /// meshes.
    inline bool RecalculateMeshFacesOutside(Mesh& mesh,
                                            size_t* outFlippedFaces = nullptr) {
        if (!ValidateMeshIndices(mesh)) return false;
        const std::vector<Vertex3D>& vertices = mesh.GetVertices();
        const std::vector<uint32>& indices = mesh.GetIndices();
        const size_t faceCount = indices.size() / 3u;
        if (faceCount == 0u) return false;
        for (const Vertex3D& vertex : vertices) {
            if (!IsFiniteVec3(vertex.position)) return false;
        }
        const auto edgeKey = [](uint32 u, uint32 v) -> uint64 {
            return (static_cast<uint64>((std::min)(u, v)) << 32) |
                   static_cast<uint64>((std::max)(u, v));
        };
        struct EdgeIncident {
            uint32 face = 0;
            bool forward = false;
        };
        std::map<uint64, std::vector<EdgeIncident>> edges;
        for (size_t face = 0; face < faceCount; ++face) {
            const uint32 a = indices[face * 3 + 0];
            const uint32 b = indices[face * 3 + 1];
            const uint32 c = indices[face * 3 + 2];
            if (a == b || b == c || a == c) return false;
            const Vec3& pa = vertices[a].position;
            const Vec3& pb = vertices[b].position;
            const Vec3& pc = vertices[c].position;
            const Vec3 ab(pb.x - pa.x, pb.y - pa.y, pb.z - pa.z);
            const Vec3 ac(pc.x - pa.x, pc.y - pa.y, pc.z - pa.z);
            const Vec3 cross = Vec3::Cross(ab, ac);
            if (!IsFiniteVec3(cross) || Vec3::Length(cross) <= 1e-12f)
                return false;
            const uint32 tri[3] = {a, b, c};
            for (uint32 e = 0; e < 3u; ++e) {
                const uint32 u = tri[e];
                const uint32 v = tri[(e + 1u) % 3u];
                EdgeIncident incident;
                incident.face = static_cast<uint32>(face);
                incident.forward = u < v;
                edges[edgeKey(u, v)].push_back(incident);
            }
        }
        std::vector<std::vector<std::pair<uint32, bool>>> adjacency(faceCount);
        for (const auto& entry : edges) {
            if (entry.second.size() > 2u) return false;
            if (entry.second.size() == 2u) {
                const uint32 f0 = entry.second[0].face;
                const uint32 f1 = entry.second[1].face;
                const bool sameDirection =
                    entry.second[0].forward == entry.second[1].forward;
                adjacency[f0].push_back({f1, sameDirection});
                adjacency[f1].push_back({f0, sameDirection});
            }
        }
        std::vector<int> flip(faceCount, -1);
        std::vector<uint32> queue;
        queue.reserve(faceCount);
        std::vector<uint32> component;
        size_t flippedCount = 0;
        for (size_t start = 0; start < faceCount; ++start) {
            if (flip[start] != -1) continue;
            component.clear();
            queue.clear();
            flip[start] = 0;
            queue.push_back(static_cast<uint32>(start));
            size_t head = 0;
            while (head < queue.size()) {
                const uint32 current = queue[head++];
                component.push_back(current);
                for (const auto& link : adjacency[current]) {
                    const uint32 neighbor = link.first;
                    const int expected =
                        flip[current] ^ (link.second ? 1 : 0);
                    if (flip[neighbor] == -1) {
                        flip[neighbor] = expected;
                        queue.push_back(neighbor);
                    } else if (flip[neighbor] != expected) {
                        return false; // non-orientable surface
                    }
                }
            }
            bool closed = true;
            for (uint32 face : component) {
                const uint32 a = indices[face * 3 + 0];
                const uint32 b = indices[face * 3 + 1];
                const uint32 c = indices[face * 3 + 2];
                const uint64 keys[3] = {edgeKey(a, b), edgeKey(b, c),
                                        edgeKey(c, a)};
                for (uint64 key : keys) {
                    const auto it = edges.find(key);
                    if (it == edges.end() || it->second.size() != 2u) {
                        closed = false;
                        break;
                    }
                }
                if (!closed) break;
            }
            if (closed) {
                double sixVolume = 0.0;
                for (uint32 face : component) {
                    uint32 a = indices[face * 3 + 0];
                    uint32 b = indices[face * 3 + 1];
                    uint32 c = indices[face * 3 + 2];
                    if (flip[face] != 0) std::swap(b, c);
                    const Vec3& p0 = vertices[a].position;
                    const Vec3& p1 = vertices[b].position;
                    const Vec3& p2 = vertices[c].position;
                    const double cx = static_cast<double>(p1.y) * p2.z -
                                      static_cast<double>(p1.z) * p2.y;
                    const double cy = static_cast<double>(p1.z) * p2.x -
                                      static_cast<double>(p1.x) * p2.z;
                    const double cz = static_cast<double>(p1.x) * p2.y -
                                      static_cast<double>(p1.y) * p2.x;
                    sixVolume += static_cast<double>(p0.x) * cx +
                                 static_cast<double>(p0.y) * cy +
                                 static_cast<double>(p0.z) * cz;
                }
                if (!std::isfinite(sixVolume)) return false;
                if (sixVolume < -1e-9) {
                    for (uint32 face : component)
                        flip[face] = flip[face] ^ 1;
                }
            }
            for (uint32 face : component)
                if (flip[face] != 0) ++flippedCount;
        }
        std::vector<uint32> updated = indices;
        for (size_t face = 0; face < faceCount; ++face) {
            if (flip[face] != 0)
                std::swap(updated[face * 3 + 1], updated[face * 3 + 2]);
        }
        Mesh working = mesh;
        working.SetIndices(std::move(updated));
        if (!RecalculateMeshNormals(working)) return false;
        if (!ValidateMeshIndices(working)) return false;
        mesh = std::move(working);
        if (outFlippedFaces) *outFlippedFaces = flippedCount;
        return true;
    }

    /// Snaps the selected vertices to a uniform grid: each position component
    /// is rounded to the nearest multiple of @p grid. Non-finite or
    /// non-positive grid, empty selection or out-of-range indices reject.
    /// All-or-nothing.
    inline bool SnapMeshVerticesToGrid(Mesh& mesh,
                                       const std::vector<uint32>& vertices,
                                       float grid) {
        if (vertices.empty() || !std::isfinite(grid) || grid <= 0.0f ||
            !ValidateMeshIndices(mesh))
            return false;
        std::vector<Vertex3D> verticesOut = mesh.GetVertices();
        std::vector<uint32> selected;
        for (uint32 v : vertices) {
            if (v >= verticesOut.size()) return false;
            if (std::find(selected.begin(), selected.end(), v) ==
                selected.end())
                selected.push_back(v);
        }
        const auto snap = [grid](float value) {
            return std::round(value / grid) * grid;
        };
        for (uint32 index : selected) {
            Vertex3D& v = verticesOut[index];
            v.position.x = snap(v.position.x);
            v.position.y = snap(v.position.y);
            v.position.z = snap(v.position.z);
        }
        mesh.SetVertices(std::move(verticesOut));
        return true;
    }

    /// Rotation about the Z axis through @p center (column-major Mat4).
    /// Rejects non-finite angles/centers.
    inline bool MakeRotationAroundZ(const Vec3& center, float degrees,
                                    Mat4& out) {
        if (!std::isfinite(degrees) || !IsFiniteVec3(center)) return false;
        const float radians = degrees * 3.14159265358979323846f / 180.0f;
        const float c = std::cos(radians);
        const float s = std::sin(radians);
        out = Mat4{};
        out.data[0] = c;
        out.data[1] = s;
        out.data[4] = -s;
        out.data[5] = c;
        out.data[12] = center.x - c * center.x + s * center.y;
        out.data[13] = center.y - s * center.x - c * center.y;
        return true;
    }

    /// Uniform scale by @p factor about @p center (column-major Mat4).
    /// Rejects non-finite factors/centers and a non-positive factor.
    inline bool MakeScaleAbout(const Vec3& center, float factor, Mat4& out) {
        if (!std::isfinite(factor) || factor <= 0.0f || !IsFiniteVec3(center))
            return false;
        out = Mat4{};
        out.data[0] = factor;
        out.data[5] = factor;
        out.data[10] = factor;
        out.data[12] = center.x * (1.0f - factor);
        out.data[13] = center.y * (1.0f - factor);
        out.data[14] = center.z * (1.0f - factor);
        return true;
    }

    /// Rotation around X (0), Y (1) or Z (2) through @p pivot. Rejects
    /// non-finite values and invalid axes.
    inline bool MakeRotationAroundAxis(const Vec3& pivot, int axis,
                                       float degrees, Mat4& out) {
        if (!std::isfinite(degrees) || !IsFiniteVec3(pivot) || axis < 0 ||
            axis > 2)
            return false;
        const float radians = degrees * 3.14159265358979323846f / 180.0f;
        const float c = std::cos(radians);
        const float s = std::sin(radians);
        out = Mat4{};
        if (axis == 0) {
            out.data[5] = c;
            out.data[6] = s;
            out.data[9] = -s;
            out.data[10] = c;
            out.data[13] = pivot.y - c * pivot.y + s * pivot.z;
            out.data[14] = pivot.z - s * pivot.y - c * pivot.z;
        } else if (axis == 1) {
            out.data[0] = c;
            out.data[2] = -s;
            out.data[8] = s;
            out.data[10] = c;
            out.data[12] = pivot.x - c * pivot.x - s * pivot.z;
            out.data[14] = pivot.z + s * pivot.x - c * pivot.z;
        } else {
            out.data[0] = c;
            out.data[1] = s;
            out.data[4] = -s;
            out.data[5] = c;
            out.data[12] = pivot.x - c * pivot.x + s * pivot.y;
            out.data[13] = pivot.y - s * pivot.x - c * pivot.y;
        }
        return true;
    }

    /// Uniform scale (@p axis == -1) or single-axis scale (0=X,1=Y,2=Z)
    /// about @p pivot. Rejects non-positive/non-finite factors or axes.
    inline bool MakeScaleAboutAxis(const Vec3& pivot, float factor, int axis,
                                   Mat4& out) {
        if (!std::isfinite(factor) || factor <= 0.0f || !IsFiniteVec3(pivot) ||
            axis < -1 || axis > 2)
            return false;
        if (axis == -1) return MakeScaleAbout(pivot, factor, out);
        out = Mat4{};
        out.data[axis * 5] = factor;
        if (axis == 0) out.data[12] = pivot.x * (1.0f - factor);
        if (axis == 1) out.data[13] = pivot.y * (1.0f - factor);
        if (axis == 2) out.data[14] = pivot.z * (1.0f - factor);
        return true;
    }

    /// Pulls selected vertices toward a sphere centered at their centroid
    /// with radius equal to the maximum selected distance. @p factor is in
    /// (0,1]; 1 places every vertex on the sphere, smaller values blend
    /// smoothly. All-or-nothing.
    inline bool ToSphereMeshVertices(Mesh& mesh,
                                     const std::vector<uint32>& vertices,
                                     float factor) {
        if (!ValidateMeshIndices(mesh) || vertices.empty() ||
            !std::isfinite(factor) || factor <= 0.0f || factor > 1.0f)
            return false;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        std::vector<uint32> selected;
        for (uint32 v : vertices) {
            if (v >= oldVertices.size()) return false;
            if (!IsFiniteVec3(oldVertices[v].position)) return false;
            if (std::find(selected.begin(), selected.end(), v) ==
                selected.end())
                selected.push_back(v);
        }
        if (selected.empty()) return false;
        Vec3 center(0.0f, 0.0f, 0.0f);
        for (uint32 v : selected) {
            center.x += oldVertices[v].position.x;
            center.y += oldVertices[v].position.y;
            center.z += oldVertices[v].position.z;
        }
        const float inv = 1.0f / static_cast<float>(selected.size());
        center.x *= inv;
        center.y *= inv;
        center.z *= inv;
        float maxDistance = 0.0f;
        for (uint32 v : selected) {
            const Vec3 delta(oldVertices[v].position.x - center.x,
                             oldVertices[v].position.y - center.y,
                             oldVertices[v].position.z - center.z);
            maxDistance = (std::max)(maxDistance, Vec3::Length(delta));
        }
        if (!std::isfinite(maxDistance) || maxDistance <= 1e-8f) return false;
        std::vector<Vertex3D> updated = oldVertices;
        for (uint32 v : selected) {
            Vec3 delta(updated[v].position.x - center.x,
                       updated[v].position.y - center.y,
                       updated[v].position.z - center.z);
            const float distance = Vec3::Length(delta);
            Vec3 direction(0.0f, 1.0f, 0.0f);
            if (distance > 1e-8f)
                direction = Vec3(delta.x / distance, delta.y / distance,
                                 delta.z / distance);
            const float targetDistance =
                distance + (maxDistance - distance) * factor;
            updated[v].position.x = center.x + direction.x * targetDistance;
            updated[v].position.y = center.y + direction.y * targetDistance;
            updated[v].position.z = center.z + direction.z * targetDistance;
            if (!IsFiniteVec3(updated[v].position)) return false;
        }
        Mesh result = mesh;
        result.SetVertices(std::move(updated));
        mesh = std::move(result);
        return true;
    }

    /// Merges the selected vertices into one at their centroid ("merge at
    /// center"): the first selected vertex survives with the averaged
    /// position, every other selected vertex is remapped onto it, degenerate
    /// triangles are dropped, vertices are compacted and spans rebuilt.
    /// Requires at least two distinct valid vertices; all-or-nothing.
    inline bool MergeMeshVerticesAtCenter(Mesh& mesh,
                                          const std::vector<uint32>& vertices) {
        if (!ValidateMeshIndices(mesh)) return false;
        const std::vector<Vertex3D> oldVertices = mesh.GetVertices();
        std::vector<uint32> selected;
        for (uint32 v : vertices) {
            if (v >= oldVertices.size()) return false;
            if (std::find(selected.begin(), selected.end(), v) ==
                selected.end())
                selected.push_back(v);
        }
        if (selected.size() < 2) return false;
        Vec3 center(0.0f, 0.0f, 0.0f);
        for (uint32 v : selected) {
            center.x += oldVertices[v].position.x;
            center.y += oldVertices[v].position.y;
            center.z += oldVertices[v].position.z;
        }
        const float inv = 1.0f / static_cast<float>(selected.size());
        center.x *= inv;
        center.y *= inv;
        center.z *= inv;

        std::vector<Vertex3D> updated = oldVertices;
        const uint32 survivor = selected.front();
        updated[survivor].position = center;
        std::unordered_map<uint32, uint32> remap;
        for (size_t i = 1; i < selected.size(); ++i)
            remap[selected[i]] = survivor;

        mesh.SetVertices(std::move(updated));
        ApplyMeshVertexRemap(mesh, remap);
        return true;
    }

    /// Applies a UV-space transform to every referenced vertex: uv' = uv *
    /// @p scale + @p offset. Non-finite values or a zero/negative scale
    /// reject; empty index lists reject. All-or-nothing.
    inline bool TransformMeshUvs(Mesh& mesh, const Vec2& offset, float scale) {
        if (!ValidateMeshIndices(mesh) || !std::isfinite(offset.x) ||
            !std::isfinite(offset.y) || !std::isfinite(scale) || scale <= 0.0f)
            return false;
        const std::vector<uint32> indices = mesh.GetIndices();
        if (indices.empty()) return false;
        std::vector<Vertex3D> vertices = mesh.GetVertices();
        std::vector<bool> visited(vertices.size(), false);
        for (uint32 index : indices) {
            if (visited[index]) continue; // shared vertices transform once
            visited[index] = true;
            Vec2& uv = vertices[index].texCoord;
            uv = Vec2(uv.x * scale + offset.x, uv.y * scale + offset.y);
        }
        mesh.SetVertices(std::move(vertices));
        return true;
    }

    /// Inset: shrinks every selected face toward its centroid by
    /// @p fraction (strictly between 0 and 1), keeping the surrounding rim.
    /// This is the depth-less bevel, exposed as its own named operation.
    inline bool InsetMeshFaces(Mesh& mesh, const std::vector<uint32>& faces,
                               float fraction) {
        if (!std::isfinite(fraction) || fraction <= 0.0f || fraction >= 1.0f)
            return false;
        return BevelMeshFaces(mesh, faces, fraction, 0.0f, 1u);
    }

    /// Mirrors the selected vertices across the origin plane perpendicular to
    /// @p axis (0=X, 1=Y, 2=Z): the coordinate is negated together with the
    /// matching normal component, and any face whose three corners are all
    /// mirrored has its winding reversed so it keeps facing outward.
    /// All-or-nothing.
    inline bool MirrorMeshVertices(Mesh& mesh,
                                   const std::vector<uint32>& vertices,
                                   int axis) {
        if (axis < 0 || axis > 2 || !ValidateMeshIndices(mesh)) return false;
        const std::vector<Vertex3D> oldVertices = mesh.GetVertices();
        std::vector<uint32> selected;
        for (uint32 v : vertices) {
            if (v >= oldVertices.size()) return false;
            if (std::find(selected.begin(), selected.end(), v) ==
                selected.end())
                selected.push_back(v);
        }
        if (selected.empty()) return false;
        std::vector<Vertex3D> updated = oldVertices;
        std::vector<bool> mirrored(updated.size(), false);
        for (uint32 index : selected) {
            mirrored[index] = true;
            Vertex3D& v = updated[index];
            if (axis == 0) {
                v.position.x = -v.position.x;
                v.normal.x = -v.normal.x;
            } else if (axis == 1) {
                v.position.y = -v.position.y;
                v.normal.y = -v.normal.y;
            } else {
                v.position.z = -v.position.z;
                v.normal.z = -v.normal.z;
            }
        }
        std::vector<uint32> indices = mesh.GetIndices();
        for (size_t face = 0; face + 2 < indices.size(); face += 3) {
            if (mirrored[indices[face]] && mirrored[indices[face + 1]] &&
                mirrored[indices[face + 2]])
                std::swap(indices[face + 1], indices[face + 2]);
        }
        mesh.SetVertices(std::move(updated));
        mesh.SetIndices(std::move(indices));
        return true;
    }

    /// Symmetrizes across the plane perpendicular to @p axis: faces fully on
    /// the kept side survive, their vertices are mirrored and the mirrored
    /// faces appended with reversed winding. Vertices within @p epsilon of
    /// the plane snap to it and are shared, keeping both halves welded.
    /// All-or-nothing.
    inline bool SymmetrizeMesh(Mesh& mesh, int axis, bool keepPositive = true,
                               float epsilon = 1e-4f) {
        if (axis < 0 || axis > 2 || !std::isfinite(epsilon) || epsilon <= 0.0f ||
            !ValidateMeshIndices(mesh))
            return false;
        const std::vector<uint32> oldIndices = mesh.GetIndices();
        if (oldIndices.empty()) return false;
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);
        const auto coord = [axis](const Vertex3D& v) {
            return axis == 0 ? v.position.x
                             : (axis == 1 ? v.position.y : v.position.z);
        };
        const float sign = keepPositive ? 1.0f : -1.0f;
        std::vector<Vertex3D> vertices = mesh.GetVertices();
        for (Vertex3D& v : vertices) {
            if (std::fabs(coord(v)) > epsilon) continue;
            if (axis == 0) v.position.x = 0.0f;
            else if (axis == 1) v.position.y = 0.0f;
            else v.position.z = 0.0f;
        }
        std::vector<uint32> keptIndices;
        std::vector<MeshFaceMaterial> keptMaterials;
        for (size_t face = 0; face + 2 < oldIndices.size(); face += 3) {
            bool keep = true;
            for (int corner = 0; corner < 3; ++corner) {
                if (coord(vertices[oldIndices[face + corner]]) * sign < -epsilon)
                    keep = false;
            }
            if (!keep) continue;
            keptIndices.push_back(oldIndices[face]);
            keptIndices.push_back(oldIndices[face + 1]);
            keptIndices.push_back(oldIndices[face + 2]);
            keptMaterials.push_back(face / 3 < oldFaceMaterials.size()
                                        ? oldFaceMaterials[face / 3]
                                        : MeshFaceMaterial{});
        }
        if (keptIndices.empty()) return false;

        std::unordered_map<uint32, uint32> mirror;
        for (uint32 index : keptIndices) {
            if (mirror.count(index)) continue;
            Vertex3D v = vertices[index];
            if (std::fabs(coord(v)) <= epsilon) {
                mirror[index] = index; // on the plane: shared
                continue;
            }
            if (axis == 0) {
                v.position.x = -v.position.x;
                v.normal.x = -v.normal.x;
            } else if (axis == 1) {
                v.position.y = -v.position.y;
                v.normal.y = -v.normal.y;
            } else {
                v.position.z = -v.position.z;
                v.normal.z = -v.normal.z;
            }
            mirror[index] = static_cast<uint32>(vertices.size());
            vertices.push_back(v);
        }

        std::vector<uint32> indices = keptIndices;
        std::vector<MeshFaceMaterial> faceMaterials = keptMaterials;
        for (size_t face = 0; face + 2 < keptIndices.size(); face += 3) {
            indices.push_back(mirror[keptIndices[face]]);
            indices.push_back(mirror[keptIndices[face + 2]]);
            indices.push_back(mirror[keptIndices[face + 1]]);
            faceMaterials.push_back(keptMaterials[face / 3]);
        }
        mesh.SetVertices(std::move(vertices));
        mesh.SetIndices(std::move(indices));
        mesh.SetSpans(hadSpans ? RebuildMeshSpansFromFaceMaterials(faceMaterials,
                                                                  oldSpans)
                              : std::vector<MeshSpan>{});
        // Drop the vertices of the discarded half (now unreferenced).
        ApplyMeshVertexRemap(mesh, {});
        return true;
    }

    /// Per-face UV unwrap with packing: every face is projected onto the
    /// plane perpendicular to its dominant normal axis, normalised into its
    /// own unit square, and packed into a ceil(sqrt(faceCount)) grid with
    /// @p padding (fraction of a cell, 0..<0.5). Each face receives its own
    /// three vertices, so no UVs are shared across seams; all UVs land in
    /// [0,1]. Face materials are preserved through rebuilt spans.
    /// All-or-nothing.
    inline bool UnwrapMeshUvs(Mesh& mesh, float padding = 0.01f) {
        if (!ValidateMeshIndices(mesh) || !std::isfinite(padding) ||
            padding < 0.0f || padding >= 0.5f)
            return false;
        const std::vector<Vertex3D> oldVertices = mesh.GetVertices();
        const std::vector<uint32> oldIndices = mesh.GetIndices();
        if (oldIndices.empty()) return false;
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);

        const size_t faceCount = oldIndices.size() / 3;
        const size_t columns = static_cast<size_t>(std::ceil(
            std::sqrt(static_cast<double>(faceCount))));
        const size_t rows = (faceCount + columns - 1) / columns;
        const float cellWidth = 1.0f / static_cast<float>(columns);
        const float cellHeight = 1.0f / static_cast<float>(rows);

        std::vector<Vertex3D> vertices;
        std::vector<uint32> indices;
        std::vector<MeshFaceMaterial> faceMaterials;
        vertices.reserve(faceCount * 3);
        indices.reserve(faceCount * 3);
        faceMaterials.reserve(faceCount);
        for (size_t face = 0; face < faceCount; ++face) {
            const Vertex3D* corners[3] = {
                &oldVertices[oldIndices[face * 3]],
                &oldVertices[oldIndices[face * 3 + 1]],
                &oldVertices[oldIndices[face * 3 + 2]]};
            const Vec3& pa = corners[0]->position;
            const Vec3& pb = corners[1]->position;
            const Vec3& pc = corners[2]->position;
            const float ux = pb.x - pa.x, uy = pb.y - pa.y, uz = pb.z - pa.z;
            const float vx = pc.x - pa.x, vy = pc.y - pa.y, vz = pc.z - pa.z;
            const float nx = uy * vz - uz * vy;
            const float ny = uz * vx - ux * vz;
            const float nz = ux * vy - uy * vx;
            const float ax = std::fabs(nx), ay = std::fabs(ny),
                        az = std::fabs(nz);
            int axis = 2;
            if (ax >= ay && ax >= az) axis = 0;
            else if (ay >= ax && ay >= az) axis = 1;
            const auto project = [axis](const Vec3& p) {
                return axis == 0 ? Vec2(p.z, p.y)
                                 : (axis == 1 ? Vec2(p.x, p.z) : Vec2(p.x, p.y));
            };
            Vec2 projected[3] = {project(pa), project(pb), project(pc)};
            float minX = projected[0].x, maxX = projected[0].x;
            float minY = projected[0].y, maxY = projected[0].y;
            for (int i = 1; i < 3; ++i) {
                minX = (std::min)(minX, projected[i].x);
                maxX = (std::max)(maxX, projected[i].x);
                minY = (std::min)(minY, projected[i].y);
                maxY = (std::max)(maxY, projected[i].y);
            }
            const float spanX = (std::max)(maxX - minX, 1e-6f);
            const float spanY = (std::max)(maxY - minY, 1e-6f);
            const size_t column = face % columns;
            const size_t row = face / columns;
            const float originU =
                static_cast<float>(column) * cellWidth + padding * cellWidth;
            const float originV =
                static_cast<float>(row) * cellHeight + padding * cellHeight;
            const float usableW = cellWidth * (1.0f - 2.0f * padding);
            const float usableH = cellHeight * (1.0f - 2.0f * padding);
            for (int i = 0; i < 3; ++i) {
                Vertex3D v = *corners[i];
                v.texCoord =
                    Vec2(originU + (projected[i].x - minX) / spanX * usableW,
                         originV + (projected[i].y - minY) / spanY * usableH);
                indices.push_back(static_cast<uint32>(vertices.size()));
                vertices.push_back(v);
            }
            faceMaterials.push_back(face < oldFaceMaterials.size()
                                        ? oldFaceMaterials[face]
                                        : MeshFaceMaterial{});
        }

        mesh.SetVertices(std::move(vertices));
        mesh.SetIndices(std::move(indices));
        mesh.SetVertexFlags({});
        mesh.SetSpans(hadSpans ? RebuildMeshSpansFromFaceMaterials(faceMaterials,
                                                                  oldSpans)
                              : std::vector<MeshSpan>{});
        return true;
    }

    /// Connects three selected vertices into a new triangle (the triangle-mesh
    /// form of the editor's "make face"). Requires exactly three distinct valid
    /// vertices; collinear vertices and an already existing identical face are
    /// rejected. The new face carries no material span.
    inline bool ConnectMeshVertices(Mesh& mesh,
                                    const std::vector<uint32>& vertices) {
        if (!ValidateMeshIndices(mesh)) return false;
        std::vector<uint32> unique;
        for (uint32 v : vertices) {
            if (v >= mesh.GetVertexCount()) return false;
            if (std::find(unique.begin(), unique.end(), v) == unique.end())
                unique.push_back(v);
        }
        if (unique.size() != 3) return false;
        const auto& all = mesh.GetVertices();
        const Vec3& a = all[unique[0]].position;
        const Vec3& b = all[unique[1]].position;
        const Vec3& c = all[unique[2]].position;
        const float ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
        const float vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
        const float nx = uy * vz - uz * vy;
        const float ny = uz * vx - ux * vz;
        const float nz = ux * vy - uy * vx;
        if (nx * nx + ny * ny + nz * nz <= 1e-12f) return false; // collinear

        std::vector<uint32> indices = mesh.GetIndices();
        const auto sameSet = [&unique](uint32 x, uint32 y, uint32 z) {
            uint32 corners[3] = {x, y, z};
            for (uint32 candidate : unique) {
                bool found = false;
                for (int i = 0; i < 3; ++i) {
                    if (corners[i] == candidate) {
                        corners[i] = 0xFFFFFFFFu;
                        found = true;
                        break;
                    }
                }
                if (!found) return false;
            }
            return true;
        };
        for (size_t face = 0; face + 2 < indices.size(); face += 3) {
            if (sameSet(indices[face], indices[face + 1], indices[face + 2]))
                return false; // face already exists
        }
        indices.push_back(unique[0]);
        indices.push_back(unique[1]);
        indices.push_back(unique[2]);
        mesh.SetIndices(std::move(indices));
        return true;
    }

    /// Removes vertices that no triangle references ("delete loose").
    /// Returns false when nothing was loose or the mesh is invalid.
    inline bool RemoveLooseMeshVertices(Mesh& mesh) {
        if (!ValidateMeshIndices(mesh)) return false;
        std::vector<bool> used(mesh.GetVertices().size(), false);
        for (uint32 index : mesh.GetIndices()) used[index] = true;
        if (std::all_of(used.begin(), used.end(),
                        [](bool value) { return value; }))
            return false;
        ApplyMeshVertexRemap(mesh, {});
        return true;
    }

    /// Laplacian smoothing of the selected vertices: each moves toward the
    /// average position of its edge neighbours by @p factor (0,1]. Vertices
    /// without neighbours (isolated) stay put, and every vertex is computed
    /// from the pre-smoothing positions. All-or-nothing.
    inline bool SmoothMeshVertices(Mesh& mesh,
                                   const std::vector<uint32>& vertices,
                                   float factor = 0.5f) {
        if (!std::isfinite(factor) || factor <= 0.0f || factor > 1.0f ||
            !ValidateMeshIndices(mesh))
            return false;
        const std::vector<Vertex3D> oldVertices = mesh.GetVertices();
        std::vector<uint32> selected;
        for (uint32 v : vertices) {
            if (v >= oldVertices.size()) return false;
            if (std::find(selected.begin(), selected.end(), v) ==
                selected.end())
                selected.push_back(v);
        }
        if (selected.empty()) return false;

        std::unordered_map<uint32, std::unordered_set<uint32>> adjacency;
        const auto& indices = mesh.GetIndices();
        for (size_t face = 0; face + 2 < indices.size(); face += 3) {
            for (int e = 0; e < 3; ++e) {
                const uint32 a = indices[face + e];
                const uint32 b = indices[face + (e + 1) % 3];
                adjacency[a].insert(b);
                adjacency[b].insert(a);
            }
        }
        std::vector<Vertex3D> updated = oldVertices;
        for (uint32 v : selected) {
            const auto it = adjacency.find(v);
            if (it == adjacency.end() || it->second.empty()) continue;
            Vec3 average(0.0f, 0.0f, 0.0f);
            for (uint32 neighbour : it->second) {
                average.x += oldVertices[neighbour].position.x;
                average.y += oldVertices[neighbour].position.y;
                average.z += oldVertices[neighbour].position.z;
            }
            const float inv = 1.0f / static_cast<float>(it->second.size());
            average.x *= inv;
            average.y *= inv;
            average.z *= inv;
            updated[v].position.x +=
                (average.x - oldVertices[v].position.x) * factor;
            updated[v].position.y +=
                (average.y - oldVertices[v].position.y) * factor;
            updated[v].position.z +=
                (average.z - oldVertices[v].position.z) * factor;
        }
        mesh.SetVertices(std::move(updated));
        return true;
    }

    /// Extrudes selected boundary edges: each selected edge must be used by
    /// exactly one triangle; a quad strip is added going out by @p distance
    /// along the adjacent face normal. Selected edges meeting at a vertex
    /// share one new vertex (offsets averaged), so chains stay connected. New
    /// faces inherit the adjacent face's material. All-or-nothing.
    inline bool ExtrudeMeshBoundaryEdges(Mesh& mesh,
                                         const std::vector<uint32>& edgeIds,
                                         float distance) {
        if (edgeIds.empty() || !std::isfinite(distance) ||
            !ValidateMeshIndices(mesh))
            return false;
        const std::vector<Vertex3D> oldVertices = mesh.GetVertices();
        const std::vector<uint32> oldIndices = mesh.GetIndices();
        const size_t faceCount = oldIndices.size() / 3;
        if (faceCount == 0) return false;
        const auto key = [](uint32 x, uint32 y) {
            return (static_cast<uint64>((std::min)(x, y)) << 32) |
                   static_cast<uint64>((std::max)(x, y));
        };
        std::unordered_map<uint64, uint32> edgeFaceCount;
        std::unordered_map<uint64, uint32> edgeOwner;
        for (size_t face = 0; face < faceCount; ++face) {
            for (int e = 0; e < 3; ++e) {
                const uint32 a = oldIndices[face * 3 + e];
                const uint32 b = oldIndices[face * 3 + (e + 1) % 3];
                ++edgeFaceCount[key(a, b)];
                edgeOwner[key(a, b)] = static_cast<uint32>(face);
            }
        }
        std::vector<std::pair<uint32, uint32>> edges; // face winding direction
        for (uint32 id : edgeIds) {
            if (id >= faceCount * 3) return false;
            const uint32 face = id / 3;
            const uint32 e = id % 3;
            const uint32 a = oldIndices[face * 3 + e];
            const uint32 b = oldIndices[face * 3 + (e + 1) % 3];
            const auto count = edgeFaceCount.find(key(a, b));
            if (count == edgeFaceCount.end() || count->second != 1)
                return false; // only boundary edges extrude
            if (std::find(edges.begin(), edges.end(),
                          std::make_pair((std::min)(a, b), (std::max)(a, b))) !=
                edges.end())
                continue; // duplicate edge id
            edges.emplace_back(a, b);
        }
        if (edges.empty()) return false;

        std::unordered_map<uint32, Vec3> offsetSum;
        std::unordered_map<uint32, uint32> offsetCount;
        for (const auto& [a, b] : edges) {
            Vec3 normal;
            if (!ComputeMeshFaceNormal(mesh, edgeOwner[key(a, b)], normal))
                return false;
            for (uint32 v : {a, b}) {
                Vec3& sum = offsetSum[v];
                sum.x += normal.x;
                sum.y += normal.y;
                sum.z += normal.z;
                ++offsetCount[v];
            }
        }

        std::vector<Vertex3D> verticesOut = oldVertices;
        std::unordered_map<uint32, uint32> extruded;
        for (const auto& [v, sum] : offsetSum) {
            const float inv = 1.0f / static_cast<float>(offsetCount[v]);
            float nx = sum.x * inv, ny = sum.y * inv, nz = sum.z * inv;
            const float length =
                std::sqrt(nx * nx + ny * ny + nz * nz);
            if (length <= 1e-8f) continue;
            nx /= length;
            ny /= length;
            nz /= length;
            Vertex3D created = oldVertices[v];
            created.position.x += nx * distance;
            created.position.y += ny * distance;
            created.position.z += nz * distance;
            extruded[v] = static_cast<uint32>(verticesOut.size());
            verticesOut.push_back(created);
        }

        std::vector<uint32> indicesOut = oldIndices;
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);
        std::vector<MeshFaceMaterial> faceMaterials;
        for (size_t face = 0; face < faceCount; ++face) {
            faceMaterials.push_back(face < oldFaceMaterials.size()
                                        ? oldFaceMaterials[face]
                                        : MeshFaceMaterial{});
        }
        for (const auto& [a, b] : edges) {
            const auto aIt = extruded.find(a);
            const auto bIt = extruded.find(b);
            if (aIt == extruded.end() || bIt == extruded.end()) return false;
            const uint32 a2 = aIt->second;
            const uint32 b2 = bIt->second;
            // The source face traverses (a,b); the new strip must traverse
            // (b,a) to keep the shared edge manifold.
            indicesOut.insert(indicesOut.end(), {b, a, a2});
            indicesOut.insert(indicesOut.end(), {b, a2, b2});
            const uint32 owner = edgeOwner[key(a, b)];
            const MeshFaceMaterial material =
                owner < oldFaceMaterials.size() ? oldFaceMaterials[owner]
                                                : MeshFaceMaterial{};
            faceMaterials.push_back(material);
            faceMaterials.push_back(material);
        }

        mesh.SetVertices(std::move(verticesOut));
        mesh.SetIndices(std::move(indicesOut));
        mesh.SetSpans(hadSpans ? RebuildMeshSpansFromFaceMaterials(faceMaterials,
                                                                  oldSpans)
                              : std::vector<MeshSpan>{});
        return true;
    }

    /// Sets the vertex colour of the selected vertices (editor "vertex
    /// paint"). Non-finite colour components, empty selection or out-of-range
    /// indices reject. All-or-nothing.
    inline bool SetMeshVertexColor(Mesh& mesh,
                                   const std::vector<uint32>& vertices,
                                   const Vec4& color) {
        if (!std::isfinite(color.x) || !std::isfinite(color.y) ||
            !std::isfinite(color.z) || !std::isfinite(color.w) ||
            !ValidateMeshIndices(mesh))
            return false;
        std::vector<Vertex3D> verticesOut = mesh.GetVertices();
        std::vector<uint32> selected;
        for (uint32 v : vertices) {
            if (v >= verticesOut.size()) return false;
            if (std::find(selected.begin(), selected.end(), v) ==
                selected.end())
                selected.push_back(v);
        }
        if (selected.empty()) return false;
        for (uint32 index : selected) verticesOut[index].color = color;
        mesh.SetVertices(std::move(verticesOut));
        return true;
    }

    /// Inverts vertex colors (RGB channels become 1 - value; the alpha
    /// channel is preserved unless @p invertAlpha is set). Works on the
    /// listed vertices; every vertex must exist and colors must be
    /// finite. All-or-nothing: an invalid vertex leaves the mesh
    /// untouched.
    inline bool InvertMeshVertexColors(Mesh& mesh,
                                        const std::vector<uint32>& vertices,
                                        bool invertAlpha = false) {
        if (!ValidateMeshIndices(mesh)) return false;
        std::vector<Vertex3D> verticesOut = mesh.GetVertices();
        std::vector<uint32> selected;
        for (uint32 v : vertices) {
            if (v >= verticesOut.size()) return false;
            if (std::find(selected.begin(), selected.end(), v) ==
                selected.end())
                selected.push_back(v);
        }
        if (selected.empty()) return false;
        for (uint32 index : selected) {
            const Vec4& c = verticesOut[index].color;
            if (!std::isfinite(c.x) || !std::isfinite(c.y) ||
                !std::isfinite(c.z) || !std::isfinite(c.w))
                return false;
        }
        for (uint32 index : selected) {
            Vec4& c = verticesOut[index].color;
            c.x = 1.0f - c.x;
            c.y = 1.0f - c.y;
            c.z = 1.0f - c.z;
            if (invertAlpha) c.w = 1.0f - c.w;
        }
        mesh.SetVertices(std::move(verticesOut));
        return true;
    }

    /// Mirrors every referenced vertex UV around @p pivot on one axis (UV
    /// editor "flip horizontal/vertical"). Shared vertices flip once;
    /// non-finite pivots reject. All-or-nothing.
    inline bool FlipMeshUvs(Mesh& mesh, bool horizontal,
                            const Vec2& pivot = Vec2(0.5f, 0.5f)) {
        if (!ValidateMeshIndices(mesh) || !std::isfinite(pivot.x) ||
            !std::isfinite(pivot.y))
            return false;
        const std::vector<uint32> indices = mesh.GetIndices();
        if (indices.empty()) return false;
        std::vector<Vertex3D> vertices = mesh.GetVertices();
        std::vector<bool> visited(vertices.size(), false);
        for (uint32 index : indices) {
            if (visited[index]) continue;
            visited[index] = true;
            Vec2& uv = vertices[index].texCoord;
            if (horizontal)
                uv.x = 2.0f * pivot.x - uv.x;
            else
                uv.y = 2.0f * pivot.y - uv.y;
        }
        mesh.SetVertices(std::move(vertices));
        return true;
    }

    /// Rotates every referenced vertex UV around @p pivot by @p degrees (UV
    /// editor rotate). Shared vertices rotate once; non-finite input rejects.
    /// All-or-nothing.
    inline bool RotateMeshUvs(Mesh& mesh, float degrees,
                              const Vec2& pivot = Vec2(0.5f, 0.5f)) {
        if (!ValidateMeshIndices(mesh) || !std::isfinite(degrees) ||
            !std::isfinite(pivot.x) || !std::isfinite(pivot.y))
            return false;
        const std::vector<uint32> indices = mesh.GetIndices();
        if (indices.empty()) return false;
        const float radians = degrees * 3.14159265358979323846f / 180.0f;
        const float c = std::cos(radians);
        const float s = std::sin(radians);
        std::vector<Vertex3D> vertices = mesh.GetVertices();
        std::vector<bool> visited(vertices.size(), false);
        for (uint32 index : indices) {
            if (visited[index]) continue;
            visited[index] = true;
            Vec2& uv = vertices[index].texCoord;
            const float dx = uv.x - pivot.x;
            const float dy = uv.y - pivot.y;
            uv = Vec2(pivot.x + c * dx - s * dy, pivot.y + s * dx + c * dy);
        }
        mesh.SetVertices(std::move(vertices));
        return true;
    }

    /// Snaps every referenced vertex UV to a uniform grid of size @p grid
    /// (UV editor "snap to grid"). Shared vertices snap once; non-finite or
    /// non-positive grid rejects. All-or-nothing.
    inline bool SnapMeshUvsToGrid(Mesh& mesh, float grid) {
        if (!ValidateMeshIndices(mesh) || !std::isfinite(grid) || grid <= 0.0f)
            return false;
        const std::vector<uint32> indices = mesh.GetIndices();
        if (indices.empty()) return false;
        std::vector<Vertex3D> vertices = mesh.GetVertices();
        std::vector<bool> visited(vertices.size(), false);
        for (uint32 index : indices) {
            if (visited[index]) continue;
            visited[index] = true;
            Vec2& uv = vertices[index].texCoord;
            uv = Vec2(std::round(uv.x / grid) * grid,
                      std::round(uv.y / grid) * grid);
        }
        mesh.SetVertices(std::move(vertices));
        return true;
    }

    /// Fits every referenced vertex UV into [0,1] (optionally inside a
    /// @p padding border) by mapping the UV bounds per axis. Degenerate
    /// ranges map to the padding edge. Shared vertices are mapped once.
    /// All-or-nothing.
    inline bool NormalizeMeshUvs(Mesh& mesh, float padding = 0.0f) {
        if (!ValidateMeshIndices(mesh) || !std::isfinite(padding) ||
            padding < 0.0f || padding >= 0.5f)
            return false;
        const std::vector<uint32> indices = mesh.GetIndices();
        if (indices.empty()) return false;
        std::vector<Vertex3D> vertices = mesh.GetVertices();
        std::vector<bool> visited(vertices.size(), false);
        float minX = 0.0f, maxX = 0.0f, minY = 0.0f, maxY = 0.0f;
        bool first = true;
        for (uint32 index : indices) {
            if (visited[index]) continue;
            visited[index] = true;
            const Vec2& uv = vertices[index].texCoord;
            if (first) {
                minX = maxX = uv.x;
                minY = maxY = uv.y;
                first = false;
            } else {
                minX = (std::min)(minX, uv.x);
                maxX = (std::max)(maxX, uv.x);
                minY = (std::min)(minY, uv.y);
                maxY = (std::max)(maxY, uv.y);
            }
        }
        const float spanX = maxX - minX;
        const float spanY = maxY - minY;
        const float usable = 1.0f - 2.0f * padding;
        for (uint32 index : indices) {
            Vec2& uv = vertices[index].texCoord;
            uv = Vec2(padding + (spanX > 1e-8f ? (uv.x - minX) / spanX * usable
                                              : 0.0f),
                      padding + (spanY > 1e-8f ? (uv.y - minY) / spanY * usable
                                              : 0.0f));
        }
        mesh.SetVertices(std::move(vertices));
        return true;
    }

    // ═══════════════════════════════════════════════════════════════
    // 9.445: 主流 3D 网格编辑操作（边界环/补洞/桥接/镜像/阵列/扰动/剪切/膨胀）
    // ═══════════════════════════════════════════════════════════════

    inline uint64 MeshDirectedEdgeKey(uint32 a, uint32 b) {
        return (static_cast<uint64>(a) << 32) | static_cast<uint64>(b);
    }

    struct MeshBoundaryLoop {
        /// Closed boundary loop in face-winding order: edge
        /// vertices[i] -> vertices[(i+1)%n] belongs to one adjacent face.
        std::vector<uint32> vertices;
    };

    /// Finds closed manifold boundary loops (edges used by exactly one
    /// triangle). Non-manifold boundary vertices, open chains and invalid
    /// meshes return an empty list. Deterministic ordering: loops are walked
    /// from their lowest vertex id and sorted by that seed.
    inline std::vector<MeshBoundaryLoop> FindMeshBoundaryLoops(const Mesh& mesh) {
        std::vector<MeshBoundaryLoop> loops;
        if (!ValidateMeshIndices(mesh)) return loops;
        const std::vector<uint32>& indices = mesh.GetIndices();
        if (indices.empty()) return loops;
        struct EdgeInfo {
            uint32 a = 0;
            uint32 b = 0;
            uint32 count = 0;
        };
        std::map<uint64, EdgeInfo> edges;
        for (size_t face = 0; face + 2 < indices.size(); face += 3) {
            for (int e = 0; e < 3; ++e) {
                const uint32 a = indices[face + e];
                const uint32 b = indices[face + (e + 1) % 3];
                if (a == b) return {};
                const uint64 key = MeshDirectedEdgeKey((std::min)(a, b),
                                                       (std::max)(a, b));
                auto it = edges.find(key);
                if (it == edges.end())
                    edges.emplace(key, EdgeInfo{a, b, 1u});
                else
                    ++it->second.count;
            }
        }
        std::unordered_map<uint32, uint32> next;
        std::unordered_map<uint32, uint32> prev;
        for (const auto& entry : edges) {
            const EdgeInfo& info = entry.second;
            if (info.count != 1u) continue;
            if (next.count(info.a) != 0 || prev.count(info.b) != 0)
                return {};
            next[info.a] = info.b;
            prev[info.b] = info.a;
        }
        if (next.empty()) return loops;
        for (const auto& entry : next) {
            if (prev.count(entry.first) == 0) return {};
        }
        std::vector<uint32> starts;
        starts.reserve(next.size());
        for (const auto& entry : next) starts.push_back(entry.first);
        std::sort(starts.begin(), starts.end());
        std::unordered_set<uint32> visited;
        for (uint32 start : starts) {
            if (visited.count(start) != 0) continue;
            MeshBoundaryLoop loop;
            uint32 current = start;
            while (true) {
                if (visited.count(current) != 0) return {};
                visited.insert(current);
                loop.vertices.push_back(current);
                const auto it = next.find(current);
                if (it == next.end()) return {};
                current = it->second;
                if (current == start) break;
                if (loop.vertices.size() > next.size()) return {};
            }
            if (loop.vertices.size() < 3u) return {};
            loops.push_back(std::move(loop));
        }
        std::sort(loops.begin(), loops.end(),
                  [](const MeshBoundaryLoop& a, const MeshBoundaryLoop& b) {
                      return a.vertices.empty() || b.vertices.empty()
                                 ? a.vertices.size() < b.vertices.size()
                                 : a.vertices.front() < b.vertices.front();
                  });
        return loops;
    }

    /// Area-weighted vertex normals computed from current face geometry.
    inline void ComputeMeshVertexNormalsFromFaces(
        const Mesh& mesh, std::vector<Vec3>& outNormals) {
        const std::vector<Vertex3D>& vertices = mesh.GetVertices();
        outNormals.assign(vertices.size(), Vec3(0.0f, 0.0f, 0.0f));
        if (!ValidateMeshIndices(mesh)) return;
        const std::vector<uint32>& indices = mesh.GetIndices();
        for (size_t face = 0; face + 2 < indices.size(); face += 3) {
            const uint32 i0 = indices[face];
            const uint32 i1 = indices[face + 1];
            const uint32 i2 = indices[face + 2];
            const Vec3& p0 = vertices[i0].position;
            const Vec3& p1 = vertices[i1].position;
            const Vec3& p2 = vertices[i2].position;
            const Vec3 n = Vec3::Cross(Vec3(p1.x - p0.x, p1.y - p0.y,
                                            p1.z - p0.z),
                                       Vec3(p2.x - p0.x, p2.y - p0.y,
                                            p2.z - p0.z));
            outNormals[i0] += n;
            outNormals[i1] += n;
            outNormals[i2] += n;
        }
        for (Vec3& normal : outNormals) {
            const float length = Vec3::Length(normal);
            if (length > 1e-8f)
                normal = Vec3(normal.x / length, normal.y / length,
                              normal.z / length);
            else
                normal = Vec3(0.0f, 0.0f, 0.0f);
        }
    }

    namespace MeshEditDetail {
        inline bool FindDirectedFace(const std::vector<uint32>& indices,
                                     uint32 a, uint32 b, uint32& outFace) {
            for (size_t face = 0; face + 2 < indices.size(); face += 3) {
                for (int e = 0; e < 3; ++e) {
                    if (indices[face + e] == a &&
                        indices[face + (e + 1) % 3] == b) {
                        outFace = static_cast<uint32>(face / 3);
                        return true;
                    }
                }
            }
            return false;
        }
    } // namespace MeshEditDetail

    /// Fills every closed manifold boundary loop with a triangle fan around
    /// the loop centroid. New faces inherit the material of the adjacent
    /// boundary face and keep manifold winding (shared edge reversed).
    /// Rejects invalid meshes, non-manifold boundaries or a mesh without
    /// holes; leaves the mesh untouched on rejection.
    inline bool FillMeshHoles(Mesh& mesh) {
        if (!ValidateMeshIndices(mesh)) return false;
        const std::vector<MeshBoundaryLoop> loops =
            FindMeshBoundaryLoops(mesh);
        if (loops.empty()) return false;
        const std::vector<Vertex3D> oldVertices = mesh.GetVertices();
        const std::vector<uint32> oldIndices = mesh.GetIndices();
        const std::vector<uint8_t> oldFlags = mesh.GetVertexFlags();
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);
        std::vector<Vec3> vertexNormals;
        ComputeMeshVertexNormalsFromFaces(mesh, vertexNormals);

        std::vector<Vertex3D> vertices = oldVertices;
        std::vector<uint8_t> flags = oldFlags;
        std::vector<uint32> indices = oldIndices;
        std::vector<MeshFaceMaterial> faceMaterials = oldFaceMaterials;
        for (const MeshBoundaryLoop& loop : loops) {
            if (loop.vertices.size() < 3u) return false;
            Vec3 center(0.0f, 0.0f, 0.0f);
            Vec3 normalSum(0.0f, 0.0f, 0.0f);
            Vec2 uvSum(0.0f, 0.0f);
            Vertex3D created = oldVertices[loop.vertices.front()];
            for (uint32 v : loop.vertices) {
                const Vertex3D& vertex = oldVertices[v];
                if (!IsFiniteVec3(vertex.position) ||
                    !std::isfinite(vertex.texCoord.x) ||
                    !std::isfinite(vertex.texCoord.y))
                    return false;
                center.x += vertex.position.x;
                center.y += vertex.position.y;
                center.z += vertex.position.z;
                normalSum += vertexNormals[v];
                uvSum.x += vertex.texCoord.x;
                uvSum.y += vertex.texCoord.y;
            }
            const float inv =
                1.0f / static_cast<float>(loop.vertices.size());
            center.x *= inv;
            center.y *= inv;
            center.z *= inv;
            uvSum.x *= inv;
            uvSum.y *= inv;
            const float normalLength = Vec3::Length(normalSum);
            if (normalLength > 1e-8f)
                normalSum = Vec3(normalSum.x / normalLength,
                                 normalSum.y / normalLength,
                                 normalSum.z / normalLength);
            else
                normalSum = Vec3(0.0f, 1.0f, 0.0f);
            created.position = center;
            created.normal = normalSum;
            created.texCoord = uvSum;
            const uint32 centerIndex =
                static_cast<uint32>(vertices.size());
            vertices.push_back(created);
            if (!oldFlags.empty()) flags.push_back(0u);
            for (size_t i = 0; i < loop.vertices.size(); ++i) {
                const uint32 v0 = loop.vertices[i];
                const uint32 v1 = loop.vertices[(i + 1) % loop.vertices.size()];
                uint32 ownerFace = 0;
                MeshFaceMaterial material;
                if (MeshEditDetail::FindDirectedFace(oldIndices, v0, v1,
                                                     ownerFace) &&
                    ownerFace < oldFaceMaterials.size())
                    material = oldFaceMaterials[ownerFace];
                indices.push_back(centerIndex);
                indices.push_back(v1);
                indices.push_back(v0);
                faceMaterials.push_back(material);
            }
        }
        Mesh result = mesh;
        result.SetVertices(std::move(vertices));
        result.SetIndices(std::move(indices));
        if (!oldFlags.empty()) result.SetVertexFlags(std::move(flags));
        result.SetSpans(hadSpans
                            ? RebuildMeshSpansFromFaceMaterials(faceMaterials,
                                                                oldSpans)
                            : std::vector<MeshSpan>{});
        mesh = std::move(result);
        return true;
    }

    /// Bridges two closed boundary loops of equal vertex count with a
    /// two-triangle-per-segment strip. Both loops must be in boundary
    /// face-winding order as returned by FindMeshBoundaryLoops; they are
    /// reversed internally so the new faces share each boundary edge with
    /// opposite winding. Rejects invalid loops, mismatched sizes, shared
    /// vertices or non-boundary edges without mutating the mesh.
    inline bool BridgeMeshBoundaryLoops(Mesh& mesh,
                                        const std::vector<uint32>& loopA,
                                        const std::vector<uint32>& loopB) {
        if (!ValidateMeshIndices(mesh) || loopA.size() != loopB.size() ||
            loopA.size() < 3u)
            return false;
        const std::vector<uint32> oldIndices = mesh.GetIndices();
        const std::vector<Vertex3D> oldVertices = mesh.GetVertices();
        if (oldIndices.empty()) return false;
        std::unordered_set<uint32> seen;
        for (uint32 v : loopA)
            if (v >= oldVertices.size() || !seen.insert(v).second) return false;
        for (uint32 v : loopB)
            if (v >= oldVertices.size() || !seen.insert(v).second) return false;
        struct EdgeInfo {
            uint32 count = 0;
        };
        std::map<uint64, EdgeInfo> undirected;
        std::unordered_set<uint64> directed;
        for (size_t face = 0; face + 2 < oldIndices.size(); face += 3) {
            for (int e = 0; e < 3; ++e) {
                const uint32 a = oldIndices[face + e];
                const uint32 b = oldIndices[face + (e + 1) % 3];
                const uint64 key = MeshDirectedEdgeKey((std::min)(a, b),
                                                       (std::max)(a, b));
                ++undirected[key].count;
                directed.insert(MeshDirectedEdgeKey(a, b));
            }
        }
        const auto validateLoop = [&](const std::vector<uint32>& loop) {
            const size_t n = loop.size();
            for (size_t i = 0; i < n; ++i) {
                const uint32 a = loop[i];
                const uint32 b = loop[(i + 1) % n];
                const uint64 key = MeshDirectedEdgeKey((std::min)(a, b),
                                                       (std::max)(a, b));
                const auto it = undirected.find(key);
                if (it == undirected.end() || it->second.count != 1u)
                    return false;
                if (directed.count(MeshDirectedEdgeKey(a, b)) == 0)
                    return false;
            }
            return true;
        };
        if (!validateLoop(loopA) || !validateLoop(loopB)) return false;

        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        std::vector<MeshFaceMaterial> faceMaterials = oldFaceMaterials;
        std::vector<uint32> indices = oldIndices;
        std::vector<uint32> a(loopA.rbegin(), loopA.rend());
        std::vector<uint32> b(loopB.rbegin(), loopB.rend());
        const size_t n = a.size();
        for (size_t i = 0; i < n; ++i) {
            const uint32 a0 = a[i];
            const uint32 a1 = a[(i + 1) % n];
            const uint32 b0 = b[i];
            const uint32 b1 = b[(i + 1) % n];
            uint32 ownerFace = 0;
            MeshFaceMaterial material;
            const uint32 srcA = loopA[i];
            const uint32 srcB = loopA[(i + 1) % n];
            if (MeshEditDetail::FindDirectedFace(oldIndices, srcA, srcB,
                                                 ownerFace) &&
                ownerFace < oldFaceMaterials.size())
                material = oldFaceMaterials[ownerFace];
            indices.push_back(a0);
            indices.push_back(a1);
            indices.push_back(b1);
            faceMaterials.push_back(material);
            indices.push_back(a0);
            indices.push_back(b1);
            indices.push_back(b0);
            faceMaterials.push_back(material);
        }
        Mesh result = mesh;
        result.SetIndices(std::move(indices));
        result.SetSpans(hadSpans
                            ? RebuildMeshSpansFromFaceMaterials(faceMaterials,
                                                                oldSpans)
                            : std::vector<MeshSpan>{});
        mesh = std::move(result);
        return true;
    }

    /// Bridges the mesh's only two boundary loops; fails when zero, one or
    /// more than two loops exist.
    inline bool BridgeMeshHoles(Mesh& mesh) {
        const std::vector<MeshBoundaryLoop> loops =
            FindMeshBoundaryLoops(mesh);
        if (loops.size() != 2u) return false;
        return BridgeMeshBoundaryLoops(mesh, loops[0].vertices,
                                       loops[1].vertices);
    }

    /// Mirrors the whole mesh geometry across one axis (0=X, 1=Y, 2=Z),
    /// appends the mirrored copy with reversed winding and optionally welds
    /// vertices within @p weldThreshold (threshold <= 0 disables welding).
    /// Materials/spans are preserved; invalid input leaves the mesh intact.
    inline bool MirrorMeshGeometry(Mesh& mesh, int axis,
                                   float weldThreshold = 0.0f) {
        if (!ValidateMeshIndices(mesh) || axis < 0 || axis > 2 ||
            !std::isfinite(weldThreshold) || weldThreshold < 0.0f)
            return false;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        const std::vector<uint32>& oldIndices = mesh.GetIndices();
        if (oldVertices.empty() || oldIndices.empty()) return false;
        for (const Vertex3D& vertex : oldVertices) {
            if (!IsFiniteVec3(vertex.position) ||
                !IsFiniteVec3(vertex.normal))
                return false;
        }
        const std::vector<uint8_t> oldFlags = mesh.GetVertexFlags();
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);
        const size_t oldVertexCount = oldVertices.size();
        std::vector<Vertex3D> vertices = oldVertices;
        vertices.reserve(oldVertexCount * 2u);
        std::vector<uint8_t> flags = oldFlags;
        if (!oldFlags.empty()) flags.reserve(oldFlags.size() * 2u);
        for (const Vertex3D& vertex : oldVertices) {
            Vertex3D mirrored = vertex;
            mirrored.position[axis] = -mirrored.position[axis];
            mirrored.normal[axis] = -mirrored.normal[axis];
            mirrored.tangent[axis] = -mirrored.tangent[axis];
            vertices.push_back(mirrored);
            if (!oldFlags.empty()) flags.push_back(0u);
        }
        const size_t faceCount = oldIndices.size() / 3u;
        std::vector<uint32> indices = oldIndices;
        indices.reserve(oldIndices.size() * 2u);
        std::vector<MeshFaceMaterial> faceMaterials = oldFaceMaterials;
        faceMaterials.reserve(faceCount * 2u);
        for (size_t face = 0; face < faceCount; ++face) {
            const uint32 i0 = oldIndices[face * 3];
            const uint32 i1 = oldIndices[face * 3 + 1];
            const uint32 i2 = oldIndices[face * 3 + 2];
            indices.push_back(static_cast<uint32>(oldVertexCount + i2));
            indices.push_back(static_cast<uint32>(oldVertexCount + i1));
            indices.push_back(static_cast<uint32>(oldVertexCount + i0));
            faceMaterials.push_back(face < oldFaceMaterials.size()
                                        ? oldFaceMaterials[face]
                                        : MeshFaceMaterial{});
        }
        Mesh result = mesh;
        result.SetVertices(std::move(vertices));
        result.SetIndices(std::move(indices));
        if (!oldFlags.empty()) result.SetVertexFlags(std::move(flags));
        result.SetSpans(hadSpans
                            ? RebuildMeshSpansFromFaceMaterials(faceMaterials,
                                                                oldSpans)
                            : std::vector<MeshSpan>{});
        if (weldThreshold > 0.0f) {
            std::vector<uint32> allVertices;
            allVertices.reserve(result.GetVertices().size());
            for (uint32 v = 0;
                 v < static_cast<uint32>(result.GetVertices().size()); ++v)
                allVertices.push_back(v);
            if (!MergeMeshVerticesByDistance(result, allVertices,
                                             weldThreshold))
                return false;
        }
        mesh = std::move(result);
        return true;
    }

    /// Appends @p count - 1 translated copies of the whole mesh along one
    /// axis with @p spacing between copies (count 1 is an accepted no-op).
    /// Winding, materials and spans are preserved.
    inline bool ArrayMeshGeometry(Mesh& mesh, int axis, uint32 count,
                                  float spacing) {
        if (!ValidateMeshIndices(mesh) || axis < 0 || axis > 2 ||
            count == 0u || count > 256u || !std::isfinite(spacing))
            return false;
        if (count == 1u) return true;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        const std::vector<uint32>& oldIndices = mesh.GetIndices();
        if (oldVertices.empty() || oldIndices.empty()) return false;
        for (const Vertex3D& vertex : oldVertices) {
            if (!IsFiniteVec3(vertex.position)) return false;
        }
        const std::vector<uint8_t> oldFlags = mesh.GetVertexFlags();
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);
        const size_t oldVertexCount = oldVertices.size();
        const size_t oldFaceCount = oldIndices.size() / 3u;
        std::vector<Vertex3D> vertices = oldVertices;
        vertices.reserve(oldVertexCount * count);
        std::vector<uint8_t> flags = oldFlags;
        if (!oldFlags.empty()) flags.reserve(oldFlags.size() * count);
        std::vector<uint32> indices = oldIndices;
        indices.reserve(oldIndices.size() * count);
        std::vector<MeshFaceMaterial> faceMaterials = oldFaceMaterials;
        faceMaterials.reserve(oldFaceCount * count);
        for (uint32 copy = 1u; copy < count; ++copy) {
            const float offset =
                spacing * static_cast<float>(copy);
            const uint32 vertexBase =
                static_cast<uint32>(copy * oldVertexCount);
            for (const Vertex3D& vertex : oldVertices) {
                Vertex3D translated = vertex;
                translated.position[axis] += offset;
                if (!IsFiniteVec3(translated.position)) return false;
                vertices.push_back(translated);
                if (!oldFlags.empty()) flags.push_back(0u);
            }
            for (size_t face = 0; face < oldFaceCount; ++face) {
                indices.push_back(vertexBase + oldIndices[face * 3]);
                indices.push_back(vertexBase + oldIndices[face * 3 + 1]);
                indices.push_back(vertexBase + oldIndices[face * 3 + 2]);
                faceMaterials.push_back(face < oldFaceMaterials.size()
                                            ? oldFaceMaterials[face]
                                            : MeshFaceMaterial{});
            }
        }
        Mesh result = mesh;
        result.SetVertices(std::move(vertices));
        result.SetIndices(std::move(indices));
        if (!oldFlags.empty()) result.SetVertexFlags(std::move(flags));
        result.SetSpans(hadSpans
                            ? RebuildMeshSpansFromFaceMaterials(faceMaterials,
                                                                oldSpans)
                            : std::vector<MeshSpan>{});
        mesh = std::move(result);
        return true;
    }

    /// Radial array: appends @p count - 1 rotated copies of the whole mesh
    /// around an axis line through @p pivot, each copy rotated by
    /// @p stepAngleDegrees * copy index (count 1 is an accepted no-op).
    /// Materials/spans/vertex flags are preserved; non-finite transforms or
    /// invalid axis/count/angle reject without touching the mesh.
    inline bool RadialArrayMeshGeometry(Mesh& mesh, int axis, const Vec3& pivot,
                                        uint32 count,
                                        float stepAngleDegrees) {
        if (!ValidateMeshIndices(mesh) || axis < 0 || axis > 2 ||
            !IsFiniteVec3(pivot) || count == 0u || count > 256u ||
            !std::isfinite(stepAngleDegrees))
            return false;
        if (count == 1u) return true;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        const std::vector<uint32>& oldIndices = mesh.GetIndices();
        if (oldVertices.empty() || oldIndices.empty()) return false;
        for (const Vertex3D& vertex : oldVertices) {
            if (!IsFiniteVec3(vertex.position)) return false;
        }
        const std::vector<uint8_t> oldFlags = mesh.GetVertexFlags();
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);
        const size_t oldVertexCount = oldVertices.size();
        const size_t oldFaceCount = oldIndices.size() / 3u;
        std::vector<Vertex3D> vertices = oldVertices;
        vertices.reserve(oldVertexCount * count);
        std::vector<uint8_t> flags = oldFlags;
        if (!oldFlags.empty()) flags.reserve(oldFlags.size() * count);
        std::vector<uint32> indices = oldIndices;
        indices.reserve(oldIndices.size() * count);
        std::vector<MeshFaceMaterial> faceMaterials = oldFaceMaterials;
        faceMaterials.reserve(oldFaceCount * count);
        for (uint32 copy = 1u; copy < count; ++copy) {
            const float angle = stepAngleDegrees * static_cast<float>(copy);
            Mat4 rotation;
            if (!MakeRotationAroundAxis(pivot, axis, angle, rotation))
                return false;
            const float* m = rotation.data;
            const uint32 vertexBase =
                static_cast<uint32>(copy * oldVertexCount);
            for (const Vertex3D& vertex : oldVertices) {
                Vertex3D rotated = vertex;
                const Vec3& p = vertex.position;
                rotated.position = Vec3(
                    m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12],
                    m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
                    m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]);
                const Vec3& n = vertex.normal;
                Vec3 rn(m[0] * n.x + m[4] * n.y + m[8] * n.z,
                        m[1] * n.x + m[5] * n.y + m[9] * n.z,
                        m[2] * n.x + m[6] * n.y + m[10] * n.z);
                const float nLen = Vec3::Length(rn);
                if (nLen > 1e-8f)
                    rotated.normal =
                        Vec3(rn.x / nLen, rn.y / nLen, rn.z / nLen);
                const Vec3& t = Vec3(vertex.tangent.x, vertex.tangent.y,
                                     vertex.tangent.z);
                Vec3 rt(m[0] * t.x + m[4] * t.y + m[8] * t.z,
                        m[1] * t.x + m[5] * t.y + m[9] * t.z,
                        m[2] * t.x + m[6] * t.y + m[10] * t.z);
                const float tLen = Vec3::Length(rt);
                if (tLen > 1e-8f)
                    rt = Vec3(rt.x / tLen, rt.y / tLen, rt.z / tLen);
                rotated.tangent =
                    Vec4(rt.x, rt.y, rt.z, vertex.tangent.w);
                if (!IsFiniteVec3(rotated.position)) return false;
                vertices.push_back(rotated);
                if (!oldFlags.empty()) flags.push_back(0u);
            }
            for (size_t face = 0; face < oldFaceCount; ++face) {
                indices.push_back(vertexBase + oldIndices[face * 3]);
                indices.push_back(vertexBase + oldIndices[face * 3 + 1]);
                indices.push_back(vertexBase + oldIndices[face * 3 + 2]);
                faceMaterials.push_back(face < oldFaceMaterials.size()
                                            ? oldFaceMaterials[face]
                                            : MeshFaceMaterial{});
            }
        }
        Mesh result = mesh;
        result.SetVertices(std::move(vertices));
        result.SetIndices(std::move(indices));
        if (!oldFlags.empty()) result.SetVertexFlags(std::move(flags));
        result.SetSpans(hadSpans
                            ? RebuildMeshSpansFromFaceMaterials(faceMaterials,
                                                                oldSpans)
                            : std::vector<MeshSpan>{});
        mesh = std::move(result);
        return true;
    }

    /// Deterministic pseudo-random vertex jitter in [-strength, strength] on
    /// each axis (seeded LCG-style hash; same seed + vertex id = same offset).
    /// Strength must be finite and positive; valid selected vertices are
    /// deduplicated. All-or-nothing.
    inline bool RandomizeMeshVertices(Mesh& mesh,
                                      const std::vector<uint32>& vertices,
                                      float strength, uint32 seed = 1u) {
        if (!ValidateMeshIndices(mesh) || vertices.empty() ||
            !std::isfinite(strength) || strength <= 0.0f)
            return false;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        std::vector<uint32> selected;
        for (uint32 v : vertices) {
            if (v >= oldVertices.size()) return false;
            if (!IsFiniteVec3(oldVertices[v].position)) return false;
            if (std::find(selected.begin(), selected.end(), v) ==
                selected.end())
                selected.push_back(v);
        }
        const auto mix = [](uint64 x) {
            x += 0x9e3779b97f4a7c15ULL;
            x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
            x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
            return x ^ (x >> 31);
        };
        Mesh result = mesh;
        std::vector<Vertex3D> updated = oldVertices;
        for (uint32 v : selected) {
            for (int axis = 0; axis < 3; ++axis) {
                const uint64 h =
                    mix((static_cast<uint64>(seed) << 32) ^
                        (static_cast<uint64>(v) * 3u + axis));
                const float unit =
                    (static_cast<float>((h >> 40) & 0xFFFFFFULL) /
                        8388608.0f) -
                    1.0f;
                updated[v].position[axis] += strength * unit;
                if (!std::isfinite(updated[v].position[axis])) return false;
            }
        }
        result.SetVertices(std::move(updated));
        mesh = std::move(result);
        return true;
    }

    /// Shears selected vertices: displacementAxis += factor *
    /// (alongAxis - pivot[alongAxis]). Axes must differ and be 0..2; factor
    /// must be finite and non-zero. All-or-nothing.
    inline bool ShearMeshVertices(Mesh& mesh, const std::vector<uint32>& vertices,
                                  int displacementAxis, int alongAxis,
                                  float factor, const Vec3& pivot) {
        if (!ValidateMeshIndices(mesh) || vertices.empty() ||
            displacementAxis < 0 || displacementAxis > 2 || alongAxis < 0 ||
            alongAxis > 2 || displacementAxis == alongAxis ||
            !std::isfinite(factor) || factor == 0.0f ||
            !IsFiniteVec3(pivot))
            return false;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        std::vector<uint32> selected;
        for (uint32 v : vertices) {
            if (v >= oldVertices.size()) return false;
            if (!IsFiniteVec3(oldVertices[v].position)) return false;
            if (std::find(selected.begin(), selected.end(), v) ==
                selected.end())
                selected.push_back(v);
        }
        std::vector<Vertex3D> updated = oldVertices;
        for (uint32 v : selected) {
            const float delta =
                factor * (updated[v].position[alongAxis] - pivot[alongAxis]);
            updated[v].position[displacementAxis] += delta;
            if (!IsFiniteVec3(updated[v].position)) return false;
        }
        Mesh result = mesh;
        result.SetVertices(std::move(updated));
        mesh = std::move(result);
        return true;
    }

    /// Inflates selected vertices along their averaged vertex normals by
    /// @p amount (negative deflates); falls back to stored normals when face
    /// geometry has no valid normal. All-or-nothing.
    inline bool InflateMeshVertices(Mesh& mesh,
                                    const std::vector<uint32>& vertices,
                                    float amount) {
        if (!ValidateMeshIndices(mesh) || vertices.empty() ||
            !std::isfinite(amount) || amount == 0.0f)
            return false;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        std::vector<uint32> selected;
        for (uint32 v : vertices) {
            if (v >= oldVertices.size()) return false;
            if (!IsFiniteVec3(oldVertices[v].position)) return false;
            if (std::find(selected.begin(), selected.end(), v) ==
                selected.end())
                selected.push_back(v);
        }
        std::vector<Vec3> vertexNormals;
        ComputeMeshVertexNormalsFromFaces(mesh, vertexNormals);
        std::vector<Vertex3D> updated = oldVertices;
        for (uint32 v : selected) {
            Vec3 normal = vertexNormals[v];
            if (Vec3::Length(normal) <= 1e-8f) {
                const Vec3 stored = oldVertices[v].normal;
                const float storedLength = Vec3::Length(stored);
                if (!IsFiniteVec3(stored) || storedLength <= 1e-8f)
                    return false;
                normal = Vec3(stored.x / storedLength,
                              stored.y / storedLength,
                              stored.z / storedLength);
            }
            updated[v].position.x += normal.x * amount;
            updated[v].position.y += normal.y * amount;
            updated[v].position.z += normal.z * amount;
            if (!IsFiniteVec3(updated[v].position)) return false;
        }
        Mesh result = mesh;
        result.SetVertices(std::move(updated));
        mesh = std::move(result);
        return true;
    }

    /// Pokes each selected face: replaces it with three triangles around a
    /// new centroid vertex (face normal/UV/colour averaged), inheriting the
    /// face material and rebuilding spans. Rejects empty/invalid selections
    /// and leaves the mesh untouched on failure.
    inline bool PokeMeshFaces(Mesh& mesh,
                              const std::vector<uint32>& faces) {
        if (!ValidateMeshIndices(mesh) || faces.empty()) return false;
        const std::vector<Vertex3D> oldVertices = mesh.GetVertices();
        const std::vector<uint32> oldIndices = mesh.GetIndices();
        const size_t faceCount = oldIndices.size() / 3u;
        if (faceCount == 0u) return false;
        std::vector<uint32> uniqueFaces;
        for (uint32 face : faces) {
            if (face >= faceCount) return false;
            if (std::find(uniqueFaces.begin(), uniqueFaces.end(), face) ==
                uniqueFaces.end())
                uniqueFaces.push_back(face);
        }
        std::sort(uniqueFaces.begin(), uniqueFaces.end());
        const std::unordered_set<uint32> selected(uniqueFaces.begin(),
                                                  uniqueFaces.end());
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);
        const std::vector<uint8_t> oldFlags = mesh.GetVertexFlags();
        std::vector<Vertex3D> vertices = oldVertices;
        std::vector<uint8_t> flags = oldFlags;
        std::vector<uint32> indices;
        indices.reserve(oldIndices.size() + uniqueFaces.size() * 9u);
        std::vector<MeshFaceMaterial> faceMaterials;
        faceMaterials.reserve(oldFaceMaterials.size() +
                              uniqueFaces.size() * 3u);
        for (size_t face = 0; face < faceCount; ++face) {
            if (selected.count(static_cast<uint32>(face)) != 0) continue;
            indices.push_back(oldIndices[face * 3]);
            indices.push_back(oldIndices[face * 3 + 1]);
            indices.push_back(oldIndices[face * 3 + 2]);
            faceMaterials.push_back(face < oldFaceMaterials.size()
                                        ? oldFaceMaterials[face]
                                        : MeshFaceMaterial{});
        }
        for (uint32 face : uniqueFaces) {
            const uint32 corners[3] = {oldIndices[face * 3],
                                       oldIndices[face * 3 + 1],
                                       oldIndices[face * 3 + 2]};
            Vec3 center(0.0f, 0.0f, 0.0f);
            Vec2 uvSum(0.0f, 0.0f);
            for (uint32 c : corners) {
                if (!IsFiniteVec3(oldVertices[c].position) ||
                    !std::isfinite(oldVertices[c].texCoord.x) ||
                    !std::isfinite(oldVertices[c].texCoord.y))
                    return false;
                center.x += oldVertices[c].position.x;
                center.y += oldVertices[c].position.y;
                center.z += oldVertices[c].position.z;
                uvSum.x += oldVertices[c].texCoord.x;
                uvSum.y += oldVertices[c].texCoord.y;
            }
            center.x /= 3.0f;
            center.y /= 3.0f;
            center.z /= 3.0f;
            uvSum.x /= 3.0f;
            uvSum.y /= 3.0f;
            Vec3 normal;
            if (!ComputeMeshFaceNormal(mesh, face, normal)) return false;
            Vertex3D created = oldVertices[corners[0]];
            created.position = center;
            created.normal = normal;
            created.texCoord = uvSum;
            const uint32 centerIndex =
                static_cast<uint32>(vertices.size());
            vertices.push_back(created);
            if (!oldFlags.empty()) flags.push_back(0u);
            const MeshFaceMaterial material =
                face < oldFaceMaterials.size() ? oldFaceMaterials[face]
                                               : MeshFaceMaterial{};
            const uint32 faceOrder[3][3] = {
                {corners[0], corners[1], centerIndex},
                {corners[1], corners[2], centerIndex},
                {corners[2], corners[0], centerIndex}};
            for (const auto& tri : faceOrder) {
                indices.push_back(tri[0]);
                indices.push_back(tri[1]);
                indices.push_back(tri[2]);
                faceMaterials.push_back(material);
            }
        }
        Mesh result = mesh;
        result.SetVertices(std::move(vertices));
        result.SetIndices(std::move(indices));
        if (!oldFlags.empty()) result.SetVertexFlags(std::move(flags));
        result.SetSpans(hadSpans
                            ? RebuildMeshSpansFromFaceMaterials(faceMaterials,
                                                                oldSpans)
                            : std::vector<MeshSpan>{});
        mesh = std::move(result);
        return true;
    }

    /// Solidifies an open mesh into a shell of @p thickness (strictly
    /// positive, offset inward along vertex normals): duplicates the outer
    /// surface with reversed inner faces and stitches every closed boundary
    /// loop with side walls. Closed meshes receive an inner cavity shell.
    /// Materials/spans are preserved. Invalid input leaves the mesh intact.
    inline bool SolidifyMesh(Mesh& mesh, float thickness) {
        if (!ValidateMeshIndices(mesh) || !std::isfinite(thickness) ||
            thickness <= 0.0f)
            return false;
        const std::vector<Vertex3D> oldVertices = mesh.GetVertices();
        const std::vector<uint32> oldIndices = mesh.GetIndices();
        if (oldVertices.empty() || oldIndices.empty()) return false;
        const std::vector<MeshBoundaryLoop> loops =
            FindMeshBoundaryLoops(mesh);
        std::vector<Vec3> vertexNormals;
        ComputeMeshVertexNormalsFromFaces(mesh, vertexNormals);
        std::vector<bool> referenced(oldVertices.size(), false);
        for (uint32 index : oldIndices) referenced[index] = true;
        for (size_t i = 0; i < oldVertices.size(); ++i) {
            if (!IsFiniteVec3(oldVertices[i].position)) return false;
            if (Vec3::Length(vertexNormals[i]) <= 1e-8f) {
                const Vec3 stored = oldVertices[i].normal;
                const float storedLength = Vec3::Length(stored);
                if (storedLength > 1e-8f && IsFiniteVec3(stored))
                    vertexNormals[i] =
                        Vec3(stored.x / storedLength, stored.y / storedLength,
                             stored.z / storedLength);
                else if (referenced[i])
                    return false;
                else
                    vertexNormals[i] = Vec3(0.0f, 1.0f, 0.0f);
            }
        }
        const std::vector<uint8_t> oldFlags = mesh.GetVertexFlags();
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);
        const size_t oldVertexCount = oldVertices.size();
        const size_t faceCount = oldIndices.size() / 3u;
        std::vector<Vertex3D> vertices = oldVertices;
        vertices.reserve(oldVertexCount * 2u);
        std::vector<uint8_t> flags = oldFlags;
        if (!oldFlags.empty()) flags.reserve(oldFlags.size() * 2u);
        for (size_t i = 0; i < oldVertexCount; ++i) {
            Vertex3D inner = oldVertices[i];
            inner.position.x -= vertexNormals[i].x * thickness;
            inner.position.y -= vertexNormals[i].y * thickness;
            inner.position.z -= vertexNormals[i].z * thickness;
            inner.normal = Vec3(-inner.normal.x, -inner.normal.y,
                                -inner.normal.z);
            if (!IsFiniteVec3(inner.position)) return false;
            vertices.push_back(inner);
            if (!oldFlags.empty()) flags.push_back(0u);
        }
        std::vector<uint32> indices;
        indices.reserve(oldIndices.size() * 2u);
        std::vector<MeshFaceMaterial> faceMaterials;
        faceMaterials.reserve(faceCount * 2u + loops.size() * 8u);
        for (size_t face = 0; face < faceCount; ++face) {
            indices.push_back(oldIndices[face * 3]);
            indices.push_back(oldIndices[face * 3 + 1]);
            indices.push_back(oldIndices[face * 3 + 2]);
            faceMaterials.push_back(face < oldFaceMaterials.size()
                                        ? oldFaceMaterials[face]
                                        : MeshFaceMaterial{});
        }
        for (size_t face = 0; face < faceCount; ++face) {
            const uint32 i0 = static_cast<uint32>(
                oldVertexCount + oldIndices[face * 3]);
            const uint32 i1 = static_cast<uint32>(
                oldVertexCount + oldIndices[face * 3 + 1]);
            const uint32 i2 = static_cast<uint32>(
                oldVertexCount + oldIndices[face * 3 + 2]);
            indices.push_back(i2);
            indices.push_back(i1);
            indices.push_back(i0);
            faceMaterials.push_back(face < oldFaceMaterials.size()
                                        ? oldFaceMaterials[face]
                                        : MeshFaceMaterial{});
        }
        for (const MeshBoundaryLoop& loop : loops) {
            const size_t n = loop.vertices.size();
            for (size_t i = 0; i < n; ++i) {
                const uint32 a = loop.vertices[i];
                const uint32 b = loop.vertices[(i + 1) % n];
                const uint32 aInner =
                    static_cast<uint32>(oldVertexCount + a);
                const uint32 bInner =
                    static_cast<uint32>(oldVertexCount + b);
                uint32 ownerFace = 0;
                MeshFaceMaterial material;
                if (MeshEditDetail::FindDirectedFace(oldIndices, a, b,
                                                     ownerFace) &&
                    ownerFace < oldFaceMaterials.size())
                    material = oldFaceMaterials[ownerFace];
                indices.push_back(b);
                indices.push_back(a);
                indices.push_back(aInner);
                faceMaterials.push_back(material);
                indices.push_back(b);
                indices.push_back(aInner);
                indices.push_back(bInner);
                faceMaterials.push_back(material);
            }
        }
        Mesh result = mesh;
        result.SetVertices(std::move(vertices));
        result.SetIndices(std::move(indices));
        if (!oldFlags.empty()) result.SetVertexFlags(std::move(flags));
        result.SetSpans(hadSpans
                            ? RebuildMeshSpansFromFaceMaterials(faceMaterials,
                                                                oldSpans)
                            : std::vector<MeshSpan>{});
        mesh = std::move(result);
        return true;
    }

    /// Clips the whole mesh against an infinite plane, keeping the positive
    /// (or negative) half-space and optionally capping the cut boundary with
    /// a triangle fan. Triangles crossing the plane are split with linearly
    /// interpolated vertex attributes and deduplicated edge intersections;
    /// materials/spans are preserved. Rejects degenerate planes, meshes with
    /// no clipping result or non-finite data without mutating the mesh.
    inline bool ClipMeshByPlane(Mesh& mesh, const Vec3& planePoint,
                                const Vec3& planeNormal, bool keepPositive = true,
                                bool fillCap = true) {
        if (!ValidateMeshIndices(mesh) || !IsFiniteVec3(planePoint) ||
            !IsFiniteVec3(planeNormal))
            return false;
        const float normalLength = Vec3::Length(planeNormal);
        if (!std::isfinite(normalLength) || normalLength <= 1e-8f)
            return false;
        const Vec3 normal(planeNormal.x / normalLength,
                          planeNormal.y / normalLength,
                          planeNormal.z / normalLength);
        const std::vector<Vertex3D> oldVertices = mesh.GetVertices();
        const std::vector<uint32> oldIndices = mesh.GetIndices();
        if (oldVertices.empty() || oldIndices.empty()) return false;
        const std::vector<uint8_t> oldFlags = mesh.GetVertexFlags();
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);
        const float eps = 1e-6f;
        const auto signedDistance = [&](const Vec3& p) {
            return (p.x - planePoint.x) * normal.x +
                   (p.y - planePoint.y) * normal.y +
                   (p.z - planePoint.z) * normal.z;
        };
        const auto isInside = [&](float d) {
            return keepPositive ? d >= -eps : d <= eps;
        };
        const auto lerpFloat = [](float a, float b, float t) {
            return a + (b - a) * t;
        };
        const auto lerpVertex = [&](const Vertex3D& a, const Vertex3D& b,
                                    float t) {
            Vertex3D out = a;
            out.position.x = lerpFloat(a.position.x, b.position.x, t);
            out.position.y = lerpFloat(a.position.y, b.position.y, t);
            out.position.z = lerpFloat(a.position.z, b.position.z, t);
            out.normal.x = lerpFloat(a.normal.x, b.normal.x, t);
            out.normal.y = lerpFloat(a.normal.y, b.normal.y, t);
            out.normal.z = lerpFloat(a.normal.z, b.normal.z, t);
            const float nLen = Vec3::Length(out.normal);
            if (nLen > 1e-8f)
                out.normal = Vec3(out.normal.x / nLen, out.normal.y / nLen,
                                  out.normal.z / nLen);
            else
                out.normal = a.normal;
            out.texCoord.x = lerpFloat(a.texCoord.x, b.texCoord.x, t);
            out.texCoord.y = lerpFloat(a.texCoord.y, b.texCoord.y, t);
            for (int c = 0; c < 4; ++c) {
                out.tangent[c] = lerpFloat(a.tangent[c], b.tangent[c], t);
                out.color[c] = lerpFloat(a.color[c], b.color[c], t);
            }
            out.uv1.x = lerpFloat(a.uv1.x, b.uv1.x, t);
            out.uv1.y = lerpFloat(a.uv1.y, b.uv1.y, t);
            out.uv2.x = lerpFloat(a.uv2.x, b.uv2.x, t);
            out.uv2.y = lerpFloat(a.uv2.y, b.uv2.y, t);
            return out;
        };

        std::vector<Vertex3D> vertices = oldVertices;
        std::vector<uint8_t> flags = oldFlags;
        std::vector<uint32> indices;
        std::vector<MeshFaceMaterial> faceMaterials;
        std::map<uint64, uint32> intersectionCache;
        bool droppedAny = false;
        const size_t faceCount = oldIndices.size() / 3u;
        for (size_t face = 0; face < faceCount; ++face) {
            uint32 corners[3] = {oldIndices[face * 3],
                                 oldIndices[face * 3 + 1],
                                 oldIndices[face * 3 + 2]};
            float distances[3];
            bool inside[3];
            bool anyInside = false;
            bool allInside = true;
            for (int i = 0; i < 3; ++i) {
                if (!IsFiniteVec3(oldVertices[corners[i]].position))
                    return false;
                distances[i] =
                    signedDistance(oldVertices[corners[i]].position);
                inside[i] = isInside(distances[i]);
                anyInside = anyInside || inside[i];
                allInside = allInside && inside[i];
            }
            const MeshFaceMaterial material =
                face < oldFaceMaterials.size() ? oldFaceMaterials[face]
                                               : MeshFaceMaterial{};
            if (allInside) {
                indices.push_back(corners[0]);
                indices.push_back(corners[1]);
                indices.push_back(corners[2]);
                faceMaterials.push_back(material);
                continue;
            }
            droppedAny = true;
            if (!anyInside) continue;
            std::vector<uint32> polygon;
            polygon.reserve(4);
            for (int i = 0; i < 3; ++i) {
                const int j = (i + 1) % 3;
                if (inside[i] &&
                    (polygon.empty() || polygon.back() != corners[i]))
                    polygon.push_back(corners[i]);
                if (inside[i] == inside[j]) continue;
                const uint32 a = corners[i];
                const uint32 b = corners[j];
                const float da = distances[i];
                const float db = distances[j];
                const bool aOnPlane = std::fabs(da) <= eps;
                const bool bOnPlane = std::fabs(db) <= eps;
                uint32 intersection = 0;
                if (aOnPlane) {
                    intersection = a;
                } else if (bOnPlane) {
                    intersection = b;
                } else {
                    const uint64 key = MeshDirectedEdgeKey(
                        (std::min)(a, b), (std::max)(a, b));
                    auto it = intersectionCache.find(key);
                    if (it != intersectionCache.end()) {
                        intersection = it->second;
                    } else {
                        const float denom = da - db;
                        if (std::fabs(denom) <= 1e-12f) return false;
                        const float t = (std::max)(
                            0.0f, (std::min)(1.0f, da / denom));
                        Vertex3D created =
                            lerpVertex(oldVertices[a], oldVertices[b], t);
                        if (!IsFiniteVec3(created.position)) return false;
                        intersection =
                            static_cast<uint32>(vertices.size());
                        vertices.push_back(created);
                        if (!oldFlags.empty()) flags.push_back(0u);
                        intersectionCache.emplace(key, intersection);
                    }
                }
                if (polygon.empty() || polygon.back() != intersection)
                    polygon.push_back(intersection);
            }
            if (polygon.size() >= 2 && polygon.front() == polygon.back())
                polygon.pop_back();
            if (polygon.size() < 3u) continue;
            for (size_t i = 1; i + 1 < polygon.size(); ++i) {
                if (polygon[0] == polygon[i] ||
                    polygon[i] == polygon[i + 1] ||
                    polygon[0] == polygon[i + 1])
                    continue;
                indices.push_back(polygon[0]);
                indices.push_back(polygon[i]);
                indices.push_back(polygon[i + 1]);
                faceMaterials.push_back(material);
            }
        }
        if (!droppedAny || indices.empty()) return false;
        Mesh result = mesh;
        result.SetVertices(std::move(vertices));
        result.SetIndices(std::move(indices));
        if (!oldFlags.empty()) result.SetVertexFlags(std::move(flags));
        result.SetSpans(hadSpans
                            ? RebuildMeshSpansFromFaceMaterials(faceMaterials,
                                                                oldSpans)
                            : std::vector<MeshSpan>{});
        // Drop vertices that were only used by removed triangles so the
        // clipped mesh does not retain stale geometry outside the half-space.
        ApplyMeshVertexRemap(result, {});
        if (fillCap) {
            const std::vector<MeshBoundaryLoop> loops =
                FindMeshBoundaryLoops(result);
            const std::vector<Vertex3D> capVertices = result.GetVertices();
            const std::vector<uint32> capIndices = result.GetIndices();
            const std::vector<MeshFaceMaterial> capFaceMaterials =
                CaptureMeshFaceMaterials(result);
            std::vector<Vertex3D> capOut = capVertices;
            std::vector<uint8_t> capFlags = result.GetVertexFlags();
            const bool capHadFlags = !capFlags.empty();
            std::vector<uint32> capIndexOut = capIndices;
            std::vector<MeshFaceMaterial> capMaterials = capFaceMaterials;
            bool addedCap = false;
            const float capEps = 1e-4f;
            for (const MeshBoundaryLoop& loop : loops) {
                if (loop.vertices.size() < 3u) continue;
                bool allOnPlane = true;
                for (uint32 v : loop.vertices) {
                    if (std::fabs(
                            signedDistance(capVertices[v].position)) >
                        capEps) {
                        allOnPlane = false;
                        break;
                    }
                }
                if (!allOnPlane) continue;
                Vec3 center(0.0f, 0.0f, 0.0f);
                Vec2 uvSum(0.0f, 0.0f);
                for (uint32 v : loop.vertices) {
                    center.x += capVertices[v].position.x;
                    center.y += capVertices[v].position.y;
                    center.z += capVertices[v].position.z;
                    uvSum.x += capVertices[v].texCoord.x;
                    uvSum.y += capVertices[v].texCoord.y;
                }
                const float inv =
                    1.0f / static_cast<float>(loop.vertices.size());
                center.x *= inv;
                center.y *= inv;
                center.z *= inv;
                uvSum.x *= inv;
                uvSum.y *= inv;
                Vertex3D created = capVertices[loop.vertices.front()];
                created.position = center;
                created.texCoord = uvSum;
                created.normal = keepPositive
                                     ? Vec3(-normal.x, -normal.y, -normal.z)
                                     : normal;
                const uint32 centerIndex =
                    static_cast<uint32>(capOut.size());
                capOut.push_back(created);
                if (capHadFlags) capFlags.push_back(0u);
                for (size_t i = 0; i < loop.vertices.size(); ++i) {
                    const uint32 v0 = loop.vertices[i];
                    const uint32 v1 =
                        loop.vertices[(i + 1) % loop.vertices.size()];
                    uint32 ownerFace = 0;
                    MeshFaceMaterial material;
                    if (MeshEditDetail::FindDirectedFace(capIndices, v0, v1,
                                                         ownerFace) &&
                        ownerFace < capFaceMaterials.size())
                        material = capFaceMaterials[ownerFace];
                    capIndexOut.push_back(centerIndex);
                    capIndexOut.push_back(v1);
                    capIndexOut.push_back(v0);
                    capMaterials.push_back(material);
                }
                addedCap = true;
            }
            if (addedCap) {
                result.SetVertices(std::move(capOut));
                result.SetIndices(std::move(capIndexOut));
                if (capHadFlags) result.SetVertexFlags(std::move(capFlags));
                result.SetSpans(hadSpans
                                    ? RebuildMeshSpansFromFaceMaterials(
                                          capMaterials, oldSpans)
                                    : std::vector<MeshSpan>{});
            }
        }
        mesh = std::move(result);
        return true;
    }

    /// Bisects the mesh with an infinite plane while keeping both sides:
    /// crossing triangles are split into positive and negative polygons that
    /// share deduplicated, attribute-interpolated intersection vertices.
    /// Materials/spans are preserved; the surface topology stays closed.
    /// Degenerate planes, non-finite data or a plane that crosses no triangle
    /// fail without mutating the mesh.
    inline bool BisectMeshByPlane(Mesh& mesh, const Vec3& planePoint,
                                  const Vec3& planeNormal) {
        if (!ValidateMeshIndices(mesh) || !IsFiniteVec3(planePoint) ||
            !IsFiniteVec3(planeNormal))
            return false;
        const float normalLength = Vec3::Length(planeNormal);
        if (!std::isfinite(normalLength) || normalLength <= 1e-8f)
            return false;
        const Vec3 normal(planeNormal.x / normalLength,
                          planeNormal.y / normalLength,
                          planeNormal.z / normalLength);
        const std::vector<Vertex3D> oldVertices = mesh.GetVertices();
        const std::vector<uint32> oldIndices = mesh.GetIndices();
        if (oldVertices.empty() || oldIndices.empty()) return false;
        const std::vector<uint8_t> oldFlags = mesh.GetVertexFlags();
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);
        const float eps = 1e-6f;
        const auto signedDistance = [&](const Vec3& p) {
            return (p.x - planePoint.x) * normal.x +
                   (p.y - planePoint.y) * normal.y +
                   (p.z - planePoint.z) * normal.z;
        };
        const auto lerpFloat = [](float a, float b, float t) {
            return a + (b - a) * t;
        };
        const auto lerpVertex = [&](const Vertex3D& a, const Vertex3D& b,
                                    float t) {
            Vertex3D out = a;
            out.position.x = lerpFloat(a.position.x, b.position.x, t);
            out.position.y = lerpFloat(a.position.y, b.position.y, t);
            out.position.z = lerpFloat(a.position.z, b.position.z, t);
            out.normal.x = lerpFloat(a.normal.x, b.normal.x, t);
            out.normal.y = lerpFloat(a.normal.y, b.normal.y, t);
            out.normal.z = lerpFloat(a.normal.z, b.normal.z, t);
            const float nLen = Vec3::Length(out.normal);
            if (nLen > 1e-8f)
                out.normal = Vec3(out.normal.x / nLen, out.normal.y / nLen,
                                  out.normal.z / nLen);
            else
                out.normal = a.normal;
            out.texCoord.x = lerpFloat(a.texCoord.x, b.texCoord.x, t);
            out.texCoord.y = lerpFloat(a.texCoord.y, b.texCoord.y, t);
            for (int c = 0; c < 4; ++c) {
                out.tangent[c] = lerpFloat(a.tangent[c], b.tangent[c], t);
                out.color[c] = lerpFloat(a.color[c], b.color[c], t);
            }
            out.uv1.x = lerpFloat(a.uv1.x, b.uv1.x, t);
            out.uv1.y = lerpFloat(a.uv1.y, b.uv1.y, t);
            out.uv2.x = lerpFloat(a.uv2.x, b.uv2.x, t);
            out.uv2.y = lerpFloat(a.uv2.y, b.uv2.y, t);
            return out;
        };

        std::vector<Vertex3D> vertices = oldVertices;
        std::vector<uint8_t> flags = oldFlags;
        std::vector<uint32> indices;
        indices.reserve(oldIndices.size());
        std::vector<MeshFaceMaterial> faceMaterials;
        faceMaterials.reserve(oldFaceMaterials.size());
        std::map<uint64, uint32> intersectionCache;
        bool splitAny = false;
        const size_t faceCount = oldIndices.size() / 3u;
        for (size_t face = 0; face < faceCount; ++face) {
            const uint32 corners[3] = {oldIndices[face * 3],
                                       oldIndices[face * 3 + 1],
                                       oldIndices[face * 3 + 2]};
            float distances[3];
            bool hasPositive = false;
            bool hasNegative = false;
            for (int i = 0; i < 3; ++i) {
                if (!IsFiniteVec3(oldVertices[corners[i]].position))
                    return false;
                distances[i] =
                    signedDistance(oldVertices[corners[i]].position);
                if (distances[i] > eps) hasPositive = true;
                if (distances[i] < -eps) hasNegative = true;
            }
            const MeshFaceMaterial material =
                face < oldFaceMaterials.size() ? oldFaceMaterials[face]
                                               : MeshFaceMaterial{};
            if (!(hasPositive && hasNegative)) {
                indices.push_back(corners[0]);
                indices.push_back(corners[1]);
                indices.push_back(corners[2]);
                faceMaterials.push_back(material);
                continue;
            }
            splitAny = true;
            for (int side = 0; side < 2; ++side) {
                const bool keepPositive = side == 0;
                const auto isInside = [&](float d) {
                    return keepPositive ? d >= -eps : d <= eps;
                };
                std::vector<uint32> polygon;
                polygon.reserve(4);
                for (int i = 0; i < 3; ++i) {
                    const int j = (i + 1) % 3;
                    const bool inA = isInside(distances[i]);
                    const bool inB = isInside(distances[j]);
                    if (inA &&
                        (polygon.empty() || polygon.back() != corners[i]))
                        polygon.push_back(corners[i]);
                    if (inA == inB) continue;
                    // Edge (corners[i] -> corners[j]) endpoints.
                    const uint32 from = corners[i];
                    const uint32 to = corners[j];
                    const float da = distances[i];
                    const float db = distances[j];
                    const bool fromOnPlane = std::fabs(da) <= eps;
                    const bool toOnPlane = std::fabs(db) <= eps;
                    uint32 intersection = 0;
                    if (fromOnPlane) {
                        intersection = from;
                    } else if (toOnPlane) {
                        intersection = to;
                    } else {
                        const uint64 key = MeshDirectedEdgeKey(
                            (std::min)(from, to), (std::max)(from, to));
                        auto it = intersectionCache.find(key);
                        if (it != intersectionCache.end()) {
                            intersection = it->second;
                        } else {
                            const float denom = da - db;
                            if (std::fabs(denom) <= 1e-12f) return false;
                            const float t = (std::max)(
                                0.0f, (std::min)(1.0f, da / denom));
                            Vertex3D created = lerpVertex(oldVertices[from],
                                                          oldVertices[to], t);
                            if (!IsFiniteVec3(created.position)) return false;
                            intersection =
                                static_cast<uint32>(vertices.size());
                            vertices.push_back(created);
                            if (!oldFlags.empty()) flags.push_back(0u);
                            intersectionCache.emplace(key, intersection);
                        }
                    }
                    if (polygon.empty() || polygon.back() != intersection)
                        polygon.push_back(intersection);
                }
                if (polygon.size() >= 2 && polygon.front() == polygon.back())
                    polygon.pop_back();
                if (polygon.size() < 3u) continue;
                for (size_t i = 1; i + 1 < polygon.size(); ++i) {
                    if (polygon[0] == polygon[i] ||
                        polygon[i] == polygon[i + 1] ||
                        polygon[0] == polygon[i + 1])
                        continue;
                    indices.push_back(polygon[0]);
                    indices.push_back(polygon[i]);
                    indices.push_back(polygon[i + 1]);
                    faceMaterials.push_back(material);
                }
            }
        }
        if (!splitAny) return false;
        Mesh result = mesh;
        result.SetVertices(std::move(vertices));
        result.SetIndices(std::move(indices));
        if (!oldFlags.empty()) result.SetVertexFlags(std::move(flags));
        result.SetSpans(hadSpans
                            ? RebuildMeshSpansFromFaceMaterials(faceMaterials,
                                                                oldSpans)
                            : std::vector<MeshSpan>{});
        mesh = std::move(result);
        return true;
    }

    /// Twists selected vertices around an axis line through @p pivot:
    /// the rotation angle is 0 at the minimum axis coordinate and
    /// @p angleDegrees at the maximum axis coordinate (linear along the
    /// axis). Positions, normals and tangents rotate coherently. Rejects
    /// degenerate extents, zero/non-finite angles and invalid axes/vertices.
    /// All-or-nothing.
    inline bool TwistMeshVertices(Mesh& mesh,
                                  const std::vector<uint32>& vertices,
                                  int axis, float angleDegrees,
                                  const Vec3& pivot) {
        if (!ValidateMeshIndices(mesh) || vertices.empty() || axis < 0 ||
            axis > 2 || !std::isfinite(angleDegrees) || angleDegrees == 0.0f ||
            !IsFiniteVec3(pivot))
            return false;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        std::vector<uint32> selected;
        for (uint32 v : vertices) {
            if (v >= oldVertices.size()) return false;
            if (!IsFiniteVec3(oldVertices[v].position)) return false;
            if (std::find(selected.begin(), selected.end(), v) ==
                selected.end())
                selected.push_back(v);
        }
        if (selected.empty()) return false;
        float minCoord = oldVertices[selected.front()].position[axis];
        float maxCoord = minCoord;
        for (uint32 v : selected) {
            const float c = oldVertices[v].position[axis];
            minCoord = (std::min)(minCoord, c);
            maxCoord = (std::max)(maxCoord, c);
        }
        const float extent = maxCoord - minCoord;
        if (!std::isfinite(extent) || extent <= 1e-8f) return false;
        std::vector<Vertex3D> updated = oldVertices;
        for (uint32 v : selected) {
            const float t =
                (oldVertices[v].position[axis] - minCoord) / extent;
            Mat4 rotation;
            if (!MakeRotationAroundAxis(pivot, axis, angleDegrees * t,
                                        rotation))
                return false;
            const float* m = rotation.data;
            const Vertex3D& src = oldVertices[v];
            Vertex3D& dst = updated[v];
            dst.position = Vec3(
                m[0] * src.position.x + m[4] * src.position.y +
                    m[8] * src.position.z + m[12],
                m[1] * src.position.x + m[5] * src.position.y +
                    m[9] * src.position.z + m[13],
                m[2] * src.position.x + m[6] * src.position.y +
                    m[10] * src.position.z + m[14]);
            Vec3 n(m[0] * src.normal.x + m[4] * src.normal.y +
                       m[8] * src.normal.z,
                   m[1] * src.normal.x + m[5] * src.normal.y +
                       m[9] * src.normal.z,
                   m[2] * src.normal.x + m[6] * src.normal.y +
                       m[10] * src.normal.z);
            const float nLen = Vec3::Length(n);
            if (nLen > 1e-8f)
                dst.normal = Vec3(n.x / nLen, n.y / nLen, n.z / nLen);
            Vec3 tangent(m[0] * src.tangent.x + m[4] * src.tangent.y +
                             m[8] * src.tangent.z,
                         m[1] * src.tangent.x + m[5] * src.tangent.y +
                             m[9] * src.tangent.z,
                         m[2] * src.tangent.x + m[6] * src.tangent.y +
                             m[10] * src.tangent.z);
            const float tLen = Vec3::Length(tangent);
            if (tLen > 1e-8f)
                tangent = Vec3(tangent.x / tLen, tangent.y / tLen,
                               tangent.z / tLen);
            dst.tangent = Vec4(tangent.x, tangent.y, tangent.z,
                               src.tangent.w);
            if (!IsFiniteVec3(dst.position)) return false;
        }
        Mesh result = mesh;
        result.SetVertices(std::move(updated));
        mesh = std::move(result);
        return true;
    }

    /// Tapers selected vertices perpendicular to an axis line through
    /// @p pivot: perpendicular scale is 1 at the minimum axis coordinate and
    /// @p factor at the maximum (linear along the axis). Normals/tangents
    /// receive the inverse perpendicular scale. factor must be finite,
    /// positive and not 1; degenerate extents reject. All-or-nothing.
    inline bool TaperMeshVertices(Mesh& mesh,
                                  const std::vector<uint32>& vertices,
                                  int axis, float factor,
                                  const Vec3& pivot) {
        if (!ValidateMeshIndices(mesh) || vertices.empty() || axis < 0 ||
            axis > 2 || !std::isfinite(factor) || factor <= 0.0f ||
            factor == 1.0f || !IsFiniteVec3(pivot))
            return false;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        std::vector<uint32> selected;
        for (uint32 v : vertices) {
            if (v >= oldVertices.size()) return false;
            if (!IsFiniteVec3(oldVertices[v].position)) return false;
            if (std::find(selected.begin(), selected.end(), v) ==
                selected.end())
                selected.push_back(v);
        }
        if (selected.empty()) return false;
        float minCoord = oldVertices[selected.front()].position[axis];
        float maxCoord = minCoord;
        for (uint32 v : selected) {
            const float c = oldVertices[v].position[axis];
            minCoord = (std::min)(minCoord, c);
            maxCoord = (std::max)(maxCoord, c);
        }
        const float extent = maxCoord - minCoord;
        if (!std::isfinite(extent) || extent <= 1e-8f) return false;
        const int a0 = (axis + 1) % 3;
        const int a1 = (axis + 2) % 3;
        std::vector<Vertex3D> updated = oldVertices;
        for (uint32 v : selected) {
            const float t =
                (oldVertices[v].position[axis] - minCoord) / extent;
            const float scale = 1.0f + (factor - 1.0f) * t;
            if (!std::isfinite(scale) || scale <= 1e-8f) return false;
            Vertex3D& dst = updated[v];
            const Vertex3D& src = oldVertices[v];
            dst.position[a0] =
                pivot[a0] + (src.position[a0] - pivot[a0]) * scale;
            dst.position[a1] =
                pivot[a1] + (src.position[a1] - pivot[a1]) * scale;
            const float inv = 1.0f / scale;
            Vec3 n = src.normal;
            n[a0] *= inv;
            n[a1] *= inv;
            const float nLen = Vec3::Length(n);
            if (nLen > 1e-8f)
                dst.normal = Vec3(n.x / nLen, n.y / nLen, n.z / nLen);
            Vec3 tangent(src.tangent.x, src.tangent.y, src.tangent.z);
            tangent[a0] *= inv;
            tangent[a1] *= inv;
            const float tLen = Vec3::Length(tangent);
            if (tLen > 1e-8f)
                tangent = Vec3(tangent.x / tLen, tangent.y / tLen,
                               tangent.z / tLen);
            dst.tangent = Vec4(tangent.x, tangent.y, tangent.z,
                               src.tangent.w);
            if (!IsFiniteVec3(dst.position)) return false;
        }
        Mesh result = mesh;
        result.SetVertices(std::move(updated));
        mesh = std::move(result);
        return true;
    }

    /// Extrudes a connected face selection as one region: selected vertices
    /// are duplicated once and translated by @p offset (normals/tangents kept
    /// transformed only by translation), selected faces are replaced by the
    /// moved cap faces, and only region-boundary edges receive side walls
    /// (interior edges do not). Unselected faces and materials/spans are
    /// preserved; unreferenced old interior vertices are compacted away.
    /// Rejects empty/invalid selection, non-finite or zero offsets and leaves
    /// the mesh untouched on failure.
    inline bool ExtrudeMeshFaceRegion(Mesh& mesh,
                                      const std::vector<uint32>& faces,
                                      const Vec3& offset) {
        if (!ValidateMeshIndices(mesh) || faces.empty() ||
            !IsFiniteVec3(offset) ||
            (offset.x == 0.0f && offset.y == 0.0f && offset.z == 0.0f))
            return false;
        const std::vector<uint32>& oldIndices = mesh.GetIndices();
        const size_t faceCount = oldIndices.size() / 3u;
        if (faceCount == 0u) return false;
        std::vector<uint32> uniqueFaces;
        for (uint32 face : faces) {
            if (face >= faceCount) return false;
            if (std::find(uniqueFaces.begin(), uniqueFaces.end(), face) ==
                uniqueFaces.end())
                uniqueFaces.push_back(face);
        }
        std::sort(uniqueFaces.begin(), uniqueFaces.end());
        const std::unordered_set<uint32> selected(uniqueFaces.begin(),
                                                  uniqueFaces.end());
        std::map<uint64, uint32> edgeUseCount;
        std::vector<uint32> selectedVertices;
        for (uint32 face : uniqueFaces) {
            for (int e = 0; e < 3; ++e) {
                const uint32 a = oldIndices[face * 3 + e];
                const uint32 b = oldIndices[face * 3 + (e + 1) % 3];
                ++edgeUseCount[MeshDirectedEdgeKey(
                    (std::min)(a, b), (std::max)(a, b))];
                if (std::find(selectedVertices.begin(),
                              selectedVertices.end(), a) ==
                    selectedVertices.end())
                    selectedVertices.push_back(a);
            }
        }
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        for (uint32 v : selectedVertices) {
            if (!IsFiniteVec3(oldVertices[v].position)) return false;
        }
        const std::vector<uint8_t> oldFlags = mesh.GetVertexFlags();
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);
        std::vector<Vertex3D> vertices = oldVertices;
        std::vector<uint8_t> flags = oldFlags;
        std::unordered_map<uint32, uint32> moved;
        for (uint32 v : selectedVertices) {
            Vertex3D created = oldVertices[v];
            created.position.x += offset.x;
            created.position.y += offset.y;
            created.position.z += offset.z;
            if (!IsFiniteVec3(created.position)) return false;
            moved[v] = static_cast<uint32>(vertices.size());
            vertices.push_back(created);
            if (!oldFlags.empty()) flags.push_back(0u);
        }
        std::vector<uint32> indices;
        indices.reserve(oldIndices.size() + uniqueFaces.size() * 12u);
        std::vector<MeshFaceMaterial> faceMaterials;
        faceMaterials.reserve(faceMaterials.size());
        for (size_t face = 0; face < faceCount; ++face) {
            if (selected.count(static_cast<uint32>(face)) != 0) continue;
            indices.push_back(oldIndices[face * 3]);
            indices.push_back(oldIndices[face * 3 + 1]);
            indices.push_back(oldIndices[face * 3 + 2]);
            faceMaterials.push_back(face < oldFaceMaterials.size()
                                        ? oldFaceMaterials[face]
                                        : MeshFaceMaterial{});
        }
        // Moved cap faces replace the selected faces in place.
        for (uint32 face : uniqueFaces) {
            const uint32 a = oldIndices[face * 3];
            const uint32 b = oldIndices[face * 3 + 1];
            const uint32 c = oldIndices[face * 3 + 2];
            indices.push_back(moved[a]);
            indices.push_back(moved[b]);
            indices.push_back(moved[c]);
            faceMaterials.push_back(face < oldFaceMaterials.size()
                                        ? oldFaceMaterials[face]
                                        : MeshFaceMaterial{});
        }
        // Side walls only along region-boundary edges.
        for (uint32 face : uniqueFaces) {
            const MeshFaceMaterial material =
                face < oldFaceMaterials.size() ? oldFaceMaterials[face]
                                               : MeshFaceMaterial{};
            for (int e = 0; e < 3; ++e) {
                const uint32 a = oldIndices[face * 3 + e];
                const uint32 b = oldIndices[face * 3 + (e + 1) % 3];
                const uint64 key = MeshDirectedEdgeKey(
                    (std::min)(a, b), (std::max)(a, b));
                if (edgeUseCount[key] != 1u) continue;
                const uint32 na = moved[a];
                const uint32 nb = moved[b];
                indices.push_back(a);
                indices.push_back(b);
                indices.push_back(nb);
                faceMaterials.push_back(material);
                indices.push_back(a);
                indices.push_back(nb);
                indices.push_back(na);
                faceMaterials.push_back(material);
            }
        }
        Mesh result = mesh;
        result.SetVertices(std::move(vertices));
        result.SetIndices(std::move(indices));
        if (!oldFlags.empty()) result.SetVertexFlags(std::move(flags));
        result.SetSpans(hadSpans
                            ? RebuildMeshSpansFromFaceMaterials(faceMaterials,
                                                                oldSpans)
                            : std::vector<MeshSpan>{});
        ApplyMeshVertexRemap(result, {});
        if (!ValidateMeshIndices(result)) return false;
        mesh = std::move(result);
        return true;
    }

    /// Rigidly transforms a face region (extrude-region topology with an
    /// arbitrary affine transform instead of a translation) and returns the
    /// new cap face indices through @p outCapFaces. Used by Spin; validates
    /// finite matrices, valid/non-degenerate selected faces and leaves the
    /// mesh untouched on failure.
    inline bool ExtrudeMeshFaceRegionTransformed(
        Mesh& mesh, const std::vector<uint32>& faces, const Mat4& transform,
        std::vector<uint32>* outCapFaces = nullptr) {
        if (!ValidateMeshIndices(mesh) || faces.empty()) return false;
        for (float value : transform.data) {
            if (!std::isfinite(value)) return false;
        }
        const std::vector<uint32>& oldIndices = mesh.GetIndices();
        const size_t faceCount = oldIndices.size() / 3u;
        if (faceCount == 0u) return false;
        std::vector<uint32> uniqueFaces;
        for (uint32 face : faces) {
            if (face >= faceCount) return false;
            if (std::find(uniqueFaces.begin(), uniqueFaces.end(), face) ==
                uniqueFaces.end())
                uniqueFaces.push_back(face);
        }
        std::sort(uniqueFaces.begin(), uniqueFaces.end());
        for (uint32 face : uniqueFaces) {
            Vec3 normal;
            if (!ComputeMeshFaceNormal(mesh, face, normal)) return false;
        }
        const std::unordered_set<uint32> selected(uniqueFaces.begin(),
                                                  uniqueFaces.end());
        std::map<uint64, uint32> edgeUseCount;
        std::vector<uint32> selectedVertices;
        for (uint32 face : uniqueFaces) {
            for (int e = 0; e < 3; ++e) {
                const uint32 a = oldIndices[face * 3 + e];
                const uint32 b = oldIndices[face * 3 + (e + 1) % 3];
                ++edgeUseCount[MeshDirectedEdgeKey(
                    (std::min)(a, b), (std::max)(a, b))];
                if (std::find(selectedVertices.begin(),
                              selectedVertices.end(), a) ==
                    selectedVertices.end())
                    selectedVertices.push_back(a);
            }
        }
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        for (uint32 v : selectedVertices) {
            if (!IsFiniteVec3(oldVertices[v].position)) return false;
        }
        const float* m = transform.data;
        const std::vector<uint8_t> oldFlags = mesh.GetVertexFlags();
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);
        std::vector<Vertex3D> vertices = oldVertices;
        std::vector<uint8_t> flags = oldFlags;
        std::unordered_map<uint32, uint32> moved;
        for (uint32 v : selectedVertices) {
            const Vertex3D& src = oldVertices[v];
            Vertex3D created = src;
            const Vec3& p = src.position;
            created.position = Vec3(
                m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12],
                m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
                m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]);
            if (!IsFiniteVec3(created.position)) return false;
            Vec3 n(m[0] * src.normal.x + m[4] * src.normal.y +
                       m[8] * src.normal.z,
                   m[1] * src.normal.x + m[5] * src.normal.y +
                       m[9] * src.normal.z,
                   m[2] * src.normal.x + m[6] * src.normal.y +
                       m[10] * src.normal.z);
            const float nLen = Vec3::Length(n);
            if (nLen > 1e-8f)
                created.normal = Vec3(n.x / nLen, n.y / nLen, n.z / nLen);
            Vec3 t(m[0] * src.tangent.x + m[4] * src.tangent.y +
                       m[8] * src.tangent.z,
                   m[1] * src.tangent.x + m[5] * src.tangent.y +
                       m[9] * src.tangent.z,
                   m[2] * src.tangent.x + m[6] * src.tangent.y +
                       m[10] * src.tangent.z);
            const float tLen = Vec3::Length(t);
            if (tLen > 1e-8f)
                t = Vec3(t.x / tLen, t.y / tLen, t.z / tLen);
            created.tangent = Vec4(t.x, t.y, t.z, src.tangent.w);
            moved[v] = static_cast<uint32>(vertices.size());
            vertices.push_back(created);
            if (!oldFlags.empty()) flags.push_back(0u);
        }
        std::vector<uint32> indices;
        indices.reserve(oldIndices.size() + uniqueFaces.size() * 24u);
        std::vector<MeshFaceMaterial> faceMaterials;
        for (size_t face = 0; face < faceCount; ++face) {
            if (selected.count(static_cast<uint32>(face)) != 0) continue;
            indices.push_back(oldIndices[face * 3]);
            indices.push_back(oldIndices[face * 3 + 1]);
            indices.push_back(oldIndices[face * 3 + 2]);
            faceMaterials.push_back(face < oldFaceMaterials.size()
                                        ? oldFaceMaterials[face]
                                        : MeshFaceMaterial{});
        }
        const size_t capFaceStart = faceMaterials.size();
        for (uint32 face : uniqueFaces) {
            const uint32 a = oldIndices[face * 3];
            const uint32 b = oldIndices[face * 3 + 1];
            const uint32 c = oldIndices[face * 3 + 2];
            indices.push_back(moved[a]);
            indices.push_back(moved[b]);
            indices.push_back(moved[c]);
            faceMaterials.push_back(face < oldFaceMaterials.size()
                                        ? oldFaceMaterials[face]
                                        : MeshFaceMaterial{});
        }
        for (uint32 face : uniqueFaces) {
            const MeshFaceMaterial material =
                face < oldFaceMaterials.size() ? oldFaceMaterials[face]
                                               : MeshFaceMaterial{};
            for (int e = 0; e < 3; ++e) {
                const uint32 a = oldIndices[face * 3 + e];
                const uint32 b = oldIndices[face * 3 + (e + 1) % 3];
                const uint64 key = MeshDirectedEdgeKey(
                    (std::min)(a, b), (std::max)(a, b));
                if (edgeUseCount[key] != 1u) continue;
                const uint32 na = moved[a];
                const uint32 nb = moved[b];
                indices.push_back(a);
                indices.push_back(b);
                indices.push_back(nb);
                faceMaterials.push_back(material);
                indices.push_back(a);
                indices.push_back(nb);
                indices.push_back(na);
                faceMaterials.push_back(material);
            }
        }
        Mesh result = mesh;
        result.SetVertices(std::move(vertices));
        result.SetIndices(std::move(indices));
        if (!oldFlags.empty()) result.SetVertexFlags(std::move(flags));
        result.SetSpans(hadSpans
                            ? RebuildMeshSpansFromFaceMaterials(faceMaterials,
                                                                oldSpans)
                            : std::vector<MeshSpan>{});
        ApplyMeshVertexRemap(result, {});
        if (!ValidateMeshIndices(result)) return false;
        mesh = std::move(result);
        if (outCapFaces) {
            std::vector<uint32> capFaces;
            capFaces.reserve(uniqueFaces.size());
            for (size_t i = 0; i < uniqueFaces.size(); ++i)
                capFaces.push_back(static_cast<uint32>(capFaceStart + i));
            *outCapFaces = std::move(capFaces);
        }
        return true;
    }

    /// Inset Face Region: scales the selected connected region toward its
    /// vertex centroid by (1 - @p fraction) using the region-extrusion
    /// topology, producing an inner cap and a boundary strip without
    /// duplicating interior vertices. @p fraction must be finite in (0,1);
    /// invalid mesh/selection rejects untouched.
    inline bool InsetMeshFaceRegion(Mesh& mesh,
                                    const std::vector<uint32>& faces,
                                    float fraction) {
        if (!ValidateMeshIndices(mesh) || faces.empty() ||
            !std::isfinite(fraction) || fraction <= 0.0f ||
            fraction >= 1.0f)
            return false;
        const std::vector<uint32>& indices = mesh.GetIndices();
        const size_t faceCount = indices.size() / 3u;
        const std::vector<Vertex3D>& vertices = mesh.GetVertices();
        std::vector<uint32> uniqueVertices;
        for (uint32 face : faces) {
            if (face >= faceCount) return false;
            for (uint32 e = 0; e < 3u; ++e) {
                const uint32 v = indices[face * 3u + e];
                if (std::find(uniqueVertices.begin(), uniqueVertices.end(),
                              v) == uniqueVertices.end()) {
                    if (!IsFiniteVec3(vertices[v].position)) return false;
                    uniqueVertices.push_back(v);
                }
            }
        }
        if (uniqueVertices.empty()) return false;
        Vec3 center(0.0f, 0.0f, 0.0f);
        for (uint32 v : uniqueVertices) {
            center.x += vertices[v].position.x;
            center.y += vertices[v].position.y;
            center.z += vertices[v].position.z;
        }
        const float inv = 1.0f / static_cast<float>(uniqueVertices.size());
        center.x *= inv;
        center.y *= inv;
        center.z *= inv;
        Mat4 scale;
        if (!MakeScaleAbout(center, 1.0f - fraction, scale)) return false;
        return ExtrudeMeshFaceRegionTransformed(mesh, faces, scale, nullptr);
    }

    /// Spins a selected face region around @p pivot/@p axis in @p steps
    /// segments covering @p angleDegrees: each segment transforms the
    /// current cap and bridges its boundary to the previous ring, producing
    /// a swept surface with shared vertices and side walls. Rejects invalid
    /// mesh/selection/axis, non-finite values, zero angle or steps outside
    /// 1..64 without mutating the mesh (all-or-nothing).
    inline bool SpinMeshFaceRegion(Mesh& mesh,
                                   const std::vector<uint32>& faces,
                                   int axis, const Vec3& pivot,
                                   float angleDegrees, uint32 steps) {
        if (!ValidateMeshIndices(mesh) || faces.empty() || axis < 0 ||
            axis > 2 || !IsFiniteVec3(pivot) ||
            !std::isfinite(angleDegrees) || angleDegrees == 0.0f ||
            steps == 0u || steps > 64u)
            return false;
        Mesh working = mesh;
        std::vector<uint32> currentFaces;
        for (uint32 face : faces) {
            if (face >= working.GetIndices().size() / 3u) return false;
            if (std::find(currentFaces.begin(), currentFaces.end(), face) ==
                currentFaces.end())
                currentFaces.push_back(face);
        }
        const float stepAngle = angleDegrees / static_cast<float>(steps);
        if (!std::isfinite(stepAngle) || stepAngle == 0.0f) return false;
        for (uint32 step = 0; step < steps; ++step) {
            Mat4 rotation;
            if (!MakeRotationAroundAxis(pivot, axis, stepAngle, rotation))
                return false;
            std::vector<uint32> nextFaces;
            if (!ExtrudeMeshFaceRegionTransformed(working, currentFaces,
                                                  rotation, &nextFaces))
                return false;
            if (nextFaces.empty()) return false;
            currentFaces = std::move(nextFaces);
        }
        if (!ValidateMeshIndices(working)) return false;
        mesh = std::move(working);
        return true;
    }

    /// Screw face region: repeatedly extrudes the current cap by a combined
    /// rotation around @p axis through @p pivot (@p angleDegrees/steps per
    /// step) and translation along the axis (@p screwOffset/steps per step),
    /// bridging consecutive rings. Zero angle with non-zero pitch performs a
    /// straight stepped extrusion; zero angle and zero pitch are rejected.
    /// Rejects invalid mesh/faces/axis/pivot/parameters or steps outside
    /// 1..64; all-or-nothing.
    inline bool ScrewMeshFaceRegion(Mesh& mesh,
                                    const std::vector<uint32>& faces,
                                    int axis, const Vec3& pivot,
                                    float angleDegrees, uint32 steps,
                                    float screwOffset) {
        if (!ValidateMeshIndices(mesh) || faces.empty() || axis < 0 ||
            axis > 2 || !IsFiniteVec3(pivot) ||
            !std::isfinite(angleDegrees) || !std::isfinite(screwOffset) ||
            steps == 0u || steps > 64u ||
            (angleDegrees == 0.0f && screwOffset == 0.0f))
            return false;
        Mesh working = mesh;
        std::vector<uint32> currentFaces;
        for (uint32 face : faces) {
            if (face >= working.GetIndices().size() / 3u) return false;
            if (std::find(currentFaces.begin(), currentFaces.end(), face) ==
                currentFaces.end())
                currentFaces.push_back(face);
        }
        if (currentFaces.empty()) return false;
        const float stepAngle = angleDegrees / static_cast<float>(steps);
        const float stepOffset = screwOffset / static_cast<float>(steps);
        if (!std::isfinite(stepAngle) || !std::isfinite(stepOffset) ||
            (stepAngle == 0.0f && stepOffset == 0.0f))
            return false;
        Vec3 axisVector(0.0f, 0.0f, 0.0f);
        if (axis == 0)
            axisVector.x = 1.0f;
        else if (axis == 1)
            axisVector.y = 1.0f;
        else
            axisVector.z = 1.0f;
        for (uint32 step = 0; step < steps; ++step) {
            Mat4 transform;
            if (!MakeRotationAroundAxis(pivot, axis, stepAngle, transform))
                return false;
            transform.data[12] += axisVector.x * stepOffset;
            transform.data[13] += axisVector.y * stepOffset;
            transform.data[14] += axisVector.z * stepOffset;
            std::vector<uint32> nextFaces;
            if (!ExtrudeMeshFaceRegionTransformed(working, currentFaces,
                                                  transform, &nextFaces))
                return false;
            if (nextFaces.empty()) return false;
            currentFaces = std::move(nextFaces);
        }
        if (!ValidateMeshIndices(working)) return false;
        mesh = std::move(working);
        return true;
    }

    /// Bends selected vertices around an axis line: the coordinate along
    /// @p bendAxis maps to an arc in the (bendAxis, offsetAxis) plane with
    /// total sweep @p angleDegrees (0 at the minimum bend-axis coordinate,
    /// full angle at the maximum); vertices offset along
    /// @p offsetAxis follow the concentric arc around @p pivot[offsetAxis].
    /// Normals/tangents rotate by the local arc angle. Rejects equal/invalid
    /// axes, zero/non-finite angle, degenerate extent and invalid vertices;
    /// all-or-nothing.
    inline bool BendMeshVertices(Mesh& mesh,
                                 const std::vector<uint32>& vertices,
                                 int bendAxis, int offsetAxis,
                                 float angleDegrees, const Vec3& pivot) {
        if (!ValidateMeshIndices(mesh) || vertices.empty() || bendAxis < 0 ||
            bendAxis > 2 || offsetAxis < 0 || offsetAxis > 2 ||
            bendAxis == offsetAxis || !std::isfinite(angleDegrees) ||
            angleDegrees == 0.0f || !IsFiniteVec3(pivot))
            return false;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        std::vector<uint32> selected;
        for (uint32 v : vertices) {
            if (v >= oldVertices.size()) return false;
            if (!IsFiniteVec3(oldVertices[v].position)) return false;
            if (std::find(selected.begin(), selected.end(), v) ==
                selected.end())
                selected.push_back(v);
        }
        if (selected.empty()) return false;
        float minCoord = oldVertices[selected.front()].position[bendAxis];
        float maxCoord = minCoord;
        for (uint32 v : selected) {
            const float c = oldVertices[v].position[bendAxis];
            minCoord = (std::min)(minCoord, c);
            maxCoord = (std::max)(maxCoord, c);
        }
        const float length = maxCoord - minCoord;
        if (!std::isfinite(length) || length <= 1e-8f) return false;
        const float totalAngle =
            angleDegrees * 3.14159265358979323846f / 180.0f;
        if (!std::isfinite(totalAngle) || std::fabs(totalAngle) <= 1e-8f)
            return false;
        const float radius = length / totalAngle;
        if (!std::isfinite(radius) || std::fabs(radius) <= 1e-8f)
            return false;
        std::vector<Vertex3D> updated = oldVertices;
        for (uint32 v : selected) {
            const Vertex3D& src = oldVertices[v];
            const float x =
                (src.position[bendAxis] - minCoord) / length;
            const float theta = totalAngle * x;
            const float sinTheta = std::sin(theta);
            const float cosTheta = std::cos(theta);
            const float y = src.position[offsetAxis] - pivot[offsetAxis];
            const float radial = radius - y;
            Vertex3D& dst = updated[v];
            dst.position[bendAxis] =
                minCoord + radial * sinTheta;
            dst.position[offsetAxis] =
                pivot[offsetAxis] + radius - radial * cosTheta;
            auto rotateVector = [&](float& vb, float& vo) {
                const float oldB = vb;
                const float oldO = vo;
                vb = cosTheta * oldB - sinTheta * oldO;
                vo = sinTheta * oldB + cosTheta * oldO;
            };
            Vec3 normal = src.normal;
            float nb = normal[bendAxis];
            float no = normal[offsetAxis];
            rotateVector(nb, no);
            normal[bendAxis] = nb;
            normal[offsetAxis] = no;
            const float nLen = Vec3::Length(normal);
            if (nLen > 1e-8f)
                dst.normal = Vec3(normal.x / nLen, normal.y / nLen,
                                  normal.z / nLen);
            Vec3 tangent(src.tangent.x, src.tangent.y, src.tangent.z);
            float tb = tangent[bendAxis];
            float to = tangent[offsetAxis];
            rotateVector(tb, to);
            tangent[bendAxis] = tb;
            tangent[offsetAxis] = to;
            const float tLen = Vec3::Length(tangent);
            if (tLen > 1e-8f)
                tangent = Vec3(tangent.x / tLen, tangent.y / tLen,
                               tangent.z / tLen);
            dst.tangent = Vec4(tangent.x, tangent.y, tangent.z,
                               src.tangent.w);
            if (!IsFiniteVec3(dst.position)) return false;
        }
        Mesh result = mesh;
        result.SetVertices(std::move(updated));
        mesh = std::move(result);
        return true;
    }

    /// Vertex-clustering decimation: vertices falling into the same cubic
    /// grid cell of size @p cellSize are merged to the first vertex in that
    /// cell; degenerate faces are dropped, remaining vertices compacted and
    /// materials/spans preserved. Valid input with no merged cells succeeds
    /// as a no-op; invalid mesh/non-finite or non-positive cell size reject
    /// without mutating the mesh, and a result with no faces rejects.
    inline bool DecimateMeshByClustering(Mesh& mesh, float cellSize) {
        if (!ValidateMeshIndices(mesh) || !std::isfinite(cellSize) ||
            cellSize <= 0.0f || mesh.GetVertices().empty())
            return false;
        const std::vector<Vertex3D>& vertices = mesh.GetVertices();
        std::map<std::array<int64, 3>, uint32> cells;
        std::unordered_map<uint32, uint32> remap;
        for (size_t i = 0; i < vertices.size(); ++i) {
            const Vec3& p = vertices[i].position;
            if (!IsFiniteVec3(p)) return false;
            const float qx = p.x / cellSize;
            const float qy = p.y / cellSize;
            const float qz = p.z / cellSize;
            if (!std::isfinite(qx) || !std::isfinite(qy) ||
                !std::isfinite(qz) || std::fabs(qx) > 1e12f ||
                std::fabs(qy) > 1e12f || std::fabs(qz) > 1e12f)
                return false;
            const std::array<int64, 3> key = {
                static_cast<int64>(std::floor(qx)),
                static_cast<int64>(std::floor(qy)),
                static_cast<int64>(std::floor(qz))};
            const auto it = cells.find(key);
            if (it == cells.end()) {
                cells.emplace(key, static_cast<uint32>(i));
            } else if (it->second != static_cast<uint32>(i)) {
                remap[static_cast<uint32>(i)] = it->second;
            }
        }
        if (remap.empty()) return true;
        Mesh working = mesh;
        ApplyMeshVertexRemap(working, remap);
        if (working.GetVertices().empty() ||
            working.GetIndices().empty() || !ValidateMeshIndices(working))
            return false;
        mesh = std::move(working);
        return true;
    }

    /// Merges selected vertices into @p targetVertex (must be a valid vertex
    /// id): every selected vertex is remapped to the target, degenerate
    /// triangles dropped, unreferenced vertices compacted and spans rebuilt.
    /// Rejects empty selection, invalid target, no actual merge or invalid
    /// result; leaves the mesh untouched on failure.
    inline bool MergeMeshVerticesToTarget(Mesh& mesh,
                                          const std::vector<uint32>& vertices,
                                          uint32 targetVertex) {
        if (!ValidateMeshIndices(mesh) || vertices.empty()) return false;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        if (targetVertex >= oldVertices.size()) return false;
        if (!IsFiniteVec3(oldVertices[targetVertex].position)) return false;
        std::unordered_map<uint32, uint32> remap;
        for (uint32 v : vertices) {
            if (v >= oldVertices.size()) return false;
            if (v != targetVertex) remap[v] = targetVertex;
        }
        if (remap.empty()) return false;
        Mesh result = mesh;
        ApplyMeshVertexRemap(result, remap);
        if (result.GetVertices().empty() || result.GetIndices().empty() ||
            !ValidateMeshIndices(result))
            return false;
        mesh = std::move(result);
        return true;
    }

    /// Splits selected vertices per incident face (a vertex with N faces is
    /// split into N copies: the first face keeps the original, later faces
    /// receive duplicates offset by @p ripOffset). Returns false when no
    /// vertex actually splits (single-face/unreferenced selection), invalid
    /// mesh/indices or non-finite offset; leaves mesh untouched on failure.
    inline bool RipMeshVertices(Mesh& mesh,
                                const std::vector<uint32>& vertices,
                                const Vec3& ripOffset = Vec3(0.0f, 0.0f, 0.0f)) {
        if (!ValidateMeshIndices(mesh) || vertices.empty() ||
            !IsFiniteVec3(ripOffset))
            return false;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        std::vector<uint32> selected;
        for (uint32 v : vertices) {
            if (v >= oldVertices.size()) return false;
            if (std::find(selected.begin(), selected.end(), v) ==
                selected.end())
                selected.push_back(v);
        }
        if (selected.empty()) return false;
        const std::vector<uint32>& oldIndices = mesh.GetIndices();
        const std::vector<uint8_t> oldFlags = mesh.GetVertexFlags();
        std::vector<Vertex3D> newVertices = oldVertices;
        std::vector<uint8_t> newFlags = oldFlags;
        std::vector<uint32> newIndices = oldIndices;
        std::unordered_set<uint32> seen;
        size_t splitCount = 0;
        for (size_t i = 0; i < oldIndices.size(); ++i) {
            const uint32 original = oldIndices[i];
            if (std::find(selected.begin(), selected.end(), original) ==
                selected.end())
                continue;
            const auto inserted = seen.insert(original);
            if (inserted.second) continue; // first incident face keeps original
            Vertex3D duplicate = oldVertices[original];
            duplicate.position.x += ripOffset.x;
            duplicate.position.y += ripOffset.y;
            duplicate.position.z += ripOffset.z;
            if (!IsFiniteVec3(duplicate.position)) return false;
            const uint32 newIndex =
                static_cast<uint32>(newVertices.size());
            newVertices.push_back(duplicate);
            if (!oldFlags.empty())
                newFlags.push_back(original < oldFlags.size()
                                       ? oldFlags[original]
                                       : 0u);
            newIndices[i] = newIndex;
            ++splitCount;
        }
        if (splitCount == 0u) return false;
        Mesh result = mesh;
        result.SetVertices(std::move(newVertices));
        result.SetIndices(std::move(newIndices));
        if (!oldFlags.empty()) result.SetVertexFlags(std::move(newFlags));
        mesh = std::move(result);
        return true;
    }

    /// Converts to flat shading: splits every face corner into a fresh
    /// vertex carrying the face geometric normal (vertex count becomes
    /// triangle corners; face count/order, material spans and flags are
    /// preserved). Invalid/empty/degenerate faces reject untouched.
    inline bool ShadeMeshFlat(Mesh& mesh) {
        if (!ValidateMeshIndices(mesh)) return false;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        const std::vector<uint32>& oldIndices = mesh.GetIndices();
        const size_t faceCount = oldIndices.size() / 3u;
        if (faceCount == 0u) return false;
        const std::vector<uint8_t> oldFlags = mesh.GetVertexFlags();
        std::vector<Vertex3D> newVertices;
        newVertices.reserve(faceCount * 3u);
        std::vector<uint8_t> newFlags;
        if (!oldFlags.empty()) newFlags.reserve(faceCount * 3u);
        std::vector<uint32> newIndices;
        newIndices.reserve(faceCount * 3u);
        for (size_t face = 0; face < faceCount; ++face) {
            Vec3 normal;
            if (!ComputeMeshFaceNormal(mesh, static_cast<uint32>(face),
                                       normal))
                return false;
            for (uint32 corner = 0; corner < 3u; ++corner) {
                const uint32 src = oldIndices[face * 3u + corner];
                Vertex3D created = oldVertices[src];
                created.normal = normal;
                newVertices.push_back(created);
                if (!oldFlags.empty())
                    newFlags.push_back(src < oldFlags.size() ? oldFlags[src]
                                                             : 0u);
                newIndices.push_back(
                    static_cast<uint32>(newVertices.size() - 1u));
            }
        }
        Mesh result = mesh;
        result.SetVertices(std::move(newVertices));
        result.SetIndices(std::move(newIndices));
        if (!oldFlags.empty()) result.SetVertexFlags(std::move(newFlags));
        mesh = std::move(result);
        return true;
    }

    /// Converts to smooth shading without changing topology: vertices at
    /// coincident positions (within 1e-4 units) share the normalized sum of
    /// adjacent face normals. Degenerate faces are skipped; if no valid face
    /// normal exists the mesh is left untouched.
    inline bool ShadeMeshSmooth(Mesh& mesh) {
        if (!ValidateMeshIndices(mesh)) return false;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        const std::vector<uint32>& oldIndices = mesh.GetIndices();
        const size_t faceCount = oldIndices.size() / 3u;
        if (oldVertices.size() == 0u || faceCount == 0u) return false;
        const float tolerance = 1e-4f;
        struct PositionKey {
            int64 x;
            int64 y;
            int64 z;
            bool operator<(const PositionKey& other) const {
                if (x != other.x) return x < other.x;
                if (y != other.y) return y < other.y;
                return z < other.z;
            }
        };
        std::map<PositionKey, uint32> groups;
        std::vector<uint32> vertexGroup(oldVertices.size(), 0u);
        for (size_t i = 0; i < oldVertices.size(); ++i) {
            const Vec3& p = oldVertices[i].position;
            if (!IsFiniteVec3(p)) return false;
            const PositionKey key{
                static_cast<int64>(std::llround(p.x / tolerance)),
                static_cast<int64>(std::llround(p.y / tolerance)),
                static_cast<int64>(std::llround(p.z / tolerance))};
            const auto it = groups.find(key);
            if (it == groups.end()) {
                const uint32 group = static_cast<uint32>(groups.size());
                groups.emplace(key, group);
                vertexGroup[i] = group;
            } else {
                vertexGroup[i] = it->second;
            }
        }
        std::vector<Vec3> sums(groups.size(), Vec3(0.0f, 0.0f, 0.0f));
        std::vector<uint8> used(groups.size(), 0u);
        std::vector<std::vector<Vec3>> groupFaceNormals(groups.size());
        for (size_t face = 0; face < faceCount; ++face) {
            Vec3 normal;
            if (!ComputeMeshFaceNormal(mesh, static_cast<uint32>(face),
                                       normal))
                continue;
            for (uint32 corner = 0; corner < 3u; ++corner) {
                const uint32 vertex = oldIndices[face * 3u + corner];
                const uint32 group = vertexGroup[vertex];
                bool duplicateNormal = false;
                for (const Vec3& existing : groupFaceNormals[group]) {
                    if (Vec3::Dot(existing, normal) > 1.0f - 1e-5f) {
                        duplicateNormal = true;
                        break;
                    }
                }
                if (duplicateNormal) continue;
                groupFaceNormals[group].push_back(normal);
                sums[group] += normal;
                used[group] = 1u;
            }
        }
        std::vector<Vec3> groupNormals(groups.size(),
                                       Vec3(0.0f, 0.0f, 0.0f));
        bool anyValid = false;
        for (size_t g = 0; g < groups.size(); ++g) {
            if (used[g] == 0u) continue;
            const float length = Vec3::Length(sums[g]);
            if (!std::isfinite(length) || length <= 1e-8f) continue;
            groupNormals[g] =
                Vec3(sums[g].x / length, sums[g].y / length,
                     sums[g].z / length);
            anyValid = true;
        }
        if (!anyValid) return false;
        std::vector<Vertex3D> updated = oldVertices;
        for (size_t i = 0; i < updated.size(); ++i) {
            const uint32 group = vertexGroup[i];
            if (used[group] != 0u &&
                Vec3::Length(groupNormals[group]) > 1e-8f)
                updated[i].normal = groupNormals[group];
        }
        Mesh result = mesh;
        result.SetVertices(std::move(updated));
        mesh = std::move(result);
        return true;
    }

    /// Edge Split by angle: splits shared manifold edges whose face-normal
    /// dihedral angle exceeds @p thresholdDegrees (0..180), duplicating
    /// vertices per resulting smoothing fan while preserving face order,
    /// vertex attributes/flags, materials and spans. Valid input with no
    /// sharp edges is a successful no-op; degenerate faces, invalid
    /// mesh/threshold or non-finite values fail closed without mutating.
    inline bool SplitMeshBySharpEdges(Mesh& mesh, float thresholdDegrees) {
        if (!ValidateMeshIndices(mesh) || !std::isfinite(thresholdDegrees) ||
            thresholdDegrees < 0.0f || thresholdDegrees > 180.0f)
            return false;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        const std::vector<uint32>& oldIndices = mesh.GetIndices();
        const size_t faceCount = oldIndices.size() / 3u;
        if (oldVertices.empty() || faceCount == 0u) return false;
        std::vector<Vec3> faceNormals(faceCount);
        for (size_t face = 0; face < faceCount; ++face) {
            if (!ComputeMeshFaceNormal(mesh, static_cast<uint32>(face),
                                       faceNormals[face]))
                return false;
        }
        struct CornerRef {
            uint32 face = 0;
            uint32 loCorner = 0;
            uint32 hiCorner = 0;
        };
        std::map<uint64, std::vector<CornerRef>> edges;
        for (size_t face = 0; face < faceCount; ++face) {
            for (uint32 e = 0; e < 3u; ++e) {
                const uint32 a = oldIndices[face * 3u + e];
                const uint32 b = oldIndices[face * 3u + (e + 1u) % 3u];
                if (a == b) return false;
                const uint32 lo = (std::min)(a, b);
                const uint32 hi = (std::max)(a, b);
                CornerRef ref;
                ref.face = static_cast<uint32>(face);
                if (a == lo) {
                    ref.loCorner = e;
                    ref.hiCorner = (e + 1u) % 3u;
                } else {
                    ref.loCorner = (e + 1u) % 3u;
                    ref.hiCorner = e;
                }
                const uint64 key = (static_cast<uint64>(lo) << 32) | hi;
                edges[key].push_back(ref);
            }
        }
        const size_t nodeCount = faceCount * 3u;
        std::vector<uint32> parent(nodeCount);
        for (uint32 i = 0; i < static_cast<uint32>(nodeCount); ++i)
            parent[i] = i;
        auto findRoot = [&](uint32 x) {
            while (parent[x] != x) {
                parent[x] = parent[parent[x]];
                x = parent[x];
            }
            return x;
        };
        auto unite = [&](uint32 a, uint32 b) {
            uint32 ra = findRoot(a);
            uint32 rb = findRoot(b);
            if (ra == rb) return;
            if (ra < rb)
                parent[rb] = ra;
            else
                parent[ra] = rb;
        };
        constexpr float kPi = 3.14159265358979323846f;
        bool anySharp = false;
        for (const auto& entry : edges) {
            const std::vector<CornerRef>& refs = entry.second;
            if (refs.size() != 2u) continue;
            const Vec3& n0 = faceNormals[refs[0].face];
            const Vec3& n1 = faceNormals[refs[1].face];
            float dot = Vec3::Dot(n0, n1);
            dot = (std::max)(-1.0f, (std::min)(1.0f, dot));
            const float angleDegrees = std::acos(dot) * 180.0f / kPi;
            if (!std::isfinite(angleDegrees)) return false;
            if (angleDegrees > thresholdDegrees + 1e-4f) {
                anySharp = true;
            } else {
                unite(refs[0].face * 3u + refs[0].loCorner,
                      refs[1].face * 3u + refs[1].loCorner);
                unite(refs[0].face * 3u + refs[0].hiCorner,
                      refs[1].face * 3u + refs[1].hiCorner);
            }
        }
        if (!anySharp) return true;
        const std::vector<uint8_t> oldFlags = mesh.GetVertexFlags();
        std::vector<Vertex3D> newVertices;
        std::vector<uint8_t> newFlags;
        std::vector<uint32> newIndices;
        newVertices.reserve(nodeCount);
        newIndices.reserve(nodeCount);
        if (!oldFlags.empty()) newFlags.reserve(nodeCount);
        std::map<uint32, uint32> rootToVertex;
        for (size_t face = 0; face < faceCount; ++face) {
            for (uint32 corner = 0; corner < 3u; ++corner) {
                const uint32 sourceVertex = oldIndices[face * 3u + corner];
                const uint32 root =
                    findRoot(static_cast<uint32>(face * 3u + corner));
                auto found = rootToVertex.find(root);
                uint32 newId = 0;
                if (found == rootToVertex.end()) {
                    newId = static_cast<uint32>(newVertices.size());
                    rootToVertex.emplace(root, newId);
                    newVertices.push_back(oldVertices[sourceVertex]);
                    if (!oldFlags.empty())
                        newFlags.push_back(
                            sourceVertex < oldFlags.size()
                                ? oldFlags[sourceVertex]
                                : static_cast<uint8_t>(0));
                } else {
                    newId = found->second;
                }
                newIndices.push_back(newId);
            }
        }
        Mesh result = mesh;
        result.SetVertices(std::move(newVertices));
        result.SetIndices(std::move(newIndices));
        if (!oldFlags.empty()) result.SetVertexFlags(std::move(newFlags));
        if (!ValidateMeshIndices(result)) return false;
        mesh = std::move(result);
        return true;
    }

    /// Computes the convex hull of all vertex positions (gift wrapping over
    /// directed edges, seeded from an extreme-point simplex). Coincident
    /// positions (1e-5 grid) collapse to one hull vertex; hull vertices copy
    /// attributes/flags from the lowest-index source vertex. The result is a
    /// closed triangle hull with outward winding; input indices and spans are
    /// discarded. Requires at least four non-coplanar finite points; rejects
    /// coplanar/collinear/degenerate sets and leaves @p outHull untouched.
    inline bool ComputeMeshConvexHull(const Mesh& source, Mesh& outHull) {
        if (!ValidateMeshIndices(source) || source.GetVertices().empty())
            return false;
        const std::vector<Vertex3D>& srcVertices = source.GetVertices();
        std::vector<Vec3> points;
        std::vector<uint32> representative;
        {
            std::map<std::array<int64, 3>, uint32> unique;
            for (size_t i = 0; i < srcVertices.size(); ++i) {
                const Vec3& p = srcVertices[i].position;
                if (!IsFiniteVec3(p)) return false;
                const std::array<int64, 3> key{
                    static_cast<int64>(std::llround(p.x * 1e5f)),
                    static_cast<int64>(std::llround(p.y * 1e5f)),
                    static_cast<int64>(std::llround(p.z * 1e5f))};
                auto it = unique.find(key);
                if (it == unique.end()) {
                    unique.emplace(key, static_cast<uint32>(points.size()));
                    points.push_back(p);
                    representative.push_back(static_cast<uint32>(i));
                }
            }
        }
        const uint32 n = static_cast<uint32>(points.size());
        if (n < 4u) return false;
        float diag = 0.0f;
        {
            Vec3 mn = points[0];
            Vec3 mx = mn;
            for (const Vec3& p : points) {
                mn.x = (std::min)(mn.x, p.x);
                mn.y = (std::min)(mn.y, p.y);
                mn.z = (std::min)(mn.z, p.z);
                mx.x = (std::max)(mx.x, p.x);
                mx.y = (std::max)(mx.y, p.y);
                mx.z = (std::max)(mx.z, p.z);
            }
            diag = Vec3::Length(mx - mn);
        }
        const float scale = (std::max)(1.0f, diag);
        const float oEps = 1e-6f * scale * scale * scale;
        const float pEps = 1e-6f * scale;
        auto orient = [&](uint32 a, uint32 b, uint32 c, uint32 d) {
            const Vec3& A = points[a];
            const Vec3& B = points[b];
            const Vec3& C = points[c];
            const Vec3& D = points[d];
            const Vec3 ab(B.x - A.x, B.y - A.y, B.z - A.z);
            const Vec3 ac(C.x - A.x, C.y - A.y, C.z - A.z);
            const Vec3 ad(D.x - A.x, D.y - A.y, D.z - A.z);
            return Vec3::Dot(Vec3::Cross(ab, ac), ad);
        };
        auto crossLineSq = [&](uint32 a, uint32 b, uint32 p) {
            const Vec3& A = points[a];
            const Vec3& B = points[b];
            const Vec3& P = points[p];
            const Vec3 ab(B.x - A.x, B.y - A.y, B.z - A.z);
            const Vec3 ap(P.x - A.x, P.y - A.y, P.z - A.z);
            const Vec3 c = Vec3::Cross(ab, ap);
            return c.x * c.x + c.y * c.y + c.z * c.z;
        };
        auto wrapEdge = [&](uint32 u, uint32 v, uint32& outW) -> bool {
            uint32 w = 0xFFFFFFFFu;
            for (uint32 i = 0; i < n; ++i) {
                if (i != u && i != v) {
                    w = i;
                    break;
                }
            }
            if (w == 0xFFFFFFFFu) return false;
            size_t guard = 0;
            bool changed = true;
            while (changed && guard++ < 4u * n) {
                changed = false;
                for (uint32 i = 0; i < n; ++i) {
                    if (i == u || i == v || i == w) continue;
                    const float od = orient(u, v, w, i);
                    if (od > oEps) {
                        w = i;
                        changed = true;
                    } else if (od >= -oEps) {
                        // Coplanar tie: prefer the point farthest from the
                        // pivot line to avoid sliver triangles.
                        if (crossLineSq(u, v, i) > crossLineSq(u, v, w)) {
                            w = i;
                            changed = true;
                        }
                    }
                }
            }
            if (changed) return false; // did not converge: degenerate input
            // Coplanar cluster fan resolution: when the supporting plane
            // contains more than three points (quads, n-gons, points lying
            // on face edges), pick the third vertex canonically so every
            // boundary edge of the cluster derives the same triangulation:
            // a fan around the lexicographically smallest hull vertex of
            // the cluster's 2D outline (collinear points dropped).
            {
                std::vector<uint32> planePoints;
                planePoints.push_back(u);
                planePoints.push_back(v);
                for (uint32 i = 0; i < n; ++i) {
                    if (i == u || i == v) continue;
                    if (std::fabs(orient(u, v, w, i)) <= oEps)
                        planePoints.push_back(i);
                }
                if (planePoints.size() > 3u) {
                    const Vec3 uv(points[v].x - points[u].x,
                                  points[v].y - points[u].y,
                                  points[v].z - points[u].z);
                    const Vec3 uw(points[w].x - points[u].x,
                                  points[w].y - points[u].y,
                                  points[w].z - points[u].z);
                    Vec3 nrm = Vec3::Cross(uv, uw);
                    const float nLen = Vec3::Length(nrm);
                    if (nLen > 1e-12f) {
                        nrm = Vec3(nrm.x / nLen, nrm.y / nLen, nrm.z / nLen);
                        // Canonical in-plane frame from the least-aligned
                        // coordinate axis (identical for every edge of the
                        // same face plane).
                        const float axisDot[3] = {std::fabs(nrm.x),
                                                  std::fabs(nrm.y),
                                                  std::fabs(nrm.z)};
                        int axis = 0;
                        for (int k = 1; k < 3; ++k)
                            if (axisDot[k] < axisDot[axis]) axis = k;
                        Vec3 kAxis(0.0f, 0.0f, 0.0f);
                        kAxis[axis] = 1.0f;
                        Vec3 e1 = Vec3::Cross(nrm, kAxis);
                        const float e1Len = Vec3::Length(e1);
                        if (e1Len > 1e-12f) {
                            e1 = Vec3(e1.x / e1Len, e1.y / e1Len,
                                      e1.z / e1Len);
                            const Vec3 e2 = Vec3::Cross(nrm, e1);
                            std::vector<std::pair<float, float>> coords;
                            coords.reserve(planePoints.size());
                            for (uint32 p : planePoints) {
                                const Vec3 d(points[p].x - points[0].x,
                                            points[p].y - points[0].y,
                                            points[p].z - points[0].z);
                                coords.push_back({Vec3::Dot(d, e1),
                                                  Vec3::Dot(d, e2)});
                            }
                            // 2D convex hull (monotone chain) over the
                            // cluster; collinear points are dropped.
                            std::vector<uint32> order(planePoints.size());
                            for (size_t i = 0; i < order.size(); ++i)
                                order[i] = static_cast<uint32>(i);
                            std::sort(order.begin(), order.end(),
                                      [&](uint32 l, uint32 r) {
                                          if (coords[l].first !=
                                              coords[r].first)
                                              return coords[l].first <
                                                     coords[r].first;
                                          if (coords[l].second !=
                                              coords[r].second)
                                              return coords[l].second <
                                                     coords[r].second;
                                          return planePoints[l] <
                                                 planePoints[r];
                                      });
                            auto cross2 = [&](uint32 l, uint32 m,
                                             uint32 r) {
                                const float ax = coords[m].first -
                                                 coords[l].first;
                                const float ay = coords[m].second -
                                                 coords[l].second;
                                const float bx = coords[r].first -
                                                 coords[l].first;
                                const float by = coords[r].second -
                                                 coords[l].second;
                                return ax * by - ay * bx;
                            };
                            std::vector<uint32> hull;
                            for (uint32 idx : order) {
                                while (hull.size() >= 2 &&
                                       cross2(hull[hull.size() - 2],
                                              hull[hull.size() - 1],
                                              idx) <= 1e-12f)
                                    hull.pop_back();
                                hull.push_back(idx);
                            }
                            if (hull.size() >= 3u) {
                                const uint32 fanPoint = planePoints[hull[0]];
                                uint32 fanW = w;
                                if (fanPoint != u && fanPoint != v) {
                                    fanW = fanPoint;
                                } else {
                                    const uint32 other =
                                        (fanPoint == u) ? v : u;
                                    std::vector<std::pair<float, uint32>>
                                        angular;
                                    bool hasOther = false;
                                    for (uint32 idx : hull) {
                                        const uint32 p = planePoints[idx];
                                        if (p == fanPoint) continue;
                                        const Vec3 d(
                                            points[p].x -
                                                points[fanPoint].x,
                                            points[p].y -
                                                points[fanPoint].y,
                                            points[p].z -
                                                points[fanPoint].z);
                                        angular.push_back(
                                            {std::atan2(
                                                 Vec3::Dot(d, e2),
                                                 Vec3::Dot(d, e1)),
                                             p});
                                        if (p == other) hasOther = true;
                                    }
                                    if (hasOther && angular.size() >= 2u) {
                                        std::sort(
                                            angular.begin(), angular.end(),
                                            [](const auto& l, const auto& r) {
                                                if (l.first != r.first)
                                                    return l.first <
                                                           r.first;
                                                return l.second < r.second;
                                            });
                                        size_t otherPos = 0;
                                        for (size_t i = 0;
                                             i < angular.size(); ++i) {
                                            if (angular[i].second == other) {
                                                otherPos = i;
                                                break;
                                            }
                                        }
                                        const size_t nextPos =
                                            (otherPos + 1u) %
                                            angular.size();
                                        const size_t prevPos =
                                            (otherPos + angular.size() - 1u) %
                                            angular.size();
                                        fanW = (fanPoint == u)
                                                   ? angular[nextPos].second
                                                   : angular[prevPos].second;
                                    }
                                }
                                // Accept the canonical fan vertex only
                                // when it still forms a supporting plane
                                // (a diagonal pivot must keep the rotated
                                // neighbor instead).
                                if (fanW != w && fanW != u && fanW != v) {
                                    bool behind = true;
                                    for (uint32 i = 0; i < n && behind; ++i) {
                                        if (i == u || i == v || i == fanW)
                                            continue;
                                        if (orient(u, v, fanW, i) >
                                            oEps)
                                            behind = false;
                                    }
                                    if (behind) w = fanW;
                                }
                            }
                        }
                    }
                }
            }
            outW = w;
            return true;
        };

        // Degeneracy validation: min-lex point, farthest point, farthest
        // from their line (rejects collinear sets) and the most extreme
        // point off that plane (rejects coplanar sets).
        uint32 a = 0;
        for (uint32 i = 1; i < n; ++i) {
            const Vec3& l = points[i];
            const Vec3& r = points[a];
            if (l.x < r.x || (l.x == r.x && l.y < r.y) ||
                (l.x == r.x && l.y == r.y && l.z < r.z))
                a = i;
        }
        uint32 b = (a == 0u) ? 1u : 0u;
        {
            float bestDist = -1.0f;
            for (uint32 i = 0; i < n; ++i) {
                if (i == a) continue;
                const Vec3 d(points[i].x - points[a].x,
                             points[i].y - points[a].y,
                             points[i].z - points[a].z);
                const float dist = d.x * d.x + d.y * d.y + d.z * d.z;
                if (dist > bestDist + 1e-12f) {
                    bestDist = dist;
                    b = i;
                }
            }
        }
        uint32 c = 0xFFFFFFFFu;
        {
            float bestCross = -1.0f;
            for (uint32 i = 0; i < n; ++i) {
                if (i == a || i == b) continue;
                const float cross = crossLineSq(a, b, i);
                if (cross > bestCross) {
                    bestCross = cross;
                    c = i;
                }
            }
            const Vec3 ab(points[b].x - points[a].x,
                          points[b].y - points[a].y,
                          points[b].z - points[a].z);
            const float abSq = ab.x * ab.x + ab.y * ab.y + ab.z * ab.z;
            if (c == 0xFFFFFFFFu ||
                bestCross <= oEps * (std::max)(abSq, 1.0f)) {
                return false; // collinear
            }
        }
        {
            float bestAbs = -1.0f;
            for (uint32 i = 0; i < n; ++i) {
                if (i == a || i == b || i == c) continue;
                const float o = orient(a, b, c, i);
                const float absO = std::fabs(o);
                if (absO > bestAbs) bestAbs = absO;
            }
            if (bestAbs <= oEps) return false; // coplanar
        }

        // First hull edge: 2D gift wrap in the XZ projection from its
        // extreme vertex, then the lowest/highest points among everything
        // collinear with that 2D hull edge lie in a vertical supporting
        // plane, so wrapping the directed edge between them always finds a
        // genuine hull face.
        auto crossXZ = [&](uint32 p, uint32 q, uint32 r) {
            return (points[p].x - points[q].x) * (points[r].z - points[q].z) -
                   (points[p].z - points[q].z) * (points[r].x - points[q].x);
        };
        uint32 L = 0;
        for (uint32 i = 1; i < n; ++i) {
            if (points[i].z < points[L].z ||
                (points[i].z == points[L].z && points[i].x < points[L].x))
                L = i;
        }
        const float cEps = 1e-6f * scale * scale;
        uint32 B2 = (L == 0u) ? 1u : 0u;
        {
            bool changed = true;
            size_t guard2 = 0;
            while (changed && guard2++ < 4u * n) {
                changed = false;
                for (uint32 i = 0; i < n; ++i) {
                    if (i == L || i == B2) continue;
                    const float cross = crossXZ(B2, L, i);
                    if (cross > cEps) {
                        B2 = i;
                        changed = true;
                    } else if (cross >= -cEps) {
                        const Vec3 d1(points[i].x - points[L].x,
                                      0.0f,
                                      points[i].z - points[L].z);
                        const Vec3 d2(points[B2].x - points[L].x,
                                      0.0f,
                                      points[B2].z - points[L].z);
                        if (d1.x * d1.x + d1.z * d1.z >
                            d2.x * d2.x + d2.z * d2.z) {
                            B2 = i;
                            changed = true;
                        }
                    }
                }
            }
            if (changed) return false; // degenerate projection
        }
        uint32 lowP = L;
        uint32 highP = L;
        {
            bool anyPair = false;
            for (uint32 i = 0; i < n; ++i) {
                if (std::fabs(crossXZ(B2, L, i)) > cEps) continue;
                if (points[i].y < points[lowP].y ||
                    (points[i].y == points[lowP].y && i < lowP)) {
                    lowP = i;
                    anyPair = true;
                }
                if (points[i].y > points[highP].y ||
                    (points[i].y == points[highP].y && i > highP)) {
                    highP = i;
                    anyPair = true;
                }
            }
            if (!anyPair || lowP == highP) return false;
        }

        std::vector<std::array<uint32, 3>> faces;
        std::set<std::pair<uint32, uint32>> consumed;
        std::vector<std::pair<uint32, uint32>> queue;
        auto markFace = [&](uint32 u, uint32 v, uint32 w) {
            consumed.insert({u, v});
            consumed.insert({v, w});
            consumed.insert({w, u});
        };
        uint32 seedW = 0;
        if (!wrapEdge(lowP, highP, seedW)) return false;
        markFace(lowP, highP, seedW);
        faces.push_back({lowP, highP, seedW});
        queue.push_back({highP, lowP});
        queue.push_back({seedW, highP});
        queue.push_back({lowP, seedW});
        const size_t maxFaces = static_cast<size_t>(2u * n);
        while (!queue.empty()) {
            const std::pair<uint32, uint32> edge = queue.back();
            queue.pop_back();
            if (consumed.count(edge) != 0) continue;
            uint32 w = 0;
            if (!wrapEdge(edge.first, edge.second, w)) return false;
            if (faces.size() >= maxFaces) return false; // numeric trouble
            markFace(edge.first, edge.second, w);
            faces.push_back({edge.first, edge.second, w});
            queue.push_back({edge.second, edge.first});
            queue.push_back({w, edge.second});
            queue.push_back({edge.first, w});
        }

        const std::vector<uint8_t> srcFlags = source.GetVertexFlags();
        std::map<uint32, uint32> remap;
        std::vector<Vertex3D> outVertices;
        std::vector<uint8_t> outFlags;
        std::vector<uint32> outIndices;
        outIndices.reserve(faces.size() * 3u);
        for (const std::array<uint32, 3>& face : faces) {
            for (uint32 corner = 0; corner < 3u; ++corner) {
                const uint32 pointIndex = face[corner];
                auto it = remap.find(pointIndex);
                uint32 newId = 0;
                if (it == remap.end()) {
                    newId = static_cast<uint32>(outVertices.size());
                    remap.emplace(pointIndex, newId);
                    outVertices.push_back(
                        srcVertices[representative[pointIndex]]);
                    if (!srcFlags.empty())
                        outFlags.push_back(
                            representative[pointIndex] < srcFlags.size()
                                ? srcFlags[representative[pointIndex]]
                                : static_cast<uint8_t>(0));
                } else {
                    newId = it->second;
                }
                outIndices.push_back(newId);
            }
        }
        Mesh result;
        result.SetVertices(std::move(outVertices));
        result.SetIndices(std::move(outIndices));
        if (!srcFlags.empty()) result.SetVertexFlags(std::move(outFlags));
        if (!ValidateMeshIndices(result)) return false;
        outHull = std::move(result);
        return true;
    }

    /// Rotates the triangulation diagonal of a manifold edge (edge id =
    /// triangle * 3 + edge): the two incident triangles (a,b,c) and (b,a,d)
    /// are replaced by (a,d,c) and (d,b,c). Rejects boundary/non-manifold
    /// edges, inconsistent winding, existing opposite diagonal, degenerate
    /// results and invalid input without mutating the mesh.
    inline bool FlipMeshEdge(Mesh& mesh, uint32 edgeId) {
        if (!ValidateMeshIndices(mesh)) return false;
        const std::vector<uint32>& indices = mesh.GetIndices();
        const size_t faceCount = indices.size() / 3u;
        if (faceCount == 0u || edgeId >= faceCount * 3u) return false;
        const uint32 f1 = edgeId / 3u;
        const uint32 e1 = edgeId % 3u;
        const uint32 a = indices[f1 * 3u + e1];
        const uint32 b = indices[f1 * 3u + (e1 + 1u) % 3u];
        const uint32 c = indices[f1 * 3u + (e1 + 2u) % 3u];
        if (a == b || b == c || a == c) return false;
        uint32 f2 = 0xFFFFFFFFu;
        uint32 d = 0;
        std::map<uint64, uint32> edgeCounts;
        for (size_t face = 0; face < faceCount; ++face) {
            for (uint32 e = 0; e < 3u; ++e) {
                const uint32 x = indices[face * 3u + e];
                const uint32 y = indices[face * 3u + (e + 1u) % 3u];
                ++edgeCounts[MeshDirectedEdgeKey((std::min)(x, y),
                                                 (std::max)(x, y))];
            }
        }
        const uint64 abKey = MeshDirectedEdgeKey((std::min)(a, b),
                                                 (std::max)(a, b));
        if (edgeCounts[abKey] != 2u) return false;
        for (size_t face = 0; face < faceCount; ++face) {
            if (static_cast<uint32>(face) == f1) continue;
            for (uint32 e = 0; e < 3u; ++e) {
                const uint32 x = indices[face * 3u + e];
                const uint32 y = indices[face * 3u + (e + 1u) % 3u];
                if (x == b && y == a) {
                    // Opposite winding required for a consistent manifold.
                    const uint32 z = indices[face * 3u + (e + 2u) % 3u];
                    if (z == a || z == b || z == c) return false;
                    f2 = static_cast<uint32>(face);
                    d = z;
                    break;
                }
            }
            if (f2 != 0xFFFFFFFFu) break;
        }
        if (f2 == 0xFFFFFFFFu) return false;
        const uint64 cdKey = MeshDirectedEdgeKey((std::min)(c, d),
                                                 (std::max)(c, d));
        if (edgeCounts.find(cdKey) != edgeCounts.end()) return false;
        std::vector<uint32> newIndices = indices;
        newIndices[f1 * 3u] = a;
        newIndices[f1 * 3u + 1u] = d;
        newIndices[f1 * 3u + 2u] = c;
        newIndices[f2 * 3u] = d;
        newIndices[f2 * 3u + 1u] = b;
        newIndices[f2 * 3u + 2u] = c;
        Mesh result = mesh;
        result.SetIndices(std::move(newIndices));
        Vec3 normal;
        if (!ComputeMeshFaceNormal(result, f1, normal)) return false;
        if (!ComputeMeshFaceNormal(result, f2, normal)) return false;
        mesh = std::move(result);
        return true;
    }

    /// Loop subdivision (one smooth iteration) on triangle meshes:
    /// boundary vertices use the 3/4 + 1/8+1/8 mask, interior vertices the
    /// Loop beta mask, boundary edge midpoints are linear averages and
    /// manifold interior edge midpoints use the 3/8+3/8+1/8+1/8 mask; each
    /// triangle becomes four with inherited materials and rebuilt spans,
    /// UV/colour/tangent attributes linearly interpolated at midpoints and
    /// normals recomputed. Rejects invalid meshes, non-manifold edges and
    /// non-finite results without mutating the mesh.
    inline bool LoopSubdivideMesh(Mesh& mesh) {
        if (!ValidateMeshIndices(mesh)) return false;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        const std::vector<uint32>& oldIndices = mesh.GetIndices();
        const size_t faceCount = oldIndices.size() / 3u;
        if (oldVertices.empty() || faceCount == 0u) return false;
        for (const Vertex3D& vertex : oldVertices) {
            if (!IsFiniteVec3(vertex.position)) return false;
        }
        struct EdgeInfo {
            uint32 a = 0;
            uint32 b = 0;
            std::vector<uint32> opposite;
            uint32 midpoint = 0;
        };
        std::map<uint64, EdgeInfo> edges;
        for (size_t face = 0; face < faceCount; ++face) {
            for (uint32 e = 0; e < 3u; ++e) {
                const uint32 a = oldIndices[face * 3u + e];
                const uint32 b = oldIndices[face * 3u + (e + 1u) % 3u];
                const uint32 c = oldIndices[face * 3u + (e + 2u) % 3u];
                if (a == b || b == c || a == c) return false;
                const uint64 key = MeshDirectedEdgeKey((std::min)(a, b),
                                                       (std::max)(a, b));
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
        std::vector<std::vector<uint32>> neighbors(oldVertices.size());
        std::vector<std::vector<uint32>> boundaryNeighbors(oldVertices.size());
        for (const auto& entry : edges) {
            const EdgeInfo& edge = entry.second;
            neighbors[edge.a].push_back(edge.b);
            neighbors[edge.b].push_back(edge.a);
            if (edge.opposite.size() == 1u) {
                boundaryNeighbors[edge.a].push_back(edge.b);
                boundaryNeighbors[edge.b].push_back(edge.a);
            }
        }
        std::vector<Vertex3D> vertices = oldVertices;
        for (size_t i = 0; i < oldVertices.size(); ++i) {
            const Vec3& p = oldVertices[i].position;
            Vec3 updated = p;
            if (boundaryNeighbors[i].size() >= 2u) {
                const Vec3& n0 =
                    oldVertices[boundaryNeighbors[i][0]].position;
                const Vec3& n1 =
                    oldVertices[boundaryNeighbors[i][1]].position;
                updated = Vec3(0.75f * p.x + 0.125f * (n0.x + n1.x),
                               0.75f * p.y + 0.125f * (n0.y + n1.y),
                               0.75f * p.z + 0.125f * (n0.z + n1.z));
            } else if (boundaryNeighbors[i].size() == 1u) {
                const Vec3& n0 =
                    oldVertices[boundaryNeighbors[i][0]].position;
                updated = Vec3(0.75f * p.x + 0.25f * n0.x,
                               0.75f * p.y + 0.25f * n0.y,
                               0.75f * p.z + 0.25f * n0.z);
            } else if (!neighbors[i].empty()) {
                const float n = static_cast<float>(neighbors[i].size());
                float beta = 3.0f / 16.0f;
                if (neighbors[i].size() != 3u) {
                    const float inner =
                        0.375f +
                        0.25f * std::cos(6.28318530717958647692f / n);
                    beta = (0.625f - inner * inner) / n;
                }
                Vec3 sum(0.0f, 0.0f, 0.0f);
                for (uint32 nb : neighbors[i]) {
                    const Vec3& q = oldVertices[nb].position;
                    sum.x += q.x;
                    sum.y += q.y;
                    sum.z += q.z;
                }
                updated = Vec3(
                    (1.0f - n * beta) * p.x + beta * sum.x,
                    (1.0f - n * beta) * p.y + beta * sum.y,
                    (1.0f - n * beta) * p.z + beta * sum.z);
            }
            if (!IsFiniteVec3(updated)) return false;
            vertices[i].position = updated;
        }
        const std::vector<uint8_t> oldFlags = mesh.GetVertexFlags();
        std::vector<uint8_t> flags = oldFlags;
        for (auto& entry : edges) {
            EdgeInfo& edge = entry.second;
            const Vertex3D& va = oldVertices[edge.a];
            const Vertex3D& vb = oldVertices[edge.b];
            Vec3 pos;
            if (edge.opposite.size() == 2u) {
                const Vec3& c = oldVertices[edge.opposite[0]].position;
                const Vec3& d = oldVertices[edge.opposite[1]].position;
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
            if (!IsFiniteVec3(pos)) return false;
            Vertex3D created = va;
            created.position = pos;
            created.texCoord = Vec2(0.5f * (va.texCoord.x + vb.texCoord.x),
                                    0.5f * (va.texCoord.y + vb.texCoord.y));
            for (int c = 0; c < 4; ++c) {
                created.tangent[c] =
                    0.5f * (va.tangent[c] + vb.tangent[c]);
                created.color[c] = 0.5f * (va.color[c] + vb.color[c]);
            }
            created.uv1 = Vec2(0.5f * (va.uv1.x + vb.uv1.x),
                               0.5f * (va.uv1.y + vb.uv1.y));
            created.uv2 = Vec2(0.5f * (va.uv2.x + vb.uv2.x),
                               0.5f * (va.uv2.y + vb.uv2.y));
            edge.midpoint = static_cast<uint32>(vertices.size());
            vertices.push_back(created);
            if (!oldFlags.empty()) flags.push_back(0u);
        }
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);
        std::vector<uint32> indices;
        indices.reserve(oldIndices.size() * 4u);
        std::vector<MeshFaceMaterial> faceMaterials;
        faceMaterials.reserve(oldFaceMaterials.size() * 4u);
        for (size_t face = 0; face < faceCount; ++face) {
            const uint32 a = oldIndices[face * 3u];
            const uint32 b = oldIndices[face * 3u + 1u];
            const uint32 c = oldIndices[face * 3u + 2u];
            const auto ab = edges.find(MeshDirectedEdgeKey(
                (std::min)(a, b), (std::max)(a, b)));
            const auto bc = edges.find(MeshDirectedEdgeKey(
                (std::min)(b, c), (std::max)(b, c)));
            const auto ca = edges.find(MeshDirectedEdgeKey(
                (std::min)(c, a), (std::max)(c, a)));
            if (ab == edges.end() || bc == edges.end() || ca == edges.end())
                return false;
            const uint32 mab = ab->second.midpoint;
            const uint32 mbc = bc->second.midpoint;
            const uint32 mca = ca->second.midpoint;
            const MeshFaceMaterial material =
                face < oldFaceMaterials.size() ? oldFaceMaterials[face]
                                               : MeshFaceMaterial{};
            const uint32 faces[4][3] = {{a, mab, mca},
                                        {b, mbc, mab},
                                        {c, mca, mbc},
                                        {mab, mbc, mca}};
            for (const auto& tri : faces) {
                indices.push_back(tri[0]);
                indices.push_back(tri[1]);
                indices.push_back(tri[2]);
                faceMaterials.push_back(material);
            }
        }
        Mesh result = mesh;
        result.SetVertices(std::move(vertices));
        result.SetIndices(std::move(indices));
        if (!oldFlags.empty()) result.SetVertexFlags(std::move(flags));
        result.SetSpans(hadSpans
                            ? RebuildMeshSpansFromFaceMaterials(faceMaterials,
                                                                oldSpans)
                            : std::vector<MeshSpan>{});
        if (!RecalculateMeshNormals(result)) return false;
        if (!ValidateMeshIndices(result)) return false;
        mesh = std::move(result);
        return true;
    }

    /// Displaces selected vertices along their averaged vertex normals by a
    /// deterministic smooth procedural noise field scaled by @p frequency
    /// and @p amplitude (amplitude may be negative to displace inward).
    /// Stored normals are used as fallback when face geometry has no valid
    /// normal. Rejects non-finite values, zero amplitude, non-positive
    /// frequency and invalid vertices without mutating the mesh.
    inline bool DisplaceMeshVertices(Mesh& mesh,
                                     const std::vector<uint32>& vertices,
                                     float amplitude, float frequency) {
        if (!ValidateMeshIndices(mesh) || vertices.empty() ||
            !std::isfinite(amplitude) || amplitude == 0.0f ||
            !std::isfinite(frequency) || frequency <= 0.0f)
            return false;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        std::vector<uint32> selected;
        for (uint32 v : vertices) {
            if (v >= oldVertices.size()) return false;
            if (!IsFiniteVec3(oldVertices[v].position)) return false;
            if (std::find(selected.begin(), selected.end(), v) ==
                selected.end())
                selected.push_back(v);
        }
        if (selected.empty()) return false;
        std::vector<Vec3> vertexNormals;
        ComputeMeshVertexNormalsFromFaces(mesh, vertexNormals);
        std::vector<Vertex3D> updated = oldVertices;
        for (uint32 v : selected) {
            Vec3 normal = vertexNormals[v];
            if (Vec3::Length(normal) <= 1e-8f) {
                const Vec3 stored = oldVertices[v].normal;
                const float storedLength = Vec3::Length(stored);
                if (!IsFiniteVec3(stored) || storedLength <= 1e-8f)
                    return false;
                normal = Vec3(stored.x / storedLength,
                              stored.y / storedLength,
                              stored.z / storedLength);
            }
            const Vec3& p = oldVertices[v].position;
            const float f = frequency;
            const float noise =
                0.5f * std::sin(p.x * 1.7f * f + p.y * 2.3f * f +
                                p.z * 3.1f * f) +
                0.3f * std::sin(p.x * 4.1f * f - p.y * 3.7f * f +
                                p.z * 2.9f * f) +
                0.2f * std::sin(-p.x * 2.9f * f + p.y * 4.3f * f +
                                p.z * 1.3f * f);
            const float offset = amplitude * noise;
            if (!std::isfinite(offset)) return false;
            updated[v].position.x += normal.x * offset;
            updated[v].position.y += normal.y * offset;
            updated[v].position.z += normal.z * offset;
            if (!IsFiniteVec3(updated[v].position)) return false;
        }
        Mesh result = mesh;
        result.SetVertices(std::move(updated));
        mesh = std::move(result);
        return true;
    }

    // ═══════════════════════════════════════════════════════════════
    // 修改器栈（Modifier Stack）
    // ═══════════════════════════════════════════════════════════════

    /// One entry of an ordered, non-destructive modifier stack. The stack is
    /// evaluated on demand (ApplyMeshModifierStack); disabled entries are
    /// skipped.
    enum class MeshModifierType : uint8 {
        Subdivide = 0,     ///< Subdivide every face
        WeldByDistance,    ///< Merge vertices closer than `amount`
        FlipFaces,         ///< Reverse every face's winding
        BoxProjectUvs,     ///< Box UV projection with `amount` as tile size
        Mirror,            ///< Mirror across `axis`, weld within `amount`
        Array,             ///< `count` copies spaced by `amount` along `axis`
        Bevel,             ///< Bevel all faces by inset `amount`, `segments`
        Smooth,            ///< Smooth all vertices by `amount`, `segments` iterations
        Inflate,           ///< Inflate all vertices along normals by `amount`
        FillHoles,         ///< Fill closed boundary loops with triangle fans
        Poke,              ///< Poke every face around its centroid
        Solidify,          ///< Solidify into a shell of `amount` thickness
        Twist,             ///< Twist around `axis` by `amount` degrees
        Taper,             ///< Taper along `axis` to `amount` factor
        RadialArray,       ///< `count` copies around `axis`, `amount` step degrees
        Bend,              ///< Bend along `axis` into `(axis+1)%3` by `amount` degrees
        Decimate,          ///< Vertex clustering decimation with cell `amount`
        SubdivisionSurface,///< Loop subdivision iterations in `segments`
        Cast,              ///< Pull vertices toward sphere by `amount` factor
        Shear,             ///< Shear `axis` toward `(axis+1)%3` by `amount`
        Displace,          ///< Procedural normal displacement by `amount`/frequency
        Screw,             ///< Revolve/translate all faces by amount deg / screwOffset
        EdgeSplit,         ///< Split sharp edges above `amount` degree threshold
        ConvexHull,        ///< Replace the mesh with its convex hull
    };

    inline bool IsValidMeshModifierType(MeshModifierType type) {
        switch (type) {
            case MeshModifierType::Subdivide:
            case MeshModifierType::WeldByDistance:
            case MeshModifierType::FlipFaces:
            case MeshModifierType::BoxProjectUvs:
            case MeshModifierType::Mirror:
            case MeshModifierType::Array:
            case MeshModifierType::Bevel:
            case MeshModifierType::Smooth:
            case MeshModifierType::Inflate:
            case MeshModifierType::FillHoles:
            case MeshModifierType::Poke:
            case MeshModifierType::Solidify:
            case MeshModifierType::Twist:
            case MeshModifierType::Taper:
            case MeshModifierType::RadialArray:
            case MeshModifierType::Bend:
            case MeshModifierType::Decimate:
            case MeshModifierType::SubdivisionSurface:
            case MeshModifierType::Cast:
            case MeshModifierType::Shear:
            case MeshModifierType::Displace:
            case MeshModifierType::Screw:
            case MeshModifierType::EdgeSplit:
            case MeshModifierType::ConvexHull:
                return true;
        }
        return false;
    }

    struct MeshModifier {
        MeshModifierType type = MeshModifierType::Subdivide;
        /// Weld distance / UV tile size / bevel inset / smooth factor /
        /// array spacing / mirror weld threshold / inflate amount.
        float amount = 0.01f;
        bool enabled = true;
        /// 0=X, 1=Y, 2=Z (Mirror, Array).
        int32 axis = 0;
        /// Array count (>= 1).
        uint32 count = 1u;
        /// Bevel subdivisions or Smooth iterations (1..16).
        uint32 segments = 1u;
        /// Displace noise frequency (positive).
        float frequency = 1.0f;
        /// Screw axial pitch per full revolution (finite; 0 = pure spin).
        float screwOffset = 0.0f;
    };

    /// Evaluates the enabled modifiers in order into @p outMesh without
    /// touching @p source. All-or-nothing: a failing modifier returns false
    /// and leaves @p outMesh exactly as it was.
    inline bool EvaluateMeshModifierStack(
        const Mesh& source, const std::vector<MeshModifier>& stack,
        Mesh& outMesh) {
        Mesh working = source;
        for (const MeshModifier& modifier : stack) {
            if (!modifier.enabled) continue;
            bool ok = false;
            switch (modifier.type) {
                case MeshModifierType::Subdivide: {
                    std::vector<uint32> faces;
                    const size_t faceCount = working.GetIndices().size() / 3;
                    faces.reserve(faceCount);
                    for (size_t face = 0; face < faceCount; ++face)
                        faces.push_back(static_cast<uint32>(face));
                    ok = !faces.empty() && SubdivideMeshFaces(working, faces);
                    break;
                }
                case MeshModifierType::WeldByDistance: {
                    std::vector<uint32> vertices;
                    vertices.reserve(working.GetVertices().size());
                    for (uint32 v = 0;
                         v < static_cast<uint32>(working.GetVertices().size());
                         ++v)
                        vertices.push_back(v);
                    ok = !vertices.empty() &&
                         MergeMeshVerticesByDistance(working, vertices,
                                                     modifier.amount);
                    break;
                }
                case MeshModifierType::FlipFaces: {
                    std::vector<uint32> faces;
                    const size_t faceCount = working.GetIndices().size() / 3;
                    faces.reserve(faceCount);
                    for (size_t face = 0; face < faceCount; ++face)
                        faces.push_back(static_cast<uint32>(face));
                    ok = !faces.empty() && FlipMeshFaces(working, faces);
                    break;
                }
                case MeshModifierType::BoxProjectUvs:
                    ok = BoxProjectMeshUvs(working, modifier.amount);
                    break;
                case MeshModifierType::Mirror: {
                    if (modifier.amount < 0.0f) { ok = false; break; }
                    ok = MirrorMeshGeometry(working, modifier.axis,
                                            modifier.amount);
                    break;
                }
                case MeshModifierType::Array:
                    ok = ArrayMeshGeometry(working, modifier.axis,
                                           modifier.count, modifier.amount);
                    break;
                case MeshModifierType::Bevel: {
                    std::vector<uint32> faces;
                    const size_t faceCount = working.GetIndices().size() / 3;
                    faces.reserve(faceCount);
                    for (size_t face = 0; face < faceCount; ++face)
                        faces.push_back(static_cast<uint32>(face));
                    ok = !faces.empty() &&
                         BevelMeshFaces(working, faces, modifier.amount, 0.0f,
                                        modifier.segments);
                    break;
                }
                case MeshModifierType::Smooth: {
                    if (modifier.segments == 0u || modifier.segments > 16u ||
                        !std::isfinite(modifier.amount) ||
                        modifier.amount <= 0.0f || modifier.amount > 1.0f) {
                        ok = false;
                        break;
                    }
                    std::vector<uint32> vertices;
                    vertices.reserve(working.GetVertices().size());
                    for (uint32 v = 0;
                         v < static_cast<uint32>(working.GetVertices().size());
                         ++v)
                        vertices.push_back(v);
                    ok = !vertices.empty();
                    for (uint32 i = 0; ok && i < modifier.segments; ++i)
                        ok = SmoothMeshVertices(working, vertices,
                                                modifier.amount);
                    break;
                }
                case MeshModifierType::Inflate: {
                    std::vector<uint32> vertices;
                    vertices.reserve(working.GetVertices().size());
                    for (uint32 v = 0;
                         v < static_cast<uint32>(working.GetVertices().size());
                         ++v)
                        vertices.push_back(v);
                    ok = !vertices.empty() &&
                         InflateMeshVertices(working, vertices,
                                             modifier.amount);
                    break;
                }
                case MeshModifierType::FillHoles:
                    ok = FillMeshHoles(working);
                    break;
                case MeshModifierType::Poke: {
                    std::vector<uint32> faces;
                    const size_t faceCount = working.GetIndices().size() / 3;
                    faces.reserve(faceCount);
                    for (size_t face = 0; face < faceCount; ++face)
                        faces.push_back(static_cast<uint32>(face));
                    ok = !faces.empty() && PokeMeshFaces(working, faces);
                    break;
                }
                case MeshModifierType::Solidify:
                    ok = SolidifyMesh(working, modifier.amount);
                    break;
                case MeshModifierType::Twist:
                case MeshModifierType::Taper: {
                    std::vector<uint32> vertices;
                    Vec3 center(0.0f, 0.0f, 0.0f);
                    if (!working.GetVertices().empty()) {
                        Vec3 minP = working.GetVertices().front().position;
                        Vec3 maxP = minP;
                        for (const Vertex3D& vertex : working.GetVertices()) {
                            minP.x = (std::min)(minP.x, vertex.position.x);
                            minP.y = (std::min)(minP.y, vertex.position.y);
                            minP.z = (std::min)(minP.z, vertex.position.z);
                            maxP.x = (std::max)(maxP.x, vertex.position.x);
                            maxP.y = (std::max)(maxP.y, vertex.position.y);
                            maxP.z = (std::max)(maxP.z, vertex.position.z);
                        }
                        center = Vec3((minP.x + maxP.x) * 0.5f,
                                      (minP.y + maxP.y) * 0.5f,
                                      (minP.z + maxP.z) * 0.5f);
                    }
                    vertices.reserve(working.GetVertices().size());
                    for (uint32 v = 0;
                         v < static_cast<uint32>(working.GetVertices().size());
                         ++v)
                        vertices.push_back(v);
                    if (modifier.type == MeshModifierType::Twist)
                        ok = !vertices.empty() &&
                             TwistMeshVertices(working, vertices,
                                               modifier.axis, modifier.amount,
                                               center);
                    else
                        ok = !vertices.empty() &&
                             TaperMeshVertices(working, vertices,
                                               modifier.axis, modifier.amount,
                                               center);
                    break;
                }
                case MeshModifierType::RadialArray: {
                    Vec3 center(0.0f, 0.0f, 0.0f);
                    if (!working.GetVertices().empty()) {
                        Vec3 minP = working.GetVertices().front().position;
                        Vec3 maxP = minP;
                        for (const Vertex3D& vertex : working.GetVertices()) {
                            minP.x = (std::min)(minP.x, vertex.position.x);
                            minP.y = (std::min)(minP.y, vertex.position.y);
                            minP.z = (std::min)(minP.z, vertex.position.z);
                            maxP.x = (std::max)(maxP.x, vertex.position.x);
                            maxP.y = (std::max)(maxP.y, vertex.position.y);
                            maxP.z = (std::max)(maxP.z, vertex.position.z);
                        }
                        center = Vec3((minP.x + maxP.x) * 0.5f,
                                      (minP.y + maxP.y) * 0.5f,
                                      (minP.z + maxP.z) * 0.5f);
                    }
                    ok = modifier.amount != 0.0f &&
                         RadialArrayMeshGeometry(working, modifier.axis, center,
                                                 modifier.count,
                                                 modifier.amount);
                    break;
                }
                case MeshModifierType::Bend: {
                    Vec3 center(0.0f, 0.0f, 0.0f);
                    if (!working.GetVertices().empty()) {
                        Vec3 minP = working.GetVertices().front().position;
                        Vec3 maxP = minP;
                        for (const Vertex3D& vertex : working.GetVertices()) {
                            minP.x = (std::min)(minP.x, vertex.position.x);
                            minP.y = (std::min)(minP.y, vertex.position.y);
                            minP.z = (std::min)(minP.z, vertex.position.z);
                            maxP.x = (std::max)(maxP.x, vertex.position.x);
                            maxP.y = (std::max)(maxP.y, vertex.position.y);
                            maxP.z = (std::max)(maxP.z, vertex.position.z);
                        }
                        center = Vec3((minP.x + maxP.x) * 0.5f,
                                      (minP.y + maxP.y) * 0.5f,
                                      (minP.z + maxP.z) * 0.5f);
                    }
                    std::vector<uint32> vertices;
                    vertices.reserve(working.GetVertices().size());
                    for (uint32 v = 0;
                         v < static_cast<uint32>(working.GetVertices().size());
                         ++v)
                        vertices.push_back(v);
                    const int bendAxis = modifier.axis;
                    const int offsetAxis = (modifier.axis + 1) % 3;
                    ok = modifier.amount != 0.0f && !vertices.empty() &&
                         BendMeshVertices(working, vertices, bendAxis,
                                          offsetAxis, modifier.amount, center);
                    break;
                }
                case MeshModifierType::Decimate:
                    ok = DecimateMeshByClustering(working, modifier.amount);
                    break;
                case MeshModifierType::SubdivisionSurface: {
                    if (modifier.segments == 0u || modifier.segments > 4u) {
                        ok = false;
                        break;
                    }
                    ok = true;
                    for (uint32 i = 0; ok && i < modifier.segments; ++i)
                        ok = LoopSubdivideMesh(working);
                    break;
                }
                case MeshModifierType::Cast: {
                    std::vector<uint32> vertices;
                    vertices.reserve(working.GetVertices().size());
                    for (uint32 v = 0;
                         v < static_cast<uint32>(working.GetVertices().size());
                         ++v)
                        vertices.push_back(v);
                    ok = !vertices.empty() &&
                         ToSphereMeshVertices(working, vertices,
                                              modifier.amount);
                    break;
                }
                case MeshModifierType::Shear: {
                    std::vector<uint32> vertices;
                    vertices.reserve(working.GetVertices().size());
                    Vec3 center(0.0f, 0.0f, 0.0f);
                    if (!working.GetVertices().empty()) {
                        Vec3 minP = working.GetVertices().front().position;
                        Vec3 maxP = minP;
                        for (const Vertex3D& vertex : working.GetVertices()) {
                            minP.x = (std::min)(minP.x, vertex.position.x);
                            minP.y = (std::min)(minP.y, vertex.position.y);
                            minP.z = (std::min)(minP.z, vertex.position.z);
                            maxP.x = (std::max)(maxP.x, vertex.position.x);
                            maxP.y = (std::max)(maxP.y, vertex.position.y);
                            maxP.z = (std::max)(maxP.z, vertex.position.z);
                        }
                        center = Vec3((minP.x + maxP.x) * 0.5f,
                                      (minP.y + maxP.y) * 0.5f,
                                      (minP.z + maxP.z) * 0.5f);
                    }
                    for (uint32 v = 0;
                         v < static_cast<uint32>(working.GetVertices().size());
                         ++v)
                        vertices.push_back(v);
                    const int displacementAxis = modifier.axis;
                    const int alongAxis = (modifier.axis + 1) % 3;
                    ok = modifier.amount != 0.0f && !vertices.empty() &&
                         ShearMeshVertices(working, vertices, displacementAxis,
                                           alongAxis, modifier.amount, center);
                    break;
                }
                case MeshModifierType::Displace: {
                    std::vector<uint32> vertices;
                    vertices.reserve(working.GetVertices().size());
                    for (uint32 v = 0;
                         v < static_cast<uint32>(working.GetVertices().size());
                         ++v)
                        vertices.push_back(v);
                    ok = !vertices.empty() &&
                         DisplaceMeshVertices(working, vertices,
                                              modifier.amount,
                                              modifier.frequency);
                    break;
                }
                case MeshModifierType::Screw: {
                    std::vector<uint32> faces;
                    const size_t faceCount = working.GetIndices().size() / 3u;
                    faces.reserve(faceCount);
                    for (size_t face = 0; face < faceCount; ++face)
                        faces.push_back(static_cast<uint32>(face));
                    Vec3 center(0.0f, 0.0f, 0.0f);
                    if (!working.GetVertices().empty()) {
                        Vec3 minP = working.GetVertices().front().position;
                        Vec3 maxP = minP;
                        for (const Vertex3D& vertex : working.GetVertices()) {
                            minP.x = (std::min)(minP.x, vertex.position.x);
                            minP.y = (std::min)(minP.y, vertex.position.y);
                            minP.z = (std::min)(minP.z, vertex.position.z);
                            maxP.x = (std::max)(maxP.x, vertex.position.x);
                            maxP.y = (std::max)(maxP.y, vertex.position.y);
                            maxP.z = (std::max)(maxP.z, vertex.position.z);
                        }
                        center = Vec3((minP.x + maxP.x) * 0.5f,
                                      (minP.y + maxP.y) * 0.5f,
                                      (minP.z + maxP.z) * 0.5f);
                    }
                    ok = !faces.empty() &&
                         ScrewMeshFaceRegion(working, faces, modifier.axis,
                                             center, modifier.amount,
                                             modifier.segments,
                                             modifier.screwOffset);
                    break;
                }
                case MeshModifierType::EdgeSplit:
                    ok = SplitMeshBySharpEdges(working, modifier.amount);
                    break;
                case MeshModifierType::ConvexHull: {
                    Mesh hull;
                    if (!ComputeMeshConvexHull(working, hull)) {
                        ok = false;
                    } else {
                        working = std::move(hull);
                        ok = true;
                    }
                    break;
                }
            }
            if (!ok) return false;
        }
        outMesh = std::move(working);
        return true;
    }

    /// Applies the enabled modifiers in order to a scratch copy and commits
    /// only when every one succeeds (all-or-nothing): a failing modifier
    /// leaves @p mesh exactly as it was.
    inline bool ApplyMeshModifierStack(Mesh& mesh,
                                       const std::vector<MeshModifier>& stack) {
        Mesh evaluated;
        if (!EvaluateMeshModifierStack(mesh, stack, evaluated)) return false;
        mesh = std::move(evaluated);
        return true;
    }

    /// Ordered modifier list with bounds-checked editing, used by the
    /// viewport's modifier stack UI. Apply is all-or-nothing through
    /// ApplyMeshModifierStack.
    struct MeshModifierStack {
        std::vector<MeshModifier> modifiers;

        bool Add(const MeshModifier& modifier) {
            modifiers.push_back(modifier);
            return true;
        }
        bool SetType(size_t index, MeshModifierType type) {
            if (index >= modifiers.size() || !IsValidMeshModifierType(type))
                return false;
            modifiers[index].type = type;
            return true;
        }
        void Clear() { modifiers.clear(); }
        bool Remove(size_t index) {
            if (index >= modifiers.size()) return false;
            modifiers.erase(modifiers.begin() +
                            static_cast<std::ptrdiff_t>(index));
            return true;
        }
        bool Move(size_t from, size_t to) {
            if (from >= modifiers.size() || to >= modifiers.size() ||
                from == to)
                return false;
            const MeshModifier modifier = modifiers[from];
            modifiers.erase(modifiers.begin() +
                            static_cast<std::ptrdiff_t>(from));
            modifiers.insert(modifiers.begin() +
                                 static_cast<std::ptrdiff_t>(to),
                             modifier);
            return true;
        }
        bool SetEnabled(size_t index, bool enabled) {
            if (index >= modifiers.size()) return false;
            modifiers[index].enabled = enabled;
            return true;
        }
        bool SetAmount(size_t index, float amount) {
            if (index >= modifiers.size() || !std::isfinite(amount))
                return false;
            modifiers[index].amount = amount;
            return true;
        }
        bool SetAxis(size_t index, int32 axis) {
            if (index >= modifiers.size() || axis < 0 || axis > 2)
                return false;
            modifiers[index].axis = axis;
            return true;
        }
        bool SetCount(size_t index, uint32 count) {
            if (index >= modifiers.size() || count == 0u || count > 256u)
                return false;
            modifiers[index].count = count;
            return true;
        }
        bool SetSegments(size_t index, uint32 segments) {
            if (index >= modifiers.size() || segments == 0u ||
                segments > 16u)
                return false;
            modifiers[index].segments = segments;
            return true;
        }
        bool Apply(Mesh& mesh) const {
            return ApplyMeshModifierStack(mesh, modifiers);
        }
        size_t Size() const { return modifiers.size(); }
        bool Empty() const { return modifiers.empty(); }
    };

} // namespace Engine

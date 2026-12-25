#pragma once

/**
 * @file EditorMeshCleanup.h
 * @brief Mainstream mesh cleanup operators (9.453).
 *
 * Weld-by-distance, degenerate-face removal, duplicate-face removal and
 * loose-vertex cleanup. All helpers validate up front, preserve material
 * spans and leave the mesh untouched on rejection.
 */

#include "Engine/Editor/EditorMeshEdit.h"
#include "Engine/Editor/EditorMeshSelectionTools.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <vector>

namespace Engine {

    struct MeshCleanupOptions {
        bool weldByDistance = true;
        float weldThreshold = 0.001f;
        bool removeDegenerateFaces = true;
        bool removeDuplicateFaces = true;
        bool removeInteriorFaces = true;
        bool removeLooseVertices = true;
    };

    struct MeshCleanupReport {
        size_t verticesBefore = 0;
        size_t verticesAfter = 0;
        size_t facesBefore = 0;
        size_t facesAfter = 0;
        size_t removedDegenerateFaces = 0;
        size_t removedDuplicateFaces = 0;
        size_t removedInteriorFaces = 0;
    };

    namespace MeshCleanupDetail {
        inline float TriangleArea(const Mesh& mesh, size_t face) {
            const std::vector<uint32>& indices = mesh.GetIndices();
            const std::vector<Vertex3D>& vertices = mesh.GetVertices();
            const Vec3& p0 = vertices[indices[face * 3]].position;
            const Vec3& p1 = vertices[indices[face * 3 + 1]].position;
            const Vec3& p2 = vertices[indices[face * 3 + 2]].position;
            const Vec3 cross =
                Vec3::Cross(Vec3(p1.x - p0.x, p1.y - p0.y, p1.z - p0.z),
                            Vec3(p2.x - p0.x, p2.y - p0.y, p2.z - p0.z));
            const float area = 0.5f * Vec3::Length(cross);
            return std::isfinite(area) ? area : 0.0f;
        }

        inline void ApplyFaceRemoval(Mesh& mesh,
                                     const std::vector<uint32>& keepFace) {
            const std::vector<uint32> oldIndices = mesh.GetIndices();
            const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
            const bool hadSpans = !oldSpans.empty();
            const std::vector<MeshFaceMaterial> oldMaterials =
                CaptureMeshFaceMaterials(mesh);
            const size_t faceCount = oldIndices.size() / 3u;
            std::vector<uint32> newIndices;
            newIndices.reserve(faceCount * 3u);
            std::vector<MeshFaceMaterial> newMaterials;
            for (size_t face = 0; face < faceCount; ++face) {
                if (face >= keepFace.size() || keepFace[face] == 0u) continue;
                newIndices.push_back(oldIndices[face * 3]);
                newIndices.push_back(oldIndices[face * 3 + 1]);
                newIndices.push_back(oldIndices[face * 3 + 2]);
                newMaterials.push_back(face < oldMaterials.size()
                                           ? oldMaterials[face]
                                           : MeshFaceMaterial{});
            }
            mesh.SetIndices(std::move(newIndices));
            mesh.SetSpans(hadSpans
                              ? RebuildMeshSpansFromFaceMaterials(
                                    newMaterials, oldSpans)
                              : std::vector<MeshSpan>{});
            ApplyMeshVertexRemap(mesh, {});
        }
    } // namespace MeshCleanupDetail

    /// Removes degenerate faces (repeated vertex indices or near-zero area)
    /// and compacts vertices. Returns false on invalid mesh or when no face
    /// changed; @p outRemoved optionally reports the count.
    inline bool RemoveDegenerateMeshFaces(Mesh& mesh,
                                          size_t* outRemoved = nullptr) {
        if (!ValidateMeshIndices(mesh)) return false;
        const std::vector<uint32>& indices = mesh.GetIndices();
        const size_t faceCount = indices.size() / 3u;
        if (faceCount == 0u) return false;
        std::vector<uint32> keep(faceCount, 1u);
        size_t removed = 0;
        for (size_t face = 0; face < faceCount; ++face) {
            const uint32 a = indices[face * 3];
            const uint32 b = indices[face * 3 + 1];
            const uint32 c = indices[face * 3 + 2];
            if (a == b || b == c || a == c ||
                MeshCleanupDetail::TriangleArea(mesh, face) <= 1e-12f) {
                keep[face] = 0u;
                ++removed;
            }
        }
        if (removed == 0u) return false;
        Mesh working = mesh;
        MeshCleanupDetail::ApplyFaceRemoval(working, keep);
        if (!ValidateMeshIndices(working)) return false;
        mesh = std::move(working);
        if (outRemoved) *outRemoved = removed;
        return true;
    }

    /// Removes duplicate triangles (same unordered vertex triple, regardless
    /// of winding), keeping the first occurrence. Returns false on invalid
    /// mesh or when no duplicate exists.
    inline bool RemoveDuplicateMeshFaces(Mesh& mesh,
                                         size_t* outRemoved = nullptr) {
        if (!ValidateMeshIndices(mesh)) return false;
        const std::vector<uint32>& indices = mesh.GetIndices();
        const size_t faceCount = indices.size() / 3u;
        if (faceCount == 0u) return false;
        std::set<std::array<uint32, 3>> seen;
        std::vector<uint32> keep(faceCount, 1u);
        size_t removed = 0;
        for (size_t face = 0; face < faceCount; ++face) {
            std::array<uint32, 3> key = {indices[face * 3],
                                         indices[face * 3 + 1],
                                         indices[face * 3 + 2]};
            std::sort(key.begin(), key.end());
            if (!seen.insert(key).second) {
                keep[face] = 0u;
                ++removed;
            }
        }
        if (removed == 0u) return false;
        Mesh working = mesh;
        MeshCleanupDetail::ApplyFaceRemoval(working, keep);
        if (!ValidateMeshIndices(working)) return false;
        mesh = std::move(working);
        if (outRemoved) *outRemoved = removed;
        return true;
    }

    /// Removes interior faces (every edge used by at least three faces, as
    /// defined by FindMeshInteriorFaces), compacts unreferenced vertices and
    /// preserves spans/materials. Returns false on invalid/empty mesh or when
    /// no interior face exists; @p outRemoved optionally reports the count.
    inline bool RemoveMeshInteriorFaces(Mesh& mesh,
                                        size_t* outRemoved = nullptr) {
        if (!ValidateMeshIndices(mesh)) return false;
        const size_t faceCount = mesh.GetIndices().size() / 3u;
        if (faceCount == 0u) return false;
        MeshSelectionElements interior;
        if (!FindMeshInteriorFaces(mesh, interior) || interior.faces.empty())
            return false;
        std::vector<uint32> keep(faceCount, 1u);
        size_t removed = 0;
        for (uint32 face : interior.faces) {
            if (face >= faceCount) return false;
            if (keep[face] == 1u) {
                keep[face] = 0u;
                ++removed;
            }
        }
        if (removed == 0u) return false;
        Mesh working = mesh;
        MeshCleanupDetail::ApplyFaceRemoval(working, keep);
        if (!ValidateMeshIndices(working) || working.GetIndices().empty())
            return false;
        mesh = std::move(working);
        if (outRemoved) *outRemoved = removed;
        return true;
    }

    /// Full cleanup pipeline on a scratch copy (all-or-nothing): weld
    /// vertices by distance, remove degenerate faces, remove duplicate faces,
    /// remove interior faces (when enabled) and delete loose vertices in that
    /// order. Invalid options/mesh return false without mutating @p mesh;
    /// otherwise returns true and fills @p outReport when supplied.
    inline bool CleanupMesh(Mesh& mesh, const MeshCleanupOptions& options,
                            MeshCleanupReport* outReport = nullptr) {
        if (!ValidateMeshIndices(mesh) || mesh.GetVertices().empty()) return false;
        if (options.weldByDistance &&
            (!std::isfinite(options.weldThreshold) ||
             options.weldThreshold <= 0.0f))
            return false;
        Mesh working = mesh;
        MeshCleanupReport report;
        report.verticesBefore = working.GetVertices().size();
        report.facesBefore = working.GetIndices().size() / 3u;
        if (options.weldByDistance) {
            std::vector<uint32> allVertices;
            allVertices.reserve(working.GetVertices().size());
            for (uint32 v = 0;
                 v < static_cast<uint32>(working.GetVertices().size()); ++v)
                allVertices.push_back(v);
            if (!allVertices.empty() &&
                !MergeMeshVerticesByDistance(working, allVertices,
                                             options.weldThreshold))
                return false;
        }
        if (options.removeDegenerateFaces) {
            size_t removed = 0;
            if (RemoveDegenerateMeshFaces(working, &removed))
                report.removedDegenerateFaces = removed;
        }
        if (options.removeDuplicateFaces) {
            size_t removed = 0;
            if (RemoveDuplicateMeshFaces(working, &removed))
                report.removedDuplicateFaces = removed;
        }
        if (options.removeInteriorFaces) {
            size_t removed = 0;
            if (RemoveMeshInteriorFaces(working, &removed))
                report.removedInteriorFaces = removed;
        }
        if (options.removeLooseVertices) RemoveLooseMeshVertices(working);
        if (!ValidateMeshIndices(working)) return false;
        report.verticesAfter = working.GetVertices().size();
        report.facesAfter = working.GetIndices().size() / 3u;
        mesh = std::move(working);
        if (outReport) *outReport = report;
        return true;
    }

} // namespace Engine

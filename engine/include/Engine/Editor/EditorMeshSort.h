#pragma once

/**
 * @file EditorMeshSort.h
 * @brief Deterministic mesh element sorting (9.504).
 *
 * Reorders vertices or faces by a local axis offset or by material slot,
 * remapping indices and rebuilding material spans. All operations are
 * all-or-nothing; already-sorted input rejects as a no-op and leaves the
 * mesh untouched.
 */

#include "Engine/Editor/EditorMeshEdit.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <numeric>
#include <vector>

namespace Engine {

    /// Sorts vertices by their signed offset from @p origin along @p axis
    /// (0=X, 1=Y, 2=Z; descending when requested; ties keep ascending vertex
    /// order), remapping all indices and preserving attributes/flags. Index
    /// ranges (spans) stay valid because indices are remapped consistently.
    /// Rejects invalid/empty meshes, non-finite input or no-op sorts.
    inline bool SortMeshVerticesByAxis(Mesh& mesh, const Vec3& origin,
                                       int axis, bool descending) {
        if (!ValidateMeshIndices(mesh) || mesh.GetVertices().empty() ||
            !IsFiniteVec3(origin) || axis < 0 || axis > 2)
            return false;
        const std::vector<Vertex3D> oldVertices = mesh.GetVertices();
        std::vector<uint32> order(oldVertices.size());
        std::iota(order.begin(), order.end(), 0u);
        std::stable_sort(order.begin(), order.end(),
                         [&](uint32 l, uint32 r) {
                             const float cl = oldVertices[l].position[axis] -
                                              origin[axis];
                             const float cr = oldVertices[r].position[axis] -
                                              origin[axis];
                             if (cl != cr) return descending ? cl > cr : cl < cr;
                             return l < r;
                         });
        bool changed = false;
        for (size_t i = 0; i < order.size(); ++i) {
            if (!std::isfinite(oldVertices[order[i]].position[axis]))
                return false;
            if (order[i] != static_cast<uint32>(i)) changed = true;
        }
        if (!changed) return false;
        std::vector<uint32> remap(oldVertices.size());
        for (size_t i = 0; i < order.size(); ++i)
            remap[order[i]] = static_cast<uint32>(i);

        std::vector<Vertex3D> newVertices;
        newVertices.reserve(oldVertices.size());
        const std::vector<uint8_t> oldFlags = mesh.GetVertexFlags();
        std::vector<uint8_t> newFlags;
        if (!oldFlags.empty()) newFlags.reserve(oldFlags.size());
        for (uint32 oldIndex : order) {
            newVertices.push_back(oldVertices[oldIndex]);
            if (!oldFlags.empty())
                newFlags.push_back(oldIndex < oldFlags.size()
                                       ? oldFlags[oldIndex]
                                       : static_cast<uint8_t>(0));
        }
        std::vector<uint32> newIndices;
        newIndices.reserve(mesh.GetIndices().size());
        for (uint32 index : mesh.GetIndices()) {
            if (index >= remap.size()) return false;
            newIndices.push_back(remap[index]);
        }
        Mesh result = mesh;
        result.SetVertices(std::move(newVertices));
        result.SetIndices(std::move(newIndices));
        if (!oldFlags.empty()) result.SetVertexFlags(std::move(newFlags));
        if (!ValidateMeshIndices(result)) return false;
        mesh = std::move(result);
        return true;
    }

    /// Sorts faces by their centroid's signed offset from @p origin along
    /// @p axis (stable; ties keep ascending face order), reordering index
    /// triples and face materials and rebuilding material spans. Rejects
    /// invalid/empty meshes, non-finite centroids/input or no-op sorts.
    inline bool SortMeshFacesByAxis(Mesh& mesh, const Vec3& origin, int axis,
                                    bool descending) {
        if (!ValidateMeshIndices(mesh) || mesh.GetIndices().empty() ||
            !IsFiniteVec3(origin) || axis < 0 || axis > 2)
            return false;
        const std::vector<Vertex3D> vertices = mesh.GetVertices();
        const std::vector<uint32> oldIndices = mesh.GetIndices();
        const size_t faceCount = oldIndices.size() / 3u;
        std::vector<float> keys(faceCount);
        for (size_t face = 0; face < faceCount; ++face) {
            const Vec3& a = vertices[oldIndices[face * 3u]].position;
            const Vec3& b = vertices[oldIndices[face * 3u + 1u]].position;
            const Vec3& c = vertices[oldIndices[face * 3u + 2u]].position;
            const float centroid = (a[axis] + b[axis] + c[axis]) / 3.0f;
            if (!std::isfinite(centroid)) return false;
            keys[face] = centroid - origin[axis];
        }
        std::vector<uint32> order(faceCount);
        std::iota(order.begin(), order.end(), 0u);
        std::stable_sort(order.begin(), order.end(),
                         [&](uint32 l, uint32 r) {
                             if (keys[l] != keys[r])
                                 return descending ? keys[l] > keys[r]
                                                   : keys[l] < keys[r];
                             return l < r;
                         });
        bool changed = false;
        for (size_t i = 0; i < order.size(); ++i)
            if (order[i] != static_cast<uint32>(i)) changed = true;
        if (!changed) return false;

        const std::vector<MeshFaceMaterial> oldFaceMaterials =
            CaptureMeshFaceMaterials(mesh);
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        const bool hadSpans = !oldSpans.empty();
        std::vector<uint32> newIndices;
        newIndices.reserve(oldIndices.size());
        std::vector<MeshFaceMaterial> newFaceMaterials;
        for (uint32 face : order) {
            newIndices.push_back(oldIndices[face * 3u]);
            newIndices.push_back(oldIndices[face * 3u + 1u]);
            newIndices.push_back(oldIndices[face * 3u + 2u]);
            newFaceMaterials.push_back(
                face < oldFaceMaterials.size()
                    ? oldFaceMaterials[face]
                    : MeshFaceMaterial{});
        }
        Mesh result = mesh;
        result.SetIndices(std::move(newIndices));
        if (hadSpans)
            result.SetSpans(RebuildMeshSpansFromFaceMaterials(newFaceMaterials,
                                                              oldSpans));
        if (!ValidateMeshIndices(result)) return false;
        mesh = std::move(result);
        return true;
    }

    /// Groups faces by material slot (ascending; uncovered faces count as
    /// material 0) while keeping the relative order inside each material,
    /// then rebuilds contiguous material spans. Rejects invalid/empty meshes
    /// or inputs where nothing changes (single material).
    inline bool SortMeshFacesByMaterial(Mesh& mesh) {
        if (!ValidateMeshIndices(mesh) || mesh.GetIndices().empty())
            return false;
        const std::vector<MeshFaceMaterial> faceMaterials =
            CaptureMeshFaceMaterials(mesh);
        const std::vector<MeshSpan> oldSpans = mesh.GetSpans();
        if (oldSpans.empty()) return false; // single material: nothing to group
        const size_t faceCount = mesh.GetIndices().size() / 3u;
        std::map<uint32, std::vector<uint32>> groups;
        for (size_t face = 0; face < faceCount; ++face) {
            const MeshFaceMaterial material =
                face < faceMaterials.size() ? faceMaterials[face]
                                            : MeshFaceMaterial{};
            groups[material.covered ? material.materialIndex : 0u].push_back(
                static_cast<uint32>(face));
        }
        if (groups.size() < 2u) return false;
        std::vector<uint32> order;
        order.reserve(faceCount);
        for (const auto& entry : groups)
            for (uint32 face : entry.second) order.push_back(face);
        bool changed = false;
        for (size_t i = 0; i < order.size(); ++i)
            if (order[i] != static_cast<uint32>(i)) changed = true;
        if (!changed) return false;

        const std::vector<uint32> oldIndices = mesh.GetIndices();
        std::vector<uint32> newIndices;
        newIndices.reserve(oldIndices.size());
        std::vector<MeshFaceMaterial> newFaceMaterials;
        for (uint32 face : order) {
            newIndices.push_back(oldIndices[face * 3u]);
            newIndices.push_back(oldIndices[face * 3u + 1u]);
            newIndices.push_back(oldIndices[face * 3u + 2u]);
            newFaceMaterials.push_back(
                face < faceMaterials.size() ? faceMaterials[face]
                                            : MeshFaceMaterial{});
        }
        Mesh result = mesh;
        result.SetIndices(std::move(newIndices));
        result.SetSpans(
            RebuildMeshSpansFromFaceMaterials(newFaceMaterials, oldSpans));
        if (!ValidateMeshIndices(result)) return false;
        mesh = std::move(result);
        return true;
    }

} // namespace Engine

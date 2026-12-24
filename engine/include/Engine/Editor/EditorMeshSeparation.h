#pragma once

/**
 * @file EditorMeshSeparation.h
 * @brief Face-region separation into independent meshes (9.484).
 */

#include "Engine/Editor/EditorMeshComponents.h"

#include <algorithm>
#include <cstdint>
#include <unordered_set>
#include <vector>

namespace Engine {

    /// Splits selected faces out of @p source into @p outSeparated and leaves
    /// the unselected faces in @p outRemaining. Both outputs are compact
    /// meshes preserving vertex attributes/flags, face materials and spans;
    /// shared boundary vertices are duplicated as required. Loose vertices
    /// not referenced by any face remain in @p outRemaining.
    /// Rejects invalid/empty source, empty selection, out-of-range face IDs
    /// or selecting every face; outputs are untouched on failure.
    inline bool SeparateMeshFaces(const Mesh& source,
                                  const std::vector<uint32>& selectedFaces,
                                  Mesh& outSeparated, Mesh& outRemaining) {
        if (!ValidateMeshIndices(source) || source.GetVertices().empty() ||
            source.GetIndices().empty() || selectedFaces.empty())
            return false;
        const std::vector<uint32>& indices = source.GetIndices();
        const size_t faceCount = indices.size() / 3u;
        std::unordered_set<uint32> selected;
        for (uint32 face : selectedFaces) {
            if (face >= faceCount) return false;
            selected.insert(face);
        }
        if (selected.empty() || selected.size() >= faceCount) return false;

        std::vector<uint32> selectedFaceList;
        std::vector<uint32> remainingFaceList;
        std::unordered_set<uint32> selectedVertices;
        std::unordered_set<uint32> remainingVertices;
        std::unordered_set<uint32> referencedVertices;
        for (size_t face = 0; face < faceCount; ++face) {
            const bool isSelected = selected.count(static_cast<uint32>(face)) != 0;
            const uint32 f = static_cast<uint32>(face);
            if (isSelected)
                selectedFaceList.push_back(f);
            else
                remainingFaceList.push_back(f);
            for (uint32 e = 0; e < 3u; ++e) {
                const uint32 v = indices[face * 3u + e];
                referencedVertices.insert(v);
                if (isSelected)
                    selectedVertices.insert(v);
                else
                    remainingVertices.insert(v);
            }
        }
        // Loose vertices belong to the remainder, matching mainstream
        // separation behavior (no geometry is silently discarded).
        for (uint32 v = 0; v < static_cast<uint32>(source.GetVertexCount());
             ++v) {
            if (referencedVertices.count(v) == 0) remainingVertices.insert(v);
        }
        if (selectedFaceList.empty() || remainingFaceList.empty()) return false;

        auto sortedList = [](const std::unordered_set<uint32>& set) {
            std::vector<uint32> out(set.begin(), set.end());
            std::sort(out.begin(), out.end());
            return out;
        };
        Mesh separated;
        Mesh remaining;
        MeshComponentDetail::BuildSubMesh(source, sortedList(selectedVertices),
                                          selectedFaceList, separated);
        MeshComponentDetail::BuildSubMesh(source, sortedList(remainingVertices),
                                          remainingFaceList, remaining);
        if (separated.GetIndices().empty() || remaining.GetIndices().empty() ||
            !ValidateMeshIndices(separated) || !ValidateMeshIndices(remaining))
            return false;
        outSeparated = std::move(separated);
        outRemaining = std::move(remaining);
        return true;
    }

} // namespace Engine

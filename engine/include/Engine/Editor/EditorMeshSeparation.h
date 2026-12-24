#pragma once

/**
 * @file EditorMeshSeparation.h
 * @brief Face-region separation into independent meshes (9.484).
 */

#include "Engine/Editor/EditorMeshComponents.h"

#include <algorithm>
#include <cstdint>
#include <map>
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

    /// Separates faces by material slot: the largest material group (by face
    /// count; ties use lowest material index) remains in @p outBase, while
    /// every other material group is emitted in ascending material-index
    /// order into @p outParts. Uncovered faces belong to material 0.
    /// Attributes/flags/materials/spans are preserved; requires at least two
    /// material groups and leaves outputs untouched on failure.
    inline bool SeparateMeshByMaterial(const Mesh& source, Mesh& outBase,
                                       std::vector<Mesh>& outParts) {
        if (!ValidateMeshIndices(source) || source.GetVertices().empty() ||
            source.GetIndices().empty())
            return false;
        const std::vector<uint32>& indices = source.GetIndices();
        const size_t faceCount = indices.size() / 3u;
        const std::vector<MeshFaceMaterial> faceMaterials =
            CaptureMeshFaceMaterials(source);
        std::map<uint32, std::vector<uint32>> groups;
        for (size_t face = 0; face < faceCount; ++face) {
            const MeshFaceMaterial material =
                face < faceMaterials.size()
                    ? faceMaterials[face]
                    : MeshFaceMaterial{};
            const uint32 materialIndex =
                material.covered ? material.materialIndex : 0u;
            groups[materialIndex].push_back(static_cast<uint32>(face));
        }
        if (groups.size() < 2u) return false;
        std::vector<std::pair<uint32, std::vector<uint32>>> ordered;
        ordered.reserve(groups.size());
        for (auto& entry : groups)
            ordered.push_back({entry.first, std::move(entry.second)});
        size_t baseIndex = 0u;
        for (size_t i = 1u; i < ordered.size(); ++i) {
            if (ordered[i].second.size() > ordered[baseIndex].second.size())
                baseIndex = i;
        }
        auto buildGroup = [&](const std::vector<uint32>& faces,
                              Mesh& outMesh) -> bool {
            std::unordered_set<uint32> usedVertices;
            for (uint32 face : faces) {
                for (uint32 corner = 0; corner < 3u; ++corner)
                    usedVertices.insert(indices[face * 3u + corner]);
            }
            std::vector<uint32> vertices(usedVertices.begin(),
                                         usedVertices.end());
            std::sort(vertices.begin(), vertices.end());
            Mesh part;
            MeshComponentDetail::BuildSubMesh(source, vertices, faces, part);
            if (part.GetIndices().empty() || !ValidateMeshIndices(part))
                return false;
            outMesh = std::move(part);
            return true;
        };
        Mesh base;
        if (!buildGroup(ordered[baseIndex].second, base)) return false;
        std::vector<Mesh> parts;
        parts.reserve(ordered.size() - 1u);
        for (size_t i = 0; i < ordered.size(); ++i) {
            if (i == baseIndex) continue;
            Mesh part;
            if (!buildGroup(ordered[i].second, part)) return false;
            parts.push_back(std::move(part));
        }
        if (parts.empty()) return false;
        outBase = std::move(base);
        outParts = std::move(parts);
        return true;
    }

} // namespace Engine

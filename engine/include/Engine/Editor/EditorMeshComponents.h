#pragma once

/**
 * @file EditorMeshComponents.h
 * @brief Loose-part component analysis and cleanup (9.478).
 */

#include "Engine/Editor/EditorMeshEdit.h"

#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Engine {

    namespace MeshComponentDetail {
        inline std::vector<std::vector<uint32>> FindComponents(
            const Mesh& mesh, std::vector<std::vector<uint32>>& outFaces) {
            std::vector<std::vector<uint32>> vertexComponents;
            outFaces.clear();
            const std::vector<Vertex3D>& vertices = mesh.GetVertices();
            const std::vector<uint32>& indices = mesh.GetIndices();
            if (!ValidateMeshIndices(mesh) || vertices.empty()) return {};
            const size_t vertexCount = vertices.size();
            std::vector<std::vector<uint32>> adjacency(vertexCount);
            const size_t faceCount = indices.size() / 3u;
            for (size_t face = 0; face < faceCount; ++face) {
                for (uint32 e = 0; e < 3u; ++e) {
                    const uint32 a = indices[face * 3u + e];
                    const uint32 b = indices[face * 3u + (e + 1u) % 3u];
                    adjacency[a].push_back(b);
                    adjacency[b].push_back(a);
                }
            }
            std::vector<uint32> faceComponent(faceCount, 0xFFFFFFFFu);
            std::unordered_map<uint32, uint32> componentOfVertex;
            for (uint32 start = 0; start < static_cast<uint32>(vertexCount);
                 ++start) {
                if (componentOfVertex.count(start) != 0) continue;
                const uint32 componentId =
                    static_cast<uint32>(vertexComponents.size());
                std::vector<uint32> component;
                std::vector<uint32> queue{start};
                componentOfVertex[start] = componentId;
                size_t head = 0;
                while (head < queue.size()) {
                    const uint32 v = queue[head++];
                    component.push_back(v);
                    for (uint32 nb : adjacency[v]) {
                        if (componentOfVertex.count(nb) != 0) continue;
                        componentOfVertex[nb] = componentId;
                        queue.push_back(nb);
                    }
                }
                std::sort(component.begin(), component.end());
                vertexComponents.push_back(std::move(component));
                outFaces.emplace_back();
            }
            for (size_t face = 0; face < faceCount; ++face) {
                const uint32 first = indices[face * 3u];
                const uint32 componentId = componentOfVertex[first];
                faceComponent[face] = componentId;
                outFaces[componentId].push_back(static_cast<uint32>(face));
            }
            return vertexComponents;
        }

        inline void BuildSubMesh(const Mesh& source,
                                 const std::vector<uint32>& vertices,
                                 const std::vector<uint32>& faces,
                                 Mesh& outMesh) {
            const std::vector<Vertex3D>& srcVertices = source.GetVertices();
            const std::vector<uint32>& srcIndices = source.GetIndices();
            const std::vector<uint8_t> srcFlags = source.GetVertexFlags();
            const std::vector<MeshSpan> srcSpans = source.GetSpans();
            const bool hadSpans = !srcSpans.empty();
            const std::vector<MeshFaceMaterial> srcFaceMaterials =
                CaptureMeshFaceMaterials(source);
            std::unordered_map<uint32, uint32> remap;
            std::vector<Vertex3D> newVertices;
            std::vector<uint8_t> newFlags;
            for (uint32 v : vertices) {
                remap[v] = static_cast<uint32>(newVertices.size());
                newVertices.push_back(srcVertices[v]);
                if (!srcFlags.empty())
                    newFlags.push_back(v < srcFlags.size() ? srcFlags[v] : 0u);
            }
            std::vector<uint32> newIndices;
            std::vector<MeshFaceMaterial> faceMaterials;
            for (uint32 face : faces) {
                newIndices.push_back(remap[srcIndices[face * 3u]]);
                newIndices.push_back(remap[srcIndices[face * 3u + 1u]]);
                newIndices.push_back(remap[srcIndices[face * 3u + 2u]]);
                faceMaterials.push_back(face < srcFaceMaterials.size()
                                            ? srcFaceMaterials[face]
                                            : MeshFaceMaterial{});
            }
            Mesh part;
            part.SetVertices(std::move(newVertices));
            part.SetIndices(std::move(newIndices));
            if (!srcFlags.empty()) part.SetVertexFlags(std::move(newFlags));
            part.SetSpans(hadSpans
                              ? RebuildMeshSpansFromFaceMaterials(faceMaterials,
                                                                  srcSpans)
                              : std::vector<MeshSpan>{});
            outMesh = std::move(part);
        }
    } // namespace MeshComponentDetail

    /// Splits a mesh into loose connected parts (by vertex/edge adjacency);
    /// loose vertices become single-vertex parts. Deterministic order by
    /// lowest vertex index; each part preserves attributes/materials/spans.
    /// Invalid/empty meshes return false without touching @p outParts.
    inline bool SplitMeshIntoComponents(const Mesh& mesh,
                                        std::vector<Mesh>& outParts) {
        if (!ValidateMeshIndices(mesh) || mesh.GetVertices().empty())
            return false;
        std::vector<std::vector<uint32>> facesByComponent;
        const auto verticesByComponent =
            MeshComponentDetail::FindComponents(mesh, facesByComponent);
        if (verticesByComponent.empty()) return false;
        std::vector<Mesh> parts;
        parts.reserve(verticesByComponent.size());
        for (size_t i = 0; i < verticesByComponent.size(); ++i) {
            Mesh part;
            MeshComponentDetail::BuildSubMesh(mesh, verticesByComponent[i],
                                              facesByComponent[i], part);
            parts.push_back(std::move(part));
        }
        outParts = std::move(parts);
        return true;
    }

    /// Removes connected components with fewer than @p minVertices vertices.
    /// Requires minVertices > 0, at least one component kept and at least one
    /// removed; invalid/no-op inputs leave the mesh untouched.
    inline bool RemoveSmallMeshComponents(Mesh& mesh, uint32 minVertices) {
        if (minVertices == 0u || !ValidateMeshIndices(mesh) ||
            mesh.GetVertices().empty())
            return false;
        std::vector<std::vector<uint32>> facesByComponent;
        const auto verticesByComponent =
            MeshComponentDetail::FindComponents(mesh, facesByComponent);
        if (verticesByComponent.size() < 2u) return false;
        std::vector<uint32> keptFaces;
        bool anyKept = false;
        bool anyRemoved = false;
        for (size_t i = 0; i < verticesByComponent.size(); ++i) {
            const bool keep =
                verticesByComponent[i].size() >= minVertices;
            if (keep) {
                anyKept = true;
                keptFaces.insert(keptFaces.end(), facesByComponent[i].begin(),
                                 facesByComponent[i].end());
            } else {
                anyRemoved = anyRemoved ||
                             !facesByComponent[i].empty() ||
                             !verticesByComponent[i].empty();
            }
        }
        if (!anyKept || !anyRemoved) return false;
        std::sort(keptFaces.begin(), keptFaces.end());
        std::vector<uint32> keptVertices;
        for (size_t i = 0; i < verticesByComponent.size(); ++i) {
            if (verticesByComponent[i].size() < minVertices) continue;
            keptVertices.insert(keptVertices.end(),
                                verticesByComponent[i].begin(),
                                verticesByComponent[i].end());
        }
        std::sort(keptVertices.begin(), keptVertices.end());
        Mesh result;
        MeshComponentDetail::BuildSubMesh(mesh, keptVertices, keptFaces,
                                          result);
        if (!ValidateMeshIndices(result) || result.GetIndices().empty())
            return false;
        mesh = std::move(result);
        return true;
    }

    /// Separates a mesh into loose connected components: the largest
    /// component (most vertices; ties use lowest first vertex index) stays
    /// in @p outBase, while every other component is emitted in original
    /// component order into @p outParts (isolated vertices become
    /// single-vertex parts). Attributes/flags/materials/spans are preserved.
    /// Requires at least two components; outputs are untouched on failure.
    inline bool SeparateMeshLooseParts(const Mesh& source, Mesh& outBase,
                                       std::vector<Mesh>& outParts) {
        if (!ValidateMeshIndices(source) || source.GetVertices().empty())
            return false;
        std::vector<std::vector<uint32>> facesByComponent;
        const auto verticesByComponent =
            MeshComponentDetail::FindComponents(source, facesByComponent);
        if (verticesByComponent.size() < 2u) return false;
        size_t baseIndex = 0u;
        for (size_t i = 1u; i < verticesByComponent.size(); ++i) {
            if (verticesByComponent[i].size() >
                verticesByComponent[baseIndex].size())
                baseIndex = i;
        }
        Mesh base;
        MeshComponentDetail::BuildSubMesh(source,
                                          verticesByComponent[baseIndex],
                                          facesByComponent[baseIndex], base);
        if (base.GetVertices().empty() || !ValidateMeshIndices(base))
            return false;
        std::vector<Mesh> parts;
        parts.reserve(verticesByComponent.size() - 1u);
        for (size_t i = 0u; i < verticesByComponent.size(); ++i) {
            if (i == baseIndex) continue;
            Mesh part;
            MeshComponentDetail::BuildSubMesh(
                source, verticesByComponent[i], facesByComponent[i], part);
            if (part.GetVertices().empty() || !ValidateMeshIndices(part))
                return false;
            parts.push_back(std::move(part));
        }
        if (parts.empty()) return false;
        outBase = std::move(base);
        outParts = std::move(parts);
        return true;
    }

    /// Keeps only the largest connected component (most vertices; ties use
    /// lowest first vertex index). Returns false when the mesh has fewer
    /// than two components or input is invalid.
    inline bool KeepLargestMeshComponent(Mesh& mesh) {
        if (!ValidateMeshIndices(mesh) || mesh.GetVertices().empty())
            return false;
        std::vector<std::vector<uint32>> facesByComponent;
        const auto verticesByComponent =
            MeshComponentDetail::FindComponents(mesh, facesByComponent);
        if (verticesByComponent.size() < 2u) return false;
        size_t best = 0;
        for (size_t i = 1; i < verticesByComponent.size(); ++i) {
            if (verticesByComponent[i].size() >
                verticesByComponent[best].size())
                best = i;
        }
        Mesh result;
        MeshComponentDetail::BuildSubMesh(mesh, verticesByComponent[best],
                                          facesByComponent[best], result);
        if (!ValidateMeshIndices(result)) return false;
        mesh = std::move(result);
        return true;
    }

} // namespace Engine

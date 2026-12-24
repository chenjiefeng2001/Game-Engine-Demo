#pragma once

/**
 * @file EditorMeshAnalysis.h
 * @brief Deterministic mesh topology/geometry statistics (9.486).
 */

#include "Engine/Editor/EditorMeshEdit.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <queue>
#include <unordered_map>
#include <vector>

namespace Engine {

    struct MeshStatistics {
        size_t vertexCount = 0;
        size_t triangleCount = 0;
        size_t edgeCount = 0;
        size_t boundaryEdgeCount = 0;
        size_t nonManifoldEdgeCount = 0;
        size_t windingConflictEdgeCount = 0;
        size_t looseVertexCount = 0;
        size_t connectedComponentCount = 0;
        size_t degenerateTriangleCount = 0;
        int eulerCharacteristic = 0;
        float surfaceArea = 0.0f;
        float signedVolume = 0.0f;
        Vec3 boundsMin{0.0f, 0.0f, 0.0f};
        Vec3 boundsMax{0.0f, 0.0f, 0.0f};
        Vec3 boundsSize{0.0f, 0.0f, 0.0f};
        bool isClosedManifold = false;
    };

    /// Computes deterministic topology/geometry statistics for @p mesh.
    /// Rejects invalid indices, empty vertices or non-finite coordinates/area/
    /// volume; @p outStats is untouched on failure.
    inline bool ComputeMeshStatistics(const Mesh& mesh,
                                      MeshStatistics& outStats) {
        if (!ValidateMeshIndices(mesh) || mesh.GetVertices().empty())
            return false;
        const std::vector<Vertex3D>& vertices = mesh.GetVertices();
        const std::vector<uint32>& indices = mesh.GetIndices();
        for (const Vertex3D& vertex : vertices) {
            if (!std::isfinite(vertex.position.x) ||
                !std::isfinite(vertex.position.y) ||
                !std::isfinite(vertex.position.z))
                return false;
        }
        const size_t vertexCount = vertices.size();
        const size_t faceCount = indices.size() / 3u;

        struct EdgeUse {
            uint32_t uses = 0;
            uint32_t forward = 0;
            uint32_t reverse = 0;
        };
        std::unordered_map<uint64, EdgeUse> edges;
        edges.reserve(faceCount * 3u);
        std::vector<uint32_t> referenced(vertexCount, 0u);
        double areaSum = 0.0;
        double volumeSum = 0.0;
        size_t degenerate = 0u;

        Vec3 boundsMin = vertices.front().position;
        Vec3 boundsMax = vertices.front().position;
        for (const Vertex3D& vertex : vertices) {
            boundsMin.x = (std::min)(boundsMin.x, vertex.position.x);
            boundsMin.y = (std::min)(boundsMin.y, vertex.position.y);
            boundsMin.z = (std::min)(boundsMin.z, vertex.position.z);
            boundsMax.x = (std::max)(boundsMax.x, vertex.position.x);
            boundsMax.y = (std::max)(boundsMax.y, vertex.position.y);
            boundsMax.z = (std::max)(boundsMax.z, vertex.position.z);
        }

        for (size_t face = 0; face < faceCount; ++face) {
            const uint32_t a = indices[face * 3u];
            const uint32_t b = indices[face * 3u + 1u];
            const uint32_t c = indices[face * 3u + 2u];
            referenced[a] = 1u;
            referenced[b] = 1u;
            referenced[c] = 1u;
            const Vec3& p0 = vertices[a].position;
            const Vec3& p1 = vertices[b].position;
            const Vec3& p2 = vertices[c].position;
            const double abx = static_cast<double>(p1.x) - p0.x;
            const double aby = static_cast<double>(p1.y) - p0.y;
            const double abz = static_cast<double>(p1.z) - p0.z;
            const double acx = static_cast<double>(p2.x) - p0.x;
            const double acy = static_cast<double>(p2.y) - p0.y;
            const double acz = static_cast<double>(p2.z) - p0.z;
            const double cx = aby * acz - abz * acy;
            const double cy = abz * acx - abx * acz;
            const double cz = abx * acy - aby * acx;
            const double area =
                0.5 * std::sqrt(cx * cx + cy * cy + cz * cz);
            if (!std::isfinite(area)) return false;
            if (area <= 1e-12) ++degenerate;
            areaSum += area;
            const double volumeTerm =
                (static_cast<double>(p0.x) *
                     (static_cast<double>(p1.y) * p2.z -
                      static_cast<double>(p1.z) * p2.y) +
                 static_cast<double>(p0.y) *
                     (static_cast<double>(p1.z) * p2.x -
                      static_cast<double>(p1.x) * p2.z) +
                 static_cast<double>(p0.z) *
                     (static_cast<double>(p1.x) * p2.y -
                      static_cast<double>(p1.y) * p2.x)) /
                6.0;
            if (!std::isfinite(volumeTerm)) return false;
            volumeSum += volumeTerm;

            const uint32_t corners[3] = {a, b, c};
            for (uint32_t e = 0; e < 3u; ++e) {
                const uint32_t u = corners[e];
                const uint32_t v = corners[(e + 1u) % 3u];
                if (u == v) continue;
                const uint32_t lo = (std::min)(u, v);
                const uint32_t hi = (std::max)(u, v);
                const uint64_t key =
                    (static_cast<uint64_t>(lo) << 32) | hi;
                EdgeUse& use = edges[key];
                ++use.uses;
                if (u < v)
                    ++use.forward;
                else
                    ++use.reverse;
            }
        }
        if (!std::isfinite(areaSum) || !std::isfinite(volumeSum))
            return false;
        if (!std::isfinite(static_cast<float>(areaSum)) ||
            !std::isfinite(static_cast<float>(volumeSum)))
            return false;

        size_t boundaryEdges = 0u;
        size_t nonManifoldEdges = 0u;
        size_t windingConflicts = 0u;
        std::vector<std::vector<uint32_t>> adjacency(vertexCount);
        for (const auto& entry : edges) {
            const uint64_t key = entry.first;
            const EdgeUse& use = entry.second;
            if (use.uses == 1u)
                ++boundaryEdges;
            else if (use.uses > 2u)
                ++nonManifoldEdges;
            else if (use.uses == 2u &&
                     (use.forward == 0u || use.reverse == 0u))
                ++windingConflicts;
            const uint32_t lo = static_cast<uint32_t>(key >> 32);
            const uint32_t hi = static_cast<uint32_t>(key & 0xFFFFFFFFu);
            adjacency[lo].push_back(hi);
            adjacency[hi].push_back(lo);
        }
        size_t looseVertices = 0u;
        for (uint32_t used : referenced)
            if (used == 0u) ++looseVertices;

        size_t components = 0u;
        std::vector<uint8_t> visited(vertexCount, 0u);
        std::queue<uint32_t> frontier;
        for (uint32_t start = 0; start < static_cast<uint32_t>(vertexCount);
             ++start) {
            if (visited[start] != 0u) continue;
            ++components;
            visited[start] = 1u;
            frontier.push(start);
            while (!frontier.empty()) {
                const uint32_t v = frontier.front();
                frontier.pop();
                for (uint32_t neighbor : adjacency[v]) {
                    if (visited[neighbor] != 0u) continue;
                    visited[neighbor] = 1u;
                    frontier.push(neighbor);
                }
            }
        }

        MeshStatistics stats;
        stats.vertexCount = vertexCount;
        stats.triangleCount = faceCount;
        stats.edgeCount = edges.size();
        stats.boundaryEdgeCount = boundaryEdges;
        stats.nonManifoldEdgeCount = nonManifoldEdges;
        stats.windingConflictEdgeCount = windingConflicts;
        stats.looseVertexCount = looseVertices;
        stats.connectedComponentCount = components;
        stats.degenerateTriangleCount = degenerate;
        stats.eulerCharacteristic =
            static_cast<int>(vertexCount) - static_cast<int>(stats.edgeCount) +
            static_cast<int>(faceCount);
        stats.surfaceArea = static_cast<float>(areaSum);
        stats.signedVolume = static_cast<float>(volumeSum);
        stats.boundsMin = boundsMin;
        stats.boundsMax = boundsMax;
        stats.boundsSize =
            Vec3(boundsMax.x - boundsMin.x, boundsMax.y - boundsMin.y,
                 boundsMax.z - boundsMin.z);
        stats.isClosedManifold =
            faceCount > 0u && boundaryEdges == 0u && nonManifoldEdges == 0u &&
            windingConflicts == 0u && looseVertices == 0u &&
            degenerate == 0u;
        outStats = stats;
        return true;
    }

} // namespace Engine

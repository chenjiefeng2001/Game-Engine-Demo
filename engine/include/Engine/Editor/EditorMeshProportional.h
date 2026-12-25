#pragma once

/**
 * @file EditorMeshProportional.h
 * @brief Mesh edit-mode proportional (soft selection) editing (9.446).
 *
 * Computes per-vertex falloff weights from the distance to the nearest
 * selected vertex, using the shared object-mode falloff curves. Selected
 * vertices always receive weight 1; vertices at/outside the radius receive
 * zero. All mutators are fail-closed and leave the mesh untouched on
 * invalid input.
 */

#include "Engine/Editor/EditorMeshEdit.h"
#include "Engine/Editor/SelectionAlignment.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <queue>
#include <utility>
#include <vector>

namespace Engine {

    /// Computes soft-selection weights for every vertex in @p mesh.
    /// @p selected must contain unique or duplicate valid vertex ids and be
    /// non-empty; @p radius must be finite and positive. When
    /// @p connectedOnly is false, distance is Euclidean to the nearest
    /// selected vertex; when true, distance is the shortest edge-path
    /// (geodesic) distance through mesh topology, so disconnected vertices
    /// and vertices whose topological path exceeds @p radius receive weight
    /// zero. Returns false on invalid input without touching @p outWeights.
    inline bool ComputeMeshProportionalWeights(
        const Mesh& mesh, const std::vector<uint32>& selected, float radius,
        ProportionalFalloff falloff, std::vector<float32>& outWeights,
        bool connectedOnly = false) {
        if (!ValidateMeshIndices(mesh) || selected.empty() ||
            !std::isfinite(radius) || radius <= 0.0f)
            return false;
        const std::vector<Vertex3D>& vertices = mesh.GetVertices();
        for (const Vertex3D& vertex : vertices) {
            if (!IsFiniteVec3(vertex.position)) return false;
        }
        std::vector<uint32> unique;
        for (uint32 v : selected) {
            if (v >= vertices.size()) return false;
            if (std::find(unique.begin(), unique.end(), v) == unique.end())
                unique.push_back(v);
        }
        if (unique.empty()) return false;
        std::vector<uint8> isSelected(vertices.size(), 0u);
        for (uint32 v : unique) isSelected[v] = 1u;
        std::vector<float32> weights(vertices.size(), 0.0f);
        if (connectedOnly) {
            std::vector<std::vector<std::pair<uint32, float32>>> adjacency(
                vertices.size());
            const auto addEdge = [&](uint32 a, uint32 b) {
                if (a == b) return;
                const Vec3 d(vertices[b].position.x - vertices[a].position.x,
                             vertices[b].position.y - vertices[a].position.y,
                             vertices[b].position.z - vertices[a].position.z);
                const float length = Vec3::Length(d);
                adjacency[a].push_back({b, length});
                adjacency[b].push_back({a, length});
            };
            const std::vector<uint32>& indices = mesh.GetIndices();
            for (size_t i = 0; i + 2 < indices.size(); i += 3) {
                addEdge(indices[i], indices[i + 1]);
                addEdge(indices[i + 1], indices[i + 2]);
                addEdge(indices[i + 2], indices[i]);
            }
            const float32 inf = std::numeric_limits<float32>::infinity();
            std::vector<float32> distance(vertices.size(), inf);
            using QueueNode = std::pair<float32, uint32>;
            std::priority_queue<QueueNode, std::vector<QueueNode>,
                                std::greater<QueueNode>>
                queue;
            for (uint32 s : unique) {
                distance[s] = 0.0f;
                queue.push({0.0f, s});
            }
            while (!queue.empty()) {
                const QueueNode node = queue.top();
                queue.pop();
                if (node.first != distance[node.second]) continue;
                if (node.first > radius) continue;
                for (const auto& edge : adjacency[node.second]) {
                    const float32 next = node.first + edge.second;
                    if (!std::isfinite(next) || next > radius) continue;
                    if (next < distance[edge.first]) {
                        distance[edge.first] = next;
                        queue.push({next, edge.first});
                    }
                }
            }
            for (size_t i = 0; i < vertices.size(); ++i) {
                if (isSelected[i] != 0u) {
                    weights[i] = 1.0f;
                    continue;
                }
                if (!std::isfinite(distance[i])) continue;
                const float32 weight = ComputeProportionalWeight(
                    distance[i], radius, falloff);
                if (!std::isfinite(weight)) return false;
                weights[i] = (std::max)(0.0f, (std::min)(1.0f, weight));
            }
        } else {
            for (size_t i = 0; i < vertices.size(); ++i) {
                if (isSelected[i] != 0u) {
                    weights[i] = 1.0f;
                    continue;
                }
                float bestDistance = 1e30f;
                for (uint32 s : unique) {
                    const float dx =
                        vertices[i].position.x - vertices[s].position.x;
                    const float dy =
                        vertices[i].position.y - vertices[s].position.y;
                    const float dz =
                        vertices[i].position.z - vertices[s].position.z;
                    const float distance =
                        std::sqrt(dx * dx + dy * dy + dz * dz);
                    if (distance < bestDistance) bestDistance = distance;
                }
                const float weight = ComputeProportionalWeight(
                    bestDistance, radius, falloff);
                if (!std::isfinite(weight)) return false;
                weights[i] = (std::max)(0.0f, (std::min)(1.0f, weight));
            }
        }
        outWeights = std::move(weights);
        return true;
    }

    /// Moves selected vertices by @p delta and nearby vertices by the
    /// falloff-weighted fraction of @p delta. Rejects zero/non-finite delta,
    /// empty selections and invalid meshes. All-or-nothing.
    inline bool ApplyMeshProportionalTranslation(
        Mesh& mesh, const std::vector<uint32>& selected, const Vec3& delta,
        float radius, ProportionalFalloff falloff,
        bool connectedOnly = false) {
        if (selected.empty() || !IsFiniteVec3(delta) ||
            (delta.x == 0.0f && delta.y == 0.0f && delta.z == 0.0f))
            return false;
        std::vector<float32> weights;
        if (!ComputeMeshProportionalWeights(mesh, selected, radius, falloff,
                                            weights, connectedOnly))
            return false;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        std::vector<Vertex3D> updated = oldVertices;
        for (size_t i = 0; i < updated.size(); ++i) {
            if (weights[i] <= 0.0f) continue;
            updated[i].position.x += delta.x * weights[i];
            updated[i].position.y += delta.y * weights[i];
            updated[i].position.z += delta.z * weights[i];
            if (!IsFiniteVec3(updated[i].position)) return false;
        }
        Mesh result = mesh;
        result.SetVertices(std::move(updated));
        mesh = std::move(result);
        return true;
    }

    /// Blends @p transform around each vertex by its proportional weight
    /// (selected vertices receive the full transform, neighbors a linear
    /// blend toward it) and recomputes normals from the updated geometry.
    /// All-or-nothing.
    inline bool ApplyMeshProportionalTransform(
        Mesh& mesh, const std::vector<uint32>& selected,
        const Mat4& transform, float radius, ProportionalFalloff falloff,
        bool connectedOnly = false) {
        for (float value : transform.data) {
            if (!std::isfinite(value)) return false;
        }
        std::vector<float32> weights;
        if (!ComputeMeshProportionalWeights(mesh, selected, radius, falloff,
                                            weights, connectedOnly))
            return false;
        const std::vector<Vertex3D>& oldVertices = mesh.GetVertices();
        std::vector<Vertex3D> updated = oldVertices;
        const float* m = transform.data;
        for (size_t i = 0; i < updated.size(); ++i) {
            const float weight = weights[i];
            if (weight <= 0.0f) continue;
            const Vec3& p = oldVertices[i].position;
            const float tx = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
            const float ty = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
            const float tz = m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14];
            updated[i].position.x = p.x + (tx - p.x) * weight;
            updated[i].position.y = p.y + (ty - p.y) * weight;
            updated[i].position.z = p.z + (tz - p.z) * weight;
            if (!IsFiniteVec3(updated[i].position)) return false;
        }
        Mesh result = mesh;
        result.SetVertices(std::move(updated));
        if (!RecalculateMeshNormals(result)) return false;
        mesh = std::move(result);
        return true;
    }

} // namespace Engine

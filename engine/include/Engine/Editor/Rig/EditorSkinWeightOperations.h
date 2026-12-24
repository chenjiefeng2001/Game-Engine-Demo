#pragma once

/**
 * @file EditorSkinWeightOperations.h
 * @brief Mirror, transfer and cleanup helpers for skin weights (9.430).
 */

#include "Engine/Editor/Rig/EditorSkinWeightDocument.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace Engine {
namespace Rig {

    inline bool MirrorSkinWeights(EditorSkinWeightDocument& doc,
                                  const std::vector<int32>& mirrorMap) {
        if (mirrorMap.size() != doc.vertexPositions.size()) return false;
        EditorSkinWeightDocument before = doc;
        for (size_t v = 0; v < doc.vertexPositions.size(); ++v) {
            const int32 source = mirrorMap[v];
            if (source < 0 || static_cast<size_t>(source) >= doc.vertexPositions.size())
                continue;
            doc.boneIndices[v] = before.boneIndices[source];
            doc.weights[v] = before.weights[source];
        }
        return doc.IsValid();
    }

    inline bool TransferSkinWeights(const EditorSkinWeightDocument& source,
                                    EditorSkinWeightDocument& target) {
        if (source.vertexPositions.size() != target.vertexPositions.size())
            return false;
        target.boneCount = source.boneCount;
        target.boneIndices = source.boneIndices;
        target.weights = source.weights;
        return target.IsValid();
    }

    inline bool CleanupSkinWeights(EditorSkinWeightDocument& doc,
                                   float32 minWeight, uint32 maxInfluences) {
        if (!std::isfinite(minWeight) || minWeight < 0.0f ||
            maxInfluences == 0 || maxInfluences > 4)
            return false;
        for (size_t v = 0; v < doc.vertexPositions.size(); ++v) {
            // collect influences
            std::vector<std::pair<float32, uint32>> influences;
            for (int s = 0; s < 4; ++s) {
                if (doc.weights[v][s] >= minWeight)
                    influences.push_back({doc.weights[v][s],
                                         doc.boneIndices[v][s]});
            }
            std::sort(influences.rbegin(), influences.rend());
            if (influences.size() > maxInfluences)
                influences.resize(maxInfluences);
            doc.boneIndices[v] = {0, 0, 0, 0};
            doc.weights[v] = {0, 0, 0, 0};
            for (size_t i = 0; i < influences.size(); ++i) {
                doc.boneIndices[v][i] = influences[i].second;
                doc.weights[v][i] = influences[i].first;
            }
            NormalizeSkinVertex(doc, v);
        }
        return doc.IsValid();
    }

    /// Smooths skin weights across mesh triangle adjacency: each vertex
    /// blends its current influences with the average of its unique edge
    /// neighbors by @p factor, keeps the strongest 4 bones (weight desc,
    /// bone id asc tie-break) and normalizes. Isolated vertices are kept.
    /// Rejects invalid document/triangles, iterations 0/65+, factor outside
    /// (0,1] or non-finite input; doc is untouched on failure.
    inline bool SmoothSkinWeights(EditorSkinWeightDocument& doc,
                                  const std::vector<uint32>& triangles,
                                  uint32 iterations, float32 factor) {
        if (!doc.IsValid() || doc.vertexPositions.empty() ||
            triangles.empty() || triangles.size() % 3u != 0u ||
            iterations == 0u || iterations > 64u ||
            !std::isfinite(factor) || factor <= 0.0f || factor > 1.0f)
            return false;
        const size_t vertexCount = doc.vertexPositions.size();
        std::vector<std::vector<uint32>> adjacency(vertexCount);
        for (size_t t = 0; t + 2 < triangles.size(); t += 3u) {
            const uint32 a = triangles[t];
            const uint32 b = triangles[t + 1u];
            const uint32 c = triangles[t + 2u];
            if (a >= vertexCount || b >= vertexCount || c >= vertexCount)
                return false;
            if (a != b) {
                adjacency[a].push_back(b);
                adjacency[b].push_back(a);
            }
            if (b != c) {
                adjacency[b].push_back(c);
                adjacency[c].push_back(b);
            }
            if (c != a) {
                adjacency[c].push_back(a);
                adjacency[a].push_back(c);
            }
        }
        bool hasEdge = false;
        for (std::vector<uint32>& neighbors : adjacency) {
            std::sort(neighbors.begin(), neighbors.end());
            neighbors.erase(std::unique(neighbors.begin(), neighbors.end()),
                            neighbors.end());
            if (!neighbors.empty()) hasEdge = true;
        }
        if (!hasEdge) return false;

        EditorSkinWeightDocument working = doc;
        for (uint32 iteration = 0; iteration < iterations; ++iteration) {
            const EditorSkinWeightDocument previous = working;
            for (size_t v = 0; v < vertexCount; ++v) {
                const std::vector<uint32>& neighbors = adjacency[v];
                if (neighbors.empty()) continue;
                std::map<uint32, float32> accumulated;
                for (uint32 n : neighbors) {
                    for (int s = 0; s < 4; ++s) {
                        const float32 weight = previous.weights[n][s];
                        if (weight <= 0.0f) continue;
                        accumulated[previous.boneIndices[n][s]] += weight;
                    }
                }
                const float32 invNeighbors =
                    1.0f / static_cast<float32>(neighbors.size());
                std::map<uint32, float32> blended;
                for (int s = 0; s < 4; ++s) {
                    const float32 weight = previous.weights[v][s];
                    if (weight <= 0.0f) continue;
                    blended[previous.boneIndices[v][s]] +=
                        weight * (1.0f - factor);
                }
                for (const auto& entry : accumulated) {
                    blended[entry.first] += entry.second * invNeighbors * factor;
                }
                std::vector<std::pair<float32, uint32>> influences;
                for (const auto& entry : blended) {
                    if (!std::isfinite(entry.second)) return false;
                    if (entry.second > 0.0f)
                        influences.push_back({entry.second, entry.first});
                }
                std::sort(influences.begin(), influences.end(),
                          [](const auto& left, const auto& right) {
                              if (left.first != right.first)
                                  return left.first > right.first;
                              return left.second < right.second;
                          });
                if (influences.size() > 4u) influences.resize(4u);
                working.boneIndices[v] = {0, 0, 0, 0};
                working.weights[v] = {0, 0, 0, 0};
                float32 sum = 0.0f;
                for (size_t i = 0; i < influences.size(); ++i) {
                    working.boneIndices[v][i] = influences[i].second;
                    working.weights[v][i] = influences[i].first;
                    sum += influences[i].first;
                }
                if (sum > 0.0f) {
                    for (size_t i = 0; i < influences.size(); ++i)
                        working.weights[v][i] /= sum;
                }
            }
            if (!working.IsValid()) return false;
        }
        doc = std::move(working);
        return true;
    }

} // namespace Rig
} // namespace Engine

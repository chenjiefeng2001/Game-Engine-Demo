#pragma once

/**
 * @file EditorSkinWeightDocument.h
 * @brief Skin weight document and auto-bind helpers (9.428).
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Engine {
namespace Rig {

    struct EditorSkinWeightDocument {
        uint32 boneCount = 0;
        std::vector<Vec3> vertexPositions;
        std::vector<std::array<uint32, 4>> boneIndices;
        std::vector<std::array<float32, 4>> weights;

        bool IsValid() const {
            if (boneIndices.size() != vertexPositions.size() ||
                weights.size() != vertexPositions.size())
                return false;
            for (size_t i = 0; i < vertexPositions.size(); ++i) {
                const Vec3& p = vertexPositions[i];
                if (!std::isfinite(p.x) || !std::isfinite(p.y) ||
                    !std::isfinite(p.z))
                    return false;
                float32 sum = 0.0f;
                for (int j = 0; j < 4; ++j) {
                    if (boneIndices[i][j] >= boneCount && boneCount != 0)
                        return false;
                    if (!std::isfinite(weights[i][j]) || weights[i][j] < 0.0f)
                        return false;
                    sum += weights[i][j];
                }
                if (sum > 0.0f && std::fabs(sum - 1.0f) > 1e-4f)
                    return false;
            }
            return true;
        }

        size_t VertexCount() const { return vertexPositions.size(); }
    };

    inline void NormalizeSkinVertex(EditorSkinWeightDocument& doc, size_t vertexIndex) {
        if (vertexIndex >= doc.weights.size()) return;
        float32 sum = 0.0f;
        for (int i = 0; i < 4; ++i) sum += doc.weights[vertexIndex][i];
        if (sum > 0.0f) {
            for (int i = 0; i < 4; ++i)
                doc.weights[vertexIndex][i] /= sum;
        }
    }

    /// Normalizes every weighted vertex (sum > 0) to sum to 1 in one
    /// all-or-nothing pass; unweighted vertices (sum == 0) keep their zero
    /// influences. Validates sizes, finite positions/weights, non-negative
    /// weights and bone bounds before mutating. Returns false without touching
    /// @p doc (or @p outNormalized) when invalid or when all weighted vertices
    /// are already normalized; otherwise reports the changed vertex count.
    inline bool NormalizeAllSkinWeights(EditorSkinWeightDocument& doc,
                                        size_t* outNormalized = nullptr) {
        if (doc.boneIndices.size() != doc.vertexPositions.size() ||
            doc.weights.size() != doc.vertexPositions.size())
            return false;
        for (size_t v = 0; v < doc.vertexPositions.size(); ++v) {
            const Vec3& p = doc.vertexPositions[v];
            if (!std::isfinite(p.x) || !std::isfinite(p.y) ||
                !std::isfinite(p.z))
                return false;
            for (int j = 0; j < 4; ++j) {
                if (doc.boneIndices[v][static_cast<size_t>(j)] >= doc.boneCount &&
                    doc.boneCount != 0)
                    return false;
                if (!std::isfinite(doc.weights[v][static_cast<size_t>(j)]) ||
                    doc.weights[v][static_cast<size_t>(j)] < 0.0f)
                    return false;
            }
        }
        std::vector<std::array<float32, 4>> normalized = doc.weights;
        size_t changed = 0;
        for (size_t v = 0; v < normalized.size(); ++v) {
            float32 sum = 0.0f;
            for (int j = 0; j < 4; ++j)
                sum += normalized[v][static_cast<size_t>(j)];
            if (!std::isfinite(sum)) return false;
            if (sum <= 0.0f) continue; // unweighted vertex keeps zeros
            if (std::fabs(sum - 1.0f) <= 1e-6f) continue;
            for (int j = 0; j < 4; ++j) {
                normalized[v][static_cast<size_t>(j)] /= sum;
                if (!std::isfinite(
                        normalized[v][static_cast<size_t>(j)]))
                    return false;
            }
            ++changed;
        }
        if (changed == 0) return false;
        EditorSkinWeightDocument result = doc;
        result.weights = std::move(normalized);
        if (!result.IsValid()) return false;
        doc = std::move(result);
        if (outNormalized) *outNormalized = changed;
        return true;
    }

    inline bool SetSkinInfluence(EditorSkinWeightDocument& doc, size_t vertexIndex,
                                 uint32 slot, uint32 boneId, float32 weight) {
        if (vertexIndex >= doc.vertexPositions.size() || slot >= 4 ||
            !std::isfinite(weight) || weight < 0.0f)
            return false;
        if (boneId >= doc.boneCount && doc.boneCount != 0) return false;
        doc.boneIndices[vertexIndex][slot] = boneId;
        doc.weights[vertexIndex][slot] = weight;
        NormalizeSkinVertex(doc, vertexIndex);
        return doc.IsValid();
    }

    inline bool AutoBindSkinWeights(EditorSkinWeightDocument& doc,
                                    const std::vector<Vec3>& bonePositions,
                                    uint32 maxInfluences = 4) {
        if (bonePositions.size() != doc.boneCount) return false;
        if (maxInfluences == 0 || maxInfluences > 4) return false;
        for (size_t v = 0; v < doc.vertexPositions.size(); ++v) {
            doc.boneIndices[v] = {0, 0, 0, 0};
            doc.weights[v] = {0, 0, 0, 0};
            // compute distances
            std::vector<std::pair<float32, uint32>> distances;
            for (uint32 b = 0; b < doc.boneCount; ++b) {
                const float32 d = Vec3::Length(doc.vertexPositions[v] -
                                                 bonePositions[b]);
                distances.push_back({d, b});
            }
            std::sort(distances.begin(), distances.end());
            uint32 count = (std::min)(maxInfluences, doc.boneCount);
            for (uint32 i = 0; i < count; ++i) {
                doc.boneIndices[v][i] = distances[i].second;
                // inverse distance weight
                const float32 w = 1.0f / (distances[i].first + 1e-4f);
                doc.weights[v][i] = w;
            }
            NormalizeSkinVertex(doc, v);
        }
        return doc.IsValid();
    }

} // namespace Rig
} // namespace Engine

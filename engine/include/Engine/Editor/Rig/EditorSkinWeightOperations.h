#pragma once

/**
 * @file EditorSkinWeightOperations.h
 * @brief Mirror, transfer and cleanup helpers for skin weights (9.430).
 */

#include "Engine/Editor/Rig/EditorSkinWeightDocument.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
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

} // namespace Rig
} // namespace Engine

#pragma once

/**
 * @file EditorSkinWeightDiagnostics.h
 * @brief Skin weight diagnostics and heatmap helpers (9.431).
 */

#include "Engine/Editor/Rig/EditorSkinWeightDocument.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace Engine {
namespace Rig {

    struct SkinWeightIssue {
        std::string code;
        std::string message;
        uint32 vertexIndex = 0;
        uint32 boneId = 0;
    };

    inline std::vector<SkinWeightIssue> DiagnoseSkinWeights(
        const EditorSkinWeightDocument& doc) {
        std::vector<SkinWeightIssue> issues;
        if (!doc.IsValid()) {
            SkinWeightIssue issue;
            issue.code = "invalid_document";
            issue.message = "Skin weight document is invalid.";
            issues.push_back(issue);
        }
        for (size_t v = 0; v < doc.vertexPositions.size(); ++v) {
            float32 sum = 0.0f;
            uint32 influenceCount = 0;
            for (int s = 0; s < 4; ++s) {
                if (doc.weights[v][s] > 0.0f) ++influenceCount;
                sum += doc.weights[v][s];
            }
            if (sum <= 0.0f) {
                SkinWeightIssue issue;
                issue.code = "unweighted_vertex";
                issue.message = "Vertex has no skin weights.";
                issue.vertexIndex = static_cast<uint32>(v);
                issues.push_back(issue);
            } else if (std::fabs(sum - 1.0f) > 1e-3f) {
                SkinWeightIssue issue;
                issue.code = "weight_sum";
                issue.message = "Vertex weights do not sum to one.";
                issue.vertexIndex = static_cast<uint32>(v);
                issues.push_back(issue);
            }
            if (influenceCount > 4) {
                SkinWeightIssue issue;
                issue.code = "too_many_influences";
                issue.message = "Vertex exceeds four influences.";
                issue.vertexIndex = static_cast<uint32>(v);
                issues.push_back(issue);
            }
            for (int s = 0; s < 4; ++s) {
                if (doc.weights[v][s] > 0.0f &&
                    doc.boneIndices[v][s] >= doc.boneCount &&
                    doc.boneCount != 0) {
                    SkinWeightIssue issue;
                    issue.code = "invalid_bone";
                    issue.message = "Vertex references an unknown bone.";
                    issue.vertexIndex = static_cast<uint32>(v);
                    issue.boneId = doc.boneIndices[v][s];
                    issues.push_back(issue);
                }
            }
        }
        return issues;
    }

    inline std::vector<float32> ComputeSkinWeightHeatmap(
        const EditorSkinWeightDocument& doc, uint32 boneId) {
        std::vector<float32> values(doc.vertexPositions.size(), 0.0f);
        float32 maxWeight = 0.0f;
        for (size_t v = 0; v < doc.vertexPositions.size(); ++v) {
            float32 w = 0.0f;
            for (int s = 0; s < 4; ++s) {
                if (doc.boneIndices[v][s] == boneId) w += doc.weights[v][s];
            }
            values[v] = w;
            maxWeight = (std::max)(maxWeight, w);
        }
        if (maxWeight > 0.0f) {
            for (float32& value : values) value /= maxWeight;
        }
        return values;
    }

} // namespace Rig
} // namespace Engine

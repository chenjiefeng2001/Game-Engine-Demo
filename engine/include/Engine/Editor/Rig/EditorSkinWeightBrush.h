#pragma once

/**
 * @file EditorSkinWeightBrush.h
 * @brief Skin weight painting brush helpers (9.429).
 */

#include "Engine/Editor/Rig/EditorSkinWeightDocument.h"
#include "Engine/Editor/EditorSurfaceBrush.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Engine {
namespace Rig {

    struct SkinWeightBrushParams {
        uint32 boneId = 0;
        float32 radius = 1.0f;
        float32 strength = 1.0f;
        float32 falloff = 1.0f; // 1 linear, 2 smooth
        int32 mirrorAxis = -1; // -1 none, 0 X, 1 Y, 2 Z
        bool normalize = true;
    };

    inline float32 SkinBrushFalloff(float32 distance, float32 radius,
                                    float32 exponent) {
        if (radius <= 0.0f || distance >= radius) return 0.0f;
        const float32 t = 1.0f - distance / radius;
        if (exponent <= 1.0f) return t;
        return std::pow(t, exponent);
    }

    inline void PaintSkinWeightBrush(EditorSkinWeightDocument& doc,
                                     const Vec3& center,
                                     const SkinWeightBrushParams& params) {
        if (doc.boneCount == 0 || params.boneId >= doc.boneCount) return;
        if (params.radius <= 0.0f || !std::isfinite(params.radius) ||
            !std::isfinite(params.strength))
            return;
        Vec3 centers[2] = {center, center};
        int centerCount = 1;
        if (params.mirrorAxis >= 0 && params.mirrorAxis < 3) {
            centers[1] = center;
            if (params.mirrorAxis == 0) centers[1].x = -center.x;
            if (params.mirrorAxis == 1) centers[1].y = -center.y;
            if (params.mirrorAxis == 2) centers[1].z = -center.z;
            centerCount = 2;
        }
        for (int c = 0; c < centerCount; ++c) {
            for (size_t v = 0; v < doc.vertexPositions.size(); ++v) {
                const float32 dist = Vec3::Length(doc.vertexPositions[v] -
                                                  centers[c]);
                const float32 falloff = SkinBrushFalloff(
                    dist, params.radius, params.falloff);
                if (falloff <= 0.0f) continue;
                const float32 delta = params.strength * falloff;
                // find slot for bone or smallest weight
                int slot = -1;
                float32 smallest = 1e9f;
                int smallestSlot = 0;
                for (int s = 0; s < 4; ++s) {
                    if (doc.boneIndices[v][s] == params.boneId) {
                        slot = s;
                        break;
                    }
                    if (doc.weights[v][s] < smallest) {
                        smallest = doc.weights[v][s];
                        smallestSlot = s;
                    }
                }
                if (slot < 0) slot = smallestSlot;
                doc.weights[v][slot] += delta;
                doc.boneIndices[v][slot] = params.boneId;
                if (params.normalize) NormalizeSkinVertex(doc, v);
            }
        }
    }

} // namespace Rig
} // namespace Engine

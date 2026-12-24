#pragma once

/**
 * @file EditorSculptBrush.h
 * @brief Sculpt brush helpers (9.435).
 */

#include "Engine/Editor/Sculpt/EditorSculptMesh.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace Engine {
namespace Sculpt {

    enum class SculptBrushType {
        Draw,
        Inflate,
        Smooth,
        Pinch,
        Flatten,
        Grab
    };

    struct SculptBrushParams {
        SculptBrushType type = SculptBrushType::Draw;
        Vec3 center{0, 0, 0};
        Vec3 grabDelta{0, 0, 0};
        float32 radius = 1.0f;
        float32 strength = 0.5f;
        float32 falloff = 2.0f;
        Vec3 flattenNormal{0, 1, 0};
    };

    inline float32 SculptBrushFalloff(float32 distance, float32 radius,
                                      float32 exponent) {
        if (radius <= 0.0f || distance >= radius) return 0.0f;
        const float32 t = 1.0f - distance / radius;
        return std::pow((std::max)(0.0f, t), (std::max)(0.1f, exponent));
    }

    inline void ApplySculptBrush(EditorSculptMesh& mesh,
                                 const SculptBrushParams& params) {
        if (params.radius <= 0.0f) return;
        // flatten normal default to average normal in radius
        Vec3 flatNormal = params.flattenNormal;
        if (params.type == SculptBrushType::Flatten) {
            Vec3 sum{0, 0, 0};
            int count = 0;
            for (const SculptVertex& v : mesh.vertices) {
                if (Vec3::Length(v.position - params.center) < params.radius) {
                    sum += v.normal;
                    ++count;
                }
            }
            if (count > 0 && Vec3::Length(sum) > 1e-8f)
                flatNormal = Vec3::Normalize(sum);
        }
        for (SculptVertex& v : mesh.vertices) {
            if (v.locked) continue;
            const float32 dist = Vec3::Length(v.position - params.center);
            const float32 f = SculptBrushFalloff(dist, params.radius, params.falloff);
            if (f <= 0.0f) continue;
            const float32 amount = params.strength * f;
            switch (params.type) {
                case SculptBrushType::Draw:
                    v.position += v.normal * amount;
                    break;
                case SculptBrushType::Inflate:
                    v.position += v.normal * amount * 0.5f;
                    break;
                case SculptBrushType::Smooth: {
                    // simple laplacian-ish: move toward average neighbor position
                    // without adjacency, nudge toward center of radius
                    const Vec3 toCenter = params.center - v.position;
                    v.position += toCenter * (amount * 0.1f);
                    break;
                }
                case SculptBrushType::Pinch:
                    v.position += (params.center - v.position) * amount * 0.1f;
                    break;
                case SculptBrushType::Flatten: {
                    const float32 signedDist = Vec3::Dot(v.position - params.center,
                                                         flatNormal);
                    v.position -= flatNormal * (signedDist * amount);
                    break;
                }
                case SculptBrushType::Grab:
                    v.position += params.grabDelta * amount;
                    break;
            }
            if (v.mask > 0.0f) {
                // mask reduces effect
                v.position = v.position; // placeholder no-op
            }
        }
    }

} // namespace Sculpt
} // namespace Engine

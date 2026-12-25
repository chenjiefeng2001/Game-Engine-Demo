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
        Grab,
        Clay,
        Scrape,
        Mask,
        Crease
    };

    struct SculptBrushParams {
        SculptBrushType type = SculptBrushType::Draw;
        Vec3 center{0, 0, 0};
        Vec3 grabDelta{0, 0, 0};
        float32 radius = 1.0f;
        float32 strength = 0.5f;
        float32 falloff = 2.0f;
        Vec3 flattenNormal{0, 1, 0};
        /// Symmetry bits: 1=X, 2=Y, 4=Z reflection of the brush center.
        uint32 mirrorMask = 0u;
    };

    inline float32 SculptBrushFalloff(float32 distance, float32 radius,
                                      float32 exponent) {
        if (radius <= 0.0f || distance >= radius) return 0.0f;
        const float32 t = 1.0f - distance / radius;
        return std::pow((std::max)(0.0f, t), (std::max)(0.1f, exponent));
    }

    /// Collects the distinct brush centers for @p params: the brush center
    /// plus every mirrored copy enabled in @p params.mirrorMask (bits 1=X,
    /// 2=Y, 4=Z), with duplicates (within 1e-8, e.g. centers on a mirror
    /// plane) removed in the same order as ApplySculptBrush. Writes at most
    /// 8 entries into @p outCenters and returns the count; returns 0 for a
    /// non-finite center or a null output buffer.
    inline int CollectSculptBrushCenters(const SculptBrushParams& params,
                                         Vec3 outCenters[8]) {
        if (outCenters == nullptr) return 0;
        if (!std::isfinite(params.center.x) ||
            !std::isfinite(params.center.y) ||
            !std::isfinite(params.center.z))
            return 0;
        int centerCount = 0;
        for (uint32 mask = 0u; mask < 8u; ++mask) {
            if ((mask & ~params.mirrorMask) != 0u) continue;
            Vec3 center = params.center;
            if ((mask & 1u) != 0u) center.x = -center.x;
            if ((mask & 2u) != 0u) center.y = -center.y;
            if ((mask & 4u) != 0u) center.z = -center.z;
            bool duplicate = false;
            for (int i = 0; i < centerCount; ++i) {
                if (Vec3::Length(outCenters[i] - center) <= 1e-8f) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) outCenters[centerCount++] = center;
        }
        return centerCount;
    }

    inline void ApplySculptBrush(EditorSculptMesh& mesh,
                                 const SculptBrushParams& params) {
        if (!std::isfinite(params.radius) || params.radius <= 0.0f ||
            !std::isfinite(params.strength) ||
            !std::isfinite(params.falloff))
            return;
        Vec3 centers[8];
        const int centerCount = CollectSculptBrushCenters(params, centers);
        for (int c = 0; c < centerCount; ++c) {
            const Vec3& center = centers[c];
            Vec3 flatNormal = params.flattenNormal;
            if (params.type == SculptBrushType::Flatten ||
                params.type == SculptBrushType::Clay ||
                params.type == SculptBrushType::Scrape ||
                params.type == SculptBrushType::Crease) {
                Vec3 sum{0, 0, 0};
                int count = 0;
                for (const SculptVertex& v : mesh.vertices) {
                    if (Vec3::Length(v.position - center) < params.radius) {
                        sum += v.normal;
                        ++count;
                    }
                }
                if (count > 0 && Vec3::Length(sum) > 1e-8f)
                    flatNormal = Vec3::Normalize(sum);
            }
            for (SculptVertex& v : mesh.vertices) {
                if (v.locked) continue;
                const float32 dist = Vec3::Length(v.position - center);
                const float32 f =
                    SculptBrushFalloff(dist, params.radius, params.falloff);
                if (f <= 0.0f) continue;
                if (params.type == SculptBrushType::Mask) {
                    const float32 maskAmount = params.strength * f;
                    if (maskAmount == 0.0f) continue;
                    // Negative strength erases the mask (clamped to 0..1).
                    v.mask = (std::max)(
                        0.0f,
                        (std::min)(1.0f, v.mask + maskAmount));
                    continue;
                }
                const float32 maskFactor =
                    1.0f - (std::max)(0.0f, (std::min)(1.0f, v.mask));
                // Negative strength inverts the brush (pull instead of
                // push, expand instead of pinch, dig instead of raise).
                const float32 amount = params.strength * f * maskFactor;
                if (amount == 0.0f) continue;
                switch (params.type) {
                    case SculptBrushType::Draw:
                        v.position += v.normal * amount;
                        break;
                    case SculptBrushType::Inflate:
                        v.position += v.normal * amount * 0.5f;
                        break;
                    case SculptBrushType::Smooth: {
                        const Vec3 toCenter = center - v.position;
                        v.position += toCenter * (amount * 0.1f);
                        break;
                    }
                    case SculptBrushType::Pinch:
                        v.position += (center - v.position) * amount * 0.1f;
                        break;
                    case SculptBrushType::Flatten: {
                        const float32 signedDist =
                            Vec3::Dot(v.position - center, flatNormal);
                        v.position -= flatNormal * (signedDist * amount);
                        break;
                    }
                    case SculptBrushType::Grab:
                        v.position += params.grabDelta * amount;
                        break;
                    case SculptBrushType::Clay: {
                        const float32 signedDist =
                            Vec3::Dot(v.position - center, flatNormal);
                        v.position -= flatNormal * (signedDist * amount);
                        v.position += flatNormal * (amount * 0.15f);
                        break;
                    }
                    case SculptBrushType::Scrape: {
                        const float32 signedDist =
                            Vec3::Dot(v.position - center, flatNormal);
                        if (signedDist > 0.0f)
                            v.position -=
                                flatNormal * (signedDist * amount);
                        break;
                    }
                    case SculptBrushType::Crease: {
                        Vec3 radial = v.position - center;
                        radial = radial -
                                 flatNormal * Vec3::Dot(radial, flatNormal);
                        v.position -= radial * (amount * 0.25f);
                        v.position -= flatNormal * (amount * 0.1f);
                        break;
                    }
                    case SculptBrushType::Mask:
                        break;
                }
            }
        }
    }

} // namespace Sculpt
} // namespace Engine

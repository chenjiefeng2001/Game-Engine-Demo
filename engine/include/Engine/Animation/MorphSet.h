#pragma once

/**
 * @file MorphSet.h
 * @brief Static morph-target data for a skinned mesh (dynamic morphs).
 *
 * Position and normal deltas, target-major layout:
 * deltas[t * vertexCount + v]. The renderer uploads one delta buffer
 * per target (shader attributes loc6..loc9 positions, loc10..loc13
 * normals) and blends in the vertex shader before skinning:
 *   bindPos' = bindPos + sum_t weights[t] * deltas[t]
 * At most 4 targets are consumed by the shaders; extra targets in an
 * asset are stored but ignored by the loader (it caps at 4).
 */

#include "Engine/Core/RHI/MathTypes.h"
#include <cstdint>
#include <vector>

namespace Engine {

struct MorphSet {
    static constexpr uint32_t kMaxTargets = 4;

    uint32_t targetCount = 0; // <= kMaxTargets as consumed
    uint32_t vertexCount = 0;
    std::vector<Vec3> deltas; // target-major, size targetCount*vertexCount
    // Optional normal deltas, same layout; empty = no normal morphing.
    std::vector<Vec3> normalDeltas;
    // Optional tangent deltas, same layout; empty = no tangent morphing.
    // Consumed via an SSBO by the renderer (attribute locations are
    // exhausted), uploaded by the morph VAO builders.
    std::vector<Vec3> tangentDeltas;
    float defaultWeights[kMaxTargets] = {0.0f, 0.0f, 0.0f, 0.0f};

    bool IsValid() const {
        return targetCount > 0 && targetCount <= kMaxTargets &&
               vertexCount > 0 &&
               deltas.size() ==
                   static_cast<size_t>(targetCount) * vertexCount &&
               (normalDeltas.empty() ||
                normalDeltas.size() ==
                    static_cast<size_t>(targetCount) * vertexCount) &&
               (tangentDeltas.empty() ||
                tangentDeltas.size() ==
                    static_cast<size_t>(targetCount) * vertexCount);
    }
    const Vec3* TargetDeltas(uint32_t target) const {
        return deltas.data() + static_cast<size_t>(target) * vertexCount;
    }
    bool HasNormalDeltas() const { return !normalDeltas.empty(); }
    const Vec3* TargetNormalDeltas(uint32_t target) const {
        return normalDeltas.data() +
               static_cast<size_t>(target) * vertexCount;
    }
    bool HasTangentDeltas() const { return !tangentDeltas.empty(); }
    const Vec3* TargetTangentDeltas(uint32_t target) const {
        return tangentDeltas.data() +
               static_cast<size_t>(target) * vertexCount;
    }
};

} // namespace Engine

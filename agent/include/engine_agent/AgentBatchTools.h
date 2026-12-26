#pragma once

/**
 * @file AgentBatchTools.h
 * @brief Vectorized batch primitive types and pure layout helpers (9.451).
 */

#include "Engine/Core/RHI/MathTypes.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace engine_agent {

using Engine::Vec3;

struct AgentBatchTransform {
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec3 rotation{0.0f, 0.0f, 0.0f};
    Vec3 scale{1.0f, 1.0f, 1.0f};
};

inline bool IsFiniteVec3(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline bool IsValidAgentBatchTransform(const AgentBatchTransform& t) {
    return IsFiniteVec3(t.position) && IsFiniteVec3(t.rotation) &&
           IsFiniteVec3(t.scale);
}

inline Vec3 ComputeAgentScatterPosition(uint32_t index, const Vec3& origin,
                                        const Vec3& spacing,
                                        int32_t columns) {
    if (columns <= 0) return origin;
    const uint32_t cols = static_cast<uint32_t>(columns);
    const uint32_t row = index / cols;
    const uint32_t col = index % cols;
    return Vec3(origin.x + static_cast<float>(col) * spacing.x,
                origin.y + static_cast<float>(row) * spacing.y,
                origin.z + static_cast<float>(row) * spacing.z);
}

struct AgentBatchCreateItem {
    std::string name;
    AgentBatchTransform transform;
};

struct AgentBatchTransformUpdate {
    uint64_t handle = 0;
    AgentBatchTransform transform;
};

struct AgentBatchPropertyUpdate {
    uint64_t handle = 0;
    std::string key;
    std::string value;
};

inline constexpr size_t kAgentBatchPropertyKeyMaxLength = 63;
inline constexpr size_t kAgentBatchPropertyValueMaxLength = 127;

}  // namespace engine_agent

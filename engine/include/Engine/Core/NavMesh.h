#pragma once

#include "Engine/Core/RHI/MathTypes.h"

#include <cstdint>
#include <vector>

namespace Engine {

class Scene;

/// XZ heightfield navigation grid with up to kMaxLevelsPerCell standable
/// heights per cell (ascending). `walkable`/`groundY` mirror the lowest
/// level for overlays; `cellLevels` + `levelOffsets` carry every level.
/// Path finding runs BFS over (cell, level) states; neighboring levels
/// connect when their height difference fits the step allowance
/// (agentHeight * 0.6). Query point heights pick the start/goal level.
struct NavMeshGrid {
    static constexpr int kMaxLevelsPerCell = 8;

    bool built = false;
    float cellSize = 0.5f;
    float agentHeight = 1.8f;
    float originX = 0.0f;
    float originZ = 0.0f;
    int32_t cellsX = 0;
    int32_t cellsZ = 0;
    uint32_t walkableCells = 0; // cells with at least one level
    std::vector<uint8_t> walkable;
    std::vector<float> groundY; // lowest level per cell (0 when none)
    std::vector<std::vector<float>> cellLevels;
    std::vector<int32_t> levelOffsets; // cells+1 prefix sums into node ids
    std::vector<Vec3> lastPath;

    bool Bake(const Scene& scene, float cellSize, float agentRadius,
              float agentHeight);
    bool FindPath(const Vec3& from, const Vec3& to,
                  std::vector<Vec3>& outPath);
};

} // namespace Engine

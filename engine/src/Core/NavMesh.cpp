#include "Engine/Core/NavMesh.h"

#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/Log.h"
#include "Engine/Core/Scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace Engine {

bool NavMeshGrid::Bake(const Scene& scene, float cellSize,
                       float agentRadius, float agentHeight) {
  if (!std::isfinite(cellSize) || !std::isfinite(agentRadius) ||
      !std::isfinite(agentHeight) || cellSize <= 0.0f || agentRadius < 0.0f ||
      agentHeight <= 0.0f) {
    return false;
  }
  struct Box {
    float minX = 0, maxX = 0, minZ = 0, maxZ = 0, minY = 0, maxY = 0;
  };
  std::vector<Box> boxes;
  float unionMinX = 0, unionMaxX = 0, unionMinZ = 0, unionMaxZ = 0;
  bool haveBounds = false;
  for (GameObject* obj : scene.GetAllEntities()) {
    if (!obj || !obj->IsActiveInHierarchy()) continue;
    auto* mc = obj->GetComponent<MeshComponent>();
    if (!mc || !mc->m_Visible || !mc->HasMesh()) continue;
    const auto& vertices = mc->GetMesh()->GetVertices();
    if (vertices.empty()) continue;
    Vec3 localMin = vertices[0].position;
    Vec3 localMax = vertices[0].position;
    for (const auto& vertex : vertices) {
      localMin.x = std::min(localMin.x, vertex.position.x);
      localMin.y = std::min(localMin.y, vertex.position.y);
      localMin.z = std::min(localMin.z, vertex.position.z);
      localMax.x = std::max(localMax.x, vertex.position.x);
      localMax.y = std::max(localMax.y, vertex.position.y);
      localMax.z = std::max(localMax.z, vertex.position.z);
    }
    const auto& world = obj->GetTransform().GetWorldMatrix();
    Box box;
    box.minX = box.minZ = box.minY = std::numeric_limits<float>::max();
    box.maxX = box.maxZ = box.maxY = std::numeric_limits<float>::lowest();
    for (int corner = 0; corner < 8; ++corner) {
      const float lx = (corner & 1) ? localMax.x : localMin.x;
      const float ly = (corner & 2) ? localMax.y : localMin.y;
      const float lz = (corner & 4) ? localMax.z : localMin.z;
      const float wx = world.data[0] * lx + world.data[4] * ly +
                       world.data[8] * lz + world.data[12];
      const float wy = world.data[1] * lx + world.data[5] * ly +
                       world.data[9] * lz + world.data[13];
      const float wz = world.data[2] * lx + world.data[6] * ly +
                       world.data[10] * lz + world.data[14];
      box.minX = std::min(box.minX, wx);
      box.maxX = std::max(box.maxX, wx);
      box.minZ = std::min(box.minZ, wz);
      box.maxZ = std::max(box.maxZ, wz);
      box.minY = std::min(box.minY, wy);
      box.maxY = std::max(box.maxY, wy);
    }
    if (!haveBounds) {
      unionMinX = box.minX;
      unionMaxX = box.maxX;
      unionMinZ = box.minZ;
      unionMaxZ = box.maxZ;
      haveBounds = true;
    } else {
      unionMinX = std::min(unionMinX, box.minX);
      unionMaxX = std::max(unionMaxX, box.maxX);
      unionMinZ = std::min(unionMinZ, box.minZ);
      unionMaxZ = std::max(unionMaxZ, box.maxZ);
    }
    boxes.push_back(box);
  }

  NavMeshGrid nav;
  if (!haveBounds) {
    *this = nav;
    return false;
  }

  const float kCell = cellSize;
  const float kAgentRadius = agentRadius;
  const float kAgentHeight = agentHeight;
  constexpr int64_t kMaxCells = 1000000;
  const float margin = kAgentRadius + kCell;
  nav.cellSize = kCell;
  nav.agentHeight = kAgentHeight;
  nav.originX = unionMinX - margin;
  nav.originZ = unionMinZ - margin;
  nav.cellsX = std::max(1, static_cast<int32_t>(std::ceil(
                                (unionMaxX + margin - nav.originX) / kCell)));
  nav.cellsZ = std::max(1, static_cast<int32_t>(std::ceil(
                                (unionMaxZ + margin - nav.originZ) / kCell)));
  if (static_cast<int64_t>(nav.cellsX) * nav.cellsZ > kMaxCells) {
    *this = nav;
    return false;
  }

  const size_t totalCells =
      static_cast<size_t>(nav.cellsX) * static_cast<size_t>(nav.cellsZ);
  nav.walkable.assign(totalCells, 1);
  nav.groundY.assign(totalCells, 0.0f);
  nav.cellLevels.assign(totalCells, {});
  uint32_t walkableCount = 0;
  uint32_t levelCount = 0;
  for (int32_t cz = 0; cz < nav.cellsZ; ++cz) {
    for (int32_t cx = 0; cx < nav.cellsX; ++cx) {
      const float px = nav.originX + (cx + 0.5f) * kCell;
      const float pz = nav.originZ + (cz + 0.5f) * kCell;
      // Multi-layer heightfield: every box top (or 0) at this center that
      // leaves agent-height headroom under every radius-expanded box is a
      // standable level. A box whose top IS the candidate level is floor,
      // not a blocker; any box continuing above the candidate blocks it.
      float tops[64];
      int topCount = 0;
      tops[topCount++] = 0.0f;
      for (const auto& box : boxes) {
        if (px <= box.minX || px >= box.maxX || pz <= box.minZ ||
            pz >= box.maxZ)
          continue;
        bool seen = false;
        for (int t = 0; t < topCount; ++t)
          if (tops[t] == box.maxY) seen = true;
        if (!seen && topCount < 64) tops[topCount++] = box.maxY;
      }
      std::sort(tops, tops + topCount);
      std::vector<float> levels;
      for (int t = 0; t < topCount; ++t) {
        const float candidate = tops[t];
        bool headroomBlocked = false;
        for (const auto& box : boxes) {
          if (px <= box.minX - kAgentRadius || px >= box.maxX + kAgentRadius ||
              pz <= box.minZ - kAgentRadius || pz >= box.maxZ + kAgentRadius)
            continue;
          if (box.minY < candidate + kAgentHeight && box.maxY > candidate &&
              box.maxY != candidate) {
            headroomBlocked = true;
            break;
          }
        }
        if (!headroomBlocked) {
          levels.push_back(candidate);
          if (static_cast<int>(levels.size()) >= kMaxLevelsPerCell) break;
        }
      }
      const size_t index = static_cast<size_t>(cz) * nav.cellsX + cx;
      nav.walkable[index] = levels.empty() ? 0 : 1;
      nav.groundY[index] = levels.empty() ? 0.0f : levels.front();
      nav.cellLevels[index] = levels;
      levelCount += static_cast<uint32_t>(levels.size());
      if (!levels.empty()) ++walkableCount;
    }
  }
  nav.levelOffsets.assign(totalCells + 1, 0);
  for (size_t i = 0; i < totalCells; ++i) {
    nav.levelOffsets[i + 1] =
        nav.levelOffsets[i] +
        static_cast<int32_t>(nav.cellLevels[i].size());
  }
  nav.walkableCells = walkableCount;
  nav.built = true;
  Log::Info("[NavMesh] baked {}x{} cells ({} walkable, {} levels)", nav.cellsX,
            nav.cellsZ, walkableCount, levelCount);
  *this = std::move(nav);
  return true;
}

bool NavMeshGrid::FindPath(const Vec3& from, const Vec3& to,
                           std::vector<Vec3>& outPath) {
  outPath.clear();
  lastPath.clear();
  if (!built || cellsX <= 0 || cellsZ <= 0) return false;

  auto cellIndex = [this](int32_t cx, int32_t cz) {
    return static_cast<size_t>(cz) * static_cast<size_t>(cellsX) +
           static_cast<size_t>(cx);
  };
  auto levelsOf = [this](size_t cell) -> const std::vector<float>& {
    static const std::vector<float> kEmpty;
    return cell < cellLevels.size() ? cellLevels[cell] : kEmpty;
  };
  auto isWalkable = [this, &cellIndex](int32_t cx, int32_t cz) {
    return cx >= 0 && cz >= 0 && cx < cellsX && cz < cellsZ &&
           walkable[cellIndex(cx, cz)] != 0;
  };
  auto snapToWalkable = [&](const Vec3& point, int32_t& outX,
                            int32_t& outZ) {
    const int32_t cx = static_cast<int32_t>(
        std::floor((point.x - originX) / cellSize));
    const int32_t cz = static_cast<int32_t>(
        std::floor((point.z - originZ) / cellSize));
    for (int32_t radius = 0; radius <= 4; ++radius) {
      for (int32_t dz = -radius; dz <= radius; ++dz) {
        for (int32_t dx = -radius; dx <= radius; ++dx) {
          if (std::max(std::abs(dx), std::abs(dz)) != radius) continue;
          if (isWalkable(cx + dx, cz + dz)) {
            outX = cx + dx;
            outZ = cz + dz;
            return true;
          }
        }
      }
    }
    return false;
  };
  auto nearestLevel = [&levelsOf](size_t cell, float y) {
    const auto& levels = levelsOf(cell);
    size_t best = 0;
    float bestDist = std::abs(levels[0] - y);
    for (size_t i = 1; i < levels.size(); ++i) {
      const float dist = std::abs(levels[i] - y);
      if (dist < bestDist) {
        bestDist = dist;
        best = i;
      }
    }
    return static_cast<int32_t>(best);
  };

  int32_t startX = 0, startZ = 0, goalX = 0, goalZ = 0;
  if (!snapToWalkable(from, startX, startZ) ||
      !snapToWalkable(to, goalX, goalZ))
    return false;

  const size_t startCell = cellIndex(startX, startZ);
  const size_t goalCell = cellIndex(goalX, goalZ);
  const int32_t startNode = levelOffsets[startCell] +
                            nearestLevel(startCell, from.y);
  const int32_t goalNode = levelOffsets[goalCell] +
                           nearestLevel(goalCell, to.y);
  const int32_t totalNodes = levelOffsets.back();

  auto decodeNode = [this](int32_t node, int32_t& outCell, int32_t& outLevel) {
    const auto it = std::upper_bound(levelOffsets.begin(), levelOffsets.end(),
                                     node);
    outCell = static_cast<int32_t>(it - levelOffsets.begin()) - 1;
    outLevel = node - levelOffsets[static_cast<size_t>(outCell)];
  };

  std::vector<int32_t> parent(static_cast<size_t>(totalNodes), -2);
  std::vector<int32_t> frontier;
  frontier.push_back(startNode);
  parent[static_cast<size_t>(startNode)] = -1;
  const float maxStep = agentHeight * 0.6f;
  size_t head = 0;
  while (head < frontier.size()) {
    const int32_t current = frontier[head++];
    if (current == goalNode) break;
    int32_t cell = 0, level = 0;
    decodeNode(current, cell, level);
    const int32_t cx = cell % cellsX;
    const int32_t cz = cell / cellsX;
    const float currentY = cellLevels[static_cast<size_t>(cell)][level];
    static const int32_t kDx[4] = {1, -1, 0, 0};
    static const int32_t kDz[4] = {0, 0, 1, -1};
    for (int dir = 0; dir < 4; ++dir) {
      const int32_t nx = cx + kDx[dir];
      const int32_t nz = cz + kDz[dir];
      if (!isWalkable(nx, nz)) continue;
      const size_t nCell = cellIndex(nx, nz);
      const auto& nLevels = cellLevels[nCell];
      for (size_t nl = 0; nl < nLevels.size(); ++nl) {
        if (std::abs(nLevels[nl] - currentY) > maxStep) continue;
        const int32_t ni =
            levelOffsets[nCell] + static_cast<int32_t>(nl);
        if (parent[static_cast<size_t>(ni)] != -2) continue;
        parent[static_cast<size_t>(ni)] = current;
        frontier.push_back(ni);
      }
    }
  }
  if (parent[static_cast<size_t>(goalNode)] == -2 && goalNode != startNode)
    return false;

  std::vector<int32_t> nodes;
  for (int32_t cur = goalNode; cur != -1; cur = parent[static_cast<size_t>(cur)])
    nodes.push_back(cur);
  std::reverse(nodes.begin(), nodes.end());

  struct NodePoint {
    int32_t cell = 0;
    float y = 0.0f;
    Vec3 center;
  };
  std::vector<NodePoint> points;
  points.reserve(nodes.size());
  for (int32_t node : nodes) {
    int32_t cell = 0, level = 0;
    decodeNode(node, cell, level);
    const int32_t cx = cell % cellsX;
    const int32_t cz = cell / cellsX;
    const float y = cellLevels[static_cast<size_t>(cell)][level];
    points.push_back({cell, y,
                      {originX + (cx + 0.5f) * cellSize, y,
                       originZ + (cz + 0.5f) * cellSize}});
  }

  outPath.push_back(points.front().center);
  for (size_t i = 1; i + 1 < points.size(); ++i) {
    const int32_t prevCell = points[i - 1].cell;
    const int32_t cell = points[i].cell;
    const int32_t nextCell = points[i + 1].cell;
    const int32_t prevDirX = (cell % cellsX) - (prevCell % cellsX);
    const int32_t prevDirZ = (cell / cellsX) - (prevCell / cellsX);
    const int32_t nextDirX = (nextCell % cellsX) - (cell % cellsX);
    const int32_t nextDirZ = (nextCell / cellsX) - (cell / cellsX);
    const bool levelChange = points[i].y != points[i - 1].y ||
                             points[i].y != points[i + 1].y;
    if (prevDirX != nextDirX || prevDirZ != nextDirZ || levelChange)
      outPath.push_back(points[i].center);
  }
  if (points.size() > 1) outPath.push_back(points.back().center);
  lastPath = outPath;
  return true;
}

} // namespace Engine

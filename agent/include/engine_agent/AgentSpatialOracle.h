#pragma once

/**
 * @file AgentSpatialOracle.h
 * @brief Pure spatial and geometric semantic oracle (AI-2 / 9.447).
 *
 * Provides deterministic, fail-closed queries on axis-aligned bounds:
 *   - batch raycasts against AABB entities (sorted by distance, id tie-break)
 *   - AABB overlap / penetration pairs with minimum-translation normal/depth
 *   - floating-object detection against ground or supporting AABBs
 *   - frustum visibility list from a column-major view-projection matrix
 *   - relative classification (above/below/front/behind/inside/overlap)
 *   - occlusion query between an observer and target bounds
 *
 * All invalid inputs (non-finite values, inverted AABB bounds, zero-length
 * ray directions, duplicate ids, malformed planes) fail closed and leave the
 * output untouched.
 */

#include "Engine/Core/RHI/MathTypes.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace engine_agent {

using Engine::Vec3;

struct AgentAabb {
    Vec3 min{0.0f, 0.0f, 0.0f};
    Vec3 max{0.0f, 0.0f, 0.0f};

    Vec3 Center() const {
        return Vec3((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f,
                    (min.z + max.z) * 0.5f);
    }
    Vec3 HalfExtents() const {
        return Vec3((max.x - min.x) * 0.5f, (max.y - min.y) * 0.5f,
                    (max.z - min.z) * 0.5f);
    }
};

struct AgentSpatialEntity {
    uint64_t id = 0;
    AgentAabb bounds;
};

struct AgentRaycastHit {
    uint64_t id = 0;
    float distance = 0.0f;
    Vec3 point{0.0f, 0.0f, 0.0f};
    Vec3 normal{0.0f, 0.0f, 0.0f};
};

struct AgentAabbPair {
    uint64_t a = 0;
    uint64_t b = 0;
};

struct AgentAabbPenetration {
    uint64_t a = 0;
    uint64_t b = 0;
    Vec3 normal{0.0f, 0.0f, 0.0f};
    float depth = 0.0f;
};

enum class AgentRelativeRelation : uint8_t {
    Disjoint = 0,
    Inside = 1,
    Overlapping = 2,
    Above = 3,
    Below = 4,
    Left = 5,
    Right = 6,
    InFront = 7,
    Behind = 8
};

inline bool IsFiniteAgentVec3(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline bool IsValidAgentAabb(const AgentAabb& box) {
    if (!IsFiniteAgentVec3(box.min) || !IsFiniteAgentVec3(box.max))
        return false;
    return box.min.x <= box.max.x && box.min.y <= box.max.y &&
           box.min.z <= box.max.z;
}

inline bool ValidateAgentSpatialEntities(
    const std::vector<AgentSpatialEntity>& entities) {
    std::vector<uint64_t> ids;
    ids.reserve(entities.size());
    for (const AgentSpatialEntity& entity : entities) {
        if (entity.id == 0 || !IsValidAgentAabb(entity.bounds)) return false;
        ids.push_back(entity.id);
    }
    std::sort(ids.begin(), ids.end());
    return std::adjacent_find(ids.begin(), ids.end()) == ids.end();
}

inline bool NormalizeAgentVec3(const Vec3& in, Vec3& out) {
    if (!IsFiniteAgentVec3(in)) return false;
    const double lenSq = static_cast<double>(in.x) * in.x +
                         static_cast<double>(in.y) * in.y +
                         static_cast<double>(in.z) * in.z;
    if (!std::isfinite(lenSq) || lenSq <= 1e-24) return false;
    const double inv = 1.0 / std::sqrt(lenSq);
    out = Vec3(static_cast<float>(in.x * inv),
               static_cast<float>(in.y * inv),
               static_cast<float>(in.z * inv));
    return IsFiniteAgentVec3(out);
}

inline bool ComputeAgentAabbPenetration(const AgentAabb& a, const AgentAabb& b,
                                        Vec3& outNormal, float& outDepth) {
    if (!IsValidAgentAabb(a) || !IsValidAgentAabb(b)) return false;
    const float overlapX = (std::min)(a.max.x, b.max.x) -
                           (std::max)(a.min.x, b.min.x);
    const float overlapY = (std::min)(a.max.y, b.max.y) -
                           (std::max)(a.min.y, b.min.y);
    const float overlapZ = (std::min)(a.max.z, b.max.z) -
                           (std::max)(a.min.z, b.min.z);
    if (overlapX <= 0.0f || overlapY <= 0.0f || overlapZ <= 0.0f)
        return false;
    const Vec3 ca = a.Center();
    const Vec3 cb = b.Center();
    if (overlapX <= overlapY && overlapX <= overlapZ) {
        outNormal = Vec3(cb.x >= ca.x ? 1.0f : -1.0f, 0.0f, 0.0f);
        outDepth = overlapX;
    } else if (overlapY <= overlapZ) {
        outNormal = Vec3(0.0f, cb.y >= ca.y ? 1.0f : -1.0f, 0.0f);
        outDepth = overlapY;
    } else {
        outNormal = Vec3(0.0f, 0.0f, cb.z >= ca.z ? 1.0f : -1.0f);
        outDepth = overlapZ;
    }
    return std::isfinite(outDepth) && outDepth > 0.0f;
}

inline bool IntersectAgentRayAabb(const Vec3& origin, const Vec3& direction,
                                  const AgentAabb& box, float maxDistance,
                                  float& outT, Vec3& outNormal) {
    if (!IsValidAgentAabb(box) || !IsFiniteAgentVec3(origin) ||
        !std::isfinite(maxDistance) || maxDistance <= 0.0f) {
        return false;
    }
    Vec3 dir;
    if (!NormalizeAgentVec3(direction, dir)) return false;
    float tMin = 0.0f;
    float tMax = maxDistance;
    int hitAxis = -1;
    float hitSign = 0.0f;
    const float o[3] = {origin.x, origin.y, origin.z};
    const float d[3] = {dir.x, dir.y, dir.z};
    const float mn[3] = {box.min.x, box.min.y, box.min.z};
    const float mx[3] = {box.max.x, box.max.y, box.max.z};
    for (int axis = 0; axis < 3; ++axis) {
        if (std::fabs(d[axis]) < 1e-12f) {
            if (o[axis] < mn[axis] || o[axis] > mx[axis]) return false;
            continue;
        }
        float t1 = (mn[axis] - o[axis]) / d[axis];
        float t2 = (mx[axis] - o[axis]) / d[axis];
        float sign = -1.0f;
        if (t1 > t2) {
            std::swap(t1, t2);
            sign = 1.0f;
        }
        if (t1 > tMin) {
            tMin = t1;
            hitAxis = axis;
            hitSign = sign;
        }
        if (t2 < tMax) tMax = t2;
        if (tMin > tMax) return false;
    }
    if (tMin > maxDistance) return false;
    if (hitAxis < 0) {
        // Ray originated inside the box.
        outT = 0.0f;
        outNormal = Vec3(0.0f, 0.0f, 0.0f);
        return true;
    }
    outT = tMin;
    if (hitAxis == 0) outNormal = Vec3(hitSign, 0.0f, 0.0f);
    else if (hitAxis == 1) outNormal = Vec3(0.0f, hitSign, 0.0f);
    else outNormal = Vec3(0.0f, 0.0f, hitSign);
    return true;
}

inline bool BatchRaycastAgentAabbs(
    const Vec3& origin, const Vec3& direction,
    const std::vector<AgentSpatialEntity>& entities, float maxDistance,
    std::vector<AgentRaycastHit>& outHits) {
    if (!IsFiniteAgentVec3(origin) || !std::isfinite(maxDistance) ||
        maxDistance <= 0.0f || !ValidateAgentSpatialEntities(entities)) {
        return false;
    }
    Vec3 dir;
    if (!NormalizeAgentVec3(direction, dir)) return false;
    std::vector<AgentRaycastHit> hits;
    for (const AgentSpatialEntity& entity : entities) {
        float t = 0.0f;
        Vec3 normal;
        if (!IntersectAgentRayAabb(origin, dir, entity.bounds, maxDistance, t,
                                   normal)) {
            continue;
        }
        AgentRaycastHit hit;
        hit.id = entity.id;
        hit.distance = t;
        hit.point = Vec3(origin.x + dir.x * t, origin.y + dir.y * t,
                         origin.z + dir.z * t);
        hit.normal = normal;
        hits.push_back(hit);
    }
    std::sort(hits.begin(), hits.end(),
              [](const AgentRaycastHit& a, const AgentRaycastHit& b) {
                  if (a.distance != b.distance) return a.distance < b.distance;
                  return a.id < b.id;
              });
    outHits = std::move(hits);
    return true;
}

inline bool FindAgentAabbOverlaps(const std::vector<AgentSpatialEntity>& entities,
                                  std::vector<AgentAabbPair>& outPairs) {
    if (!ValidateAgentSpatialEntities(entities)) return false;
    std::vector<AgentAabbPair> pairs;
    for (size_t i = 0; i < entities.size(); ++i) {
        for (size_t j = i + 1; j < entities.size(); ++j) {
            Vec3 normal;
            float depth = 0.0f;
            if (!ComputeAgentAabbPenetration(entities[i].bounds,
                                             entities[j].bounds, normal,
                                             depth)) {
                continue;
            }
            AgentAabbPair pair;
            pair.a = (std::min)(entities[i].id, entities[j].id);
            pair.b = (std::max)(entities[i].id, entities[j].id);
            pairs.push_back(pair);
        }
    }
    std::sort(pairs.begin(), pairs.end(),
              [](const AgentAabbPair& x, const AgentAabbPair& y) {
                  if (x.a != y.a) return x.a < y.a;
                  return x.b < y.b;
              });
    outPairs = std::move(pairs);
    return true;
}

inline bool FindAgentAabbPenetrations(
    const std::vector<AgentSpatialEntity>& entities,
    std::vector<AgentAabbPenetration>& outPenetrations) {
    if (!ValidateAgentSpatialEntities(entities)) return false;
    std::vector<AgentAabbPenetration> result;
    for (size_t i = 0; i < entities.size(); ++i) {
        for (size_t j = i + 1; j < entities.size(); ++j) {
            Vec3 normal;
            float depth = 0.0f;
            if (!ComputeAgentAabbPenetration(entities[i].bounds,
                                             entities[j].bounds, normal,
                                             depth)) {
                continue;
            }
            AgentAabbPenetration entry;
            const bool ordered = entities[i].id < entities[j].id;
            entry.a = ordered ? entities[i].id : entities[j].id;
            entry.b = ordered ? entities[j].id : entities[i].id;
            // Normal points from the lower-id entity toward the higher-id one.
            entry.normal = ordered ? normal
                                   : Vec3(-normal.x, -normal.y, -normal.z);
            entry.depth = depth;
            result.push_back(entry);
        }
    }
    std::sort(result.begin(), result.end(),
              [](const AgentAabbPenetration& x,
                 const AgentAabbPenetration& y) {
                  if (x.a != y.a) return x.a < y.a;
                  return x.b < y.b;
              });
    outPenetrations = std::move(result);
    return true;
}

inline bool IsAgentAabbSupported(
    const AgentAabb& box, uint64_t selfId,
    const std::vector<AgentSpatialEntity>& others, float groundY,
    float tolerance) {
    if (!IsValidAgentAabb(box) || !std::isfinite(groundY) ||
        !std::isfinite(tolerance) || tolerance < 0.0f) {
        return false;
    }
    if (box.min.y <= groundY + tolerance) return true;
    for (const AgentSpatialEntity& other : others) {
        if (other.id == selfId || !IsValidAgentAabb(other.bounds)) continue;
        const bool xzOverlap =
            (std::min)(box.max.x, other.bounds.max.x) >
                (std::max)(box.min.x, other.bounds.min.x) &&
            (std::min)(box.max.z, other.bounds.max.z) >
                (std::max)(box.min.z, other.bounds.min.z);
        if (xzOverlap &&
            std::fabs(other.bounds.max.y - box.min.y) <= tolerance) {
            return true;
        }
    }
    return false;
}

inline bool FindFloatingAgentAabbs(
    const std::vector<AgentSpatialEntity>& entities, float groundY,
    float tolerance, std::vector<uint64_t>& outIds) {
    if (!std::isfinite(groundY) || !std::isfinite(tolerance) ||
        tolerance < 0.0f || !ValidateAgentSpatialEntities(entities)) {
        return false;
    }
    std::vector<uint64_t> floating;
    for (const AgentSpatialEntity& entity : entities) {
        if (!IsAgentAabbSupported(entity.bounds, entity.id, entities, groundY,
                                  tolerance)) {
            floating.push_back(entity.id);
        }
    }
    std::sort(floating.begin(), floating.end());
    outIds = std::move(floating);
    return true;
}

inline bool IsStrictlyInsideAgentAabb(const AgentAabb& inner,
                                      const AgentAabb& outer) {
    if (!IsValidAgentAabb(inner) || !IsValidAgentAabb(outer)) return false;
    return inner.min.x >= outer.min.x && inner.max.x <= outer.max.x &&
           inner.min.y >= outer.min.y && inner.max.y <= outer.max.y &&
           inner.min.z >= outer.min.z && inner.max.z <= outer.max.z;
}

inline bool ClassifyAgentRelativeRelation(
    const AgentAabb& subject, const AgentAabb& reference,
    const Vec3& viewForward, AgentRelativeRelation& outRelation) {
    if (!IsValidAgentAabb(subject) || !IsValidAgentAabb(reference) ||
        !IsFiniteAgentVec3(viewForward)) {
        return false;
    }
    Vec3 normal;
    float depth = 0.0f;
    if (ComputeAgentAabbPenetration(subject, reference, normal, depth)) {
        outRelation = IsStrictlyInsideAgentAabb(subject, reference)
                          ? AgentRelativeRelation::Inside
                          : AgentRelativeRelation::Overlapping;
        return true;
    }
    if (subject.min.y >= reference.max.y) {
        outRelation = AgentRelativeRelation::Above;
        return true;
    }
    if (subject.max.y <= reference.min.y) {
        outRelation = AgentRelativeRelation::Below;
        return true;
    }
    const Vec3 sc = subject.Center();
    const Vec3 rc = reference.Center();
    const Vec3 delta(sc.x - rc.x, sc.y - rc.y, sc.z - rc.z);
    Vec3 forward;
    if (NormalizeAgentVec3(viewForward, forward)) {
        const double dot = static_cast<double>(delta.x) * forward.x +
                           static_cast<double>(delta.y) * forward.y +
                           static_cast<double>(delta.z) * forward.z;
        if (dot > 0.0) {
            outRelation = AgentRelativeRelation::InFront;
            return true;
        }
        if (dot < 0.0) {
            outRelation = AgentRelativeRelation::Behind;
            return true;
        }
    }
    if (delta.x >= 0.0f) outRelation = AgentRelativeRelation::Right;
    else outRelation = AgentRelativeRelation::Left;
    return true;
}

struct AgentPlane {
    float a = 0.0f;
    float b = 0.0f;
    float c = 0.0f;
    float d = 0.0f;
};

struct AgentFrustum {
    AgentPlane planes[6];
    bool valid = false;
};

inline bool NormalizeAgentPlane(AgentPlane& plane) {
    if (!std::isfinite(plane.a) || !std::isfinite(plane.b) ||
        !std::isfinite(plane.c) || !std::isfinite(plane.d)) {
        return false;
    }
    const double len = std::sqrt(static_cast<double>(plane.a) * plane.a +
                                 static_cast<double>(plane.b) * plane.b +
                                 static_cast<double>(plane.c) * plane.c);
    if (!std::isfinite(len) || len <= 1e-12) return false;
    plane.a = static_cast<float>(plane.a / len);
    plane.b = static_cast<float>(plane.b / len);
    plane.c = static_cast<float>(plane.c / len);
    plane.d = static_cast<float>(plane.d / len);
    return true;
}

inline bool BuildAgentFrustumFromViewProjection(const float columnMajor[16],
                                                AgentFrustum& outFrustum) {
    if (!columnMajor) return false;
    for (int i = 0; i < 16; ++i) {
        if (!std::isfinite(columnMajor[i])) return false;
    }
    auto row = [&columnMajor](int r, int c) {
        return columnMajor[c * 4 + r];
    };
    AgentFrustum frustum;
    // OpenGL clip space: -w <= x,y,z <= w. Plane equation = row3 +- rowN.
    const int signs[6][2] = {{0, 1}, {0, -1}, {1, 1}, {1, -1}, {2, 1}, {2, -1}};
    for (int i = 0; i < 6; ++i) {
        const int component = signs[i][0];
        const float sign = static_cast<float>(signs[i][1]);
        AgentPlane plane;
        plane.a = row(3, 0) + sign * row(component, 0);
        plane.b = row(3, 1) + sign * row(component, 1);
        plane.c = row(3, 2) + sign * row(component, 2);
        plane.d = row(3, 3) + sign * row(component, 3);
        if (!NormalizeAgentPlane(plane)) return false;
        frustum.planes[i] = plane;
    }
    frustum.valid = true;
    outFrustum = frustum;
    return true;
}

inline bool IsAgentAabbInFrustum(const AgentAabb& box,
                                 const AgentFrustum& frustum) {
    if (!IsValidAgentAabb(box) || !frustum.valid) return false;
    const Vec3 center = box.Center();
    const Vec3 half = box.HalfExtents();
    for (const AgentPlane& plane : frustum.planes) {
        const float distance = plane.a * center.x + plane.b * center.y +
                               plane.c * center.z + plane.d;
        const float radius = std::fabs(plane.a) * half.x +
                             std::fabs(plane.b) * half.y +
                             std::fabs(plane.c) * half.z;
        if (distance + radius < 0.0f) return false;
    }
    return true;
}

inline bool FindAgentAabbsInFrustum(
    const std::vector<AgentSpatialEntity>& entities,
    const AgentFrustum& frustum, std::vector<uint64_t>& outIds) {
    if (!frustum.valid || !ValidateAgentSpatialEntities(entities)) return false;
    std::vector<uint64_t> ids;
    for (const AgentSpatialEntity& entity : entities) {
        if (IsAgentAabbInFrustum(entity.bounds, frustum))
            ids.push_back(entity.id);
    }
    std::sort(ids.begin(), ids.end());
    outIds = std::move(ids);
    return true;
}

inline bool QueryAgentAabbOcclusion(
    const Vec3& observer, const AgentAabb& target,
    const std::vector<AgentSpatialEntity>& occluders, bool& outOccluded,
    uint64_t* outOccluderId = nullptr, float* outDistance = nullptr) {
    if (!IsFiniteAgentVec3(observer) || !IsValidAgentAabb(target) ||
        !ValidateAgentSpatialEntities(occluders)) {
        return false;
    }
    const Vec3 targetCenter = target.Center();
    const Vec3 delta(targetCenter.x - observer.x, targetCenter.y - observer.y,
                     targetCenter.z - observer.z);
    Vec3 dir;
    double dist = 0.0;
    if (!NormalizeAgentVec3(delta, dir)) {
        // Observer at target center: nothing can be strictly in front.
        outOccluded = false;
        if (outOccluderId) *outOccluderId = 0;
        if (outDistance) *outDistance = 0.0f;
        return true;
    }
    dist = std::sqrt(static_cast<double>(delta.x) * delta.x +
                     static_cast<double>(delta.y) * delta.y +
                     static_cast<double>(delta.z) * delta.z);
    const float maxDistance =
        static_cast<float>((std::max)(0.0, dist - 1e-4));
    if (maxDistance <= 0.0f) {
        outOccluded = false;
        if (outOccluderId) *outOccluderId = 0;
        if (outDistance) *outDistance = 0.0f;
        return true;
    }
    std::vector<AgentRaycastHit> hits;
    if (!BatchRaycastAgentAabbs(observer, dir, occluders, maxDistance, hits)) {
        return false;
    }
    if (hits.empty()) {
        outOccluded = false;
        if (outOccluderId) *outOccluderId = 0;
        if (outDistance) *outDistance = 0.0f;
        return true;
    }
    outOccluded = true;
    if (outOccluderId) *outOccluderId = hits.front().id;
    if (outDistance) *outDistance = hits.front().distance;
    return true;
}

}  // namespace engine_agent

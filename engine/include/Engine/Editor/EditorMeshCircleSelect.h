#pragma once

/**
 * @file EditorMeshCircleSelect.h
 * @brief Screen-space circular selection for mesh sub-elements (9.494).
 *
 * Projects the mesh through world + view-projection matrices and selects
 * vertices/edges/faces inside (fully-contained) or touching a screen circle.
 * Pure logic with deterministic ascending element ids; invalid matrices,
 * viewport/center/radius or non-finite positions fail closed.
 */

#include "Engine/Editor/EditorMeshBoxSelect.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Engine {

    namespace MeshCircleSelectDetail {
        inline float PointCircleDistanceSq(float px, float py, float cx,
                                           float cy) {
            const float dx = px - cx;
            const float dy = py - cy;
            return dx * dx + dy * dy;
        }

        inline bool PointInCircle(float px, float py, float cx, float cy,
                                  float radiusSq) {
            return PointCircleDistanceSq(px, py, cx, cy) <= radiusSq + 1e-6f;
        }

        inline float PointSegmentDistanceSq(float px, float py, float ax,
                                            float ay, float bx, float by) {
            const float abx = bx - ax;
            const float aby = by - ay;
            const float lengthSq = abx * abx + aby * aby;
            if (lengthSq <= 1e-12f)
                return PointCircleDistanceSq(px, py, ax, ay);
            float t = ((px - ax) * abx + (py - ay) * aby) / lengthSq;
            t = (std::max)(0.0f, (std::min)(1.0f, t));
            const float qx = ax + abx * t;
            const float qy = ay + aby * t;
            return PointCircleDistanceSq(px, py, qx, qy);
        }

        inline bool SegmentTouchesCircle(float ax, float ay, float bx,
                                         float by, float cx, float cy,
                                         float radiusSq) {
            return PointSegmentDistanceSq(cx, cy, ax, ay, bx, by) <=
                   radiusSq + 1e-6f;
        }

        inline bool TriangleTouchesCircle(
            const MeshBoxSelectDetail::ScreenPoint& a,
            const MeshBoxSelectDetail::ScreenPoint& b,
            const MeshBoxSelectDetail::ScreenPoint& c, float cx, float cy,
            float radiusSq) {
            if (PointInCircle(a.x, a.y, cx, cy, radiusSq) ||
                PointInCircle(b.x, b.y, cx, cy, radiusSq) ||
                PointInCircle(c.x, c.y, cx, cy, radiusSq))
                return true;
            if (SegmentTouchesCircle(a.x, a.y, b.x, b.y, cx, cy, radiusSq) ||
                SegmentTouchesCircle(b.x, b.y, c.x, c.y, cx, cy, radiusSq) ||
                SegmentTouchesCircle(c.x, c.y, a.x, a.y, cx, cy, radiusSq))
                return true;
            return MeshBoxSelectDetail::PointInTriangle2D(
                cx, cy, a.x, a.y, b.x, b.y, c.x, c.y);
        }
    } // namespace MeshCircleSelectDetail

    inline bool SelectMeshSubElementsInScreenCircle(
        const Mesh& mesh, const Mat4& worldMatrix,
        const Mat4& viewProjection, float viewportWidth, float viewportHeight,
        float centerX, float centerY, float radius, SelectionMode mode,
        std::vector<uint32>& outIndices, bool fullyInside = false) {
        if (mode == SelectionMode::Object || !ValidateMeshIndices(mesh) ||
            !MeshBoxSelectDetail::MatrixFinite(worldMatrix) ||
            !MeshBoxSelectDetail::MatrixFinite(viewProjection) ||
            !std::isfinite(viewportWidth) || !std::isfinite(viewportHeight) ||
            viewportWidth <= 0.0f || viewportHeight <= 0.0f ||
            !std::isfinite(centerX) || !std::isfinite(centerY) ||
            !std::isfinite(radius) || radius <= 0.0f)
            return false;
        const std::vector<Vertex3D>& vertices = mesh.GetVertices();
        const std::vector<uint32>& indices = mesh.GetIndices();
        if (vertices.empty()) return false;
        std::vector<MeshBoxSelectDetail::ScreenPoint> projected(vertices.size());
        for (size_t i = 0; i < vertices.size(); ++i) {
            if (!IsFiniteVec3(vertices[i].position)) return false;
            const Vec3 world = MeshBoxSelectDetail::TransformPoint(
                worldMatrix, vertices[i].position);
            projected[i] = MeshBoxSelectDetail::Project(
                viewProjection, world, viewportWidth, viewportHeight);
        }
        const size_t triCount =
            indices.empty() ? vertices.size() / 3u : indices.size() / 3u;
        const auto triVertex = [&](size_t tri, size_t corner) -> uint32 {
            if (indices.empty())
                return static_cast<uint32>(tri * 3u + corner);
            return indices[tri * 3u + corner];
        };
        const float radiusSq = radius * radius;
        if (!std::isfinite(radiusSq)) return false;
        std::vector<uint32> hits;
        if (mode == SelectionMode::Vertex) {
            for (size_t i = 0; i < projected.size(); ++i) {
                if (projected[i].valid &&
                    MeshCircleSelectDetail::PointInCircle(
                        projected[i].x, projected[i].y, centerX, centerY,
                        radiusSq))
                    hits.push_back(static_cast<uint32>(i));
            }
        } else if (mode == SelectionMode::Edge) {
            for (size_t tri = 0; tri < triCount; ++tri) {
                for (uint32 e = 0; e < 3u; ++e) {
                    const uint32 ia = triVertex(tri, e);
                    const uint32 ib = triVertex(tri, (e + 1u) % 3u);
                    if (ia >= projected.size() || ib >= projected.size())
                        continue;
                    const auto& a = projected[ia];
                    const auto& b = projected[ib];
                    if (!a.valid || !b.valid) continue;
                    bool hit = false;
                    if (fullyInside) {
                        hit = MeshCircleSelectDetail::PointInCircle(
                                  a.x, a.y, centerX, centerY, radiusSq) &&
                              MeshCircleSelectDetail::PointInCircle(
                                  b.x, b.y, centerX, centerY, radiusSq);
                    } else {
                        hit = MeshCircleSelectDetail::SegmentTouchesCircle(
                            a.x, a.y, b.x, b.y, centerX, centerY, radiusSq);
                    }
                    if (hit) hits.push_back(static_cast<uint32>(tri * 3u + e));
                }
            }
        } else if (mode == SelectionMode::Face) {
            for (size_t tri = 0; tri < triCount; ++tri) {
                const uint32 i0 = triVertex(tri, 0);
                const uint32 i1 = triVertex(tri, 1);
                const uint32 i2 = triVertex(tri, 2);
                if (i0 >= projected.size() || i1 >= projected.size() ||
                    i2 >= projected.size())
                    continue;
                const auto& a = projected[i0];
                const auto& b = projected[i1];
                const auto& c = projected[i2];
                if (!a.valid || !b.valid || !c.valid) continue;
                bool hit = false;
                if (fullyInside) {
                    hit = MeshCircleSelectDetail::PointInCircle(
                              a.x, a.y, centerX, centerY, radiusSq) &&
                          MeshCircleSelectDetail::PointInCircle(
                              b.x, b.y, centerX, centerY, radiusSq) &&
                          MeshCircleSelectDetail::PointInCircle(
                              c.x, c.y, centerX, centerY, radiusSq);
                } else {
                    hit = MeshCircleSelectDetail::TriangleTouchesCircle(
                        a, b, c, centerX, centerY, radiusSq);
                }
                if (hit) hits.push_back(static_cast<uint32>(tri));
            }
        }
        if (hits.empty()) return false;
        std::sort(hits.begin(), hits.end());
        hits.erase(std::unique(hits.begin(), hits.end()), hits.end());
        outIndices = std::move(hits);
        return true;
    }

} // namespace Engine

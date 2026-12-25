#pragma once

/**
 * @file EditorMeshLassoSelect.h
 * @brief Screen-space lasso (freehand polygon) selection (9.502).
 *
 * Projects the mesh through world + view-projection matrices and selects
 * vertices/edges/faces inside (fully-contained) or touching a screen-space
 * polygon. Pure logic with deterministic ascending element ids; invalid
 * matrices, viewport, polygon (fewer than 3 finite points) or positions
 * fail closed.
 */

#include "Engine/Editor/EditorMeshBoxSelect.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Engine {

    namespace MeshLassoSelectDetail {
        inline bool PointInPolygon(float px, float py,
                                  const std::vector<Vec2>& polygon) {
            bool inside = false;
            const size_t count = polygon.size();
            for (size_t i = 0, j = count - 1; i < count; j = i++) {
                const Vec2& a = polygon[i];
                const Vec2& b = polygon[j];
                if ((a.y > py) != (b.y > py)) {
                    const float deltaX = b.x - a.x;
                    const float slope =
                        deltaX * (py - a.y) / (b.y - a.y) + a.x;
                    if (px < slope) inside = !inside;
                }
            }
            return inside;
        }

        inline bool SegmentIntersectsPolygon(float ax, float ay, float bx,
                                             float by,
                                             const std::vector<Vec2>& polygon) {
            const size_t count = polygon.size();
            for (size_t i = 0, j = count - 1; i < count; j = i++) {
                if (MeshBoxSelectDetail::SegmentsIntersect(
                        ax, ay, bx, by, polygon[j].x, polygon[j].y,
                        polygon[i].x, polygon[i].y))
                    return true;
            }
            return false;
        }

        inline bool TriangleTouchesPolygon(
            const MeshBoxSelectDetail::ScreenPoint& a,
            const MeshBoxSelectDetail::ScreenPoint& b,
            const MeshBoxSelectDetail::ScreenPoint& c,
            const std::vector<Vec2>& polygon) {
            if (PointInPolygon(a.x, a.y, polygon) ||
                PointInPolygon(b.x, b.y, polygon) ||
                PointInPolygon(c.x, c.y, polygon))
                return true;
            if (SegmentIntersectsPolygon(a.x, a.y, b.x, b.y, polygon) ||
                SegmentIntersectsPolygon(b.x, b.y, c.x, c.y, polygon) ||
                SegmentIntersectsPolygon(c.x, c.y, a.x, a.y, polygon))
                return true;
            for (const Vec2& point : polygon) {
                if (MeshBoxSelectDetail::PointInTriangle2D(
                        point.x, point.y, a.x, a.y, b.x, b.y, c.x, c.y))
                    return true;
            }
            return false;
        }
    } // namespace MeshLassoSelectDetail

    inline bool SelectMeshSubElementsInScreenLasso(
        const Mesh& mesh, const Mat4& worldMatrix,
        const Mat4& viewProjection, float viewportWidth, float viewportHeight,
        const std::vector<Vec2>& lassoPoints, SelectionMode mode,
        std::vector<uint32>& outIndices, bool fullyInside = false) {
        if (mode == SelectionMode::Object || !ValidateMeshIndices(mesh) ||
            !MeshBoxSelectDetail::MatrixFinite(worldMatrix) ||
            !MeshBoxSelectDetail::MatrixFinite(viewProjection) ||
            !std::isfinite(viewportWidth) || !std::isfinite(viewportHeight) ||
            viewportWidth <= 0.0f || viewportHeight <= 0.0f ||
            lassoPoints.size() < 3u)
            return false;
        for (const Vec2& point : lassoPoints) {
            if (!std::isfinite(point.x) || !std::isfinite(point.y))
                return false;
        }
        const std::vector<Vertex3D>& vertices = mesh.GetVertices();
        const std::vector<uint32>& indices = mesh.GetIndices();
        if (vertices.empty()) return false;
        std::vector<MeshBoxSelectDetail::ScreenPoint> projected(
            vertices.size());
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
        std::vector<uint32> hits;
        if (mode == SelectionMode::Vertex) {
            for (size_t i = 0; i < projected.size(); ++i) {
                if (projected[i].valid &&
                    MeshLassoSelectDetail::PointInPolygon(
                        projected[i].x, projected[i].y, lassoPoints))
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
                        hit = MeshLassoSelectDetail::PointInPolygon(
                                  a.x, a.y, lassoPoints) &&
                              MeshLassoSelectDetail::PointInPolygon(
                                  b.x, b.y, lassoPoints);
                    } else {
                        hit = MeshLassoSelectDetail::PointInPolygon(
                                  a.x, a.y, lassoPoints) ||
                              MeshLassoSelectDetail::PointInPolygon(
                                  b.x, b.y, lassoPoints) ||
                              MeshLassoSelectDetail::SegmentIntersectsPolygon(
                                  a.x, a.y, b.x, b.y, lassoPoints);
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
                    hit = MeshLassoSelectDetail::PointInPolygon(
                              a.x, a.y, lassoPoints) &&
                          MeshLassoSelectDetail::PointInPolygon(
                              b.x, b.y, lassoPoints) &&
                          MeshLassoSelectDetail::PointInPolygon(
                              c.x, c.y, lassoPoints);
                } else {
                    hit = MeshLassoSelectDetail::TriangleTouchesPolygon(
                        a, b, c, lassoPoints);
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

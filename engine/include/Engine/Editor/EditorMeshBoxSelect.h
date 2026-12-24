#pragma once

/**
 * @file EditorMeshBoxSelect.h
 * @brief Screen-space marquee selection for mesh sub-elements (9.451).
 *
 * Projects the mesh through world + view-projection matrices and selects
 * vertices/edges/faces touching (or fully contained in) a screen rectangle.
 * Pure logic: no GL/ImGui, deterministic ascending element ids, fail-closed
 * on invalid matrices/rectangles/viewport sizes without mutating output.
 */

#include "Engine/Editor/EditorMeshEdit.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Engine {

    namespace MeshBoxSelectDetail {
        struct ScreenPoint {
            float x = 0.0f;
            float y = 0.0f;
            bool valid = false;
        };

        inline bool MatrixFinite(const Mat4& matrix) {
            for (float value : matrix.data) {
                if (!std::isfinite(value)) return false;
            }
            return true;
        }

        inline Vec3 TransformPoint(const Mat4& matrix, const Vec3& p) {
            return Vec3(
                matrix.data[0] * p.x + matrix.data[4] * p.y +
                    matrix.data[8] * p.z + matrix.data[12],
                matrix.data[1] * p.x + matrix.data[5] * p.y +
                    matrix.data[9] * p.z + matrix.data[13],
                matrix.data[2] * p.x + matrix.data[6] * p.y +
                    matrix.data[10] * p.z + matrix.data[14]);
        }

        inline ScreenPoint Project(const Mat4& viewProjection, const Vec3& p,
                                   float width, float height) {
            const float* m = viewProjection.data;
            const float cx = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
            const float cy = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
            const float cw = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
            ScreenPoint out;
            if (!std::isfinite(cx) || !std::isfinite(cy) ||
                !std::isfinite(cw) || !(cw > 1e-6f))
                return out;
            out.x = (cx / cw * 0.5f + 0.5f) * width;
            out.y = (1.0f - (cy / cw * 0.5f + 0.5f)) * height;
            out.valid = std::isfinite(out.x) && std::isfinite(out.y);
            return out;
        }

        inline bool PointInRect(float x, float y, float minX, float minY,
                                float maxX, float maxY) {
            return x >= minX && x <= maxX && y >= minY && y <= maxY;
        }

        inline float Cross2D(float ax, float ay, float bx, float by,
                             float cx, float cy) {
            return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        }

        inline bool SegmentsIntersect(float ax, float ay, float bx, float by,
                                      float cx, float cy, float dx, float dy) {
            constexpr float eps = 1e-6f;
            const float d1 = Cross2D(cx, cy, dx, dy, ax, ay);
            const float d2 = Cross2D(cx, cy, dx, dy, bx, by);
            const float d3 = Cross2D(ax, ay, bx, by, cx, cy);
            const float d4 = Cross2D(ax, ay, bx, by, dx, dy);
            if (((d1 > eps && d2 < -eps) || (d1 < -eps && d2 > eps)) &&
                ((d3 > eps && d4 < -eps) || (d3 < -eps && d4 > eps)))
                return true;
            return false;
        }

        inline bool SegmentIntersectsRect(float ax, float ay, float bx,
                                          float by, float minX, float minY,
                                          float maxX, float maxY) {
            if (PointInRect(ax, ay, minX, minY, maxX, maxY) ||
                PointInRect(bx, by, minX, minY, maxX, maxY))
                return true;
            // Rectangle edges.
            if (SegmentsIntersect(ax, ay, bx, by, minX, minY, maxX, minY) ||
                SegmentsIntersect(ax, ay, bx, by, maxX, minY, maxX, maxY) ||
                SegmentsIntersect(ax, ay, bx, by, maxX, maxY, minX, maxY) ||
                SegmentsIntersect(ax, ay, bx, by, minX, maxY, minX, minY))
                return true;
            return false;
        }

        inline bool PointInTriangle2D(float px, float py, float ax, float ay,
                                      float bx, float by, float cx, float cy) {
            const float d1 = Cross2D(ax, ay, bx, by, px, py);
            const float d2 = Cross2D(bx, by, cx, cy, px, py);
            const float d3 = Cross2D(cx, cy, ax, ay, px, py);
            const bool hasNeg = d1 < -1e-5f || d2 < -1e-5f || d3 < -1e-5f;
            const bool hasPos = d1 > 1e-5f || d2 > 1e-5f || d3 > 1e-5f;
            return !(hasNeg && hasPos);
        }

        inline bool TriangleTouchesRect(const ScreenPoint& a,
                                        const ScreenPoint& b,
                                        const ScreenPoint& c, float minX,
                                        float minY, float maxX, float maxY) {
            if (!a.valid || !b.valid || !c.valid) return false;
            if (PointInRect(a.x, a.y, minX, minY, maxX, maxY) ||
                PointInRect(b.x, b.y, minX, minY, maxX, maxY) ||
                PointInRect(c.x, c.y, minX, minY, maxX, maxY))
                return true;
            if (SegmentIntersectsRect(a.x, a.y, b.x, b.y, minX, minY, maxX,
                                      maxY) ||
                SegmentIntersectsRect(b.x, b.y, c.x, c.y, minX, minY, maxX,
                                      maxY) ||
                SegmentIntersectsRect(c.x, c.y, a.x, a.y, minX, minY, maxX,
                                      maxY))
                return true;
            // Rectangle may be entirely inside the projected triangle.
            return PointInTriangle2D(minX, minY, a.x, a.y, b.x, b.y, c.x, c.y) ||
                   PointInTriangle2D(maxX, minY, a.x, a.y, b.x, b.y, c.x, c.y) ||
                   PointInTriangle2D(maxX, maxY, a.x, a.y, b.x, b.y, c.x, c.y) ||
                   PointInTriangle2D(minX, maxY, a.x, a.y, b.x, b.y, c.x, c.y);
        }
    } // namespace MeshBoxSelectDetail

    /// Selects sub-elements in a screen-space rectangle. Coordinates are
    /// top-left-origin pixels in @p viewportWidth x @p viewportHeight.
    /// Output ids follow the viewport convention: vertex index, edge id
    /// (triangle * 3 + edge) or face index. When @p fullyInside is false a
    /// touch/intersection test is used; otherwise every point of the element
    /// must lie inside the rectangle. Invalid input returns false without
    /// touching @p outIndices.
    inline bool SelectMeshSubElementsInScreenRect(
        const Mesh& mesh, const Mat4& worldMatrix,
        const Mat4& viewProjection, float viewportWidth, float viewportHeight,
        float minX, float minY, float maxX, float maxY, SelectionMode mode,
        std::vector<uint32>& outIndices, bool fullyInside = false) {
        if (mode == SelectionMode::Object || !ValidateMeshIndices(mesh) ||
            !MeshBoxSelectDetail::MatrixFinite(worldMatrix) ||
            !MeshBoxSelectDetail::MatrixFinite(viewProjection) ||
            !std::isfinite(viewportWidth) || !std::isfinite(viewportHeight) ||
            viewportWidth <= 0.0f || viewportHeight <= 0.0f ||
            !std::isfinite(minX) || !std::isfinite(minY) ||
            !std::isfinite(maxX) || !std::isfinite(maxY))
            return false;
        if (minX > maxX) std::swap(minX, maxX);
        if (minY > maxY) std::swap(minY, maxY);
        const std::vector<Vertex3D>& vertices = mesh.GetVertices();
        const std::vector<uint32>& indices = mesh.GetIndices();
        if (vertices.empty()) return false;
        std::vector<MeshBoxSelectDetail::ScreenPoint> projected(vertices.size());
        for (size_t i = 0; i < vertices.size(); ++i) {
            if (!IsFiniteVec3(vertices[i].position)) return false;
            const Vec3 world =
                MeshBoxSelectDetail::TransformPoint(worldMatrix,
                                                    vertices[i].position);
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
                    MeshBoxSelectDetail::PointInRect(projected[i].x,
                                                     projected[i].y, minX,
                                                     minY, maxX, maxY))
                    hits.push_back(static_cast<uint32>(i));
            }
        } else if (mode == SelectionMode::Edge) {
            for (size_t tri = 0; tri < triCount; ++tri) {
                for (uint32 e = 0; e < 3u; ++e) {
                    const uint32 ia = triVertex(tri, e);
                    const uint32 ib = triVertex(tri, (e + 1) % 3u);
                    if (ia >= projected.size() || ib >= projected.size())
                        continue;
                    const auto& a = projected[ia];
                    const auto& b = projected[ib];
                    if (!a.valid || !b.valid) continue;
                    bool hit = false;
                    if (fullyInside) {
                        hit = MeshBoxSelectDetail::PointInRect(
                                  a.x, a.y, minX, minY, maxX, maxY) &&
                              MeshBoxSelectDetail::PointInRect(
                                  b.x, b.y, minX, minY, maxX, maxY);
                    } else {
                        hit = MeshBoxSelectDetail::SegmentIntersectsRect(
                            a.x, a.y, b.x, b.y, minX, minY, maxX, maxY);
                    }
                    if (hit)
                        hits.push_back(static_cast<uint32>(tri * 3u + e));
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
                    hit = MeshBoxSelectDetail::PointInRect(
                              a.x, a.y, minX, minY, maxX, maxY) &&
                          MeshBoxSelectDetail::PointInRect(
                              b.x, b.y, minX, minY, maxX, maxY) &&
                          MeshBoxSelectDetail::PointInRect(
                              c.x, c.y, minX, minY, maxX, maxY);
                } else {
                    hit = MeshBoxSelectDetail::TriangleTouchesRect(
                        a, b, c, minX, minY, maxX, maxY);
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

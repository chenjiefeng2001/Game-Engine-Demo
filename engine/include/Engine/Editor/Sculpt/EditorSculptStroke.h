#pragma once

/**
 * @file EditorSculptStroke.h
 * @brief Sculpt stroke manager and mask helpers (9.436).
 */

#include "Engine/Editor/Sculpt/EditorSculptMesh.h"
#include "Engine/Editor/Sculpt/EditorSculptBrush.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Engine {
namespace Sculpt {

    struct SculptStrokePoint {
        Vec3 position{0, 0, 0};
        float32 time = 0.0f;
        SculptBrushParams brush;
    };

    struct SculptStroke {
        std::vector<SculptStrokePoint> points;
        bool active = false;
        bool mirror = false;
    };

    inline void BeginSculptStroke(SculptStroke& stroke,
                                  const SculptStrokePoint& first) {
        stroke.points.clear();
        stroke.points.push_back(first);
        stroke.active = true;
    }

    inline void AppendSculptStrokePoint(SculptStroke& stroke,
                                        const SculptStrokePoint& point) {
        if (!stroke.active) return;
        stroke.points.push_back(point);
    }

    inline void EndSculptStroke(SculptStroke& stroke) { stroke.active = false; }

    inline bool PaintSculptMask(EditorSculptMesh& mesh, const Vec3& center,
                                float32 radius, float32 value) {
        if (!std::isfinite(center.x) || !std::isfinite(center.y) ||
            !std::isfinite(center.z))
            return false;
        if (!std::isfinite(radius) || radius <= 0.0f) return false;
        if (!std::isfinite(value)) return false;
        const float32 clamped = (std::max)(0.0f, (std::min)(1.0f, value));
        for (SculptVertex& v : mesh.vertices) {
            // Locked vertices keep their mask (consistent with the sculpt
            // brushes and BlurSculptMask).
            if (v.locked) continue;
            if (Vec3::Length(v.position - center) <= radius) v.mask = clamped;
        }
        return true;
    }

    inline bool ClearSculptMask(EditorSculptMesh& mesh) {
        for (SculptVertex& v : mesh.vertices) {
            if (v.locked) continue; // locked vertices keep their mask
            v.mask = 0.0f;
        }
        return true;
    }

    inline bool InvertSculptMask(EditorSculptMesh& mesh) {
        if (mesh.vertices.empty()) return false;
        for (SculptVertex& v : mesh.vertices) {
            if (v.locked) continue; // locked vertices keep their mask
            const float clamped =
                (std::max)(0.0f, (std::min)(1.0f, v.mask));
            v.mask = 1.0f - clamped;
        }
        return true;
    }

    namespace SculptMaskDetail {
        inline std::vector<std::vector<uint32>> BuildAdjacency(
            const EditorSculptMesh& mesh) {
            std::vector<std::vector<uint32>> adjacency(mesh.vertices.size());
            for (size_t i = 0; i + 2 < mesh.triangles.size(); i += 3) {
                const uint32 a = mesh.triangles[i];
                const uint32 b = mesh.triangles[i + 1];
                const uint32 c = mesh.triangles[i + 2];
                if (a >= mesh.vertices.size() || b >= mesh.vertices.size() ||
                    c >= mesh.vertices.size())
                    continue;
                auto addEdge = [&](uint32 x, uint32 y) {
                    if (std::find(adjacency[x].begin(), adjacency[x].end(),
                                  y) == adjacency[x].end())
                        adjacency[x].push_back(y);
                };
                addEdge(a, b);
                addEdge(a, c);
                addEdge(b, a);
                addEdge(b, c);
                addEdge(c, a);
                addEdge(c, b);
            }
            return adjacency;
        }
    } // namespace SculptMaskDetail

    inline bool BlurSculptMask(EditorSculptMesh& mesh, int iterations) {
        if (iterations <= 0 || mesh.vertices.empty()) return false;
        const std::vector<std::vector<uint32>> adjacency =
            SculptMaskDetail::BuildAdjacency(mesh);
        for (int iter = 0; iter < iterations; ++iter) {
            std::vector<float> next(mesh.vertices.size(), 0.0f);
            for (size_t i = 0; i < mesh.vertices.size(); ++i) {
                if (mesh.vertices[i].locked ||
                    adjacency[i].empty()) {
                    next[i] = mesh.vertices[i].mask;
                    continue;
                }
                float sum = 0.0f;
                for (uint32 neighbor : adjacency[i])
                    sum += mesh.vertices[neighbor].mask;
                const float average =
                    sum / static_cast<float>(adjacency[i].size());
                next[i] = (std::max)(
                    0.0f, (std::min)(1.0f,
                                    0.5f * mesh.vertices[i].mask +
                                        0.5f * average));
            }
            for (size_t i = 0; i < mesh.vertices.size(); ++i)
                mesh.vertices[i].mask = next[i];
        }
        return true;
    }

    /// Expands the sculpt mask outward across triangle adjacency: each
    /// unlocked vertex moves toward the maximum mask of itself and its
    /// unlocked neighbours by @p strength (0..1] per iteration. Locked
    /// vertices keep their mask and do not propagate values. @p iterations
    /// must be positive; invalid meshes/parameters return false untouched.
    inline bool GrowSculptMask(EditorSculptMesh& mesh, int iterations = 1,
                               float32 strength = 1.0f) {
        if (!mesh.IsValid() || iterations <= 0 ||
            !std::isfinite(strength) || strength <= 0.0f || strength > 1.0f)
            return false;
        const std::vector<std::vector<uint32>> adjacency =
            SculptMaskDetail::BuildAdjacency(mesh);
        for (int iter = 0; iter < iterations; ++iter) {
            std::vector<float32> next(mesh.vertices.size(), 0.0f);
            for (size_t i = 0; i < mesh.vertices.size(); ++i) {
                const float32 self = (std::max)(
                    0.0f, (std::min)(1.0f, mesh.vertices[i].mask));
                if (mesh.vertices[i].locked) {
                    next[i] = mesh.vertices[i].mask;
                    continue;
                }
                float32 target = self;
                for (uint32 neighbor : adjacency[i]) {
                    if (mesh.vertices[neighbor].locked) continue;
                    target = (std::max)(
                        target, (std::max)(0.0f,
                                          (std::min)(1.0f,
                                                     mesh.vertices[neighbor].mask)));
                }
                next[i] = (std::max)(
                    0.0f, (std::min)(1.0f, self + (target - self) * strength));
            }
            for (size_t i = 0; i < mesh.vertices.size(); ++i)
                mesh.vertices[i].mask = next[i];
        }
        return true;
    }

    /// Contracts the sculpt mask: each unlocked vertex moves toward the
    /// minimum mask of itself and its unlocked neighbours by @p strength per
    /// iteration (inverse of GrowSculptMask). Locked vertices keep their mask
    /// and do not propagate values. Invalid meshes/parameters return false
    /// untouched.
    inline bool ShrinkSculptMask(EditorSculptMesh& mesh, int iterations = 1,
                                 float32 strength = 1.0f) {
        if (!mesh.IsValid() || iterations <= 0 ||
            !std::isfinite(strength) || strength <= 0.0f || strength > 1.0f)
            return false;
        const std::vector<std::vector<uint32>> adjacency =
            SculptMaskDetail::BuildAdjacency(mesh);
        for (int iter = 0; iter < iterations; ++iter) {
            std::vector<float32> next(mesh.vertices.size(), 0.0f);
            for (size_t i = 0; i < mesh.vertices.size(); ++i) {
                const float32 self = (std::max)(
                    0.0f, (std::min)(1.0f, mesh.vertices[i].mask));
                if (mesh.vertices[i].locked) {
                    next[i] = mesh.vertices[i].mask;
                    continue;
                }
                float32 target = self;
                for (uint32 neighbor : adjacency[i]) {
                    if (mesh.vertices[neighbor].locked) continue;
                    target = (std::min)(
                        target, (std::max)(0.0f,
                                          (std::min)(1.0f,
                                                     mesh.vertices[neighbor].mask)));
                }
                next[i] = (std::max)(
                    0.0f, (std::min)(1.0f, self + (target - self) * strength));
            }
            for (size_t i = 0; i < mesh.vertices.size(); ++i)
                mesh.vertices[i].mask = next[i];
        }
        return true;
    }

} // namespace Sculpt
} // namespace Engine

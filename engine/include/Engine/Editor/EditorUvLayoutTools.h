#pragma once

/**
 * @file EditorUvLayoutTools.h
 * @brief UV alignment, distribution, straightening and symmetry layout tools
 *        (9.412).
 *
 * Pure operations on UvSelectionController using its sparse-undo
 * ApplyTransform path. Every tool fails closed on empty selection, pinned-only
 * selection, non-finite input or degenerate distribution, leaving the document
 * and undo history untouched.
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Editor/EditorUvSelection.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Engine {

    enum class UvAlignAxis : uint8 {
        U = 0,
        V = 1
    };

    enum class UvAlignMode : uint8 {
        Min = 0,
        Center = 1,
        Max = 2
    };

    namespace UvLayoutDetail {

        inline float32 AxisValue(const Vec2& uv, UvAlignAxis axis) {
            return axis == UvAlignAxis::U ? uv.x : uv.y;
        }

        inline Vec2 WithAxis(const Vec2& uv, UvAlignAxis axis, float32 value) {
            return axis == UvAlignAxis::U ? Vec2(value, uv.y)
                                          : Vec2(uv.x, value);
        }

        inline bool CollectUnpinned(const UvSelectionController& controller,
                                    std::vector<uint32>& out) {
            std::vector<uint32> affected;
            if (!controller.CollectAffectedVertices(affected)) return false;
            const UvDocument& doc = controller.Document();
            out.clear();
            for (uint32 index : affected) {
                if (index >= doc.uvs.size()) return false;
                if (controller.IsPinned(index)) continue;
                out.push_back(index);
            }
            return !out.empty();
        }

        inline bool Bounds(const UvDocument& doc,
                           const std::vector<uint32>& vertices,
                           float32& minU, float32& maxU,
                           float32& minV, float32& maxV) {
            if (vertices.empty()) return false;
            minU = maxU = doc.uvs[vertices[0]].x;
            minV = maxV = doc.uvs[vertices[0]].y;
            for (uint32 index : vertices) {
                const Vec2& uv = doc.uvs[index];
                if (!IsFiniteUv(uv)) return false;
                minU = (std::min)(minU, uv.x);
                maxU = (std::max)(maxU, uv.x);
                minV = (std::min)(minV, uv.y);
                maxV = (std::max)(maxV, uv.y);
            }
            return true;
        }

    } // namespace UvLayoutDetail

    /// Aligns unpinned affected vertices to the min/center/max of the
    /// unpinned affected bounds along @p axis.
    inline bool AlignUvSelection(UvSelectionController& controller,
                                 UvAlignAxis axis, UvAlignMode mode) {
        std::vector<uint32> vertices;
        if (!UvLayoutDetail::CollectUnpinned(controller, vertices)) return false;
        const UvDocument& doc = controller.Document();
        float32 minU = 0.0f, maxU = 0.0f, minV = 0.0f, maxV = 0.0f;
        if (!UvLayoutDetail::Bounds(doc, vertices, minU, maxU, minV, maxV))
            return false;
        const float32 lo = axis == UvAlignAxis::U ? minU : minV;
        const float32 hi = axis == UvAlignAxis::U ? maxU : maxV;
        float32 target = lo;
        switch (mode) {
            case UvAlignMode::Min: target = lo; break;
            case UvAlignMode::Center: target = (lo + hi) * 0.5f; break;
            case UvAlignMode::Max: target = hi; break;
        }
        if (!std::isfinite(target)) return false;
        return controller.ApplyTransform([&](const Vec2& uv) {
            return UvLayoutDetail::WithAxis(uv, axis, target);
        });
    }

    /// Evenly spaces unpinned affected vertices between the min and max along
    /// @p axis, ordered by projection onto that axis. Requires at least three
    /// vertices; the other coordinate is preserved.
    inline bool DistributeUvSelection(UvSelectionController& controller,
                                      UvAlignAxis axis) {
        std::vector<uint32> vertices;
        if (!UvLayoutDetail::CollectUnpinned(controller, vertices)) return false;
        if (vertices.size() < 3) return false;
        const UvDocument& doc = controller.Document();
        std::vector<std::pair<float32, uint32>> ordered;
        ordered.reserve(vertices.size());
        for (uint32 index : vertices) {
            const float32 value = UvLayoutDetail::AxisValue(doc.uvs[index], axis);
            if (!std::isfinite(value)) return false;
            ordered.emplace_back(value, index);
        }
        std::sort(ordered.begin(), ordered.end(),
                  [](const auto& a, const auto& b) {
                      if (a.first != b.first) return a.first < b.first;
                      return a.second < b.second;
                  });
        const float32 lo = ordered.front().first;
        const float32 hi = ordered.back().first;
        if (!(hi > lo)) return false;
        std::vector<std::pair<uint32, float32>> targets;
        targets.reserve(ordered.size());
        const float32 step =
            (hi - lo) / static_cast<float32>(ordered.size() - 1);
        for (size_t i = 0; i < ordered.size(); ++i) {
            const float32 value = lo + step * static_cast<float32>(i);
            if (!std::isfinite(value)) return false;
            targets.emplace_back(ordered[i].second, value);
        }
        return controller.ApplyTransformVertices(
            [&](uint32 index, const Vec2& uv) {
                for (const auto& entry : targets) {
                    if (entry.first == index)
                        return UvLayoutDetail::WithAxis(uv, axis, entry.second);
                }
                return uv;
            });
    }

    /// Straightens unpinned affected vertices onto their mean coordinate along
    /// @p axis.
    inline bool StraightenUvSelection(UvSelectionController& controller,
                                      UvAlignAxis axis) {
        std::vector<uint32> vertices;
        if (!UvLayoutDetail::CollectUnpinned(controller, vertices)) return false;
        if (vertices.size() < 2) return false;
        const UvDocument& doc = controller.Document();
        double sum = 0.0;
        for (uint32 index : vertices) {
            const float32 value =
                UvLayoutDetail::AxisValue(doc.uvs[index], axis);
            if (!std::isfinite(value)) return false;
            sum += static_cast<double>(value);
        }
        const float32 mean =
            static_cast<float32>(sum / static_cast<double>(vertices.size()));
        if (!std::isfinite(mean)) return false;
        return controller.ApplyTransform([&](const Vec2& uv) {
            return UvLayoutDetail::WithAxis(uv, axis, mean);
        });
    }

    /// Mirrors unpinned affected vertices across the affected bounds center.
    inline bool FlipUvSelection(UvSelectionController& controller,
                                bool horizontal) {
        std::vector<uint32> vertices;
        if (!UvLayoutDetail::CollectUnpinned(controller, vertices)) return false;
        const UvDocument& doc = controller.Document();
        float32 minU = 0.0f, maxU = 0.0f, minV = 0.0f, maxV = 0.0f;
        if (!UvLayoutDetail::Bounds(doc, vertices, minU, maxU, minV, maxV))
            return false;
        const float32 center = horizontal ? (minU + maxU) * 0.5f
                                          : (minV + maxV) * 0.5f;
        if (!std::isfinite(center)) return false;
        return controller.ApplyTransform([&](const Vec2& uv) {
            return horizontal ? Vec2(2.0f * center - uv.x, uv.y)
                              : Vec2(uv.x, 2.0f * center - uv.y);
        });
    }

    /// Rotates unpinned affected vertices by 90-degree steps around the
    /// affected bounds center. @p quarterTurns is reduced modulo 4; a multiple
    /// of four is rejected as a no-op.
    inline bool RotateUvSelection90(UvSelectionController& controller,
                                    int32 quarterTurns) {
        int32 turns = quarterTurns % 4;
        if (turns < 0) turns += 4;
        if (turns == 0) return false;
        std::vector<uint32> vertices;
        if (!UvLayoutDetail::CollectUnpinned(controller, vertices)) return false;
        const UvDocument& doc = controller.Document();
        float32 minU = 0.0f, maxU = 0.0f, minV = 0.0f, maxV = 0.0f;
        if (!UvLayoutDetail::Bounds(doc, vertices, minU, maxU, minV, maxV))
            return false;
        const Vec2 center((minU + maxU) * 0.5f, (minV + maxV) * 0.5f);
        if (!IsFiniteUv(center)) return false;
        return controller.ApplyTransform([&](const Vec2& uv) {
            float32 dx = uv.x - center.x;
            float32 dy = uv.y - center.y;
            for (int32 t = 0; t < turns; ++t) {
                const float32 nx = -dy;
                const float32 ny = dx;
                dx = nx;
                dy = ny;
            }
            return Vec2(center.x + dx, center.y + dy);
        });
    }

} // namespace Engine

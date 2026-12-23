#pragma once

/**
 * @file EditorCanvas2D.h
 * @brief Shared 2D interaction canvas kernel (9.404).
 *
 * Pure logic (no ImGui, no GL) shared by the UV editor, the material graph
 * and the animation timeline: pan/zoom mapping between screen pixels and world
 * units, DPI handling, adaptive grid/ruler ticks, marquee rectangles and
 * nearest-point hit testing. Every mutator validates its input and rejects
 * non-finite values instead of storing them.
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Engine {

    struct Canvas2DRect {
        Vec2 min{0.0f, 0.0f};
        Vec2 max{0.0f, 0.0f};

        static Canvas2DRect FromCorners(const Vec2& a, const Vec2& b) {
            Canvas2DRect rect;
            rect.min = Vec2((std::min)(a.x, b.x), (std::min)(a.y, b.y));
            rect.max = Vec2((std::max)(a.x, b.x), (std::max)(a.y, b.y));
            return rect;
        }
        float32 Width() const { return max.x - min.x; }
        float32 Height() const { return max.y - min.y; }
        bool IsEmpty() const { return Width() <= 0.0f || Height() <= 0.0f; }
        bool Contains(const Vec2& p) const {
            return p.x >= min.x && p.x <= max.x && p.y >= min.y && p.y <= max.y;
        }
        bool IsFinite() const {
            return std::isfinite(min.x) && std::isfinite(min.y) &&
                   std::isfinite(max.x) && std::isfinite(max.y);
        }
    };

    class Canvas2DView {
    public:
        static constexpr float32 kMinZoom = 0.01f;
        static constexpr float32 kMaxZoom = 1000.0f;

        // ── Pan / zoom / DPI ──
        bool SetPan(const Vec2& pan) {
            if (!std::isfinite(pan.x) || !std::isfinite(pan.y)) return false;
            m_Pan = pan;
            return true;
        }
        bool PanBy(const Vec2& screenDelta) {
            return SetPan(Vec2(m_Pan.x + screenDelta.x,
                               m_Pan.y + screenDelta.y));
        }
        const Vec2& GetPan() const { return m_Pan; }

        bool SetZoom(float32 zoom) {
            if (!std::isfinite(zoom)) return false;
            m_Zoom = (std::max)(kMinZoom, (std::min)(kMaxZoom, zoom));
            return true;
        }
        float32 GetZoom() const { return m_Zoom; }

        bool SetDpiScale(float32 scale) {
            if (!std::isfinite(scale) || scale <= 0.0f) return false;
            m_DpiScale = scale;
            return true;
        }
        float32 GetDpiScale() const { return m_DpiScale; }

        float32 ScreenScale() const { return m_Zoom * m_DpiScale; }

        Vec2 ScreenToWorld(const Vec2& screen) const {
            const float32 scale = ScreenScale();
            return Vec2((screen.x - m_Pan.x) / scale,
                        (screen.y - m_Pan.y) / scale);
        }
        Vec2 WorldToScreen(const Vec2& world) const {
            const float32 scale = ScreenScale();
            return Vec2(world.x * scale + m_Pan.x, world.y * scale + m_Pan.y);
        }

        /// Zooms by @p factor while keeping the world point under
        /// @p screenPivot fixed (standard cursor-centred zoom).
        bool ZoomAt(const Vec2& screenPivot, float32 factor) {
            if (!std::isfinite(factor) || factor <= 0.0f ||
                !std::isfinite(screenPivot.x) ||
                !std::isfinite(screenPivot.y))
                return false;
            const Vec2 world = ScreenToWorld(screenPivot);
            if (!SetZoom(m_Zoom * factor)) return false;
            m_Pan = Vec2(screenPivot.x - world.x * ScreenScale(),
                         screenPivot.y - world.y * ScreenScale());
            return true;
        }

        // ── Grid / ruler ──
        /// World-space grid spacing that keeps lines at least @p minPixels
        /// apart on screen: the smallest 1/2/5 power-of-ten step satisfying
        /// the bound.
        float32 GridSpacing(float32 minPixels = 12.0f) const {
            if (!std::isfinite(minPixels) || minPixels <= 0.0f) return 1.0f;
            const float32 minWorld = minPixels / ScreenScale();
            float32 step = std::pow(10.0f, std::floor(std::log10(minWorld)));
            for (float32 base : {1.0f, 2.0f, 5.0f}) {
                if (step * base >= minWorld) return step * base;
            }
            return step * 10.0f;
        }

        /// World coordinates of the grid lines inside [worldMin, worldMax].
        std::vector<float32> GridLinesInWorld(float32 worldMin,
                                              float32 worldMax,
                                              float32 minPixels = 12.0f) const {
            std::vector<float32> lines;
            if (!std::isfinite(worldMin) || !std::isfinite(worldMax) ||
                worldMax <= worldMin)
                return lines;
            const float32 spacing = GridSpacing(minPixels);
            const float32 first = std::ceil(worldMin / spacing) * spacing;
            for (float32 line = first; line <= worldMax; line += spacing) {
                lines.push_back(line);
            }
            return lines;
        }

        // ── Marquee / hit test ──
        static Canvas2DRect Marquee(const Vec2& start, const Vec2& current) {
            return Canvas2DRect::FromCorners(start, current);
        }

        /// Index of the nearest point within @p radius (screen space), or -1.
        /// Ties keep the first point.
        static int32 HitTestNearest(const std::vector<Vec2>& points,
                                    const Vec2& query, float32 radius) {
            if (!std::isfinite(query.x) || !std::isfinite(query.y) ||
                !std::isfinite(radius) || radius < 0.0f)
                return -1;
            int32 best = -1;
            float32 bestDistanceSq = radius * radius;
            for (size_t i = 0; i < points.size(); ++i) {
                const float32 dx = points[i].x - query.x;
                const float32 dy = points[i].y - query.y;
                const float32 distanceSq = dx * dx + dy * dy;
                if (distanceSq > bestDistanceSq) continue;
                if (best >= 0 && distanceSq >= bestDistanceSq) continue;
                best = static_cast<int32>(i);
                bestDistanceSq = distanceSq;
            }
            return best;
        }

    private:
        Vec2 m_Pan{0.0f, 0.0f};
        float32 m_Zoom = 1.0f;
        float32 m_DpiScale = 1.0f;
    };

} // namespace Engine

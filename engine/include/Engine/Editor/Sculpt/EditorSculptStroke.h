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
        if (radius <= 0.0f) return false;
        for (SculptVertex& v : mesh.vertices) {
            if (Vec3::Length(v.position - center) <= radius)
                v.mask = (std::max)(0.0f, (std::min)(1.0f, value));
        }
        return true;
    }

    inline bool ClearSculptMask(EditorSculptMesh& mesh) {
        for (SculptVertex& v : mesh.vertices) v.mask = 0.0f;
        return true;
    }

} // namespace Sculpt
} // namespace Engine

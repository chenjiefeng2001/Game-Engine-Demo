#pragma once

/**
 * @file ViewportSelectionMask.h
 * @brief v1.33 pure screen-space mask math for native region picking.
 *
 * The masks are deliberately independent of GL/scene state so the lasso/circle
 * predicates can be unit-tested without a render context. Coordinates are
 * canonical top-left framebuffer pixels, matching the region readback conversion
 * performed by EngineHost.
 */

#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <string>
#include <vector>

namespace EngineHostBridge {

namespace ViewportSelectionMask {

enum class Kind : int32_t {
    Box = 0,
    Circle = 2,
    Polygon = 3
};

struct Shape {
    Kind kind = Kind::Box;
    float minX = 0.0f;
    float minY = 0.0f;
    float maxX = 0.0f;
    float maxY = 0.0f;
    float centerX = 0.0f;
    float centerY = 0.0f;
    float radius = 0.0f;
    /// Flattened x0,y0,x1,y1,... (polygon only).
    const float* points = nullptr;
    size_t pointCount = 0;
};

inline bool PointInPolygon(const float* points, size_t pointCount,
                           float x, float y) noexcept {
    if (!points || pointCount < 3) return false;
    bool inside = false;
    size_t j = pointCount - 1;
    for (size_t i = 0; i < pointCount; ++i) {
        const float xi = points[i * 2];
        const float yi = points[i * 2 + 1];
        const float xj = points[j * 2];
        const float yj = points[j * 2 + 1];
        const bool crosses = ((yi > y) != (yj > y)) &&
            (x < (xj - xi) * (y - yi) / (yj - yi) + xi);
        if (crosses) inside = !inside;
        j = i;
    }
    return inside;
}

inline bool Contains(const Shape& shape, float x, float y) noexcept {
    switch (shape.kind) {
    case Kind::Circle: {
        const float dx = x - shape.centerX;
        const float dy = y - shape.centerY;
        return dx * dx + dy * dy <= shape.radius * shape.radius;
    }
    case Kind::Polygon:
        return PointInPolygon(shape.points, shape.pointCount, x, y);
    case Kind::Box:
    default:
        return x >= shape.minX && x <= shape.maxX &&
               y >= shape.minY && y <= shape.maxY;
    }
}

/// Parses the v1.33 polygon wire format `x,y;x,y;...`.
/// Returns false with a human-readable reason for malformed/out-of-range input.
/// A repeated closing point is accepted; fewer than three points is rejected.
inline bool ParsePolygon(const char* text, std::vector<float>& out,
                         std::string* error) {
    out.clear();
    if (!text || *text == '\0') {
        if (error) *error = "empty polygon outline";
        return false;
    }

    const char* cursor = text;
    while (*cursor != '\0') {
        while (*cursor == ';' || *cursor == ' ' || *cursor == '\t' ||
               *cursor == '\r' || *cursor == '\n') {
            ++cursor;
        }
        if (*cursor == '\0') break;

        char* endX = nullptr;
        const float x = std::strtof(cursor, &endX);
        if (endX == cursor || !std::isfinite(x)) {
            if (error) *error = "polygon point is not a finite x value";
            out.clear();
            return false;
        }
        cursor = endX;
        while (*cursor == ' ' || *cursor == '\t') ++cursor;
        if (*cursor != ',') {
            if (error) *error = "polygon point is missing its comma";
            out.clear();
            return false;
        }
        ++cursor;
        while (*cursor == ' ' || *cursor == '\t') ++cursor;

        char* endY = nullptr;
        const float y = std::strtof(cursor, &endY);
        if (endY == cursor || !std::isfinite(y)) {
            if (error) *error = "polygon point is not a finite y value";
            out.clear();
            return false;
        }
        cursor = endY;

        if (out.size() / 2 >= 256) {
            if (error) *error = "polygon outline exceeds 256 points";
            out.clear();
            return false;
        }
        out.push_back(x);
        out.push_back(y);

        while (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' ||
               *cursor == '\n') {
            ++cursor;
        }
        if (*cursor == ';') {
            ++cursor;
        } else if (*cursor != '\0') {
            if (error) *error = "polygon outline has trailing garbage";
            out.clear();
            return false;
        }
    }

    if (out.size() < 6) {
        if (error) *error = "polygon outline needs at least three points";
        out.clear();
        return false;
    }
    if (out.size() / 2 > 256) {
        if (error) *error = "polygon outline exceeds 256 points";
        out.clear();
        return false;
    }
    return true;
}

} // namespace ViewportSelectionMask
} // namespace EngineHostBridge

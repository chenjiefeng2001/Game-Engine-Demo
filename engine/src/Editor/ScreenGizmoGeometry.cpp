#include "Engine/Editor/ScreenGizmoGeometry.h"
#include "Engine/Rendering/DebugDraw/DebugDraw.h"

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Engine {
namespace Editor {

namespace {

const glm::vec3 kFallbackX{1.0f, 0.0f, 0.0f};
const glm::vec3 kFallbackY{0.0f, -1.0f, 0.0f};
const glm::vec3 kFallbackZ{-0.62f, 0.62f, 0.0f};

// Palette. The alpha of each pass is decided by MakeSegment, so the
// "visible == opaque" / "occluded == translucent" contract cannot drift.
const Vec4 kAxisColor[3] = {
    Vec4(0.94f, 0.28f, 0.28f, 1.0f),
    Vec4(0.32f, 0.88f, 0.48f, 1.0f),
    Vec4(0.28f, 0.52f, 1.0f, 1.0f),
};
const Vec4 kCenterColor{1.0f, 0.72f, 0.18f, 1.0f};
const Vec4 kHoverColor{1.0f, 0.86f, 0.22f, 1.0f};
const Vec4 kPlaneColor{0.82f, 0.86f, 0.94f, 1.0f};

bool Finite(float32 v) { return std::isfinite(v); }

Vec3 ToEngine(const glm::vec3& v) { return Vec3(v.x, v.y, v.z); }

/// Same RGB, forced opaque for the depth pass and translucent for the ghost.
ScreenGizmoSegment MakeSegment(const Vec3& from, const Vec3& to,
                               const Vec4& rgb) {
    ScreenGizmoSegment segment;
    segment.from = from;
    segment.to = to;
    segment.visibleColor = Vec4(rgb.x, rgb.y, rgb.z, 1.0f);
    segment.occludedColor =
        Vec4(rgb.x, rgb.y, rgb.z, kScreenGizmoOccludedAlpha);
    return segment;
}

/// Distance from `point` to segment [a, b] in pixels.
float32 DistanceToSegment(const Vec2& point, const Vec2& a, const Vec2& b) {
    const Vec2 ab = b - a;
    const float32 lengthSquared = Vec2::LengthSq(ab);
    if (lengthSquared <= 1e-6f) return Vec2::Distance(point, a);
    const float32 t = std::clamp(Vec2::Dot(point - a, ab) / lengthSquared,
                                 0.0f, 1.0f);
    return Vec2::Distance(point, a + ab * t);
}

/// Pixel -> world on the fixed pivot plane, using an already inverted
/// view-projection (the plane normal is the camera forward, so the plane is
/// always face-on and the intersection can never be degenerate in practice).
bool UnprojectWithInverse(const glm::mat4& inverse,
                          const glm::vec3& planePoint,
                          const glm::vec3& planeNormal, float32 pixelX,
                          float32 pixelY, float32 width, float32 height,
                          glm::vec3* out) {
    if (!out || !Finite(pixelX) || !Finite(pixelY)) return false;
    const float ndcX = (pixelX / width) * 2.0f - 1.0f;
    const float ndcY = 1.0f - (pixelY / height) * 2.0f;
    const glm::vec4 nearPoint = inverse * glm::vec4(ndcX, ndcY, -1.0f, 1.0f);
    const glm::vec4 farPoint = inverse * glm::vec4(ndcX, ndcY, 1.0f, 1.0f);
    if (std::fabs(nearPoint.w) < 1e-9f || std::fabs(farPoint.w) < 1e-9f) {
        return false;
    }
    const glm::vec3 origin = glm::vec3(nearPoint) / nearPoint.w;
    const glm::vec3 direction =
        glm::vec3(farPoint) / farPoint.w - origin;
    const float directionLength = glm::length(direction);
    if (!std::isfinite(directionLength) || directionLength < 1e-9f) {
        return false;
    }
    const glm::vec3 unit = direction / directionLength;
    const float denominator = glm::dot(unit, planeNormal);
    if (!std::isfinite(denominator) || std::fabs(denominator) < 1e-9f) {
        return false;
    }
    const float t = glm::dot(planePoint - origin, planeNormal) / denominator;
    if (!std::isfinite(t)) return false;
    const glm::vec3 hit = origin + unit * t;
    if (!std::isfinite(hit.x) || !std::isfinite(hit.y) || !std::isfinite(hit.z)) {
        return false;
    }
    *out = hit;
    return true;
}

} // namespace

float32 ScreenGizmoPixelSize(float32 viewportWidth, float32 viewportHeight) {
    const float32 smaller = std::min(viewportWidth, viewportHeight);
    if (!Finite(smaller) || smaller <= 0.0f) return 0.0f;
    return std::clamp(smaller * kScreenGizmoSizeFactor,
                      kScreenGizmoMinPixels, kScreenGizmoMaxPixels);
}

bool ProjectScreenGizmoPoint(const Mat4& viewProjection, const Vec3& world,
                             float32 width, float32 height, Vec2* out) {
    if (!out || !Finite(width) || !Finite(height) || width < 1.0f ||
        height < 1.0f || !Finite(world.x) || !Finite(world.y) ||
        !Finite(world.z)) {
        return false;
    }
    const float32 clipX = viewProjection.data[0] * world.x +
                          viewProjection.data[4] * world.y +
                          viewProjection.data[8] * world.z +
                          viewProjection.data[12];
    const float32 clipY = viewProjection.data[1] * world.x +
                          viewProjection.data[5] * world.y +
                          viewProjection.data[9] * world.z +
                          viewProjection.data[13];
    const float32 clipW = viewProjection.data[3] * world.x +
                          viewProjection.data[7] * world.y +
                          viewProjection.data[11] * world.z +
                          viewProjection.data[15];
    if (!Finite(clipW) || clipW <= 0.0001f) return false;
    const float32 ndcX = clipX / clipW;
    const float32 ndcY = clipY / clipW;
    if (!Finite(ndcX) || !Finite(ndcY)) return false;
    out->x = (ndcX * 0.5f + 0.5f) * width;
    out->y = (1.0f - (ndcY * 0.5f + 0.5f)) * height;
    return Finite(out->x) && Finite(out->y);
}

bool UnprojectScreenGizmoPoint(const Mat4& viewProjection,
                               const Vec3& planePoint, const Vec3& planeNormal,
                               const Vec2& pixel, float32 width,
                               float32 height, Vec3* out) {
    if (width < 1.0f || height < 1.0f) return false;
    glm::mat4 matrix;
    std::memcpy(glm::value_ptr(matrix), viewProjection.data, sizeof(float) * 16);
    const glm::mat4 inverse = glm::inverse(matrix);
    glm::vec3 world;
    if (!UnprojectWithInverse(inverse, glm::vec3(planePoint.x, planePoint.y,
                                                 planePoint.z),
                              glm::vec3(planeNormal.x, planeNormal.y,
                                        planeNormal.z),
                              pixel.x, pixel.y, width, height, &world)) {
        return false;
    }
    *out = ToEngine(world);
    return true;
}

bool BuildScreenGizmoFrame(const ScreenGizmoCamera& camera, const Vec3& pivot,
                           const Vec2* hover, ScreenGizmoFrame* out) {
    if (!out) return false;
    out->visible.clear();
    out->occluded.clear();
    out->hoveredAxis = -1;
    out->centerHovered = false;
    out->axisVisible[0] = out->axisVisible[1] = out->axisVisible[2] = false;

    const float32 width = camera.viewportWidth;
    const float32 height = camera.viewportHeight;
    const float32 size = ScreenGizmoPixelSize(width, height);
    if (size <= 0.0f) return false;

    glm::vec3 normal{camera.forward.x, camera.forward.y, camera.forward.z};
    const float normalLength = glm::length(normal);
    if (!std::isfinite(normalLength) || normalLength < 1e-6f) {
        normal = glm::vec3(0.0f, 0.0f, -1.0f);
    } else {
        normal = normal / normalLength;
    }

    Vec2 origin;
    if (!ProjectScreenGizmoPoint(camera.viewProjection, pivot, width, height,
                                 &origin)) {
        return false;
    }

    glm::mat4 matrix;
    std::memcpy(glm::value_ptr(matrix), camera.viewProjection.data,
                sizeof(float) * 16);
    const glm::mat4 inverse = glm::inverse(matrix);
    const glm::vec3 planePoint{pivot.x, pivot.y, pivot.z};

    const Vec3 centerWorld = pivot;
    const auto resolve = [&](const Vec2& pixel, Vec3* world) {
        glm::vec3 resolved;
        if (!UnprojectWithInverse(inverse, planePoint, normal, pixel.x,
                                  pixel.y, width, height, &resolved)) {
            return false;
        }
        *world = ToEngine(resolved);
        return true;
    };

    // Axis directions are the *projected* world axes: exactly the rule the
    // managed hit test uses (TransformGizmoMath::TryBuildAxes).
    const glm::vec3 worldAxes[3] = {
        glm::vec3(1.0f, 0.0f, 0.0f),
        glm::vec3(0.0f, 1.0f, 0.0f),
        glm::vec3(0.0f, 0.0f, 1.0f),
    };
    const glm::vec3 fallbacks[3] = {kFallbackX, kFallbackY, kFallbackZ};
    Vec2 directions[3];
    for (int32 axis = 0; axis < 3; ++axis) {
        Vec2 projected;
        const glm::vec3 probe = planePoint + worldAxes[axis];
        const bool projectedOk = ProjectScreenGizmoPoint(
            camera.viewProjection, ToEngine(probe), width, height, &projected);
        const glm::vec2 delta = projectedOk
                                    ? glm::vec2(projected.x - origin.x,
                                                projected.y - origin.y)
                                    : glm::vec2(0.0f, 0.0f);
        const float length = glm::length(delta);
        if (projectedOk && length >= kScreenGizmoMinimumAxisPixels) {
            directions[axis] = Vec2(delta.x / length, delta.y / length);
            out->axisVisible[axis] = true;
        } else {
            directions[axis] = Vec2(fallbacks[axis].x, fallbacks[axis].y);
            out->axisVisible[axis] = false;
        }
    }

    const Vec2 tips[3] = {
        origin + directions[0] * size,
        origin + directions[1] * size,
        origin + directions[2] * size,
    };

    Vec4 colors[3] = {kAxisColor[0], kAxisColor[1], kAxisColor[2]};
    if (hover) {
        if (Vec2::Distance(*hover, origin) <= kScreenGizmoHoverRadiusPixels) {
            out->centerHovered = true;
        } else {
            int32 nearest = -1;
            float32 best = kScreenGizmoHoverRadiusPixels;
            for (int32 axis = 0; axis < 3; ++axis) {
                if (!out->axisVisible[axis]) continue;
                const float32 distance =
                    DistanceToSegment(*hover, origin, tips[axis]);
                if (distance >= best) continue;
                best = distance;
                nearest = axis;
            }
            if (nearest >= 0) {
                colors[nearest] = kHoverColor;
                out->hoveredAxis = nearest;
            }
        }
    }

    out->origin = origin;
    out->pixelSize = size;
    out->pivot = pivot;
    out->forward = ToEngine(normal);
    for (int32 axis = 0; axis < 3; ++axis) {
        out->tips[axis] = tips[axis];
        Vec3 world{};
        if (out->axisVisible[axis] && resolve(tips[axis], &world)) {
            out->tipWorld[axis] = world;
        }
    }

    const auto pushSegment = [&](const Vec2& fromPixel, const Vec2& toPixel,
                                 const Vec4& color) {
        // The origin always resolves to the pivot itself; every other endpoint
        // is intersected with the pivot plane so the handle stays pixel-exact.
        const bool fromIsOrigin = Vec2::Distance(fromPixel, origin) <= 1.0f;
        const bool toIsOrigin = Vec2::Distance(toPixel, origin) <= 1.0f;
        Vec3 from;
        Vec3 to;
        if (!(fromIsOrigin ? (from = centerWorld, true)
                           : resolve(fromPixel, &from))) {
            return;
        }
        if (!(toIsOrigin ? (to = centerWorld, true)
                         : resolve(toPixel, &to))) {
            return;
        }
        out->visible.push_back(MakeSegment(from, to, color));
        out->occluded.push_back(MakeSegment(from, to, color));
    };

    for (int32 axis = 0; axis < 3; ++axis) {
        if (!out->axisVisible[axis]) continue;
        pushSegment(origin, tips[axis], colors[axis]);

        // Arrow head: two barbs 11 px back with a 5 px half width, plus the
        // base line. All authored in pixels, then placed on the pivot plane.
        const Vec2 direction = directions[axis];
        const Vec2 arrowNormal{-direction.y, direction.x};
        const Vec2 base = tips[axis] - direction * 11.0f;
        const Vec2 a = base - arrowNormal * 5.0f;
        const Vec2 b = base + arrowNormal * 5.0f;
        pushSegment(tips[axis], a, colors[axis]);
        pushSegment(tips[axis], b, colors[axis]);
        pushSegment(a, b, colors[axis]);
    }

    // Plane handles: the two quads the screen-space renderer used to draw.
    const float32 planeOffset = size * 0.34f;
    const Vec2 xEdge = origin + directions[0] * planeOffset;
    const Vec2 xy =
        origin + directions[0] * planeOffset + directions[1] * planeOffset;
    const Vec2 xz =
        origin + directions[0] * planeOffset + directions[2] * planeOffset;
    pushSegment(origin, xEdge, kPlaneColor);
    pushSegment(xEdge, xy, kPlaneColor);
    pushSegment(origin, xz, kPlaneColor);
    pushSegment(xEdge, xz, kPlaneColor);

    // Core square, 4 px half extents in pixel space.
    const float32 core = 4.0f;
    const Vec2 c0{origin.x - core, origin.y - core};
    const Vec2 c1{origin.x + core, origin.y - core};
    const Vec2 c2{origin.x + core, origin.y + core};
    const Vec2 c3{origin.x - core, origin.y + core};
    pushSegment(c0, c1, kCenterColor);
    pushSegment(c1, c2, kCenterColor);
    pushSegment(c2, c3, kCenterColor);
    pushSegment(c3, c0, kCenterColor);

    return !out->visible.empty();
}

ScreenGizmoPassStats SubmitScreenGizmoFrame(
    Rendering::DebugDraw::DebugDraw& draw, const ScreenGizmoFrame& frame) {
    ScreenGizmoPassStats stats;
    for (const auto& segment : frame.visible) {
        if (draw.Line(segment.from, segment.to, segment.visibleColor, 0.0f,
                      true) == Rendering::DebugDraw::Status::Ok) {
            ++stats.visibleLines;
        }
    }
    for (const auto& segment : frame.occluded) {
        if (draw.Line(segment.from, segment.to, segment.occludedColor, 0.0f,
                      false) == Rendering::DebugDraw::Status::Ok) {
            ++stats.occludedLines;
        }
    }
    return stats;
}

} // namespace Editor
} // namespace Engine

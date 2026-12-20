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

void ScreenGizmoViewBasis(const Vec3& forward, Vec3* axisX, Vec3* axisY,
                          Vec3* axisZ) {
    glm::vec3 f(forward.x, forward.y, forward.z);
    if (!Finite(f.x) || !Finite(f.y) || !Finite(f.z) ||
        glm::length(f) < 1e-5f) {
        f = glm::vec3(0.0f, 0.0f, -1.0f);
    } else {
        f = glm::normalize(f);
    }
    glm::vec3 right = glm::cross(f, glm::vec3(0.0f, 1.0f, 0.0f));
    if (glm::length(right) < 1e-4f) {
        right = glm::vec3(1.0f, 0.0f, 0.0f);
    } else {
        right = glm::normalize(right);
    }
    const glm::vec3 up = glm::normalize(glm::cross(right, f));
    if (axisX) *axisX = ToEngine(right);
    if (axisY) *axisY = ToEngine(up);
    if (axisZ) *axisZ = ToEngine(f);
}

Vec3 ScreenGizmoSelectionPivot(const Vec3* positions, size_t count,
                               bool primaryOnly) {
    if (!positions || count == 0) return Vec3{0.0f, 0.0f, 0.0f};
    if (primaryOnly) return positions[0];
    glm::vec3 sum(0.0f);
    for (size_t index = 0; index < count; ++index) {
        sum += glm::vec3(positions[index].x, positions[index].y,
                         positions[index].z);
    }
    return ToEngine(sum / static_cast<float32>(count));
}

void GridPlaneAxes(int32_t plane, int32_t* uAxis, int32_t* vAxis) {
    switch (plane) {
        case 1: // XY
            if (uAxis) *uAxis = 0;
            if (vAxis) *vAxis = 1;
            break;
        case 2: // YZ
            if (uAxis) *uAxis = 1;
            if (vAxis) *vAxis = 2;
            break;
        default: // XZ
            if (uAxis) *uAxis = 0;
            if (vAxis) *vAxis = 2;
            break;
    }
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
        glm::vec3(camera.axisX.x, camera.axisX.y, camera.axisX.z),
        glm::vec3(camera.axisY.x, camera.axisY.y, camera.axisY.z),
        glm::vec3(camera.axisZ.x, camera.axisZ.y, camera.axisZ.z),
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
    // Rings/boxes are authored in world space: intersecting every sample with
    // the pivot plane would flatten a ring into a line.
    const auto pushWorldSegment = [&](const glm::vec3& from, const glm::vec3& to,
                                      const Vec4& color) {
        out->visible.push_back(MakeSegment(ToEngine(from), ToEngine(to), color));
        out->occluded.push_back(MakeSegment(ToEngine(from), ToEngine(to), color));
    };

    // Rotate: three axis rings around the pivot. Screen-rotate is the centre
    // handle; the rings are the per-axis affordance.
    if (camera.tool == 2) {
        for (int32 axis = 0; axis < 3; ++axis) {
            if (!out->axisVisible[axis]) continue;
            const float32 reach = Vec3::Length(out->tipWorld[axis] - pivot);
            if (!(reach > 1e-4f)) continue;
            glm::vec3 axisDir = worldAxes[axis];
            const float32 axisLength = glm::length(axisDir);
            if (!std::isfinite(axisLength) || axisLength < 1e-5f) continue;
            axisDir /= axisLength;
            const glm::vec3 helper =
                std::fabs(axisDir.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f)
                                            : glm::vec3(1.0f, 0.0f, 0.0f);
            const glm::vec3 u = glm::normalize(glm::cross(axisDir, helper));
            const glm::vec3 v = glm::cross(axisDir, u);
            const float32 ringRadius = reach * 0.72f;
            constexpr int32 kSteps = 48;
            glm::vec3 previous{};
            for (int32 step = 0; step <= kSteps; ++step) {
                const float32 angle = static_cast<float32>(step) /
                                      static_cast<float32>(kSteps) * 6.2831853f;
                const glm::vec3 point = planePoint + u * (std::cos(angle) * ringRadius) +
                                        v * (std::sin(angle) * ringRadius);
                if (step > 0) pushWorldSegment(previous, point, colors[axis]);
                previous = point;
            }
        }
    }

    for (int32 axis = 0; axis < 3; ++axis) {
        if (!out->axisVisible[axis]) continue;
        pushSegment(origin, tips[axis], colors[axis]);

        // Rotate shows rings only; move/scale keep the arrow handle body.
        if (camera.tool == 2) continue;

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

        // Scale: a box cap at each visible axis tip (screen-size exact).
        if (camera.tool == 3) {
            const Vec2 squareNormal = arrowNormal;
            const Vec2 boxCenter = tips[axis];
            constexpr float32 kHalf = 5.0f;
            const Vec2 s0 = boxCenter - direction * kHalf - squareNormal * kHalf;
            const Vec2 s1 = boxCenter + direction * kHalf - squareNormal * kHalf;
            const Vec2 s2 = boxCenter + direction * kHalf + squareNormal * kHalf;
            const Vec2 s3 = boxCenter - direction * kHalf + squareNormal * kHalf;
            pushSegment(s0, s1, colors[axis]);
            pushSegment(s1, s2, colors[axis]);
            pushSegment(s2, s3, colors[axis]);
            pushSegment(s3, s0, colors[axis]);
        }
    }

    // Plane handles are a translate affordance; rotate/scale must not show a
    // quad that the managed hit test cannot use in those modes.
    if (camera.tool == 1) {
        const float32 planeOffset = size * 0.34f;
        const Vec2 xEdge = origin + directions[0] * planeOffset;
        const Vec2 xy =
            origin + directions[0] * planeOffset + directions[1] * planeOffset;
        const Vec2 xz =
            origin + directions[0] * planeOffset + directions[2] * planeOffset;
        const Vec2 yEdge = origin + directions[1] * planeOffset;
        const Vec2 yz =
            origin + directions[1] * planeOffset + directions[2] * planeOffset;
        pushSegment(origin, xEdge, kPlaneColor);
        pushSegment(xEdge, xy, kPlaneColor);
        pushSegment(origin, xz, kPlaneColor);
        pushSegment(xEdge, xz, kPlaneColor);
        pushSegment(origin, yEdge, kPlaneColor);
        pushSegment(yEdge, yz, kPlaneColor);
    }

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

bool AppendScreenGizmoCustomGeometry(const ScreenGizmoCamera& camera,
                                     const Vec3& fallbackPivot,
                                     const ScreenGizmoCustomGizmo& custom,
                                     ScreenGizmoFrame* out) {
    if (!out || !custom.enabled || custom.segments.empty()) return false;
    const float32 width = camera.viewportWidth;
    const float32 height = camera.viewportHeight;
    const float32 size = ScreenGizmoPixelSize(width, height);
    if (size <= 0.0f) return false;
    const Vec3 pivot = custom.hasPivot ? custom.pivot : fallbackPivot;
    Vec2 origin;
    if (!ProjectScreenGizmoPoint(camera.viewProjection, pivot, width, height,
                                 &origin)) {
        return false;
    }
    Vec3 rightPoint;
    Vec3 upPoint;
    if (!UnprojectScreenGizmoPoint(camera.viewProjection, pivot, camera.forward,
                                   Vec2(origin.x + size, origin.y), width,
                                   height, &rightPoint) ||
        !UnprojectScreenGizmoPoint(camera.viewProjection, pivot, camera.forward,
                                   Vec2(origin.x, origin.y - size), width,
                                   height, &upPoint)) {
        return false;
    }
    const Vec3 worldRight = rightPoint - pivot;
    const Vec3 worldUp = upPoint - pivot;
    const float32 lenRight = Vec3::Length(worldRight);
    const float32 lenUp = Vec3::Length(worldUp);
    if (!std::isfinite(lenRight) || !std::isfinite(lenUp) ||
        (lenRight < 1e-6f && lenUp < 1e-6f)) {
        return false;
    }
    Vec3 forward = camera.forward;
    const float32 forwardLen = Vec3::Length(forward);
    if (!std::isfinite(forwardLen) || forwardLen < 1e-6f) {
        forward = Vec3{0.0f, 0.0f, -1.0f};
    } else {
        forward = forward * (1.0f / forwardLen);
    }
    const Vec3 worldForward = forward * ((lenRight + lenUp) * 0.5f);
    if (out->visible.empty() && out->occluded.empty()) {
        out->origin = origin;
        out->pixelSize = size;
        out->pivot = pivot;
        out->forward = forward;
        out->hoveredAxis = -1;
        out->centerHovered = false;
    }
    const auto resolveLocal = [&](const Vec3& local) {
        return pivot + worldRight * local.x + worldUp * local.y +
               worldForward * local.z;
    };
    uint32 appended = 0;
    for (const ScreenGizmoCustomSegment& segment : custom.segments) {
        if (!std::isfinite(segment.from.x) || !std::isfinite(segment.from.y) ||
            !std::isfinite(segment.from.z) || !std::isfinite(segment.to.x) ||
            !std::isfinite(segment.to.y) || !std::isfinite(segment.to.z) ||
            !std::isfinite(segment.color.x) || !std::isfinite(segment.color.y) ||
            !std::isfinite(segment.color.z)) {
            continue;
        }
        const Vec3 from = resolveLocal(segment.from);
        const Vec3 to = resolveLocal(segment.to);
        Vec4 color = segment.color;
        if (custom.activeId >= 0 && segment.id == custom.activeId) {
            color = Vec4{1.0f, 0.85f, 0.25f, 1.0f};
        }
        out->visible.push_back(MakeSegment(from, to, color));
        out->occluded.push_back(MakeSegment(from, to, color));
        ++appended;
    }
    return appended > 0;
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

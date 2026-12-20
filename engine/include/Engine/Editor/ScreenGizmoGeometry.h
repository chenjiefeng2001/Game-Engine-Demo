#pragma once

/**
 * @file ScreenGizmoGeometry.h
 * @brief Depth-aware selection gizmo geometry (M2.2).
 *
 * The gizmo used to be drawn through a screen-space orthographic view with
 * depth testing disabled, i.e. it was a flat 2D overlay that could never be
 * hidden by scene geometry. This module keeps the *pixel* rules exactly the
 * same (constant screen-space handle length, 9 px hover radius, hover yellow)
 * but expresses every handle as a world-space segment that lives on the plane
 * through the pivoting selection, perpendicular to the camera forward vector.
 *
 * Consequences:
 *   - the projected handle length is pixel-exact regardless of camera depth;
 *   - the visible pass can be depth-tested against 3D geometry (an occluder in
 *     front of the plane removes the opaque fragment);
 *   - the occluded pass is the same geometry at ~25-30% alpha, drawn without
 *     depth test, so the hidden part reads as a translucent ghost.
 *
 * The geometry is pure math: no GL, no engine state. Both the renderer and the
 * native tests consume the same function, so the visual and the tested
 * convention cannot drift.
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"

#include <vector>

namespace Engine {
namespace Rendering {
namespace DebugDraw {
class DebugDraw;
} // namespace DebugDraw
} // namespace Rendering
} // namespace Engine

namespace Engine {
namespace Editor {

/// One gizmo line in world space with both pass colors resolved.
struct ScreenGizmoSegment {
    Vec3 from{};
    Vec3 to{};
    /// Opaque, depth-tested pass (alpha is always 1.0).
    Vec4 visibleColor{1.0f, 1.0f, 1.0f, 1.0f};
    /// Depth-independent ghost pass (same hue, translucent).
    Vec4 occludedColor{1.0f, 1.0f, 1.0f, 1.0f};
};

struct ScreenGizmoCamera {
    Mat4 viewProjection;
    Vec3 position{};
    /// Normalized camera forward; the gizmo plane normal.
    Vec3 forward{0.0f, 0.0f, -1.0f};
    /// Gizmo basis. World axes by default; the host fills the primary
    /// selection's normalized world basis for Local space / Scale.
    Vec3 axisX{1.0f, 0.0f, 0.0f};
    Vec3 axisY{0.0f, 1.0f, 0.0f};
    Vec3 axisZ{0.0f, 0.0f, 1.0f};
    /// 0 select, 1 move, 2 rotate, 3 scale. Plane handles are move-only.
    int32_t tool = 1;
    float32 viewportWidth = 1.0f;
    float32 viewportHeight = 1.0f;
};

struct ScreenGizmoFrame {
    /// Pivot projected to canonical top-left framebuffer pixels.
    Vec2 origin{};
    /// Handle tips in the same pixel space, matching the managed hit test.
    Vec2 tips[3]{};
    /// Handle tips in world space (the pivot plane). Zero when an axis is
    /// degenerate. This is what makes "world-space gizmo, pixel-constant
    /// length" observable from a test: the pixel length must not change with
    /// camera distance while the world length must.
    Vec3 tipWorld[3]{};
    bool axisVisible[3]{false, false, false};
    float32 pixelSize = 0.0f;
    bool centerHovered = false;
    int32 hoveredAxis = -1;
    Vec3 pivot{};
    Vec3 forward{0.0f, 0.0f, -1.0f};
    std::vector<ScreenGizmoSegment> visible;
    std::vector<ScreenGizmoSegment> occluded;
};

/// v1.65: one custom gizmo segment in normalized handle units relative to the
/// gizmo pivot. x/y lie on the camera-facing plane (1.0 == handle pixel size),
/// z runs along the camera forward axis.
struct ScreenGizmoCustomSegment {
    Vec3 from{};
    Vec3 to{};
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    int32_t id = 0;
};

struct ScreenGizmoCustomGizmo {
    bool enabled = false;
    bool hasPivot = false;
    Vec3 pivot{};
    int32_t activeId = -1;
    std::vector<ScreenGizmoCustomSegment> segments;
};

// Frozen visual constants shared with the managed hit test.
constexpr float32 kScreenGizmoMinPixels = 38.0f;
constexpr float32 kScreenGizmoMaxPixels = 70.0f;
constexpr float32 kScreenGizmoSizeFactor = 0.09f;
constexpr float32 kScreenGizmoHoverRadiusPixels = 9.0f;
constexpr float32 kScreenGizmoMinimumAxisPixels = 6.0f;
constexpr float32 kScreenGizmoOccludedAlpha = 0.27f;

/// clamp(min(w,h) * 0.09, 38, 70) - the handle length in pixels.
float32 ScreenGizmoPixelSize(float32 viewportWidth, float32 viewportHeight);

/// World -> canonical top-left pixels. Returns false when the point is behind
/// the camera or not finite.
bool ProjectScreenGizmoPoint(const Mat4& viewProjection, const Vec3& world,
                             float32 width, float32 height, Vec2* out);

/// Screen point on the plane through `pivot` with normal `planeNormal`,
/// expressed in the same pixel space as `ProjectScreenGizmoPoint`.
bool UnprojectScreenGizmoPoint(const Mat4& viewProjection,
                               const Vec3& planePoint,
                               const Vec3& planeNormal, const Vec2& pixel,
                               float32 width, float32 height, Vec3* out);

/// Builds both passes. `hover` is an optional pointer in canonical top-left
/// framebuffer pixels; when null no axis/core is highlighted.
bool BuildScreenGizmoFrame(const ScreenGizmoCamera& camera, const Vec3& pivot,
                           const Vec2* hover, ScreenGizmoFrame* out);

/// v1.65: appends a custom extension gizmo shape in the same depth-aware
/// two-pass frame as the built-in gizmo. Segment endpoints are normalized
/// handle-space offsets (1 unit = ScreenGizmoPixelSize pixels on the pivot
/// plane). Returns true when at least one segment was appended.
bool AppendScreenGizmoCustomGeometry(const ScreenGizmoCamera& camera,
                                     const Vec3& fallbackPivot,
                                     const ScreenGizmoCustomGizmo& custom,
                                     ScreenGizmoFrame* out);

/// View-orientation basis: X = camera right, Y = camera up, Z = camera
/// forward. Falls back to the world basis when `forward` is degenerate.
void ScreenGizmoViewBasis(const Vec3& forward, Vec3* axisX, Vec3* axisY,
                          Vec3* axisZ);

/// Selection pivot: arithmetic mean of `positions`, or the first (primary)
/// entry when `primaryOnly` is set. Returns zero for an empty selection.
Vec3 ScreenGizmoSelectionPivot(const Vec3* positions, size_t count,
                               bool primaryOnly);

/// Maps a grid plane (0 XZ, 1 XY, 2 YZ) to the two in-plane world axes.
/// Values outside the range fall back to XZ.
void GridPlaneAxes(int32_t plane, int32_t* uAxis, int32_t* vAxis);

struct ScreenGizmoPassStats {
    uint32 visibleLines = 0;
    uint32 occludedLines = 0;
    /// Fractional alpha used by the ghost pass (25-30%).
    float32 occludedAlpha = kScreenGizmoOccludedAlpha;
};

/// Pushes the two passes into a DebugDraw frame that is already started.
/// The visible pass is depth-tested and opaque; the occluded pass is
/// depth-independent and translucent. Returns the submitted counts so the
/// caller (and the native tests) can assert the two-pass split without
/// reading pixels.
ScreenGizmoPassStats SubmitScreenGizmoFrame(
    Rendering::DebugDraw::DebugDraw& draw, const ScreenGizmoFrame& frame);

} // namespace Editor
} // namespace Engine

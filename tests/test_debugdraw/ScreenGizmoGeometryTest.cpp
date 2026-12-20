#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "DebugDrawGLFixture.h"
#include "Engine/Editor/EditorCamera.h"
#include "Engine/Editor/ScreenGizmoGeometry.h"
#include "Engine/OpenGL/OpenGLFramebuffer.h"
#include "Engine/Rendering/DebugDraw/DebugDraw.h"
#include "Engine/Rendering/DebugDraw/OpenGL/OpenGL46DebugDrawRenderer.h"

namespace Engine {
namespace Editor {
namespace Test {
namespace {

using Rendering::DebugDraw::Test::DebugDrawGLFixture;

// 512 px keeps the 9 px hover radius and the 46 px handle length in distinct
// places, so an occlusion box around one tip cannot accidentally cover the
// pivot core. A 128 px target would make the two regions overlap.
constexpr uint32 kSurface = 512;
constexpr float32 kWidth = static_cast<float32>(kSurface);
constexpr float32 kHeight = static_cast<float32>(kSurface);

Mat4 Store(const glm::mat4& matrix) {
    Mat4 out;
    std::memcpy(out.data, glm::value_ptr(matrix), sizeof(float32) * 16);
    return out;
}

/// EditorCamera-like pose: yaw 45, pitch -30, FOV 60, near 0.1 / far 100.
ScreenGizmoCamera EditorLikeCamera(float32 distance) {
    const float32 yaw = glm::radians(45.0f);
    const float32 pitch = glm::radians(-30.0f);
    const glm::vec3 forward(std::cos(pitch) * std::cos(yaw),
                            std::sin(pitch),
                            std::cos(pitch) * std::sin(yaw));
    const glm::vec3 focus(0.0f, 0.0f, 0.0f);
    const glm::vec3 eye = focus - forward * distance;
    const glm::mat4 projection =
        glm::perspective(glm::radians(60.0f), kWidth / kHeight, 0.1f, 100.0f);
    const glm::mat4 view = glm::lookAt(eye, focus, glm::vec3(0.0f, 1.0f, 0.0f));

    ScreenGizmoCamera camera;
    camera.viewProjection = Store(projection * view);
    camera.position = Vec3(eye.x, eye.y, eye.z);
    camera.forward = Vec3(forward.x, forward.y, forward.z);
    camera.viewportWidth = kWidth;
    camera.viewportHeight = kHeight;
    return camera;
}

int32 FirstVisibleAxis(const ScreenGizmoFrame& frame) {
    for (int32 axis = 0; axis < 3; ++axis) {
        if (frame.axisVisible[axis]) return axis;
    }
    return -1;
}

/// Window-space depth of a world point: 0 at the near plane, 1 at the far
/// plane - the GL default convention the editor bridge runs on.
float32 WindowDepth(const ScreenGizmoCamera& camera, const Vec3& world) {
    const Mat4& vp = camera.viewProjection;
    const float32 clipZ = vp.data[2] * world.x + vp.data[6] * world.y +
                          vp.data[10] * world.z + vp.data[14];
    const float32 clipW = vp.data[3] * world.x + vp.data[7] * world.y +
                          vp.data[11] * world.z + vp.data[15];
    return clipZ / clipW * 0.5f + 0.5f;
}

/// A dedicated render target so the occlusion geometry has room. Shares the
/// fixture's persistent hidden GL context, like the production editor bridge.
class Surface {
public:
    explicit Surface(GladGLContext& gl) : m_Fbo(gl) {}
    bool Setup() { return m_Fbo.Resize(kSurface, kSurface); }
    OpenGLFramebuffer& Fbo() { return m_Fbo; }

private:
    OpenGLFramebuffer m_Fbo;
};

std::vector<uint8_t> ReadColor(GladGLContext& gl, OpenGLFramebuffer& fbo) {
    gl.Finish();
    std::vector<uint8_t> pixels(static_cast<size_t>(kSurface) * kSurface * 4);
    fbo.Bind();
    gl.ReadPixels(0, 0, static_cast<GLsizei>(kSurface),
                  static_cast<GLsizei>(kSurface), GL_RGBA, GL_UNSIGNED_BYTE,
                  pixels.data());
    fbo.Unbind();
    return pixels;
}

/// Opaque red axis (depth pass, alpha 1) vs ghost red axis (xray pass at ~27%
/// over the (0,0,0.05) backdrop). The green channel filters out the plane
/// handles (0.82,0.86,0.94) and the pivot core (1.0,0.72,0.18), so only the
/// red X axis is measured and the counts cannot be polluted.
struct RedCounts {
    int opaque = 0;
    int ghost = 0;
};

RedCounts CountRed(const std::vector<uint8_t>& pixels, int left, int top,
                   int right, int bottom) {
    RedCounts counts;
    for (int y = top; y <= bottom; ++y) {
        for (int x = left; x <= right; ++x) {
            if (x < 0 || y < 0 || x >= static_cast<int>(kSurface) ||
                y >= static_cast<int>(kSurface)) {
                continue;
            }
            const int flipped = static_cast<int>(kSurface) - 1 - y;
            const size_t index =
                (static_cast<size_t>(flipped) * kSurface +
                 static_cast<size_t>(x)) * 4;
            const uint8_t red = pixels[index];
            const uint8_t green = pixels[index + 1];
            if (green >= 120) continue;  // plane handle / core, not the axis
            if (red >= 180) {
                ++counts.opaque;
            } else if (red >= 35 && red < 130) {
                ++counts.ghost;
            }
        }
    }
    return counts;
}

class GLService {
public:
    explicit GLService(DebugDrawGLFixture& fixture) {
        auto renderer =
            std::make_unique<Rendering::DebugDraw::OpenGL46DebugDrawRenderer>(
                fixture.GL());
        status_ = service_.Initialize(std::move(renderer));
    }
    ~GLService() { (void)service_.Shutdown(); }

    Rendering::DebugDraw::DebugDraw& Service() { return service_; }
    Rendering::DebugDraw::Status InitializeStatus() const { return status_; }

private:
    Rendering::DebugDraw::DebugDraw service_;
    Rendering::DebugDraw::Status status_ =
        Rendering::DebugDraw::Status::NotInitialized;
};

// ============================================================
// Geometry: pixel-exact handles regardless of camera distance
// ============================================================

TEST(ScreenGizmoGeometry, HandleLengthIsPixelExactAtAnyCameraDistance) {
    ScreenGizmoFrame nearFrame;
    ASSERT_TRUE(BuildScreenGizmoFrame(EditorLikeCamera(5.0f),
                                      Vec3(0.0f, 0.0f, 0.0f), nullptr,
                                      &nearFrame));
    EXPECT_NEAR(std::min(kWidth, kHeight) * 0.09f, nearFrame.pixelSize, 1e-3f);

    ScreenGizmoFrame farFrame;
    ASSERT_TRUE(BuildScreenGizmoFrame(EditorLikeCamera(40.0f),
                                      Vec3(0.0f, 0.0f, 0.0f), nullptr,
                                      &farFrame));

    // Same pivot pixel, same handle length in pixels: the constant
    // screen-space size rule survives the move to world-space placement.
    EXPECT_NEAR(nearFrame.pixelSize, farFrame.pixelSize, 1e-4f);
    EXPECT_NEAR(nearFrame.origin.x, farFrame.origin.x, 1e-2f);
    EXPECT_NEAR(nearFrame.origin.y, farFrame.origin.y, 1e-2f);

    const int32 axis = FirstVisibleAxis(nearFrame);
    ASSERT_GE(axis, 0);
    ASSERT_TRUE(farFrame.axisVisible[axis]);
    EXPECT_NEAR(Vec2::Distance(nearFrame.origin, nearFrame.tips[axis]),
                Vec2::Distance(farFrame.origin, farFrame.tips[axis]), 1e-3f)
        << "the handle must keep its pixel length";

    // ...while the *world* handle grows with distance. That is the literal
    // proof that the gizmo is no longer a screen-space 2D overlay.
    const float32 nearWorld = Vec3::Length(nearFrame.tipWorld[axis] -
                                           nearFrame.pivot);
    const float32 farWorld = Vec3::Length(farFrame.tipWorld[axis] -
                                          farFrame.pivot);
    EXPECT_GT(farWorld, nearWorld * 4.0f)
        << "the world handle must grow with distance while the pixel handle "
           "stays fixed";
    // And the pixel length is provably identical (see the assertion above).

    EXPECT_NEAR(Vec3::Dot(nearFrame.forward, nearFrame.forward), 1.0f, 1e-4f);
}

TEST(ScreenGizmoGeometry, TwoPassesCarryIdenticalGeometryWithOpaqueAndGhostAlpha) {
    ScreenGizmoFrame frame;
    ASSERT_TRUE(BuildScreenGizmoFrame(EditorLikeCamera(10.0f),
                                      Vec3(0.0f, 0.0f, 0.0f), nullptr,
                                      &frame));
    ASSERT_FALSE(frame.visible.empty());
    ASSERT_EQ(frame.visible.size(), frame.occluded.size());

    for (size_t index = 0; index < frame.visible.size(); ++index) {
        const auto& visible = frame.visible[index];
        const auto& occluded = frame.occluded[index];
        EXPECT_EQ(visible.from, occluded.from);
        EXPECT_EQ(visible.to, occluded.to);
        EXPECT_FLOAT_EQ(1.0f, visible.visibleColor.w)
            << "the depth-tested pass must be fully opaque";
        EXPECT_GT(occluded.occludedColor.w, 0.25f);
        EXPECT_LT(occluded.occludedColor.w, 0.30f);
        // Same hue in both passes: only the alpha may differ.
        EXPECT_FLOAT_EQ(visible.visibleColor.x, occluded.occludedColor.x);
        EXPECT_FLOAT_EQ(visible.visibleColor.y, occluded.occludedColor.y);
        EXPECT_FLOAT_EQ(visible.visibleColor.z, occluded.occludedColor.z);
    }
}

TEST(ScreenGizmoGeometry, HoverUsesNinePixelRadiusAndTheYellowHighlight) {
    const ScreenGizmoCamera camera = EditorLikeCamera(10.0f);
    ScreenGizmoFrame reference;
    ASSERT_TRUE(BuildScreenGizmoFrame(camera, Vec3(0.0f, 0.0f, 0.0f), nullptr,
                                      &reference));
    const int32 axis = FirstVisibleAxis(reference);
    ASSERT_GE(axis, 0) << "at least one axis must project";

    // Mid-handle, well inside the 9 px radius.
    const Vec2 inside =
        reference.origin + (reference.tips[axis] - reference.origin) * 0.75f;
    ScreenGizmoFrame hoverFrame;
    ASSERT_TRUE(BuildScreenGizmoFrame(camera, Vec3(0.0f, 0.0f, 0.0f), &inside,
                                      &hoverFrame));
    EXPECT_EQ(axis, hoverFrame.hoveredAxis);

    bool anyHoverColor = false;
    for (const auto& segment : hoverFrame.visible) {
        if (segment.visibleColor.x > 0.99f &&
            std::fabs(segment.visibleColor.y - 0.86f) < 1e-3f &&
            std::fabs(segment.visibleColor.z - 0.22f) < 1e-3f) {
            anyHoverColor = true;
        }
    }
    EXPECT_TRUE(anyHoverColor) << "hover must repaint the axis yellow";
    EXPECT_FLOAT_EQ(1.0f, hoverFrame.visible[0].visibleColor.w)
        << "a highlight must not make the opaque pass translucent";

    // 12 px off the axis is outside the frozen 9 px radius.
    const Vec2 direction =
        Vec2::Normalize(reference.tips[axis] - reference.origin);
    const Vec2 outside = inside + Vec2(-direction.y, direction.x) * 12.0f;
    ScreenGizmoFrame outsideFrame;
    ASSERT_TRUE(BuildScreenGizmoFrame(camera, Vec3(0.0f, 0.0f, 0.0f), &outside,
                                      &outsideFrame));
    EXPECT_EQ(-1, outsideFrame.hoveredAxis);
    EXPECT_FALSE(outsideFrame.centerHovered);

    // The pivot core is not an axis: inside the radius it only sets
    // centerHovered and must never steal an axis highlight.
    ScreenGizmoFrame centerFrame;
    ASSERT_TRUE(BuildScreenGizmoFrame(camera, Vec3(0.0f, 0.0f, 0.0f),
                                      &reference.origin, &centerFrame));
    EXPECT_TRUE(centerFrame.centerHovered);
    EXPECT_EQ(-1, centerFrame.hoveredAxis);
}

TEST(ScreenGizmoGeometry, CustomGizmoUsesPixelConstantDepthAwareGeometry) {
    const ScreenGizmoCamera camera = EditorLikeCamera(10.0f);
    ScreenGizmoCustomGizmo custom;
    custom.enabled = true;
    custom.hasPivot = true;
    custom.pivot = Vec3{0.0f, 0.0f, 0.0f};
    custom.activeId = 1;
    ScreenGizmoCustomSegment x;
    x.from = Vec3{0.0f, 0.0f, 0.0f};
    x.to = Vec3{1.0f, 0.0f, 0.0f};
    x.color = Vec4{1.0f, 0.0f, 0.0f, 1.0f};
    x.id = 1;
    ScreenGizmoCustomSegment y;
    y.from = Vec3{0.0f, 0.0f, 0.0f};
    y.to = Vec3{0.0f, 1.0f, 0.0f};
    y.color = Vec4{0.0f, 0.5f, 1.0f, 1.0f};
    y.id = 2;
    custom.segments = {x, y};

    ScreenGizmoFrame customOnly;
    ASSERT_TRUE(AppendScreenGizmoCustomGeometry(
        camera, Vec3{0.0f, 0.0f, 0.0f}, custom, &customOnly));
    ASSERT_EQ(customOnly.visible.size(), 2u);
    ASSERT_EQ(customOnly.occluded.size(), 2u);
    EXPECT_FALSE(customOnly.axisVisible[0]);
    EXPECT_FALSE(customOnly.axisVisible[1]);
    EXPECT_FALSE(customOnly.axisVisible[2]);
    EXPECT_GT(customOnly.visible[0].visibleColor.x, 0.99f);
    EXPECT_NEAR(customOnly.visible[0].visibleColor.y, 0.85f, 1e-3f)
        << "active segment uses the hover highlight";
    EXPECT_NEAR(customOnly.visible[1].visibleColor.x, 0.0f, 1e-3f);
    EXPECT_NEAR(customOnly.visible[1].visibleColor.y, 0.5f, 1e-3f);
    EXPECT_NEAR(customOnly.visible[1].visibleColor.z, 1.0f, 1e-3f);
    EXPECT_NEAR(customOnly.visible[0].visibleColor.w, 1.0f, 1e-6f);
    EXPECT_NEAR(customOnly.occluded[0].occludedColor.w,
                kScreenGizmoOccludedAlpha, 1e-4f);

    Vec2 from;
    Vec2 to;
    ASSERT_TRUE(ProjectScreenGizmoPoint(camera.viewProjection,
                                        customOnly.visible[0].from,
                                        kWidth, kHeight, &from));
    ASSERT_TRUE(ProjectScreenGizmoPoint(camera.viewProjection,
                                        customOnly.visible[0].to,
                                        kWidth, kHeight, &to));
    const float32 size = ScreenGizmoPixelSize(kWidth, kHeight);
    EXPECT_NEAR(Vec2::Distance(from, to), size, 0.5f)
        << "1 normalized handle unit equals the frozen handle pixel size";

    ScreenGizmoFrame combined;
    ASSERT_TRUE(BuildScreenGizmoFrame(camera, Vec3{0.0f, 0.0f, 0.0f},
                                      nullptr, &combined));
    const size_t baseVisible = combined.visible.size();
    ASSERT_TRUE(AppendScreenGizmoCustomGeometry(
        camera, Vec3{0.0f, 0.0f, 0.0f}, custom, &combined));
    EXPECT_EQ(combined.visible.size(), baseVisible + 2u);
    EXPECT_EQ(combined.occluded.size(), combined.visible.size());
}

TEST(ScreenGizmoGeometry, OccludedHandleStillWinsTheHoverHitTest) {
    // A drag must start on the handle the user sees, whichever pass painted it.
    const ScreenGizmoCamera camera = EditorLikeCamera(10.0f);
    ScreenGizmoFrame reference;
    ASSERT_TRUE(BuildScreenGizmoFrame(camera, Vec3(0.0f, 0.0f, 0.0f), nullptr,
                                      &reference));
    const int32 axis = FirstVisibleAxis(reference);
    ASSERT_GE(axis, 0);

    const Vec2 tip = reference.tips[axis];
    ScreenGizmoFrame hovered;
    ASSERT_TRUE(BuildScreenGizmoFrame(camera, Vec3(0.0f, 0.0f, 0.0f), &tip,
                                      &hovered));
    EXPECT_EQ(axis, hovered.hoveredAxis)
        << "the tip is the densest occlusion point; the hit test is pixel "
           "space and must not care which pass painted it";
    EXPECT_FALSE(hovered.centerHovered);

    // Both passes must describe the highlighted axis identically, so the ghost
    // is yellow too and the user cannot lose the handle behind an occluder.
    int highlightedVisible = 0;
    int highlightedOccluded = 0;
    for (size_t index = 0; index < hovered.visible.size(); ++index) {
        const bool isHover =
            hovered.visible[index].visibleColor.x > 0.99f &&
            std::fabs(hovered.visible[index].visibleColor.y - 0.86f) < 1e-3f;
        if (isHover) ++highlightedVisible;
        if (std::fabs(hovered.occluded[index].occludedColor.x - 1.0f) < 1e-3f &&
            std::fabs(hovered.occluded[index].occludedColor.y - 0.86f) < 1e-3f) {
            ++highlightedOccluded;
        }
    }
    EXPECT_GT(highlightedVisible, 0);
    EXPECT_EQ(highlightedVisible, highlightedOccluded)
        << "the ghost pass must use the same hover color as the depth pass";
}

// ============================================================
// Real GL: the depth pass is actually hidden by scene depth
// ============================================================

TEST(ScreenGizmoGeometry, RotateAddsRingsAndScaleAddsBoxCaps) {
    ScreenGizmoCamera camera = EditorLikeCamera(10.0f);
    ScreenGizmoFrame moveFrame;
    ASSERT_TRUE(BuildScreenGizmoFrame(camera, Vec3(0.0f, 0.0f, 0.0f), nullptr,
                                      &moveFrame));

    camera.tool = 2;
    ScreenGizmoFrame rotateFrame;
    ASSERT_TRUE(BuildScreenGizmoFrame(camera, Vec3(0.0f, 0.0f, 0.0f), nullptr,
                                      &rotateFrame));
    EXPECT_GT(rotateFrame.visible.size(), moveFrame.visible.size())
        << "rotate must add three dashed rings";
    EXPECT_EQ(rotateFrame.visible.size(), rotateFrame.occluded.size());

    // Ring samples are world-space: at least one of them must sit off the
    // pivot plane, otherwise the ring was flattened by the pixel resolver.
    bool offPlane = false;
    for (const auto& segment : rotateFrame.visible) {
        const Vec3 midpoint{(segment.from.x + segment.to.x) * 0.5f,
                            (segment.from.y + segment.to.y) * 0.5f,
                            (segment.from.z + segment.to.z) * 0.5f};
        const Vec3 offset{midpoint.x - rotateFrame.pivot.x,
                          midpoint.y - rotateFrame.pivot.y,
                          midpoint.z - rotateFrame.pivot.z};
        if (std::fabs(Vec3::Dot(offset, rotateFrame.forward)) > 1e-3f) {
            offPlane = true;
            break;
        }
    }
    EXPECT_TRUE(offPlane)
        << "rings must be authored in world space, not on the pivot plane";

    camera.tool = 3;
    ScreenGizmoFrame scaleFrame;
    ASSERT_TRUE(BuildScreenGizmoFrame(camera, Vec3(0.0f, 0.0f, 0.0f), nullptr,
                                      &scaleFrame));
    EXPECT_GT(scaleFrame.visible.size(), moveFrame.visible.size())
        << "scale must add a box cap per visible axis";
    EXPECT_EQ(scaleFrame.visible.size(), scaleFrame.occluded.size());
}

TEST(EditorCameraNavigation, Wheel_changes_orthographic_size_in_ortho_projection) {
    EditorCamera camera;
    camera.SetActive(true);
    camera.SetExternalInputMode(true);
    camera.SetProjectionType(CameraProjectionType::Orthographic);
    camera.SetOrthographicSize(5.0f);

    EditorCameraInput input;
    input.mouseWheel = -1.0f;
    camera.SetExternalInput(input);
    camera.ProcessInput(0.016f);
    camera.OnUpdate(0.25f);

    // Wheel -1 widens the orthographic view; Perspective distance is untouched.
    EXPECT_GT(camera.GetOrthographicSize(), 5.0f);
    EXPECT_NEAR(10.0f, camera.GetDistance(), 1e-4f);
}

TEST(EditorCameraNavigation, Right_mouse_held_W_and_E_move_the_camera_without_ctrl) {
    EditorCamera camera;
    camera.SetActive(true);
    camera.SetExternalInputMode(true);
    camera.SetDistance(10.0f);
    camera.SetPitch(0.0f);
    camera.SetYaw(0.0f);
    const Vec3 before = camera.GetFocusPoint();

    EditorCameraInput input;
    input.rightDown = true;
    input.keyW = true;
    input.keyE = true;
    camera.SetExternalInput(input);
    camera.ProcessInput(0.1f);

    const Vec3 after = camera.GetFocusPoint();
    // W follows the forward vector, E adds world up; no Ctrl is involved at
    // the camera layer (the old hotkey conflict lived in the view).
    EXPECT_GT(after.x, before.x);
    EXPECT_GT(after.y, before.y);
}

TEST(ScreenGizmoGeometry, LocalBasisRotatesTheProjectedHandles) {
    ScreenGizmoCamera world = EditorLikeCamera(10.0f);
    ScreenGizmoFrame worldFrame;
    ASSERT_TRUE(BuildScreenGizmoFrame(world, Vec3(0.0f, 0.0f, 0.0f), nullptr,
                                      &worldFrame));

    ScreenGizmoCamera local = world;
    local.axisX = Vec3(0.0f, 0.0f, 1.0f);
    local.axisY = Vec3(0.0f, 1.0f, 0.0f);
    local.axisZ = Vec3(1.0f, 0.0f, 0.0f);
    ScreenGizmoFrame localFrame;
    ASSERT_TRUE(BuildScreenGizmoFrame(local, Vec3(0.0f, 0.0f, 0.0f), nullptr,
                                      &localFrame));

    // X and Z swap; at this camera pose their projected directions differ.
    EXPECT_GT(std::abs(worldFrame.tips[0].x - localFrame.tips[0].x) +
                  std::abs(worldFrame.tips[0].y - localFrame.tips[0].y),
              1.0f);
    EXPECT_GT(std::abs(worldFrame.tips[2].x - localFrame.tips[2].x) +
                  std::abs(worldFrame.tips[2].y - localFrame.tips[2].y),
              1.0f);
}

TEST(ScreenGizmoGeometry, ViewBasisFollowsTheCameraRightAndUpVectors) {
    Vec3 x, y, z;
    ScreenGizmoViewBasis(Vec3(-1.0f, 0.0f, 0.0f), &x, &y, &z);
    EXPECT_NEAR(0.0f, x.x, 1e-4f);
    EXPECT_NEAR(0.0f, x.y, 1e-4f);
    EXPECT_NEAR(-1.0f, x.z, 1e-4f);
    EXPECT_NEAR(1.0f, y.y, 1e-4f);
    EXPECT_NEAR(-1.0f, z.x, 1e-4f);

    // Looking straight up makes cross(forward, worldUp) degenerate; the
    // fallback must still produce a finite orthonormal X/Y pair.
    ScreenGizmoViewBasis(Vec3(0.0f, 1.0f, 0.0f), &x, &y, &z);
    EXPECT_NEAR(0.0f, Vec3::Dot(x, y), 1e-4f);
}

TEST(ScreenGizmoGeometry, GridPlaneAxesMapEachPlane) {
    int32 u = -1;
    int32 v = -1;
    GridPlaneAxes(0, &u, &v);
    EXPECT_EQ(0, u);
    EXPECT_EQ(2, v);
    GridPlaneAxes(1, &u, &v);
    EXPECT_EQ(0, u);
    EXPECT_EQ(1, v);
    GridPlaneAxes(2, &u, &v);
    EXPECT_EQ(1, u);
    EXPECT_EQ(2, v);
    GridPlaneAxes(99, &u, &v);
    EXPECT_EQ(0, u) << "out-of-range planes fall back to XZ";
    EXPECT_EQ(2, v);
}

TEST(ScreenGizmoGeometry, SelectionPivotUsesThePrimaryWhenRequested) {
    const Vec3 positions[3] = {
        Vec3(1.0f, 0.0f, 0.0f),
        Vec3(3.0f, 0.0f, 0.0f),
        Vec3(5.0f, 0.0f, 0.0f),
    };

    const Vec3 median = ScreenGizmoSelectionPivot(positions, 3, false);
    EXPECT_NEAR(3.0f, median.x, 1e-4f);
    const Vec3 primary = ScreenGizmoSelectionPivot(positions, 3, true);
    EXPECT_NEAR(1.0f, primary.x, 1e-4f);

    const Vec3 empty = ScreenGizmoSelectionPivot(positions, 0, false);
    EXPECT_NEAR(0.0f, empty.x, 1e-4f);
}

TEST(ScreenGizmoGeometry, ViewBasisForeshortensTheZAxis) {
    ScreenGizmoCamera camera = EditorLikeCamera(10.0f);
    ScreenGizmoViewBasis(camera.forward, &camera.axisX, &camera.axisY,
                         &camera.axisZ);
    ScreenGizmoFrame frame;
    ASSERT_TRUE(BuildScreenGizmoFrame(camera, Vec3(0.0f, 0.0f, 0.0f), nullptr,
                                      &frame));
    EXPECT_TRUE(frame.axisVisible[0]) << "screen-right X must be draggable";
    EXPECT_TRUE(frame.axisVisible[1]) << "screen-up Y must be draggable";
    EXPECT_FALSE(frame.axisVisible[2])
        << "the view-direction Z axis projects to a point";
}

TEST(ScreenGizmoGLTest, SubmitDrawsBothPassesIntoTheFramebuffer) {
    DebugDrawGLFixture fixture;
    ASSERT_TRUE(fixture.Setup()) << fixture.FailStep();
    Surface surface(fixture.GL());
    ASSERT_TRUE(surface.Setup());

    const ScreenGizmoCamera camera = EditorLikeCamera(10.0f);
    ScreenGizmoFrame frame;
    ASSERT_TRUE(BuildScreenGizmoFrame(camera, Vec3(0.0f, 0.0f, 0.0f), nullptr,
                                      &frame));

    GLService gl(fixture);
    ASSERT_EQ(Rendering::DebugDraw::Status::Ok, gl.InitializeStatus());
    auto& service = gl.Service();

    surface.Fbo().Bind();
    fixture.GL().ClearColor(0.0f, 0.0f, 0.05f, 1.0f);
    fixture.GL().ClearDepth(1.0);
    fixture.GL().Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    Rendering::DebugDraw::View view;
    view.viewProjection = camera.viewProjection;
    ASSERT_EQ(Rendering::DebugDraw::Status::Ok,
              service.BeginFrame(view, 0.016f));
    const ScreenGizmoPassStats stats = SubmitScreenGizmoFrame(service, frame);
    ASSERT_EQ(Rendering::DebugDraw::Status::Ok, service.EndFrame());
    surface.Fbo().Unbind();

    EXPECT_EQ(frame.visible.size(), stats.visibleLines)
        << "every visible segment must reach the depth pass";
    EXPECT_EQ(frame.occluded.size(), stats.occludedLines)
        << "every occluded segment must reach the xray pass";

    const RedCounts all =
        CountRed(ReadColor(fixture.GL(), surface.Fbo()), 0, 0,
                 static_cast<int>(kSurface) - 1, static_cast<int>(kSurface) - 1);
    EXPECT_GT(all.opaque, 0) << "the opaque gizmo must be on screen";
    // With nothing occluding, the ghost pass overdraws the already-opaque
    // pixels and blends to the same hue, so there is no separate ghost bucket
    // to measure here. The two-pass split is proven by the counts above and by
    // SceneDepthHidesTheOpaquePassAndLeavesTheGhost.
}

TEST(ScreenGizmoGLTest, SceneDepthHidesTheOpaquePassAndLeavesTheGhost) {
    DebugDrawGLFixture fixture;
    ASSERT_TRUE(fixture.Setup()) << fixture.FailStep();
    Surface surface(fixture.GL());
    ASSERT_TRUE(surface.Setup());

    const ScreenGizmoCamera camera = EditorLikeCamera(10.0f);
    ScreenGizmoFrame frame;
    ASSERT_TRUE(BuildScreenGizmoFrame(camera, Vec3(0.0f, 0.0f, 0.0f), nullptr,
                                      &frame));
    ASSERT_TRUE(frame.axisVisible[0]) << "the X axis must project";

    // Occlude a 25 px box centred on the X handle tip with depth *nearer* than
    // the pivot plane. Every gizmo fragment there must fail GL_LEQUAL in the
    // opaque pass; only the xray pass may survive.
    const Vec2 tip = frame.tips[0];
    const float32 tipDepth = WindowDepth(camera, frame.pivot);
    ASSERT_NEAR(tipDepth, WindowDepth(camera, frame.visible[0].from), 1e-4f)
        << "the whole gizmo lives on one plane, so one depth value suffices";

    const int left = static_cast<int>(tip.x) - 12;
    const int right = static_cast<int>(tip.x) + 12;
    const int top = static_cast<int>(tip.y) - 12;
    const int bottom = static_cast<int>(tip.y) + 12;
    ASSERT_GE(left, 0);
    ASSERT_GE(top, 0);
    ASSERT_LT(right, static_cast<int>(kSurface));
    ASSERT_LT(bottom, static_cast<int>(kSurface));
    // The occlusion window must not reach the pivot core (4 px half extents),
    // otherwise the core would contribute opaque pixels inside the box and
    // blur the proof. The green-channel filter already excludes the plane
    // handles, but the core is drawn in orange and would leak into the red
    // channel.
    const float32 coreHalfExtent = 5.0f;
    ASSERT_GT(std::fabs(tip.x - frame.origin.x), 12.0f + coreHalfExtent);
    ASSERT_GT(std::fabs(tip.y - frame.origin.y), 12.0f + coreHalfExtent);

    surface.Fbo().Bind();
    fixture.GL().ClearColor(0.0f, 0.0f, 0.05f, 1.0f);
    fixture.GL().ClearDepth(1.0);
    fixture.GL().Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    GLService gl(fixture);
    ASSERT_EQ(Rendering::DebugDraw::Status::Ok, gl.InitializeStatus());

    const float32 occluderDepth = tipDepth - 0.02f;
    fixture.GL().Enable(GL_SCISSOR_TEST);
    fixture.GL().Scissor(left, static_cast<int>(kSurface) - 1 - bottom,
                         right - left + 1, bottom - top + 1);
    fixture.GL().ClearDepth(static_cast<GLdouble>(occluderDepth));
    fixture.GL().Clear(GL_DEPTH_BUFFER_BIT);
    fixture.GL().Disable(GL_SCISSOR_TEST);

    Rendering::DebugDraw::View view;
    view.viewProjection = camera.viewProjection;
    auto& service = gl.Service();
    ASSERT_EQ(Rendering::DebugDraw::Status::Ok,
              service.BeginFrame(view, 0.016f));
    const ScreenGizmoPassStats stats = SubmitScreenGizmoFrame(service, frame);
    ASSERT_EQ(Rendering::DebugDraw::Status::Ok, service.EndFrame());
    surface.Fbo().Unbind();

    ASSERT_GT(stats.visibleLines, 0);
    ASSERT_GT(stats.occludedLines, 0);

    const std::vector<uint8_t> pixels = ReadColor(fixture.GL(), surface.Fbo());
    const RedCounts inside = CountRed(pixels, left, top, right, bottom);
    const RedCounts outside =
        CountRed(pixels, 0, 0, static_cast<int>(kSurface) - 1,
                 static_cast<int>(kSurface) - 1);

    EXPECT_EQ(0, inside.opaque)
        << "the depth-tested pass must be fully hidden behind nearer depth";
    EXPECT_GT(inside.ghost, 0)
        << "the xray pass must still paint the occluded tip as a ghost";
    EXPECT_GT(outside.opaque, inside.opaque)
        << "unoccluded gizmo pixels must remain fully opaque";

    // The gizmo must not write depth: the scene depth stays authoritative for
    // the next frame, and the renderer's state guard re-enables depth writes.
    GLboolean depthWriteMask = GL_FALSE;
    fixture.GL().GetBooleanv(GL_DEPTH_WRITEMASK, &depthWriteMask);
    EXPECT_EQ(static_cast<GLboolean>(GL_TRUE), depthWriteMask)
        << "DepthMask(false) must be restored by the renderer's state guard";
}

} // namespace
} // namespace Test
} // namespace Editor
} // namespace Engine

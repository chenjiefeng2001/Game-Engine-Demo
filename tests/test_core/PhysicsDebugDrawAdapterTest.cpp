// Physics debug-draw adapters (9.262 consolidation): the T-5
// DebugDraw adapters gained a buffered mode for the production Play
// path (physics steps outside the DebugDraw frame window). Buffered
// submissions decompose into segments and replay into the service
// inside the frame window; direct mode (default, sandbox/tests)
// submits immediately and is unchanged.

#include <gtest/gtest.h>

#include "Engine/Rendering/DebugDraw/Physics/PhysicsDebugDrawAdapter2D.h"
#include "Engine/Rendering/DebugDraw/Physics/PhysicsDebugDrawAdapter3D.h"

using namespace Engine;
using namespace Engine::Rendering::DebugDraw;

namespace {

const DebugColor kColor(1.0f, 0.5f, 0.25f, 1.0f);
const Vec4 kColor4(1.0f, 0.5f, 0.25f, 1.0f);

} // namespace

TEST(PhysicsDebugDrawAdapter, Buffered2DDecomposesToSegments) {
    DebugDraw service;
    PhysicsDebugDrawAdapter2D adapter(service);
    adapter.SetBuffered(true);

    const Vec2 square[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    adapter.DrawPolygon(square, 4, kColor);
    EXPECT_EQ(adapter.BufferedSegmentCount(), 4u);

    adapter.DrawSolidPolygon(square, 4, kColor); // outline degradation
    EXPECT_EQ(adapter.BufferedSegmentCount(), 8u);

    adapter.DrawSegment(Vec2(0, 0), Vec2(2, 2), kColor);
    EXPECT_EQ(adapter.BufferedSegmentCount(), 9u);

    adapter.DrawCircle(Vec2(0, 0), 1.0f, kColor);
    EXPECT_EQ(adapter.BufferedSegmentCount(), 33u);

    adapter.DrawPolygon(nullptr, 4, kColor); // guarded
    adapter.DrawPolygon(square, 1, kColor);  // guarded
    EXPECT_EQ(adapter.BufferedSegmentCount(), 33u);

    adapter.ReplayBuffered(service); // uninitialized service drops lines
    EXPECT_EQ(adapter.BufferedSegmentCount(), 0u);
}

TEST(PhysicsDebugDrawAdapter, Buffered3DDecomposesToSegments) {
    DebugDraw service;
    PhysicsDebugDrawAdapter3D adapter(service);
    adapter.SetBuffered(true);

    adapter.DrawLine(Vec3(0, 0, 0), Vec3(1, 0, 0), kColor4);
    EXPECT_EQ(adapter.BufferedSegmentCount(), 1u);

    adapter.DrawTriangle(Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(0, 1, 0), kColor4, true);
    EXPECT_EQ(adapter.BufferedSegmentCount(), 4u);

    adapter.DrawBox(Vec3(0, 0, 0), Vec3(1, 1, 1), kColor4, true);
    EXPECT_EQ(adapter.BufferedSegmentCount(), 16u); // +12 edges

    adapter.DrawSphere(Vec3(0, 0, 0), 1.0f, kColor4, 16);
    EXPECT_EQ(adapter.BufferedSegmentCount(), 16u + 48u); // 3 rings x 16

    adapter.DrawCapsule(Vec3(0, 0, 0), 0.5f, 2.0f, kColor4, true);
    EXPECT_EQ(adapter.BufferedSegmentCount(), 64u + 36u); // 2 rings + 4 sides

    adapter.DrawCylinder(Vec3(0, 0, 0), 0.5f, 2.0f, kColor4, true);
    EXPECT_EQ(adapter.BufferedSegmentCount(), 100u + 40u); // 2 rings + 8 sides

    adapter.DrawAxes(Mat4(), 1.0f);
    EXPECT_EQ(adapter.BufferedSegmentCount(), 140u + 3u);

    adapter.DrawText3D(Vec3(0, 0, 0), "ignored", kColor4); // no-op by design
    EXPECT_EQ(adapter.BufferedSegmentCount(), 143u);

    adapter.Clear(); // buffered Clear empties the buffer
    EXPECT_EQ(adapter.BufferedSegmentCount(), 0u);
}

TEST(PhysicsDebugDrawAdapter, DirectModeDoesNotBuffer) {
    DebugDraw service;
    PhysicsDebugDrawAdapter3D adapter(service);
    ASSERT_FALSE(adapter.IsBuffered());
    adapter.DrawLine(Vec3(0, 0, 0), Vec3(1, 0, 0), kColor4);
    adapter.DrawBox(Vec3(0, 0, 0), Vec3(1, 1, 1), kColor4, true);
    EXPECT_EQ(adapter.BufferedSegmentCount(), 0u)
        << "direct mode submits immediately (sandbox contract)";
}

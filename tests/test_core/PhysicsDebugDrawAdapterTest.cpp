// Physics debug-draw production adapters (9.256): primitives
// decompose into buffered segments; ReplayAndClear submits them to
// the frame's DebugDraw collector and empties the buffer. The
// collector is uninitialized here (Line() reports NotInitialized),
// so this locks the buffering/replay-clears contract, not pixels;
// pixel proof belongs to a host-fixture slice.

#include <gtest/gtest.h>

#include "Engine/Rendering/PhysicsDebugDrawAdapter.h"

using namespace Engine;
using namespace Engine::Rendering;

namespace {

const DebugColor kColor(1.0f, 0.5f, 0.25f, 1.0f);
const Vec4 kColor4(1.0f, 0.5f, 0.25f, 1.0f);

} // namespace

TEST(PhysicsDebugDrawAdapter, PolygonsDecomposeToClosedLoops) {
    PhysicsDebugDraw2DAdapter adapter;
    const Vec2 square[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    adapter.DrawPolygon(square, 4, kColor);
    EXPECT_EQ(adapter.BufferedSegmentCount(), 4u);

    adapter.DrawSolidPolygon(square, 4, kColor); // outline degradation
    EXPECT_EQ(adapter.BufferedSegmentCount(), 8u);

    adapter.DrawSegment(Vec2(0, 0), Vec2(2, 2), kColor);
    EXPECT_EQ(adapter.BufferedSegmentCount(), 9u);

    adapter.DrawPolygon(nullptr, 4, kColor); // guarded
    adapter.DrawPolygon(square, 1, kColor);  // guarded
    EXPECT_EQ(adapter.BufferedSegmentCount(), 9u);
}

TEST(PhysicsDebugDrawAdapter, CirclesAndAxesDecompose) {
    PhysicsDebugDraw2DAdapter adapter;
    adapter.DrawCircle(Vec2(0, 0), 1.0f, kColor);
    EXPECT_GE(adapter.BufferedSegmentCount(), 24u);

    const size_t before = adapter.BufferedSegmentCount();
    adapter.DrawSolidCircle(Vec2(0, 0), 1.0f, Vec2(1, 0), kColor);
    EXPECT_GT(adapter.BufferedSegmentCount(), before);

    adapter.DrawTransform(Vec2(0, 0), 0.0f);
    adapter.DrawPoint(Vec2(1, 1), 4.0f, kColor);
    EXPECT_GT(adapter.BufferedSegmentCount(), before);
}

TEST(PhysicsDebugDrawAdapter, ShapesDecomposeToSegments) {
    PhysicsDebugDraw3DAdapter adapter;
    adapter.DrawLine(Vec3(0, 0, 0), Vec3(1, 0, 0), kColor4);
    EXPECT_EQ(adapter.BufferedSegmentCount(), 1u);

    adapter.DrawTriangle(Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(0, 1, 0), kColor4, true);
    EXPECT_EQ(adapter.BufferedSegmentCount(), 4u);

    adapter.DrawBox(Vec3(0, 0, 0), Vec3(1, 1, 1), kColor4, true);
    EXPECT_EQ(adapter.BufferedSegmentCount(), 16u); // +12 edges

    adapter.DrawSphere(Vec3(0, 0, 0), 1.0f, kColor4, 16);
    EXPECT_GE(adapter.BufferedSegmentCount(), 16u + 3u * 16u);

    const size_t before = adapter.BufferedSegmentCount();
    adapter.DrawCapsule(Vec3(0, 0, 0), 0.5f, 2.0f, kColor4, true);
    EXPECT_GT(adapter.BufferedSegmentCount(), before);

    // Solid capsule/cylinder are skipped (mirrors the GL adapter).
    const size_t solidBefore = adapter.BufferedSegmentCount();
    adapter.DrawCapsule(Vec3(0, 0, 0), 0.5f, 2.0f, kColor4, false);
    adapter.DrawCylinder(Vec3(0, 0, 0), 0.5f, 2.0f, kColor4, false);
    EXPECT_EQ(adapter.BufferedSegmentCount(), solidBefore);

    adapter.DrawCylinder(Vec3(0, 0, 0), 0.5f, 2.0f, kColor4, true);
    EXPECT_GT(adapter.BufferedSegmentCount(), solidBefore);

    const size_t axesBefore = adapter.BufferedSegmentCount();
    Mat4 identity;
    adapter.DrawAxes(identity, 1.0f);
    EXPECT_EQ(adapter.BufferedSegmentCount(), axesBefore + 3u);

    adapter.DrawText3D(Vec3(0, 0, 0), "ignored", kColor4); // no-op by design
    EXPECT_EQ(adapter.BufferedSegmentCount(), axesBefore + 3u);

    adapter.Clear();
    EXPECT_EQ(adapter.BufferedSegmentCount(), 0u);
}

TEST(PhysicsDebugDrawAdapter, ReplayClearsBuffer) {
    PhysicsDebugDraw2DAdapter adapter2d;
    PhysicsDebugDraw3DAdapter adapter3d;
    DebugDraw::DebugDraw draw; // uninitialized: Line() drops, buffer still clears

    adapter2d.DrawSegment(Vec2(0, 0), Vec2(1, 1), kColor);
    adapter3d.DrawLine(Vec3(0, 0, 0), Vec3(1, 1, 1), kColor4);
    ASSERT_EQ(adapter2d.BufferedSegmentCount(), 1u);
    ASSERT_EQ(adapter3d.BufferedSegmentCount(), 1u);

    adapter2d.ReplayAndClear(draw);
    adapter3d.ReplayAndClear(draw);
    EXPECT_EQ(adapter2d.BufferedSegmentCount(), 0u);
    EXPECT_EQ(adapter3d.BufferedSegmentCount(), 0u);
}

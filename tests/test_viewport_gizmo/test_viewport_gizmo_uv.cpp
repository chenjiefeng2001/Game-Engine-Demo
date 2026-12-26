#include "test_viewport_gizmo_common.h"

namespace {

TEST(EditorCanvas2D, MapsScreenAndWorldBothWays) {
    Engine::Canvas2DView view;
    ASSERT_TRUE(view.SetDpiScale(2.0f));
    ASSERT_TRUE(view.SetZoom(1.5f));
    ASSERT_TRUE(view.SetPan(Engine::Vec2(10.0f, -4.0f)));
    EXPECT_FLOAT_EQ(view.ScreenScale(), 3.0f);
    const Engine::Vec2 world(3.0f, -2.0f);
    const Engine::Vec2 screen = view.WorldToScreen(world);
    EXPECT_NEAR(screen.x, 19.0f, 1e-5f);
    EXPECT_NEAR(screen.y, -10.0f, 1e-5f);
    const Engine::Vec2 back = view.ScreenToWorld(screen);
    EXPECT_NEAR(back.x, world.x, 1e-5f);
    EXPECT_NEAR(back.y, world.y, 1e-5f);
    ASSERT_TRUE(view.PanBy(Engine::Vec2(5.0f, 4.0f)));
    EXPECT_FLOAT_EQ(view.GetPan().x, 15.0f);
    EXPECT_FLOAT_EQ(view.GetPan().y, 0.0f);
}

TEST(EditorCanvas2D, ZoomAtKeepsTheCursorWorldPointFixed) {
    Engine::Canvas2DView view;
    ASSERT_TRUE(view.SetPan(Engine::Vec2(5.0f, 7.0f)));
    const Engine::Vec2 pivot(100.0f, 50.0f);
    const Engine::Vec2 before = view.ScreenToWorld(pivot);
    ASSERT_TRUE(view.ZoomAt(pivot, 2.0f));
    const Engine::Vec2 after = view.ScreenToWorld(pivot);
    EXPECT_NEAR(after.x, before.x, 1e-4f);
    EXPECT_NEAR(after.y, before.y, 1e-4f);

    ASSERT_TRUE(view.ZoomAt(pivot, 1e9f));
    EXPECT_FLOAT_EQ(view.GetZoom(), Engine::Canvas2DView::kMaxZoom);
    EXPECT_FALSE(view.ZoomAt(pivot, 0.0f));
    EXPECT_FALSE(view.ZoomAt(Engine::Vec2(std::numeric_limits<float>::quiet_NaN(), 0.0f), 2.0f));
    EXPECT_FALSE(view.SetPan(Engine::Vec2(std::numeric_limits<float>::infinity(), 0.0f)));
}

TEST(EditorCanvas2D, GridSpacingAndLinesRespectThePixelBudget) {
    Engine::Canvas2DView view;
    ASSERT_TRUE(view.SetZoom(2.0f));
    const float spacing = view.GridSpacing(12.0f);
    EXPECT_NEAR(spacing, 10.0f, 1e-4f);
    EXPECT_GE(spacing * view.ScreenScale(), 12.0f - 1e-4f);
    const auto lines = view.GridLinesInWorld(-25.0f, 25.0f, 12.0f);
    ASSERT_EQ(lines.size(), 5u);
    EXPECT_NEAR(lines.front(), -20.0f, 1e-4f);
    EXPECT_NEAR(lines.back(), 20.0f, 1e-4f);
    EXPECT_TRUE(view.GridLinesInWorld(2.0f, -1.0f).empty());
    EXPECT_TRUE(view.GridLinesInWorld(
        std::numeric_limits<float>::quiet_NaN(), 1.0f).empty());
}

TEST(EditorCanvas2D, MarqueeNormalizesAndHitTestPicksTheNearest) {
    const Engine::Canvas2DRect rect = Engine::Canvas2DView::Marquee(
        Engine::Vec2(5.0f, -1.0f), Engine::Vec2(-2.0f, 3.0f));
    EXPECT_FLOAT_EQ(rect.min.x, -2.0f);
    EXPECT_FLOAT_EQ(rect.min.y, -1.0f);
    EXPECT_FLOAT_EQ(rect.max.y, 3.0f);
    EXPECT_FLOAT_EQ(rect.Width(), 7.0f);
    EXPECT_FLOAT_EQ(rect.Height(), 4.0f);
    EXPECT_TRUE(rect.Contains(Engine::Vec2(0.0f, 0.0f)));
    EXPECT_FALSE(rect.Contains(Engine::Vec2(6.0f, 0.0f)));
    EXPECT_TRUE(rect.IsFinite());

    const std::vector<Engine::Vec2> points = {
        {0.0f, 0.0f}, {10.0f, 0.0f}, {11.0f, 0.0f}};
    EXPECT_EQ(Engine::Canvas2DView::HitTestNearest(
                  points, Engine::Vec2(4.0f, 0.0f), 5.0f),
              0);
    EXPECT_EQ(Engine::Canvas2DView::HitTestNearest(
                  points, Engine::Vec2(10.6f, 0.0f), 5.0f),
              2);
    EXPECT_EQ(Engine::Canvas2DView::HitTestNearest(
                  points, Engine::Vec2(50.0f, 0.0f), 5.0f),
              -1);
    EXPECT_EQ(Engine::Canvas2DView::HitTestNearest(
                  points, Engine::Vec2(0.0f, 0.0f), -1.0f),
              -1);
}

TEST(EditorIncrementalTransaction, CancelRestoresOnlyTouchedIndices) {
    std::vector<float> working = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f};
    Engine::PreviewTransaction<float> tx;
    ASSERT_TRUE(tx.Begin(working));
    EXPECT_FALSE(tx.Begin(working)) << "nested preview must reject";
    ASSERT_TRUE(tx.Set(working, 1, 20.0f));
    ASSERT_TRUE(tx.Set(working, 3, 40.0f));
    ASSERT_TRUE(tx.Set(working, 1, 21.0f));
    EXPECT_EQ(tx.TouchedCount(), 2u);
    ASSERT_TRUE(tx.Cancel(working));
    EXPECT_FALSE(tx.IsPreviewing());
    const std::vector<float> expected = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f};
    EXPECT_EQ(working, expected);
    EXPECT_FALSE(tx.Cancel(working)) << "second cancel must reject";
}

TEST(EditorIncrementalTransaction, CommitEmitsSingleSparseDeltaForUndoRedo) {
    std::vector<float> working = {1.0f, 2.0f, 3.0f, 4.0f};
    Engine::PreviewTransaction<float> tx;
    ASSERT_TRUE(tx.Begin(working));
    ASSERT_TRUE(tx.Set(working, 0, 10.0f));
    ASSERT_TRUE(tx.Set(working, 2, 30.0f));
    ASSERT_TRUE(tx.Set(working, 2, 31.0f));
    Engine::SparseDelta<float> delta;
    ASSERT_TRUE(tx.Commit(working, delta));
    EXPECT_FALSE(tx.IsPreviewing());
    ASSERT_EQ(delta.Size(), 2u);
    EXPECT_EQ(delta.Entries()[0].index, 0u);
    EXPECT_FLOAT_EQ(delta.Entries()[0].before, 1.0f);
    EXPECT_FLOAT_EQ(delta.Entries()[0].after, 10.0f);
    EXPECT_EQ(delta.Entries()[1].index, 2u);
    EXPECT_FLOAT_EQ(delta.Entries()[1].before, 3.0f);
    EXPECT_FLOAT_EQ(delta.Entries()[1].after, 31.0f);
    EXPECT_FLOAT_EQ(working[2], 31.0f);
    EXPECT_FALSE(tx.Commit(working, delta)) << "no active preview to commit";

    Engine::SparseUndoHistory<float> history;
    ASSERT_TRUE(history.Push(std::move(delta)));
    ASSERT_TRUE(history.CanUndo());
    ASSERT_TRUE(history.Undo(working));
    EXPECT_FLOAT_EQ(working[0], 1.0f);
    EXPECT_FLOAT_EQ(working[2], 3.0f);
    ASSERT_TRUE(history.CanRedo());
    ASSERT_TRUE(history.Redo(working));
    EXPECT_FLOAT_EQ(working[0], 10.0f);
    EXPECT_FLOAT_EQ(working[2], 31.0f);
}

TEST(EditorIncrementalTransaction, InvalidEditsAndSizeMismatchFailClosed) {
    std::vector<float> working = {1.0f, 2.0f, 3.0f};
    Engine::PreviewTransaction<float> tx;
    ASSERT_TRUE(tx.Begin(working));
    EXPECT_FALSE(tx.Set(working, 3, 99.0f)) << "out-of-range index rejects";
    EXPECT_EQ(tx.TouchedCount(), 0u);
    ASSERT_TRUE(tx.Set(working, 0, 9.0f));
    working.push_back(4.0f);
    EXPECT_FALSE(tx.Set(working, 0, 8.0f)) << "size change rejects";
    Engine::SparseDelta<float> delta;
    EXPECT_FALSE(tx.Commit(working, delta)) << "size mismatch fails commit";
    EXPECT_FALSE(tx.Cancel(working)) << "size mismatch fails cancel";
    EXPECT_TRUE(tx.IsPreviewing()) << "failed operations leave preview intact";
    working.pop_back();
    ASSERT_TRUE(tx.Cancel(working));
    EXPECT_FLOAT_EQ(working[0], 1.0f);
}

TEST(EditorIncrementalTransaction, UndoHistoryBoundsAndRejectsInvalidTarget) {
    std::vector<float> working = {0.0f, 0.0f};
    Engine::SparseUndoHistory<float> history(2);
    for (int step = 1; step <= 3; ++step) {
        Engine::PreviewTransaction<float> tx;
        ASSERT_TRUE(tx.Begin(working));
        ASSERT_TRUE(tx.Set(working, 0, static_cast<float>(step)));
        Engine::SparseDelta<float> delta;
        ASSERT_TRUE(tx.Commit(working, delta));
        ASSERT_TRUE(history.Push(std::move(delta)));
    }
    EXPECT_EQ(history.UndoCount(), 2u) << "oldest step dropped";
    ASSERT_TRUE(history.Undo(working));
    EXPECT_FLOAT_EQ(working[0], 2.0f);
    ASSERT_TRUE(history.Undo(working));
    EXPECT_FLOAT_EQ(working[0], 1.0f);
    EXPECT_FALSE(history.Undo(working));

    working.clear();
    EXPECT_FALSE(history.Redo(working)) << "out-of-range target rejects redo";
    EXPECT_EQ(history.RedoCount(), 2u) << "failed redo must not consume stack";
    working.resize(2, 0.0f);
    ASSERT_TRUE(history.Redo(working));
    EXPECT_FLOAT_EQ(working[0], 2.0f);
}

TEST(EditorSurfaceBrush, FalloffCurvesAndInfluenceRejectInvalidInput) {
    using Engine::BrushFalloff;
    EXPECT_FLOAT_EQ(Engine::EvaluateBrushFalloff(BrushFalloff::Linear, 0.0f), 1.0f);
    EXPECT_FLOAT_EQ(Engine::EvaluateBrushFalloff(BrushFalloff::Linear, 1.0f), 0.0f);
    EXPECT_NEAR(Engine::EvaluateBrushFalloff(BrushFalloff::Linear, 0.5f), 0.5f, 1e-6f);
    EXPECT_NEAR(Engine::EvaluateBrushFalloff(BrushFalloff::Smooth, 0.5f), 0.5f, 1e-6f);
    EXPECT_NEAR(Engine::EvaluateBrushFalloff(BrushFalloff::Sharp, 0.5f), 0.0625f, 1e-6f);
    EXPECT_NEAR(Engine::EvaluateBrushFalloff(BrushFalloff::Spherical, 0.5f),
                std::sqrt(0.75f), 1e-6f);
    EXPECT_FLOAT_EQ(Engine::EvaluateBrushFalloff(
                        BrushFalloff::Smooth,
                        std::numeric_limits<float>::quiet_NaN()),
                    0.0f);

    const Engine::Vec3 center(0.0f, 0.0f, 0.0f);
    EXPECT_NEAR(Engine::EvaluateBrushInfluence(
                    Engine::Vec3(0.5f, 0.0f, 0.0f), center, 1.0f, 2.0f,
                    BrushFalloff::Linear),
                1.0f, 1e-6f);
    EXPECT_FLOAT_EQ(Engine::EvaluateBrushInfluence(
                        Engine::Vec3(1.0f, 0.0f, 0.0f), center, 1.0f, 2.0f,
                        BrushFalloff::Linear),
                    0.0f);
    EXPECT_FLOAT_EQ(Engine::EvaluateBrushInfluence(
                        Engine::Vec3(0.1f, 0.0f, 0.0f), center, 0.0f, 1.0f,
                        BrushFalloff::Linear),
                    0.0f);
    EXPECT_FLOAT_EQ(Engine::EvaluateBrushInfluence(
                        Engine::Vec3(std::numeric_limits<float>::infinity(), 0.0f, 0.0f),
                        center, 1.0f, 1.0f, BrushFalloff::Linear),
                    0.0f);
}

TEST(EditorSurfaceBrush, SymmetryExpandsUniqueMirroredPositions) {
    Engine::BrushSymmetrySettings all;
    all.mirrorX = all.mirrorY = all.mirrorZ = true;
    const auto expanded = Engine::ExpandBrushSymmetry(
        Engine::Vec3(1.0f, 2.0f, 3.0f), all);
    ASSERT_EQ(expanded.size(), 8u);
    EXPECT_EQ(expanded[0], Engine::Vec3(1.0f, 2.0f, 3.0f));
    for (float x : {1.0f, -1.0f}) {
        for (float y : {2.0f, -2.0f}) {
            for (float z : {3.0f, -3.0f}) {
                bool found = false;
                for (const auto& p : expanded)
                    found = found || (p == Engine::Vec3(x, y, z));
                EXPECT_TRUE(found) << x << "," << y << "," << z;
            }
        }
    }

    Engine::BrushSymmetrySettings mirrorX;
    mirrorX.mirrorX = true;
    const auto xOnly = Engine::ExpandBrushSymmetry(
        Engine::Vec3(1.0f, 2.0f, 3.0f), mirrorX);
    ASSERT_EQ(xOnly.size(), 2u);
    EXPECT_EQ(xOnly[1], Engine::Vec3(-1.0f, 2.0f, 3.0f));

    const auto onPlane = Engine::ExpandBrushSymmetry(
        Engine::Vec3(0.0f, 2.0f, 3.0f), mirrorX);
    EXPECT_EQ(onPlane.size(), 1u) << "points on the mirror plane stay unique";

    Engine::BrushSymmetrySettings offset = all;
    offset.pivot = Engine::Vec3(1.0f, 1.0f, 1.0f);
    const auto shifted = Engine::ExpandBrushSymmetry(
        Engine::Vec3(2.0f, 3.0f, 4.0f), offset);
    ASSERT_EQ(shifted.size(), 8u);
    bool hasCorner = false;
    for (const auto& p : shifted)
        hasCorner = hasCorner || (p == Engine::Vec3(0.0f, -1.0f, -2.0f));
    EXPECT_TRUE(hasCorner);

    EXPECT_TRUE(Engine::ExpandBrushSymmetry(
                    Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f),
                    all)
                    .empty());
    Engine::BrushSymmetrySettings badPivot = all;
    badPivot.pivot = Engine::Vec3(0.0f, std::numeric_limits<float>::infinity(), 0.0f);
    EXPECT_TRUE(Engine::ExpandBrushSymmetry(
                    Engine::Vec3(1.0f, 2.0f, 3.0f), badPivot)
                    .empty());
}

TEST(EditorSurfaceBrush, LazyMouseSamplerSpacesSamplesAndSupportsLag) {
    Engine::LazyMouseSampler sampler;
    ASSERT_TRUE(sampler.Configure(1.0f, 0.0f));
    std::vector<Engine::Vec3> samples;
    ASSERT_TRUE(sampler.Begin(Engine::Vec3(0.0f, 0.0f, 0.0f), &samples));
    ASSERT_EQ(samples.size(), 1u);
    EXPECT_FALSE(sampler.Begin(Engine::Vec3(0.0f, 0.0f, 0.0f)));
    ASSERT_TRUE(sampler.Advance(Engine::Vec3(0.0f, 0.0f, 2.5f), samples));
    ASSERT_EQ(samples.size(), 3u);
    EXPECT_NEAR(samples[1].z, 1.0f, 1e-5f);
    EXPECT_NEAR(samples[2].z, 2.0f, 1e-5f);
    EXPECT_NEAR(sampler.DistanceSinceSample(), 0.5f, 1e-5f);
    ASSERT_TRUE(sampler.Advance(Engine::Vec3(0.0f, 0.0f, 3.0f), samples));
    ASSERT_EQ(samples.size(), 4u);
    EXPECT_NEAR(samples[3].z, 3.0f, 1e-5f);
    ASSERT_TRUE(sampler.Advance(Engine::Vec3(0.0f, 0.0f, 3.5f), samples));
    EXPECT_EQ(samples.size(), 4u);
    ASSERT_TRUE(sampler.Advance(Engine::Vec3(0.0f, 0.0f, 4.0f), samples));
    ASSERT_EQ(samples.size(), 5u);
    EXPECT_NEAR(samples[4].z, 4.0f, 1e-5f);

    EXPECT_FALSE(sampler.Advance(
        Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f),
        samples));
    EXPECT_EQ(samples.size(), 5u) << "invalid advance must not emit";
    EXPECT_FALSE(sampler.Configure(0.0f, 0.0f));
    EXPECT_FALSE(sampler.Configure(1.0f, 1.0f));
    EXPECT_FLOAT_EQ(sampler.Spacing(), 1.0f) << "rejected config preserved";

    Engine::LazyMouseSampler lazy;
    ASSERT_TRUE(lazy.Configure(1.0f, 0.5f));
    std::vector<Engine::Vec3> lazySamples;
    ASSERT_TRUE(lazy.Begin(Engine::Vec3(0.0f, 0.0f, 0.0f), &lazySamples));
    ASSERT_TRUE(lazy.Advance(Engine::Vec3(10.0f, 0.0f, 0.0f), lazySamples));
    ASSERT_EQ(lazySamples.size(), 6u);
    EXPECT_NEAR(lazySamples.back().x, 5.0f, 1e-5f);
    EXPECT_NEAR(lazy.Cursor().x, 5.0f, 1e-5f);
    lazy.End();
    EXPECT_FALSE(lazy.IsActive());
    EXPECT_FALSE(lazy.Advance(Engine::Vec3(1.0f, 0.0f, 0.0f), lazySamples));
}

TEST(EditorSurfaceBrush, RaycastHelperNormalizesAndFailsClosed) {
    struct RecordingProvider : Engine::ISurfaceBrushHitProvider {
        mutable Engine::SurfaceBrushRay lastRay;
        mutable int calls = 0;
        Engine::SurfaceBrushHit hit;
        bool returnsHit = true;
        bool RaycastSurface(const Engine::SurfaceBrushRay& ray,
                            Engine::SurfaceBrushHit& outHit) const override {
            ++calls;
            lastRay = ray;
            if (!returnsHit) return false;
            outHit = hit;
            return true;
        }
    };

    RecordingProvider provider;
    provider.hit.position = Engine::Vec3(4.0f, 5.0f, 6.0f);
    provider.hit.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    provider.hit.distance = 3.0f;
    provider.hit.primitiveId = 7;
    Engine::SurfaceBrushHit out;
    ASSERT_TRUE(Engine::RaycastSurfaceBrush(
        provider, Engine::Vec3(1.0f, 2.0f, 3.0f), Engine::Vec3(0.0f, 0.0f, 2.0f),
        10.0f, out));
    EXPECT_EQ(provider.calls, 1);
    EXPECT_NEAR(provider.lastRay.direction.z, 1.0f, 1e-6f);
    EXPECT_NEAR(provider.lastRay.direction.x, 0.0f, 1e-6f);
    EXPECT_FLOAT_EQ(provider.lastRay.maxDistance, 10.0f);
    EXPECT_EQ(out.position, Engine::Vec3(4.0f, 5.0f, 6.0f));
    EXPECT_EQ(out.primitiveId, 7u);

    out.position = Engine::Vec3(9.0f, 9.0f, 9.0f);
    EXPECT_FALSE(Engine::RaycastSurfaceBrush(
        provider, Engine::Vec3(0.0f, 0.0f, 0.0f), Engine::Vec3(0.0f, 0.0f, 0.0f),
        1.0f, out));
    EXPECT_FALSE(Engine::RaycastSurfaceBrush(
        provider, Engine::Vec3(0.0f, 0.0f, 0.0f), Engine::Vec3(0.0f, 0.0f, 1.0f),
        -1.0f, out));
    EXPECT_FALSE(Engine::RaycastSurfaceBrush(
        provider,
        Engine::Vec3(std::numeric_limits<float>::infinity(), 0.0f, 0.0f),
        Engine::Vec3(0.0f, 0.0f, 1.0f), 1.0f, out));
    EXPECT_EQ(provider.calls, 1) << "invalid input never queries the provider";
    EXPECT_EQ(out.position, Engine::Vec3(9.0f, 9.0f, 9.0f));

    provider.hit.position = Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f);
    EXPECT_FALSE(Engine::RaycastSurfaceBrush(
        provider, Engine::Vec3(0.0f, 0.0f, 0.0f), Engine::Vec3(0.0f, 0.0f, 1.0f),
        5.0f, out));
    EXPECT_EQ(out.position, Engine::Vec3(9.0f, 9.0f, 9.0f));
    provider.hit.position = Engine::Vec3(1.0f, 1.0f, 1.0f);
    provider.hit.distance = 6.0f;
    EXPECT_FALSE(Engine::RaycastSurfaceBrush(
        provider, Engine::Vec3(0.0f, 0.0f, 0.0f), Engine::Vec3(0.0f, 0.0f, 1.0f),
        5.0f, out))
        << "hit beyond maxDistance rejects";
}

TEST(EditorUvDocument, ExtractsAllChannelsAndRejectsInvalidMeshes) {
    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    vertices[0].texCoord = Engine::Vec2(0.0f, 0.0f);
    vertices[1].texCoord = Engine::Vec2(1.0f, 0.0f);
    vertices[2].texCoord = Engine::Vec2(0.0f, 1.0f);
    vertices[0].uv1 = Engine::Vec2(0.1f, 0.2f);
    vertices[1].uv1 = Engine::Vec2(0.3f, 0.4f);
    vertices[2].uv1 = Engine::Vec2(0.5f, 0.6f);
    vertices[0].uv2 = Engine::Vec2(0.7f, 0.8f);
    vertices[1].uv2 = Engine::Vec2(0.9f, 1.0f);
    vertices[2].uv2 = Engine::Vec2(1.1f, 1.2f);
    Engine::Mesh mesh(vertices, {0, 1, 2});

    for (uint32 channel = 0; channel < 3; ++channel) {
        Engine::UvDocument doc;
        ASSERT_TRUE(Engine::ExtractUvDocument(mesh, channel, doc));
        EXPECT_EQ(doc.channel, channel);
        EXPECT_EQ(doc.uvs.size(), 3u);
        EXPECT_EQ(doc.triangles, (std::vector<uint32>{0, 1, 2}));
        EXPECT_TRUE(Engine::ValidateUvDocumentForMesh(mesh, doc));
    }
    Engine::UvDocument channel1;
    ASSERT_TRUE(Engine::ExtractUvDocument(mesh, 1, channel1));
    EXPECT_FLOAT_EQ(channel1.uvs[1].x, 0.3f);
    EXPECT_FLOAT_EQ(channel1.uvs[2].y, 0.6f);

    const auto all = Engine::ExtractAllUvDocuments(mesh);
    ASSERT_EQ(all.size(), 3u);
    EXPECT_EQ(all[0].channel, 0u);
    EXPECT_EQ(all[1].channel, 1u);
    EXPECT_EQ(all[2].channel, 2u);

    Engine::UvDocument untouched;
    untouched.channel = 2;
    EXPECT_FALSE(Engine::ExtractUvDocument(mesh, 3, untouched));
    EXPECT_EQ(untouched.channel, 2u) << "rejected extract must not mutate output";

    std::vector<Engine::Vertex3D> badVertices = vertices;
    badVertices[1].uv1.x = std::numeric_limits<float>::quiet_NaN();
    Engine::Mesh badChannel(badVertices, {0, 1, 2});
    EXPECT_FALSE(Engine::ExtractUvDocument(badChannel, 1, untouched));
    EXPECT_TRUE(Engine::ExtractAllUvDocuments(badChannel).empty());

    Engine::Mesh badTopology(vertices, {0, 1, 9});
    EXPECT_FALSE(Engine::ExtractUvDocument(badTopology, 0, untouched));
}

TEST(EditorUvDocument, IslandsUseSharedVertexConnectivity) {
    Engine::UvDocument doc;
    doc.channel = 0;
    doc.uvs = {
        Engine::Vec2(0.0f, 0.0f), Engine::Vec2(1.0f, 0.0f),
        Engine::Vec2(0.0f, 1.0f), Engine::Vec2(1.0f, 1.0f),
        Engine::Vec2(2.0f, 2.0f), Engine::Vec2(3.0f, 2.0f),
        Engine::Vec2(2.0f, 3.0f)};
    doc.triangles = {0, 1, 2, 0, 1, 3, 4, 5, 6};
    std::vector<Engine::UvIsland> islands;
    ASSERT_TRUE(Engine::ExtractUvIslands(doc, islands));
    ASSERT_EQ(islands.size(), 2u);

    EXPECT_EQ(islands[0].id, 0u);
    EXPECT_EQ(islands[0].triangles, (std::vector<uint32>{0, 1}));
    EXPECT_EQ(islands[0].vertices, (std::vector<uint32>{0, 1, 2, 3}));
    EXPECT_FLOAT_EQ(islands[0].boundsMin.x, 0.0f);
    EXPECT_FLOAT_EQ(islands[0].boundsMax.x, 1.0f);
    EXPECT_FLOAT_EQ(islands[0].boundsMin.y, 0.0f);
    EXPECT_FLOAT_EQ(islands[0].boundsMax.y, 1.0f);
    EXPECT_NEAR(islands[0].uvArea, 1.0f, 1e-5f);

    EXPECT_EQ(islands[1].id, 1u);
    EXPECT_EQ(islands[1].triangles, (std::vector<uint32>{2}));
    EXPECT_EQ(islands[1].vertices, (std::vector<uint32>{4, 5, 6}));
    EXPECT_FLOAT_EQ(islands[1].boundsMin.x, 2.0f);
    EXPECT_FLOAT_EQ(islands[1].boundsMax.y, 3.0f);
    EXPECT_NEAR(islands[1].uvArea, 0.5f, 1e-5f);

    Engine::UvDocument bad = doc;
    bad.triangles.push_back(99);
    std::vector<Engine::UvIsland> sentinel(1);
    sentinel[0].id = 77;
    EXPECT_FALSE(Engine::ExtractUvIslands(bad, sentinel));
    ASSERT_EQ(sentinel.size(), 1u);
    EXPECT_EQ(sentinel[0].id, 77u) << "failed extraction preserves output";

    Engine::UvDocument empty = doc;
    empty.triangles.clear();
    ASSERT_TRUE(Engine::ExtractUvIslands(empty, islands));
    EXPECT_TRUE(islands.empty());
}

TEST(EditorUvDocument, SurfaceMetricsMeasureAreaScaleAndAnisotropy) {
    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    vertices[0].texCoord = Engine::Vec2(0.0f, 0.0f);
    vertices[1].texCoord = Engine::Vec2(1.0f, 0.0f);
    vertices[2].texCoord = Engine::Vec2(0.0f, 1.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2});
    Engine::UvDocument doc;
    ASSERT_TRUE(Engine::ExtractUvDocument(mesh, 0, doc));

    Engine::UvTriangleMetrics tri;
    ASSERT_TRUE(Engine::ComputeUvTriangleMetrics(mesh, doc, 0, tri));
    EXPECT_FALSE(tri.degenerate);
    EXPECT_NEAR(tri.surfaceArea, 0.5f, 1e-6f);
    EXPECT_NEAR(tri.uvArea, 0.5f, 1e-6f);
    EXPECT_NEAR(tri.areaScale, 1.0f, 1e-5f);
    EXPECT_NEAR(tri.anisotropy, 1.0f, 1e-5f);

    doc.uvs[1] = Engine::Vec2(2.0f, 0.0f); // unit triangle -> width-2 UV
    ASSERT_TRUE(Engine::ComputeUvTriangleMetrics(mesh, doc, 0, tri));
    EXPECT_NEAR(tri.uvArea, 1.0f, 1e-6f);
    EXPECT_NEAR(tri.areaScale, 2.0f, 1e-5f);
    EXPECT_NEAR(tri.anisotropy, 2.0f, 1e-5f);

    doc.uvs = {Engine::Vec2(0.0f, 0.0f), Engine::Vec2(2.0f, 0.0f),
               Engine::Vec2(0.0f, 2.0f)}; // uniform scale 2
    ASSERT_TRUE(Engine::ComputeUvTriangleMetrics(mesh, doc, 0, tri));
    EXPECT_NEAR(tri.areaScale, 4.0f, 1e-5f);
    EXPECT_NEAR(tri.anisotropy, 1.0f, 1e-5f);

    Engine::UvDocumentMetrics metrics;
    ASSERT_TRUE(Engine::ComputeUvDocumentMetrics(mesh, doc, metrics));
    EXPECT_EQ(metrics.validTriangles, 1u);
    EXPECT_EQ(metrics.degenerateTriangles, 0u);
    EXPECT_NEAR(metrics.totalSurfaceArea, 0.5f, 1e-6f);
    EXPECT_NEAR(metrics.totalUvArea, 2.0f, 1e-6f);
    EXPECT_NEAR(metrics.minAreaScale, 4.0f, 1e-5f);
    EXPECT_NEAR(metrics.maxAreaScale, 4.0f, 1e-5f);
    EXPECT_NEAR(metrics.meanAreaScale, 4.0f, 1e-5f);
    EXPECT_NEAR(metrics.minAnisotropy, 1.0f, 1e-5f);
    EXPECT_EQ(metrics.overlappingPairs, 0u);

    EXPECT_FALSE(Engine::ComputeUvTriangleMetrics(mesh, doc, 1, tri));
    Engine::UvDocument bad = doc;
    bad.uvs[0].x = std::numeric_limits<float>::infinity();
    Engine::UvDocumentMetrics sentinel;
    sentinel.validTriangles = 55;
    EXPECT_FALSE(Engine::ComputeUvDocumentMetrics(mesh, bad, sentinel));
    EXPECT_EQ(sentinel.validTriangles, 55u);
}

TEST(EditorUvDocument, OverlapAndDegenerateMetricsAreExact) {
    std::vector<Engine::Vertex3D> vertices(9);
    for (int i = 0; i < 9; ++i)
        vertices[i].position =
            Engine::Vec3(static_cast<float>(i), 0.0f, 0.0f);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    vertices[4].position = Engine::Vec3(3.0f, 0.0f, 0.0f);
    vertices[5].position = Engine::Vec3(2.0f, 1.0f, 0.0f);
    vertices[6].position = Engine::Vec3(4.0f, 0.0f, 0.0f);
    vertices[7].position = Engine::Vec3(5.0f, 0.0f, 0.0f);
    vertices[8].position = Engine::Vec3(4.0f, 1.0f, 0.0f);

    Engine::UvDocument doc;
    doc.channel = 0;
    doc.uvs = {
        Engine::Vec2(0.0f, 0.0f), Engine::Vec2(1.0f, 0.0f),
        Engine::Vec2(0.0f, 1.0f), Engine::Vec2(0.25f, 0.25f),
        Engine::Vec2(1.25f, 0.25f), Engine::Vec2(0.25f, 1.25f),
        Engine::Vec2(0.0f, 0.0f), Engine::Vec2(0.5f, 0.0f),
        Engine::Vec2(1.0f, 0.0f)};
    doc.triangles = {0, 1, 2, 3, 4, 5, 6, 7, 8};
    std::vector<Engine::Vertex3D> meshVerts = vertices;
    Engine::Mesh mesh(meshVerts, {0, 1, 2, 3, 4, 5, 6, 7, 8});
    ASSERT_TRUE(Engine::ValidateUvDocumentForMesh(mesh, doc));

    EXPECT_NEAR(Engine::UvTriangleOverlapArea(
                    Engine::Vec2(0.0f, 0.0f), Engine::Vec2(1.0f, 0.0f),
                    Engine::Vec2(0.0f, 1.0f), Engine::Vec2(0.0f, 0.0f),
                    Engine::Vec2(1.0f, 0.0f), Engine::Vec2(0.0f, 1.0f)),
                0.5f, 1e-6f);
    EXPECT_FLOAT_EQ(Engine::UvTriangleOverlapArea(
                        Engine::Vec2(0.0f, 0.0f), Engine::Vec2(1.0f, 0.0f),
                        Engine::Vec2(0.0f, 1.0f), Engine::Vec2(2.0f, 2.0f),
                        Engine::Vec2(3.0f, 2.0f), Engine::Vec2(2.0f, 3.0f)),
                    0.0f);

    Engine::UvDocumentMetrics metrics;
    ASSERT_TRUE(Engine::ComputeUvDocumentMetrics(mesh, doc, metrics));
    EXPECT_EQ(metrics.degenerateTriangles, 1u);
    EXPECT_EQ(metrics.validTriangles, 2u);
    EXPECT_EQ(metrics.overlappingPairs, 1u);
    EXPECT_NEAR(metrics.overlappingUvArea, 0.125f, 1e-5f);

    // Make the two valid triangles disjoint -> no overlap.
    doc.uvs[3] = Engine::Vec2(2.0f, 2.0f);
    doc.uvs[4] = Engine::Vec2(3.0f, 2.0f);
    doc.uvs[5] = Engine::Vec2(2.0f, 3.0f);
    ASSERT_TRUE(Engine::ComputeUvDocumentMetrics(mesh, doc, metrics));
    EXPECT_EQ(metrics.overlappingPairs, 0u);
    EXPECT_FLOAT_EQ(metrics.overlappingUvArea, 0.0f);
}

TEST(EditorUvSelection, SelectsElementsByModeMarqueeAndPicks) {
    Engine::UvDocument doc;
    doc.channel = 0;
    doc.uvs = {Engine::Vec2(0.1f, 0.1f), Engine::Vec2(0.9f, 0.1f),
               Engine::Vec2(0.1f, 0.9f), Engine::Vec2(0.9f, 0.9f)};
    doc.triangles = {0, 1, 2, 1, 3, 2};
    Engine::UvSelectionController controller(doc);
    ASSERT_TRUE(controller.IsBound());

    ASSERT_TRUE(controller.SetMode(Engine::UvSelectionMode::Vertex));
    const Engine::Canvas2DRect lowerLeft =
        Engine::Canvas2DRect::FromCorners(Engine::Vec2(0.0f, 0.0f),
                                          Engine::Vec2(0.5f, 0.5f));
    ASSERT_TRUE(controller.SelectInRect(lowerLeft));
    EXPECT_EQ(controller.SelectedVertices(),
              (std::vector<uint32>{0}));
    ASSERT_TRUE(controller.PickNearestVertex(
        Engine::Vec2(0.9f, 0.1f), 0.05f));
    EXPECT_EQ(controller.SelectedVertices(),
              (std::vector<uint32>{1}));
    ASSERT_TRUE(controller.PickNearestVertex(
        Engine::Vec2(0.1f, 0.9f), 0.05f, true));
    EXPECT_EQ(controller.SelectedVertices(),
              (std::vector<uint32>{1, 2}));
    EXPECT_FALSE(controller.PickNearestVertex(
        Engine::Vec2(0.5f, 0.5f), 0.01f, false));
    EXPECT_TRUE(controller.SelectedVertices().empty())
        << "non-additive miss clears selection";
    EXPECT_FALSE(controller.SelectInRect(Engine::Canvas2DRect::FromCorners(
        Engine::Vec2(std::numeric_limits<float>::quiet_NaN(), 0.0f),
        Engine::Vec2(1.0f, 1.0f))));

    ASSERT_TRUE(controller.SetMode(Engine::UvSelectionMode::Edge));
    ASSERT_TRUE(controller.SelectInRect(Engine::Canvas2DRect::FromCorners(
        Engine::Vec2(0.4f, 0.0f), Engine::Vec2(0.6f, 0.2f))));
    ASSERT_EQ(controller.SelectedEdges().size(), 1u);
    EXPECT_EQ(controller.SelectedEdges()[0], (Engine::UvEdge{0, 1}));
    EXPECT_FALSE(controller.SelectEdges({{0, 3}}))
        << "non-topology edge rejects";
    EXPECT_EQ(controller.SelectedEdges().size(), 1u)
        << "rejected selection preserves previous state";

    ASSERT_TRUE(controller.SetMode(Engine::UvSelectionMode::Face));
    ASSERT_TRUE(controller.SelectInRect(lowerLeft));
    EXPECT_EQ(controller.SelectedFaces(), (std::vector<uint32>{0}));
    ASSERT_TRUE(controller.PickFaceAt(Engine::Vec2(0.8f, 0.8f)));
    EXPECT_EQ(controller.SelectedFaces(), (std::vector<uint32>{1}));
    EXPECT_FALSE(controller.SelectFaces({99}));
    EXPECT_EQ(controller.SelectedFaces(), (std::vector<uint32>{1}));

    ASSERT_TRUE(controller.SetMode(Engine::UvSelectionMode::Island));
    ASSERT_TRUE(controller.SelectAll());
    EXPECT_EQ(controller.SelectedIslands(), (std::vector<uint32>{0}));
    EXPECT_GT(controller.Document().triangles.size(), 0u);
}

TEST(EditorUvSelection, TransformsRespectPinsAndUndoInSparseSteps) {
    Engine::UvDocument doc;
    doc.channel = 0;
    doc.uvs = {Engine::Vec2(0.0f, 0.0f), Engine::Vec2(1.0f, 0.0f),
               Engine::Vec2(0.0f, 1.0f), Engine::Vec2(1.0f, 1.0f)};
    doc.triangles = {0, 1, 2, 1, 3, 2};
    Engine::UvSelectionController controller(doc);
    ASSERT_TRUE(controller.SetMode(Engine::UvSelectionMode::Vertex));

    ASSERT_TRUE(controller.SelectVertices({1}));
    ASSERT_TRUE(controller.PinSelectedVertices());
    EXPECT_TRUE(controller.IsPinned(1));
    ASSERT_TRUE(controller.SelectVertices({1, 2}));
    ASSERT_TRUE(controller.MoveSelected(Engine::Vec2(1.0f, 0.0f)));
    EXPECT_FLOAT_EQ(doc.uvs[1].x, 1.0f) << "pinned vertex did not move";
    EXPECT_FLOAT_EQ(doc.uvs[2].x, 1.0f);
    EXPECT_FLOAT_EQ(doc.uvs[2].y, 1.0f);
    ASSERT_TRUE(controller.Undo());
    EXPECT_FLOAT_EQ(doc.uvs[2].x, 0.0f);
    ASSERT_TRUE(controller.CanRedo());
    ASSERT_TRUE(controller.Redo());
    EXPECT_FLOAT_EQ(doc.uvs[2].x, 1.0f);

    ASSERT_TRUE(controller.RotateSelected(
        90.0f, Engine::Vec2(0.5f, 0.5f)));
    EXPECT_NEAR(doc.uvs[2].x, 0.0f, 1e-5f);
    EXPECT_NEAR(doc.uvs[2].y, 1.0f, 1e-5f);
    EXPECT_FLOAT_EQ(doc.uvs[1].x, 1.0f) << "pin still blocks rotation";
    ASSERT_TRUE(controller.Undo());

    ASSERT_TRUE(controller.ScaleSelected(
        Engine::Vec2(2.0f, 3.0f), Engine::Vec2(0.0f, 0.0f)));
    EXPECT_NEAR(doc.uvs[2].x, 2.0f, 1e-5f);
    EXPECT_NEAR(doc.uvs[2].y, 3.0f, 1e-5f);
    ASSERT_TRUE(controller.Undo());
    EXPECT_NEAR(doc.uvs[2].x, 1.0f, 1e-5f);
    EXPECT_NEAR(doc.uvs[2].y, 1.0f, 1e-5f);

    ASSERT_TRUE(controller.SelectVertices({1}));
    ASSERT_TRUE(controller.UnpinSelectedVertices());
    EXPECT_FALSE(controller.UnpinSelectedVertices());
    ASSERT_TRUE(controller.MoveSelected(Engine::Vec2(-0.3f, -0.1f)));
    EXPECT_NEAR(doc.uvs[1].x, 0.7f, 1e-6f);
    EXPECT_NEAR(doc.uvs[1].y, -0.1f, 1e-6f);
    ASSERT_TRUE(controller.SnapSelectedToGrid(0.25f));
    EXPECT_NEAR(doc.uvs[1].x, 0.75f, 1e-6f);
    EXPECT_NEAR(doc.uvs[1].y, 0.0f, 1e-6f);
    ASSERT_TRUE(controller.Undo());
    EXPECT_NEAR(doc.uvs[1].x, 0.7f, 1e-6f);
    ASSERT_TRUE(controller.SnapSelectedToPixels(8, 4));
    EXPECT_NEAR(doc.uvs[1].x, 0.75f, 1e-6f);
    EXPECT_NEAR(doc.uvs[1].y, 0.0f, 1e-6f);
    ASSERT_TRUE(controller.Undo());

    const float beforeX = doc.uvs[1].x;
    const float beforeY = doc.uvs[1].y;
    EXPECT_FALSE(controller.MoveSelected(Engine::Vec2(
        std::numeric_limits<float>::quiet_NaN(), 0.0f)));
    EXPECT_FALSE(controller.RotateSelected(1.0f, Engine::Vec2(
        std::numeric_limits<float>::infinity(), 0.0f)));
    EXPECT_FALSE(controller.SnapSelectedToGrid(0.0f));
    EXPECT_FALSE(controller.SnapSelectedToPixels(0, 4));
    EXPECT_FLOAT_EQ(doc.uvs[1].x, beforeX);
    EXPECT_FLOAT_EQ(doc.uvs[1].y, beforeY);

    ASSERT_TRUE(controller.PinSelectedVertices());
    const float pinnedX = doc.uvs[1].x;
    EXPECT_FALSE(controller.MoveSelected(Engine::Vec2(5.0f, 5.0f)));
    EXPECT_FLOAT_EQ(doc.uvs[1].x, pinnedX);
}

TEST(EditorUvSelection, SyncsWithMeshSelectionBothWays) {
    Engine::UvDocument doc;
    doc.channel = 0;
    doc.uvs = {Engine::Vec2(0.1f, 0.1f), Engine::Vec2(0.9f, 0.1f),
               Engine::Vec2(0.1f, 0.9f), Engine::Vec2(0.9f, 0.9f)};
    doc.triangles = {0, 1, 2, 1, 3, 2};
    Engine::UvSelectionController controller(doc);
    ASSERT_TRUE(controller.SetMode(Engine::UvSelectionMode::Face));
    ASSERT_TRUE(controller.SyncFromMeshSelection({}, {1}));
    EXPECT_EQ(controller.SelectedFaces(), (std::vector<uint32>{1}));
    EXPECT_EQ(controller.SelectedIslands(), (std::vector<uint32>{0}));

    std::vector<uint32> meshVertices = {7};
    std::vector<uint32> meshFaces = {7};
    ASSERT_TRUE(controller.SyncToMeshSelection(meshVertices, meshFaces));
    EXPECT_EQ(meshVertices, (std::vector<uint32>{1, 2, 3}));
    EXPECT_EQ(meshFaces, (std::vector<uint32>{1}));

    ASSERT_TRUE(controller.SetMode(Engine::UvSelectionMode::Vertex));
    ASSERT_TRUE(controller.SyncFromMeshSelection({2}, {}));
    ASSERT_TRUE(controller.SyncToMeshSelection(meshVertices, meshFaces));
    EXPECT_EQ(meshVertices, (std::vector<uint32>{2}));
    EXPECT_TRUE(meshFaces.empty());

    ASSERT_TRUE(controller.SetMode(Engine::UvSelectionMode::Edge));
    ASSERT_TRUE(controller.SyncFromMeshSelection({0, 1}, {}));
    ASSERT_EQ(controller.SelectedEdges().size(), 1u);
    EXPECT_EQ(controller.SelectedEdges()[0], (Engine::UvEdge{0, 1}));
    ASSERT_TRUE(controller.SyncToMeshSelection(meshVertices, meshFaces));
    EXPECT_EQ(meshVertices, (std::vector<uint32>{0, 1}));

    ASSERT_TRUE(controller.SetMode(Engine::UvSelectionMode::Island));
    ASSERT_TRUE(controller.SyncFromMeshSelection({}, {1}));
    ASSERT_TRUE(controller.SyncToMeshSelection(meshVertices, meshFaces));
    EXPECT_EQ(meshVertices, (std::vector<uint32>{0, 1, 2, 3}));
    EXPECT_EQ(meshFaces, (std::vector<uint32>{0, 1}));

    EXPECT_FALSE(controller.SyncFromMeshSelection({}, {99}));
    EXPECT_FALSE(controller.SyncFromMeshSelection({99}, {}));
    ASSERT_TRUE(controller.SyncToMeshSelection(meshVertices, meshFaces));
    EXPECT_EQ(meshFaces, (std::vector<uint32>{0, 1}))
        << "failed sync must not mutate selection";
}

TEST(EditorUvUnwrap, PlanarBoxAndCylindricalProjections) {
    std::vector<Engine::Vertex3D> vertices = {
        Engine::Vertex3D(), Engine::Vertex3D(), Engine::Vertex3D()};
    vertices[0].position = Engine::Vec3(1.0f, 2.0f, 3.0f);
    vertices[1].position = Engine::Vec3(2.0f, 0.0f, 4.0f);
    vertices[2].position = Engine::Vec3(0.0f, 4.0f, 1.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2});
    Engine::UvDocument doc;
    ASSERT_TRUE(Engine::ExtractUvDocument(mesh, 0, doc));

    ASSERT_TRUE(Engine::ProjectPlanarUvDocument(
        mesh, doc, Engine::UvProjectionAxis::Z, 2.0f,
        Engine::Vec2(0.5f, 0.25f)));
    EXPECT_NEAR(doc.uvs[0].x, 1.0f, 1e-6f);
    EXPECT_NEAR(doc.uvs[0].y, 1.25f, 1e-6f);
    EXPECT_NEAR(doc.uvs[1].x, 1.5f, 1e-6f);
    EXPECT_NEAR(doc.uvs[2].y, 2.25f, 1e-6f);
    ASSERT_TRUE(Engine::ProjectPlanarUvDocument(
        mesh, doc, Engine::UvProjectionAxis::X, 2.0f,
        Engine::Vec2(0.5f, 0.25f)));
    EXPECT_NEAR(doc.uvs[0].x, 2.0f, 1e-6f);
    EXPECT_NEAR(doc.uvs[0].y, 1.25f, 1e-6f);

    const auto backup = doc.uvs;
    EXPECT_FALSE(Engine::ProjectPlanarUvDocument(
        mesh, doc, Engine::UvProjectionAxis::Z, 0.0f));
    EXPECT_FALSE(Engine::ProjectPlanarUvDocument(
        mesh, doc, Engine::UvProjectionAxis::Z, 1.0f,
        Engine::Vec2(std::numeric_limits<float>::quiet_NaN(), 0.0f)));
    EXPECT_EQ(doc.uvs, backup);

    // Three disconnected axis-aligned triangles -> +Z, +X and -Y dominant.
    std::vector<Engine::Vertex3D> boxVerts(9);
    const Engine::Vec3 boxPositions[9] = {
        {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
        {2.0f, 4.0f, 5.0f}, {2.0f, 5.0f, 5.0f}, {2.0f, 4.0f, 6.0f},
        {7.0f, 8.0f, 9.0f}, {8.0f, 8.0f, 9.0f}, {7.0f, 8.0f, 10.0f}};
    for (int i = 0; i < 9; ++i) boxVerts[i].position = boxPositions[i];
    Engine::Mesh boxMesh(boxVerts, {0, 1, 2, 3, 4, 5, 6, 7, 8});
    Engine::UvDocument boxDoc;
    ASSERT_TRUE(Engine::ExtractUvDocument(boxMesh, 0, boxDoc));
    ASSERT_TRUE(Engine::ProjectBoxUvDocument(boxMesh, boxDoc));
    EXPECT_EQ(boxDoc.uvs[1], Engine::Vec2(1.0f, 0.0f));
    EXPECT_EQ(boxDoc.uvs[2], Engine::Vec2(0.0f, 1.0f));
    EXPECT_EQ(boxDoc.uvs[3], Engine::Vec2(5.0f, 4.0f));
    EXPECT_EQ(boxDoc.uvs[4], Engine::Vec2(5.0f, 5.0f));
    EXPECT_EQ(boxDoc.uvs[5], Engine::Vec2(6.0f, 4.0f));
    EXPECT_EQ(boxDoc.uvs[6], Engine::Vec2(7.0f, 9.0f));
    EXPECT_EQ(boxDoc.uvs[7], Engine::Vec2(8.0f, 9.0f));
    EXPECT_EQ(boxDoc.uvs[8], Engine::Vec2(7.0f, 10.0f));

    std::vector<Engine::Vertex3D> cylVerts(3);
    cylVerts[0].position = Engine::Vec3(1.0f, 0.0f, 2.0f);
    cylVerts[1].position = Engine::Vec3(0.0f, 1.0f, 4.0f);
    cylVerts[2].position = Engine::Vec3(0.0f, -1.0f, 6.0f);
    Engine::Mesh cylMesh(cylVerts, {0, 1, 2});
    Engine::UvDocument cylDoc;
    ASSERT_TRUE(Engine::ExtractUvDocument(cylMesh, 0, cylDoc));
    ASSERT_TRUE(Engine::ProjectCylindricalUvDocument(
        cylMesh, cylDoc, Engine::UvProjectionAxis::Z, 2.0f, 0.5f));
    EXPECT_NEAR(cylDoc.uvs[0].x, 0.5f, 1e-5f);
    EXPECT_NEAR(cylDoc.uvs[0].y, 1.5f, 1e-5f);
    EXPECT_NEAR(cylDoc.uvs[1].x, 0.75f, 1e-5f);
    EXPECT_NEAR(cylDoc.uvs[1].y, 2.5f, 1e-5f);
    EXPECT_NEAR(cylDoc.uvs[2].x, 0.25f, 1e-5f);
    EXPECT_NEAR(cylDoc.uvs[2].y, 3.5f, 1e-5f);
    EXPECT_FALSE(Engine::ProjectCylindricalUvDocument(
        cylMesh, cylDoc, Engine::UvProjectionAxis::Z, -1.0f));
    EXPECT_TRUE(Engine::ValidateUvDocumentForMesh(cylMesh, cylDoc));
}

TEST(EditorUvUnwrap, UnfoldPreservesEdgeLengthsAndAngles) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2, 1, 3, 2});
    Engine::UvDocument doc;
    ASSERT_TRUE(Engine::ExtractUvDocument(mesh, 0, doc));
    std::vector<Engine::UvIsland> islands;
    ASSERT_TRUE(Engine::UnfoldUvIslands(mesh, doc, &islands));
    ASSERT_EQ(islands.size(), 1u);
    EXPECT_NEAR(islands[0].uvArea, 1.0f, 1e-5f);

    EXPECT_NEAR(doc.uvs[0].x, 0.0f, 1e-5f);
    EXPECT_NEAR(doc.uvs[0].y, 0.0f, 1e-5f);
    EXPECT_NEAR(doc.uvs[1].x, 1.0f, 1e-5f);
    EXPECT_NEAR(doc.uvs[1].y, 0.0f, 1e-5f);
    EXPECT_NEAR(doc.uvs[2].x, 0.0f, 1e-5f);
    EXPECT_NEAR(doc.uvs[2].y, 1.0f, 1e-5f);
    EXPECT_NEAR(doc.uvs[3].x, 1.0f, 1e-5f);
    EXPECT_NEAR(doc.uvs[3].y, 1.0f, 1e-5f);

    // Every UV edge length matches its 3D counterpart.
    for (size_t t = 0; t < doc.triangles.size() / 3; ++t) {
        for (int e = 0; e < 3; ++e) {
            const uint32 a = doc.triangles[t * 3 + e];
            const uint32 b = doc.triangles[t * 3 + (e + 1) % 3];
            EXPECT_NEAR(Engine::Vec2::Distance(doc.uvs[a], doc.uvs[b]),
                        Engine::Vec3::Length(vertices[a].position -
                                             vertices[b].position),
                        1e-4f);
        }
    }

    std::vector<Engine::Vertex3D> degenerate(3);
    degenerate[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    degenerate[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    degenerate[2].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    Engine::Mesh badMesh(degenerate, {0, 1, 2});
    Engine::UvDocument badDoc;
    ASSERT_TRUE(Engine::ExtractUvDocument(badMesh, 0, badDoc));
    badDoc.uvs[0] = Engine::Vec2(0.25f, 0.75f);
    const auto badBefore = badDoc.uvs;
    EXPECT_FALSE(Engine::UnfoldUvIslands(badMesh, badDoc));
    EXPECT_EQ(badDoc.uvs, badBefore);
}

TEST(EditorUvUnwrap, PackEqualizesDensityPadsAndAvoidsOverlap) {
    std::vector<Engine::Vertex3D> vertices(6);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(10.0f, 0.0f, 0.0f);
    vertices[4].position = Engine::Vec3(12.0f, 0.0f, 0.0f);
    vertices[5].position = Engine::Vec3(10.0f, 2.0f, 0.0f);
    for (int i = 0; i < 3; ++i)
        vertices[i].texCoord =
            (i == 0 ? Engine::Vec2(0.0f, 0.0f)
                    : (i == 1 ? Engine::Vec2(1.0f, 0.0f)
                              : Engine::Vec2(0.0f, 1.0f)));
    vertices[3].texCoord = Engine::Vec2(0.0f, 0.0f);
    vertices[4].texCoord = Engine::Vec2(1.0f, 0.0f);
    vertices[5].texCoord = Engine::Vec2(0.0f, 1.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2, 3, 4, 5});
    Engine::UvDocument doc;
    ASSERT_TRUE(Engine::ExtractUvDocument(mesh, 0, doc));
    const auto originalUvs = doc.uvs;
    const float padding = 0.05f;

    std::vector<Engine::UvIsland> islands;
    ASSERT_TRUE(Engine::PackUvIslands(mesh, doc, padding, &islands));
    ASSERT_EQ(islands.size(), 2u);
    for (const Engine::Vec2& uv : doc.uvs) {
        EXPECT_GE(uv.x, padding - 1e-5f);
        EXPECT_GE(uv.y, padding - 1e-5f);
        EXPECT_LE(uv.x, 1.0f - padding + 1e-5f);
        EXPECT_LE(uv.y, 1.0f - padding + 1e-5f);
    }

    Engine::UvDocumentMetrics metrics;
    ASSERT_TRUE(Engine::ComputeUvDocumentMetrics(mesh, doc, metrics));
    EXPECT_EQ(metrics.overlappingPairs, 0u);
    EXPECT_NEAR(metrics.overlappingUvArea, 0.0f, 1e-6f);

    const float area3D0 = 0.5f;
    const float area3D1 = 2.0f;
    const float density0 = islands[0].uvArea / area3D0;
    const float density1 = islands[1].uvArea / area3D1;
    EXPECT_NEAR(density0, density1, 1e-4f) << "equal texel density";
    EXPECT_NEAR(islands[1].uvArea, islands[0].uvArea * 4.0f, 1e-4f);

    const Engine::UvIsland& a = islands[0];
    const Engine::UvIsland& b = islands[1];
    const float gapX = (std::max)(a.boundsMin.x - b.boundsMax.x,
                                  b.boundsMin.x - a.boundsMax.x);
    const float gapY = (std::max)(a.boundsMin.y - b.boundsMax.y,
                                  b.boundsMin.y - a.boundsMax.y);
    EXPECT_GE((std::max)(gapX, gapY), padding - 1e-5f);

    Engine::UvDocument second;
    ASSERT_TRUE(Engine::ExtractUvDocument(mesh, 0, second));
    ASSERT_TRUE(Engine::PackUvIslands(mesh, second, padding));
    for (size_t i = 0; i < doc.uvs.size(); ++i) {
        EXPECT_NEAR(doc.uvs[i].x, second.uvs[i].x, 1e-5f);
        EXPECT_NEAR(doc.uvs[i].y, second.uvs[i].y, 1e-5f);
    }

    Engine::UvDocument rejected;
    rejected.channel = 0;
    rejected.uvs = originalUvs;
    rejected.triangles = doc.triangles;
    const auto rejectedBefore = rejected.uvs;
    EXPECT_FALSE(Engine::PackUvIslands(mesh, rejected, -0.1f));
    EXPECT_FALSE(Engine::PackUvIslands(mesh, rejected, 0.5f));
    EXPECT_EQ(rejected.uvs, rejectedBefore);

    Engine::UvDocument degenerate = rejected;
    for (auto& uv : degenerate.uvs) uv = Engine::Vec2(0.0f, 0.0f);
    const auto degenerateBefore = degenerate.uvs;
    EXPECT_FALSE(Engine::PackUvIslands(mesh, degenerate, padding));
    EXPECT_EQ(degenerate.uvs, degenerateBefore);
}

TEST(EditorUvDiagnostics, ReportsAreaAngleOverlapAndHeatColors) {
    std::vector<Engine::Vertex3D> vertices(6);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(10.0f, 0.0f, 0.0f);
    vertices[4].position = Engine::Vec3(12.0f, 0.0f, 0.0f);
    vertices[5].position = Engine::Vec3(10.0f, 2.0f, 0.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2, 3, 4, 5});
    Engine::UvDocument doc;
    doc.channel = 0;
    doc.uvs = {
        Engine::Vec2(0.0f, 0.0f), Engine::Vec2(2.0f, 0.0f),
        Engine::Vec2(0.0f, 2.0f), Engine::Vec2(0.0f, 0.0f),
        Engine::Vec2(4.0f, 0.0f), Engine::Vec2(0.0f, 1.0f)};
    doc.triangles = {0, 1, 2, 3, 4, 5};
    ASSERT_TRUE(Engine::ValidateUvDocumentForMesh(mesh, doc));

    Engine::UvDiagnostics diagnostics;
    ASSERT_TRUE(Engine::ComputeUvDiagnostics(mesh, doc, diagnostics));
    ASSERT_EQ(diagnostics.faces.size(), 2u);
    EXPECT_FALSE(diagnostics.faces[0].degenerate);
    EXPECT_NEAR(diagnostics.faces[0].areaScale, 4.0f, 1e-5f);
    EXPECT_NEAR(diagnostics.faces[0].areaDistortion, 2.0f, 1e-5f);
    EXPECT_NEAR(diagnostics.faces[0].angleDistortionDegrees, 0.0f, 1e-4f);
    EXPECT_NEAR(diagnostics.faces[1].areaScale, 1.0f, 1e-5f);
    EXPECT_NEAR(diagnostics.faces[1].areaDistortion, 0.0f, 1e-5f);
    const float expectedAngle =
        (45.0f - std::atan(0.25f) * 180.0f / 3.14159265358979323846f);
    EXPECT_NEAR(diagnostics.faces[1].angleDistortionDegrees,
                expectedAngle, 1e-2f);
    EXPECT_TRUE(diagnostics.faces[0].overlapping);
    EXPECT_TRUE(diagnostics.faces[1].overlapping);
    EXPECT_EQ(diagnostics.overlappingFaces, 2u);
    EXPECT_GT(diagnostics.faces[0].overlapFraction, 0.0f);
    EXPECT_NEAR(diagnostics.maxAreaDistortion, 2.0f, 1e-5f);
    EXPECT_NEAR(diagnostics.maxAngleDistortionDegrees, expectedAngle, 1e-2f);
    EXPECT_GT(diagnostics.maxOverlapFraction, 0.0f);

    EXPECT_NEAR(Engine::EvaluateUvDiagnosticHeat(
                    diagnostics.faces[0], Engine::UvDiagnosticMode::Area),
                1.0f, 1e-6f);
    EXPECT_NEAR(Engine::EvaluateUvDiagnosticHeat(
                    diagnostics.faces[0], Engine::UvDiagnosticMode::Angle),
                0.0f, 1e-6f);
    EXPECT_GT(Engine::EvaluateUvDiagnosticHeat(
                  diagnostics.faces[1], Engine::UvDiagnosticMode::Angle),
              0.5f);

    const Engine::Vec3 low = Engine::EvaluateUvHeatColor(0.0f);
    const Engine::Vec3 mid = Engine::EvaluateUvHeatColor(0.5f);
    const Engine::Vec3 high = Engine::EvaluateUvHeatColor(1.0f);
    EXPECT_GT(low.z, low.x);
    EXPECT_GT(mid.y, mid.x);
    EXPECT_GT(mid.y, mid.z);
    EXPECT_GT(high.x, high.y);
    const Engine::Vec3 nanColor = Engine::EvaluateUvHeatColor(
        std::numeric_limits<float>::quiet_NaN());
    EXPECT_FLOAT_EQ(nanColor.x, low.x);

    std::vector<Engine::Vertex3D> flat(3);
    flat[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    flat[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    flat[2].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    Engine::Mesh flatMesh(flat, {0, 1, 2});
    Engine::UvDocument flatDoc;
    flatDoc.channel = 0;
    flatDoc.uvs = {Engine::Vec2(0.0f, 0.0f), Engine::Vec2(1.0f, 0.0f),
                   Engine::Vec2(0.0f, 1.0f)};
    flatDoc.triangles = {0, 1, 2};
    Engine::UvDiagnostics flatDiag;
    ASSERT_TRUE(Engine::ComputeUvDiagnostics(flatMesh, flatDoc, flatDiag));
    ASSERT_EQ(flatDiag.degenerateFaces, 1u);
    EXPECT_TRUE(flatDiag.faces[0].degenerate);
    EXPECT_NEAR(Engine::EvaluateUvDiagnosticHeat(
                    flatDiag.faces[0], Engine::UvDiagnosticMode::Area),
                1.0f, 1e-6f);
    EXPECT_NEAR(Engine::EvaluateUvDiagnosticHeat(
                    flatDiag.faces[0], Engine::UvDiagnosticMode::Angle),
                1.0f, 1e-6f);

    Engine::UvDocument bad = doc;
    bad.uvs[0].x = std::numeric_limits<float>::quiet_NaN();
    Engine::UvDiagnostics sentinel;
    sentinel.degenerateFaces = 77;
    EXPECT_FALSE(Engine::ComputeUvDiagnostics(mesh, bad, sentinel));
    EXPECT_EQ(sentinel.degenerateFaces, 77u);
}

TEST(EditorUvDiagnostics, CheckerTextureHasDigitsGridAndDeterminism) {
    Engine::UvCheckerTexture texture;
    ASSERT_TRUE(Engine::GenerateUvCheckerTexture(texture, 256, 256, 8, 8));
    EXPECT_EQ(texture.width, 256u);
    EXPECT_EQ(texture.height, 256u);
    EXPECT_EQ(texture.cellsX, 8u);
    EXPECT_EQ(texture.cellsY, 8u);
    ASSERT_EQ(texture.rgba.size(), 256u * 256u * 4u);

    uint8 pixel[4] = {0, 0, 0, 0};
    ASSERT_TRUE(Engine::SampleUvCheckerTexel(texture, 5, 5, pixel));
    EXPECT_EQ(pixel[0], 209);
    EXPECT_EQ(pixel[1], 209);
    EXPECT_EQ(pixel[2], 209);
    EXPECT_EQ(pixel[3], 255);
    ASSERT_TRUE(Engine::SampleUvCheckerTexel(texture, 37, 5, pixel));
    EXPECT_EQ(pixel[0], 71);
    EXPECT_EQ(pixel[1], 77);
    EXPECT_EQ(pixel[2], 87);
    EXPECT_EQ(pixel[3], 255);

    ASSERT_TRUE(Engine::SampleUvCheckerTexel(texture, 0, 10, pixel));
    EXPECT_EQ(pixel[0], 15);
    EXPECT_EQ(pixel[1], 15);
    EXPECT_EQ(pixel[2], 18);
    EXPECT_EQ(pixel[3], 255);

    bool foundDigitInk = false;
    bool foundUnexpected = false;
    for (uint32 y = 0; y < 32; ++y) {
        for (uint32 x = 0; x < 32; ++x) {
            uint8 px[4];
            ASSERT_TRUE(Engine::SampleUvCheckerTexel(texture, x, y, px));
            const bool isGrid = px[0] == 15 && px[1] == 15 && px[2] == 18;
            const bool isCell = px[0] == 209 && px[1] == 209 && px[2] == 209;
            if (!isGrid && !isCell) {
                if (px[0] == 13 && px[1] == 13 && px[2] == 13)
                    foundDigitInk = true;
                else
                    foundUnexpected = true;
            }
        }
    }
    EXPECT_TRUE(foundDigitInk) << "cell 0 must draw its coordinate digit";
    EXPECT_FALSE(foundUnexpected);

    Engine::UvCheckerTexture second;
    ASSERT_TRUE(Engine::GenerateUvCheckerTexture(second, 256, 256, 8, 8));
    EXPECT_EQ(texture.rgba, second.rgba);
    Engine::UvCheckerTexture different;
    ASSERT_TRUE(Engine::GenerateUvCheckerTexture(different, 256, 256, 4, 4));
    EXPECT_NE(texture.rgba, different.rgba);

    Engine::UvCheckerTexture sentinel;
    sentinel.width = 999;
    EXPECT_FALSE(Engine::GenerateUvCheckerTexture(sentinel, 0, 256, 8, 8));
    EXPECT_FALSE(Engine::GenerateUvCheckerTexture(sentinel, 256, 256, 0, 8));
    EXPECT_FALSE(Engine::GenerateUvCheckerTexture(sentinel, 8, 8, 16, 1));
    EXPECT_FALSE(Engine::GenerateUvCheckerTexture(sentinel, 8, 8, 2, 2, 4));
    EXPECT_FALSE(Engine::GenerateUvCheckerTexture(
        sentinel, 64, 64, 4, 4, 1,
        Engine::Vec4(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f,
                     1.0f)));
    EXPECT_EQ(sentinel.width, 999u);
    EXPECT_TRUE(sentinel.rgba.empty());
}

TEST(ViewportPanelMeshEdit, ViewportLoopCutBevelAndSelectionExtrude) {
    auto makeGrid = []() {
        Engine::Mesh mesh;
        std::vector<Engine::Vertex3D> vertices;
        for (int y = 0; y < 3; ++y) {
            for (int x = 0; x < 3; ++x) {
                Engine::Vertex3D v;
                v.position = Engine::Vec3(static_cast<float>(x),
                                          static_cast<float>(y), 0.0f);
                v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
                v.texCoord = Engine::Vec2(x * 0.5f, y * 0.5f);
                vertices.push_back(v);
            }
        }
        mesh.SetVertices(vertices);
        mesh.SetIndices({0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4,
                         3, 4, 7, 3, 7, 6, 4, 5, 8, 4, 8, 7});
        return mesh;
    };

    auto obj = std::make_shared<Engine::GameObject>("LoopBevel");
    auto* mc = obj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Engine::Mesh>(makeGrid()));
    Engine::ViewportPanel vp("loop-bevel");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(Engine::SelectionMode::Edge);
    // Grid face 1 edge 1 = (4, 3) -> normalized seed (3, 4).
    vp.SetSelectedSubElement({Engine::SelectionMode::Edge, 4, 0, 0.0f});
    ASSERT_TRUE(vp.LoopCutSelectedMeshEdge());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 14u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 48u);
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());

    auto resetCube = [&]() {
        mc->SetMesh(std::make_shared<Engine::Mesh>(
            Engine::Mesh::CreateCube(1.0f)));
        vp.ClearSelectedSubElement();
    };
    resetCube();
    vp.SetSelectionMode(Engine::SelectionMode::Face);
    vp.SetSelectedSubElement({Engine::SelectionMode::Face, 0, 0, 0.0f});
    vp.AddSelectedSubElement({Engine::SelectionMode::Face, 2, 2, 0.0f});
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 2u);
    ASSERT_TRUE(vp.ExtrudeSelectedMeshFaces(0.5f));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 30u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 78u);
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());

    resetCube();
    vp.SetSelectionMode(Engine::SelectionMode::Face);
    vp.SetSelectedSubElement({Engine::SelectionMode::Face, 0, 0, 0.0f});
    ASSERT_TRUE(vp.BevelSelectedMeshFaces(0.25f, 0.0f));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 27u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 54u);
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    EXPECT_FALSE(vp.BevelSelectedMeshFaces(0.25f, 0.0f));

    resetCube();
    vp.SetSelectionMode(Engine::SelectionMode::Face);
    vp.SetSelectedSubElement({Engine::SelectionMode::Face, 0, 0, 0.0f});
    EXPECT_FALSE(vp.BevelSelectedMeshFaces(0.0f, 0.0f));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 24u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 36u);

    resetCube();
    vp.SetSelectionMode(Engine::SelectionMode::Face);
    vp.SetSelectedSubElement({Engine::SelectionMode::Face, 0, 0, 0.0f});
    ASSERT_TRUE(vp.BevelSelectedMeshFaces(0.25f, 0.0f, 2u));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 30u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 72u);
    resetCube();
    vp.SetSelectionMode(Engine::SelectionMode::Face);
    vp.SetSelectedSubElement({Engine::SelectionMode::Face, 0, 0, 0.0f});
    EXPECT_FALSE(vp.BevelSelectedMeshFaces(0.25f, 0.0f, 0u));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 24u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 36u);
}

TEST(ViewportPanelMeshEdit, SaveMeshAssetCallbackRequiresSelectedMesh) {
    Engine::ViewportPanel vp("save-asset");
    EXPECT_FALSE(vp.CanSaveSelectedMeshAsset());
    EXPECT_FALSE(vp.SaveSelectedMeshAsset());

    auto meshObj = std::make_shared<Engine::GameObject>("Savable");
    auto* mc = meshObj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Engine::Mesh>(
        Engine::Mesh::CreateCube(1.0f)));
    vp.SetSelectedObject(meshObj);
    EXPECT_FALSE(vp.CanSaveSelectedMeshAsset())
        << "no host callback means writeback is unavailable";

    int calls = 0;
    Engine::GameObject* seen = nullptr;
    bool result = true;
    vp.SetSaveMeshAssetCallback([&](Engine::GameObject& object) {
        ++calls;
        seen = &object;
        return result;
    });
    EXPECT_TRUE(vp.CanSaveSelectedMeshAsset());
    EXPECT_TRUE(vp.SaveSelectedMeshAsset());
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(seen, meshObj.get());

    result = false;
    EXPECT_FALSE(vp.SaveSelectedMeshAsset());
    EXPECT_EQ(calls, 2);

    auto noMesh = std::make_shared<Engine::GameObject>("NoMeshComponent");
    vp.SetSelectedObject(noMesh);
    EXPECT_FALSE(vp.CanSaveSelectedMeshAsset());
    EXPECT_FALSE(vp.SaveSelectedMeshAsset());
    EXPECT_EQ(calls, 2);

    auto emptyMesh = std::make_shared<Engine::GameObject>("EmptyMesh");
    auto* emptyMc = emptyMesh->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(emptyMc, nullptr);
    emptyMc->SetMesh(std::make_shared<Engine::Mesh>());
    vp.SetSelectedObject(emptyMesh);
    EXPECT_FALSE(vp.CanSaveSelectedMeshAsset());
    vp.SetSaveMeshAssetCallback({});
    vp.SetSelectedObject(meshObj);
    EXPECT_FALSE(vp.CanSaveSelectedMeshAsset());
}

TEST(EditorUvUnwrap, SphericalProjectionMapsPolesAndEquator) {
    using namespace Engine;
    // Points on the unit sphere: +X pole, -X pole and four equator points.
    std::vector<Vertex3D> sphereVerts(6);
    sphereVerts[0].position = Vec3(1, 0, 0);    // +X pole
    sphereVerts[1].position = Vec3(-1, 0, 0);   // -X pole
    sphereVerts[2].position = Vec3(0, 1, 0);    // equator
    sphereVerts[3].position = Vec3(0, 0, 1);    // equator
    sphereVerts[4].position = Vec3(0, -1, 0);   // equator
    sphereVerts[5].position = Vec3(0, 0, 0);    // origin (degenerate)
    for (Vertex3D& v : sphereVerts) v.normal = Vec3(0, 1, 0);
    Mesh mesh(sphereVerts, {0, 1, 2, 3, 4, 5});
    UvDocument doc;
    ASSERT_TRUE(ExtractUvDocument(mesh, 0, doc));
    ASSERT_TRUE(ProjectSphericalUvDocument(mesh, doc,
                                           UvProjectionAxis::X));
    ASSERT_EQ(doc.uvs.size(), 6u);
    // +X pole: latitude 1.0, longitude clamped to 0.5.
    EXPECT_NEAR(doc.uvs[0].x, 0.5f, 1e-5f);
    EXPECT_NEAR(doc.uvs[0].y, 1.0f, 1e-5f);
    // -X pole: latitude 0.0.
    EXPECT_NEAR(doc.uvs[1].x, 0.5f, 1e-5f);
    EXPECT_NEAR(doc.uvs[1].y, 0.0f, 1e-5f);
    // Equator points: latitude 0.5; longitudes 0.5 / 0.75 / 1.0
    // (atan2 over the (z,y) pair: 0, +PI/2, +PI).
    EXPECT_NEAR(doc.uvs[2].y, 0.5f, 1e-5f);
    EXPECT_NEAR(doc.uvs[2].x, 0.5f, 1e-5f);
    EXPECT_NEAR(doc.uvs[3].x, 0.75f, 1e-5f);
    EXPECT_NEAR(doc.uvs[4].x, 1.0f, 1e-5f);
    // Origin maps to the equator seam with latitude 0.5 (degenerate-safe).
    EXPECT_NEAR(doc.uvs[5].x, 0.5f, 1e-5f);
    EXPECT_NEAR(doc.uvs[5].y, 0.5f, 1e-5f);

    // Rejections leave the document untouched.
    UvDocument rejected = doc;
    EXPECT_FALSE(ProjectSphericalUvDocument(mesh, rejected,
                                            UvProjectionAxis::X, 0.0f));
    EXPECT_FALSE(ProjectSphericalUvDocument(
        mesh, rejected, UvProjectionAxis::X,
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(ProjectSphericalUvDocument(
        mesh, rejected, UvProjectionAxis::X, 1.0f,
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_EQ(rejected.uvs.size(), doc.uvs.size());
    EXPECT_NEAR(rejected.uvs[0].x, doc.uvs[0].x, 1e-6f);
    std::vector<Vertex3D> badVerts = sphereVerts;
    badVerts[2].position.x = std::numeric_limits<float>::quiet_NaN();
    Mesh badMesh(badVerts, mesh.GetIndices());
    EXPECT_FALSE(ProjectSphericalUvDocument(badMesh, rejected,
                                            UvProjectionAxis::X));
    Mesh invalid(sphereVerts, {0, 1, 9});
    EXPECT_FALSE(ProjectSphericalUvDocument(invalid, rejected,
                                            UvProjectionAxis::X));

    // State controller round trip writes through to the mesh.
    UvEditorState state;
    auto bound = std::make_shared<Mesh>(mesh);
    ASSERT_TRUE(state.BindTarget(bound, "SphereMesh", 0));
    ASSERT_TRUE(state.ProjectSpherical(UvProjectionAxis::X));
    EXPECT_NEAR(bound->GetVertices()[0].texCoord.x, 0.5f, 1e-5f);
    EXPECT_NEAR(bound->GetVertices()[0].texCoord.y, 1.0f, 1e-5f);
    UvEditorState unbound;
    EXPECT_FALSE(unbound.ProjectSpherical(UvProjectionAxis::X));
}

TEST(EditorUvUnwrap, AverageIslandScaleEqualizesDensity) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(6);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(1, 0, 0);
    vertices[2].position = Vec3(0, 1, 0);
    vertices[3].position = Vec3(0, 0, 0);
    vertices[4].position = Vec3(2, 0, 0);
    vertices[5].position = Vec3(0, 2, 0);
    for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
    vertices[0].texCoord = Vec2(0, 0);
    vertices[1].texCoord = Vec2(1, 0);
    vertices[2].texCoord = Vec2(0, 1);
    vertices[3].texCoord = Vec2(0, 0);
    vertices[4].texCoord = Vec2(1, 0);
    vertices[5].texCoord = Vec2(0, 1);
    Mesh mesh(vertices, {0, 1, 2, 3, 4, 5});
    UvDocument doc;
    ASSERT_TRUE(ExtractUvDocument(mesh, 0, doc));
    std::vector<UvIsland> outIslands;
    ASSERT_TRUE(AverageUvIslandScale(mesh, doc, &outIslands));
    ASSERT_EQ(outIslands.size(), 2u);
    EXPECT_NEAR(outIslands[0].uvArea, 0.2f, 1e-4f);
    EXPECT_NEAR(outIslands[1].uvArea, 0.8f, 1e-4f);
    EXPECT_NEAR((outIslands[0].boundsMin.x + outIslands[0].boundsMax.x) * 0.5f,
                0.5f, 1e-5f);
    EXPECT_NEAR((outIslands[1].boundsMin.y + outIslands[1].boundsMax.y) * 0.5f,
                0.5f, 1e-5f);
    EXPECT_NEAR(doc.uvs[0].x, 0.1837722f, 1e-4f);
    EXPECT_NEAR(doc.uvs[3].x, -0.1324555f, 1e-4f);
    EXPECT_NEAR(doc.uvs[4].x, 1.1324555f, 1e-4f);

    UvDocument zeroDoc = doc;
    for (Vec2& uv : zeroDoc.uvs) uv = Vec2(0, 0);
    EXPECT_FALSE(AverageUvIslandScale(mesh, zeroDoc));
    for (const Vec2& uv : zeroDoc.uvs) EXPECT_FLOAT_EQ(uv.x, 0.0f);
    UvDocument badDoc = doc;
    badDoc.triangles.pop_back();
    const Vec2 beforeUv = doc.uvs[0];
    EXPECT_FALSE(AverageUvIslandScale(mesh, badDoc));
    EXPECT_FLOAT_EQ(doc.uvs[0].x, beforeUv.x);
    std::vector<UvIsland> sentinel(1u);
    EXPECT_FALSE(AverageUvIslandScale(mesh, zeroDoc, &sentinel));
    EXPECT_EQ(sentinel.size(), 1u);
    std::vector<Vertex3D> degenerate = vertices;
    for (Vertex3D& v : degenerate) v.position = Vec3(0, 0, 0);
    Mesh degenerateMesh(degenerate, {0, 1, 2, 3, 4, 5});
    UvDocument degenerateDoc = doc;
    EXPECT_FALSE(AverageUvIslandScale(degenerateMesh, degenerateDoc));
    EXPECT_FLOAT_EQ(degenerateDoc.uvs[0].x, beforeUv.x);

    auto meshPtr = std::make_shared<Mesh>(mesh);
    UvEditorState state;
    ASSERT_TRUE(state.BindTarget(meshPtr, "AverageUv", 0));
    ASSERT_TRUE(state.AverageIslandScale());
    EXPECT_NEAR(meshPtr->GetVertices()[0].texCoord.x, 0.1837722f, 1e-4f);
    UvEditorState empty;
    EXPECT_FALSE(empty.AverageIslandScale());
}

TEST(EditorUvSelection, GrowShrinkSelectionAcrossModes) {
    using namespace Engine;
    // Triangles (0,1,2),(0,2,3),(2,3,4): faces 0/1 share edge {0,2},
    // faces 1/2 share edge {2,3}, faces 0/2 only share vertex 2.
    UvDocument doc;
    doc.channel = 0;
    doc.uvs = {Vec2(0, 0), Vec2(1, 0), Vec2(1, 1), Vec2(0, 1), Vec2(2, 1)};
    doc.triangles = {0, 1, 2, 0, 2, 3, 2, 3, 4};
    UvSelectionController controller(doc);
    auto sortedCopy = [](std::vector<uint32> values) {
        std::sort(values.begin(), values.end());
        return values;
    };

    // Vertex mode: {1} -> {0,1,2} -> everything -> no-op.
    ASSERT_TRUE(controller.SetMode(UvSelectionMode::Vertex));
    ASSERT_TRUE(controller.SelectVertices({1}));
    ASSERT_TRUE(controller.GrowSelection());
    EXPECT_EQ(sortedCopy(controller.SelectedVertices()),
              (std::vector<uint32>{0u, 1u, 2u}));
    ASSERT_TRUE(controller.GrowSelection());
    EXPECT_EQ(sortedCopy(controller.SelectedVertices()),
              (std::vector<uint32>{0u, 1u, 2u, 3u, 4u}));
    EXPECT_FALSE(controller.GrowSelection());
    EXPECT_FALSE(controller.ShrinkSelection()); // everyone has a neighbor

    // Working shrink: {0,1,4} drops 4 (neighbors 2,3 unselected).
    ASSERT_TRUE(controller.SelectVertices({0, 1, 4}));
    ASSERT_TRUE(controller.ShrinkSelection());
    EXPECT_EQ(sortedCopy(controller.SelectedVertices()),
              (std::vector<uint32>{0u, 1u}));
    EXPECT_FALSE(controller.ShrinkSelection());
    // Shrink that would empty the selection is rejected.
    ASSERT_TRUE(controller.SelectVertices({1, 4}));
    EXPECT_FALSE(controller.ShrinkSelection());
    EXPECT_EQ(controller.SelectedVertices().size(), 2u);

    // Edge mode: (1,2) grows to every edge through vertices 0/1/2/3/4.
    ASSERT_TRUE(controller.SetMode(UvSelectionMode::Edge));
    ASSERT_TRUE(controller.SelectEdges({MakeUvEdge(1, 2)}));
    ASSERT_TRUE(controller.GrowSelection());
    EXPECT_EQ(controller.SelectedEdges().size(), 5u);
    // Working shrink: {(1,2),(0,1),(3,4)} drops the isolated (3,4).
    ASSERT_TRUE(controller.SelectEdges(
        {MakeUvEdge(1, 2), MakeUvEdge(0, 1), MakeUvEdge(3, 4)}));
    ASSERT_TRUE(controller.ShrinkSelection());
    EXPECT_EQ(controller.SelectedEdges().size(), 2u);
    EXPECT_FALSE(controller.ShrinkSelection());
    // Two isolated edges shrink to nothing: rejected, selection kept.
    ASSERT_TRUE(controller.SelectEdges({MakeUvEdge(1, 2), MakeUvEdge(3, 4)}));
    EXPECT_FALSE(controller.ShrinkSelection());
    EXPECT_EQ(controller.SelectedEdges().size(), 2u);

    // Face mode: grows across shared edges only.
    ASSERT_TRUE(controller.SetMode(UvSelectionMode::Face));
    ASSERT_TRUE(controller.SelectFaces({0}));
    ASSERT_TRUE(controller.GrowSelection());
    std::vector<uint32> faces = controller.SelectedFaces();
    std::sort(faces.begin(), faces.end());
    EXPECT_EQ(faces, (std::vector<uint32>{0u, 1u}));
    ASSERT_TRUE(controller.GrowSelection());
    faces = controller.SelectedFaces();
    std::sort(faces.begin(), faces.end());
    EXPECT_EQ(faces, (std::vector<uint32>{0u, 1u, 2u}));
    EXPECT_FALSE(controller.GrowSelection());
    EXPECT_FALSE(controller.ShrinkSelection()); // fully adjacent ring
    ASSERT_TRUE(controller.SelectFaces({0, 2}));
    EXPECT_FALSE(controller.ShrinkSelection()); // would empty
    EXPECT_EQ(controller.SelectedFaces().size(), 2u);

    // Island mode rejects both operations.
    ASSERT_TRUE(controller.SetMode(UvSelectionMode::Island));
    EXPECT_FALSE(controller.GrowSelection());
    EXPECT_FALSE(controller.ShrinkSelection());

    // Empty selection rejects.
    ASSERT_TRUE(controller.SetMode(UvSelectionMode::Vertex));
    EXPECT_FALSE(controller.GrowSelection());
    EXPECT_FALSE(controller.ShrinkSelection());

    // State controller wrapper round-trip through the panel API.
    UvEditorState state;
    std::vector<Vertex3D> quadVerts(4);
    quadVerts[0].position = Vec3(0, 0, 0);
    quadVerts[1].position = Vec3(1, 0, 0);
    quadVerts[2].position = Vec3(1, 1, 0);
    quadVerts[3].position = Vec3(0, 1, 0);
    for (Vertex3D& v : quadVerts) v.normal = Vec3(0, 0, 1);
    auto mesh = std::make_shared<Mesh>(quadVerts,
                                       std::vector<uint32>{0, 1, 2, 0, 2, 3});
    ASSERT_TRUE(state.BindTarget(mesh, "GrowMesh", 0));
    EXPECT_TRUE(state.SetSelectionMode(UvSelectionMode::Vertex));
    ASSERT_TRUE(state.PickElement(Vec2(0.05f, 0.05f), 0.25f));
    EXPECT_TRUE(state.GrowSelection());
    EXPECT_EQ(state.Controller().SelectedVertices().size(), 4u);
    EXPECT_FALSE(state.GrowSelection());
    EXPECT_FALSE(state.ShrinkSelection());
}

TEST(EditorUvUnwrap, PackRotationReorientsTallIslands) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(3);
    vertices[0].position = Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Vec3(0.0f, 1.0f, 0.0f);
    vertices[0].texCoord = Vec2(0.0f, 0.0f);
    vertices[1].texCoord = Vec2(0.0f, 2.0f);
    vertices[2].texCoord = Vec2(0.5f, 2.0f);
    Mesh mesh(vertices, std::vector<uint32>{0, 1, 2});
    UvDocument doc;
    ASSERT_TRUE(ExtractUvDocument(mesh, 0, doc));
    const float32 padding = 0.02f;
    std::vector<UvIsland> unrotated;
    ASSERT_TRUE(PackUvIslands(mesh, doc, padding, &unrotated, false));
    ASSERT_EQ(unrotated.size(), 1u);
    const float32 origWidth = unrotated[0].boundsMax.x - unrotated[0].boundsMin.x;
    const float32 origHeight = unrotated[0].boundsMax.y - unrotated[0].boundsMin.y;
    EXPECT_GT(origHeight, origWidth);

    UvDocument rotatedDoc = doc;
    // Re-extract the original UVs before packing with rotation enabled.
    ASSERT_TRUE(ExtractUvDocument(mesh, 0, rotatedDoc));
    std::vector<UvIsland> rotated;
    ASSERT_TRUE(PackUvIslands(mesh, rotatedDoc, padding, &rotated, true));
    ASSERT_EQ(rotated.size(), 1u);
    const float32 rotWidth = rotated[0].boundsMax.x - rotated[0].boundsMin.x;
    const float32 rotHeight = rotated[0].boundsMax.y - rotated[0].boundsMin.y;
    EXPECT_GT(rotWidth, rotHeight);
    EXPECT_NEAR(rotWidth / rotHeight, origHeight / origWidth, 1e-3f);
    EXPECT_GE(rotated[0].boundsMin.x, padding - 1e-5f);
    EXPECT_GE(rotated[0].boundsMin.y, padding - 1e-5f);
    EXPECT_LE(rotated[0].boundsMax.x, 1.0f - padding + 1e-5f);
    EXPECT_LE(rotated[0].boundsMax.y, 1.0f - padding + 1e-5f);
    for (const Vec2& uv : rotatedDoc.uvs) EXPECT_TRUE(IsFiniteUv(uv));
    UvDocument again = doc;
    ASSERT_TRUE(ExtractUvDocument(mesh, 0, again));
    ASSERT_TRUE(PackUvIslands(mesh, again, padding, nullptr, true));
    EXPECT_EQ(again.uvs, rotatedDoc.uvs);
    UvDocument bad = doc;
    EXPECT_FALSE(PackUvIslands(mesh, bad, -0.1f, nullptr, true));
    EXPECT_FALSE(PackUvIslands(mesh, bad, 0.5f, nullptr, true));

    // State wrapper forwards the rotation flag and writes through.
    auto sharedMesh = std::make_shared<Mesh>(mesh);
    UvEditorState state;
    ASSERT_TRUE(state.BindTarget(sharedMesh, "TallIsland", 0));
    ASSERT_TRUE(state.Pack(padding, true));
    ASSERT_EQ(state.Document().uvs.size(), 3u);
    EXPECT_EQ(sharedMesh->GetVertices()[0].texCoord,
              state.Document().uvs[0]);
}

TEST(EditorUvEditorState, BindsEditsUndoesAndWritesThroughMesh) {
    auto mesh = std::make_shared<Engine::Mesh>(
        Engine::Mesh::CreateCube(1.0f));
    Engine::UvEditorState state;
    EXPECT_FALSE(state.HasTarget());
    EXPECT_FALSE(state.BindTarget(mesh, "Cube", 3));
    EXPECT_FALSE(state.HasTarget());

    ASSERT_TRUE(state.BindTarget(mesh, "Cube", 0));
    ASSERT_TRUE(state.HasDocument());
    EXPECT_EQ(state.TargetName(), std::string("Cube"));
    EXPECT_EQ(state.Document().uvs.size(), mesh->GetVertexCount());

    ASSERT_TRUE(state.SetSelectionMode(Engine::UvSelectionMode::Vertex));
    const Engine::Vec2 firstUv = state.Document().uvs[0];
    ASSERT_TRUE(state.PickElement(firstUv, 0.05f, false));
    ASSERT_EQ(state.Controller().SelectedVertices().size(), 1u);
    ASSERT_TRUE(state.MoveSelection(Engine::Vec2(0.25f, -0.5f)));
    EXPECT_NEAR(state.Document().uvs[0].x, firstUv.x + 0.25f, 1e-5f);
    EXPECT_NEAR(mesh->GetVertices()[0].texCoord.x,
                firstUv.x + 0.25f, 1e-5f);

    ASSERT_TRUE(state.CanUndo());
    ASSERT_TRUE(state.Undo());
    EXPECT_NEAR(mesh->GetVertices()[0].texCoord.x, firstUv.x, 1e-5f);
    ASSERT_TRUE(state.CanRedo());
    ASSERT_TRUE(state.Redo());
    EXPECT_NEAR(state.Document().uvs[0].x, firstUv.x + 0.25f, 1e-5f);

    ASSERT_TRUE(state.PinSelection());
    EXPECT_FALSE(state.MoveSelection(Engine::Vec2(1.0f, 1.0f)));
    ASSERT_TRUE(state.UnpinSelection());
    EXPECT_TRUE(state.MoveSelection(Engine::Vec2(0.1f, 0.1f)));

    Engine::UvDocumentMetrics metrics;
    EXPECT_TRUE(state.ComputeMetrics(metrics));
    Engine::UvDiagnostics diagnostics;
    EXPECT_TRUE(state.ComputeDiagnostics(diagnostics));

    std::vector<uint32> selectedVerts;
    std::vector<uint32> selectedFaces;
    EXPECT_TRUE(state.CollectSelectionForSync(selectedVerts, selectedFaces));
    EXPECT_FALSE(selectedVerts.empty());
}

TEST(EditorUvEditorState, ChannelProjectionAndFailClosedOperations) {
    std::vector<Engine::Vertex3D> vertices(6);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(10.0f, 0.0f, 0.0f);
    vertices[4].position = Engine::Vec3(12.0f, 0.0f, 0.0f);
    vertices[5].position = Engine::Vec3(10.0f, 2.0f, 0.0f);
    auto mesh = std::make_shared<Engine::Mesh>(
        vertices, std::vector<uint32>{0, 1, 2, 3, 4, 5});
    Engine::UvEditorState state;
    ASSERT_TRUE(state.BindTarget(mesh, "Tris", 0));
    ASSERT_TRUE(state.ProjectPlanar(Engine::UvProjectionAxis::Z, 1.0f));
    const auto meshVerts = mesh->GetVertices();
    for (size_t i = 0; i < vertices.size(); ++i) {
        EXPECT_NEAR(meshVerts[i].texCoord.x, state.Document().uvs[i].x,
                    1e-5f);
        EXPECT_NEAR(meshVerts[i].texCoord.y, state.Document().uvs[i].y,
                    1e-5f);
    }

    ASSERT_TRUE(state.SetChannel(1));
    EXPECT_EQ(state.Channel(), 1u);
    EXPECT_EQ(state.Document().channel, 1u);
    ASSERT_TRUE(state.SetSelectionMode(Engine::UvSelectionMode::Vertex));
    ASSERT_TRUE(state.SelectAll());
    ASSERT_TRUE(state.MoveSelection(Engine::Vec2(0.5f, 0.25f)));
    const auto afterWrite = mesh->GetVertices();
    EXPECT_NEAR(afterWrite[0].uv1.x, 0.5f, 1e-5f);
    EXPECT_NEAR(afterWrite[0].uv1.y, 0.25f, 1e-5f);
    EXPECT_FLOAT_EQ(afterWrite[0].texCoord.x, meshVerts[0].texCoord.x)
        << "editing UV1 must not touch UV0";

    EXPECT_FALSE(state.SetChannel(5));
    EXPECT_EQ(state.Channel(), 1u);
    const auto beforeUvs = state.Document().uvs;
    EXPECT_FALSE(state.ProjectPlanar(Engine::UvProjectionAxis::X, 0.0f));
    EXPECT_EQ(state.Document().uvs, beforeUvs);
    EXPECT_TRUE(state.Unfold());
    EXPECT_TRUE(state.Pack(0.02f));
    Engine::UvDocumentMetrics metrics;
    ASSERT_TRUE(state.ComputeMetrics(metrics));
    EXPECT_EQ(metrics.overlappingPairs, 0u);
}

TEST(EditorUvEditorState, SyncTargetReloadsAndPickingCoversModes) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
    vertices[0].texCoord = Engine::Vec2(0.0f, 0.0f);
    vertices[1].texCoord = Engine::Vec2(1.0f, 0.0f);
    vertices[2].texCoord = Engine::Vec2(0.0f, 1.0f);
    vertices[3].texCoord = Engine::Vec2(1.0f, 1.0f);
    auto mesh = std::make_shared<Engine::Mesh>(
        vertices, std::vector<uint32>{0, 1, 2, 1, 2, 3});
    Engine::UvEditorState state;
    ASSERT_TRUE(state.BindTarget(mesh, "Quad", 0));
    ASSERT_TRUE(state.SetSelectionMode(Engine::UvSelectionMode::Vertex));
    ASSERT_TRUE(state.PickElement(Engine::Vec2(0.0f, 0.0f), 0.05f, false));
    EXPECT_EQ(state.Controller().SelectedVertices().size(), 1u);

    ASSERT_TRUE(state.SyncTarget(mesh, "Quad"));
    EXPECT_EQ(state.Controller().SelectedVertices().size(), 1u)
        << "unchanged target keeps live selection";

    auto changed = vertices;
    changed[0].texCoord = Engine::Vec2(0.2f, 0.3f);
    mesh->SetVertices(changed);
    ASSERT_TRUE(state.SyncTarget(mesh, "Quad"));
    EXPECT_NEAR(state.Document().uvs[0].x, 0.2f, 1e-5f);
    EXPECT_TRUE(state.Controller().SelectedVertices().empty());

    ASSERT_TRUE(state.SetSelectionMode(Engine::UvSelectionMode::Vertex));
    ASSERT_TRUE(state.SelectMarquee(Engine::Vec2(-0.1f, -0.1f),
                                    Engine::Vec2(0.6f, 0.6f), false));
    EXPECT_EQ(state.Controller().SelectedVertices().size(), 1u);

    ASSERT_TRUE(state.SetSelectionMode(Engine::UvSelectionMode::Edge));
    EXPECT_TRUE(state.PickElement(Engine::Vec2(0.1f, 0.65f), 0.05f, false));
    EXPECT_FALSE(state.Controller().SelectedEdges().empty());

    const Engine::UvDocument& doc = state.Document();
    const Engine::Vec2 centroid(
        (doc.uvs[0].x + doc.uvs[1].x + doc.uvs[2].x) / 3.0f,
        (doc.uvs[0].y + doc.uvs[1].y + doc.uvs[2].y) / 3.0f);
    ASSERT_TRUE(state.SetSelectionMode(Engine::UvSelectionMode::Face));
    EXPECT_TRUE(state.PickElement(centroid, 0.05f, false));
    EXPECT_EQ(state.Controller().SelectedFaces(),
              std::vector<uint32>{0});

    ASSERT_TRUE(state.SetSelectionMode(Engine::UvSelectionMode::Island));
    EXPECT_TRUE(state.PickElement(centroid, 0.05f, false));
    EXPECT_FALSE(state.Controller().SelectedIslands().empty());

    EXPECT_FALSE(state.SyncTarget(nullptr, ""));
    EXPECT_FALSE(state.HasTarget());
    EXPECT_FALSE(state.HasDocument());
}

TEST(EditorUvLayoutTools, AlignDistributeStraightenAndPinnedRespect) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
    vertices[0].texCoord = Engine::Vec2(0.1f, 0.2f);
    vertices[1].texCoord = Engine::Vec2(0.4f, 0.9f);
    vertices[2].texCoord = Engine::Vec2(0.7f, 0.3f);
    vertices[3].texCoord = Engine::Vec2(0.95f, 0.6f);
    auto mesh = std::make_shared<Engine::Mesh>(
        vertices, std::vector<uint32>{0, 1, 2, 1, 2, 3});
    Engine::UvEditorState state;
    ASSERT_TRUE(state.BindTarget(mesh, "Quad", 0));
    ASSERT_TRUE(state.SetSelectionMode(Engine::UvSelectionMode::Vertex));
    ASSERT_TRUE(state.SelectAll());

    ASSERT_TRUE(state.AlignSelectionUv(Engine::UvAlignAxis::U,
                                       Engine::UvAlignMode::Min));
    for (const auto& uv : state.Document().uvs)
        EXPECT_NEAR(uv.x, 0.1f, 1e-5f);

    ASSERT_TRUE(state.AlignSelectionUv(Engine::UvAlignAxis::V,
                                       Engine::UvAlignMode::Max));
    for (const auto& uv : state.Document().uvs)
        EXPECT_NEAR(uv.y, 0.9f, 1e-5f);

    ASSERT_TRUE(state.Undo());
    ASSERT_TRUE(state.Undo());
    const auto restored = state.Document().uvs;
    EXPECT_NEAR(restored[1].x, 0.4f, 1e-5f);
    EXPECT_NEAR(restored[1].y, 0.9f, 1e-5f);

    ASSERT_TRUE(state.DistributeSelectionUv(Engine::UvAlignAxis::U));
    const auto distributed = state.Document().uvs;
    // Sorted by U: vertex 0 (0.1), 1 (0.4), 2 (0.7), 3 (0.95).
    EXPECT_NEAR(distributed[0].x, 0.1f, 1e-5f);
    EXPECT_NEAR(distributed[1].x, 0.1f + (0.95f - 0.1f) / 3.0f, 1e-5f);
    EXPECT_NEAR(distributed[2].x, 0.1f + (0.95f - 0.1f) * 2.0f / 3.0f, 1e-5f);
    EXPECT_NEAR(distributed[3].x, 0.95f, 1e-5f);
    // V preserved by U distribution.
    EXPECT_NEAR(distributed[1].y, 0.9f, 1e-5f);

    ASSERT_TRUE(state.StraightenSelectionUv(Engine::UvAlignAxis::V));
    const float meanV =
        (restored[0].y + restored[1].y + restored[2].y + restored[3].y) * 0.25f;
    for (const auto& uv : state.Document().uvs)
        EXPECT_NEAR(uv.y, meanV, 1e-5f);

    // Pin vertex 0, clear the rest, then align: nothing moves / fails closed.
    ASSERT_TRUE(state.ClearSelection());
    ASSERT_TRUE(state.SetSelectionMode(Engine::UvSelectionMode::Vertex));
    ASSERT_TRUE(state.PickElement(state.Document().uvs[0], 0.02f, false));
    ASSERT_TRUE(state.PinSelection());
    const auto pinnedBefore = state.Document().uvs;
    const uint64 meshHashBefore = mesh->GetContentHash();
    EXPECT_FALSE(state.AlignSelectionUv(Engine::UvAlignAxis::V,
                                        Engine::UvAlignMode::Min));
    EXPECT_EQ(state.Document().uvs, pinnedBefore);
    EXPECT_EQ(mesh->GetContentHash(), meshHashBefore);

    ASSERT_TRUE(state.UnpinSelection());
    ASSERT_TRUE(state.SelectAll());
    ASSERT_TRUE(state.FlipSelectionUv(true));
    const auto flipped = state.Document().uvs;
    const float originalMinU = 0.1f;
    const float originalMaxU = 0.95f;
    EXPECT_NEAR(flipped[0].x, originalMaxU, 1e-5f);
    EXPECT_NEAR(flipped[3].x, originalMinU, 1e-5f);

    const auto beforeRotate = state.Document().uvs;
    ASSERT_TRUE(state.RotateSelection90(1));
    const auto rotated = state.Document().uvs;
    float minU = rotated[0].x, maxU = rotated[0].x;
    float minV = rotated[0].y, maxV = rotated[0].y;
    for (const auto& uv : rotated) {
        minU = (std::min)(minU, uv.x);
        maxU = (std::max)(maxU, uv.x);
        minV = (std::min)(minV, uv.y);
        maxV = (std::max)(maxV, uv.y);
    }
    float bMinU = beforeRotate[0].x, bMaxU = beforeRotate[0].x;
    float bMinV = beforeRotate[0].y, bMaxV = beforeRotate[0].y;
    for (const auto& uv : beforeRotate) {
        bMinU = (std::min)(bMinU, uv.x);
        bMaxU = (std::max)(bMaxU, uv.x);
        bMinV = (std::min)(bMinV, uv.y);
        bMaxV = (std::max)(bMaxV, uv.y);
    }
    EXPECT_NEAR(maxU - minU, bMaxV - bMinV, 1e-4f);
    EXPECT_NEAR(maxV - minV, bMaxU - bMinU, 1e-4f);
    EXPECT_FALSE(state.RotateSelection90(4));

    // Mesh writeback matches the edited document (fill remaining vertex UVs).
    const auto written = mesh->GetVertices();
    EXPECT_NEAR(written[0].texCoord.x, rotated[0].x, 1e-5f);
    EXPECT_NEAR(written[0].texCoord.y, rotated[0].y, 1e-5f);

    ASSERT_TRUE(state.Undo());
    EXPECT_EQ(state.Document().uvs, beforeRotate);
}

TEST(EditorUvLayoutTools, WeldsSelectionByDistanceAndUndo) {
    using namespace Engine;
    UvDocument doc;
    doc.channel = 0;
    doc.uvs = {Vec2(0.0f, 0.0f),     Vec2(0.0005f, 0.0f),
               Vec2(0.0009f, 0.0002f), Vec2(0.5f, 0.0f),
               Vec2(0.5004f, 0.0f),    Vec2(1.0f, 1.0f)};
    doc.triangles = {0, 1, 2, 3, 4, 5};
    UvSelectionController controller(doc);
    ASSERT_TRUE(controller.SetMode(UvSelectionMode::Vertex));
    // Invalid tolerance values fail closed without touching UVs/history.
    const auto original = doc.uvs;
    ASSERT_TRUE(controller.SelectVertices({0, 1, 2, 3, 4}));
    EXPECT_FALSE(WeldUvSelectionByDistance(controller, 0.0f));
    EXPECT_FALSE(WeldUvSelectionByDistance(controller, -0.1f));
    EXPECT_FALSE(WeldUvSelectionByDistance(
        controller, std::numeric_limits<float32>::quiet_NaN()));
    EXPECT_FALSE(WeldUvSelectionByDistance(
        controller, std::numeric_limits<float32>::infinity()));
    EXPECT_EQ(doc.uvs, original);
    EXPECT_FALSE(controller.CanUndo());
    // No pair within tolerance (tiny tolerance) -> fail closed.
    EXPECT_FALSE(WeldUvSelectionByDistance(controller, 1e-7f));
    EXPECT_EQ(doc.uvs, original);
    EXPECT_FALSE(controller.CanUndo());

    // Single-linkage clusters {0,1,2} and {3,4} weld to their averages;
    // unselected vertex 5 stays untouched. One sparse undo step.
    ASSERT_TRUE(WeldUvSelectionByDistance(controller, 0.001f));
    EXPECT_NEAR(doc.uvs[0].x, (0.0f + 0.0005f + 0.0009f) / 3.0f, 1e-6f);
    EXPECT_NEAR(doc.uvs[1].y, (0.0f + 0.0f + 0.0002f) / 3.0f, 1e-6f);
    EXPECT_EQ(doc.uvs[0], doc.uvs[1]);
    EXPECT_EQ(doc.uvs[1], doc.uvs[2]);
    EXPECT_NEAR(doc.uvs[3].x, 0.5002f, 1e-6f);
    EXPECT_EQ(doc.uvs[3], doc.uvs[4]);
    EXPECT_EQ(doc.uvs[5], original[5]);
    ASSERT_TRUE(controller.CanUndo());
    ASSERT_TRUE(controller.Undo());
    EXPECT_EQ(doc.uvs, original);
    ASSERT_TRUE(controller.Redo());
    EXPECT_EQ(doc.uvs[0], doc.uvs[2]);

    // Pinned vertices stay fixed and are excluded from weld clusters.
    ASSERT_TRUE(controller.Undo());
    ASSERT_TRUE(controller.SelectVertices({0}));
    ASSERT_TRUE(controller.PinSelectedVertices());
    ASSERT_TRUE(controller.SelectVertices({0, 1, 2}));
    ASSERT_TRUE(WeldUvSelectionByDistance(controller, 0.001f));
    EXPECT_EQ(doc.uvs[0], original[0]);
    EXPECT_NEAR(doc.uvs[1].x, 0.0007f, 1e-6f);
    EXPECT_NEAR(doc.uvs[1].y, 0.0001f, 1e-6f);
    EXPECT_EQ(doc.uvs[1], doc.uvs[2]);

    // Fewer than two unpinned affected vertices rejects; empty selection too.
    ASSERT_TRUE(controller.SelectVertices({0}));
    EXPECT_FALSE(WeldUvSelectionByDistance(controller, 0.001f));
    controller.ClearSelection();
    EXPECT_FALSE(WeldUvSelectionByDistance(controller, 0.001f));
}

TEST(EditorUvLayoutTools, MergesSelectionAtCenterAndWritesThroughState) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(4);
    vertices[0].position = Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Vec3(0.0f, 1.0f, 0.0f);
    vertices[3].position = Vec3(1.0f, 1.0f, 0.0f);
    vertices[0].texCoord = Vec2(0.0f, 0.0f);
    vertices[1].texCoord = Vec2(0.2f, 0.0f);
    vertices[2].texCoord = Vec2(0.0f, 0.4f);
    vertices[3].texCoord = Vec2(0.6f, 0.8f);
    auto mesh = std::make_shared<Mesh>(vertices,
                                       std::vector<uint32>{0, 1, 2, 1, 2, 3});
    UvEditorState state;
    ASSERT_TRUE(state.BindTarget(mesh, "MergeQuad", 0));
    ASSERT_TRUE(state.SetSelectionMode(UvSelectionMode::Vertex));
    // Single vertex / empty selection reject and leave mesh untouched.
    ASSERT_TRUE(state.SelectAll());
    ASSERT_TRUE(state.ClearSelection());
    EXPECT_FALSE(state.MergeSelectionUvAtCenter());
    ASSERT_TRUE(state.PickElement(Vec2(0.0f, 0.0f), 0.05f, false));
    EXPECT_FALSE(state.MergeSelectionUvAtCenter());

    // Pin vertex 0, select all: unpinned 1..3 merge at their centroid.
    ASSERT_TRUE(state.PinSelection());
    ASSERT_TRUE(state.SelectAll());
    const uint64 beforeHash = mesh->GetContentHash();
    const auto beforeUvs = state.Document().uvs;
    ASSERT_TRUE(state.MergeSelectionUvAtCenter());
    const float expectedU = (0.2f + 0.0f + 0.6f) / 3.0f;
    const float expectedV = (0.0f + 0.4f + 0.8f) / 3.0f;
    EXPECT_EQ(state.Document().uvs[0], beforeUvs[0]);
    EXPECT_NEAR(state.Document().uvs[1].x, expectedU, 1e-5f);
    EXPECT_NEAR(state.Document().uvs[1].y, expectedV, 1e-5f);
    EXPECT_EQ(state.Document().uvs[1], state.Document().uvs[3]);
    const auto written = mesh->GetVertices();
    EXPECT_NEAR(written[0].texCoord.x, beforeUvs[0].x, 1e-5f);
    EXPECT_NEAR(written[1].texCoord.x, expectedU, 1e-5f);
    EXPECT_NEAR(written[3].texCoord.y, expectedV, 1e-5f);
    EXPECT_NE(mesh->GetContentHash(), beforeHash);
    // Single undo restores document and mesh writeback.
    ASSERT_TRUE(state.Undo());
    EXPECT_EQ(state.Document().uvs, beforeUvs);
    EXPECT_EQ(mesh->GetContentHash(), beforeHash);

    // Weld wrapper writes through to mesh and fails closed on bad tolerance.
    ASSERT_TRUE(state.UnpinSelection());
    ASSERT_TRUE(state.SelectAll());
    EXPECT_FALSE(state.WeldSelectionUv(0.0f));
    EXPECT_EQ(state.Document().uvs, beforeUvs);
    ASSERT_TRUE(state.WeldSelectionUv(0.25f));
    EXPECT_EQ(state.Document().uvs[0], state.Document().uvs[1])
        << "vertices 0 and 1 are within 0.25 and should weld";
    EXPECT_NEAR(state.Document().uvs[0].x, 0.1f, 1e-5f);
    EXPECT_NEAR(mesh->GetVertices()[0].texCoord.x, 0.1f, 1e-5f);
    ASSERT_TRUE(state.Undo());
    EXPECT_EQ(state.Document().uvs, beforeUvs);
    EXPECT_EQ(mesh->GetContentHash(), beforeHash);
}

TEST(EditorUvSelection, SelectsOverlappingAndDegenerateElements) {
    using namespace Engine;
    UvDocument doc;
    doc.channel = 0;
    // Faces 0 and 1 overlap; face 2 is disjoint; face 3 is degenerate.
    doc.uvs = {Vec2(0.0f, 0.0f),   Vec2(1.0f, 0.0f),   Vec2(0.0f, 1.0f),
               Vec2(0.2f, 0.2f),   Vec2(1.2f, 0.2f),   Vec2(0.2f, 1.2f),
               Vec2(2.0f, 2.0f),   Vec2(3.0f, 2.0f),   Vec2(2.0f, 3.0f),
               Vec2(4.0f, 4.0f),   Vec2(5.0f, 4.0f),   Vec2(6.0f, 4.0f)};
    doc.triangles = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    UvSelectionController controller(doc);
    ASSERT_TRUE(controller.SetMode(UvSelectionMode::Face));
    ASSERT_TRUE(controller.SelectFaces({2}));
    // Additive overlap selection keeps face 2.
    ASSERT_TRUE(controller.SelectOverlapping(true));
    EXPECT_EQ(controller.SelectedFaces(), (std::vector<uint32>{0u, 1u, 2u}));
    // Non-additive replaces the selection with just overlapping faces.
    ASSERT_TRUE(controller.SelectOverlapping(false));
    EXPECT_EQ(controller.SelectedFaces(), (std::vector<uint32>{0u, 1u}));
    // Degenerate selection picks face 3 only.
    ASSERT_TRUE(controller.SelectDegenerate(false));
    EXPECT_EQ(controller.SelectedFaces(), std::vector<uint32>{3u});

    // Vertex mode maps both overlapping faces to their 6 vertices.
    ASSERT_TRUE(controller.SetMode(UvSelectionMode::Vertex));
    ASSERT_TRUE(controller.SelectOverlapping(false));
    EXPECT_EQ(controller.SelectedVertices(),
              (std::vector<uint32>{0u, 1u, 2u, 3u, 4u, 5u}));
    // Edge mode maps to the 6 unique edges of the two triangles.
    ASSERT_TRUE(controller.SetMode(UvSelectionMode::Edge));
    ASSERT_TRUE(controller.SelectOverlapping(false));
    ASSERT_EQ(controller.SelectedEdges().size(), 6u);
    // Island mode picks one island per overlapping/degenerate face.
    ASSERT_TRUE(controller.SetMode(UvSelectionMode::Island));
    ASSERT_TRUE(controller.SelectOverlapping(false));
    EXPECT_EQ(controller.SelectedIslands(), (std::vector<uint32>{0u, 1u}));
    ASSERT_TRUE(controller.SelectDegenerate(false));
    EXPECT_EQ(controller.SelectedIslands(), std::vector<uint32>{3u});

    // No overlaps / no degenerate faces fail closed and keep selection.
    ASSERT_TRUE(controller.SetMode(UvSelectionMode::Face));
    ASSERT_TRUE(controller.SelectFaces({0}));
    doc.triangles = {0, 1, 2, 6, 7, 8};
    // Controller still bound to doc; face count is now 2 and no overlaps.
    EXPECT_FALSE(controller.SelectOverlapping(false));
    EXPECT_EQ(controller.SelectedFaces(), std::vector<uint32>{0u});
    EXPECT_FALSE(controller.SelectDegenerate(false));
    EXPECT_EQ(controller.SelectedFaces(), std::vector<uint32>{0u});
    // Invalid document fails closed.
    doc.triangles = {0, 1, 99};
    EXPECT_FALSE(controller.SelectOverlapping(false));
    EXPECT_FALSE(controller.SelectDegenerate(false));

    // State wrapper over a 2-triangle mesh.
    std::vector<Vertex3D> vertices(6);
    for (int i = 0; i < 6; ++i)
        vertices[static_cast<size_t>(i)].position =
            Vec3(static_cast<float>(i), 0.0f, 0.0f);
    vertices[0].texCoord = Vec2(0.0f, 0.0f);
    vertices[1].texCoord = Vec2(1.0f, 0.0f);
    vertices[2].texCoord = Vec2(0.0f, 1.0f);
    vertices[3].texCoord = Vec2(0.2f, 0.2f);
    vertices[4].texCoord = Vec2(1.2f, 0.2f);
    vertices[5].texCoord = Vec2(0.2f, 1.2f);
    auto mesh = std::make_shared<Mesh>(
        vertices, std::vector<uint32>{0, 1, 2, 3, 4, 5});
    UvEditorState state;
    ASSERT_TRUE(state.BindTarget(mesh, "OverlapMesh", 0));
    ASSERT_TRUE(state.SetSelectionMode(UvSelectionMode::Face));
    ASSERT_TRUE(state.SelectUvOverlaps(false));
    EXPECT_EQ(state.Controller().SelectedFaces(),
              (std::vector<uint32>{0u, 1u}));
    EXPECT_FALSE(state.SelectUvDegenerate(false));
    EXPECT_EQ(state.Controller().SelectedFaces(),
              (std::vector<uint32>{0u, 1u}));
}

TEST(EditorUvDocument, ChannelCopySwapClearAndStateWrappers) {
    using namespace Engine;
    auto makeMesh = []() {
        std::vector<Vertex3D> vertices(3);
        vertices[0].position = Vec3(0.0f, 0.0f, 0.0f);
        vertices[1].position = Vec3(1.0f, 0.0f, 0.0f);
        vertices[2].position = Vec3(0.0f, 1.0f, 0.0f);
        vertices[0].texCoord = Vec2(0.1f, 0.2f);
        vertices[1].texCoord = Vec2(0.4f, 0.5f);
        vertices[2].texCoord = Vec2(0.7f, 0.8f);
        vertices[0].uv1 = Vec2(1.0f, 0.0f);
        vertices[1].uv1 = Vec2(0.0f, 1.0f);
        vertices[2].uv1 = Vec2(0.5f, 0.5f);
        vertices[0].uv2 = Vec2(0.25f, 0.75f);
        vertices[1].uv2 = Vec2(0.25f, 0.25f);
        vertices[2].uv2 = Vec2(0.75f, 0.25f);
        return Mesh(vertices, std::vector<uint32>{0, 1, 2});
    };

    Mesh mesh = makeMesh();
    ASSERT_TRUE(CopyUvChannel(mesh, 0, 2));
    auto vertices = mesh.GetVertices();
    EXPECT_EQ(vertices[0].uv2, vertices[0].texCoord);
    EXPECT_EQ(vertices[1].uv2, vertices[1].texCoord);
    EXPECT_EQ(vertices[2].uv2, vertices[2].texCoord);
    EXPECT_EQ(vertices[0].uv1, Vec2(1.0f, 0.0f));
    EXPECT_FALSE(CopyUvChannel(mesh, 0, 0));
    EXPECT_FALSE(CopyUvChannel(mesh, 0, 3));
    EXPECT_FALSE(CopyUvChannel(mesh, 3, 0));
    Mesh emptyMesh;
    EXPECT_FALSE(CopyUvChannel(emptyMesh, 0, 1));

    const auto preSwap = mesh.GetVertices();
    ASSERT_TRUE(SwapUvChannels(mesh, 0, 1));
    vertices = mesh.GetVertices();
    EXPECT_EQ(vertices[0].texCoord, preSwap[0].uv1);
    EXPECT_EQ(vertices[0].uv1, preSwap[0].texCoord);
    EXPECT_EQ(vertices[2].texCoord, preSwap[2].uv1);
    EXPECT_EQ(vertices[2].uv2, preSwap[2].uv2);
    EXPECT_FALSE(SwapUvChannels(mesh, 2, 2));
    EXPECT_FALSE(SwapUvChannels(mesh, 1, 3));

    const auto preClear = mesh.GetVertices();
    ASSERT_TRUE(ClearUvChannel(mesh, 1));
    vertices = mesh.GetVertices();
    EXPECT_EQ(vertices[0].uv1, Vec2(0.0f, 0.0f));
    EXPECT_EQ(vertices[2].uv1, Vec2(0.0f, 0.0f));
    EXPECT_EQ(vertices[0].texCoord, preClear[0].texCoord);
    EXPECT_EQ(vertices[0].uv2, preClear[0].uv2);
    EXPECT_FALSE(ClearUvChannel(mesh, 3));
    EXPECT_FALSE(ClearUvChannel(emptyMesh, 0));

    // Non-finite source/value channels fail closed without mutation.
    Mesh badFinite = makeMesh();
    auto badVerts = badFinite.GetVertices();
    badVerts[1].uv2.x = std::numeric_limits<float>::quiet_NaN();
    badFinite.SetVertices(badVerts);
    const auto badBefore = badFinite.GetVertices();
    EXPECT_FALSE(CopyUvChannel(badFinite, 2, 0));
    EXPECT_FALSE(SwapUvChannels(badFinite, 2, 0));
    EXPECT_EQ(badFinite.GetVertices()[0].texCoord, badBefore[0].texCoord);
    EXPECT_EQ(badFinite.GetVertices()[1].texCoord, badBefore[1].texCoord);
    EXPECT_EQ(badFinite.GetVertices()[0].uv2, badBefore[0].uv2);

    auto sharedMesh = std::make_shared<Mesh>(makeMesh());
    UvEditorState state;
    ASSERT_TRUE(state.BindTarget(sharedMesh, "Channels", 0));
    ASSERT_TRUE(state.SetSelectionMode(UvSelectionMode::Vertex));
    ASSERT_TRUE(state.PickElement(Vec2(0.1f, 0.2f), 0.05f, false));
    ASSERT_EQ(state.Controller().SelectedVertices().size(), 1u);
    ASSERT_TRUE(state.CopyChannelTo(2));
    EXPECT_EQ(sharedMesh->GetVertices()[0].uv2, Vec2(0.1f, 0.2f));
    EXPECT_EQ(sharedMesh->GetVertices()[2].uv2, Vec2(0.7f, 0.8f));
    EXPECT_EQ(state.Channel(), 0u);
    ASSERT_TRUE(state.SyncTarget(sharedMesh, "Channels"));
    EXPECT_EQ(state.Controller().SelectedVertices().size(), 1u);
    EXPECT_FALSE(state.CopyChannelTo(0));
    EXPECT_FALSE(state.CopyChannelTo(3));

    const auto beforeSwap = sharedMesh->GetVertices();
    ASSERT_TRUE(state.SwapChannelWith(1));
    EXPECT_EQ(state.Channel(), 0u);
    EXPECT_EQ(state.Document().uvs[0], beforeSwap[0].uv1);
    EXPECT_EQ(sharedMesh->GetVertices()[0].texCoord, beforeSwap[0].uv1);
    EXPECT_EQ(sharedMesh->GetVertices()[0].uv1, beforeSwap[0].texCoord);
    EXPECT_EQ(sharedMesh->GetVertices()[1].uv2, beforeSwap[1].uv2);
    EXPECT_TRUE(state.Controller().Mode() == UvSelectionMode::Vertex);
    EXPECT_TRUE(state.Controller().SelectedVertices().empty());
    EXPECT_FALSE(state.SwapChannelWith(0));
    EXPECT_FALSE(state.SwapChannelWith(3));

    const auto beforeClear = sharedMesh->GetVertices();
    ASSERT_TRUE(state.ClearChannel(1));
    EXPECT_EQ(sharedMesh->GetVertices()[0].uv1, Vec2(0.0f, 0.0f));
    EXPECT_EQ(state.Document().uvs[0], beforeClear[0].texCoord);
    ASSERT_TRUE(state.SyncTarget(sharedMesh, "Channels"));
    EXPECT_EQ(state.Document().uvs[0], beforeClear[0].texCoord);
    ASSERT_TRUE(state.ClearChannel(0));
    EXPECT_EQ(state.Document().uvs[0], Vec2(0.0f, 0.0f));
    EXPECT_EQ(state.Document().uvs[2], Vec2(0.0f, 0.0f));
    EXPECT_EQ(sharedMesh->GetVertices()[0].texCoord, Vec2(0.0f, 0.0f));
    EXPECT_EQ(sharedMesh->GetVertices()[0].uv2, beforeClear[0].uv2);
    EXPECT_FALSE(state.ClearChannel(3));

    UvEditorState emptyState;
    EXPECT_FALSE(emptyState.CopyChannelTo(1));
    EXPECT_FALSE(emptyState.SwapChannelWith(1));
    EXPECT_FALSE(emptyState.ClearChannel(0));
}

TEST(EditorUvLayoutTools, NormalizesSelectionToTileWithPaddingPinnedAndUndo) {
    using namespace Engine;
    UvDocument doc;
    doc.channel = 0;
    doc.uvs = {Vec2(2.0f, 4.0f),   Vec2(6.0f, 4.0f),
               Vec2(2.0f, 6.0f),   Vec2(6.0f, 6.0f),
               Vec2(30.0f, 30.0f), Vec2(32.0f, 30.0f)};
    doc.triangles = {0, 1, 2, 2, 1, 3, 4, 5, 0};
    UvSelectionController controller(doc);
    ASSERT_TRUE(controller.SetMode(UvSelectionMode::Vertex));
    ASSERT_TRUE(controller.SelectVertices({0, 1, 2, 3}));
    const auto original = doc.uvs;
    EXPECT_FALSE(NormalizeUvSelectionToTile(controller, -0.1f));
    EXPECT_FALSE(NormalizeUvSelectionToTile(controller, 0.5f));
    EXPECT_FALSE(NormalizeUvSelectionToTile(
        controller, std::numeric_limits<float32>::quiet_NaN()));
    EXPECT_FALSE(NormalizeUvSelectionToTile(
        controller, std::numeric_limits<float32>::infinity()));
    EXPECT_EQ(doc.uvs, original);
    EXPECT_FALSE(controller.CanUndo());

    ASSERT_TRUE(NormalizeUvSelectionToTile(controller, 0.1f));
    // U is the longer axis: spans [0.1, 0.9]. V keeps the 2:1 aspect:
    // height 0.4 centered in the tile -> [0.3, 0.7]. Other island untouched.
    EXPECT_NEAR(doc.uvs[0].x, 0.1f, 1e-5f);
    EXPECT_NEAR(doc.uvs[0].y, 0.3f, 1e-5f);
    EXPECT_NEAR(doc.uvs[1].x, 0.9f, 1e-5f);
    EXPECT_NEAR(doc.uvs[1].y, 0.3f, 1e-5f);
    EXPECT_NEAR(doc.uvs[2].x, 0.1f, 1e-5f);
    EXPECT_NEAR(doc.uvs[2].y, 0.7f, 1e-5f);
    EXPECT_NEAR(doc.uvs[3].x, 0.9f, 1e-5f);
    EXPECT_NEAR(doc.uvs[3].y, 0.7f, 1e-5f);
    EXPECT_EQ(doc.uvs[4], original[4]);
    EXPECT_EQ(doc.uvs[5], original[5]);
    ASSERT_TRUE(controller.CanUndo());
    ASSERT_TRUE(controller.Undo());
    EXPECT_EQ(doc.uvs, original);

    // Pinned vertex is excluded from bounds and stays fixed.
    ASSERT_TRUE(controller.SelectVertices({0}));
    ASSERT_TRUE(controller.PinSelectedVertices());
    ASSERT_TRUE(controller.SelectVertices({0, 1, 2, 3}));
    ASSERT_TRUE(NormalizeUvSelectionToTile(controller, 0.0f));
    EXPECT_EQ(doc.uvs[0], original[0]);
    EXPECT_NEAR(doc.uvs[1].x, 1.0f, 1e-5f);
    EXPECT_NEAR(doc.uvs[1].y, 0.25f, 1e-5f);
    EXPECT_NEAR(doc.uvs[2].x, 0.0f, 1e-5f);
    EXPECT_NEAR(doc.uvs[2].y, 0.75f, 1e-5f);
    EXPECT_NEAR(doc.uvs[3].x, 1.0f, 1e-5f);
    EXPECT_NEAR(doc.uvs[3].y, 0.75f, 1e-5f);

    // Pinned-only selection rejects without touching document/history.
    ASSERT_TRUE(controller.SelectVertices({0}));
    const auto pinnedDoc = doc.uvs;
    EXPECT_FALSE(NormalizeUvSelectionToTile(controller, 0.0f));
    EXPECT_EQ(doc.uvs, pinnedDoc);

    // Degenerate selection rejects and leaves history untouched.
    UvDocument degenerate;
    degenerate.uvs = {Vec2(1.0f, 1.0f), Vec2(1.0f, 1.0f),
                      Vec2(1.0f, 1.0f)};
    degenerate.triangles = {0, 1, 2};
    UvSelectionController degenerateController(degenerate);
    ASSERT_TRUE(degenerateController.SetMode(UvSelectionMode::Vertex));
    ASSERT_TRUE(degenerateController.SelectVertices({0, 1, 2}));
    EXPECT_FALSE(NormalizeUvSelectionToTile(degenerateController, 0.0f));
    EXPECT_FALSE(degenerateController.CanUndo());

    // Already exact [0,1] bounds with no padding is a no-change rejection.
    UvDocument clean;
    clean.uvs = {Vec2(0.0f, 0.0f), Vec2(1.0f, 0.0f), Vec2(0.0f, 1.0f)};
    clean.triangles = {0, 1, 2};
    UvSelectionController cleanController(clean);
    ASSERT_TRUE(cleanController.SetMode(UvSelectionMode::Vertex));
    ASSERT_TRUE(cleanController.SelectVertices({0, 1, 2}));
    EXPECT_FALSE(NormalizeUvSelectionToTile(cleanController, 0.0f));
    EXPECT_FALSE(cleanController.CanUndo());

    // State wrapper writes through to the bound mesh as one undo step.
    std::vector<Vertex3D> vertices(4);
    vertices[0].position = Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Vec3(0.0f, 1.0f, 0.0f);
    vertices[3].position = Vec3(1.0f, 1.0f, 0.0f);
    vertices[0].texCoord = Vec2(0.2f, 0.5f);
    vertices[1].texCoord = Vec2(0.6f, 0.5f);
    vertices[2].texCoord = Vec2(0.2f, 0.9f);
    vertices[3].texCoord = Vec2(0.6f, 0.9f);
    auto mesh = std::make_shared<Mesh>(
        vertices, std::vector<uint32>{0, 1, 2, 1, 2, 3});
    UvEditorState state;
    ASSERT_TRUE(state.BindTarget(mesh, "NormQuad", 0));
    ASSERT_TRUE(state.SetSelectionMode(UvSelectionMode::Vertex));
    ASSERT_TRUE(state.SelectAll());
    const uint64 beforeHash = mesh->GetContentHash();
    const auto beforeUvs = state.Document().uvs;
    EXPECT_FALSE(state.NormalizeSelectionToTile(0.5f));
    EXPECT_EQ(state.Document().uvs, beforeUvs);
    EXPECT_EQ(mesh->GetContentHash(), beforeHash);
    ASSERT_TRUE(state.NormalizeSelectionToTile(0.1f));
    EXPECT_NEAR(state.Document().uvs[0].x, 0.1f, 1e-5f);
    EXPECT_NEAR(state.Document().uvs[0].y, 0.1f, 1e-5f);
    EXPECT_NEAR(state.Document().uvs[3].x, 0.9f, 1e-5f);
    EXPECT_NEAR(state.Document().uvs[3].y, 0.9f, 1e-5f);
    EXPECT_NEAR(mesh->GetVertices()[0].texCoord.x, 0.1f, 1e-5f);
    EXPECT_NEAR(mesh->GetVertices()[3].texCoord.y, 0.9f, 1e-5f);
    EXPECT_NE(mesh->GetContentHash(), beforeHash);
    ASSERT_TRUE(state.Undo());
    EXPECT_EQ(state.Document().uvs, beforeUvs);
    EXPECT_EQ(mesh->GetContentHash(), beforeHash);
}

} // namespace

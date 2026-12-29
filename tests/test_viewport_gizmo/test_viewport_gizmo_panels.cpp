#include "test_viewport_gizmo_common.h"
#include "Engine/Editor/ShaderGraph/ShaderNodes.h"
#include "Engine/Editor/VFXGraph/VFXCompiler.h"
#include "Engine/Editor/VFXGraph/VFXGraphPanel.h"
#include "Engine/Editor/VFXGraph/VFXGraphTools.h"
#include "Engine/SceneHierarchyPanel.h"
#include "Engine/Editor/AssetBrowserPanel.h"
#include "Engine/Editor/AssetDatabase.h"
#include "Engine/Editor/ContentBrowserPanel.h"
#include "Engine/Editor/EditorContentBrowserTools.h"
#include "Engine/Editor/EditorProfilerTools.h"
#include "Engine/Editor/EditorStatusBarTools.h"
#include "Engine/Editor/EditorInspectorTools.h"
#include "Engine/Editor/EditorConsoleTools.h"
#include "Engine/Editor/EditorHierarchyTools.h"
#include "Engine/Editor/EditorViewportDropTools.h"
#include "Engine/ConsolePanel.h"
#include "Engine/InspectorPanel.h"
#include "Engine/Editor/ProfilerPanel.h"
#include "Engine/Editor/StatusBar.h"
#include "Engine/Editor/DependencyTracker.h"
#include "Engine/Editor/EditorCamera.h"
#include "Engine/Editor/EditorSceneManager.h"
#include "Engine/Editor/Animation/CurveEditor.h"
#include "Engine/Editor/Animation/AnimationEditorPanel.h"
#include "Engine/Editor/Animation/EditorAnimationEditorTools.h"
#include "Engine/Editor/Animation/EditorAnimationClipSerialization.h"
#include "Engine/Editor/EditorAssetBrowserTools.h"
#include "Engine/Editor/EditorSceneGroupTools.h"
#include "Engine/Editor/EditorSceneViewerTools.h"
#include "Engine/Editor/SceneManagerPanel.h"
#include "Engine/Editor/ScenePanel.h"
#include "Engine/Editor/ScenePanelMediator.h"
#include "Engine/Editor/EditorScenePanelLinkTools.h"
#include "Engine/Editor/SceneViewerPanel.h"
#include "Engine/Editor/ShaderGraph/ShaderGraphLayoutTools.h"
#include "Engine/Editor/UndoSystem.h"
#include "Engine/DockspaceBuilder.h"
#include "Engine/Editor/EditorDockspaceLayoutTools.h"
#include "Engine/Editor/EditorPreferencesTools.h"
#include "Engine/Editor/EditorAssetOpenTools.h"
#include "Engine/Editor/EditorCameraBookmarkTools.h"
#include "Engine/Editor/EditorTools.h"
#include "Engine/Editor/MainMenuBar.h"
#include "Engine/Core/GameObject/LightComponent.h"
#include "Engine/Core/Scene/SceneManager.h"
#include <filesystem>
#include <fstream>

namespace {

TEST(SculptPanel, InitializesAndHidesByDefault) {
    namespace S = Engine::Sculpt;
    S::SculptPanel panel;
    EXPECT_FALSE(panel.IsVisible());
    panel.SetVisible(true);
    EXPECT_TRUE(panel.IsVisible());
    EXPECT_FALSE(panel.Mesh().vertices.empty());
    EXPECT_TRUE(panel.SelectedName().empty());
}

TEST(SculptPanel, BrushDabStrokeAndBounds) {
    namespace S = Engine::Sculpt;
    S::SculptPanel panel;
    // Default brush: Draw, radius 1, strength 0.5, falloff 2, no mirror.
    EXPECT_EQ(panel.Brush().type, S::SculptBrushType::Draw);
    EXPECT_FLOAT_EQ(panel.Brush().radius, 1.0f);
    EXPECT_FLOAT_EQ(panel.Brush().strength, 0.5f);
    EXPECT_FLOAT_EQ(panel.Brush().falloff, 2.0f);
    ASSERT_TRUE(panel.Mesh().IsValid());

    // Default triangle normals are (0,-1,0): a Draw dab at vertex 0 pushes
    // it 0.5 along -Y; vertices 1 and 2 are outside the radius.
    ASSERT_TRUE(panel.ApplySculptDab(Engine::Vec3(-1, 0, -1)));
    EXPECT_TRUE(panel.Mesh().IsValid());
    EXPECT_NEAR(panel.Mesh().vertices[0].position.y, -0.5f, 1e-5f);
    EXPECT_NEAR(panel.Mesh().vertices[0].position.x, -1.0f, 1e-5f);
    EXPECT_NEAR(panel.Mesh().vertices[1].position.y, 0.0f, 1e-5f);
    EXPECT_NEAR(panel.Mesh().vertices[2].position.y, 0.0f, 1e-5f);
    for (const S::SculptVertex& v : panel.Mesh().vertices)
        EXPECT_NEAR(Engine::Vec3::Length(v.normal), 1.0f, 1e-5f);

    // Invalid brush parameters / centres / mesh reject and restore.
    const S::EditorSculptMesh painted = panel.Mesh();
    EXPECT_FALSE(panel.ApplySculptDab(
        Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));
    panel.Brush().radius = 0.0f;
    EXPECT_FALSE(panel.ApplySculptDab(Engine::Vec3(0, 0, 0)));
    panel.Brush().radius = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(panel.ApplySculptDab(Engine::Vec3(0, 0, 0)));
    panel.Brush().radius = 1.0f;
    panel.Brush().strength = std::numeric_limits<float>::infinity();
    EXPECT_FALSE(panel.ApplySculptDab(Engine::Vec3(0, 0, 0)));
    panel.Brush().strength = 0.5f;
    panel.Brush().falloff = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(panel.ApplySculptDab(Engine::Vec3(0, 0, 0)));
    panel.Brush().falloff = 2.0f;
    panel.Mesh().triangles = {0, 1, 9};
    EXPECT_FALSE(panel.Mesh().IsValid());
    EXPECT_FALSE(panel.ApplySculptDab(Engine::Vec3(0, 0, 0)));
    panel.Mesh() = painted;
    EXPECT_EQ(panel.Mesh().vertices[0].position.y, painted.vertices[0].position.y);

    // Stroke lifecycle on a single-vertex mesh with a +Z normal.
    S::EditorSculptMesh single;
    single.vertices = {S::SculptVertex{Engine::Vec3(0, 0, 0),
                                       Engine::Vec3(0, 0, 1), 0.0f, false}};
    single.triangles = {};
    ASSERT_TRUE(single.IsValid());
    panel.Mesh() = single;
    EXPECT_FALSE(panel.IsStrokeActive());
    EXPECT_FALSE(panel.AppendStrokePointAt(Engine::Vec3(0, 0, 0)));
    EXPECT_FALSE(panel.EndStroke());
    EXPECT_FALSE(panel.CancelStroke());
    // Invalid arguments never start a stroke.
    EXPECT_FALSE(panel.BeginStrokeAt(
        Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));
    EXPECT_FALSE(panel.IsStrokeActive());
    panel.Brush().radius = 0.0f;
    EXPECT_FALSE(panel.BeginStrokeAt(Engine::Vec3(0, 0, 0)));
    EXPECT_FALSE(panel.IsStrokeActive());
    panel.Brush().radius = 1.0f;

    ASSERT_TRUE(panel.BeginStrokeAt(Engine::Vec3(0, 0, 0)));
    EXPECT_TRUE(panel.IsStrokeActive());
    ASSERT_EQ(panel.Stroke().points.size(), 1u);
    ASSERT_TRUE(panel.AppendStrokePointAt(Engine::Vec3(0, 0, 0)));
    ASSERT_EQ(panel.Stroke().points.size(), 2u);
    ASSERT_TRUE(panel.EndStroke());
    EXPECT_FALSE(panel.IsStrokeActive());
    EXPECT_TRUE(panel.Stroke().points.empty());
    // Dab 1: z = 0.5; dab 2 at distance 0.5 -> falloff 0.25 -> +0.125.
    EXPECT_NEAR(panel.Mesh().vertices[0].position.z, 0.625f, 1e-5f);
    EXPECT_TRUE(panel.Mesh().IsValid());
    EXPECT_FALSE(panel.EndStroke());

    // Cancel discards pending points and leaves the mesh untouched.
    panel.Mesh() = single;
    ASSERT_TRUE(panel.BeginStrokeAt(Engine::Vec3(0, 0, 0)));
    ASSERT_TRUE(panel.AppendStrokePointAt(Engine::Vec3(0, 0, 0)));
    ASSERT_EQ(panel.Stroke().points.size(), 2u);
    EXPECT_TRUE(panel.CancelStroke());
    EXPECT_FALSE(panel.IsStrokeActive());
    EXPECT_TRUE(panel.Stroke().points.empty());
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].position.z, 0.0f);
    EXPECT_FALSE(panel.CancelStroke());

    // RecomputeSculptBounds: single point, extent, empty mesh.
    Engine::Vec3 boundsMin(9, 9, 9);
    Engine::Vec3 boundsMax(9, 9, 9);
    S::RecomputeSculptBounds(single, boundsMin, boundsMax);
    EXPECT_FLOAT_EQ(boundsMin.x, 0.0f);
    EXPECT_FLOAT_EQ(boundsMax.z, 0.0f);
    S::EditorSculptMesh spread;
    spread.vertices = {
        S::SculptVertex{Engine::Vec3(-2, 1, -3), Engine::Vec3(0, 1, 0), 0, false},
        S::SculptVertex{Engine::Vec3(4, -5, 6), Engine::Vec3(0, 1, 0), 0, false}};
    S::RecomputeSculptBounds(spread, boundsMin, boundsMax);
    EXPECT_FLOAT_EQ(boundsMin.x, -2.0f);
    EXPECT_FLOAT_EQ(boundsMin.y, -5.0f);
    EXPECT_FLOAT_EQ(boundsMin.z, -3.0f);
    EXPECT_FLOAT_EQ(boundsMax.x, 4.0f);
    EXPECT_FLOAT_EQ(boundsMax.y, 1.0f);
    EXPECT_FLOAT_EQ(boundsMax.z, 6.0f);
    S::EditorSculptMesh emptySculpt;
    S::RecomputeSculptBounds(emptySculpt, boundsMin, boundsMax);
    EXPECT_FLOAT_EQ(boundsMin.x, 0.0f);
    EXPECT_FLOAT_EQ(boundsMax.x, 0.0f);
}

TEST(SculptPanel, ViewportPickingMapsToBrushCenter) {
    namespace S = Engine::Sculpt;
    Engine::Vec3 center(99, 99, 99);
    // Center of a 400x200 viewport maps to sculpt origin.
    ASSERT_TRUE(S::SculptPanel::ViewportPointToBrushCenter(
        200.0f, 100.0f, 400.0f, 200.0f, center));
    EXPECT_FLOAT_EQ(center.x, 0.0f);
    EXPECT_FLOAT_EQ(center.y, 0.0f);
    EXPECT_FLOAT_EQ(center.z, 0.0f);
    // Top-left corner: (-5, 0, -2.5) at 40 px/unit.
    ASSERT_TRUE(S::SculptPanel::ViewportPointToBrushCenter(
        0.0f, 0.0f, 400.0f, 200.0f, center));
    EXPECT_FLOAT_EQ(center.x, -5.0f);
    EXPECT_FLOAT_EQ(center.y, 0.0f);
    EXPECT_FLOAT_EQ(center.z, -2.5f);
    // Bottom-right corner: (+5, 0, +2.5).
    ASSERT_TRUE(S::SculptPanel::ViewportPointToBrushCenter(
        400.0f, 200.0f, 400.0f, 200.0f, center));
    EXPECT_FLOAT_EQ(center.x, 5.0f);
    EXPECT_FLOAT_EQ(center.z, 2.5f);
    // Custom pixelsPerUnit: 20 px right / 40 px up at 20 px/unit.
    ASSERT_TRUE(S::SculptPanel::ViewportPointToBrushCenter(
        220.0f, 60.0f, 400.0f, 200.0f, center, 20.0f));
    EXPECT_FLOAT_EQ(center.x, 1.0f);
    EXPECT_FLOAT_EQ(center.z, -2.0f);

    // Rejections leave the output untouched.
    center = Engine::Vec3(7, 8, 9);
    EXPECT_FALSE(S::SculptPanel::ViewportPointToBrushCenter(
        -1.0f, 10.0f, 400.0f, 200.0f, center));
    EXPECT_FALSE(S::SculptPanel::ViewportPointToBrushCenter(
        10.0f, 201.0f, 400.0f, 200.0f, center));
    EXPECT_FALSE(S::SculptPanel::ViewportPointToBrushCenter(
        10.0f, 10.0f, 0.0f, 200.0f, center));
    EXPECT_FALSE(S::SculptPanel::ViewportPointToBrushCenter(
        10.0f, 10.0f, 400.0f, -1.0f, center));
    EXPECT_FALSE(S::SculptPanel::ViewportPointToBrushCenter(
        10.0f, 10.0f, 400.0f, 200.0f, center, 0.0f));
    EXPECT_FALSE(S::SculptPanel::ViewportPointToBrushCenter(
        std::numeric_limits<float>::quiet_NaN(), 10.0f, 400.0f, 200.0f,
        center));
    EXPECT_FALSE(S::SculptPanel::ViewportPointToBrushCenter(
        10.0f, 10.0f, std::numeric_limits<float>::infinity(), 200.0f,
        center));
    EXPECT_FLOAT_EQ(center.x, 7.0f);
    EXPECT_FLOAT_EQ(center.y, 8.0f);
    EXPECT_FLOAT_EQ(center.z, 9.0f);

    // PickBrushCenterAt updates the panel's BrushCenter; invalid picks leave
    // it unchanged.
    S::SculptPanel panel;
    EXPECT_FLOAT_EQ(panel.BrushCenter().x, 0.0f);
    EXPECT_FLOAT_EQ(panel.BrushCenter().z, 0.0f);
    ASSERT_TRUE(panel.PickBrushCenterAt(240.0f, 60.0f, 400.0f, 200.0f));
    EXPECT_FLOAT_EQ(panel.BrushCenter().x, 1.0f);
    EXPECT_FLOAT_EQ(panel.BrushCenter().y, 0.0f);
    EXPECT_FLOAT_EQ(panel.BrushCenter().z, -1.0f);
    EXPECT_FALSE(panel.PickBrushCenterAt(-5.0f, 10.0f, 400.0f, 200.0f));
    EXPECT_FALSE(panel.PickBrushCenterAt(10.0f, 10.0f, 0.0f, 200.0f));
    EXPECT_FLOAT_EQ(panel.BrushCenter().x, 1.0f);
    EXPECT_FLOAT_EQ(panel.BrushCenter().z, -1.0f);
}

TEST(SculptPanel, ViewportDragStroke) {
    namespace S = Engine::Sculpt;
    S::SculptPanel panel;
    // Invalid viewport points reject without starting a stroke.
    EXPECT_FALSE(panel.BeginViewportStrokeAt(-1.0f, 10.0f, 400.0f, 200.0f));
    EXPECT_FALSE(panel.BeginViewportStrokeAt(10.0f, 10.0f, 0.0f, 200.0f));
    EXPECT_FALSE(panel.IsStrokeActive());
    // Appending before a stroke has begun rejects.
    EXPECT_FALSE(
        panel.AppendViewportStrokePointAt(240.0f, 60.0f, 400.0f, 200.0f));

    // Begin at local (240,60) -> brush center (1, 0, -1) = vertex 1.
    ASSERT_TRUE(panel.BeginViewportStrokeAt(240.0f, 60.0f, 400.0f, 200.0f));
    EXPECT_TRUE(panel.IsStrokeActive());
    EXPECT_FLOAT_EQ(panel.BrushCenter().x, 1.0f);
    EXPECT_FLOAT_EQ(panel.BrushCenter().y, 0.0f);
    EXPECT_FLOAT_EQ(panel.BrushCenter().z, -1.0f);
    ASSERT_EQ(panel.Stroke().points.size(), 1u);
    EXPECT_FLOAT_EQ(panel.Stroke().points[0].position.x, 1.0f);
    EXPECT_FLOAT_EQ(panel.Stroke().points[0].position.z, -1.0f);
    EXPECT_FLOAT_EQ(panel.Stroke().points[0].brush.center.x, 1.0f);
    EXPECT_EQ(panel.Stroke().points[0].brush.type, S::SculptBrushType::Draw);

    // Repeated point at the same spot is skipped (no duplicate stroke point).
    EXPECT_FALSE(
        panel.AppendViewportStrokePointAt(240.0f, 60.0f, 400.0f, 200.0f));
    ASSERT_EQ(panel.Stroke().points.size(), 1u);

    // Append at local (200,140) -> brush center (0, 0, 1) = vertex 2.
    ASSERT_TRUE(
        panel.AppendViewportStrokePointAt(200.0f, 140.0f, 400.0f, 200.0f));
    ASSERT_EQ(panel.Stroke().points.size(), 2u);
    EXPECT_FLOAT_EQ(panel.BrushCenter().x, 0.0f);
    EXPECT_FLOAT_EQ(panel.BrushCenter().z, 1.0f);

    // Invalid append rejects but keeps the stroke intact.
    EXPECT_FALSE(
        panel.AppendViewportStrokePointAt(500.0f, 10.0f, 400.0f, 200.0f));
    ASSERT_EQ(panel.Stroke().points.size(), 2u);

    // End applies both dabs along the ctor (0,-1,0) normals and recomputes.
    ASSERT_TRUE(panel.EndStroke());
    EXPECT_FALSE(panel.IsStrokeActive());
    EXPECT_TRUE(panel.Mesh().IsValid());
    EXPECT_NEAR(panel.Mesh().vertices[0].position.y, 0.0f, 1e-5f);
    EXPECT_NEAR(panel.Mesh().vertices[1].position.y, -0.5f, 1e-5f);
    EXPECT_NEAR(panel.Mesh().vertices[2].position.y, -0.5f, 1e-5f);
    for (const S::SculptVertex& v : panel.Mesh().vertices)
        EXPECT_NEAR(Engine::Vec3::Length(v.normal), 1.0f, 1e-5f);
}

TEST(SculptPanel, UndoRedoStack) {
    namespace S = Engine::Sculpt;
    S::SculptPanel panel;
    EXPECT_FALSE(panel.CanUndo());
    EXPECT_FALSE(panel.CanRedo());
    EXPECT_FALSE(panel.Undo());
    EXPECT_FALSE(panel.Redo());
    EXPECT_EQ(panel.UndoDepth(), 0u);
    EXPECT_EQ(panel.RedoDepth(), 0u);

    // First dab records one undo step.
    ASSERT_TRUE(panel.ApplySculptDab(Engine::Vec3(-1, 0, -1)));
    EXPECT_TRUE(panel.CanUndo());
    EXPECT_FALSE(panel.CanRedo());
    EXPECT_EQ(panel.UndoDepth(), 1u);
    EXPECT_NEAR(panel.Mesh().vertices[0].position.y, -0.5f, 1e-5f);

    // Undo restores the pre-dab mesh; redo re-applies it.
    ASSERT_TRUE(panel.Undo());
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].position.y, 0.0f);
    EXPECT_FALSE(panel.CanUndo());
    EXPECT_TRUE(panel.CanRedo());
    EXPECT_EQ(panel.RedoDepth(), 1u);
    ASSERT_TRUE(panel.Redo());
    EXPECT_NEAR(panel.Mesh().vertices[0].position.y, -0.5f, 1e-5f);
    EXPECT_TRUE(panel.CanUndo());
    EXPECT_FALSE(panel.CanRedo());

    // A new edit clears the redo stack.
    ASSERT_TRUE(panel.Undo());
    ASSERT_TRUE(panel.CanRedo());
    ASSERT_TRUE(panel.ApplySculptDab(Engine::Vec3(-1, 0, -1)));
    EXPECT_FALSE(panel.CanRedo());
    EXPECT_EQ(panel.UndoDepth(), 1u);

    // A whole stroke (Begin + Append + End) records a single undo step.
    S::EditorSculptMesh single;
    single.vertices = {S::SculptVertex{Engine::Vec3(0, 0, 0),
                                       Engine::Vec3(0, 0, 1), 0.0f, false}};
    single.triangles = {};
    panel.Mesh() = single;
    const size_t undoBefore = panel.UndoDepth();
    ASSERT_TRUE(panel.BeginStrokeAt(Engine::Vec3(0, 0, 0)));
    ASSERT_TRUE(panel.AppendStrokePointAt(Engine::Vec3(0, 0, 0)));
    ASSERT_TRUE(panel.EndStroke());
    EXPECT_EQ(panel.UndoDepth(), undoBefore + 1u);
    EXPECT_NEAR(panel.Mesh().vertices[0].position.z, 0.625f, 1e-5f);
    ASSERT_TRUE(panel.Undo());
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].position.z, 0.0f);
    EXPECT_EQ(panel.UndoDepth(), undoBefore);
    ASSERT_TRUE(panel.Redo());
    EXPECT_NEAR(panel.Mesh().vertices[0].position.z, 0.625f, 1e-5f);
    EXPECT_EQ(panel.UndoDepth(), undoBefore + 1u);

    // ClearMask on an all-zero mask changes nothing and records no history;
    // InvertMask changes the mask and records undo.
    const size_t maskBefore = panel.UndoDepth();
    ASSERT_TRUE(panel.ClearMask());
    EXPECT_EQ(panel.UndoDepth(), maskBefore);
    ASSERT_TRUE(panel.InvertMask());
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].mask, 1.0f);
    EXPECT_EQ(panel.UndoDepth(), maskBefore + 1u);
    ASSERT_TRUE(panel.Undo());
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].mask, 0.0f);
    EXPECT_EQ(panel.UndoDepth(), maskBefore);
    EXPECT_FALSE(panel.BlurMask(0));
    EXPECT_FALSE(panel.SmoothMesh(0));
    EXPECT_EQ(panel.UndoDepth(), maskBefore);

    // Undo history is bounded at kMaxUndoDepth.
    S::SculptPanel capped;
    S::EditorSculptMesh cappedSingle;
    cappedSingle.vertices = {S::SculptVertex{Engine::Vec3(0, 0, 0),
                                             Engine::Vec3(0, 0, 1), 0.0f,
                                             false}};
    cappedSingle.triangles = {};
    capped.Mesh() = cappedSingle;
    EXPECT_EQ(S::SculptPanel::kMaxUndoDepth, size_t{32});
    for (int i = 0; i < 40; ++i) ASSERT_TRUE(capped.InvertMask());
    EXPECT_EQ(capped.UndoDepth(), S::SculptPanel::kMaxUndoDepth);
    for (size_t i = 0; i < S::SculptPanel::kMaxUndoDepth; ++i)
        ASSERT_TRUE(capped.Undo());
    EXPECT_FALSE(capped.CanUndo());
    EXPECT_FALSE(capped.Undo());
    // 40 toggles (mask 0) and 32 undos land on the state after 8 toggles.
    EXPECT_FLOAT_EQ(capped.Mesh().vertices[0].mask, 0.0f);
    EXPECT_EQ(capped.RedoDepth(), S::SculptPanel::kMaxUndoDepth);
    ASSERT_TRUE(capped.Redo());
    EXPECT_FLOAT_EQ(capped.Mesh().vertices[0].mask, 1.0f);
    EXPECT_EQ(capped.UndoDepth(), 1u);
    EXPECT_EQ(capped.RedoDepth(), S::SculptPanel::kMaxUndoDepth - 1u);
}

TEST(SculptPanel, ApplyToSelectedMesh) {
    namespace S = Engine::Sculpt;
    using Engine::Vertex3D;
    using Engine::Vec2;
    using Engine::Vec3;
    using Engine::Vec4;

    // Target triangle with attributes that must survive a topology match.
    std::vector<Vertex3D> verts(3);
    verts[0].position = Vec3(0, 0, 0);
    verts[1].position = Vec3(1, 0, 0);
    verts[2].position = Vec3(0, 1, 0);
    for (Vertex3D& v : verts) {
        v.normal = Vec3(0, 0, 1);
        v.texCoord = Vec2(0.25f, 0.75f);
        v.color = Vec4(0.1f, 0.2f, 0.3f, 1.0f);
    }
    auto mesh = std::make_shared<Engine::Mesh>(verts,
                                               std::vector<uint32>{0, 1, 2});
    ASSERT_TRUE(mesh->IsValid());

    S::SculptPanel panel;
    // No bound target mesh -> reject.
    EXPECT_FALSE(panel.ApplyToSelectedMesh());

    ASSERT_TRUE(panel.SyncTarget(mesh, "Tri"));
    // Default sculpt mesh: 3 vertices with identical indices {0,1,2}.
    ASSERT_EQ(panel.Mesh().vertices.size(), 3u);
    ASSERT_EQ(panel.Mesh().triangles, (std::vector<uint32>{0, 1, 2}));
    ASSERT_TRUE(panel.ApplyToSelectedMesh());
    ASSERT_EQ(mesh->GetVertexCount(), 3u);
    EXPECT_FLOAT_EQ(mesh->GetVertices()[0].position.x, -1.0f);
    EXPECT_FLOAT_EQ(mesh->GetVertices()[0].position.y, 0.0f);
    EXPECT_FLOAT_EQ(mesh->GetVertices()[0].position.z, -1.0f);
    EXPECT_FLOAT_EQ(mesh->GetVertices()[1].position.x, 1.0f);
    EXPECT_FLOAT_EQ(mesh->GetVertices()[2].position.z, 1.0f);
    // Sculpt normals (winding gives -Y) and preserved per-vertex attributes.
    EXPECT_NEAR(mesh->GetVertices()[0].normal.y, -1.0f, 1e-5f);
    EXPECT_FLOAT_EQ(mesh->GetVertices()[0].texCoord.x, 0.25f);
    EXPECT_FLOAT_EQ(mesh->GetVertices()[0].texCoord.y, 0.75f);
    EXPECT_FLOAT_EQ(mesh->GetVertices()[0].color.z, 0.3f);
    EXPECT_TRUE(mesh->IsValid());

    // A sculpt dab on vertex 0 flows back through ApplyToSelectedMesh.
    ASSERT_TRUE(panel.ApplySculptDab(Vec3(-1, 0, -1)));
    ASSERT_TRUE(panel.ApplyToSelectedMesh());
    EXPECT_NEAR(mesh->GetVertices()[0].position.y, -0.5f, 1e-5f);
    EXPECT_FLOAT_EQ(mesh->GetVertices()[0].texCoord.y, 0.75f);

    // Topology mismatch: target is replaced and stale spans/flags are cleared.
    std::vector<Vertex3D> quadVerts(4);
    quadVerts[0].position = Vec3(0, 0, 0);
    quadVerts[1].position = Vec3(1, 0, 0);
    quadVerts[2].position = Vec3(1, 1, 0);
    quadVerts[3].position = Vec3(0, 1, 0);
    auto quad = std::make_shared<Engine::Mesh>(
        quadVerts, std::vector<uint32>{0, 1, 2, 0, 2, 3});
    quad->SetVertexFlags({1, 2, 3, 4});
    Engine::MeshSpan span;
    span.firstIndex = 0;
    span.indexCount = 6;
    quad->SetSpans({span});
    ASSERT_TRUE(quad->IsValid());
    ASSERT_TRUE(panel.SyncTarget(quad, "Quad"));
    ASSERT_TRUE(panel.ApplyToSelectedMesh());
    EXPECT_EQ(quad->GetVertexCount(), 3u);
    EXPECT_EQ(quad->GetIndices(), (std::vector<uint32>{0, 1, 2}));
    EXPECT_TRUE(quad->GetSpans().empty());
    EXPECT_TRUE(quad->GetVertexFlags().empty());
    EXPECT_TRUE(quad->IsValid());

    // Invalid sculpt mesh or empty triangle list reject without touching the
    // target mesh.
    const auto before = quad->GetVertices();
    panel.Mesh().triangles = {0, 1, 9};
    EXPECT_FALSE(panel.Mesh().IsValid());
    EXPECT_FALSE(panel.ApplyToSelectedMesh());
    panel.Mesh().triangles = {};
    EXPECT_TRUE(panel.Mesh().IsValid());
    EXPECT_FALSE(panel.ApplyToSelectedMesh());
    EXPECT_FLOAT_EQ(quad->GetVertices()[0].position.x,
                    before[0].position.x);

    // Pure conversion helper.
    S::EditorSculptMesh sculpture;
    sculpture.vertices = {
        S::SculptVertex{Vec3(1, 2, 3), Vec3(0, 0, 1), 0.25f, false},
        S::SculptVertex{Vec3(4, 5, 6), Vec3(0, 1, 0), 0.0f, false},
        S::SculptVertex{Vec3(7, 8, 9), Vec3(1, 0, 0), 0.0f, false}};
    sculpture.triangles = {0, 2, 1};
    Engine::Mesh converted;
    ASSERT_TRUE(S::ConvertSculptMeshToEngineMesh(sculpture, converted));
    ASSERT_EQ(converted.GetVertexCount(), 3u);
    EXPECT_FLOAT_EQ(converted.GetVertices()[0].position.y, 2.0f);
    EXPECT_FLOAT_EQ(converted.GetVertices()[0].normal.z, 1.0f);
    EXPECT_FLOAT_EQ(converted.GetVertices()[1].normal.y, 1.0f);
    EXPECT_EQ(converted.GetIndices(), (std::vector<uint32>{0, 2, 1}));
    EXPECT_TRUE(converted.IsValid());
    S::EditorSculptMesh emptySculpt;
    Engine::Mesh untouched;
    EXPECT_FALSE(S::ConvertSculptMeshToEngineMesh(emptySculpt, untouched));
    EXPECT_FALSE(untouched.IsValid());
}

TEST(SculptPanel, ImportSelectedMeshAndLoadFileUndo) {
    namespace S = Engine::Sculpt;
    S::SculptPanel panel;
    // No bound scene mesh -> reject.
    EXPECT_FALSE(panel.ImportSelectedMesh());

    std::vector<Engine::Vertex3D> verts(3);
    verts[0].position = Engine::Vec3(0, 1, 2);
    verts[1].position = Engine::Vec3(3, 4, 5);
    verts[2].position = Engine::Vec3(6, 7, 8);
    for (Engine::Vertex3D& v : verts) v.normal = Engine::Vec3(0, 0, 1);
    auto scene = std::make_shared<Engine::Mesh>(verts,
                                                std::vector<uint32>{0, 1, 2});
    ASSERT_TRUE(scene->IsValid());
    ASSERT_TRUE(panel.SyncTarget(scene, "TriObj"));

    // Import replaces the sculpt mesh and records one undo step.
    const size_t undoBefore = panel.UndoDepth();
    ASSERT_TRUE(panel.ImportSelectedMesh());
    EXPECT_EQ(panel.Mesh().name, "TriObj");
    ASSERT_EQ(panel.Mesh().vertices.size(), 3u);
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].position.x, 0.0f);
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[1].position.y, 4.0f);
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[2].position.z, 8.0f);
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].mask, 0.0f);
    EXPECT_FALSE(panel.Mesh().vertices[0].locked);
    EXPECT_TRUE(panel.Mesh().IsValid());
    EXPECT_EQ(panel.UndoDepth(), undoBefore + 1u);
    // Undo restores the default sculpt triangle; redo re-imports.
    ASSERT_TRUE(panel.Undo());
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].position.x, -1.0f);
    EXPECT_EQ(panel.Mesh().name, "SculptMesh");
    ASSERT_TRUE(panel.Redo());
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].position.x, 0.0f);

    // Importing the same mesh again leaves the undo history untouched.
    ASSERT_TRUE(panel.ImportSelectedMesh());
    EXPECT_EQ(panel.UndoDepth(), undoBefore + 1u);

    // File load: save the current sculpt mesh, perturb it, load it back.
    const std::string path = "sculpt_panel_load_test.json";
    ASSERT_TRUE(S::SaveSculptMeshToFile(panel.Mesh(), path));
    ASSERT_TRUE(panel.ApplySculptDab(Engine::Vec3(0, 1, 2)));
    const Engine::Vec3 moved = panel.Mesh().vertices[0].position;
    EXPECT_NE(moved.y, 1.0f);
    // Invalid path rejects without changing the mesh.
    EXPECT_FALSE(panel.LoadMeshFile("sculpt_missing_file_xyz.json"));
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].position.y, moved.y);
    // Valid file restores the saved mesh and records one undo step.
    const size_t undoBeforeLoad = panel.UndoDepth();
    ASSERT_TRUE(panel.LoadMeshFile(path));
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].position.y, 1.0f);
    EXPECT_EQ(panel.UndoDepth(), undoBeforeLoad + 1u);
    ASSERT_TRUE(panel.Undo());
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].position.y, moved.y);
}

TEST(SculptPanel, GrabBrushUsesExplicitAndStrokeDelta) {
    namespace S = Engine::Sculpt;
    // Explicit grabDelta via the brush parameters drives Grab dabs.
    S::SculptPanel dabPanel;
    S::EditorSculptMesh single;
    single.vertices = {S::SculptVertex{Engine::Vec3(0, 0, 0),
                                       Engine::Vec3(0, 0, 1), 0.0f, false}};
    single.triangles = {};
    dabPanel.Mesh() = single;
    dabPanel.Brush().type = S::SculptBrushType::Grab;
    dabPanel.Brush().radius = 1.0f;
    dabPanel.Brush().strength = 1.0f;
    dabPanel.Brush().falloff = 2.0f;
    dabPanel.Brush().grabDelta = Engine::Vec3(0.5f, 0.0f, 0.0f);
    ASSERT_TRUE(dabPanel.ApplySculptDab(Engine::Vec3(0, 0, 0)));
    EXPECT_NEAR(dabPanel.Mesh().vertices[0].position.x, 0.5f, 1e-5f);

    // Viewport drag: appended stroke points carry the drag delta from the
    // previous point as grabDelta.
    S::SculptPanel panel;
    panel.Brush().type = S::SculptBrushType::Grab;
    panel.Brush().radius = 2.0f;
    panel.Brush().strength = 1.0f;
    panel.Brush().falloff = 2.0f;
    panel.Brush().grabDelta = Engine::Vec3(0.0f, 0.0f, 0.0f);
    // Local px (160,60) -> world (-1,0,-1) = vertex 0.
    ASSERT_TRUE(panel.BeginViewportStrokeAt(160.0f, 60.0f, 400.0f, 200.0f));
    ASSERT_EQ(panel.Stroke().points.size(), 1u);
    EXPECT_FLOAT_EQ(panel.Stroke().points[0].brush.grabDelta.x, 0.0f);
    // Local px (180,60) -> world (-0.5,0,-1): drag delta (+0.5, 0, 0).
    ASSERT_TRUE(
        panel.AppendViewportStrokePointAt(180.0f, 60.0f, 400.0f, 200.0f));
    ASSERT_EQ(panel.Stroke().points.size(), 2u);
    EXPECT_FLOAT_EQ(panel.Stroke().points[1].brush.grabDelta.x, 0.5f);
    EXPECT_FLOAT_EQ(panel.Stroke().points[1].brush.grabDelta.y, 0.0f);
    ASSERT_TRUE(panel.EndStroke());
    // v0 dist 0.5 from (-0.5,0,-1): falloff (1-0.25)^2 = 0.5625 ->
    // x = -1 + 0.5*0.5625 = -0.71875.
    EXPECT_NEAR(panel.Mesh().vertices[0].position.x, -0.71875f, 1e-5f);
    // v1 dist 1.5: falloff (1-0.75)^2 = 0.0625 -> x = 1 + 0.03125.
    EXPECT_NEAR(panel.Mesh().vertices[1].position.x, 1.03125f, 1e-5f);
    EXPECT_NEAR(panel.Mesh().vertices[2].position.x, 0.0f, 1e-5f);

    // Non-viewport stroke points behave the same way.
    S::SculptPanel strokePanel;
    strokePanel.Mesh() = single;
    strokePanel.Brush().type = S::SculptBrushType::Grab;
    strokePanel.Brush().radius = 1.0f;
    strokePanel.Brush().strength = 1.0f;
    strokePanel.Brush().falloff = 2.0f;
    strokePanel.Brush().grabDelta = Engine::Vec3(0.0f, 0.0f, 0.0f);
    ASSERT_TRUE(strokePanel.BeginStrokeAt(Engine::Vec3(0, 0, 0)));
    ASSERT_TRUE(strokePanel.AppendStrokePointAt(Engine::Vec3(0.5f, 0, 0)));
    ASSERT_EQ(strokePanel.Stroke().points.size(), 2u);
    EXPECT_FLOAT_EQ(strokePanel.Stroke().points[1].brush.grabDelta.x, 0.5f);
    ASSERT_TRUE(strokePanel.EndStroke());
    // Vertex (0,0,0), centre (0.5,0,0), radius 1 -> falloff 0.25 -> 0.125.
    EXPECT_NEAR(strokePanel.Mesh().vertices[0].position.x, 0.125f, 1e-5f);
}

TEST(SculptPanel, LockVerticesInRadiusAndAll) {
    namespace S = Engine::Sculpt;
    S::SculptPanel panel;
    ASSERT_EQ(panel.Mesh().vertices.size(), 3u);
    const size_t undoStart = panel.UndoDepth();

    // Lock only vertex 0 (within 0.5 of (-1,0,-1)).
    ASSERT_TRUE(panel.SetVerticesLockedInRadius(
        Engine::Vec3(-1, 0, -1), 0.5f, true));
    EXPECT_TRUE(panel.Mesh().vertices[0].locked);
    EXPECT_FALSE(panel.Mesh().vertices[1].locked);
    EXPECT_FALSE(panel.Mesh().vertices[2].locked);
    EXPECT_EQ(panel.UndoDepth(), undoStart + 1u);

    // Re-locking the same vertex changes nothing -> no extra undo step.
    ASSERT_TRUE(panel.SetVerticesLockedInRadius(
        Engine::Vec3(-1, 0, -1), 0.5f, true));
    EXPECT_EQ(panel.UndoDepth(), undoStart + 1u);

    // Locked vertices are skipped by sculpt brushes.
    ASSERT_TRUE(panel.ApplySculptDab(Engine::Vec3(-1, 0, -1)));
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].position.y, 0.0f);

    // Unlock restores sculpting; undo brings the lock back.
    ASSERT_TRUE(panel.SetVerticesLockedInRadius(
        Engine::Vec3(-1, 0, -1), 0.5f, false));
    EXPECT_FALSE(panel.Mesh().vertices[0].locked);
    EXPECT_EQ(panel.UndoDepth(), undoStart + 2u);
    ASSERT_TRUE(panel.Undo());
    EXPECT_TRUE(panel.Mesh().vertices[0].locked);
    ASSERT_TRUE(panel.Redo());
    EXPECT_FALSE(panel.Mesh().vertices[0].locked);

    // Lock all, then unlock all.
    ASSERT_TRUE(panel.SetAllVerticesLocked(true));
    for (const S::SculptVertex& v : panel.Mesh().vertices)
        EXPECT_TRUE(v.locked);
    const size_t undoAllLocked = panel.UndoDepth();
    ASSERT_TRUE(panel.SetAllVerticesLocked(true)); // no change
    EXPECT_EQ(panel.UndoDepth(), undoAllLocked);
    ASSERT_TRUE(panel.ApplySculptDab(Engine::Vec3(-1, 0, -1)));
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].position.y, 0.0f);

    ASSERT_TRUE(panel.SetAllVerticesLocked(false));
    for (const S::SculptVertex& v : panel.Mesh().vertices)
        EXPECT_FALSE(v.locked);
    ASSERT_TRUE(panel.ApplySculptDab(Engine::Vec3(-1, 0, -1)));
    EXPECT_NEAR(panel.Mesh().vertices[0].position.y, -0.5f, 1e-5f);

    // Invalid inputs reject.
    EXPECT_FALSE(panel.SetVerticesLockedInRadius(
        Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0), 1.0f,
        true));
    EXPECT_FALSE(panel.SetVerticesLockedInRadius(
        Engine::Vec3(0, 0, 0), 0.0f, true));
    EXPECT_FALSE(panel.SetVerticesLockedInRadius(
        Engine::Vec3(0, 0, 0), -1.0f, true));
    EXPECT_FALSE(panel.SetVerticesLockedInRadius(
        Engine::Vec3(0, 0, 0), std::numeric_limits<float>::quiet_NaN(),
        true));
    panel.Mesh().triangles = {0, 1, 9};
    EXPECT_FALSE(panel.SetAllVerticesLocked(true));
    EXPECT_FALSE(panel.SetVerticesLockedInRadius(
        Engine::Vec3(0, 0, 0), 5.0f, true));
}

TEST(SculptPanel, PaintMaskInRadiusRespectsLocks) {
    namespace S = Engine::Sculpt;
    S::SculptPanel panel;
    ASSERT_EQ(panel.Mesh().vertices.size(), 3u);

    // Direct helper: locked vertices keep their mask; the rest get the
    // clamped value inside the radius.
    S::EditorSculptMesh helperMesh;
    helperMesh.vertices = {
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 1, 0), 0.25f,
                        true},
        S::SculptVertex{Engine::Vec3(1, 0, 0), Engine::Vec3(0, 1, 0), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(5, 0, 0), Engine::Vec3(0, 1, 0), 0.0f,
                        false}};
    EXPECT_TRUE(
        S::PaintSculptMask(helperMesh, Engine::Vec3(0, 0, 0), 2.0f, 2.0f));
    EXPECT_FLOAT_EQ(helperMesh.vertices[0].mask, 0.25f); // locked: untouched
    EXPECT_FLOAT_EQ(helperMesh.vertices[1].mask, 1.0f);  // clamped to 1
    EXPECT_FLOAT_EQ(helperMesh.vertices[2].mask, 0.0f);  // outside radius
    // Invalid inputs reject.
    EXPECT_FALSE(
        S::PaintSculptMask(helperMesh, Engine::Vec3(0, 0, 0), 0.0f, 0.5f));
    EXPECT_FALSE(S::PaintSculptMask(
        helperMesh, Engine::Vec3(0, 0, 0),
        std::numeric_limits<float>::quiet_NaN(), 0.5f));
    EXPECT_FALSE(S::PaintSculptMask(
        helperMesh, Engine::Vec3(0, 0, 0), 1.0f,
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(S::PaintSculptMask(
        helperMesh, Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0),
        1.0f, 0.5f));

    // Panel: lock vertex 0; paint radius 2.5 at (-1,0,-1) -> only v1 (dist 2)
    // and v2 (dist sqrt(5)) receive 0.5.
    ASSERT_TRUE(panel.SetVerticesLockedInRadius(
        Engine::Vec3(-1, 0, -1), 0.5f, true));
    const size_t undoBefore = panel.UndoDepth();
    ASSERT_TRUE(panel.PaintMaskInRadius(
        Engine::Vec3(-1, 0, -1), 2.5f, 0.5f));
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].mask, 0.0f);
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[1].mask, 0.5f);
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[2].mask, 0.5f);
    EXPECT_EQ(panel.UndoDepth(), undoBefore + 1u);

    // Painting the same values again changes nothing -> no extra undo step.
    ASSERT_TRUE(panel.PaintMaskInRadius(
        Engine::Vec3(-1, 0, -1), 2.5f, 0.5f));
    EXPECT_EQ(panel.UndoDepth(), undoBefore + 1u);

    // A locked vertex stays untouched even with value 1.0 in a tight radius.
    ASSERT_TRUE(panel.PaintMaskInRadius(
        Engine::Vec3(-1, 0, -1), 0.5f, 1.0f));
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].mask, 0.0f);
    EXPECT_EQ(panel.UndoDepth(), undoBefore + 1u);

    // After unlocking, the same call paints the clamped value 1.0.
    ASSERT_TRUE(panel.SetAllVerticesLocked(false));
    const size_t undoAfterUnlock = panel.UndoDepth();
    ASSERT_TRUE(panel.PaintMaskInRadius(
        Engine::Vec3(-1, 0, -1), 0.5f, 2.0f));
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].mask, 1.0f);
    EXPECT_EQ(panel.UndoDepth(), undoAfterUnlock + 1u);

    // Undo reverts the mask paint.
    ASSERT_TRUE(panel.Undo());
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].mask, 0.0f);

    // Invalid inputs reject without touching the mesh.
    const size_t undoInvalid = panel.UndoDepth();
    EXPECT_FALSE(
        panel.PaintMaskInRadius(Engine::Vec3(-1, 0, -1), 0.0f, 0.5f));
    EXPECT_FALSE(panel.PaintMaskInRadius(
        Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0), 1.0f,
        0.5f));
    EXPECT_FALSE(panel.PaintMaskInRadius(
        Engine::Vec3(-1, 0, -1), 1.0f,
        std::numeric_limits<float>::quiet_NaN()));
    panel.Mesh().triangles = {0, 1, 9};
    EXPECT_FALSE(
        panel.PaintMaskInRadius(Engine::Vec3(-1, 0, -1), 1.0f, 0.5f));
    EXPECT_EQ(panel.UndoDepth(), undoInvalid);
}

TEST(SculptPanel, BrushOutlineCentersAndMirrorAxes) {
    namespace S = Engine::Sculpt;
    // Pure helper: mirrors on enabled axes in mask order with dedupe.
    S::SculptBrushParams params;
    params.center = Engine::Vec3(1, 2, 3);
    Engine::Vec3 centers[8];
    EXPECT_EQ(S::CollectSculptBrushCenters(params, centers), 1);
    EXPECT_FLOAT_EQ(centers[0].x, 1.0f);
    EXPECT_FLOAT_EQ(centers[0].y, 2.0f);
    EXPECT_FLOAT_EQ(centers[0].z, 3.0f);

    params.mirrorMask = 1u; // X
    ASSERT_EQ(S::CollectSculptBrushCenters(params, centers), 2);
    EXPECT_FLOAT_EQ(centers[0].x, 1.0f);
    EXPECT_FLOAT_EQ(centers[1].x, -1.0f);
    EXPECT_FLOAT_EQ(centers[1].y, 2.0f);

    params.mirrorMask = 3u; // X + Y -> four quadrants
    ASSERT_EQ(S::CollectSculptBrushCenters(params, centers), 4);
    EXPECT_FLOAT_EQ(centers[2].x, 1.0f);
    EXPECT_FLOAT_EQ(centers[2].y, -2.0f);
    EXPECT_FLOAT_EQ(centers[3].x, -1.0f);
    EXPECT_FLOAT_EQ(centers[3].y, -2.0f);

    // Center on a mirror plane dedupes the mirrored copies:
    // (0,2,3), (0,-2,3), (0,2,-3), (0,-2,-3).
    params.center = Engine::Vec3(0, 2, 3);
    params.mirrorMask = 7u;
    EXPECT_EQ(S::CollectSculptBrushCenters(params, centers), 4);

    // Non-finite centres / null output yield zero centers.
    params.center =
        Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0);
    EXPECT_EQ(S::CollectSculptBrushCenters(params, centers), 0);
    params.center = Engine::Vec3(1, 2, 3);
    EXPECT_EQ(S::CollectSculptBrushCenters(params, nullptr), 0);

    // Panel outline centers follow BrushCenter() and mirrorMask.
    S::SculptPanel panel;
    ASSERT_TRUE(panel.PickBrushCenterAt(240.0f, 60.0f, 400.0f, 200.0f));
    EXPECT_FLOAT_EQ(panel.BrushCenter().x, 1.0f);
    EXPECT_FLOAT_EQ(panel.BrushCenter().z, -1.0f);
    panel.Brush().mirrorMask = 0u;
    auto outline = panel.BrushOutlineCenters();
    ASSERT_EQ(outline.size(), 1u);
    EXPECT_FLOAT_EQ(outline[0].x, 1.0f);
    EXPECT_FLOAT_EQ(outline[0].z, -1.0f);

    panel.Brush().mirrorMask = 1u; // X mirror -> two rings
    outline = panel.BrushOutlineCenters();
    ASSERT_EQ(outline.size(), 2u);
    EXPECT_FLOAT_EQ(outline[1].x, -1.0f);
    EXPECT_FLOAT_EQ(outline[1].z, -1.0f);

    // Y mirror of a y = 0 center coincides with the base center (dedupe).
    panel.Brush().mirrorMask = 3u;
    outline = panel.BrushOutlineCenters();
    ASSERT_EQ(outline.size(), 2u);

    // X+Y+Z on (1,0,-1): 4 distinct centers.
    panel.Brush().mirrorMask = 7u;
    outline = panel.BrushOutlineCenters();
    ASSERT_EQ(outline.size(), 4u);
}

TEST(SculptPanel, MaskGlobalOperationsSkipLockedVertices) {
    namespace S = Engine::Sculpt;
    S::EditorSculptMesh mesh;
    mesh.vertices = {
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 1, 0), 0.25f,
                        true}, // locked
        S::SculptVertex{Engine::Vec3(1, 0, 0), Engine::Vec3(0, 1, 0), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(2, 0, 0), Engine::Vec3(0, 1, 0), 1.0f,
                        false}};
    mesh.triangles = {0, 1, 2};

    // Invert skips the locked vertex.
    ASSERT_TRUE(S::InvertSculptMask(mesh));
    EXPECT_FLOAT_EQ(mesh.vertices[0].mask, 0.25f);
    EXPECT_FLOAT_EQ(mesh.vertices[1].mask, 1.0f);
    EXPECT_FLOAT_EQ(mesh.vertices[2].mask, 0.0f);

    // Blur keeps the locked vertex mask untouched.
    ASSERT_TRUE(S::BlurSculptMask(mesh, 1));
    EXPECT_FLOAT_EQ(mesh.vertices[0].mask, 0.25f);
    EXPECT_GT(mesh.vertices[1].mask, 0.0f);
    EXPECT_LT(mesh.vertices[1].mask, 1.0f);

    // Clear skips the locked vertex.
    ASSERT_TRUE(S::ClearSculptMask(mesh));
    EXPECT_FLOAT_EQ(mesh.vertices[0].mask, 0.25f);
    EXPECT_FLOAT_EQ(mesh.vertices[1].mask, 0.0f);
    EXPECT_FLOAT_EQ(mesh.vertices[2].mask, 0.0f);

    // Panel wrapper: InvertMask respects lock and records undo.
    S::SculptPanel panel;
    panel.Mesh() = mesh;
    ASSERT_TRUE(panel.InvertMask());
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[0].mask, 0.25f);
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[1].mask, 1.0f);
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[2].mask, 1.0f);
    ASSERT_TRUE(panel.Undo());
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[1].mask, 0.0f);

    // Empty mesh still rejects InvertSculptMask.
    S::EditorSculptMesh empty;
    EXPECT_FALSE(S::InvertSculptMask(empty));
}

TEST(SculptPanel, SmoothAndBlurIterationCounts) {
    namespace S = Engine::Sculpt;
    auto makeLine = []() {
        S::EditorSculptMesh mesh;
        mesh.vertices = {
            S::SculptVertex{Engine::Vec3(0.0f, 0, 0), Engine::Vec3(0, 1, 0),
                            0.0f, false},
            S::SculptVertex{Engine::Vec3(0.2f, 0, 0), Engine::Vec3(0, 1, 0),
                            0.0f, false},
            S::SculptVertex{Engine::Vec3(0.4f, 0, 0), Engine::Vec3(0, 1, 0),
                            0.0f, false},
            S::SculptVertex{Engine::Vec3(0.6f, 0, 0), Engine::Vec3(0, 1, 0),
                            0.0f, false}};
        return mesh;
    };
    S::SculptPanel panel;
    panel.Mesh() = makeLine();
    ASSERT_TRUE(panel.SmoothMesh(1));
    EXPECT_NEAR(panel.Mesh().vertices[0].position.x, 0.2f, 1e-5f);
    EXPECT_NEAR(panel.Mesh().vertices[1].position.x, 0.3f, 1e-5f);
    EXPECT_NEAR(panel.Mesh().vertices[3].position.x, 0.4f, 1e-5f);
    // Two iterations converge further: all four vertices average to 0.3.
    panel.Mesh() = makeLine();
    ASSERT_TRUE(panel.SmoothMesh(2));
    EXPECT_NEAR(panel.Mesh().vertices[0].position.x, 0.3f, 1e-5f);
    EXPECT_NEAR(panel.Mesh().vertices[3].position.x, 0.3f, 1e-5f);

    // Triangle mask [0, 1, 0]: 1 blur vs 2 blur iterations differ.
    auto makeMasked = []() {
        S::EditorSculptMesh mesh;
        mesh.vertices = {
            S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 1, 0),
                            0.0f, false},
            S::SculptVertex{Engine::Vec3(1, 0, 0), Engine::Vec3(0, 1, 0),
                            1.0f, false},
            S::SculptVertex{Engine::Vec3(0, 1, 0), Engine::Vec3(0, 1, 0),
                            0.0f, false}};
        mesh.triangles = {0, 1, 2};
        return mesh;
    };
    panel.Mesh() = makeMasked();
    ASSERT_TRUE(panel.BlurMask(1));
    EXPECT_NEAR(panel.Mesh().vertices[0].mask, 0.25f, 1e-5f);
    EXPECT_NEAR(panel.Mesh().vertices[1].mask, 0.5f, 1e-5f);
    panel.Mesh() = makeMasked();
    ASSERT_TRUE(panel.BlurMask(2));
    EXPECT_NEAR(panel.Mesh().vertices[0].mask, 0.3125f, 1e-5f);
    EXPECT_NEAR(panel.Mesh().vertices[1].mask, 0.375f, 1e-5f);
}

TEST(SculptPanel, SubdivideMeshAddsResolutionAndUndo) {
    namespace S = Engine::Sculpt;
    auto makeTri = []() {
        S::EditorSculptMesh mesh;
        mesh.name = "SculptTri";
        mesh.vertices = {
            S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 1, 0),
                            0.2f, false},
            S::SculptVertex{Engine::Vec3(1, 0, 0), Engine::Vec3(0, 1, 0),
                            0.8f, true},
            S::SculptVertex{Engine::Vec3(0, 1, 0), Engine::Vec3(0, 1, 0),
                            0.4f, false}};
        mesh.triangles = {0, 1, 2};
        return mesh;
    };

    // One Loop subdivision of a boundary triangle: 4 faces / 6 vertices with
    // deterministic midpoint order by sorted edge key ((0,1),(0,2),(1,2)).
    S::EditorSculptMesh mesh = makeTri();
    ASSERT_TRUE(S::SubdivideSculptMesh(mesh, 1));
    ASSERT_EQ(mesh.vertices.size(), 6u);
    ASSERT_EQ(mesh.triangles.size(), 12u);
    EXPECT_EQ(mesh.name, "SculptTri");
    EXPECT_TRUE(mesh.IsValid());
    EXPECT_NEAR(mesh.vertices[0].position.x, 0.125f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[0].position.y, 0.125f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[1].position.x, 0.75f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[1].position.y, 0.125f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[2].position.x, 0.125f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[2].position.y, 0.75f, 1e-5f);
    // Edge midpoints: positions are averages; mask averages; lock is OR.
    EXPECT_NEAR(mesh.vertices[3].position.x, 0.5f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[3].position.y, 0.0f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[3].mask, 0.5f, 1e-5f);
    EXPECT_TRUE(mesh.vertices[3].locked);
    EXPECT_NEAR(mesh.vertices[4].position.x, 0.0f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[4].position.y, 0.5f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[4].mask, 0.3f, 1e-5f);
    EXPECT_FALSE(mesh.vertices[4].locked);
    EXPECT_NEAR(mesh.vertices[5].position.x, 0.5f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[5].position.y, 0.5f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[5].mask, 0.6f, 1e-5f);
    EXPECT_TRUE(mesh.vertices[5].locked);
    for (const S::SculptVertex& v : mesh.vertices)
        EXPECT_NEAR(Engine::Vec3::Length(v.normal), 1.0f, 1e-4f);
    for (uint32 idx : mesh.triangles) EXPECT_LT(idx, 6u);

    // Two iterations quadruple faces twice (16 triangles, 15 vertices).
    S::EditorSculptMesh twice = makeTri();
    ASSERT_TRUE(S::SubdivideSculptMesh(twice, 2));
    EXPECT_EQ(twice.TriangleCount(), 16u);
    EXPECT_EQ(twice.vertices.size(), 15u);
    EXPECT_TRUE(twice.IsValid());

    // Closed tetrahedron uses the interior Loop weight (n=3 -> beta=3/16):
    // vertex 0 starts at origin with neighbors (1,0,0),(0,1,0),(0,0,1).
    S::EditorSculptMesh tetra;
    tetra.vertices = {
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 1, 0), 0.0f, false},
        S::SculptVertex{Engine::Vec3(1, 0, 0), Engine::Vec3(0, 1, 0), 0.0f, false},
        S::SculptVertex{Engine::Vec3(0, 1, 0), Engine::Vec3(0, 1, 0), 0.0f, false},
        S::SculptVertex{Engine::Vec3(0, 0, 1), Engine::Vec3(0, 1, 0), 0.0f, false}};
    tetra.triangles = {0, 2, 1, 0, 1, 3, 1, 2, 3, 2, 0, 3};
    ASSERT_TRUE(S::SubdivideSculptMesh(tetra, 1));
    ASSERT_EQ(tetra.TriangleCount(), 16u);
    EXPECT_NEAR(tetra.vertices[0].position.x, 0.1875f, 1e-5f);
    EXPECT_NEAR(tetra.vertices[0].position.y, 0.1875f, 1e-5f);
    EXPECT_NEAR(tetra.vertices[0].position.z, 0.1875f, 1e-5f);
    EXPECT_TRUE(tetra.IsValid());

    // Fail-closed: invalid iterations, empty/untriangulated meshes and broken
    // indices leave the mesh untouched.
    S::EditorSculptMesh bad = makeTri();
    EXPECT_FALSE(S::SubdivideSculptMesh(bad, 0));
    EXPECT_FALSE(S::SubdivideSculptMesh(bad, 4));
    EXPECT_EQ(bad.vertices.size(), 3u);
    EXPECT_EQ(bad.triangles.size(), 3u);
    S::EditorSculptMesh empty;
    EXPECT_FALSE(S::SubdivideSculptMesh(empty, 1));
    S::EditorSculptMesh untriangulated;
    untriangulated.vertices = makeTri().vertices;
    EXPECT_FALSE(S::SubdivideSculptMesh(untriangulated, 1));
    S::EditorSculptMesh broken = makeTri();
    broken.triangles = {0, 1, 9};
    EXPECT_FALSE(S::SubdivideSculptMesh(broken, 1));
    EXPECT_EQ(broken.vertices.size(), 3u);
    EXPECT_EQ(broken.triangles, std::vector<uint32>({0, 1, 9}));

    // Panel wrapper records undo only on success and restores on undo/redo.
    S::SculptPanel panel;
    panel.Mesh() = makeTri();
    const size_t undoStart = panel.UndoDepth();
    EXPECT_FALSE(panel.SubdivideMesh(0));
    EXPECT_FALSE(panel.SubdivideMesh(4));
    EXPECT_EQ(panel.Mesh().vertices.size(), 3u);
    EXPECT_EQ(panel.UndoDepth(), undoStart);
    ASSERT_TRUE(panel.SubdivideMesh(1));
    EXPECT_EQ(panel.Mesh().vertices.size(), 6u);
    EXPECT_EQ(panel.Mesh().TriangleCount(), 4u);
    EXPECT_EQ(panel.Mesh().name, "SculptTri");
    EXPECT_EQ(panel.UndoDepth(), undoStart + 1u);
    EXPECT_TRUE(panel.CanUndo());
    ASSERT_TRUE(panel.Undo());
    EXPECT_EQ(panel.Mesh().vertices.size(), 3u);
    EXPECT_EQ(panel.Mesh().TriangleCount(), 1u);
    EXPECT_EQ(panel.Mesh().vertices[1].mask, 0.8f);
    EXPECT_TRUE(panel.CanRedo());
    ASSERT_TRUE(panel.Redo());
    EXPECT_EQ(panel.Mesh().vertices.size(), 6u);
    EXPECT_EQ(panel.Mesh().TriangleCount(), 4u);
    EXPECT_FALSE(panel.CanRedo());
    // A broken panel mesh rejects without recording history.
    S::SculptPanel brokenPanel;
    brokenPanel.Mesh() = broken;
    const size_t brokenUndo = brokenPanel.UndoDepth();
    EXPECT_FALSE(brokenPanel.SubdivideMesh(1));
    EXPECT_EQ(brokenPanel.Mesh().vertices.size(), 3u);
    EXPECT_EQ(brokenPanel.UndoDepth(), brokenUndo);
}

TEST(SculptPanel, DecimateMeshByClusteringAndUndo) {
    namespace S = Engine::Sculpt;
    auto makeMesh = []() {
        S::EditorSculptMesh mesh;
        mesh.name = "SculptDecimate";
        mesh.vertices = {
            S::SculptVertex{Engine::Vec3(0.0f, 0.0f, 0.0f),
                            Engine::Vec3(0, 1, 0), 0.2f, false},
            S::SculptVertex{Engine::Vec3(0.1f, 0.0f, 0.0f),
                            Engine::Vec3(0, 1, 0), 0.8f, true},
            S::SculptVertex{Engine::Vec3(1.0f, 0.0f, 0.0f),
                            Engine::Vec3(0, 1, 0), 0.4f, false},
            S::SculptVertex{Engine::Vec3(0.0f, 1.0f, 0.0f),
                            Engine::Vec3(0, 1, 0), 0.5f, false}};
        mesh.triangles = {0, 1, 2, 0, 2, 3};
        return mesh;
    };

    // Cell size 0.5 merges vertices 0 and 1 (same cell): the representative
    // averages mask (0.2+0.8)/2 = 0.5 and ORs locked; the degenerate triangle
    // {0,1,2} is dropped, leaving one triangle {0,2,3} and 3 compacted verts.
    S::EditorSculptMesh mesh = makeMesh();
    ASSERT_TRUE(S::DecimateSculptMesh(mesh, 0.5f));
    ASSERT_EQ(mesh.vertices.size(), 3u);
    ASSERT_EQ(mesh.triangles.size(), 3u);
    EXPECT_EQ(mesh.name, "SculptDecimate");
    EXPECT_TRUE(mesh.IsValid());
    EXPECT_EQ(mesh.vertices[0].position, Engine::Vec3(0.0f, 0.0f, 0.0f));
    EXPECT_NEAR(mesh.vertices[0].mask, 0.5f, 1e-5f);
    EXPECT_TRUE(mesh.vertices[0].locked);
    EXPECT_EQ(mesh.vertices[1].position, Engine::Vec3(1.0f, 0.0f, 0.0f));
    EXPECT_NEAR(mesh.vertices[1].mask, 0.4f, 1e-5f);
    EXPECT_FALSE(mesh.vertices[1].locked);
    EXPECT_EQ(mesh.vertices[2].position, Engine::Vec3(0.0f, 1.0f, 0.0f));
    for (const S::SculptVertex& v : mesh.vertices)
        EXPECT_NEAR(Engine::Vec3::Length(v.normal), 1.0f, 1e-4f);

    // Fail-closed: no merge, all faces collapsed, invalid cell sizes/meshes.
    S::EditorSculptMesh noMerge = makeMesh();
    EXPECT_FALSE(S::DecimateSculptMesh(noMerge, 0.05f));
    EXPECT_EQ(noMerge.vertices.size(), 4u);
    EXPECT_EQ(noMerge.triangles.size(), 6u);
    S::EditorSculptMesh collapsed = makeMesh();
    EXPECT_FALSE(S::DecimateSculptMesh(collapsed, 10.0f));
    EXPECT_EQ(collapsed.vertices.size(), 4u);
    EXPECT_EQ(collapsed.triangles.size(), 6u);
    S::EditorSculptMesh bad = makeMesh();
    EXPECT_FALSE(S::DecimateSculptMesh(bad, 0.0f));
    EXPECT_FALSE(S::DecimateSculptMesh(bad, -1.0f));
    EXPECT_FALSE(S::DecimateSculptMesh(
        bad, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(S::DecimateSculptMesh(
        bad, std::numeric_limits<float>::infinity()));
    EXPECT_EQ(bad.vertices.size(), 4u);
    S::EditorSculptMesh broken = makeMesh();
    broken.triangles = {0, 1, 9};
    EXPECT_FALSE(S::DecimateSculptMesh(broken, 0.5f));
    EXPECT_EQ(broken.vertices.size(), 4u);

    // Panel wrapper records undo only on success and restores via undo/redo.
    S::SculptPanel panel;
    panel.Mesh() = makeMesh();
    const size_t undoStart = panel.UndoDepth();
    EXPECT_FALSE(panel.DecimateMesh(0.05f));
    EXPECT_EQ(panel.Mesh().vertices.size(), 4u);
    EXPECT_EQ(panel.UndoDepth(), undoStart);
    ASSERT_TRUE(panel.DecimateMesh(0.5f));
    EXPECT_EQ(panel.Mesh().vertices.size(), 3u);
    EXPECT_EQ(panel.Mesh().TriangleCount(), 1u);
    EXPECT_EQ(panel.UndoDepth(), undoStart + 1u);
    ASSERT_TRUE(panel.Undo());
    EXPECT_EQ(panel.Mesh().vertices.size(), 4u);
    EXPECT_EQ(panel.Mesh().TriangleCount(), 2u);
    ASSERT_TRUE(panel.Redo());
    EXPECT_EQ(panel.Mesh().vertices.size(), 3u);
    EXPECT_EQ(panel.Mesh().TriangleCount(), 1u);
}

TEST(SceneHierarchyPanel, DuplicatesSubtreeTransformComponentsAndUndo) {
    using namespace Engine;
    Scene scene;
    auto root = std::make_shared<GameObject>("Hero");
    root->GetTransform().SetPosition(Vec3(1.0f, 2.0f, 3.0f));
    root->GetTransform().SetScale(Vec3(2.0f, 3.0f, 4.0f));
    auto* rootMesh = root->AddComponent<MeshComponent>();
    ASSERT_NE(rootMesh, nullptr);
    rootMesh->SetMesh(std::make_shared<Mesh>(Mesh::CreateCube(1.0f)));
    auto child = std::make_shared<GameObject>("Weapon");
    child->GetTransform().SetPosition(Vec3(0.0f, 1.0f, 0.0f));
    root->AddChild(child);
    scene.AddObject(root);
    ASSERT_NE(root->GetSceneEntityId(), 0u);
    ASSERT_NE(child->GetSceneEntityId(), 0u);

    SceneHierarchyPanel panel(&scene);
    UndoStack stack;
    panel.SetUndoStack(&stack);
    ASSERT_TRUE(panel.DuplicateObject(root.get()));
    ASSERT_EQ(scene.GetObjects().size(), 2u);
    GameObject* copy = panel.GetSelected();
    ASSERT_NE(copy, nullptr);
    EXPECT_NE(copy, root.get());
    EXPECT_EQ(copy->GetName(), std::string("Hero_Copy"));
    EXPECT_EQ(copy->GetTransform().GetPosition(), Vec3(1.0f, 2.0f, 3.0f));
    EXPECT_EQ(copy->GetTransform().GetScale(), Vec3(2.0f, 3.0f, 4.0f));
    auto* copyMesh = copy->GetComponent<MeshComponent>();
    ASSERT_NE(copyMesh, nullptr);
    EXPECT_NE(copyMesh, rootMesh);
    ASSERT_EQ(copy->GetChildren().size(), 1u);
    EXPECT_EQ(copy->GetChildren()[0]->GetName(), std::string("Weapon"));
    EXPECT_NE(copy->GetChildren()[0]->GetID(), child->GetID());
    EXPECT_NE(copy->GetChildren()[0]->GetSceneEntityId(),
              child->GetSceneEntityId());
    EXPECT_EQ(copy->GetChildren()[0]->GetTransform().GetPosition(),
              Vec3(0.0f, 1.0f, 0.0f));
    EXPECT_EQ(stack.GetUndoCount(), 2u);

    // Undo removes child then root copy; redo restores both.
    ASSERT_TRUE(stack.Undo());
    EXPECT_EQ(scene.GetObjects().size(), 2u);
    EXPECT_TRUE(copy->GetChildren().empty());
    ASSERT_TRUE(stack.Undo());
    EXPECT_EQ(scene.GetObjects().size(), 1u);
    ASSERT_TRUE(stack.Redo());
    EXPECT_EQ(scene.GetObjects().size(), 2u);
    ASSERT_TRUE(stack.Redo());
    GameObject* restored = scene.FindObject("Hero_Copy");
    ASSERT_NE(restored, nullptr);
    ASSERT_EQ(restored->GetChildren().size(), 1u);
    EXPECT_EQ(restored->GetChildren()[0]->GetName(), std::string("Weapon"));

    // Unsupported components reject the whole duplicate without mutation.
    Scene unsupportedScene;
    auto lightObj = std::make_shared<GameObject>("Sun");
    ASSERT_NE(lightObj->AddComponent<LightComponent>(), nullptr);
    unsupportedScene.AddObject(lightObj);
    SceneHierarchyPanel unsupportedPanel(&unsupportedScene);
    EXPECT_FALSE(unsupportedPanel.DuplicateObject(lightObj.get()));
    EXPECT_EQ(unsupportedScene.GetObjects().size(), 1u);
    EXPECT_FALSE(unsupportedPanel.DuplicateObject(nullptr));
    SceneHierarchyPanel noScene;
    EXPECT_FALSE(noScene.DuplicateObject(lightObj.get()));
}

TEST(SculptPanel, SymmetrizeMeshReflectsKeepsMaskAndUndo) {
    namespace S = Engine::Sculpt;
    auto makeSideTri = [](float32 xBase) {
        S::EditorSculptMesh mesh;
        mesh.name = "SymTri";
        mesh.vertices = {
            S::SculptVertex{Engine::Vec3(xBase, 0.0f, 0.0f),
                            Engine::Vec3(0, 1, 0), 0.2f, false},
            S::SculptVertex{Engine::Vec3(xBase, 1.0f, 0.0f),
                            Engine::Vec3(0, 1, 0), 0.6f, true},
            S::SculptVertex{Engine::Vec3(xBase + 1.0f, 0.0f, 0.0f),
                            Engine::Vec3(0, 1, 0), 0.8f, false}};
        mesh.triangles = {0, 1, 2};
        return mesh;
    };

    // Positive-side triangle mirrors across X preserving masks/locks.
    S::EditorSculptMesh mesh = makeSideTri(1.0f);
    ASSERT_TRUE(S::SymmetrizeSculptMesh(mesh, 0, true, 1e-4f));
    ASSERT_EQ(mesh.TriangleCount(), 2u);
    ASSERT_EQ(mesh.vertices.size(), 6u);
    EXPECT_TRUE(mesh.IsValid());
    EXPECT_EQ(mesh.name, "SymTri");
    EXPECT_EQ(mesh.vertices[3].position, Engine::Vec3(-1.0f, 0.0f, 0.0f));
    EXPECT_EQ(mesh.vertices[4].position, Engine::Vec3(-1.0f, 1.0f, 0.0f));
    EXPECT_EQ(mesh.vertices[5].position, Engine::Vec3(-2.0f, 0.0f, 0.0f));
    EXPECT_FLOAT_EQ(mesh.vertices[3].mask, 0.2f);
    EXPECT_FLOAT_EQ(mesh.vertices[4].mask, 0.6f);
    EXPECT_FALSE(mesh.vertices[3].locked);
    EXPECT_TRUE(mesh.vertices[4].locked);
    EXPECT_FLOAT_EQ(mesh.vertices[5].mask, 0.8f);
    for (const S::SculptVertex& v : mesh.vertices)
        EXPECT_NEAR(Engine::Vec3::Length(v.normal), 1.0f, 1e-4f);

    // Seam vertices on the plane snap and are shared (welded).
    S::EditorSculptMesh seam;
    seam.name = "Seam";
    seam.vertices = {
        S::SculptVertex{Engine::Vec3(5e-5f, 0.0f, 0.0f),
                        Engine::Vec3(0, 1, 0), 0.1f, false},
        S::SculptVertex{Engine::Vec3(0.0f, 1.0f, 0.0f),
                        Engine::Vec3(0, 1, 0), 0.3f, false},
        S::SculptVertex{Engine::Vec3(1.0f, 0.0f, 0.0f),
                        Engine::Vec3(0, 1, 0), 0.7f, true}};
    seam.triangles = {0, 1, 2};
    ASSERT_TRUE(S::SymmetrizeSculptMesh(seam, 0, true, 1e-4f));
    EXPECT_EQ(seam.TriangleCount(), 2u);
    EXPECT_EQ(seam.vertices.size(), 4u);
    EXPECT_FLOAT_EQ(seam.vertices[0].position.x, 0.0f);
    EXPECT_EQ(seam.vertices[3].position, Engine::Vec3(-1.0f, 0.0f, 0.0f));
    EXPECT_TRUE(seam.vertices[3].locked);
    EXPECT_FLOAT_EQ(seam.vertices[3].mask, 0.7f);
    EXPECT_TRUE(seam.IsValid());

    // Negative-side input rejects for +side and mirrors for -side.
    S::EditorSculptMesh negative = makeSideTri(-2.0f);
    const S::EditorSculptMesh negativeBefore = negative;
    EXPECT_FALSE(S::SymmetrizeSculptMesh(negative, 0, true, 1e-4f));
    EXPECT_EQ(negative.vertices.size(), negativeBefore.vertices.size());
    EXPECT_EQ(negative.triangles, negativeBefore.triangles);
    ASSERT_TRUE(S::SymmetrizeSculptMesh(negative, 0, false, 1e-4f));
    ASSERT_EQ(negative.TriangleCount(), 2u);
    ASSERT_EQ(negative.vertices.size(), 6u);
    EXPECT_EQ(negative.vertices[3].position,
              Engine::Vec3(2.0f, 0.0f, 0.0f));

    // Axis Y works on the same symmetric logic.
    S::EditorSculptMesh yMesh = makeSideTri(1.0f);
    for (S::SculptVertex& v : yMesh.vertices) {
        std::swap(v.position.x, v.position.y);
        std::swap(v.normal.x, v.normal.y);
    }
    ASSERT_TRUE(S::SymmetrizeSculptMesh(yMesh, 1, true, 1e-4f));
    EXPECT_EQ(yMesh.TriangleCount(), 2u);
    EXPECT_EQ(yMesh.vertices.size(), 6u);

    // Invalid meshes/parameters reject without mutation.
    S::EditorSculptMesh invalid = makeSideTri(1.0f);
    const S::EditorSculptMesh invalidBefore = invalid;
    EXPECT_FALSE(S::SymmetrizeSculptMesh(invalid, -1, true));
    EXPECT_FALSE(S::SymmetrizeSculptMesh(invalid, 3, true));
    EXPECT_FALSE(S::SymmetrizeSculptMesh(invalid, 0, true, 0.0f));
    EXPECT_FALSE(S::SymmetrizeSculptMesh(
        invalid, 0, true, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_EQ(invalid.vertices.size(), invalidBefore.vertices.size());
    S::EditorSculptMesh empty;
    EXPECT_FALSE(S::SymmetrizeSculptMesh(empty, 0, true));

    // Panel wrapper records one undo step only on success.
    S::SculptPanel panel;
    panel.Mesh() = makeSideTri(1.0f);
    const size_t undoStart = panel.UndoDepth();
    ASSERT_TRUE(panel.SymmetrizeMesh(0, true));
    EXPECT_EQ(panel.Mesh().TriangleCount(), 2u);
    EXPECT_EQ(panel.Mesh().vertices.size(), 6u);
    EXPECT_EQ(panel.UndoDepth(), undoStart + 1u);
    ASSERT_TRUE(panel.Undo());
    EXPECT_EQ(panel.Mesh().vertices.size(), 3u);
    EXPECT_EQ(panel.Mesh().TriangleCount(), 1u);
    ASSERT_TRUE(panel.Redo());
    EXPECT_EQ(panel.Mesh().vertices.size(), 6u);
    EXPECT_FALSE(panel.SymmetrizeMesh(5, true));
    EXPECT_FALSE(panel.SymmetrizeMesh(0, true, 0.0f));
    EXPECT_EQ(panel.UndoDepth(), undoStart + 1u);
}

TEST(SculptPanel, GrowsAndShrinksMaskWithLockedVerticesAndUndo) {
    namespace S = Engine::Sculpt;
    auto makeTri = []() {
        S::EditorSculptMesh mesh;
        mesh.name = "MaskTri";
        mesh.vertices = {
            S::SculptVertex{Engine::Vec3(0.0f, 0.0f, 0.0f),
                            Engine::Vec3(0, 1, 0), 1.0f, false},
            S::SculptVertex{Engine::Vec3(1.0f, 0.0f, 0.0f),
                            Engine::Vec3(0, 1, 0), 0.0f, false},
            S::SculptVertex{Engine::Vec3(0.0f, 1.0f, 0.0f),
                            Engine::Vec3(0, 1, 0), 0.0f, false}};
        mesh.triangles = {0, 1, 2};
        return mesh;
    };

    // Grow at full strength spreads vertex 0's mask onto its neighbours.
    S::EditorSculptMesh mesh = makeTri();
    ASSERT_TRUE(S::GrowSculptMask(mesh, 1, 1.0f));
    EXPECT_FLOAT_EQ(mesh.vertices[0].mask, 1.0f);
    EXPECT_FLOAT_EQ(mesh.vertices[1].mask, 1.0f);
    EXPECT_FLOAT_EQ(mesh.vertices[2].mask, 1.0f);
    // Partial strength blends halfway per pass: 0 -> 0.5 -> 0.75.
    mesh = makeTri();
    ASSERT_TRUE(S::GrowSculptMask(mesh, 1, 0.5f));
    EXPECT_FLOAT_EQ(mesh.vertices[1].mask, 0.5f);
    EXPECT_FLOAT_EQ(mesh.vertices[2].mask, 0.5f);
    ASSERT_TRUE(S::GrowSculptMask(mesh, 1, 0.5f));
    EXPECT_NEAR(mesh.vertices[1].mask, 0.75f, 1e-6f);
    EXPECT_NEAR(mesh.vertices[2].mask, 0.75f, 1e-6f);

    // Two iterations propagate across a 2-triangle diamond (0 and 3 only
    // reach each other through vertices 1/2).
    S::EditorSculptMesh chain;
    chain.name = "MaskChain";
    chain.vertices = {
        S::SculptVertex{Engine::Vec3(0.0f, 0.0f, 0.0f), Engine::Vec3(0, 1, 0),
                        1.0f, false},
        S::SculptVertex{Engine::Vec3(1.0f, 0.0f, 0.0f), Engine::Vec3(0, 1, 0),
                        0.0f, false},
        S::SculptVertex{Engine::Vec3(0.5f, 1.0f, 0.0f), Engine::Vec3(0, 1, 0),
                        0.0f, false},
        S::SculptVertex{Engine::Vec3(0.5f, -1.0f, 0.0f), Engine::Vec3(0, 1, 0),
                        0.0f, false}};
    chain.triangles = {0, 1, 2, 2, 3, 1};
    ASSERT_TRUE(S::GrowSculptMask(chain, 1, 1.0f));
    EXPECT_FLOAT_EQ(chain.vertices[3].mask, 0.0f);
    ASSERT_TRUE(S::GrowSculptMask(chain, 1, 1.0f));
    EXPECT_FLOAT_EQ(chain.vertices[3].mask, 1.0f);

    // Locked vertices neither change nor propagate their mask.
    mesh = makeTri();
    mesh.vertices[1].locked = true;
    ASSERT_TRUE(S::GrowSculptMask(mesh, 1, 1.0f));
    EXPECT_FLOAT_EQ(mesh.vertices[0].mask, 1.0f);
    EXPECT_FLOAT_EQ(mesh.vertices[1].mask, 0.0f);
    EXPECT_FLOAT_EQ(mesh.vertices[2].mask, 1.0f);
    mesh = makeTri();
    mesh.vertices[0].locked = true;
    mesh.vertices[1].mask = 0.0f;
    mesh.vertices[2].mask = 0.0f;
    ASSERT_TRUE(S::GrowSculptMask(mesh, 1, 1.0f));
    EXPECT_FLOAT_EQ(mesh.vertices[1].mask, 0.0f);
    EXPECT_FLOAT_EQ(mesh.vertices[2].mask, 0.0f);

    // Shrink contracts high masks toward the minimum unlocked neighbour.
    mesh = makeTri();
    mesh.vertices[2].mask = 1.0f;
    ASSERT_TRUE(S::ShrinkSculptMask(mesh, 1, 1.0f));
    EXPECT_FLOAT_EQ(mesh.vertices[0].mask, 0.0f);
    EXPECT_FLOAT_EQ(mesh.vertices[1].mask, 0.0f);
    EXPECT_FLOAT_EQ(mesh.vertices[2].mask, 0.0f);
    mesh = makeTri();
    mesh.vertices[2].mask = 1.0f;
    ASSERT_TRUE(S::ShrinkSculptMask(mesh, 1, 0.5f));
    EXPECT_FLOAT_EQ(mesh.vertices[0].mask, 0.5f);
    EXPECT_FLOAT_EQ(mesh.vertices[2].mask, 0.5f);
    mesh = makeTri();
    mesh.vertices[0].locked = true;
    mesh.vertices[2].mask = 1.0f;
    ASSERT_TRUE(S::ShrinkSculptMask(mesh, 1, 1.0f));
    EXPECT_FLOAT_EQ(mesh.vertices[0].mask, 1.0f);
    EXPECT_FLOAT_EQ(mesh.vertices[2].mask, 0.0f);

    // Invalid parameters/meshes reject without mutating masks.
    mesh = makeTri();
    EXPECT_FALSE(S::GrowSculptMask(mesh, 0, 1.0f));
    EXPECT_FALSE(S::GrowSculptMask(mesh, -1, 1.0f));
    EXPECT_FALSE(S::GrowSculptMask(mesh, 1, 0.0f));
    EXPECT_FALSE(S::GrowSculptMask(mesh, 1, -0.1f));
    EXPECT_FALSE(S::GrowSculptMask(
        mesh, 1, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(S::GrowSculptMask(mesh, 1, 1.5f));
    EXPECT_FALSE(S::ShrinkSculptMask(mesh, 0, 1.0f));
    EXPECT_FALSE(S::ShrinkSculptMask(mesh, 1, 0.0f));
    EXPECT_FALSE(S::ShrinkSculptMask(mesh, 1, 1.5f));
    EXPECT_FLOAT_EQ(mesh.vertices[0].mask, 1.0f);
    EXPECT_FLOAT_EQ(mesh.vertices[1].mask, 0.0f);
    S::EditorSculptMesh empty;
    EXPECT_FALSE(S::GrowSculptMask(empty, 1, 1.0f));
    EXPECT_FALSE(S::ShrinkSculptMask(empty, 1, 1.0f));

    // Panel wrapper records one undo step only when the mask changes.
    S::SculptPanel panel;
    panel.Mesh() = makeTri();
    const size_t undoStart = panel.UndoDepth();
    ASSERT_TRUE(panel.GrowMask(1, 1.0f));
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[1].mask, 1.0f);
    EXPECT_EQ(panel.UndoDepth(), undoStart + 1u);
    ASSERT_TRUE(panel.GrowMask(1, 1.0f)); // no-op change
    EXPECT_EQ(panel.UndoDepth(), undoStart + 1u);
    ASSERT_TRUE(panel.Undo());
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[1].mask, 0.0f);
    ASSERT_TRUE(panel.Redo());
    EXPECT_FLOAT_EQ(panel.Mesh().vertices[1].mask, 1.0f);
    EXPECT_FALSE(panel.GrowMask(0, 1.0f));
    EXPECT_EQ(panel.UndoDepth(), undoStart + 1u);

    S::SculptPanel shrinkPanel;
    S::EditorSculptMesh shrinkMesh = makeTri();
    shrinkMesh.vertices[2].mask = 1.0f;
    shrinkPanel.Mesh() = shrinkMesh;
    const size_t shrinkStart = shrinkPanel.UndoDepth();
    ASSERT_TRUE(shrinkPanel.ShrinkMask(1, 1.0f));
    EXPECT_FLOAT_EQ(shrinkPanel.Mesh().vertices[0].mask, 0.0f);
    EXPECT_FLOAT_EQ(shrinkPanel.Mesh().vertices[2].mask, 0.0f);
    EXPECT_EQ(shrinkPanel.UndoDepth(), shrinkStart + 1u);
    ASSERT_TRUE(shrinkPanel.Undo());
    EXPECT_FLOAT_EQ(shrinkPanel.Mesh().vertices[0].mask, 1.0f);
    EXPECT_FLOAT_EQ(shrinkPanel.Mesh().vertices[2].mask, 1.0f);
    EXPECT_FALSE(shrinkPanel.ShrinkMask(1, 0.0f));
    EXPECT_EQ(shrinkPanel.UndoDepth(), shrinkStart);
}

TEST(EditorPanelSelectionBinding, SyncTargetTracksSelection) {
    using Engine::Mesh;
    Engine::MaterialGraphPanel materialPanel;
    EXPECT_TRUE(materialPanel.SelectedName().empty());
    auto mesh = std::make_shared<Mesh>();
    mesh->SetVertices({Engine::Vertex3D{Engine::Vec3(0,0,0), Engine::Vec3(0,1,0), Engine::Vec2(0,0)},
                       Engine::Vertex3D{Engine::Vec3(1,0,0), Engine::Vec3(0,1,0), Engine::Vec2(1,0)},
                       Engine::Vertex3D{Engine::Vec3(0,1,0), Engine::Vec3(0,1,0), Engine::Vec2(0,1)}});
    mesh->SetIndices({0,1,2});
    EXPECT_TRUE(materialPanel.SyncTarget(mesh, "Cube"));
    EXPECT_EQ(materialPanel.SelectedName(), "Cube");
    Engine::Sculpt::SculptPanel sculptPanel;
    EXPECT_TRUE(sculptPanel.SyncTarget(mesh, "Sculpted"));
    EXPECT_EQ(sculptPanel.SelectedName(), "Sculpted");
    Engine::Rig::RigSkinPanel rigPanel;
    EXPECT_TRUE(rigPanel.SyncTarget(mesh, "Rigged"));
    EXPECT_EQ(rigPanel.SelectedName(), "Rigged");
}

TEST(EditorPropertyAttributes, HasFlagChecksBits) {
    using Engine::HasFlag;
    using Engine::PropertyFlag;
    const PropertyFlag readOnly = PropertyFlag::ReadOnly;
    const PropertyFlag hidden = PropertyFlag::Hidden;
    const PropertyFlag combined = readOnly | hidden;
    EXPECT_TRUE(HasFlag(readOnly, readOnly));
    EXPECT_FALSE(HasFlag(readOnly, hidden));
    EXPECT_TRUE(HasFlag(combined, readOnly));
    EXPECT_TRUE(HasFlag(combined, hidden));
    EXPECT_FALSE(HasFlag(PropertyFlag::None, readOnly));
    EXPECT_FALSE(HasFlag(readOnly, PropertyFlag::None));
    EXPECT_EQ(static_cast<uint32>(combined & readOnly),
              static_cast<uint32>(PropertyFlag::ReadOnly));
    EXPECT_EQ(static_cast<uint32>(readOnly & hidden), 0u);
}

TEST(EditorShaderGraph, PinTypeDimensionCoversPinTypes) {
    namespace SG = Engine::ShaderGraph;
    EXPECT_EQ(SG::PinTypeDimension(SG::PinType::Float), 1);
    EXPECT_EQ(SG::PinTypeDimension(SG::PinType::Float2), 2);
    EXPECT_EQ(SG::PinTypeDimension(SG::PinType::Float3), 3);
    EXPECT_EQ(SG::PinTypeDimension(SG::PinType::Float4), 4);
    EXPECT_EQ(SG::PinTypeDimension(SG::PinType::Color), 4);
    EXPECT_EQ(SG::PinTypeDimension(SG::PinType::Texture2D), 1);
    EXPECT_EQ(SG::PinTypeDimension(SG::PinType::SamplerState), 1);
    EXPECT_EQ(SG::PinTypeDimension(SG::PinType::Boolean), 1);
    EXPECT_EQ(SG::PinTypeDimension(SG::PinType::DynamicVector), 1);
    EXPECT_EQ(SG::PinTypeDimension(SG::PinType::Count), 1);
}

TEST(EditorVFXGraph, DefaultGraphFactoryAndBlockRegistration) {
    namespace VFX = Engine::VFX;
    // CreateDefaultVFXGraph returns a graph with the 8 sample blocks.
    std::unique_ptr<VFX::VFXGraph> graph = VFX::CreateDefaultVFXGraph();
    ASSERT_NE(graph, nullptr);
    EXPECT_EQ(graph->GetBlocks().size(), 8u);
    for (const auto& entry : graph->GetBlocks()) {
        ASSERT_NE(entry.second, nullptr);
        EXPECT_NE(entry.first, 0u);
        EXPECT_EQ(entry.second->GetId(), entry.first);
        EXPECT_FALSE(entry.second->GetName().empty());
    }

    // RegisterVFXBlock appends a custom factory entry usable to create blocks.
    auto& factoryList = VFX::GetVFXBlockFactoryList();
    const size_t before = factoryList.size();
    VFX::VFXBlockFactoryEntry entry{
        "Test Block", VFX::BlockCategory::Utility_Random, "Test",
        [](uint32 id) { return std::make_unique<VFX::RandomBlock>(id); }};
    VFX::RegisterVFXBlock(entry);
    ASSERT_EQ(factoryList.size(), before + 1u);
    EXPECT_STREQ(factoryList.back().name, "Test Block");
    EXPECT_STREQ(factoryList.back().group, "Test");
    auto created = factoryList.back().factory(7u);
    ASSERT_NE(created, nullptr);
    EXPECT_EQ(created->GetId(), 7u);
    factoryList.pop_back(); // restore the global registry
    EXPECT_EQ(factoryList.size(), before);
}

TEST(EditorShaderGraph, AddsVector4GradientAndTexelSizeNodes) {
    namespace SG = Engine::ShaderGraph;
    const auto factoryList = SG::GetNodeFactoryList();
    const auto findFactory = [&factoryList](const std::string& name)
        -> const SG::NodeFactoryEntry* {
        for (const auto& entry : factoryList)
            if (name == entry.name) return &entry;
        return nullptr;
    };
    const SG::NodeFactoryEntry* vector4Entry = findFactory("Vector 4");
    const SG::NodeFactoryEntry* gradientEntry = findFactory("Gradient");
    const SG::NodeFactoryEntry* texelEntry = findFactory("Texel Size");
    ASSERT_NE(vector4Entry, nullptr);
    ASSERT_NE(gradientEntry, nullptr);
    ASSERT_NE(texelEntry, nullptr);
    EXPECT_EQ(vector4Entry->category, SG::NodeCategory::Art);
    EXPECT_EQ(gradientEntry->category, SG::NodeCategory::Art);
    EXPECT_EQ(texelEntry->category, SG::NodeCategory::Texture);

    std::unique_ptr<SG::ShaderNode> vector4 = vector4Entry->factory(7u);
    ASSERT_NE(vector4, nullptr);
    EXPECT_EQ(vector4->GetId(), 7u);
    EXPECT_EQ(vector4->GetName(), "Vector 4");
    EXPECT_EQ(vector4->GetCategory(), SG::NodeCategory::Art);
    ASSERT_EQ(vector4->GetInputPins().size(), 1u);
    ASSERT_EQ(vector4->GetOutputPins().size(), 1u);
    EXPECT_EQ(vector4->GetInputPins()[0].type, SG::PinType::Float4);
    EXPECT_EQ(vector4->GetOutputPins()[0].type, SG::PinType::Float4);
    vector4->GetInputPins()[0].defaultValue.f[0] = 0.25f;
    vector4->GetInputPins()[0].defaultValue.f[1] = 0.5f;
    vector4->GetInputPins()[0].defaultValue.f[2] = 0.75f;
    vector4->GetInputPins()[0].defaultValue.f[3] = 1.0f;
    const std::string v4Hlsl = vector4->GenerateHLSL({});
    EXPECT_EQ(v4Hlsl, "float4(0.25, 0.5, 0.75, 1)");
    auto vector4Clone = vector4->Clone(17u);
    ASSERT_NE(vector4Clone, nullptr);
    EXPECT_EQ(vector4Clone->GetId(), 17u);
    EXPECT_EQ(vector4Clone->GetName(), "Vector 4");
    EXPECT_EQ(vector4Clone->GenerateHLSL({}), v4Hlsl);

    std::unique_ptr<SG::ShaderNode> gradient = gradientEntry->factory(8u);
    ASSERT_NE(gradient, nullptr);
    EXPECT_EQ(gradient->GetName(), "Gradient");
    EXPECT_EQ(gradient->GetCategory(), SG::NodeCategory::Art);
    ASSERT_EQ(gradient->GetInputPins().size(), 3u);
    ASSERT_EQ(gradient->GetOutputPins().size(), 1u);
    EXPECT_EQ(gradient->GetInputPins()[0].name, "T");
    EXPECT_EQ(gradient->GetInputPins()[1].name, "Color A");
    EXPECT_EQ(gradient->GetInputPins()[2].name, "Color B");
    EXPECT_EQ(gradient->GetOutputPins()[0].type, SG::PinType::Color);
    const std::string gradientDefault = gradient->GenerateHLSL({});
    EXPECT_NE(gradientDefault.find("lerp("), std::string::npos);
    EXPECT_NE(gradientDefault.find("float4(0, 0, 0, 1)"), std::string::npos);
    EXPECT_NE(gradientDefault.find("float4(1, 1, 1, 1)"), std::string::npos);
    EXPECT_NE(gradientDefault.find("saturate(0.5"), std::string::npos);
    std::unordered_map<uint32, std::string> linkedGradient{
        {gradient->GetInputPins()[0].id, "t"},
        {gradient->GetInputPins()[1].id, "colA"}};
    const std::string gradientLinked = gradient->GenerateHLSL(linkedGradient);
    EXPECT_NE(gradientLinked.find("lerp(colA,"), std::string::npos);
    EXPECT_NE(gradientLinked.find("saturate(t)"), std::string::npos);
    auto gradientClone = gradient->Clone(18u);
    ASSERT_NE(gradientClone, nullptr);
    EXPECT_EQ(gradientClone->GetCategory(), SG::NodeCategory::Art);
    EXPECT_EQ(gradientClone->GenerateHLSL({}), gradientDefault);

    std::unique_ptr<SG::ShaderNode> texel = texelEntry->factory(9u);
    ASSERT_NE(texel, nullptr);
    EXPECT_EQ(texel->GetName(), "Texel Size");
    EXPECT_EQ(texel->GetCategory(), SG::NodeCategory::Texture);
    ASSERT_EQ(texel->GetInputPins().size(), 1u);
    EXPECT_EQ(texel->GetInputPins()[0].type, SG::PinType::Texture2D);
    ASSERT_EQ(texel->GetOutputPins().size(), 1u);
    EXPECT_EQ(texel->GetOutputPins()[0].type, SG::PinType::Float2);
    EXPECT_NE(texel->GenerateHLSL({}).find("_MainTex_TexelSize.xy"),
              std::string::npos);
    EXPECT_NE(texel->GeneratePropertyDecl().find("_MainTex_TexelSize"),
              std::string::npos);
    auto texelClone = texel->Clone(19u);
    ASSERT_NE(texelClone, nullptr);
    EXPECT_EQ(texelClone->GetId(), 19u);
    EXPECT_EQ(texelClone->GenerateHLSL({}), texel->GenerateHLSL({}));

    // Cloning preserves edited pin defaults across value nodes, including
    // pre-existing Color/Float/Noise nodes.
    SG::FloatNode floatNode(20u);
    floatNode.SetValue(2.5f);
    auto floatClone = floatNode.Clone(30u);
    ASSERT_NE(floatClone, nullptr);
    EXPECT_EQ(floatClone->GenerateHLSL({}), "2.5");
    SG::ColorNode colorNode(21u);
    colorNode.SetColor(glm::vec4(0.1f, 0.2f, 0.3f, 0.4f));
    auto colorClone = colorNode.Clone(31u);
    ASSERT_NE(colorClone, nullptr);
    EXPECT_EQ(colorClone->GenerateHLSL({}), colorNode.GenerateHLSL({}));
    SG::Vector3Node vector3Node(22u);
    vector3Node.GetInputPins()[0].defaultValue.f[0] = 1.5f;
    vector3Node.GetInputPins()[0].defaultValue.f[2] = -3.0f;
    auto vector3Clone = vector3Node.Clone(32u);
    ASSERT_NE(vector3Clone, nullptr);
    EXPECT_EQ(vector3Clone->GenerateHLSL({}), vector3Node.GenerateHLSL({}));
    SG::NoiseNode noiseNode(23u);
    noiseNode.GetInputPins()[1].defaultValue.f[0] = 4.0f;
    auto noiseClone = noiseNode.Clone(33u);
    ASSERT_NE(noiseClone, nullptr);
    EXPECT_EQ(noiseClone->GenerateHLSL({}), noiseNode.GenerateHLSL({}));
    SG::SampleTexture2DNode textureNode(24u);
    textureNode.GetInputPins()[1].defaultValue.texturePath = "textures/test.png";
    auto textureClone = textureNode.Clone(34u);
    ASSERT_NE(textureClone, nullptr);
    EXPECT_EQ(textureClone->GetInputPins()[1].defaultValue.texturePath,
              std::string("textures/test.png"));

    // JSON persistence resolves the new node types through the factory.
    SG::ShaderGraph graph;
    const uint32 v4Id = graph.AddNode(vector4Entry->factory(0));
    const uint32 gradientId = graph.AddNode(gradientEntry->factory(0));
    const uint32 texelId = graph.AddNode(texelEntry->factory(0));
    ASSERT_NE(v4Id, 0u);
    ASSERT_NE(gradientId, 0u);
    ASSERT_NE(texelId, 0u);
    const std::string json = graph.ToJSON();
    SG::ShaderGraph loaded;
    ASSERT_TRUE(loaded.FromJSON(json));
    ASSERT_EQ(loaded.GetNodes().size(), 3u);
    ASSERT_NE(loaded.GetNode(v4Id), nullptr);
    EXPECT_EQ(loaded.GetNode(v4Id)->GetName(), "Vector 4");
    ASSERT_NE(loaded.GetNode(gradientId), nullptr);
    EXPECT_EQ(loaded.GetNode(gradientId)->GetName(), "Gradient");
    ASSERT_NE(loaded.GetNode(texelId), nullptr);
    EXPECT_EQ(loaded.GetNode(texelId)->GetName(), "Texel Size");
}

TEST(EditorShaderGraph, AddsRerouteCustomHlslAndSubgraphNodes) {
    namespace SG = Engine::ShaderGraph;
    const auto factoryList = SG::GetNodeFactoryList();
    const auto findFactory = [&factoryList](const std::string& name)
        -> const SG::NodeFactoryEntry* {
        for (const auto& entry : factoryList)
            if (name == entry.name) return &entry;
        return nullptr;
    };
    const SG::NodeFactoryEntry* rerouteEntry = findFactory("Reroute");
    const SG::NodeFactoryEntry* customEntry = findFactory("Custom HLSL");
    const SG::NodeFactoryEntry* subgraphEntry = findFactory("Subgraph");
    ASSERT_NE(rerouteEntry, nullptr);
    ASSERT_NE(customEntry, nullptr);
    ASSERT_NE(subgraphEntry, nullptr);
    EXPECT_EQ(rerouteEntry->category, SG::NodeCategory::Reroute);
    EXPECT_EQ(customEntry->category, SG::NodeCategory::CustomHLSL);
    EXPECT_EQ(subgraphEntry->category, SG::NodeCategory::SubgraphRef);

    std::unique_ptr<SG::ShaderNode> reroute = rerouteEntry->factory(51u);
    ASSERT_NE(reroute, nullptr);
    EXPECT_EQ(reroute->GetId(), 51u);
    EXPECT_EQ(reroute->GetName(), "Reroute");
    EXPECT_EQ(reroute->GetCategory(), SG::NodeCategory::Reroute);
    ASSERT_EQ(reroute->GetInputPins().size(), 1u);
    ASSERT_EQ(reroute->GetOutputPins().size(), 1u);
    EXPECT_EQ(reroute->GetInputPins()[0].type, SG::PinType::DynamicVector);
    EXPECT_EQ(reroute->GenerateHLSL({}), "0");
    std::unordered_map<uint32, std::string> routed{
        {reroute->GetInputPins()[0].id, "sourceExpr"}};
    EXPECT_EQ(reroute->GenerateHLSL(routed), "sourceExpr");
    auto rerouteClone = reroute->Clone(61u);
    ASSERT_NE(rerouteClone, nullptr);
    EXPECT_EQ(rerouteClone->GetId(), 61u);
    EXPECT_EQ(rerouteClone->GetName(), "Reroute");

    std::unique_ptr<SG::ShaderNode> custom = customEntry->factory(52u);
    ASSERT_NE(custom, nullptr);
    EXPECT_EQ(custom->GetName(), "Custom HLSL");
    EXPECT_EQ(custom->GetCategory(), SG::NodeCategory::CustomHLSL);
    ASSERT_EQ(custom->GetInputPins().size(), 1u);
    ASSERT_EQ(custom->GetOutputPins().size(), 1u);
    EXPECT_EQ(custom->GetInputPins()[0].name, "myInput");
    EXPECT_EQ(custom->GetInputPins()[0].type, SG::PinType::Float);
    EXPECT_EQ(custom->GetOutputPins()[0].name, "result");
    EXPECT_EQ(custom->GetOutputPins()[0].type, SG::PinType::Float);
    EXPECT_EQ(custom->GenerateHLSL({}), "0 * 2.0");
    std::unordered_map<uint32, std::string> customLinks{
        {custom->GetInputPins()[0].id, "col"}};
    EXPECT_EQ(custom->GenerateHLSL(customLinks), "col * 2.0");
    const std::string customCode =
        "// @input float a\n// @input float3 b\n// @output float sum\n"
        "return a + b.x;";
    custom->SetHLSLCode(customCode);
    ASSERT_EQ(custom->GetInputPins().size(), 2u);
    ASSERT_EQ(custom->GetOutputPins().size(), 1u);
    EXPECT_EQ(custom->GetInputPins()[0].name, "a");
    EXPECT_EQ(custom->GetInputPins()[1].name, "b");
    EXPECT_EQ(custom->GetInputPins()[1].type, SG::PinType::Float3);
    EXPECT_EQ(custom->GetOutputPins()[0].name, "sum");
    std::unordered_map<uint32, std::string> customLinks2{
        {custom->GetInputPins()[0].id, "x"},
        {custom->GetInputPins()[1].id, "vec"}};
    EXPECT_EQ(custom->GenerateHLSL(customLinks2), "x + vec.x");
    auto customClone = custom->Clone(62u);
    ASSERT_NE(customClone, nullptr);
    EXPECT_EQ(customClone->GetHLSLCode(), customCode);
    EXPECT_EQ(customClone->GetInputPins().size(), 2u);
    std::unordered_map<uint32, std::string> cloneLinks{
        {customClone->GetInputPins()[0].id, "x"},
        {customClone->GetInputPins()[1].id, "vec"}};
    EXPECT_EQ(customClone->GenerateHLSL(cloneLinks), "x + vec.x");

    std::unique_ptr<SG::ShaderNode> subgraph = subgraphEntry->factory(53u);
    ASSERT_NE(subgraph, nullptr);
    EXPECT_EQ(subgraph->GetName(), "Subgraph");
    EXPECT_EQ(subgraph->GetCategory(), SG::NodeCategory::SubgraphRef);
    subgraph->SetSubgraphPath("sub/double.sg");
    EXPECT_EQ(subgraph->GetSubgraphPath(), "sub/double.sg");
    std::unordered_map<uint32, std::string> subLinks{
        {subgraph->GetInputPins()[0].id, "v"}};
    EXPECT_EQ(subgraph->GenerateHLSL(subLinks), "v");
    auto subgraphClone = subgraph->Clone(63u);
    ASSERT_NE(subgraphClone, nullptr);
    EXPECT_EQ(subgraphClone->GetSubgraphPath(), "sub/double.sg");

    SG::ShaderGraph graph;
    const uint32 rerouteId = graph.AddNode(rerouteEntry->factory(0));
    const uint32 customId = graph.AddNode(customEntry->factory(0));
    const uint32 subgraphId = graph.AddNode(subgraphEntry->factory(0));
    ASSERT_NE(rerouteId, 0u);
    ASSERT_NE(customId, 0u);
    ASSERT_NE(subgraphId, 0u);
    auto* customInGraph =
        dynamic_cast<SG::CustomHLSLNode*>(graph.GetNode(customId));
    ASSERT_NE(customInGraph, nullptr);
    customInGraph->SetHLSLCode(customCode);
    graph.GetNode(subgraphId)->SetSubgraphPath("sub/double.sg");
    const std::string json = graph.ToJSON();
    SG::ShaderGraph loaded;
    ASSERT_TRUE(loaded.FromJSON(json));
    ASSERT_EQ(loaded.GetNodes().size(), 3u);
    ASSERT_NE(loaded.GetNode(rerouteId), nullptr);
    EXPECT_EQ(loaded.GetNode(rerouteId)->GetName(), "Reroute");
    const auto* loadedCustom =
        dynamic_cast<const SG::CustomHLSLNode*>(
            loaded.GetNode(customId));
    ASSERT_NE(loadedCustom, nullptr);
    EXPECT_EQ(loadedCustom->GetHLSLCode(), customCode);
    EXPECT_EQ(loadedCustom->GetInputPins().size(), 2u);
    EXPECT_EQ(loadedCustom->GetOutputPins().size(), 1u);
    ASSERT_NE(loaded.GetNode(subgraphId), nullptr);
    EXPECT_EQ(loaded.GetNode(subgraphId)->GetSubgraphPath(),
              "sub/double.sg");
}

TEST(EditorVFXGraph, CompilerEmitsBlockPropertiesAndSpawnOutputBlocks) {
    namespace VFX = Engine::VFX;
    VFX::VFXGraph graph;
    graph.CreateDefaultTemplate();
    const uint32 gravityId =
        graph.AddBlock(std::make_unique<VFX::GravityBlock>(0));
    const uint32 trailId =
        graph.AddBlock(std::make_unique<VFX::TrailOutputBlock>(0));
    const uint32 spawnDistId =
        graph.AddBlock(std::make_unique<VFX::SpawnDistanceBlock>(0));
    graph.GetOrCreateContext(VFX::ContextType::Update).blockIds.push_back(
        gravityId);
    graph.GetOrCreateContext(VFX::ContextType::Output).blockIds.push_back(
        trailId);
    graph.GetOrCreateContext(VFX::ContextType::Spawn).blockIds.push_back(
        spawnDistId);
    const VFX::VFXCompileResult compiled = VFX::VFXCompiler::Compile(&graph);
    ASSERT_TRUE(compiled.success);
    EXPECT_TRUE(compiled.errors.empty());
    EXPECT_NE(compiled.hlslCode.find("float _Gravity = "), std::string::npos);
    EXPECT_NE(compiled.hlslCode.find("float _GravityScale = "),
              std::string::npos);
    EXPECT_NE(compiled.hlslCode.find("float _SpawnRate = "),
              std::string::npos);
    EXPECT_NE(compiled.hlslCode.find("int _TrailSamples = "),
              std::string::npos);
    EXPECT_NE(compiled.hlslCode.find("// Spawn Block: Spawn Rate"),
              std::string::npos);
    EXPECT_NE(compiled.hlslCode.find("// Spawn Block: Spawn Distance"),
              std::string::npos);
    EXPECT_NE(compiled.hlslCode.find("// SpawnDistance: emit"),
              std::string::npos);
    EXPECT_NE(compiled.hlslCode.find("Output Blocks"),
              std::string::npos);
    EXPECT_NE(compiled.hlslCode.find("// Output Block: Trail"),
              std::string::npos);
    EXPECT_NE(compiled.hlslCode.find("// TrailOutput:"), std::string::npos);
    const VFX::VFXCompileResult again = VFX::VFXCompiler::Compile(&graph);
    ASSERT_TRUE(again.success);
    EXPECT_EQ(again.hlslCode, compiled.hlslCode);

    // Disabled blocks contribute neither properties nor context code.
    ASSERT_NE(graph.GetBlock(gravityId), nullptr);
    graph.GetBlock(gravityId)->SetEnabled(false);
    const VFX::VFXCompileResult disabled = VFX::VFXCompiler::Compile(&graph);
    ASSERT_TRUE(disabled.success);
    EXPECT_EQ(disabled.hlslCode.find("_Gravity ="), std::string::npos);
    EXPECT_EQ(disabled.hlslCode.find("_GravityScale"), std::string::npos);
    EXPECT_EQ(disabled.hlslCode.find("// Block: Gravity"),
              std::string::npos);
    ASSERT_NE(graph.GetBlock(trailId), nullptr);
    graph.GetBlock(trailId)->SetEnabled(false);
    const VFX::VFXCompileResult noOutput =
        VFX::VFXCompiler::Compile(&graph);
    ASSERT_TRUE(noOutput.success);
    EXPECT_EQ(noOutput.hlslCode.find("Output Blocks"),
              std::string::npos);
    EXPECT_EQ(noOutput.hlslCode.find("_TrailSamples"), std::string::npos);
    graph.GetBlock(spawnDistId)->SetEnabled(false);
    const VFX::VFXCompileResult noSpawnDist =
        VFX::VFXCompiler::Compile(&graph);
    ASSERT_TRUE(noSpawnDist.success);
    EXPECT_EQ(noSpawnDist.hlslCode.find("Spawn Block: Spawn Distance"),
              std::string::npos);
    EXPECT_EQ(noSpawnDist.hlslCode.find("_SpawnDistanceRate"),
              std::string::npos);
}

TEST(EditorVFXGraph, RemainingCategoriesRegisteredAndBlocksGenerate) {
    namespace VFX = Engine::VFX;
    VFX::RegisterAllVFXBlocks();
    auto& list = VFX::GetVFXBlockFactoryList();
    const auto findEntry = [&list](VFX::BlockCategory category)
        -> const VFX::VFXBlockFactoryEntry* {
        for (const auto& entry : list)
            if (entry.category == category) return &entry;
        return nullptr;
    };
    VFX::VFXGraph probeGraph;
    for (int c = static_cast<int>(VFX::BlockCategory::Spawn_Burst);
         c < static_cast<int>(VFX::BlockCategory::Utility_Count); ++c) {
        const VFX::BlockCategory category =
            static_cast<VFX::BlockCategory>(c);
        ASSERT_NE(findEntry(category), nullptr)
            << "category " << c << " has no registered factory block";
        auto block = probeGraph.CreateBlockByCategory(
            category, static_cast<uint32>(c + 1));
        ASSERT_NE(block, nullptr) << "category " << c;
        EXPECT_EQ(block->GetId(), static_cast<uint32>(c + 1));
        EXPECT_FALSE(block->GetName().empty());
    }

    const VFX::VFXBlockFactoryEntry* spawnDistanceEntry =
        findEntry(VFX::BlockCategory::Spawn_Distance);
    const VFX::VFXBlockFactoryEntry* vectorFieldEntry =
        findEntry(VFX::BlockCategory::Update_VectorField);
    const VFX::VFXBlockFactoryEntry* noiseEntry =
        findEntry(VFX::BlockCategory::Update_Noise);
    const VFX::VFXBlockFactoryEntry* sampleTexEntry =
        findEntry(VFX::BlockCategory::Utility_SampleTex);
    const VFX::VFXBlockFactoryEntry* mathEntry =
        findEntry(VFX::BlockCategory::Utility_Math);
    ASSERT_NE(spawnDistanceEntry, nullptr);
    ASSERT_NE(vectorFieldEntry, nullptr);
    ASSERT_NE(noiseEntry, nullptr);
    ASSERT_NE(sampleTexEntry, nullptr);
    ASSERT_NE(mathEntry, nullptr);

    std::unique_ptr<VFX::VFXBlock> spawnDistance =
        spawnDistanceEntry->factory(31u);
    ASSERT_NE(spawnDistance, nullptr);
    EXPECT_EQ(spawnDistance->GetName(), "Spawn Distance");
    EXPECT_FALSE(spawnDistance->GetInputPins().empty());
    EXPECT_FALSE(spawnDistance->GetOutputPins().empty());
    EXPECT_NE(spawnDistance->GenerateHLSL({}).find("SpawnDistance"),
              std::string::npos);
    EXPECT_NE(spawnDistance->GeneratePropertyDecl().find("_SpawnDistanceRate"),
              std::string::npos);

    std::unique_ptr<VFX::VFXBlock> vectorField =
        vectorFieldEntry->factory(32u);
    ASSERT_NE(vectorField, nullptr);
    EXPECT_EQ(vectorField->GetName(), "Vector Field");
    EXPECT_NE(vectorField->GenerateHLSL({}).find("VectorField"),
              std::string::npos);
    EXPECT_NE(vectorField->GenerateHLSL({}).find("p.velocity"),
              std::string::npos);
    EXPECT_NE(vectorField->GeneratePropertyDecl().find("_VectorFieldDir"),
              std::string::npos);
    auto vectorFieldClone = vectorField->Clone(42u);
    ASSERT_NE(vectorFieldClone, nullptr);
    EXPECT_EQ(vectorFieldClone->GetCategory(),
              VFX::BlockCategory::Update_VectorField);

    std::unique_ptr<VFX::VFXBlock> noise = noiseEntry->factory(33u);
    ASSERT_NE(noise, nullptr);
    EXPECT_EQ(noise->GetName(), "Noise");
    EXPECT_NE(noise->GenerateHLSL({}).find("Noise:"), std::string::npos);
    EXPECT_NE(noise->GenerateHLSL({}).find("p.velocity"), std::string::npos);
    EXPECT_NE(noise->GeneratePropertyDecl().find("_NoiseAmplitude"),
              std::string::npos);

    std::unique_ptr<VFX::VFXBlock> sampleTex = sampleTexEntry->factory(34u);
    ASSERT_NE(sampleTex, nullptr);
    EXPECT_EQ(sampleTex->GetName(), "Sample Texture");
    ASSERT_EQ(sampleTex->GetOutputPins().size(), 2u);
    EXPECT_NE(sampleTex->GenerateHLSL({}).find("_VFXTexture.SampleLevel"),
              std::string::npos);
    EXPECT_NE(sampleTex->GeneratePropertyDecl().find("_VFXTexture"),
              std::string::npos);
    std::unordered_map<uint32, std::string> texLinks{
        {sampleTex->GetInputPins()[0].id, "uv"}};
    EXPECT_NE(sampleTex->GenerateHLSL(texLinks).find("sampler_VFXTexture, uv"),
              std::string::npos);

    std::unique_ptr<VFX::VFXBlock> math = mathEntry->factory(35u);
    ASSERT_NE(math, nullptr);
    auto* mathBlock = dynamic_cast<VFX::MathBlock*>(math.get());
    ASSERT_NE(mathBlock, nullptr);
    EXPECT_EQ(mathBlock->GetName(), "Math");
    EXPECT_EQ(mathBlock->GetInputPins().size(), 2u);
    EXPECT_NE(mathBlock->GenerateHLSL({}).find("_MathA + _MathB"),
              std::string::npos);
    EXPECT_FALSE(mathBlock->SetOperation(-1));
    EXPECT_FALSE(mathBlock->SetOperation(4));
    ASSERT_TRUE(mathBlock->SetOperation(2));
    EXPECT_EQ(mathBlock->GetOperation(), 2);
    EXPECT_NE(mathBlock->GenerateHLSL({}).find("_MathA * _MathB"),
              std::string::npos);
    mathBlock->SetOperands(2.5f, 4.0f);
    EXPECT_NE(mathBlock->GeneratePropertyDecl().find("2.5"),
              std::string::npos);
    EXPECT_NE(mathBlock->GeneratePropertyDecl().find("4.000000"),
              std::string::npos);
    auto mathClone = mathBlock->Clone(45u);
    ASSERT_NE(mathClone, nullptr);
    EXPECT_EQ(mathClone->GenerateHLSL({}), mathBlock->GenerateHLSL({}));
    ASSERT_TRUE(mathBlock->SetOperation(3));
    EXPECT_NE(mathBlock->GenerateHLSL({}).find("abs(_MathB) > 1e-8"),
              std::string::npos);
    ASSERT_TRUE(mathBlock->SetOperation(1));
    EXPECT_NE(mathBlock->GenerateHLSL({}).find("_MathA - _MathB"),
              std::string::npos);

    // New Update blocks compile in the graph and survive JSON round-trip.
    VFX::VFXGraph graph;
    graph.CreateDefaultTemplate();
    const uint32 vfId = graph.AddBlock(vectorFieldEntry->factory(0));
    const uint32 noiseId = graph.AddBlock(noiseEntry->factory(0));
    auto& updateCtx = graph.GetOrCreateContext(VFX::ContextType::Update);
    updateCtx.blockIds.push_back(vfId);
    updateCtx.blockIds.push_back(noiseId);
    const VFX::VFXCompileResult compiled = VFX::VFXCompiler::Compile(&graph);
    EXPECT_TRUE(compiled.success);
    EXPECT_NE(compiled.hlslCode.find("// VectorField:"), std::string::npos);
    EXPECT_NE(compiled.hlslCode.find("// Noise:"), std::string::npos);
    const std::string json = graph.ToJSON();
    VFX::VFXGraph loaded;
    ASSERT_TRUE(loaded.FromJSON(json));
    EXPECT_EQ(loaded.GetBlocks().size(), graph.GetBlocks().size());
    bool foundVectorField = false;
    bool foundNoise = false;
    for (const auto& entry : loaded.GetBlocks()) {
        ASSERT_NE(entry.second, nullptr);
        if (entry.second->GetCategory() == VFX::BlockCategory::Update_VectorField)
            foundVectorField = true;
        if (entry.second->GetCategory() == VFX::BlockCategory::Update_Noise)
            foundNoise = true;
    }
    EXPECT_TRUE(foundVectorField);
    EXPECT_TRUE(foundNoise);
}

TEST(EditorVFXGraph, VortexCollisionTrailAndLightBlocksRegister) {
    namespace VFX = Engine::VFX;
    VFX::RegisterAllVFXBlocks();
    auto& list = VFX::GetVFXBlockFactoryList();
    const auto findEntry = [&list](VFX::BlockCategory category)
        -> const VFX::VFXBlockFactoryEntry* {
        for (const auto& entry : list)
            if (entry.category == category) return &entry;
        return nullptr;
    };
    const VFX::VFXBlockFactoryEntry* vortexEntry =
        findEntry(VFX::BlockCategory::Update_Vortex);
    const VFX::VFXBlockFactoryEntry* collisionEntry =
        findEntry(VFX::BlockCategory::Update_Collision);
    const VFX::VFXBlockFactoryEntry* trailEntry =
        findEntry(VFX::BlockCategory::Output_Trail);
    const VFX::VFXBlockFactoryEntry* lightEntry =
        findEntry(VFX::BlockCategory::Output_Light);
    ASSERT_NE(vortexEntry, nullptr);
    ASSERT_NE(collisionEntry, nullptr);
    ASSERT_NE(trailEntry, nullptr);
    ASSERT_NE(lightEntry, nullptr);

    std::unique_ptr<VFX::VFXBlock> vortex = vortexEntry->factory(11u);
    std::unique_ptr<VFX::VFXBlock> collision = collisionEntry->factory(12u);
    std::unique_ptr<VFX::VFXBlock> trail = trailEntry->factory(13u);
    std::unique_ptr<VFX::VFXBlock> light = lightEntry->factory(14u);
    ASSERT_NE(vortex, nullptr);
    ASSERT_NE(collision, nullptr);
    ASSERT_NE(trail, nullptr);
    ASSERT_NE(light, nullptr);
    EXPECT_EQ(vortex->GetId(), 11u);
    EXPECT_EQ(vortex->GetName(), "Vortex");
    EXPECT_EQ(vortex->GetCategory(), VFX::BlockCategory::Update_Vortex);
    EXPECT_FALSE(vortex->GetInputPins().empty());
    EXPECT_NE(vortex->GenerateHLSL({}).find("Vortex"), std::string::npos);
    EXPECT_NE(vortex->GenerateHLSL({}).find("p.velocity"), std::string::npos);
    EXPECT_NE(vortex->GeneratePropertyDecl().find("_VortexStrength"),
              std::string::npos);
    EXPECT_EQ(collision->GetName(), "Collision");
    EXPECT_EQ(collision->GetCategory(), VFX::BlockCategory::Update_Collision);
    EXPECT_NE(collision->GenerateHLSL({}).find("p.position.y"),
              std::string::npos);
    EXPECT_NE(collision->GenerateHLSL({}).find("p.velocity.y"),
              std::string::npos);
    EXPECT_NE(collision->GeneratePropertyDecl().find("_CollisionRestitution"),
              std::string::npos);
    EXPECT_EQ(trail->GetName(), "Trail");
    EXPECT_EQ(trail->GetCategory(), VFX::BlockCategory::Output_Trail);
    EXPECT_EQ(trail->GetInputPins().size(), 2u);
    EXPECT_NE(trail->GenerateHLSL({}).find("TrailOutput"), std::string::npos);
    EXPECT_NE(trail->GeneratePropertyDecl().find("_TrailSamples"),
              std::string::npos);
    EXPECT_EQ(light->GetName(), "Point Light");
    EXPECT_EQ(light->GetCategory(), VFX::BlockCategory::Output_Light);
    EXPECT_EQ(light->GetInputPins().size(), 2u);
    EXPECT_NE(light->GenerateHLSL({}).find("LightOutput"), std::string::npos);
    EXPECT_NE(light->GeneratePropertyDecl().find("_LightIntensity"),
              std::string::npos);

    // Clone preserves name/category and reassigns the id; HLSL stays identical.
    auto vortexClone = vortex->Clone(21u);
    ASSERT_NE(vortexClone, nullptr);
    EXPECT_EQ(vortexClone->GetId(), 21u);
    EXPECT_EQ(vortexClone->GetName(), vortex->GetName());
    EXPECT_EQ(vortexClone->GetCategory(), vortex->GetCategory());
    EXPECT_EQ(vortexClone->GenerateHLSL({}), vortex->GenerateHLSL({}));
    auto trailClone = trail->Clone(22u);
    ASSERT_NE(trailClone, nullptr);
    EXPECT_EQ(trailClone->GetCategory(), VFX::BlockCategory::Output_Trail);
    EXPECT_EQ(trailClone->GeneratePropertyDecl(), trail->GeneratePropertyDecl());

    // New blocks compile inside Update/Output contexts and round-trip JSON via
    // CreateBlockByCategory through the factory registry.
    VFX::VFXGraph graph;
    graph.CreateDefaultTemplate();
    const uint32 vortexId = graph.AddBlock(vortexEntry->factory(0));
    const uint32 collisionId = graph.AddBlock(collisionEntry->factory(0));
    auto& updateCtx = graph.GetOrCreateContext(VFX::ContextType::Update);
    updateCtx.blockIds.push_back(vortexId);
    updateCtx.blockIds.push_back(collisionId);
    const VFX::VFXCompileResult compiled = VFX::VFXCompiler::Compile(&graph);
    EXPECT_TRUE(compiled.success);
    EXPECT_TRUE(compiled.errors.empty());
    EXPECT_NE(compiled.hlslCode.find("// Vortex: tangential velocity around axis"),
              std::string::npos);
    EXPECT_NE(compiled.hlslCode.find("// Collision: plane collision with bounce and friction"),
              std::string::npos);

    auto byCategory = graph.CreateBlockByCategory(
        VFX::BlockCategory::Output_Trail, 5u);
    ASSERT_NE(byCategory, nullptr);
    EXPECT_EQ(byCategory->GetName(), "Trail");
    EXPECT_EQ(byCategory->GetId(), 5u);
    const std::string json = graph.ToJSON();
    VFX::VFXGraph loaded;
    ASSERT_TRUE(loaded.FromJSON(json));
    EXPECT_EQ(loaded.GetBlocks().size(), graph.GetBlocks().size());
    bool foundVortex = false;
    bool foundCollision = false;
    for (const auto& entry : loaded.GetBlocks()) {
        ASSERT_NE(entry.second, nullptr);
        if (entry.second->GetCategory() == VFX::BlockCategory::Update_Vortex)
            foundVortex = true;
        if (entry.second->GetCategory() == VFX::BlockCategory::Update_Collision)
            foundCollision = true;
    }
    EXPECT_TRUE(foundVortex);
    EXPECT_TRUE(foundCollision);
}

TEST(EditorAssetDatabase, DuplicatesAssetWithFreshGuidMetaAndFailClosed) {
    using namespace Engine;
    auto& db = EditorAssetDatabase::Get();
    std::error_code ec;
    const std::filesystem::path root =
        std::filesystem::temp_directory_path(ec) /
        ("engine_assetdb_" + GUID::Generate().ToString());
    ASSERT_FALSE(ec);
    const std::filesystem::path assets = root / "Assets";
    const std::filesystem::path library = root / "Library";
    std::filesystem::create_directories(assets, ec);
    ASSERT_FALSE(ec);
    const std::filesystem::path sourcePath = assets / "hero.png";
    {
        std::ofstream out(sourcePath, std::ios::binary);
        out << "PNG-DATA";
    }
    db.Initialize(assets.string(), library.string());
    db.ScanSync();
    const GUID sourceGuid = db.GetGUID(sourcePath.string());
    ASSERT_TRUE(sourceGuid.IsValid());
    EXPECT_EQ(db.GetAssetType(sourceGuid), AssetType::Texture);

    std::vector<std::pair<GUID, std::string>> imported;
    AssetDatabaseCallbacks callbacks;
    callbacks.onAssetImported = [&](const GUID& guid,
                                    const std::string& path) {
        imported.emplace_back(guid, path);
    };
    db.SetCallbacks(callbacks);
    GUID duplicated;
    ASSERT_TRUE(db.DuplicateAsset(sourceGuid, "hero_copy", duplicated));
    EXPECT_TRUE(duplicated.IsValid());
    EXPECT_NE(duplicated, sourceGuid);
    const std::filesystem::path targetPath = assets / "hero_copy.png";
    EXPECT_TRUE(std::filesystem::exists(targetPath));
    EXPECT_TRUE(std::filesystem::exists(targetPath.string() + ".meta"));
    auto readAll = [](const std::filesystem::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in),
                           std::istreambuf_iterator<char>());
    };
    EXPECT_EQ(readAll(sourcePath), std::string("PNG-DATA"));
    EXPECT_EQ(readAll(targetPath), std::string("PNG-DATA"));
    const AssetMeta* meta = db.GetMeta(duplicated);
    ASSERT_NE(meta, nullptr);
    EXPECT_EQ(meta->guid, duplicated);
    EXPECT_EQ(meta->type, AssetType::Texture);
    EXPECT_EQ(meta->originalPath, targetPath.string());
    EXPECT_EQ(meta->virtualPath, db.ToVirtualPath(targetPath.string()));
    EXPECT_FALSE(meta->isDirectory);
    EXPECT_EQ(meta->fileSize, 8);
    EXPECT_EQ(db.GetGUID(targetPath.string()), duplicated);
    EXPECT_EQ(db.GetGUIDByVirtual(meta->virtualPath), duplicated);
    EXPECT_EQ(db.GetGUID(sourcePath.string()), sourceGuid);
    ASSERT_EQ(imported.size(), 1u);
    EXPECT_EQ(imported[0].first, duplicated);
    EXPECT_EQ(imported[0].second, targetPath.string());

    // A fresh scan reads the duplicated .meta and keeps its new GUID.
    db.SetCallbacks({});
    db.ScanSync();
    EXPECT_EQ(db.GetGUID(targetPath.string()), duplicated);
    EXPECT_EQ(db.GetGUID(sourcePath.string()), sourceGuid);
    AssetMeta readBack;
    ASSERT_TRUE(db.ReadMetaFile(targetPath.string() + ".meta", readBack));
    EXPECT_EQ(readBack.guid, duplicated);

    // Invalid inputs and collisions fail closed with out GUID untouched.
    const GUID sentinel = GUID::Generate();
    GUID out = sentinel;
    EXPECT_FALSE(db.DuplicateAsset(sourceGuid, "hero_copy", out));
    EXPECT_FALSE(db.DuplicateAsset(sourceGuid, "", out));
    EXPECT_FALSE(db.DuplicateAsset(sourceGuid, "sub/dir", out));
    EXPECT_FALSE(db.DuplicateAsset(sourceGuid, "..", out));
    EXPECT_FALSE(db.DuplicateAsset(sourceGuid, "bad:name", out));
    EXPECT_FALSE(db.DuplicateAsset(GUID{}, "other", out));
    EXPECT_FALSE(db.DuplicateAsset(GUID::Generate(), "other", out));
    EXPECT_EQ(out, sentinel);
    EXPECT_FALSE(std::filesystem::exists(assets / "other.png"));
    EXPECT_EQ(db.GetAllAssets().size(), 2u);

    // Missing source file fails closed and removes nothing.
    std::filesystem::remove(sourcePath, ec);
    ASSERT_FALSE(ec);
    EXPECT_FALSE(db.DuplicateAsset(sourceGuid, "hero_copy2", out));
    EXPECT_EQ(out, sentinel);
    EXPECT_FALSE(std::filesystem::exists(assets / "hero_copy2.png"));
    EXPECT_EQ(db.GetAllAssets().size(), 2u);

    db.SetCallbacks({});
    std::filesystem::remove_all(root, ec);
    EXPECT_FALSE(ec);
}

struct SceneManagerTestGuard {
    SceneManagerTestGuard() {
        if (!Engine::SceneManager::IsInitialized()) Engine::SceneManager::Init();
    }
    ~SceneManagerTestGuard() { Engine::SceneManager::Shutdown(); }
};

TEST(EditorSceneGroupTools, BuildsValidatesFiltersAndCollectsIssues) {
    using namespace Engine;
    SceneGroupEditState edit;
    edit.groupName = "  Arena  ";
    edit.masterScene = " Arena_Main ";
    edit.description = "  Main arena description  ";
    edit.isStreaming = true;
    edit.boundingRadius = 42.5f;
    edit.entries.push_back(SceneGroupEntry{" Arena_Env ", true, false, 75});
    edit.entries.push_back(SceneGroupEntry{"Arena_NPCs", false, true, 10});
    SceneGroup built;
    ASSERT_TRUE(BuildSceneGroupFromEditState(edit, built));
    EXPECT_EQ(built.groupName, "Arena");
    EXPECT_EQ(built.masterScene, "Arena_Main");
    EXPECT_EQ(built.description, "Main arena description");
    EXPECT_TRUE(built.isStreaming);
    EXPECT_FLOAT_EQ(built.boundingRadius, 42.5f);
    ASSERT_EQ(built.subScenes.size(), 2u);
    EXPECT_EQ(built.subScenes[0].sceneName, "Arena_Env");
    EXPECT_FALSE(built.subScenes[0].loadAsync);
    EXPECT_EQ(built.subScenes[1].loadPriority, 10);

    const SceneGroupEditState state = MakeSceneGroupEditState(built);
    EXPECT_EQ(state.groupName, "Arena");
    EXPECT_EQ(state.description, "Main arena description");
    EXPECT_FLOAT_EQ(state.boundingRadius, 42.5f);
    EXPECT_EQ(state.entries.size(), 2u);

    SceneGroup unchanged;
    unchanged.groupName = "Sentinel";
    std::string error;
    SceneGroupEditState bad = edit;
    bad.entries.push_back(SceneGroupEntry{"Arena_Env", true, true, 5});
    EXPECT_FALSE(BuildSceneGroupFromEditState(bad, unchanged, &error));
    EXPECT_FALSE(error.empty());
    EXPECT_EQ(unchanged.groupName, "Sentinel");
    bad = edit;
    bad.entries.push_back(SceneGroupEntry{"Arena_Main", true, true, 5});
    EXPECT_FALSE(BuildSceneGroupFromEditState(bad, unchanged, &error));
    bad = edit;
    bad.groupName = "Bad/Name";
    EXPECT_FALSE(BuildSceneGroupFromEditState(bad, unchanged, &error));
    bad = edit;
    bad.masterScene = "Bad\nName";
    EXPECT_FALSE(BuildSceneGroupFromEditState(bad, unchanged, &error));
    bad = edit;
    bad.entries[0].loadPriority = 101;
    EXPECT_FALSE(BuildSceneGroupFromEditState(bad, unchanged, &error));
    bad = edit;
    bad.boundingRadius = -1.0f;
    EXPECT_FALSE(BuildSceneGroupFromEditState(bad, unchanged, &error));
    bad = edit;
    bad.boundingRadius = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(BuildSceneGroupFromEditState(bad, unchanged, &error));
    bad = edit;
    bad.groupName = "   ";
    EXPECT_FALSE(BuildSceneGroupFromEditState(bad, unchanged, &error));
    EXPECT_EQ(unchanged.groupName, "Sentinel");

    EXPECT_TRUE(SceneGroupMatchesSearch(built, ""));
    EXPECT_TRUE(SceneGroupMatchesSearch(built, "  "));
    EXPECT_TRUE(SceneGroupMatchesSearch(built, "ARENA_MAIN"));
    EXPECT_TRUE(SceneGroupMatchesSearch(built, "npc"));
    EXPECT_TRUE(SceneGroupMatchesSearch(built, "arena description"));
    EXPECT_FALSE(SceneGroupMatchesSearch(built, "missing"));
    SceneGroup other;
    other.groupName = "Beta";
    other.masterScene = "Beta_Main";
    EXPECT_TRUE(CollectSceneGroupIssues({built, other}).empty());
    const auto duplicateIssues = CollectSceneGroupIssues({built, built});
    ASSERT_FALSE(duplicateIssues.empty());
    bool hasDuplicate = false;
    for (const auto& issue : duplicateIssues)
        if (issue.message.find("duplicate group name") != std::string::npos)
            hasDuplicate = true;
    EXPECT_TRUE(hasDuplicate);

    // Strict parser leaves caller output untouched on malformed input.
    SceneGroupConfig parsed;
    parsed.groups.resize(1);
    parsed.groups[0].groupName = "Keep";
    EXPECT_FALSE(SceneGroupConfig::TryLoadFromJson("{bad", parsed, &error));
    EXPECT_EQ(parsed.groups.size(), 1u);
    EXPECT_EQ(parsed.groups[0].groupName, "Keep");
    EXPECT_TRUE(SceneGroupConfig::TryLoadFromJson(R"({"groups":[]})", parsed,
                                                  &error));
    EXPECT_TRUE(parsed.groups.empty());
}

TEST(SceneManager, LoadsValidatesUpsertsReplacesDeletesAndSavesFullFields) {
    using namespace Engine;
    SceneManagerTestGuard guard;
    ASSERT_TRUE(SceneManager::IsInitialized());
    const std::string json = R"({
        "groups": [
            {
                "groupName": "Alpha",
                "masterScene": "Alpha_Main",
                "description": "first group",
                "boundingRadius": 12.5,
                "isStreaming": true,
                "subScenes": [
                    {"sceneName": "Alpha_Sub", "required": false,
                     "loadAsync": false, "loadPriority": 40}
                ]
            },
            {
                "groupName": "Beta",
                "masterScene": "Beta_Main",
                "subScenes": []
            }
        ]
    })";
    ASSERT_TRUE(SceneManager::LoadGroupConfigFromString(json));
    const auto& groups = SceneManager::GetSceneGroups();
    ASSERT_EQ(groups.size(), 2u);
    EXPECT_EQ(groups[0].groupName, "Alpha");
    EXPECT_EQ(groups[0].description, "first group");
    EXPECT_FLOAT_EQ(groups[0].boundingRadius, 12.5f);
    EXPECT_TRUE(groups[0].isStreaming);
    ASSERT_EQ(groups[0].subScenes.size(), 1u);
    EXPECT_FALSE(groups[0].subScenes[0].required);
    EXPECT_FALSE(groups[0].subScenes[0].loadAsync);
    EXPECT_EQ(groups[0].subScenes[0].loadPriority, 40);

    // Invalid configs fail closed and keep existing groups intact.
    EXPECT_FALSE(SceneManager::LoadGroupConfigFromString("{not json"));
    EXPECT_FALSE(SceneManager::LoadGroupConfigFromString(
        R"({"groups":[{"groupName":"","masterScene":"M"}]})"));
    EXPECT_FALSE(SceneManager::LoadGroupConfigFromString(
        R"({"groups":[{"groupName":"Dup","masterScene":"M"},
                      {"groupName":"Dup","masterScene":"M2"}]})"));
    EXPECT_FALSE(SceneManager::LoadGroupConfigFromString(R"({"foo":[]})"));
    ASSERT_EQ(SceneManager::GetSceneGroups().size(), 2u);
    EXPECT_EQ(SceneManager::GetSceneGroups()[0].groupName, "Alpha");

    std::string error;
    SceneGroup gamma;
    gamma.groupName = "Gamma";
    gamma.masterScene = "Gamma_Main";
    gamma.description = "third";
    ASSERT_TRUE(SceneManager::UpsertSceneGroup(gamma, &error));
    ASSERT_EQ(SceneManager::GetSceneGroups().size(), 3u);
    gamma.description = "third-updated";
    ASSERT_TRUE(SceneManager::UpsertSceneGroup(gamma, &error));
    ASSERT_EQ(SceneManager::GetSceneGroups().size(), 3u);
    EXPECT_EQ(SceneManager::GetSceneGroups()[2].description,
              "third-updated");
    SceneGroup invalid = gamma;
    invalid.masterScene = "";
    EXPECT_FALSE(SceneManager::UpsertSceneGroup(invalid, &error));
    EXPECT_FALSE(error.empty());
    EXPECT_EQ(SceneManager::GetSceneGroups().size(), 3u);

    SceneGroup collision = gamma;
    collision.groupName = "Alpha";
    EXPECT_FALSE(SceneManager::ReplaceSceneGroup("Gamma", collision, &error));
    EXPECT_EQ(SceneManager::GetSceneGroups()[2].groupName, "Gamma");
    SceneGroup renamed = gamma;
    renamed.groupName = "Delta";
    ASSERT_TRUE(SceneManager::ReplaceSceneGroup("Gamma", renamed, &error));
    EXPECT_EQ(SceneManager::GetSceneGroups()[2].groupName, "Delta");
    EXPECT_FALSE(SceneManager::ReplaceSceneGroup("Missing", renamed, &error));

    EXPECT_FALSE(SceneManager::DeleteSceneGroup("Missing"));
    EXPECT_TRUE(SceneManager::DeleteSceneGroup("Beta"));
    ASSERT_EQ(SceneManager::GetSceneGroups().size(), 2u);

    std::error_code ec;
    const std::filesystem::path path =
        std::filesystem::temp_directory_path(ec) /
        ("scene_groups_" + GUID::Generate().ToString() + ".json");
    ASSERT_FALSE(ec);
    ASSERT_TRUE(SceneManager::SaveGroupConfig(path.string()));
    const SceneGroupConfig loaded =
        SceneGroupConfig::LoadFromFile(path.string());
    ASSERT_EQ(loaded.groups.size(), 2u);
    EXPECT_EQ(loaded.groups[0].groupName, "Alpha");
    EXPECT_EQ(loaded.groups[0].description, "first group");
    EXPECT_FLOAT_EQ(loaded.groups[0].boundingRadius, 12.5f);
    EXPECT_TRUE(loaded.groups[0].isStreaming);
    ASSERT_EQ(loaded.groups[0].subScenes.size(), 1u);
    EXPECT_FALSE(loaded.groups[0].subScenes[0].required);
    EXPECT_FALSE(loaded.groups[0].subScenes[0].loadAsync);
    EXPECT_EQ(loaded.groups[0].subScenes[0].loadPriority, 40);

    ASSERT_TRUE(SceneManager::LoadGroupConfigFromString(R"({"groups":[]})"));
    EXPECT_TRUE(SceneManager::GetSceneGroups().empty());
    ASSERT_TRUE(SceneManager::LoadGroupConfig(path.string()));
    ASSERT_EQ(SceneManager::GetSceneGroups().size(), 2u);
    EXPECT_EQ(SceneManager::GetSceneGroups()[0].description, "first group");
    EXPECT_FLOAT_EQ(SceneManager::GetSceneGroups()[0].boundingRadius, 12.5f);
    EXPECT_TRUE(SceneManager::GetSceneGroups()[0].isStreaming);
    EXPECT_FALSE(SceneManager::GetSceneGroups()[0].subScenes[0].loadAsync);
    std::filesystem::remove(path, ec);
    EXPECT_FALSE(ec);
}

TEST(SceneManagerPanel, EditsSavesDeletesFiltersCreatesAndSwitches) {
    using namespace Engine;
    SceneManagerTestGuard guard;
    std::error_code ec;
    const std::filesystem::path path =
        std::filesystem::temp_directory_path(ec) /
        ("scene_manager_panel_" + GUID::Generate().ToString() + ".json");
    ASSERT_FALSE(ec);
    const std::string configJson = R"({
        "groups": [
            {
                "groupName": "Alpha",
                "masterScene": "Alpha_Main",
                "description": "first group",
                "boundingRadius": 12.5,
                "isStreaming": true,
                "subScenes": [
                    {"sceneName": "Alpha_Sub", "required": true,
                     "loadAsync": true, "loadPriority": 40}
                ]
            },
            {
                "groupName": "Beta",
                "masterScene": "Beta_Main",
                "description": "second group",
                "boundingRadius": 0.0,
                "isStreaming": false,
                "subScenes": []
            }
        ]
    })";
    ASSERT_TRUE(SceneManager::LoadGroupConfigFromString(configJson));

    SceneManagerPanel panel;
    panel.SetConfigPath(path.string());
    EXPECT_FALSE(panel.LoadSceneGroupToEdit("Missing"));
    EXPECT_FALSE(panel.IsEditing());
    ASSERT_TRUE(panel.LoadSceneGroupToEdit("Alpha"));
    EXPECT_TRUE(panel.IsEditing());
    EXPECT_FALSE(panel.IsGroupDirty());
    EXPECT_EQ(panel.GetEditState().groupName, "Alpha");

    panel.EditState().groupName = "  Arena  ";
    panel.EditState().masterScene = " Arena_Main ";
    panel.EditState().description = "updated";
    panel.EditState().isStreaming = true;
    panel.EditState().boundingRadius = 55.0f;
    panel.EditState().entries = {
        SceneGroupEntry{"Arena_Sub", true, false, 33}};
    ASSERT_TRUE(panel.SaveCurrentGroup());
    EXPECT_FALSE(panel.IsGroupDirty());
    EXPECT_TRUE(panel.LastOperationSucceeded());
    EXPECT_EQ(panel.GetEditState().groupName, "Arena");
    const auto& groups = SceneManager::GetSceneGroups();
    ASSERT_EQ(groups.size(), 2u);
    EXPECT_EQ(groups[0].groupName, "Arena");
    EXPECT_EQ(groups[0].masterScene, "Arena_Main");
    EXPECT_EQ(groups[0].description, "updated");
    EXPECT_FLOAT_EQ(groups[0].boundingRadius, 55.0f);
    ASSERT_EQ(groups[0].subScenes.size(), 1u);
    EXPECT_FALSE(groups[0].subScenes[0].loadAsync);
    EXPECT_EQ(groups[0].subScenes[0].loadPriority, 33);

    SceneGroupConfig persisted;
    std::string parseError;
    {
        std::ifstream file(path);
        ASSERT_TRUE(file.is_open());
        const std::string content((std::istreambuf_iterator<char>(file)),
                                  std::istreambuf_iterator<char>());
        ASSERT_TRUE(SceneGroupConfig::TryLoadFromJson(content, persisted,
                                                      &parseError))
            << parseError;
    }
    ASSERT_EQ(persisted.groups.size(), 2u);
    EXPECT_EQ(persisted.groups[0].description, "updated");
    EXPECT_FLOAT_EQ(persisted.groups[0].boundingRadius, 55.0f);
    EXPECT_EQ(persisted.groups[0].subScenes[0].loadPriority, 33);

    // Invalid edit and rename collision fail closed.
    panel.EditState().entries.push_back(
        SceneGroupEntry{"Arena_Sub", true, true, 1});
    EXPECT_FALSE(panel.SaveCurrentGroup());
    EXPECT_FALSE(panel.LastOperationSucceeded());
    EXPECT_EQ(SceneManager::GetSceneGroups()[0].description, "updated");
    ASSERT_EQ(SceneManager::GetSceneGroups()[0].subScenes.size(), 1u);
    panel.EditState().entries.pop_back();
    panel.EditState().groupName = "Beta";
    EXPECT_FALSE(panel.SaveCurrentGroup());
    EXPECT_EQ(SceneManager::GetSceneGroups().size(), 2u);
    panel.EditState().groupName = "Arena";

    panel.SetGroupFilterSettings("", true, true);
    EXPECT_TRUE(panel.PassesFilter("Arena"));
    EXPECT_TRUE(panel.PassesFilter("Beta"));
    EXPECT_FALSE(panel.PassesFilter("Missing"));
    panel.SetGroupFilterSettings("aren", true, true);
    EXPECT_TRUE(panel.PassesFilter("Arena"));
    EXPECT_FALSE(panel.PassesFilter("Beta"));
    panel.SetGroupFilterSettings("", false, true);
    EXPECT_FALSE(panel.PassesFilter("Arena"));
    EXPECT_TRUE(panel.PassesFilter("Beta"));
    panel.SetGroupFilterSettings("", true, false);
    EXPECT_TRUE(panel.PassesFilter("Arena"));
    EXPECT_FALSE(panel.PassesFilter("Beta"));

    std::vector<std::string> switched;
    panel.SetSceneSwitchCallback(
        [&](const std::string& name) { switched.push_back(name); });
    panel.QuickSwitchToGroup("Arena");
    panel.QuickSwitchToGroup("Missing");
    ASSERT_EQ(switched.size(), 1u);
    EXPECT_EQ(switched[0], "Arena");

    std::string error;
    ASSERT_TRUE(panel.CreateSceneLevel("  NewLevel  ", &error));
    ASSERT_NE(SceneManager::FindLevel("NewLevel"), nullptr);
    EXPECT_EQ(SceneManager::FindLevel("NewLevel")->GetInfo().filePath,
              "assets/scenes/NewLevel.scene");
    EXPECT_FALSE(panel.CreateSceneLevel("NewLevel", &error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(panel.CreateSceneLevel("bad/name", &error));
    EXPECT_FALSE(panel.CreateSceneLevel("", &error));
    EXPECT_EQ(SceneManager::GetLevelManager().GetLevelCount(), 1u);

    ASSERT_TRUE(panel.DeleteGroup("Arena"));
    EXPECT_FALSE(panel.IsEditing());
    ASSERT_EQ(SceneManager::GetSceneGroups().size(), 1u);
    EXPECT_EQ(SceneManager::GetSceneGroups()[0].groupName, "Beta");
    EXPECT_FALSE(panel.DeleteGroup("Arena"));
    {
        const SceneGroupConfig persistedAfterDelete =
            SceneGroupConfig::LoadFromFile(path.string());
        ASSERT_EQ(persistedAfterDelete.groups.size(), 1u);
        EXPECT_EQ(persistedAfterDelete.groups[0].groupName, "Beta");
    }

    panel.SetSceneSwitchCallback({});
    std::filesystem::remove(path, ec);
    EXPECT_FALSE(ec);
}

TEST(EditorAssetBrowserTools, FormatsPathsMountsAndScansDirectory) {
    using namespace Engine;
    EXPECT_EQ(FormatAssetBrowserSize(0), "0 B");
    EXPECT_EQ(FormatAssetBrowserSize(-5), "0 B");
    EXPECT_EQ(FormatAssetBrowserSize(1023), "1023 B");
    EXPECT_EQ(FormatAssetBrowserSize(1024), "1.0 KB");
    EXPECT_EQ(FormatAssetBrowserSize(1536), "1.5 KB");
    EXPECT_EQ(FormatAssetBrowserSize(1024 * 1024), "1.0 MB");
    EXPECT_EQ(FormatAssetBrowserTime(0), "Never");
    EXPECT_EQ(FormatAssetBrowserTime(-10), "Never");
    EXPECT_EQ(FormatAssetBrowserTime(1700000000), "2023-11-14 22:13");

    std::string mountName;
    std::string relative;
    ASSERT_TRUE(ParseMountVfsPath("Game:", mountName, relative));
    EXPECT_EQ(mountName, "Game");
    EXPECT_TRUE(relative.empty());
    EXPECT_EQ(FormatMountVfsPath(mountName, relative), "Game:");
    ASSERT_TRUE(ParseMountVfsPath("Game:Sub/Dir/", mountName, relative));
    EXPECT_EQ(mountName, "Game");
    EXPECT_EQ(relative, "Sub/Dir");
    EXPECT_EQ(FormatMountVfsPath(mountName, relative), "Game:Sub/Dir");
    ASSERT_TRUE(ParseMountVfsPath("Game:Sub\\Dir2", mountName, relative));
    EXPECT_EQ(relative, "Sub/Dir2");
    EXPECT_FALSE(ParseMountVfsPath("", mountName, relative));
    EXPECT_FALSE(ParseMountVfsPath(":Sub", mountName, relative));
    EXPECT_FALSE(ParseMountVfsPath("Game:../evil", mountName, relative));
    EXPECT_FALSE(ParseMountVfsPath("Game:Sub/../evil", mountName, relative));
    EXPECT_FALSE(ParseMountVfsPath("Bad/Name:Sub", mountName, relative));
    EXPECT_FALSE(ParseMountVfsPath("Game:Sub//Dir", mountName, relative));

    std::error_code ec;
    const std::filesystem::path root =
        std::filesystem::temp_directory_path(ec) /
        ("asset_browser_tools_" + GUID::Generate().ToString());
    ASSERT_FALSE(ec);
    const std::filesystem::path sub = root / "Sub";
    const std::filesystem::path dir = root / "Sub" / "Dir";
    std::filesystem::create_directories(dir, ec);
    ASSERT_FALSE(ec);
    EXPECT_TRUE(IsPathWithinRoot(root.string(), root.string()));
    EXPECT_TRUE(IsPathWithinRoot(root.string(), dir.string()));
    EXPECT_FALSE(IsPathWithinRoot(root.string(), (root.string() + "2").c_str()));
    EXPECT_FALSE(IsPathWithinRoot(
        root.string(), (root / ".." / "outside").string()));
    EXPECT_EQ(BuildMountPhysicalPath(root.string(), "Sub/Dir"),
              dir.lexically_normal().string());
    EXPECT_TRUE(BuildMountPhysicalPath(root.string(), "../escape").empty());
    EXPECT_TRUE(BuildMountPhysicalPath("", "Sub").empty());

    {
        std::ofstream(root / "beta.png", std::ios::binary) << "abc";
        std::ofstream(root / "alpha.mat", std::ios::binary) << "12345";
        std::ofstream(root / ".hidden", std::ios::binary) << "x";
        std::ofstream(root / "skip.meta", std::ios::binary) << "{}";
        std::filesystem::create_directories(root / "zeta", ec);
        ASSERT_FALSE(ec);
        std::filesystem::create_directories(root / "AlphaDir", ec);
        ASSERT_FALSE(ec);
        std::ofstream(root / "AlphaDir" / "inner.txt", std::ios::binary)
            << "hello";
    }
    const auto entries = ScanMountDirectory("Game", root.string(), "");
    ASSERT_EQ(entries.size(), 5u);
    EXPECT_EQ(entries[0].displayName, "AlphaDir");
    EXPECT_TRUE(entries[0].isDirectory);
    EXPECT_EQ(entries[0].virtualPath, "Game:AlphaDir");
    EXPECT_EQ(entries[1].displayName, "Sub");
    EXPECT_TRUE(entries[1].isDirectory);
    EXPECT_EQ(entries[1].virtualPath, "Game:Sub");
    EXPECT_EQ(entries[2].displayName, "zeta");
    EXPECT_TRUE(entries[2].isDirectory);
    EXPECT_EQ(entries[3].displayName, "alpha.mat");
    EXPECT_EQ(entries[3].type, AssetType::Material);
    EXPECT_EQ(entries[3].fileSize, 5);
    EXPECT_EQ(entries[3].virtualPath, "Game:alpha.mat");
    EXPECT_EQ(entries[4].displayName, "beta.png");
    EXPECT_EQ(entries[4].type, AssetType::Texture);
    EXPECT_EQ(entries[4].fileSize, 3);
    const auto nested = ScanMountDirectory("Game", root.string(), "AlphaDir");
    ASSERT_EQ(nested.size(), 1u);
    EXPECT_EQ(nested[0].displayName, "inner.txt");
    EXPECT_EQ(nested[0].virtualPath, "Game:AlphaDir/inner.txt");
    EXPECT_EQ(nested[0].fileSize, 5);
    EXPECT_TRUE(ScanMountDirectory("Game", root.string(), "../escape").empty());
    std::filesystem::remove_all(root, ec);
    EXPECT_FALSE(ec);
}

TEST(AssetBrowserPanel, NavigatesResolvesVfsAndFilters) {
    using namespace Engine;
    std::error_code ec;
    const std::filesystem::path base =
        std::filesystem::temp_directory_path(ec) /
        ("asset_browser_panel_" + GUID::Generate().ToString());
    ASSERT_FALSE(ec);
    const std::filesystem::path rootA = base / "A";
    const std::filesystem::path rootB = base / "B";
    std::filesystem::create_directories(rootA, ec);
    ASSERT_FALSE(ec);
    std::filesystem::create_directories(rootB / "Inner", ec);
    ASSERT_FALSE(ec);
    std::ofstream(rootA / "hero.png", std::ios::binary) << "png";

    AssetBrowserPanel panel;
    panel.Mount("Game", rootA.string(), false, 0);
    panel.Mount("Ro", rootB.string(), true, 5);
    EXPECT_EQ(panel.GetActiveRoot(), "Game");
    panel.NavigateTo("Game:Sub/Dir");
    EXPECT_EQ(panel.GetCurrentDirectory(), "Game:Sub/Dir");
    EXPECT_EQ(panel.GetActiveRoot(), "Game");
    panel.NavigateTo("Assets/Sub");
    EXPECT_EQ(panel.GetCurrentDirectory(), "Assets/Sub");
    panel.NavigateTo("Other/Sub");
    EXPECT_EQ(panel.GetCurrentDirectory(), "Assets/Sub");
    panel.NavigateTo("Ro:");
    EXPECT_EQ(panel.GetCurrentDirectory(), "Ro:");
    EXPECT_EQ(panel.GetActiveRoot(), "Ro");
    panel.NavigateTo("Ro:Inner");
    EXPECT_EQ(panel.GetCurrentDirectory(), "Ro:Inner");
    panel.NavigateTo("Missing:");
    EXPECT_EQ(panel.GetCurrentDirectory(), "Ro:Inner");
    panel.NavigateTo("Ro:../escape");
    EXPECT_EQ(panel.GetCurrentDirectory(), "Ro:Inner");
    panel.NavigateTo("Ro:a//b");
    EXPECT_EQ(panel.GetCurrentDirectory(), "Ro:Inner");
    panel.NavigateTo("");
    EXPECT_EQ(panel.GetCurrentDirectory(), "Ro:Inner");

    EXPECT_EQ(panel.ResolveVFSPath("Game:hero.png"),
              (rootA / "hero.png").lexically_normal().string());
    EXPECT_EQ(panel.ResolveVFSPath("Ro:Inner"),
              (rootB / "Inner").lexically_normal().string());
    EXPECT_TRUE(panel.ResolveVFSPath("Ro:../x").empty());
    EXPECT_TRUE(panel.ResolveVFSPath("Missing:").empty());
    EXPECT_TRUE(panel.IsReadOnlyPath("Ro:"));
    EXPECT_TRUE(panel.IsReadOnlyPath("Ro:Inner"));
    EXPECT_FALSE(panel.IsReadOnlyPath("Game:hero.png"));
    EXPECT_FALSE(panel.IsReadOnlyPath("Assets/hero.png"));
    const auto& mounts = panel.GetMountPoints();
    ASSERT_EQ(mounts.size(), 2u);
    const VFSMountPoint* gameMount = nullptr;
    const VFSMountPoint* roMount = nullptr;
    for (const auto& mount : mounts) {
        if (mount.mountName == "Game") gameMount = &mount;
        if (mount.mountName == "Ro") roMount = &mount;
    }
    ASSERT_NE(gameMount, nullptr);
    ASSERT_NE(roMount, nullptr);
    EXPECT_TRUE(panel.IsPathUnderMount(rootA.string(), *gameMount));
    EXPECT_TRUE(panel.IsPathUnderMount((rootA / "hero.png").string(), *gameMount));
    EXPECT_FALSE(panel.IsPathUnderMount((rootA.string() + "2/x").c_str(),
                                        *gameMount));
    EXPECT_TRUE(panel.IsPathUnderMount(rootB.string(), *roMount));
    EXPECT_FALSE(panel.IsPathUnderMount(rootA.string(), *roMount));

    panel.NavigateTo("Ro:Inner");
    EXPECT_EQ(panel.VFSToVirtual((rootB / "Inner" / "file.txt").string()),
              "Ro:Inner/file.txt");
    EXPECT_EQ(panel.VFSToVirtual((rootA / "hero.png").string()),
              "Game:hero.png");
    EXPECT_TRUE(panel.VFSToVirtual((base / "outside.txt").string()).empty());

    EXPECT_EQ(panel.GetViewMode(), AssetBrowserPanel::ViewMode::Grid);
    panel.SetViewMode(AssetBrowserPanel::ViewMode::List);
    EXPECT_EQ(panel.GetViewMode(), AssetBrowserPanel::ViewMode::List);
    panel.SetShowFilterBar(true);
    EXPECT_TRUE(panel.IsFilterBarVisible());
    panel.SetTypeFilter(AssetType::Texture);
    EXPECT_EQ(panel.GetTypeFilter(), AssetType::Texture);
    panel.SetFavoritesOnlyFilter(true);
    EXPECT_TRUE(panel.GetFavoritesOnlyFilter());
    panel.SetSearchText("type:Texture");
    EXPECT_EQ(panel.GetSearchText(), "type:Texture");

    SearchQuery malformed;
    SearchToken sizeToken;
    sizeToken.type = SearchToken::SizeFilter;
    sizeToken.op = ">";
    sizeToken.value = "notanumber";
    malformed.tokens.push_back(sizeToken);
    AssetBrowserEntry entry;
    entry.displayName = "hero.png";
    entry.fileSize = 10;
    EXPECT_FALSE(malformed.Match(entry));
    SearchQuery tagQuery;
    SearchToken tagToken;
    tagToken.type = SearchToken::TagFilter;
    tagToken.value = "boss";
    tagQuery.tokens.push_back(tagToken);
    EXPECT_TRUE(tagQuery.Match(entry));

    std::filesystem::remove_all(base, ec);
    EXPECT_FALSE(ec);
}

TEST(ShaderGraphLayoutTools, AlignsTopLeftAndDistributesSelectedNodes) {
    namespace SG = Engine::ShaderGraph;
    SG::ShaderGraph graph;
    const uint32 a = graph.AddNode(std::make_unique<SG::FloatNode>(0));
    const uint32 b = graph.AddNode(std::make_unique<SG::FloatNode>(0));
    const uint32 c = graph.AddNode(std::make_unique<SG::FloatNode>(0));
    const uint32 d = graph.AddNode(std::make_unique<SG::FloatNode>(0));
    auto* na = graph.GetNode(a);
    auto* nb = graph.GetNode(b);
    auto* nc = graph.GetNode(c);
    auto* nd = graph.GetNode(d);
    ASSERT_NE(na, nullptr);
    ASSERT_NE(nb, nullptr);
    ASSERT_NE(nc, nullptr);
    ASSERT_NE(nd, nullptr);
    na->SetPosition(0.0f, 10.0f);
    nb->SetPosition(100.0f, 50.0f);
    nc->SetPosition(300.0f, 30.0f);
    nd->SetPosition(500.0f, 0.0f);

    uint32 moved = 99;
    ASSERT_TRUE(SG::AlignShaderGraphNodesTop(graph, {a, b, c}, &moved));
    EXPECT_EQ(moved, 2u);
    EXPECT_FLOAT_EQ(na->GetPosY(), 10.0f);
    EXPECT_FLOAT_EQ(nb->GetPosY(), 10.0f);
    EXPECT_FLOAT_EQ(nc->GetPosY(), 10.0f);
    EXPECT_FLOAT_EQ(nd->GetPosY(), 0.0f);
    EXPECT_FLOAT_EQ(na->GetPosX(), 0.0f);
    EXPECT_TRUE(graph.IsDirty());
    graph.MarkDirty(false);
    EXPECT_FALSE(SG::AlignShaderGraphNodesTop(graph, {a, b, c}, &moved));
    EXPECT_EQ(moved, 0u);
    EXPECT_FALSE(graph.IsDirty());

    na->SetPosition(10.0f, 0.0f);
    nb->SetPosition(40.0f, 20.0f);
    nc->SetPosition(25.0f, 60.0f);
    ASSERT_TRUE(SG::AlignShaderGraphNodesLeft(graph, {a, b, c}, &moved));
    EXPECT_EQ(moved, 2u);
    EXPECT_FLOAT_EQ(na->GetPosX(), 10.0f);
    EXPECT_FLOAT_EQ(nb->GetPosX(), 10.0f);
    EXPECT_FLOAT_EQ(nc->GetPosX(), 10.0f);
    EXPECT_FLOAT_EQ(nb->GetPosY(), 20.0f);
    EXPECT_FLOAT_EQ(nc->GetPosY(), 60.0f);

    // Invalid/stale ids and insufficient selections fail closed.
    na->SetPosition(1.0f, 2.0f);
    nb->SetPosition(3.0f, 4.0f);
    EXPECT_FALSE(SG::AlignShaderGraphNodesTop(graph, {a, 9999u}, &moved));
    EXPECT_FLOAT_EQ(na->GetPosY(), 2.0f);
    EXPECT_FLOAT_EQ(nb->GetPosY(), 4.0f);
    EXPECT_FALSE(SG::AlignShaderGraphNodesLeft(graph, {a}, &moved));

    // Horizontal distribution keeps endpoint centers fixed and spaces the
    // intermediate centers evenly; already-even input fails closed.
    na->SetSize(100.0f, 40.0f);
    nb->SetSize(60.0f, 40.0f);
    nc->SetSize(100.0f, 40.0f);
    nd->SetSize(100.0f, 40.0f);
    na->SetPosition(0.0f, 0.0f);
    nb->SetPosition(20.0f, 10.0f);
    nc->SetPosition(200.0f, 20.0f);
    nd->SetPosition(400.0f, 30.0f);
    ASSERT_TRUE(SG::DistributeShaderGraphNodesHorizontally(
        graph, {a, b, c, d}, &moved));
    EXPECT_EQ(moved, 2u);
    EXPECT_NEAR(na->GetPosX() + na->GetSizeX() * 0.5f, 50.0f, 1e-3f);
    EXPECT_NEAR(nb->GetPosX() + nb->GetSizeX() * 0.5f, 50.0f + 400.0f / 3.0f,
                1e-3f);
    EXPECT_NEAR(nc->GetPosX() + nc->GetSizeX() * 0.5f, 50.0f + 800.0f / 3.0f,
                1e-3f);
    EXPECT_NEAR(nd->GetPosX() + nd->GetSizeX() * 0.5f, 450.0f, 1e-3f);
    EXPECT_FLOAT_EQ(nb->GetPosY(), 10.0f);
    graph.MarkDirty(false);
    EXPECT_FALSE(SG::DistributeShaderGraphNodesHorizontally(
        graph, {a, b, c, d}, &moved));
    EXPECT_EQ(moved, 0u);
    EXPECT_FALSE(graph.IsDirty());
    EXPECT_FALSE(SG::DistributeShaderGraphNodesHorizontally(
        graph, {a, b}, &moved));

    SG::ShaderGraph vertical;
    const uint32 va = vertical.AddNode(std::make_unique<SG::FloatNode>(0));
    const uint32 vb = vertical.AddNode(std::make_unique<SG::FloatNode>(0));
    const uint32 vc = vertical.AddNode(std::make_unique<SG::FloatNode>(0));
    const uint32 vd = vertical.AddNode(std::make_unique<SG::FloatNode>(0));
    vertical.GetNode(va)->SetSize(100.0f, 40.0f);
    vertical.GetNode(vb)->SetSize(100.0f, 100.0f);
    vertical.GetNode(vc)->SetSize(100.0f, 40.0f);
    vertical.GetNode(vd)->SetSize(100.0f, 40.0f);
    vertical.GetNode(va)->SetPosition(0.0f, 0.0f);
    vertical.GetNode(vb)->SetPosition(10.0f, 20.0f);
    vertical.GetNode(vc)->SetPosition(20.0f, 200.0f);
    vertical.GetNode(vd)->SetPosition(30.0f, 400.0f);
    ASSERT_TRUE(SG::DistributeShaderGraphNodesVertically(
        vertical, {va, vb, vc, vd}, &moved));
    EXPECT_EQ(moved, 2u);
    EXPECT_NEAR(vertical.GetNode(va)->GetPosY() + 20.0f, 20.0f, 1e-3f);
    EXPECT_NEAR(vertical.GetNode(vb)->GetPosY() + 50.0f,
                20.0f + 400.0f / 3.0f, 1e-3f);
    EXPECT_NEAR(vertical.GetNode(vc)->GetPosY() + 20.0f,
                20.0f + 800.0f / 3.0f, 1e-3f);
    EXPECT_NEAR(vertical.GetNode(vd)->GetPosY() + 20.0f, 420.0f, 1e-3f);
    EXPECT_FLOAT_EQ(vertical.GetNode(vb)->GetPosX(), 10.0f);
}

TEST(ShaderGraphLayoutTools, FiltersCatalogWithFuzzyAndAliasSearch) {
    namespace SG = Engine::ShaderGraph;
    const auto catalog = SG::GetNodeFactoryList();
    const auto all = SG::FilterShaderGraphNodeCatalog(catalog, "   ");
    EXPECT_EQ(all.size(), catalog.size());

    const auto byName = [&](const std::string& query,
                            const std::string& expectedName) {
        const auto matches = SG::FilterShaderGraphNodeCatalog(catalog, query);
        if (matches.empty()) return false;
        return expectedName == catalog[matches.front()].name;
    };
    EXPECT_TRUE(byName("add", "Add"));
    EXPECT_TRUE(byName("ADD", "Add"));
    EXPECT_TRUE(byName("mul", "Multiply"));
    EXPECT_TRUE(byName("vec3", "Vector 3"));
    EXPECT_TRUE(byName("vec4", "Vector 4"));
    EXPECT_TRUE(byName("pbr", "PBR Master"));
    EXPECT_TRUE(byName("reroute", "Reroute"));
    EXPECT_TRUE(byName("norm", "Normalize"));
    EXPECT_TRUE(byName("tex", "Texel Size"));
    const auto textureMatches =
        SG::FilterShaderGraphNodeCatalog(catalog, "tex");
    bool hasSampleTexture = false;
    for (size_t index : textureMatches) {
        if (std::string(catalog[index].name) == "Sample Texture2D")
            hasSampleTexture = true;
    }
    EXPECT_TRUE(hasSampleTexture);
    EXPECT_TRUE(SG::FilterShaderGraphNodeCatalog(catalog, "zzzz").empty());
    EXPECT_GT(SG::ScoreShaderNodeSearch(catalog[0], "pbr"), 0);
    EXPECT_LT(SG::ScoreShaderNodeSearch(catalog[0], "nothing"), 0);
}

TEST(VFXGraphTools, FiltersCatalogAndAssignsBlocksToContexts) {
    namespace VFX = Engine::VFX;
    VFX::RegisterAllVFXBlocks();
    const auto& catalog = VFX::GetVFXBlockFactoryList();
    EXPECT_EQ(VFX::FilterVFXBlockCatalog(catalog, "   ").size(),
              catalog.size());
    const auto topName = [&](const std::string& query) {
        const auto matches = VFX::FilterVFXBlockCatalog(catalog, query);
        if (matches.empty()) return std::string();
        return std::string(catalog[matches.front()].name);
    };
    EXPECT_EQ(topName("gravity"), "Gravity");
    EXPECT_EQ(topName("gravi"), "Gravity");
    EXPECT_EQ(topName("spawn rate"), "Spawn Rate");
    EXPECT_EQ(topName("texture"), "Sample Texture");
    EXPECT_EQ(topName("init"), "Init Life");
    EXPECT_TRUE(VFX::FilterVFXBlockCatalog(catalog, "zzzz").empty());
    bool texAliasHasTexture = false;
    for (int index : VFX::FilterVFXBlockCatalog(catalog, "tex")) {
        if (std::string(catalog[index].name) == "Sample Texture")
            texAliasHasTexture = true;
    }
    EXPECT_TRUE(texAliasHasTexture);
    const auto spawnMatches = VFX::FilterVFXBlockCatalog(catalog, "spawn");
    bool hasSpawnBurst = false;
    bool hasSpawnDistance = false;
    for (int index : spawnMatches) {
        const std::string name = catalog[index].name;
        if (name == "Spawn Burst") hasSpawnBurst = true;
        if (name == "Spawn Distance") hasSpawnDistance = true;
    }
    EXPECT_TRUE(hasSpawnBurst);
    EXPECT_TRUE(hasSpawnDistance);
    EXPECT_GT(VFX::ScoreVFXBlockSearch(catalog[0], "spawn"), 0);
    EXPECT_LT(VFX::ScoreVFXBlockSearch(catalog[0], "zzzz"), 0);

    VFX::VFXGraph graph;
    graph.GetOrCreateContext(VFX::ContextType::Spawn);
    graph.GetOrCreateContext(VFX::ContextType::Update);
    VFX::ContextType found = VFX::ContextType::System;
    ASSERT_TRUE(VFX::FindVFXContextAtPoint(graph, 60.0f, 60.0f, found));
    EXPECT_EQ(found, VFX::ContextType::Spawn);
    ASSERT_TRUE(VFX::FindVFXContextAtPoint(graph, 60.0f, 410.0f, found));
    EXPECT_EQ(found, VFX::ContextType::Update);
    EXPECT_FALSE(VFX::FindVFXContextAtPoint(graph, 1000.0f, 1000.0f, found));
    EXPECT_FALSE(VFX::FindVFXContextAtPoint(
        graph, std::numeric_limits<float>::quiet_NaN(), 0.0f, found));

    const uint32 gravityId =
        graph.AddBlock(std::make_unique<VFX::GravityBlock>(0));
    VFX::ContextType assigned = VFX::ContextType::System;
    ASSERT_TRUE(VFX::AssignVFXBlockToContext(
        graph, gravityId,
        VFX::BlockCategoryToContext(VFX::BlockCategory::Update_Gravity),
        false, 0.0f, 0.0f, &assigned));
    EXPECT_EQ(assigned, VFX::ContextType::Update);
    const auto contains = [&](VFX::ContextType type, uint32 id) {
        const auto* ctx = graph.GetContext(type);
        return ctx && std::find(ctx->blockIds.begin(), ctx->blockIds.end(),
                                id) != ctx->blockIds.end();
    };
    EXPECT_TRUE(contains(VFX::ContextType::Update, gravityId));
    EXPECT_FALSE(contains(VFX::ContextType::Spawn, gravityId));

    // Dropping inside a visible context overrides the category fallback and
    // removes the block from its previous context.
    const uint32 burstId =
        graph.AddBlock(std::make_unique<VFX::SpawnBurstBlock>(0));
    ASSERT_TRUE(VFX::AssignVFXBlockToContext(
        graph, burstId,
        VFX::BlockCategoryToContext(VFX::BlockCategory::Spawn_Burst), true,
        60.0f, 410.0f, &assigned));
    EXPECT_EQ(assigned, VFX::ContextType::Update);
    EXPECT_TRUE(contains(VFX::ContextType::Update, burstId));
    EXPECT_FALSE(contains(VFX::ContextType::Spawn, burstId));
    ASSERT_TRUE(VFX::AssignVFXBlockToContext(
        graph, gravityId, VFX::ContextType::Update, true, 60.0f, 60.0f,
        &assigned));
    EXPECT_EQ(assigned, VFX::ContextType::Spawn);
    EXPECT_TRUE(contains(VFX::ContextType::Spawn, gravityId));
    EXPECT_FALSE(contains(VFX::ContextType::Update, gravityId));

    // Hidden contexts are ignored and fall back to the category context.
    graph.GetContext(VFX::ContextType::Update)->visible = false;
    const uint32 rateId =
        graph.AddBlock(std::make_unique<VFX::SpawnRateBlock>(0));
    ASSERT_TRUE(VFX::AssignVFXBlockToContext(
        graph, rateId,
        VFX::BlockCategoryToContext(VFX::BlockCategory::Spawn_Rate), true,
        60.0f, 410.0f, &assigned));
    EXPECT_EQ(assigned, VFX::ContextType::Spawn);
    EXPECT_TRUE(contains(VFX::ContextType::Spawn, rateId));

    // Unknown blocks and non-finite points fail closed.
    const size_t spawnCount = graph.GetContext(VFX::ContextType::Spawn)->blockIds.size();
    EXPECT_FALSE(VFX::AssignVFXBlockToContext(
        graph, 99999u, VFX::ContextType::Spawn, false, 0.0f, 0.0f, &assigned));
    EXPECT_EQ(graph.GetContext(VFX::ContextType::Spawn)->blockIds.size(),
              spawnCount);
    EXPECT_FALSE(VFX::AssignVFXBlockToContext(
        graph, gravityId, VFX::ContextType::Update, true,
        std::numeric_limits<float>::infinity(), 0.0f, &assigned));
    EXPECT_TRUE(contains(VFX::ContextType::Spawn, gravityId));
}

TEST(VFXGraphPanel, GeneratesCodeRunsPreviewAndResetsOnGraphChange) {
    namespace VFX = Engine::VFX;
    VFX::VFXGraphPanel panel;
    std::string code;
    EXPECT_FALSE(panel.GenerateVFXCode(code));
    EXPECT_TRUE(code.empty());
    ASSERT_FALSE(panel.GetEditorState().compileErrors.empty());

    VFX::VFXGraph graph;
    graph.CreateDefaultTemplate();
    const uint32 gravityId =
        graph.AddBlock(std::make_unique<VFX::GravityBlock>(0));
    graph.GetOrCreateContext(VFX::ContextType::Update).blockIds.push_back(
        gravityId);
    panel.SetGraph(&graph);
    EXPECT_EQ(panel.GetGraph(), &graph);
    ASSERT_TRUE(panel.GenerateVFXCode(code));
    EXPECT_NE(code.find("VFXMainCS"), std::string::npos);
    EXPECT_EQ(panel.GetEditorState().generatedCode, code);
    EXPECT_TRUE(panel.GetEditorState().showCodePreview);
    EXPECT_TRUE(panel.GetEditorState().compileErrors.empty());
    EXPECT_EQ(panel.GetEditorState().instructionCount, 1u);

    panel.PlayPreview();
    EXPECT_TRUE(panel.GetEditorState().previewPlaying);
    EXPECT_FALSE(panel.GetEditorState().previewPaused);
    panel.UpdatePreview(0.1f);
    const uint32 alive = panel.GetEditorState().previewParticleCount;
    EXPECT_GT(alive, 0u);
    panel.PausePreview();
    EXPECT_TRUE(panel.GetEditorState().previewPaused);
    panel.UpdatePreview(0.1f);
    EXPECT_EQ(panel.GetEditorState().previewParticleCount, alive);
    panel.PausePreview();
    EXPECT_FALSE(panel.GetEditorState().previewPaused);
    panel.UpdatePreview(0.1f);
    EXPECT_TRUE(panel.GetEditorState().previewPlaying);
    panel.StopPreview();
    EXPECT_FALSE(panel.GetEditorState().previewPlaying);
    EXPECT_EQ(panel.GetEditorState().previewParticleCount, 0u);

    panel.PlayPreview();
    panel.UpdatePreview(0.1f);
    panel.SetGraph(nullptr);
    EXPECT_EQ(panel.GetGraph(), nullptr);
    EXPECT_FALSE(panel.GetEditorState().previewPlaying);
    EXPECT_FALSE(panel.GetEditorState().showCodePreview);
    EXPECT_TRUE(panel.GetEditorState().generatedCode.empty());
}

TEST(EditorAssetDatabase, PersistsAllImportSettingsAndSaveAllMetaFiles) {
    using namespace Engine;
    auto& db = EditorAssetDatabase::Get();
    std::error_code ec;
    const std::filesystem::path root =
        std::filesystem::temp_directory_path(ec) /
        ("asset_db_settings_" + GUID::Generate().ToString());
    ASSERT_FALSE(ec);
    const std::filesystem::path assets = root / "Assets";
    const std::filesystem::path library = root / "Library";
    std::filesystem::create_directories(assets, ec);
    ASSERT_FALSE(ec);
    const std::filesystem::path sourcePath = assets / "hero.png";
    {
        std::ofstream out(sourcePath, std::ios::binary);
        out << "PNGDATA";
    }
    db.Initialize(assets.string(), library.string());
    db.ScanSync();
    const GUID guid = db.GetGUID(sourcePath.string());
    ASSERT_TRUE(guid.IsValid());
    AssetMeta* meta = db.GetMetaMutable(guid);
    ASSERT_NE(meta, nullptr);
    meta->md5Hash = "abc123";
    meta->importError = true;
    meta->errorMessage = "warning";
    meta->textureSettings.format = TextureImportSettings::Format::BC5;
    meta->textureSettings.wrapU = TextureImportSettings::WrapMode::Mirror;
    meta->textureSettings.wrapV =
        TextureImportSettings::WrapMode::MirrorOnce;
    meta->textureSettings.filter = TextureImportSettings::FilterMode::Trilinear;
    meta->textureSettings.mipGen = TextureImportSettings::MipGen::Lanczos;
    meta->textureSettings.maxResolution = 1024;
    meta->textureSettings.compressionQuality = 0.55f;
    meta->textureSettings.sRGB = false;
    meta->textureSettings.generateMipMaps = false;
    meta->textureSettings.isNormalMap = true;
    meta->textureSettings.isSprite = true;
    meta->textureSettings.spritePixelsPerUnit = 32.0f;
    meta->modelSettings.scaleFactor = 2.5f;
    meta->modelSettings.importMaterials = false;
    meta->modelSettings.importAnimations = false;
    meta->modelSettings.optimizeMeshes = false;
    meta->modelSettings.generateColliders = true;
    meta->modelSettings.meshCompression = 0.4f;
    meta->modelSettings.maxBonesPerVertex = 8;
    meta->audioSettings.compression =
        AudioImportSettings::Compression::ADPCM;
    meta->audioSettings.quality = 0.3f;
    meta->audioSettings.streamFromDisk = true;
    meta->audioSettings.normalize = false;
    meta->audioSettings.loopable = true;

    ASSERT_TRUE(db.SaveAllMetaFiles());
    AssetMeta loaded;
    ASSERT_TRUE(db.ReadMetaFile(sourcePath.string() + ".meta", loaded));
    EXPECT_EQ(loaded.guid, guid);
    EXPECT_EQ(loaded.md5Hash, "abc123");
    EXPECT_TRUE(loaded.importError);
    EXPECT_EQ(loaded.errorMessage, "warning");
    EXPECT_EQ(loaded.textureSettings.format,
              TextureImportSettings::Format::BC5);
    EXPECT_EQ(loaded.textureSettings.wrapU,
              TextureImportSettings::WrapMode::Mirror);
    EXPECT_EQ(loaded.textureSettings.wrapV,
              TextureImportSettings::WrapMode::MirrorOnce);
    EXPECT_EQ(loaded.textureSettings.filter,
              TextureImportSettings::FilterMode::Trilinear);
    EXPECT_EQ(loaded.textureSettings.mipGen,
              TextureImportSettings::MipGen::Lanczos);
    EXPECT_EQ(loaded.textureSettings.maxResolution, 1024);
    EXPECT_FLOAT_EQ(loaded.textureSettings.compressionQuality, 0.55f);
    EXPECT_FALSE(loaded.textureSettings.sRGB);
    EXPECT_FALSE(loaded.textureSettings.generateMipMaps);
    EXPECT_TRUE(loaded.textureSettings.isNormalMap);
    EXPECT_TRUE(loaded.textureSettings.isSprite);
    EXPECT_FLOAT_EQ(loaded.textureSettings.spritePixelsPerUnit, 32.0f);
    EXPECT_FLOAT_EQ(loaded.modelSettings.scaleFactor, 2.5f);
    EXPECT_FALSE(loaded.modelSettings.importMaterials);
    EXPECT_FALSE(loaded.modelSettings.importAnimations);
    EXPECT_FALSE(loaded.modelSettings.optimizeMeshes);
    EXPECT_TRUE(loaded.modelSettings.generateColliders);
    EXPECT_FLOAT_EQ(loaded.modelSettings.meshCompression, 0.4f);
    EXPECT_EQ(loaded.modelSettings.maxBonesPerVertex, 8);
    EXPECT_EQ(loaded.audioSettings.compression,
              AudioImportSettings::Compression::ADPCM);
    EXPECT_FLOAT_EQ(loaded.audioSettings.quality, 0.3f);
    EXPECT_TRUE(loaded.audioSettings.streamFromDisk);
    EXPECT_FALSE(loaded.audioSettings.normalize);
    EXPECT_TRUE(loaded.audioSettings.loopable);

    db.SetCallbacks({});
    std::filesystem::remove_all(root, ec);
    EXPECT_FALSE(ec);
}

TEST(EditorAssetDatabase, FileWatchingUpdateHandlesModifyNewMoveDelete) {
    using namespace Engine;
    auto& db = EditorAssetDatabase::Get();
    std::error_code ec;
    const std::filesystem::path root =
        std::filesystem::temp_directory_path(ec) /
        ("asset_db_watch_" + GUID::Generate().ToString());
    ASSERT_FALSE(ec);
    const std::filesystem::path assets = root / "Assets";
    const std::filesystem::path library = root / "Library";
    std::filesystem::create_directories(assets, ec);
    ASSERT_FALSE(ec);
    const std::filesystem::path heroPath = assets / "hero.mat";
    {
        std::ofstream out(heroPath, std::ios::binary);
        out << "one";
    }
    db.Initialize(assets.string(), library.string());
    db.ScanSync();
    const GUID heroGuid = db.GetGUID(heroPath.string());
    ASSERT_TRUE(heroGuid.IsValid());
    db.EnableFileWatching(true);
    EXPECT_TRUE(db.IsFileWatchingEnabled());

    struct Recorded {
        std::vector<std::pair<GUID, std::string>> imported;
        std::vector<std::pair<GUID, std::string>> deleted;
        std::vector<std::tuple<GUID, std::string, std::string>> moved;
    } events;
    AssetDatabaseCallbacks callbacks;
    callbacks.onAssetImported = [&](const GUID& guid, const std::string& path) {
        events.imported.emplace_back(guid, path);
    };
    callbacks.onAssetDeleted = [&](const GUID& guid, const std::string& path) {
        events.deleted.emplace_back(guid, path);
    };
    callbacks.onAssetMoved = [&](const GUID& guid, const std::string& oldPath,
                                 const std::string& newPath) {
        events.moved.emplace_back(guid, oldPath, newPath);
    };
    db.SetCallbacks(callbacks);

    // Modified content (size changed) triggers reimport and persists size.
    {
        std::ofstream out(heroPath, std::ios::binary | std::ios::trunc);
        out << "one-two-three";
    }
    db.Update();
    ASSERT_EQ(events.imported.size(), 1u);
    EXPECT_EQ(events.imported[0].first, heroGuid);
    EXPECT_EQ(events.imported[0].second, heroPath.string());
    EXPECT_EQ(db.GetMeta(heroGuid)->fileSize, 13);
    AssetMeta modifiedMeta;
    ASSERT_TRUE(db.ReadMetaFile(heroPath.string() + ".meta", modifiedMeta));
    EXPECT_EQ(modifiedMeta.fileSize, 13);
    events = {};

    // New file creates a fresh guid and .meta.
    const std::filesystem::path newPath = assets / "fresh.mat";
    {
        std::ofstream out(newPath, std::ios::binary);
        out << "new";
    }
    db.Update();
    ASSERT_EQ(events.imported.size(), 1u);
    const GUID freshGuid = db.GetGUID(newPath.string());
    ASSERT_TRUE(freshGuid.IsValid());
    EXPECT_NE(freshGuid, heroGuid);
    EXPECT_EQ(events.imported[0].first, freshGuid);
    EXPECT_TRUE(std::filesystem::exists(newPath.string() + ".meta"));
    events = {};

    // Moving file + .meta keeps the GUID and updates path/meta mappings.
    const std::filesystem::path movedPath = assets / "moved.mat";
    std::filesystem::rename(heroPath, movedPath, ec);
    ASSERT_FALSE(ec);
    std::filesystem::rename(heroPath.string() + ".meta",
                            movedPath.string() + ".meta", ec);
    ASSERT_FALSE(ec);
    db.Update();
    ASSERT_EQ(events.moved.size(), 1u);
    EXPECT_EQ(std::get<0>(events.moved[0]), heroGuid);
    EXPECT_EQ(std::get<1>(events.moved[0]), heroPath.string());
    EXPECT_EQ(std::get<2>(events.moved[0]), movedPath.string());
    EXPECT_TRUE(events.imported.empty());
    EXPECT_EQ(db.GetGUID(movedPath.string()), heroGuid);
    EXPECT_FALSE(db.GetGUID(heroPath.string()).IsValid());
    EXPECT_EQ(db.GetMeta(heroGuid)->originalPath, movedPath.string());
    AssetMeta movedMeta;
    ASSERT_TRUE(db.ReadMetaFile(movedPath.string() + ".meta", movedMeta));
    EXPECT_EQ(movedMeta.originalPath, movedPath.string());
    events = {};

    // Deleting file + .meta removes the asset and fires onAssetDeleted.
    std::filesystem::remove(movedPath, ec);
    ASSERT_FALSE(ec);
    std::filesystem::remove(movedPath.string() + ".meta", ec);
    ASSERT_FALSE(ec);
    db.Update();
    ASSERT_EQ(events.deleted.size(), 1u);
    EXPECT_EQ(events.deleted[0].first, heroGuid);
    EXPECT_EQ(events.deleted[0].second, movedPath.string());
    EXPECT_FALSE(db.GetGUID(movedPath.string()).IsValid());
    EXPECT_FALSE(db.HasGUID(heroGuid));
    events = {};

    // Disabled watching ignores modifications without touching metadata.
    db.EnableFileWatching(false);
    const int64_t sizeBefore = db.GetMeta(freshGuid)->fileSize;
    {
        std::ofstream out(newPath, std::ios::binary | std::ios::trunc);
        out << "modified-while-disabled";
    }
    db.Update();
    EXPECT_TRUE(events.imported.empty());
    EXPECT_EQ(db.GetMeta(freshGuid)->fileSize, sizeBefore);

    db.SetCallbacks({});
    db.EnableFileWatching(false);
    std::filesystem::remove_all(root, ec);
    EXPECT_FALSE(ec);
}

TEST(SceneViewerTools, ClassifiesScenesMatchesSearchAndProjectsPoints) {
    using namespace Engine;
    EXPECT_EQ(MapLevelCategoryToViewerGroup(LevelCategory::Persistent),
              SceneCategoryGroup::Persistent);
    EXPECT_EQ(MapLevelCategoryToViewerGroup(LevelCategory::Main),
              SceneCategoryGroup::Gameplay);
    EXPECT_EQ(MapLevelCategoryToViewerGroup(LevelCategory::SubLevel),
              SceneCategoryGroup::Environment);
    EXPECT_EQ(MapLevelCategoryToViewerGroup(LevelCategory::Streaming),
              SceneCategoryGroup::Environment);
    EXPECT_EQ(MapLevelCategoryToViewerGroup(LevelCategory::Cinematic),
              SceneCategoryGroup::Cinematic);
    EXPECT_EQ(MapLevelCategoryToViewerGroup(LevelCategory::Debug),
              SceneCategoryGroup::Debug);

    EXPECT_EQ(GuessSceneCategoryFromName("MenuUI"), SceneCategoryGroup::UI);
    EXPECT_EQ(GuessSceneCategoryFromName("Cutscene_Intro"),
              SceneCategoryGroup::Cinematic);
    EXPECT_EQ(GuessSceneCategoryFromName("Debug_Arena"),
              SceneCategoryGroup::Debug);
    EXPECT_EQ(GuessSceneCategoryFromName("Persistent_Core"),
              SceneCategoryGroup::Persistent);
    EXPECT_EQ(GuessSceneCategoryFromName("Forest_Streaming"),
              SceneCategoryGroup::Environment);
    EXPECT_EQ(GuessSceneCategoryFromName("Level1_Main"),
              SceneCategoryGroup::Gameplay);
    EXPECT_EQ(GuessSceneCategoryFromName(""), SceneCategoryGroup::Gameplay);

    EXPECT_TRUE(SceneViewerNameMatchesSearch("Level1_Main", ""));
    EXPECT_TRUE(SceneViewerNameMatchesSearch("Level1_Main", "  level1 "));
    EXPECT_TRUE(SceneViewerNameMatchesSearch("MenuUI", "menu"));
    EXPECT_FALSE(SceneViewerNameMatchesSearch("Level1_Main", "npc"));

    const Mat4 identity;
    float x = 0.0f, y = 0.0f, w = 0.0f;
    ASSERT_TRUE(ProjectSceneViewerPoint(identity, Vec3(0.0f, 0.0f, 0.0f),
                                        800.0f, 600.0f, x, y, w));
    EXPECT_NEAR(x, 400.0f, 1e-3f);
    EXPECT_NEAR(y, 300.0f, 1e-3f);
    EXPECT_NEAR(w, 1.0f, 1e-4f);
    ASSERT_TRUE(ProjectSceneViewerPoint(identity, Vec3(1.0f, 1.0f, -2.0f),
                                        800.0f, 600.0f, x, y, w));
    EXPECT_NEAR(x, 800.0f, 1e-3f);
    EXPECT_NEAR(y, 0.0f, 1e-3f);
    Mat4 behind;
    behind.data[15] = -1.0f;
    EXPECT_FALSE(ProjectSceneViewerPoint(behind, Vec3(0.0f, 0.0f, 0.0f),
                                         800.0f, 600.0f, x, y, w));
    EXPECT_FALSE(ProjectSceneViewerPoint(
        identity, Vec3(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f),
        800.0f, 600.0f, x, y, w));
    EXPECT_FALSE(ProjectSceneViewerPoint(identity, Vec3(0.0f, 0.0f, 0.0f),
                                         0.0f, 600.0f, x, y, w));
}

TEST(SceneViewerPanel, CategorizesLevelsAndHighlightsGroups) {
    using namespace Engine;
    SceneManagerTestGuard guard;
    LevelInfo persistentInfo;
    persistentInfo.name = "Persistent_World";
    persistentInfo.category = LevelCategory::Persistent;
    SceneManager::RegisterLevel(persistentInfo);
    LevelInfo streamingInfo;
    streamingInfo.name = "Streaming_Forest";
    streamingInfo.category = LevelCategory::Streaming;
    SceneManager::RegisterLevel(streamingInfo);
    SceneViewerPanel panel;
    EXPECT_EQ(panel.CategorizeScene("Persistent_World"),
              SceneCategoryGroup::Persistent);
    EXPECT_EQ(panel.CategorizeScene("Streaming_Forest"),
              SceneCategoryGroup::Environment);
    EXPECT_EQ(panel.CategorizeScene("MenuUI"), SceneCategoryGroup::UI);
    EXPECT_EQ(panel.CategorizeScene("Cutscene_01"),
              SceneCategoryGroup::Cinematic);
    EXPECT_EQ(panel.CategorizeScene("Debug_Room"),
              SceneCategoryGroup::Debug);
    EXPECT_EQ(panel.CategorizeScene("Level1_Main"),
              SceneCategoryGroup::Gameplay);

    const std::string groupsJson = R"({
        "groups": [
            {
                "groupName": "Alpha",
                "masterScene": "Alpha_Main",
                "subScenes": [
                    {"sceneName": "Alpha_Sub", "loadPriority": 10}
                ]
            }
        ]
    })";
    ASSERT_TRUE(SceneManager::LoadGroupConfigFromString(groupsJson));
    panel.HighlightGroup("Alpha");
    EXPECT_TRUE(panel.IsSceneHighlighted("Alpha_Main"));
    EXPECT_TRUE(panel.IsSceneHighlighted("Alpha_Sub"));
    EXPECT_FALSE(panel.IsSceneHighlighted("Beta_Main"));
    panel.HighlightGroup("Missing");
    EXPECT_FALSE(panel.IsSceneHighlighted("Alpha_Main"));
    panel.HighlightGroup("Alpha");
    panel.ClearHighlights();
    EXPECT_FALSE(panel.IsSceneHighlighted("Alpha_Main"));
}

TEST(EditorCamera, SnapsGridAngleAndRespectsRotationLock) {
    using namespace Engine;
    EditorCamera camera;
    camera.SetGridSnapSize(0.25f);
    EXPECT_FLOAT_EQ(camera.GetGridSnapSize(), 0.25f);
    const Vec3 snapped =
        camera.SnapToGrid(Vec3(0.31f, -0.63f, 1.13f));
    EXPECT_NEAR(snapped.x, 0.25f, 1e-5f);
    EXPECT_NEAR(snapped.y, -0.75f, 1e-5f);
    EXPECT_NEAR(snapped.z, 1.25f, 1e-5f);
    const Vec3 invalid =
        camera.SnapToGrid(Vec3(std::numeric_limits<float>::quiet_NaN(),
                               1.0f, 2.0f));
    EXPECT_TRUE(std::isnan(invalid.x));
    EXPECT_FLOAT_EQ(invalid.y, 1.0f);
    camera.SetGridSnapSize(std::numeric_limits<float>::quiet_NaN());
    EXPECT_FLOAT_EQ(camera.GetGridSnapSize(), 0.25f);
    camera.SetGridSnapSize(-5.0f);
    EXPECT_FLOAT_EQ(camera.GetGridSnapSize(), 0.01f);

    EXPECT_FLOAT_EQ(camera.SnapAngle(12.4f), 12.0f);
    EXPECT_FLOAT_EQ(camera.SnapAngle(12.6f), 13.0f);
    EXPECT_FLOAT_EQ(camera.SnapAngle(-12.4f), -12.0f);
    EXPECT_TRUE(std::isnan(camera.SnapAngle(
        std::numeric_limits<float>::quiet_NaN())));

    camera.SetFlySpeed(3.0f);
    camera.SetFlySpeed(std::numeric_limits<float>::quiet_NaN());
    EXPECT_FLOAT_EQ(camera.GetFlySpeed(), 3.0f);
    camera.SetFlySpeed(-1.0f);
    EXPECT_FLOAT_EQ(camera.GetFlySpeed(), 3.0f);

    camera.SetExternalInputMode(true);
    camera.SetActive(true);
    const float yaw = camera.GetYaw();
    const float pitch = camera.GetPitch();
    camera.LockRotation(true);
    EditorCameraInput input;
    input.altHeld = true;
    input.leftDown = true;
    input.mouseDeltaX = 20.0f;
    input.mouseDeltaY = 10.0f;
    camera.SetExternalInput(input);
    camera.ProcessInput(0.1f);
    EXPECT_FLOAT_EQ(camera.GetYaw(), yaw);
    EXPECT_FLOAT_EQ(camera.GetPitch(), pitch);

    input = EditorCameraInput{};
    input.rightDown = true;
    input.keyW = true;
    input.mouseDeltaX = 20.0f;
    input.mouseDeltaY = 10.0f;
    const Vec3 focusBefore = camera.GetFocusPoint();
    camera.SetExternalInput(input);
    camera.ProcessInput(0.1f);
    EXPECT_FLOAT_EQ(camera.GetYaw(), yaw);
    EXPECT_FLOAT_EQ(camera.GetPitch(), pitch);
    EXPECT_NE(camera.GetFocusPoint(), focusBefore);

    camera.LockRotation(false);
    input = EditorCameraInput{};
    input.altHeld = true;
    input.leftDown = true;
    input.mouseDeltaX = 10.0f;
    input.mouseDeltaY = 5.0f;
    camera.SetExternalInput(input);
    camera.ProcessInput(0.1f);
    EXPECT_NE(camera.GetYaw(), yaw);
    EXPECT_NE(camera.GetPitch(), pitch);
}

TEST(CurveEditor, EvaluatesModesPersistsFixturesAndRejectsMalformed) {
    using namespace Engine;
    namespace A = Engine::Animation;
    A::AnimTrack track;
    track.keyframes = {
        A::Keyframe{1.0f, 2.0f, 0.0f, 0.0f,
                    A::Keyframe::TangentMode::Linear,
                    A::Keyframe::TangentMode::Linear},
        A::Keyframe{0.0f, 0.0f, 0.0f, 0.0f,
                    A::Keyframe::TangentMode::Linear,
                    A::Keyframe::TangentMode::Linear},
        A::Keyframe{2.0f, 4.0f, 0.0f, 0.0f,
                    A::Keyframe::TangentMode::Auto,
                    A::Keyframe::TangentMode::Auto}};
    EXPECT_NEAR(track.Evaluate(0.5f), 1.0f, 1e-5f);
    EXPECT_NEAR(track.Evaluate(2.0f), 4.0f, 1e-5f);
    EXPECT_FLOAT_EQ(track.Evaluate(-1.0f), 0.0f);
    EXPECT_FLOAT_EQ(track.Evaluate(5.0f), 4.0f);
    EXPECT_FLOAT_EQ(track.Evaluate(std::numeric_limits<float>::quiet_NaN()),
                    0.0f);

    A::AnimTrack stepped;
    stepped.keyframes = {
        A::Keyframe{0.0f, 1.0f, 0.0f, 0.0f,
                    A::Keyframe::TangentMode::Stepped,
                    A::Keyframe::TangentMode::Stepped},
        A::Keyframe{1.0f, 5.0f, 0.0f, 0.0f,
                    A::Keyframe::TangentMode::Auto,
                    A::Keyframe::TangentMode::Auto}};
    EXPECT_FLOAT_EQ(stepped.Evaluate(0.99f), 1.0f);
    EXPECT_FLOAT_EQ(stepped.Evaluate(1.0f), 5.0f);

    A::AnimTrack cubic;
    cubic.keyframes = {
        A::Keyframe{0.0f, 0.0f, 0.0f, 2.0f,
                    A::Keyframe::TangentMode::Auto,
                    A::Keyframe::TangentMode::Auto},
        A::Keyframe{1.0f, 0.0f, 0.0f, 0.0f,
                    A::Keyframe::TangentMode::Auto,
                    A::Keyframe::TangentMode::Auto}};
    EXPECT_NEAR(cubic.Evaluate(0.5f), 0.25f, 1e-5f);

    A::AnimTrack duplicate;
    duplicate.keyframes = {A::Keyframe{0.0f, 1.0f}, A::Keyframe{0.0f, 3.0f},
                           A::Keyframe{1.0f, 5.0f}};
    EXPECT_TRUE(std::isfinite(duplicate.Evaluate(0.5f)));
    EXPECT_NEAR(duplicate.Evaluate(0.5f), 4.0f, 1e-5f);

    A::CurveEditor editor;
    editor.SetDuration(3.0f);
    editor.SetPlayhead(1.25f);
    auto& move = editor.AddTrack("Move");
    move.path = "Root/Player";
    move.property = "position.x";
    move.minValue = -1.0f;
    move.maxValue = 5.0f;
    move.expanded = false;
    move.color = ImColor(0.2f, 0.3f, 0.4f, 1.0f);
    A::Keyframe key;
    key.time = 0.5f;
    key.value = 2.5f;
    key.inTangent = 0.4f;
    key.outTangent = -0.8f;
    key.inMode = A::Keyframe::TangentMode::Linear;
    key.outMode = A::Keyframe::TangentMode::Stepped;
    key.selected = true;
    move.keyframes.push_back(key);
    auto& scale = editor.AddTrack("Scale");
    scale.keyframes.push_back(A::Keyframe{0.0f, 1.0f});
    editor.AddEvent("Footstep", 1.5f);
    ASSERT_NE(editor.GetEvent(0), nullptr);
    editor.GetEvent(0)->parameter = "loud";

    std::error_code ec;
    const std::filesystem::path path =
        std::filesystem::temp_directory_path(ec) /
        ("curve_editor_" + GUID::Generate().ToString() + ".json");
    ASSERT_FALSE(ec);
    ASSERT_TRUE(editor.SaveToFile(path.string()));
    A::CurveEditor loaded;
    ASSERT_TRUE(loaded.LoadFromFile(path.string()));
    EXPECT_FLOAT_EQ(loaded.GetDuration(), 3.0f);
    EXPECT_FLOAT_EQ(loaded.GetPlayhead(), 1.25f);
    ASSERT_EQ(loaded.GetTrackCount(), 2);
    A::AnimTrack* loadedMove = loaded.GetTrack(0);
    ASSERT_NE(loadedMove, nullptr);
    EXPECT_EQ(loadedMove->name, "Move");
    EXPECT_EQ(loadedMove->path, "Root/Player");
    EXPECT_EQ(loadedMove->property, "position.x");
    EXPECT_FLOAT_EQ(loadedMove->minValue, -1.0f);
    EXPECT_FLOAT_EQ(loadedMove->maxValue, 5.0f);
    EXPECT_FALSE(loadedMove->expanded);
    EXPECT_NEAR(loadedMove->color.Value.x, 0.2f, 1e-4f);
    EXPECT_NEAR(loadedMove->color.Value.y, 0.3f, 1e-4f);
    EXPECT_NEAR(loadedMove->color.Value.z, 0.4f, 1e-4f);
    ASSERT_EQ(loadedMove->keyframes.size(), 1u);
    EXPECT_FLOAT_EQ(loadedMove->keyframes[0].time, 0.5f);
    EXPECT_FLOAT_EQ(loadedMove->keyframes[0].value, 2.5f);
    EXPECT_FLOAT_EQ(loadedMove->keyframes[0].inTangent, 0.4f);
    EXPECT_FLOAT_EQ(loadedMove->keyframes[0].outTangent, -0.8f);
    EXPECT_EQ(loadedMove->keyframes[0].inMode,
              A::Keyframe::TangentMode::Linear);
    EXPECT_EQ(loadedMove->keyframes[0].outMode,
              A::Keyframe::TangentMode::Stepped);
    EXPECT_TRUE(loadedMove->keyframes[0].selected);
    ASSERT_EQ(loaded.GetEventCount(), 1);
    ASSERT_NE(loaded.GetEvent(0), nullptr);
    EXPECT_FLOAT_EQ(loaded.GetEvent(0)->time, 1.5f);
    EXPECT_EQ(loaded.GetEvent(0)->name, "Footstep");
    EXPECT_EQ(loaded.GetEvent(0)->parameter, "loud");

    const std::filesystem::path badPath =
        std::filesystem::temp_directory_path(ec) /
        ("curve_editor_bad_" + GUID::Generate().ToString() + ".json");
    ASSERT_FALSE(ec);
    {
        std::ofstream bad(badPath);
        bad << R"({"version":1,"duration":-4.0,"tracks":[]})";
    }
    EXPECT_FALSE(loaded.LoadFromFile(badPath.string()));
    EXPECT_EQ(loaded.GetTrackCount(), 2);
    EXPECT_FLOAT_EQ(loaded.GetDuration(), 3.0f);

    loadedMove->keyframes[0].value =
        std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(loaded.SaveToFile(path.string()));
    std::filesystem::remove(path, ec);
    std::filesystem::remove(badPath, ec);
    EXPECT_FALSE(ec);
}

TEST(DependencyTracker, NotifiesOutsideLockSerializesFailClosedAndCyclesSafe) {
    using namespace Engine;
    DependencyTracker tracker;
    const GUID a = GUID::Generate();
    const GUID b = GUID::Generate();
    const GUID c = GUID::Generate();
    std::vector<GUID> notifications;
    tracker.SetDependencyChangedCallback([&](const GUID& changed) {
        notifications.push_back(changed);
        (void)tracker.GetDirectDependencies(a);
        (void)tracker.GetAllUsers(c);
    });
    tracker.AddDependency(a, b);
    tracker.AddDependency(a, b);
    tracker.AddDependency(b, c);
    ASSERT_EQ(notifications.size(), 2u);
    EXPECT_EQ(notifications[0], a);
    EXPECT_EQ(notifications[1], b);
    EXPECT_TRUE(tracker.DependsOn(a, c));
    EXPECT_FALSE(tracker.DependsOn(c, a));
    EXPECT_TRUE(tracker.IsUsed(b));
    EXPECT_FALSE(tracker.IsUsed(a));
    const auto directA = tracker.GetDirectDependencies(a);
    ASSERT_EQ(directA.size(), 1u);
    EXPECT_EQ(directA[0], b);
    const auto usersC = tracker.GetAllUsers(c);
    EXPECT_EQ(usersC.size(), 2u);
    EXPECT_TRUE(std::find(usersC.begin(), usersC.end(), a) != usersC.end());
    EXPECT_TRUE(std::find(usersC.begin(), usersC.end(), b) != usersC.end());

    notifications.clear();
    tracker.RemoveAllDependencies(a);
    ASSERT_EQ(notifications.size(), 1u);
    EXPECT_EQ(notifications[0], a);
    EXPECT_TRUE(tracker.GetDirectDependencies(a).empty());
    EXPECT_FALSE(tracker.IsUsed(b));
    EXPECT_TRUE(tracker.IsUsed(c));

    DependencyTracker cyclic;
    cyclic.AddDependency(a, b);
    cyclic.AddDependency(b, c);
    cyclic.AddDependency(c, a);
    const auto cyclicDeps = cyclic.GetAllDependencies(a);
    EXPECT_TRUE(std::find(cyclicDeps.begin(), cyclicDeps.end(), b) !=
                cyclicDeps.end());
    EXPECT_TRUE(std::find(cyclicDeps.begin(), cyclicDeps.end(), c) !=
                cyclicDeps.end());

    DependencyTracker source;
    source.AddDependency(a, b);
    source.AddDependency(a, c);
    source.AddDependency(b, c);
    const std::string serialized = source.SerializeToJson();
    EXPECT_EQ(serialized, source.SerializeToJson());
    DependencyTracker loaded;
    int loadedCallbacks = 0;
    loaded.SetDependencyChangedCallback([&](const GUID&) {
        ++loadedCallbacks;
        (void)loaded.GetDirectDependencies(a);
        (void)loaded.GetAllUsers(c);
    });
    ASSERT_TRUE(loaded.DeserializeFromJson(serialized));
    EXPECT_EQ(loadedCallbacks, 2);
    EXPECT_EQ(loaded.GetDirectDependencies(a).size(), 2u);
    EXPECT_TRUE(loaded.DependsOn(a, c));
    EXPECT_EQ(loaded.GetAllUsers(c).size(), 2u);

    const std::string beforeMalformed = loaded.SerializeToJson();
    EXPECT_FALSE(loaded.DeserializeFromJson("not json"));
    EXPECT_FALSE(loaded.DeserializeFromJson("[]"));
    EXPECT_FALSE(loaded.DeserializeFromJson(R"({"not-a-guid": []})"));
    EXPECT_FALSE(loaded.DeserializeFromJson(
        R"({"00000000-0000-0000-0000-000000000000": []})"));
    EXPECT_FALSE(loaded.DeserializeFromJson(
        R"({"00000000-0000-0000-0000-000000000001": "x"})"));
    EXPECT_FALSE(loaded.DeserializeFromJson(
        R"({"00000000-0000-0000-0000-000000000001": ["bad"]})"));
    EXPECT_EQ(loaded.SerializeToJson(), beforeMalformed);
    EXPECT_TRUE(loaded.DeserializeFromJson("{}"));
    EXPECT_TRUE(loaded.GetDirectDependencies(a).empty());

    DependencyTracker deletion;
    deletion.AddDependency(a, b);
    EXPECT_FALSE(deletion.CheckBeforeDelete(b).canDelete);
    EXPECT_FALSE(deletion.CheckBeforeDelete(b).blockingAssets.empty());
    EXPECT_TRUE(deletion.CheckBeforeDelete(a).canDelete);

    DependencyTracker edge;
    const GUID zero{};
    edge.AddDependency(a, a);
    edge.AddDependency(zero, b);
    edge.AddDependency(a, zero);
    EXPECT_TRUE(edge.GetDirectDependencies(a).empty());
    EXPECT_FALSE(edge.IsUsed(a));
}

class TestIntUndoCommand : public Engine::UndoCommand {
public:
    TestIntUndoCommand(int* target, int before, int after, const char* desc,
                       std::vector<uint64> ids)
        : m_Target(target), m_Before(before), m_After(after), m_Desc(desc),
          m_Ids(std::move(ids)) {}

    const char* GetDescription() const override { return m_Desc.c_str(); }
    void Execute() override { *m_Target = m_After; }
    void Undo() override { *m_Target = m_Before; }
    std::vector<uint64> GetAffectedObjectIDs() const override { return m_Ids; }

private:
    int* m_Target;
    int m_Before;
    int m_After;
    std::string m_Desc;
    std::vector<uint64> m_Ids;
};

TEST(UndoStack, GroupClosesIntoCompoundUndoRedoAndAffectedIds) {
    using namespace Engine;
    int value = 0;
    UndoStack stack;
    std::vector<std::vector<uint64>> dirtyEvents;
    stack.SetDirtyCallback([&](const std::vector<uint64>& ids) {
        dirtyEvents.push_back(ids);
    });
    value = 1;
    stack.PushCommand(std::make_unique<TestIntUndoCommand>(
        &value, 0, 1, "one", std::vector<uint64>{10}));
    value = 2;
    stack.PushCommand(std::make_unique<TestIntUndoCommand>(
        &value, 1, 2, "two", std::vector<uint64>{20}));
    EXPECT_EQ(stack.GetUndoCount(), 2u);

    value = 3;
    stack.OpenGroup("Batch");
    stack.PushCommand(std::make_unique<TestIntUndoCommand>(
        &value, 2, 3, "three", std::vector<uint64>{20}));
    value = 4;
    stack.PushCommand(std::make_unique<TestIntUndoCommand>(
        &value, 3, 4, "four", std::vector<uint64>{30}));
    stack.CloseGroup();
    EXPECT_EQ(stack.GetUndoCount(), 3u);
    EXPECT_EQ(stack.GetUndoDescription(), "Batch");
    ASSERT_FALSE(dirtyEvents.empty());
    EXPECT_EQ(dirtyEvents.back(), (std::vector<uint64>{20, 30}));
    EXPECT_TRUE(stack.Undo());
    EXPECT_EQ(value, 2);
    EXPECT_EQ(stack.GetUndoDescription(), "two");
    EXPECT_TRUE(stack.Undo());
    EXPECT_EQ(value, 1);
    EXPECT_TRUE(stack.Undo());
    EXPECT_EQ(value, 0);
    EXPECT_FALSE(stack.Undo());
    EXPECT_TRUE(stack.Redo());
    EXPECT_EQ(value, 1);
    EXPECT_TRUE(stack.Redo());
    EXPECT_EQ(value, 2);
    EXPECT_TRUE(stack.Redo());
    EXPECT_EQ(value, 4);
    EXPECT_EQ(stack.GetUndoDescription(), "Batch");

    EXPECT_TRUE(stack.Undo());
    EXPECT_EQ(value, 2);
    value = 5;
    stack.PushCommand(std::make_unique<TestIntUndoCommand>(
        &value, 2, 5, "five", std::vector<uint64>{}));
    EXPECT_EQ(stack.GetRedoCount(), 0u);
    EXPECT_EQ(stack.GetUndoCount(), 3u);

    int nestedValue = 0;
    UndoStack nested;
    nested.OpenGroup("Outer");
    nestedValue = 1;
    nested.PushCommand(std::make_unique<TestIntUndoCommand>(
        &nestedValue, 0, 1, "a", std::vector<uint64>{1}));
    nested.OpenGroup("Inner");
    nestedValue = 2;
    nested.PushCommand(std::make_unique<TestIntUndoCommand>(
        &nestedValue, 1, 2, "b", std::vector<uint64>{2}));
    EXPECT_EQ(nested.GetUndoCount(), 0u);
    nested.CloseGroup();
    EXPECT_EQ(nested.GetUndoCount(), 0u);
    EXPECT_TRUE(nested.IsInGroup());
    nested.CloseGroup();
    EXPECT_EQ(nested.GetUndoCount(), 1u);
    EXPECT_EQ(nested.GetUndoDescription(), "Outer");
    EXPECT_TRUE(nested.Undo());
    EXPECT_EQ(nestedValue, 0);
    EXPECT_TRUE(nested.Redo());
    EXPECT_EQ(nestedValue, 2);

    UndoStack empty;
    empty.OpenGroup("Empty");
    empty.CloseGroup();
    EXPECT_EQ(empty.GetUndoCount(), 0u);
    empty.CloseGroup();

    UndoStack clearing;
    int clearValue = 0;
    clearing.OpenGroup("Cleared");
    clearing.PushCommand(std::make_unique<TestIntUndoCommand>(
        &clearValue, 0, 1, "c", std::vector<uint64>{}));
    clearing.Clear();
    EXPECT_FALSE(clearing.IsInGroup());
    EXPECT_EQ(clearing.GetUndoCount(), 0u);
    clearing.CloseGroup();
}

TEST(SceneViewerPanel, HighlightsScenesAndMediatorSyncsTabbedPanels) {
    using namespace Engine;
    SceneManagerTestGuard guard;
    const std::string groupsJson = R"({
        "groups": [
            {
                "groupName": "Alpha",
                "masterScene": "Alpha_Main",
                "subScenes": [
                    {"sceneName": "Alpha_Sub", "loadPriority": 10}
                ]
            }
        ]
    })";
    ASSERT_TRUE(SceneManager::LoadGroupConfigFromString(groupsJson));

    SceneViewerPanel viewer;
    viewer.HighlightScene("Alpha_Sub");
    EXPECT_TRUE(viewer.IsSceneHighlighted("Alpha_Sub"));
    EXPECT_FALSE(viewer.IsSceneHighlighted("Alpha_Main"));
    viewer.HighlightScene("");
    EXPECT_FALSE(viewer.IsSceneHighlighted("Alpha_Sub"));
    viewer.HighlightGroup("Alpha");
    EXPECT_TRUE(viewer.IsSceneHighlighted("Alpha_Main"));
    EXPECT_TRUE(viewer.IsSceneHighlighted("Alpha_Sub"));

    SceneViewerPanel wiredViewer;
    ScenePanelMediator mediator;
    mediator.RegisterViewer(&wiredViewer);
    bool callbackFired = false;
    std::string callbackScene;
    mediator.SetGlobalSelectionCallback(
        [&](const SceneSelectionEvent& event) {
            callbackFired = true;
            callbackScene = event.sceneName;
        });
    SceneSelectionEvent viewerEvent;
    viewerEvent.sceneName = "Alpha_Sub";
    viewerEvent.source = SceneSelectionSource::Viewer;
    mediator.OnSceneSelected(viewerEvent);
    EXPECT_TRUE(wiredViewer.IsSceneHighlighted("Alpha_Sub"));
    EXPECT_FALSE(wiredViewer.IsSceneHighlighted("Alpha_Main"));
    EXPECT_TRUE(callbackFired);
    EXPECT_EQ(callbackScene, "Alpha_Sub");

    viewerEvent.sceneName = "Alpha";
    viewerEvent.source = SceneSelectionSource::Manager;
    mediator.OnSceneSelected(viewerEvent);
    EXPECT_TRUE(wiredViewer.IsSceneHighlighted("Alpha_Main"));
    EXPECT_TRUE(wiredViewer.IsSceneHighlighted("Alpha_Sub"));
    viewerEvent.sceneName.clear();
    viewerEvent.source = SceneSelectionSource::Viewer;
    mediator.OnSceneSelected(viewerEvent);
    EXPECT_FALSE(wiredViewer.IsSceneHighlighted("Alpha_Main"));
    mediator.OnSceneLoaded("Alpha_Sub");
    mediator.OnSceneUnloaded("Alpha_Sub");
    EXPECT_FALSE(wiredViewer.IsSceneHighlighted("Alpha_Sub"));

    ScenePanel scenePanel;
    SceneHierarchyPanel hierarchy;
    SceneViewerPanel tabViewer;
    SceneManagerPanel manager;
    scenePanel.RegisterPanels(&hierarchy, &tabViewer, &manager);
    SceneSelectionEvent tabEvent;
    tabEvent.sceneName = "Alpha_Sub";
    tabEvent.source = SceneSelectionSource::Viewer;
    scenePanel.GetMediator().OnSceneSelected(tabEvent);
    EXPECT_TRUE(tabViewer.IsSceneHighlighted("Alpha_Sub"));
    EXPECT_FALSE(tabViewer.IsSceneHighlighted("Alpha_Main"));
}

TEST(EditorSceneManager, PlayClonesIsolatesAndStopRestoresLifecycle) {
    using namespace Engine;
    EditorSceneManager manager;
    int stateCalls = 0;
    EditorState lastState = EditorState::Edit;
    std::vector<Scene*> panelSwitches;
    manager.SetStateChangeCallback([&](EditorState state) {
        ++stateCalls;
        lastState = state;
    });
    manager.SetPanelSwitchCallback(
        [&](Scene* scene) { panelSwitches.push_back(scene); });

    EXPECT_FALSE(manager.Play());
    EXPECT_EQ(manager.GetState(), EditorState::Edit);
    EXPECT_EQ(stateCalls, 0);
    manager.TogglePause();
    EXPECT_EQ(stateCalls, 0);
    EXPECT_TRUE(manager.IsEditing());
    manager.StepFrame();
    EXPECT_FALSE(manager.IsStepRequested());

    Scene editorScene("EditorScene");
    auto root = std::make_shared<GameObject>("Hero");
    editorScene.AddObject(root);
    manager.SetEditorScene(&editorScene);
    EXPECT_EQ(manager.GetScene(), &editorScene);

    ASSERT_TRUE(manager.Play());
    EXPECT_EQ(manager.GetState(), EditorState::Play);
    EXPECT_TRUE(manager.IsPlaying());
    auto runtime = manager.GetRuntimeScene();
    ASSERT_NE(runtime, nullptr);
    EXPECT_NE(runtime.get(), &editorScene);
    EXPECT_EQ(manager.GetScene(), runtime.get());
    ASSERT_EQ(runtime->GetObjects().size(), 1u);
    GameObject* runtimeRoot = runtime->GetObjects()[0].get();
    ASSERT_NE(runtimeRoot, nullptr);
    EXPECT_NE(runtimeRoot, root.get());
    EXPECT_EQ(runtimeRoot->GetName(), "Hero");
    runtimeRoot->SetName("RuntimeHero");
    EXPECT_EQ(root->GetName(), "Hero");
    EXPECT_EQ(stateCalls, 1);
    EXPECT_EQ(lastState, EditorState::Play);
    ASSERT_EQ(panelSwitches.size(), 1u);
    EXPECT_EQ(panelSwitches[0], runtime.get());

    // Restarting from Play or Pause is rejected without side effects.
    EXPECT_FALSE(manager.Play());
    EXPECT_EQ(stateCalls, 1);
    EXPECT_EQ(panelSwitches.size(), 1u);
    manager.TogglePause();
    EXPECT_TRUE(manager.IsPaused());
    EXPECT_EQ(stateCalls, 2);
    EXPECT_EQ(lastState, EditorState::Pause);
    EXPECT_FALSE(manager.Play());
    EXPECT_EQ(manager.GetState(), EditorState::Pause);
    EXPECT_EQ(stateCalls, 2);
    EXPECT_EQ(manager.GetRuntimeScene().get(), runtime.get());
    manager.StepFrame();
    EXPECT_TRUE(manager.IsStepRequested());
    manager.ConsumeStepRequest();
    EXPECT_FALSE(manager.IsStepRequested());
    manager.TogglePause();
    EXPECT_TRUE(manager.IsPlaying());
    EXPECT_EQ(stateCalls, 3);
    EXPECT_EQ(lastState, EditorState::Play);

    manager.TogglePause();
    EXPECT_TRUE(manager.IsPaused());
    manager.StepFrame();
    EXPECT_TRUE(manager.IsStepRequested());
    manager.Stop();
    EXPECT_EQ(manager.GetState(), EditorState::Edit);
    EXPECT_TRUE(manager.IsEditing());
    EXPECT_EQ(manager.GetScene(), &editorScene);
    EXPECT_EQ(manager.GetRuntimeScene(), nullptr);
    EXPECT_FALSE(manager.IsStepRequested());
    EXPECT_EQ(stateCalls, 5);
    EXPECT_EQ(lastState, EditorState::Edit);
    ASSERT_EQ(panelSwitches.size(), 2u);
    EXPECT_EQ(panelSwitches[1], &editorScene);

    manager.Stop();
    EXPECT_EQ(stateCalls, 5);
    EXPECT_EQ(panelSwitches.size(), 2u);
    ASSERT_TRUE(manager.Play());
    EXPECT_TRUE(manager.IsPlaying());
    manager.Stop();
    EXPECT_TRUE(manager.IsEditing());

    // Destroying a manager mid-play tears down the runtime scene.
    {
        EditorSceneManager temporary;
        temporary.SetEditorScene(&editorScene);
        ASSERT_TRUE(temporary.Play());
    }
}

TEST(SceneHierarchyPanel, LocksBlockMutationsAcrossSubtrees) {
    using namespace Engine;
    Scene scene;
    auto root = std::make_shared<GameObject>("Hero");
    auto child = std::make_shared<GameObject>("Weapon");
    root->AddChild(child);
    auto otherRoot = std::make_shared<GameObject>("Environment");
    scene.AddObject(root);
    scene.AddObject(otherRoot);
    ASSERT_NE(root->GetSceneEntityId(), 0u);
    ASSERT_NE(child->GetSceneEntityId(), 0u);

    SceneHierarchyPanel panel(&scene);
    UndoStack stack;
    panel.SetUndoStack(&stack);
    EXPECT_FALSE(panel.SetObjectLocked(nullptr, true));
    EXPECT_FALSE(panel.IsObjectLocked(nullptr));
    Scene foreignScene;
    auto foreign = std::make_shared<GameObject>("Foreign");
    foreignScene.AddObject(foreign);
    EXPECT_FALSE(panel.SetObjectLocked(foreign.get(), true));
    EXPECT_FALSE(panel.IsObjectLocked(foreign.get()));

    ASSERT_TRUE(panel.SetObjectLocked(root.get(), true));
    EXPECT_TRUE(panel.IsObjectLocked(root.get()));
    EXPECT_FALSE(panel.IsObjectLocked(child.get()));
    EXPECT_FALSE(panel.DuplicateObject(root.get()));
    EXPECT_FALSE(panel.DuplicateObject(child.get()));
    EXPECT_FALSE(panel.DeleteObject(root.get()));
    EXPECT_FALSE(panel.DeleteObject(child.get()));
    EXPECT_EQ(scene.GetObjects().size(), 2u);
    ASSERT_EQ(root->GetChildren().size(), 1u);

    // Unlocked sibling remains editable while locked subtree is protected.
    EXPECT_TRUE(panel.DuplicateObject(otherRoot.get()));
    EXPECT_EQ(scene.GetObjects().size(), 3u);
    GameObject* copy = panel.GetSelected();
    ASSERT_NE(copy, nullptr);
    EXPECT_TRUE(panel.DeleteObject(copy));
    EXPECT_EQ(scene.GetObjects().size(), 2u);

    // Locked descendant blocks duplicating/deleting the whole ancestor.
    ASSERT_TRUE(panel.SetObjectLocked(root.get(), false));
    ASSERT_TRUE(panel.SetObjectLocked(child.get(), true));
    EXPECT_FALSE(panel.DeleteObject(root.get()));
    EXPECT_FALSE(panel.DeleteObject(child.get()));
    EXPECT_FALSE(panel.DuplicateObject(root.get()));
    EXPECT_FALSE(panel.DuplicateObject(child.get()));
    ASSERT_TRUE(panel.SetObjectLocked(child.get(), false));
    EXPECT_TRUE(panel.DeleteObject(child.get()));
    EXPECT_EQ(root->GetChildren().size(), 0u);

    ASSERT_TRUE(panel.SetObjectLocked(otherRoot.get(), true));
    EXPECT_FALSE(panel.DeleteObject(otherRoot.get()));
    ASSERT_TRUE(panel.SetObjectLocked(otherRoot.get(), false));
    EXPECT_TRUE(panel.DeleteObject(otherRoot.get()));
    EXPECT_EQ(scene.GetObjects().size(), 1u);
    EXPECT_FALSE(panel.DeleteObject(nullptr));
}

TEST(EditorContentBrowserTools, ClassifiesScansAndFiltersResourceDirectories) {
    using namespace Engine;
    EXPECT_EQ(ClassifyEditorResourcePath("hero.PNG"),
              EditorResourceCategory::Texture);
    EXPECT_EQ(ClassifyEditorResourcePath("sky.dds"),
              EditorResourceCategory::Texture);
    EXPECT_EQ(ClassifyEditorResourcePath("shader.FRAG"),
              EditorResourceCategory::Shader);
    EXPECT_EQ(ClassifyEditorResourcePath("step.wav"),
              EditorResourceCategory::Audio);
    EXPECT_EQ(ClassifyEditorResourcePath("mesh.glb"),
              EditorResourceCategory::Model);
    EXPECT_EQ(ClassifyEditorResourcePath("metal.mat"),
              EditorResourceCategory::Material);
    EXPECT_EQ(ClassifyEditorResourcePath("notes.txt"),
              EditorResourceCategory::Unknown);
    EXPECT_TRUE(IsEditorResourceExtension("a.mat"));
    EXPECT_FALSE(IsEditorResourceExtension("a.txt"));
    EXPECT_STREQ(EditorResourceCategoryName(EditorResourceCategory::Model),
                 "Model");
    EXPECT_STREQ(
        EditorResourceCategoryDirectory(EditorResourceCategory::Audio),
        "assets/audio");
    EXPECT_STREQ(EditorResourceCategoryDirectory(EditorResourceCategory::Unknown),
                 "");

    std::error_code ec;
    const std::filesystem::path root =
        std::filesystem::temp_directory_path(ec) /
        ("content_browser_tools_" + GUID::Generate().ToString());
    ASSERT_FALSE(ec);
    std::filesystem::create_directories(root, ec);
    ASSERT_FALSE(ec);
    {
        std::ofstream(root / "hero.PNG", std::ios::binary) << "png";
        std::ofstream(root / "sky.dds", std::ios::binary) << "dds";
        std::ofstream(root / ".hidden.png", std::ios::binary) << "x";
        std::ofstream(root / "notes.txt", std::ios::binary) << "txt";
        std::ofstream(root / "metal.mat", std::ios::binary) << "mat";
        std::filesystem::create_directories(root / "sub", ec);
        ASSERT_FALSE(ec);
        std::ofstream(root / "sub" / "nested.png", std::ios::binary) << "x";
    }
    const auto textures = ScanEditorResourceDirectory(
        root.string(), EditorResourceCategory::Texture);
    ASSERT_EQ(textures.size(), 2u);
    EXPECT_EQ(std::filesystem::path(textures[0]).filename().string(),
              "hero.PNG");
    EXPECT_EQ(std::filesystem::path(textures[1]).filename().string(),
              "sky.dds");
    const auto materials = ScanEditorResourceDirectory(
        root.string(), EditorResourceCategory::Material);
    ASSERT_EQ(materials.size(), 1u);
    EXPECT_EQ(std::filesystem::path(materials[0]).filename().string(),
              "metal.mat");
    EXPECT_TRUE(ScanEditorResourceDirectory(
                    root.string(), EditorResourceCategory::Audio)
                    .empty());
    EXPECT_TRUE(ScanEditorResourceDirectory(
                    (root / "missing").string(),
                    EditorResourceCategory::Texture)
                    .empty());
    EXPECT_TRUE(ScanEditorResourceDirectory(
                    root.string(), EditorResourceCategory::Unknown)
                    .empty());

    const auto filtered = FilterEditorResourcePaths(textures, "  HER ");
    ASSERT_EQ(filtered.size(), 1u);
    EXPECT_EQ(std::filesystem::path(filtered[0]).filename().string(),
              "hero.PNG");
    EXPECT_EQ(FilterEditorResourcePaths(textures, "").size(), 2u);
    EXPECT_TRUE(FilterEditorResourcePaths(textures, "zzz").empty());
    std::filesystem::remove_all(root, ec);
    EXPECT_FALSE(ec);
}

TEST(EditorProfilerTools, AggregatesGpuPassesSummarizesPhysicsAndPicksTimelineFrames) {
    using namespace Engine;

    Debug::GPUSample shadow0;
    shadow0.passName = "Shadow";
    shadow0.elapsedMs = 2.0;
    shadow0.drawCalls = 1;
    shadow0.vertexCount = 100;
    shadow0.triangleCount = 33;
    shadow0.shaderSwitches = 1;
    Debug::GPUSample gbuffer0;
    gbuffer0.passName = "GBuffer";
    gbuffer0.elapsedMs = 3.0;
    gbuffer0.drawCalls = 2;
    gbuffer0.vertexCount = 200;
    gbuffer0.triangleCount = 66;
    gbuffer0.shaderSwitches = 1;
    Debug::GPUSample emptyPass;
    emptyPass.passName = "";
    emptyPass.elapsedMs = 99.0;
    Debug::GPUSample post0;
    post0.passName = "Post";
    post0.elapsedMs = std::numeric_limits<double>::quiet_NaN();
    post0.drawCalls = 2;
    post0.vertexCount = 10;
    post0.triangleCount = 4;
    post0.shaderSwitches = 1;
    Debug::GPUSample alpha0;
    alpha0.passName = "Alpha";
    alpha0.elapsedMs = -3.0;
    alpha0.drawCalls = 1;
    alpha0.vertexCount = 1;

    Debug::FrameSample frame0;
    frame0.frameIndex = 10;
    frame0.gpuTotalMs = 5.0;
    frame0.gpuSamples = { shadow0, gbuffer0, emptyPass, post0, alpha0 };
    frame0.physicsSample.activeBodies = 10;
    frame0.physicsSample.collisionTests = 100;
    frame0.physicsSample.contacts = 20;
    frame0.physicsSample.stepTimeMs = 2.5;

    Debug::FrameSample frame1;
    frame1.frameIndex = 11;
    frame1.gpuTotalMs = 6.5;
    Debug::GPUSample gbuffer1;
    gbuffer1.passName = "GBuffer";
    gbuffer1.elapsedMs = 4.0;
    gbuffer1.drawCalls = 3;
    gbuffer1.vertexCount = 300;
    gbuffer1.triangleCount = 100;
    gbuffer1.shaderSwitches = 2;
    Debug::GPUSample lighting1;
    lighting1.passName = "Lighting";
    lighting1.elapsedMs = 1.5;
    lighting1.drawCalls = 1;
    lighting1.vertexCount = 40;
    lighting1.triangleCount = 20;
    lighting1.shaderSwitches = 1;
    Debug::GPUSample shadow1 = shadow0;
    shadow1.elapsedMs = 1.0;
    shadow1.vertexCount = 50;
    shadow1.triangleCount = 16;
    frame1.gpuSamples = { gbuffer1, lighting1, shadow1 };
    frame1.physicsSample.activeBodies = 20;
    frame1.physicsSample.collisionTests = 200;
    frame1.physicsSample.contacts = 30;
    frame1.physicsSample.stepTimeMs = 3.5;

    Debug::FrameSample frame2;
    frame2.frameIndex = 12;
    frame2.physicsSample.activeBodies = 15;
    frame2.physicsSample.collisionTests = 50;
    frame2.physicsSample.contacts = 10;
    frame2.physicsSample.stepTimeMs = -1.0;

    const std::vector<const Debug::FrameSample*> frames = {
        &frame0, nullptr, &frame1, &frame2, nullptr
    };
    const auto gpu = BuildEditorProfilerGpuSummary(frames);
    EXPECT_EQ(gpu.frameCount, 3u);
    EXPECT_EQ(gpu.passSamples, 5u);
    ASSERT_EQ(gpu.passes.size(), 5u);
    EXPECT_EQ(gpu.passes[0].passName, "GBuffer");
    EXPECT_EQ(gpu.passes[0].samples, 2u);
    EXPECT_NEAR(gpu.passes[0].totalMs, 7.0, 1e-9);
    EXPECT_NEAR(gpu.passes[0].maxMs, 4.0, 1e-9);
    EXPECT_EQ(gpu.passes[0].drawCalls, 5u);
    EXPECT_EQ(gpu.passes[0].vertexCount, 500u);
    EXPECT_EQ(gpu.passes[0].triangleCount, 166u);
    EXPECT_EQ(gpu.passes[0].shaderSwitches, 3u);
    EXPECT_EQ(gpu.passes[1].passName, "Shadow");
    EXPECT_EQ(gpu.passes[1].samples, 2u);
    EXPECT_NEAR(gpu.passes[1].totalMs, 3.0, 1e-9);
    EXPECT_NEAR(gpu.passes[1].maxMs, 2.0, 1e-9);
    EXPECT_EQ(gpu.passes[1].drawCalls, 2u);
    EXPECT_EQ(gpu.passes[1].vertexCount, 150u);
    EXPECT_EQ(gpu.passes[1].triangleCount, 49u);
    EXPECT_EQ(gpu.passes[1].shaderSwitches, 2u);
    EXPECT_EQ(gpu.passes[2].passName, "Lighting");
    EXPECT_NEAR(gpu.passes[2].totalMs, 1.5, 1e-9);
    EXPECT_EQ(gpu.passes[3].passName, "Alpha");
    EXPECT_NEAR(gpu.passes[3].totalMs, 0.0, 1e-9);
    EXPECT_NEAR(gpu.passes[3].maxMs, 0.0, 1e-9);
    EXPECT_EQ(gpu.passes[4].passName, "Post");
    EXPECT_NEAR(gpu.passes[4].totalMs, 0.0, 1e-9);
    EXPECT_NEAR(gpu.passes[4].maxMs, 0.0, 1e-9);
    EXPECT_NEAR(gpu.totalMs, 11.5, 1e-9);
    EXPECT_EQ(gpu.totalDrawCalls, 11u);
    EXPECT_EQ(gpu.totalVertexCount, 701u);
    EXPECT_EQ(gpu.totalTriangleCount, 239u);
    EXPECT_EQ(gpu.totalShaderSwitches, 7u);

    const auto emptyGpu = BuildEditorProfilerGpuSummary({ nullptr });
    EXPECT_EQ(emptyGpu.frameCount, 0u);
    EXPECT_EQ(emptyGpu.passSamples, 0u);
    EXPECT_TRUE(emptyGpu.passes.empty());
    EXPECT_NEAR(emptyGpu.totalMs, 0.0, 1e-9);

    const auto physics = SummarizeEditorProfilerPhysics(frames);
    EXPECT_EQ(physics.frameCount, 3u);
    EXPECT_NEAR(physics.latestStepMs, 0.0, 1e-9);
    EXPECT_NEAR(physics.avgStepMs, 2.0, 1e-9);
    EXPECT_NEAR(physics.minStepMs, 0.0, 1e-9);
    EXPECT_NEAR(physics.maxStepMs, 3.5, 1e-9);
    EXPECT_EQ(physics.latestActiveBodies, 15u);
    EXPECT_EQ(physics.peakActiveBodies, 20u);
    EXPECT_EQ(physics.latestCollisionTests, 50u);
    EXPECT_EQ(physics.latestContacts, 10u);
    EXPECT_EQ(physics.totalCollisionTests, 350u);
    EXPECT_EQ(physics.totalContacts, 60u);
    const auto emptyPhysics = SummarizeEditorProfilerPhysics({});
    EXPECT_EQ(emptyPhysics.frameCount, 0u);
    EXPECT_NEAR(emptyPhysics.avgStepMs, 0.0, 1e-9);

    EXPECT_EQ(PickEditorProfilerFrameIndex(0.0f, 120.0f, 3), 0);
    EXPECT_EQ(PickEditorProfilerFrameIndex(39.9f, 120.0f, 3), 0);
    EXPECT_EQ(PickEditorProfilerFrameIndex(40.0f, 120.0f, 3), 1);
    EXPECT_EQ(PickEditorProfilerFrameIndex(80.0f, 120.0f, 3), 2);
    EXPECT_EQ(PickEditorProfilerFrameIndex(119.9f, 120.0f, 3), 2);
    EXPECT_EQ(PickEditorProfilerFrameIndex(-1.0f, 120.0f, 3), -1);
    EXPECT_EQ(PickEditorProfilerFrameIndex(120.0f, 120.0f, 3), -1);
    EXPECT_EQ(PickEditorProfilerFrameIndex(10.0f, 0.0f, 3), -1);
    EXPECT_EQ(PickEditorProfilerFrameIndex(10.0f, 120.0f, 0), -1);
    EXPECT_EQ(PickEditorProfilerFrameIndex(
                  std::numeric_limits<float>::quiet_NaN(), 120.0f, 3),
              -1);
    EXPECT_EQ(PickEditorProfilerFrameIndex(
                  std::numeric_limits<float>::infinity(), 120.0f, 3),
              -1);
}

TEST(UndoStack, MergedPropertyCommandsKeepLatestValuesAndClearRedo) {
    using namespace Engine;
    GameObject hero("Hero");
    GameObject other("Other");
    UndoManager::Get().SetObjectResolver([&](uint64 id) -> GameObject* {
        if (id == hero.GetID()) return &hero;
        if (id == other.GetID()) return &other;
        return nullptr;
    });
    struct ResolverReset {
        ~ResolverReset() { UndoManager::Get().SetObjectResolver(nullptr); }
    } resolverReset;

    auto snapshot = [](const char* name, float x) {
        nlohmann::json j;
        j["name"] = name;
        j["position"] = {x, 0.0f, 0.0f};
        j["rotation"] = {0.0f, 0.0f, 0.0f};
        j["scale"] = {1.0f, 1.0f, 1.0f};
        return j;
    };

    UndoStack stack;
    std::vector<std::vector<uint64>> dirtyEvents;
    stack.SetDirtyCallback([&](const std::vector<uint64>& ids) {
        dirtyEvents.push_back(ids);
    });
    stack.PushCommand(std::make_unique<PropertyChangeCommand>(
        &hero, "Transform", snapshot("Hero", 0.0f), snapshot("Hero", 1.0f)));
    hero.GetTransform().SetPosition(1.0f, 0.0f, 0.0f);
    stack.PushCommand(std::make_unique<PropertyChangeCommand>(
        &hero, "Transform", snapshot("Hero", 1.0f), snapshot("Hero", 2.0f)));
    hero.GetTransform().SetPosition(2.0f, 0.0f, 0.0f);
    EXPECT_EQ(stack.GetUndoCount(), 1u);
    ASSERT_EQ(dirtyEvents.size(), 2u);
    EXPECT_EQ(dirtyEvents.back(), (std::vector<uint64>{hero.GetID()}));

    stack.PushCommand(std::make_unique<PropertyChangeCommand>(
        &other, "Transform", snapshot("Other", 0.0f), snapshot("Other", 1.0f)));
    other.GetTransform().SetPosition(1.0f, 0.0f, 0.0f);
    EXPECT_EQ(stack.GetUndoCount(), 2u);
    ASSERT_TRUE(stack.Undo());
    EXPECT_FLOAT_EQ(other.GetTransform().GetPosition().x, 0.0f);
    EXPECT_EQ(stack.GetRedoCount(), 1u);

    // Merging into the remaining top command is a new edit and must clear redo.
    stack.PushCommand(std::make_unique<PropertyChangeCommand>(
        &hero, "Transform", snapshot("Hero", 2.0f), snapshot("Hero", 3.0f)));
    hero.GetTransform().SetPosition(3.0f, 0.0f, 0.0f);
    EXPECT_EQ(stack.GetUndoCount(), 1u);
    EXPECT_EQ(stack.GetRedoCount(), 0u);
    ASSERT_TRUE(stack.Undo());
    EXPECT_FLOAT_EQ(hero.GetTransform().GetPosition().x, 0.0f);
    ASSERT_TRUE(stack.Redo());
    EXPECT_FLOAT_EQ(hero.GetTransform().GetPosition().x, 3.0f);

    // Merging inside a group must also preserve the latest new value.
    hero.GetTransform().SetPosition(3.0f, 0.0f, 0.0f);
    UndoStack grouped;
    grouped.OpenGroup("Drag");
    grouped.PushCommand(std::make_unique<PropertyChangeCommand>(
        &hero, "Transform", snapshot("Hero", 3.0f), snapshot("Hero", 4.0f)));
    hero.GetTransform().SetPosition(4.0f, 0.0f, 0.0f);
    grouped.PushCommand(std::make_unique<PropertyChangeCommand>(
        &hero, "Transform", snapshot("Hero", 4.0f), snapshot("Hero", 5.0f)));
    hero.GetTransform().SetPosition(5.0f, 0.0f, 0.0f);
    grouped.CloseGroup();
    EXPECT_EQ(grouped.GetUndoCount(), 1u);
    EXPECT_EQ(grouped.GetUndoDescription(), "Drag");
    ASSERT_TRUE(grouped.Undo());
    EXPECT_FLOAT_EQ(hero.GetTransform().GetPosition().x, 3.0f);
    ASSERT_TRUE(grouped.Redo());
    EXPECT_FLOAT_EQ(hero.GetTransform().GetPosition().x, 5.0f);
}

TEST(UndoStack, AddAndRemoveComponentCommandsRestoreRegisteredComponents) {
    using namespace Engine;
    GameObject rig("Rig");
    UndoManager::Get().SetObjectResolver([&](uint64 id) -> GameObject* {
        return id == rig.GetID() ? &rig : nullptr;
    });
    struct ResolverReset {
        ~ResolverReset() { UndoManager::Get().SetObjectResolver(nullptr); }
    } resolverReset;

    UndoStack stack;
    nlohmann::json cameraData;
    cameraData["zoom"] = 2.5f;
    cameraData["viewport"] = "10 20 640 480";
    cameraData["enabled"] = false;
    auto add = std::make_unique<AddComponentCommand>(&rig, "Camera",
                                                     cameraData);
    add->Execute();
    ASSERT_NE(rig.GetComponentByName("Camera"), nullptr);
    auto* camera = rig.GetComponent<CameraComponent>();
    ASSERT_NE(camera, nullptr);
    EXPECT_FLOAT_EQ(camera->GetZoom(), 2.5f);
    EXPECT_EQ(camera->GetViewport(), "10 20 640 480");
    EXPECT_FALSE(camera->IsEnabled());
    stack.PushCommand(std::move(add));
    ASSERT_TRUE(stack.Undo());
    EXPECT_EQ(rig.GetComponentByName("Camera"), nullptr);
    ASSERT_TRUE(stack.Redo());
    camera = rig.GetComponent<CameraComponent>();
    ASSERT_NE(camera, nullptr);
    EXPECT_FLOAT_EQ(camera->GetZoom(), 2.5f);
    EXPECT_EQ(camera->GetViewport(), "10 20 640 480");
    EXPECT_FALSE(camera->IsEnabled());
    ASSERT_TRUE(stack.Undo());
    EXPECT_EQ(rig.GetComponentByName("Camera"), nullptr);

    camera = rig.AddComponent<CameraComponent>();
    ASSERT_NE(camera, nullptr);
    camera->SetZoom(3.25f);
    camera->SetViewport("0 0 800 600");
    camera->SetEnabled(true);
    nlohmann::json removedData;
    camera->Serialize(removedData);
    auto remove = std::make_unique<RemoveComponentCommand>(
        &rig, typeid(CameraComponent).hash_code(), "Camera", removedData);
    remove->Execute();
    EXPECT_EQ(rig.GetComponentByName("Camera"), nullptr);
    stack.PushCommand(std::move(remove));
    EXPECT_EQ(stack.GetUndoCount(), 1u);
    EXPECT_EQ(stack.GetRedoCount(), 0u);
    ASSERT_TRUE(stack.Undo());
    camera = rig.GetComponent<CameraComponent>();
    ASSERT_NE(camera, nullptr);
    EXPECT_FLOAT_EQ(camera->GetZoom(), 3.25f);
    EXPECT_EQ(camera->GetViewport(), "0 0 800 600");
    EXPECT_TRUE(camera->IsEnabled());
    ASSERT_TRUE(stack.Redo());
    EXPECT_EQ(rig.GetComponentByName("Camera"), nullptr);

    // Nested {"data": {...}} payload shape is also accepted.
    nlohmann::json nested;
    nested["enabled"] = true;
    nested["data"] = {{"zoom", 1.75f}, {"viewport", "nested"}};
    AddComponentCommand nestedAdd(&rig, "Camera", nested);
    nestedAdd.Execute();
    camera = rig.GetComponent<CameraComponent>();
    ASSERT_NE(camera, nullptr);
    EXPECT_FLOAT_EQ(camera->GetZoom(), 1.75f);
    EXPECT_EQ(camera->GetViewport(), "nested");
    EXPECT_TRUE(camera->IsEnabled());

    // Duplicate, empty, unknown and unresolved targets fail closed.
    AddComponentCommand duplicate(&rig, "Camera", cameraData);
    duplicate.Execute();
    EXPECT_EQ(rig.GetComponent<CameraComponent>(), camera);
    EXPECT_FLOAT_EQ(camera->GetZoom(), 1.75f);
    AddComponentCommand emptyType(&rig, "", cameraData);
    emptyType.Execute();
    AddComponentCommand unknownType(&rig, "DoesNotExist", cameraData);
    unknownType.Execute();
    EXPECT_EQ(rig.GetComponentByName("Camera"), camera);
    EXPECT_EQ(rig.GetComponentByName("DoesNotExist"), nullptr);
    AddComponentCommand nullTarget(nullptr, "Camera", cameraData);
    nullTarget.Execute();
    RemoveComponentCommand unknownRemove(&rig, 0, "DoesNotExist", cameraData);
    unknownRemove.Execute();
    unknownRemove.Undo();
    EXPECT_EQ(rig.GetComponentByName("Camera"), camera);

    UndoManager::Get().SetObjectResolver(nullptr);
    AddComponentCommand unresolved(&rig, "Light", nlohmann::json::object());
    unresolved.Execute();
    EXPECT_EQ(rig.GetComponentByName("Light"), nullptr);
}

TEST(EditorStatusBarTools, DetectsGitBranchFromHeadFile) {
    using namespace Engine;
    const auto root =
        std::filesystem::temp_directory_path() / "nova_statusbar_git_test";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root / ".git");
    std::filesystem::create_directories(root / "sub");
    {
        std::ofstream head(root / ".git" / "HEAD");
        head << "ref: refs/heads/feature-x\n";
    }
    EXPECT_EQ(DetectGitBranchFromPath(root / "sub"), "feature-x");
    {
        std::ofstream head(root / ".git" / "HEAD",
                           std::ios::binary | std::ios::trunc);
        head << "0123456789abcdef\n";
    }
    EXPECT_EQ(DetectGitBranchFromPath(root), "0123456789ab");
    std::filesystem::remove_all(root, ec);

    const auto missing =
        std::filesystem::temp_directory_path() / "nova_statusbar_git_missing";
    std::filesystem::remove_all(missing, ec);
    std::filesystem::create_directories(missing);
    EXPECT_TRUE(DetectGitBranchFromPath(missing).empty());
    std::filesystem::remove_all(missing, ec);
}

TEST(EditorStatusBarTools, DetectsGitBranchFromWorktreePointerFile) {
    using namespace Engine;
    const auto root =
        std::filesystem::temp_directory_path() / "nova_statusbar_git_worktree";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root / "real_git");
    std::filesystem::create_directories(root / "worktree" / "sub");
    {
        std::ofstream head(root / "real_git" / "HEAD");
        head << "ref: refs/heads/worktree-branch\n";
    }
    {
        std::ofstream pointer(root / "worktree" / ".git");
        pointer << "gitdir: ../real_git\n";
    }
    EXPECT_EQ(DetectGitBranchFromPath(root / "worktree" / "sub"),
              "worktree-branch");

    // A pointer to a missing gitdir must be ignored honestly.
    std::filesystem::remove_all(root / "real_git", ec);
    EXPECT_TRUE(DetectGitBranchFromPath(root / "worktree").empty());
    std::filesystem::remove_all(root, ec);
}

TEST(EditorStatusBarTools, MemoryLabelAvoidsFakeBudgetWhenTotalUnknown) {
    using namespace Engine;
    EXPECT_EQ(FormatStatusBarMemoryLabel(128, 0), "VRAM: 128 MB");
    EXPECT_EQ(FormatStatusBarMemoryLabel(256, 1024),
              "Mem: 256/1024 MB (25%)");
    EXPECT_EQ(FormatStatusBarMemoryLabel(0, 0), "VRAM: 0 MB");
}

TEST(EditorStatusBarTools, NotificationsSanitizeAdvanceAndProgressClamps) {
    using namespace Engine;
    std::vector<StatusBarNotification> notes;
    EXPECT_FALSE(PushEditorStatusBarNotification(notes, "", 3.0f));
    EXPECT_FALSE(PushEditorStatusBarNotification(notes, " \t\n", 3.0f));
    EXPECT_FALSE(PushEditorStatusBarNotification(notes, "ignored", 3.0f, 0));
    EXPECT_TRUE(notes.empty());

    EXPECT_TRUE(PushEditorStatusBarNotification(notes, "Hello", 0.5f, 2));
    EXPECT_TRUE(PushEditorStatusBarNotification(notes, "World", 1.0f, 2));
    ASSERT_EQ(notes.size(), 2u);
    EXPECT_EQ(notes[0].message, "Hello");
    EXPECT_TRUE(PushEditorStatusBarNotification(
        notes, "Third", std::numeric_limits<float>::quiet_NaN(), 2));
    ASSERT_EQ(notes.size(), 2u);
    EXPECT_EQ(notes[0].message, "World");
    EXPECT_FLOAT_EQ(notes[0].duration, 1.0f);
    EXPECT_EQ(notes[1].message, "Third");
    EXPECT_FLOAT_EQ(notes[1].duration, 3.0f);
    EXPECT_FLOAT_EQ(notes[0].timer, 0.0f);

    EXPECT_EQ(UpdateEditorStatusBarNotifications(notes, 0.0f), 0u);
    EXPECT_EQ(UpdateEditorStatusBarNotifications(notes, -1.0f), 0u);
    EXPECT_EQ(UpdateEditorStatusBarNotifications(
                  notes, std::numeric_limits<float>::quiet_NaN()),
              0u);
    EXPECT_EQ(UpdateEditorStatusBarNotifications(
                  notes, std::numeric_limits<float>::infinity()),
              0u);
    EXPECT_FLOAT_EQ(notes[0].timer, 0.0f);

    EXPECT_EQ(UpdateEditorStatusBarNotifications(notes, 0.75f), 0u);
    EXPECT_NEAR(notes[0].timer, 0.75f, 1e-6);
    EXPECT_NEAR(notes[1].timer, 0.75f, 1e-6);
    EXPECT_EQ(UpdateEditorStatusBarNotifications(notes, 0.30f), 1u);
    ASSERT_EQ(notes.size(), 1u);
    EXPECT_EQ(notes[0].message, "Third");

    notes.push_back({"Bad", 0.0f, -1.0f});
    notes.push_back({"BadTimer",
                     std::numeric_limits<float>::quiet_NaN(), 5.0f});
    EXPECT_EQ(UpdateEditorStatusBarNotifications(notes, 0.0f), 1u);
    ASSERT_EQ(notes.size(), 2u);
    EXPECT_EQ(notes[0].message, "Third");
    EXPECT_EQ(notes[1].message, "BadTimer");
    EXPECT_FLOAT_EQ(notes[1].timer, 0.0f);
    EXPECT_EQ(UpdateEditorStatusBarNotifications(notes, 4.0f), 1u);
    ASSERT_EQ(notes.size(), 1u);
    EXPECT_EQ(notes[0].message, "BadTimer");
    EXPECT_NEAR(notes[0].timer, 4.0f, 1e-6);
    EXPECT_EQ(UpdateEditorStatusBarNotifications(notes, 2.0f), 1u);
    EXPECT_TRUE(notes.empty());

    EXPECT_FLOAT_EQ(ClampEditorStatusBarProgress(-0.5f), 0.0f);
    EXPECT_FLOAT_EQ(ClampEditorStatusBarProgress(
                        std::numeric_limits<float>::quiet_NaN()),
                    0.0f);
    EXPECT_FLOAT_EQ(ClampEditorStatusBarProgress(
                        std::numeric_limits<float>::infinity()),
                    0.0f);
    EXPECT_FLOAT_EQ(ClampEditorStatusBarProgress(0.25f), 0.25f);
    EXPECT_FLOAT_EQ(ClampEditorStatusBarProgress(1.0f), 1.0f);
    EXPECT_FLOAT_EQ(ClampEditorStatusBarProgress(2.5f), 1.0f);
    EXPECT_FLOAT_EQ(SanitizeStatusBarDuration(-2.0f), 3.0f);
    EXPECT_FLOAT_EQ(SanitizeStatusBarDuration(
                        std::numeric_limits<float>::quiet_NaN()),
                    3.0f);
    EXPECT_FLOAT_EQ(SanitizeStatusBarDuration(1.5f), 1.5f);
}

TEST(StatusBar, RejectsInvalidTasksAndDeduplicatesByName) {
    using namespace Engine;
    StatusBar bar;
    EXPECT_FALSE(bar.HasActiveTasks());

    bar.PushTask(BackgroundTask{});
    EXPECT_FALSE(bar.HasActiveTasks());

    BackgroundTask cook;
    cook.name = "Cook";
    cook.description = "Cooking assets";
    cook.progress = 2.0f;
    bar.PushTask(cook);
    EXPECT_TRUE(bar.HasActiveTasks());
    bar.PushTask(cook);
    EXPECT_TRUE(bar.HasActiveTasks());
    bar.UpdateTask("", 0.5f);
    bar.UpdateTask("Missing", 0.5f);
    EXPECT_TRUE(bar.HasActiveTasks());
    bar.PopTask("");
    EXPECT_TRUE(bar.HasActiveTasks());
    bar.PopTask("Cook");
    EXPECT_FALSE(bar.HasActiveTasks());

    bar.ShowNotification("");
    bar.ShowNotification("   ");
    bar.UpdateNotifications(0.016f);
}

TEST(EditorInspectorTools, FiltersTokensAndRespectsLock) {
    using namespace Engine;
    EXPECT_TRUE(IsInspectorEditingAllowed(false));
    EXPECT_FALSE(IsInspectorEditingAllowed(true));

    EXPECT_TRUE(InspectorTextMatchesFilter("Mesh Renderer", "", false));
    EXPECT_TRUE(InspectorTextMatchesFilter("Mesh Renderer", " \t\n", false));
    EXPECT_TRUE(InspectorTextMatchesFilter("Mesh Renderer", "mesh render", false));
    EXPECT_TRUE(InspectorTextMatchesFilter("Mesh Renderer", "  RENDER  ", false));
    EXPECT_FALSE(InspectorTextMatchesFilter("Mesh Renderer", "mesh physics", false));
    EXPECT_TRUE(InspectorTextMatchesFilter("Mesh Renderer",
                                           "Mesh Renderer", true));
    EXPECT_FALSE(InspectorTextMatchesFilter("mesh renderer",
                                            "Mesh Renderer", true));
    EXPECT_FALSE(InspectorTextMatchesFilter("Physics", "mesh", true));

    EXPECT_TRUE(IsInspectorComponentVisible("Physics", false, "", false, true));
    EXPECT_FALSE(IsInspectorComponentVisible("Physics", false, "", false, false));
    EXPECT_FALSE(IsInspectorComponentVisible("Physics", true, "mesh", false, true));
    EXPECT_TRUE(IsInspectorComponentVisible("Physics", true, "PHYS", false, true));
    EXPECT_TRUE(IsInspectorComponentVisible("Physics", false, "phys", false, true));
}

TEST(InspectorPanel, LockFilterAndUndoSnapshotRestoreState) {
    using namespace Engine;
    std::string previousScene = UndoManager::Get().GetActiveScene();
    UndoManager::Get().SetActiveScene("");
    struct UndoReset {
        std::string previousScene;
        ~UndoReset() {
            UndoManager::Get().SetObjectResolver(nullptr);
            UndoManager::Get().GetGlobalStack().Clear();
            UndoManager::Get().SetActiveScene(previousScene);
        }
    } reset{previousScene};
    UndoManager::Get().GetGlobalStack().Clear();

    GameObject hero("Hero");
    GameObject other("Other");
    UndoManager::Get().SetObjectResolver([&](uint64 id) -> GameObject* {
        if (id == hero.GetID()) return &hero;
        if (id == other.GetID()) return &other;
        return nullptr;
    });

    InspectorPanel panel;
    panel.SetTarget(&hero);
    EXPECT_EQ(panel.GetTarget(), &hero);
    panel.SetLocked(true);
    EXPECT_TRUE(panel.IsLocked());
    panel.SetTarget(&other);
    EXPECT_EQ(panel.GetTarget(), &hero);
    panel.SetMultiTarget({ &other });
    EXPECT_EQ(panel.GetTarget(), &hero);
    panel.SetLocked(false);
    panel.SetMultiTarget({ &other });
    EXPECT_EQ(panel.GetTarget(), &other);
    panel.SetTarget(&hero);
    EXPECT_EQ(panel.GetTarget(), &hero);

    panel.SetSearchFilter("Mesh");
    EXPECT_EQ(panel.GetFilter().searchText, "Mesh");
    EXPECT_FALSE(panel.GetFilter().matchCase);
    EXPECT_TRUE(panel.GetFilter().showDisabled);
    panel.SetSearchFilter("");

    panel.SetUndoCallback([&](GameObject* obj) {
        if (obj) panel.FlushUndoFromSnapshot(obj);
    });
    panel.FlushUndoFromSnapshot(&hero);
    hero.SetName("HeroRenamed");
    hero.SetActive(false);
    hero.GetTransform().SetPosition(1.0f, 2.0f, 3.0f);
    panel.FlushUndoFromSnapshot(&hero);
    auto& stack = UndoManager::Get().GetGlobalStack();
    ASSERT_EQ(stack.GetUndoCount(), 1u);
    EXPECT_EQ(stack.GetUndoDescription(), "Modify HeroRenamed.Transform");
    ASSERT_TRUE(stack.Undo());
    EXPECT_EQ(hero.GetName(), "Hero");
    EXPECT_TRUE(hero.IsActive());
    EXPECT_FLOAT_EQ(hero.GetTransform().GetPosition().x, 0.0f);
    EXPECT_FLOAT_EQ(hero.GetTransform().GetPosition().y, 0.0f);
    EXPECT_FLOAT_EQ(hero.GetTransform().GetPosition().z, 0.0f);
    ASSERT_TRUE(stack.Redo());
    EXPECT_EQ(hero.GetName(), "HeroRenamed");
    EXPECT_FALSE(hero.IsActive());
    EXPECT_FLOAT_EQ(hero.GetTransform().GetPosition().x, 1.0f);
    EXPECT_FLOAT_EQ(hero.GetTransform().GetPosition().y, 2.0f);
    EXPECT_FLOAT_EQ(hero.GetTransform().GetPosition().z, 3.0f);
    panel.FlushUndoFromSnapshot(nullptr);
}

TEST(InspectorPanel, ModifyCallbackNotifiesPropertyChanges) {
    using namespace Engine;
    InspectorPanel panel;
    GameObject hero("Hero");
    std::vector<std::pair<GameObject*, std::string>> events;
    panel.SetModifyCallback([&](GameObject* obj, const std::string& propertyPath) {
        events.emplace_back(obj, propertyPath);
    });
    panel.OnPropertyModified(&hero, "Position");
    panel.OnPropertyModified(nullptr, "Ignored");
    panel.OnPropertyModified(&hero, nullptr);
    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ(events[0].first, &hero);
    EXPECT_EQ(events[0].second, "Position");
    EXPECT_EQ(events[1].first, &hero);
    EXPECT_EQ(events[1].second, "");
    panel.SetModifyCallback(nullptr);
    panel.OnPropertyModified(&hero, "Name");
    EXPECT_EQ(events.size(), 2u);
}

TEST(EditorConsoleTools, LoggerCategoriesMapToChannelBuckets) {
    using namespace Engine;
    EXPECT_EQ(ClassifyConsoleChannel("Physics"), "Physics");
    EXPECT_EQ(ClassifyConsoleChannel("JoltPhysics"), "Physics");
    EXPECT_EQ(ClassifyConsoleChannel("Audio"), "Audio");
    EXPECT_EQ(ClassifyConsoleChannel("OpenAL"), "Audio");
    EXPECT_EQ(ClassifyConsoleChannel("Network"), "Network");
    EXPECT_EQ(ClassifyConsoleChannel("Socket"), "Network");
    EXPECT_EQ(ClassifyConsoleChannel("AI"), "AI");
    EXPECT_EQ(ClassifyConsoleChannel("LuaScript"), "AI");
    EXPECT_EQ(ClassifyConsoleChannel("WasmRuntime"), "AI");
    EXPECT_EQ(ClassifyConsoleChannel("Graphics"), "Graphics");
    EXPECT_EQ(ClassifyConsoleChannel("OpenGLTexture"), "Graphics");
    EXPECT_EQ(ClassifyConsoleChannel("ShaderCompiler"), "Graphics");
    EXPECT_EQ(ClassifyConsoleChannel("Engine"), "Engine");
    EXPECT_EQ(ClassifyConsoleChannel("SystemTest"), "Engine");
    EXPECT_EQ(ClassifyConsoleChannel(""), "Engine");

    ConsoleChannelFilter filter;
    filter.showGraphics = false;
    EXPECT_FALSE(IsConsoleChannelVisible(
        ClassifyConsoleChannel("OpenGLContext"), filter));
    EXPECT_TRUE(IsConsoleChannelVisible(
        ClassifyConsoleChannel("Physics"), filter));
}

TEST(EditorConsoleTools, ChannelsAndRegexCompileFailClosed) {
    using namespace Engine;
    ConsoleChannelFilter filter;
    EXPECT_TRUE(IsConsoleChannelVisible("Graphics", filter));
    EXPECT_TRUE(IsConsoleChannelVisible("Physics", filter));
    EXPECT_TRUE(IsConsoleChannelVisible("Network", filter));
    EXPECT_TRUE(IsConsoleChannelVisible("AI", filter));
    EXPECT_TRUE(IsConsoleChannelVisible("Audio", filter));
    EXPECT_TRUE(IsConsoleChannelVisible("General", filter));
    EXPECT_TRUE(IsConsoleChannelVisible("Console", filter));
    EXPECT_TRUE(IsConsoleChannelVisible("Engine", filter));
    EXPECT_TRUE(IsConsoleChannelVisible("Custom", filter));

    filter.showGraphics = false;
    EXPECT_FALSE(IsConsoleChannelVisible("Graphics", filter));
    EXPECT_TRUE(IsConsoleChannelVisible("Physics", filter));
    filter.showPhysics = false;
    filter.showNetwork = false;
    filter.showAI = false;
    filter.showAudio = false;
    EXPECT_FALSE(IsConsoleChannelVisible("Physics", filter));
    EXPECT_FALSE(IsConsoleChannelVisible("Network", filter));
    EXPECT_FALSE(IsConsoleChannelVisible("AI", filter));
    EXPECT_FALSE(IsConsoleChannelVisible("Audio", filter));
    EXPECT_TRUE(IsConsoleChannelVisible("General", filter));
    filter.showGeneral = false;
    EXPECT_FALSE(IsConsoleChannelVisible("General", filter));
    EXPECT_FALSE(IsConsoleChannelVisible("Console", filter));
    EXPECT_FALSE(IsConsoleChannelVisible("Engine", filter));
    EXPECT_FALSE(IsConsoleChannelVisible("Custom", filter));

    std::regex pattern;
    std::string error = "sentinel";
    EXPECT_TRUE(TryCompileConsoleRegex("error.*fail", pattern, &error));
    EXPECT_TRUE(error.empty());
    EXPECT_TRUE(ConsoleRegexMatches("ERROR: failed to load", pattern));
    EXPECT_FALSE(ConsoleRegexMatches("all good", pattern));

    std::regex unchanged("nomatch");
    error.clear();
    EXPECT_FALSE(TryCompileConsoleRegex("[", unchanged, &error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(ConsoleRegexMatches("anything", unchanged));

    std::regex emptyPattern;
    EXPECT_TRUE(TryCompileConsoleRegex("", emptyPattern, &error));
    EXPECT_TRUE(error.empty());
    EXPECT_TRUE(ConsoleRegexMatches("anything", emptyPattern));
}

TEST(ConsolePanel, TracksInputFocusVisibilityAndToggle) {
    using namespace Engine;
    ConsolePanel panel;
    EXPECT_TRUE(panel.IsVisible());
    EXPECT_FALSE(panel.IsCapturingInput());
    panel.SetVisible(false);
    EXPECT_FALSE(panel.IsVisible());
    EXPECT_FALSE(panel.IsCapturingInput());
    panel.SetVisible(true);
    EXPECT_TRUE(panel.IsVisible());
    EXPECT_TRUE(panel.IsCapturingInput());
    panel.SetVisible(false);
    EXPECT_FALSE(panel.IsCapturingInput());
    panel.FocusInput();
    EXPECT_FALSE(panel.IsCapturingInput());
    panel.SetVisible(true);
    EXPECT_TRUE(panel.IsCapturingInput());
    panel.ToggleVisibility();
    EXPECT_FALSE(panel.IsVisible());
    EXPECT_FALSE(panel.IsCapturingInput());
    panel.ToggleVisibility();
    EXPECT_TRUE(panel.IsVisible());
    EXPECT_TRUE(panel.IsCapturingInput());
}

TEST(EditorHierarchyTools, ColorTagPaletteValidation) {
    using namespace Engine;
    EXPECT_TRUE(IsValidEditorHierarchyColorTag(0));
    EXPECT_TRUE(IsValidEditorHierarchyColorTag(kEditorHierarchyColorTagCount));
    EXPECT_FALSE(IsValidEditorHierarchyColorTag(
        kEditorHierarchyColorTagCount + 1));

    EXPECT_STREQ(EditorHierarchyColorTagName(0), "None");
    EXPECT_STREQ(EditorHierarchyColorTagName(1), "Red");
    EXPECT_STREQ(EditorHierarchyColorTagName(8), "Pink");
    EXPECT_STREQ(EditorHierarchyColorTagName(99), "None");

    const EditorHierarchyColor none = EditorHierarchyColorTagColor(0);
    EXPECT_EQ(none.a, 0u);
    const EditorHierarchyColor invalid = EditorHierarchyColorTagColor(99);
    EXPECT_EQ(invalid.a, 0u);
    for (uint32 tag = 1; tag <= kEditorHierarchyColorTagCount; ++tag) {
        const EditorHierarchyColor color =
            EditorHierarchyColorTagColor(tag);
        EXPECT_EQ(color.a, 255u);
        EXPECT_NE(color.r, 0u);
    }
    EXPECT_EQ(EditorHierarchyColorTagColor(1).r, 224u);
    EXPECT_EQ(EditorHierarchyColorTagColor(1).g, 79u);
    EXPECT_EQ(EditorHierarchyColorTagColor(1).b, 79u);
}

TEST(SceneHierarchyPanel, ColorTagsUniqueSelectionAndInitSubscriptionLifetime) {
    using namespace Engine;
    Scene scene;
    auto root = std::make_shared<GameObject>("Root");
    auto child = std::make_shared<GameObject>("Child");
    root->AddChild(child);
    scene.AddObject(root);
    Scene foreignScene;
    auto foreign = std::make_shared<GameObject>("Foreign");
    foreignScene.AddObject(foreign);

    SceneHierarchyPanel panel(&scene);
    EXPECT_FALSE(panel.SetObjectColorTag(nullptr, 1));
    EXPECT_FALSE(panel.SetObjectColorTag(foreign.get(), 1));
    EXPECT_FALSE(panel.SetObjectColorTag(root.get(), 9));
    EXPECT_EQ(panel.GetObjectColorTag(nullptr), 0u);
    EXPECT_EQ(panel.GetObjectColorTag(foreign.get()), 0u);
    EXPECT_EQ(panel.GetObjectColorTag(root.get()), 0u);

    EXPECT_TRUE(panel.SetObjectColorTag(root.get(), 1));
    EXPECT_EQ(panel.GetObjectColorTag(root.get()), 1u);
    EXPECT_TRUE(panel.SetObjectColorTag(root.get(), 8));
    EXPECT_EQ(panel.GetObjectColorTag(root.get()), 8u);
    EXPECT_TRUE(panel.SetObjectColorTag(root.get(), 0));
    EXPECT_EQ(panel.GetObjectColorTag(root.get()), 0u);
    EXPECT_TRUE(panel.SetObjectColorTag(child.get(), 5));
    EXPECT_EQ(panel.GetObjectColorTag(child.get()), 5u);

    panel.SetScene(&scene);
    EXPECT_EQ(panel.GetObjectColorTag(child.get()), 0u);
    panel.SetSelected(root.get());
    ASSERT_EQ(panel.GetSelectedObjects().size(), 1u);
    panel.ToggleObjectSelection(root.get());
    EXPECT_EQ(panel.GetSelectedObjects().size(), 1u);
    panel.ToggleObjectSelection(child.get());
    panel.ToggleObjectSelection(foreign.get());
    panel.ToggleObjectSelection(nullptr);
    const auto selected = panel.GetSelectedObjects();
    ASSERT_EQ(selected.size(), 2u);
    EXPECT_EQ(selected[0], root.get());
    EXPECT_EQ(selected[1], child.get());
    panel.ToggleObjectSelection(child.get());
    EXPECT_EQ(panel.GetSelectedObjects().size(), 1u);

    EXPECT_TRUE(panel.SetObjectColorTag(child.get(), 4));
    EXPECT_TRUE(panel.DeleteObject(child.get()));
    EXPECT_EQ(panel.GetObjectColorTag(child.get()), 0u);

    int selectionCalls = 0;
    GameObject* lastSelected = nullptr;
    panel.SetSelectionCallback([&](GameObject* obj) {
        ++selectionCalls;
        lastSelected = obj;
    });
    panel.Init();
    panel.Init();
    EventBus::Publish(EntitySelectedEvent{ root.get() });
    EXPECT_EQ(selectionCalls, 1);
    EXPECT_EQ(lastSelected, root.get());
    EXPECT_EQ(panel.GetSelected(), root.get());

    int temporaryCalls = 0;
    {
        SceneHierarchyPanel temporary(&scene);
        temporary.SetSelectionCallback([&](GameObject*) {
            ++temporaryCalls;
        });
        temporary.Init();
        EventBus::Publish(EntitySelectedEvent{ root.get() });
        EXPECT_EQ(temporaryCalls, 1);
    }
    const int callsAfterDestroy = temporaryCalls;
    EventBus::Publish(EntitySelectedEvent{ root.get() });
    EXPECT_EQ(temporaryCalls, callsAfterDestroy);
    EXPECT_EQ(selectionCalls, 3);
}

TEST(EditorViewportDropTools, ExtractsPathsDerivesNamesAndComputesDropPositions) {
    using namespace Engine;
    const char path[] = "C:/Assets/tower.mesh";
    EXPECT_EQ(ExtractViewportDropAssetPath(path, sizeof(path)),
              "C:/Assets/tower.mesh");
    const char spaced[] = "  C:/Assets/hero.png  ";
    EXPECT_EQ(ExtractViewportDropAssetPath(spaced, sizeof(spaced)),
              "C:/Assets/hero.png");
    EXPECT_TRUE(ExtractViewportDropAssetPath(nullptr, 10).empty());
    EXPECT_TRUE(ExtractViewportDropAssetPath("", 0).empty());
    EXPECT_TRUE(ExtractViewportDropAssetPath("abc", 3).empty());
    const char blanks[] = "   ";
    EXPECT_TRUE(ExtractViewportDropAssetPath(blanks, sizeof(blanks)).empty());

    EXPECT_EQ(DeriveViewportDropEntityName("C:/Assets/tower.mesh"), "tower");
    EXPECT_EQ(DeriveViewportDropEntityName("C:\\Assets\\hero.character.png"),
              "hero.character");
    EXPECT_EQ(DeriveViewportDropEntityName("C:/Assets/"), "Dropped Asset");
    EXPECT_EQ(DeriveViewportDropEntityName(""), "Dropped Asset");

    const auto hit = ComputeEditorViewportDropPosition(
        Vec3(2.0f, 5.0f, 3.0f), Vec3(0.0f, -1.0f, 0.0f), 0.0f, 7.0f);
    EXPECT_TRUE(hit.valid);
    EXPECT_TRUE(hit.hitGroundPlane);
    EXPECT_NEAR(hit.position.x, 2.0f, 1e-5);
    EXPECT_NEAR(hit.position.y, 0.0f, 1e-5);
    EXPECT_NEAR(hit.position.z, 3.0f, 1e-5);

    const auto fallback = ComputeEditorViewportDropPosition(
        Vec3(0.0f, 5.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f), 0.0f, 4.0f);
    EXPECT_TRUE(fallback.valid);
    EXPECT_FALSE(fallback.hitGroundPlane);
    EXPECT_NEAR(fallback.position.x, 4.0f, 1e-5);
    EXPECT_NEAR(fallback.position.y, 5.0f, 1e-5);
    EXPECT_NEAR(fallback.position.z, 0.0f, 1e-5);

    const auto upward = ComputeEditorViewportDropPosition(
        Vec3(0.0f, 5.0f, 0.0f), Vec3(0.0f, 2.0f, 0.0f), 0.0f, 3.0f);
    EXPECT_TRUE(upward.valid);
    EXPECT_FALSE(upward.hitGroundPlane);
    EXPECT_NEAR(upward.position.y, 8.0f, 1e-5);

    EXPECT_FALSE(ComputeEditorViewportDropPosition(
                     Vec3(0.0f, 5.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f), 0.0f,
                     5.0f)
                     .valid);
    EXPECT_FALSE(ComputeEditorViewportDropPosition(
                     Vec3(0.0f, 5.0f, 0.0f), Vec3(0.0f, -1.0f, 0.0f), 0.0f,
                     -1.0f)
                     .valid);
    EXPECT_FALSE(ComputeEditorViewportDropPosition(
                     Vec3(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f),
                     Vec3(0.0f, -1.0f, 0.0f), 0.0f, 5.0f)
                     .valid);
}

TEST(ViewportPanel, DropAssetAtScreenPositionInvokesCallbackAndFailsClosed) {
    using namespace Engine;
    ViewportPanel panel("Viewport");
    EditorCamera& camera = panel.GetCamera();
    camera.SetFocusPoint(Vec3(1.0f, 0.0f, 2.0f));
    camera.SetDistance(10.0f);
    camera.SetYaw(35.0f);
    camera.SetPitch(-30.0f);
    camera.SetViewportSize(800.0f, 600.0f);
    camera.OnUpdate(0.0f);

    int calls = 0;
    std::string receivedPath;
    Vec3 receivedPosition(99.0f, 99.0f, 99.0f);
    panel.SetDropAssetCallback([&](const std::string& path,
                                   const float* position) {
        ++calls;
        receivedPath = path;
        receivedPosition =
            Vec3(position[0], position[1], position[2]);
    });
    EXPECT_TRUE(panel.DropAssetAtScreenPosition(
        "  C:/Assets/tower.mesh  ", 400.0f, 300.0f, 800.0f, 600.0f));
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(receivedPath, "C:/Assets/tower.mesh");
    EXPECT_NEAR(receivedPosition.x, 1.0f, 1e-2);
    EXPECT_NEAR(receivedPosition.y, 0.0f, 1e-2);
    EXPECT_NEAR(receivedPosition.z, 2.0f, 1e-2);

    EXPECT_FALSE(panel.DropAssetAtScreenPosition(
        "C:/Assets/hero.png", -1.0f, 300.0f, 800.0f, 600.0f));
    EXPECT_FALSE(panel.DropAssetAtScreenPosition(
        "", 400.0f, 300.0f, 800.0f, 600.0f));
    EXPECT_FALSE(panel.DropAssetAtScreenPosition(
        "   ", 400.0f, 300.0f, 800.0f, 600.0f));
    EXPECT_FALSE(panel.DropAssetAtScreenPosition(
        "C:/Assets/hero.png", 400.0f, 300.0f, 0.0f, 600.0f));
    EXPECT_FALSE(panel.DropAssetAtScreenPosition(
        "C:/Assets/hero.png", std::numeric_limits<float>::quiet_NaN(),
        300.0f, 800.0f, 600.0f));
    EXPECT_EQ(calls, 1);

    panel.SetDropAssetCallback(nullptr);
    EXPECT_FALSE(panel.DropAssetAtScreenPosition(
        "C:/Assets/hero.png", 400.0f, 300.0f, 800.0f, 600.0f));
    EXPECT_EQ(calls, 1);
}

TEST(EditorAssetBrowserTools, DragEligibilityFailsClosed) {
    using namespace Engine;
    AssetBrowserEntry file;
    file.physicalPath = "C:/Project/assets/hero.png";
    EXPECT_TRUE(CanDragAssetBrowserEntry(file, false));
    EXPECT_FALSE(CanDragAssetBrowserEntry(file, true));
    file.isDirectory = true;
    EXPECT_FALSE(CanDragAssetBrowserEntry(file, false));
    file.isDirectory = false;
    file.physicalPath = "   \t";
    EXPECT_FALSE(CanDragAssetBrowserEntry(file, false));
    file.physicalPath.clear();
    EXPECT_FALSE(CanDragAssetBrowserEntry(file, false));
}

TEST(AssetBrowserPanel, NotifiesDragCallbackAndRejectsReadOnlyOrInvalidEntries) {
    using namespace Engine;
    AssetBrowserPanel panel;
    panel.Mount("Ro", "assets", true, 1);

    AssetBrowserEntry file;
    file.guid = GUID::Generate();
    file.displayName = "hero.png";
    file.physicalPath = "C:/Project/assets/hero.png";
    file.virtualPath = "Ro:hero.png";

    int calls = 0;
    GUID receivedGuid;
    std::string receivedPath;
    panel.SetAssetDragCallback(
        [&](const GUID& guid, const std::string& path) {
            ++calls;
            receivedGuid = guid;
            receivedPath = path;
        });

    EXPECT_FALSE(panel.NotifyAssetDrag(file));
    EXPECT_EQ(calls, 0);

    file.virtualPath = "Game:hero.png";
    EXPECT_TRUE(panel.NotifyAssetDrag(file));
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(receivedGuid, file.guid);
    EXPECT_EQ(receivedPath, file.physicalPath);

    AssetBrowserEntry directory = file;
    directory.isDirectory = true;
    EXPECT_FALSE(panel.NotifyAssetDrag(directory));
    EXPECT_EQ(calls, 1);

    AssetBrowserEntry blank = file;
    blank.physicalPath = "   ";
    EXPECT_FALSE(panel.NotifyAssetDrag(blank));
    blank.physicalPath.clear();
    EXPECT_FALSE(panel.NotifyAssetDrag(blank));
    EXPECT_EQ(calls, 1);

    AssetBrowserEntry readOnly = file;
    readOnly.virtualPath = "Ro:file.png";
    EXPECT_FALSE(panel.NotifyAssetDrag(readOnly));
    EXPECT_EQ(calls, 1);

    panel.SetAssetDragCallback(nullptr);
    EXPECT_FALSE(panel.NotifyAssetDrag(file));
    EXPECT_EQ(calls, 1);
}

TEST(UndoSystem, DeleteCommandRestoresFullSubtreeTransformComponentsAndOrder) {
    using namespace Engine;
    Scene scene;
    auto parent = std::make_shared<GameObject>("Parent");
    auto first = std::make_shared<GameObject>("First");
    auto target = std::make_shared<GameObject>("Target");
    auto targetChild = std::make_shared<GameObject>("TargetChild");
    auto targetGrand = std::make_shared<GameObject>("TargetGrand");
    auto last = std::make_shared<GameObject>("Last");
    targetChild->AddChild(targetGrand);
    target->AddChild(targetChild);
    parent->AddChild(first);
    parent->AddChild(target);
    parent->AddChild(last);
    scene.AddObject(parent);

    target->SetActive(false);
    target->SetLayer(7);
    target->GetTransform().SetPosition(1.0f, 2.0f, 3.0f);
    target->GetTransform().SetScale(Vec3(2.0f, 3.0f, 4.0f));
    targetChild->GetTransform().SetPosition(4.0f, 5.0f, 6.0f);
    auto* childCamera = targetChild->AddComponent<CameraComponent>();
    ASSERT_NE(childCamera, nullptr);
    childCamera->SetZoom(2.5f);
    childCamera->SetViewport("child-view");
    childCamera->SetEnabled(false);
    targetGrand->SetLayer(9);
    auto* grandCamera = targetGrand->AddComponent<CameraComponent>();
    ASSERT_NE(grandCamera, nullptr);
    grandCamera->SetZoom(3.5f);
    grandCamera->SetViewport("grand-view");
    grandCamera->SetEnabled(true);

    const uint64 targetId = target->GetSceneEntityId();
    const uint64 childId = targetChild->GetSceneEntityId();
    const uint64 grandId = targetGrand->GetSceneEntityId();
    ASSERT_NE(targetId, 0u);
    ASSERT_NE(childId, 0u);
    ASSERT_NE(grandId, 0u);
    ASSERT_EQ(scene.GetTotalObjectCount(), 6u);

    DeleteGameObjectCommand command(&scene, target.get());
    command.Execute();
    EXPECT_EQ(scene.GetTotalObjectCount(), 3u);
    EXPECT_EQ(parent->GetChildren().size(), 2u);
    EXPECT_EQ(scene.FindByEntityId(targetId), nullptr);
    EXPECT_EQ(scene.FindByEntityId(childId), nullptr);
    EXPECT_EQ(scene.FindByEntityId(grandId), nullptr);

    command.Undo();
    EXPECT_EQ(scene.GetTotalObjectCount(), 6u);
    GameObject* restored = scene.FindByEntityId(targetId);
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(restored->GetName(), "Target");
    EXPECT_FALSE(restored->IsActive());
    EXPECT_EQ(restored->GetLayer(), 7u);
    EXPECT_FLOAT_EQ(restored->GetTransform().GetPosition().x, 1.0f);
    EXPECT_FLOAT_EQ(restored->GetTransform().GetPosition().y, 2.0f);
    EXPECT_FLOAT_EQ(restored->GetTransform().GetPosition().z, 3.0f);
    EXPECT_FLOAT_EQ(restored->GetTransform().GetScale().x, 2.0f);
    EXPECT_FLOAT_EQ(restored->GetTransform().GetScale().y, 3.0f);
    EXPECT_FLOAT_EQ(restored->GetTransform().GetScale().z, 4.0f);
    ASSERT_EQ(parent->GetChildren().size(), 3u);
    EXPECT_EQ(parent->GetChildren()[0]->GetName(), "First");
    EXPECT_EQ(parent->GetChildren()[1].get(), restored);
    EXPECT_EQ(parent->GetChildren()[2]->GetName(), "Last");

    ASSERT_EQ(restored->GetChildren().size(), 1u);
    GameObject* restoredChild = restored->GetChildren()[0].get();
    EXPECT_EQ(restoredChild->GetName(), "TargetChild");
    EXPECT_EQ(restoredChild->GetSceneEntityId(), childId);
    EXPECT_FLOAT_EQ(restoredChild->GetTransform().GetPosition().x, 4.0f);
    EXPECT_FLOAT_EQ(restoredChild->GetTransform().GetPosition().y, 5.0f);
    EXPECT_FLOAT_EQ(restoredChild->GetTransform().GetPosition().z, 6.0f);
    auto* restoredChildCamera =
        restoredChild->GetComponent<CameraComponent>();
    ASSERT_NE(restoredChildCamera, nullptr);
    EXPECT_FLOAT_EQ(restoredChildCamera->GetZoom(), 2.5f);
    EXPECT_EQ(restoredChildCamera->GetViewport(), "child-view");
    EXPECT_FALSE(restoredChildCamera->IsEnabled());

    ASSERT_EQ(restoredChild->GetChildren().size(), 1u);
    GameObject* restoredGrand = restoredChild->GetChildren()[0].get();
    EXPECT_EQ(restoredGrand->GetName(), "TargetGrand");
    EXPECT_EQ(restoredGrand->GetSceneEntityId(), grandId);
    EXPECT_EQ(restoredGrand->GetLayer(), 9u);
    auto* restoredGrandCamera =
        restoredGrand->GetComponent<CameraComponent>();
    ASSERT_NE(restoredGrandCamera, nullptr);
    EXPECT_FLOAT_EQ(restoredGrandCamera->GetZoom(), 3.5f);
    EXPECT_EQ(restoredGrandCamera->GetViewport(), "grand-view");
    EXPECT_TRUE(restoredGrandCamera->IsEnabled());

    command.Execute();
    EXPECT_EQ(scene.GetTotalObjectCount(), 3u);
    EXPECT_EQ(parent->GetChildren().size(), 2u);
    EXPECT_EQ(scene.FindByEntityId(targetId), nullptr);

    command.Undo();
    EXPECT_EQ(scene.GetTotalObjectCount(), 6u);
    ASSERT_EQ(parent->GetChildren().size(), 3u);
    EXPECT_EQ(parent->GetChildren()[1]->GetName(), "Target");
    ASSERT_EQ(parent->GetChildren()[1]->GetChildren().size(), 1u);
    EXPECT_EQ(parent->GetChildren()[1]->GetChildren()[0]->GetName(),
              "TargetChild");
}

TEST(SceneHierarchyPanel, DeleteSelectedObjectsGroupsUndoAndFailsClosedOnLocks) {
    using namespace Engine;
    Scene scene;
    auto root = std::make_shared<GameObject>("Root");
    auto rootChild = std::make_shared<GameObject>("RootChild");
    root->AddChild(rootChild);
    auto sibling = std::make_shared<GameObject>("Sibling");
    auto third = std::make_shared<GameObject>("Third");
    auto thirdChild = std::make_shared<GameObject>("ThirdChild");
    third->AddChild(thirdChild);
    scene.AddObject(root);
    scene.AddObject(sibling);
    scene.AddObject(third);
    ASSERT_EQ(scene.GetTotalObjectCount(), 5u);

    const uint32 rootId = root->GetID();
    const uint32 childId = rootChild->GetID();
    const uint32 siblingId = sibling->GetID();

    UndoStack stack;
    SceneHierarchyPanel panel(&scene);
    panel.SetUndoStack(&stack);
    EXPECT_FALSE(panel.DeleteSelectedObjects());

    panel.SetSelected(root.get());
    panel.ToggleObjectSelection(sibling.get());
    ASSERT_EQ(panel.GetSelectedObjects().size(), 2u);
    ASSERT_TRUE(panel.SetObjectLocked(rootChild.get(), true));
    EXPECT_FALSE(panel.DeleteSelectedObjects());
    EXPECT_NE(scene.FindByID(rootId), nullptr);
    EXPECT_NE(scene.FindByID(childId), nullptr);
    EXPECT_NE(scene.FindByID(siblingId), nullptr);
    EXPECT_EQ(stack.GetUndoCount(), 0u);
    ASSERT_EQ(panel.GetSelectedObjects().size(), 2u);
    ASSERT_TRUE(panel.SetObjectLocked(rootChild.get(), false));

    // Nested selection collapses to top-most roots and deletes as one group.
    panel.ToggleObjectSelection(rootChild.get());
    ASSERT_EQ(panel.GetSelectedObjects().size(), 3u);
    EXPECT_TRUE(panel.DeleteSelectedObjects());
    EXPECT_EQ(scene.GetTotalObjectCount(), 2u);
    EXPECT_EQ(scene.FindByID(rootId), nullptr);
    EXPECT_EQ(scene.FindByID(childId), nullptr);
    EXPECT_EQ(scene.FindByID(siblingId), nullptr);
    EXPECT_TRUE(panel.GetSelectedObjects().empty());
    EXPECT_EQ(stack.GetUndoCount(), 1u);
    EXPECT_EQ(stack.GetUndoDescription(), "Delete Selected");

    ASSERT_TRUE(stack.Undo());
    EXPECT_EQ(scene.GetTotalObjectCount(), 5u);
    ASSERT_EQ(scene.GetObjects().size(), 3u);
    EXPECT_EQ(scene.GetObjects()[0]->GetName(), "Root");
    EXPECT_EQ(scene.GetObjects()[1]->GetName(), "Sibling");
    EXPECT_EQ(scene.GetObjects()[2]->GetName(), "Third");
    ASSERT_EQ(scene.GetObjects()[0]->GetChildren().size(), 1u);
    EXPECT_EQ(scene.GetObjects()[0]->GetChildren()[0]->GetName(),
              "RootChild");

    ASSERT_TRUE(stack.Redo());
    EXPECT_EQ(scene.GetTotalObjectCount(), 2u);
    EXPECT_EQ(scene.FindByID(rootId), nullptr);
    ASSERT_TRUE(stack.Undo());
    EXPECT_EQ(scene.GetTotalObjectCount(), 5u);
    ASSERT_EQ(scene.GetObjects().size(), 3u);
    EXPECT_EQ(scene.GetObjects()[0]->GetName(), "Root");
    EXPECT_EQ(scene.GetObjects()[1]->GetName(), "Sibling");
    EXPECT_EQ(scene.GetObjects()[2]->GetName(), "Third");
}

TEST(SceneHierarchyPanel, DragReparentRecordsUndoableHierarchyMove) {
    using namespace Engine;
    Scene scene;
    auto rootA = std::make_shared<GameObject>("RootA");
    auto rootB = std::make_shared<GameObject>("RootB");
    auto first = std::make_shared<GameObject>("First");
    auto moving = std::make_shared<GameObject>("Moving");
    rootA->AddChild(first);
    rootA->AddChild(moving);
    scene.AddObject(rootA);
    scene.AddObject(rootB);
    ASSERT_EQ(scene.GetTotalObjectCount(), 4u);

    UndoStack stack;
    SceneHierarchyPanel panel(&scene);
    panel.SetUndoStack(&stack);
    const uint64 movingId = moving->GetSceneEntityId();
    ASSERT_NE(movingId, 0u);

    // Reparent RootA/Moving under RootB.
    ASSERT_TRUE(panel.Reparent(moving.get(), rootB.get(), 0));
    EXPECT_EQ(rootA->GetChildren().size(), 1u);
    ASSERT_EQ(rootB->GetChildren().size(), 1u);
    EXPECT_EQ(rootB->GetChildren()[0]->GetName(), "Moving");
    EXPECT_EQ(scene.GetTotalObjectCount(), 4u);
    EXPECT_EQ(stack.GetUndoCount(), 1u);
    EXPECT_EQ(stack.GetUndoDescription(), "Reparent Object");

    // No-op reparent must not record another command.
    EXPECT_TRUE(panel.Reparent(moving.get(), rootB.get(), 0));
    EXPECT_EQ(stack.GetUndoCount(), 1u);

    ASSERT_TRUE(stack.Undo());
    EXPECT_EQ(rootA->GetChildren().size(), 2u);
    EXPECT_EQ(rootA->GetChildren()[0]->GetName(), "First");
    EXPECT_EQ(rootA->GetChildren()[1]->GetName(), "Moving");
    EXPECT_TRUE(rootB->GetChildren().empty());
    EXPECT_EQ(scene.FindByEntityId(movingId), moving.get());

    ASSERT_TRUE(stack.Redo());
    EXPECT_EQ(rootA->GetChildren().size(), 1u);
    ASSERT_EQ(rootB->GetChildren().size(), 1u);
    EXPECT_EQ(rootB->GetChildren()[0]->GetName(), "Moving");

    // Moving back to the scene root is undoable too.
    ASSERT_TRUE(panel.Reparent(moving.get(), nullptr, -1));
    EXPECT_EQ(rootB->GetChildren().size(), 0u);
    ASSERT_EQ(scene.GetObjects().size(), 3u);
    EXPECT_EQ(scene.GetObjects()[2]->GetName(), "Moving");
    ASSERT_TRUE(stack.Undo());
    ASSERT_EQ(rootB->GetChildren().size(), 1u);
    EXPECT_EQ(rootB->GetChildren()[0]->GetName(), "Moving");

    // Sibling reorder within the same parent is undoable.
    auto trailing = std::make_shared<GameObject>("Trailing");
    rootB->AddChild(trailing);
    ASSERT_EQ(rootB->GetChildren().size(), 2u);
    ASSERT_EQ(trailing->GetSceneEntityId(), 0u);
    // Direct AddChild is not scene-registered: Reparent must fail closed.
    EXPECT_FALSE(panel.Reparent(trailing.get(), rootB.get(), 0));
    rootB->RemoveChild(trailing.get());
    ASSERT_EQ(rootB->GetChildren().size(), 1u);
    rootB->AddChild(trailing);
    // Reparent proper scene-registered siblings via the scene API.
    ASSERT_TRUE(scene.AddEntity(trailing, rootB->GetSceneEntityId()));
    ASSERT_EQ(rootB->GetChildren().size(), 2u);
    const size_t undoBeforeReorder = stack.GetUndoCount();
    EXPECT_TRUE(panel.Reparent(trailing.get(), rootB.get(), 0));
    EXPECT_EQ(rootB->GetChildren()[0]->GetName(), "Trailing");
    EXPECT_EQ(stack.GetUndoCount(), undoBeforeReorder + 1u);
    ASSERT_TRUE(stack.Undo());
    ASSERT_EQ(rootB->GetChildren().size(), 2u);
    EXPECT_EQ(rootB->GetChildren()[0]->GetName(), "Moving");
    EXPECT_EQ(rootB->GetChildren()[1]->GetName(), "Trailing");
}

// ═══════════════════════════════════════════════════════════════
// 9.591 场景面板联动：纯逻辑解析 / 大纲隐藏隔离 / 选中监听
// ═══════════════════════════════════════════════════════════════

TEST(EditorScenePanelLinkTools, ValidatesNamesAndTags) {
    namespace L = Engine::EditorScenePanelLink;
    EXPECT_EQ(L::TrimName("  Alpha Beta  "), "Alpha Beta");
    EXPECT_TRUE(L::TrimName("").empty());
    EXPECT_TRUE(L::TrimName("\t\n").empty());

    EXPECT_TRUE(L::IsUsableName("Scene"));
    EXPECT_FALSE(L::IsUsableName(""));
    EXPECT_FALSE(L::IsUsableName("   "));
    EXPECT_FALSE(L::IsUsableName(std::string(300, 'a')));
    EXPECT_FALSE(L::IsUsableName("bad\nname"));
    EXPECT_TRUE(L::IsUsableName(std::string(255, 'a')));

    EXPECT_EQ(std::string(L::SelectionSourceTag(Engine::SceneSelectionSource::Hierarchy)),
              "Hierarchy");
    EXPECT_EQ(std::string(L::SelectionSourceTag(Engine::SceneSelectionSource::Viewer)),
              "Viewer");
    EXPECT_EQ(std::string(L::SelectionSourceTag(Engine::SceneSelectionSource::Manager)),
              "Manager");
    EXPECT_EQ(std::string(L::SelectionSourceTag(Engine::SceneSelectionSource::External)),
              "External");

    EXPECT_EQ(std::string(L::HighlightActionTag(L::HighlightAction::None)), "None");
    EXPECT_EQ(std::string(L::HighlightActionTag(L::HighlightAction::ClearHighlights)),
              "ClearHighlights");
    EXPECT_EQ(std::string(L::HighlightActionTag(L::HighlightAction::HighlightScene)),
              "HighlightScene");
    EXPECT_EQ(std::string(L::HighlightActionTag(L::HighlightAction::HighlightGroup)),
              "HighlightGroup");
}

TEST(EditorScenePanelLinkTools, ResolvesHighlightActionsFailClosedPerSource) {
    using namespace Engine;
    namespace L = Engine::EditorScenePanelLink;

    auto hasGroup = [](const std::string& name) { return name == "Alpha"; };
    auto hasScene = [](const std::string& name) { return name == "Alpha_Main"; };
    auto resolve = [&](const std::string& scene, SceneSelectionSource source) {
        SceneSelectionEvent event;
        event.sceneName = scene;
        event.source = source;
        return L::ResolveHighlightRequest(event, hasGroup, hasScene);
    };

    // Manager：组优先，其次场景，未知名称清空。
    auto managerGroup = resolve("Alpha", SceneSelectionSource::Manager);
    EXPECT_TRUE(managerGroup.action == L::HighlightAction::HighlightGroup);
    EXPECT_EQ(managerGroup.target, "Alpha");
    auto managerScene = resolve("Alpha_Main", SceneSelectionSource::Manager);
    EXPECT_TRUE(managerScene.action == L::HighlightAction::HighlightScene);
    EXPECT_EQ(managerScene.target, "Alpha_Main");
    EXPECT_TRUE(resolve("Nope", SceneSelectionSource::Manager).action ==
                L::HighlightAction::ClearHighlights);
    EXPECT_TRUE(resolve("", SceneSelectionSource::Manager).action ==
                L::HighlightAction::ClearHighlights);

    // Viewer：场景优先，其次组，未知清空。
    auto viewerScene = resolve("Alpha_Main", SceneSelectionSource::Viewer);
    EXPECT_TRUE(viewerScene.action == L::HighlightAction::HighlightScene);
    auto viewerGroup = resolve("Alpha", SceneSelectionSource::Viewer);
    EXPECT_TRUE(viewerGroup.action == L::HighlightAction::HighlightGroup);
    EXPECT_TRUE(resolve("Nope", SceneSelectionSource::Viewer).action ==
                L::HighlightAction::ClearHighlights);

    // External：未知名称保持现状（不改动用户已有高亮）。
    EXPECT_TRUE(resolve("Nope", SceneSelectionSource::External).action ==
                L::HighlightAction::None);
    EXPECT_TRUE(resolve("Alpha_Main", SceneSelectionSource::External).action ==
                L::HighlightAction::HighlightScene);

    // Hierarchy：未知名称保持现状，命中场景则高亮该场景。
    EXPECT_TRUE(resolve("Nope", SceneSelectionSource::Hierarchy).action ==
                L::HighlightAction::None);
    EXPECT_TRUE(resolve("", SceneSelectionSource::Hierarchy).action ==
                L::HighlightAction::None);
    EXPECT_TRUE(resolve("Alpha_Main", SceneSelectionSource::Hierarchy).action ==
                L::HighlightAction::HighlightScene);

    // 名称两端空白会被裁剪后再判定。
    auto padded = resolve("  Alpha  ", SceneSelectionSource::Manager);
    EXPECT_TRUE(padded.action == L::HighlightAction::HighlightGroup);
    EXPECT_EQ(padded.target, "Alpha");

    // 空谓词：全部解析为未知，不产生副作用。
    EXPECT_TRUE(L::ResolveHighlightRequest(SceneSelectionEvent{},
                                           L::NamePredicate{},
                                           L::NamePredicate{})
                    .action == L::HighlightAction::ClearHighlights);

    SceneSelectionEvent objectEvent;
    objectEvent.source = SceneSelectionSource::External;
    objectEvent.objectName = "Cube";
    EXPECT_TRUE(L::WantsObjectSelection(objectEvent));
    objectEvent.source = SceneSelectionSource::Hierarchy;
    EXPECT_FALSE(L::WantsObjectSelection(objectEvent));
    objectEvent.source = SceneSelectionSource::External;
    objectEvent.objectName = "   ";
    EXPECT_FALSE(L::WantsObjectSelection(objectEvent));

    SceneSelectionEvent focusEvent;
    focusEvent.sceneName = "Alpha_Main";
    focusEvent.source = SceneSelectionSource::Viewer;
    EXPECT_TRUE(L::WantsFocusOnScene(focusEvent));
    focusEvent.source = SceneSelectionSource::Hierarchy;
    EXPECT_FALSE(L::WantsFocusOnScene(focusEvent));
    focusEvent.source = SceneSelectionSource::Viewer;
    focusEvent.sceneName.clear();
    EXPECT_FALSE(L::WantsFocusOnScene(focusEvent));

    EXPECT_TRUE(L::IsSoloRequestValid("Alpha_Main", true));
    EXPECT_FALSE(L::IsSoloRequestValid("", true));
    EXPECT_FALSE(L::IsSoloRequestValid("   ", true));
    EXPECT_FALSE(L::IsSoloRequestValid("Alpha_Main", false));

    SceneSelectionEvent summaryEvent;
    summaryEvent.source = SceneSelectionSource::External;
    summaryEvent.sceneName = " Alpha_Main ";
    summaryEvent.objectName = "Cube";
    summaryEvent.objectId = 7;
    EXPECT_EQ(L::FormatSelectionSummary(summaryEvent),
              "[External] scene='Alpha_Main' object='Cube' id=7");
    EXPECT_EQ(L::FormatHighlightRequest(padded), "HighlightGroup:'Alpha'");
    EXPECT_EQ(L::FormatHighlightRequest(resolve("Nope", SceneSelectionSource::External)),
              "None");
}

TEST(SceneHierarchyPanel, HiddenSubtreesArePrunedFromRowsAndRestorable) {
    using namespace Engine;
    Scene scene("HiddenScene");
    auto root = std::make_shared<GameObject>("Root");
    auto child = std::make_shared<GameObject>("Child");
    auto leaf = std::make_shared<GameObject>("Leaf");
    auto other = std::make_shared<GameObject>("Other");
    root->AddChild(child);
    child->AddChild(leaf);
    scene.AddObject(root);
    scene.AddObject(other);

    SceneHierarchyPanel panel(&scene);
    panel.RebuildFlatRows();
    ASSERT_EQ(panel.GetFlatRows().size(), 2u);   // 折叠状态：只有两个根

    ASSERT_TRUE(panel.SelectObjectByName("Leaf"));
    EXPECT_EQ(panel.GetSelected(), leaf.get());
    panel.RebuildFlatRows();
    ASSERT_EQ(panel.GetFlatRows().size(), 4u);   // 选中时自动展开祖先

    ASSERT_TRUE(panel.SetObjectHidden(child.get(), true));
    EXPECT_TRUE(panel.IsObjectHidden(child.get()));
    EXPECT_TRUE(panel.IsObjectHidden(leaf.get()));    // 祖先被隐藏 -> 整棵子树
    EXPECT_FALSE(panel.IsObjectHidden(root.get()));
    EXPECT_FALSE(panel.IsObjectHidden(other.get()));
    EXPECT_EQ(panel.GetHiddenObjectCount(), 1u);

    panel.RebuildFlatRows();
    ASSERT_EQ(panel.GetFlatRows().size(), 2u);
    for (const auto& row : panel.GetFlatRows())
        EXPECT_NE(row.Object, leaf.get());

    EXPECT_FALSE(panel.SetObjectHidden(nullptr, true));
    GameObject foreign("Foreign");
    EXPECT_FALSE(panel.SetObjectHidden(&foreign, true));
    EXPECT_EQ(panel.GetHiddenObjectCount(), 1u);

    panel.ClearHiddenObjects();
    EXPECT_EQ(panel.GetHiddenObjectCount(), 0u);
    panel.RebuildFlatRows();
    ASSERT_EQ(panel.GetFlatRows().size(), 4u);

    // 隐藏当前选中项会丢弃"看不见的选中"，但不动场景内容。
    ASSERT_TRUE(panel.SelectObjectByName("Leaf"));
    ASSERT_TRUE(panel.SetObjectHidden(leaf.get(), true));
    EXPECT_EQ(panel.GetSelected(), nullptr);
    panel.RebuildFlatRows();
    ASSERT_EQ(panel.GetFlatRows().size(), 3u);

    // 隐藏根节点会连坐整棵子树。
    ASSERT_TRUE(panel.SetObjectHidden(root.get(), true));
    panel.RebuildFlatRows();
    ASSERT_EQ(panel.GetFlatRows().size(), 1u);
    EXPECT_EQ(panel.GetFlatRows()[0].Object, other.get());

    // 按名定位必须让目标真正可见（解除自身与祖先的隐藏）。
    ASSERT_TRUE(panel.SelectObjectByName("leaf"));
    EXPECT_EQ(panel.GetSelected(), leaf.get());
    EXPECT_FALSE(panel.IsObjectHidden(leaf.get()));
    EXPECT_FALSE(panel.IsObjectHidden(root.get()));
    panel.RebuildFlatRows();
    ASSERT_EQ(panel.GetFlatRows().size(), 4u);
}

TEST(SceneHierarchyPanel, SelectObjectByNameExpandsAncestorsAndFailsClosed) {
    using namespace Engine;
    Scene scene("Lookup");
    auto lower = std::make_shared<GameObject>("cube");
    auto upper = std::make_shared<GameObject>("Cube");
    auto group = std::make_shared<GameObject>("Group");
    auto nested = std::make_shared<GameObject>("Target");
    group->AddChild(nested);
    scene.AddObject(lower);
    scene.AddObject(upper);
    scene.AddObject(group);

    SceneHierarchyPanel panel(&scene);
    EXPECT_FALSE(panel.SelectObjectByName(""));
    EXPECT_FALSE(panel.SelectObjectByName("missing"));
    EXPECT_EQ(panel.GetSelected(), nullptr);

    // 精确匹配优先于大小写不敏感匹配，且与遍历顺序无关。
    ASSERT_TRUE(panel.SelectObjectByName("Cube"));
    EXPECT_EQ(panel.GetSelected(), upper.get());
    ASSERT_TRUE(panel.SelectObjectByName("cube"));
    EXPECT_EQ(panel.GetSelected(), lower.get());

    ASSERT_TRUE(panel.SelectObjectByName("target"));
    EXPECT_EQ(panel.GetSelected(), nested.get());
    panel.RebuildFlatRows();
    ASSERT_EQ(panel.GetFlatRows().size(), 4u);
    EXPECT_EQ(panel.GetFlatRows()[3].Object, nested.get());
    EXPECT_EQ(panel.GetFlatRows()[3].Depth, 1);

    // 找不到时保留既有选中（Fail-Closed）。
    EXPECT_FALSE(panel.SelectObjectByName("Ghost"));
    EXPECT_EQ(panel.GetSelected(), nested.get());
}

TEST(SceneHierarchyPanel, SelectionListenersNotifyUnsubscribeAndSurviveRemoval) {
    using namespace Engine;
    Scene scene("Listeners");
    auto root = std::make_shared<GameObject>("Root");
    auto child = std::make_shared<GameObject>("Child");
    scene.AddObject(root);
    scene.AddObject(child);

    SceneHierarchyPanel panel(&scene);
    EXPECT_EQ(panel.AddSelectionListener(nullptr), 0u);

    std::vector<GameObject*> seen;
    const uint32 first = panel.AddSelectionListener(
        [&](GameObject* obj) { seen.push_back(obj); });
    uint32 second = 0;
    second = panel.AddSelectionListener([&](GameObject* obj) {
        seen.push_back(obj);
        // 回调内注销自己：通知必须基于快照，不能边遍历边改容器。
        EXPECT_TRUE(panel.RemoveSelectionListener(second));
    });
    EXPECT_NE(first, 0u);
    EXPECT_NE(second, 0u);
    EXPECT_NE(first, second);

    int singleSlot = 0;
    panel.SetSelectionCallback([&](GameObject*) { ++singleSlot; });

    panel.SetSelected(root.get());
    EXPECT_EQ(singleSlot, 1);           // 单槽回调不被监听列表取代
    ASSERT_EQ(seen.size(), 2u);
    EXPECT_EQ(seen[0], root.get());
    EXPECT_EQ(seen[1], root.get());

    seen.clear();
    panel.SetSelected(child.get());
    ASSERT_EQ(seen.size(), 1u);         // 第二个监听已注销
    EXPECT_EQ(seen[0], child.get());

    EXPECT_FALSE(panel.RemoveSelectionListener(second));
    EXPECT_FALSE(panel.RemoveSelectionListener(0));

    seen.clear();
    panel.ClearSelection();
    ASSERT_EQ(seen.size(), 1u);
    EXPECT_EQ(seen[0], nullptr);
    EXPECT_EQ(singleSlot, 3);
}

TEST(ScenePanelMediator, UnknownNamesNeverClobberHighlightsOrSelection) {
    using namespace Engine;
    SceneHierarchyPanel hierarchy;
    SceneViewerPanel viewer;
    ScenePanelMediator mediator;
    mediator.RegisterHierarchy(&hierarchy);
    mediator.RegisterViewer(&viewer);

    viewer.HighlightScene("Keep");

    SceneSelectionEvent external;
    external.source = SceneSelectionSource::External;
    external.sceneName = "Not_A_Scene";
    external.objectName = "Not_An_Object";
    mediator.OnSceneSelected(external);
    EXPECT_TRUE(viewer.IsSceneHighlighted("Keep"));
    EXPECT_EQ(hierarchy.GetSelected(), nullptr);

    // 层级选中既不能清掉高亮，也不能被反向回灌成再选中。
    SceneSelectionEvent hierarchyEvent;
    hierarchyEvent.source = SceneSelectionSource::Hierarchy;
    mediator.OnSceneSelected(hierarchyEvent);
    EXPECT_TRUE(viewer.IsSceneHighlighted("Keep"));

    // 查看器取消选中（空名称）才清空高亮。
    SceneSelectionEvent deselect;
    deselect.source = SceneSelectionSource::Viewer;
    mediator.OnSceneSelected(deselect);
    EXPECT_FALSE(viewer.IsSceneHighlighted("Keep"));

    // 携带对象名的外部选中应反向定位大纲，且大小写不敏感。
    Scene scene("Sync");
    auto root = std::make_shared<GameObject>("Root");
    auto cube = std::make_shared<GameObject>("Cube");
    root->AddChild(cube);
    scene.AddObject(root);
    hierarchy.SetScene(&scene);

    SceneSelectionEvent pick;
    pick.source = SceneSelectionSource::External;
    pick.sceneName = "Sync";
    pick.objectName = "cube";
    pick.objectId = cube->GetID();
    mediator.OnSceneSelected(pick);
    EXPECT_EQ(hierarchy.GetSelected(), cube.get());

    hierarchy.ClearSelection();
    SceneSelectionEvent echo;
    echo.source = SceneSelectionSource::Hierarchy;
    echo.objectName = "Root";
    mediator.OnSceneSelected(echo);
    EXPECT_EQ(hierarchy.GetSelected(), nullptr);
}

TEST(ScenePanel, RoutesHierarchySelectionThroughMediator) {
    using namespace Engine;
    Scene scene("Wired");
    auto cube = std::make_shared<GameObject>("Cube");
    scene.AddObject(cube);

    SceneHierarchyPanel hierarchy(&scene);
    SceneViewerPanel viewer;
    SceneManagerPanel manager;
    ScenePanel panel;

    std::vector<SceneSelectionEvent> events;
    panel.GetMediator().SetGlobalSelectionCallback(
        [&](const SceneSelectionEvent& event) { events.push_back(event); });
    panel.RegisterPanels(&hierarchy, &viewer, &manager);

    hierarchy.SetSelected(cube.get());
    ASSERT_EQ(events.size(), 1u);
    EXPECT_TRUE(events[0].source == SceneSelectionSource::Hierarchy);
    EXPECT_EQ(events[0].sceneName, "Wired");
    EXPECT_EQ(events[0].objectName, "Cube");
    EXPECT_EQ(events[0].objectId, cube->GetID());

    hierarchy.ClearSelection();
    ASSERT_EQ(events.size(), 2u);
    EXPECT_TRUE(events[1].objectName.empty());

    // 重复注册不得叠加转发（旧监听必须先注销）。
    panel.RegisterPanels(&hierarchy, &viewer, &manager);
    hierarchy.SetSelected(cube.get());
    EXPECT_EQ(events.size(), 3u);
}

// ═══════════════════════════════════════════════════════════════
// 9.592 多对象检视：多选归一化 / 混合值判定 / 变换偏移编辑
// ═══════════════════════════════════════════════════════════════

TEST(EditorInspectorTools, SanitizesMultiTargetsAndDetectsMixAndDeltas) {
    using namespace Engine;
    GameObject a("A");
    GameObject b("B");
    GameObject c("C");

    // 空指针与重复项被丢弃，顺序保持。
    auto list = SanitizeInspectorMultiTargets({&a, nullptr, &b, &a, &c, &b});
    ASSERT_EQ(list.size(), 3u);
    EXPECT_EQ(list[0], &a);
    EXPECT_EQ(list[1], &b);
    EXPECT_EQ(list[2], &c);

    EXPECT_TRUE(SanitizeInspectorMultiTargets({}).empty());
    EXPECT_TRUE(SanitizeInspectorMultiTargets({nullptr, nullptr}).empty());
    EXPECT_TRUE(SanitizeInspectorMultiTargets({&a, &b}, 0).empty());

    auto capped = SanitizeInspectorMultiTargets({&a, &b, &c}, 2);
    ASSERT_EQ(capped.size(), 2u);
    EXPECT_EQ(capped[0], &a);
    EXPECT_EQ(capped[1], &b);

    // 混合值判定：不足两个样本永不算混合；非有限值一律算混合。
    EXPECT_FALSE(IsMixedInspectorVec3({Vec3(1, 2, 3)}));
    EXPECT_FALSE(IsMixedInspectorVec3({Vec3(1, 2, 3), Vec3(1, 2, 3)}));
    EXPECT_TRUE(IsMixedInspectorVec3({Vec3(1, 2, 3), Vec3(1, 2, 3.5f)}));
    EXPECT_FALSE(IsMixedInspectorVec3({Vec3(1, 2, 3), Vec3(1, 2, 3.00001f)}, 1e-3f));
    EXPECT_TRUE(IsMixedInspectorVec3({Vec3(1, 2, 3), Vec3(1, 2, 3.00001f)}, 1e-6f));
    const float nan = std::numeric_limits<float>::quiet_NaN();
    EXPECT_TRUE(IsMixedInspectorVec3({Vec3(1, 2, 3), Vec3(nan, 2, 3)}));

    // 偏移应用：目标保留自身相对位置。
    Vec3 target(10.0f, 0.0f, 0.0f);
    EXPECT_TRUE(ApplyInspectorTransformDelta(Vec3(1, 0, 0), Vec3(4, 0, 0), target));
    EXPECT_FLOAT_EQ(target.x, 13.0f);
    EXPECT_FLOAT_EQ(target.y, 0.0f);
    EXPECT_FLOAT_EQ(target.z, 0.0f);

    // 非有限输入/结果失败关闭，目标保持原值。
    Vec3 guard(2.0f, 3.0f, 4.0f);
    EXPECT_FALSE(ApplyInspectorTransformDelta(Vec3(0, 0, 0), Vec3(nan, 0, 0), guard));
    EXPECT_FALSE(ApplyInspectorTransformDelta(Vec3(nan, 0, 0), Vec3(1, 0, 0), guard));
    EXPECT_FLOAT_EQ(guard.x, 2.0f);
    EXPECT_FLOAT_EQ(guard.y, 3.0f);
    EXPECT_FLOAT_EQ(guard.z, 4.0f);
}

TEST(InspectorPanel, MultiTargetSelectionIsSanitizedAndLockAware) {
    using namespace Engine;
    InspectorPanel panel;
    GameObject a("A");
    GameObject b("B");
    GameObject c("C");

    panel.SetMultiTarget({&a, nullptr, &b, &a});
    EXPECT_EQ(panel.GetMultiTargetCount(), 2u);
    ASSERT_EQ(panel.GetMultiTargets().size(), 2u);
    EXPECT_EQ(panel.GetMultiTargets()[0], &a);
    EXPECT_EQ(panel.GetMultiTargets()[1], &b);
    EXPECT_EQ(panel.GetTarget(), &a);
    EXPECT_TRUE(panel.IsMultiSelection());

    // 锁定：多选与清空都不生效。
    panel.SetLocked(true);
    panel.SetMultiTarget({&c});
    EXPECT_EQ(panel.GetMultiTargetCount(), 2u);
    panel.ClearMultiTarget();
    EXPECT_EQ(panel.GetMultiTargetCount(), 2u);
    panel.SetLocked(false);

    panel.ClearMultiTarget();
    EXPECT_EQ(panel.GetMultiTargetCount(), 0u);
    EXPECT_FALSE(panel.IsMultiSelection());
    // 清空多选后主目标保持，单对象编辑继续。
    EXPECT_EQ(panel.GetTarget(), &a);

    panel.SetMultiTarget({&b, &c});
    EXPECT_EQ(panel.GetTarget(), &b);
    // 单目标赋值清掉多选列表。
    panel.SetTarget(&c);
    EXPECT_EQ(panel.GetMultiTargetCount(), 0u);
    EXPECT_EQ(panel.GetTarget(), &c);

    // 截断上限。
    std::vector<GameObject*> many;
    many.push_back(&a);
    many.push_back(&b);
    many.push_back(&c);
    panel.SetMultiTarget(many);
    EXPECT_EQ(panel.GetMultiTargetCount(), 3u);
    EXPECT_LE(panel.GetMultiTargetCount(), kInspectorMaxMultiTargets);
}

TEST(InspectorPanel, ApplyMultiTransformDeltaOffsetsTargetsAndRecordsUndo) {
    using namespace Engine;
    std::string previousScene = UndoManager::Get().GetActiveScene();
    UndoManager::Get().SetActiveScene("");
    struct UndoReset {
        std::string previousScene;
        ~UndoReset() {
            UndoManager::Get().SetObjectResolver(nullptr);
            UndoManager::Get().GetGlobalStack().Clear();
            UndoManager::Get().SetActiveScene(previousScene);
        }
    } reset{previousScene};
    UndoManager::Get().GetGlobalStack().Clear();

    GameObject a("A");
    GameObject b("B");
    GameObject c("C");
    a.GetTransform().SetPosition(0.0f, 0.0f, 0.0f);
    b.GetTransform().SetPosition(5.0f, 1.0f, 0.0f);
    c.GetTransform().SetPosition(-2.0f, 3.0f, 1.0f);
    UndoManager::Get().SetObjectResolver([&](uint64 id) -> GameObject* {
        if (id == a.GetID()) return &a;
        if (id == b.GetID()) return &b;
        if (id == c.GetID()) return &c;
        return nullptr;
    });

    InspectorPanel panel;
    panel.SetMultiTarget({&a, &b, &c});

    // 主目标已由控件写成 after；余项按 (before → after) 偏移。
    const int changed = panel.ApplyMultiTransformDelta(
        TransformEditField::Position, &a, Vec3(1.0f, 0.0f, 0.0f),
        Vec3(3.0f, 0.0f, 0.0f));
    EXPECT_EQ(changed, 2);
    EXPECT_FLOAT_EQ(b.GetTransform().GetPosition().x, 7.0f);
    EXPECT_FLOAT_EQ(b.GetTransform().GetPosition().y, 1.0f);
    EXPECT_FLOAT_EQ(c.GetTransform().GetPosition().x, 0.0f);
    EXPECT_FLOAT_EQ(c.GetTransform().GetPosition().z, 1.0f);

    auto& stack = UndoManager::Get().GetGlobalStack();
    ASSERT_EQ(stack.GetUndoCount(), 2u);
    ASSERT_TRUE(stack.Undo());
    EXPECT_FLOAT_EQ(c.GetTransform().GetPosition().x, -2.0f);
    ASSERT_TRUE(stack.Undo());
    EXPECT_FLOAT_EQ(b.GetTransform().GetPosition().x, 5.0f);

    // 零偏移不产生命令。
    EXPECT_EQ(panel.ApplyMultiTransformDelta(
                  TransformEditField::Position, &a, Vec3(1, 1, 1),
                  Vec3(1, 1, 1)),
              0);
    EXPECT_EQ(stack.GetUndoCount(), 0u);

    // 锁定 / 主目标不在列表 / 非有限值 → 失败关闭。
    panel.SetLocked(true);
    EXPECT_EQ(panel.ApplyMultiTransformDelta(
                  TransformEditField::Position, &a, Vec3(0, 0, 0),
                  Vec3(1, 0, 0)),
              0);
    panel.SetLocked(false);
    GameObject outside("Outside");
    EXPECT_EQ(panel.ApplyMultiTransformDelta(
                  TransformEditField::Position, &outside, Vec3(0, 0, 0),
                  Vec3(1, 0, 0)),
              0);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    EXPECT_EQ(panel.ApplyMultiTransformDelta(
                  TransformEditField::Position, &a, Vec3(0, 0, 0),
                  Vec3(nan, 0, 0)),
              0);
    EXPECT_FLOAT_EQ(b.GetTransform().GetPosition().x, 5.0f);
    EXPECT_EQ(stack.GetUndoCount(), 0u);

    // 旋转/缩放走同一偏移路径。
    b.GetTransform().SetScale(Vec3(1.0f, 1.0f, 1.0f));
    c.GetTransform().SetScale(Vec3(2.0f, 2.0f, 2.0f));
    EXPECT_EQ(panel.ApplyMultiTransformDelta(TransformEditField::Scale, &a,
                                            Vec3(1, 1, 1), Vec3(1, 2, 1)),
              2);
    EXPECT_FLOAT_EQ(b.GetTransform().GetScale().y, 2.0f);
    EXPECT_FLOAT_EQ(c.GetTransform().GetScale().y, 3.0f);
    EXPECT_FLOAT_EQ(c.GetTransform().GetScale().x, 2.0f);
}

TEST(EditorProfilerTools, BuildsFlameGraphRowsAndClassifiesFrameBudgets) {
    using namespace Engine;

    Debug::FrameSample frameA;
    frameA.frameIndex = 10;
    frameA.frameTimeMs = 12.0;
    frameA.cpuSamples.push_back({"Update", 0.0, 2.0, 1, 0});
    frameA.cpuSamples.push_back({"Render", 2.0, 5.0, 1, 0});
    frameA.cpuSamples.push_back({"Cull", 2.0, 1.5, 1, 1});

    Debug::FrameSample frameB;
    frameB.frameIndex = 11;
    frameB.frameTimeMs = 40.0;
    frameB.cpuSamples.push_back({"Render", 0.0, 4.0, 1, 0});
    frameB.cpuSamples.push_back({"Cull", 0.0, 0.5, 1, 1});
    frameB.cpuSamples.push_back({"Deep", 0.0, 1.0, 1, 20});
    frameB.cpuSamples.push_back({"", 0.0, 9.0, 1, 0});
    frameB.cpuSamples.push_back(
        {"Bad", 0.0, std::numeric_limits<double>::quiet_NaN(), 1, 0});

    std::vector<const Debug::FrameSample*> frames = {&frameA, nullptr, &frameB};
    const auto graph = BuildEditorProfilerFlameGraph(frames);
    EXPECT_EQ(graph.frameCount, 2u);
    EXPECT_EQ(graph.sampleCount, 7u);
    EXPECT_EQ(graph.maxDepth, 7u);
    EXPECT_DOUBLE_EQ(graph.rootTotalMs, 11.0);

    auto findNode = [&graph](const std::string& name,
                             uint32 depth) -> const EditorProfilerFlameNode* {
        for (const auto& node : graph.nodes) {
            if (node.name == name && node.depth == depth) return &node;
        }
        return nullptr;
    };

    const auto* render = findNode("Render", 0);
    ASSERT_NE(render, nullptr);
    EXPECT_DOUBLE_EQ(render->totalMs, 9.0);
    EXPECT_DOUBLE_EQ(render->maxMs, 5.0);
    EXPECT_EQ(render->occurrences, 2u);

    const auto* cull = findNode("Cull", 1);
    ASSERT_NE(cull, nullptr);
    EXPECT_DOUBLE_EQ(cull->totalMs, 2.0);
    EXPECT_EQ(cull->occurrences, 2u);

    // 非有限 elapsed 归一为 0，但仍计入样本。
    const auto* bad = findNode("Bad", 0);
    ASSERT_NE(bad, nullptr);
    EXPECT_DOUBLE_EQ(bad->totalMs, 0.0);

    // 超出 maxDepth 的深度折叠到最深行。
    const auto* deep = findNode("Deep", 7);
    ASSERT_NE(deep, nullptr);
    EXPECT_EQ(findNode("Deep", 20), nullptr);

    // 空名称不入图。
    EXPECT_EQ(findNode("", 0), nullptr);

    // 行内按总耗时降序，同深度顺序确定。
    ASSERT_GE(graph.nodes.size(), 3u);
    EXPECT_EQ(graph.nodes[0].name, "Render");
    EXPECT_EQ(graph.nodes[0].depth, 0u);
    EXPECT_EQ(graph.nodes[1].name, "Update");
    EXPECT_EQ(graph.nodes[1].depth, 0u);
    EXPECT_EQ(graph.nodes[2].name, "Bad");
    EXPECT_EQ(graph.nodes[2].depth, 0u);
    for (size_t i = 1; i < graph.nodes.size(); ++i) {
        EXPECT_LE(graph.nodes[i - 1].depth, graph.nodes[i].depth);
    }

    // 深度上限收紧后折叠目标行随之改变。
    const auto shallow = BuildEditorProfilerFlameGraph(frames, 2);
    EXPECT_EQ(shallow.maxDepth, 1u);
    for (const auto& node : shallow.nodes) EXPECT_LE(node.depth, 1u);

    // 空输入 / 仅空帧不产生节点。
    const auto empty = BuildEditorProfilerFlameGraph({});
    EXPECT_EQ(empty.nodes.size(), 0u);
    EXPECT_EQ(empty.frameCount, 0u);
    EXPECT_EQ(empty.maxDepth, 0u);
    EXPECT_DOUBLE_EQ(empty.rootTotalMs, 0.0);
    const auto nullOnly = BuildEditorProfilerFlameGraph({nullptr});
    EXPECT_TRUE(nullOnly.nodes.empty());

    // 帧预算判定。
    EXPECT_TRUE(ClassifyEditorProfilerFrameVerdict(5.0) ==
                EditorProfilerFrameVerdict::Good);
    EXPECT_TRUE(ClassifyEditorProfilerFrameVerdict(16.67) ==
                EditorProfilerFrameVerdict::Good);
    EXPECT_TRUE(ClassifyEditorProfilerFrameVerdict(20.0) ==
                EditorProfilerFrameVerdict::Warning);
    EXPECT_TRUE(ClassifyEditorProfilerFrameVerdict(33.33) ==
                EditorProfilerFrameVerdict::Warning);
    EXPECT_TRUE(ClassifyEditorProfilerFrameVerdict(40.0) ==
                EditorProfilerFrameVerdict::OverBudget);
    EXPECT_TRUE(ClassifyEditorProfilerFrameVerdict(-1.0) ==
                EditorProfilerFrameVerdict::Unknown);
    EXPECT_TRUE(ClassifyEditorProfilerFrameVerdict(
                    std::numeric_limits<double>::quiet_NaN()) ==
                EditorProfilerFrameVerdict::Unknown);
    // 阈值倒置或非正时不得误判为健康帧。
    EXPECT_TRUE(ClassifyEditorProfilerFrameVerdict(5.0, 40.0, 16.0) ==
                EditorProfilerFrameVerdict::Unknown);
    EXPECT_TRUE(ClassifyEditorProfilerFrameVerdict(5.0, 0.0, 33.33) ==
                EditorProfilerFrameVerdict::Unknown);
    EXPECT_FALSE(IsValidEditorProfilerBudgetRange(33.33, 16.67));

    EXPECT_STREQ(EditorProfilerFrameVerdictLabel(
                     EditorProfilerFrameVerdict::Good),
                 "On Budget");
    EXPECT_STREQ(EditorProfilerFrameVerdictLabel(
                     EditorProfilerFrameVerdict::OverBudget),
                 "Below 30 FPS");
    EXPECT_STREQ(EditorProfilerFrameVerdictLabel(
                     EditorProfilerFrameVerdict::Unknown),
                 "Unknown");

    // 模块索引钳制。
    EXPECT_EQ(ClampEditorProfilerModuleIndex(-3, 4), 0);
    EXPECT_EQ(ClampEditorProfilerModuleIndex(0, 4), 0);
    EXPECT_EQ(ClampEditorProfilerModuleIndex(2, 4), 2);
    EXPECT_EQ(ClampEditorProfilerModuleIndex(3, 4), 3);
    EXPECT_EQ(ClampEditorProfilerModuleIndex(99, 4), 3);
    EXPECT_EQ(ClampEditorProfilerModuleIndex(2, 1), 0);
    EXPECT_EQ(ClampEditorProfilerModuleIndex(2, 0), 0);
}

TEST(ProfilerPanel, ClampsModuleSelectionAndTogglesFlameGraph) {
    using namespace Engine;
    ProfilerPanel panel;

    EXPECT_EQ(panel.GetSelectedModule(), 0);
    EXPECT_TRUE(panel.IsFlameGraphEnabled());
    EXPECT_EQ(ProfilerPanel::kModuleCount, 4);

    panel.SelectModule(2);
    EXPECT_EQ(panel.GetSelectedModule(), 2);
    panel.SelectModule(-5);
    EXPECT_EQ(panel.GetSelectedModule(), 0);
    panel.SelectModule(999);
    EXPECT_EQ(panel.GetSelectedModule(), ProfilerPanel::kModuleCount - 1);

    panel.SetFlameGraphEnabled(false);
    EXPECT_FALSE(panel.IsFlameGraphEnabled());
    panel.ToggleFlameGraph();
    EXPECT_TRUE(panel.IsFlameGraphEnabled());

    EXPECT_TRUE(panel.IsVisible());
    panel.SetVisible(false);
    EXPECT_FALSE(panel.IsVisible());
    panel.ToggleVisibility();
    EXPECT_TRUE(panel.IsVisible());
}

TEST(EditorDockspaceLayoutTools, SplitsCanonicalZonesWithoutGapsOrOverlap) {
    using namespace Engine;

    const EditorDockspaceLayout layout =
        ComputeEditorDockspaceLayout(1000.0f, 400.0f, 0.25f, 0.25f, 0.2f, 0.5f);
    EXPECT_TRUE(layout.valid);
    EXPECT_FLOAT_EQ(layout.bounds.width, 1000.0f);
    EXPECT_FLOAT_EQ(layout.bounds.height, 400.0f);

    // 区域枚举顺序即数组下标顺序，Find 依赖这一点。
    for (int i = 0; i < kEditorZoneCount; ++i) {
        EXPECT_EQ(layout.zones[i].zone, static_cast<EditorDockZone>(i));
    }

    const auto* bottom = layout.Find(EditorDockZone::Bottom);
    const auto* left = layout.Find(EditorDockZone::Left);
    const auto* center = layout.Find(EditorDockZone::Center);
    const auto* rightTop = layout.Find(EditorDockZone::RightTop);
    const auto* rightBottom = layout.Find(EditorDockZone::RightBottom);
    ASSERT_NE(bottom, nullptr);
    ASSERT_NE(left, nullptr);
    ASSERT_NE(center, nullptr);
    ASSERT_NE(rightTop, nullptr);
    ASSERT_NE(rightBottom, nullptr);

    // Bottom 先切满宽：400 × 0.25 = 100，占据 y=300..400。
    EXPECT_FLOAT_EQ(bottom->x, 0.0f);
    EXPECT_FLOAT_EQ(bottom->y, 300.0f);
    EXPECT_FLOAT_EQ(bottom->width, 1000.0f);
    EXPECT_FLOAT_EQ(bottom->height, 100.0f);

    // Right 切走剩下的 25%：1000 × 0.25 = 250，起点 x=750。
    EXPECT_FLOAT_EQ(rightTop->x, 750.0f);
    EXPECT_FLOAT_EQ(rightTop->width, 250.0f);
    EXPECT_FLOAT_EQ(rightBottom->x, 750.0f);
    EXPECT_EQ(rightTop->y, 0.0f);
    EXPECT_FLOAT_EQ(rightTop->height, 150.0f);
    EXPECT_FLOAT_EQ(rightBottom->y, 150.0f);
    EXPECT_FLOAT_EQ(rightBottom->height, 150.0f);

    // Left 只对剩余宽度 750 取 20%：150；Center 拿余量 600。
    EXPECT_FLOAT_EQ(left->x, 0.0f);
    EXPECT_FLOAT_EQ(left->width, 150.0f);
    EXPECT_FLOAT_EQ(left->height, 300.0f);
    EXPECT_FLOAT_EQ(center->x, 150.0f);
    EXPECT_FLOAT_EQ(center->width, 600.0f);
    EXPECT_FLOAT_EQ(center->height, 300.0f);

    // 各区域必须彼此相邻：拼起来正好等于 bounds 面积。
    EXPECT_FLOAT_EQ(layout.CoveredArea(), layout.bounds.Area());
    EXPECT_FLOAT_EQ(left->x + left->width, center->x);
    EXPECT_FLOAT_EQ(center->x + center->width, rightTop->x);
    EXPECT_FLOAT_EQ(center->y + center->height, bottom->y);
    EXPECT_FLOAT_EQ(rightTop->y + rightTop->height, rightBottom->y);

    // 两两不得重叠（仅共享边界不算重叠）。
    for (int i = 0; i < kEditorZoneCount; ++i) {
        for (int j = i + 1; j < kEditorZoneCount; ++j) {
            EXPECT_FALSE(EditorDockspaceRectsOverlap(layout.zones[i].rect,
                                                    layout.zones[j].rect));
        }
    }
    EXPECT_FALSE(EditorDockspaceRectsOverlap(
        *left, EditorDockspaceRect{left->x + left->width, 0.0f, 5.0f, 5.0f}));
    EXPECT_FALSE(EditorDockspaceRectsOverlap(*left, EditorDockspaceRect{}));
    EXPECT_TRUE(EditorDockspaceRectsOverlap(
        *left, EditorDockspaceRect{left->width - 1.0f, 1.0f, 10.0f, 10.0f}));

    // 默认比例下同一切分仍需成立（与 EditorLayoutSpec 的真实常量绑定）。
    const EditorDockspaceLayout defaults =
        ComputeEditorDockspaceLayout(1600.0f, 900.0f);
    EXPECT_TRUE(defaults.valid);
    EXPECT_EQ(defaults.zones[0].zone, EditorDockZone::Left);
    EXPECT_NEAR(defaults.CoveredArea(), 1600.0f * 900.0f, 0.5f);
    EXPECT_NEAR(defaults.Find(EditorDockZone::Bottom)->height,
                900.0f * kLayoutBottomFraction, 0.01f);
}

TEST(EditorDockspaceLayoutTools, RejectsInvalidInputFailClosed) {
    using namespace Engine;

    const EditorDockspaceLayout zeroWidth = ComputeEditorDockspaceLayout(0.0f, 400.0f);
    EXPECT_FALSE(zeroWidth.valid);
    EXPECT_EQ(zeroWidth.Find(EditorDockZone::Center), nullptr);
    EXPECT_FLOAT_EQ(zeroWidth.CoveredArea(), 0.0f);
    for (int i = 0; i < kEditorZoneCount; ++i) EXPECT_TRUE(zeroWidth.zones[i].rect.IsEmpty());

    EXPECT_FALSE(ComputeEditorDockspaceLayout(-100.0f, 400.0f).valid);
    EXPECT_FALSE(ComputeEditorDockspaceLayout(1000.0f, 0.0f).valid);
    EXPECT_FALSE(ComputeEditorDockspaceLayout(
                     std::numeric_limits<float>::quiet_NaN(), 400.0f).valid);
    EXPECT_FALSE(ComputeEditorDockspaceLayout(
                     1000.0f, std::numeric_limits<float>::infinity()).valid);

    // 任一比例越界都要整体拒绝，而不是切出一个零面积区域。
    EXPECT_FALSE(ComputeEditorDockspaceLayout(1000.0f, 400.0f, 0.0f).valid);
    EXPECT_FALSE(ComputeEditorDockspaceLayout(1000.0f, 400.0f, 1.0f).valid);
    EXPECT_FALSE(ComputeEditorDockspaceLayout(1000.0f, 400.0f, -0.5f).valid);
    EXPECT_FALSE(ComputeEditorDockspaceLayout(
                     1000.0f, 400.0f, std::numeric_limits<float>::quiet_NaN()).valid);
    EXPECT_FALSE(ComputeEditorDockspaceLayout(1000.0f, 400.0f, 0.25f, 1.5f).valid);
    EXPECT_FALSE(ComputeEditorDockspaceLayout(1000.0f, 400.0f, 0.25f, 0.25f, 0.0f).valid);
    EXPECT_FALSE(ComputeEditorDockspaceLayout(1000.0f, 400.0f, 0.25f, 0.25f, 0.2f, 1.0f)
                     .valid);
    EXPECT_FALSE(ComputeEditorDockspaceLayout(
                     1000.0f, 400.0f, 0.25f, 0.25f, 0.2f, std::numeric_limits<float>::infinity())
                     .valid);

    // 极窄但合法的区域仍应算出正面积（不做人为下限，交由调用方判断可用性）。
    EXPECT_TRUE(IsValidEditorDockspaceExtent(1.0f, 1.0f));
    EXPECT_FALSE(IsValidEditorDockspaceExtent(0.0f, 1.0f));
    EXPECT_TRUE(IsValidEditorDockFraction(0.01f));
    EXPECT_FALSE(IsValidEditorDockFraction(0.0f));
    EXPECT_FALSE(IsValidEditorDockFraction(1.0f));

    // 越界枚举值钳制到 Center，避免数组越界写入。
    EXPECT_EQ(EditorDockZoneIndex(EditorDockZone::Left), 0);
    EXPECT_EQ(EditorDockZoneIndex(EditorDockZone::RightBottom), kEditorZoneCount - 1);
    EXPECT_EQ(EditorDockZoneIndex(static_cast<EditorDockZone>(200)),
              EditorDockZoneIndex(EditorDockZone::Center));

    // 标题解析：未登记/空/null 返回 false，且不写 out 参数。
    EditorDockZone zone = EditorDockZone::Center;
    EXPECT_TRUE(ResolveEditorDockZone("Inspector", &zone));
    EXPECT_EQ(zone, EditorDockZone::RightTop);
    EXPECT_TRUE(ResolveEditorDockZone("Viewport", &zone));
    EXPECT_EQ(zone, EditorDockZone::Center);
    EXPECT_TRUE(ResolveEditorDockZone("Console", nullptr));

    zone = EditorDockZone::Center;
    EXPECT_FALSE(ResolveEditorDockZone("No Such Window", &zone));
    EXPECT_EQ(zone, EditorDockZone::Center);
    EXPECT_FALSE(ResolveEditorDockZone("", &zone));
    EXPECT_FALSE(ResolveEditorDockZone(nullptr, &zone));

    // 登记表里每个窗口都应解析回自己声明的区域。
    for (size_t i = 0; i < kEditorDockEntryCount; ++i) {
        EditorDockZone resolved = EditorDockZone::Center;
        ASSERT_TRUE(ResolveEditorDockZone(kEditorDockEntries[i].WindowTitle, &resolved));
        EXPECT_EQ(resolved, kEditorDockEntries[i].Zone);
    }
}

TEST(DockspaceBuilder, StartsUnappliedAndExposesDockCount) {
    using namespace Engine;

    DockspaceBuilder builder;
    // 未 Begin() 之前既不能声称布局已建，也不能报告停靠了窗口。
    EXPECT_FALSE(builder.IsLayoutInitialized());
    EXPECT_FALSE(builder.IsLayoutApplied());
    EXPECT_EQ(builder.GetDockedWindowCount(), 0u);

    builder.ResetLayout();
    EXPECT_FALSE(builder.IsLayoutInitialized());
    EXPECT_EQ(builder.GetDockedWindowCount(), 0u);

    // 登记表中的每个标题都必须能落进合法区域下标，否则会被静默丢弃。
    for (size_t i = 0; i < kEditorDockEntryCount; ++i) {
        const int index = EditorDockZoneIndex(kEditorDockEntries[i].Zone);
        ASSERT_GE(index, 0);
        ASSERT_LT(index, kEditorZoneCount);
    }
}

TEST(EditorAnimationEditorTools, AuthoringParametersTransitionsAndPlaybackFailClosed) {
    using namespace Engine::Animation;

    EXPECT_STREQ(AnimParameterTypeName(AnimParameterType::Bool), "Bool");
    EXPECT_STREQ(AnimParameterTypeName(AnimParameterType::Float), "Float");
    EXPECT_TRUE(IsValidAnimParameterType(AnimParameterType::Bool));
    EXPECT_TRUE(IsValidAnimParameterType(AnimParameterType::Float));
    EXPECT_FALSE(IsValidAnimParameterType(static_cast<AnimParameterType>(77)));

    EXPECT_EQ(NormalizeAnimParameterBaseName(""), "Param");
    EXPECT_EQ(NormalizeAnimParameterBaseName("   "), "Param");
    EXPECT_EQ(NormalizeAnimParameterBaseName("\tSpeed "), "Speed");
    EXPECT_FLOAT_EQ(SanitizeAnimParameterFloat(2.5f), 2.5f);
    EXPECT_FLOAT_EQ(SanitizeAnimParameterFloat(
                        std::numeric_limits<float>::quiet_NaN(), -1.5f), -1.5f);
    EXPECT_FLOAT_EQ(SanitizeAnimParameterFloat(
                        std::numeric_limits<float>::infinity()), 0.0f);

    std::vector<AnimStateMachineParameter> params;
    EXPECT_EQ(AddAnimStateMachineParameter(params, AnimParameterType::Bool), 0);
    EXPECT_EQ(AddAnimStateMachineParameter(params, AnimParameterType::Bool), 1);
    EXPECT_EQ(AddAnimStateMachineParameter(params, AnimParameterType::Float), 2);
    EXPECT_EQ(AddAnimStateMachineParameter(params, AnimParameterType::Float), 3);
    EXPECT_EQ(AddAnimStateMachineParameter(params, static_cast<AnimParameterType>(9)), -1);
    ASSERT_EQ(params.size(), 4u);
    EXPECT_EQ(params[0].name, "Bool");
    EXPECT_EQ(params[1].name, "Bool_1");
    EXPECT_EQ(params[2].name, "Float");
    EXPECT_EQ(params[3].name, "Float_1");
    EXPECT_EQ(params[0].type, AnimParameterType::Bool);
    EXPECT_FALSE(params[0].boolValue);
    EXPECT_FLOAT_EQ(params[2].floatValue, 0.0f);

    EXPECT_EQ(FindAnimStateMachineParameter(params, "Bool_1"), 1);
    EXPECT_EQ(FindAnimStateMachineParameter(params, "Float_1"), 3);
    EXPECT_EQ(FindAnimStateMachineParameter(params, ""), -1);
    EXPECT_EQ(FindAnimStateMachineParameter(params, "Missing"), -1);

    EXPECT_FALSE(RemoveAnimStateMachineParameter(params, -1));
    EXPECT_FALSE(RemoveAnimStateMachineParameter(params, 4));
    EXPECT_TRUE(RemoveAnimStateMachineParameter(params, 1));
    ASSERT_EQ(params.size(), 3u);
    EXPECT_EQ(FindAnimStateMachineParameter(params, "Bool_1"), -1);
    EXPECT_EQ(AddAnimStateMachineParameter(params, AnimParameterType::Bool), 3);
    EXPECT_EQ(params[3].name, "Bool_1");
    EXPECT_EQ(MakeUniqueAnimParameterName("  Bool  ", params), "Bool_2");
    EXPECT_EQ(MakeUniqueAnimParameterName("", params), "Param");

    std::vector<AnimStateMachineTransition> transitions;
    size_t nodeCount = 4;
    EXPECT_TRUE(AddAnimStateMachineTransition(transitions, 0, 1, nodeCount, 0.15f));
    EXPECT_FALSE(AddAnimStateMachineTransition(transitions, 0, 1, nodeCount, 0.2f));
    EXPECT_FALSE(AddAnimStateMachineTransition(transitions, 1, 1, nodeCount));
    EXPECT_FALSE(AddAnimStateMachineTransition(transitions, -1, 2, nodeCount));
    EXPECT_FALSE(AddAnimStateMachineTransition(transitions, 0, 4, nodeCount));
    EXPECT_FALSE(AddAnimStateMachineTransition(
        transitions, 0, 2, nodeCount, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(AddAnimStateMachineTransition(transitions, 0, 2, nodeCount, -0.1f));
    EXPECT_TRUE(AddAnimStateMachineTransition(transitions, 1, 2, nodeCount, 0.0f));
    EXPECT_TRUE(AddAnimStateMachineTransition(transitions, 2, 3, nodeCount, 0.25f));
    EXPECT_TRUE(AddAnimStateMachineTransition(transitions, 3, 0, nodeCount, 0.1f));
    ASSERT_EQ(transitions.size(), 4u);

    // 删除节点 1：相邻过渡被移除，其余端点前移以保持指向同一节点。
    EXPECT_TRUE(RemoveAnimStateMachineNode(nodeCount, transitions, 1));
    EXPECT_EQ(nodeCount, 3u);
    ASSERT_EQ(transitions.size(), 2u);
    EXPECT_EQ(transitions[0].fromNodeId, 1u);
    EXPECT_EQ(transitions[0].toNodeId, 2u);
    EXPECT_EQ(transitions[1].fromNodeId, 2u);
    EXPECT_EQ(transitions[1].toNodeId, 0u);
    size_t unchangedCount = nodeCount;
    EXPECT_FALSE(RemoveAnimStateMachineNode(unchangedCount, transitions, 3));
    EXPECT_EQ(unchangedCount, 3u);
    EXPECT_EQ(transitions.size(), 2u);

    EXPECT_EQ(RemapAnimStateMachineSelectionAfterErase(0, 1), 0);
    EXPECT_EQ(RemapAnimStateMachineSelectionAfterErase(2, 1), 1);
    EXPECT_EQ(RemapAnimStateMachineSelectionAfterErase(1, 1), -1);
    EXPECT_EQ(RemapAnimStateMachineSelectionAfterErase(-1, 1), -1);
    EXPECT_EQ(RemapAnimStateMachineSelectionAfterErase(2, -1), 2);

    AnimPlaybackAdvanceResult r =
        AdvanceAnimPlayback(0.0f, 2.0f, 1.0f, false, 0.5f, true);
    EXPECT_FLOAT_EQ(r.playhead, 0.5f);
    EXPECT_TRUE(r.playing);
    r = AdvanceAnimPlayback(1.8f, 2.0f, 1.0f, false, 0.5f, true);
    EXPECT_FLOAT_EQ(r.playhead, 2.0f);
    EXPECT_FALSE(r.playing);
    r = AdvanceAnimPlayback(1.8f, 2.0f, 1.0f, true, 0.5f, true);
    EXPECT_NEAR(r.playhead, 0.3f, 1e-4f);
    EXPECT_TRUE(r.playing);
    r = AdvanceAnimPlayback(0.1f, 2.0f, 1.0f, true, 4.35f, true);
    EXPECT_NEAR(r.playhead, 0.45f, 1e-4f);
    EXPECT_TRUE(r.playing);
    r = AdvanceAnimPlayback(0.5f, 2.0f, 1.0f, false, 0.5f, false);
    EXPECT_FLOAT_EQ(r.playhead, 0.5f);
    EXPECT_FALSE(r.playing);

    // 非法输入失败关闭：播放头保持不动。
    r = AdvanceAnimPlayback(0.5f, 2.0f, 0.0f, false, 0.5f, true);
    EXPECT_FLOAT_EQ(r.playhead, 0.5f);
    EXPECT_TRUE(r.playing);
    r = AdvanceAnimPlayback(0.5f, 2.0f, -1.0f, false, 0.5f, true);
    EXPECT_FLOAT_EQ(r.playhead, 0.5f);
    r = AdvanceAnimPlayback(0.5f, 2.0f, 1.0f, false, 0.0f, true);
    EXPECT_FLOAT_EQ(r.playhead, 0.5f);
    r = AdvanceAnimPlayback(0.5f, 2.0f, 1.0f, false, -0.1f, true);
    EXPECT_FLOAT_EQ(r.playhead, 0.5f);
    r = AdvanceAnimPlayback(0.5f, 0.0f, 1.0f, false, 0.5f, true);
    EXPECT_FLOAT_EQ(r.playhead, 0.5f);
    EXPECT_TRUE(r.playing);
    r = AdvanceAnimPlayback(0.5f, std::numeric_limits<float>::quiet_NaN(),
                            1.0f, false, 0.5f, true);
    EXPECT_FLOAT_EQ(r.playhead, 0.5f);
    r = AdvanceAnimPlayback(0.5f, 2.0f, 1.0f, false,
                            std::numeric_limits<float>::infinity(), true);
    EXPECT_FLOAT_EQ(r.playhead, 0.5f);
    r = AdvanceAnimPlayback(0.5f, 2.0f, std::numeric_limits<float>::infinity(),
                            false, 0.5f, true);
    EXPECT_FLOAT_EQ(r.playhead, 0.5f);
}

TEST(AnimationEditorPanel, ParametersGraphAndPlaybackStayConsistent) {
    using namespace Engine::Animation;

    AnimationEditorPanel panel;
    EXPECT_EQ(panel.GetStateMachineNodeCount(), 2);
    EXPECT_EQ(panel.GetStateMachineTransitionCount(), 1);
    ASSERT_NE(panel.GetStateMachineNode(0), nullptr);
    ASSERT_NE(panel.GetStateMachineNode(1), nullptr);
    EXPECT_EQ(panel.GetStateMachineNode(0)->name, "Entry");
    EXPECT_TRUE(panel.GetStateMachineNode(0)->isDefaultState);
    EXPECT_TRUE(panel.GetStateMachineNode(1)->isAnyState);
    EXPECT_EQ(panel.GetStateMachineNode(-1), nullptr);
    EXPECT_EQ(panel.GetStateMachineNode(2), nullptr);
    EXPECT_EQ(panel.GetStateMachineTransition(1), nullptr);
    EXPECT_EQ(panel.GetStateMachineTransition(-1), nullptr);

    EXPECT_EQ(panel.AddStateMachineParameter(AnimParameterType::Bool), 0);
    EXPECT_EQ(panel.AddStateMachineParameter(AnimParameterType::Float), 1);
    ASSERT_EQ(panel.GetStateMachineParameters().size(), 2u);
    EXPECT_EQ(panel.GetStateMachineParameters()[0].name, "Bool");
    EXPECT_EQ(panel.GetStateMachineParameters()[1].name, "Float");
    EXPECT_FALSE(panel.RemoveStateMachineParameter(2));
    EXPECT_FALSE(panel.RemoveStateMachineParameter(-1));
    EXPECT_TRUE(panel.RemoveStateMachineParameter(0));
    ASSERT_EQ(panel.GetStateMachineParameters().size(), 1u);
    EXPECT_EQ(panel.GetStateMachineParameters()[0].name, "Float");

    // AnyState 不允许被设为默认；重复/自环过渡被拒绝。
    EXPECT_FALSE(panel.SetDefaultStateMachineNode(1));
    EXPECT_FALSE(panel.SetDefaultStateMachineNode(5));
    EXPECT_TRUE(panel.GetStateMachineNode(0)->isDefaultState);
    EXPECT_FALSE(panel.AddStateMachineTransition(0, 1));
    EXPECT_FALSE(panel.AddStateMachineTransition(1, 1));
    EXPECT_FALSE(panel.AddStateMachineTransition(0, 9));
    EXPECT_EQ(panel.GetStateMachineTransitionCount(), 1);

    // 删除 AnyState 节点 1 后与其相连的 Entry->Idle 过渡一并移除，默认状态保留。
    EXPECT_TRUE(panel.DeleteStateMachineNode(1));
    EXPECT_EQ(panel.GetStateMachineNodeCount(), 1);
    EXPECT_EQ(panel.GetStateMachineTransitionCount(), 0);
    EXPECT_TRUE(panel.GetStateMachineNode(0)->isDefaultState);
    EXPECT_FALSE(panel.DeleteStateMachineNode(1));
    EXPECT_FALSE(panel.DeleteStateMachineNode(-1));

    // 播放时钟：非循环到点停止，停止后再 Tick 不动，速度输入钳制/拒绝 NaN。
    panel.GetCurveEditor().SetDuration(2.0f);
    panel.SetPlayhead(0.0f);
    panel.SetPlaying(true);
    panel.SetLooping(false);
    panel.SetPlaybackSpeed(1.0f);
    panel.AdvancePlayback(0.5f);
    EXPECT_NEAR(panel.GetPlayhead(), 0.5f, 1e-5f);
    EXPECT_TRUE(panel.IsPlaying());
    EXPECT_NEAR(panel.GetCurveEditor().GetPlayhead(), 0.5f, 1e-5f);
    panel.AdvancePlayback(5.0f);
    EXPECT_FLOAT_EQ(panel.GetPlayhead(), 2.0f);
    EXPECT_FALSE(panel.IsPlaying());
    panel.AdvancePlayback(0.5f);
    EXPECT_FLOAT_EQ(panel.GetPlayhead(), 2.0f);

    panel.SetPlaying(true);
    panel.SetLooping(true);
    panel.SetPlayhead(1.9f);
    panel.SetPlaybackSpeed(100.0f);
    EXPECT_FLOAT_EQ(panel.GetPlaybackSpeed(), 5.0f);
    panel.SetPlaybackSpeed(std::numeric_limits<float>::quiet_NaN());
    EXPECT_FLOAT_EQ(panel.GetPlaybackSpeed(), 5.0f);
    panel.SetPlaybackSpeed(0.01f);
    EXPECT_FLOAT_EQ(panel.GetPlaybackSpeed(), 0.1f);
    panel.AdvancePlayback(0.02f);
    EXPECT_TRUE(panel.IsPlaying());
    EXPECT_GT(panel.GetPlayhead(), 1.9f);
    EXPECT_LT(panel.GetPlayhead(), 2.0f);
}

TEST(EditorPreferencesTools, SanitizesPreferencesToRuntimeRanges) {
    using namespace Engine;

    EngineSettings::Graphics low;
    low.windowWidth = 0;
    low.windowHeight = -1;
    low.targetFPS = -5;
    low.drawCallLimit = -1;
    low.renderScale = 0.01f;
    low.shadowMapSize = 1;
    low.msaaSamples = 1;
    low.shadowCascades = 0;
    low.shadowDistance = -20.0f;
    low.fullscreenMonitor = -2;
    auto gfx = SanitizeEditorGraphicsPreferences(low);
    EXPECT_EQ(gfx.windowWidth, 320);
    EXPECT_EQ(gfx.windowHeight, 200);
    EXPECT_EQ(gfx.targetFPS, 0);
    EXPECT_EQ(gfx.drawCallLimit, 0);
    EXPECT_FLOAT_EQ(gfx.renderScale, 0.25f);
    EXPECT_EQ(gfx.shadowMapSize, 256);
    EXPECT_EQ(gfx.msaaSamples, 0);
    EXPECT_EQ(gfx.shadowCascades, 1);
    EXPECT_FLOAT_EQ(gfx.shadowDistance, 0.0f);
    EXPECT_EQ(gfx.fullscreenMonitor, 0);

    EngineSettings::Graphics high;
    high.windowWidth = 999999;
    high.windowHeight = 999999;
    high.targetFPS = 999999;
    high.drawCallLimit = 999999;
    high.renderScale = 5.0f;
    high.shadowMapSize = 99999;
    high.shadowCascades = 99;
    high.shadowDistance = 999.0f;
    high.fullscreenMonitor = 99;
    gfx = SanitizeEditorGraphicsPreferences(high);
    EXPECT_EQ(gfx.windowWidth, 16384);
    EXPECT_EQ(gfx.windowHeight, 16384);
    EXPECT_EQ(gfx.targetFPS, 1000);
    EXPECT_EQ(gfx.drawCallLimit, 100000);
    EXPECT_FLOAT_EQ(gfx.renderScale, 2.0f);
    EXPECT_EQ(gfx.shadowMapSize, 8192);
    EXPECT_EQ(gfx.shadowCascades, 4);
    EXPECT_FLOAT_EQ(gfx.shadowDistance, 500.0f);
    EXPECT_EQ(gfx.fullscreenMonitor, 15);

    const int msaaIn[] = {-4, 0, 1, 2, 3, 4, 6, 7, 8, 99};
    const int msaaOut[] = {0, 0, 0, 2, 2, 4, 4, 4, 8, 8};
    for (size_t i = 0; i < 10; ++i) {
        EngineSettings::Graphics sample;
        sample.msaaSamples = msaaIn[i];
        EXPECT_EQ(SanitizeEditorGraphicsPreferences(sample).msaaSamples, msaaOut[i])
            << "msaa input " << msaaIn[i];
    }

    EngineSettings::Graphics badFloat;
    badFloat.renderScale = std::numeric_limits<float>::quiet_NaN();
    badFloat.shadowDistance = std::numeric_limits<float>::infinity();
    gfx = SanitizeEditorGraphicsPreferences(badFloat);
    EXPECT_FLOAT_EQ(gfx.renderScale, 1.0f);
    EXPECT_FLOAT_EQ(gfx.shadowDistance, 100.0f);

    EngineSettings::Audio audio;
    audio.masterVolume = std::numeric_limits<float>::quiet_NaN();
    audio.musicVolume = -2.0f;
    audio.sfxVolume = 3.0f;
    audio.audioChannels = 0;
    auto cleanAudio = SanitizeEditorAudioPreferences(audio);
    EXPECT_FLOAT_EQ(cleanAudio.masterVolume, 1.0f);
    EXPECT_FLOAT_EQ(cleanAudio.musicVolume, 0.0f);
    EXPECT_FLOAT_EQ(cleanAudio.sfxVolume, 1.0f);
    EXPECT_EQ(cleanAudio.audioChannels, 32);
    audio.audioChannels = -5;
    EXPECT_EQ(SanitizeEditorAudioPreferences(audio).audioChannels, 32);
    audio.audioChannels = 1000;
    EXPECT_EQ(SanitizeEditorAudioPreferences(audio).audioChannels, 512);
    audio.audioChannels = 64;
    EXPECT_EQ(SanitizeEditorAudioPreferences(audio).audioChannels, 64);
    audio.muted = true;
    EXPECT_TRUE(SanitizeEditorAudioPreferences(audio).muted);

    EngineSettings::Physics physics;
    physics.velocityIterations = 0;
    physics.positionIterations = 999;
    physics.gravityScale = std::numeric_limits<float>::quiet_NaN();
    auto cleanPhysics = SanitizeEditorPhysicsPreferences(physics);
    EXPECT_EQ(cleanPhysics.velocityIterations, 1);
    EXPECT_EQ(cleanPhysics.positionIterations, 128);
    EXPECT_FLOAT_EQ(cleanPhysics.gravityScale, 1.0f);
    physics.velocityIterations = 999;
    physics.positionIterations = -3;
    physics.gravityScale = -1.0f;
    cleanPhysics = SanitizeEditorPhysicsPreferences(physics);
    EXPECT_EQ(cleanPhysics.velocityIterations, 128);
    EXPECT_EQ(cleanPhysics.positionIterations, 1);
    EXPECT_FLOAT_EQ(cleanPhysics.gravityScale, 0.0f);
    physics.gravityScale = 9.0f;
    EXPECT_FLOAT_EQ(SanitizeEditorPhysicsPreferences(physics).gravityScale, 9.0f);
    physics.gravityScale = 99.0f;
    EXPECT_FLOAT_EQ(SanitizeEditorPhysicsPreferences(physics).gravityScale, 10.0f);
    physics.fixedTimestep = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FLOAT_EQ(SanitizeEditorPhysicsPreferences(physics).fixedTimestep,
                    1.0f / 60.0f);
    physics.fixedTimestep = 0.0f;
    EXPECT_FLOAT_EQ(SanitizeEditorPhysicsPreferences(physics).fixedTimestep,
                    1.0f / 240.0f);
    physics.fixedTimestep = 0.5f;
    EXPECT_FLOAT_EQ(SanitizeEditorPhysicsPreferences(physics).fixedTimestep,
                    0.1f);
    physics.fixedTimestep = 1.0f / 30.0f;
    EXPECT_FLOAT_EQ(SanitizeEditorPhysicsPreferences(physics).fixedTimestep,
                    1.0f / 30.0f);
    physics.maxCatchUpSteps = -3;
    EXPECT_EQ(SanitizeEditorPhysicsPreferences(physics).maxCatchUpSteps, 0);
    physics.maxCatchUpSteps = 99;
    EXPECT_EQ(SanitizeEditorPhysicsPreferences(physics).maxCatchUpSteps, 16);
    physics.maxCatchUpSteps = 5;
    EXPECT_EQ(SanitizeEditorPhysicsPreferences(physics).maxCatchUpSteps, 5);

    EngineSettings settings;
    EditorPreferencesDraft dirty;
    dirty.graphics.windowWidth = 50;
    dirty.graphics.msaaSamples = 3;
    dirty.audio.masterVolume = 7.0f;
    dirty.physics.gravityScale = std::numeric_limits<float>::quiet_NaN();
    dirty.physics.fixedTimestep = 0.5f;
    dirty.physics.maxCatchUpSteps = 99;
    const EditorPreferencesDraft clean =
        ApplyEditorPreferencesDraft(settings, dirty);
    EXPECT_EQ(clean.graphics.windowWidth, 320);
    EXPECT_EQ(clean.graphics.msaaSamples, 2);
    EXPECT_FLOAT_EQ(clean.audio.masterVolume, 1.0f);
    EXPECT_FLOAT_EQ(clean.physics.gravityScale, 1.0f);
    EXPECT_FLOAT_EQ(clean.physics.fixedTimestep, 0.1f);
    EXPECT_EQ(clean.physics.maxCatchUpSteps, 16);
    const EngineSettings::Graphics stored = settings.GetGraphics();
    const EngineSettings::Audio storedAudio = settings.GetAudio();
    const EngineSettings::Physics storedPhysics = settings.GetPhysics();
    EXPECT_EQ(stored.windowWidth, 320);
    EXPECT_EQ(stored.msaaSamples, 2);
    EXPECT_FLOAT_EQ(storedAudio.masterVolume, 1.0f);
    EXPECT_FLOAT_EQ(storedPhysics.gravityScale, 1.0f);
    EXPECT_FLOAT_EQ(storedPhysics.fixedTimestep, 0.1f);
    EXPECT_EQ(storedPhysics.maxCatchUpSteps, 16);

    const EditorPreferencesDraft fromSettings = LoadEditorPreferencesDraft(settings);
    EXPECT_EQ(fromSettings.graphics.windowWidth, 320);
    EXPECT_FLOAT_EQ(fromSettings.audio.masterVolume, 1.0f);
    EXPECT_FLOAT_EQ(fromSettings.physics.fixedTimestep, 0.1f);
    EXPECT_EQ(fromSettings.physics.maxCatchUpSteps, 16);
}

TEST(MainMenuBar, PreferencesDraftPersistsSanitizedAndFailsClosed) {
    using namespace Engine;
    namespace fs = std::filesystem;

    const fs::path dir =
        fs::temp_directory_path() / "engine_editor_preferences_tests";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const std::string path = (dir / "engine_settings.json").string();

    EngineSettings seed;
    EngineSettings::Graphics seedGraphics = seed.GetGraphics();
    seedGraphics.windowWidth = 50;
    seedGraphics.drawCallLimit = 999999;
    seedGraphics.exposure = 99.0f;
    seedGraphics.shadowMapSize = 10;
    seedGraphics.msaaSamples = 3;
    seedGraphics.shadowCascades = 9;
    seedGraphics.fullscreenMonitor = 99;
    seed.SetGraphics(seedGraphics);
    EngineSettings::Audio seedAudio = seed.GetAudio();
    seedAudio.masterVolume = 5.0f;
    seedAudio.audioChannels = 0;
    seedAudio.muted = true;
    seed.SetAudio(seedAudio);
    EngineSettings::Physics seedPhysics = seed.GetPhysics();
    seedPhysics.velocityIterations = -4;
    seedPhysics.positionIterations = 999;
    seedPhysics.fixedTimestep = 0.0f;
    seedPhysics.maxCatchUpSteps = 99;
    seed.SetPhysics(seedPhysics);
    ASSERT_TRUE(seed.Save(path));

    MainMenuBar bar;
    int applied = 0;
    bar.SetSettingsAppliedCallback([&applied]() { ++applied; });
    EXPECT_TRUE(bar.LoadPreferencesDraft(path));
    EXPECT_EQ(applied, 0);
    const EditorPreferencesDraft& pending = bar.GetPendingPreferences();
    EXPECT_EQ(pending.graphics.windowWidth, 320);
    EXPECT_EQ(pending.graphics.drawCallLimit, 100000);
    EXPECT_FLOAT_EQ(pending.graphics.exposure, 16.0f);
    EXPECT_EQ(pending.graphics.shadowMapSize, 256);
    EXPECT_EQ(pending.graphics.msaaSamples, 2);
    EXPECT_EQ(pending.graphics.shadowCascades, 4);
    EXPECT_EQ(pending.graphics.fullscreenMonitor, 15);
    EXPECT_FLOAT_EQ(pending.audio.masterVolume, 1.0f);
    EXPECT_EQ(pending.audio.audioChannels, 32);
    EXPECT_TRUE(pending.audio.muted);
    EXPECT_EQ(pending.physics.velocityIterations, 1);
    EXPECT_EQ(pending.physics.positionIterations, 128);
    EXPECT_FLOAT_EQ(pending.physics.fixedTimestep, 1.0f / 240.0f);
    EXPECT_EQ(pending.physics.maxCatchUpSteps, 16);

    EditorPreferencesDraft dirty = pending;
    dirty.graphics.windowHeight = 1;
    dirty.graphics.drawCallLimit = -5;
    dirty.graphics.renderScale = std::numeric_limits<float>::quiet_NaN();
    dirty.graphics.exposure = std::numeric_limits<float>::quiet_NaN();
    dirty.graphics.fullscreenMonitor = -5;
    dirty.audio.muted = false;
    dirty.physics.gravityScale = 99.0f;
    dirty.physics.fixedTimestep = 0.5f;
    dirty.physics.maxCatchUpSteps = -9;
    bar.SetPendingPreferences(dirty);
    EXPECT_TRUE(bar.ApplyPendingPreferences(path));
    EXPECT_EQ(applied, 1);
    EXPECT_TRUE(bar.GetPreferencesStatus().empty());
    EXPECT_EQ(bar.GetPendingPreferences().graphics.windowHeight, 200);
    EXPECT_EQ(bar.GetPendingPreferences().graphics.drawCallLimit, 0);
    EXPECT_FLOAT_EQ(bar.GetPendingPreferences().graphics.renderScale, 1.0f);
    EXPECT_FLOAT_EQ(bar.GetPendingPreferences().graphics.exposure, 1.0f);
    EXPECT_EQ(bar.GetPendingPreferences().graphics.fullscreenMonitor, 0);
    EXPECT_FALSE(bar.GetPendingPreferences().audio.muted);
    EXPECT_FLOAT_EQ(bar.GetPendingPreferences().physics.gravityScale, 10.0f);
    EXPECT_FLOAT_EQ(bar.GetPendingPreferences().physics.fixedTimestep, 0.1f);
    EXPECT_EQ(bar.GetPendingPreferences().physics.maxCatchUpSteps, 0);

    EngineSettings persisted;
    ASSERT_TRUE(persisted.Load(path));
    EXPECT_EQ(persisted.GetGraphics().windowHeight, 200);
    EXPECT_EQ(persisted.GetGraphics().drawCallLimit, 0);
    EXPECT_FLOAT_EQ(persisted.GetGraphics().renderScale, 1.0f);
    EXPECT_FLOAT_EQ(persisted.GetGraphics().exposure, 1.0f);
    EXPECT_EQ(persisted.GetGraphics().fullscreenMonitor, 0);
    EXPECT_FALSE(persisted.GetAudio().muted);
    EXPECT_FLOAT_EQ(persisted.GetPhysics().gravityScale, 10.0f);
    EXPECT_FLOAT_EQ(persisted.GetPhysics().fixedTimestep, 0.1f);
    EXPECT_EQ(persisted.GetPhysics().maxCatchUpSteps, 0);

    // 保存失败：不触发应用回调、保留可见错误状态。
    // EngineSettings::Save 会自动创建缺失父目录，因此这里用“父路径是普通文件”
    // 构造真正不可写的目标路径。
    const std::string blocker = (dir / "not_a_directory").string();
    {
        std::ofstream out(blocker, std::ios::binary | std::ios::trunc);
        out << "x";
    }
    const std::string unwritable =
        (dir / "not_a_directory" / "engine_settings.json").string();
    EXPECT_FALSE(bar.ApplyPendingPreferences(unwritable));
    EXPECT_EQ(applied, 1);
    EXPECT_FALSE(bar.GetPreferencesStatus().empty());

    fs::remove_all(dir, ec);
}

TEST(EditorAssetOpenTools, RoutesAnimationClipsAndFallsBackExternally) {
    using namespace Engine;

    EXPECT_EQ(ResolveEditorAssetOpenRoute(AssetType::AnimationClip,
                                          "assets/Run.anim"),
              EditorAssetOpenRoute::AnimationClip);
    EXPECT_EQ(ResolveEditorAssetOpenRoute(AssetType::AnimationClip, ""),
              EditorAssetOpenRoute::AnimationClip);
    EXPECT_EQ(ResolveEditorAssetOpenRoute(AssetType::Unknown, "assets/Idle.ANIM"),
              EditorAssetOpenRoute::AnimationClip);
    EXPECT_EQ(ResolveEditorAssetOpenRoute(AssetType::Unknown,
                                          "C:\\assets\\walk.Anim"),
              EditorAssetOpenRoute::AnimationClip);
    EXPECT_EQ(ResolveEditorAssetOpenRoute(AssetType::Unknown, "assets/a.png"),
              EditorAssetOpenRoute::External);
    EXPECT_EQ(ResolveEditorAssetOpenRoute(AssetType::Unknown, ""),
              EditorAssetOpenRoute::External);
    EXPECT_EQ(ResolveEditorAssetOpenRoute(AssetType::Unknown, ".anim"),
              EditorAssetOpenRoute::External);
    // 已知类型优先于扩展名：错误标注为 Material 的 .anim 不强行路由到动画编辑器。
    EXPECT_EQ(ResolveEditorAssetOpenRoute(AssetType::Material, "assets/a.anim"),
              EditorAssetOpenRoute::External);

    EXPECT_FALSE(IsInternalEditorAssetOpenRoute(EditorAssetOpenRoute::External));
    EXPECT_TRUE(IsInternalEditorAssetOpenRoute(EditorAssetOpenRoute::AnimationClip));
    EXPECT_TRUE(EndsWithAnimExtension("x.anim"));
    EXPECT_FALSE(EndsWithAnimExtension("x.anim2"));
    EXPECT_FALSE(EndsWithAnimExtension("xani"));
}

TEST(AssetBrowserPanel, NotifiesAssetOpenCallbackAndFailsClosed) {
    using namespace Engine;

    AssetBrowserPanel panel;
    AssetBrowserEntry file;
    file.guid = GUID::Generate();
    file.displayName = "Run.anim";
    file.virtualPath = "Assets/Run.anim";
    file.physicalPath = "assets/Run.anim";
    file.type = AssetType::AnimationClip;
    file.isDirectory = false;

    // 未注册回调时失败关闭，由调用方回退外部打开。
    EXPECT_FALSE(panel.NotifyAssetOpen(file));

    int calls = 0;
    GUID seenGuid;
    std::string seenPath;
    AssetType seenType = AssetType::Unknown;
    panel.SetAssetOpenCallback(
        [&](const GUID& guid, const std::string& path, AssetType type) {
            ++calls;
            seenGuid = guid;
            seenPath = path;
            seenType = type;
        });
    EXPECT_TRUE(panel.NotifyAssetOpen(file));
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(seenGuid, file.guid);
    EXPECT_EQ(seenPath, file.physicalPath);
    EXPECT_EQ(seenType, AssetType::AnimationClip);

    AssetBrowserEntry dir = file;
    dir.isDirectory = true;
    EXPECT_FALSE(panel.NotifyAssetOpen(dir));
    EXPECT_EQ(calls, 1);

    AssetBrowserEntry blank = file;
    blank.physicalPath.clear();
    EXPECT_FALSE(panel.NotifyAssetOpen(blank));
    EXPECT_EQ(calls, 1);

    AssetBrowserEntry noGuid = file;
    noGuid.guid = GUID{};
    EXPECT_FALSE(panel.NotifyAssetOpen(noGuid));
    EXPECT_EQ(calls, 1);

    panel.SetAssetOpenCallback(nullptr);
    EXPECT_FALSE(panel.NotifyAssetOpen(file));
    EXPECT_EQ(calls, 1);
}

TEST(AnimationEditorPanel, OpenClipDeduplicatesByGuidAndRejectsInvalidGuid) {
    using namespace Engine::Animation;
    using Engine::GUID;

    AnimationEditorPanel panel;
    EXPECT_FALSE(panel.HasActiveAsset());
    EXPECT_EQ(panel.GetClipCount(), 0);
    EXPECT_EQ(panel.GetCurrentClipIndex(), -1);

    panel.OpenClip(GUID{});
    EXPECT_FALSE(panel.HasActiveAsset());
    EXPECT_EQ(panel.GetClipCount(), 0);

    const GUID clipA = GUID::Generate();
    const GUID clipB = GUID::Generate();
    panel.OpenClip(clipA);
    EXPECT_TRUE(panel.HasActiveAsset());
    EXPECT_EQ(panel.GetClipCount(), 1);
    EXPECT_EQ(panel.GetCurrentClipIndex(), 0);

    panel.OpenClip(clipA);
    EXPECT_EQ(panel.GetClipCount(), 1);
    EXPECT_EQ(panel.GetCurrentClipIndex(), 0);

    panel.OpenClip(clipB);
    EXPECT_EQ(panel.GetClipCount(), 2);
    EXPECT_EQ(panel.GetCurrentClipIndex(), 1);

    panel.OpenClip(clipA);
    EXPECT_EQ(panel.GetClipCount(), 2);
    EXPECT_EQ(panel.GetCurrentClipIndex(), 0);

    panel.OpenStateMachine(GUID{});
    EXPECT_EQ(panel.GetClipCount(), 2);
    EXPECT_EQ(panel.GetCurrentClipIndex(), 0);
}

TEST(EditorAnimationClipSerialization, RoundTripsAndRejectsMalformedClipData) {
    using namespace Engine::Animation;
    namespace fs = std::filesystem;

    EditorAnimClipFile clip;
    clip.name = "Run";
    clip.guid = "11111111-2222-3333-4444-555555555555";
    clip.duration = 1.5f;
    clip.fps = 24.0f;
    AnimTrack track;
    track.name = "Position.x";
    track.path = "Root";
    track.property = "position.x";
    track.minValue = -1.0f;
    track.maxValue = 5.0f;
    track.expanded = false;
    track.color = ImColor(0.2f, 0.4f, 0.6f, 1.0f);
    Keyframe kf;
    kf.time = 0.25f;
    kf.value = 1.5f;
    kf.inTangent = 0.1f;
    kf.outTangent = -0.2f;
    kf.inMode = Keyframe::TangentMode::Linear;
    kf.outMode = Keyframe::TangentMode::Stepped;
    kf.selected = true;
    track.keyframes.push_back(kf);
    clip.tracks.push_back(track);
    AnimEvent ev;
    ev.time = 0.75f;
    ev.name = "Hit";
    ev.parameter = "damage";
    ev.selected = "yes";
    clip.events.push_back(ev);
    EXPECT_TRUE(IsValidEditorAnimClipFile(clip));

    const fs::path dir =
        fs::temp_directory_path() / "engine_anim_clip_serialization_tests";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const std::string path = (dir / "Run.anim").string();

    ASSERT_TRUE(SaveEditorAnimClipToFile(clip, path));
    EditorAnimClipFile loaded;
    ASSERT_TRUE(LoadEditorAnimClipFromFile(path, loaded));
    EXPECT_EQ(loaded.name, "Run");
    EXPECT_EQ(loaded.guid, clip.guid);
    EXPECT_FLOAT_EQ(loaded.duration, 1.5f);
    EXPECT_FLOAT_EQ(loaded.fps, 24.0f);
    ASSERT_EQ(loaded.tracks.size(), 1u);
    EXPECT_EQ(loaded.tracks[0].name, "Position.x");
    EXPECT_EQ(loaded.tracks[0].path, "Root");
    EXPECT_EQ(loaded.tracks[0].property, "position.x");
    EXPECT_FLOAT_EQ(loaded.tracks[0].minValue, -1.0f);
    EXPECT_FLOAT_EQ(loaded.tracks[0].maxValue, 5.0f);
    EXPECT_FALSE(loaded.tracks[0].expanded);
    EXPECT_FLOAT_EQ(loaded.tracks[0].color.Value.x, 0.2f);
    EXPECT_FLOAT_EQ(loaded.tracks[0].color.Value.y, 0.4f);
    EXPECT_FLOAT_EQ(loaded.tracks[0].color.Value.z, 0.6f);
    EXPECT_FLOAT_EQ(loaded.tracks[0].color.Value.w, 1.0f);
    ASSERT_EQ(loaded.tracks[0].keyframes.size(), 1u);
    EXPECT_FLOAT_EQ(loaded.tracks[0].keyframes[0].time, 0.25f);
    EXPECT_FLOAT_EQ(loaded.tracks[0].keyframes[0].value, 1.5f);
    EXPECT_FLOAT_EQ(loaded.tracks[0].keyframes[0].inTangent, 0.1f);
    EXPECT_FLOAT_EQ(loaded.tracks[0].keyframes[0].outTangent, -0.2f);
    EXPECT_EQ(loaded.tracks[0].keyframes[0].inMode,
              Keyframe::TangentMode::Linear);
    EXPECT_EQ(loaded.tracks[0].keyframes[0].outMode,
              Keyframe::TangentMode::Stepped);
    EXPECT_TRUE(loaded.tracks[0].keyframes[0].selected);
    ASSERT_EQ(loaded.events.size(), 1u);
    EXPECT_FLOAT_EQ(loaded.events[0].time, 0.75f);
    EXPECT_EQ(loaded.events[0].name, "Hit");
    EXPECT_EQ(loaded.events[0].parameter, "damage");
    EXPECT_EQ(loaded.events[0].selected, "yes");

    const nlohmann::json good = EditorAnimClipToJson(clip);
    EditorAnimClipFile parsed;
    ASSERT_TRUE(ParseEditorAnimClipJson(good, parsed));
    EXPECT_EQ(parsed.name, "Run");

    // 失败关闭：任何字段损坏都拒绝且不写 out。
    EditorAnimClipFile sentinel;
    sentinel.name = "Untouched";
    nlohmann::json bad = good;
    bad["duration"] = 0.0;
    EXPECT_FALSE(ParseEditorAnimClipJson(bad, sentinel));
    bad = good;
    bad["fps"] = -30.0;
    EXPECT_FALSE(ParseEditorAnimClipJson(bad, sentinel));
    bad = good;
    bad["version"] = 2;
    EXPECT_FALSE(ParseEditorAnimClipJson(bad, sentinel));
    bad = good;
    bad["format"] = "Other";
    EXPECT_FALSE(ParseEditorAnimClipJson(bad, sentinel));
    bad = good;
    bad.erase("tracks");
    EXPECT_FALSE(ParseEditorAnimClipJson(bad, sentinel));
    bad = good;
    bad["guid"] = "";
    EXPECT_FALSE(ParseEditorAnimClipJson(bad, sentinel));
    bad = good;
    bad["tracks"][0]["keyframes"][0]["inMode"] = 99;
    EXPECT_FALSE(ParseEditorAnimClipJson(bad, sentinel));
    bad = good;
    bad["tracks"][0]["color"] = nlohmann::json::array({1.0, 2.0, 3.0});
    EXPECT_FALSE(ParseEditorAnimClipJson(bad, sentinel));
    bad = good;
    bad["tracks"][0]["keyframes"][0]["time"] = "x";
    EXPECT_FALSE(ParseEditorAnimClipJson(bad, sentinel));
    EXPECT_EQ(sentinel.name, "Untouched");

    EditorAnimClipFile invalid = clip;
    invalid.duration = -1.0f;
    EXPECT_FALSE(IsValidEditorAnimClipFile(invalid));
    EXPECT_FALSE(SaveEditorAnimClipToFile(invalid, path));
    invalid = clip;
    invalid.tracks[0].keyframes[0].time =
        std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(SaveEditorAnimClipToFile(invalid, path));
    EXPECT_FALSE(SaveEditorAnimClipToFile(
        clip, (dir / "missing_parent" / "x.anim").string()));
    EXPECT_FALSE(LoadEditorAnimClipFromFile(
        (dir / "missing.anim").string(), sentinel));

    const std::string malformed = (dir / "broken.anim").string();
    {
        std::ofstream out(malformed);
        out << "{ definitely not json";
    }
    EXPECT_FALSE(LoadEditorAnimClipFromFile(malformed, sentinel));
    EXPECT_EQ(sentinel.name, "Untouched");

    fs::remove_all(dir, ec);
}

TEST(AnimationEditorPanel, SavesAndLoadsClipFilesFailClosed) {
    using namespace Engine::Animation;
    using Engine::GUID;
    namespace fs = std::filesystem;

    const fs::path dir =
        fs::temp_directory_path() / "engine_anim_clip_panel_tests";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const std::string path = (dir / "Run.anim").string();
    const std::string malformedPath = (dir / "broken.anim").string();
    {
        std::ofstream out(malformedPath);
        out << "{ definitely not json";
    }

    AnimationEditorPanel empty;
    EXPECT_FALSE(empty.SaveClipToFile(path));
    EditorAnimClipFile bogus;
    bogus.name = "Bogus";
    bogus.guid = "not-a-guid";
    bogus.duration = 1.0f;
    bogus.fps = 30.0f;
    ASSERT_TRUE(SaveEditorAnimClipToFile(bogus, path));
    EXPECT_FALSE(empty.LoadClipFromFile(path));
    EXPECT_FALSE(empty.HasActiveAsset());
    EXPECT_EQ(empty.GetClipCount(), 0);

    AnimationEditorPanel panel;
    const GUID clipGuid = GUID::Generate();
    panel.OpenClip(clipGuid);
    ASSERT_TRUE(panel.HasActiveAsset());
    panel.GetCurveEditor().SetDuration(3.5f);
    panel.GetCurveEditor().AddTrack("Custom");
    AnimTrack* addedTrack = panel.GetCurveEditor().GetTrack(
        panel.GetCurveEditor().GetTrackCount() - 1);
    ASSERT_NE(addedTrack, nullptr);
    Keyframe kf;
    kf.time = 1.25f;
    kf.value = 4.0f;
    kf.inMode = Keyframe::TangentMode::Linear;
    kf.outMode = Keyframe::TangentMode::Linear;
    addedTrack->keyframes.push_back(kf);
    panel.GetCurveEditor().AddEvent("Footstep", 1.0f);
    panel.SetPlayhead(1.25f);
    panel.SetPlaying(true);
    ASSERT_TRUE(panel.SaveClipToFile(path));
    EXPECT_TRUE(fs::exists(path));

    AnimationEditorPanel loaded;
    ASSERT_TRUE(loaded.LoadClipFromFile(path));
    EXPECT_TRUE(loaded.HasActiveAsset());
    EXPECT_EQ(loaded.GetClipCount(), 1);
    EXPECT_EQ(loaded.GetCurrentClipIndex(), 0);
    EXPECT_FLOAT_EQ(loaded.GetCurveEditor().GetDuration(), 3.5f);
    EXPECT_FLOAT_EQ(loaded.GetPlayhead(), 0.0f);
    EXPECT_FALSE(loaded.IsPlaying());
    const int loadedTracks = loaded.GetCurveEditor().GetTrackCount();
    ASSERT_EQ(loadedTracks, panel.GetCurveEditor().GetTrackCount());
    const AnimTrack* lastTrack =
        loaded.GetCurveEditor().GetTrack(loadedTracks - 1);
    ASSERT_NE(lastTrack, nullptr);
    EXPECT_EQ(lastTrack->name, "Custom");
    ASSERT_EQ(lastTrack->keyframes.size(), 1u);
    EXPECT_FLOAT_EQ(lastTrack->keyframes[0].time, 1.25f);
    EXPECT_FLOAT_EQ(lastTrack->keyframes[0].value, 4.0f);
    EXPECT_EQ(loaded.GetCurveEditor().GetEventCount(), 1);
    ASSERT_NE(loaded.GetCurveEditor().GetEvent(0), nullptr);
    EXPECT_EQ(loaded.GetCurveEditor().GetEvent(0)->name, "Footstep");
    EXPECT_FLOAT_EQ(loaded.GetCurveEditor().GetEvent(0)->time, 1.0f);

    // 重复载入同一文件复用缓存且复位播放状态。
    loaded.SetPlaying(true);
    loaded.SetPlayhead(2.0f);
    ASSERT_TRUE(loaded.LoadClipFromFile(path));
    EXPECT_EQ(loaded.GetClipCount(), 1);
    EXPECT_FLOAT_EQ(loaded.GetPlayhead(), 0.0f);
    EXPECT_FALSE(loaded.IsPlaying());

    // 损坏/缺失文件失败关闭，保留当前面板状态。
    EXPECT_FALSE(loaded.LoadClipFromFile(malformedPath));
    EXPECT_TRUE(loaded.HasActiveAsset());
    EXPECT_EQ(loaded.GetClipCount(), 1);
    EXPECT_EQ(loaded.GetCurveEditor().GetTrackCount(), loadedTracks);
    EXPECT_FALSE(loaded.LoadClipFromFile((dir / "missing.anim").string()));

    fs::remove_all(dir, ec);
}

TEST(EditorCameraBookmarkTools, RoundTripsAndRejectsMalformedBookmarkFiles) {
    using namespace Engine;
    namespace fs = std::filesystem;

    CameraBookmarkTable table = MakeDefaultCameraBookmarkTable();
    CameraBookmark overview;
    overview.name = "Overview";
    overview.position = Vec3(1.0f, 2.0f, 3.0f);
    overview.focusPoint = Vec3(4.0f, 5.0f, 6.0f);
    overview.distance = 7.0f;
    overview.yaw = 15.0f;
    overview.pitch = -20.0f;
    overview.orbitYaw = 3.0f;
    overview.orbitPitch = -4.0f;
    overview.roll = 30.0f;
    overview.fieldOfView = 55.0f;
    overview.orthographicSize = 8.0f;
    overview.nearPlane = 0.2f;
    overview.farPlane = 900.0f;
    overview.orthographic = false;
    overview.valid = true;
    EXPECT_TRUE(IsValidCameraBookmark(overview));
    table[0] = overview;

    CameraBookmark topDown;
    topDown.name = "Top Down";
    topDown.position = Vec3(0.0f, 10.0f, 0.0f);
    topDown.focusPoint = Vec3(0.0f, 0.0f, 0.0f);
    topDown.distance = 10.0f;
    topDown.yaw = 0.0f;
    topDown.pitch = 90.0f;
    topDown.roll = 0.0f;
    topDown.fieldOfView = 45.0f;
    topDown.orthographicSize = 12.0f;
    topDown.nearPlane = 0.1f;
    topDown.farPlane = 500.0f;
    topDown.orthographic = true;
    topDown.valid = true;
    table[9] = topDown;

    const nlohmann::json json = CameraBookmarkTableToJson(table);
    ASSERT_TRUE(json["bookmarks"].is_array());
    ASSERT_EQ(json["bookmarks"].size(), 2u);

    CameraBookmarkTable parsed;
    ASSERT_TRUE(ParseCameraBookmarkTableJson(json, parsed));
    EXPECT_TRUE(parsed[0].valid);
    EXPECT_EQ(parsed[0].name, "Overview");
    EXPECT_EQ(parsed[0].position, Vec3(1.0f, 2.0f, 3.0f));
    EXPECT_EQ(parsed[0].focusPoint, Vec3(4.0f, 5.0f, 6.0f));
    EXPECT_FLOAT_EQ(parsed[0].distance, 7.0f);
    EXPECT_FLOAT_EQ(parsed[0].yaw, 15.0f);
    EXPECT_FLOAT_EQ(parsed[0].pitch, -20.0f);
    EXPECT_FLOAT_EQ(parsed[0].orbitYaw, 3.0f);
    EXPECT_FLOAT_EQ(parsed[0].orbitPitch, -4.0f);
    EXPECT_FLOAT_EQ(parsed[0].roll, 30.0f);
    EXPECT_FLOAT_EQ(parsed[0].fieldOfView, 55.0f);
    EXPECT_FLOAT_EQ(parsed[0].orthographicSize, 8.0f);
    EXPECT_FLOAT_EQ(parsed[0].nearPlane, 0.2f);
    EXPECT_FLOAT_EQ(parsed[0].farPlane, 900.0f);
    EXPECT_FALSE(parsed[0].orthographic);
    EXPECT_TRUE(parsed[9].valid);
    EXPECT_EQ(parsed[9].name, "Top Down");
    EXPECT_TRUE(parsed[9].orthographic);
    EXPECT_FALSE(parsed[1].valid);
    EXPECT_EQ(parsed[1].name, "Bookmark 2");

    const fs::path dir =
        fs::temp_directory_path() / "engine_camera_bookmark_tools_tests";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const std::string path = (dir / "bookmarks.json").string();

    ASSERT_TRUE(SaveCameraBookmarkTableToFile(table, path));
    CameraBookmarkTable loaded;
    ASSERT_TRUE(LoadCameraBookmarkTableFromFile(path, loaded));
    EXPECT_TRUE(loaded[0].valid);
    EXPECT_EQ(loaded[0].name, "Overview");
    EXPECT_TRUE(loaded[9].valid);
    EXPECT_EQ(loaded[9].name, "Top Down");

    // 失败关闭：结构/范围错误一律拒绝，且不写 out。
    CameraBookmarkTable sentinel = MakeDefaultCameraBookmarkTable();
    sentinel[0].name = "Keep";
    auto reject = [&sentinel](const nlohmann::json& bad) {
        return !ParseCameraBookmarkTableJson(bad, sentinel) &&
               sentinel[0].name == "Keep" && !sentinel[0].valid;
    };
    nlohmann::json bad = json;
    bad["format"] = "Other";
    EXPECT_TRUE(reject(bad));
    bad = json;
    bad["version"] = 2;
    EXPECT_TRUE(reject(bad));
    bad = json;
    bad["bookmarks"] = nlohmann::json::object();
    EXPECT_TRUE(reject(bad));
    bad = json;
    bad["bookmarks"][0]["index"] = 10;
    EXPECT_TRUE(reject(bad));
    bad = json;
    bad["bookmarks"][0]["index"] = -1;
    EXPECT_TRUE(reject(bad));
    bad = json;
    bad["bookmarks"][0]["index"] = "0";
    EXPECT_TRUE(reject(bad));
    bad = json;
    {
        const nlohmann::json duplicate = bad["bookmarks"][0];
        bad["bookmarks"].push_back(duplicate);
    }
    EXPECT_TRUE(reject(bad));
    bad = json;
    bad["bookmarks"][0].erase("name");
    EXPECT_TRUE(reject(bad));
    bad = json;
    bad["bookmarks"][0]["position"] = nlohmann::json::array({1.0, 2.0});
    EXPECT_TRUE(reject(bad));
    bad = json;
    bad["bookmarks"][0]["focusPoint"][0] = "x";
    EXPECT_TRUE(reject(bad));
    bad = json;
    bad["bookmarks"][0]["distance"] = 0.0;
    EXPECT_TRUE(reject(bad));
    bad = json;
    bad["bookmarks"][0]["pitch"] = 91.0;
    EXPECT_TRUE(reject(bad));
    bad = json;
    bad["bookmarks"][0]["fieldOfView"] = 180.0;
    EXPECT_TRUE(reject(bad));
    bad = json;
    bad["bookmarks"][0]["nearPlane"] = 0.0;
    EXPECT_TRUE(reject(bad));
    bad = json;
    bad["bookmarks"][0]["farPlane"] = 0.1;
    EXPECT_TRUE(reject(bad));
    bad = json;
    bad["bookmarks"][0]["orthographic"] = 1;
    EXPECT_TRUE(reject(bad));

    EXPECT_FALSE(SaveCameraBookmarkTableToFile(table, ""));
    EXPECT_FALSE(SaveCameraBookmarkTableToFile(
        table, (dir / "missing_parent" / "bookmarks.json").string()));
    EXPECT_FALSE(LoadCameraBookmarkTableFromFile("", loaded));
    EXPECT_FALSE(LoadCameraBookmarkTableFromFile(
        (dir / "missing.json").string(), loaded));
    const std::string corrupt = (dir / "corrupt.json").string();
    {
        std::ofstream out(corrupt);
        out << "{ not valid json";
    }
    EXPECT_FALSE(LoadCameraBookmarkTableFromFile(corrupt, loaded));
    fs::remove_all(dir, ec);
}

TEST(EditorCameraBookmarkPersistence, SavesLoadsAndFailsClosed) {
    using namespace Engine;
    namespace fs = std::filesystem;

    const fs::path dir =
        fs::temp_directory_path() / "engine_camera_bookmark_persistence_tests";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const std::string path = (dir / "bookmarks.json").string();
    const std::string corruptPath = (dir / "corrupt.json").string();
    {
        std::ofstream out(corruptPath);
        out << "{ broken";
    }

    SetCameraBookmarkStoragePath(path);
    EXPECT_EQ(GetCameraBookmarkStoragePath(), path);

    EditorCamera camera;
    camera.SetViewportSize(1280.0f, 720.0f);
    camera.SetFocusPoint(Vec3(2.0f, 3.0f, 4.0f));
    camera.SetDistance(9.0f);
    camera.SetYaw(-40.0f);
    camera.SetPitch(20.0f);
    camera.SetRoll(10.0f);
    CameraBookmark expected;
    ASSERT_TRUE(CaptureCameraBookmark(camera, expected));

    ASSERT_TRUE(SaveCameraBookmark(3, camera));
    EXPECT_TRUE(HasCameraBookmark(3));
    EXPECT_TRUE(fs::exists(path));

    // 模拟重启：清空内存后从同一路径惰性装载。
    SetCameraBookmarkStoragePath(path);
    EXPECT_FALSE(HasCameraBookmark(0));
    EXPECT_TRUE(HasCameraBookmark(3));

    EditorCamera restored;
    restored.SetViewportSize(1280.0f, 720.0f);
    ASSERT_TRUE(LoadCameraBookmark(3, restored));
    restored.OnUpdate(0.0f);
    EXPECT_FLOAT_EQ(restored.GetYaw(), expected.yaw);
    EXPECT_FLOAT_EQ(restored.GetPitch(), expected.pitch);
    EXPECT_FLOAT_EQ(restored.GetRoll(), expected.roll);
    EXPECT_FLOAT_EQ(restored.GetFocusPoint().x, expected.focusPoint.x);
    EXPECT_FLOAT_EQ(restored.GetFocusPoint().y, expected.focusPoint.y);
    EXPECT_FLOAT_EQ(restored.GetFocusPoint().z, expected.focusPoint.z);

    // 非法相机不覆盖已有书签。
    EditorCamera badCamera;
    badCamera.SetFieldOfView(std::numeric_limits<float>::quiet_NaN());
    EXPECT_FALSE(SaveCameraBookmark(3, badCamera));
    EXPECT_TRUE(HasCameraBookmark(3));

    // 其余槽位保存后落盘；损坏文件载入失败不破坏现有内存状态。
    ASSERT_TRUE(SaveCameraBookmark(2, camera));
    EXPECT_TRUE(HasCameraBookmark(2));
    EXPECT_FALSE(LoadCameraBookmarksFromFile(corruptPath));
    EXPECT_TRUE(HasCameraBookmark(2));
    EXPECT_TRUE(HasCameraBookmark(3));
    EXPECT_FALSE(LoadCameraBookmarksFromFile(""));
    EXPECT_FALSE(LoadCameraBookmarksFromFile((dir / "missing.json").string()));
    EXPECT_FALSE(SaveCameraBookmarksToFile(""));

    const std::string copyPath = (dir / "copy.json").string();
    EXPECT_TRUE(SaveCameraBookmarksToFile(copyPath));
    EXPECT_TRUE(fs::exists(copyPath));
    SetCameraBookmarkStoragePath(copyPath);
    EXPECT_TRUE(HasCameraBookmark(2));
    EXPECT_TRUE(HasCameraBookmark(3));

    // 还原纯内存模式，避免影响同一进程中的其它书签用例。
    SetCameraBookmarkStoragePath("");
    EXPECT_EQ(GetCameraBookmarkStoragePath(), "");
    EXPECT_FALSE(HasCameraBookmark(3));
    fs::remove_all(dir, ec);
}

} // namespace

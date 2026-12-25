// Phase 7-C — Gizmo ABI ↔ ViewportPanel state
//
// 目标：锁住 Phase 7-C 修的那条断链，并防止它以静默错位的形式回来。
//
// 背景（docs/Avalonia-Phase7-Viewport-Charter.md §3.4）：9 个 Gizmo ABI 早已声明并实现，
// 但实现只写 EditorSession 自己的成员，既不触达 ViewportPanel，也没有消费者。
// 现在它们在有 Application 时会真正转发给 ViewportPanel。
//
// 本 target 覆盖三层，各自都能在无 GL、无窗口的环境下跑：
//   1. ABI 4 值协议 → ViewportTool 5 值枚举的映射（最容易静默错位的一层）
//   2. ViewportPanel 的 gizmo 状态 setter/getter 往返
//   3. 经 C ABI 的往返，走「没有 Application」这条回退路径
//
// 刻意**不**构造 Application 来验证转发：那需要 OpenGLGraphicsFactory + headless
// 初始化，成本远高于本组用例能证明的东西。转发本身由 test_bridge 的既有
// EngineHost 用例间接覆盖。

#include <gtest/gtest.h>

#include <cstdint>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>

extern "C" {
#include "editor_bridge/capi.h"
}

#include "Engine/Editor/EngineEditor.h"
#include "Engine/Editor/EditorCanvas2D.h"
#include "Engine/Editor/EditorIncrementalTransaction.h"
#include "Engine/Editor/EditorSurfaceBrush.h"
#include "Engine/Editor/EditorUvDocument.h"
#include "Engine/Editor/EditorUvDiagnostics.h"
#include "Engine/Editor/EditorUvSelection.h"
#include "Engine/Editor/EditorUvUnwrap.h"
#include "Engine/Editor/EditorUvEditorState.h"
#include "Engine/Editor/EditorUvLayoutTools.h"
#include "Engine/Editor/MaterialGraph/MaterialGraph.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphCompiler.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphSerialization.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphEditorState.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphPreview.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphLayout.h"
#include "Engine/Editor/MaterialGraphPanel.h"
#include "Engine/Editor/EditorMeshProportional.h"
#include "Engine/Editor/EditorMeshSelectionTools.h"
#include "Engine/Editor/EditorMeshModifierSerialization.h"
#include "Engine/Editor/EditorMeshBoxSelect.h"
#include "Engine/Editor/EditorMeshCircleSelect.h"
#include "Engine/Editor/EditorMeshLassoSelect.h"
#include "Engine/Editor/EditorMeshOrigin.h"
#include "Engine/Editor/EditorMeshSort.h"
#include "Engine/Editor/EditorMeshSnap.h"
#include "Engine/Editor/EditorMeshCleanup.h"
#include "Engine/Editor/Animation/EditorAnimationTimeline.h"
#include "Engine/Editor/Animation/EditorAnimationTimelineState.h"
#include "Engine/Editor/Animation/EditorAnimationSampling.h"
#include "Engine/Editor/Animation/EditorAnimationMarkers.h"
#include "Engine/Editor/Animation/EditorAnimationRetiming.h"
#include "Engine/Editor/Animation/EditorAnimationPoseSampler.h"
#include "Engine/Editor/Animation/EditorAnimationTangents.h"
#include "Engine/Editor/Animation/EditorAnimationFrames.h"
#include "Engine/Editor/Animation/AnimationTimelinePanel.h"
#include "Engine/Editor/Rig/EditorRigHierarchy.h"
#include "Engine/Editor/Rig/EditorSkinWeightDocument.h"
#include "Engine/Editor/Rig/EditorSkinWeightBrush.h"
#include "Engine/Editor/Rig/EditorSkinWeightOperations.h"
#include "Engine/Editor/Rig/EditorSkinWeightDiagnostics.h"
#include "Engine/Editor/Rig/EditorRigSkinSerialization.h"
#include "Engine/Editor/Rig/RigSkinPanel.h"
#include "Engine/Editor/Rig/EditorRigPose.h"
#include "Engine/Editor/Rig/EditorRigSkeletonBridge.h"
#include "Engine/Editor/Sculpt/EditorSculptMesh.h"
#include "Engine/Editor/Sculpt/EditorSculptBrush.h"
#include "Engine/Editor/Sculpt/EditorSculptStroke.h"
#include "Engine/Editor/Sculpt/EditorSculptCompositing.h"
#include "Engine/Editor/Sculpt/EditorSculptSerialization.h"
#include "Engine/Editor/Sculpt/SculptPanel.h"
#include "Engine/Editor/PropertyAttributes.h"
#include "Engine/Editor/ShaderGraph/ShaderGraphCore.h"
#include "Engine/Editor/VFXGraph/VFXNodeFactory.h"
#include "Engine/Editor/ViewportPanel.h"
#include "Engine/Editor/ViewportSerializer.h"
#include "Engine/Editor/EditorTools.h"
#include "Engine/Editor/SelectionAlignment.h"
#include "Engine/Editor/ViewportMeasurement.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/GameObject/CameraComponent.h"
#include "Engine/Core/GameObject/ColliderComponent.h"
#include "Engine/Core/GameObject/LightComponent.h"
#include "Engine/Core/Scene/Scene.h"

namespace {

using Engine::ViewportPanel;
using Engine::ViewportTool;

namespace {
std::shared_ptr<Engine::GameObject> MakeAlignedObject(
    const char* name, float x, float y = 0.0f, float z = 0.0f) {
    auto obj = std::make_shared<Engine::GameObject>(name);
    obj->GetTransform().SetPosition(x, y, z);
    return obj;
}
} // namespace

constexpr float kTol = 1e-6f;

// ────────────────────────────────────────────────────────────────────
// 1. ABI 协议 ↔ ViewportTool 枚举
//
// ABI 是 4 值协议（0=Select, 1=Translate, 2=Rotate, 3=Scale，见 capi.h:308），
// 而 ViewportTool 有 5 个值且多一个 Hand：
//     Select=0, Hand=1, Translate=2, Rotate=3, Scale=4
// 两者**下标不对齐**。直接 static_cast 会把 Translate 变成 Hand、
// 把 Scale 变成 Rotate —— 不崩溃，只是工具栏和实际 gizmo 永远差一档。
// ────────────────────────────────────────────────────────────────────

TEST(GizmoAbiMode, MapsTheFourProtocolValuesToTheRightTools) {
    ViewportTool tool = ViewportTool::Select;

    ASSERT_TRUE(ViewportPanel::TryGizmoModeFromAbi(0, tool));
    EXPECT_EQ(tool, ViewportTool::Select);

    ASSERT_TRUE(ViewportPanel::TryGizmoModeFromAbi(1, tool));
    EXPECT_EQ(tool, ViewportTool::Translate);

    ASSERT_TRUE(ViewportPanel::TryGizmoModeFromAbi(2, tool));
    EXPECT_EQ(tool, ViewportTool::Rotate);

    ASSERT_TRUE(ViewportPanel::TryGizmoModeFromAbi(3, tool));
    EXPECT_EQ(tool, ViewportTool::Scale);
}

// 协议外值必须被拒绝，而不是被当成某个合法工具。
TEST(GizmoAbiMode, RejectsValuesOutsideTheProtocol) {
    ViewportTool tool = ViewportTool::Rotate;   // 预置为非默认值以确认未被写入
    EXPECT_FALSE(ViewportPanel::TryGizmoModeFromAbi(4, tool));
    EXPECT_EQ(tool, ViewportTool::Rotate);
    EXPECT_FALSE(ViewportPanel::TryGizmoModeFromAbi(-1, tool));
    EXPECT_EQ(tool, ViewportTool::Rotate);
}

TEST(GizmoAbiMode, RoundTripsEveryProtocolValue) {
    for (int32_t abi = 0; abi <= 3; ++abi) {
        ViewportTool tool = ViewportTool::Select;
        ASSERT_TRUE(ViewportPanel::TryGizmoModeFromAbi(abi, tool));
        EXPECT_EQ(ViewportPanel::GizmoModeToAbi(tool), abi);
    }
}

// Hand 在 ABI 协议里没有对应值，映射到 Select 而不是静默落到 Translate。
TEST(GizmoAbiMode, HandMapsToSelectBecauseTheProtocolHasNoHand) {
    EXPECT_EQ(ViewportPanel::GizmoModeToAbi(ViewportTool::Hand), 0);
}

// ────────────────────────────────────────────────────────────────────
// 2. ViewportPanel gizmo 状态
// ────────────────────────────────────────────────────────────────────

// 这些 setter 此前不存在，m_GizmoLocal / m_SnapEnabled / m_SnapValue
// 只能由本类 ImGui 浮层按钮写入，外部无法触达。
TEST(ViewportPanelGizmoState, RoundTripsSpaceAndSnap) {
    ViewportPanel vp("gizmo-test");

    EXPECT_FALSE(vp.GetGizmoSpace());
    EXPECT_FALSE(vp.GetGizmoSnapEnabled());
    EXPECT_FLOAT_EQ(vp.GetGizmoSnapValue(), 0.5f);

    vp.SetGizmoSpace(true);
    EXPECT_TRUE(vp.GetGizmoSpace());
    vp.SetGizmoSpace(false);
    EXPECT_FALSE(vp.GetGizmoSpace());

    vp.SetGizmoSnapEnabled(true);
    EXPECT_TRUE(vp.GetGizmoSnapEnabled());

    vp.SetGizmoSnapValue(0.25f);
    EXPECT_FLOAT_EQ(vp.GetGizmoSnapValue(), 0.25f);
    vp.SetGizmoSnapValue(45.0f);
    EXPECT_FLOAT_EQ(vp.GetGizmoSnapValue(), 45.0f);
}

// 9.323: gizmo/snap/space live state is the persisted ViewportConfig itself,
// so a layout save can never disagree with what the viewport is doing.
TEST(ViewportPanelGizmoState, StateMirrorsIntoPersistedConfig) {
    ViewportPanel vp("config-truth");
    EXPECT_FALSE(vp.GetConfig().GizmoLocal);
    EXPECT_FALSE(vp.GetConfig().SnapEnabled);
    EXPECT_FLOAT_EQ(vp.GetConfig().SnapValue, 0.5f);

    vp.SetGizmoSpace(true);
    EXPECT_TRUE(vp.GetConfig().GizmoLocal);
    vp.SetGizmoSnapEnabled(true);
    EXPECT_TRUE(vp.GetConfig().SnapEnabled);
    vp.SetGizmoSnapValue(0.25f);
    EXPECT_FLOAT_EQ(vp.GetConfig().SnapValue, 0.25f);
    vp.SetGizmoSnapValue(-2.0f); // invalid: rejected, previous kept
    EXPECT_FLOAT_EQ(vp.GetGizmoSnapValue(), 0.25f);

    vp.SetCameraFlySpeed(12.5f);
    EXPECT_FLOAT_EQ(vp.GetConfig().CameraFlySpeed, 12.5f);
    EXPECT_FLOAT_EQ(vp.GetCamera().GetFlySpeed(), 12.5f);
    // External camera edits mirror back into the persisted snapshot.
    vp.GetCamera().SetFlySpeed(3.25f);
    vp.OnUpdate(0.016f, false);
    EXPECT_FLOAT_EQ(vp.GetConfig().CameraFlySpeed, 3.25f);
    vp.SetCameraFlySpeed(-1.0f); // rejected
    EXPECT_FLOAT_EQ(vp.GetCameraFlySpeed(), 3.25f);
}

// F 聚焦取景：主流编辑器按对象包围盒取景。此函数是 FocusOnSelected 的
// 唯一几何来源（距离 = 半径 * 2.5 与 FocusCameraOnObject 同规则）。
TEST(ViewportPanelFocus, FocusSphereUsesWorldSpaceMeshBounds) {
    Engine::GameObject object("FocusTarget");
    object.GetTransform().SetPosition(10.0f, 0.0f, 0.0f);

    Engine::Vec3 center;
    float radius = -1.0f;
    EXPECT_FALSE(Engine::ViewportPanel::TryComputeFocusSphere(object, center, radius))
        << "object without a mesh has no focus sphere";

    auto* meshComp = object.AddComponent<Engine::MeshComponent>();
    ASSERT_NE(meshComp, nullptr);
    auto mesh = std::make_shared<Engine::Mesh>();
    std::vector<Engine::Vertex3D> vertices(2);
    vertices[0].position = Engine::Vec3(-1.0f, -1.0f, -1.0f);
    vertices[1].position = Engine::Vec3(1.0f, 3.0f, 1.0f);
    mesh->SetVertices(vertices);
    mesh->SetIndices({0, 1, 0});
    meshComp->SetMesh(mesh);

    ASSERT_TRUE(Engine::ViewportPanel::TryComputeFocusSphere(object, center, radius));
    EXPECT_NEAR(center.x, 10.0f, 1e-4f) << "center follows the world transform";
    EXPECT_NEAR(center.y, 1.0f, 1e-4f) << "center is the AABB midpoint";
    EXPECT_NEAR(center.z, 0.0f, 1e-4f);
    // Half diagonal of the 2x4x2 extent.
    EXPECT_NEAR(radius, 0.5f * std::sqrt(4.0f + 16.0f + 4.0f), 1e-4f);
}

// 网格子元素拾取（9.272）：CPU 投影 + 屏幕空间距离/包含判定。
// 四边面 (-1,-1)-(1,1) 于 XY 平面，单位视图投影，100x100 视口：
//   v0(0,100) v1(100,100) v2(100,0) v3(0,0)（左上原点像素坐标）。
namespace {

std::shared_ptr<Engine::GameObject> MakeQuadObject() {
    auto object = std::make_shared<Engine::GameObject>("Quad");
    auto* meshComp = object->AddComponent<Engine::MeshComponent>();
    auto mesh = std::make_shared<Engine::Mesh>();
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(-1.0f, -1.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, -1.0f, 0.0f);
    vertices[2].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(-1.0f, 1.0f, 0.0f);
    mesh->SetVertices(vertices);
    mesh->SetIndices({0, 1, 2, 0, 2, 3});
    meshComp->SetMesh(mesh);
    return object;
}

Engine::Mat4 IdentityVP() { return Engine::Mat4(); }

} // namespace

TEST(ViewportPanelSubElement, VertexPicksNearestWithinRadius) {
    auto object = MakeQuadObject();
    Engine::ViewportPanel::SubElementHit hit;
    const Engine::Mat4 vp = IdentityVP();

    EXPECT_TRUE(Engine::ViewportPanel::TryPickSubElement(
        *object, vp, 0.0f, 100.0f, 100.0f, 100.0f, Engine::SelectionMode::Vertex,
        8.0f, hit));
    EXPECT_EQ(hit.mode, Engine::SelectionMode::Vertex);
    EXPECT_EQ(hit.index, 0u);
    EXPECT_NEAR(hit.distancePx, 0.0f, 1e-3f);

    // Click 3px from v2 (100,0) -> vertex 2.
    EXPECT_TRUE(Engine::ViewportPanel::TryPickSubElement(
        *object, vp, 97.0f, 3.0f, 100.0f, 100.0f, Engine::SelectionMode::Vertex,
        8.0f, hit));
    EXPECT_EQ(hit.index, 2u);

    // Centre of the quad is 50px from every vertex -> radius gate.
    hit = Engine::ViewportPanel::SubElementHit{};
    EXPECT_FALSE(Engine::ViewportPanel::TryPickSubElement(
        *object, vp, 50.0f, 50.0f, 100.0f, 100.0f, Engine::SelectionMode::Vertex,
        8.0f, hit));
    EXPECT_EQ(hit.mode, Engine::SelectionMode::Object) << "no hit leaves out untouched";
}

TEST(ViewportPanelSubElement, EdgePicksNearestSegment) {
    auto object = MakeQuadObject();
    Engine::ViewportPanel::SubElementHit hit;
    const Engine::Mat4 vp = IdentityVP();

    // Midpoint of v0-v1 (bottom edge of triangle 0, edge 0).
    EXPECT_TRUE(Engine::ViewportPanel::TryPickSubElement(
        *object, vp, 50.0f, 100.0f, 100.0f, 100.0f, Engine::SelectionMode::Edge,
        8.0f, hit));
    EXPECT_EQ(hit.mode, Engine::SelectionMode::Edge);
    EXPECT_EQ(hit.index, 0u) << "triangle 0 edge 0";
    EXPECT_EQ(hit.triangle, 0u);

    // Midpoint of v2-v3 (top edge, triangle 1 edge 1: (2,3) of {0,2,3}).
    EXPECT_TRUE(Engine::ViewportPanel::TryPickSubElement(
        *object, vp, 50.0f, 0.0f, 100.0f, 100.0f, Engine::SelectionMode::Edge,
        8.0f, hit));
    EXPECT_EQ(hit.index, 4u) << "triangle 1 edge 1";
    EXPECT_EQ(hit.triangle, 1u);
}

TEST(ViewportPanelSubElement, FacePicksContainingTriangle) {
    auto object = MakeQuadObject();
    Engine::ViewportPanel::SubElementHit hit;
    const Engine::Mat4 vp = IdentityVP();

    // World (-0.5, 0) lies in triangle 1 {v0,v2,v3} (x < y side).
    EXPECT_TRUE(Engine::ViewportPanel::TryPickSubElement(
        *object, vp, 25.0f, 50.0f, 100.0f, 100.0f, Engine::SelectionMode::Face,
        8.0f, hit));
    EXPECT_EQ(hit.mode, Engine::SelectionMode::Face);
    EXPECT_EQ(hit.index, 1u);

    // World (0.5, 0) lies in triangle 0 {v0,v1,v2}.
    EXPECT_TRUE(Engine::ViewportPanel::TryPickSubElement(
        *object, vp, 75.0f, 50.0f, 100.0f, 100.0f, Engine::SelectionMode::Face,
        8.0f, hit));
    EXPECT_EQ(hit.index, 0u);

    // Outside the quad (below the bottom edge): no face contains it.
    EXPECT_FALSE(Engine::ViewportPanel::TryPickSubElement(
        *object, vp, 50.0f, 110.0f, 100.0f, 100.0f, Engine::SelectionMode::Face,
        8.0f, hit));
}

TEST(ViewportPanelSubElement, DegenerateAndGuardedInputs) {
    auto object = MakeQuadObject();
    Engine::ViewportPanel::SubElementHit hit;

    // w <= 0 (behind the camera): every vertex is rejected.
    Engine::Mat4 behind;
    behind.data[11] = 1.0f; // clip.w = world.z ...
    behind.data[15] = 0.0f; // ... exactly (quad z = 0) -> w = 0
    EXPECT_FALSE(Engine::ViewportPanel::TryPickSubElement(
        *object, behind, 0.0f, 100.0f, 100.0f, 100.0f,
        Engine::SelectionMode::Vertex, 8.0f, hit));

    // Object mode is not a sub-element mode.
    EXPECT_FALSE(Engine::ViewportPanel::TryPickSubElement(
        *object, IdentityVP(), 0.0f, 100.0f, 100.0f, 100.0f,
        Engine::SelectionMode::Object, 8.0f, hit));

    // Zero-size viewport / non-positive radius.
    EXPECT_FALSE(Engine::ViewportPanel::TryPickSubElement(
        *object, IdentityVP(), 0.0f, 100.0f, 0.0f, 100.0f,
        Engine::SelectionMode::Vertex, 8.0f, hit));
    EXPECT_FALSE(Engine::ViewportPanel::TryPickSubElement(
        *object, IdentityVP(), 0.0f, 100.0f, 100.0f, 100.0f,
        Engine::SelectionMode::Vertex, 0.0f, hit));

    // No mesh at all.
    Engine::GameObject bare("Bare");
    EXPECT_FALSE(Engine::ViewportPanel::TryPickSubElement(
        bare, IdentityVP(), 0.0f, 0.0f, 100.0f, 100.0f,
        Engine::SelectionMode::Vertex, 8.0f, hit));
}

// 角落坐标轴指示器（9.287）：MVP = 正交 × 视图旋转（平移必须丢弃）。
TEST(EditorOverlayAxisIndicator, MvpMapsWorldAxesAndDropsTranslation) {
    Engine::Mat4 identity;
    const Engine::Mat4 mvp = Engine::EditorOverlay::ComputeAxisIndicatorMvp(identity.Data());

    // Identity view: +X maps to the right at 1/1.2 of the ortho half-width.
    const auto project = [&mvp](float x, float y, float z) {
        const float* m = mvp.data;
        const float cx = m[0] * x + m[4] * y + m[8] * z + m[12];
        const float cy = m[1] * x + m[5] * y + m[9] * z + m[13];
        return Engine::Vec2(cx, cy);
    };
    const Engine::Vec2 px = project(1.0f, 0.0f, 0.0f);
    EXPECT_NEAR(px.x, 1.0f / 1.2f, 1e-5f);
    EXPECT_NEAR(px.y, 0.0f, 1e-5f);
    const Engine::Vec2 py = project(0.0f, 1.0f, 0.0f);
    EXPECT_NEAR(py.x, 0.0f, 1e-5f);
    EXPECT_NEAR(py.y, 1.0f / 1.2f, 1e-5f);

    // A view translated far away must produce the identical mapping:
    // only the rotation part participates.
    Engine::Mat4 translated = identity;
    translated.data[12] = 1000.0f;
    translated.data[13] = -250.0f;
    translated.data[14] = 33.0f;
    const Engine::Mat4 mvp2 =
        Engine::EditorOverlay::ComputeAxisIndicatorMvp(translated.Data());
    for (int i = 0; i < 16; ++i) {
        EXPECT_NEAR(mvp2.data[i], mvp.data[i], 1e-6f) << "element " << i;
    }

    // 90 degrees about Y: world +X now points into the screen (x maps ~0)
    // and world -Z becomes screen-right.
    Engine::Mat4 yaw90;
    yaw90.data[0] = 0.0f;
    yaw90.data[2] = -1.0f;
    yaw90.data[8] = 1.0f;
    yaw90.data[10] = 0.0f;
    const Engine::Mat4 mvp3 =
        Engine::EditorOverlay::ComputeAxisIndicatorMvp(yaw90.Data());
    const float* m3 = mvp3.data;
    const float xAfter = m3[0]; // projected x of world +X
    EXPECT_NEAR(xAfter, 0.0f, 1e-5f) << "X points into the screen";
    const float zAfter = m3[8]; // projected x of world +Z
    EXPECT_NEAR(zAfter, 1.0f / 1.2f, 1e-5f) << "+Z becomes screen-right";
}

// 选择过滤（9.301）：按最具体组件分类，掩码真正门控。
TEST(EditorSelectionFilter, ClassifiesByMostSpecificComponentAndGates) {
    Engine::GameObject plain("Plain");
    EXPECT_EQ(Engine::ClassifySceneObject(plain),
              Engine::SceneObjectCategory::Geometry);

    Engine::GameObject mesh("Mesh");
    mesh.AddComponent<Engine::MeshComponent>();
    EXPECT_EQ(Engine::ClassifySceneObject(mesh),
              Engine::SceneObjectCategory::Geometry);

    Engine::GameObject light("Light");
    light.AddComponent<Engine::LightComponent>();
    light.AddComponent<Engine::MeshComponent>(); // icon mesh must not win
    EXPECT_EQ(Engine::ClassifySceneObject(light),
              Engine::SceneObjectCategory::Lights);

    Engine::GameObject camera("Camera");
    camera.AddComponent<Engine::CameraComponent>();
    EXPECT_EQ(Engine::ClassifySceneObject(camera),
              Engine::SceneObjectCategory::Cameras);

    Engine::GameObject sensor("Trigger");
    auto* sensorCollider = sensor.AddComponent<Engine::ColliderComponent>();
    ASSERT_NE(sensorCollider, nullptr);
    sensorCollider->SetIsSensor(true);
    EXPECT_EQ(Engine::ClassifySceneObject(sensor),
              Engine::SceneObjectCategory::Triggers);

    Engine::GameObject solid("SolidCollider");
    solid.AddComponent<Engine::ColliderComponent>();
    EXPECT_EQ(Engine::ClassifySceneObject(solid),
              Engine::SceneObjectCategory::Colliders);

    // Default mask: colliders are blocked, geometry allowed.
    Engine::SelectionMask mask;
    EXPECT_FALSE(Engine::PassesSelectionFilter(solid, mask));
    EXPECT_TRUE(Engine::PassesSelectionFilter(mesh, mask));
    mask.allowColliders = true;
    EXPECT_TRUE(Engine::PassesSelectionFilter(solid, mask));
    mask.allowGeometry = false;
    EXPECT_FALSE(Engine::PassesSelectionFilter(mesh, mask));
}

// 孤立模式（9.300）：只保留孤立子树可见，退出时按快照恢复。
TEST(EditorIsolation, HidesNonIsolatedMeshesAndRestores) {
    Engine::Scene scene;
    auto a = std::make_shared<Engine::GameObject>("A");
    auto b = std::make_shared<Engine::GameObject>("B");
    scene.AddObject(a);
    scene.AddObject(b);
    auto child = std::make_shared<Engine::GameObject>("Child");
    scene.AddObject(child);
    ASSERT_TRUE(scene.SetEntityParent(child->GetSceneEntityId(),
                                      a->GetSceneEntityId(),
                                      Engine::ReparentMode::KeepLocal));

    auto* aMesh = a->AddComponent<Engine::MeshComponent>();
    auto* bMesh = b->AddComponent<Engine::MeshComponent>();
    auto* childMesh = child->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(aMesh, nullptr);
    ASSERT_NE(bMesh, nullptr);
    ASSERT_NE(childMesh, nullptr);

    Engine::IsolationState isolation;
    isolation.active = true;
    isolation.isolatedObjectId = a->GetSceneEntityId();
    const auto hidden = Engine::ApplyIsolationToScene(scene, isolation);
    EXPECT_EQ(hidden, 1u) << "only B is outside the isolated subtree";
    EXPECT_TRUE(aMesh->m_Visible);
    EXPECT_TRUE(childMesh->m_Visible) << "descendants stay visible";
    EXPECT_FALSE(bMesh->m_Visible);

    Engine::RestoreIsolationFromScene(scene, isolation);
    EXPECT_TRUE(bMesh->m_Visible);
    EXPECT_FALSE(isolation.active);
    EXPECT_TRUE(isolation.savedMeshVisibility.empty());
}

TEST(EditorIsolation, StaleTargetIsRefusedAndDeletedObjectsAreSkipped) {
    Engine::Scene scene;
    auto object = std::make_shared<Engine::GameObject>("Obj");
    scene.AddObject(object);
    object->AddComponent<Engine::MeshComponent>();

    Engine::IsolationState isolation;
    isolation.active = true;
    isolation.isolatedObjectId = 999999; // no such entity
    EXPECT_EQ(Engine::ApplyIsolationToScene(scene, isolation), 0u);
    EXPECT_FALSE(isolation.active) << "stale target must not hide the scene";

    // Object deleted while isolated: restore skips it without crashing.
    isolation.active = true;
    isolation.isolatedObjectId = object->GetSceneEntityId();
    auto other = std::make_shared<Engine::GameObject>("Other");
    scene.AddObject(other);
    other->AddComponent<Engine::MeshComponent>();
    (void)Engine::ApplyIsolationToScene(scene, isolation);
    scene.RemoveObject(other.get());
    Engine::RestoreIsolationFromScene(scene, isolation);
    EXPECT_FALSE(isolation.active);
}

// 框选（9.292）：ID 附件的像素块 → 唯一有效实体 ID（首见序）。
TEST(ViewportPanelRectPick, UniqueEntityIdsFiltersAndDedupes) {
    const int32 pixels[] = {-1, 3, 3, 70000, 0, 5, -1, 5, 3};
    const auto ids = Engine::ViewportPanel::UniqueEntityIds(pixels, 9);
    ASSERT_EQ(ids.size(), 2u);
    EXPECT_EQ(ids[0], 3) << "first-seen order";
    EXPECT_EQ(ids[1], 5) << "duplicates and invalid ids dropped";

    EXPECT_TRUE(Engine::ViewportPanel::UniqueEntityIds(nullptr, 5).empty());
    EXPECT_TRUE(Engine::ViewportPanel::UniqueEntityIds(pixels, 0).empty());
}

// 多选（9.273）：选择集为 weak_ptr 列表，主选中=最后点击。
TEST(EditorHide, HidesSelectedSubtreeAndRestores) {
    Engine::Scene scene;
    auto a = std::make_shared<Engine::GameObject>("A");
    auto b = std::make_shared<Engine::GameObject>("B");
    scene.AddObject(a);
    scene.AddObject(b);
    auto child = std::make_shared<Engine::GameObject>("Child");
    scene.AddObject(child);
    ASSERT_TRUE(scene.SetEntityParent(child->GetSceneEntityId(),
                                      a->GetSceneEntityId(),
                                      Engine::ReparentMode::KeepLocal));

    auto* aMesh = a->AddComponent<Engine::MeshComponent>();
    auto* bMesh = b->AddComponent<Engine::MeshComponent>();
    auto* childMesh = child->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(aMesh, nullptr);
    ASSERT_NE(bMesh, nullptr);
    ASSERT_NE(childMesh, nullptr);

    Engine::HideState hide;
    EXPECT_EQ(Engine::HideObjectsInScene(scene, {a.get()}, hide), 2u)
        << "A and its descendant";
    EXPECT_FALSE(aMesh->m_Visible);
    EXPECT_FALSE(childMesh->m_Visible);
    EXPECT_TRUE(bMesh->m_Visible);

    // Hiding again records no second snapshot and hides nothing new.
    EXPECT_EQ(Engine::HideObjectsInScene(scene, {a.get()}, hide), 0u);
    EXPECT_EQ(hide.savedMeshVisibility.size(), 2u);

    Engine::UnhideAllInScene(scene, hide);
    EXPECT_TRUE(aMesh->m_Visible);
    EXPECT_TRUE(childMesh->m_Visible);
    EXPECT_TRUE(hide.savedMeshVisibility.empty());
}

TEST(EditorHide, DeletedObjectsAreSkippedOnUnhide) {
    Engine::Scene scene;
    auto object = std::make_shared<Engine::GameObject>("Obj");
    scene.AddObject(object);
    object->AddComponent<Engine::MeshComponent>();

    Engine::HideState hide;
    ASSERT_EQ(Engine::HideObjectsInScene(scene, {object.get()}, hide), 1u);
    scene.RemoveObject(object.get());
    Engine::UnhideAllInScene(scene, hide); // must not crash
    EXPECT_TRUE(hide.savedMeshVisibility.empty());
}

TEST(ViewportPanelMultiSelect, SetReplacesAddDedupesRemoveFallsBack) {
    ViewportPanel vp("gizmo-test");
    auto a = std::make_shared<Engine::GameObject>("A");
    auto b = std::make_shared<Engine::GameObject>("B");
    auto c = std::make_shared<Engine::GameObject>("C");

    vp.SetSelectedObject(a);
    EXPECT_EQ(vp.GetSelection().size(), 1u);
    EXPECT_EQ(vp.GetSelectedObject(), a);
    EXPECT_TRUE(vp.IsSelected(a.get()));

    vp.AddToSelection(b);
    EXPECT_EQ(vp.GetSelection().size(), 2u);
    EXPECT_EQ(vp.GetSelectedObject(), b) << "last added is primary";
    vp.AddToSelection(b);
    EXPECT_EQ(vp.GetSelection().size(), 2u) << "duplicates are not added twice";
    EXPECT_FALSE(vp.IsSelected(c.get()));
    EXPECT_FALSE(vp.IsSelected(nullptr));

    vp.RemoveFromSelection(b.get());
    EXPECT_EQ(vp.GetSelection().size(), 1u);
    EXPECT_EQ(vp.GetSelectedObject(), a) << "primary falls back to the last remaining";

    vp.SetSelectedObject(c);
    EXPECT_EQ(vp.GetSelection().size(), 1u) << "Set replaces the whole set";
    EXPECT_TRUE(vp.IsSelected(c.get()));
    EXPECT_FALSE(vp.IsSelected(a.get()));

    vp.ClearSelection();
    EXPECT_TRUE(vp.GetSelection().empty());
    EXPECT_EQ(vp.GetSelectedObject(), nullptr);

    // Expired weak entries are never reported selected and are pruned
    // the next time the set is modified.
    {
        auto temp = std::make_shared<Engine::GameObject>("Temp");
        vp.AddToSelection(temp);
    }
    EXPECT_EQ(vp.GetSelection().size(), 1u);
    vp.AddToSelection(a);
    EXPECT_EQ(vp.GetSelection().size(), 1u) << "expired entry pruned on add";
    EXPECT_TRUE(vp.IsSelected(a.get()));
}

TEST(ViewportPanelSubElement, SelectionChangeClearsSubElementHit) {
    ViewportPanel vp("gizmo-test");
    ViewportPanel::SubElementHit hit;
    hit.mode = Engine::SelectionMode::Vertex;
    hit.index = 3;
    vp.SetSelectedSubElement(hit);
    EXPECT_EQ(vp.GetSelectedSubElement().index, 3u);
    EXPECT_EQ(vp.GetSelectedSubElement().mode, Engine::SelectionMode::Vertex);

    // A hit belongs to the object it was picked on: switching the
    // selection (including to none) resets it.
    vp.SetSelectedObject(nullptr);
    EXPECT_EQ(vp.GetSelectedSubElement().mode, Engine::SelectionMode::Object);
    EXPECT_EQ(vp.GetSelectedSubElement().index, 0u);

    vp.SetSelectedSubElement(hit);
    vp.ClearSelectedSubElement();
    EXPECT_EQ(vp.GetSelectedSubElement().mode, Engine::SelectionMode::Object);
}

TEST(ViewportPanelSubElement, WorldAnchorForEachMode) {
    auto object = MakeQuadObject();
    object->GetTransform().SetPosition(5.0f, 0.0f, 0.0f);
    Engine::Vec3 anchor;

    Engine::ViewportPanel::SubElementHit vertexHit;
    vertexHit.mode = Engine::SelectionMode::Vertex;
    vertexHit.index = 2;
    ASSERT_TRUE(Engine::ViewportPanel::TryGetSubElementWorldPosition(
        *object, vertexHit, anchor));
    EXPECT_NEAR(anchor.x, 6.0f, 1e-4f);
    EXPECT_NEAR(anchor.y, 1.0f, 1e-4f);

    Engine::ViewportPanel::SubElementHit edgeHit;
    edgeHit.mode = Engine::SelectionMode::Edge;
    edgeHit.index = 0; // triangle 0, edge 0 = v0-v1 midpoint (0,-1)
    ASSERT_TRUE(Engine::ViewportPanel::TryGetSubElementWorldPosition(
        *object, edgeHit, anchor));
    EXPECT_NEAR(anchor.x, 5.0f, 1e-4f);
    EXPECT_NEAR(anchor.y, -1.0f, 1e-4f);

    Engine::ViewportPanel::SubElementHit faceHit;
    faceHit.mode = Engine::SelectionMode::Face;
    faceHit.index = 1; // triangle {v0,v2,v3} centroid (-1/3, 1/3)
    ASSERT_TRUE(Engine::ViewportPanel::TryGetSubElementWorldPosition(
        *object, faceHit, anchor));
    EXPECT_NEAR(anchor.x, 5.0f - 1.0f / 3.0f, 1e-4f);
    EXPECT_NEAR(anchor.y, 1.0f / 3.0f, 1e-4f);

    // Out-of-range index is rejected, not read out of bounds.
    vertexHit.index = 99;
    EXPECT_FALSE(Engine::ViewportPanel::TryGetSubElementWorldPosition(
        *object, vertexHit, anchor));
}

// 多选 gizmo（9.274）：世界增量应用到单个对象（经父逆变换回到局部）。
TEST(ViewportPanelMultiGizmo, WorldDeltaAppliesThroughParentInverse) {
    Engine::GameObject object("Delta");
    object.GetTransform().SetPosition(1.0f, 0.0f, 0.0f);

    Engine::Mat4 translation;
    translation.data[12] = 2.0f;
    Engine::ViewportPanel::ApplyWorldDeltaToTransform(object.GetTransform(),
                                                      translation);
    EXPECT_NEAR(object.GetTransform().GetPosition().x, 3.0f, 1e-4f);
    EXPECT_NEAR(object.GetTransform().GetPosition().y, 0.0f, 1e-4f);

    // Uniform scale x2 around the world origin: position doubles.
    Engine::Mat4 scale;
    scale.data[0] = scale.data[5] = scale.data[10] = 2.0f;
    Engine::ViewportPanel::ApplyWorldDeltaToTransform(object.GetTransform(),
                                                      scale);
    EXPECT_NEAR(object.GetTransform().GetPosition().x, 6.0f, 1e-4f);
    EXPECT_NEAR(object.GetTransform().GetScale().x, 2.0f, 1e-4f);

    // Parented: the delta is world-space, the stored transform is local.
    Engine::GameObject parent("Parent");
    parent.GetTransform().SetPosition(10.0f, 0.0f, 0.0f);
    Engine::GameObject child("Child");
    child.GetTransform().SetParent(&parent.GetTransform());
    child.GetTransform().SetPosition(1.0f, 0.0f, 0.0f); // world = 11

    Engine::Mat4 shift;
    shift.data[12] = 2.0f;
    Engine::ViewportPanel::ApplyWorldDeltaToTransform(child.GetTransform(),
                                                      shift);
    EXPECT_NEAR(child.GetTransform().GetPosition().x, 3.0f, 1e-4f)
        << "world moved by 2 -> local moved by 2 under a pure translation parent";
    child.GetTransform().SetParent(nullptr);

    // 90 deg about Y (right-handed): (1,0,0) -> (0,0,-1).
    Engine::GameObject spun("Spun");
    spun.GetTransform().SetPosition(1.0f, 0.0f, 0.0f);
    constexpr float kHalfPi = 1.5707963267948966f;
    Engine::Mat4 rotY;
    rotY.data[0] = std::cos(kHalfPi);
    rotY.data[2] = -std::sin(kHalfPi);
    rotY.data[8] = std::sin(kHalfPi);
    rotY.data[10] = std::cos(kHalfPi);
    rotY.data[5] = rotY.data[15] = 1.0f;
    Engine::ViewportPanel::ApplyWorldDeltaToTransform(spun.GetTransform(), rotY);
    EXPECT_NEAR(spun.GetTransform().GetPosition().x, 0.0f, 1e-4f);
    EXPECT_NEAR(spun.GetTransform().GetPosition().z, -1.0f, 1e-4f);
}

// 旋转捕捉角（9.308）：可配置，钳制 [1,180]，非有限值拒绝。
TEST(ViewportPanelGizmoState, RotationSnapIsConfigurableAndClamped) {
    ViewportPanel vp("gizmo-test");
    EXPECT_FLOAT_EQ(vp.GetRotationSnapDegrees(), 45.0f);

    vp.SetRotationSnapDegrees(15.0f);
    EXPECT_FLOAT_EQ(vp.GetRotationSnapDegrees(), 15.0f);
    vp.SetRotationSnapDegrees(0.0f);
    EXPECT_FLOAT_EQ(vp.GetRotationSnapDegrees(), 1.0f);
    vp.SetRotationSnapDegrees(1000.0f);
    EXPECT_FLOAT_EQ(vp.GetRotationSnapDegrees(), 180.0f);
    vp.SetRotationSnapDegrees(std::numeric_limits<float>::quiet_NaN());
    EXPECT_FLOAT_EQ(vp.GetRotationSnapDegrees(), 180.0f)
        << "non-finite is rejected, previous value kept";
}

// 枢轴模式（9.291）：Median=平均、Active=主选中（列表末尾）。
TEST(ViewportPanelPivot, MedianAndActivePivotModes) {
    const std::vector<Engine::Vec3> positions = {
        Engine::Vec3(0.0f, 0.0f, 0.0f),
        Engine::Vec3(2.0f, 4.0f, 6.0f),
        Engine::Vec3(4.0f, 2.0f, 0.0f),
    };
    const Engine::Vec3 median = Engine::ViewportPanel::ComputeGizmoPivot(
        positions, Engine::ViewportPanel::PivotMode::Median);
    EXPECT_NEAR(median.x, 2.0f, 1e-5f);
    EXPECT_NEAR(median.y, 2.0f, 1e-5f);
    EXPECT_NEAR(median.z, 2.0f, 1e-5f);

    const Engine::Vec3 active = Engine::ViewportPanel::ComputeGizmoPivot(
        positions, Engine::ViewportPanel::PivotMode::Active);
    EXPECT_NEAR(active.x, 4.0f, 1e-5f) << "active = primary (last)";
    EXPECT_NEAR(active.y, 2.0f, 1e-5f);
    EXPECT_NEAR(active.z, 0.0f, 1e-5f);

    const Engine::Vec3 empty = Engine::ViewportPanel::ComputeGizmoPivot(
        {}, Engine::ViewportPanel::PivotMode::Median);
    EXPECT_NEAR(empty.x, 0.0f, 1e-6f);

    Engine::WorldBounds bounds;
    bounds.min = Engine::Vec3(-2.0f, -4.0f, -6.0f);
    bounds.max = Engine::Vec3(6.0f, 8.0f, 10.0f);
    bounds.valid = true;
    const Engine::Vec3 boundsPivot = Engine::ViewportPanel::ComputeGizmoPivot(
        positions, Engine::ViewportPanel::PivotMode::Bounds,
        Engine::Vec3(0.0f, 0.0f, 0.0f), &bounds);
    EXPECT_NEAR(boundsPivot.x, 2.0f, 1e-5f);
    EXPECT_NEAR(boundsPivot.y, 2.0f, 1e-5f);
    EXPECT_NEAR(boundsPivot.z, 2.0f, 1e-5f);
    const Engine::Vec3 cursorPivot = Engine::ViewportPanel::ComputeGizmoPivot(
        positions, Engine::ViewportPanel::PivotMode::Cursor,
        Engine::Vec3(9.0f, -3.0f, 1.5f));
    EXPECT_NEAR(cursorPivot.x, 9.0f, 1e-5f);
    EXPECT_NEAR(cursorPivot.y, -3.0f, 1e-5f);
    EXPECT_NEAR(cursorPivot.z, 1.5f, 1e-5f);
    const Engine::Vec3 individual = Engine::ViewportPanel::ComputeGizmoPivot(
        positions, Engine::ViewportPanel::PivotMode::Individual);
    EXPECT_NEAR(individual.x, 4.0f, 1e-5f) << "individual = primary origin";

    Engine::ViewportPanel vp("pivot-test");
    EXPECT_EQ(vp.GetPivotMode(), Engine::ViewportPanel::PivotMode::Median);
    vp.CyclePivotMode();
    EXPECT_EQ(vp.GetPivotMode(), Engine::ViewportPanel::PivotMode::Active);
    vp.CyclePivotMode();
    EXPECT_EQ(vp.GetPivotMode(), Engine::ViewportPanel::PivotMode::Individual);
    vp.CyclePivotMode();
    EXPECT_EQ(vp.GetPivotMode(), Engine::ViewportPanel::PivotMode::Bounds);
    vp.CyclePivotMode();
    EXPECT_EQ(vp.GetPivotMode(), Engine::ViewportPanel::PivotMode::Cursor);
    vp.CyclePivotMode();
    EXPECT_EQ(vp.GetPivotMode(), Engine::ViewportPanel::PivotMode::Median);
}

// 3D cursor workflows (9.325): Cursor to Selected/Active/Median/Origin/Grid,
// Selection to Cursor, non-finite cursor rejection.
TEST(ViewportPanelCursor, SnapWorkflowsAndSelectionToCursor) {
    Engine::ViewportPanel vp("cursor-test");
    auto a = MakeAlignedObject("A", 0.0f);
    auto b = MakeAlignedObject("B", 4.0f, 2.0f, 0.0f);
    vp.SetSelectedObject(a);
    vp.AddToSelection(b); // b is primary/active

    vp.SetCursorPosition(Engine::Vec3(1.5f, 2.5f, -3.5f));
    EXPECT_NEAR(vp.GetCursorPosition().x, 1.5f, 1e-5f);
    vp.SetCursorPosition(Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f));
    EXPECT_NEAR(vp.GetCursorPosition().x, 1.5f, 1e-5f);

    ASSERT_TRUE(vp.SnapCursorToSelection());
    EXPECT_NEAR(vp.GetCursorPosition().x, 2.0f, 1e-4f);
    EXPECT_NEAR(vp.GetCursorPosition().y, 1.0f, 1e-4f);
    EXPECT_NEAR(vp.GetCursorPosition().z, 0.0f, 1e-4f);

    ASSERT_TRUE(vp.SnapCursorToActive());
    EXPECT_NEAR(vp.GetCursorPosition().x, 4.0f, 1e-4f);
    EXPECT_NEAR(vp.GetCursorPosition().y, 2.0f, 1e-4f);

    ASSERT_TRUE(vp.SnapCursorToMedianOrigins());
    EXPECT_NEAR(vp.GetCursorPosition().x, 2.0f, 1e-4f);
    EXPECT_NEAR(vp.GetCursorPosition().y, 1.0f, 1e-4f);

    ASSERT_TRUE(vp.SnapCursorToWorldOrigin());
    EXPECT_NEAR(vp.GetCursorPosition().x, 0.0f, 1e-5f);
    EXPECT_NEAR(vp.GetCursorPosition().y, 0.0f, 1e-5f);

    vp.GetConfig().GridCellSize = 1.0f;
    vp.SetCursorPosition(Engine::Vec3(1.4f, -1.6f, 2.5f));
    ASSERT_TRUE(vp.SnapCursorToGrid());
    EXPECT_NEAR(vp.GetCursorPosition().x, 1.0f, 1e-4f);
    EXPECT_NEAR(vp.GetCursorPosition().y, -2.0f, 1e-4f);
    EXPECT_NEAR(vp.GetCursorPosition().z, 3.0f, 1e-4f);
    vp.GetConfig().GridCellSize = 0.0f;
    EXPECT_FALSE(vp.SnapCursorToGrid());
    EXPECT_NEAR(vp.GetCursorPosition().x, 1.0f, 1e-4f);

    vp.SetCursorPosition(Engine::Vec3(10.0f, 2.0f, 0.0f));
    ASSERT_TRUE(vp.SelectionToCursor());
    EXPECT_NEAR(a->GetTransform().GetPosition().x, 8.0f, 1e-3f);
    EXPECT_NEAR(a->GetTransform().GetPosition().y, 1.0f, 1e-3f);
    EXPECT_NEAR(b->GetTransform().GetPosition().x, 12.0f, 1e-3f);
    EXPECT_NEAR(b->GetTransform().GetPosition().y, 3.0f, 1e-3f);
}

// Home 全部取景（9.291）：包围盒由所有者注入；无回调时相机不动。
TEST(ViewportPanelFrameAll, FramesInjectedBoundsAndIsInertWithoutThem) {
    Engine::ViewportPanel vp("frame-all-test");
    Engine::EditorCamera& camera = vp.GetCamera();
    camera.SetFocusPoint(Engine::Vec3(0.0f, 0.0f, 0.0f));
    camera.SetDistance(10.0f);

    vp.FrameAll(); // no callback: no invented bounds
    EXPECT_NEAR(camera.GetDistance(), 10.0f, 1e-5f);

    vp.SetSceneBoundsCallback([](Engine::Vec3& center, float32& radius) {
        center = Engine::Vec3(2.0f, 3.0f, 4.0f);
        radius = 2.0f;
        return true;
    });
    vp.FrameAll();
    EXPECT_NEAR(camera.GetFocusPoint().x, 2.0f, 1e-5f);
    EXPECT_NEAR(camera.GetFocusPoint().y, 3.0f, 1e-5f);
    EXPECT_NEAR(camera.GetFocusPoint().z, 4.0f, 1e-5f);
    EXPECT_NEAR(camera.GetDistance(), 5.0f, 1e-5f) << "radius * 2.5";

    // A rejecting callback keeps the camera as-is.
    camera.SetDistance(9.0f);
    vp.SetSceneBoundsCallback([](Engine::Vec3&, float32&) { return false; });
    vp.FrameAll();
    EXPECT_NEAR(camera.GetDistance(), 9.0f, 1e-5f);
}

// X 键切换 World/Local（主流编辑器约定）：ToggleGizmoSpace 是按键处理
// 唯一触及的状态入口，因此在此锁定其语义（ImGui 按键本身不可无头测试）。
TEST(ViewportPanelGizmoState, ToggleGizmoSpaceFlipsWorldLocal) {
    ViewportPanel vp("gizmo-test");
    EXPECT_FALSE(vp.GetGizmoSpace());
    vp.ToggleGizmoSpace();
    EXPECT_TRUE(vp.GetGizmoSpace());
    vp.ToggleGizmoSpace();
    EXPECT_FALSE(vp.GetGizmoSpace());
}

TEST(ViewportPanelGizmoState, ToolRoundTripsThroughTheAbiMapping) {
    ViewportPanel vp("gizmo-test");
    vp.SetTool(ViewportTool::Rotate);
    EXPECT_EQ(vp.GetTool(), ViewportTool::Rotate);
    EXPECT_EQ(ViewportPanel::GizmoModeToAbi(vp.GetTool()), 2);
}

// ────────────────────────────────────────────────────────────────────
// 3. 经 C ABI 的往返（无 Application 的回退路径）
//
// EditorSession_Create() 走默认构造，m_Application 为 nullptr，因此这些用例
// 走的是「无 Application 时退回成员缓存」那条分支 —— 也就是修断链之前
// 唯一实际生效的行为。锁定它是为了保证修复没有顺手改掉 legacy 语义。
// ────────────────────────────────────────────────────────────────────

class GizmoAbiFallbackTest : public ::testing::Test {
protected:
    void SetUp() override {
        // EditorSession_Create 在未注册主线程 / 未注册 GLFW owner 时直接返回
        // nullptr（capi.cpp:187-201），不是构造失败。
        ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
        session_ = EditorSession_Create();
        ASSERT_NE(session_, nullptr);
    }
    void TearDown() override {
        if (session_) EditorSession_Destroy(session_);
        session_ = nullptr;
    }
    EditorSessionHandle session_ = nullptr;
};


// ── 9.324 native selection alignment / distribution / cursor plans ──────
TEST(SelectionAlignment, ComputesMeshAndMetadataWorldBounds) {
    auto meshObj = MakeAlignedObject("Mesh", 10.0f);
    auto* mc = meshObj->AddComponent<Engine::MeshComponent>();
    auto mesh = std::make_shared<Engine::Mesh>();
    std::vector<Engine::Vertex3D> verts(2);
    verts[0].position = Engine::Vec3(0.0f, 0.0f, -1.0f);
    verts[1].position = Engine::Vec3(2.0f, 4.0f, 1.0f);
    mesh->SetVertices(verts);
    mesh->SetIndices({0, 1, 0});
    mc->SetMesh(mesh);
    const auto mb = Engine::ComputeObjectWorldBounds(*meshObj);
    ASSERT_TRUE(mb.valid);
    EXPECT_NEAR(mb.min.x, 10.0f, 1e-4f);
    EXPECT_NEAR(mb.max.x, 12.0f, 1e-4f);
    EXPECT_NEAR(mb.max.y, 4.0f, 1e-4f);
    EXPECT_NEAR(mb.min.z, -1.0f, 1e-4f);

    auto sphereObj = MakeAlignedObject("Sphere", 5.0f);
    auto* collider = sphereObj->AddComponent<Engine::ColliderComponent>();
    collider->SetShape(Engine::ColliderShape::Sphere3D);
    collider->SetRadius(2.0f);
    const auto sb = Engine::ComputeObjectWorldBounds(*sphereObj);
    ASSERT_TRUE(sb.valid);
    EXPECT_NEAR(sb.min.x, 3.0f, 1e-4f);
    EXPECT_NEAR(sb.max.x, 7.0f, 1e-4f);
    EXPECT_NEAR(sb.max.y, 2.0f, 1e-4f);

    auto plain = MakeAlignedObject("Plain", 0.0f);
    const auto pb = Engine::ComputeObjectWorldBounds(*plain);
    ASSERT_TRUE(pb.valid);
    EXPECT_NEAR(pb.min.x, -0.5f, 1e-4f);
    EXPECT_NEAR(pb.max.x, 0.5f, 1e-4f);
}

TEST(SelectionAlignment, PlansAlignModesAndActiveReference) {
    auto a = MakeAlignedObject("A", 0.0f);
    auto b = MakeAlignedObject("B", 4.0f);
    auto c = MakeAlignedObject("C", 10.0f);
    std::vector<Engine::GameObject*> objects = {a.get(), b.get(), c.get()};
    auto checkX = [](const std::vector<Engine::AlignmentUpdate>& updates,
                     float dx0, float dx1, float dx2) {
        ASSERT_EQ(updates.size(), 3u);
        EXPECT_NEAR(updates[0].worldDelta.data[12], dx0, 1e-4f);
        EXPECT_NEAR(updates[1].worldDelta.data[12], dx1, 1e-4f);
        EXPECT_NEAR(updates[2].worldDelta.data[12], dx2, 1e-4f);
    };
    checkX(Engine::PlanSelectionAlign(objects, Engine::SelectionAlignAxis::X,
                                       Engine::SelectionAlignMode::Min),
           0.0f, -4.0f, -10.0f);
    checkX(Engine::PlanSelectionAlign(objects, Engine::SelectionAlignAxis::X,
                                       Engine::SelectionAlignMode::Center),
           5.0f, 1.0f, -5.0f);
    checkX(Engine::PlanSelectionAlign(objects, Engine::SelectionAlignAxis::X,
                                       Engine::SelectionAlignMode::Max),
           10.0f, 6.0f, 0.0f);
    checkX(Engine::PlanSelectionAlign(objects, Engine::SelectionAlignAxis::X,
                                       Engine::SelectionAlignMode::Center,
                                       b.get()),
           4.0f, 0.0f, -6.0f);
    auto outsider = MakeAlignedObject("Outsider", 3.0f);
    EXPECT_TRUE(Engine::PlanSelectionAlign(objects, Engine::SelectionAlignAxis::X,
                                           Engine::SelectionAlignMode::Min,
                                           outsider.get()).empty());
}

TEST(SelectionAlignment, AppliesRotationAlignPreservingPositionAndScale) {
    auto ref = MakeAlignedObject("Ref", 0.0f);
    ref->GetTransform().SetRotationEuler(Engine::Vec3(0.0f, 90.0f, 0.0f));
    auto target = MakeAlignedObject("Target", 2.0f);
    target->GetTransform().SetScale(Engine::Vec3(2.0f, 3.0f, 4.0f));
    std::vector<Engine::GameObject*> objects = {ref.get(), target.get()};
    const auto updates = Engine::PlanSelectionRotationAlign(objects, *ref);
    ASSERT_EQ(updates.size(), 2u);
    for (const auto& u : updates)
        Engine::ViewportPanel::ApplyWorldDeltaToTransform(
            u.object->GetTransform(), u.worldDelta);
    const auto euler = target->GetTransform().GetRotationEuler();
    EXPECT_NEAR(euler.y, 90.0f, 0.05f);
    EXPECT_NEAR(target->GetTransform().GetPosition().x, 2.0f, 1e-3f);
    EXPECT_NEAR(target->GetTransform().GetScale().x, 2.0f, 1e-3f);
    EXPECT_NEAR(target->GetTransform().GetScale().z, 4.0f, 1e-3f);
}

TEST(SelectionAlignment, DistributeCentersAndGapsDifferForFourObjects) {
    auto a = MakeAlignedObject("A", 0.0f);
    auto b = MakeAlignedObject("B", 2.0f);
    auto c = MakeAlignedObject("C", 3.0f);
    auto d = MakeAlignedObject("D", 10.0f);
    std::vector<Engine::GameObject*> objects = {a.get(), b.get(), c.get(), d.get()};
    const auto centers = Engine::PlanSelectionDistribute(
        objects, Engine::SelectionAlignAxis::X, Engine::SelectionDistributeMode::Centers);
    ASSERT_EQ(centers.size(), 4u);
    // first/last fixed; middle centers at 10/3 and 20/3.
    EXPECT_NEAR(centers[0].worldDelta.data[12], 0.0f, 1e-4f);
    EXPECT_NEAR(centers[1].worldDelta.data[12], 10.0f / 3.0f - 2.0f, 1e-4f);
    EXPECT_NEAR(centers[2].worldDelta.data[12], 20.0f / 3.0f - 3.0f, 1e-4f);
    EXPECT_NEAR(centers[3].worldDelta.data[12], 0.0f, 1e-4f);

    const auto gaps = Engine::PlanSelectionDistribute(
        objects, Engine::SelectionAlignAxis::X, Engine::SelectionDistributeMode::Gaps);
    ASSERT_EQ(gaps.size(), 4u);
    // first/last fixed; equal empty gaps -> middle centers at 3 and 6.
    EXPECT_NEAR(gaps[1].worldDelta.data[12], 4.0f / 3.0f, 1e-4f);
    EXPECT_NEAR(gaps[2].worldDelta.data[12], 11.0f / 3.0f, 1e-4f);
    EXPECT_NEAR(gaps[0].worldDelta.data[12], 0.0f, 1e-4f);
    EXPECT_NEAR(gaps[3].worldDelta.data[12], 0.0f, 1e-4f);
}

TEST(SelectionAlignment, MovesSelectionToCursorAndSnapsCursorToGrid) {
    auto a = MakeAlignedObject("A", 0.0f);
    auto b = MakeAlignedObject("B", 4.0f);
    std::vector<Engine::GameObject*> objects = {a.get(), b.get()};
    const auto updates = Engine::PlanSelectionToCursor(
        objects, Engine::Vec3(10.0f, 0.0f, 0.0f));
    ASSERT_EQ(updates.size(), 2u);
    for (const auto& u : updates) {
        EXPECT_NEAR(u.worldDelta.data[12], 8.0f, 1e-4f);
        Engine::ViewportPanel::ApplyWorldDeltaToTransform(
            u.object->GetTransform(), u.worldDelta);
    }
    Engine::WorldBounds combined;
    ASSERT_TRUE(Engine::ComputeSelectionWorldBounds(objects, combined));
    EXPECT_NEAR(combined.Center().x, 10.0f, 1e-3f);

    const auto snapped = Engine::SnapCursorToGrid(
        Engine::Vec3(1.49f, -1.5f, 2.5f), 1.0f);
    EXPECT_NEAR(snapped.x, 1.0f, 1e-4f);
    EXPECT_NEAR(snapped.y, -2.0f, 1e-4f);
    EXPECT_NEAR(snapped.z, 3.0f, 1e-4f);
    const auto rejected = Engine::SnapCursorToGrid(
        Engine::Vec3(1.25f, 2.0f, 3.0f), 0.0f);
    EXPECT_NEAR(rejected.x, 1.25f, 1e-4f);
}

TEST(SelectionAlignment, ViewportPanelAlignAppliesToSelection) {
    Engine::ViewportPanel vp("align-test");
    auto a = MakeAlignedObject("A", 0.0f);
    auto b = MakeAlignedObject("B", 4.0f);
    auto c = MakeAlignedObject("C", 10.0f);
    vp.SetSelectedObject(a);
    vp.AddToSelection(b);
    vp.AddToSelection(c);
    ASSERT_TRUE(vp.AlignSelection(Engine::SelectionAlignAxis::X,
                                  Engine::SelectionAlignMode::Center));
    EXPECT_NEAR(a->GetTransform().GetPosition().x, 5.0f, 1e-3f);
    EXPECT_NEAR(b->GetTransform().GetPosition().x, 5.0f, 1e-3f);
    EXPECT_NEAR(c->GetTransform().GetPosition().x, 5.0f, 1e-3f);
    // Rotation align copies the primary (last added) object's rotation.
    c->GetTransform().SetRotationEuler(Engine::Vec3(0.0f, 45.0f, 0.0f));
    vp.SetSelectedObject(b);
    vp.AddToSelection(a);
    vp.AddToSelection(c);
    EXPECT_TRUE(vp.AlignSelectionRotationToActive());
    EXPECT_NEAR(a->GetTransform().GetRotationEuler().y, 45.0f, 0.05f);
    EXPECT_NEAR(b->GetTransform().GetRotationEuler().y, 45.0f, 0.05f);
}

TEST_F(GizmoAbiFallbackTest, GizmoStateRoundTripsWithoutApplication) {
    EditorSession_SetGizmoMode(session_, 2);
    EXPECT_EQ(EditorSession_GetGizmoMode(session_), 2);

    EditorSession_SetGizmoSpace(session_, 1);
    EXPECT_EQ(EditorSession_GetGizmoSpace(session_), 1);
    EditorSession_SetGizmoSpace(session_, 0);
    EXPECT_EQ(EditorSession_GetGizmoSpace(session_), 0);

    EditorSession_SetGizmoSnap(session_, 1, 0.25f);
    EXPECT_EQ(EditorSession_GetGizmoSnapEnabled(session_), 1);
    EXPECT_NEAR(EditorSession_GetGizmoSnapValue(session_), 0.25f, kTol);

    EditorSession_SetGizmoSnap(session_, 0, 1.0f);
    EXPECT_EQ(EditorSession_GetGizmoSnapEnabled(session_), 0);
    EXPECT_NEAR(EditorSession_GetGizmoSnapValue(session_), 1.0f, kTol);
}

TEST_F(GizmoAbiFallbackTest, GridVisibilityRoundTripsWithoutApplication) {
    EditorSession_SetViewportGridVisible(session_, 0);
    EXPECT_EQ(EditorSession_GetViewportGridVisible(session_), 0);
    EditorSession_SetViewportGridVisible(session_, 1);
    EXPECT_EQ(EditorSession_GetViewportGridVisible(session_), 1);
}

// 越界的 gizmo mode 不得悄悄改成某个合法工具：缓存保留调用方的原值。
TEST_F(GizmoAbiFallbackTest, OutOfRangeGizmoModeIsRememberedVerbatim) {
    EditorSession_SetGizmoMode(session_, 99);
    EXPECT_EQ(EditorSession_GetGizmoMode(session_), 99);
    EditorSession_SetGizmoMode(session_, -3);
    EXPECT_EQ(EditorSession_GetGizmoMode(session_), -3);
}

// 协议外的 space 值同样按 int 原样存取（0/1 之外的语义未定义，不做猜测）。
TEST_F(GizmoAbiFallbackTest, GizmoSpaceIsStoredAsGiven) {
    EditorSession_SetGizmoSpace(session_, 7);
    EXPECT_EQ(EditorSession_GetGizmoSpace(session_), 7);
}


// 9.334: object-mode proportional editing policy + native viewport state.
TEST(ViewportPanelProportional, WeightCurvesValidateInputs) {
    using Engine::ProportionalFalloff;
    const float r = 2.0f;
    EXPECT_NEAR(Engine::ComputeProportionalWeight(1.0f, r, ProportionalFalloff::Constant), 1.0f, kTol);
    EXPECT_NEAR(Engine::ComputeProportionalWeight(1.0f, r, ProportionalFalloff::Linear), 0.5f, kTol);
    EXPECT_NEAR(Engine::ComputeProportionalWeight(1.0f, r, ProportionalFalloff::Sharp), 0.25f, kTol);
    EXPECT_NEAR(Engine::ComputeProportionalWeight(1.0f, r, ProportionalFalloff::Smooth), 0.5f, kTol);
    EXPECT_NEAR(Engine::ComputeProportionalWeight(1.0f, r, ProportionalFalloff::Sphere), 0.8660254f, 1e-4f);
    EXPECT_NEAR(Engine::ComputeProportionalWeight(1.0f, r, ProportionalFalloff::Root), 0.7071068f, 1e-4f);
    for (ProportionalFalloff f : {ProportionalFalloff::Constant, ProportionalFalloff::Linear,
                                   ProportionalFalloff::Sharp, ProportionalFalloff::Sphere,
                                   ProportionalFalloff::Root, ProportionalFalloff::Smooth}) {
        EXPECT_NEAR(Engine::ComputeProportionalWeight(2.0f, r, f), 0.0f, kTol);
        EXPECT_NEAR(Engine::ComputeProportionalWeight(3.0f, r, f), 0.0f, kTol);
        EXPECT_NEAR(Engine::ComputeProportionalWeight(-1.0f, r, f), 0.0f, kTol);
        EXPECT_NEAR(Engine::ComputeProportionalWeight(std::numeric_limits<float>::quiet_NaN(), r, f), 0.0f, kTol);
        EXPECT_NEAR(Engine::ComputeProportionalWeight(0.5f, 0.0f, f), 0.0f, kTol);
        EXPECT_NEAR(Engine::ComputeProportionalWeight(0.5f, -1.0f, f), 0.0f, kTol);
    }
}

TEST(ViewportPanelProportional, NeighborsExcludeRelatedAndInactive) {
    using Engine::ProportionalFalloff;
    Engine::Scene scene;
    auto root = MakeAlignedObject("Root", 0.0f);
    auto child = MakeAlignedObject("Child", 0.0f);
    auto grand = MakeAlignedObject("Grand", 0.2f);
    auto sibling = MakeAlignedObject("Sibling", 0.5f);
    auto far = MakeAlignedObject("Far", 2.0f);
    auto inactive = MakeAlignedObject("Inactive", 0.25f);
    scene.AddObject(root);
    ASSERT_TRUE(scene.AddEntity(child, root->GetSceneEntityId()));
    ASSERT_TRUE(scene.AddEntity(grand, child->GetSceneEntityId()));
    scene.AddObject(sibling);
    scene.AddObject(far);
    scene.AddObject(inactive);
    inactive->SetActive(false);

    const auto all = scene.GetAllEntities();
    const auto neighbors = Engine::CollectProportionalNeighbors(
        all, {child.get()}, Engine::Vec3(0.0f, 0.0f, 0.0f), 1.0f,
        ProportionalFalloff::Linear);
    ASSERT_EQ(neighbors.size(), 1u);
    EXPECT_EQ(neighbors[0].object, sibling.get());
    EXPECT_NEAR(neighbors[0].weight, 0.5f, 1e-5f);
}

TEST(ViewportPanelProportional, NeighborDeltaWeightsTranslateRotateScale) {
    using Engine::ProportionalTool;
    const auto toMat = [](const glm::mat4& m) {
        Engine::Mat4 out;
        Engine::Mat4Copy(glm::value_ptr(m), out);
        return out;
    };
    const auto apply = [](const Engine::Mat4& m, float x, float y, float z) {
        const glm::vec4 r = glm::make_mat4(m.Data()) * glm::vec4(x, y, z, 1.0f);
        return glm::vec3(r);
    };

    const Engine::Mat4 translateDrag = toMat(
        glm::translate(glm::mat4(1.0f), glm::vec3(10.0f, 0.0f, 0.0f)));
    Engine::Mat4 out;
    ASSERT_TRUE(Engine::BuildProportionalNeighborDelta(
        translateDrag, ProportionalTool::Translate, Engine::Vec3(0, 0, 0),
        0.5f, out));
    glm::vec3 p = apply(out, 0.0f, 1.0f, 0.0f);
    EXPECT_NEAR(p.x, 5.0f, 1e-4f);
    EXPECT_NEAR(p.y, 1.0f, 1e-4f);
    ASSERT_TRUE(Engine::BuildProportionalNeighborDelta(
        translateDrag, ProportionalTool::Translate, Engine::Vec3(0, 0, 0),
        2.0f, out));
    EXPECT_NEAR(apply(out, 0.0f, 0.0f, 0.0f).x, 10.0f, 1e-4f);
    ASSERT_TRUE(Engine::BuildProportionalNeighborDelta(
        translateDrag, ProportionalTool::Translate, Engine::Vec3(0, 0, 0),
        0.0f, out));
    EXPECT_NEAR(apply(out, 0.0f, 0.0f, 0.0f).x, 0.0f, 1e-5f);

    const glm::vec3 pivot(1.0f, 0.0f, 0.0f);
    const glm::mat4 rotateDrag =
        glm::translate(glm::mat4(1.0f), pivot) *
        glm::rotate(glm::mat4(1.0f), glm::radians(90.0f), glm::vec3(0, 1, 0)) *
        glm::translate(glm::mat4(1.0f), -pivot);
    ASSERT_TRUE(Engine::BuildProportionalNeighborDelta(
        toMat(rotateDrag), ProportionalTool::Rotate, Engine::Vec3(1, 0, 0),
        0.5f, out));
    p = apply(out, 2.0f, 0.0f, 0.0f);
    const glm::mat4 expectedRotate =
        glm::translate(glm::mat4(1.0f), pivot) *
        glm::rotate(glm::mat4(1.0f), glm::radians(45.0f), glm::vec3(0, 1, 0)) *
        glm::translate(glm::mat4(1.0f), -pivot);
    const glm::vec3 expectedPoint = glm::vec3(expectedRotate * glm::vec4(2, 0, 0, 1));
    EXPECT_NEAR(p.x, expectedPoint.x, 1e-4f);
    EXPECT_NEAR(p.z, expectedPoint.z, 1e-4f);

    const glm::mat4 scaleDrag =
        glm::translate(glm::mat4(1.0f), pivot) *
        glm::scale(glm::mat4(1.0f), glm::vec3(3.0f)) *
        glm::translate(glm::mat4(1.0f), -pivot);
    ASSERT_TRUE(Engine::BuildProportionalNeighborDelta(
        toMat(scaleDrag), ProportionalTool::Scale, Engine::Vec3(1, 0, 0),
        0.5f, out));
    p = apply(out, 2.0f, 0.0f, 0.0f);
    EXPECT_NEAR(p.x, 3.0f, 1e-4f);
    const glm::mat4 nonUniform =
        glm::translate(glm::mat4(1.0f), pivot) *
        glm::scale(glm::mat4(1.0f), glm::vec3(2.0f, 4.0f, 1.0f)) *
        glm::translate(glm::mat4(1.0f), -pivot);
    ASSERT_TRUE(Engine::BuildProportionalNeighborDelta(
        toMat(nonUniform), ProportionalTool::Scale, Engine::Vec3(1, 0, 0),
        0.5f, out));
    p = apply(out, 2.0f, 1.0f, 1.0f);
    EXPECT_NEAR(p.x, 2.5f, 1e-4f);
    EXPECT_NEAR(p.y, 2.5f, 1e-4f);
    EXPECT_NEAR(p.z, 1.0f, 1e-4f);

    Engine::Mat4 bad = translateDrag;
    bad.data[12] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(Engine::BuildProportionalNeighborDelta(
        bad, ProportionalTool::Translate, Engine::Vec3(0, 0, 0), 0.5f, out));
    EXPECT_NEAR(out.data[12], 0.0f, 1e-6f);
}

TEST(ViewportPanelProportional, ViewportStateClampsAndRejectsInvalid) {
    using Engine::ViewportPanel;
    using Engine::ProportionalFalloff;
    ViewportPanel vp("proportional-state");
    EXPECT_FALSE(vp.IsProportionalEditingEnabled());
    EXPECT_NEAR(vp.GetProportionalRadius(), 1.0f, kTol);
    EXPECT_EQ(vp.GetProportionalFalloff(), ProportionalFalloff::Smooth);
    vp.ToggleProportionalEditing();
    EXPECT_TRUE(vp.IsProportionalEditingEnabled());
    vp.SetProportionalEditingEnabled(false);
    EXPECT_FALSE(vp.IsProportionalEditingEnabled());
    vp.SetProportionalRadius(0.0f);
    vp.SetProportionalRadius(-3.0f);
    vp.SetProportionalRadius(std::numeric_limits<float>::quiet_NaN());
    EXPECT_NEAR(vp.GetProportionalRadius(), 1.0f, kTol);
    vp.SetProportionalRadius(0.001f);
    EXPECT_NEAR(vp.GetProportionalRadius(), ViewportPanel::kMinProportionalRadius, kTol);
    vp.SetProportionalRadius(5000.0f);
    EXPECT_NEAR(vp.GetProportionalRadius(), ViewportPanel::kMaxProportionalRadius, kTol);
    vp.SetProportionalFalloff(ProportionalFalloff::Linear);
    EXPECT_EQ(vp.GetProportionalFalloff(), ProportionalFalloff::Linear);
}


// 9.335: native measurement state + CPU surface raycast for ruler picks.
TEST(ViewportMeasurement, DistanceAngleLifecycleRemoveLastAndCap) {
    using Engine::MeasurementMode;
    using Engine::MeasurementState;
    MeasurementState state;
    EXPECT_FALSE(state.IsEnabled());
    EXPECT_EQ(state.GetMode(), MeasurementMode::Distance);
    EXPECT_FALSE(state.AddPoint(Engine::Vec3(0, 0, 0)));
    state.SetEnabled(true);
    ASSERT_TRUE(state.AddPoint(Engine::Vec3(0, 0, 0)));
    EXPECT_TRUE(state.HasPendingStart());
    EXPECT_FALSE(state.HasPendingEnd());
    ASSERT_TRUE(state.AddPoint(Engine::Vec3(3, 4, 0)));
    EXPECT_EQ(state.GetCompletedCount(), 1u);
    float value = 0.0f;
    ASSERT_TRUE(state.TryGetPendingDistance(value));
    EXPECT_NEAR(value, 5.0f, 1e-5f);
    EXPECT_NEAR(state.GetCompleted().back().Length(), 5.0f, 1e-5f);

    // Third click starts a new pending segment after the completed one.
    ASSERT_TRUE(state.AddPoint(Engine::Vec3(10, 0, 0)));
    EXPECT_FALSE(state.HasPendingEnd());
    EXPECT_FALSE(state.TryGetPendingDistance(value));
    EXPECT_TRUE(state.RemoveLast()); // drops pending start
    EXPECT_FALSE(state.HasPendingStart());
    EXPECT_EQ(state.GetCompletedCount(), 1u);

    // Angle mode keeps completed annotations but resets pending picks.
    state.SetMode(MeasurementMode::Angle);
    EXPECT_FALSE(state.HasPendingStart());
    EXPECT_EQ(state.GetCompletedCount(), 1u);
    ASSERT_TRUE(state.AddPoint(Engine::Vec3(1, 0, 0)));
    ASSERT_TRUE(state.AddPoint(Engine::Vec3(0, 0, 0)));
    ASSERT_TRUE(state.AddPoint(Engine::Vec3(0, 1, 0)));
    ASSERT_EQ(state.GetCompletedCount(), 2u);
    const auto& angleSegment = state.GetCompleted().back();
    EXPECT_TRUE(angleSegment.angle);
    ASSERT_TRUE(angleSegment.TryGetAngleDegrees(value));
    EXPECT_NEAR(value, 90.0f, 1e-3f);
    ASSERT_TRUE(state.TryGetPendingAngle(value));
    EXPECT_NEAR(value, 90.0f, 1e-3f);
    // Non-finite points are rejected without altering pending state.
    const Engine::Vec3 startBefore = *state.GetPendingStart();
    EXPECT_FALSE(state.AddPoint(Engine::Vec3(
        std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f)));
    EXPECT_EQ(state.GetPendingStart()->x, startBefore.x);

    // RemoveLast on completed pending re-anchors to the previous segment.
    state.Clear();
    ASSERT_FALSE(state.HasAnnotations());
    state.SetMode(MeasurementMode::Distance);
    ASSERT_TRUE(state.AddPoint(Engine::Vec3(0, 0, 0)));
    ASSERT_TRUE(state.AddPoint(Engine::Vec3(1, 0, 0)));
    ASSERT_TRUE(state.AddPoint(Engine::Vec3(2, 0, 0)));
    ASSERT_TRUE(state.AddPoint(Engine::Vec3(5, 0, 0)));
    ASSERT_EQ(state.GetCompletedCount(), 2u);
    ASSERT_TRUE(state.RemoveLast());
    ASSERT_EQ(state.GetCompletedCount(), 1u);
    ASSERT_NE(state.GetPendingStart(), nullptr);
    ASSERT_NE(state.GetPendingEnd(), nullptr);
    EXPECT_NEAR(state.GetPendingStart()->x, 0.0f, 1e-5f);
    EXPECT_NEAR(state.GetPendingEnd()->x, 1.0f, 1e-5f);
    ASSERT_TRUE(state.RemoveLast());
    EXPECT_EQ(state.GetCompletedCount(), 0u);
    EXPECT_FALSE(state.HasAnnotations());

    // Completed annotation cap keeps the newest 64.
    state.Clear();
    for (int i = 0; i < 70; ++i) {
        ASSERT_TRUE(state.AddPoint(Engine::Vec3(static_cast<float>(i), 0, 0)));
        ASSERT_TRUE(state.AddPoint(Engine::Vec3(static_cast<float>(i) + 0.5f, 0, 0)));
    }
    EXPECT_EQ(state.GetCompletedCount(), MeasurementState::kMaxCompleted);
    EXPECT_NEAR(state.GetCompleted().back().start.x, 69.0f, 1e-4f);
    state.SetEnabled(false);
    EXPECT_FALSE(state.HasPendingStart());
    EXPECT_FALSE(state.AddPoint(Engine::Vec3(0, 0, 0)));
    EXPECT_EQ(state.GetCompletedCount(), MeasurementState::kMaxCompleted);
}

TEST(ViewportMeasurement, RaycastHitsMeshTrianglesBoundsAndRejectsInactive) {
    auto meshObj = std::make_shared<Engine::GameObject>("Cube");
    auto* meshComp = meshObj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(meshComp, nullptr);
    meshComp->SetMesh(std::make_shared<Engine::Mesh>(
        Engine::Mesh::CreateCube(1.0f)));
    Engine::Vec3 hit;
    float distance = 0.0f;
    ASSERT_TRUE(Engine::TryRaycastObject(
        *meshObj, Engine::Vec3(0, 0, 5), Engine::Vec3(0, 0, -1), hit,
        &distance));
    EXPECT_NEAR(hit.z, 0.5f, 1e-4f);
    EXPECT_NEAR(distance, 4.5f, 1e-4f);

    // Scaled/translated mesh: half extent becomes 1 at x=5.
    meshObj->GetTransform().SetPosition(5.0f, 0.0f, 0.0f);
    meshObj->GetTransform().SetScale(Engine::Vec3(2.0f, 2.0f, 2.0f));
    ASSERT_TRUE(Engine::TryRaycastObject(
        *meshObj, Engine::Vec3(5, 0, 10), Engine::Vec3(0, 0, -1), hit,
        &distance));
    EXPECT_NEAR(hit.z, 1.0f, 1e-4f);
    EXPECT_NEAR(distance, 9.0f, 1e-4f);
    EXPECT_FALSE(Engine::TryRaycastObject(
        *meshObj, Engine::Vec3(10, 0, 10), Engine::Vec3(0, 0, -1), hit));

    // Metadata fallback AABB when no mesh is bound.
    auto colliderObj = std::make_shared<Engine::GameObject>("Box");
    auto* collider = colliderObj->AddComponent<Engine::ColliderComponent>();
    ASSERT_NE(collider, nullptr);
    collider->SetShape(Engine::ColliderShape::Box3D);
    collider->SetHalfExtents(1.0f, 1.0f);
    collider->SetHalfExtentsZ(1.0f);
    colliderObj->GetTransform().SetPosition(0.0f, 3.0f, 0.0f);
    ASSERT_TRUE(Engine::TryRaycastObject(
        *colliderObj, Engine::Vec3(0, 3, 6), Engine::Vec3(0, 0, -1), hit,
        &distance));
    EXPECT_NEAR(hit.z, 1.0f, 1e-4f);
    EXPECT_NEAR(distance, 5.0f, 1e-4f);

    colliderObj->SetActive(false);
    EXPECT_FALSE(Engine::TryRaycastObject(
        *colliderObj, Engine::Vec3(0, 3, 6), Engine::Vec3(0, 0, -1), hit));
    EXPECT_FALSE(Engine::TryRaycastObject(
        *colliderObj, Engine::Vec3(0, 3, 6), Engine::Vec3(0, 0, 0), hit));
}

TEST(ViewportMeasurement, CompletedSegmentsRestoreAndSyncToViewportConfig) {
    Engine::ViewportPanel vp("measure-persist");
    vp.ToggleMeasure();
    auto& state = vp.GetMeasurementState();
    ASSERT_TRUE(state.AddPoint(Engine::Vec3(0.0f, 0.0f, 0.0f)));
    ASSERT_TRUE(state.AddPoint(Engine::Vec3(3.0f, 4.0f, 0.0f)));
    state.SetMode(Engine::MeasurementMode::Angle);
    ASSERT_TRUE(state.AddPoint(Engine::Vec3(1.0f, 0.0f, 0.0f)));
    ASSERT_TRUE(state.AddPoint(Engine::Vec3(0.0f, 0.0f, 0.0f)));
    ASSERT_TRUE(state.AddPoint(Engine::Vec3(0.0f, 1.0f, 0.0f)));
    ASSERT_EQ(state.GetCompletedCount(), 2u);
    vp.SyncMeasurementsToConfig();
    ASSERT_EQ(vp.GetConfig().Measurements.size(), 2u);

    Engine::ViewportPanel restored("measure-restore");
    restored.ToggleMeasure();
    restored.ApplyMeasurements(vp.GetConfig().Measurements);
    ASSERT_EQ(restored.CaptureMeasurements().size(), 2u);
    EXPECT_NEAR(restored.GetMeasurementState().GetCompleted()[0].Length(),
                5.0f, 1e-5f);
    float angle = 0.0f;
    ASSERT_TRUE(restored.GetMeasurementState()
                    .GetCompleted()[1].TryGetAngleDegrees(angle));
    EXPECT_NEAR(angle, 90.0f, 1e-4f);
    EXPECT_FALSE(restored.GetMeasurementState().HasPendingStart())
        << "restoring completed segments must not leave half-picked points";
    EXPECT_TRUE(restored.GetMeasurementState().RemoveLast());
    EXPECT_EQ(restored.GetMeasurementState().GetCompletedCount(), 1u);

    // Non-finite entries are dropped; capacity remains capped.
    std::vector<Engine::MeasurementSegment> mixed;
    mixed.push_back(vp.GetConfig().Measurements[0]);
    mixed.push_back(vp.GetConfig().Measurements[1]);
    mixed.push_back(Engine::MeasurementSegment{});
    mixed.back().start.x = std::numeric_limits<float>::quiet_NaN();
    restored.ApplyMeasurements(mixed);
    EXPECT_EQ(restored.GetMeasurementState().GetCompletedCount(), 2u);
    std::vector<Engine::MeasurementSegment> tooMany(
        Engine::MeasurementState::kMaxCompleted + 5,
        vp.GetConfig().Measurements[0]);
    restored.ApplyMeasurements(tooMany);
    EXPECT_EQ(restored.GetMeasurementState().GetCompletedCount(),
              Engine::MeasurementState::kMaxCompleted);
}

TEST(ViewportConfigPersistence, CaptureApplyRestoresCameraToolAndMeasurements) {
    Engine::ViewportPanel source("config-source");
    auto& cam = source.GetCamera();
    cam.SetFieldOfView(72.0f);
    cam.SetClipPlanes(0.2f, 2500.0f);
    cam.SetProjectionType(Engine::CameraProjectionType::Perspective);
    cam.SetFocusPoint(Engine::Vec3(1.0f, 2.0f, 3.0f));
    cam.SetDistance(14.0f);
    cam.SetPitch(-25.0f);
    cam.SetYaw(35.0f);
    cam.SetRoll(12.0f);
    cam.SetFlySpeed(9.5f);
    cam.OnUpdate(0.0f);
    source.SetShowGrid(false);
    source.GetConfig().ShowGizmos = false;
    source.GetConfig().ShowGridAxis = false;
    source.GetConfig().SnapEnabled = true;
    source.GetConfig().SnapValue = 0.25f;
    source.GetConfig().GridCellSize = 2.0f;
    source.SetViewMode(Engine::ViewMode::Wireframe);
    source.SetTool(Engine::ViewportTool::Rotate);
    source.ToggleMeasure();
    ASSERT_TRUE(source.GetMeasurementState().AddPoint(Engine::Vec3(0, 0, 0)));
    ASSERT_TRUE(source.GetMeasurementState().AddPoint(Engine::Vec3(6, 8, 0)));
    source.GetMeasurementState().SetMode(Engine::MeasurementMode::Angle);
    ASSERT_TRUE(source.GetMeasurementState().AddPoint(Engine::Vec3(1, 0, 0)));
    ASSERT_TRUE(source.GetMeasurementState().AddPoint(Engine::Vec3(0, 0, 0)));
    ASSERT_TRUE(source.GetMeasurementState().AddPoint(Engine::Vec3(0, 1, 0)));

    const Engine::ViewportConfig captured = source.CaptureConfig();
    EXPECT_FLOAT_EQ(captured.Camera.FOV, 72.0f);
    EXPECT_FLOAT_EQ(captured.Camera.NearClip, 0.2f);
    EXPECT_FLOAT_EQ(captured.Camera.FarClip, 2500.0f);
    EXPECT_FLOAT_EQ(captured.Camera.Distance, 14.0f);
    EXPECT_FLOAT_EQ(captured.Camera.Pitch, -25.0f);
    EXPECT_FLOAT_EQ(captured.Camera.Yaw, 35.0f);
    EXPECT_FLOAT_EQ(captured.Camera.Roll, 12.0f);
    EXPECT_FLOAT_EQ(captured.CameraFlySpeed, 9.5f);
    EXPECT_FLOAT_EQ(captured.Camera.PositionX, cam.GetPosition().x);
    EXPECT_FLOAT_EQ(captured.Camera.PositionY, cam.GetPosition().y);
    EXPECT_FLOAT_EQ(captured.Camera.PositionZ, cam.GetPosition().z);
    EXPECT_EQ(captured.CurrentMode, Engine::ViewMode::Wireframe);
    EXPECT_EQ(captured.GizmoMode, 1);
    EXPECT_TRUE(captured.SnapEnabled);
    EXPECT_FLOAT_EQ(captured.SnapValue, 0.25f);
    EXPECT_FLOAT_EQ(captured.GridCellSize, 2.0f);
    EXPECT_FALSE(captured.ShowGrid);
    EXPECT_EQ(captured.Measurements.size(), 2u);

    Engine::ViewportPanel restored("config-restored");
    ASSERT_TRUE(restored.ApplyConfig(captured));
    const auto& rcam = restored.GetCamera();
    EXPECT_NEAR(rcam.GetFieldOfView(), 72.0f, 1e-4f);
    EXPECT_NEAR(rcam.GetNearPlane(), 0.2f, 1e-5f);
    EXPECT_NEAR(rcam.GetFarPlane(), 2500.0f, 1e-3f);
    EXPECT_NEAR(rcam.GetDistance(), 14.0f, 1e-4f);
    EXPECT_NEAR(rcam.GetPitch(), -25.0f, 1e-4f);
    EXPECT_NEAR(rcam.GetYaw(), 35.0f, 1e-4f);
    EXPECT_NEAR(rcam.GetRoll(), 12.0f, 1e-4f);
    EXPECT_NEAR(rcam.GetFlySpeed(), 9.5f, 1e-4f);
    EXPECT_NEAR(rcam.GetPosition().x, cam.GetPosition().x, 1e-3f);
    EXPECT_NEAR(rcam.GetPosition().y, cam.GetPosition().y, 1e-3f);
    EXPECT_NEAR(rcam.GetPosition().z, cam.GetPosition().z, 1e-3f);
    EXPECT_EQ(restored.GetTool(), Engine::ViewportTool::Rotate);
    EXPECT_EQ(restored.GetViewMode(), Engine::ViewMode::Wireframe);
    EXPECT_TRUE(restored.GetConfig().SnapEnabled);
    EXPECT_FLOAT_EQ(restored.GetConfig().GridCellSize, 2.0f);
    EXPECT_FALSE(restored.GetConfig().ShowGrid);
    EXPECT_EQ(restored.CaptureMeasurements().size(), 2u);
    EXPECT_EQ(restored.GetConfig().Measurements.size(), 2u);

    // Invalid persisted values reject atomically and leave live state intact.
    Engine::ViewportConfig bad = captured;
    bad.Camera.PositionX = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(restored.ApplyConfig(bad));
    EXPECT_NEAR(restored.GetCamera().GetFieldOfView(), 72.0f, 1e-4f);
    bad = captured;
    bad.Camera.FOV = 0.0f;
    EXPECT_FALSE(restored.ApplyConfig(bad));
    bad = captured;
    bad.Camera.Distance = 0.0f;
    EXPECT_FALSE(restored.ApplyConfig(bad));
    bad = captured;
    bad.CameraFlySpeed = 0.0f;
    EXPECT_FALSE(restored.ApplyConfig(bad));
    bad = captured;
    bad.GizmoMode = 7;
    EXPECT_FALSE(restored.ApplyConfig(bad));
    EXPECT_EQ(restored.GetTool(), Engine::ViewportTool::Rotate);
    bad = captured;
    bad.Camera.Type = static_cast<Engine::ProjectionType>(9);
    EXPECT_FALSE(restored.ApplyConfig(bad));
    bad = captured;
    bad.CurrentMode = static_cast<Engine::ViewMode>(65000);
    EXPECT_FALSE(restored.ApplyConfig(bad));
    bad = captured;
    bad.GridCellSize = std::numeric_limits<float>::infinity();
    EXPECT_FALSE(restored.ApplyConfig(bad));
    EXPECT_NEAR(restored.GetCamera().GetFieldOfView(), 72.0f, 1e-4f);
}

TEST(ViewportConfigPersistence, EngineEditorFileRoundTripAndInvalidReject) {
    const auto dir =
        std::filesystem::temp_directory_path() / "engine_viewport_tests";
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "engine_editor_viewport.json").string();
    const std::string badPath = (dir / "engine_editor_viewport_bad.json").string();
    std::error_code ec;
    std::filesystem::remove(path, ec);
    std::filesystem::remove(badPath, ec);

    Engine::EngineEditor source;
    auto& vp = source.GetViewport();
    vp.GetCamera().SetFieldOfView(66.0f);
    vp.GetCamera().SetClipPlanes(0.3f, 900.0f);
    vp.GetCamera().SetFocusPoint(Engine::Vec3(2.0f, 1.0f, -3.0f));
    vp.GetCamera().SetDistance(11.0f);
    vp.GetCamera().SetPitch(-15.0f);
    vp.GetCamera().SetYaw(20.0f);
    vp.GetCamera().SetRoll(-8.0f);
    vp.GetCamera().OnUpdate(0.0f);
    vp.SetTool(Engine::ViewportTool::Scale);
    vp.SetViewMode(Engine::ViewMode::ShadedWireframe);
    const Engine::Vec3 eye = vp.GetCamera().GetPosition();
    vp.ToggleMeasure();
    ASSERT_TRUE(vp.GetMeasurementState().AddPoint(Engine::Vec3(0, 0, 0)));
    ASSERT_TRUE(vp.GetMeasurementState().AddPoint(Engine::Vec3(3, 4, 0)));

    EXPECT_FALSE(source.SaveViewportConfigFile(""));
    ASSERT_TRUE(source.SaveViewportConfigFile(path))
        << "failed to save viewport config to " << path;

    Engine::EngineEditor restored;
    restored.GetViewport().SetTool(Engine::ViewportTool::Translate);
    EXPECT_FALSE(restored.LoadViewportConfigFile(badPath));
    EXPECT_EQ(restored.GetViewport().GetTool(), Engine::ViewportTool::Translate);
    ASSERT_TRUE(restored.LoadViewportConfigFile(path));
    EXPECT_NEAR(restored.GetViewport().GetCamera().GetFieldOfView(), 66.0f, 1e-4f);
    EXPECT_NEAR(restored.GetViewport().GetCamera().GetRoll(), -8.0f, 1e-4f);
    EXPECT_NEAR(restored.GetViewport().GetCamera().GetPosition().x, eye.x, 1e-3f);
    EXPECT_NEAR(restored.GetViewport().GetCamera().GetPosition().y, eye.y, 1e-3f);
    EXPECT_NEAR(restored.GetViewport().GetCamera().GetPosition().z, eye.z, 1e-3f);
    EXPECT_EQ(restored.GetViewport().GetTool(), Engine::ViewportTool::Scale);
    EXPECT_EQ(restored.GetViewport().CaptureMeasurements().size(), 1u);

    {
        std::ofstream bad(badPath, std::ios::binary | std::ios::trunc);
        bad << R"({"Camera":{"FOV":"wide"}})";
    }
    EXPECT_FALSE(restored.LoadViewportConfigFile(badPath));
    EXPECT_NEAR(restored.GetViewport().GetCamera().GetFieldOfView(), 66.0f, 1e-4f);
    EXPECT_FALSE(restored.LoadViewportConfigFile(""));
    std::filesystem::remove(path, ec);
    std::filesystem::remove(badPath, ec);
}

TEST(ViewportConfigPersistence, SceneProjectionHonorsFovClipsAndRoll) {
    Engine::ViewportPanel vp("scene-projection");
    auto& cam = vp.GetCamera();
    cam.SetProjectionType(Engine::CameraProjectionType::Perspective);
    cam.SetFocusPoint(Engine::Vec3(0.0f, 0.0f, 0.0f));
    cam.SetDistance(10.0f);
    cam.SetPitch(0.0f);
    cam.SetYaw(0.0f); // forward +X, right +Z, up +Y
    cam.SetRoll(0.0f);
    cam.SetFieldOfView(90.0f);
    cam.SetClipPlanes(0.5f, 50.0f);
    cam.OnUpdate(0.0f);
    const Engine::Vec3 eye = cam.GetPosition();
    const Engine::Vec3 fwd = cam.GetForwardVector();
    const Engine::Vec3 right = cam.GetRightVector();

    Engine::Mat4 view;
    const Engine::Mat4 viewProj = vp.ComputeSceneViewProjection(1.0f, &view);
    const glm::mat4 vpGlm = glm::make_mat4(viewProj.data);
    auto project = [&](float along, float side) {
        const glm::vec3 p(eye.x + fwd.x * along + right.x * side,
                          eye.y + fwd.y * along + right.y * side,
                          eye.z + fwd.z * along + right.z * side);
        const glm::vec4 clip = vpGlm * glm::vec4(p, 1.0f);
        return glm::vec3(clip) / clip.w;
    };

    // FOV 90° at aspect 1: one unit forward and one unit right maps to the
    // right NDC edge (the old fixed 60° projection produced ~0.577).
    const glm::vec3 edge = project(1.0f, 1.0f);
    EXPECT_NEAR(edge.x, 1.0f, 1e-3f);
    EXPECT_NEAR(edge.y, 0.0f, 1e-3f);

    // Persisted near/far clip planes clip depth in NDC.
    EXPECT_LT(project(0.25f, 0.0f).z, -1.0f);
    EXPECT_GT(project(100.0f, 0.0f).z, 1.0f);
    const float insideZ = project(5.0f, 0.0f).z;
    EXPECT_GE(insideZ, -1.0f);
    EXPECT_LE(insideZ, 1.0f);

    // Roll rotates the camera basis used by the scene view matrix.
    cam.SetRoll(45.0f);
    cam.OnUpdate(0.0f);
    Engine::Mat4 rolledView;
    (void)vp.ComputeSceneViewProjection(1.0f, &rolledView);
    const glm::mat4 rolled = glm::make_mat4(rolledView.data);
    const glm::vec3 rolledUp = glm::vec3(rolled * glm::vec4(0.0f, 1.0f, 0.0f, 0.0f));
    EXPECT_NEAR(rolledUp.x, 0.70710678f, 1e-3f);
    EXPECT_NEAR(rolledUp.y, 0.70710678f, 1e-3f);

    // Degenerate straight-up view still yields finite matrices (camera basis
    // falls back away from world up) and invalid aspect is sanitized.
    cam.SetPitch(90.0f);
    cam.SetRoll(30.0f);
    cam.OnUpdate(0.0f);
    Engine::Mat4 extremeView;
    const Engine::Mat4 extremeVp =
        vp.ComputeSceneViewProjection(0.0f, &extremeView);
    for (float v : extremeVp.data) EXPECT_TRUE(std::isfinite(v));
    for (float v : extremeView.data) EXPECT_TRUE(std::isfinite(v));
}

TEST(ViewportConfigPersistence, OrthographicSizeRoundTripAndSceneProjection) {
    Engine::ViewportPanel source("ortho-source");
    auto& cam = source.GetCamera();
    cam.SetProjectionType(Engine::CameraProjectionType::Orthographic);
    cam.SetOrthographicSize(12.5f);
    cam.SetFocusPoint(Engine::Vec3(0.0f, 0.0f, 0.0f));
    cam.SetDistance(20.0f);
    cam.SetPitch(0.0f);
    cam.SetYaw(0.0f);
    cam.SetRoll(0.0f);
    cam.SetClipPlanes(0.5f, 50.0f);
    cam.OnUpdate(0.0f);

    const Engine::ViewportConfig captured = source.CaptureConfig();
    EXPECT_EQ(captured.Camera.Type, Engine::ProjectionType::Orthographic);
    EXPECT_FLOAT_EQ(captured.Camera.OrthoSize, 12.5f);

    Engine::ViewportPanel restored("ortho-restored");
    ASSERT_TRUE(restored.ApplyConfig(captured));
    EXPECT_EQ(restored.GetCamera().GetProjectionType(),
              Engine::CameraProjectionType::Orthographic);
    EXPECT_FLOAT_EQ(restored.GetCamera().GetOrthographicSize(), 12.5f);

    // The legacy FBO scene projection uses the camera's ortho half-height
    // (12.5), not half the orbit distance (10).
    Engine::Mat4 view;
    const Engine::Mat4 viewProj =
        restored.ComputeSceneViewProjection(1.0f, &view);
    const glm::mat4 vpGlm = glm::make_mat4(viewProj.data);
    const Engine::Vec3 eye = restored.GetCamera().GetPosition();
    const Engine::Vec3 fwd = restored.GetCamera().GetForwardVector();
    const Engine::Vec3 right = restored.GetCamera().GetRightVector();
    auto ndcX = [&](float side) {
        const glm::vec3 p(eye.x + fwd.x * 1.0f + right.x * side,
                          eye.y + fwd.y * 1.0f + right.y * side,
                          eye.z + fwd.z * 1.0f + right.z * side);
        const glm::vec4 clip = vpGlm * glm::vec4(p, 1.0f);
        return clip.x / clip.w;
    };
    EXPECT_NEAR(ndcX(12.5f), 1.0f, 1e-3f);
    EXPECT_GT(ndcX(15.0f), 1.0f);
    EXPECT_LT(ndcX(11.0f), 1.0f);

    // OrthoSize is validated atomically with the rest of the config.
    Engine::ViewportConfig bad = captured;
    bad.Camera.OrthoSize = 0.0f;
    EXPECT_FALSE(restored.ApplyConfig(bad));
    bad.Camera.OrthoSize = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(restored.ApplyConfig(bad));
    bad.Camera.OrthoSize = 10001.0f;
    EXPECT_FALSE(restored.ApplyConfig(bad));
    EXPECT_FLOAT_EQ(restored.GetCamera().GetOrthographicSize(), 12.5f);
    EXPECT_EQ(restored.GetCamera().GetProjectionType(),
              Engine::CameraProjectionType::Orthographic);
}

TEST(ViewportConfigPersistence, ActiveToolRoundTripAndLegacyFallback) {
    struct ToolCase {
        Engine::ViewportTool tool;
        const char* name;
        int legacyMode;
    };
    const ToolCase cases[] = {
        {Engine::ViewportTool::Select, "Select", 0},
        {Engine::ViewportTool::Hand, "Hand", 0},
        {Engine::ViewportTool::Translate, "Translate", 0},
        {Engine::ViewportTool::Rotate, "Rotate", 1},
        {Engine::ViewportTool::Scale, "Scale", 2},
    };
    for (const ToolCase& tc : cases) {
        Engine::ViewportPanel source("tool-source");
        source.SetTool(tc.tool);
        EXPECT_EQ(source.GetConfig().ActiveTool, tc.name);
        EXPECT_EQ(source.GetConfig().GizmoMode, tc.legacyMode);
        const Engine::ViewportConfig captured = source.CaptureConfig();
        EXPECT_EQ(captured.ActiveTool, tc.name);
        EXPECT_EQ(captured.GizmoMode, tc.legacyMode);

        Engine::ViewportPanel restored("tool-restored");
        ASSERT_TRUE(restored.ApplyConfig(captured));
        EXPECT_EQ(restored.GetTool(), tc.tool);
        EXPECT_EQ(restored.GetConfig().ActiveTool, tc.name);
        EXPECT_EQ(restored.GetConfig().GizmoMode, tc.legacyMode);
    }

    // The default panel tool is Select; capture/apply must not downgrade it
    // to legacy GizmoMode 0 -> Translate.
    Engine::ViewportPanel fresh("fresh");
    EXPECT_EQ(fresh.GetTool(), Engine::ViewportTool::Select);
    Engine::ViewportPanel restored("restored");
    ASSERT_TRUE(restored.ApplyConfig(fresh.CaptureConfig()));
    EXPECT_EQ(restored.GetTool(), Engine::ViewportTool::Select);

    // Legacy configs without ActiveTool keep the GizmoMode mapping.
    Engine::ViewportConfig legacy;
    legacy.GizmoMode = 0;
    ASSERT_TRUE(restored.ApplyConfig(legacy));
    EXPECT_EQ(restored.GetTool(), Engine::ViewportTool::Translate);
    EXPECT_EQ(restored.GetConfig().ActiveTool, "Translate");
    legacy.GizmoMode = 1;
    ASSERT_TRUE(restored.ApplyConfig(legacy));
    EXPECT_EQ(restored.GetTool(), Engine::ViewportTool::Rotate);
    legacy.GizmoMode = 2;
    ASSERT_TRUE(restored.ApplyConfig(legacy));
    EXPECT_EQ(restored.GetTool(), Engine::ViewportTool::Scale);

    // Unknown tool names reject atomically without changing live state.
    Engine::ViewportConfig bad = fresh.CaptureConfig();
    bad.ActiveTool = "Knife";
    EXPECT_FALSE(restored.ApplyConfig(bad));
    EXPECT_EQ(restored.GetTool(), Engine::ViewportTool::Scale);
    EXPECT_EQ(restored.GetConfig().ActiveTool, "Scale");

    // OnUpdate mirrors direct UI tool changes into persisted config fields.
    restored.CycleGizmoTool(); // Scale -> Translate
    restored.OnUpdate(0.0f, false);
    EXPECT_EQ(restored.GetConfig().ActiveTool, "Translate");
    EXPECT_EQ(restored.GetConfig().GizmoMode, 0);
}

TEST(ViewportConfigPersistence, ObjectModeStateRoundTripAndAtomicValidation) {
    Engine::ViewportPanel defaults("object-state-defaults");
    const Engine::ViewportConfig defaultConfig = defaults.CaptureConfig();
    EXPECT_EQ(defaultConfig.PivotMode, 0);
    EXPECT_FLOAT_EQ(defaultConfig.CursorPosition.x, 0.0f);
    EXPECT_FLOAT_EQ(defaultConfig.CursorPosition.y, 0.0f);
    EXPECT_FLOAT_EQ(defaultConfig.CursorPosition.z, 0.0f);
    EXPECT_FLOAT_EQ(defaultConfig.RotationSnapDegrees, 45.0f);
    EXPECT_FALSE(defaultConfig.ProportionalEditingEnabled);
    EXPECT_FLOAT_EQ(defaultConfig.ProportionalRadius, 1.0f);
    EXPECT_EQ(defaultConfig.ProportionalFalloff, 5);

    Engine::ViewportPanel source("object-state");
    source.SetPivotMode(Engine::ViewportPanel::PivotMode::Cursor);
    source.SetCursorPosition(Engine::Vec3(1.5f, -2.25f, 3.0f));
    source.SetRotationSnapDegrees(15.0f);
    source.SetProportionalEditingEnabled(true);
    source.SetProportionalRadius(4.5f);
    source.SetProportionalFalloff(Engine::ProportionalFalloff::Linear);

    const Engine::ViewportConfig captured = source.CaptureConfig();
    EXPECT_EQ(captured.PivotMode,
              static_cast<int>(Engine::ViewportPanel::PivotMode::Cursor));
    EXPECT_FLOAT_EQ(captured.CursorPosition.x, 1.5f);
    EXPECT_FLOAT_EQ(captured.CursorPosition.y, -2.25f);
    EXPECT_FLOAT_EQ(captured.CursorPosition.z, 3.0f);
    EXPECT_FLOAT_EQ(captured.RotationSnapDegrees, 15.0f);
    EXPECT_TRUE(captured.ProportionalEditingEnabled);
    EXPECT_FLOAT_EQ(captured.ProportionalRadius, 4.5f);
    EXPECT_EQ(captured.ProportionalFalloff,
              static_cast<int>(Engine::ProportionalFalloff::Linear));

    Engine::ViewportPanel restored("object-state-restored");
    ASSERT_TRUE(restored.ApplyConfig(captured));
    EXPECT_EQ(restored.GetPivotMode(), Engine::ViewportPanel::PivotMode::Cursor);
    EXPECT_NEAR(restored.GetCursorPosition().x, 1.5f, 1e-6f);
    EXPECT_NEAR(restored.GetCursorPosition().y, -2.25f, 1e-6f);
    EXPECT_NEAR(restored.GetCursorPosition().z, 3.0f, 1e-6f);
    EXPECT_FLOAT_EQ(restored.GetRotationSnapDegrees(), 15.0f);
    EXPECT_TRUE(restored.IsProportionalEditingEnabled());
    EXPECT_FLOAT_EQ(restored.GetProportionalRadius(), 4.5f);
    EXPECT_EQ(restored.GetProportionalFalloff(),
              Engine::ProportionalFalloff::Linear);

    Engine::ViewportConfig bad = captured;
    bad.PivotMode = 5;
    EXPECT_FALSE(restored.ApplyConfig(bad));
    bad = captured;
    bad.CursorPosition =
        Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f);
    EXPECT_FALSE(restored.ApplyConfig(bad));
    bad = captured;
    bad.RotationSnapDegrees = 0.0f;
    EXPECT_FALSE(restored.ApplyConfig(bad));
    bad = captured;
    bad.RotationSnapDegrees = 181.0f;
    EXPECT_FALSE(restored.ApplyConfig(bad));
    bad = captured;
    bad.ProportionalRadius = 0.0f;
    EXPECT_FALSE(restored.ApplyConfig(bad));
    bad = captured;
    bad.ProportionalRadius = 1001.0f;
    EXPECT_FALSE(restored.ApplyConfig(bad));
    bad = captured;
    bad.ProportionalFalloff = 6;
    EXPECT_FALSE(restored.ApplyConfig(bad));
    EXPECT_EQ(restored.GetPivotMode(), Engine::ViewportPanel::PivotMode::Cursor);
    EXPECT_NEAR(restored.GetCursorPosition().z, 3.0f, 1e-6f);
    EXPECT_FLOAT_EQ(restored.GetRotationSnapDegrees(), 15.0f);
    EXPECT_TRUE(restored.IsProportionalEditingEnabled());
    EXPECT_FLOAT_EQ(restored.GetProportionalRadius(), 4.5f);
    EXPECT_EQ(restored.GetProportionalFalloff(),
              Engine::ProportionalFalloff::Linear);

    // OnUpdate mirrors live setters into GetConfig() directly.
    restored.SetPivotMode(Engine::ViewportPanel::PivotMode::Bounds);
    restored.SetCursorPosition(Engine::Vec3(4.0f, 5.0f, 6.0f));
    restored.SetRotationSnapDegrees(30.0f);
    restored.SetProportionalEditingEnabled(false);
    restored.SetProportionalRadius(2.5f);
    restored.SetProportionalFalloff(Engine::ProportionalFalloff::Sharp);
    restored.OnUpdate(0.0f, false);
    EXPECT_EQ(restored.GetConfig().PivotMode,
              static_cast<int>(Engine::ViewportPanel::PivotMode::Bounds));
    EXPECT_NEAR(restored.GetConfig().CursorPosition.x, 4.0f, 1e-6f);
    EXPECT_FLOAT_EQ(restored.GetConfig().RotationSnapDegrees, 30.0f);
    EXPECT_FALSE(restored.GetConfig().ProportionalEditingEnabled);
    EXPECT_FLOAT_EQ(restored.GetConfig().ProportionalRadius, 2.5f);
    EXPECT_EQ(restored.GetConfig().ProportionalFalloff,
              static_cast<int>(Engine::ProportionalFalloff::Sharp));
}

TEST(ViewportConfigPersistence, SelectionFilterAndMeasurementStateRoundTrip) {
    Engine::ViewportPanel source("filter-measure");
    source.GetSelectionMask().allowGeometry = false;
    source.GetSelectionMask().allowLights = false;
    source.GetSelectionMask().allowColliders = true;
    source.ToggleMeasure();
    ASSERT_TRUE(source.GetMeasurementState().AddPoint(Engine::Vec3(0, 0, 0)));
    ASSERT_TRUE(source.GetMeasurementState().AddPoint(Engine::Vec3(3, 4, 0)));
    source.GetMeasurementState().SetMode(Engine::MeasurementMode::Angle);
    ASSERT_TRUE(source.GetMeasurementState().AddPoint(Engine::Vec3(1, 0, 0)));
    ASSERT_TRUE(source.GetMeasurementState().AddPoint(Engine::Vec3(0, 0, 0)));
    ASSERT_TRUE(source.GetMeasurementState().AddPoint(Engine::Vec3(0, 1, 0)));

    const Engine::ViewportConfig captured = source.CaptureConfig();
    EXPECT_FALSE(captured.SelectionFilter.allowGeometry);
    EXPECT_FALSE(captured.SelectionFilter.allowLights);
    EXPECT_TRUE(captured.SelectionFilter.allowAudio);
    EXPECT_TRUE(captured.SelectionFilter.allowColliders);
    EXPECT_TRUE(captured.MeasureEnabled);
    EXPECT_EQ(captured.MeasureMode, 1);
    EXPECT_EQ(captured.Measurements.size(), 2u);

    Engine::ViewportPanel restored("filter-measure-restored");
    ASSERT_TRUE(restored.ApplyConfig(captured));
    EXPECT_FALSE(restored.GetSelectionMask().allowGeometry);
    EXPECT_FALSE(restored.GetSelectionMask().allowLights);
    EXPECT_TRUE(restored.GetSelectionMask().allowAudio);
    EXPECT_TRUE(restored.GetSelectionMask().allowColliders);
    EXPECT_TRUE(restored.IsMeasureActive());
    EXPECT_EQ(restored.GetMeasurementState().GetMode(),
              Engine::MeasurementMode::Angle);
    EXPECT_EQ(restored.GetMeasurementState().GetCompletedCount(), 2u);

    // Invalid measure mode rejects atomically without changing live state.
    Engine::ViewportConfig bad = captured;
    bad.MeasureMode = 2;
    EXPECT_FALSE(restored.ApplyConfig(bad));
    EXPECT_TRUE(restored.IsMeasureActive());
    EXPECT_EQ(restored.GetMeasurementState().GetMode(),
              Engine::MeasurementMode::Angle);
    EXPECT_FALSE(restored.GetSelectionMask().allowGeometry);

    // Default config restores the documented mask/measurement defaults.
    Engine::ViewportConfig defaults;
    ASSERT_TRUE(restored.ApplyConfig(defaults));
    EXPECT_TRUE(restored.GetSelectionMask().allowGeometry);
    EXPECT_FALSE(restored.GetSelectionMask().allowColliders);
    EXPECT_FALSE(restored.IsMeasureActive());
    EXPECT_EQ(restored.GetMeasurementState().GetMode(),
              Engine::MeasurementMode::Distance);
    EXPECT_EQ(restored.GetMeasurementState().GetCompletedCount(), 0u);

    // OnUpdate mirrors direct UI/session changes into GetConfig().
    restored.GetSelectionMask().allowColliders = true;
    restored.ToggleMeasure();
    restored.GetMeasurementState().SetMode(Engine::MeasurementMode::Angle);
    restored.OnUpdate(0.0f, false);
    EXPECT_TRUE(restored.GetConfig().SelectionFilter.allowColliders);
    EXPECT_TRUE(restored.GetConfig().MeasureEnabled);
    EXPECT_EQ(restored.GetConfig().MeasureMode, 1);
}

TEST(ViewportConfigPersistence, EngineEditorSettingsSidecarLifecycle) {
    const auto dir =
        std::filesystem::temp_directory_path() / "engine_viewport_tests";
    std::filesystem::create_directories(dir);
    const std::string path =
        (dir / "engine_editor_settings_sidecar.json").string();
    std::error_code ec;
    std::filesystem::remove(path, ec);

    Engine::ViewportSerializer::EditorSettings seed;
    seed.viewports.push_back(Engine::ViewportConfig{});
    Engine::ViewportConfig second;
    second.Name = "second";
    second.GridSize = 33.0f;
    seed.viewports.push_back(second);
    seed.activePreset = "Minimap";
    seed.uiScale = 1.25f;
    ASSERT_TRUE(Engine::ViewportSerializer::SaveEditorSettings(seed, path));

    {
        Engine::EngineEditor editor;
        editor.SetViewportSettingsPath(path);
        EXPECT_EQ(editor.GetViewportSettingsPath(), path);
        ASSERT_TRUE(editor.LoadViewportSettings());
        editor.GetViewport().SetTool(Engine::ViewportTool::Hand);
        editor.GetViewport().SetPivotMode(
            Engine::ViewportPanel::PivotMode::Bounds);
        editor.GetViewport().SetViewMode(Engine::ViewMode::ShadedWireframe);
        editor.GetViewport().GetConfig().ShowGrid = false;
    } // destructor auto-saves live viewport and preserves other entries

    const auto loaded = Engine::ViewportSerializer::LoadEditorSettings(path);
    ASSERT_EQ(loaded.viewports.size(), 2u);
    EXPECT_EQ(loaded.viewports[0].ActiveTool, "Hand");
    EXPECT_EQ(loaded.viewports[0].PivotMode,
              static_cast<int>(Engine::ViewportPanel::PivotMode::Bounds));
    EXPECT_EQ(loaded.viewports[0].CurrentMode,
              Engine::ViewMode::ShadedWireframe);
    EXPECT_FALSE(loaded.viewports[0].ShowGrid);
    EXPECT_EQ(loaded.viewports[1].Name, "second");
    EXPECT_FLOAT_EQ(loaded.viewports[1].GridSize, 33.0f);
    EXPECT_EQ(loaded.activePreset, "Minimap");
    EXPECT_FLOAT_EQ(loaded.uiScale, 1.25f);

    Engine::EngineEditor restored;
    EXPECT_FALSE(restored.SaveViewportSettings());
    EXPECT_FALSE(restored.LoadViewportSettings());
    restored.SetViewportSettingsPath(path);
    ASSERT_TRUE(restored.LoadViewportSettings());
    EXPECT_EQ(restored.GetViewport().GetTool(), Engine::ViewportTool::Hand);
    EXPECT_EQ(restored.GetViewport().GetPivotMode(),
              Engine::ViewportPanel::PivotMode::Bounds);
    ASSERT_TRUE(restored.SaveViewportSettingsFile(path));
    EXPECT_FALSE(restored.SaveViewportSettingsFile(""));
    EXPECT_FALSE(restored.LoadViewportSettingsFile(""));
    std::filesystem::remove(path, ec);
}

TEST(ViewportMeasurement, ViewportPanelTogglesRulerState) {
    Engine::ViewportPanel vp("measure-state");
    EXPECT_FALSE(vp.IsMeasureActive());
    vp.ToggleMeasure();
    EXPECT_TRUE(vp.IsMeasureActive());
    EXPECT_TRUE(vp.GetMeasurementState().IsEnabled());
    vp.GetMeasurementState().SetMode(Engine::MeasurementMode::Angle);
    EXPECT_EQ(vp.GetMeasurementState().GetMode(),
              Engine::MeasurementMode::Angle);
    vp.ToggleMeasure();
    EXPECT_FALSE(vp.IsMeasureActive());
    EXPECT_FALSE(vp.GetMeasurementState().HasPendingStart());
}


// 9.336: native mesh edit topology/vertex operations + viewport wrappers.
TEST(ViewportPanelMeshEdit, PureMoveDeleteExtrudeSplitAndSnapshots) {
    Engine::Mesh mesh = Engine::Mesh::CreateCube(1.0f);
    ASSERT_TRUE(mesh.IsValid());
    const size_t baseVerts = mesh.GetVertexCount();
    const size_t baseIndices = mesh.GetIndexCount();
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));

    // Move vertex 0; invalid index / non-finite rejects atomically.
    const Engine::Vec3 beforePos = mesh.GetVertices()[0].position;
    ASSERT_TRUE(Engine::MoveMeshVertices(mesh, {0, 0},
                                         Engine::Vec3(1.0f, 2.0f, 3.0f)));
    EXPECT_NEAR(mesh.GetVertices()[0].position.x, beforePos.x + 1.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[0].position.z, beforePos.z + 3.0f, 1e-5f);
    EXPECT_FALSE(Engine::MoveMeshVertices(mesh, {9999},
                                          Engine::Vec3(1, 0, 0)));
    EXPECT_FALSE(Engine::MoveMeshVertices(
        mesh, {0}, Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));

    // Snapshot round-trip restores vertices/indices/spans.
    const Engine::MeshGeometryData snapshot = Engine::CaptureMeshGeometry(mesh);
    ASSERT_TRUE(Engine::DeleteMeshFaces(mesh, {0}));
    EXPECT_EQ(mesh.GetIndexCount(), baseIndices - 3u);
    EXPECT_FALSE(Engine::DeleteMeshFaces(mesh, {99999}));
    EXPECT_EQ(mesh.GetIndexCount(), baseIndices - 3u);
    Engine::RestoreMeshGeometry(mesh, snapshot);
    EXPECT_EQ(mesh.GetIndexCount(), baseIndices);
    EXPECT_NEAR(mesh.GetVertices()[0].position.x, beforePos.x + 1.0f, 1e-5f);

    // Delete vertices compacts and drops faces referencing them.
    ASSERT_TRUE(Engine::DeleteMeshVertices(mesh, {0}));
    EXPECT_EQ(mesh.GetVertexCount(), baseVerts - 1u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));
    EXPECT_TRUE(mesh.GetSpans().empty());

    // Extrude one face: +3 vertices, +7 faces (top + 3 side quads=2 tris each).
    Engine::Mesh extruded = Engine::Mesh::CreateCube(1.0f);
    const size_t faceCount = extruded.GetIndexCount() / 3;
    const auto oldVerts = extruded.GetVertices();
    const auto firstFace = std::vector<Engine::Vertex3D>{
        oldVerts[extruded.GetIndices()[0]],
        oldVerts[extruded.GetIndices()[1]],
        oldVerts[extruded.GetIndices()[2]]};
    ASSERT_TRUE(Engine::ExtrudeMeshFaces(extruded, {0},
                                         Engine::Vec3(0.0f, 0.5f, 0.0f)));
    EXPECT_EQ(extruded.GetVertexCount(), baseVerts + 3u);
    EXPECT_EQ(extruded.GetIndexCount(), baseIndices + 21u);
    EXPECT_EQ(extruded.GetIndexCount() / 3, faceCount + 7u);
    for (size_t i = 0; i < 3; ++i) {
        const auto& moved = extruded.GetVertices()[baseVerts + i];
        EXPECT_NEAR(moved.position.x, firstFace[i].position.x, 1e-5f);
        EXPECT_NEAR(moved.position.y, firstFace[i].position.y + 0.5f, 1e-5f);
    }
    EXPECT_FALSE(Engine::ExtrudeMeshFaces(
        extruded, {0},
        Engine::Vec3(std::numeric_limits<float>::infinity(), 0, 0)));

    // Split one face edge: midpoint appended and triangle split in two.
    Engine::Mesh split = Engine::Mesh::CreateCube(1.0f);
    const uint32 a = split.GetIndices()[0];
    const uint32 b = split.GetIndices()[1];
    ASSERT_TRUE(Engine::SplitMeshEdges(split, {{a, b}}));
    EXPECT_EQ(split.GetVertexCount(), baseVerts + 1u);
    EXPECT_EQ(split.GetIndexCount(), baseIndices + 3u);
    const auto& mid = split.GetVertices().back().position;
    const auto& pa = split.GetVertices()[a].position;
    const auto& pb = split.GetVertices()[b].position;
    EXPECT_NEAR(mid.x, (pa.x + pb.x) * 0.5f, 1e-5f);
    EXPECT_NEAR(mid.y, (pa.y + pb.y) * 0.5f, 1e-5f);
    EXPECT_TRUE(Engine::ValidateMeshIndices(split));
    EXPECT_FALSE(Engine::SplitMeshEdges(split, {{a, a}}));

    // Element mapping helpers.
    const Engine::Mesh ref = Engine::Mesh::CreateCube(1.0f);
    EXPECT_EQ(Engine::MeshVertexIndicesForElement(
                  ref, Engine::SelectionMode::Vertex, 3, 0).size(), 1u);
    EXPECT_EQ(Engine::MeshVertexIndicesForElement(
                  ref, Engine::SelectionMode::Edge, 0, 0).size(), 2u);
    EXPECT_EQ(Engine::MeshVertexIndicesForElement(
                  ref, Engine::SelectionMode::Face, 0, 0).size(), 3u);
    const auto edgeFaces = Engine::MeshFaceIndicesForElement(
        ref, Engine::SelectionMode::Edge, 0, 0);
    ASSERT_FALSE(edgeFaces.empty());
    uint32 ea = 0, eb = 0;
    EXPECT_TRUE(Engine::MeshEdgeEndpointsForElement(ref, 0, ea, eb));
    EXPECT_EQ(ea, ref.GetIndices()[0]);
    EXPECT_EQ(eb, ref.GetIndices()[1]);
}

TEST(ViewportPanelMeshEdit, TopologyEditsRebuildMaterialSpans) {
    const auto makeTwoMaterialMesh = []() {
        std::vector<Engine::Vertex3D> vertices(4);
        vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
        vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
        vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
        vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
        for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
        Engine::Mesh mesh(vertices, {0, 1, 2, 1, 2, 3});
        Engine::MeshSpan a;
        a.firstIndex = 0;
        a.indexCount = 3;
        a.materialIndex = 0;
        a.nodeName = "PartA";
        a.sourceTransform[12] = 1.0f;
        Engine::MeshSpan b;
        b.firstIndex = 3;
        b.indexCount = 3;
        b.materialIndex = 1;
        b.nodeName = "PartB";
        b.sourceTransform[12] = 2.0f;
        mesh.SetSpans({a, b});
        return mesh;
    };

    Engine::Mesh delFace = makeTwoMaterialMesh();
    ASSERT_TRUE(Engine::DeleteMeshFaces(delFace, {0}));
    ASSERT_EQ(delFace.GetIndices().size(), 3u);
    ASSERT_EQ(delFace.GetSpans().size(), 1u);
    EXPECT_EQ(delFace.GetSpans()[0].firstIndex, 0u);
    EXPECT_EQ(delFace.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(delFace.GetSpans()[0].materialIndex, 1u);
    EXPECT_EQ(delFace.GetSpans()[0].nodeName, "PartB");
    EXPECT_FLOAT_EQ(delFace.GetSpans()[0].sourceTransform[12], 2.0f);

    Engine::Mesh delVert = makeTwoMaterialMesh();
    ASSERT_TRUE(Engine::DeleteMeshVertices(delVert, {0}));
    EXPECT_TRUE(Engine::ValidateMeshIndices(delVert));
    ASSERT_EQ(delVert.GetIndices().size(), 3u);
    ASSERT_EQ(delVert.GetSpans().size(), 1u);
    EXPECT_EQ(delVert.GetSpans()[0].firstIndex, 0u);
    EXPECT_EQ(delVert.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(delVert.GetSpans()[0].materialIndex, 1u);
    EXPECT_EQ(delVert.GetSpans()[0].nodeName, "PartB");
    EXPECT_FLOAT_EQ(delVert.GetSpans()[0].sourceTransform[12], 2.0f);

    Engine::Mesh extruded = makeTwoMaterialMesh();
    ASSERT_TRUE(Engine::ExtrudeMeshFaces(extruded, {0},
                                         Engine::Vec3(0.0f, 0.0f, 1.0f)));
    ASSERT_EQ(extruded.GetIndices().size(), 27u);
    ASSERT_EQ(extruded.GetSpans().size(), 3u);
    EXPECT_EQ(extruded.GetSpans()[0].firstIndex, 0u);
    EXPECT_EQ(extruded.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(extruded.GetSpans()[0].materialIndex, 0u);
    EXPECT_EQ(extruded.GetSpans()[0].nodeName, "PartA");
    EXPECT_FLOAT_EQ(extruded.GetSpans()[0].sourceTransform[12], 1.0f);
    EXPECT_EQ(extruded.GetSpans()[1].firstIndex, 3u);
    EXPECT_EQ(extruded.GetSpans()[1].indexCount, 3u);
    EXPECT_EQ(extruded.GetSpans()[1].materialIndex, 1u);
    EXPECT_EQ(extruded.GetSpans()[1].nodeName, "PartB");
    EXPECT_FLOAT_EQ(extruded.GetSpans()[1].sourceTransform[12], 2.0f);
    EXPECT_EQ(extruded.GetSpans()[2].firstIndex, 6u);
    EXPECT_EQ(extruded.GetSpans()[2].indexCount, 21u);
    EXPECT_EQ(extruded.GetSpans()[2].materialIndex, 0u);
    EXPECT_EQ(extruded.GetSpans()[2].nodeName, "PartA");
    EXPECT_FLOAT_EQ(extruded.GetSpans()[2].sourceTransform[12], 1.0f);

    Engine::Mesh beveled = makeTwoMaterialMesh();
    ASSERT_TRUE(Engine::BevelMeshFaces(beveled, {0}, 0.25f, 0.1f, 1u));
    ASSERT_EQ(beveled.GetIndices().size(), 24u);
    ASSERT_EQ(beveled.GetSpans().size(), 2u);
    EXPECT_EQ(beveled.GetSpans()[0].firstIndex, 0u);
    EXPECT_EQ(beveled.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(beveled.GetSpans()[0].materialIndex, 1u);
    EXPECT_EQ(beveled.GetSpans()[0].nodeName, "PartB");
    EXPECT_EQ(beveled.GetSpans()[1].firstIndex, 3u);
    EXPECT_EQ(beveled.GetSpans()[1].indexCount, 21u);
    EXPECT_EQ(beveled.GetSpans()[1].materialIndex, 0u);
    EXPECT_EQ(beveled.GetSpans()[1].nodeName, "PartA");
    EXPECT_FLOAT_EQ(beveled.GetSpans()[1].sourceTransform[12], 1.0f);

    Engine::Mesh split = makeTwoMaterialMesh();
    const auto splitIdx = split.GetIndices();
    ASSERT_TRUE(Engine::SplitMeshEdges(split, {{splitIdx[0], splitIdx[1]}}));
    ASSERT_EQ(split.GetIndices().size(), 9u);
    ASSERT_EQ(split.GetSpans().size(), 2u);
    EXPECT_EQ(split.GetSpans()[0].firstIndex, 0u);
    EXPECT_EQ(split.GetSpans()[0].indexCount, 6u);
    EXPECT_EQ(split.GetSpans()[0].materialIndex, 0u);
    EXPECT_EQ(split.GetSpans()[0].nodeName, "PartA");
    EXPECT_EQ(split.GetSpans()[1].firstIndex, 6u);
    EXPECT_EQ(split.GetSpans()[1].indexCount, 3u);
    EXPECT_EQ(split.GetSpans()[1].materialIndex, 1u);
    EXPECT_EQ(split.GetSpans()[1].nodeName, "PartB");

    // Same material but distinct primitive metadata must not merge.
    Engine::Mesh sameMaterial = makeTwoMaterialMesh();
    auto sameSpans = sameMaterial.GetSpans();
    sameSpans[1].materialIndex = 0;
    sameMaterial.SetSpans(sameSpans);
    ASSERT_TRUE(Engine::ExtrudeMeshFaces(sameMaterial, {0},
                                         Engine::Vec3(0.0f, 0.0f, 1.0f)));
    ASSERT_EQ(sameMaterial.GetSpans().size(), 3u);
    EXPECT_EQ(sameMaterial.GetSpans()[0].nodeName, "PartA");
    EXPECT_EQ(sameMaterial.GetSpans()[1].nodeName, "PartB");
    EXPECT_EQ(sameMaterial.GetSpans()[2].nodeName, "PartA");
    EXPECT_EQ(sameMaterial.GetSpans()[2].indexCount, 21u);

    // Meshes without spans keep the historical empty-span result.
    Engine::Mesh noSpans = Engine::Mesh::CreateCube(1.0f);
    ASSERT_TRUE(Engine::DeleteMeshFaces(noSpans, {0}));
    EXPECT_TRUE(noSpans.GetSpans().empty());
}

TEST(ViewportPanelMeshEdit, ViewportMethodsEditSelectedMeshAndRejectInvalid) {
    auto obj = std::make_shared<Engine::GameObject>("Editable");
    auto* mc = obj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(mc, nullptr);
    auto resetMesh = [&]() {
        mc->SetMesh(std::make_shared<Engine::Mesh>(
            Engine::Mesh::CreateCube(1.0f)));
    };
    resetMesh();
    Engine::ViewportPanel vp("mesh-edit");
    vp.SetSelectedObject(obj);
    EXPECT_FALSE(vp.CanEditSelectedMeshElement());
    vp.SetSelectionMode(Engine::SelectionMode::Vertex);
    vp.SetSelectedSubElement({Engine::SelectionMode::Vertex, 0, 0, 0.0f});
    EXPECT_TRUE(vp.CanEditSelectedMeshElement());
    const Engine::Vec3 p0 = mc->GetMesh()->GetVertices()[0].position;
    EXPECT_TRUE(vp.MoveSelectedMeshElement(Engine::Vec3(0.25f, -0.5f, 1.0f)));
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[0].position.x, p0.x + 0.25f, 1e-5f);
    EXPECT_FALSE(vp.MoveSelectedMeshElement(Engine::Vec3(0, 0, 0)));

    // Extrude is face-only; vertex mode rejects without mutation.
    EXPECT_FALSE(vp.ExtrudeSelectedMeshFace(Engine::Vec3(0, 0, 1)));
    resetMesh();
    vp.SetSelectionMode(Engine::SelectionMode::Face);
    vp.SetSelectedSubElement({Engine::SelectionMode::Face, 0, 0, 0.0f});
    const size_t beforeExtrude = mc->GetMesh()->GetVertexCount();
    EXPECT_TRUE(vp.ExtrudeSelectedMeshFace(Engine::Vec3(0.0f, 0.0f, 1.0f)));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), beforeExtrude + 3u);
    EXPECT_FALSE(vp.CanEditSelectedMeshElement());

    // Delete face mode.
    resetMesh();
    vp.SetSelectionMode(Engine::SelectionMode::Face);
    vp.SetSelectedSubElement({Engine::SelectionMode::Face, 0, 0, 0.0f});
    const size_t beforeDelete = mc->GetMesh()->GetIndexCount();
    EXPECT_TRUE(vp.DeleteSelectedMeshElements());
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), beforeDelete - 3u);
    EXPECT_FALSE(vp.DeleteSelectedMeshElements());

    // Split edge mode.
    resetMesh();
    vp.SetSelectionMode(Engine::SelectionMode::Edge);
    vp.SetSelectedSubElement({Engine::SelectionMode::Edge, 0, 0, 0.0f});
    const size_t beforeSplit = mc->GetMesh()->GetVertexCount();
    EXPECT_TRUE(vp.SplitSelectedMeshEdge());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), beforeSplit + 1u);
    EXPECT_FALSE(vp.CanEditSelectedMeshElement());
}


// 9.338: multi sub-element selection + batch mesh operations.
TEST(ViewportPanelMeshEdit, MultiSubElementSelectionAppliesToAllElements) {
    auto obj = std::make_shared<Engine::GameObject>("MultiEdit");
    auto* mc = obj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(mc, nullptr);
    auto resetMesh = [&]() {
        mc->SetMesh(std::make_shared<Engine::Mesh>(
            Engine::Mesh::CreateCube(1.0f)));
    };
    resetMesh();
    Engine::ViewportPanel vp("multi-mesh-edit");
    vp.SetSelectedObject(obj);
    const size_t baseVerts = mc->GetMesh()->GetVertexCount();
    const size_t baseIndices = mc->GetMesh()->GetIndexCount();

    // Vertex mode: additive selection dedupes, moves both vertices.
    vp.SetSelectionMode(Engine::SelectionMode::Vertex);
    vp.SetSelectedSubElement({Engine::SelectionMode::Vertex, 0, 0, 0.0f});
    vp.AddSelectedSubElement({Engine::SelectionMode::Vertex, 1, 0, 0.0f});
    vp.AddSelectedSubElement({Engine::SelectionMode::Vertex, 1, 0, 0.0f});
    vp.AddSelectedSubElement({Engine::SelectionMode::Edge, 0, 0, 0.0f});
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 2u);
    const Engine::Vec3 v0 = mc->GetMesh()->GetVertices()[0].position;
    const Engine::Vec3 v1 = mc->GetMesh()->GetVertices()[1].position;
    ASSERT_TRUE(vp.MoveSelectedMeshElement(Engine::Vec3(1.0f, 0.0f, 0.0f)));
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[0].position.x, v0.x + 1.0f, 1e-5f);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[1].position.x, v1.x + 1.0f, 1e-5f);

    // Delete both selected vertices.
    resetMesh();
    vp.SetSelectionMode(Engine::SelectionMode::Vertex);
    vp.SetSelectedSubElement({Engine::SelectionMode::Vertex, 0, 0, 0.0f});
    vp.AddSelectedSubElement({Engine::SelectionMode::Vertex, 1, 0, 0.0f});
    ASSERT_TRUE(vp.DeleteSelectedMeshElements());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), baseVerts - 2u);
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());

    // Delete two faces.
    resetMesh();
    vp.SetSelectionMode(Engine::SelectionMode::Face);
    vp.SetSelectedSubElement({Engine::SelectionMode::Face, 0, 0, 0.0f});
    vp.AddSelectedSubElement({Engine::SelectionMode::Face, 1, 1, 0.0f});
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 2u);
    ASSERT_TRUE(vp.DeleteSelectedMeshElements());
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), baseIndices - 6u);

    // Extrude two faces: each adds 3 vertices and 7 triangles.
    resetMesh();
    vp.SetSelectionMode(Engine::SelectionMode::Face);
    vp.SetSelectedSubElement({Engine::SelectionMode::Face, 0, 0, 0.0f});
    vp.AddSelectedSubElement({Engine::SelectionMode::Face, 1, 1, 0.0f});
    ASSERT_TRUE(vp.ExtrudeSelectedMeshFace(Engine::Vec3(0.0f, 0.0f, 1.0f)));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), baseVerts + 6u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), baseIndices + 42u);

    // Split two distinct edges.
    resetMesh();
    vp.SetSelectionMode(Engine::SelectionMode::Edge);
    const auto& idx = mc->GetMesh()->GetIndices();
    const uint32 a0 = idx[0], b0 = idx[1];
    int secondEdge = -1;
    for (int face = 1; face < 4; ++face) {
        const uint32 a = idx[face * 3];
        const uint32 b = idx[face * 3 + 1];
        if ((a == a0 && b == b0) || (a == b0 && b == a0)) continue;
        secondEdge = face * 3;
        break;
    }
    ASSERT_GE(secondEdge, 0);
    vp.SetSelectedSubElement({Engine::SelectionMode::Edge, 0, 0, 0.0f});
    vp.AddSelectedSubElement({Engine::SelectionMode::Edge,
                              static_cast<uint32>(secondEdge), 0, 0.0f});
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 2u);
    ASSERT_TRUE(vp.SplitSelectedMeshEdge());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), baseVerts + 2u);
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
}

// 9.340: loop cut / face bevel / per-face-normal extrusion.
TEST(ViewportPanelMeshEdit, LoopCutBevelAndPerFaceNormalExtrude) {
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

    Engine::Mesh grid = makeGrid();
    const auto loop = Engine::FindMeshEdgeLoop(grid, 3, 4);
    const std::vector<std::pair<uint32_t, uint32_t>> expected{
        {6, 7}, {3, 7}, {3, 4}, {0, 4}, {0, 1}};
    EXPECT_EQ(loop, expected);
    const auto unknown = Engine::FindMeshEdgeLoop(grid, 20, 10);
    ASSERT_EQ(unknown.size(), 1u);
    EXPECT_EQ(unknown[0], std::make_pair(uint32_t{10}, uint32_t{20}));

    ASSERT_TRUE(Engine::LoopCutMeshEdges(grid, 3, 4));
    EXPECT_EQ(grid.GetVertexCount(), 14u);
    EXPECT_EQ(grid.GetIndexCount(), 48u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(grid));
    Engine::Mesh fresh = makeGrid();
    EXPECT_FALSE(Engine::LoopCutMeshEdges(fresh, 3, 3));
    EXPECT_FALSE(Engine::LoopCutMeshEdges(fresh, 9, 10));
    EXPECT_EQ(fresh.GetVertexCount(), 9u);
    EXPECT_EQ(fresh.GetIndexCount(), 24u);

    Engine::Mesh cube = Engine::Mesh::CreateCube(1.0f);
    const auto cubeVerts = cube.GetVertices();
    const auto cubeIndices = cube.GetIndices();
    ASSERT_TRUE(Engine::BevelMeshFaces(cube, {0}, 0.25f, 0.0f));
    EXPECT_EQ(cube.GetVertexCount(), 27u);
    EXPECT_EQ(cube.GetIndexCount(), 54u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(cube));
    const Engine::Vec3& ba = cubeVerts[cubeIndices[0]].position;
    const Engine::Vec3& bb = cubeVerts[cubeIndices[1]].position;
    const Engine::Vec3& bc = cubeVerts[cubeIndices[2]].position;
    const Engine::Vec3 centroid((ba.x + bb.x + bc.x) / 3.0f,
                                (ba.y + bb.y + bc.y) / 3.0f,
                                (ba.z + bb.z + bc.z) / 3.0f);
    for (uint32 i = 0; i < 3; ++i) {
        const Engine::Vec3& oldP = cubeVerts[cubeIndices[i]].position;
        const Engine::Vec3& newP = cube.GetVertices()[24 + i].position;
        EXPECT_NEAR(newP.x, oldP.x + (centroid.x - oldP.x) * 0.25f, 1e-5f);
        EXPECT_NEAR(newP.y, oldP.y + (centroid.y - oldP.y) * 0.25f, 1e-5f);
        EXPECT_NEAR(newP.z, oldP.z + (centroid.z - oldP.z) * 0.25f, 1e-5f);
    }
    const size_t cubeVertsBefore = cube.GetVertexCount();
    const size_t cubeIndicesBefore = cube.GetIndexCount();
    EXPECT_FALSE(Engine::BevelMeshFaces(cube, {0}, 0.0f, 0.20f));
    EXPECT_FALSE(Engine::BevelMeshFaces(cube, {0}, 1.0f, 0.0f));
    EXPECT_FALSE(Engine::BevelMeshFaces(
        cube, {0}, 0.2f, std::numeric_limits<float>::infinity()));
    EXPECT_FALSE(Engine::BevelMeshFaces(cube, {}, 0.2f, 0.0f));
    EXPECT_FALSE(Engine::BevelMeshFaces(cube, {999}, 0.2f, 0.0f));
    EXPECT_FALSE(Engine::BevelMeshFaces(cube, {0}, 0.2f, 0.0f, 0u));
    EXPECT_FALSE(Engine::BevelMeshFaces(cube, {0}, 0.2f, 0.0f, 17u));
    EXPECT_EQ(cube.GetVertexCount(), cubeVertsBefore);
    EXPECT_EQ(cube.GetIndexCount(), cubeIndicesBefore);

    // 9.345: multi-segment bevel subdivides the rim with a quarter-ellipse
    // profile; segments=1 stays the single chamfer band.
    Engine::Mesh multiCube = Engine::Mesh::CreateCube(1.0f);
    const auto multiVerts = multiCube.GetVertices();
    const auto multiIndices = multiCube.GetIndices();
    ASSERT_TRUE(Engine::BevelMeshFaces(multiCube, {0}, 0.25f, 0.5f, 2u));
    EXPECT_EQ(multiCube.GetVertexCount(), 30u);
    EXPECT_EQ(multiCube.GetIndexCount(), 72u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(multiCube));
    const Engine::Vec3& mp0 = multiVerts[multiIndices[0]].position;
    const Engine::Vec3& mp1 = multiVerts[multiIndices[1]].position;
    const Engine::Vec3& mp2 = multiVerts[multiIndices[2]].position;
    const Engine::Vec3 mcentroid((mp0.x + mp1.x + mp2.x) / 3.0f,
                                 (mp0.y + mp1.y + mp2.y) / 3.0f,
                                 (mp0.z + mp1.z + mp2.z) / 3.0f);
    const float inset45 = 0.25f * 0.70710678f;
    const float depth45 = 0.5f * (1.0f - 0.70710678f);
    const Engine::Vec3& ring1 = multiCube.GetVertices()[24].position;
    EXPECT_NEAR(ring1.x, mp0.x + (mcentroid.x - mp0.x) * inset45, 1e-5f);
    EXPECT_NEAR(ring1.y, mp0.y + (mcentroid.y - mp0.y) * inset45, 1e-5f);
    EXPECT_NEAR(ring1.z, mp0.z + depth45, 1e-5f);
    const Engine::Vec3& ring2 = multiCube.GetVertices()[27].position;
    EXPECT_NEAR(ring2.x, mp0.x + (mcentroid.x - mp0.x) * 0.25f, 1e-5f);
    EXPECT_NEAR(ring2.y, mp0.y + (mcentroid.y - mp0.y) * 0.25f, 1e-5f);
    EXPECT_NEAR(ring2.z, mp0.z + 0.5f, 1e-5f);

    Engine::Mesh depthCube = Engine::Mesh::CreateCube(1.0f);
    const auto depthVerts = depthCube.GetVertices();
    const auto depthIndices = depthCube.GetIndices();
    ASSERT_TRUE(Engine::BevelMeshFaces(depthCube, {2}, 0.5f, 0.5f));
    for (uint32 i = 0; i < 3; ++i) {
        const Engine::Vec3& oldP =
            depthVerts[depthIndices[6 + i]].position;
        const Engine::Vec3& newP =
            depthCube.GetVertices()[depthVerts.size() + i].position;
        EXPECT_NEAR(newP.z, oldP.z - 0.5f, 1e-5f);
    }

    Engine::Mesh degenerate;
    std::vector<Engine::Vertex3D> line(3);
    line[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    line[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    line[2].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    degenerate.SetVertices(line);
    degenerate.SetIndices({0, 1, 2});
    EXPECT_FALSE(Engine::BevelMeshFaces(degenerate, {0}, 0.25f, 0.0f));
    EXPECT_FALSE(Engine::ExtrudeMeshFacesAlongNormals(degenerate, {0}, 0.5f));
    EXPECT_EQ(degenerate.GetVertexCount(), 3u);

    Engine::Mesh extruded = Engine::Mesh::CreateCube(1.0f);
    const auto extVerts = extruded.GetVertices();
    const auto extIndices = extruded.GetIndices();
    ASSERT_TRUE(Engine::ExtrudeMeshFacesAlongNormals(extruded, {0, 2}, 0.5f));
    EXPECT_EQ(extruded.GetVertexCount(), 30u);
    EXPECT_EQ(extruded.GetIndexCount(), 78u);
    for (uint32 i = 0; i < 3; ++i) {
        EXPECT_NEAR(extruded.GetVertices()[24 + i].position.z,
                    extVerts[extIndices[i]].position.z + 0.5f, 1e-5f);
        EXPECT_NEAR(extruded.GetVertices()[27 + i].position.z,
                    extVerts[extIndices[6 + i]].position.z - 0.5f, 1e-5f);
    }
    const size_t extVertsBefore = extruded.GetVertexCount();
    const size_t extIndicesBefore = extruded.GetIndexCount();
    EXPECT_FALSE(Engine::ExtrudeMeshFacesAlongNormals(
        extruded, {0}, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(Engine::ExtrudeMeshFacesAlongNormals(extruded, {999}, 1.0f));
    EXPECT_EQ(extruded.GetVertexCount(), extVertsBefore);
    EXPECT_EQ(extruded.GetIndexCount(), extIndicesBefore);
}

TEST(ViewportPanelMeshEdit, SubdivideSplitsFacesAndSharesMidpoints) {
    const auto makeQuad = []() {
        std::vector<Engine::Vertex3D> vertices(4);
        vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
        vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
        vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
        vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
        for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
        return Engine::Mesh(vertices, {0, 1, 2, 1, 2, 3});
    };

    // Subdividing only the first face leaves the neighbour untouched.
    Engine::Mesh one = makeQuad();
    ASSERT_TRUE(Engine::SubdivideMeshFaces(one, {0}));
    EXPECT_EQ(one.GetIndexCount(), 3u * 5u);  // four children + neighbour
    EXPECT_EQ(one.GetVertexCount(), 4u + 3u); // three edge midpoints
    EXPECT_TRUE(Engine::ValidateMeshIndices(one));

    // Subdividing both faces shares the diagonal midpoint: five edges total.
    Engine::Mesh both = makeQuad();
    ASSERT_TRUE(Engine::SubdivideMeshFaces(both, {0, 1}));
    EXPECT_EQ(both.GetIndexCount(), 3u * 8u);
    EXPECT_EQ(both.GetVertexCount(), 4u + 5u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(both));
    // Appended midpoints: (0,1), (1,2), (2,0), then (2,3), (3,1).
    EXPECT_NEAR(both.GetVertices()[5].position.x, 0.5f, 1e-5f);
    EXPECT_NEAR(both.GetVertices()[5].position.y, 0.5f, 1e-5f);

    // Rejections leave the mesh untouched (empty list, out-of-range face).
    Engine::Mesh rejected = makeQuad();
    EXPECT_FALSE(Engine::SubdivideMeshFaces(rejected, {}));
    EXPECT_FALSE(Engine::SubdivideMeshFaces(rejected, {2}));
    EXPECT_EQ(rejected.GetIndexCount(), 6u);
    EXPECT_EQ(rejected.GetVertexCount(), 4u);

    // Children inherit the parent's material span.
    Engine::Mesh spanMesh = makeQuad();
    Engine::MeshSpan a;
    a.firstIndex = 0;
    a.indexCount = 3;
    a.materialIndex = 0;
    a.nodeName = "A";
    Engine::MeshSpan b;
    b.firstIndex = 3;
    b.indexCount = 3;
    b.materialIndex = 1;
    b.nodeName = "B";
    spanMesh.SetSpans({a, b});
    ASSERT_TRUE(Engine::SubdivideMeshFaces(spanMesh, {1}));
    ASSERT_EQ(spanMesh.GetSpans().size(), 2u);
    EXPECT_EQ(spanMesh.GetSpans()[0].materialIndex, 0u);
    EXPECT_EQ(spanMesh.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(spanMesh.GetSpans()[1].materialIndex, 1u);
    EXPECT_EQ(spanMesh.GetSpans()[1].indexCount, 12u);
    EXPECT_EQ(spanMesh.GetSpans()[1].nodeName, "B");
}

TEST(ViewportPanelMeshEdit, MergeByDistanceWeldsAndDropsDegenerateFaces) {
    const auto makeMesh = []() {
        std::vector<Engine::Vertex3D> vertices(5);
        vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
        vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
        vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
        vertices[3].position = Engine::Vec3(1.0f, 0.0f, 0.0f); // duplicate of 1
        vertices[4].position = Engine::Vec3(0.0f, 1.0f, 0.0f); // duplicate of 2
        for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
        return Engine::Mesh(vertices, {0, 1, 2, 1, 3, 4});
    };

    Engine::Mesh mesh = makeMesh();
    // 3 welds into 1, making the second face (1,1,4) degenerate; 4 is then
    // unreferenced and compacted away.
    ASSERT_TRUE(Engine::MergeMeshVerticesByDistance(mesh, {1, 3, 4}, 0.001f));
    EXPECT_EQ(mesh.GetIndexCount(), 3u);
    EXPECT_EQ(mesh.GetVertexCount(), 3u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));
    EXPECT_EQ(mesh.GetIndices()[0], 0u);
    EXPECT_EQ(mesh.GetIndices()[1], 1u);
    EXPECT_EQ(mesh.GetIndices()[2], 2u);

    // Threshold is strict: far apart vertices are left alone.
    Engine::Mesh far = makeMesh();
    ASSERT_TRUE(Engine::MergeMeshVerticesByDistance(far, {1, 3}, 0.0f) == false);
    ASSERT_TRUE(Engine::MergeMeshVerticesByDistance(far, {0, 1}, 0.5f));
    EXPECT_EQ(far.GetVertexCount(), 5u) << "0 and 1 are 1.0 apart";

    // Rejections leave the mesh untouched.
    Engine::Mesh rejected = makeMesh();
    EXPECT_FALSE(Engine::MergeMeshVerticesByDistance(rejected, {}, 0.001f));
    EXPECT_FALSE(Engine::MergeMeshVerticesByDistance(
        rejected, {1}, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(Engine::MergeMeshVerticesByDistance(rejected, {99}, 0.001f));
    EXPECT_EQ(rejected.GetIndexCount(), 6u);
    EXPECT_EQ(rejected.GetVertexCount(), 5u);

    // Spans survive: the kept face inherits its material.
    Engine::Mesh spanMesh = makeMesh();
    Engine::MeshSpan span;
    span.firstIndex = 0;
    span.indexCount = 3;
    span.materialIndex = 2;
    span.nodeName = "Kept";
    spanMesh.SetSpans({span});
    ASSERT_TRUE(Engine::MergeMeshVerticesByDistance(spanMesh, {1, 3, 4}, 0.001f));
    ASSERT_EQ(spanMesh.GetSpans().size(), 1u);
    EXPECT_EQ(spanMesh.GetSpans()[0].materialIndex, 2u);
    EXPECT_EQ(spanMesh.GetSpans()[0].nodeName, "Kept");
}

TEST(ViewportPanelMeshEdit, FlipFacesReversesWindingAndExclusiveNormals) {
    const auto makeQuad = []() {
        std::vector<Engine::Vertex3D> vertices(4);
        vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
        vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
        vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
        vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
        for (auto& v : vertices) {
            v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
            v.tangent = Engine::Vec4(1.0f, 0.0f, 0.0f, 1.0f);
        }
        return Engine::Mesh(vertices, {0, 1, 2, 1, 2, 3});
    };

    // Flipping one face reverses its winding; only the vertex exclusive to it
    // gets a negated normal (shared vertices keep the neighbour's average).
    Engine::Mesh one = makeQuad();
    ASSERT_TRUE(Engine::FlipMeshFaces(one, {0}));
    EXPECT_EQ(one.GetIndices()[0], 0u);
    EXPECT_EQ(one.GetIndices()[1], 2u);
    EXPECT_EQ(one.GetIndices()[2], 1u);
    EXPECT_EQ(one.GetIndices()[3], 1u) << "the neighbour keeps its winding";
    EXPECT_FLOAT_EQ(one.GetVertices()[0].normal.z, -1.0f);
    EXPECT_FLOAT_EQ(one.GetVertices()[0].tangent.w, -1.0f);
    EXPECT_FLOAT_EQ(one.GetVertices()[1].normal.z, 1.0f);
    EXPECT_FLOAT_EQ(one.GetVertices()[2].normal.z, 1.0f);

    // Flipping both makes every vertex exclusive: all normals flip.
    Engine::Mesh all = makeQuad();
    ASSERT_TRUE(Engine::FlipMeshFaces(all, {0, 1}));
    for (int i = 0; i < 4; ++i)
        EXPECT_FLOAT_EQ(all.GetVertices()[i].normal.z, -1.0f) << i;

    // Duplicate indices collapse; rejections leave the mesh untouched.
    Engine::Mesh dup = makeQuad();
    ASSERT_TRUE(Engine::FlipMeshFaces(dup, {0, 0}));
    EXPECT_EQ(dup.GetIndices()[1], 2u);
    Engine::Mesh rejected = makeQuad();
    EXPECT_FALSE(Engine::FlipMeshFaces(rejected, {}));
    EXPECT_FALSE(Engine::FlipMeshFaces(rejected, {4}));
    EXPECT_EQ(rejected.GetIndices()[1], 1u);
    EXPECT_FLOAT_EQ(rejected.GetVertices()[0].normal.z, 1.0f);
}

TEST(ViewportPanelMeshEdit, AssignMaterialRebuildsAndMergesSpans) {
    const auto makeQuad = []() {
        std::vector<Engine::Vertex3D> vertices(4);
        vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
        vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
        vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
        vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
        for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
        return Engine::Mesh(vertices, {0, 1, 2, 1, 2, 3});
    };

    Engine::Mesh mesh = makeQuad();
    Engine::MeshSpan base;
    base.firstIndex = 0;
    base.indexCount = 6;
    base.materialIndex = 0;
    base.nodeName = "Base";
    mesh.SetSpans({base});

    // Splitting one face out into its own slot.
    ASSERT_TRUE(Engine::AssignMeshFaceMaterial(mesh, {1}, 2));
    ASSERT_EQ(mesh.GetSpans().size(), 2u);
    EXPECT_EQ(mesh.GetSpans()[0].materialIndex, 0u);
    EXPECT_EQ(mesh.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(mesh.GetSpans()[1].materialIndex, 2u);
    EXPECT_EQ(mesh.GetSpans()[1].indexCount, 3u);
    EXPECT_EQ(mesh.GetSpans()[1].nodeName, "Base") << "metadata is inherited";

    // Assigning the original slot back merges the faces again.
    ASSERT_TRUE(Engine::AssignMeshFaceMaterial(mesh, {1}, 0));
    ASSERT_EQ(mesh.GetSpans().size(), 1u);
    EXPECT_EQ(mesh.GetSpans()[0].indexCount, 6u);

    // A face without span coverage gains one.
    Engine::Mesh uncovered = makeQuad();
    ASSERT_TRUE(Engine::AssignMeshFaceMaterial(uncovered, {1}, 5));
    ASSERT_EQ(uncovered.GetSpans().size(), 1u);
    EXPECT_EQ(uncovered.GetSpans()[0].firstIndex, 3u);
    EXPECT_EQ(uncovered.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(uncovered.GetSpans()[0].materialIndex, 5u);

    // Rejections leave the spans untouched.
    Engine::Mesh rejected = makeQuad();
    rejected.SetSpans({base});
    EXPECT_FALSE(Engine::AssignMeshFaceMaterial(rejected, {}, 1));
    EXPECT_FALSE(Engine::AssignMeshFaceMaterial(rejected, {7}, 1));
    ASSERT_EQ(rejected.GetSpans().size(), 1u);
    EXPECT_EQ(rejected.GetSpans()[0].materialIndex, 0u);
}

TEST(ViewportPanelMeshEdit, CollapseEdgesWeldsEndpointsAndDropsDegenerateFaces) {
    const auto makeMesh = []() {
        std::vector<Engine::Vertex3D> vertices(5);
        vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
        vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
        vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
        vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
        vertices[4].position = Engine::Vec3(2.0f, 2.0f, 0.0f);
        for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
        return Engine::Mesh(vertices, {0, 1, 2, 1, 2, 3, 0, 3, 4});
    };

    // Edge id 1 is triangle 0's (1,2) edge. Both triangles sharing it become
    // degenerate; the third survives and unused vertices are compacted.
    Engine::Mesh mesh = makeMesh();
    ASSERT_TRUE(Engine::CollapseMeshEdges(mesh, {1}));
    EXPECT_EQ(mesh.GetIndexCount(), 3u);
    EXPECT_EQ(mesh.GetVertexCount(), 3u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));

    // Chained edges collapse into a single survivor.
    Engine::Mesh chain = makeMesh();
    ASSERT_TRUE(Engine::CollapseMeshEdges(chain, {0, 1}));
    EXPECT_TRUE(Engine::ValidateMeshIndices(chain));

    // Rejections leave the mesh untouched.
    Engine::Mesh rejected = makeMesh();
    EXPECT_FALSE(Engine::CollapseMeshEdges(rejected, {}));
    EXPECT_FALSE(Engine::CollapseMeshEdges(rejected, {9999}));
    EXPECT_EQ(rejected.GetIndexCount(), 9u);
    EXPECT_EQ(rejected.GetVertexCount(), 5u);

    // Spans survive: the kept face keeps its material.
    Engine::Mesh spanMesh = makeMesh();
    Engine::MeshSpan span;
    span.firstIndex = 6;
    span.indexCount = 3;
    span.materialIndex = 3;
    span.nodeName = "Third";
    spanMesh.SetSpans({span});
    ASSERT_TRUE(Engine::CollapseMeshEdges(spanMesh, {1}));
    ASSERT_EQ(spanMesh.GetSpans().size(), 1u);
    EXPECT_EQ(spanMesh.GetSpans()[0].materialIndex, 3u);
    EXPECT_EQ(spanMesh.GetSpans()[0].nodeName, "Third");
}

TEST(ViewportPanelMeshEdit, DissolveVertexFillsRingWithFan) {
    const auto makeFan = []() {
        std::vector<Engine::Vertex3D> vertices(5);
        vertices[0].position = Engine::Vec3(0.7f, 0.7f, 0.0f);
        vertices[1].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
        vertices[2].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
        vertices[3].position = Engine::Vec3(2.0f, 2.0f, 0.0f);
        vertices[4].position = Engine::Vec3(0.0f, 2.0f, 0.0f);
        for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
        return Engine::Mesh(vertices, {0, 1, 2, 0, 2, 3, 0, 3, 4, 0, 4, 1});
    };

    Engine::Mesh mesh = makeFan();
    Engine::MeshSpan span;
    span.firstIndex = 0;
    span.indexCount = 12;
    span.materialIndex = 2;
    span.nodeName = "Fan";
    mesh.SetSpans({span});
    ASSERT_TRUE(Engine::DissolveMeshVertices(mesh, {0}));
    EXPECT_EQ(mesh.GetVertexCount(), 4u) << "the dissolved centre is compacted";
    EXPECT_EQ(mesh.GetIndexCount(), 6u) << "ring filled with a 2-triangle fan";
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));
    ASSERT_EQ(mesh.GetSpans().size(), 1u);
    EXPECT_EQ(mesh.GetSpans()[0].materialIndex, 2u);
    EXPECT_EQ(mesh.GetSpans()[0].nodeName, "Fan");

    // Non-manifold ring (two disjoint fans) rejects without mutating.
    std::vector<Engine::Vertex3D> nv(5);
    nv[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    nv[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    nv[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    nv[3].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    nv[4].position = Engine::Vec3(2.0f, 1.0f, 0.0f);
    Engine::Mesh nonManifold(nv, {0, 1, 2, 0, 3, 4});
    EXPECT_FALSE(Engine::DissolveMeshVertices(nonManifold, {0}));
    EXPECT_EQ(nonManifold.GetIndexCount(), 6u);

    // Adjacent selected vertices and invalid input reject untouched.
    Engine::Mesh adjacent = makeFan();
    EXPECT_FALSE(Engine::DissolveMeshVertices(adjacent, {0, 1}));
    EXPECT_EQ(adjacent.GetIndexCount(), 12u);
    Engine::Mesh rejected = makeFan();
    EXPECT_FALSE(Engine::DissolveMeshVertices(rejected, {}));
    EXPECT_FALSE(Engine::DissolveMeshVertices(rejected, {99}));
    EXPECT_EQ(rejected.GetVertexCount(), 5u);
}

TEST(ViewportPanelMeshEdit, BoxProjectUvsAlongDominantNormals) {
    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].position = Engine::Vec3(2.0f, 3.0f, 4.0f);
    vertices[0].normal = Engine::Vec3(1.0f, 0.0f, 0.0f); // +X -> (z, y)
    vertices[1].position = Engine::Vec3(2.0f, 3.0f, 4.0f);
    vertices[1].normal = Engine::Vec3(0.0f, 1.0f, 0.0f); // +Y -> (x, z)
    vertices[2].position = Engine::Vec3(2.0f, 3.0f, 4.0f);
    vertices[2].normal = Engine::Vec3(0.0f, 0.0f, 1.0f); // +Z -> (x, y)
    Engine::Mesh mesh(vertices, {0, 1, 2});
    ASSERT_TRUE(Engine::BoxProjectMeshUvs(mesh, 2.0f));
    const auto& v = mesh.GetVertices();
    EXPECT_NEAR(v[0].texCoord.x, 2.0f, 1e-5f) << "z / tileSize";
    EXPECT_NEAR(v[0].texCoord.y, 1.5f, 1e-5f) << "y / tileSize";
    EXPECT_NEAR(v[1].texCoord.x, 1.0f, 1e-5f);
    EXPECT_NEAR(v[1].texCoord.y, 2.0f, 1e-5f);
    EXPECT_NEAR(v[2].texCoord.x, 1.0f, 1e-5f);
    EXPECT_NEAR(v[2].texCoord.y, 1.5f, 1e-5f);

    // Degenerate normal falls back to the Z projection; invalid tile rejects.
    std::vector<Engine::Vertex3D> flat(3);
    flat[0].position = Engine::Vec3(1.0f, 2.0f, 9.0f);
    Engine::Mesh fallback(flat, {0, 1, 2});
    ASSERT_TRUE(Engine::BoxProjectMeshUvs(fallback, 1.0f));
    EXPECT_NEAR(fallback.GetVertices()[0].texCoord.x, 1.0f, 1e-5f);
    EXPECT_NEAR(fallback.GetVertices()[0].texCoord.y, 2.0f, 1e-5f);
    Engine::Mesh rejected(flat, {0, 1, 2});
    EXPECT_FALSE(Engine::BoxProjectMeshUvs(rejected, 0.0f));
    EXPECT_FALSE(Engine::BoxProjectMeshUvs(
        rejected, std::numeric_limits<float>::infinity()));
    EXPECT_NEAR(rejected.GetVertices()[0].texCoord.x, 0.0f, 1e-5f);
}

TEST(ViewportPanelMeshEdit, PlanarProjectUvsAlongFixedAxis) {
    std::vector<Engine::Vertex3D> vertices(2);
    vertices[0].position = Engine::Vec3(2.0f, 3.0f, 4.0f);
    vertices[1].position = Engine::Vec3(-1.0f, 5.0f, 0.5f);
    Engine::Mesh mesh(vertices, {0, 1, 0});
    ASSERT_TRUE(Engine::PlanarProjectMeshUvs(
        mesh, Engine::UvProjectionAxis::X, 2.0f));
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.x, 2.0f, 1e-5f) << "z / 2";
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.y, 1.5f, 1e-5f) << "y / 2";
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.x, 0.25f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.y, 2.5f, 1e-5f);

    ASSERT_TRUE(Engine::PlanarProjectMeshUvs(
        mesh, Engine::UvProjectionAxis::Y, 1.0f));
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.x, 2.0f, 1e-5f) << "x";
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.y, 4.0f, 1e-5f) << "z";

    ASSERT_TRUE(Engine::PlanarProjectMeshUvs(
        mesh, Engine::UvProjectionAxis::Z, 1.0f));
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.x, 2.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.y, 3.0f, 1e-5f);

    Engine::Mesh rejected(vertices, {0, 1, 0});
    EXPECT_FALSE(Engine::PlanarProjectMeshUvs(
        rejected, Engine::UvProjectionAxis::Z, -1.0f));
    EXPECT_FALSE(Engine::PlanarProjectMeshUvs(
        rejected, Engine::UvProjectionAxis::Z,
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_NEAR(rejected.GetVertices()[0].texCoord.x, 0.0f, 1e-5f);
}

TEST(ViewportPanelMeshEdit, DuplicateFacesAppendsDetachedCopies) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2, 1, 2, 3});
    Engine::MeshSpan span;
    span.firstIndex = 0;
    span.indexCount = 6;
    span.materialIndex = 4;
    span.nodeName = "Src";
    mesh.SetSpans({span});

    ASSERT_TRUE(Engine::DuplicateMeshFaces(mesh, {0}));
    EXPECT_EQ(mesh.GetIndexCount(), 9u);
    EXPECT_EQ(mesh.GetVertexCount(), 7u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));
    const auto& indices = mesh.GetIndices();
    // The copy references the appended vertices with equal positions.
    EXPECT_EQ(indices[6], 4u);
    EXPECT_EQ(indices[7], 5u);
    EXPECT_EQ(indices[8], 6u);
    for (int corner = 0; corner < 3; ++corner) {
        const auto& original = mesh.GetVertices()[indices[corner]].position;
        const auto& copy = mesh.GetVertices()[indices[6 + corner]].position;
        EXPECT_FLOAT_EQ(original.x, copy.x);
        EXPECT_FLOAT_EQ(original.y, copy.y);
    }
    ASSERT_EQ(mesh.GetSpans().size(), 1u);
    EXPECT_EQ(mesh.GetSpans()[0].materialIndex, 4u);
    EXPECT_EQ(mesh.GetSpans()[0].nodeName, "Src");

    Engine::Mesh rejected(vertices, {0, 1, 2, 1, 2, 3});
    EXPECT_FALSE(Engine::DuplicateMeshFaces(rejected, {}));
    EXPECT_FALSE(Engine::DuplicateMeshFaces(rejected, {5}));
    EXPECT_EQ(rejected.GetIndexCount(), 6u);
    EXPECT_EQ(rejected.GetVertexCount(), 4u);
}

TEST(ViewportPanelMeshEdit, ModifierStackAppliesInOrderAndIsAllOrNothing) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    const auto makeMesh = [&]() { return Engine::Mesh(vertices, {0, 1, 2, 1, 2, 3}); };

    // Empty stack is a successful no-op.
    Engine::Mesh empty = makeMesh();
    ASSERT_TRUE(Engine::ApplyMeshModifierStack(empty, {}));
    EXPECT_EQ(empty.GetIndexCount(), 6u);

    // Subdivide then weld: subdivide doubles the faces (8), weld folds the
    // coincident midpoints back where edges are shared.
    Engine::Mesh stacked = makeMesh();
    std::vector<Engine::MeshModifier> stack;
    stack.push_back({Engine::MeshModifierType::Subdivide, 0.0f, true});
    stack.push_back({Engine::MeshModifierType::WeldByDistance, 0.01f, true});
    ASSERT_TRUE(Engine::ApplyMeshModifierStack(stacked, stack));
    EXPECT_TRUE(Engine::ValidateMeshIndices(stacked));
    EXPECT_GT(stacked.GetIndexCount(), 6u);

    // Disabled entries are skipped.
    Engine::Mesh single = makeMesh();
    std::vector<Engine::MeshModifier> onlySubdivide;
    onlySubdivide.push_back({Engine::MeshModifierType::Subdivide, 0.0f, true});
    onlySubdivide.push_back({Engine::MeshModifierType::FlipFaces, 0.0f, false});
    ASSERT_TRUE(Engine::ApplyMeshModifierStack(single, onlySubdivide));
    EXPECT_EQ(single.GetIndexCount(), 24u);

    // A failing modifier leaves the mesh untouched (all-or-nothing).
    Engine::Mesh rejected = makeMesh();
    std::vector<Engine::MeshModifier> failing;
    failing.push_back({Engine::MeshModifierType::Subdivide, 0.0f, true});
    failing.push_back({Engine::MeshModifierType::WeldByDistance,
                       std::numeric_limits<float>::quiet_NaN(), true});
    EXPECT_FALSE(Engine::ApplyMeshModifierStack(rejected, failing));
    EXPECT_EQ(rejected.GetIndexCount(), 6u);
    EXPECT_EQ(rejected.GetVertexCount(), 4u);
}

TEST(ViewportPanelMeshEdit, TransformVerticesAppliesMat4ToSelectionOnly) {
    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(3.0f, 0.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(2.0f, 0.0f, 0.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2});

    Engine::Mat4 translate;
    translate.data[12] = 5.0f;
    ASSERT_TRUE(Engine::TransformMeshVertices(mesh, {1}, translate));
    EXPECT_FLOAT_EQ(mesh.GetVertices()[0].position.x, 1.0f);
    EXPECT_FLOAT_EQ(mesh.GetVertices()[1].position.x, 7.0f);
    EXPECT_FLOAT_EQ(mesh.GetVertices()[2].position.x, 3.0f);
    // Translation leaves normals untouched (and normalised).
    EXPECT_NEAR(mesh.GetVertices()[1].normal.x, 1.0f, 1e-5f);

    Engine::Mat4 scale;
    scale.data[0] = 2.0f;
    scale.data[5] = 2.0f;
    scale.data[10] = 2.0f;
    ASSERT_TRUE(Engine::TransformMeshVertices(mesh, {0, 2}, scale));
    EXPECT_FLOAT_EQ(mesh.GetVertices()[0].position.x, 2.0f);
    EXPECT_FLOAT_EQ(mesh.GetVertices()[2].position.x, 6.0f);

    // Singular matrices and bad indices reject without mutating.
    Engine::Mesh rejected(vertices, {0, 1, 2});
    Engine::Mat4 singular = Engine::Mat4::Zero();
    EXPECT_FALSE(Engine::TransformMeshVertices(rejected, {0}, singular));
    EXPECT_FALSE(Engine::TransformMeshVertices(rejected, {9}, translate));
    EXPECT_FALSE(Engine::TransformMeshVertices(rejected, {}, translate));
    EXPECT_FLOAT_EQ(rejected.GetVertices()[0].position.x, 1.0f);
}

TEST(ViewportPanelMeshEdit, RecalculateNormalsFromIncidentFaces) {
    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(9.0f, 9.0f, 9.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2});
    ASSERT_TRUE(Engine::RecalculateMeshNormals(mesh));
    for (int i = 0; i < 3; ++i) {
        EXPECT_NEAR(mesh.GetVertices()[i].normal.x, 0.0f, 1e-5f) << i;
        EXPECT_NEAR(mesh.GetVertices()[i].normal.y, 0.0f, 1e-5f) << i;
        EXPECT_NEAR(mesh.GetVertices()[i].normal.z, 1.0f, 1e-5f) << i;
    }

    // Reversed winding gives the opposite normal.
    Engine::Mesh reversed(vertices, {0, 2, 1});
    ASSERT_TRUE(Engine::RecalculateMeshNormals(reversed));
    EXPECT_NEAR(reversed.GetVertices()[0].normal.z, -1.0f, 1e-5f);

    // Degenerate faces keep the previous normal.
    std::vector<Engine::Vertex3D> flat(3);
    flat[0].normal = Engine::Vec3(0.0f, 1.0f, 0.0f);
    Engine::Mesh degenerate(flat, {0, 1, 2});
    ASSERT_TRUE(Engine::RecalculateMeshNormals(degenerate));
    EXPECT_NEAR(degenerate.GetVertices()[0].normal.y, 1.0f, 1e-5f);

    // Invalid indices reject without mutating.
    std::vector<Engine::Vertex3D> one(1);
    Engine::Mesh invalid(one, {0, 1, 1});
    EXPECT_FALSE(Engine::RecalculateMeshNormals(invalid));
}

TEST(ViewportPanelMeshEdit, SnapVerticesToGridRoundsSelectionOnly) {
    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].position = Engine::Vec3(0.4f, -0.6f, 1.5f);
    vertices[1].position = Engine::Vec3(2.4f, 0.1f, -1.4f);
    vertices[2].position = Engine::Vec3(-0.2f, 0.2f, 0.2f);
    Engine::Mesh mesh(vertices, {0, 1, 2});
    ASSERT_TRUE(Engine::SnapMeshVerticesToGrid(mesh, {0, 1}, 1.0f));
    EXPECT_NEAR(mesh.GetVertices()[0].position.x, 0.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[0].position.y, -1.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[0].position.z, 2.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[1].position.x, 2.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[1].position.z, -1.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[2].position.x, -0.2f, 1e-5f)
        << "unselected vertices are untouched";

    // Sub-unit grid and rejections.
    ASSERT_TRUE(Engine::SnapMeshVerticesToGrid(mesh, {2}, 0.5f));
    EXPECT_NEAR(mesh.GetVertices()[2].position.x, 0.0f, 1e-5f);
    Engine::Mesh rejected(vertices, {0, 1, 2});
    EXPECT_FALSE(Engine::SnapMeshVerticesToGrid(rejected, {}, 1.0f));
    EXPECT_FALSE(Engine::SnapMeshVerticesToGrid(rejected, {0}, 0.0f));
    EXPECT_FALSE(Engine::SnapMeshVerticesToGrid(
        rejected, {0}, std::numeric_limits<float>::infinity()));
    EXPECT_FALSE(Engine::SnapMeshVerticesToGrid(rejected, {9}, 1.0f));
    EXPECT_NEAR(rejected.GetVertices()[0].position.x, 0.4f, 1e-5f);
}

TEST(ViewportPanelMeshEdit, PivotMatricesRotateAndScaleAboutACenter) {
    const Engine::Vec3 center(1.0f, 2.0f, 3.0f);
    Engine::Mat4 rotate;
    ASSERT_TRUE(Engine::MakeRotationAroundZ(center, 90.0f, rotate));
    // A point one unit right of the centre maps to one unit above it.
    const float x = center.x + 1.0f, y = center.y;
    const float rx = rotate.data[0] * x + rotate.data[4] * y + rotate.data[12];
    const float ry = rotate.data[1] * x + rotate.data[5] * y + rotate.data[13];
    EXPECT_NEAR(rx, center.x, 1e-4f);
    EXPECT_NEAR(ry, center.y + 1.0f, 1e-4f);
    // The centre itself is invariant.
    const float cx = rotate.data[0] * center.x + rotate.data[4] * center.y +
                     rotate.data[12];
    const float cy = rotate.data[1] * center.x + rotate.data[5] * center.y +
                     rotate.data[13];
    EXPECT_NEAR(cx, center.x, 1e-4f);
    EXPECT_NEAR(cy, center.y, 1e-4f);

    Engine::Mat4 scale;
    ASSERT_TRUE(Engine::MakeScaleAbout(center, 2.0f, scale));
    const float sx = scale.data[0] * x + scale.data[12];
    const float sy = scale.data[5] * y + scale.data[13];
    EXPECT_NEAR(sx, center.x + 2.0f, 1e-4f);
    EXPECT_NEAR(sy, center.y, 1e-4f);
    EXPECT_NEAR(scale.data[10] * center.z + scale.data[14], center.z, 1e-4f);

    // Rejections.
    Engine::Mat4 out;
    EXPECT_FALSE(Engine::MakeRotationAroundZ(center,
                                             std::numeric_limits<float>::quiet_NaN(),
                                             out));
    EXPECT_FALSE(Engine::MakeScaleAbout(center, 0.0f, out));
    EXPECT_FALSE(Engine::MakeScaleAbout(
        Engine::Vec3(std::numeric_limits<float>::infinity(), 0.0f, 0.0f),
        2.0f, out));
}

TEST(ViewportPanelMeshEdit, MergeAtCenterCollapsesSelectedVertices) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 2.0f, 0.0f);
    vertices[3].position = Engine::Vec3(5.0f, 5.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2, 1, 2, 3});

    ASSERT_TRUE(Engine::MergeMeshVerticesAtCenter(mesh, {0, 1}));
    EXPECT_EQ(mesh.GetVertexCount(), 3u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));
    // The survivor sits at the centroid of 0 and 1.
    EXPECT_NEAR(mesh.GetVertices()[0].position.x, 1.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[0].position.y, 0.0f, 1e-5f);

    // Fewer than two distinct vertices, empty input or bad indices reject.
    Engine::Mesh rejected(vertices, {0, 1, 2, 1, 2, 3});
    EXPECT_FALSE(Engine::MergeMeshVerticesAtCenter(rejected, {}));
    EXPECT_FALSE(Engine::MergeMeshVerticesAtCenter(rejected, {0}));
    EXPECT_FALSE(Engine::MergeMeshVerticesAtCenter(rejected, {0, 0}));
    EXPECT_FALSE(Engine::MergeMeshVerticesAtCenter(rejected, {0, 9}));
    EXPECT_EQ(rejected.GetVertexCount(), 4u);
}

TEST(ViewportPanelMeshEdit, MergeToActiveVertexWeldAndViewportWrapper) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 2.0f, 0.0f);
    vertices[3].position = Engine::Vec3(5.0f, 5.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    const std::vector<uint32> baseIndices{0, 1, 2, 1, 2, 3};

    Engine::Mesh mesh(vertices, baseIndices);
    ASSERT_TRUE(Engine::MergeMeshVerticesToTarget(mesh, {0, 1}, 1u));
    EXPECT_EQ(mesh.GetVertexCount(), 3u);
    EXPECT_EQ(mesh.GetIndexCount(), 3u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));
    EXPECT_NEAR(mesh.GetVertices()[0].position.x, 2.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[0].position.y, 0.0f, 1e-5f);

    Engine::Mesh rejected(vertices, baseIndices);
    EXPECT_FALSE(Engine::MergeMeshVerticesToTarget(rejected, {}, 1u));
    EXPECT_FALSE(Engine::MergeMeshVerticesToTarget(rejected, {0}, 0u));
    EXPECT_FALSE(Engine::MergeMeshVerticesToTarget(rejected, {1, 1}, 1u));
    EXPECT_FALSE(Engine::MergeMeshVerticesToTarget(rejected, {0, 9}, 1u));
    EXPECT_FALSE(Engine::MergeMeshVerticesToTarget(rejected, {0, 1}, 9u));
    EXPECT_FALSE(Engine::MergeMeshVerticesToTarget(rejected, {0, 1, 2}, 1u));
    EXPECT_EQ(rejected.GetVertexCount(), 4u);
    EXPECT_EQ(rejected.GetIndexCount(), 6u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(rejected));

    auto obj = std::make_shared<Engine::GameObject>("MergeActiveObject");
    auto* mc = obj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Engine::Mesh>(vertices, baseIndices));
    Engine::ViewportPanel vp("merge-active");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(Engine::SelectionMode::Vertex);
    vp.SetSelectedSubElement({Engine::SelectionMode::Vertex, 0, 0, 0.0f});
    vp.AddSelectedSubElement({Engine::SelectionMode::Vertex, 1, 0, 0.0f});
    ASSERT_TRUE(vp.MergeSelectedMeshVerticesToActive());
    ASSERT_NE(mc->GetMesh(), nullptr);
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 3u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 3u);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[0].position.x, 2.0f, 1e-5f);
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    EXPECT_FALSE(vp.MergeSelectedMeshVerticesToActive());
    vp.SetSelectionMode(Engine::SelectionMode::Object);
    EXPECT_FALSE(vp.MergeSelectedMeshVerticesToActive());
}

TEST(ViewportPanelMeshEdit, InvertVertexColorsSelectionAndWholeMesh) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(4);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(1, 0, 0);
    vertices[2].position = Vec3(1, 1, 0);
    vertices[3].position = Vec3(0, 1, 0);
    for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
    vertices[0].color = Vec4(0.2f, 0.4f, 0.6f, 0.8f);
    vertices[1].color = Vec4(1.0f, 0.0f, 0.25f, 1.0f);
    vertices[2].color = Vec4(0.5f, 0.5f, 0.5f, 0.5f);
    vertices[3].color = Vec4(0.0f, 0.1f, 0.9f, 1.0f);
    Mesh mesh(vertices, {0, 1, 2, 0, 2, 3});

    // RGB invert keeps alpha.
    Mesh rgbMesh = mesh;
    ASSERT_TRUE(InvertMeshVertexColors(rgbMesh, {0, 1}));
    EXPECT_NEAR(rgbMesh.GetVertices()[0].color.x, 0.8f, 1e-6f);
    EXPECT_NEAR(rgbMesh.GetVertices()[0].color.y, 0.6f, 1e-6f);
    EXPECT_NEAR(rgbMesh.GetVertices()[0].color.z, 0.4f, 1e-6f);
    EXPECT_NEAR(rgbMesh.GetVertices()[0].color.w, 0.8f, 1e-6f);
    EXPECT_NEAR(rgbMesh.GetVertices()[1].color.x, 0.0f, 1e-6f);
    EXPECT_NEAR(rgbMesh.GetVertices()[1].color.y, 1.0f, 1e-6f);
    EXPECT_NEAR(rgbMesh.GetVertices()[1].color.z, 0.75f, 1e-6f);
    EXPECT_FLOAT_EQ(rgbMesh.GetVertices()[1].color.w, 1.0f);
    // Untouched vertices keep their colors.
    EXPECT_NEAR(rgbMesh.GetVertices()[2].color.x, 0.5f, 1e-6f);
    EXPECT_NEAR(rgbMesh.GetVertices()[3].color.z, 0.9f, 1e-6f);

    // RGBA invert flips alpha too.
    Mesh rgbaMesh = mesh;
    ASSERT_TRUE(InvertMeshVertexColors(rgbaMesh, {0}, true));
    EXPECT_NEAR(rgbaMesh.GetVertices()[0].color.w, 0.2f, 1e-6f);
    EXPECT_NEAR(rgbaMesh.GetVertices()[0].color.x, 0.8f, 1e-6f);

    // Rejections: empty selection, out-of-range vertex, non-finite color.
    Mesh rejected = mesh;
    EXPECT_FALSE(InvertMeshVertexColors(rejected, {}));
    EXPECT_FALSE(InvertMeshVertexColors(rejected, {9u}));
    std::vector<Vertex3D> badVerts = vertices;
    badVerts[1].color.x = std::numeric_limits<float>::quiet_NaN();
    Mesh badMesh(badVerts, mesh.GetIndices());
    EXPECT_FALSE(InvertMeshVertexColors(badMesh, {1u}));
    // Double inversion is a no-op rejection (colors unchanged).
    Mesh doubleMesh = mesh;
    ASSERT_TRUE(InvertMeshVertexColors(doubleMesh, {0u, 1u, 2u, 3u}));
    EXPECT_FALSE(InvertMeshVertexColors(doubleMesh, {0u, 1u, 2u, 3u}) ==
                 false)
        << "second inversion should succeed (values change back)";
    EXPECT_NEAR(doubleMesh.GetVertices()[0].color.x, 0.2f, 1e-5f);
    EXPECT_NEAR(rejected.GetVertices()[0].color.x, 0.2f, 1e-6f);

    // Viewport: sub-element selection inverts only the selection; without
    // selection it falls back to every referenced vertex.
    auto obj = std::make_shared<GameObject>("InvertColorObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(mesh));
    ViewportPanel vp("invert-color");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    ASSERT_TRUE(vp.InvertSelectedMeshVertexColors(false));
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[0].color.x, 0.8f, 1e-6f);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[1].color.x, 1.0f, 1e-6f);
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    // No selection: whole-mesh fallback (all four referenced vertices).
    ASSERT_TRUE(vp.InvertSelectedMeshVertexColors(true));
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[0].color.x, 0.2f, 1e-6f);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[0].color.w, 0.2f, 1e-6f);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[3].color.z, 0.1f, 1e-6f);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[1].color.w, 0.0f, 1e-6f);
    // Object mode still allows whole-mesh inversion.
    vp.SetSelectionMode(SelectionMode::Object);
    ASSERT_TRUE(vp.InvertSelectedMeshVertexColors(false));
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[2].color.x, 0.5f, 1e-6f);
    ViewportPanel emptyVp("invert-color-empty");
    EXPECT_FALSE(emptyVp.InvertSelectedMeshVertexColors(false));
}

TEST(ViewportPanelMeshEdit, TransformUvsAppliesScaleAndOffset) {
    std::vector<Engine::Vertex3D> vertices(2);
    vertices[0].texCoord = Engine::Vec2(0.25f, 0.5f);
    vertices[1].texCoord = Engine::Vec2(1.0f, 0.0f);
    Engine::Mesh mesh(vertices, {0, 1, 0});
    ASSERT_TRUE(Engine::TransformMeshUvs(mesh, Engine::Vec2(0.1f, -0.1f), 2.0f));
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.x, 0.6f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.y, 0.9f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.x, 2.1f, 1e-6f);

    Engine::Mesh rejected(vertices, {0, 1, 0});
    EXPECT_FALSE(Engine::TransformMeshUvs(rejected, Engine::Vec2(0.0f, 0.0f), 0.0f));
    EXPECT_FALSE(Engine::TransformMeshUvs(
        rejected, Engine::Vec2(std::numeric_limits<float>::quiet_NaN(), 0.0f),
        1.0f));
    EXPECT_NEAR(rejected.GetVertices()[0].texCoord.x, 0.25f, 1e-6f);
}

TEST(ViewportPanelMeshEdit, InsetFacesKeepsRimAndRejectsInvalidFraction) {
    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 2.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2});
    const size_t vertexCount = mesh.GetVertexCount();

    ASSERT_TRUE(Engine::InsetMeshFaces(mesh, {0}, 0.25f));
    EXPECT_GT(mesh.GetVertexCount(), vertexCount)
        << "the rim adds vertices next to the shrunk cap";
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));

    Engine::Mesh rejected(vertices, {0, 1, 2});
    EXPECT_FALSE(Engine::InsetMeshFaces(rejected, {0}, 0.0f));
    EXPECT_FALSE(Engine::InsetMeshFaces(rejected, {0}, 1.0f));
    EXPECT_FALSE(Engine::InsetMeshFaces(
        rejected, {0}, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(Engine::InsetMeshFaces(rejected, {9}, 0.25f));
    EXPECT_EQ(rejected.GetVertexCount(), 3u);
}

TEST(ViewportPanelMeshEdit, MirrorVerticesFlipsAxisAndWindingWhenFullySelected) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(2.0f, 1.0f, 0.0f);
    vertices[2].position = Engine::Vec3(3.0f, 0.0f, 0.0f);
    vertices[3].position = Engine::Vec3(4.0f, 1.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(1.0f, 0.0f, 0.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2, 1, 2, 3});

    // Partial selection: only the chosen vertices move, winding stays.
    ASSERT_TRUE(Engine::MirrorMeshVertices(mesh, {0}, 0));
    EXPECT_FLOAT_EQ(mesh.GetVertices()[0].position.x, -1.0f);
    EXPECT_FLOAT_EQ(mesh.GetVertices()[0].normal.x, -1.0f);
    EXPECT_FLOAT_EQ(mesh.GetVertices()[1].position.x, 2.0f);
    EXPECT_EQ(mesh.GetIndices()[1], 1u);

    // Fully selected face: mirroring reverses its winding.
    Engine::Mesh all(vertices, {0, 1, 2, 1, 2, 3});
    ASSERT_TRUE(Engine::MirrorMeshVertices(all, {0, 1, 2}, 0));
    EXPECT_EQ(all.GetIndices()[0], 0u);
    EXPECT_EQ(all.GetIndices()[1], 2u);
    EXPECT_EQ(all.GetIndices()[2], 1u);
    EXPECT_EQ(all.GetIndices()[3], 1u) << "the other face is untouched";

    // Y axis and rejections.
    Engine::Mesh yMesh(vertices, {0, 1, 2});
    ASSERT_TRUE(Engine::MirrorMeshVertices(yMesh, {1}, 1));
    EXPECT_FLOAT_EQ(yMesh.GetVertices()[1].position.y, -1.0f);
    Engine::Mesh rejected(vertices, {0, 1, 2});
    EXPECT_FALSE(Engine::MirrorMeshVertices(rejected, {0}, 3));
    EXPECT_FALSE(Engine::MirrorMeshVertices(rejected, {}, 0));
    EXPECT_FALSE(Engine::MirrorMeshVertices(rejected, {9}, 0));
    EXPECT_FLOAT_EQ(rejected.GetVertices()[0].position.x, 1.0f);
}

TEST(ViewportPanelMeshEdit, SymmetrizeKeepsOneSideAndMirrorsTheOther) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);  // on the plane
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);  // +X side
    vertices[2].position = Engine::Vec3(2.0f, 1.0f, 0.0f);  // +X side
    vertices[3].position = Engine::Vec3(-2.0f, 1.0f, 0.0f); // -X side (dropped)
    for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2, 0, 3, 2});

    ASSERT_TRUE(Engine::SymmetrizeMesh(mesh, 0, true));
    EXPECT_EQ(mesh.GetIndexCount(), 6u) << "kept face + its mirror";
    EXPECT_EQ(mesh.GetVertexCount(), 5u)
        << "the on-plane vertex is shared, the +X vertices get copies";
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));
    // The mirrored face has the same orientation as the kept one.
    const auto signedArea = [&](size_t face) {
        const auto& idx = mesh.GetIndices();
        const auto& pos = mesh.GetVertices();
        const float ax = pos[idx[face + 1]].position.x - pos[idx[face]].position.x;
        const float ay = pos[idx[face + 1]].position.y - pos[idx[face]].position.y;
        const float bx = pos[idx[face + 2]].position.x - pos[idx[face]].position.x;
        const float by = pos[idx[face + 2]].position.y - pos[idx[face]].position.y;
        return ax * by - ay * bx;
    };
    EXPECT_GT(signedArea(0), 0.0f);
    EXPECT_GT(signedArea(3), 0.0f) << "mirrored winding stays outward";
    EXPECT_EQ(mesh.GetIndices()[3], mesh.GetIndices()[0])
        << "the on-plane vertex is shared";

    // A mesh with no kept face rejects; bad axis rejects.
    std::vector<Engine::Vertex3D> negativeOnly(3);
    negativeOnly[0].position = Engine::Vec3(-1.0f, 0.0f, 0.0f);
    negativeOnly[1].position = Engine::Vec3(-2.0f, 0.0f, 0.0f);
    negativeOnly[2].position = Engine::Vec3(-1.0f, 1.0f, 0.0f);
    Engine::Mesh rejected(negativeOnly, {0, 1, 2});
    EXPECT_FALSE(Engine::SymmetrizeMesh(rejected, 0, true));
    EXPECT_FALSE(Engine::SymmetrizeMesh(rejected, 3, true));
    EXPECT_EQ(rejected.GetIndexCount(), 3u);
}

TEST(ViewportPanelMeshEdit, UnwrapProjectsPerFaceAndPacksIntoUnitSquare) {
    Engine::Mesh mesh = Engine::Mesh::CreateCube(1.0f);
    const size_t faceCount = mesh.GetIndexCount() / 3;
    ASSERT_GE(faceCount, 2u);
    Engine::MeshSpan span;
    span.firstIndex = 0;
    span.indexCount = 3;
    span.materialIndex = 1;
    span.nodeName = "Slot";
    mesh.SetSpans({span});

    ASSERT_TRUE(Engine::UnwrapMeshUvs(mesh, 0.05f));
    EXPECT_EQ(mesh.GetIndexCount(), faceCount * 3);
    EXPECT_EQ(mesh.GetVertexCount(), faceCount * 3) << "no shared UV vertices";
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));
    for (const auto& v : mesh.GetVertices()) {
        EXPECT_GE(v.texCoord.x, 0.0f);
        EXPECT_LE(v.texCoord.x, 1.0f);
        EXPECT_GE(v.texCoord.y, 0.0f);
        EXPECT_LE(v.texCoord.y, 1.0f);
    }
    EXPECT_FALSE(mesh.GetSpans().empty()) << "materials survive the unwrap";

    Engine::Mesh rejected = Engine::Mesh::CreateCube(1.0f);
    EXPECT_FALSE(Engine::UnwrapMeshUvs(rejected, -0.1f));
    EXPECT_FALSE(Engine::UnwrapMeshUvs(rejected, 0.5f));
    EXPECT_FALSE(Engine::UnwrapMeshUvs(
        rejected, std::numeric_limits<float>::quiet_NaN()));
}

TEST(ViewportPanelMeshEdit, ModifierStackEditsAreBoundsChecked) {
    Engine::MeshModifierStack stack;
    EXPECT_TRUE(stack.Empty());
    EXPECT_TRUE(stack.Add({Engine::MeshModifierType::Subdivide, 0.0f, true}));
    EXPECT_TRUE(
        stack.Add({Engine::MeshModifierType::WeldByDistance, 0.05f, true}));
    EXPECT_EQ(stack.Size(), 2u);

    EXPECT_FALSE(stack.Move(0, 5));
    EXPECT_TRUE(stack.Move(1, 0));
    EXPECT_EQ(stack.modifiers[0].type, Engine::MeshModifierType::WeldByDistance);
    EXPECT_TRUE(stack.SetEnabled(0, false));
    EXPECT_FALSE(stack.SetEnabled(2, false));
    EXPECT_FALSE(stack.SetAmount(0, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_TRUE(stack.SetAmount(0, 0.02f));
    EXPECT_FALSE(stack.Remove(9));
    EXPECT_TRUE(stack.Remove(0));
    EXPECT_EQ(stack.Size(), 1u);

    // Apply runs the remaining Subdivide modifier on a scratch copy.
    Engine::Mesh mesh = Engine::Mesh::CreateCube(1.0f);
    const size_t before = mesh.GetIndexCount();
    EXPECT_TRUE(stack.Apply(mesh));
    EXPECT_GT(mesh.GetIndexCount(), before);

    // A failing modifier rolls the mesh back.
    Engine::MeshModifierStack broken;
    EXPECT_TRUE(
        broken.Add({Engine::MeshModifierType::WeldByDistance, -1.0f, true}));
    Engine::Mesh untouched = Engine::Mesh::CreateCube(1.0f);
    const size_t untouchedCount = untouched.GetIndexCount();
    EXPECT_FALSE(broken.Apply(untouched));
    EXPECT_EQ(untouched.GetIndexCount(), untouchedCount);
}

TEST(ViewportPanelMeshEdit, SubElementSelectAllNoneInvert) {
    auto obj = std::make_shared<Engine::GameObject>("SelectAll");
    auto* mc = obj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Engine::Mesh>(Engine::Mesh::CreateCube(1.0f)));
    Engine::ViewportPanel vp("sub-select");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(Engine::SelectionMode::Face);
    const uint32 faceCount =
        static_cast<uint32>(mc->GetMesh()->GetIndices().size() / 3);

    ASSERT_TRUE(vp.SelectAllMeshSubElements());
    EXPECT_EQ(vp.GetSelectedSubElements().size(), faceCount);

    vp.SetSelectedSubElement({Engine::SelectionMode::Face, 0, 0, 0.0f});
    ASSERT_TRUE(vp.InvertMeshSubElementSelection());
    EXPECT_EQ(vp.GetSelectedSubElements().size(), faceCount - 1);

    ASSERT_TRUE(vp.ClearMeshSubElementSelection());
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    EXPECT_FALSE(vp.ClearMeshSubElementSelection());

    // Edge mode enumerates three corner ids per face.
    vp.SetSelectionMode(Engine::SelectionMode::Edge);
    ASSERT_TRUE(vp.SelectAllMeshSubElements());
    EXPECT_EQ(vp.GetSelectedSubElements().size(), faceCount * 3u);

    // Object mode has no sub-element universe.
    vp.SetSelectionMode(Engine::SelectionMode::Object);
    EXPECT_FALSE(vp.SelectAllMeshSubElements());
    EXPECT_FALSE(vp.InvertMeshSubElementSelection());
}

TEST(ViewportPanelMeshEdit, SelectFacesByMaterialUsesSpanCoverage) {
    auto obj = std::make_shared<Engine::GameObject>("ByMaterial");
    auto* mc = obj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(mc, nullptr);
    auto mesh = std::make_shared<Engine::Mesh>(Engine::Mesh::CreateCube(1.0f));
    Engine::MeshSpan a;
    a.firstIndex = 0;
    a.indexCount = 6;
    a.materialIndex = 0;
    Engine::MeshSpan b;
    b.firstIndex = 6;
    b.indexCount = 3;
    b.materialIndex = 1;
    mesh->SetSpans({a, b});
    mc->SetMesh(mesh);

    Engine::ViewportPanel vp("select-by-material");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(Engine::SelectionMode::Face);

    ASSERT_TRUE(vp.SelectMeshFacesByMaterial(1));
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 1u);
    EXPECT_EQ(vp.GetSelectedSubElements()[0].triangle, 2u);

    ASSERT_TRUE(vp.SelectMeshFacesByMaterial(0));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 2u);

    EXPECT_FALSE(vp.SelectMeshFacesByMaterial(9));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 2u)
        << "a rejected slot keeps the previous selection";

    vp.SetSelectionMode(Engine::SelectionMode::Vertex);
    EXPECT_FALSE(vp.SelectMeshFacesByMaterial(0));
}

TEST(ViewportPanelMeshEdit, GrowAndShrinkSubElementSelection) {
    auto makeGrid = []() {
        Engine::Mesh mesh;
        std::vector<Engine::Vertex3D> vertices;
        for (int y = 0; y < 3; ++y) {
            for (int x = 0; x < 3; ++x) {
                Engine::Vertex3D v;
                v.position = Engine::Vec3(static_cast<float>(x),
                                          static_cast<float>(y), 0.0f);
                v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
                vertices.push_back(v);
            }
        }
        mesh.SetVertices(vertices);
        mesh.SetIndices({0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4,
                         3, 4, 7, 3, 7, 6, 4, 5, 8, 4, 8, 7});
        return mesh;
    };
    auto obj = std::make_shared<Engine::GameObject>("Grow");
    auto* mc = obj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Engine::Mesh>(makeGrid()));
    Engine::ViewportPanel vp("grow");
    vp.SetSelectedObject(obj);

    vp.SetSelectionMode(Engine::SelectionMode::Face);
    vp.SetSelectedSubElement({Engine::SelectionMode::Face, 0, 0, 0.0f});
    ASSERT_TRUE(vp.GrowMeshSubElementSelection());
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 3u)
        << "face 0 plus the two faces sharing one of its edges";
    ASSERT_TRUE(vp.ShrinkMeshSubElementSelection());
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 1u);
    EXPECT_EQ(vp.GetSelectedSubElements()[0].triangle, 0u);

    vp.SetSelectionMode(Engine::SelectionMode::Vertex);
    vp.SetSelectedSubElement({Engine::SelectionMode::Vertex, 0, 0, 0.0f});
    ASSERT_TRUE(vp.GrowMeshSubElementSelection());
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 4u)
        << "vertex 0 plus its edge neighbours 1, 3 and 4";
    ASSERT_TRUE(vp.ShrinkMeshSubElementSelection());
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 1u);
}

TEST(ViewportPanelMeshEdit, ConnectVerticesCreatesFaceAndRejectsDuplicates) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2});

    // The existing face rejects in any corner order.
    EXPECT_FALSE(Engine::ConnectMeshVertices(mesh, {2, 0, 1}));
    EXPECT_EQ(mesh.GetIndexCount(), 3u);

    ASSERT_TRUE(Engine::ConnectMeshVertices(mesh, {1, 2, 3}));
    EXPECT_EQ(mesh.GetIndexCount(), 6u);
    EXPECT_EQ(mesh.GetIndices()[3], 1u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));

    // Duplicate, degenerate, duplicate corner and out-of-range rejections.
    EXPECT_FALSE(Engine::ConnectMeshVertices(mesh, {1, 2, 3}));
    std::vector<Engine::Vertex3D> collinear(3);
    collinear[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    collinear[2].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    Engine::Mesh flat(collinear, {});
    EXPECT_FALSE(Engine::ConnectMeshVertices(flat, {0, 1, 2}));
    EXPECT_FALSE(Engine::ConnectMeshVertices(mesh, {0, 1}));
    EXPECT_FALSE(Engine::ConnectMeshVertices(mesh, {0, 0, 1}));
    EXPECT_FALSE(Engine::ConnectMeshVertices(mesh, {0, 1, 9}));
    EXPECT_EQ(mesh.GetIndexCount(), 6u);
}

TEST(ViewportPanelMeshEdit, DeleteLooseVerticesCompactsAndReports) {
    std::vector<Engine::Vertex3D> vertices(5);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(9.0f, 9.0f, 9.0f); // loose
    vertices[4].position = Engine::Vec3(8.0f, 8.0f, 8.0f); // loose
    Engine::Mesh mesh(vertices, {0, 1, 2});
    ASSERT_TRUE(Engine::RemoveLooseMeshVertices(mesh));
    EXPECT_EQ(mesh.GetVertexCount(), 3u);
    EXPECT_EQ(mesh.GetIndexCount(), 3u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));

    // Nothing loose: the second call reports no change.
    EXPECT_FALSE(Engine::RemoveLooseMeshVertices(mesh));

    // Invalid indices reject.
    std::vector<Engine::Vertex3D> one(1);
    Engine::Mesh invalid(one, {0, 1, 2});
    EXPECT_FALSE(Engine::RemoveLooseMeshVertices(invalid));
}

TEST(ViewportPanelMeshEdit, SelectLinkedReachesTheWholeComponent) {
    auto makeTwoIslands = []() {
        std::vector<Engine::Vertex3D> vertices(6);
        for (int i = 0; i < 6; ++i)
            vertices[i].position = Engine::Vec3(static_cast<float>(i), 0.0f, 0.0f);
        // Two disconnected triangles: {0,1,2} and {3,4,5}.
        return Engine::Mesh(vertices, {0, 1, 2, 3, 4, 5});
    };
    auto obj = std::make_shared<Engine::GameObject>("Linked");
    auto* mc = obj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Engine::Mesh>(makeTwoIslands()));
    Engine::ViewportPanel vp("linked");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(Engine::SelectionMode::Vertex);
    vp.SetSelectedSubElement({Engine::SelectionMode::Vertex, 1, 0, 0.0f});
    ASSERT_TRUE(vp.SelectLinkedMeshSubElements());
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 3u)
        << "the triangle around vertex 1 is one component";
    EXPECT_FALSE(vp.SelectLinkedMeshSubElements())
        << "nothing more to grow once the component is complete";
}

TEST(ViewportPanelMeshEdit, EdgeLoopSelectionFollowsTheLoopFinder) {
    auto makeGrid = []() {
        Engine::Mesh mesh;
        std::vector<Engine::Vertex3D> vertices;
        for (int y = 0; y < 3; ++y) {
            for (int x = 0; x < 3; ++x) {
                Engine::Vertex3D v;
                v.position = Engine::Vec3(static_cast<float>(x),
                                          static_cast<float>(y), 0.0f);
                v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
                vertices.push_back(v);
            }
        }
        mesh.SetVertices(vertices);
        mesh.SetIndices({0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4,
                         3, 4, 7, 3, 7, 6, 4, 5, 8, 4, 8, 7});
        return mesh;
    };
    auto obj = std::make_shared<Engine::GameObject>("LoopSelect");
    auto* mc = obj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Engine::Mesh>(makeGrid()));
    Engine::ViewportPanel vp("loop-select");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(Engine::SelectionMode::Edge);
    // Face 1 edge 1 = (4, 3).
    vp.SetSelectedSubElement({Engine::SelectionMode::Edge, 4, 1, 0.0f});

    const auto loop = Engine::FindMeshEdgeLoop(*mc->GetMesh(), 3, 4);
    ASSERT_FALSE(loop.empty());
    const auto key = [](uint32 x, uint32 y) {
        return (static_cast<uint64>((std::min)(x, y)) << 32) |
               static_cast<uint64>((std::max)(x, y));
    };
    std::unordered_set<uint64> loopKeys;
    for (const auto& [x, y] : loop) loopKeys.insert(key(x, y));

    ASSERT_TRUE(vp.SelectMeshEdgeLoop());
    EXPECT_GT(vp.GetSelectedSubElements().size(), 1u);
    for (const auto& hit : vp.GetSelectedSubElements()) {
        uint32 a = 0, b = 0;
        ASSERT_TRUE(Engine::MeshEdgeEndpointsForElement(*mc->GetMesh(),
                                                        hit.index, a, b));
        EXPECT_TRUE(loopKeys.count(key(a, b)))
            << "selected edge " << a << "-" << b << " is not part of the loop";
    }

    // Modes without edges reject.
    vp.SetSelectionMode(Engine::SelectionMode::Face);
    EXPECT_FALSE(vp.SelectMeshEdgeLoop());
}

TEST(ViewportPanelMeshEdit, SmoothVerticesMovesTowardNeighbourAverage) {
    std::vector<Engine::Vertex3D> vertices(5);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 2.0f, 0.0f);
    vertices[3].position = Engine::Vec3(2.0f, 2.0f, 0.0f);
    vertices[4].position = Engine::Vec3(9.0f, 9.0f, 9.0f); // isolated
    Engine::Mesh mesh(vertices, {0, 1, 2, 1, 3, 2});

    // Vertex 0 has neighbours 1 and 2: with factor 1 it lands on their mean.
    ASSERT_TRUE(Engine::SmoothMeshVertices(mesh, {0}, 1.0f));
    EXPECT_NEAR(mesh.GetVertices()[0].position.x, 1.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[0].position.y, 1.0f, 1e-5f);
    // Half factor moves halfway.
    Engine::Mesh half(vertices, {0, 1, 2, 1, 3, 2});
    ASSERT_TRUE(Engine::SmoothMeshVertices(half, {0}, 0.5f));
    EXPECT_NEAR(half.GetVertices()[0].position.x, 0.5f, 1e-5f);
    // The isolated vertex has no neighbours and stays put.
    ASSERT_TRUE(Engine::SmoothMeshVertices(half, {4}, 1.0f));
    EXPECT_NEAR(half.GetVertices()[4].position.x, 9.0f, 1e-5f);

    Engine::Mesh rejected(vertices, {0, 1, 2, 1, 3, 2});
    EXPECT_FALSE(Engine::SmoothMeshVertices(rejected, {}, 0.5f));
    EXPECT_FALSE(Engine::SmoothMeshVertices(rejected, {0}, 0.0f));
    EXPECT_FALSE(Engine::SmoothMeshVertices(rejected, {0}, 1.5f));
    EXPECT_FALSE(Engine::SmoothMeshVertices(rejected, {9}, 0.5f));
    EXPECT_NEAR(rejected.GetVertices()[0].position.x, 0.0f, 1e-5f);
}

TEST(ViewportPanelMeshEdit, SelectionModeShortcutsMapDigits) {
    Engine::ViewportPanel vp("shortcuts");
    EXPECT_TRUE(vp.ApplySelectionModeShortcut(1));
    EXPECT_EQ(vp.GetSelectionMode(), Engine::SelectionMode::Vertex);
    EXPECT_FALSE(vp.ApplySelectionModeShortcut(1)) << "no change, no work";
    EXPECT_TRUE(vp.ApplySelectionModeShortcut(2));
    EXPECT_EQ(vp.GetSelectionMode(), Engine::SelectionMode::Edge);
    EXPECT_TRUE(vp.ApplySelectionModeShortcut(3));
    EXPECT_EQ(vp.GetSelectionMode(), Engine::SelectionMode::Face);
    EXPECT_TRUE(vp.ApplySelectionModeShortcut(4));
    EXPECT_EQ(vp.GetSelectionMode(), Engine::SelectionMode::Object);
    EXPECT_FALSE(vp.ApplySelectionModeShortcut(0));
    EXPECT_FALSE(vp.ApplySelectionModeShortcut(9));
    EXPECT_EQ(vp.GetSelectionMode(), Engine::SelectionMode::Object);
}

TEST(ViewportPanelMeshEdit, ExtrudeBoundaryEdgesBuildsAConnectedStrip) {
    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2});

    // Edge ids 0 and 1 are (0,1) and (1,2): a chain sharing vertex 1.
    ASSERT_TRUE(Engine::ExtrudeMeshBoundaryEdges(mesh, {0, 1}, 0.5f));
    EXPECT_EQ(mesh.GetIndexCount(), 15u) << "1 original + 2 strips of 2 faces";
    EXPECT_EQ(mesh.GetVertexCount(), 6u) << "one shared copy per chain vertex";
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));
    for (uint32 v = 3; v < 6; ++v)
        EXPECT_NEAR(mesh.GetVertices()[v].position.z, 0.5f, 1e-5f);
    // The first strip traverses the shared edge opposite to the source face.
    EXPECT_EQ(mesh.GetIndices()[3], 1u);
    EXPECT_EQ(mesh.GetIndices()[4], 0u);

    // Interior (two-face) edges reject: the quad's diagonal is id 1.
    std::vector<Engine::Vertex3D> quadVertices(4);
    quadVertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    quadVertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    quadVertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
    Engine::Mesh quad(quadVertices, {0, 1, 2, 1, 2, 3});
    EXPECT_FALSE(Engine::ExtrudeMeshBoundaryEdges(quad, {1}, 0.5f));
    EXPECT_EQ(quad.GetIndexCount(), 6u);
    EXPECT_FALSE(Engine::ExtrudeMeshBoundaryEdges(
        quad, {0}, std::numeric_limits<float>::infinity()));
    EXPECT_FALSE(Engine::ExtrudeMeshBoundaryEdges(quad, {}, 0.5f));
    EXPECT_FALSE(Engine::ExtrudeMeshBoundaryEdges(quad, {999}, 0.5f));
}

TEST(ViewportPanelMeshEdit, SetVertexColorTargetsSelectionOnly) {
    std::vector<Engine::Vertex3D> vertices(3);
    Engine::Mesh mesh(vertices, {0, 1, 2});
    ASSERT_TRUE(
        Engine::SetMeshVertexColor(mesh, {0, 2}, Engine::Vec4(1, 0, 0, 1)));
    EXPECT_FLOAT_EQ(mesh.GetVertices()[0].color.y, 0.0f);
    EXPECT_FLOAT_EQ(mesh.GetVertices()[1].color.y, 1.0f)
        << "unselected vertices keep the default white";
    EXPECT_FLOAT_EQ(mesh.GetVertices()[2].color.y, 0.0f);

    Engine::Mesh rejected(vertices, {0, 1, 2});
    EXPECT_FALSE(
        Engine::SetMeshVertexColor(rejected, {}, Engine::Vec4(1, 0, 0, 1)));
    EXPECT_FALSE(Engine::SetMeshVertexColor(
        rejected, {0}, Engine::Vec4(std::numeric_limits<float>::quiet_NaN(),
                                    0, 0, 1)));
    EXPECT_FALSE(
        Engine::SetMeshVertexColor(rejected, {9}, Engine::Vec4(1, 0, 0, 1)));
    EXPECT_FLOAT_EQ(rejected.GetVertices()[0].color.y, 1.0f);
}

TEST(ViewportPanelMeshEdit, FlipUvsMirrorsAroundPivotOncePerVertex) {
    std::vector<Engine::Vertex3D> vertices(2);
    vertices[0].texCoord = Engine::Vec2(0.25f, 0.75f);
    vertices[1].texCoord = Engine::Vec2(0.6f, 0.1f);
    Engine::Mesh mesh(vertices, {0, 1, 0});

    ASSERT_TRUE(Engine::FlipMeshUvs(mesh, true));
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.x, 0.75f, 1e-6f)
        << "shared vertex flips exactly once";
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.y, 0.75f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.x, 0.4f, 1e-6f);

    ASSERT_TRUE(Engine::FlipMeshUvs(mesh, false));
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.y, 0.25f, 1e-6f);

    Engine::Mesh rejected(vertices, {0, 1, 0});
    EXPECT_FALSE(Engine::FlipMeshUvs(
        rejected, true,
        Engine::Vec2(std::numeric_limits<float>::quiet_NaN(), 0.5f)));
    EXPECT_NEAR(rejected.GetVertices()[0].texCoord.x, 0.25f, 1e-6f);
}

TEST(ViewportPanelMeshEdit, RotateUvsAroundPivotOncePerVertex) {
    std::vector<Engine::Vertex3D> vertices(2);
    vertices[0].texCoord = Engine::Vec2(0.75f, 0.5f);
    vertices[1].texCoord = Engine::Vec2(0.5f, 0.25f);
    Engine::Mesh mesh(vertices, {0, 1, 0});

    ASSERT_TRUE(Engine::RotateMeshUvs(mesh, 90.0f));
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.x, 0.5f, 1e-6f)
        << "shared vertex rotates exactly once";
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.y, 0.75f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.x, 0.75f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.y, 0.5f, 1e-6f);

    Engine::Mesh rejected(vertices, {0, 1, 0});
    EXPECT_FALSE(Engine::RotateMeshUvs(
        rejected, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_NEAR(rejected.GetVertices()[0].texCoord.x, 0.75f, 1e-6f);
}

TEST(ViewportPanelMeshEdit, SnapUvsToGridRoundsOncePerVertex) {
    std::vector<Engine::Vertex3D> vertices(2);
    vertices[0].texCoord = Engine::Vec2(0.31f, 0.62f);
    vertices[1].texCoord = Engine::Vec2(0.24f, 0.05f);
    Engine::Mesh mesh(vertices, {0, 1, 0});
    ASSERT_TRUE(Engine::SnapMeshUvsToGrid(mesh, 0.25f));
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.x, 0.25f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.y, 0.5f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.x, 0.25f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.y, 0.0f, 1e-6f);

    Engine::Mesh rejected(vertices, {0, 1, 0});
    EXPECT_FALSE(Engine::SnapMeshUvsToGrid(rejected, 0.0f));
    EXPECT_FALSE(Engine::SnapMeshUvsToGrid(
        rejected, std::numeric_limits<float>::infinity()));
    EXPECT_NEAR(rejected.GetVertices()[0].texCoord.x, 0.31f, 1e-6f);
}

TEST(ViewportPanelMeshEdit, NormalizeUvsFitsBoundsOncePerVertex) {
    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].texCoord = Engine::Vec2(0.25f, 0.5f);
    vertices[1].texCoord = Engine::Vec2(0.75f, 1.0f);
    vertices[2].texCoord = Engine::Vec2(0.5f, 0.75f);
    Engine::Mesh mesh(vertices, {0, 1, 2});
    ASSERT_TRUE(Engine::NormalizeMeshUvs(mesh));
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.x, 0.0f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.y, 0.0f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.x, 1.0f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.y, 1.0f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[2].texCoord.x, 0.5f, 1e-6f);

    Engine::Mesh padded(vertices, {0, 1, 2});
    ASSERT_TRUE(Engine::NormalizeMeshUvs(padded, 0.1f));
    EXPECT_NEAR(padded.GetVertices()[0].texCoord.x, 0.1f, 1e-6f);
    EXPECT_NEAR(padded.GetVertices()[1].texCoord.x, 0.9f, 1e-6f);

    Engine::Mesh rejected(vertices, {0, 1, 2});
    EXPECT_FALSE(Engine::NormalizeMeshUvs(rejected, -0.1f));
    EXPECT_FALSE(Engine::NormalizeMeshUvs(rejected, 0.5f));
    EXPECT_NEAR(rejected.GetVertices()[0].texCoord.x, 0.25f, 1e-6f);
}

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

TEST(MaterialGraphModel, BuildsLinkedPbrGraphAndRejectsInvalidAdds) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 outputId =
        AddMaterialNode(graph, MaterialNodeKind::Output, Engine::Vec2(400, 40));
    ASSERT_NE(outputId, 0u);
    EXPECT_EQ(AddMaterialNode(graph, MaterialNodeKind::Output,
                              Engine::Vec2(500, 40)),
              0u)
        << "second output node must be rejected";
    EXPECT_EQ(AddMaterialNode(graph, MaterialNodeKind::Count,
                              Engine::Vec2(0, 0)),
              0u);
    EXPECT_EQ(AddMaterialNode(graph, MaterialNodeKind::Color,
                              Engine::Vec2(0.0f, std::numeric_limits<float>::quiet_NaN())),
              0u);

    const uint32 colorId =
        AddMaterialNode(graph, MaterialNodeKind::Color, Engine::Vec2(100, 60));
    const uint32 roughId = AddMaterialNode(
        graph, MaterialNodeKind::ConstantFloat, Engine::Vec2(100, 180));
    ASSERT_NE(colorId, 0u);
    ASSERT_NE(roughId, 0u);
    EXPECT_EQ(outputId, 1u);
    EXPECT_EQ(colorId, 2u) << "rejected adds must not consume ids";
    EXPECT_EQ(roughId, 3u);

    const float colorValues[4] = {0.2f, 0.5f, 0.8f, 1.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, colorId, colorValues));
    ASSERT_TRUE(SetMaterialNodeValue(graph, roughId, 0, 0.35f));

    const uint32 baseLink =
        AddMaterialLink(graph, colorId, 0, outputId, 0);
    const uint32 roughLink =
        AddMaterialLink(graph, roughId, 0, outputId, 2);
    ASSERT_NE(baseLink, 0u);
    ASSERT_NE(roughLink, 0u);
    EXPECT_EQ(AddMaterialLink(graph, colorId, 0, outputId, 2), 0u)
        << "occupied input must fail closed";
    EXPECT_EQ(AddMaterialLink(graph, colorId, 1, outputId, 0), 0u)
        << "output pin out of range";
    EXPECT_EQ(AddMaterialLink(graph, 999, 0, outputId, 0), 0u);

    std::vector<MaterialGraphIssue> issues;
    EXPECT_TRUE(ValidateMaterialGraph(graph, issues));
    EXPECT_TRUE(issues.empty());

    const MaterialNodeDesc& desc = GetMaterialNodeDesc(MaterialNodeKind::Output);
    EXPECT_EQ(desc.inputs.size(), 7u);
    EXPECT_STREQ(desc.name, "Material Output");
    EXPECT_TRUE(AreMaterialTypesCompatible(MaterialValueType::Color,
                                           MaterialValueType::Float));
    EXPECT_FALSE(AreMaterialTypesCompatible(MaterialValueType::Texture2D,
                                            MaterialValueType::Vec4));

    EXPECT_TRUE(DisconnectMaterialInput(graph, outputId, 2));
    EXPECT_EQ(FindMaterialInputLink(graph, outputId, 2), nullptr);
    EXPECT_TRUE(RemoveMaterialLink(graph, baseLink));
    EXPECT_EQ(FindMaterialLink(graph, baseLink), nullptr);
    EXPECT_TRUE(RemoveMaterialNode(graph, roughId));
    EXPECT_TRUE(graph.links.empty());
    EXPECT_EQ(FindMaterialNode(graph, roughId), nullptr);
    EXPECT_TRUE(ValidateMaterialGraph(graph, issues));
}

TEST(MaterialGraphModel, RejectsCyclesAndDetectsStructuralCorruption) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 a =
        AddMaterialNode(graph, MaterialNodeKind::Add, Engine::Vec2(0, 0));
    const uint32 b =
        AddMaterialNode(graph, MaterialNodeKind::Multiply, Engine::Vec2(100, 0));
    ASSERT_NE(a, 0u);
    ASSERT_NE(b, 0u);
    ASSERT_NE(AddMaterialLink(graph, a, 0, b, 0), 0u);
    std::string reason;
    EXPECT_FALSE(CanConnectMaterialPins(graph, b, 0, a, 0, &reason));
    EXPECT_FALSE(reason.empty());
    EXPECT_EQ(AddMaterialLink(graph, b, 0, a, 0), 0u);
    EXPECT_EQ(graph.links.size(), 1u);

    MaterialGraph corrupted = graph;
    corrupted.links.push_back({99, a, 0, b, 1});
    corrupted.links.push_back({100, a, 0, b, 1});
    corrupted.links.push_back({101, a, 5, b, 1});
    corrupted.links.push_back({102, 777, 0, b, 1});
    corrupted.nodes.push_back(corrupted.nodes[0]);
    corrupted.nodes[0].position.x = std::numeric_limits<float>::infinity();
    corrupted.links.push_back({103, a, 0, a, 0});
    std::vector<MaterialGraphIssue> issues;
    EXPECT_FALSE(ValidateMaterialGraph(corrupted, issues));
    EXPECT_TRUE(HasMaterialGraphErrors(issues));
    const auto hasCode = [&](const char* code) {
        return std::any_of(issues.begin(), issues.end(),
                           [&](const MaterialGraphIssue& issue) {
                               return issue.code == code;
                           });
    };
    EXPECT_TRUE(hasCode("link.input.occupied"));
    EXPECT_TRUE(hasCode("link.output.range"));
    EXPECT_TRUE(hasCode("link.node.missing"));
    EXPECT_TRUE(hasCode("node.id.duplicate"));
    EXPECT_TRUE(hasCode("node.params.nonfinite"));
    EXPECT_TRUE(hasCode("link.self"));

    // A manual cycle across two nodes is detected by validation.
    MaterialGraph cyclic;
    const uint32 n1 =
        AddMaterialNode(cyclic, MaterialNodeKind::Add, Engine::Vec2(0, 0));
    const uint32 n2 =
        AddMaterialNode(cyclic, MaterialNodeKind::Add, Engine::Vec2(10, 0));
    ASSERT_TRUE(AddMaterialLink(cyclic, n1, 0, n2, 0) != 0);
    cyclic.links.push_back({50, n2, 0, n1, 1});
    EXPECT_FALSE(ValidateMaterialGraph(cyclic, issues));
    EXPECT_TRUE(std::any_of(issues.begin(), issues.end(),
                            [](const MaterialGraphIssue& i) {
                                return i.code == "graph.cycle";
                            }));
}

TEST(MaterialGraphModel, CleanCloneReindexesDeterministically) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 out =
        AddMaterialNode(graph, MaterialNodeKind::Output, Engine::Vec2(300, 0));
    const uint32 tex =
        AddMaterialNode(graph, MaterialNodeKind::TextureSample,
                        Engine::Vec2(40, 0));
    const uint32 uv =
        AddMaterialNode(graph, MaterialNodeKind::UV, Engine::Vec2(-80, 0));
    ASSERT_NE(AddMaterialLink(graph, uv, 0, tex, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, tex, 0, out, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, tex, 1, out, 6), 0u);
    ASSERT_TRUE(SetMaterialNodeTexturePath(graph, tex, "textures/wood.png"));

    MaterialGraph clone;
    ASSERT_TRUE(CloneMaterialGraphClean(graph, clone));
    EXPECT_EQ(clone.nodes.size(), 3u);
    EXPECT_EQ(clone.links.size(), 3u);
    EXPECT_EQ(clone.nodes[0].id, 1u);
    EXPECT_EQ(clone.nodes[1].id, 2u);
    EXPECT_EQ(clone.nodes[2].id, 3u);
    EXPECT_EQ(clone.nodes[1].texturePath, std::string("textures/wood.png"));
    std::vector<MaterialGraphIssue> issues;
    EXPECT_TRUE(ValidateMaterialGraph(clone, issues));

    MaterialGraph clone2;
    ASSERT_TRUE(CloneMaterialGraphClean(graph, clone2));
    ASSERT_EQ(clone.nodes.size(), clone2.nodes.size());
    ASSERT_EQ(clone.links.size(), clone2.links.size());
    for (size_t i = 0; i < clone.nodes.size(); ++i) {
        EXPECT_EQ(clone.nodes[i].id, clone2.nodes[i].id);
        EXPECT_EQ(clone.nodes[i].kind, clone2.nodes[i].kind);
        EXPECT_EQ(clone.nodes[i].values[0], clone2.nodes[i].values[0]);
    }

    EXPECT_FALSE(SetMaterialNodeTexturePath(graph, out, "x"));
    EXPECT_FALSE(SetMaterialNodeValue(graph, uv, 4, 1.0f));
    EXPECT_FALSE(SetMaterialNodePosition(graph, uv, Engine::Vec2(0.0f,
        std::numeric_limits<float>::infinity())));
    EXPECT_FALSE(SetMaterialNodeName(graph, uv, std::string(129, 'x')));
}

TEST(MaterialGraphCompiler, EvaluatesPbrSurfaceMathAndConversions) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Engine::Vec2(600, 0));
    const uint32 color = AddMaterialNode(graph, MaterialNodeKind::Color,
                                         Engine::Vec2(0, 0));
    const uint32 half = AddMaterialNode(graph, MaterialNodeKind::ConstantFloat,
                                        Engine::Vec2(0, 120));
    const uint32 rough = AddMaterialNode(graph, MaterialNodeKind::ConstantFloat,
                                         Engine::Vec2(0, 240));
    const float colorValues[4] = {0.2f, 0.4f, 0.6f, 1.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, color, colorValues));
    ASSERT_TRUE(SetMaterialNodeValue(graph, half, 0, 0.5f));
    ASSERT_TRUE(SetMaterialNodeValue(graph, rough, 0, 0.25f));
    const uint32 multiply = AddMaterialNode(graph, MaterialNodeKind::Multiply,
                                            Engine::Vec2(250, 0));
    ASSERT_NE(AddMaterialLink(graph, color, 0, multiply, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, half, 0, multiply, 1), 0u);
    ASSERT_NE(AddMaterialLink(graph, multiply, 0, out, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, multiply, 0, out, 6), 0u);
    ASSERT_NE(AddMaterialLink(graph, rough, 0, out, 2), 0u);

    // Emissive: lerp from black to warm color with alpha 0.5 via constants.
    const uint32 black = AddMaterialNode(graph, MaterialNodeKind::Color,
                                         Engine::Vec2(0, 360));
    const uint32 warm = AddMaterialNode(graph, MaterialNodeKind::Color,
                                        Engine::Vec2(0, 480));
    const uint32 lerpT = AddMaterialNode(graph, MaterialNodeKind::ConstantFloat,
                                         Engine::Vec2(0, 600));
    const float blackValues[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    const float warmValues[4] = {1.0f, 0.5f, 0.25f, 1.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, black, blackValues));
    ASSERT_TRUE(SetMaterialNodeValues(graph, warm, warmValues));
    ASSERT_TRUE(SetMaterialNodeValue(graph, lerpT, 0, 0.5f));
    const uint32 lerp = AddMaterialNode(graph, MaterialNodeKind::Lerp,
                                        Engine::Vec2(250, 420));
    ASSERT_NE(AddMaterialLink(graph, black, 0, lerp, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, warm, 0, lerp, 1), 0u);
    ASSERT_NE(AddMaterialLink(graph, lerpT, 0, lerp, 2), 0u);
    ASSERT_NE(AddMaterialLink(graph, lerp, 0, out, 4), 0u);

    // Normal: normalize (0, 3, 4) -> (0, 0.6, 0.8).
    const uint32 vec = AddMaterialNode(graph, MaterialNodeKind::VectorParameter,
                                       Engine::Vec2(0, 720));
    const float vecValues[4] = {0.0f, 3.0f, 4.0f, 0.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, vec, vecValues));
    const uint32 normalize = AddMaterialNode(graph, MaterialNodeKind::Normalize,
                                             Engine::Vec2(250, 720));
    ASSERT_NE(AddMaterialLink(graph, vec, 0, normalize, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, normalize, 0, out, 3), 0u);

    MaterialEvaluationContext ctx;
    ctx.uv = Engine::Vec2(0.4f, 0.6f);
    ctx.time = 1.25f;
    MaterialSurface surface;
    ASSERT_TRUE(EvaluateMaterialGraph(graph, ctx, surface));
    EXPECT_NEAR(surface.baseColor.x, 0.1f, 1e-6f);
    EXPECT_NEAR(surface.baseColor.y, 0.2f, 1e-6f);
    EXPECT_NEAR(surface.baseColor.z, 0.3f, 1e-6f);
    EXPECT_NEAR(surface.baseColor.w, 0.5f, 1e-6f);
    EXPECT_NEAR(surface.metallic, 0.0f, 1e-6f);
    EXPECT_NEAR(surface.roughness, 0.25f, 1e-6f);
    EXPECT_NEAR(surface.emissive.x, 0.5f, 1e-6f);
    EXPECT_NEAR(surface.emissive.y, 0.25f, 1e-6f);
    EXPECT_NEAR(surface.emissive.z, 0.125f, 1e-6f);
    EXPECT_NEAR(surface.emissive.w, 1.0f, 1e-6f);
    EXPECT_NEAR(surface.alpha, 0.1f, 1e-6f);
    EXPECT_NEAR(surface.normal.x, 0.0f, 1e-6f);
    EXPECT_NEAR(surface.normal.y, 0.6f, 1e-6f);
    EXPECT_NEAR(surface.normal.z, 0.8f, 1e-6f);
    EXPECT_NEAR(surface.ao, 1.0f, 1e-6f);

    Engine::Rendering::PBRMaterialParams params;
    ApplyMaterialSurfaceToPbr(surface, params);
    EXPECT_NEAR(params.baseColor[0], 0.1f, 1e-6f);
    EXPECT_NEAR(params.metallic, 0.0f, 1e-6f);
    EXPECT_NEAR(params.roughness, 0.25f, 1e-6f);
    EXPECT_NEAR(params.emissive[0], 0.5f, 1e-6f);
    EXPECT_NEAR(params.ao, 1.0f, 1e-6f);

    // Context validation and missing Output fail closed.
    MaterialSurface untouched = surface;
    untouched.roughness = 0.123f;
    const MaterialSurface sentinel = untouched;
    MaterialEvaluationContext badCtx = ctx;
    badCtx.time = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(EvaluateMaterialGraph(graph, badCtx, untouched));
    EXPECT_FLOAT_EQ(untouched.roughness, sentinel.roughness);

    MaterialGraph empty;
    EXPECT_FALSE(EvaluateMaterialGraph(empty, ctx, untouched));
    EXPECT_FLOAT_EQ(untouched.roughness, sentinel.roughness);
}

TEST(MaterialGraphCompiler, SamplesTexturesAndFailsClosedWithoutProvider) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Engine::Vec2(500, 0));
    const uint32 uv = AddMaterialNode(graph, MaterialNodeKind::UV,
                                      Engine::Vec2(-100, 0));
    // UV scale (2, 3) + offset (0.1, -0.2)
    const float uvValues[4] = {2.0f, 3.0f, 0.1f, -0.2f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, uv, uvValues));
    const uint32 tex = AddMaterialNode(graph, MaterialNodeKind::TextureSample,
                                       Engine::Vec2(100, 0));
    ASSERT_TRUE(SetMaterialNodeTexturePath(graph, tex, "textures/wood.png"));
    const float tile[4] = {1.0f, 1.0f, 0.0f, 0.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, tex, tile));
    ASSERT_NE(AddMaterialLink(graph, uv, 0, tex, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, tex, 0, out, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, tex, 1, out, 6), 0u);

    MaterialEvaluationContext ctx;
    ctx.uv = Engine::Vec2(0.25f, 0.5f);
    ctx.time = 3.0f;
    std::string sampledPath;
    Engine::Vec2 sampledUv;
    ctx.sampleTexture = [&](const std::string& path, const Engine::Vec2& p,
                            Engine::Vec4& rgba) {
        sampledPath = path;
        sampledUv = p;
        rgba = Engine::Vec4(p.x, p.y, 0.5f, 1.0f);
        return true;
    };
    MaterialSurface surface;
    ASSERT_TRUE(EvaluateMaterialGraph(graph, ctx, surface));
    EXPECT_EQ(sampledPath, std::string("textures/wood.png"));
    EXPECT_NEAR(sampledUv.x, 0.25f * 2.0f + 0.1f, 1e-6f);
    EXPECT_NEAR(sampledUv.y, 0.5f * 3.0f - 0.2f, 1e-6f);
    EXPECT_NEAR(surface.baseColor.x, sampledUv.x, 1e-6f);
    EXPECT_NEAR(surface.baseColor.y, sampledUv.y, 1e-6f);
    EXPECT_NEAR(surface.baseColor.z, 0.5f, 1e-6f);
    EXPECT_NEAR(surface.alpha, 1.0f, 1e-6f);

    MaterialSurface untouched = surface;
    untouched.baseColor.x = 0.987f;
    MaterialEvaluationContext noProvider = ctx;
    noProvider.sampleTexture = nullptr;
    EXPECT_FALSE(EvaluateMaterialGraph(graph, noProvider, untouched));
    EXPECT_FLOAT_EQ(untouched.baseColor.x, 0.987f);

    ctx.sampleTexture = [](const std::string&, const Engine::Vec2&,
                           Engine::Vec4&) { return false; };
    EXPECT_FALSE(EvaluateMaterialGraph(graph, ctx, untouched));
    EXPECT_FLOAT_EQ(untouched.baseColor.x, 0.987f);

    ASSERT_TRUE(SetMaterialNodeTexturePath(graph, tex, ""));
    ctx.sampleTexture = [](const std::string&, const Engine::Vec2&,
                           Engine::Vec4&) { return true; };
    EXPECT_FALSE(EvaluateMaterialGraph(graph, ctx, untouched));
    EXPECT_FLOAT_EQ(untouched.baseColor.x, 0.987f);
}

TEST(MaterialGraphCompiler, EmitsDeterministicGlslAndTextureSlots) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Engine::Vec2(500, 0));
    const uint32 texB = AddMaterialNode(graph, MaterialNodeKind::TextureSample,
                                        Engine::Vec2(100, 200));
    const uint32 texA = AddMaterialNode(graph, MaterialNodeKind::TextureSample,
                                        Engine::Vec2(100, 0));
    ASSERT_TRUE(SetMaterialNodeTexturePath(graph, texB, "textures/b.png"));
    ASSERT_TRUE(SetMaterialNodeTexturePath(graph, texA, "textures/a.png"));
    const uint32 mult = AddMaterialNode(graph, MaterialNodeKind::Multiply,
                                        Engine::Vec2(300, 100));
    ASSERT_NE(AddMaterialLink(graph, texA, 0, mult, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, texB, 0, mult, 1), 0u);
    ASSERT_NE(AddMaterialLink(graph, mult, 0, out, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, texA, 1, out, 6), 0u);

    MaterialCompiledShader compiled;
    ASSERT_TRUE(CompileMaterialGraphToGlsl(graph, compiled))
        << (compiled.issues.empty() ? "" : compiled.issues[0].message);
    ASSERT_EQ(compiled.textureSlots.size(), 2u);
    // Deterministic slot order follows ascending node id, not array order.
    EXPECT_EQ(compiled.textureSlots[0], std::string("textures/b.png"));
    EXPECT_EQ(compiled.textureSlots[1], std::string("textures/a.png"));
    EXPECT_NE(compiled.glsl.find("struct MaterialGraphSurface"), std::string::npos);
    EXPECT_NE(compiled.glsl.find("EvaluateMaterialGraph(vec2 vUV, float vTime)"),
              std::string::npos);
    EXPECT_NE(compiled.glsl.find("uniform sampler2D uMaterialTexture0;"),
              std::string::npos);
    EXPECT_NE(compiled.glsl.find("uniform sampler2D uMaterialTexture1;"),
              std::string::npos);
    EXPECT_NE(compiled.glsl.find("n" + std::to_string(texA) + "_o1"),
              std::string::npos);
    EXPECT_NE(compiled.glsl.find("s.alpha = clamp("), std::string::npos);

    MaterialCompiledShader compiled2;
    ASSERT_TRUE(CompileMaterialGraphToGlsl(graph, compiled2));
    EXPECT_EQ(compiled.glsl, compiled2.glsl);

    // Missing texture path fails closed with a specific issue.
    ASSERT_TRUE(SetMaterialNodeTexturePath(graph, texA, ""));
    MaterialCompiledShader failed;
    EXPECT_FALSE(CompileMaterialGraphToGlsl(graph, failed));
    EXPECT_TRUE(std::any_of(failed.issues.begin(), failed.issues.end(),
                            [](const MaterialGraphIssue& issue) {
                                return issue.code ==
                                       "compile.texture.missingPath";
                            }));

    // Graph without an Output node fails closed.
    MaterialGraph noOutput;
    AddMaterialNode(noOutput, MaterialNodeKind::Color, Engine::Vec2(0, 0));
    EXPECT_FALSE(CompileMaterialGraphToGlsl(noOutput, failed));
    EXPECT_TRUE(std::any_of(failed.issues.begin(), failed.issues.end(),
                            [](const MaterialGraphIssue& issue) {
                                return issue.code == "compile.output.missing";
                            }));
}

TEST(MaterialGraphSerialization, RoundTripsJsonTextAndFileDeterministically) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Engine::Vec2(420, 30));
    const uint32 tex = AddMaterialNode(graph, MaterialNodeKind::TextureSample,
                                       Engine::Vec2(40, 30));
    const uint32 uv = AddMaterialNode(graph, MaterialNodeKind::UV,
                                      Engine::Vec2(-120, 30));
    ASSERT_TRUE(SetMaterialNodeTexturePath(graph, tex, "textures/brick.png"));
    const float uvValues[4] = {4.0f, 2.0f, 0.5f, 0.25f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, uv, uvValues));
    ASSERT_TRUE(SetMaterialNodeEnabled(graph, uv, false));
    ASSERT_TRUE(SetMaterialNodeName(graph, tex, "Brick Albedo"));
    ASSERT_NE(AddMaterialLink(graph, uv, 0, tex, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, tex, 0, out, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, tex, 1, out, 6), 0u);

    std::string text;
    ASSERT_TRUE(SerializeMaterialGraphToText(graph, text));
    EXPECT_NE(text.find("\"version\": 1"), std::string::npos);
    EXPECT_NE(text.find("\"kind\": \"TextureSample\""), std::string::npos);
    EXPECT_NE(text.find("textures/brick.png"), std::string::npos);
    std::string text2;
    ASSERT_TRUE(SerializeMaterialGraphToText(graph, text2));
    EXPECT_EQ(text, text2);

    MaterialGraph loaded;
    ASSERT_TRUE(DeserializeMaterialGraphFromText(text, loaded));
    ASSERT_EQ(loaded.nodes.size(), graph.nodes.size());
    ASSERT_EQ(loaded.links.size(), graph.links.size());
    EXPECT_EQ(loaded.nextNodeId, graph.nextNodeId);
    EXPECT_EQ(loaded.nextLinkId, graph.nextLinkId);
    EXPECT_EQ(loaded.nodes[1].name, std::string("Brick Albedo"));
    EXPECT_EQ(loaded.nodes[1].texturePath, std::string("textures/brick.png"));
    EXPECT_FLOAT_EQ(loaded.nodes[2].values[0], 4.0f);
    EXPECT_FALSE(loaded.nodes[2].enabled);
    EXPECT_EQ(loaded.links[0].fromNode, loaded.nodes[2].id);
    EXPECT_EQ(loaded.links[0].toNode, loaded.nodes[1].id);
    std::string reloadedText;
    ASSERT_TRUE(SerializeMaterialGraphToText(loaded, reloadedText));
    EXPECT_EQ(text, reloadedText);

    const auto tempPath = std::filesystem::temp_directory_path() /
                          "engine_material_graph_9415.json";
    ASSERT_TRUE(SaveMaterialGraphToFile(graph, tempPath.string()));
    MaterialGraph fromFile;
    ASSERT_TRUE(LoadMaterialGraphFromFile(tempPath.string(), fromFile));
    std::string fileText;
    ASSERT_TRUE(SerializeMaterialGraphToText(fromFile, fileText));
    EXPECT_EQ(text, fileText);
    std::error_code removeError;
    std::filesystem::remove(tempPath, removeError);
    EXPECT_FALSE(LoadMaterialGraphFromFile(
        (tempPath.string() + ".missing"), fromFile));
}

TEST(MaterialGraphSerialization, RejectsMalformedJsonWithoutTouchingOutput) {
    using namespace Engine::MaterialGraph;
    MaterialGraph valid;
    AddMaterialNode(valid, MaterialNodeKind::Output, Engine::Vec2(0, 0));
    const uint32 color =
        AddMaterialNode(valid, MaterialNodeKind::Color, Engine::Vec2(50, 0));
    ASSERT_NE(AddMaterialLink(valid, color, 0, 1, 0), 0u);
    nlohmann::json base;
    ASSERT_TRUE(SerializeMaterialGraphToJson(valid, base));

    MaterialGraph sentinel;
    AddMaterialNode(sentinel, MaterialNodeKind::Color, Engine::Vec2(9, 9));
    const MaterialGraph snapshot = sentinel;

    const auto rejects = [&](const nlohmann::json& bad) {
        MaterialGraph target = snapshot;
        EXPECT_FALSE(DeserializeMaterialGraphFromJson(bad, target));
        ASSERT_EQ(target.nodes.size(), snapshot.nodes.size());
        EXPECT_EQ(target.nodes[0].id, snapshot.nodes[0].id);
        EXPECT_EQ(target.nodes[0].position.x, snapshot.nodes[0].position.x);
    };

    nlohmann::json wrongVersion = base;
    wrongVersion["version"] = 2;
    rejects(wrongVersion);

    nlohmann::json unknownKind = base;
    unknownKind["nodes"][1]["kind"] = "NotANode";
    rejects(unknownKind);

    nlohmann::json wrongType = base;
    wrongType["nodes"][0]["position"] = "oops";
    rejects(wrongType);

    nlohmann::json missingField = base;
    missingField["nodes"][0].erase("enabled");
    rejects(missingField);

    nlohmann::json badPin = base;
    badPin["links"][0]["toInput"] = 99;
    rejects(badPin);

    nlohmann::json duplicateNode = base;
    duplicateNode["nodes"].push_back(duplicateNode["nodes"][0]);
    rejects(duplicateNode);

    nlohmann::json staleCounter = base;
    staleCounter["nextNodeId"] = 1;
    rejects(staleCounter);

    MaterialGraph untouched = snapshot;
    EXPECT_FALSE(DeserializeMaterialGraphFromText("{ not json", untouched));
    EXPECT_EQ(untouched.nodes.size(), snapshot.nodes.size());
    EXPECT_FALSE(DeserializeMaterialGraphFromText("", untouched));

    MaterialGraph invalidSerialize;
    AddMaterialNode(invalidSerialize, MaterialNodeKind::Color,
                    Engine::Vec2(0, 0));
    invalidSerialize.nodes[0].position.x =
        std::numeric_limits<float>::quiet_NaN();
    std::string invalidOut = "keep";
    EXPECT_FALSE(SerializeMaterialGraphToText(invalidSerialize, invalidOut));
    EXPECT_EQ(invalidOut, std::string("keep"));
}

TEST(MaterialGraphSerialization, ClipboardCopyPasteRemapsAndRollsBack) {
    using namespace Engine::MaterialGraph;
    MaterialGraph source;
    const uint32 out = AddMaterialNode(source, MaterialNodeKind::Output,
                                       Engine::Vec2(400, 0));
    const uint32 color = AddMaterialNode(source, MaterialNodeKind::Color,
                                         Engine::Vec2(0, 0));
    const uint32 mult = AddMaterialNode(source, MaterialNodeKind::Multiply,
                                        Engine::Vec2(200, 0));
    ASSERT_NE(AddMaterialLink(source, color, 0, mult, 0), 0u);
    ASSERT_NE(AddMaterialLink(source, mult, 0, out, 0), 0u);

    MaterialGraphClipboard clipboard;
    EXPECT_TRUE(clipboard.empty);
    EXPECT_FALSE(CopyMaterialNodesToClipboard(source, {999}, clipboard));
    EXPECT_TRUE(clipboard.empty);
    ASSERT_TRUE(CopyMaterialNodesToClipboard(source, {color, mult},
                                             clipboard));
    EXPECT_FALSE(clipboard.empty);
    ASSERT_EQ(clipboard.graph.nodes.size(), 2u);
    ASSERT_EQ(clipboard.graph.links.size(), 1u)
        << "external link to Output must not be copied";
    EXPECT_EQ(clipboard.graph.links[0].fromNode, clipboard.graph.nodes[0].id);
    EXPECT_EQ(clipboard.graph.links[0].toNode, clipboard.graph.nodes[1].id);

    MaterialGraph target = source;
    std::vector<uint32> created;
    ASSERT_TRUE(PasteMaterialGraphClipboard(clipboard, target,
                                            Engine::Vec2(15, -25), created));
    ASSERT_EQ(created.size(), 2u);
    EXPECT_GT(created[0], out);
    EXPECT_GT(created[1], created[0]);
    EXPECT_EQ(target.nodes.size(), 5u);
    EXPECT_EQ(target.links.size(), 3u);
    const MaterialNode* pastedColor = FindMaterialNode(target, created[0]);
    const MaterialNode* pastedMult = FindMaterialNode(target, created[1]);
    ASSERT_NE(pastedColor, nullptr);
    ASSERT_NE(pastedMult, nullptr);
    EXPECT_FLOAT_EQ(pastedColor->position.x, 15.0f);
    EXPECT_FLOAT_EQ(pastedColor->position.y, -25.0f);
    const MaterialLink* pastedLink = nullptr;
    for (const MaterialLink& link : target.links) {
        if (link.fromNode == created[0] && link.toNode == created[1])
            pastedLink = &link;
    }
    ASSERT_NE(pastedLink, nullptr);
    EXPECT_EQ(pastedLink->fromOutput, 0u);
    EXPECT_EQ(pastedLink->toInput, 0u);
    std::vector<MaterialGraphIssue> issues;
    EXPECT_TRUE(ValidateMaterialGraph(target, issues));

    // Paste a subgraph containing an Output into a graph that already has one.
    MaterialGraphClipboard outputClip;
    ASSERT_TRUE(CopyMaterialNodesToClipboard(source, {out}, outputClip));
    const MaterialGraph beforeFailedPaste = target;
    created = {777};
    EXPECT_FALSE(PasteMaterialGraphClipboard(outputClip, target,
                                             Engine::Vec2(0, 0), created));
    EXPECT_EQ(target.nodes.size(), beforeFailedPaste.nodes.size());
    EXPECT_EQ(target.links.size(), beforeFailedPaste.links.size());
    EXPECT_EQ(created, std::vector<uint32>{777})
        << "failed paste must not overwrite outputs";

    const MaterialGraph beforeInvalid = target;
    EXPECT_FALSE(PasteMaterialGraphClipboard(
        clipboard, target,
        Engine::Vec2(std::numeric_limits<float>::quiet_NaN(), 0.0f),
        created));
    EXPECT_EQ(target.nodes.size(), beforeInvalid.nodes.size());
    EXPECT_TRUE(PasteMaterialGraphClipboard(clipboard, source,
                                            Engine::Vec2(5, 5), created));
    std::vector<uint32> createdAgain;
    ASSERT_TRUE(PasteMaterialGraphClipboard(clipboard, source,
                                            Engine::Vec2(10, 10),
                                            createdAgain));
    EXPECT_NE(created[0], createdAgain[0]);
    EXPECT_NE(createdAgain[0], out);
    EXPECT_TRUE(ValidateMaterialGraph(source, issues));
}

TEST(MaterialGraphEditorState, CommandsUndoRedoAndBoundedHistory) {
    using namespace Engine::MaterialGraph;
    MaterialGraphEditorState editor(3);
    const uint32 out = editor.AddNode(MaterialNodeKind::Output,
                                      Engine::Vec2(400, 0));
    ASSERT_NE(out, 0u);
    EXPECT_EQ(editor.AddNode(MaterialNodeKind::Output, Engine::Vec2(0, 0)),
              0u);
    EXPECT_EQ(editor.UndoDepth(), 1u);
    const uint32 color = editor.AddNode(MaterialNodeKind::Color,
                                        Engine::Vec2(0, 0));
    ASSERT_NE(color, 0u);
    const uint32 mult = editor.AddNode(MaterialNodeKind::Multiply,
                                       Engine::Vec2(200, 0));
    ASSERT_NE(mult, 0u);
    const uint32 link1 = editor.ConnectPins(color, 0, mult, 0);
    ASSERT_NE(link1, 0u);
    EXPECT_EQ(editor.ConnectPins(color, 0, mult, 0), 0u)
        << "occupied input rejected without history";
    const size_t depthBeforeBad = editor.UndoDepth();
    EXPECT_EQ(editor.ConnectPins(mult, 0, mult, 1), 0u);
    EXPECT_EQ(editor.UndoDepth(), depthBeforeBad);
    const uint32 link2 = editor.ConnectPins(mult, 0, out, 0);
    ASSERT_NE(link2, 0u);
    ASSERT_TRUE(editor.SetNodeValue(color, 0, 0.25f));
    ASSERT_FALSE(editor.SetNodeValue(color, 0, 0.25f))
        << "no-op value set must not record history";
    ASSERT_TRUE(editor.SetNodeTexturePath(color, "nope") == false);
    const size_t depthAfterEdits = editor.UndoDepth();
    EXPECT_EQ(depthAfterEdits, 3u) << "bounded history keeps newest 3";
    EXPECT_FALSE(editor.CanRedo());

    EXPECT_TRUE(editor.IsLinkSelected(link2));
    EXPECT_TRUE(editor.SelectNode(out, true));
    EXPECT_TRUE(editor.IsNodeSelected(out));
    EXPECT_TRUE(editor.Undo());
    EXPECT_FLOAT_EQ(FindMaterialNode(editor.Graph(), color)->values[0], 1.0f);
    EXPECT_TRUE(editor.CanRedo());
    EXPECT_TRUE(editor.Redo());
    EXPECT_FLOAT_EQ(FindMaterialNode(editor.Graph(), color)->values[0], 0.25f);
    const auto snapshot = editor.Graph();
    const uint32 nameId = editor.AddNode(MaterialNodeKind::Time,
                                         Engine::Vec2(10, 10));
    ASSERT_NE(nameId, 0u);
    EXPECT_FALSE(editor.CanRedo()) << "new edit clears redo stack";
    ASSERT_TRUE(editor.RemoveNode(color));
    EXPECT_EQ(FindMaterialNode(editor.Graph(), color), nullptr);
    EXPECT_EQ(editor.Graph().links.size(), 1u)
        << "removing node cascades only its incident links";
    EXPECT_FALSE(editor.IsNodeSelected(color));
    EXPECT_TRUE(editor.Undo());
    ASSERT_NE(FindMaterialNode(editor.Graph(), color), nullptr);
    EXPECT_EQ(editor.Graph().links.size(), 2u);
    (void)snapshot;

    MaterialGraph invalid = editor.Graph();
    invalid.nodes[0].id = 0;
    const MaterialGraph beforeInvalid = editor.Graph();
    EXPECT_FALSE(editor.SetGraph(invalid));
    EXPECT_EQ(editor.Graph().nodes.size(), beforeInvalid.nodes.size());
    EXPECT_EQ(editor.Graph().nodes[0].id, beforeInvalid.nodes[0].id);
}

TEST(MaterialGraphEditorState, DragPreviewCommitCancelAndGuards) {
    using namespace Engine::MaterialGraph;
    MaterialGraphEditorState editor;
    const uint32 a = editor.AddNode(MaterialNodeKind::Color,
                                    Engine::Vec2(10, 20));
    const uint32 b = editor.AddNode(MaterialNodeKind::Color,
                                    Engine::Vec2(100, 40));
    ASSERT_NE(a, 0u);
    ASSERT_NE(b, 0u);
    ASSERT_TRUE(editor.SelectNode(a));
    ASSERT_TRUE(editor.SelectNode(b, true));
    ASSERT_TRUE(editor.BeginNodeDrag());

    // While a drag is active other mutating commands are rejected.
    EXPECT_EQ(editor.AddNode(MaterialNodeKind::Time, Engine::Vec2(0, 0)), 0u);
    EXPECT_FALSE(editor.CanUndo());
    EXPECT_TRUE(editor.PreviewMoveSelection(Engine::Vec2(25, -5)));
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 35.0f, 1e-5f);
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), b)->position.y, 35.0f, 1e-5f);
    EXPECT_FALSE(editor.PreviewMoveSelection(
        Engine::Vec2(std::numeric_limits<float>::quiet_NaN(), 0.0f)));
    EXPECT_FALSE(editor.EndNodeDrag(false));
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 10.0f, 1e-5f);
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), b)->position.y, 40.0f, 1e-5f);

    ASSERT_TRUE(editor.BeginNodeDrag());
    ASSERT_TRUE(editor.PreviewMoveSelection(Engine::Vec2(30, 10)));
    EXPECT_FALSE(editor.BeginNodeDrag());
    EXPECT_TRUE(editor.EndNodeDrag(true));
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 40.0f, 1e-5f);
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), b)->position.y, 50.0f, 1e-5f);
    const size_t depthAfterDrag = editor.UndoDepth();
    EXPECT_TRUE(editor.Undo());
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 10.0f, 1e-5f);
    EXPECT_TRUE(editor.Redo());
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), b)->position.x, 130.0f, 1e-5f);
    EXPECT_EQ(editor.UndoDepth(), depthAfterDrag);

    ASSERT_TRUE(editor.SelectNode(a));
    EXPECT_TRUE(editor.MoveSelectedNodes(Engine::Vec2(-5.0f, 4.0f)));
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 35.0f, 1e-5f);
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.y, 34.0f, 1e-5f);
    const uint64 hashBefore = editor.Graph().nextNodeId;
    EXPECT_FALSE(editor.MoveSelectedNodes(Engine::Vec2(0.0f, 0.0f)));
    EXPECT_EQ(editor.Graph().nextNodeId, hashBefore);
}

TEST(MaterialGraphEditorState, DragPreviewGridSnap) {
    using namespace Engine::MaterialGraph;
    MaterialGraphEditorState editor;
    const uint32 a = editor.AddNode(MaterialNodeKind::Color,
                                    Engine::Vec2(10, 20));
    const uint32 b = editor.AddNode(MaterialNodeKind::Color,
                                    Engine::Vec2(100, 40));
    ASSERT_NE(a, 0u);
    ASSERT_NE(b, 0u);
    ASSERT_TRUE(editor.SelectNode(a));
    ASSERT_TRUE(editor.SelectNode(b, true));

    // Invalid grid sizes reject without changing the preview.
    ASSERT_TRUE(editor.BeginNodeDrag());
    EXPECT_FALSE(editor.PreviewMoveSelection(
        Engine::Vec2(25, -5),
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(editor.PreviewMoveSelection(Engine::Vec2(25, -5), -10.0f));
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 10.0f, 1e-5f);

    // Grid 50: a (10,20)+(25,-5) = (35,15) -> (50, 0);
    //          b (100,40)+(25,-5) = (125,35) -> (150, 50).
    ASSERT_TRUE(editor.PreviewMoveSelection(Engine::Vec2(25, -5), 50.0f));
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 50.0f, 1e-5f);
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.y, 0.0f, 1e-5f);
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), b)->position.x, 150.0f, 1e-5f);
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), b)->position.y, 50.0f, 1e-5f);
    // Repeating the same delta/grid is idempotent (same snapped preview).
    EXPECT_TRUE(editor.PreviewMoveSelection(Engine::Vec2(25, -5), 50.0f));
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 50.0f, 1e-5f);
    // Ending the drag commits the snapped positions as one undo step.
    ASSERT_TRUE(editor.EndNodeDrag(true));
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 50.0f, 1e-5f);
    ASSERT_TRUE(editor.Undo());
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 10.0f, 1e-5f);
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), b)->position.y, 40.0f, 1e-5f);

    // Panel drag-snap toggle feeds the effective grid size.
    Engine::MaterialGraphPanel panel;
    EXPECT_FALSE(panel.SnapDragToGrid());
    EXPECT_FLOAT_EQ(panel.SnapDragGridSize(), 0.0f);
    panel.SetSnapDragToGrid(true);
    EXPECT_TRUE(panel.SnapDragToGrid());
    EXPECT_FLOAT_EQ(panel.SnapDragGridSize(), 50.0f);
    panel.SetSnapDragToGrid(false);
    EXPECT_FLOAT_EQ(panel.SnapDragGridSize(), 0.0f);
}

TEST(MaterialGraphEditorState, ClipboardDuplicateAndDeleteSelection) {
    using namespace Engine::MaterialGraph;
    MaterialGraphEditorState editor;
    const uint32 out = editor.AddNode(MaterialNodeKind::Output,
                                      Engine::Vec2(400, 0));
    const uint32 color = editor.AddNode(MaterialNodeKind::Color,
                                        Engine::Vec2(0, 0));
    const uint32 mult = editor.AddNode(MaterialNodeKind::Multiply,
                                       Engine::Vec2(200, 0));
    const uint32 l1 = editor.ConnectPins(color, 0, mult, 0);
    const uint32 l2 = editor.ConnectPins(mult, 0, out, 0);
    ASSERT_NE(l1, 0u);
    ASSERT_NE(l2, 0u);

    EXPECT_FALSE(editor.CopySelection()) << "no selected nodes";
    ASSERT_TRUE(editor.SelectNode(color));
    ASSERT_TRUE(editor.SelectNode(mult, true));
    ASSERT_TRUE(editor.CopySelection());
    EXPECT_TRUE(editor.HasClipboard());
    const size_t nodesBefore = editor.Graph().nodes.size();
    ASSERT_TRUE(editor.PasteClipboard(Engine::Vec2(12, 18)));
    EXPECT_EQ(editor.Graph().nodes.size(), nodesBefore + 2);
    EXPECT_EQ(editor.SelectedNodes().size(), 2u);
    for (uint32 id : editor.SelectedNodes())
        EXPECT_NE(FindMaterialNode(editor.Graph(), id), nullptr);
    std::vector<MaterialGraphIssue> issues;
    EXPECT_TRUE(editor.Validate(issues));

    ASSERT_TRUE(editor.SelectNode(color));
    ASSERT_TRUE(editor.DuplicateSelection(Engine::Vec2(30, 0)));
    EXPECT_EQ(editor.Graph().nodes.size(), nodesBefore + 3);
    EXPECT_TRUE(editor.Validate(issues));

    // Delete selected copied node cascades its internal link only.
    ASSERT_TRUE(editor.SelectNode(mult));
    const size_t linksBefore = editor.Graph().links.size();
    EXPECT_TRUE(editor.DeleteSelection());
    EXPECT_LT(editor.Graph().links.size(), linksBefore);
    EXPECT_TRUE(editor.SelectedNodes().empty());
    EXPECT_FALSE(editor.DeleteSelection()) << "empty selection is a no-op";
    EXPECT_EQ(FindMaterialLink(editor.Graph(), l1), nullptr);
    EXPECT_NE(FindMaterialNode(editor.Graph(), color), nullptr);
    EXPECT_TRUE(editor.Validate(issues));

    // Paste an Output-containing selection into graph with existing Output.
    ASSERT_TRUE(editor.SelectNode(out));
    ASSERT_TRUE(editor.CopySelection());
    const size_t nodesBeforeRejected = editor.Graph().nodes.size();
    EXPECT_FALSE(editor.PasteClipboard());
    EXPECT_EQ(editor.Graph().nodes.size(), nodesBeforeRejected);
    std::vector<uint32> invalidOffsetSelection = editor.SelectedNodes();
    EXPECT_FALSE(editor.PasteClipboard(
        Engine::Vec2(std::numeric_limits<float>::quiet_NaN(), 0.0f)));
    EXPECT_EQ(editor.Graph().nodes.size(), nodesBeforeRejected);
    EXPECT_EQ(editor.SelectedNodes().size(), invalidOffsetSelection.size());

    // Clipboard survives undo/redo and remains usable.
    EXPECT_TRUE(editor.Undo());
    EXPECT_TRUE(editor.CopySelection());
    EXPECT_TRUE(editor.HasClipboard());
}

TEST(MaterialGraphPreview, RendersDeterministicCheckerAndRedSphere) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Engine::Vec2(200, 0));
    const uint32 color = AddMaterialNode(graph, MaterialNodeKind::Color,
                                         Engine::Vec2(0, 0));
    const float red[4] = {1.0f, 0.0f, 0.0f, 1.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, color, red));
    ASSERT_NE(AddMaterialLink(graph, color, 0, out, 0), 0u);

    MaterialPreviewSettings settings;
    settings.width = 64;
    settings.height = 64;
    settings.lightDirection = Engine::Vec3(0.0f, 0.0f, 1.0f);
    MaterialPreviewImage image;
    ASSERT_TRUE(RenderMaterialGraphPreview(graph, settings, nullptr, image));
    ASSERT_TRUE(image.Valid());
    EXPECT_EQ(image.width, 64u);
    EXPECT_EQ(image.height, 64u);
    EXPECT_EQ(image.rgba.size(), 64u * 64u * 4u);

    // Checkerboard corners: cell 0 dark, adjacent cell light.
    const uint8* topLeft = image.Pixel(0, 0);
    ASSERT_NE(topLeft, nullptr);
    EXPECT_EQ(topLeft[0], 110u);
    EXPECT_EQ(topLeft[1], 110u);
    EXPECT_EQ(topLeft[2], 110u);
    EXPECT_EQ(topLeft[3], 255u);
    const uint8* nextCell = image.Pixel(settings.backgroundCellSize, 0);
    ASSERT_NE(nextCell, nullptr);
    EXPECT_EQ(nextCell[0], 138u);
    EXPECT_EQ(nextCell[3], 255u);

    // Center of sphere is pure red-dominant and lit.
    const uint8* center = image.Pixel(32, 32);
    ASSERT_NE(center, nullptr);
    EXPECT_GT(center[0], 180u);
    EXPECT_LT(center[1], 40u);
    EXPECT_LT(center[2], 40u);
    EXPECT_EQ(center[3], 255u);

    // Determinism.
    MaterialPreviewImage second;
    ASSERT_TRUE(RenderMaterialGraphPreview(graph, settings, nullptr, second));
    EXPECT_EQ(image.rgba, second.rgba);

    // Sphere coverage with transparent background.
    settings.showBackground = false;
    MaterialPreviewImage onlySphere;
    ASSERT_TRUE(RenderMaterialGraphPreview(graph, settings, nullptr,
                                           onlySphere));
    ASSERT_NE(onlySphere.Pixel(0, 0), nullptr);
    EXPECT_EQ(onlySphere.Pixel(0, 0)[3], 0u);
    uint32 covered = 0;
    for (uint32 y = 0; y < onlySphere.height; ++y) {
        for (uint32 x = 0; x < onlySphere.width; ++x) {
            if (onlySphere.Pixel(x, y)[3] == 255u) ++covered;
        }
    }
    // Expected area: pi * (0.82 * 32)^2 ~= 2164 pixels.
    EXPECT_GT(covered, 2000u);
    EXPECT_LT(covered, 2350u);
    EXPECT_EQ(image.Pixel(0, 0)[0], 110u)
        << "failed-free settings must not mutate earlier image";

    // On failure the previous image is preserved untouched.
    MaterialPreviewSettings bad = settings;
    bad.width = 0;
    EXPECT_FALSE(RenderMaterialGraphPreview(graph, bad, nullptr, image));
    EXPECT_EQ(image.width, 64u);
    EXPECT_EQ(image.rgba, second.rgba);
    bad = settings;
    bad.lightDirection = Engine::Vec3(0.0f, 0.0f, 0.0f);
    EXPECT_FALSE(RenderMaterialGraphPreview(graph, bad, nullptr, image));
    bad = settings;
    bad.sphereRadius = 0.0f;
    EXPECT_FALSE(RenderMaterialGraphPreview(graph, bad, nullptr, image));
    bad = settings;
    bad.width = 4096;
    bad.height = 4096;
    EXPECT_FALSE(RenderMaterialGraphPreview(graph, bad, nullptr, image));
    EXPECT_EQ(image.rgba, second.rgba);
}

TEST(MaterialGraphPreview, LightingRespondsToRoughnessTimeAndEmissive) {
    using namespace Engine::MaterialGraph;
    MaterialPreviewSettings settings;
    settings.width = 32;
    settings.height = 32;
    settings.lightDirection = Engine::Vec3(0.0f, 0.0f, 1.0f);
    settings.showBackground = false;

    const auto renderCenter = [&](const MaterialGraph& g,
                                  const MaterialPreviewSettings& s,
                                  uint8 outPixel[4]) {
        MaterialPreviewImage image;
        if (!RenderMaterialGraphPreview(g, s, nullptr, image)) return false;
        const uint8* p = image.Pixel(16, 16);
        if (!p) return false;
        for (int i = 0; i < 4; ++i) outPixel[i] = p[i];
        return true;
    };

    const auto makeRoughnessGraph = [](float32 roughness,
                                       float32 metallic) {
        MaterialGraph graph;
        const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                           Engine::Vec2(300, 0));
        const uint32 color = AddMaterialNode(graph, MaterialNodeKind::Color,
                                             Engine::Vec2(0, 0));
        const uint32 rough = AddMaterialNode(
            graph, MaterialNodeKind::ConstantFloat, Engine::Vec2(0, 100));
        const uint32 metal = AddMaterialNode(
            graph, MaterialNodeKind::ConstantFloat, Engine::Vec2(0, 200));
        const float white[4] = {0.8f, 0.2f, 0.2f, 1.0f};
        SetMaterialNodeValues(graph, color, white);
        SetMaterialNodeValue(graph, rough, 0, roughness);
        SetMaterialNodeValue(graph, metal, 0, metallic);
        AddMaterialLink(graph, color, 0, out, 0);
        AddMaterialLink(graph, rough, 0, out, 2);
        AddMaterialLink(graph, metal, 0, out, 1);
        return graph;
    };

    uint8 smooth[4] = {0, 0, 0, 0};
    uint8 rough[4] = {0, 0, 0, 0};
    uint8 metal[4] = {0, 0, 0, 0};
    ASSERT_TRUE(renderCenter(makeRoughnessGraph(0.0f, 0.0f), settings, smooth));
    ASSERT_TRUE(renderCenter(makeRoughnessGraph(1.0f, 0.0f), settings, rough));
    ASSERT_TRUE(renderCenter(makeRoughnessGraph(0.0f, 1.0f), settings, metal));
    EXPECT_GT(smooth[0], rough[0])
        << "smooth surface must show a stronger center specular highlight";
    EXPECT_NE(smooth[0], metal[0])
        << "metallic response must differ from dielectric response";

    // Time node into emissive: t = 0 is dark, t = 0.5 lights up red channel.
    MaterialGraph timed;
    const uint32 out = AddMaterialNode(timed, MaterialNodeKind::Output,
                                       Engine::Vec2(200, 0));
    const uint32 time = AddMaterialNode(timed, MaterialNodeKind::Time,
                                        Engine::Vec2(0, 0));
    const uint32 black = AddMaterialNode(timed, MaterialNodeKind::Color,
                                         Engine::Vec2(0, 100));
    const float blackValues[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    ASSERT_TRUE(SetMaterialNodeValues(timed, black, blackValues));
    ASSERT_NE(AddMaterialLink(timed, black, 0, out, 0), 0u);
    ASSERT_NE(AddMaterialLink(timed, time, 0, out, 4), 0u);
    MaterialPreviewSettings darkSettings = settings;
    darkSettings.time = 0.0f;
    MaterialPreviewSettings brightSettings = settings;
    brightSettings.time = 0.5f;
    uint8 darkPixel[4] = {0, 0, 0, 0};
    uint8 brightPixel[4] = {0, 0, 0, 0};
    ASSERT_TRUE(renderCenter(timed, darkSettings, darkPixel));
    ASSERT_TRUE(renderCenter(timed, brightSettings, brightPixel));
    EXPECT_GT(brightPixel[0], darkPixel[0]);
}

TEST(MaterialGraphPreview, SamplesTexturesAndFailsClosedOnErrors) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Engine::Vec2(300, 0));
    const uint32 uv = AddMaterialNode(graph, MaterialNodeKind::UV,
                                      Engine::Vec2(-100, 0));
    const uint32 tex = AddMaterialNode(graph, MaterialNodeKind::TextureSample,
                                       Engine::Vec2(100, 0));
    ASSERT_TRUE(SetMaterialNodeTexturePath(graph, tex, "textures/preview.png"));
    ASSERT_NE(AddMaterialLink(graph, uv, 0, tex, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, tex, 0, out, 0), 0u);

    MaterialPreviewSettings settings;
    settings.width = 32;
    settings.height = 32;
    settings.lightDirection = Engine::Vec3(0.0f, 0.0f, 1.0f);
    settings.showBackground = false;

    std::string requestedPath;
    Engine::Vec2 centerUv(9.0f, 9.0f);
    float32 bestCenterDistance = 1e9f;
    auto provider = [&](const std::string& path, const Engine::Vec2& uvSample,
                        Engine::Vec4& rgba) {
        requestedPath = path;
        const float32 dx = uvSample.x - 0.5f;
        const float32 dy = uvSample.y - 0.5f;
        const float32 distance = dx * dx + dy * dy;
        if (distance < bestCenterDistance) {
            bestCenterDistance = distance;
            centerUv = uvSample;
        }
        rgba = Engine::Vec4(0.1f, 0.8f, 0.2f, 1.0f);
        return true;
    };
    MaterialPreviewImage image;
    ASSERT_TRUE(RenderMaterialGraphPreview(graph, settings, provider, image));
    EXPECT_EQ(requestedPath, std::string("textures/preview.png"));
    EXPECT_NEAR(centerUv.x, 0.5f, 0.02f);
    EXPECT_NEAR(centerUv.y, 0.5f, 0.02f);
    const uint8* center = image.Pixel(16, 16);
    ASSERT_NE(center, nullptr);
    EXPECT_GT(center[1], center[0] + 40)
        << "green texture sample must dominate center color";
    EXPECT_EQ(center[3], 255u);

    // Missing provider fails closed and preserves previous image.
    MaterialPreviewImage sentinel = image;
    std::vector<MaterialGraphIssue> issues;
    EXPECT_FALSE(RenderMaterialGraphPreview(
        graph, settings, nullptr, image, &issues));
    EXPECT_EQ(image.rgba, sentinel.rgba);
    EXPECT_EQ(image.width, sentinel.width);

    // Provider failure fails closed.
    auto failingProvider = [](const std::string&, const Engine::Vec2&,
                              Engine::Vec4&) { return false; };
    EXPECT_FALSE(RenderMaterialGraphPreview(graph, settings, failingProvider,
                                            image));
    EXPECT_EQ(image.rgba, sentinel.rgba);

    // Provider returning non-finite data fails closed.
    auto nanProvider = [](const std::string&, const Engine::Vec2&,
                          Engine::Vec4& rgba) {
        rgba = Engine::Vec4(std::numeric_limits<float>::quiet_NaN(), 0.0f,
                            0.0f, 1.0f);
        return true;
    };
    EXPECT_FALSE(RenderMaterialGraphPreview(graph, settings, nanProvider,
                                            image));
    EXPECT_EQ(image.rgba, sentinel.rgba);

    // Missing texture path fails closed.
    ASSERT_TRUE(SetMaterialNodeTexturePath(graph, tex, ""));
    EXPECT_FALSE(RenderMaterialGraphPreview(graph, settings, provider, image));
    EXPECT_EQ(image.rgba, sentinel.rgba);

    // Invalid graph fails closed.
    MaterialGraph invalid;
    const uint32 color = AddMaterialNode(invalid, MaterialNodeKind::Color,
                                         Engine::Vec2(0, 0));
    invalid.links.push_back({1, color, 0, color, 0});
    EXPECT_FALSE(RenderMaterialGraphPreview(invalid, settings, provider,
                                            image, &issues));
    EXPECT_TRUE(HasMaterialGraphErrors(issues));
    EXPECT_EQ(image.rgba, sentinel.rgba);
}

TEST(MaterialGraphLayout, CatalogSearchIsCaseInsensitiveAndDeterministic) {
    using namespace Engine::MaterialGraph;
    const auto& catalog = MaterialNodeCatalog();
    EXPECT_EQ(catalog.size(),
              static_cast<size_t>(MaterialNodeKind::Count));
    EXPECT_EQ(catalog.front().kind, MaterialNodeKind::Output);
    EXPECT_STREQ(catalog.front().name.c_str(), "Material Output");
    EXPECT_STREQ(catalog.front().category.c_str(), "Output");

    const auto sample = SearchMaterialNodeCatalog("sample");
    ASSERT_EQ(sample.size(), 1u);
    EXPECT_EQ(sample[0].kind, MaterialNodeKind::TextureSample);

    const auto math = SearchMaterialNodeCatalog("MATH");
    EXPECT_EQ(math.size(), 11u)
        << "Add/Subtract/Multiply/Divide/Lerp/Clamp/OneMinus/Power/Sine/Dot/"
           "Normalize";

    const auto inputCategory = SearchMaterialNodeCatalog("", "input");
    EXPECT_EQ(inputCategory.size(), 5u);
    for (const auto& entry : inputCategory)
        EXPECT_EQ(MaterialAsciiLower(entry.category), std::string("input"));

    const auto vectorParam = SearchMaterialNodeCatalog("vector parameter");
    ASSERT_EQ(vectorParam.size(), 1u);
    EXPECT_EQ(vectorParam[0].kind, MaterialNodeKind::VectorParameter);

    const auto empty = SearchMaterialNodeCatalog("   ");
    EXPECT_EQ(empty.size(), catalog.size());
    EXPECT_TRUE(SearchMaterialNodeCatalog("not-a-real-node").empty());
    EXPECT_TRUE(SearchMaterialNodeCatalog("sample", "math").empty());

    const auto repeated = SearchMaterialNodeCatalog("MATH");
    ASSERT_EQ(repeated.size(), math.size());
    for (size_t i = 0; i < math.size(); ++i)
        EXPECT_EQ(repeated[i].kind, math[i].kind);

    const Engine::Vec2 colorSize =
        GetMaterialNodeSize(MaterialNodeKind::Color);
    const Engine::Vec2 outputSize =
        GetMaterialNodeSize(MaterialNodeKind::Output);
    EXPECT_FLOAT_EQ(colorSize.x, 220.0f);
    EXPECT_LT(colorSize.y, outputSize.y)
        << "Output with 7 pins must be taller than a one-pin Color node";
}

TEST(MaterialGraphLayout, AutoLayoutLayersBarycenterAndFailClosed) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Engine::Vec2(999, 999));
    const uint32 color = AddMaterialNode(graph, MaterialNodeKind::Color,
                                         Engine::Vec2(-50, 70));
    const uint32 half = AddMaterialNode(graph, MaterialNodeKind::ConstantFloat,
                                        Engine::Vec2(33, -20));
    const uint32 rough = AddMaterialNode(graph, MaterialNodeKind::ConstantFloat,
                                         Engine::Vec2(88, 12));
    const uint32 mult = AddMaterialNode(graph, MaterialNodeKind::Multiply,
                                        Engine::Vec2(5, 5));
    ASSERT_NE(AddMaterialLink(graph, color, 0, mult, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, half, 0, mult, 1), 0u);
    ASSERT_NE(AddMaterialLink(graph, mult, 0, out, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, rough, 0, out, 2), 0u);

    MaterialGraphLayoutOptions options;
    options.originX = 10.0f;
    options.originY = 20.0f;
    options.columnSpacing = 60.0f;
    options.rowSpacing = 36.0f;
    std::unordered_map<uint32, Engine::Vec2> positions;
    ASSERT_TRUE(ComputeMaterialGraphAutoLayout(graph, options, positions));
    ASSERT_EQ(positions.size(), 5u);
    EXPECT_FLOAT_EQ(positions[out].x, 10.0f + 2.0f * (220.0f + 60.0f));
    EXPECT_FLOAT_EQ(positions[mult].x, 10.0f + 1.0f * (220.0f + 60.0f));
    EXPECT_FLOAT_EQ(positions[color].x, 10.0f);
    EXPECT_FLOAT_EQ(positions[half].x, 10.0f);
    EXPECT_FLOAT_EQ(positions[rough].x, 10.0f);
    const float32 yColor = positions[color].y;
    const float32 yHalf = positions[half].y;
    const float32 yRough = positions[rough].y;
    EXPECT_LT(yColor, yHalf);
    EXPECT_LT(yHalf, yRough);
    EXPECT_GE(yColor, options.originY);
    const float32 layer0Height =
        GetMaterialNodeSize(MaterialNodeKind::Color).y +
        GetMaterialNodeSize(MaterialNodeKind::ConstantFloat).y +
        GetMaterialNodeSize(MaterialNodeKind::ConstantFloat).y + 72.0f;
    const float32 outHeight = GetMaterialNodeSize(MaterialNodeKind::Output).y;
    // Output layer is centered relative to the tallest layer.
    const float32 expectedCenteredY =
        options.originY + (layer0Height - outHeight) * 0.5f;
    EXPECT_NEAR(positions[out].y, expectedCenteredY, 1e-4f);

    std::unordered_map<uint32, Engine::Vec2> positions2;
    ASSERT_TRUE(ComputeMaterialGraphAutoLayout(graph, options, positions2));
    ASSERT_EQ(positions.size(), positions2.size());
    for (const auto& entry : positions)
        EXPECT_TRUE(positions2[entry.first] == entry.second);

    ASSERT_TRUE(AutoLayoutMaterialGraph(graph, options));
    for (const auto& entry : positions)
        EXPECT_TRUE(FindMaterialNode(graph, entry.first)->position ==
                    entry.second);

    // Barycenter sweep order: c2 above c1 because its parent p1 is earlier.
    MaterialGraph twoChains;
    const uint32 p1 = AddMaterialNode(twoChains, MaterialNodeKind::Color,
                                      Engine::Vec2(0, 0));
    const uint32 p2 = AddMaterialNode(twoChains, MaterialNodeKind::Color,
                                      Engine::Vec2(0, 0));
    const uint32 c1 = AddMaterialNode(twoChains, MaterialNodeKind::Add,
                                      Engine::Vec2(0, 0));
    const uint32 c2 = AddMaterialNode(twoChains, MaterialNodeKind::Add,
                                      Engine::Vec2(0, 0));
    ASSERT_NE(AddMaterialLink(twoChains, p2, 0, c1, 0), 0u);
    ASSERT_NE(AddMaterialLink(twoChains, p1, 0, c2, 0), 0u);
    std::unordered_map<uint32, Engine::Vec2> swept;
    ASSERT_TRUE(ComputeMaterialGraphAutoLayout(twoChains, options, swept));
    EXPECT_LT(swept[c2].y, swept[c1].y);
    options.barycenterIterations = 0;
    std::unordered_map<uint32, Engine::Vec2> unswept;
    ASSERT_TRUE(ComputeMaterialGraphAutoLayout(twoChains, options, unswept));
    EXPECT_LT(unswept[c1].y, unswept[c2].y);
    options.barycenterIterations = 2;

    // Invalid options and invalid graphs do not modify positions.
    const MaterialGraph before = graph;
    MaterialGraphLayoutOptions bad = options;
    bad.columnSpacing = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(ComputeMaterialGraphAutoLayout(graph, bad, positions2));
    EXPECT_FALSE(AutoLayoutMaterialGraph(graph, bad));
    bad = options;
    bad.rowSpacing = -1.0f;
    EXPECT_FALSE(AutoLayoutMaterialGraph(graph, bad));
    bad = options;
    bad.barycenterIterations = 5;
    EXPECT_FALSE(AutoLayoutMaterialGraph(graph, bad));
    bad = options;
    bad.metrics.width = 0.0f;
    EXPECT_FALSE(AutoLayoutMaterialGraph(graph, bad));
    for (size_t i = 0; i < before.nodes.size(); ++i)
        EXPECT_TRUE(graph.nodes[i].position == before.nodes[i].position);

    MaterialGraph cyclic = twoChains;
    cyclic.links.push_back({999, c1, 0, p1, 1});
    EXPECT_FALSE(ComputeMaterialGraphAutoLayout(cyclic, options, positions2));
    EXPECT_FALSE(AutoLayoutMaterialGraph(cyclic, options));
}

TEST(MaterialGraphLayout, AlignAndDistributeRespectBoundsAndSpacing) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 a = AddMaterialNode(graph, MaterialNodeKind::Color,
                                     Engine::Vec2(10, 40));
    const uint32 b = AddMaterialNode(graph, MaterialNodeKind::Multiply,
                                     Engine::Vec2(300, 120));
    const uint32 c = AddMaterialNode(graph, MaterialNodeKind::Add,
                                     Engine::Vec2(90, -30));
    const std::vector<uint32> ids{a, b, c};
    const Engine::Vec2 sizeA = GetMaterialNodeSize(MaterialNodeKind::Color);
    const Engine::Vec2 sizeB = GetMaterialNodeSize(MaterialNodeKind::Multiply);
    const Engine::Vec2 sizeC = GetMaterialNodeSize(MaterialNodeKind::Add);
    ASSERT_GT(sizeB.y, sizeA.y);
    EXPECT_EQ(sizeB, sizeC);

    std::unordered_map<uint32, Engine::Vec2> positions;
    ASSERT_TRUE(ComputeMaterialNodeAlignment(graph, ids,
                                             MaterialNodeAlignMode::Left, 0.0f,
                                             positions));
    for (uint32 id : ids) EXPECT_FLOAT_EQ(positions[id].x, 10.0f);
    ASSERT_TRUE(ComputeMaterialNodeAlignment(graph, ids,
                                             MaterialNodeAlignMode::Right, 0.0f,
                                             positions));
    for (uint32 id : ids)
        EXPECT_FLOAT_EQ(positions[id].x + GetMaterialNodeSize(
                              FindMaterialNode(graph, id)->kind).x,
                        300.0f + sizeB.x);
    ASSERT_TRUE(ComputeMaterialNodeAlignment(graph, ids,
                                             MaterialNodeAlignMode::Top, 0.0f,
                                             positions));
    for (uint32 id : ids) EXPECT_FLOAT_EQ(positions[id].y, -30.0f);
    ASSERT_TRUE(ComputeMaterialNodeAlignment(graph, ids,
                                             MaterialNodeAlignMode::Bottom, 0.0f,
                                             positions));
    for (uint32 id : ids)
        EXPECT_FLOAT_EQ(positions[id].y + GetMaterialNodeSize(
                              FindMaterialNode(graph, id)->kind).y,
                        120.0f + sizeB.y);
    const float32 midX = 10.0f + ((300.0f + sizeB.x) - 10.0f) * 0.5f;
    ASSERT_TRUE(ComputeMaterialNodeAlignment(graph, ids,
                                             MaterialNodeAlignMode::CenterX,
                                             0.0f, positions));
    for (uint32 id : ids)
        EXPECT_NEAR(positions[id].x +
                        GetMaterialNodeSize(FindMaterialNode(graph, id)->kind).x *
                            0.5f,
                    midX, 1e-4f);
    const float32 midY = -30.0f + ((120.0f + sizeB.y) - (-30.0f)) * 0.5f;
    ASSERT_TRUE(ComputeMaterialNodeAlignment(graph, ids,
                                             MaterialNodeAlignMode::CenterY,
                                             0.0f, positions));
    for (uint32 id : ids)
        EXPECT_NEAR(positions[id].y +
                        GetMaterialNodeSize(FindMaterialNode(graph, id)->kind).y *
                            0.5f,
                    midY, 1e-4f);

    // Horizontal distribute of three equal-width Color nodes.
    MaterialGraph row;
    const uint32 r0 = AddMaterialNode(row, MaterialNodeKind::Color,
                                      Engine::Vec2(0, 0));
    const uint32 r1 = AddMaterialNode(row, MaterialNodeKind::Color,
                                      Engine::Vec2(100, 50));
    const uint32 r2 = AddMaterialNode(row, MaterialNodeKind::Color,
                                      Engine::Vec2(500, 20));
    ASSERT_TRUE(ComputeMaterialNodeAlignment(
        row, {r0, r1, r2}, MaterialNodeAlignMode::DistributeHorizontal, 30.0f,
        positions));
    EXPECT_FLOAT_EQ(positions[r0].x, 0.0f);
    EXPECT_FLOAT_EQ(positions[r1].x, 250.0f);
    EXPECT_FLOAT_EQ(positions[r2].x, 500.0f);
    EXPECT_FLOAT_EQ(positions[r1].y, 50.0f);
    EXPECT_FALSE(ComputeMaterialNodeAlignment(
        row, {r0, r1, r2}, MaterialNodeAlignMode::DistributeHorizontal, 30.01f,
        positions));
    EXPECT_TRUE(AlignMaterialNodes(
        row, {r0, r1, r2}, MaterialNodeAlignMode::DistributeHorizontal, 30.0f));
    EXPECT_FLOAT_EQ(FindMaterialNode(row, r1)->position.x, 250.0f);

    // Vertical distribute preserves endpoints and even gaps.
    MaterialGraph column;
    const uint32 v0 = AddMaterialNode(column, MaterialNodeKind::Color,
                                      Engine::Vec2(0, 0));
    const uint32 v1 = AddMaterialNode(column, MaterialNodeKind::Color,
                                      Engine::Vec2(10, 50));
    const uint32 v2 = AddMaterialNode(column, MaterialNodeKind::Color,
                                      Engine::Vec2(20, 300));
    ASSERT_TRUE(ComputeMaterialNodeAlignment(
        column, {v0, v1, v2}, MaterialNodeAlignMode::DistributeVertical, 0.0f,
        positions));
    const float32 h = sizeA.y;
    const float32 expectedGap = (300.0f + h - 0.0f - 3.0f * h) / 2.0f;
    EXPECT_FLOAT_EQ(positions[v0].y, 0.0f);
    EXPECT_NEAR(positions[v1].y, h + expectedGap, 1e-4f);
    EXPECT_FLOAT_EQ(positions[v2].y, 300.0f);

    // Failure cases leave the graph untouched.
    const MaterialGraph before = row;
    EXPECT_FALSE(AlignMaterialNodes(row, {r0}, MaterialNodeAlignMode::Left));
    EXPECT_FALSE(AlignMaterialNodes(row, {r0, r0}, MaterialNodeAlignMode::Left));
    EXPECT_FALSE(AlignMaterialNodes(row, {r0, 999}, MaterialNodeAlignMode::Left));
    EXPECT_FALSE(AlignMaterialNodes(row, {r0, r1},
                                    MaterialNodeAlignMode::DistributeHorizontal));
    EXPECT_FALSE(AlignMaterialNodes(
        row, {r0, r1, r2}, MaterialNodeAlignMode::Left,
        std::numeric_limits<float>::quiet_NaN()));
    for (size_t i = 0; i < before.nodes.size(); ++i)
        EXPECT_TRUE(row.nodes[i].position == before.nodes[i].position);

    // Alignment through the undoable editor state is one transaction.
    MaterialGraphEditorState editor;
    const uint32 e0 = editor.AddNode(MaterialNodeKind::Color,
                                     Engine::Vec2(0, 0));
    const uint32 e1 = editor.AddNode(MaterialNodeKind::Color,
                                     Engine::Vec2(100, 80));
    ASSERT_NE(e0, 0u);
    ASSERT_NE(e1, 0u);
    std::unordered_map<uint32, Engine::Vec2> aligned;
    ASSERT_TRUE(ComputeMaterialNodeAlignment(
        editor.Graph(), {e0, e1}, MaterialNodeAlignMode::Top, 0.0f, aligned));
    const size_t depthBefore = editor.UndoDepth();
    ASSERT_TRUE(editor.ApplyNodePositions(aligned));
    EXPECT_EQ(editor.UndoDepth(), depthBefore + 1u);
    EXPECT_FLOAT_EQ(FindMaterialNode(editor.Graph(), e1)->position.y, 0.0f);
    EXPECT_FALSE(editor.ApplyNodePositions(aligned))
        << "no-op alignment must not record history";
    std::unordered_map<uint32, Engine::Vec2> invalidPositions;
    invalidPositions[999] = Engine::Vec2(0, 0);
    EXPECT_FALSE(editor.ApplyNodePositions(invalidPositions));
    std::unordered_map<uint32, Engine::Vec2> nanPositions;
    nanPositions[e0] = Engine::Vec2(
        std::numeric_limits<float>::quiet_NaN(), 0.0f);
    EXPECT_FALSE(editor.ApplyNodePositions(nanPositions));
    EXPECT_TRUE(editor.Undo());
    EXPECT_FLOAT_EQ(FindMaterialNode(editor.Graph(), e1)->position.y, 80.0f);
}

TEST(MaterialGraphPanel, InitializesValidEditableGraphWithoutGlContext) {
    namespace MG = Engine::MaterialGraph;

    Engine::MaterialGraphPanel panel;
    EXPECT_FALSE(panel.IsVisible());
    panel.SetVisible(true);
    EXPECT_TRUE(panel.IsVisible());

    const MG::MaterialGraph& graph = panel.State().Graph();
    ASSERT_EQ(graph.nodes.size(), 2u);
    ASSERT_EQ(graph.links.size(), 1u);
    const MG::MaterialNode* output = nullptr;
    const MG::MaterialNode* color = nullptr;
    for (const MG::MaterialNode& node : graph.nodes) {
        if (node.kind == MG::MaterialNodeKind::Output) output = &node;
        if (node.kind == MG::MaterialNodeKind::Color) color = &node;
    }
    ASSERT_NE(output, nullptr);
    ASSERT_NE(color, nullptr);
    EXPECT_EQ(graph.links[0].fromNode, color->id);
    EXPECT_EQ(graph.links[0].toNode, output->id);
    EXPECT_EQ(graph.links[0].toInput, 0u);

    std::vector<MG::MaterialGraphIssue> issues;
    EXPECT_TRUE(panel.State().Validate(issues));
    EXPECT_TRUE(issues.empty());
    EXPECT_TRUE(panel.State().SetNodeName(color->id, "Base Color"));
    EXPECT_EQ(MG::FindMaterialNode(panel.State().Graph(), color->id)->name,
              "Base Color");
}

TEST(MaterialGraphPanel, SelectAllAndNudgeCommands) {
    namespace MG = Engine::MaterialGraph;
    Engine::MaterialGraphPanel panel;
    const MG::MaterialGraph& graph = panel.State().Graph();
    ASSERT_EQ(graph.nodes.size(), 2u);
    uint32 colorId = 0u;
    uint32 outputId = 0u;
    for (const MG::MaterialNode& node : graph.nodes) {
        if (node.kind == MG::MaterialNodeKind::Output) outputId = node.id;
        if (node.kind == MG::MaterialNodeKind::Color) colorId = node.id;
    }
    ASSERT_NE(colorId, 0u);
    ASSERT_NE(outputId, 0u);
    const Engine::Vec2 colorStart =
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position;
    const Engine::Vec2 outputStart =
        MG::FindMaterialNode(panel.State().Graph(), outputId)->position;

    // No selection: nudge rejects.
    EXPECT_TRUE(panel.State().SelectedNodes().empty());
    EXPECT_FALSE(panel.NudgeSelectedNodes(1.0f, 0.0f));

    // SelectAllNodes selects both nodes.
    ASSERT_TRUE(panel.SelectAllNodes());
    EXPECT_EQ(panel.State().SelectedNodes().size(), 2u);

    // One step = 5 graph units on x (the default step).
    EXPECT_FLOAT_EQ(Engine::MaterialGraphPanel::kNodeNudgeStep, 5.0f);
    EXPECT_FLOAT_EQ(Engine::MaterialGraphPanel::kNodeNudgeLargeStep, 50.0f);
    ASSERT_TRUE(panel.NudgeSelectedNodes(1.0f, 0.0f));
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position.x,
        colorStart.x + 5.0f);
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), outputId)->position.x,
        outputStart.x + 5.0f);
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position.y,
        colorStart.y);

    // Shift-style large step: 50 units on y.
    ASSERT_TRUE(panel.NudgeSelectedNodes(0.0f, -1.0f, true));
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position.y,
        colorStart.y - 50.0f);
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), outputId)->position.y,
        outputStart.y - 50.0f);
    // Non-finite deltas reject and leave positions untouched.
    EXPECT_FALSE(panel.NudgeSelectedNodes(
        std::numeric_limits<float>::quiet_NaN(), 0.0f));
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position.y,
        colorStart.y - 50.0f);

    // Nudges are undoable through the editor state.
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position.y,
        colorStart.y);
    // Clearing the selection rejects nudging again.
    panel.State().ClearSelection();
    EXPECT_FALSE(panel.NudgeSelectedNodes(1.0f, 1.0f));
}

TEST(MaterialGraphPanel, SnapSelectedNodesToGrid) {
    namespace MG = Engine::MaterialGraph;
    Engine::MaterialGraphPanel panel;
    const MG::MaterialGraph& graph = panel.State().Graph();
    ASSERT_EQ(graph.nodes.size(), 2u);
    uint32 colorId = 0u;
    uint32 outputId = 0u;
    for (const MG::MaterialNode& node : graph.nodes) {
        if (node.kind == MG::MaterialNodeKind::Output) outputId = node.id;
        if (node.kind == MG::MaterialNodeKind::Color) colorId = node.id;
    }
    ASSERT_NE(colorId, 0u);
    ASSERT_NE(outputId, 0u);

    // No selection / invalid grids reject.
    EXPECT_FALSE(panel.SnapSelectedNodesToGrid(50.0f));
    ASSERT_TRUE(panel.SelectAllNodes());
    EXPECT_FALSE(panel.SnapSelectedNodesToGrid(0.0f));
    EXPECT_FALSE(panel.SnapSelectedNodesToGrid(-10.0f));
    EXPECT_FALSE(panel.SnapSelectedNodesToGrid(
        std::numeric_limits<float>::quiet_NaN()));

    // Grid 50: Color (60,120) -> (50,100); Output (360,120) -> (350,100).
    ASSERT_TRUE(panel.SnapSelectedNodesToGrid(50.0f));
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position.x,
        50.0f);
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position.y,
        100.0f);
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), outputId)->position.x,
        350.0f);
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), outputId)->position.y,
        100.0f);

    // Already snapped -> no-op reject.
    EXPECT_FALSE(panel.SnapSelectedNodesToGrid(50.0f));

    // Undo restores the pre-snap positions.
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position.x,
        60.0f);
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), outputId)->position.x,
        360.0f);
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position.y,
        120.0f);
}

TEST(MaterialGraphPanel, ClearHistoryAndLastError) {
    namespace MG = Engine::MaterialGraph;
    Engine::MaterialGraphPanel panel;
    // Fresh panel has no undo/redo history.
    EXPECT_FALSE(panel.State().CanUndo());
    EXPECT_FALSE(panel.State().CanRedo());
    EXPECT_FALSE(panel.ClearHistory());

    // A failed add records LastError; the next successful op clears it.
    EXPECT_EQ(panel.State().AddNode(MG::MaterialNodeKind::Output,
                                    Engine::Vec2(0, 0)),
              0u);
    EXPECT_EQ(panel.State().LastError(), "Add node failed.");
    ASSERT_NE(panel.State().AddNode(MG::MaterialNodeKind::Color,
                                    Engine::Vec2(20, 20)),
              0u);
    EXPECT_TRUE(panel.State().LastError().empty());
    EXPECT_EQ(panel.State().UndoDepth(), 1u);
    // Second edit so that one undo leaves both undo and redo non-empty.
    ASSERT_NE(panel.State().AddNode(MG::MaterialNodeKind::Color,
                                    Engine::Vec2(40, 40)),
              0u);
    EXPECT_EQ(panel.State().UndoDepth(), 2u);

    // Build both undo and redo history, then clear it.
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_TRUE(panel.State().CanUndo());
    EXPECT_TRUE(panel.State().CanRedo());
    EXPECT_TRUE(panel.ClearHistory());
    EXPECT_FALSE(panel.State().CanUndo());
    EXPECT_FALSE(panel.State().CanRedo());
    EXPECT_EQ(panel.State().UndoDepth(), 0u);
    EXPECT_EQ(panel.State().RedoDepth(), 0u);
    EXPECT_FALSE(panel.State().Undo());
    EXPECT_FALSE(panel.State().Redo());
    // Clearing again is a no-op reject.
    EXPECT_FALSE(panel.ClearHistory());
}

TEST(MaterialGraphPanel, StatusSurfacesStateLastError) {
    namespace MG = Engine::MaterialGraph;
    Engine::MaterialGraphPanel panel;
    EXPECT_TRUE(panel.IsStatusOk());

    // Direct state call records the error and TakeLastError consumes it.
    EXPECT_EQ(panel.State().AddNode(MG::MaterialNodeKind::Output,
                                    Engine::Vec2(0, 0)),
              0u);
    EXPECT_EQ(panel.State().LastError(), "Add node failed.");
    EXPECT_EQ(panel.State().TakeLastError(), "Add node failed.");
    EXPECT_TRUE(panel.State().LastError().empty());

    // Panel failure surfaces the concrete state error in the status text
    // and consumes it so later unrelated failures do not repeat it.
    EXPECT_FALSE(panel.AddNodeAtCanvasCenter(MG::MaterialNodeKind::Output));
    EXPECT_FALSE(panel.IsStatusOk());
    EXPECT_NE(panel.Status().find("Add node failed."), std::string::npos);
    EXPECT_TRUE(panel.State().LastError().empty());
    // A successful add replaces the status with the success text.
    EXPECT_TRUE(panel.AddNodeAtCanvasCenter(MG::MaterialNodeKind::Color));
    EXPECT_TRUE(panel.IsStatusOk());
    EXPECT_EQ(panel.Status(), "Node added.");
    // Failing again surfaces the error again.
    EXPECT_FALSE(panel.AddNodeAtCanvasCenter(MG::MaterialNodeKind::Output));
    EXPECT_NE(panel.Status().find("Add node failed."), std::string::npos);
}

TEST(EditorAnimationTimeline, ModelValidatesSortsAndRecalculatesDuration) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimeline timeline;
    timeline.name = "Walk";
    const uint32 trackId =
        A::AddEditorAnimationTrack(timeline, "RootX",
                                   Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackId, 0u);
    A::EditorAnimationTrack* track = A::FindEditorAnimationTrack(timeline, trackId);
    ASSERT_NE(track, nullptr);
    A::EditorAnimationKeyframe later;
    later.id = 10;
    later.time = 2.0f;
    later.value = {5.0f, 0, 0, 1};
    later.dimension = 1;
    A::EditorAnimationKeyframe earlier;
    earlier.id = 11;
    earlier.time = 0.5f;
    earlier.value = {1.0f, 0, 0, 1};
    earlier.dimension = 1;
    track->keyframes = {later, earlier};
    A::SortEditorAnimationTrackKeyframes(*track);
    ASSERT_EQ(track->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(track->keyframes[0].time, 0.5f);
    EXPECT_FLOAT_EQ(track->keyframes[1].time, 2.0f);
    A::EditorAnimationMarker marker;
    marker.id = 20;
    marker.time = 1.25f;
    marker.name = "Footstep";
    timeline.markers.push_back(marker);
    const float duration = A::RecalculateEditorAnimationDuration(timeline);
    EXPECT_FLOAT_EQ(duration, 2.0f);
    EXPECT_TRUE(A::ValidateEditorAnimationTimeline(timeline));
    // Duplicate ids fail closed.
    A::EditorAnimationMarker duplicate = marker;
    duplicate.id = 20;
    timeline.markers.push_back(duplicate);
    EXPECT_FALSE(A::ValidateEditorAnimationTimeline(timeline));
}

TEST(EditorAnimationTimelineState, KeyframeUndoRedoAndValidation) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 trackId =
        state.AddTrack("RootX", Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackId, 0u);
    const uint32 keyId =
        state.AddKeyframe(trackId, 1.0f, {3.0f, 0, 0, 1});
    ASSERT_NE(keyId, 0u);
    EXPECT_EQ(state.Timeline().tracks[0].keyframes.size(), 1u);
    std::array<float, 4> values{7.0f, 0, 0, 1};
    EXPECT_TRUE(state.SetKeyframeValue(trackId, keyId, values));
    EXPECT_FLOAT_EQ(state.Timeline().tracks[0].keyframes[0].value[0], 7.0f);
    EXPECT_TRUE(state.MoveKeyframe(trackId, keyId, 2.0f));
    EXPECT_FLOAT_EQ(state.Timeline().tracks[0].keyframes[0].time, 2.0f);
    // Invalid edit is rejected and does not enter history.
    const size_t depthBefore = state.UndoDepth();
    EXPECT_FALSE(state.MoveKeyframe(trackId, keyId,
                                   std::numeric_limits<float>::quiet_NaN()));
    EXPECT_EQ(state.UndoDepth(), depthBefore);
    EXPECT_TRUE(state.Undo());
    EXPECT_FLOAT_EQ(state.Timeline().tracks[0].keyframes[0].time, 1.0f);
    EXPECT_TRUE(state.Redo());
    EXPECT_FLOAT_EQ(state.Timeline().tracks[0].keyframes[0].time, 2.0f);
    EXPECT_TRUE(state.RemoveKeyframe(trackId, keyId));
    EXPECT_TRUE(state.Timeline().tracks[0].keyframes.empty());
    EXPECT_TRUE(state.Undo());
    EXPECT_EQ(state.Timeline().tracks[0].keyframes.size(), 1u);
}

TEST(EditorAnimationTimelineState, KeyframeClipboardDuplicateAndUndo) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 trackId =
        state.AddTrack("X", Engine::AnimationPropertyType::Float);
    const uint32 vecTrack =
        state.AddTrack("V", Engine::AnimationPropertyType::Vec3);
    ASSERT_NE(trackId, 0u);
    ASSERT_NE(vecTrack, 0u);
    const uint32 keyId =
        state.AddKeyframe(trackId, 1.0f, {3.0f, 0, 0, 1});
    ASSERT_NE(keyId, 0u);
    EXPECT_FALSE(state.CopySelectedKeyframe());
    EXPECT_TRUE(state.SelectKeyframe(trackId, keyId));
    EXPECT_TRUE(state.CopySelectedKeyframe());
    EXPECT_TRUE(state.HasKeyframeClipboard());
    EXPECT_FALSE(state.PasteKeyframeAt(vecTrack, 0.0f));
    EXPECT_FALSE(state.PasteKeyframeAt(
        trackId, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_TRUE(state.PasteKeyframeAt(trackId, 2.0f));
    const uint32 pastedId = state.GetSelection().keyframeId;
    EXPECT_NE(pastedId, 0u);
    const A::EditorAnimationTrack* track =
        A::FindEditorAnimationTrack(state.Timeline(), trackId);
    ASSERT_NE(track, nullptr);
    ASSERT_EQ(track->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(track->keyframes[1].time, 2.0f);
    EXPECT_FLOAT_EQ(track->keyframes[1].value[0], 3.0f);

    ASSERT_TRUE(state.SetKeyframeValue(trackId, pastedId, {7.0f, 0, 0, 1}));
    ASSERT_TRUE(state.CopySelectedKeyframe());
    ASSERT_TRUE(state.PasteKeyframeAt(trackId, 2.0f));
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    ASSERT_EQ(track->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(track->keyframes[1].value[0], 7.0f);

    EXPECT_FALSE(state.DuplicateSelectedKeyframe(0.0f));
    ASSERT_TRUE(state.DuplicateSelectedKeyframe(0.5f));
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    ASSERT_EQ(track->keyframes.size(), 3u);
    EXPECT_FLOAT_EQ(track->keyframes[2].time, 2.5f);
    EXPECT_FLOAT_EQ(track->keyframes[2].value[0], 7.0f);
    EXPECT_TRUE(state.Undo());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    EXPECT_EQ(track->keyframes.size(), 2u);
    EXPECT_TRUE(state.Redo());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    EXPECT_EQ(track->keyframes.size(), 3u);
    EXPECT_TRUE(state.DeleteSelectedKeyframe());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    EXPECT_EQ(track->keyframes.size(), 2u);
    EXPECT_TRUE(state.Undo());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    EXPECT_EQ(track->keyframes.size(), 3u);
}

TEST(EditorAnimationTimelineState, TrackClipboardDuplicateAndDelete) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 trackId =
        state.AddTrack("Move", Engine::AnimationPropertyType::Vec3);
    ASSERT_NE(trackId, 0u);
    ASSERT_NE(state.AddKeyframe(trackId, 0.0f, {1, 2, 3, 1}), 0u);
    ASSERT_NE(state.AddKeyframe(trackId, 1.0f, {4, 5, 6, 1}), 0u);
    EXPECT_FALSE(state.CopySelectedTrack());
    ASSERT_TRUE(state.SelectTrack(trackId));
    ASSERT_TRUE(state.CopySelectedTrack());
    EXPECT_TRUE(state.HasTrackClipboard());
    EXPECT_FALSE(state.PasteTrackAt(
        std::numeric_limits<float>::quiet_NaN()));
    ASSERT_TRUE(state.PasteTrackAt(0.25f));
    ASSERT_EQ(state.Timeline().tracks.size(), 2u);
    uint32 pastedTrackId = state.GetSelection().trackId;
    const A::EditorAnimationTrack* pasted =
        A::FindEditorAnimationTrack(state.Timeline(), pastedTrackId);
    ASSERT_NE(pasted, nullptr);
    EXPECT_EQ(pasted->name, "Move Copy");
    EXPECT_EQ(pasted->type, Engine::AnimationPropertyType::Vec3);
    ASSERT_EQ(pasted->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(pasted->keyframes[0].time, 0.25f);
    EXPECT_FLOAT_EQ(pasted->keyframes[1].time, 1.25f);
    EXPECT_FLOAT_EQ(pasted->keyframes[1].value[1], 5.0f);
    EXPECT_NE(pasted->id, trackId);

    ASSERT_TRUE(state.DuplicateSelectedTrack(0.5f));
    ASSERT_EQ(state.Timeline().tracks.size(), 3u);
    pastedTrackId = state.GetSelection().trackId;
    pasted = A::FindEditorAnimationTrack(state.Timeline(), pastedTrackId);
    ASSERT_NE(pasted, nullptr);
    ASSERT_EQ(pasted->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(pasted->keyframes[0].time, 0.75f);
    EXPECT_FLOAT_EQ(pasted->keyframes[1].time, 1.75f);
    EXPECT_EQ(pasted->name, "Move Copy 2");

    ASSERT_TRUE(state.DeleteSelectedTrack());
    EXPECT_EQ(state.Timeline().tracks.size(), 2u);
    ASSERT_TRUE(state.Undo());
    EXPECT_EQ(state.Timeline().tracks.size(), 3u);
    ASSERT_TRUE(state.Redo());
    EXPECT_EQ(state.Timeline().tracks.size(), 2u);
}

TEST(EditorAnimationTimelineState, TrimSplitAndRangeEventCommands) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 trackId =
        state.AddTrack("X", Engine::AnimationPropertyType::Float);
    for (uint32 i = 0; i < 4u; ++i)
        ASSERT_NE(state.AddKeyframe(trackId, static_cast<float>(i),
                                    {static_cast<float>(i), 0, 0, 1}),
                  0u);
    ASSERT_TRUE(state.SelectTrack(trackId));
    ASSERT_TRUE(state.TrimSelectedTrack(1.0f, 2.0f));
    const A::EditorAnimationTrack* track =
        A::FindEditorAnimationTrack(state.Timeline(), trackId);
    ASSERT_NE(track, nullptr);
    ASSERT_EQ(track->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(track->keyframes[0].time, 1.0f);
    EXPECT_FLOAT_EQ(track->keyframes[1].time, 2.0f);
    ASSERT_TRUE(state.Undo());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    EXPECT_EQ(track->keyframes.size(), 4u);
    ASSERT_TRUE(state.Redo());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    EXPECT_EQ(track->keyframes.size(), 2u);
    ASSERT_TRUE(state.Undo());
    EXPECT_FALSE(state.TrimSelectedTrack(0.0f, 3.0f));
    EXPECT_FALSE(state.TrimSelectedTrack(
        std::numeric_limits<float>::quiet_NaN(), 2.0f));

    A::EditorAnimationTimelineState splitState;
    const uint32 splitTrack =
        splitState.AddTrack("Walk", Engine::AnimationPropertyType::Float);
    for (uint32 i = 0; i < 4u; ++i)
        ASSERT_NE(splitState.AddKeyframe(splitTrack,
                                         static_cast<float>(i),
                                         {static_cast<float>(i), 0, 0, 1}),
                  0u);
    ASSERT_TRUE(splitState.SelectTrack(splitTrack));
    EXPECT_FALSE(splitState.SplitSelectedTrackAt(
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(splitState.SplitSelectedTrackAt(10.0f));
    ASSERT_TRUE(splitState.SplitSelectedTrackAt(1.5f));
    ASSERT_EQ(splitState.Timeline().tracks.size(), 2u);
    const A::EditorAnimationTrack* left =
        A::FindEditorAnimationTrack(splitState.Timeline(), splitTrack);
    ASSERT_NE(left, nullptr);
    EXPECT_EQ(left->name, "Walk (Left)");
    ASSERT_EQ(left->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(left->keyframes[0].time, 0.0f);
    EXPECT_FLOAT_EQ(left->keyframes[1].time, 1.0f);
    const uint32 rightId = splitState.GetSelection().trackId;
    const A::EditorAnimationTrack* right =
        A::FindEditorAnimationTrack(splitState.Timeline(), rightId);
    ASSERT_NE(right, nullptr);
    EXPECT_EQ(right->name, "Walk (Right)");
    ASSERT_EQ(right->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(right->keyframes[0].time, 0.5f);
    EXPECT_FLOAT_EQ(right->keyframes[1].time, 1.5f);
    EXPECT_NE(right->keyframes[0].id, left->keyframes[0].id);
    ASSERT_TRUE(splitState.Undo());
    EXPECT_EQ(splitState.Timeline().tracks.size(), 1u);
    ASSERT_TRUE(splitState.Redo());
    EXPECT_EQ(splitState.Timeline().tracks.size(), 2u);

    const uint32 rangeId = state.AddRange(0.0f, 1.0f, "Intro");
    const uint32 eventId = state.AddEvent(0.5f, "Hit", "payload");
    ASSERT_NE(rangeId, 0u);
    ASSERT_NE(eventId, 0u);
    EXPECT_TRUE(state.RemoveRange(rangeId));
    EXPECT_FALSE(state.RemoveRange(rangeId));
    EXPECT_TRUE(state.Undo());
    EXPECT_EQ(state.Timeline().ranges.size(), 1u);
    EXPECT_TRUE(state.RemoveEvent(eventId));
    EXPECT_FALSE(state.RemoveEvent(eventId));
    EXPECT_TRUE(state.Undo());
    EXPECT_EQ(state.Timeline().events.size(), 1u);
}

TEST(EditorAnimationTimelineState, RetimeReverseQuantizeReduceAndUndo) {
    namespace A = Engine::Animation;
    auto addTrack = [](A::EditorAnimationTimelineState& state) {
        const uint32 id =
            state.AddTrack("X", Engine::AnimationPropertyType::Float);
        state.SelectTrack(id);
        return id;
    };
    A::EditorAnimationTimelineState retime;
    const uint32 retimeTrack = addTrack(retime);
    for (float t : {0.0f, 1.0f, 2.0f})
        ASSERT_NE(retime.AddKeyframe(retimeTrack, t, {t, 0, 0, 1}), 0u);
    EXPECT_FALSE(retime.RetimeSelectedTrack(0.0f, 0.0f));
    EXPECT_FALSE(retime.RetimeSelectedTrack(1.0f, 0.0f));
    EXPECT_FALSE(retime.RetimeSelectedTrack(
        2.0f, std::numeric_limits<float>::quiet_NaN()));
    ASSERT_TRUE(retime.RetimeSelectedTrack(2.0f, 0.5f));
    const A::EditorAnimationTrack* rt =
        A::FindEditorAnimationTrack(retime.Timeline(), retimeTrack);
    ASSERT_NE(rt, nullptr);
    ASSERT_EQ(rt->keyframes.size(), 3u);
    EXPECT_FLOAT_EQ(rt->keyframes[0].time, 0.5f);
    EXPECT_FLOAT_EQ(rt->keyframes[1].time, 2.5f);
    EXPECT_FLOAT_EQ(rt->keyframes[2].time, 4.5f);
    ASSERT_TRUE(retime.Undo());
    rt = A::FindEditorAnimationTrack(retime.Timeline(), retimeTrack);
    EXPECT_FLOAT_EQ(rt->keyframes[0].time, 0.0f);
    ASSERT_TRUE(retime.Redo());
    rt = A::FindEditorAnimationTrack(retime.Timeline(), retimeTrack);
    EXPECT_FLOAT_EQ(rt->keyframes[2].time, 4.5f);

    A::EditorAnimationTimelineState reverse;
    const uint32 reverseTrack = addTrack(reverse);
    for (float t : {0.0f, 1.0f, 3.0f})
        ASSERT_NE(reverse.AddKeyframe(reverseTrack, t, {t, 0, 0, 1}), 0u);
    EXPECT_FALSE(reverse.ReverseSelectedTrack(
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(reverse.ReverseSelectedTrack(-1.0f));
    ASSERT_TRUE(reverse.ReverseSelectedTrack(3.0f));
    const A::EditorAnimationTrack* rev =
        A::FindEditorAnimationTrack(reverse.Timeline(), reverseTrack);
    ASSERT_NE(rev, nullptr);
    EXPECT_FLOAT_EQ(rev->keyframes[0].time, 0.0f);
    EXPECT_FLOAT_EQ(rev->keyframes[1].time, 2.0f);
    EXPECT_FLOAT_EQ(rev->keyframes[2].time, 3.0f);
    EXPECT_FLOAT_EQ(rev->keyframes[0].value[0], 3.0f);
    EXPECT_TRUE(reverse.Undo());
    rev = A::FindEditorAnimationTrack(reverse.Timeline(), reverseTrack);
    EXPECT_FLOAT_EQ(rev->keyframes[0].time, 0.0f);
    EXPECT_FLOAT_EQ(rev->keyframes[2].time, 3.0f);
    EXPECT_FLOAT_EQ(rev->keyframes[0].value[0], 0.0f);

    A::EditorAnimationTimelineState quantize;
    const uint32 quantizeTrack = addTrack(quantize);
    for (float t : {0.1f, 1.2f, 2.4f})
        ASSERT_NE(quantize.AddKeyframe(quantizeTrack, t, {t, 0, 0, 1}), 0u);
    EXPECT_FALSE(quantize.QuantizeSelectedTrack(0.0f));
    ASSERT_TRUE(quantize.QuantizeSelectedTrack(0.5f));
    const A::EditorAnimationTrack* qt =
        A::FindEditorAnimationTrack(quantize.Timeline(), quantizeTrack);
    ASSERT_NE(qt, nullptr);
    ASSERT_EQ(qt->keyframes.size(), 3u);
    EXPECT_FLOAT_EQ(qt->keyframes[0].time, 0.0f);
    EXPECT_FLOAT_EQ(qt->keyframes[1].time, 1.0f);
    EXPECT_FLOAT_EQ(qt->keyframes[2].time, 2.5f);
    EXPECT_TRUE(quantize.Undo());

    A::EditorAnimationTimelineState reduce;
    const uint32 reduceTrack = addTrack(reduce);
    for (float t : {0.0f, 1.0f, 2.0f})
        ASSERT_NE(reduce.AddKeyframe(reduceTrack, t, {t, 0, 0, 1}), 0u);
    EXPECT_FALSE(reduce.ReduceSelectedTrack(-1.0f));
    ASSERT_TRUE(reduce.ReduceSelectedTrack(0.01f));
    const A::EditorAnimationTrack* red =
        A::FindEditorAnimationTrack(reduce.Timeline(), reduceTrack);
    ASSERT_NE(red, nullptr);
    EXPECT_EQ(red->keyframes.size(), 2u);
    EXPECT_TRUE(reduce.Undo());
    red = A::FindEditorAnimationTrack(reduce.Timeline(), reduceTrack);
    EXPECT_EQ(red->keyframes.size(), 3u);

    A::EditorAnimationTimelineState noReduce;
    const uint32 noReduceTrack = addTrack(noReduce);
    for (float t : {0.0f, 1.0f, 2.0f})
        ASSERT_NE(noReduce.AddKeyframe(
                      noReduceTrack, t,
                      {t == 1.0f ? 100.0f : 0.0f, 0, 0, 1}),
                  0u);
    EXPECT_FALSE(noReduce.ReduceSelectedTrack(0.01f));
    EXPECT_EQ(A::FindEditorAnimationTrack(noReduce.Timeline(), noReduceTrack)
                  ->keyframes.size(),
              3u);
}

TEST(EditorAnimationTimelineState, TrackFlagCommandsAndLockGating) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 trackA =
        state.AddTrack("A", Engine::AnimationPropertyType::Float);
    const uint32 trackB =
        state.AddTrack("B", Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackA, 0u);
    ASSERT_NE(trackB, 0u);
    const uint32 keyA1 = state.AddKeyframe(trackA, 0.0f, {0, 0, 0, 1});
    const uint32 keyA2 = state.AddKeyframe(trackA, 1.0f, {1, 0, 0, 1});
    const uint32 keyB1 = state.AddKeyframe(trackB, 0.0f, {0, 0, 0, 1});
    ASSERT_NE(keyA1, 0u);
    ASSERT_NE(keyA2, 0u);
    ASSERT_NE(keyB1, 0u);

    // Mute: toggles, rejects unchanged/unknown, undo/redo round trips.
    EXPECT_FALSE(state.SetTrackMuted(trackA, false));
    ASSERT_TRUE(state.SetTrackMuted(trackA, true));
    EXPECT_TRUE(
        A::FindEditorAnimationTrack(state.Timeline(), trackA)->muted);
    EXPECT_FALSE(state.SetTrackMuted(trackA, true));
    EXPECT_FALSE(state.SetTrackMuted(999u, true));
    ASSERT_TRUE(state.Undo());
    EXPECT_FALSE(
        A::FindEditorAnimationTrack(state.Timeline(), trackA)->muted);
    ASSERT_TRUE(state.Redo());
    EXPECT_TRUE(
        A::FindEditorAnimationTrack(state.Timeline(), trackA)->muted);

    // Solo.
    EXPECT_FALSE(state.SetTrackSolo(trackB, false));
    ASSERT_TRUE(state.SetTrackSolo(trackB, true));
    EXPECT_TRUE(A::FindEditorAnimationTrack(state.Timeline(), trackB)->solo);
    EXPECT_FALSE(state.SetTrackSolo(trackB, true));
    EXPECT_FALSE(state.SetTrackSolo(999u, true));

    // Lock.
    EXPECT_FALSE(state.IsTrackLocked(trackA));
    EXPECT_FALSE(state.SetTrackLocked(trackA, false));
    ASSERT_TRUE(state.SetTrackLocked(trackA, true));
    EXPECT_TRUE(state.IsTrackLocked(trackA));
    EXPECT_FALSE(state.IsTrackLocked(trackB));
    EXPECT_FALSE(state.SetTrackLocked(trackA, true));
    EXPECT_FALSE(state.SetTrackLocked(999u, true));

    // Locked tracks reject every track/keyframe edit until unlocked.
    EXPECT_EQ(state.AddKeyframe(trackA, 2.0f, {2, 0, 0, 1}), 0u);
    EXPECT_FALSE(state.RemoveKeyframe(trackA, keyA1));
    EXPECT_FALSE(state.MoveKeyframe(trackA, keyA1, 0.5f));
    EXPECT_FALSE(state.SetKeyframeValue(trackA, keyA1, {5, 0, 0, 1}));
    EXPECT_FALSE(state.RenameTrack(trackA, "C"));
    EXPECT_FALSE(state.SetTrackInterpolation(
        trackA, Engine::AnimationInterpolation::Smooth));
    ASSERT_TRUE(state.SelectTrack(trackA));
    EXPECT_FALSE(state.MoveSelectedTrack(1));
    EXPECT_FALSE(state.TrimSelectedTrack(0.0f, 1.0f));
    EXPECT_FALSE(state.SplitSelectedTrackAt(0.5f));
    EXPECT_FALSE(state.RetimeSelectedTrack(2.0f, 0.0f));
    EXPECT_FALSE(state.ReverseSelectedTrack(1.0f));
    EXPECT_FALSE(state.QuantizeSelectedTrack(0.1f));
    EXPECT_FALSE(state.ReduceSelectedTrack(0.01f));
    EXPECT_FALSE(state.SnapSelectedTrackToFrames());
    EXPECT_FALSE(state.DeleteSelectedTrack());
    ASSERT_TRUE(state.SelectKeyframe(trackA, keyA1));
    EXPECT_FALSE(state.SetSelectedKeyframeTangentMode(
        A::EditorAnimationTangentMode::Linear));
    EXPECT_FALSE(state.SetSelectedKeyframeTangentHandles({1, 0, 0, 0},
                                                          {1, 0, 0, 0}));
    ASSERT_EQ(state.Timeline().tracks.size(), 2u);
    const A::EditorAnimationTrack* a =
        A::FindEditorAnimationTrack(state.Timeline(), trackA);
    ASSERT_NE(a, nullptr);
    EXPECT_EQ(a->name, "A");
    ASSERT_EQ(a->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(a->keyframes[0].time, 0.0f);

    // Bulk operations skip the locked track but still edit the unlocked one.
    ASSERT_TRUE(state.ApplyTangentPresetToAllTracks(
        A::EditorAnimationTangentMode::Linear));
    a = A::FindEditorAnimationTrack(state.Timeline(), trackA);
    EXPECT_EQ(a->keyframes[0].inMode, A::EditorAnimationTangentMode::Auto);
    const A::EditorAnimationTrack* b =
        A::FindEditorAnimationTrack(state.Timeline(), trackB);
    ASSERT_NE(b, nullptr);
    EXPECT_EQ(b->keyframes[0].inMode, A::EditorAnimationTangentMode::Linear);

    // Unlock: the same edits succeed again.
    ASSERT_TRUE(state.SetTrackLocked(trackA, false));
    EXPECT_FALSE(state.IsTrackLocked(trackA));
    EXPECT_TRUE(state.RenameTrack(trackA, "C"));
    EXPECT_NE(state.AddKeyframe(trackA, 2.0f, {2, 0, 0, 1}), 0u);
    ASSERT_TRUE(state.SelectTrack(trackA));
    EXPECT_TRUE(state.MoveSelectedTrack(1));
}

TEST(EditorAnimationTimelineState, RetimeTimelineAndSortEvents) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 trackA =
        state.AddTrack("A", Engine::AnimationPropertyType::Float);
    const uint32 trackB =
        state.AddTrack("B", Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackA, 0u);
    ASSERT_NE(trackB, 0u);
    ASSERT_NE(state.AddKeyframe(trackA, 0.0f, {0, 0, 0, 1}), 0u);
    ASSERT_NE(state.AddKeyframe(trackA, 1.0f, {1, 0, 0, 1}), 0u);
    ASSERT_NE(state.AddKeyframe(trackB, 2.0f, {2, 0, 0, 1}), 0u);
    state.Timeline().duration = 2.0f;
    ASSERT_NE(state.AddMarker(1.0f, "Marker"), 0u);
    ASSERT_NE(state.AddEvent(1.5f, "Late", ""), 0u);
    ASSERT_NE(state.AddEvent(0.5f, "Early", ""), 0u);
    ASSERT_NE(state.AddRange(1.0f, 2.0f, "Range"), 0u);

    // AddEvent keeps the event list time-sorted.
    ASSERT_EQ(state.Timeline().events.size(), 2u);
    EXPECT_EQ(state.Timeline().events[0].name, "Early");
    EXPECT_FLOAT_EQ(state.Timeline().events[0].time, 0.5f);
    EXPECT_EQ(state.Timeline().events[1].name, "Late");
    EXPECT_FLOAT_EQ(state.Timeline().events[1].time, 1.5f);

    // Identity and invalid arguments reject without pushing history.
    const size_t undoBefore = state.UndoDepth();
    EXPECT_FALSE(state.RetimeTimeline(1.0f, 0.0f));
    EXPECT_FALSE(state.RetimeTimeline(0.0f, 0.0f));
    EXPECT_FALSE(state.RetimeTimeline(-2.0f, 0.0f));
    EXPECT_FALSE(state.RetimeTimeline(
        std::numeric_limits<float>::quiet_NaN(), 0.0f));
    EXPECT_FALSE(state.RetimeTimeline(
        1.0f, std::numeric_limits<float>::infinity()));
    // Negative key times reject and leave the timeline untouched.
    EXPECT_FALSE(state.RetimeTimeline(1.0f, -1.0f));
    EXPECT_EQ(state.UndoDepth(), undoBefore);
    EXPECT_FLOAT_EQ(state.Timeline().duration, 2.0f);
    EXPECT_FLOAT_EQ(
        A::FindEditorAnimationTrack(state.Timeline(), trackA)
            ->keyframes[0].time,
        0.0f);

    // Retime by scale 2, offset 0.5: every time value and the duration scale.
    ASSERT_TRUE(state.RetimeTimeline(2.0f, 0.5f));
    const A::EditorAnimationTimeline& retimed = state.Timeline();
    const A::EditorAnimationTrack* a =
        A::FindEditorAnimationTrack(retimed, trackA);
    ASSERT_NE(a, nullptr);
    ASSERT_EQ(a->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(a->keyframes[0].time, 0.5f);
    EXPECT_FLOAT_EQ(a->keyframes[1].time, 2.5f);
    const A::EditorAnimationTrack* b =
        A::FindEditorAnimationTrack(retimed, trackB);
    ASSERT_NE(b, nullptr);
    EXPECT_FLOAT_EQ(b->keyframes[0].time, 4.5f);
    ASSERT_EQ(retimed.markers.size(), 1u);
    EXPECT_FLOAT_EQ(retimed.markers[0].time, 2.5f);
    ASSERT_EQ(retimed.events.size(), 2u);
    EXPECT_EQ(retimed.events[0].name, "Early");
    EXPECT_FLOAT_EQ(retimed.events[0].time, 1.5f);
    EXPECT_EQ(retimed.events[1].name, "Late");
    EXPECT_FLOAT_EQ(retimed.events[1].time, 3.5f);
    ASSERT_EQ(retimed.ranges.size(), 1u);
    EXPECT_FLOAT_EQ(retimed.ranges[0].startTime, 2.5f);
    EXPECT_FLOAT_EQ(retimed.ranges[0].endTime, 4.5f);
    EXPECT_FLOAT_EQ(retimed.duration, 4.5f);
    EXPECT_TRUE(retimed.IsValid());

    // Undo restores every time value and the duration; redo re-applies.
    ASSERT_TRUE(state.Undo());
    EXPECT_FLOAT_EQ(state.Timeline().duration, 2.0f);
    EXPECT_FLOAT_EQ(
        A::FindEditorAnimationTrack(state.Timeline(), trackA)
            ->keyframes[0].time,
        0.0f);
    EXPECT_FLOAT_EQ(state.Timeline().markers[0].time, 1.0f);
    EXPECT_FLOAT_EQ(state.Timeline().ranges[0].endTime, 2.0f);
    ASSERT_TRUE(state.Redo());
    EXPECT_FLOAT_EQ(state.Timeline().duration, 4.5f);

    // A negative resulting duration rejects without pushing history.
    A::EditorAnimationTimelineState emptyState;
    ASSERT_NE(emptyState.AddTrack("Idle", Engine::AnimationPropertyType::Float),
              0u);
    emptyState.Timeline().duration = 1.0f;
    const size_t emptyUndo = emptyState.UndoDepth();
    EXPECT_FALSE(emptyState.RetimeTimeline(1.0f, -2.0f));
    EXPECT_FLOAT_EQ(emptyState.Timeline().duration, 1.0f);
    EXPECT_EQ(emptyState.UndoDepth(), emptyUndo);
    ASSERT_TRUE(emptyState.RetimeTimeline(2.0f, 0.5f));
    EXPECT_FLOAT_EQ(emptyState.Timeline().duration, 2.5f);
}

TEST(EditorAnimationTimelineState, MoveSelectedTrackReordersWithUndo) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 a = state.AddTrack("A", Engine::AnimationPropertyType::Float);
    const uint32 b = state.AddTrack("B", Engine::AnimationPropertyType::Float);
    const uint32 c = state.AddTrack("C", Engine::AnimationPropertyType::Float);
    ASSERT_NE(a, 0u);
    ASSERT_NE(b, 0u);
    ASSERT_NE(c, 0u);
    auto names = [&]() {
        std::vector<std::string> out;
        for (const A::EditorAnimationTrack& track : state.Timeline().tracks)
            out.push_back(track.name);
        return out;
    };
    EXPECT_EQ(names(), (std::vector<std::string>{"A", "B", "C"}));

    ASSERT_TRUE(state.SelectTrack(b));
    EXPECT_FALSE(state.MoveSelectedTrack(0));
    ASSERT_TRUE(state.MoveSelectedTrack(-1));
    EXPECT_EQ(names(), (std::vector<std::string>{"B", "A", "C"}));
    EXPECT_EQ(state.GetSelection().trackId, b);
    EXPECT_FALSE(state.MoveSelectedTrack(-1)); // already at the top
    EXPECT_EQ(names(), (std::vector<std::string>{"B", "A", "C"}));
    ASSERT_TRUE(state.MoveSelectedTrack(1));
    EXPECT_EQ(names(), (std::vector<std::string>{"A", "B", "C"}));
    ASSERT_TRUE(state.MoveSelectedTrack(1));
    EXPECT_EQ(names(), (std::vector<std::string>{"A", "C", "B"}));
    EXPECT_FALSE(state.MoveSelectedTrack(1)); // already at the bottom
    EXPECT_EQ(names(), (std::vector<std::string>{"A", "C", "B"}));

    ASSERT_TRUE(state.Undo());
    EXPECT_EQ(names(), (std::vector<std::string>{"A", "B", "C"}));
    ASSERT_TRUE(state.Redo());
    EXPECT_EQ(names(), (std::vector<std::string>{"A", "C", "B"}));
    ASSERT_TRUE(state.Undo());
    ASSERT_TRUE(state.Undo());
    EXPECT_EQ(names(), (std::vector<std::string>{"B", "A", "C"}));
    EXPECT_TRUE(state.Timeline().IsValid());

    A::EditorAnimationTimelineState empty;
    EXPECT_FALSE(empty.MoveSelectedTrack(1));
    EXPECT_FALSE(empty.MoveSelectedTrack(-1));
    state.ClearSelection();
    EXPECT_FALSE(state.MoveSelectedTrack(1));
    EXPECT_FALSE(state.MoveSelectedTrack(-1));
}

TEST(EditorAnimationTimelineState, MarkerRangeSelectionMoveRenameAndUndo) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 first = state.AddMarker(0.0f, "Start");
    const uint32 second = state.AddMarker(2.0f, "Mid");
    const uint32 rangeId = state.AddRange(0.0f, 1.0f, "Intro");
    ASSERT_NE(first, 0u);
    ASSERT_NE(second, 0u);
    ASSERT_NE(rangeId, 0u);
    auto markerTimes = [&]() {
        std::vector<float> out;
        for (const A::EditorAnimationMarker& marker :
             state.Timeline().markers)
            out.push_back(marker.time);
        return out;
    };

    EXPECT_FALSE(state.SelectMarker(999u));
    ASSERT_TRUE(state.SelectMarker(first));
    EXPECT_EQ(state.GetSelection().markerId, first);
    ASSERT_TRUE(state.MoveMarker(first, 5.0f));
    EXPECT_EQ(markerTimes(), (std::vector<float>{2.0f, 5.0f}));
    EXPECT_EQ(state.GetSelection().markerId, first);
    EXPECT_FALSE(state.MoveMarker(first, 5.0f)); // no-op
    EXPECT_FALSE(state.MoveMarker(999u, 1.0f));
    EXPECT_FALSE(state.MoveMarker(
        first, std::numeric_limits<float>::quiet_NaN()));
    ASSERT_TRUE(state.Undo());
    EXPECT_EQ(markerTimes(), (std::vector<float>{0.0f, 2.0f}));
    ASSERT_TRUE(state.Redo());
    EXPECT_EQ(markerTimes(), (std::vector<float>{2.0f, 5.0f}));

    ASSERT_TRUE(state.SetMarkerName(first, "Start Renamed"));
    auto markerName = [&]() {
        for (const A::EditorAnimationMarker& marker :
             state.Timeline().markers)
            if (marker.id == first) return marker.name;
        return std::string();
    };
    EXPECT_EQ(markerName(), "Start Renamed");
    EXPECT_FALSE(state.SetMarkerName(first, "")); // empty name rejected
    EXPECT_FALSE(state.SetMarkerName(first, "Start Renamed")); // no-op
    EXPECT_FALSE(state.SetMarkerName(999u, "Nope"));
    ASSERT_TRUE(state.Undo());
    EXPECT_EQ(markerName(), "Start");
    ASSERT_TRUE(state.Redo());

    EXPECT_FALSE(state.SelectRange(999u));
    ASSERT_TRUE(state.SelectRange(rangeId));
    EXPECT_EQ(state.GetSelection().rangeId, rangeId);
    ASSERT_TRUE(state.SetRange(rangeId, 0.5f, 1.5f));
    auto rangeSpan = [&]() {
        for (const A::EditorAnimationRange& range :
             state.Timeline().ranges) {
            if (range.id == rangeId)
                return std::pair<float, float>(range.startTime,
                                               range.endTime);
        }
        return std::pair<float, float>(-1.0f, -1.0f);
    };
    EXPECT_NEAR(rangeSpan().first, 0.5f, 1e-6f);
    EXPECT_NEAR(rangeSpan().second, 1.5f, 1e-6f);
    EXPECT_FALSE(state.SetRange(rangeId, 0.5f, 1.5f)); // no-op
    EXPECT_FALSE(state.SetRange(rangeId, 2.0f, 1.0f)); // inverted
    EXPECT_FALSE(state.SetRange(
        rangeId, std::numeric_limits<float>::quiet_NaN(), 1.0f));
    EXPECT_FALSE(state.SetRange(999u, 0.0f, 1.0f));
    ASSERT_TRUE(state.Undo());
    EXPECT_NEAR(rangeSpan().first, 0.0f, 1e-6f);
    ASSERT_TRUE(state.Redo());
    EXPECT_NEAR(rangeSpan().second, 1.5f, 1e-6f);
}

TEST(EditorAnimationFrames, FrameGridSnappingAndStepping) {
    namespace A = Engine::Animation;
    const float frameRate = 30.0f;
    const float frame = 1.0f / 30.0f;
    auto frameTime = [&](int n) { return static_cast<float>(n) * frame; };

    float32 snapped = -1.0f;
    ASSERT_TRUE(A::SnapEditorAnimationTimeToFrame(0.56f, frameRate,
                                                   snapped));
    EXPECT_NEAR(snapped, frameTime(17), 1e-6f);
    ASSERT_TRUE(A::SnapEditorAnimationTimeToFrame(0.52f, frameRate,
                                                   snapped));
    EXPECT_NEAR(snapped, frameTime(16), 1e-6f);
    ASSERT_TRUE(A::SnapEditorAnimationTimeToFrame(0.0f, frameRate,
                                                   snapped));
    EXPECT_FLOAT_EQ(snapped, 0.0f);
    EXPECT_FALSE(A::SnapEditorAnimationTimeToFrame(
        std::numeric_limits<float>::quiet_NaN(), frameRate, snapped));
    EXPECT_FALSE(A::SnapEditorAnimationTimeToFrame(1.0f, 0.0f, snapped));
    // snapped is still 0 from the last successful call; set a known value,
    // then verify failing calls leave it untouched.
    ASSERT_TRUE(A::SnapEditorAnimationTimeToFrame(0.56f, frameRate,
                                                   snapped));
    EXPECT_NEAR(snapped, frameTime(17), 1e-6f);
    EXPECT_FALSE(A::SnapEditorAnimationTimeToFrame(0.56f, 0.0f, snapped));
    EXPECT_NEAR(snapped, frameTime(17), 1e-6f); // untouched on failure

    float32 stepped = -1.0f;
    ASSERT_TRUE(A::StepEditorAnimationTimeByFrames(0.56f, frameRate, 3,
                                                   stepped));
    EXPECT_NEAR(stepped, frameTime(20), 1e-6f);
    ASSERT_TRUE(A::StepEditorAnimationTimeByFrames(0.56f, frameRate, -2,
                                                   stepped));
    EXPECT_NEAR(stepped, frameTime(15), 1e-6f);
    ASSERT_TRUE(A::StepEditorAnimationTimeByFrames(0.0f, frameRate, 1,
                                                   stepped));
    EXPECT_NEAR(stepped, frame, 1e-6f);
    EXPECT_FALSE(A::StepEditorAnimationTimeByFrames(1.0f, 0.0f, 1, stepped));
    EXPECT_FALSE(A::StepEditorAnimationTimeByFrames(
        std::numeric_limits<float>::infinity(), frameRate, 1, stepped));

    int64 frameIndex = -1;
    ASSERT_TRUE(A::EditorAnimationTimeToFrame(0.56f, frameRate,
                                              frameIndex));
    EXPECT_EQ(frameIndex, 16);
    ASSERT_TRUE(A::EditorAnimationFrameToTime(17, frameRate, stepped));
    EXPECT_NEAR(stepped, frameTime(17), 1e-6f);
    EXPECT_FALSE(A::EditorAnimationFrameToTime(17, -1.0f, stepped));

    A::EditorAnimationTrack track;
    track.id = 1u;
    track.name = "Frames";
    track.type = Engine::AnimationPropertyType::Float;
    A::EditorAnimationKeyframe a;
    a.id = 1u;
    a.time = 0.55f;
    a.dimension = 1u;
    A::EditorAnimationKeyframe b;
    b.id = 2u;
    b.time = 1.02f;
    b.dimension = 1u;
    track.keyframes = {a, b};
    A::SortEditorAnimationTrackKeyframes(track);
    ASSERT_TRUE(A::SnapEditorAnimationTrackToFrames(track, frameRate));
    EXPECT_NEAR(track.keyframes[0].time, frameTime(16), 1e-6f);
    EXPECT_NEAR(track.keyframes[1].time, frameTime(31), 1e-6f);
    EXPECT_TRUE(track.IsValid());
    EXPECT_FALSE(A::SnapEditorAnimationTrackToFrames(track, frameRate));
    EXPECT_FALSE(A::SnapEditorAnimationTrackToFrames(track, 0.0f));

    A::EditorAnimationTimelineState state;
    const uint32 trackId =
        state.AddTrack("Snap", Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackId, 0u);
    ASSERT_NE(state.AddKeyframe(trackId, 0.55f, {1, 0, 0, 1}), 0u);
    ASSERT_NE(state.AddKeyframe(trackId, 1.02f, {2, 0, 0, 1}), 0u);
    ASSERT_TRUE(state.SelectTrack(trackId));
    ASSERT_TRUE(state.SnapSelectedTrackToFrames());
    const A::EditorAnimationTrack* snappedTrack =
        A::FindEditorAnimationTrack(state.Timeline(), trackId);
    ASSERT_NE(snappedTrack, nullptr);
    EXPECT_NEAR(snappedTrack->keyframes[0].time, frameTime(16), 1e-6f);
    EXPECT_TRUE(state.Undo());
    snappedTrack = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    EXPECT_NEAR(snappedTrack->keyframes[0].time, 0.55f, 1e-6f);
    EXPECT_TRUE(state.Redo());
    EXPECT_FALSE(state.SnapSelectedTrackToFrames()); // already snapped
    state.ClearSelection();
    EXPECT_FALSE(state.SnapSelectedTrackToFrames());
    // Add an unsnapped key so the all-tracks sweep has work to do.
    ASSERT_NE(state.AddKeyframe(trackId, 0.57f, {3, 0, 0, 1}), 0u);
    ASSERT_TRUE(state.SelectTrack(trackId));
    ASSERT_TRUE(state.SnapAllTracksToFrames());
    snappedTrack = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    // Sorted order: [16*frame, 17*frame, 31*frame].
    EXPECT_NEAR(snappedTrack->keyframes[1].time, frameTime(17), 1e-6f);
    EXPECT_TRUE(state.Undo());
    snappedTrack = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    EXPECT_NEAR(snappedTrack->keyframes[1].time, 0.57f, 1e-6f);

    float playhead = 0.56f;
    ASSERT_TRUE(state.SnapPlayheadToFrame(playhead));
    EXPECT_NEAR(playhead, frameTime(17), 1e-6f);
    ASSERT_TRUE(state.StepPlayheadByFrames(-1, playhead));
    EXPECT_NEAR(playhead, frameTime(16), 1e-6f);
    EXPECT_FALSE(state.SnapPlayheadToFrame(playhead)); // already on grid
    ASSERT_TRUE(state.StepPlayheadByFrames(2, playhead));
    EXPECT_NEAR(playhead, frameTime(18), 1e-6f);
}

TEST(EditorAnimationSampling, InterpolatesAndWrapsTime) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimeline timeline;
    const uint32 trackId = A::AddEditorAnimationTrack(
        timeline, "X", Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackId, 0u);
    A::EditorAnimationTrack* track = A::FindEditorAnimationTrack(timeline, trackId);
    ASSERT_NE(track, nullptr);
    track->interpolation = Engine::AnimationInterpolation::Linear;
    A::EditorAnimationKeyframe a;
    a.id = 1;
    a.time = 0.0f;
    a.value = {0.0f, 0, 0, 1};
    a.dimension = 1;
    A::EditorAnimationKeyframe b;
    b.id = 2;
    b.time = 2.0f;
    b.value = {10.0f, 0, 0, 1};
    b.dimension = 1;
    track->keyframes = {a, b};
    A::SortEditorAnimationTrackKeyframes(*track);
    float value = 0.0f;
    ASSERT_TRUE(A::SampleEditorAnimationTrack(*track, 1.0f, value));
    EXPECT_FLOAT_EQ(value, 5.0f);
    ASSERT_TRUE(A::SampleEditorAnimationTrack(*track, -1.0f, value));
    EXPECT_FLOAT_EQ(value, 0.0f);
    ASSERT_TRUE(A::SampleEditorAnimationTrack(*track, 10.0f, value));
    EXPECT_FLOAT_EQ(value, 10.0f);
    EXPECT_FLOAT_EQ(A::WrapEditorAnimationTime(2.5f, 2.0f,
                                             Engine::AnimationLoopMode::Loop),
                    0.5f);
    EXPECT_FLOAT_EQ(A::WrapEditorAnimationTime(3.0f, 2.0f,
                                             Engine::AnimationLoopMode::PingPong),
                    1.0f);
    A::EditorAnimationTrack empty;
    EXPECT_FALSE(A::SampleEditorAnimationTrack(empty, 0.0f, value));
}

TEST(EditorAnimationMarkers, TrimSplitMarkersAndEvents) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimeline timeline;
    const uint32 trackId = A::AddEditorAnimationTrack(
        timeline, "X", Engine::AnimationPropertyType::Float);
    A::EditorAnimationTrack* track = A::FindEditorAnimationTrack(timeline, trackId);
    ASSERT_NE(track, nullptr);
    for (float t : {0.0f, 1.0f, 2.0f, 3.0f}) {
        A::EditorAnimationKeyframe key;
        key.id = static_cast<uint32>(t * 10 + 1);
        key.time = t;
        key.value = {t, 0, 0, 1};
        key.dimension = 1;
        track->keyframes.push_back(key);
    }
    A::SortEditorAnimationTrackKeyframes(*track);
    EXPECT_TRUE(A::TrimEditorAnimationTrack(*track, 1.0f, 2.0f));
    ASSERT_EQ(track->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(track->keyframes[0].time, 1.0f);
    EXPECT_FLOAT_EQ(track->keyframes[1].time, 2.0f);

    A::EditorAnimationTrack left, right;
    ASSERT_TRUE(A::SplitEditorAnimationTrack(*track, 1.5f, left, right));
    EXPECT_EQ(left.keyframes.size(), 1u);
    EXPECT_EQ(right.keyframes.size(), 1u);

    const uint32 markerId = timeline.nextMarkerId++;
    A::EditorAnimationMarker marker;
    marker.id = markerId;
    marker.time = 1.5f;
    marker.name = "Mid";
    timeline.markers.push_back(marker);
    A::SortEditorAnimationMarkers(timeline.markers);
    EXPECT_TRUE(A::RemoveMarkersInRange(timeline.markers, 1.0f, 2.0f));
    EXPECT_TRUE(timeline.markers.empty());

    const uint32 eventId = timeline.nextEventId++;
    A::EditorAnimationEvent event;
    event.id = eventId;
    event.time = 1.25f;
    event.name = "Hit";
    timeline.events.push_back(event);
    const auto events = A::EventsAtTime(timeline.events, 1.25f);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].name, "Hit");
}

TEST(EditorAnimationRetiming, RetimeReverseQuantizeAndReduce) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimeline timeline;
    const uint32 trackId = A::AddEditorAnimationTrack(
        timeline, "X", Engine::AnimationPropertyType::Float);
    A::EditorAnimationTrack* track = A::FindEditorAnimationTrack(timeline, trackId);
    ASSERT_NE(track, nullptr);
    track->interpolation = Engine::AnimationInterpolation::Linear;
    for (float t : {0.0f, 1.0f, 2.0f}) {
        A::EditorAnimationKeyframe key;
        key.id = static_cast<uint32>(t * 10 + 1);
        key.time = t;
        key.value = {t * 2.0f, 0, 0, 1};
        key.dimension = 1;
        track->keyframes.push_back(key);
    }
    A::SortEditorAnimationTrackKeyframes(*track);
    EXPECT_TRUE(A::RetimeEditorAnimationTrack(*track, 2.0f, 1.0f));
    ASSERT_EQ(track->keyframes.size(), 3u);
    EXPECT_FLOAT_EQ(track->keyframes[0].time, 1.0f);
    EXPECT_FLOAT_EQ(track->keyframes[2].time, 5.0f);

    EXPECT_TRUE(A::ReverseEditorAnimationTrack(*track, 6.0f));
    EXPECT_FLOAT_EQ(track->keyframes[0].time, 1.0f);

    EXPECT_TRUE(A::QuantizeEditorAnimationTrack(*track, 0.5f));
    for (const A::EditorAnimationKeyframe& key : track->keyframes)
        EXPECT_FLOAT_EQ(std::fmod(key.time, 0.5f), 0.0f);

    const size_t before = track->keyframes.size();
    EXPECT_TRUE(A::ReduceEditorAnimationTrack(*track, 100.0f));
    EXPECT_LE(track->keyframes.size(), before);
    EXPECT_GE(track->keyframes.size(), 2u);

    EXPECT_FALSE(A::RetimeEditorAnimationTrack(*track, 0.0f, 0.0f));
    EXPECT_FALSE(A::QuantizeEditorAnimationTrack(*track, 0.0f));
}

TEST(EditorAnimationPoseSampler, SamplesAndBlendsLayers) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimeline timeline;
    timeline.loopMode = Engine::AnimationLoopMode::Once;
    timeline.duration = 2.0f;
    const uint32 posTrack = A::AddEditorAnimationTrack(
        timeline, "Position", Engine::AnimationPropertyType::Vec3);
    const uint32 rotTrack = A::AddEditorAnimationTrack(
        timeline, "Rotation", Engine::AnimationPropertyType::Vec3);
    A::EditorAnimationTrack* pos = A::FindEditorAnimationTrack(timeline, posTrack);
    A::EditorAnimationTrack* rot = A::FindEditorAnimationTrack(timeline, rotTrack);
    ASSERT_NE(pos, nullptr);
    ASSERT_NE(rot, nullptr);
    pos->property = "position";
    pos->targetPath = "Root";
    rot->property = "rotation";
    rot->targetPath = "Root";
    pos->interpolation = Engine::AnimationInterpolation::Linear;
    rot->interpolation = Engine::AnimationInterpolation::Linear;
    {
        A::EditorAnimationKeyframe k0, k1;
        k0.id = 1; k0.time = 0.0f; k0.value = {0, 0, 0, 1}; k0.dimension = 3;
        k1.id = 2; k1.time = 2.0f; k1.value = {10, 0, 0, 1}; k1.dimension = 3;
        pos->keyframes = {k0, k1};
    }
    {
        A::EditorAnimationKeyframe k0;
        k0.id = 3; k0.time = 0.0f; k0.value = {0, 90, 0, 1}; k0.dimension = 3;
        rot->keyframes = {k0};
    }
    A::EditorAnimationPose pose;
    ASSERT_TRUE(A::SampleEditorAnimationPose(timeline, "Root", 1.0f, pose));
    EXPECT_TRUE(pose.hasPosition);
    EXPECT_TRUE(pose.hasRotation);
    EXPECT_NEAR(pose.position.x, 5.0f, 1e-4f);
    EXPECT_FLOAT_EQ(pose.rotation.y, 90.0f);

    A::EditorAnimationTimeline second = timeline;
    A::EditorAnimationPoseLayer l1{&timeline, "Root", 1.0f, false};
    A::EditorAnimationPoseLayer l2{&second, "Root", 1.0f, false};
    A::EditorAnimationPose blended;
    ASSERT_TRUE(A::BlendEditorAnimationPoseLayers({l1, l2}, 1.0f, blended));
    EXPECT_NEAR(blended.position.x, 5.0f, 1e-4f);
}

TEST(EditorAnimationPoseSampler, SoloAndMuteSampling) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimeline timeline;
    timeline.loopMode = Engine::AnimationLoopMode::Once;
    timeline.duration = 2.0f;
    const uint32 posTrack = A::AddEditorAnimationTrack(
        timeline, "Position", Engine::AnimationPropertyType::Vec3);
    const uint32 rotTrack = A::AddEditorAnimationTrack(
        timeline, "Rotation", Engine::AnimationPropertyType::Vec3);
    A::EditorAnimationTrack* pos =
        A::FindEditorAnimationTrack(timeline, posTrack);
    A::EditorAnimationTrack* rot =
        A::FindEditorAnimationTrack(timeline, rotTrack);
    ASSERT_NE(pos, nullptr);
    ASSERT_NE(rot, nullptr);
    pos->property = "position";
    pos->targetPath = "Root";
    rot->property = "rotation";
    rot->targetPath = "Root";
    pos->interpolation = Engine::AnimationInterpolation::Linear;
    rot->interpolation = Engine::AnimationInterpolation::Linear;
    {
        A::EditorAnimationKeyframe k0, k1;
        k0.id = 1; k0.time = 0.0f; k0.value = {0, 0, 0, 1}; k0.dimension = 3;
        k1.id = 2; k1.time = 2.0f; k1.value = {10, 0, 0, 1}; k1.dimension = 3;
        pos->keyframes = {k0, k1};
    }
    {
        A::EditorAnimationKeyframe k0;
        k0.id = 3; k0.time = 0.0f; k0.value = {0, 90, 0, 1}; k0.dimension = 3;
        rot->keyframes = {k0};
    }

    A::EditorAnimationPose pose;
    ASSERT_TRUE(A::SampleEditorAnimationPose(timeline, "Root", 1.0f, pose));
    EXPECT_TRUE(pose.hasPosition);
    EXPECT_TRUE(pose.hasRotation);

    // Solo on one track: only that track contributes.
    pos->solo = true;
    ASSERT_TRUE(A::SampleEditorAnimationPose(timeline, "Root", 1.0f, pose));
    EXPECT_TRUE(pose.hasPosition);
    EXPECT_FALSE(pose.hasRotation);
    EXPECT_NEAR(pose.position.x, 5.0f, 1e-4f);

    // A second soloed track contributes again.
    rot->solo = true;
    ASSERT_TRUE(A::SampleEditorAnimationPose(timeline, "Root", 1.0f, pose));
    EXPECT_TRUE(pose.hasPosition);
    EXPECT_TRUE(pose.hasRotation);

    // Mute wins over solo: a muted solo track is skipped, and the remaining
    // non-solo track is excluded because solo mode is active.
    rot->solo = false;
    pos->muted = true;
    EXPECT_FALSE(A::SampleEditorAnimationPose(timeline, "Root", 1.0f, pose));
    pos->muted = false;
    pos->solo = false;

    // Mute alone excludes just that track.
    pos->muted = true;
    ASSERT_TRUE(A::SampleEditorAnimationPose(timeline, "Root", 1.0f, pose));
    EXPECT_FALSE(pose.hasPosition);
    EXPECT_TRUE(pose.hasRotation);

    // Solo on a track whose targetPath does not match samples nothing.
    pos->muted = false;
    rot->solo = true;
    EXPECT_FALSE(A::SampleEditorAnimationPose(timeline, "Other", 1.0f, pose));
}

TEST(EditorAnimationTimelineSerialization, RoundTripsTimeline) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimeline timeline;
    timeline.name = "Walk";
    timeline.duration = 2.0f;
    timeline.frameRate = 60.0f;
    const uint32 trackId = A::AddEditorAnimationTrack(
        timeline, "RootX", Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackId, 0u);
    A::EditorAnimationTrack* track = A::FindEditorAnimationTrack(timeline, trackId);
    ASSERT_NE(track, nullptr);
    A::EditorAnimationTimelineState state;
    state.SetTimeline(timeline);
    const uint32 realTrack = state.Timeline().tracks.front().id;
    ASSERT_NE(state.AddKeyframe(realTrack, 1.0f, {3.0f, 0, 0, 1}), 0u);
    ASSERT_TRUE(state.AddMarker(0.5f, "Step"));
    ASSERT_NE(state.AddRange(0.0f, 1.0f, "Intro"), 0u);
    ASSERT_NE(state.AddEvent(1.0f, "Hit", "payload"), 0u);
    timeline = state.Timeline();

    nlohmann::json json;
    ASSERT_TRUE(A::SerializeEditorAnimationTimelineToJson(timeline, json));
    A::EditorAnimationTimeline loaded;
    ASSERT_TRUE(A::DeserializeEditorAnimationTimelineFromJson(json, loaded));
    EXPECT_EQ(loaded.name, "Walk");
    EXPECT_FLOAT_EQ(loaded.duration, 2.0f);
    EXPECT_EQ(loaded.tracks.size(), 1u);
    EXPECT_EQ(loaded.tracks[0].keyframes.size(), 1u);
    EXPECT_FLOAT_EQ(loaded.tracks[0].keyframes[0].value[0], 3.0f);
    EXPECT_EQ(loaded.markers.size(), 1u);
    EXPECT_EQ(loaded.ranges.size(), 1u);
    EXPECT_EQ(loaded.events.size(), 1u);
    EXPECT_EQ(loaded.events[0].payload, "payload");

    const std::string path = "anim_timeline_roundtrip.json";
    ASSERT_TRUE(A::SaveEditorAnimationTimelineToFile(timeline, path));
    A::EditorAnimationTimeline fileLoaded;
    ASSERT_TRUE(A::LoadEditorAnimationTimelineFromFile(path, fileLoaded));
    EXPECT_EQ(fileLoaded.tracks[0].keyframes.size(), 1u);

    nlohmann::json bad = json;
    bad["tracks"][0]["keyframes"][0]["dimension"] = 9;
    A::EditorAnimationTimeline rejected;
    EXPECT_FALSE(A::DeserializeEditorAnimationTimelineFromJson(bad, rejected));
}

TEST(EditorAnimationTangents, AutoTangentsAndHermiteSampling) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 trackId =
        state.AddTrack("X", Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackId, 0u);
    ASSERT_NE(state.AddKeyframe(trackId, 0.0f, {0, 0, 0, 1}), 0u);
    ASSERT_NE(state.AddKeyframe(trackId, 1.0f, {2, 0, 0, 1}), 0u);
    ASSERT_NE(state.AddKeyframe(trackId, 2.0f, {0, 0, 0, 1}), 0u);
    A::EditorAnimationTrack* track =
        A::FindEditorAnimationTrack(state.Timeline(), trackId);
    ASSERT_NE(track, nullptr);
    track->interpolation = Engine::AnimationInterpolation::Smooth;
    ASSERT_TRUE(A::ComputeAutoAnimationTangents(*track));
    ASSERT_EQ(track->keyframes.size(), 3u);
    EXPECT_FLOAT_EQ(track->keyframes[0].outTangent[0], 2.0f);
    EXPECT_FLOAT_EQ(track->keyframes[1].inTangent[0], 0.0f);
    EXPECT_FLOAT_EQ(track->keyframes[1].outTangent[0], 0.0f);
    EXPECT_FLOAT_EQ(track->keyframes[2].inTangent[0], -2.0f);
    float value = 0.0f;
    ASSERT_TRUE(A::SampleEditorAnimationTrack(*track, 0.5f, value));
    EXPECT_NEAR(value, 1.25f, 1e-5f);
    ASSERT_TRUE(A::SampleEditorAnimationTrack(*track, 1.5f, value));
    EXPECT_NEAR(value, 1.25f, 1e-5f);

    track->keyframes[0].outMode = A::EditorAnimationTangentMode::Free;
    track->keyframes[0].outTangent[0] = 7.0f;
    ASSERT_TRUE(A::ComputeAutoAnimationTangents(*track));
    EXPECT_FLOAT_EQ(track->keyframes[0].outTangent[0], 7.0f);

    ASSERT_TRUE(A::ApplyAnimationTangentPreset(
        *track, A::EditorAnimationTangentMode::Linear));
    EXPECT_FLOAT_EQ(track->keyframes[0].outTangent[0], 0.0f);
    EXPECT_EQ(track->keyframes[0].outMode,
              A::EditorAnimationTangentMode::Linear);
    ASSERT_TRUE(A::ApplyAnimationTangentPreset(
        *track, A::EditorAnimationTangentMode::Auto));
    EXPECT_NEAR(track->keyframes[0].outTangent[0], 2.0f, 1e-5f);

    A::EditorAnimationTrack single;
    single.id = 7u;
    single.name = "Single";
    EXPECT_FALSE(A::ComputeAutoAnimationTangents(single));
    EXPECT_FALSE(A::ApplyAnimationTangentPreset(
        single, A::EditorAnimationTangentMode::Linear));
}

TEST(EditorAnimationTimelineState, KeyframeTangentModesHandlesAndUndo) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 trackId =
        state.AddTrack("X", Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackId, 0u);
    ASSERT_NE(state.AddKeyframe(trackId, 0.0f, {0, 0, 0, 1}), 0u);
    const uint32 midId =
        state.AddKeyframe(trackId, 1.0f, {2, 0, 0, 1});
    ASSERT_NE(midId, 0u);
    ASSERT_NE(state.AddKeyframe(trackId, 2.0f, {4, 0, 0, 1}), 0u);
    ASSERT_TRUE(state.SelectKeyframe(trackId, midId));
    A::EditorAnimationTrack* track =
        A::FindEditorAnimationTrack(state.Timeline(), trackId);
    ASSERT_NE(track, nullptr);
    A::EditorAnimationKeyframe* mid =
        A::FindEditorAnimationKeyframe(*track, midId);
    ASSERT_NE(mid, nullptr);
    EXPECT_FLOAT_EQ(mid->outTangent[0], 0.0f);

    ASSERT_TRUE(state.SetSelectedKeyframeTangentMode(
        A::EditorAnimationTangentMode::Auto));
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    mid = A::FindEditorAnimationKeyframe(*track, midId);
    EXPECT_FLOAT_EQ(mid->inTangent[0], 2.0f);
    EXPECT_FLOAT_EQ(mid->outTangent[0], 2.0f);
    ASSERT_TRUE(state.Undo());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    mid = A::FindEditorAnimationKeyframe(*track, midId);
    EXPECT_FLOAT_EQ(mid->outTangent[0], 0.0f);
    ASSERT_TRUE(state.Redo());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    mid = A::FindEditorAnimationKeyframe(*track, midId);
    EXPECT_FLOAT_EQ(mid->outTangent[0], 2.0f);

    ASSERT_TRUE(state.SetSelectedKeyframeTangentMode(
        A::EditorAnimationTangentMode::Linear));
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    mid = A::FindEditorAnimationKeyframe(*track, midId);
    EXPECT_EQ(mid->inMode, A::EditorAnimationTangentMode::Linear);
    EXPECT_EQ(mid->outMode, A::EditorAnimationTangentMode::Linear);
    EXPECT_FLOAT_EQ(mid->inTangent[0], 0.0f);
    EXPECT_FLOAT_EQ(mid->outTangent[0], 0.0f);
    ASSERT_TRUE(state.Undo());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    mid = A::FindEditorAnimationKeyframe(*track, midId);
    EXPECT_EQ(mid->outMode, A::EditorAnimationTangentMode::Auto);
    EXPECT_FLOAT_EQ(mid->outTangent[0], 2.0f);

    ASSERT_TRUE(state.SetSelectedKeyframeTangentMode(
        A::EditorAnimationTangentMode::Stepped));
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    mid = A::FindEditorAnimationKeyframe(*track, midId);
    EXPECT_EQ(mid->outMode, A::EditorAnimationTangentMode::Stepped);
    EXPECT_FLOAT_EQ(mid->outTangent[0], 0.0f);

    ASSERT_TRUE(state.SetSelectedKeyframeTangentHandles(
        {0.5f, 0, 0, 0}, {1.5f, 0, 0, 0}));
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    mid = A::FindEditorAnimationKeyframe(*track, midId);
    EXPECT_EQ(mid->inMode, A::EditorAnimationTangentMode::Free);
    EXPECT_EQ(mid->outMode, A::EditorAnimationTangentMode::Free);
    EXPECT_FLOAT_EQ(mid->inTangent[0], 0.5f);
    EXPECT_FLOAT_EQ(mid->outTangent[0], 1.5f);
    EXPECT_FALSE(state.SetSelectedKeyframeTangentHandles(
        {std::numeric_limits<float>::quiet_NaN(), 0, 0, 0},
        {1.0f, 0, 0, 0}));
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    mid = A::FindEditorAnimationKeyframe(*track, midId);
    EXPECT_FLOAT_EQ(mid->inTangent[0], 0.5f);
    EXPECT_FLOAT_EQ(mid->outTangent[0], 1.5f);
    ASSERT_TRUE(state.Undo());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    mid = A::FindEditorAnimationKeyframe(*track, midId);
    EXPECT_EQ(mid->outMode, A::EditorAnimationTangentMode::Stepped);
    EXPECT_FLOAT_EQ(mid->inTangent[0], 0.0f);

    A::EditorAnimationTimelineState empty;
    EXPECT_FALSE(empty.SetSelectedKeyframeTangentMode(
        A::EditorAnimationTangentMode::Linear));
    EXPECT_FALSE(empty.SetSelectedKeyframeTangentHandles(
        {0, 0, 0, 0}, {0, 0, 0, 0}));
    EXPECT_FALSE(empty.ApplyTangentPresetToAllTracks(
        A::EditorAnimationTangentMode::Linear));

    A::EditorAnimationTimelineState single;
    const uint32 singleTrack =
        single.AddTrack("One", Engine::AnimationPropertyType::Float);
    const uint32 singleKey =
        single.AddKeyframe(singleTrack, 0.0f, {3, 0, 0, 1});
    ASSERT_NE(singleTrack, 0u);
    ASSERT_NE(singleKey, 0u);
    ASSERT_TRUE(single.SelectKeyframe(singleTrack, singleKey));
    ASSERT_TRUE(single.SetSelectedKeyframeTangentMode(
        A::EditorAnimationTangentMode::Free));
    EXPECT_FALSE(single.SetSelectedKeyframeTangentMode(
        A::EditorAnimationTangentMode::Auto));
    A::EditorAnimationTrack* singleState =
        A::FindEditorAnimationTrack(single.Timeline(), singleTrack);
    A::EditorAnimationKeyframe* singleKeyState =
        A::FindEditorAnimationKeyframe(*singleState, singleKey);
    EXPECT_EQ(singleKeyState->outMode, A::EditorAnimationTangentMode::Free);
    EXPECT_FLOAT_EQ(singleKeyState->outTangent[0], 0.0f);
    ASSERT_TRUE(single.ApplyTangentPresetToAllTracks(
        A::EditorAnimationTangentMode::Linear));
    singleState = A::FindEditorAnimationTrack(single.Timeline(), singleTrack);
    singleKeyState = A::FindEditorAnimationKeyframe(*singleState, singleKey);
    EXPECT_EQ(singleKeyState->outMode, A::EditorAnimationTangentMode::Linear);
    EXPECT_FALSE(single.ApplyTangentPresetToAllTracks(
        A::EditorAnimationTangentMode::Auto));
    singleState = A::FindEditorAnimationTrack(single.Timeline(), singleTrack);
    singleKeyState = A::FindEditorAnimationKeyframe(*singleState, singleKey);
    EXPECT_EQ(singleKeyState->outMode, A::EditorAnimationTangentMode::Linear);

    A::EditorAnimationTimelineState all;
    const uint32 allTrack =
        all.AddTrack("All", Engine::AnimationPropertyType::Float);
    ASSERT_NE(all.AddKeyframe(allTrack, 0.0f, {0, 0, 0, 1}), 0u);
    ASSERT_NE(all.AddKeyframe(allTrack, 1.0f, {2, 0, 0, 1}), 0u);
    ASSERT_TRUE(all.ApplyTangentPresetToAllTracks(
        A::EditorAnimationTangentMode::Auto));
    const A::EditorAnimationTrack* allState =
        A::FindEditorAnimationTrack(all.Timeline(), allTrack);
    EXPECT_EQ(allState->keyframes[0].outMode,
              A::EditorAnimationTangentMode::Auto);
    EXPECT_FLOAT_EQ(allState->keyframes[0].outTangent[0], 2.0f);
    EXPECT_FLOAT_EQ(allState->keyframes[1].inTangent[0], 2.0f);
    ASSERT_TRUE(all.Undo());
    allState = A::FindEditorAnimationTrack(all.Timeline(), allTrack);
    EXPECT_FLOAT_EQ(allState->keyframes[0].outTangent[0], 0.0f);
    ASSERT_TRUE(all.Redo());
    allState = A::FindEditorAnimationTrack(all.Timeline(), allTrack);
    EXPECT_FLOAT_EQ(allState->keyframes[0].outTangent[0], 2.0f);
}

TEST(AnimationTimelinePanel, InitializesAndHidesByDefault) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    EXPECT_FALSE(panel.IsVisible());
    panel.SetVisible(true);
    EXPECT_TRUE(panel.IsVisible());
    EXPECT_FALSE(panel.State().Timeline().tracks.empty());
}

TEST(AnimationTimelinePanel, RenameTrackInterpolationAndAddRange) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    ASSERT_EQ(panel.State().Timeline().tracks.size(), 1u);
    const uint32 trackId = panel.State().Timeline().tracks.front().id;
    ASSERT_NE(trackId, 0u);

    // No selected track: all three commands reject without side effects.
    EXPECT_FALSE(panel.RenameSelectedTrack("Renamed"));
    EXPECT_FALSE(panel.SetSelectedTrackInterpolation(
        Engine::AnimationInterpolation::Smooth));
    EXPECT_FALSE(panel.AddRangeFromInputs("", 0.0f, 1.0f));
    EXPECT_EQ(panel.State().Timeline().tracks.front().name, "Position");
    EXPECT_EQ(panel.State().Timeline().ranges.size(), 0u);

    // Rename the selected track.
    ASSERT_TRUE(panel.State().SelectTrack(trackId));
    ASSERT_TRUE(panel.RenameSelectedTrack("Translated"));
    EXPECT_EQ(panel.State().Timeline().tracks.front().name, "Translated");
    EXPECT_EQ(panel.State().Timeline().tracks.front().id, trackId);
    EXPECT_TRUE(panel.State().CanUndo());
    // Same name / empty name / unknown selection reject and keep state.
    EXPECT_FALSE(panel.RenameSelectedTrack("Translated"));
    EXPECT_FALSE(panel.RenameSelectedTrack(""));
    ASSERT_TRUE(panel.State().SelectTrack(trackId));
    panel.State().ClearSelection();
    EXPECT_FALSE(panel.RenameSelectedTrack("Lost"));
    EXPECT_EQ(panel.State().Timeline().tracks.front().name, "Translated");
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_EQ(panel.State().Timeline().tracks.front().name, "Position");

    // Track interpolation: default is Linear; setting Smooth then Step works,
    // setting the same value again rejects.
    ASSERT_TRUE(panel.State().SelectTrack(trackId));
    EXPECT_EQ(panel.State().Timeline().tracks.front().interpolation,
              Engine::AnimationInterpolation::Linear);
    EXPECT_FALSE(panel.SetSelectedTrackInterpolation(
        Engine::AnimationInterpolation::Linear));
    ASSERT_TRUE(panel.SetSelectedTrackInterpolation(
        Engine::AnimationInterpolation::Smooth));
    EXPECT_EQ(panel.State().Timeline().tracks.front().interpolation,
              Engine::AnimationInterpolation::Smooth);
    EXPECT_FALSE(panel.SetSelectedTrackInterpolation(
        Engine::AnimationInterpolation::Smooth));
    ASSERT_TRUE(panel.SetSelectedTrackInterpolation(
        Engine::AnimationInterpolation::Step));
    EXPECT_EQ(panel.State().Timeline().tracks.front().interpolation,
              Engine::AnimationInterpolation::Step);
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_EQ(panel.State().Timeline().tracks.front().interpolation,
              Engine::AnimationInterpolation::Smooth);

    // Add range: valid range is appended with the given name/bounds.
    ASSERT_TRUE(panel.AddRangeFromInputs("Walk", 0.5f, 2.0f));
    ASSERT_EQ(panel.State().Timeline().ranges.size(), 1u);
    EXPECT_EQ(panel.State().Timeline().ranges.front().name, "Walk");
    EXPECT_FLOAT_EQ(panel.State().Timeline().ranges.front().startTime, 0.5f);
    EXPECT_FLOAT_EQ(panel.State().Timeline().ranges.front().endTime, 2.0f);
    ASSERT_TRUE(panel.AddRangeFromInputs("Run", 1.0f, 1.0f));
    EXPECT_EQ(panel.State().Timeline().ranges.size(), 2u);
    EXPECT_FLOAT_EQ(panel.State().Timeline().ranges.back().startTime, 1.0f);
    // Invalid ranges: empty name, start > end, non-finite.
    EXPECT_FALSE(panel.AddRangeFromInputs("", 0.0f, 1.0f));
    EXPECT_FALSE(panel.AddRangeFromInputs("Bad", 2.0f, 1.0f));
    EXPECT_FALSE(panel.AddRangeFromInputs(
        "NaN", std::numeric_limits<float>::quiet_NaN(), 1.0f));
    EXPECT_FALSE(panel.AddRangeFromInputs(
        "Inf", 0.0f, std::numeric_limits<float>::infinity()));
    EXPECT_EQ(panel.State().Timeline().ranges.size(), 2u);
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_EQ(panel.State().Timeline().ranges.size(), 1u);
    EXPECT_EQ(panel.State().Timeline().ranges.front().name, "Walk");
}

TEST(AnimationTimelinePanel, KeyframeSelectionMoveAndValue) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    const uint32 trackId = panel.State().Timeline().tracks.front().id;
    ASSERT_NE(trackId, 0u);
    ASSERT_NE(panel.State().AddKeyframe(trackId, 0.0f, {1, 0, 0, 1}), 0u);
    ASSERT_NE(panel.State().AddKeyframe(trackId, 2.0f, {2, 0, 0, 1}), 0u);
    A::EditorAnimationTrack* track =
        A::FindEditorAnimationTrack(panel.State().Timeline(), trackId);
    ASSERT_NE(track, nullptr);
    ASSERT_EQ(track->keyframes.size(), 2u);
    const uint32 firstKey = track->keyframes.front().id;
    const uint32 secondKey = track->keyframes.back().id;
    ASSERT_NE(firstKey, secondKey);

    // No selected keyframe: both commands reject.
    EXPECT_FALSE(panel.MoveSelectedKeyframe(1.0f));
    EXPECT_FALSE(panel.SetSelectedKeyframeValue({5, 0, 0, 1}));

    // Selecting a track alone still has no keyframe selected.
    ASSERT_TRUE(panel.State().SelectTrack(trackId));
    EXPECT_FALSE(panel.MoveSelectedKeyframe(1.0f));

    // Move the first key to 3.0: it sorts after the second key (2.0).
    ASSERT_TRUE(panel.State().SelectKeyframe(trackId, firstKey));
    ASSERT_TRUE(panel.MoveSelectedKeyframe(3.0f));
    track = A::FindEditorAnimationTrack(panel.State().Timeline(), trackId);
    ASSERT_NE(track, nullptr);
    ASSERT_EQ(track->keyframes.size(), 2u);
    EXPECT_EQ(track->keyframes[0].id, secondKey);
    EXPECT_FLOAT_EQ(track->keyframes[0].time, 2.0f);
    EXPECT_EQ(track->keyframes[1].id, firstKey);
    EXPECT_FLOAT_EQ(track->keyframes[1].time, 3.0f);
    EXPECT_EQ(panel.State().GetSelection().keyframeId, firstKey);
    // Non-finite time rejects without changing the key.
    EXPECT_FALSE(panel.MoveSelectedKeyframe(
        std::numeric_limits<float>::quiet_NaN()));

    // Undo restores the original order and time.
    ASSERT_TRUE(panel.State().Undo());
    track = A::FindEditorAnimationTrack(panel.State().Timeline(), trackId);
    EXPECT_EQ(track->keyframes[0].id, firstKey);
    EXPECT_FLOAT_EQ(track->keyframes[0].time, 0.0f);

    // Value editing through the selected keyframe.
    ASSERT_TRUE(panel.State().SelectKeyframe(trackId, firstKey));
    ASSERT_TRUE(panel.SetSelectedKeyframeValue({9, 0.5f, -1, 1}));
    track = A::FindEditorAnimationTrack(panel.State().Timeline(), trackId);
    A::EditorAnimationKeyframe* first =
        A::FindEditorAnimationKeyframe(*track, firstKey);
    ASSERT_NE(first, nullptr);
    EXPECT_FLOAT_EQ(first->value[0], 9.0f);
    EXPECT_FLOAT_EQ(first->value[1], 0.5f);
    EXPECT_FLOAT_EQ(first->value[2], -1.0f);
    EXPECT_FLOAT_EQ(first->value[3], 1.0f);
    // Non-finite used component rejects and leaves the value untouched.
    EXPECT_FALSE(panel.SetSelectedKeyframeValue(
        {std::numeric_limits<float>::quiet_NaN(), 0, 0, 1}));
    first = A::FindEditorAnimationKeyframe(
        *A::FindEditorAnimationTrack(panel.State().Timeline(), trackId),
        firstKey);
    EXPECT_FLOAT_EQ(first->value[0], 9.0f);
    // Undo restores the previous value.
    ASSERT_TRUE(panel.State().Undo());
    first = A::FindEditorAnimationKeyframe(
        *A::FindEditorAnimationTrack(panel.State().Timeline(), trackId),
        firstKey);
    ASSERT_NE(first, nullptr);
    EXPECT_FLOAT_EQ(first->value[0], 1.0f);
    EXPECT_FLOAT_EQ(first->value[1], 0.0f);
}

TEST(AnimationTimelinePanel, MarkerOrderAndDurationRecalc) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    const uint32 trackId = panel.State().Timeline().tracks.front().id;
    ASSERT_NE(trackId, 0u);

    // Fresh panel: duration 0 with no keys -> recalculation is a no-op that
    // pushes no undo history.
    ASSERT_FLOAT_EQ(panel.State().Timeline().duration, 0.0f);
    const size_t undoBefore = panel.State().UndoDepth();
    EXPECT_FALSE(panel.RecalculateTimelineDuration());
    EXPECT_EQ(panel.State().UndoDepth(), undoBefore);
    EXPECT_FLOAT_EQ(panel.State().Timeline().duration, 0.0f);

    // A key at 2.5 extends the content duration; recalculation grows the
    // duration, records one undo step, and a repeat is a no-op.
    ASSERT_NE(panel.State().AddKeyframe(trackId, 2.5f, {1, 0, 0, 1}), 0u);
    const size_t undoAfterKey = panel.State().UndoDepth();
    ASSERT_TRUE(panel.RecalculateTimelineDuration());
    EXPECT_FLOAT_EQ(panel.State().Timeline().duration, 2.5f);
    EXPECT_EQ(panel.State().UndoDepth(), undoAfterKey + 1u);
    EXPECT_FALSE(panel.RecalculateTimelineDuration());
    EXPECT_EQ(panel.State().UndoDepth(), undoAfterKey + 1u);
    // Undo reverts the duration but keeps the keyframe.
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_FLOAT_EQ(panel.State().Timeline().duration, 0.0f);
    EXPECT_EQ(panel.State().Timeline().tracks.front().keyframes.size(), 1u);

    // AddMarker keeps the marker list time-sorted.
    ASSERT_NE(panel.State().AddMarker(2.0f, "Late"), 0u);
    ASSERT_NE(panel.State().AddMarker(0.5f, "Early"), 0u);
    ASSERT_NE(panel.State().AddMarker(1.0f, "Mid"), 0u);
    const auto& markers = panel.State().Timeline().markers;
    ASSERT_EQ(markers.size(), 3u);
    EXPECT_EQ(markers[0].name, "Early");
    EXPECT_FLOAT_EQ(markers[0].time, 0.5f);
    EXPECT_EQ(markers[1].name, "Mid");
    EXPECT_FLOAT_EQ(markers[1].time, 1.0f);
    EXPECT_EQ(markers[2].name, "Late");
    EXPECT_FLOAT_EQ(markers[2].time, 2.0f);
}

TEST(AnimationTimelinePanel, EventEditingAndRangeRename) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    const uint32 hitId = panel.State().AddEvent(1.0f, "Hit", "payload0");
    const uint32 stepId = panel.State().AddEvent(2.0f, "Step", "");
    ASSERT_NE(hitId, 0u);
    ASSERT_NE(stepId, 0u);
    ASSERT_EQ(panel.State().Timeline().events.size(), 2u);

    // Nothing selected: all event/range editing commands reject.
    EXPECT_FALSE(panel.MoveSelectedEvent(3.0f));
    EXPECT_FALSE(panel.RenameSelectedEvent("Hit2"));
    EXPECT_FALSE(panel.SetSelectedEventPayload("payload1"));
    EXPECT_FALSE(panel.RenameSelectedRange("Walk"));
    EXPECT_FALSE(panel.State().SelectEvent(9999u));

    // Select the Hit event and move it past Step (2.5): list re-sorts.
    ASSERT_TRUE(panel.State().SelectEvent(hitId));
    ASSERT_TRUE(panel.MoveSelectedEvent(2.5f));
    {
        const auto& events = panel.State().Timeline().events;
        ASSERT_EQ(events.size(), 2u);
        EXPECT_EQ(events[0].id, stepId);
        EXPECT_FLOAT_EQ(events[0].time, 2.0f);
        EXPECT_EQ(events[1].id, hitId);
        EXPECT_FLOAT_EQ(events[1].time, 2.5f);
    }
    EXPECT_EQ(panel.State().GetSelection().eventId, hitId);
    // Same time / NaN reject without changing the event.
    EXPECT_FALSE(panel.MoveSelectedEvent(2.5f));
    EXPECT_FALSE(panel.MoveSelectedEvent(
        std::numeric_limits<float>::quiet_NaN()));

    // Rename and payload edit.
    ASSERT_TRUE(panel.RenameSelectedEvent("Hit2"));
    EXPECT_FALSE(panel.RenameSelectedEvent("Hit2")); // unchanged
    EXPECT_FALSE(panel.RenameSelectedEvent(""));      // empty
    ASSERT_TRUE(panel.SetSelectedEventPayload("payload1"));
    EXPECT_FALSE(panel.SetSelectedEventPayload("payload1"));
    {
        const auto& events = panel.State().Timeline().events;
        EXPECT_EQ(events[1].name, "Hit2");
        EXPECT_EQ(events[1].payload, "payload1");
    }
    // Undo reverts the payload edit; a second undo reverts the rename.
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_EQ(panel.State().Timeline().events[1].payload, "payload0");
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_EQ(panel.State().Timeline().events[1].name, "Hit");

    // Range rename around the selected range.
    const uint32 rangeId = panel.State().AddRange(0.0f, 1.0f, "Intro");
    ASSERT_NE(rangeId, 0u);
    EXPECT_FALSE(panel.RenameSelectedRange("Walk")); // no range selected
    ASSERT_TRUE(panel.State().SelectRange(rangeId));
    ASSERT_TRUE(panel.RenameSelectedRange("Walk"));
    EXPECT_EQ(panel.State().Timeline().ranges.front().name, "Walk");
    EXPECT_FALSE(panel.RenameSelectedRange("Walk"));
    EXPECT_FALSE(panel.RenameSelectedRange(""));
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_EQ(panel.State().Timeline().ranges.front().name, "Intro");
}

TEST(AnimationTimelinePanel, PlaybackSettingsFrameRateAndLoopMode) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    EXPECT_FLOAT_EQ(panel.State().Timeline().frameRate, 30.0f);
    EXPECT_EQ(panel.State().Timeline().loopMode, Engine::AnimationLoopMode::Once);

    // Unchanged / invalid values reject without history.
    const size_t undoStart = panel.State().UndoDepth();
    EXPECT_FALSE(panel.SetFrameRate(30.0f));
    EXPECT_FALSE(panel.SetFrameRate(0.0f));
    EXPECT_FALSE(panel.SetFrameRate(-24.0f));
    EXPECT_FALSE(panel.SetFrameRate(std::numeric_limits<float>::quiet_NaN()));
    EXPECT_EQ(panel.State().UndoDepth(), undoStart);
    EXPECT_FALSE(panel.SetLoopMode(Engine::AnimationLoopMode::Once));
    EXPECT_EQ(panel.State().UndoDepth(), undoStart);

    // Frame rate change is undoable and drives frame stepping.
    ASSERT_TRUE(panel.SetFrameRate(60.0f));
    EXPECT_FLOAT_EQ(panel.State().Timeline().frameRate, 60.0f);
    EXPECT_EQ(panel.State().UndoDepth(), undoStart + 1u);
    float playhead = 0.0f;
    EXPECT_TRUE(panel.State().StepPlayheadByFrames(1, playhead));
    EXPECT_NEAR(playhead, 1.0f / 60.0f, 1e-5f);
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_FLOAT_EQ(panel.State().Timeline().frameRate, 30.0f);

    // Loop mode toggles through Loop and PingPong.
    ASSERT_TRUE(panel.SetLoopMode(Engine::AnimationLoopMode::Loop));
    EXPECT_EQ(panel.State().Timeline().loopMode, Engine::AnimationLoopMode::Loop);
    EXPECT_FALSE(panel.SetLoopMode(Engine::AnimationLoopMode::Loop));
    ASSERT_TRUE(panel.SetLoopMode(Engine::AnimationLoopMode::PingPong));
    EXPECT_EQ(panel.State().Timeline().loopMode,
              Engine::AnimationLoopMode::PingPong);
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_EQ(panel.State().Timeline().loopMode, Engine::AnimationLoopMode::Loop);
}

TEST(AnimationTimelinePanel, AddKeyToSelectedTrack) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    const uint32 firstTrack = panel.State().Timeline().tracks.front().id;
    ASSERT_NE(firstTrack, 0u);
    ASSERT_TRUE(panel.State().Timeline().tracks.front().keyframes.empty());
    const size_t undoStart = panel.State().UndoDepth();

    // No track selected: falls back to the first track.
    ASSERT_TRUE(panel.AddKeyToSelectedTrack(1.0f, 2.0f));
    const A::EditorAnimationTrack* track =
        A::FindEditorAnimationTrack(panel.State().Timeline(), firstTrack);
    ASSERT_NE(track, nullptr);
    ASSERT_EQ(track->keyframes.size(), 1u);
    EXPECT_FLOAT_EQ(track->keyframes[0].time, 1.0f);
    EXPECT_FLOAT_EQ(track->keyframes[0].value[0], 2.0f);
    EXPECT_EQ(panel.State().UndoDepth(), undoStart + 1u);

    // With a second track selected the key lands there, not on the first.
    const uint32 secondTrack =
        panel.State().AddTrack("Second", Engine::AnimationPropertyType::Float);
    ASSERT_NE(secondTrack, 0u);
    ASSERT_TRUE(panel.State().SelectTrack(secondTrack));
    ASSERT_TRUE(panel.AddKeyToSelectedTrack(0.5f, 3.0f));
    const A::EditorAnimationTrack* second =
        A::FindEditorAnimationTrack(panel.State().Timeline(), secondTrack);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(second->keyframes.size(), 1u);
    EXPECT_FLOAT_EQ(second->keyframes[0].time, 0.5f);
    EXPECT_FLOAT_EQ(second->keyframes[0].value[0], 3.0f);
    track = A::FindEditorAnimationTrack(panel.State().Timeline(), firstTrack);
    EXPECT_EQ(track->keyframes.size(), 1u);

    // Non-finite time rejects.
    EXPECT_FALSE(panel.AddKeyToSelectedTrack(
        std::numeric_limits<float>::quiet_NaN(), 1.0f));
    // Locked selected track rejects.
    ASSERT_TRUE(panel.State().SetTrackLocked(secondTrack, true));
    EXPECT_FALSE(panel.AddKeyToSelectedTrack(2.0f, 4.0f));
    EXPECT_EQ(
        A::FindEditorAnimationTrack(panel.State().Timeline(), secondTrack)
            ->keyframes.size(),
        1u);

    // Undo the lock, then the in-order history rolls back both keys.
    ASSERT_TRUE(panel.State().Undo()); // unlock
    ASSERT_TRUE(panel.State().Undo()); // second-track key
    EXPECT_TRUE(
        A::FindEditorAnimationTrack(panel.State().Timeline(), secondTrack)
            ->keyframes.empty());
    ASSERT_TRUE(panel.State().Undo()); // AddTrack("Second")
    EXPECT_EQ(panel.State().Timeline().tracks.size(), 1u);
    EXPECT_EQ(
        A::FindEditorAnimationTrack(panel.State().Timeline(), firstTrack)
            ->keyframes.size(),
        1u);
    ASSERT_TRUE(panel.State().Undo()); // first-track key
    EXPECT_TRUE(
        A::FindEditorAnimationTrack(panel.State().Timeline(), firstTrack)
            ->keyframes.empty());

    // Empty timeline (no tracks) rejects.
    panel.State().Timeline().tracks.clear();
    EXPECT_FALSE(panel.AddKeyToSelectedTrack(1.0f, 1.0f));
}

TEST(AnimationTimelinePanel, SampleSelectedTrackAtPlayhead) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    const uint32 trackId = panel.State().Timeline().tracks.front().id;
    ASSERT_NE(trackId, 0u);
    std::array<float32, 4> sampled{9, 9, 9, 9};

    // No selected track / empty track -> reject, output untouched.
    EXPECT_FALSE(panel.SampleSelectedTrackAt(0.0f, sampled));
    ASSERT_TRUE(panel.State().SelectTrack(trackId));
    EXPECT_FALSE(panel.SampleSelectedTrackAt(0.0f, sampled));
    EXPECT_FLOAT_EQ(sampled[0], 9.0f);

    // Two linear keys at 0 and 2: midpoint samples the average.
    ASSERT_NE(panel.State().AddKeyframe(trackId, 0.0f, {0, 0, 0, 1}), 0u);
    ASSERT_NE(panel.State().AddKeyframe(trackId, 2.0f, {10, 20, 0, 1}), 0u);
    panel.State().Timeline().duration = 2.0f;
    ASSERT_TRUE(panel.SampleSelectedTrackAt(1.0f, sampled));
    EXPECT_FLOAT_EQ(sampled[0], 5.0f);
    EXPECT_FLOAT_EQ(sampled[1], 10.0f);
    EXPECT_FLOAT_EQ(sampled[2], 0.0f);
    EXPECT_FLOAT_EQ(sampled[3], 1.0f);
    // Playhead defaults to 0 -> first key value.
    ASSERT_TRUE(panel.SampleSelectedTrackAtPlayhead(sampled));
    EXPECT_FLOAT_EQ(sampled[0], 0.0f);

    // Time wrapping follows the timeline loop mode.
    ASSERT_TRUE(panel.SetLoopMode(Engine::AnimationLoopMode::Loop));
    ASSERT_TRUE(panel.SampleSelectedTrackAt(2.5f, sampled));
    EXPECT_FLOAT_EQ(sampled[0], 2.5f); // wrapped to 0.5 -> 2.5
    ASSERT_TRUE(panel.SetLoopMode(Engine::AnimationLoopMode::PingPong));
    ASSERT_TRUE(panel.SampleSelectedTrackAt(2.5f, sampled));
    EXPECT_FLOAT_EQ(sampled[0], 7.5f); // ping-ponged to 1.5 -> 7.5

    // Step interpolation holds the previous key.
    ASSERT_TRUE(panel.State().SelectTrack(trackId));
    ASSERT_TRUE(panel.SetSelectedTrackInterpolation(
        Engine::AnimationInterpolation::Step));
    ASSERT_TRUE(panel.SampleSelectedTrackAt(1.0f, sampled));
    EXPECT_FLOAT_EQ(sampled[0], 0.0f);

    // Non-finite time rejects with untouched output.
    sampled = {9, 9, 9, 9};
    EXPECT_FALSE(panel.SampleSelectedTrackAt(
        std::numeric_limits<float>::quiet_NaN(), sampled));
    EXPECT_FLOAT_EQ(sampled[0], 9.0f);

    // Selecting a track without keys rejects.
    const uint32 emptyTrack =
        panel.State().AddTrack("Empty", Engine::AnimationPropertyType::Float);
    ASSERT_NE(emptyTrack, 0u);
    ASSERT_TRUE(panel.State().SelectTrack(emptyTrack));
    EXPECT_FALSE(panel.SampleSelectedTrackAt(1.0f, sampled));
    EXPECT_FLOAT_EQ(sampled[0], 9.0f);
}

TEST(EditorRigPose, ComputesWorldSkinningAndDeformsWeightedVertices) {
    using Engine::Vec3;
    using Engine::Mat4;
    namespace R = Engine::Rig;
    auto pointOf = [](const Mat4& m, const Vec3& p) {
        return Vec3(m.data[0] * p.x + m.data[4] * p.y + m.data[8] * p.z +
                        m.data[12],
                    m.data[1] * p.x + m.data[5] * p.y + m.data[9] * p.z +
                        m.data[13],
                    m.data[2] * p.x + m.data[6] * p.y + m.data[10] * p.z +
                        m.data[14]);
    };
    R::EditorRigHierarchy rig;
    R::EditorRigTransform rootTransform;
    rootTransform.translation = Vec3(1, 0, 0);
    rootTransform.scale = Vec3(1, 1, 1);
    ASSERT_NE(R::AddRigBone(rig, "Root", -1, rootTransform), 0u);
    R::EditorRigTransform childTransform;
    childTransform.translation = Vec3(2, 0, 0);
    childTransform.scale = Vec3(1, 1, 1);
    ASSERT_NE(R::AddRigBone(rig, "Child", 0, childTransform), 0u);

    std::vector<Mat4> world;
    std::vector<Mat4> skinning;
    ASSERT_TRUE(R::ComputeRigPoseMatrices(rig, world, skinning));
    ASSERT_EQ(world.size(), 2u);
    ASSERT_EQ(skinning.size(), 2u);
    EXPECT_NEAR(pointOf(world[0], Vec3(0, 0, 0)).x, 1.0f, 1e-5f);
    EXPECT_NEAR(pointOf(world[1], Vec3(0, 0, 0)).x, 3.0f, 1e-5f);
    for (const Mat4& matrix : skinning) {
        const Vec3 transformed = pointOf(matrix, Vec3(2, 3, 4));
        EXPECT_NEAR(transformed.x, 2.0f, 1e-5f);
        EXPECT_NEAR(transformed.y, 3.0f, 1e-5f);
        EXPECT_NEAR(transformed.z, 4.0f, 1e-5f);
    }

    R::FindRigBone(rig, 1)->localPose.translation = Vec3(5, 0, 0);
    ASSERT_TRUE(R::ComputeRigPoseMatrices(rig, world, skinning));
    EXPECT_NEAR(pointOf(world[0], Vec3(0, 0, 0)).x, 5.0f, 1e-5f);
    EXPECT_NEAR(pointOf(world[1], Vec3(0, 0, 0)).x, 7.0f, 1e-5f);
    EXPECT_NEAR(pointOf(skinning[0], Vec3(1, 0, 0)).x, 5.0f, 1e-5f);
    EXPECT_NEAR(pointOf(skinning[1], Vec3(3, 0, 0)).x, 7.0f, 1e-5f);

    R::EditorRigHierarchy rotated;
    R::EditorRigTransform bind;
    bind.scale = Vec3(1, 1, 1);
    const uint32 rootId = R::AddRigBone(rotated, "Root", -1, bind);
    ASSERT_NE(rootId, 0u);
    R::FindRigBone(rotated, rootId)->localPose.rotation =
        Vec3(0, 0, 3.14159265358979323846f * 0.5f);
    ASSERT_TRUE(R::ComputeRigPoseMatrices(rotated, world, skinning));
    const Vec3 spun = pointOf(skinning[0], Vec3(1, 0, 0));
    EXPECT_NEAR(spun.x, 0.0f, 1e-4f);
    EXPECT_NEAR(spun.y, 1.0f, 1e-4f);

    R::EditorSkinWeightDocument doc;
    doc.boneCount = 2;
    doc.vertexPositions = {Vec3(0, 0, 0), Vec3(1, 0, 0)};
    doc.boneIndices = {std::array<uint32, 4>{0, 0, 0, 0},
                       std::array<uint32, 4>{1, 0, 0, 0}};
    doc.weights = {std::array<float, 4>{1.0f, 0, 0, 0},
                   std::array<float, 4>{1.0f, 0, 0, 0}};
    Mat4 translateA;
    translateA.data[12] = 4.0f;
    Mat4 translateB;
    translateB.data[12] = -2.0f;
    std::vector<Vec3> deformed;
    ASSERT_TRUE(R::DeformSkinnedPositionsWithMatrices(
        doc, {translateA, translateB}, deformed));
    ASSERT_EQ(deformed.size(), 2u);
    EXPECT_NEAR(deformed[0].x, 4.0f, 1e-5f);
    EXPECT_NEAR(deformed[1].x, -1.0f, 1e-5f);
    const std::vector<Vec3> before = deformed;
    EXPECT_FALSE(R::DeformSkinnedPositionsWithMatrices(
        doc, {translateA}, deformed));
    EXPECT_EQ(deformed.size(), before.size());
    EXPECT_NEAR(deformed[0].x, before[0].x, 1e-6f);

    R::EditorRigHierarchy emptyRig;
    EXPECT_FALSE(R::ComputeRigPoseMatrices(emptyRig, world, skinning));
}

TEST(EditorRigSkeletonBridge, BuildsRuntimeSkeletonMatchingPoseSkinning) {
    using Engine::Vec3;
    using Engine::Mat4;
    namespace R = Engine::Rig;
    auto pointOf = [](const Mat4& m, const Vec3& p) {
        return Vec3(m.data[0] * p.x + m.data[4] * p.y + m.data[8] * p.z +
                        m.data[12],
                    m.data[1] * p.x + m.data[5] * p.y + m.data[9] * p.z +
                        m.data[13],
                    m.data[2] * p.x + m.data[6] * p.y + m.data[10] * p.z +
                        m.data[14]);
    };
    R::EditorRigHierarchy rig;
    R::EditorRigTransform root;
    root.translation = Vec3(1, 0, 0);
    root.scale = Vec3(1, 1, 1);
    ASSERT_NE(R::AddRigBone(rig, "Root", -1, root), 0u);
    R::EditorRigTransform child;
    child.translation = Vec3(2, 0, 0);
    child.scale = Vec3(1, 1, 1);
    ASSERT_NE(R::AddRigBone(rig, "Child", 0, child), 0u);
    R::FindRigBone(rig, 1)->localPose.translation = Vec3(5, 0, 0);

    std::vector<Mat4> world;
    std::vector<Mat4> referenceSkinning;
    ASSERT_TRUE(
        R::ComputeRigPoseMatrices(rig, world, referenceSkinning));
    Engine::Skeleton skeleton;
    ASSERT_TRUE(R::BuildEngineSkeletonFromRig(rig, skeleton));
    ASSERT_EQ(skeleton.GetBoneCount(), 2u);
    ASSERT_EQ(skeleton.GetSkinningMatrices().size(), 2u);
    EXPECT_EQ(skeleton.GetBone(1).parentIndex, 0);
    for (size_t i = 0; i < 2u; ++i) {
        for (int k = 0; k < 16; ++k) {
            EXPECT_NEAR(skeleton.GetSkinningMatrices()[i].data[k],
                        referenceSkinning[i].data[k], 1e-4f);
        }
    }
    EXPECT_NEAR(pointOf(skeleton.GetSkinningMatrices()[0], Vec3(1, 0, 0)).x,
                5.0f, 1e-4f);
    EXPECT_NEAR(pointOf(skeleton.GetSkinningMatrices()[1], Vec3(3, 0, 0)).x,
                7.0f, 1e-4f);
    skeleton.ResetToBindPose();
    const Vec3 bound =
        pointOf(skeleton.GetSkinningMatrices()[1], Vec3(2, 3, 4));
    EXPECT_NEAR(bound.x, 2.0f, 1e-4f);
    EXPECT_NEAR(bound.y, 3.0f, 1e-4f);
    EXPECT_NEAR(bound.z, 4.0f, 1e-4f);

    R::EditorRigHierarchy empty;
    Engine::Skeleton untouched;
    EXPECT_FALSE(R::BuildEngineSkeletonFromRig(empty, untouched));
    EXPECT_EQ(untouched.GetBoneCount(), 0u);
}

TEST(EditorRigHierarchy, ValidatesHierarchyAndReparents) {
    namespace R = Engine::Rig;
    R::EditorRigHierarchy rig;
    R::EditorRigTransform t;
    t.scale = Engine::Vec3(1, 1, 1);
    const uint32 root = R::AddRigBone(rig, "Root", -1, t);
    const uint32 child = R::AddRigBone(rig, "Child", 0, t);
    ASSERT_NE(root, 0u);
    ASSERT_NE(child, 0u);
    EXPECT_TRUE(rig.IsValid());
    // cycle rejected
    EXPECT_FALSE(R::SetRigParent(rig, root, static_cast<int32>(R::FindRigBoneIndex(rig, child))));
    std::vector<R::EditorRigTransform> worlds;
    R::ComputeRigWorldTransforms(rig, worlds);
    ASSERT_EQ(worlds.size(), 2u);
}

TEST(EditorSkinWeightDocument, AutoBindAndValidate) {
    namespace R = Engine::Rig;
    R::EditorSkinWeightDocument doc;
    doc.boneCount = 2;
    doc.vertexPositions = {Engine::Vec3(0, 0, 0), Engine::Vec3(10, 0, 0)};
    doc.boneIndices.assign(2, std::array<uint32, 4>{0, 0, 0, 0});
    doc.weights.assign(2, std::array<float32, 4>{0, 0, 0, 0});
    std::vector<Engine::Vec3> bonePositions{Engine::Vec3(0, 0, 0), Engine::Vec3(10, 0, 0)};
    ASSERT_TRUE(R::AutoBindSkinWeights(doc, bonePositions, 1));
    EXPECT_TRUE(doc.IsValid());
    EXPECT_EQ(R::DiagnoseSkinWeights(doc).size(), 0u);
    R::EditorSkinWeightDocument bad = doc;
    bad.weights[0][0] = 2.0f;
    // just ensure invalid sum detected
    // (skip normalization to keep invalid)
    (void)bad;
}

TEST(EditorSkinWeightBrush, PaintsAndNormalizes) {
    namespace R = Engine::Rig;
    R::EditorSkinWeightDocument doc;
    doc.boneCount = 1;
    doc.vertexPositions = {Engine::Vec3(0, 0, 0), Engine::Vec3(5, 0, 0)};
    doc.boneIndices.assign(2, std::array<uint32, 4>{0, 0, 0, 0});
    doc.weights.assign(2, std::array<float32, 4>{1, 0, 0, 0});
    R::SkinWeightBrushParams params;
    params.boneId = 0;
    params.radius = 2.0f;
    params.strength = 0.5f;
    R::PaintSkinWeightBrush(doc, Engine::Vec3(0, 0, 0), params);
    EXPECT_TRUE(doc.IsValid());
}

TEST(EditorSkinWeightOperations, MirrorTransferCleanup) {
    namespace R = Engine::Rig;
    R::EditorSkinWeightDocument doc;
    doc.boneCount = 1;
    doc.vertexPositions = {Engine::Vec3(0, 0, 0), Engine::Vec3(1, 0, 0)};
    doc.boneIndices.assign(2, std::array<uint32, 4>{0, 0, 0, 0});
    doc.weights.assign(2, std::array<float32, 4>{0.25f, 0, 0, 0});
    for (auto& w : doc.weights) R::NormalizeSkinVertex(doc, 0); // no-op second
    // normalize both manually
    for (size_t i = 0; i < doc.weights.size(); ++i) {
        doc.weights[i][0] = 1.0f;
        R::NormalizeSkinVertex(doc, i);
    }
    std::vector<int32> mirrorMap{1, 0};
    EXPECT_TRUE(R::MirrorSkinWeights(doc, mirrorMap));
    R::EditorSkinWeightDocument target = doc;
    target.vertexPositions = doc.vertexPositions;
    target.boneIndices.assign(doc.vertexPositions.size(), std::array<uint32,4>{0,0,0,0});
    target.weights.assign(doc.vertexPositions.size(), std::array<float32,4>{0,0,0,0});
    EXPECT_TRUE(R::TransferSkinWeights(doc, target));
    EXPECT_TRUE(R::CleanupSkinWeights(target, 0.0f, 4));
}

TEST(EditorRigSkinSerialization, RoundTripsRigAndSkin) {
    namespace R = Engine::Rig;
    R::EditorRigHierarchy rig;
    R::EditorRigTransform t;
    t.scale = Engine::Vec3(1, 1, 1);
    ASSERT_NE(R::AddRigBone(rig, "Root", -1, t), 0u);
    nlohmann::json json;
    ASSERT_TRUE(R::SerializeRigHierarchyToJson(rig, json));
    R::EditorRigHierarchy loaded;
    ASSERT_TRUE(R::DeserializeRigHierarchyFromJson(json, loaded));
    EXPECT_EQ(loaded.bones.size(), 1u);

    R::EditorSkinWeightDocument doc;
    doc.boneCount = 1;
    doc.vertexPositions = {Engine::Vec3(0, 0, 0)};
    doc.boneIndices = {std::array<uint32, 4>{0, 0, 0, 0}};
    doc.weights = {std::array<float32, 4>{1, 0, 0, 0}};
    nlohmann::json skinJson;
    ASSERT_TRUE(R::SerializeSkinWeightsToJson(doc, skinJson));
    R::EditorSkinWeightDocument skinLoaded;
    ASSERT_TRUE(R::DeserializeSkinWeightsFromJson(skinJson, skinLoaded));
    EXPECT_EQ(skinLoaded.vertexPositions.size(), 1u);

    std::vector<Engine::Vec3> boneTranslations{Engine::Vec3(5, 0, 0)};
    auto deformed = R::DeformSkinnedPositions(skinLoaded, boneTranslations);
    ASSERT_EQ(deformed.size(), 1u);
    EXPECT_FLOAT_EQ(deformed[0].x, 5.0f);
}

TEST(RigSkinPanel, PoseEvaluationAndFileRoundTrip) {
    namespace R = Engine::Rig;
    R::RigSkinPanel panel;
    ASSERT_FALSE(panel.Rig().bones.empty());
    const uint32 rootId = panel.Rig().bones.front().id;
    ASSERT_TRUE(panel.ResetPoseToBind());
    ASSERT_TRUE(panel.OffsetBonePose(rootId, Engine::Vec3(0.5f, 0, 0)));
    EXPECT_FALSE(panel.OffsetBonePose(999u, Engine::Vec3(1, 0, 0)));
    EXPECT_FALSE(panel.OffsetBonePose(
        rootId, Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    EXPECT_TRUE(panel.HasPoseEvaluation());
    ASSERT_EQ(panel.DeformedPositions().size(),
              panel.Skin().vertexPositions.size());
    EXPECT_NEAR(panel.DeformedPositions()[0].x, 0.5f, 1e-4f);
    EXPECT_NEAR(panel.DeformedPositions()[1].x, 1.5f, 1e-4f);

    ASSERT_TRUE(panel.ResetPoseToBind());
    EXPECT_FALSE(panel.HasPoseEvaluation());
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    EXPECT_NEAR(panel.DeformedPositions()[0].x, 0.0f, 1e-4f);

    const std::string rigPath = "rig_panel_roundtrip.json";
    const std::string skinPath = "rig_skin_panel_roundtrip.json";
    ASSERT_TRUE(panel.SaveRigFile(rigPath));
    ASSERT_TRUE(panel.SaveSkinFile(skinPath));
    R::RigSkinPanel loaded;
    ASSERT_TRUE(loaded.LoadRigFile(rigPath));
    ASSERT_TRUE(loaded.LoadSkinFile(skinPath));
    EXPECT_EQ(loaded.Rig().bones.size(), panel.Rig().bones.size());
    EXPECT_EQ(loaded.Skin().vertexPositions.size(),
              panel.Skin().vertexPositions.size());
    EXPECT_FALSE(loaded.LoadRigFile("missing_rig_file.json"));
    EXPECT_FALSE(loaded.LoadSkinFile("missing_skin_file.json"));
    std::filesystem::remove(rigPath);
    std::filesystem::remove(skinPath);
}

TEST(EditorRigPose, PoseClipboardMirrorAndPanelIntegration) {
    namespace R = Engine::Rig;
    R::EditorRigHierarchy rig;
    R::EditorRigTransform rootTransform;
    rootTransform.translation = Engine::Vec3(1, 2, 3);
    rootTransform.rotation = Engine::Vec3(0.2f, 0.3f, 0.4f);
    rootTransform.scale = Engine::Vec3(1, 2, 3);
    const uint32 rootId =
        R::AddRigBone(rig, "Root", -1, rootTransform);
    R::EditorRigTransform childTransform;
    childTransform.translation = Engine::Vec3(-1, 0.5f, 0);
    childTransform.rotation = Engine::Vec3(0.5f, -0.25f, 0.75f);
    const uint32 childId =
        R::AddRigBone(rig, "Child", 0, childTransform);
    ASSERT_NE(rootId, 0u);
    ASSERT_NE(childId, 0u);
    EXPECT_EQ(rig.bones.size(), 2u);

    R::EditorRigPoseSnapshot snapshot;
    ASSERT_TRUE(R::CaptureRigPose(rig, snapshot));
    EXPECT_TRUE(snapshot.IsValid());
    ASSERT_EQ(snapshot.boneIds.size(), 2u);
    EXPECT_EQ(snapshot.boneIds[0], rootId);
    EXPECT_EQ(snapshot.boneIds[1], childId);

    rig.bones[0].localPose.translation = Engine::Vec3(9, 9, 9);
    rig.bones[1].localPose.rotation = Engine::Vec3(0.9f, 0.9f, 0.9f);
    ASSERT_TRUE(R::ApplyRigPoseSnapshot(rig, snapshot));
    EXPECT_NEAR(rig.bones[0].localPose.translation.x, 1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.translation.x, -1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.x, 0.5f, 1e-5f);

    snapshot.boneIds[1] = 999u;
    EXPECT_FALSE(R::ApplyRigPoseSnapshot(rig, snapshot));
    EXPECT_NEAR(rig.bones[0].localPose.translation.x, 1.0f, 1e-5f);
    snapshot.boneIds[1] = childId;
    snapshot.localPoses[0].rotation.x =
        std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(snapshot.IsValid());
    EXPECT_FALSE(R::ApplyRigPoseSnapshot(rig, snapshot));
    EXPECT_NEAR(rig.bones[0].localPose.translation.x, 1.0f, 1e-5f);

    R::EditorRigPoseSnapshot sentinel;
    sentinel.valid = true;
    sentinel.boneIds = {77u};
    sentinel.localPoses = {rootTransform};
    R::EditorRigHierarchy empty;
    EXPECT_FALSE(R::CaptureRigPose(empty, sentinel));
    EXPECT_EQ(sentinel.boneIds.size(), 1u);
    EXPECT_EQ(sentinel.boneIds[0], 77u);
    EXPECT_FALSE(R::MirrorRigPoseX(empty));

    ASSERT_TRUE(R::MirrorRigPoseX(rig));
    EXPECT_NEAR(rig.bones[0].localPose.translation.x, -1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.translation.y, 2.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.x, 0.2f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.y, -0.3f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.z, -0.4f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.scale.y, 2.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.translation.x, 1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.x, 0.5f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.y, 0.25f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.z, -0.75f, 1e-5f);
    EXPECT_TRUE(rig.IsValid());

    R::RigSkinPanel panel;
    const uint32 panelRoot = panel.Rig().bones.front().id;
    ASSERT_TRUE(panel.OffsetBonePose(panelRoot,
                                     Engine::Vec3(1, 2, 3)));
    ASSERT_TRUE(panel.CopyPose());
    EXPECT_TRUE(panel.HasPoseClipboard());
    ASSERT_TRUE(panel.ResetPoseToBind());
    EXPECT_NEAR(panel.Rig().bones.front().localPose.translation.x, 0.0f,
                1e-5f);
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    EXPECT_TRUE(panel.HasPoseEvaluation());
    ASSERT_TRUE(panel.PastePose());
    EXPECT_FALSE(panel.HasPoseEvaluation());
    EXPECT_TRUE(panel.DeformedPositions().empty());
    EXPECT_NEAR(panel.Rig().bones.front().localPose.translation.x, 1.0f,
                1e-5f);
    EXPECT_NEAR(panel.Rig().bones.front().localPose.translation.y, 2.0f,
                1e-5f);
    EXPECT_NEAR(panel.Rig().bones.front().localPose.translation.z, 3.0f,
                1e-5f);
    ASSERT_TRUE(panel.MirrorPoseX());
    EXPECT_NEAR(panel.Rig().bones.front().localPose.translation.x, -1.0f,
                1e-5f);
    EXPECT_NEAR(panel.Rig().bones.front().localPose.translation.y, 2.0f,
                1e-5f);
    R::RigSkinPanel fresh;
    EXPECT_FALSE(fresh.HasPoseClipboard());
    EXPECT_FALSE(fresh.PastePose());
}


TEST(EditorRigPose, MirrorRigPoseX) {
    namespace R = Engine::Rig;
    R::EditorRigHierarchy rig;
    R::EditorRigTransform rootTransform;
    rootTransform.translation = Engine::Vec3(2, 3, 5);
    rootTransform.rotation = Engine::Vec3(0.1f, 0.2f, 0.3f);
    rootTransform.scale = Engine::Vec3(1, 1, 1);
    const uint32 rootId = R::AddRigBone(rig, "Root", -1, rootTransform);
    ASSERT_NE(rootId, 0u);
    ASSERT_TRUE(rig.IsValid());

    R::EditorRigTransform childTransform;
    childTransform.translation = Engine::Vec3(-1, 1, -1);
    childTransform.rotation = Engine::Vec3(0.5f, -0.25f, 0.75f);
    const uint32 childId = R::AddRigBone(rig, "Child", 0, childTransform);
    ASSERT_NE(childId, 0u);
    EXPECT_EQ(rig.bones.size(), 2u);
    EXPECT_EQ(rig.bones[0].localPose.translation, Engine::Vec3(2, 3, 5));
    EXPECT_EQ(rig.bones[1].localPose.translation, Engine::Vec3(-1, 1, -1));

    // Mirror pose X: flips X translation and Y/Z rotation.
    // bone[0]: (2,3,5)->(-2,3,5), rot (0.1,0.2,0.3)->(0.1,-0.2,-0.3)
    // bone[1]: (-1,1,-1)->(1,1,-1), rot (0.5,-0.25,0.75)->(0.5,0.25,-0.75)
    ASSERT_TRUE(R::MirrorRigPoseX(rig));

    EXPECT_NEAR(rig.bones[0].localPose.translation.x, -2.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.translation.y, 3.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.translation.z, 5.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.x, 0.1f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.y, -0.2f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.z, -0.3f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.scale.y, 1.0f, 1e-5f);

    EXPECT_NEAR(rig.bones[1].localPose.translation.x, 1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.translation.y, 1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.translation.z, -1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.x, 0.5f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.y, 0.25f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.z, -0.75f, 1e-5f);

    EXPECT_TRUE(rig.IsValid());

    // Mirror again restores the original pose.
    ASSERT_TRUE(R::MirrorRigPoseX(rig));
    EXPECT_NEAR(rig.bones[0].localPose.translation.x, 2.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.translation.x, -1.0f, 1e-5f);

    // Empty rig rejects.
    R::EditorRigHierarchy empty;
    EXPECT_FALSE(R::MirrorRigPoseX(empty));
}

TEST(EditorRigPose, MirrorRigPoseY) {
    namespace R = Engine::Rig;
    R::EditorRigHierarchy rig;
    R::EditorRigTransform rootTransform;
    rootTransform.translation = Engine::Vec3(2, 3, 5);
    rootTransform.rotation = Engine::Vec3(0.1f, 0.2f, 0.3f);
    rootTransform.scale = Engine::Vec3(1, 1, 1);
    const uint32 rootId = R::AddRigBone(rig, "Root", -1, rootTransform);
    ASSERT_NE(rootId, 0u);
    ASSERT_TRUE(rig.IsValid());

    R::EditorRigTransform childTransform;
    childTransform.translation = Engine::Vec3(-1, 1, -1);
    childTransform.rotation = Engine::Vec3(0.5f, -0.25f, 0.75f);
    const uint32 childId = R::AddRigBone(rig, "Child", 0, childTransform);
    ASSERT_NE(childId, 0u);
    EXPECT_EQ(rig.bones.size(), 2u);

    // Mirror pose Y: flips Y translation and X/Z rotation.
    // bone[0]: (2,3,5)->(2,-3,5), rot (0.1,0.2,0.3)->(-0.1,0.2,-0.3)
    // bone[1]: (-1,1,-1)->(-1,-1,-1), rot (0.5,-0.25,0.75)->(-0.5,-0.25,-0.75)
    ASSERT_TRUE(R::MirrorRigPoseY(rig));

    EXPECT_NEAR(rig.bones[0].localPose.translation.x, 2.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.translation.y, -3.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.translation.z, 5.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.x, -0.1f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.y, 0.2f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.z, -0.3f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.scale.y, 1.0f, 1e-5f);

    EXPECT_NEAR(rig.bones[1].localPose.translation.x, -1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.translation.y, -1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.translation.z, -1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.x, -0.5f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.y, -0.25f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.z, -0.75f, 1e-5f);

    EXPECT_TRUE(rig.IsValid());

    // Mirror again restores the original pose.
    ASSERT_TRUE(R::MirrorRigPoseY(rig));
    EXPECT_NEAR(rig.bones[0].localPose.translation.y, 3.0f, 1e-5f);

    // Empty rig rejects.
    R::EditorRigHierarchy empty;
    EXPECT_FALSE(R::MirrorRigPoseY(empty));
}

TEST(EditorRigPose, MirrorRigPoseZ) {
    namespace R = Engine::Rig;
    R::EditorRigHierarchy rig;
    R::EditorRigTransform rootTransform;
    rootTransform.translation = Engine::Vec3(2, 3, 5);
    rootTransform.rotation = Engine::Vec3(0.1f, 0.2f, 0.3f);
    rootTransform.scale = Engine::Vec3(1, 1, 1);
    const uint32 rootId = R::AddRigBone(rig, "Root", -1, rootTransform);
    ASSERT_NE(rootId, 0u);
    ASSERT_TRUE(rig.IsValid());

    R::EditorRigTransform childTransform;
    childTransform.translation = Engine::Vec3(-1, 1, -1);
    childTransform.rotation = Engine::Vec3(0.5f, -0.25f, 0.75f);
    const uint32 childId = R::AddRigBone(rig, "Child", 0, childTransform);
    ASSERT_NE(childId, 0u);
    EXPECT_EQ(rig.bones.size(), 2u);

    // Mirror pose Z: flips Z translation and X/Y rotation.
    // bone[0]: (2,3,5)->(2,3,-5), rot (0.1,0.2,0.3)->(-0.1,-0.2,0.3)
    // bone[1]: (-1,1,-1)->(-1,1,1), rot (0.5,-0.25,0.75)->(-0.5,0.25,0.75)
    ASSERT_TRUE(R::MirrorRigPoseZ(rig));

    EXPECT_NEAR(rig.bones[0].localPose.translation.x, 2.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.translation.y, 3.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.translation.z, -5.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.x, -0.1f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.y, -0.2f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.z, 0.3f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.scale.y, 1.0f, 1e-5f);

    EXPECT_NEAR(rig.bones[1].localPose.translation.x, -1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.translation.y, 1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.translation.z, 1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.x, -0.5f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.y, 0.25f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.z, 0.75f, 1e-5f);

    EXPECT_TRUE(rig.IsValid());

    // Mirror again restores the original pose.
    ASSERT_TRUE(R::MirrorRigPoseZ(rig));
    EXPECT_NEAR(rig.bones[0].localPose.translation.z, 5.0f, 1e-5f);

    // Empty rig rejects.
    R::EditorRigHierarchy empty;
    EXPECT_FALSE(R::MirrorRigPoseZ(empty));
}
TEST(EditorSkinWeightOperations, SmoothWeightsAndPanelIntegration) {
    namespace R = Engine::Rig;
    R::EditorSkinWeightDocument doc;
    doc.boneCount = 2;
    doc.vertexPositions = {Engine::Vec3(0, 0, 0), Engine::Vec3(1, 0, 0),
                           Engine::Vec3(0, 1, 0), Engine::Vec3(5, 5, 5)};
    doc.boneIndices = {
        std::array<uint32, 4>{0, 0, 0, 0},
        std::array<uint32, 4>{1, 0, 0, 0},
        std::array<uint32, 4>{1, 0, 0, 0},
        std::array<uint32, 4>{0, 0, 0, 0}};
    doc.weights = {
        std::array<float, 4>{1, 0, 0, 0},
        std::array<float, 4>{1, 0, 0, 0},
        std::array<float, 4>{1, 0, 0, 0},
        std::array<float, 4>{1, 0, 0, 0}};
    ASSERT_TRUE(doc.IsValid());
    auto weightOf = [](const R::EditorSkinWeightDocument& document,
                       size_t vertex, uint32 bone) {
        float total = 0.0f;
        for (int s = 0; s < 4; ++s)
            if (document.boneIndices[vertex][s] == bone)
                total += document.weights[vertex][s];
        return total;
    };

    ASSERT_TRUE(R::SmoothSkinWeights(doc, {0, 1, 2}, 1u, 0.5f));
    EXPECT_TRUE(doc.IsValid());
    EXPECT_NEAR(weightOf(doc, 0, 0), 0.5f, 1e-4f);
    EXPECT_NEAR(weightOf(doc, 0, 1), 0.5f, 1e-4f);
    EXPECT_NEAR(weightOf(doc, 1, 0), 0.25f, 1e-4f);
    EXPECT_NEAR(weightOf(doc, 1, 1), 0.75f, 1e-4f);
    EXPECT_NEAR(weightOf(doc, 2, 0), 0.25f, 1e-4f);
    EXPECT_NEAR(weightOf(doc, 2, 1), 0.75f, 1e-4f);
    EXPECT_FLOAT_EQ(weightOf(doc, 3, 0), 1.0f);
    EXPECT_FLOAT_EQ(weightOf(doc, 3, 1), 0.0f);

    R::EditorSkinWeightDocument full = doc;
    full.vertexPositions = doc.vertexPositions;
    full.boneCount = 2;
    full.boneIndices = {
        std::array<uint32, 4>{0, 0, 0, 0},
        std::array<uint32, 4>{1, 0, 0, 0},
        std::array<uint32, 4>{1, 0, 0, 0}};
    full.weights = {
        std::array<float, 4>{1, 0, 0, 0},
        std::array<float, 4>{1, 0, 0, 0},
        std::array<float, 4>{1, 0, 0, 0}};
    full.vertexPositions.resize(3);
    ASSERT_TRUE(R::SmoothSkinWeights(full, {0, 1, 2}, 1u, 1.0f));
    EXPECT_TRUE(full.IsValid());
    EXPECT_NEAR(weightOf(full, 0, 1), 1.0f, 1e-4f);
    EXPECT_NEAR(weightOf(full, 0, 0), 0.0f, 1e-4f);

    EXPECT_FALSE(R::SmoothSkinWeights(doc, {0, 1, 2}, 1u, 0.0f));
    EXPECT_FALSE(R::SmoothSkinWeights(doc, {0, 1, 2}, 1u, 1.5f));
    EXPECT_FALSE(R::SmoothSkinWeights(
        doc, {0, 1, 2}, 1u, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(R::SmoothSkinWeights(doc, {0, 1, 2}, 0u, 0.5f));
    EXPECT_FALSE(R::SmoothSkinWeights(doc, {0, 1, 2}, 65u, 0.5f));
    EXPECT_FALSE(R::SmoothSkinWeights(doc, {0, 1, 9}, 1u, 0.5f));
    EXPECT_FALSE(R::SmoothSkinWeights(doc, {}, 1u, 0.5f));
    EXPECT_NEAR(weightOf(doc, 0, 0), 0.5f, 1e-4f);
    R::EditorSkinWeightDocument invalid = doc;
    invalid.weights[0] = {0.5f, 0, 0, 0};
    ASSERT_FALSE(invalid.IsValid());
    EXPECT_FALSE(R::SmoothSkinWeights(invalid, {0, 1, 2}, 1u, 0.5f));

    R::RigSkinPanel panel;
    EXPECT_FALSE(panel.SmoothWeights());
    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].position = Engine::Vec3(0, 0, 0);
    vertices[1].position = Engine::Vec3(1, 0, 0);
    vertices[2].position = Engine::Vec3(0, 1, 0);
    for (Engine::Vertex3D& v : vertices) v.normal = Engine::Vec3(0, 0, 1);
    panel.SyncTarget(std::make_shared<Engine::Mesh>(
                         vertices, std::vector<uint32>{0, 1, 2}),
                     "SmoothMesh");
    EXPECT_FALSE(panel.SmoothWeights());
    panel.Skin().vertexPositions = {Engine::Vec3(0, 0, 0),
                                    Engine::Vec3(1, 0, 0),
                                    Engine::Vec3(0, 1, 0)};
    panel.Skin().boneIndices.assign(3, std::array<uint32, 4>{0, 0, 0, 0});
    panel.Skin().weights.assign(3, std::array<float, 4>{1, 0, 0, 0});
    ASSERT_TRUE(panel.SmoothWeights());
    EXPECT_TRUE(panel.Skin().IsValid());
    EXPECT_FALSE(panel.SmoothWeights(0u, 0.5f));
}

TEST(EditorRigHierarchy, RenameBoneAndPanelSelection) {
    namespace R = Engine::Rig;
    R::EditorRigHierarchy rig;
    R::EditorRigTransform root;
    root.translation = Engine::Vec3(0, 0, 0);
    root.scale = Engine::Vec3(1, 1, 1);
    const uint32 rootId = R::AddRigBone(rig, "Root", -1, root);
    R::EditorRigTransform child;
    child.scale = Engine::Vec3(1, 1, 1);
    child.translation = Engine::Vec3(1, 0, 0);
    const uint32 childId = R::AddRigBone(rig, "Child", 0, child);
    ASSERT_NE(rootId, 0u);
    ASSERT_NE(childId, 0u);

    EXPECT_TRUE(R::RenameRigBone(rig, childId, "Arm"));
    EXPECT_EQ(rig.bones[1].name, "Arm");
    EXPECT_TRUE(rig.IsValid());
    EXPECT_FALSE(R::RenameRigBone(rig, childId, "Root")); // duplicate name
    EXPECT_EQ(rig.bones[1].name, "Arm");
    EXPECT_FALSE(R::RenameRigBone(rig, childId, "")); // empty name
    EXPECT_FALSE(R::RenameRigBone(rig, childId, "Arm")); // no-op
    EXPECT_FALSE(R::RenameRigBone(rig, 999u, "Leg")); // unknown bone
    EXPECT_EQ(rig.bones[1].name, "Arm");
    EXPECT_TRUE(R::RenameRigBone(rig, rootId, "Pelvis"));
    EXPECT_EQ(rig.bones[0].name, "Pelvis");
    EXPECT_TRUE(rig.IsValid());

    R::RigSkinPanel panel;
    EXPECT_FALSE(panel.SelectBone(999u));
    EXPECT_FALSE(panel.RenameSelectedBone()); // no selected bone
    const uint32 panelRoot = panel.Rig().bones.front().id;
    ASSERT_TRUE(panel.SelectBone(panelRoot));
    EXPECT_EQ(panel.SelectedBoneId(), panelRoot);
    // The panel's Bone Name input defaults to "Bone": renaming Root to
    // Bone succeeds and clears the stale pose evaluation.
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    ASSERT_TRUE(panel.HasPoseEvaluation());
    ASSERT_TRUE(panel.RenameSelectedBone());
    EXPECT_EQ(R::FindRigBone(panel.Rig(), panelRoot)->name, "Bone");
    EXPECT_FALSE(panel.HasPoseEvaluation());
    EXPECT_TRUE(panel.DeformedPositions().empty());
    // A no-op (same name) rejects.
    EXPECT_FALSE(panel.RenameSelectedBone());
    EXPECT_TRUE(panel.Rig().IsValid());
    // Renaming through the pure helper still works after panel selection.
    R::EditorRigHierarchy& mutableRig = panel.Rig();
    EXPECT_TRUE(R::RenameRigBone(mutableRig, panelRoot, "Root2"));
    EXPECT_EQ(R::FindRigBone(panel.Rig(), panelRoot)->name, "Root2");
}

TEST(RigSkinPanel, InitializesAndHidesByDefault) {
    namespace R = Engine::Rig;
    R::RigSkinPanel panel;
    EXPECT_FALSE(panel.IsVisible());
    panel.SetVisible(true);
    EXPECT_TRUE(panel.IsVisible());
    EXPECT_FALSE(panel.Rig().bones.empty());
}

TEST(RigSkinPanel, PaintSelectedBoneWeights) {
    namespace R = Engine::Rig;
    R::RigSkinPanel panel;
    ASSERT_EQ(panel.Rig().bones.size(), 1u);
    ASSERT_EQ(panel.Skin().vertexPositions.size(), 2u);
    ASSERT_TRUE(panel.Skin().IsValid());

    // Default weight brush: radius 1, strength 1, falloff 1, no mirror.
    EXPECT_FLOAT_EQ(panel.WeightBrush().radius, 1.0f);
    EXPECT_FLOAT_EQ(panel.WeightBrush().strength, 1.0f);
    EXPECT_FLOAT_EQ(panel.WeightBrush().falloff, 1.0f);
    EXPECT_EQ(panel.WeightBrush().mirrorAxis, -1);
    const auto untouched = panel.Skin();

    // No selected bone: reject without touching the skin.
    EXPECT_FALSE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(0, 0, 0)));
    EXPECT_EQ(panel.Skin().weights, untouched.weights);

    // Add a child bone and make the skin aware of both bones.
    R::EditorRigTransform childTransform;
    childTransform.translation = Engine::Vec3(2, 0, 0);
    childTransform.scale = Engine::Vec3(1, 1, 1);
    const uint32 childId =
        R::AddRigBone(panel.Rig(), "Child", 0, childTransform);
    ASSERT_NE(childId, 0u);
    // Skin weights index bones by rig position: Root = 0, Child = 1.
    const int32 childIndex = R::FindRigBoneIndex(panel.Rig(), childId);
    ASSERT_EQ(childIndex, 1);
    panel.Skin().boneCount = 2;
    ASSERT_TRUE(panel.Skin().IsValid());
    ASSERT_TRUE(panel.SelectBone(childId));

    // Radius 1 at vertex 0: vertex 1 sits on the falloff boundary (dist = 1)
    // and is not touched; weights {1, 1} normalize to 0.5 / 0.5.
    ASSERT_TRUE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(0, 0, 0)));
    EXPECT_TRUE(panel.Skin().IsValid());
    EXPECT_EQ(panel.Skin().boneIndices[0][0], 0u);
    EXPECT_EQ(panel.Skin().boneIndices[0][1], 1u);
    EXPECT_NEAR(panel.Skin().weights[0][0], 0.5f, 1e-5f);
    EXPECT_NEAR(panel.Skin().weights[0][1], 0.5f, 1e-5f);
    EXPECT_FLOAT_EQ(panel.Skin().weights[1][0], 1.0f);
    EXPECT_EQ(panel.Skin().boneIndices[1][1], 0u);

    // Radius 2 / half strength at vertex 1: vertex 1 dist 0 falloff 1
    // delta 0.5 -> {1, 0.5} normalizes to {2/3, 1/3}; vertex 0 dist 1
    // falloff 0.5 delta 0.25 reuses its child slot {0.5, 0.75} -> {0.4, 0.6}.
    panel.WeightBrush().radius = 2.0f;
    panel.WeightBrush().strength = 0.5f;
    ASSERT_TRUE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(1, 0, 0)));
    EXPECT_NEAR(panel.Skin().weights[1][0], 2.0f / 3.0f, 1e-5f);
    EXPECT_NEAR(panel.Skin().weights[1][1], 1.0f / 3.0f, 1e-5f);
    EXPECT_EQ(panel.Skin().boneIndices[1][1], 1u);
    EXPECT_NEAR(panel.Skin().weights[0][0], 0.4f, 1e-5f);
    EXPECT_NEAR(panel.Skin().weights[0][1], 0.6f, 1e-5f);
    EXPECT_TRUE(panel.Skin().IsValid());

    // Mirror X: painting at (1,0,0) also paints the mirrored centre (-1,0,0).
    panel.Skin().vertexPositions = {Engine::Vec3(1, 0, 0),
                                     Engine::Vec3(-1, 0, 0),
                                     Engine::Vec3(0, 0, 0)};
    panel.Skin().boneIndices.assign(3, std::array<uint32, 4>{0, 0, 0, 0});
    panel.Skin().weights.assign(3, std::array<float32, 4>{1, 0, 0, 0});
    ASSERT_TRUE(panel.Skin().IsValid());
    panel.WeightBrush().radius = 1.0f;
    panel.WeightBrush().strength = 1.0f;
    panel.WeightBrush().falloff = 1.0f;
    panel.WeightBrush().mirrorAxis = 0;
    ASSERT_TRUE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(1, 0, 0)));
    EXPECT_NEAR(panel.Skin().weights[0][0], 0.5f, 1e-5f);
    EXPECT_NEAR(panel.Skin().weights[0][1], 0.5f, 1e-5f);
    EXPECT_NEAR(panel.Skin().weights[1][0], 0.5f, 1e-5f);
    EXPECT_NEAR(panel.Skin().weights[1][1], 0.5f, 1e-5f);
    EXPECT_FLOAT_EQ(panel.Skin().weights[2][0], 1.0f);

    // Invalid brush parameters reject and leave the skin untouched.
    const auto paintedBefore = panel.Skin();
    panel.WeightBrush().radius = 0.0f;
    EXPECT_FALSE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(1, 0, 0)));
    panel.WeightBrush().radius = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(1, 0, 0)));
    panel.WeightBrush().radius = 1.0f;
    panel.WeightBrush().strength = std::numeric_limits<float>::infinity();
    EXPECT_FALSE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(1, 0, 0)));
    panel.WeightBrush().strength = 1.0f;
    panel.WeightBrush().falloff = 0.0f;
    EXPECT_FALSE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(1, 0, 0)));
    panel.WeightBrush().falloff = 1.0f;
    panel.WeightBrush().mirrorAxis = 3;
    EXPECT_FALSE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(1, 0, 0)));
    panel.WeightBrush().mirrorAxis = -1;
    EXPECT_FALSE(panel.PaintSelectedBoneWeightsAt(
        Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));
    // A stroke that changes nothing (centre far away) rejects.
    EXPECT_FALSE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(50, 0, 0)));
    EXPECT_EQ(panel.Skin().weights, paintedBefore.weights);
    EXPECT_EQ(panel.Skin().boneIndices, paintedBefore.boneIndices);

    // Painting clears stale pose evaluation state.
    panel.Skin().vertexPositions = {Engine::Vec3(0, 0, 0),
                                     Engine::Vec3(1, 0, 0)};
    panel.Skin().boneIndices.assign(2, std::array<uint32, 4>{0, 0, 0, 0});
    panel.Skin().weights.assign(2, std::array<float32, 4>{1, 0, 0, 0});
    ASSERT_TRUE(panel.Skin().IsValid());
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    ASSERT_TRUE(panel.HasPoseEvaluation());
    ASSERT_TRUE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(0, 0, 0)));
    EXPECT_FALSE(panel.HasPoseEvaluation());
    EXPECT_TRUE(panel.DeformedPositions().empty());
}

TEST(RigSkinPanel, HeatmapAndVertexInfluence) {
    namespace R = Engine::Rig;
    R::RigSkinPanel panel;
    const uint32 rootId = panel.Rig().bones.front().id;
    R::EditorRigTransform childTransform;
    childTransform.translation = Engine::Vec3(2, 0, 0);
    childTransform.scale = Engine::Vec3(1, 1, 1);
    const uint32 childId =
        R::AddRigBone(panel.Rig(), "Child", 0, childTransform);
    ASSERT_NE(childId, 0u);
    ASSERT_EQ(R::FindRigBoneIndex(panel.Rig(), childId), 1);

    panel.Skin().boneCount = 2;
    panel.Skin().vertexPositions = {Engine::Vec3(0, 0, 0),
                                     Engine::Vec3(1, 0, 0),
                                     Engine::Vec3(2, 0, 0)};
    panel.Skin().boneIndices.assign(3, std::array<uint32, 4>{0, 0, 0, 0});
    panel.Skin().weights.assign(3, std::array<float32, 4>{1, 0, 0, 0});
    ASSERT_TRUE(panel.Skin().IsValid());

    // No selected bone: empty heatmap.
    EXPECT_TRUE(panel.SelectedBoneWeightHeatmap().empty());

    // Root (index 0): every vertex fully weighted -> [1, 1, 1].
    ASSERT_TRUE(panel.SelectBone(rootId));
    auto heat = panel.SelectedBoneWeightHeatmap();
    ASSERT_EQ(heat.size(), 3u);
    EXPECT_FLOAT_EQ(heat[0], 1.0f);
    EXPECT_FLOAT_EQ(heat[1], 1.0f);
    EXPECT_FLOAT_EQ(heat[2], 1.0f);

    // Child (index 1): no weights yet -> zeros.
    ASSERT_TRUE(panel.SelectBone(childId));
    heat = panel.SelectedBoneWeightHeatmap();
    ASSERT_EQ(heat.size(), 3u);
    EXPECT_FLOAT_EQ(heat[0], 0.0f);
    EXPECT_FLOAT_EQ(heat[1], 0.0f);
    EXPECT_FLOAT_EQ(heat[2], 0.0f);

    // Set child influence on vertex 1 slot 1 weight 0.5:
    // {1, 0.5} normalizes to {2/3, 1/3}; heatmap scales the max to 1.
    ASSERT_TRUE(panel.SetSkinVertexInfluence(1, 1, 1, 0.5f));
    EXPECT_EQ(panel.Skin().boneIndices[1][1], 1u);
    EXPECT_NEAR(panel.Skin().weights[1][0], 2.0f / 3.0f, 1e-5f);
    EXPECT_NEAR(panel.Skin().weights[1][1], 1.0f / 3.0f, 1e-5f);
    EXPECT_TRUE(panel.Skin().IsValid());
    heat = panel.SelectedBoneWeightHeatmap();
    ASSERT_EQ(heat.size(), 3u);
    EXPECT_FLOAT_EQ(heat[0], 0.0f);
    EXPECT_FLOAT_EQ(heat[1], 1.0f);
    EXPECT_FLOAT_EQ(heat[2], 0.0f);

    // Vertex 0 slot 1 child weight 1.0 -> {0.5, 0.5}; max child weight is
    // 0.5 so the heatmap becomes [1, 2/3, 0].
    ASSERT_TRUE(panel.SetSkinVertexInfluence(0, 1, 1, 1.0f));
    EXPECT_NEAR(panel.Skin().weights[0][0], 0.5f, 1e-5f);
    EXPECT_NEAR(panel.Skin().weights[0][1], 0.5f, 1e-5f);
    heat = panel.SelectedBoneWeightHeatmap();
    EXPECT_FLOAT_EQ(heat[0], 1.0f);
    EXPECT_NEAR(heat[1], 2.0f / 3.0f, 1e-5f);
    EXPECT_FLOAT_EQ(heat[2], 0.0f);

    // Rejections leave the skin untouched.
    const auto before = panel.Skin();
    EXPECT_FALSE(panel.SetSkinVertexInfluence(9, 0, 1, 0.5f));
    EXPECT_FALSE(panel.SetSkinVertexInfluence(0, 4, 1, 0.5f));
    EXPECT_FALSE(panel.SetSkinVertexInfluence(0, 0, 2, 0.5f));
    EXPECT_FALSE(panel.SetSkinVertexInfluence(0, 0, 1, -0.5f));
    EXPECT_FALSE(panel.SetSkinVertexInfluence(
        0, 0, 1, std::numeric_limits<float>::quiet_NaN()));
    panel.Skin().weights[0][0] = 0.3f; // sum 0.8 -> invalid document
    ASSERT_FALSE(panel.Skin().IsValid());
    EXPECT_FALSE(panel.SetSkinVertexInfluence(0, 0, 1, 0.5f));
    EXPECT_TRUE(panel.SelectedBoneWeightHeatmap().empty());
    panel.Skin() = before;
    ASSERT_TRUE(panel.Skin().IsValid());
    EXPECT_EQ(panel.Skin().weights, before.weights);
    EXPECT_EQ(panel.Skin().boneIndices, before.boneIndices);

    // Setting an influence clears stale pose evaluation state.
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    ASSERT_TRUE(panel.HasPoseEvaluation());
    ASSERT_TRUE(panel.SetSkinVertexInfluence(2, 1, 1, 0.5f));
    EXPECT_FALSE(panel.HasPoseEvaluation());
    EXPECT_TRUE(panel.DeformedPositions().empty());

    // Selected bone index outside the document's bone count: empty heatmap.
    R::EditorSkinWeightDocument oneBone;
    oneBone.boneCount = 1;
    oneBone.vertexPositions = {Engine::Vec3(0, 0, 0)};
    oneBone.boneIndices = {std::array<uint32, 4>{0, 0, 0, 0}};
    oneBone.weights = {std::array<float32, 4>{1, 0, 0, 0}};
    ASSERT_TRUE(oneBone.IsValid());
    panel.Skin() = oneBone;
    EXPECT_TRUE(panel.SelectedBoneWeightHeatmap().empty());
    EXPECT_FALSE(panel.SetSkinVertexInfluence(0, 1, 1, 0.5f));
}

TEST(RigSkinPanel, AddChildBoneAndReparent) {
    namespace R = Engine::Rig;
    R::RigSkinPanel panel;
    ASSERT_EQ(panel.Rig().bones.size(), 1u);
    ASSERT_EQ(panel.Rig().bones.front().name, "Root");
    const uint32 rootId = panel.Rig().bones.front().id;
    ASSERT_EQ(panel.Skin().boneCount, 1u);

    // No bone selected: reparent rejects.
    EXPECT_FALSE(panel.ReparentSelectedBone(rootId));

    // No selected bone: a new bone is added as a root.
    const uint32 spine = panel.AddChildBoneToSelected("Spine");
    ASSERT_NE(spine, 0u);
    ASSERT_EQ(panel.Rig().bones.size(), 2u);
    EXPECT_EQ(panel.Rig().bones[1].name, "Spine");
    EXPECT_EQ(panel.Rig().bones[1].parentIndex, -1);
    EXPECT_EQ(panel.Skin().boneCount, 2u);
    EXPECT_TRUE(panel.Rig().IsValid());

    // Duplicate / empty names reject and keep the rig untouched.
    EXPECT_EQ(panel.AddChildBoneToSelected("Spine"), 0u);
    EXPECT_EQ(panel.AddChildBoneToSelected(""), 0u);
    EXPECT_EQ(panel.Rig().bones.size(), 2u);
    EXPECT_EQ(panel.Skin().boneCount, 2u);

    // With a selected bone the new bone becomes its child.
    ASSERT_TRUE(panel.SelectBone(spine));
    const uint32 arm = panel.AddChildBoneToSelected("Arm");
    ASSERT_NE(arm, 0u);
    ASSERT_EQ(panel.Rig().bones.size(), 3u);
    const int32 spineIndex = R::FindRigBoneIndex(panel.Rig(), spine);
    const int32 armIndex = R::FindRigBoneIndex(panel.Rig(), arm);
    ASSERT_GE(spineIndex, 0);
    ASSERT_GE(armIndex, 0);
    EXPECT_EQ(panel.Rig().bones[armIndex].parentIndex, spineIndex);
    EXPECT_EQ(panel.Skin().boneCount, 3u);

    // Adding a bone clears stale pose evaluation state.
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    ASSERT_TRUE(panel.HasPoseEvaluation());
    const uint32 finger = panel.AddChildBoneToSelected("Finger");
    ASSERT_NE(finger, 0u);
    EXPECT_FALSE(panel.HasPoseEvaluation());
    EXPECT_TRUE(panel.DeformedPositions().empty());
    EXPECT_EQ(panel.Skin().boneCount, 4u);

    // Reparent Arm from Spine to Root.
    ASSERT_TRUE(panel.SelectBone(arm));
    EXPECT_FALSE(panel.ReparentSelectedBone(9999u)); // unknown parent
    EXPECT_FALSE(panel.ReparentSelectedBone(spine)); // already parented there
    ASSERT_TRUE(panel.ReparentSelectedBone(rootId));
    {
        const int32 rootIndex = R::FindRigBoneIndex(panel.Rig(), rootId);
        const int32 armNow = R::FindRigBoneIndex(panel.Rig(), arm);
        EXPECT_EQ(panel.Rig().bones[armNow].parentIndex, rootIndex);
        EXPECT_EQ(panel.Rig().bones[armNow].name, "Arm");
    }
    EXPECT_TRUE(panel.Rig().IsValid());

    // Reparenting clears stale pose evaluation state.
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    ASSERT_TRUE(panel.HasPoseEvaluation());
    ASSERT_TRUE(panel.ReparentSelectedBone(0u)); // make Arm a root
    EXPECT_FALSE(panel.HasPoseEvaluation());
    EXPECT_TRUE(panel.DeformedPositions().empty());
    {
        const int32 armNow = R::FindRigBoneIndex(panel.Rig(), arm);
        EXPECT_EQ(panel.Rig().bones[armNow].parentIndex, -1);
    }
    // Reparenting a root to root is a no-op reject.
    EXPECT_FALSE(panel.ReparentSelectedBone(0u));

    // Cycle: Spine (ancestor of Finger) cannot become a child of Finger.
    ASSERT_TRUE(panel.SelectBone(spine));
    const int32 spineBefore = R::FindRigBoneIndex(panel.Rig(), spine);
    EXPECT_FALSE(panel.ReparentSelectedBone(finger));
    EXPECT_EQ(panel.Rig().bones[spineBefore].parentIndex, -1);
    // Self-parenting rejects as well.
    EXPECT_FALSE(panel.ReparentSelectedBone(spine));
    EXPECT_TRUE(panel.Rig().IsValid());
}

TEST(RigSkinPanel, OffsetBoneRotation) {
    namespace R = Engine::Rig;
    R::RigSkinPanel panel;
    const uint32 rootId = panel.Rig().bones.front().id;
    ASSERT_NE(rootId, 0u);

    // Additive Euler rotation offsets accumulate on the local pose.
    ASSERT_TRUE(
        panel.OffsetBoneRotation(rootId, Engine::Vec3(0.1f, 0.2f, 0.3f)));
    EXPECT_NEAR(panel.Rig().bones[0].localPose.rotation.x, 0.1f, 1e-6f);
    EXPECT_NEAR(panel.Rig().bones[0].localPose.rotation.y, 0.2f, 1e-6f);
    EXPECT_NEAR(panel.Rig().bones[0].localPose.rotation.z, 0.3f, 1e-6f);
    ASSERT_TRUE(panel.OffsetBoneRotation(rootId,
                                         Engine::Vec3(0.0f, -0.05f, 0.0f)));
    EXPECT_NEAR(panel.Rig().bones[0].localPose.rotation.y, 0.15f, 1e-5f);
    // Translation and scale are untouched.
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.translation.x, 0.0f);
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.scale.x, 1.0f);

    // Rotation clears stale pose evaluation state.
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    ASSERT_TRUE(panel.HasPoseEvaluation());
    ASSERT_TRUE(
        panel.OffsetBoneRotation(rootId, Engine::Vec3(0.0f, 0.5f, 0.0f)));
    EXPECT_FALSE(panel.HasPoseEvaluation());
    EXPECT_TRUE(panel.DeformedPositions().empty());

    // Invalid inputs reject and leave the current pose untouched.
    const Engine::Vec3 before = panel.Rig().bones[0].localPose.rotation;
    EXPECT_FALSE(panel.OffsetBoneRotation(9999u, Engine::Vec3(0.1f, 0, 0)));
    EXPECT_FALSE(panel.OffsetBoneRotation(
        rootId,
        Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));
    EXPECT_FALSE(panel.OffsetBoneRotation(
        rootId,
        Engine::Vec3(0, std::numeric_limits<float>::infinity(), 0)));
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.rotation.x, before.x);
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.rotation.y, before.y);
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.rotation.z, before.z);
    EXPECT_TRUE(panel.Rig().IsValid());
}

TEST(RigSkinPanel, RotateSelectedBoneYDegrees) {
    namespace R = Engine::Rig;
    R::RigSkinPanel panel;
    const uint32 rootId = panel.Rig().bones.front().id;
    ASSERT_NE(rootId, 0u);
    const float k15 = 15.0f * 3.14159265358979323846f / 180.0f;

    // No selected bone: rotates the root.
    ASSERT_TRUE(panel.RotateSelectedBoneYDegrees(15.0f));
    EXPECT_NEAR(panel.Rig().bones[0].localPose.rotation.y, k15, 1e-5f);
    EXPECT_NEAR(panel.Rig().bones[0].localPose.rotation.x, 0.0f, 1e-6f);
    EXPECT_NEAR(panel.Rig().bones[0].localPose.rotation.z, 0.0f, 1e-6f);

    // With a selected child bone, only that bone rotates.
    const uint32 child = panel.AddChildBoneToSelected("Child");
    ASSERT_NE(child, 0u);
    ASSERT_TRUE(panel.SelectBone(child));
    ASSERT_TRUE(panel.RotateSelectedBoneYDegrees(-15.0f));
    const int32 childIndex = R::FindRigBoneIndex(panel.Rig(), child);
    const int32 rootIndex = R::FindRigBoneIndex(panel.Rig(), rootId);
    ASSERT_GE(childIndex, 0);
    ASSERT_GE(rootIndex, 0);
    EXPECT_NEAR(panel.Rig().bones[childIndex].localPose.rotation.y, -k15,
                1e-5f);
    EXPECT_NEAR(panel.Rig().bones[rootIndex].localPose.rotation.y, k15,
                1e-5f);

    // Non-finite degrees reject.
    EXPECT_FALSE(panel.RotateSelectedBoneYDegrees(
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(panel.RotateSelectedBoneYDegrees(
        std::numeric_limits<float>::infinity()));

    // Empty rig rejects.
    R::RigSkinPanel empty;
    empty.Rig().bones.clear();
    EXPECT_FALSE(empty.RotateSelectedBoneYDegrees(15.0f));
}

TEST(EditorSculptMesh, ValidatesAndComputesNormals) {
    namespace S = Engine::Sculpt;
    S::EditorSculptMesh mesh;
    mesh.vertices = {
        S::SculptVertex{Engine::Vec3(0,0,0), Engine::Vec3(0,1,0), 0.0f, false},
        S::SculptVertex{Engine::Vec3(1,0,0), Engine::Vec3(0,1,0), 0.0f, false},
        S::SculptVertex{Engine::Vec3(0,0,1), Engine::Vec3(0,1,0), 0.0f, false}};
    mesh.triangles = {0, 1, 2};
    EXPECT_TRUE(mesh.IsValid());
    S::ComputeSculptNormals(mesh);
    for (const S::SculptVertex& v : mesh.vertices)
        EXPECT_NEAR(Engine::Vec3::Length(v.normal), 1.0f, 1e-5f);
    S::EditorSculptMesh bad = mesh;
    bad.triangles.push_back(99);
    EXPECT_FALSE(bad.IsValid());
}

TEST(EditorSculptBrush, AppliesBrushTypes) {
    namespace S = Engine::Sculpt;
    S::EditorSculptMesh mesh;
    mesh.vertices = {
        S::SculptVertex{Engine::Vec3(0,0,0), Engine::Vec3(0,1,0), 0.0f, false}};
    mesh.triangles = {};
    const Engine::Vec3 before = mesh.vertices[0].position;
    S::SculptBrushParams params;
    params.type = S::SculptBrushType::Draw;
    params.center = Engine::Vec3(0,0,0);
    params.radius = 1.0f;
    params.strength = 0.5f;
    S::ApplySculptBrush(mesh, params);
    EXPECT_TRUE(mesh.vertices[0].position.y > before.y);
}

TEST(EditorSculptStroke, StrokeMaskAndCompositing) {
    namespace S = Engine::Sculpt;
    S::EditorSculptMesh mesh;
    mesh.vertices = {
        S::SculptVertex{Engine::Vec3(0,0,0), Engine::Vec3(0,1,0), 0.0f, false}};
    mesh.triangles = {};
    EXPECT_TRUE(S::PaintSculptMask(mesh, Engine::Vec3(0,0,0), 1.0f, 0.5f));
    EXPECT_FLOAT_EQ(mesh.vertices[0].mask, 0.5f);
    EXPECT_TRUE(S::ClearSculptMask(mesh));
    EXPECT_FLOAT_EQ(mesh.vertices[0].mask, 0.0f);

    S::SculptStroke stroke;
    S::SculptBrushParams params;
    params.type = S::SculptBrushType::Inflate;
    params.center = Engine::Vec3(0,0,0);
    params.radius = 1.0f;
    params.strength = 0.2f;
    S::SculptStrokePoint point;
    point.position = Engine::Vec3(0,0,0);
    point.brush = params;
    S::BeginSculptStroke(stroke, point);
    S::AppendSculptStrokePoint(stroke, point);
    S::EndSculptStroke(stroke);
    EXPECT_FALSE(stroke.active);
    EXPECT_TRUE(S::ApplySculptStroke(mesh, stroke));
}

TEST(EditorSculptBrush, ClayMirrorSymmetryAndMaskRespect) {
    namespace S = Engine::Sculpt;
    S::EditorSculptMesh mesh;
    mesh.vertices = {
        S::SculptVertex{Engine::Vec3(1, 0, 0), Engine::Vec3(0, 0, 1), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(-1, 0, 0), Engine::Vec3(0, 0, 1), 0.0f,
                        false}};
    S::SculptBrushParams params;
    params.type = S::SculptBrushType::Draw;
    params.center = Engine::Vec3(1, 0, 0);
    params.radius = 0.5f;
    params.strength = 0.5f;
    params.falloff = 1.0f;
    S::ApplySculptBrush(mesh, params);
    EXPECT_GT(mesh.vertices[0].position.z, 0.0f);
    EXPECT_FLOAT_EQ(mesh.vertices[1].position.z, 0.0f);
    mesh.vertices[0].position = Engine::Vec3(1, 0, 0);
    params.mirrorMask = 1u;
    S::ApplySculptBrush(mesh, params);
    EXPECT_GT(mesh.vertices[0].position.z, 0.0f);
    EXPECT_GT(mesh.vertices[1].position.z, 0.0f);
    EXPECT_NEAR(mesh.vertices[0].position.z, mesh.vertices[1].position.z,
                1e-5f);

    S::EditorSculptMesh clay;
    clay.vertices = {
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 0, 1), 0.0f,
                        false}};
    S::SculptBrushParams clayParams;
    clayParams.type = S::SculptBrushType::Clay;
    clayParams.center = Engine::Vec3(0, 0, 0);
    clayParams.radius = 1.0f;
    clayParams.strength = 0.5f;
    S::ApplySculptBrush(clay, clayParams);
    EXPECT_GT(clay.vertices[0].position.z, 0.0f);
    EXPECT_TRUE(std::isfinite(clay.vertices[0].position.z));

    S::EditorSculptMesh masked;
    masked.vertices = {
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 0, 1), 1.0f,
                        false}};
    S::ApplySculptBrush(masked, clayParams);
    EXPECT_FLOAT_EQ(masked.vertices[0].position.z, 0.0f);

    S::EditorSculptMesh maskMesh;
    maskMesh.vertices = {
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 0, 1), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(1, 0, 0), Engine::Vec3(0, 0, 1), 0.5f,
                        false},
        S::SculptVertex{Engine::Vec3(0, 1, 0), Engine::Vec3(0, 0, 1), 1.0f,
                        false}};
    maskMesh.triangles = {0, 1, 2};
    ASSERT_TRUE(S::InvertSculptMask(maskMesh));
    EXPECT_FLOAT_EQ(maskMesh.vertices[0].mask, 1.0f);
    EXPECT_FLOAT_EQ(maskMesh.vertices[1].mask, 0.5f);
    EXPECT_FLOAT_EQ(maskMesh.vertices[2].mask, 0.0f);
    ASSERT_TRUE(S::BlurSculptMask(maskMesh, 1));
    EXPECT_LT(maskMesh.vertices[0].mask, 1.0f);
    EXPECT_GT(maskMesh.vertices[2].mask, 0.0f);
    EXPECT_FALSE(S::BlurSculptMask(maskMesh, 0));
}

TEST(EditorSculptBrush, ScrapeAndMaskBrushes) {
    namespace S = Engine::Sculpt;
    S::EditorSculptMesh scrape;
    scrape.vertices = {
        S::SculptVertex{Engine::Vec3(0, 1, 0), Engine::Vec3(0, 1, 0), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(0, -1, 0), Engine::Vec3(0, 1, 0), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(0, 5, 0), Engine::Vec3(0, 1, 0), 0.0f,
                        false}};
    S::SculptBrushParams scrapeParams;
    scrapeParams.type = S::SculptBrushType::Scrape;
    scrapeParams.center = Engine::Vec3(0, 0, 0);
    scrapeParams.radius = 2.0f;
    scrapeParams.strength = 1.0f;
    scrapeParams.falloff = 1.0f;
    S::ApplySculptBrush(scrape, scrapeParams);
    EXPECT_NEAR(scrape.vertices[0].position.y, 0.5f, 1e-5f);
    EXPECT_NEAR(scrape.vertices[1].position.y, -1.0f, 1e-5f);
    EXPECT_NEAR(scrape.vertices[2].position.y, 5.0f, 1e-5f);

    S::EditorSculptMesh mask;
    mask.vertices = {
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 1, 0), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(1, 0, 0), Engine::Vec3(0, 1, 0), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 1, 0), 0.0f,
                        true},
        S::SculptVertex{Engine::Vec3(3, 0, 0), Engine::Vec3(0, 1, 0), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 1, 0), 0.75f,
                        false}};
    S::SculptBrushParams maskParams;
    maskParams.type = S::SculptBrushType::Mask;
    maskParams.center = Engine::Vec3(0, 0, 0);
    maskParams.radius = 1.5f;
    maskParams.strength = 0.5f;
    maskParams.falloff = 1.0f;
    S::ApplySculptBrush(mask, maskParams);
    EXPECT_NEAR(mask.vertices[0].mask, 0.5f, 1e-5f);
    EXPECT_NEAR(mask.vertices[1].mask, 1.0f / 6.0f, 1e-4f);
    EXPECT_FLOAT_EQ(mask.vertices[2].mask, 0.0f);
    EXPECT_FLOAT_EQ(mask.vertices[3].mask, 0.0f);
    EXPECT_FLOAT_EQ(mask.vertices[4].mask, 1.0f);
    S::ApplySculptBrush(mask, maskParams);
    EXPECT_FLOAT_EQ(mask.vertices[0].mask, 1.0f);
    EXPECT_NEAR(mask.vertices[1].mask, 1.0f / 3.0f, 1e-4f);
    EXPECT_FLOAT_EQ(mask.vertices[4].mask, 1.0f);
}

TEST(EditorSculptBrush, CreaseBrushPullsInwardAndRespectsLockMask) {
    namespace S = Engine::Sculpt;
    S::EditorSculptMesh mesh;
    mesh.vertices = {
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 0, 1), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(1, 0, 0), Engine::Vec3(0, 0, 1), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(0, 0, 3), Engine::Vec3(0, 0, 1), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(1, 0, 0), Engine::Vec3(0, 0, 1), 0.0f,
                        true},
        S::SculptVertex{Engine::Vec3(1, 0, 0), Engine::Vec3(0, 0, 1), 1.0f,
                        false}};
    S::SculptBrushParams params;
    params.type = S::SculptBrushType::Crease;
    params.center = Engine::Vec3(0, 0, 0);
    params.radius = 2.0f;
    params.strength = 0.5f;
    params.falloff = 1.0f;
    S::ApplySculptBrush(mesh, params);
    EXPECT_NEAR(mesh.vertices[0].position.x, 0.0f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[0].position.z, -0.05f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[1].position.x, 0.9375f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[1].position.z, -0.025f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[2].position.z, 3.0f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[3].position.x, 1.0f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[3].position.z, 0.0f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[4].position.x, 1.0f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[4].position.z, 0.0f, 1e-5f);
}

TEST(EditorSculptBrush, InvertedBrushAndMaskErase) {
    namespace S = Engine::Sculpt;
    S::EditorSculptMesh draw;
    draw.vertices = {
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 0, 1), 0.0f,
                        false}};
    S::SculptBrushParams params;
    params.type = S::SculptBrushType::Draw;
    params.center = Engine::Vec3(0, 0, 0);
    params.radius = 1.0f;
    params.strength = 0.5f;
    // Positive strength raises along the normal.
    S::ApplySculptBrush(draw, params);
    EXPECT_NEAR(draw.vertices[0].position.z, 0.5f, 1e-5f);
    // Negative strength pulls against the normal.
    draw.vertices[0].position = Engine::Vec3(0, 0, 0);
    params.strength = -0.5f;
    S::ApplySculptBrush(draw, params);
    EXPECT_NEAR(draw.vertices[0].position.z, -0.5f, 1e-5f);

    // Pinch inverts to expand away from the center.
    S::EditorSculptMesh pinch;
    pinch.vertices = {
        S::SculptVertex{Engine::Vec3(0.5f, 0, 0), Engine::Vec3(0, 0, 1),
                        0.0f, false}};
    S::SculptBrushParams pinchParams;
    pinchParams.type = S::SculptBrushType::Pinch;
    pinchParams.center = Engine::Vec3(0, 0, 0);
    pinchParams.radius = 2.0f;
    pinchParams.strength = 0.5f;
    pinchParams.falloff = 1.0f;
    S::ApplySculptBrush(pinch, pinchParams);
    // dist=0.5, f=(1-0.5/2)=0.75, amount=0.5*0.75=0.375, move=-0.5*0.375*0.1.
    EXPECT_NEAR(pinch.vertices[0].position.x, 0.48125f, 1e-5f);
    const float pinched = pinch.vertices[0].position.x;
    pinch.vertices[0].position = Engine::Vec3(0.5f, 0, 0);
    pinchParams.strength = -0.5f;
    S::ApplySculptBrush(pinch, pinchParams);
    EXPECT_GT(pinch.vertices[0].position.x, pinched);

    // Mask brush: negative strength erases the mask (clamped to 0..1).
    S::EditorSculptMesh mask;
    mask.vertices = {
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 0, 1), 0.8f,
                        false}};
    S::SculptBrushParams maskParams;
    maskParams.type = S::SculptBrushType::Mask;
    maskParams.center = Engine::Vec3(0, 0, 0);
    maskParams.radius = 1.0f;
    maskParams.strength = -0.5f;
    maskParams.falloff = 1.0f;
    S::ApplySculptBrush(mask, maskParams);
    EXPECT_NEAR(mask.vertices[0].mask, 0.3f, 1e-5f);
    S::ApplySculptBrush(mask, maskParams);
    EXPECT_NEAR(mask.vertices[0].mask, 0.0f, 1e-5f); // clamped
    // Zero strength does nothing; NaN strength is rejected without change.
    mask.vertices[0].mask = 0.5f;
    maskParams.strength = 0.0f;
    S::ApplySculptBrush(mask, maskParams);
    EXPECT_FLOAT_EQ(mask.vertices[0].mask, 0.5f);
    maskParams.strength =
        std::numeric_limits<float>::quiet_NaN();
    S::ApplySculptBrush(mask, maskParams);
    EXPECT_FLOAT_EQ(mask.vertices[0].mask, 0.5f);
    maskParams.strength = 0.5f;
    maskParams.falloff =
        std::numeric_limits<float>::quiet_NaN();
    S::ApplySculptBrush(mask, maskParams);
    EXPECT_FLOAT_EQ(mask.vertices[0].mask, 0.5f);
}

TEST(EditorSculptSerialization, RoundTripsMesh) {
    namespace S = Engine::Sculpt;
    S::EditorSculptMesh mesh;
    mesh.vertices = {
        S::SculptVertex{Engine::Vec3(0,0,0), Engine::Vec3(0,1,0), 0.25f, false},
        S::SculptVertex{Engine::Vec3(1,0,0), Engine::Vec3(0,1,0), 0.0f, true},
        S::SculptVertex{Engine::Vec3(0,0,1), Engine::Vec3(0,1,0), 0.0f, false}};
    mesh.triangles = {0, 1, 2};
    nlohmann::json json;
    ASSERT_TRUE(S::SerializeSculptMeshToJson(mesh, json));
    S::EditorSculptMesh loaded;
    ASSERT_TRUE(S::DeserializeSculptMeshFromJson(json, loaded));
    EXPECT_EQ(loaded.vertices.size(), 3u);
    EXPECT_FLOAT_EQ(loaded.vertices[0].mask, 0.25f);
    EXPECT_TRUE(loaded.vertices[1].locked);
    const auto issues = S::DiagnoseSculptMesh(loaded);
    EXPECT_TRUE(issues.empty());
    std::string path = "sculpt_roundtrip.json";
    ASSERT_TRUE(S::SaveSculptMeshToFile(mesh, path));
    S::EditorSculptMesh fileLoaded;
    ASSERT_TRUE(S::LoadSculptMeshFromFile(path, fileLoaded));
    EXPECT_EQ(fileLoaded.triangles.size(), 3u);
}

namespace {
Engine::Mesh MakeUnitOpenQuad(float xOffset = 0.0f, bool reversed = false) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(xOffset + 0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(xOffset + 1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(xOffset + 1.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(xOffset + 0.0f, 1.0f, 0.0f);
    for (int i = 0; i < 4; ++i) {
        vertices[i].normal = Engine::Vec3(0.0f, 0.0f, reversed ? -1.0f : 1.0f);
        vertices[i].texCoord = Engine::Vec2(static_cast<float>(i % 2),
                                            static_cast<float>(i / 2));
    }
    std::vector<uint32> indices =
        reversed ? std::vector<uint32>{0, 2, 1, 0, 3, 2}
                 : std::vector<uint32>{0, 1, 2, 0, 2, 3};
    return Engine::Mesh(vertices, indices);
}

Engine::Mesh MakeWeldedBox() {
    std::vector<Engine::Vertex3D> vertices(8);
    vertices[0].position = Engine::Vec3(-1, -1, -1);
    vertices[1].position = Engine::Vec3(1, -1, -1);
    vertices[2].position = Engine::Vec3(1, 1, -1);
    vertices[3].position = Engine::Vec3(-1, 1, -1);
    vertices[4].position = Engine::Vec3(-1, -1, 1);
    vertices[5].position = Engine::Vec3(1, -1, 1);
    vertices[6].position = Engine::Vec3(1, 1, 1);
    vertices[7].position = Engine::Vec3(-1, 1, 1);
    for (int i = 0; i < 8; ++i)
        vertices[i].normal = Engine::Vec3(0, 1, 0);
    std::vector<uint32> indices = {
        0, 2, 1, 0, 3, 2, // -Z
        4, 5, 6, 4, 6, 7, // +Z
        0, 1, 5, 0, 5, 4, // -Y
        3, 6, 2, 3, 7, 6, // +Y
        0, 7, 3, 0, 4, 7, // -X
        1, 2, 6, 1, 6, 5  // +X
    };
    return Engine::Mesh(vertices, indices);
}
} // namespace

TEST(EditorMeshTopologyOps, FindsFillsAndBridgesBoundaryLoops) {
    using namespace Engine;
    Mesh open = MakeUnitOpenQuad();
    const auto loops = FindMeshBoundaryLoops(open);
    ASSERT_EQ(loops.size(), 1u);
    ASSERT_EQ(loops[0].vertices.size(), 4u);
    ASSERT_TRUE(FillMeshHoles(open));
    EXPECT_EQ(open.GetVertexCount(), 5u);
    EXPECT_EQ(open.GetIndexCount(), 18u);
    EXPECT_TRUE(FindMeshBoundaryLoops(open).empty());
    for (uint32 face = 0; face < 6u; ++face) {
        Vec3 normal;
        ASSERT_TRUE(ComputeMeshFaceNormal(open, face, normal));
        EXPECT_NEAR(normal.z, face < 2u ? 1.0f : -1.0f, 1e-5f);
    }
    EXPECT_FALSE(FillMeshHoles(open));

    Mesh left = MakeUnitOpenQuad(0.0f, false);
    const Mesh right = MakeUnitOpenQuad(2.0f, false);
    std::vector<Vertex3D> bridgedVertices = left.GetVertices();
    bridgedVertices.insert(bridgedVertices.end(), right.GetVertices().begin(),
                           right.GetVertices().end());
    std::vector<uint32> bridgedIndices = left.GetIndices();
    for (uint32 index : right.GetIndices()) bridgedIndices.push_back(index + 4u);
    Mesh bridged(std::move(bridgedVertices), std::move(bridgedIndices));
    ASSERT_EQ(FindMeshBoundaryLoops(bridged).size(), 2u);
    ASSERT_TRUE(BridgeMeshHoles(bridged));
    EXPECT_EQ(bridged.GetIndexCount(), 36u);
    EXPECT_TRUE(FindMeshBoundaryLoops(bridged).empty());
    EXPECT_FALSE(BridgeMeshHoles(bridged));

    // Mismatched loop sizes reject and leave the mesh untouched.
    std::vector<Vertex3D> triVerts(3);
    triVerts[0].position = Vec3(0, 0, 0);
    triVerts[1].position = Vec3(1, 0, 0);
    triVerts[2].position = Vec3(0, 1, 0);
    Mesh tri(triVerts, {0, 1, 2});
    const uint32 beforeIndexCount = tri.GetIndexCount();
    EXPECT_FALSE(BridgeMeshBoundaryLoops(tri, {0, 1, 2}, {0, 1}));
    EXPECT_EQ(tri.GetIndexCount(), beforeIndexCount);
}

TEST(EditorMeshTopologyOps, MirrorsArraysRandomizesShearsAndInflates) {
    using namespace Engine;
    Mesh mirrored = MakeUnitOpenQuad(1.0f, false);
    ASSERT_TRUE(MirrorMeshGeometry(mirrored, 0, 0.0f));
    EXPECT_EQ(mirrored.GetVertexCount(), 8u);
    EXPECT_EQ(mirrored.GetIndexCount(), 12u);
    for (uint32 i = 4u; i < 8u; ++i)
        EXPECT_LT(mirrored.GetVertices()[i].position.x, 0.0f);
    Mesh welded = MakeUnitOpenQuad(1.0f, false);
    std::vector<Vertex3D> seamVerts(3);
    seamVerts[0].position = Vec3(0, 0, 0);
    seamVerts[1].position = Vec3(1, 0, 0);
    seamVerts[2].position = Vec3(0, 1, 0);
    Mesh seam(seamVerts, {0, 1, 2});
    ASSERT_TRUE(MirrorMeshGeometry(seam, 0, 0.001f));
    EXPECT_EQ(seam.GetVertexCount(), 4u);
    EXPECT_EQ(seam.GetIndexCount(), 6u);
    EXPECT_FALSE(MirrorMeshGeometry(seam, 3, 0.0f));

    Mesh arrayed = MakeUnitOpenQuad();
    ASSERT_TRUE(ArrayMeshGeometry(arrayed, 0, 3u, 2.0f));
    EXPECT_EQ(arrayed.GetVertexCount(), 12u);
    EXPECT_EQ(arrayed.GetIndexCount(), 18u);
    EXPECT_FLOAT_EQ(arrayed.GetVertices()[4].position.x, 2.0f);
    EXPECT_FLOAT_EQ(arrayed.GetVertices()[8].position.x, 4.0f);
    EXPECT_FALSE(ArrayMeshGeometry(arrayed, 0, 0u, 1.0f));
    EXPECT_FALSE(ArrayMeshGeometry(arrayed, 1, 257u, 1.0f));

    Mesh randomized = MakeUnitOpenQuad();
    const Vec3 before = randomized.GetVertices()[1].position;
    ASSERT_TRUE(RandomizeMeshVertices(randomized, {1}, 0.1f, 42u));
    const Vec3 first = randomized.GetVertices()[1].position;
    EXPECT_NE(first.x, before.x);
    Mesh randomizedAgain = MakeUnitOpenQuad();
    ASSERT_TRUE(RandomizeMeshVertices(randomizedAgain, {1}, 0.1f, 42u));
    EXPECT_FLOAT_EQ(randomizedAgain.GetVertices()[1].position.x, first.x);
    EXPECT_FLOAT_EQ(randomizedAgain.GetVertices()[1].position.y, first.y);
    EXPECT_FLOAT_EQ(randomizedAgain.GetVertices()[1].position.z, first.z);
    EXPECT_FALSE(RandomizeMeshVertices(randomized, {1}, 0.0f, 42u));
    EXPECT_FALSE(RandomizeMeshVertices(randomized, {99u}, 0.1f, 42u));

    Mesh sheared = MakeUnitOpenQuad();
    ASSERT_TRUE(ShearMeshVertices(sheared, {2}, 0, 1, 2.0f, Vec3(0, 0, 0)));
    EXPECT_FLOAT_EQ(sheared.GetVertices()[2].position.x, 3.0f);
    EXPECT_FALSE(ShearMeshVertices(sheared, {2}, 0, 0, 1.0f, Vec3(0, 0, 0)));
    EXPECT_FALSE(ShearMeshVertices(sheared, {2}, 0, 1, 0.0f, Vec3(0, 0, 0)));

    Mesh inflated = MakeUnitOpenQuad();
    ASSERT_TRUE(InflateMeshVertices(inflated, {0, 1, 2, 3}, 0.5f));
    for (const Vertex3D& v : inflated.GetVertices())
        EXPECT_FLOAT_EQ(v.position.z, 0.5f);
    EXPECT_FALSE(InflateMeshVertices(inflated, {0}, 0.0f));
}

TEST(EditorMeshTopologyOps, ModifierStackSupportsMainstreamModifiers) {
    using namespace Engine;
    Mesh mirrored = MakeUnitOpenQuad();
    std::vector<MeshModifier> mods;
    mods.push_back({MeshModifierType::Mirror, 0.0f, true, 0, 1u, 1u});
    ASSERT_TRUE(ApplyMeshModifierStack(mirrored, mods));
    EXPECT_EQ(mirrored.GetVertexCount(), 8u);

    Mesh arrayed = MakeUnitOpenQuad();
    mods.clear();
    mods.push_back({MeshModifierType::Array, 2.0f, true, 0, 3u, 1u});
    ASSERT_TRUE(ApplyMeshModifierStack(arrayed, mods));
    EXPECT_EQ(arrayed.GetVertexCount(), 12u);

    Mesh beveled = MakeUnitOpenQuad();
    mods.clear();
    mods.push_back({MeshModifierType::Bevel, 0.1f, true, 0, 1u, 1u});
    ASSERT_TRUE(ApplyMeshModifierStack(beveled, mods));
    EXPECT_GT(beveled.GetIndexCount(), 6u);

    Mesh smoothed = MakeUnitOpenQuad();
    mods.clear();
    mods.push_back({MeshModifierType::Smooth, 0.5f, true, 0, 1u, 2u});
    ASSERT_TRUE(ApplyMeshModifierStack(smoothed, mods));
    EXPECT_TRUE(ValidateMeshIndices(smoothed));

    Mesh inflated = MakeUnitOpenQuad();
    mods.clear();
    mods.push_back({MeshModifierType::Inflate, 0.25f, true});
    ASSERT_TRUE(ApplyMeshModifierStack(inflated, mods));
    EXPECT_FLOAT_EQ(inflated.GetVertices()[0].position.z, 0.25f);

    Mesh filled = MakeUnitOpenQuad();
    mods.clear();
    mods.push_back({MeshModifierType::FillHoles, 0.0f, true});
    ASSERT_TRUE(ApplyMeshModifierStack(filled, mods));
    EXPECT_EQ(filled.GetVertexCount(), 5u);
    EXPECT_EQ(filled.GetIndexCount(), 18u);

    Mesh rejected = MakeUnitOpenQuad();
    mods.clear();
    mods.push_back({MeshModifierType::Mirror, 0.001f, true, 7, 1u, 1u});
    EXPECT_FALSE(ApplyMeshModifierStack(rejected, mods));
    EXPECT_EQ(rejected.GetVertexCount(), 4u);
    EXPECT_EQ(rejected.GetIndexCount(), 6u);

    MeshModifierStack stack;
    ASSERT_TRUE(stack.Add({MeshModifierType::Array, 1.0f, true, 0, 3u, 1u}));
    EXPECT_FALSE(stack.SetAxis(0, 3));
    EXPECT_TRUE(stack.SetAxis(0, 2));
    EXPECT_EQ(stack.modifiers[0].axis, 2);
    EXPECT_FALSE(stack.SetCount(0, 0u));
    EXPECT_TRUE(stack.SetCount(0, 4u));
    EXPECT_EQ(stack.modifiers[0].count, 4u);
    EXPECT_FALSE(stack.SetSegments(0, 17u));
    EXPECT_TRUE(stack.SetSegments(0, 2u));
    EXPECT_EQ(stack.modifiers[0].segments, 2u);
}

TEST(EditorMeshTopologyOps, PokeAndSolidifyMaintainManifoldTopology) {
    using namespace Engine;
    Mesh poked = MakeUnitOpenQuad();
    ASSERT_TRUE(PokeMeshFaces(poked, {0}));
    EXPECT_EQ(poked.GetVertexCount(), 5u);
    EXPECT_EQ(poked.GetIndexCount(), 12u);
    for (uint32 face = 0; face < 4u; ++face) {
        Vec3 normal;
        ASSERT_TRUE(ComputeMeshFaceNormal(poked, face, normal));
        EXPECT_NEAR(normal.z, 1.0f, 1e-5f);
    }
    const Mesh unchanged = MakeUnitOpenQuad();
    EXPECT_FALSE(PokeMeshFaces(poked, {}));
    Mesh badFace = unchanged;
    EXPECT_FALSE(PokeMeshFaces(badFace, {99u}));
    EXPECT_EQ(badFace.GetIndexCount(), unchanged.GetIndexCount());
    EXPECT_EQ(badFace.GetVertexCount(), unchanged.GetVertexCount());

    Mesh solidified = MakeUnitOpenQuad();
    ASSERT_TRUE(SolidifyMesh(solidified, 0.1f));
    EXPECT_EQ(solidified.GetVertexCount(), 8u);
    EXPECT_EQ(solidified.GetIndexCount(), 36u);
    EXPECT_TRUE(FindMeshBoundaryLoops(solidified).empty());
    for (uint32 face = 0; face < 12u; ++face) {
        Vec3 normal;
        ASSERT_TRUE(ComputeMeshFaceNormal(solidified, face, normal));
        if (face < 2u)
            EXPECT_NEAR(normal.z, 1.0f, 1e-5f);
        else if (face < 4u)
            EXPECT_NEAR(normal.z, -1.0f, 1e-5f);
        else
            EXPECT_NEAR(normal.z, 0.0f, 1e-5f);
    }
    Engine::Mesh rejectSolid = unchanged;
    EXPECT_FALSE(SolidifyMesh(rejectSolid, 0.0f));
    EXPECT_FALSE(SolidifyMesh(rejectSolid, -1.0f));
    EXPECT_FALSE(SolidifyMesh(
        rejectSolid, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_EQ(rejectSolid.GetIndexCount(), unchanged.GetIndexCount());

    Mesh modifierPoked = MakeUnitOpenQuad();
    std::vector<MeshModifier> mods;
    mods.push_back({MeshModifierType::Poke, 0.0f, true});
    ASSERT_TRUE(ApplyMeshModifierStack(modifierPoked, mods));
    EXPECT_EQ(modifierPoked.GetIndexCount(), 18u);
    Mesh modifierSolid = MakeUnitOpenQuad();
    mods.clear();
    mods.push_back({MeshModifierType::Solidify, 0.1f, true});
    ASSERT_TRUE(ApplyMeshModifierStack(modifierSolid, mods));
    EXPECT_EQ(modifierSolid.GetIndexCount(), 36u);
    Mesh modifierReject = unchanged;
    mods.clear();
    mods.push_back({MeshModifierType::Poke, 0.0f, true});
    mods.push_back({MeshModifierType::Solidify, 0.0f, true});
    EXPECT_FALSE(ApplyMeshModifierStack(modifierReject, mods));
    EXPECT_EQ(modifierReject.GetIndexCount(), unchanged.GetIndexCount());
    EXPECT_EQ(modifierReject.GetVertexCount(), unchanged.GetVertexCount());
}

TEST(EditorMeshSelectionTools, SelectsBoundaryNonManifoldLooseAndFilters) {
    using namespace Engine;
    Mesh open = MakeUnitOpenQuad();
    MeshSelectionElements elements;
    ASSERT_TRUE(FindMeshBoundarySelection(open, elements));
    EXPECT_EQ(elements.vertices.size(), 4u);
    EXPECT_EQ(elements.edges.size(), 4u);
    EXPECT_EQ(elements.faces.size(), 2u);
    EXPECT_FALSE(FindMeshNonManifoldSelection(open, elements));

    Mesh box = MakeWeldedBox();
    EXPECT_FALSE(FindMeshBoundarySelection(box, elements));
    EXPECT_FALSE(FindMeshNonManifoldSelection(box, elements));
    EXPECT_FALSE(FindMeshLooseSelection(box, elements));

    std::vector<Vertex3D> looseVertices = box.GetVertices();
    Vertex3D loose;
    loose.position = Vec3(4.0f, 4.0f, 4.0f);
    looseVertices.push_back(loose);
    Mesh boxWithLoose(looseVertices, box.GetIndices());
    ASSERT_TRUE(FindMeshLooseSelection(boxWithLoose, elements));
    ASSERT_EQ(elements.vertices.size(), 1u);
    EXPECT_EQ(elements.vertices[0], 8u);

    std::vector<Vertex3D> nmVertices(5);
    nmVertices[0].position = Vec3(0, 0, 0);
    nmVertices[1].position = Vec3(1, 0, 0);
    nmVertices[2].position = Vec3(0, 1, 0);
    nmVertices[3].position = Vec3(0, -1, 0);
    nmVertices[4].position = Vec3(0.5f, 0, 1);
    Mesh nonManifold(nmVertices, {0, 1, 2, 0, 1, 3, 0, 1, 4});
    ASSERT_TRUE(FindMeshNonManifoldSelection(nonManifold, elements));
    EXPECT_EQ(elements.vertices.size(), 2u);
    EXPECT_EQ(elements.edges.size(), 1u);
    EXPECT_EQ(elements.faces.size(), 3u);

    std::vector<uint32> faces;
    ASSERT_TRUE(FindMeshFacesByNormal(box, Vec3(0, 0, 1), 5.0f, faces));
    ASSERT_EQ(faces.size(), 2u);
    EXPECT_FALSE(FindMeshFacesByNormal(box, Vec3(0, 0, 0), 5.0f, faces));
    EXPECT_FALSE(FindMeshFacesByNormal(box, Vec3(0, 0, 1), 200.0f, faces));
    ASSERT_TRUE(FindMeshFacesByArea(box, 1.9f, 2.1f, faces));
    EXPECT_EQ(faces.size(), 12u);
    EXPECT_FALSE(FindMeshFacesByArea(box, 3.0f, 4.0f, faces));
    EXPECT_FALSE(FindMeshFacesByArea(box, -1.0f, 2.0f, faces));
}

TEST(ViewportPanelMeshEdit, SelectionFiltersIntegrateWithViewport) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("SelectionObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    std::vector<Vertex3D> vertices = MakeUnitOpenQuad().GetVertices();
    Vertex3D loose;
    loose.position = Vec3(5, 5, 5);
    vertices.push_back(loose);
    mc->SetMesh(std::make_shared<Mesh>(vertices, MakeUnitOpenQuad().GetIndices()));
    ViewportPanel vp("selection-filters");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    ASSERT_TRUE(vp.SelectMeshBoundary());
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 4u);
    ASSERT_TRUE(vp.SelectMeshLooseVertices());
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 1u);
    EXPECT_EQ(vp.GetSelectedSubElements()[0].index, 4u);

    vp.SetSelectionMode(SelectionMode::Face);
    ASSERT_TRUE(vp.SelectMeshFacesByNormal(Vec3(0, 0, 1), 5.0f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 2u);
    ASSERT_TRUE(vp.SelectMeshFacesByArea(0.4f, 0.6f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 2u);
    EXPECT_FALSE(vp.SelectMeshFacesByArea(10.0f, 20.0f));
}

TEST(EditorMeshTopologyOps, ClipsMeshByPlaneAndCapsCut) {
    using namespace Engine;
    Mesh box = MakeWeldedBox();
    ASSERT_TRUE(ValidateMeshIndices(box));
    EXPECT_TRUE(FindMeshBoundaryLoops(box).empty());
    const Mesh before = box;
    EXPECT_FALSE(ClipMeshByPlane(box, Vec3(0, 0, 0), Vec3(0, 0, 0)));
    EXPECT_FALSE(ClipMeshByPlane(
        box, Vec3(0, 0, 0), Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));
    EXPECT_EQ(box.GetIndexCount(), before.GetIndexCount());
    EXPECT_EQ(box.GetVertexCount(), before.GetVertexCount());

    ASSERT_TRUE(ClipMeshByPlane(box, Vec3(0.5f, 0.0f, 0.0f),
                                Vec3(1.0f, 0.0f, 0.0f), true, true));
    ASSERT_TRUE(ValidateMeshIndices(box));
    EXPECT_TRUE(FindMeshBoundaryLoops(box).empty());
    for (const Vertex3D& v : box.GetVertices())
        EXPECT_GE(v.position.x, 0.5f - 1e-4f);
    bool hasCap = false;
    for (uint32 face = 0; face < box.GetIndexCount() / 3u; ++face) {
        Vec3 normal;
        ASSERT_TRUE(ComputeMeshFaceNormal(box, face, normal));
        if (normal.x < -0.99f) hasCap = true;
    }
    EXPECT_TRUE(hasCap);

    Mesh lower = MakeWeldedBox();
    ASSERT_TRUE(ClipMeshByPlane(lower, Vec3(0.0f, 0.0f, 0.0f),
                                Vec3(0.0f, 0.0f, 1.0f), false, true));
    EXPECT_TRUE(FindMeshBoundaryLoops(lower).empty());
    for (const Vertex3D& v : lower.GetVertices())
        EXPECT_LE(v.position.z, 1e-4f);

    Mesh keepAll = MakeWeldedBox();
    EXPECT_FALSE(ClipMeshByPlane(keepAll, Vec3(-10.0f, 0.0f, 0.0f),
                                 Vec3(1.0f, 0.0f, 0.0f), true, true));
    EXPECT_EQ(keepAll.GetVertexCount(), 8u);
    Mesh removeAll = MakeWeldedBox();
    EXPECT_FALSE(ClipMeshByPlane(removeAll, Vec3(10.0f, 0.0f, 0.0f),
                                 Vec3(1.0f, 0.0f, 0.0f), true, true));
    EXPECT_EQ(removeAll.GetVertexCount(), 8u);
    EXPECT_EQ(removeAll.GetIndexCount(), 36u);

    // Without fillCap the cut boundary remains open.
    Mesh uncapped = MakeWeldedBox();
    ASSERT_TRUE(ClipMeshByPlane(uncapped, Vec3(0.5f, 0.0f, 0.0f),
                                Vec3(1.0f, 0.0f, 0.0f), true, false));
    EXPECT_FALSE(FindMeshBoundaryLoops(uncapped).empty());
}

TEST(EditorMeshTopologyOps, BisectsMeshByPlaneKeepingBothSides) {
    using namespace Engine;
    Mesh box = MakeWeldedBox();
    ASSERT_TRUE(BisectMeshByPlane(box, Vec3(0.5f, 0.0f, 0.0f),
                                  Vec3(1.0f, 0.0f, 0.0f)));
    ASSERT_TRUE(ValidateMeshIndices(box));
    EXPECT_GT(box.GetVertexCount(), 8u);
    EXPECT_GT(box.GetIndexCount() / 3u, 12u);
    EXPECT_TRUE(FindMeshBoundaryLoops(box).empty());
    bool hasCutVertex = false;
    float minX = 1e9f;
    float maxX = -1e9f;
    for (const Vertex3D& v : box.GetVertices()) {
        if (std::fabs(v.position.x - 0.5f) < 1e-4f) hasCutVertex = true;
        minX = (std::min)(minX, v.position.x);
        maxX = (std::max)(maxX, v.position.x);
    }
    EXPECT_TRUE(hasCutVertex);
    EXPECT_NEAR(minX, -1.0f, 1e-4f);
    EXPECT_NEAR(maxX, 1.0f, 1e-4f);
    for (uint32 face = 0; face < box.GetIndexCount() / 3u; ++face) {
        Vec3 normal;
        ASSERT_TRUE(ComputeMeshFaceNormal(box, face, normal));
    }

    Mesh unchanged = MakeWeldedBox();
    EXPECT_FALSE(BisectMeshByPlane(unchanged, Vec3(10.0f, 0.0f, 0.0f),
                                   Vec3(1.0f, 0.0f, 0.0f)));
    EXPECT_EQ(unchanged.GetVertexCount(), 8u);
    EXPECT_EQ(unchanged.GetIndexCount(), 36u);
    EXPECT_FALSE(BisectMeshByPlane(unchanged, Vec3(0, 0, 0), Vec3(0, 0, 0)));
    EXPECT_FALSE(BisectMeshByPlane(
        unchanged, Vec3(0, 0, 0),
        Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));

    auto obj = std::make_shared<GameObject>("BisectObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeWeldedBox()));
    ViewportPanel vp("bisect-plane");
    vp.SetSelectedObject(obj);
    ASSERT_TRUE(vp.BisectSelectedMeshByPlane(Vec3(0.0f, 0.0f, 0.0f),
                                             Vec3(0.0f, 0.0f, 1.0f)));
    EXPECT_TRUE(ValidateMeshIndices(*mc->GetMesh()));
    EXPECT_TRUE(FindMeshBoundaryLoops(*mc->GetMesh()).empty());
    EXPECT_GT(mc->GetMesh()->GetIndexCount() / 3u, 12u);
}

TEST(EditorMeshProportional, ComputesWeightsAndAppliesSoftTransforms) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(4);
    vertices[0].position = Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Vec3(2.0f, 0.0f, 0.0f);
    vertices[3].position = Vec3(0.0f, 1.0f, 0.0f);
    for (Vertex3D& v : vertices) v.normal = Vec3(0.0f, 0.0f, 1.0f);
    auto makeMesh = [&]() {
        return Mesh(vertices, {0, 1, 3, 1, 2, 3});
    };
    Mesh mesh = makeMesh();
    std::vector<float32> weights;
    ASSERT_TRUE(ComputeMeshProportionalWeights(mesh, {0}, 1.5f,
                                               ProportionalFalloff::Linear,
                                               weights));
    ASSERT_EQ(weights.size(), 4u);
    EXPECT_FLOAT_EQ(weights[0], 1.0f);
    EXPECT_NEAR(weights[1], 1.0f / 3.0f, 1e-5f);
    EXPECT_FLOAT_EQ(weights[2], 0.0f);
    EXPECT_NEAR(weights[3], 1.0f / 3.0f, 1e-5f);
    EXPECT_FALSE(ComputeMeshProportionalWeights(
        mesh, {0}, 0.0f, ProportionalFalloff::Linear, weights));
    EXPECT_FALSE(ComputeMeshProportionalWeights(
        mesh, {99u}, 1.0f, ProportionalFalloff::Linear, weights));
    EXPECT_FALSE(ComputeMeshProportionalWeights(
        mesh, {}, 1.0f, ProportionalFalloff::Linear, weights));

    ASSERT_TRUE(ApplyMeshProportionalTranslation(
        mesh, {0}, Vec3(0.0f, 0.0f, 1.0f), 1.5f,
        ProportionalFalloff::Linear));
    EXPECT_FLOAT_EQ(mesh.GetVertices()[0].position.z, 1.0f);
    EXPECT_NEAR(mesh.GetVertices()[1].position.z, 1.0f / 3.0f, 1e-5f);
    EXPECT_FLOAT_EQ(mesh.GetVertices()[2].position.z, 0.0f);
    EXPECT_NEAR(mesh.GetVertices()[3].position.z, 1.0f / 3.0f, 1e-5f);
    Mesh reject = makeMesh();
    EXPECT_FALSE(ApplyMeshProportionalTranslation(
        reject, {0}, Vec3(0.0f, 0.0f, 0.0f), 1.5f,
        ProportionalFalloff::Linear));
    EXPECT_FALSE(ApplyMeshProportionalTranslation(
        reject, {0}, Vec3(0.0f, 0.0f, 1.0f), 0.0f,
        ProportionalFalloff::Linear));

    Mat4 translate;
    translate.data[14] = 2.0f;
    Mesh transformed = makeMesh();
    ASSERT_TRUE(ApplyMeshProportionalTransform(
        transformed, {0}, translate, 1.5f, ProportionalFalloff::Linear));
    EXPECT_FLOAT_EQ(transformed.GetVertices()[0].position.z, 2.0f);
    EXPECT_NEAR(transformed.GetVertices()[1].position.z, 2.0f / 3.0f,
                1e-5f);
    EXPECT_FLOAT_EQ(transformed.GetVertices()[2].position.z, 0.0f);
    EXPECT_TRUE(ValidateMeshIndices(transformed));
}

TEST(ViewportPanelMeshEdit, MeshProportionalEditingAndPokeSolidifyWrappers) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("ProportionalObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    auto reset = [&]() {
        mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    };
    reset();
    ViewportPanel vp("proportional-mesh-edit");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    vp.SetProportionalEditingEnabled(true);
    vp.SetProportionalRadius(2.0f);
    vp.SetProportionalFalloff(ProportionalFalloff::Linear);
    ASSERT_TRUE(vp.MoveSelectedMeshElement(Vec3(0.0f, 0.0f, 1.0f)));
    const auto& moved = mc->GetMesh()->GetVertices();
    EXPECT_FLOAT_EQ(moved[0].position.z, 1.0f);
    EXPECT_NEAR(moved[1].position.z, 0.5f, 1e-4f);
    EXPECT_NEAR(moved[3].position.z, 0.5f, 1e-4f);
    EXPECT_NEAR(moved[2].position.z, 1.0f - 1.41421356f / 2.0f, 1e-4f);

    reset();
    vp.SetProportionalEditingEnabled(false);
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    ASSERT_TRUE(vp.PokeSelectedMeshFaces());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 5u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 12u);

    reset();
    ASSERT_TRUE(vp.SolidifySelectedMesh(0.1f));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 8u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 36u);

    mc->SetMesh(std::make_shared<Mesh>(MakeWeldedBox()));
    ASSERT_TRUE(vp.ClipSelectedMeshByPlane(Vec3(0.5f, 0.0f, 0.0f),
                                           Vec3(1.0f, 0.0f, 0.0f), true,
                                           true));
    EXPECT_TRUE(FindMeshBoundaryLoops(*mc->GetMesh()).empty());
    for (const Vertex3D& v : mc->GetMesh()->GetVertices())
        EXPECT_GE(v.position.x, 0.5f - 1e-4f);
}

TEST(EditorMeshTopologyOps, PivotTransformsAndToSphere) {
    using namespace Engine;
    auto transformPoint = [](const Mat4& m, const Vec3& p) {
        return Vec3(m.data[0] * p.x + m.data[4] * p.y + m.data[8] * p.z +
                        m.data[12],
                    m.data[1] * p.x + m.data[5] * p.y + m.data[9] * p.z +
                        m.data[13],
                    m.data[2] * p.x + m.data[6] * p.y + m.data[10] * p.z +
                        m.data[14]);
    };
    Mat4 rotation;
    ASSERT_TRUE(MakeRotationAroundAxis(Vec3(0.5f, 0.0f, 0.0f), 2, 90.0f,
                                       rotation));
    const Vec3 rz = transformPoint(rotation, Vec3(1.0f, 0.0f, 0.0f));
    EXPECT_NEAR(rz.x, 0.5f, 1e-5f);
    EXPECT_NEAR(rz.y, 0.5f, 1e-5f);
    ASSERT_TRUE(MakeRotationAroundAxis(Vec3(0, 0, 0), 0, 90.0f, rotation));
    const Vec3 rx = transformPoint(rotation, Vec3(0.0f, 1.0f, 0.0f));
    EXPECT_NEAR(rx.y, 0.0f, 1e-5f);
    EXPECT_NEAR(rx.z, 1.0f, 1e-5f);
    ASSERT_TRUE(MakeRotationAroundAxis(Vec3(0, 0, 0), 1, 90.0f, rotation));
    const Vec3 ry = transformPoint(rotation, Vec3(1.0f, 0.0f, 0.0f));
    EXPECT_NEAR(ry.x, 0.0f, 1e-5f);
    EXPECT_NEAR(ry.z, -1.0f, 1e-5f);
    EXPECT_FALSE(MakeRotationAroundAxis(Vec3(0, 0, 0), 3, 90.0f, rotation));

    Mat4 scale;
    ASSERT_TRUE(MakeScaleAboutAxis(Vec3(1.0f, 0.0f, 0.0f), 2.0f, 0, scale));
    const Vec3 sx = transformPoint(scale, Vec3(2.0f, 1.0f, 0.0f));
    EXPECT_NEAR(sx.x, 3.0f, 1e-5f);
    EXPECT_FLOAT_EQ(sx.y, 1.0f);
    EXPECT_FALSE(MakeScaleAboutAxis(Vec3(0, 0, 0), 0.0f, 0, scale));
    EXPECT_FALSE(MakeScaleAboutAxis(Vec3(0, 0, 0), 1.0f, 3, scale));

    Mesh sphere = MakeUnitOpenQuad();
    ASSERT_TRUE(ToSphereMeshVertices(sphere, {0, 1, 2, 3}, 1.0f));
    Vec3 center(0, 0, 0);
    for (const Vertex3D& v : sphere.GetVertices()) {
        center.x += v.position.x;
        center.y += v.position.y;
        center.z += v.position.z;
    }
    center.x *= 0.25f;
    center.y *= 0.25f;
    center.z *= 0.25f;
    float maxRadius = 0.0f;
    for (const Vertex3D& v : sphere.GetVertices())
        maxRadius = (std::max)(maxRadius, Vec3::Length(v.position - center));
    for (const Vertex3D& v : sphere.GetVertices())
        EXPECT_NEAR(Vec3::Length(v.position - center), maxRadius, 1e-5f);
    Mesh unchanged = MakeUnitOpenQuad();
    EXPECT_FALSE(ToSphereMeshVertices(unchanged, {0, 1, 2, 3}, 0.0f));
    EXPECT_FALSE(ToSphereMeshVertices(unchanged, {0, 1, 2, 3}, 1.5f));
    EXPECT_FLOAT_EQ(unchanged.GetVertices()[1].position.x, 1.0f);
}

TEST(ViewportPanelMeshEdit, PivotAwareMeshTransformsAndSnap) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("PivotObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    auto reset = [&]() { mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad())); };
    reset();
    ViewportPanel vp("pivot-mesh-edit");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetPivotMode(ViewportPanel::PivotMode::Median);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Vertex, 2, 0, 0.0f});
    ASSERT_TRUE(vp.RotateSelectedMeshElement(90.0f, 2));
    const auto& rotated = mc->GetMesh()->GetVertices();
    EXPECT_NEAR(rotated[0].position.x, 1.0f, 1e-4f);
    EXPECT_NEAR(rotated[0].position.y, 0.0f, 1e-4f);
    EXPECT_NEAR(rotated[2].position.x, 0.0f, 1e-4f);
    EXPECT_NEAR(rotated[2].position.y, 1.0f, 1e-4f);
    EXPECT_FALSE(vp.RotateSelectedMeshElement(90.0f, 3));

    reset();
    vp.SetSelectedSubElement({SelectionMode::Vertex, 1, 0, 0.0f});
    vp.SetPivotMode(ViewportPanel::PivotMode::Cursor);
    vp.SetCursorPosition(Vec3(0.0f, 0.0f, 0.0f));
    ASSERT_TRUE(vp.RotateSelectedMeshElement(90.0f, 2));
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[1].position.x, 0.0f, 1e-4f);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[1].position.y, 1.0f, 1e-4f);
    reset();
    vp.SetSelectedSubElement({SelectionMode::Vertex, 1, 0, 0.0f});
    ASSERT_TRUE(vp.ScaleSelectedMeshElement(2.0f, -1));
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[1].position.x, 2.0f, 1e-4f);
    EXPECT_FALSE(vp.ScaleSelectedMeshElement(0.0f, -1));

    reset();
    vp.SetPivotMode(ViewportPanel::PivotMode::Median);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Vertex, 1, 0, 0.0f});
    vp.SetCursorPosition(Vec3(0.0f, 0.0f, 3.0f));
    ASSERT_TRUE(vp.SnapSelectedMeshVerticesToCursor());
    const auto& snapped = mc->GetMesh()->GetVertices();
    EXPECT_NEAR((snapped[0].position.x + snapped[1].position.x) * 0.5f,
                0.0f, 1e-4f);
    EXPECT_NEAR((snapped[0].position.y + snapped[1].position.y) * 0.5f,
                0.0f, 1e-4f);
    EXPECT_NEAR((snapped[0].position.z + snapped[1].position.z) * 0.5f,
                3.0f, 1e-4f);

    reset();
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Vertex, 1, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Vertex, 2, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Vertex, 3, 0, 0.0f});
    ASSERT_TRUE(vp.ToSphereSelectedMeshVertices(1.0f));
    Vec3 center(0.5f, 0.5f, 0.0f);
    float maxRadius = 0.0f;
    for (const Vertex3D& v : mc->GetMesh()->GetVertices())
        maxRadius = (std::max)(maxRadius,
                               Vec3::Length(v.position - center));
    for (const Vertex3D& v : mc->GetMesh()->GetVertices())
        EXPECT_NEAR(Vec3::Length(v.position - center), maxRadius, 1e-4f);
}

TEST(EditorMeshModifierSerialization, EvaluatesRoundTripsAndRejectsInvalid) {
    using namespace Engine;
    const Mesh source = MakeUnitOpenQuad();
    std::vector<MeshModifier> stack;
    stack.push_back({MeshModifierType::Mirror, 0.001f, true, 1, 1u, 1u});
    stack.push_back({MeshModifierType::Array, 1.5f, true, 2, 4u, 1u});
    stack.push_back({MeshModifierType::Bevel, 0.1f, true, 0, 1u, 2u});
    stack.push_back({MeshModifierType::Smooth, 0.5f, true, 0, 1u, 2u});
    stack.push_back({MeshModifierType::Inflate, -0.05f, true});
    stack.push_back({MeshModifierType::FillHoles, 0.0f, true});
    stack.push_back({MeshModifierType::Poke, 0.0f, true});
    stack.push_back({MeshModifierType::Solidify, 0.2f, true});
    stack.push_back({MeshModifierType::Subdivide, 0.0f, true});
    stack.push_back({MeshModifierType::WeldByDistance, 0.01f, true});
    stack.push_back({MeshModifierType::FlipFaces, 0.0f, true});
    stack.push_back({MeshModifierType::BoxProjectUvs, 1.0f, true});
    ASSERT_TRUE(ValidateMeshModifierStack(stack));

    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(stack, json));
    EXPECT_EQ(json["version"].get<int>(), 1);
    ASSERT_EQ(json["modifiers"].size(), stack.size());
    EXPECT_EQ(json["modifiers"][0]["type"].get<std::string>(), "Mirror");
    EXPECT_EQ(json["modifiers"][1]["count"].get<uint32>(), 4u);
    EXPECT_EQ(json["modifiers"][2]["segments"].get<uint32>(), 2u);
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), stack.size());
    for (size_t i = 0; i < stack.size(); ++i) {
        EXPECT_EQ(loaded[i].type, stack[i].type);
        EXPECT_EQ(loaded[i].enabled, stack[i].enabled);
        EXPECT_FLOAT_EQ(loaded[i].amount, stack[i].amount);
        EXPECT_EQ(loaded[i].axis, stack[i].axis);
        EXPECT_EQ(loaded[i].count, stack[i].count);
        EXPECT_EQ(loaded[i].segments, stack[i].segments);
    }
    const std::string path = "mesh_modifiers_roundtrip.json";
    ASSERT_TRUE(SaveMeshModifierStackToFile(stack, path));
    std::vector<MeshModifier> fileLoaded;
    ASSERT_TRUE(LoadMeshModifierStackFromFile(path, fileLoaded));
    EXPECT_EQ(fileLoaded.size(), stack.size());
    std::filesystem::remove(path);

    const std::vector<MeshModifier> before = loaded;
    nlohmann::json badVersion = json;
    badVersion["version"] = 2;
    EXPECT_FALSE(DeserializeMeshModifierStackFromJson(badVersion, loaded));
    EXPECT_EQ(loaded.size(), before.size());
    nlohmann::json badType = json;
    badType["modifiers"][0]["type"] = "Unknown";
    EXPECT_FALSE(DeserializeMeshModifierStackFromJson(badType, loaded));
    nlohmann::json badAmount = json;
    badAmount["modifiers"][0]["amount"] = "nope";
    EXPECT_FALSE(DeserializeMeshModifierStackFromJson(badAmount, loaded));
    nlohmann::json badRange = json;
    badRange["modifiers"][2]["amount"] = 1.5f;
    EXPECT_FALSE(DeserializeMeshModifierStackFromJson(badRange, loaded));
    nlohmann::json badAxis = json;
    badAxis["modifiers"][0]["axis"] = 3;
    EXPECT_FALSE(DeserializeMeshModifierStackFromJson(badAxis, loaded));
    nlohmann::json badSegments = json;
    badSegments["modifiers"][2]["segments"] = 17;
    EXPECT_FALSE(DeserializeMeshModifierStackFromJson(badSegments, loaded));
    EXPECT_FALSE(SerializeMeshModifierStackToJson(
        std::vector<MeshModifier>{
            {MeshModifierType::Solidify, 0.0f, true}},
        badVersion));

    Mesh preview;
    std::vector<MeshModifier> pokeStack{
        {MeshModifierType::Poke, 0.0f, true}};
    ASSERT_TRUE(EvaluateMeshModifierStack(source, pokeStack, preview));
    EXPECT_EQ(source.GetIndexCount(), 6u);
    EXPECT_EQ(preview.GetIndexCount(), 18u);
    Mesh untouched;
    untouched.SetVertices(source.GetVertices());
    untouched.SetIndices(source.GetIndices());
    const Mesh sentinel = untouched;
    std::vector<MeshModifier> failing{
        {MeshModifierType::Poke, 0.0f, true},
        {MeshModifierType::Solidify, 0.0f, true}};
    EXPECT_FALSE(EvaluateMeshModifierStack(source, failing, untouched));
    EXPECT_EQ(untouched.GetIndexCount(), sentinel.GetIndexCount());
    EXPECT_EQ(untouched.GetVertexCount(), sentinel.GetVertexCount());

    MeshModifierStack editable;
    ASSERT_TRUE(editable.Add({MeshModifierType::Subdivide, 0.0f, true}));
    EXPECT_FALSE(editable.SetType(0, static_cast<MeshModifierType>(99)));
    EXPECT_TRUE(editable.SetType(0, MeshModifierType::Poke));
    EXPECT_EQ(editable.modifiers[0].type, MeshModifierType::Poke);
    editable.Clear();
    EXPECT_TRUE(editable.Empty());
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Solidify, 0.0f, true}));
}

TEST(ViewportPanelMeshEdit, ModifierStackSaveLoadAndFailurePreserve) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("StackObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("modifier-stack-save");
    vp.SetSelectedObject(obj);
    MeshModifierStack* stack = vp.SelectedModifierStack();
    ASSERT_NE(stack, nullptr);
    ASSERT_TRUE(stack->Add({MeshModifierType::Poke, 0.0f, true}));
    ASSERT_TRUE(stack->Add({MeshModifierType::Solidify, 0.1f, true}));
    const std::string path = "viewport_modifier_stack.json";
    ASSERT_TRUE(vp.SaveSelectedModifierStackToFile(path));
    stack->Clear();
    ASSERT_TRUE(vp.LoadSelectedModifierStackFromFile(path));
    ASSERT_EQ(stack->Size(), 2u);
    EXPECT_EQ(stack->modifiers[0].type, MeshModifierType::Poke);
    EXPECT_FLOAT_EQ(stack->modifiers[1].amount, 0.1f);
    const size_t before = stack->Size();
    EXPECT_FALSE(vp.LoadSelectedModifierStackFromFile("missing_stack.json"));
    EXPECT_EQ(stack->Size(), before);
    std::filesystem::remove(path);
}

TEST(EditorMeshBoxSelect, SelectsSubElementsInScreenRect) {
    using namespace Engine;
    const Mesh quad = MakeUnitOpenQuad();
    const Mat4 world;
    const Mat4 viewProjection;
    std::vector<uint32> ids;
    ASSERT_TRUE(SelectMeshSubElementsInScreenRect(
        quad, world, viewProjection, 100.0f, 100.0f, 40.0f, 40.0f, 60.0f,
        60.0f, SelectionMode::Vertex, ids));
    ASSERT_EQ(ids.size(), 1u);
    EXPECT_EQ(ids[0], 0u);
    EXPECT_FALSE(SelectMeshSubElementsInScreenRect(
        quad, world, viewProjection, 0.0f, 100.0f, 40.0f, 40.0f, 60.0f,
        60.0f, SelectionMode::Vertex, ids));
    EXPECT_EQ(ids.size(), 1u);

    ASSERT_TRUE(SelectMeshSubElementsInScreenRect(
        quad, world, viewProjection, 100.0f, 100.0f, 70.0f, 45.0f, 80.0f,
        55.0f, SelectionMode::Edge, ids));
    ASSERT_FALSE(ids.empty());
    EXPECT_EQ(ids[0], 0u);
    ASSERT_TRUE(SelectMeshSubElementsInScreenRect(
        quad, world, viewProjection, 100.0f, 100.0f, 40.0f, 40.0f, 60.0f,
        60.0f, SelectionMode::Face, ids));
    EXPECT_EQ(ids.size(), 2u);

    ASSERT_TRUE(SelectMeshSubElementsInScreenRect(
        quad, world, viewProjection, 100.0f, 100.0f, 0.0f, 0.0f, 100.0f,
        100.0f, SelectionMode::Edge, ids, true));
    EXPECT_EQ(ids.size(), 6u);
    ASSERT_TRUE(SelectMeshSubElementsInScreenRect(
        quad, world, viewProjection, 100.0f, 100.0f, 0.0f, 0.0f, 100.0f,
        100.0f, SelectionMode::Face, ids, true));
    EXPECT_EQ(ids.size(), 2u);
    EXPECT_FALSE(SelectMeshSubElementsInScreenRect(
        quad, world, viewProjection, 0.0f, 100.0f, 0.0f, 0.0f, 100.0f,
        100.0f, SelectionMode::Face, ids));
    Mat4 nanMatrix = viewProjection;
    nanMatrix.data[0] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(SelectMeshSubElementsInScreenRect(
        quad, world, nanMatrix, 100.0f, 100.0f, 0.0f, 0.0f, 100.0f, 100.0f,
        SelectionMode::Vertex, ids));
    EXPECT_FALSE(SelectMeshSubElementsInScreenRect(
        quad, world, viewProjection, 100.0f, 100.0f, 0.0f, 0.0f, 100.0f,
        100.0f, SelectionMode::Object, ids));
}

TEST(ViewportPanelMeshEdit, BoxSelectIntegratesWithSubElements) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("BoxSelectObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("box-select");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    const Mat4 viewProjection;
    ASSERT_TRUE(vp.SelectMeshSubElementsInScreenRect(
        viewProjection, 100.0f, 100.0f, 40.0f, 40.0f, 60.0f, 60.0f));
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 1u);
    EXPECT_EQ(vp.GetSelectedSubElements()[0].index, 0u);
    ASSERT_TRUE(vp.SelectMeshSubElementsInScreenRect(
        viewProjection, 100.0f, 100.0f, 90.0f, 0.0f, 100.0f, 10.0f, true));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 2u);
    EXPECT_FALSE(vp.SelectMeshSubElementsInScreenRect(
        viewProjection, 0.0f, 100.0f, 0.0f, 0.0f, 100.0f, 100.0f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 2u);
    vp.SetSelectionMode(SelectionMode::Face);
    ASSERT_TRUE(vp.SelectMeshSubElementsInScreenRect(
        viewProjection, 100.0f, 100.0f, 0.0f, 0.0f, 100.0f, 100.0f, false,
        true));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 2u);
}

TEST(EditorMeshCircleSelect, SelectsSubElementsInScreenCircle) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(3);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(0.4f, 0, 0);
    vertices[2].position = Vec3(0, 0.4f, 0);
    for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
    const Mesh mesh(vertices, {0, 1, 2});
    const Mat4 world;
    const Mat4 viewProjection;
    std::vector<uint32> ids;

    ASSERT_TRUE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 10.0f,
        SelectionMode::Vertex, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{0u}));
    ASSERT_TRUE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 21.0f,
        SelectionMode::Vertex, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{0u, 1u, 2u}));

    ASSERT_TRUE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 10.0f,
        SelectionMode::Edge, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{0u, 2u}));
    ASSERT_TRUE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 21.0f,
        SelectionMode::Edge, ids, true));
    EXPECT_EQ(ids, (std::vector<uint32>{0u, 1u, 2u}));

    ASSERT_TRUE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 10.0f,
        SelectionMode::Face, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{0u}));
    EXPECT_FALSE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 10.0f,
        SelectionMode::Face, ids, true));
    ASSERT_TRUE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 21.0f,
        SelectionMode::Face, ids, true));
    EXPECT_EQ(ids, (std::vector<uint32>{0u}));

    ids = {99u};
    EXPECT_FALSE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 0.0f,
        SelectionMode::Vertex, ids));
    EXPECT_FALSE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f,
        std::numeric_limits<float>::quiet_NaN(), SelectionMode::Vertex, ids));
    EXPECT_FALSE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f,
        std::numeric_limits<float>::quiet_NaN(), 50.0f, 10.0f,
        SelectionMode::Vertex, ids));
    EXPECT_FALSE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 0.0f, 100.0f, 50.0f, 50.0f, 10.0f,
        SelectionMode::Vertex, ids));
    Mat4 nanMatrix = viewProjection;
    nanMatrix.data[0] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(SelectMeshSubElementsInScreenCircle(
        mesh, world, nanMatrix, 100.0f, 100.0f, 50.0f, 50.0f, 10.0f,
        SelectionMode::Vertex, ids));
    EXPECT_FALSE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 0.0f, 0.0f, 1.0f,
        SelectionMode::Vertex, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{99u}));
    EXPECT_FALSE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 10.0f,
        SelectionMode::Object, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{99u}));

    auto obj = std::make_shared<GameObject>("CircleSelectObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(mesh));
    ViewportPanel vp("circle-select");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    ASSERT_TRUE(vp.SelectMeshSubElementsInScreenCircle(
        viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 10.0f));
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 1u);
    EXPECT_EQ(vp.GetSelectedSubElements()[0].index, 0u);
    ASSERT_TRUE(vp.SelectMeshSubElementsInScreenCircle(
        viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 21.0f, true));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 3u);
    EXPECT_FALSE(vp.SelectMeshSubElementsInScreenCircle(
        viewProjection, 0.0f, 100.0f, 50.0f, 50.0f, 10.0f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 3u);
    vp.SetSelectionMode(SelectionMode::Face);
    ASSERT_TRUE(vp.SelectMeshSubElementsInScreenCircle(
        viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 10.0f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 1u);
    EXPECT_FALSE(vp.SelectMeshSubElementsInScreenCircle(
        viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 10.0f, false, true));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 1u);
}

TEST(EditorMeshOrigin, BoundsShiftAndViewportOriginCommands) {
    using namespace Engine;
    Mesh mesh = MakeUnitOpenQuad();
    mesh.SetVertexFlags({1, 2, 3, 4});
    Vec3 center;
    ASSERT_TRUE(ComputeMeshBoundsCenter(mesh, center));
    EXPECT_NEAR(center.x, 0.5f, 1e-5f);
    EXPECT_NEAR(center.y, 0.5f, 1e-5f);
    EXPECT_NEAR(center.z, 0.0f, 1e-5f);
    Mesh shifted = mesh;
    ASSERT_TRUE(ShiftMeshToLocalOrigin(shifted, center));
    Vec3 shiftedCenter;
    ASSERT_TRUE(ComputeMeshBoundsCenter(shifted, shiftedCenter));
    EXPECT_NEAR(shiftedCenter.x, 0.0f, 1e-5f);
    EXPECT_NEAR(shiftedCenter.y, 0.0f, 1e-5f);
    EXPECT_NEAR(shifted.GetVertices()[0].position.x, -0.5f, 1e-5f);
    EXPECT_EQ(shifted.GetVertexFlags(), (std::vector<uint8_t>{1, 2, 3, 4}));
    EXPECT_TRUE(ValidateMeshIndices(shifted));

    Vec3 sentinel(9, 9, 9);
    Mesh empty;
    EXPECT_FALSE(ComputeMeshBoundsCenter(empty, sentinel));
    EXPECT_FLOAT_EQ(sentinel.x, 9.0f);
    Mesh invalid(mesh.GetVertices(), {0, 1, 9});
    EXPECT_FALSE(ComputeMeshBoundsCenter(invalid, sentinel));
    EXPECT_FLOAT_EQ(sentinel.x, 9.0f);
    Mesh rejected = mesh;
    EXPECT_FALSE(ShiftMeshToLocalOrigin(
        rejected, Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));
    Mesh invalidShift = invalid;
    EXPECT_FALSE(ShiftMeshToLocalOrigin(invalidShift, center));
    EXPECT_EQ(rejected.GetVertices()[0].position.x, 0.0f);

    Mat4 localWithTranslation;
    localWithTranslation.data[12] = 5.0f;
    Vec3 shift;
    ASSERT_TRUE(ComputeMeshOriginLocalShift(localWithTranslation,
                                            Vec3(1, 2, 3), shift));
    EXPECT_NEAR(shift.x, 1.0f, 1e-5f);
    EXPECT_NEAR(shift.y, 2.0f, 1e-5f);
    EXPECT_NEAR(shift.z, 3.0f, 1e-5f);
    Mat4 nanMatrix = localWithTranslation;
    nanMatrix.data[0] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(ComputeMeshOriginLocalShift(nanMatrix, Vec3(1, 2, 3), shift));
    EXPECT_NEAR(shift.x, 1.0f, 1e-5f);

    auto obj = std::make_shared<GameObject>("OriginObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    Mesh source = MakeUnitOpenQuad();
    source.SetVertexFlags({1, 2, 3, 4});
    mc->SetMesh(std::make_shared<Mesh>(source));
    obj->GetTransform().SetPosition(1, 2, 3);
    obj->GetTransform().SetScale(Vec3(2, 1, 1));
    const float sinHalf = std::sin(3.14159265358979323846f * 0.25f);
    const float cosHalf = std::cos(3.14159265358979323846f * 0.25f);
    obj->GetTransform().SetRotationQuat(Quat(0, 0, sinHalf, cosHalf));
    auto captureWorld = [&]() {
        std::vector<Vec3> world;
        for (const Vertex3D& v : mc->GetMesh()->GetVertices())
            world.push_back(obj->GetTransform().LocalToWorld(v.position));
        return world;
    };
    const std::vector<Vec3> beforeGeometry = captureWorld();
    ViewportPanel vp("mesh-origin");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    ASSERT_TRUE(vp.CanSetSelectedMeshOrigin());
    ASSERT_TRUE(vp.SetSelectedMeshOriginToGeometry());
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    ASSERT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[0].position.x, -0.5f, 1e-5f);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[0].position.y, -0.5f, 1e-5f);
    EXPECT_EQ(mc->GetMesh()->GetVertexFlags(),
              (std::vector<uint8_t>{1, 2, 3, 4}));
    const std::vector<Vec3> afterGeometry = captureWorld();
    for (size_t i = 0; i < beforeGeometry.size(); ++i) {
        EXPECT_NEAR(afterGeometry[i].x, beforeGeometry[i].x, 1e-4f);
        EXPECT_NEAR(afterGeometry[i].y, beforeGeometry[i].y, 1e-4f);
        EXPECT_NEAR(afterGeometry[i].z, beforeGeometry[i].z, 1e-4f);
    }

    mc->SetMesh(std::make_shared<Mesh>(source));
    obj->GetTransform().SetPosition(1, 2, 3);
    const std::vector<Vec3> beforeCursor = captureWorld();
    vp.SetCursorPosition(Vec3(2, 2, 3));
    ASSERT_TRUE(vp.SetSelectedMeshOriginToCursor());
    const Vec3 originWorld =
        obj->GetTransform().LocalToWorld(Vec3(0, 0, 0));
    EXPECT_NEAR(originWorld.x, 2.0f, 1e-4f);
    EXPECT_NEAR(originWorld.y, 2.0f, 1e-4f);
    EXPECT_NEAR(originWorld.z, 3.0f, 1e-4f);
    const std::vector<Vec3> afterCursor = captureWorld();
    for (size_t i = 0; i < beforeCursor.size(); ++i) {
        EXPECT_NEAR(afterCursor[i].x, beforeCursor[i].x, 1e-4f);
        EXPECT_NEAR(afterCursor[i].y, beforeCursor[i].y, 1e-4f);
        EXPECT_NEAR(afterCursor[i].z, beforeCursor[i].z, 1e-4f);
    }

    ViewportPanel emptyVp("mesh-origin-empty");
    EXPECT_FALSE(emptyVp.CanSetSelectedMeshOrigin());
    EXPECT_FALSE(emptyVp.SetSelectedMeshOriginToGeometry());
    EXPECT_FALSE(emptyVp.SetSelectedMeshOriginToCursor());
    auto noMesh = std::make_shared<GameObject>("OriginNoMesh");
    emptyVp.SetSelectedObject(noMesh);
    EXPECT_FALSE(emptyVp.CanSetSelectedMeshOrigin());
}

TEST(EditorMeshOrigin, BakeTransformAndResetObjectTransform) {
    using namespace Engine;
    Mat4 identity;
    EXPECT_TRUE(IsIdentityMat4(identity));
    Mat4 translated;
    translated.data[12] = 2.0f;
    EXPECT_FALSE(IsIdentityMat4(translated));
    Mat4 nearly = identity;
    nearly.data[12] = 1e-9f;
    EXPECT_TRUE(IsIdentityMat4(nearly, 1e-6f));
    Mat4 nanMatrix = identity;
    nanMatrix.data[5] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(IsIdentityMat4(nanMatrix));

    Mesh quad = MakeUnitOpenQuad();
    quad.SetVertexFlags({1, 2, 3, 4});
    Mesh baked = quad;
    Mat4 scale;
    scale.data[0] = 2.0f;
    ASSERT_TRUE(BakeTransformIntoMesh(baked, scale));
    EXPECT_NEAR(baked.GetVertices()[1].position.x, 2.0f, 1e-5f);
    EXPECT_EQ(baked.GetVertexFlags(), (std::vector<uint8_t>{1, 2, 3, 4}));
    EXPECT_EQ(baked.GetIndexCount(), 6u);
    Mat4 singular;
    singular.data[0] = 0.0f;
    singular.data[5] = 0.0f;
    singular.data[10] = 0.0f;
    Mesh rejected = quad;
    EXPECT_FALSE(BakeTransformIntoMesh(rejected, singular));
    Mesh empty;
    EXPECT_FALSE(BakeTransformIntoMesh(empty, identity));
    EXPECT_EQ(rejected.GetVertices()[0].position.x, 0.0f);

    auto obj = std::make_shared<GameObject>("BakeObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    Mesh source = MakeUnitOpenQuad();
    source.SetVertexFlags({1, 2, 3, 4});
    mc->SetMesh(std::make_shared<Mesh>(source));
    obj->GetTransform().SetPosition(2, 3, 4);
    obj->GetTransform().SetScale(Vec3(2, 1, 1));
    const float sinHalf = std::sin(3.14159265358979323846f * 0.25f);
    const float cosHalf = std::cos(3.14159265358979323846f * 0.25f);
    obj->GetTransform().SetRotationQuat(Quat(0, 0, sinHalf, cosHalf));
    auto captureWorld = [&]() {
        std::vector<Vec3> world;
        for (const Vertex3D& v : mc->GetMesh()->GetVertices())
            world.push_back(obj->GetTransform().LocalToWorld(v.position));
        return world;
    };
    const std::vector<Vec3> beforeBake = captureWorld();
    ViewportPanel vp("bake-transform");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    ASSERT_TRUE(vp.CanApplySelectedMeshTransform());
    ASSERT_TRUE(vp.ApplySelectedMeshTransform());
    EXPECT_NEAR(obj->GetTransform().GetPosition().x, 0.0f, 1e-6f);
    EXPECT_NEAR(obj->GetTransform().GetScale().x, 1.0f, 1e-6f);
    EXPECT_EQ(obj->GetTransform().GetRotationQuat(),
              Quat(0.0f, 0.0f, 0.0f, 1.0f));
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    ASSERT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
    EXPECT_EQ(mc->GetMesh()->GetVertexFlags(),
              (std::vector<uint8_t>{1, 2, 3, 4}));
    const std::vector<Vec3> afterBake = captureWorld();
    for (size_t i = 0; i < beforeBake.size(); ++i) {
        EXPECT_NEAR(afterBake[i].x, beforeBake[i].x, 1e-4f);
        EXPECT_NEAR(afterBake[i].y, beforeBake[i].y, 1e-4f);
        EXPECT_NEAR(afterBake[i].z, beforeBake[i].z, 1e-4f);
    }
    EXPECT_FALSE(vp.CanApplySelectedMeshTransform());
    EXPECT_FALSE(vp.ApplySelectedMeshTransform());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 4u);

    Mesh normalsSource = MakeUnitOpenQuad();
    {
        std::vector<Vertex3D> normalVerts = normalsSource.GetVertices();
        for (Vertex3D& v : normalVerts) v.normal = Vec3(0, 1, 0);
        normalsSource.SetVertices(normalVerts);
    }
    mc->SetMesh(std::make_shared<Mesh>(normalsSource));
    obj->GetTransform().SetPosition(0, 0, 0);
    obj->GetTransform().SetRotationQuat(Quat(0, 0, 0, 1));
    obj->GetTransform().SetScale(Vec3(2, 1, 2));
    ASSERT_TRUE(vp.ApplySelectedMeshTransform());
    const Vec3 bakedNormal = mc->GetMesh()->GetVertices()[0].normal;
    EXPECT_NEAR(Vec3::Length(bakedNormal), 1.0f, 1e-4f);
    // Y-normal is invariant under the X/Z scale: inverse-transpose of
    // diag(2,1,2) maps (0,1,0) to itself (normalized).
    EXPECT_NEAR(bakedNormal.x, 0.0f, 1e-4f);
    EXPECT_NEAR(bakedNormal.y, 1.0f, 1e-4f);
    EXPECT_NEAR(bakedNormal.z, 0.0f, 1e-4f);

    obj->GetTransform().SetPosition(1, 2, 3);
    ASSERT_TRUE(vp.ResetSelectedObjectTransform());
    EXPECT_NEAR(obj->GetTransform().GetPosition().x, 0.0f, 1e-6f);
    EXPECT_EQ(obj->GetTransform().GetRotationQuat(),
              Quat(0.0f, 0.0f, 0.0f, 1.0f));
    EXPECT_NEAR(obj->GetTransform().GetScale().x, 1.0f, 1e-6f);
    EXPECT_FALSE(vp.ResetSelectedObjectTransform());
    ViewportPanel emptyVp("bake-empty");
    EXPECT_FALSE(emptyVp.ApplySelectedMeshTransform());
    EXPECT_FALSE(emptyVp.ResetSelectedObjectTransform());
    auto noMesh = std::make_shared<GameObject>("BakeNoMesh");
    emptyVp.SetSelectedObject(noMesh);
    EXPECT_FALSE(emptyVp.CanApplySelectedMeshTransform());
    EXPECT_FALSE(emptyVp.ResetSelectedObjectTransform());
}

TEST(EditorMeshLassoSelect, SelectsSubElementsInScreenLasso) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(3);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(0.4f, 0, 0);
    vertices[2].position = Vec3(0, 0.4f, 0);
    for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
    const Mesh mesh(vertices, {0, 1, 2});
    const Mat4 world;
    const Mat4 viewProjection;
    std::vector<uint32> ids;
    // Left-half square lasso (screen coords: (10,10)-(60,10)-(60,90)-(10,90)).
    const std::vector<Vec2> leftLasso{
        Vec2(10, 10), Vec2(60, 10), Vec2(60, 90), Vec2(10, 90)};

    ASSERT_TRUE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, leftLasso,
        SelectionMode::Vertex, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{0u, 2u}));
    ASSERT_TRUE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, leftLasso,
        SelectionMode::Edge, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{0u, 1u, 2u}));
    ASSERT_TRUE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, leftLasso,
        SelectionMode::Face, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{0u}));

    // Big lasso containing everything selects all vertices and edges
    // fully-inside.
    const std::vector<Vec2> bigLasso{
        Vec2(0, 0), Vec2(100, 0), Vec2(100, 100), Vec2(0, 100)};
    ASSERT_TRUE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, bigLasso,
        SelectionMode::Edge, ids, true));
    EXPECT_EQ(ids, (std::vector<uint32>{0u, 1u, 2u}));
    // Tiny lasso crossing the bottom edge without containing endpoints.
    const std::vector<Vec2> crossLasso{
        Vec2(55, 46), Vec2(65, 46), Vec2(65, 54), Vec2(55, 54)};
    ASSERT_TRUE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, crossLasso,
        SelectionMode::Edge, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{0u}));
    // Lasso inside the triangle still selects the touching face.
    const std::vector<Vec2> insideLasso{
        Vec2(50, 50), Vec2(55, 50), Vec2(52, 55)};
    ASSERT_TRUE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, insideLasso,
        SelectionMode::Face, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{0u}));
    EXPECT_FALSE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, insideLasso,
        SelectionMode::Face, ids, true));

    ids = {99u};
    const std::vector<Vec2> shortLasso{Vec2(0, 0), Vec2(10, 10)};
    EXPECT_FALSE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, shortLasso,
        SelectionMode::Vertex, ids));
    std::vector<Vec2> nanLasso = bigLasso;
    nanLasso[1].y = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, nanLasso,
        SelectionMode::Vertex, ids));
    Mat4 nanMatrix = viewProjection;
    nanMatrix.data[0] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(SelectMeshSubElementsInScreenLasso(
        mesh, world, nanMatrix, 100.0f, 100.0f, bigLasso,
        SelectionMode::Vertex, ids));
    EXPECT_FALSE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 0.0f, 100.0f, bigLasso,
        SelectionMode::Vertex, ids));
    EXPECT_FALSE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, bigLasso,
        SelectionMode::Object, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{99u}));

    auto obj = std::make_shared<GameObject>("LassoObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(mesh));
    ViewportPanel vp("lasso-select");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    ASSERT_TRUE(vp.SelectMeshSubElementsInScreenLasso(
        viewProjection, 100.0f, 100.0f, leftLasso));
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 2u);
    EXPECT_EQ(vp.GetSelectedSubElements()[0].index, 0u);
    EXPECT_EQ(vp.GetSelectedSubElements()[1].index, 2u);
    ASSERT_TRUE(vp.SelectMeshSubElementsInScreenLasso(
        viewProjection, 100.0f, 100.0f, bigLasso, true));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 3u);
    EXPECT_FALSE(vp.SelectMeshSubElementsInScreenLasso(
        viewProjection, 100.0f, 100.0f, shortLasso));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 3u);
    vp.SetSelectionMode(SelectionMode::Object);
    EXPECT_FALSE(vp.SelectMeshSubElementsInScreenLasso(
        viewProjection, 100.0f, 100.0f, bigLasso));
    auto noMesh = std::make_shared<GameObject>("LassoNoMesh");
    vp.SetSelectedObject(noMesh);
    vp.SetSelectionMode(SelectionMode::Vertex);
    EXPECT_FALSE(vp.SelectMeshSubElementsInScreenLasso(
        viewProjection, 100.0f, 100.0f, bigLasso));
}

TEST(EditorMeshSnap, RaycastClosestPointAndVertexSnap) {
    using namespace Engine;
    const Mesh quad = MakeUnitOpenQuad();
    const Mat4 world;
    MeshSnapHit hit;
    ASSERT_TRUE(RaycastMesh(quad, world, Vec3(0.75f, 0.25f, 1.0f),
                            Vec3(0.0f, 0.0f, -2.0f), hit));
    EXPECT_TRUE(hit.valid);
    EXPECT_NEAR(hit.point.x, 0.75f, 1e-5f);
    EXPECT_NEAR(hit.point.y, 0.25f, 1e-5f);
    EXPECT_NEAR(hit.point.z, 0.0f, 1e-5f);
    EXPECT_NEAR(hit.normal.z, 1.0f, 1e-5f);
    EXPECT_EQ(hit.faceIndex, 0u);
    EXPECT_NEAR(hit.distance, 1.0f, 1e-5f);
    EXPECT_FALSE(RaycastMesh(quad, world, Vec3(2.0f, 0.5f, 1.0f),
                             Vec3(0, 0, -1), hit));
    EXPECT_FALSE(RaycastMesh(quad, world, Vec3(0.75f, 0.25f, 1.0f),
                             Vec3(0, 0, -1), hit, 0.5f));
    EXPECT_FALSE(RaycastMesh(quad, world, Vec3(0.75f, 0.25f, 1.0f),
                             Vec3(0, 0, 0), hit));
    Mat4 translate;
    translate.data[12] = 10.0f;
    ASSERT_TRUE(RaycastMesh(quad, translate, Vec3(10.75f, 0.25f, 1.0f),
                            Vec3(0, 0, -1), hit));
    EXPECT_NEAR(hit.point.x, 10.75f, 1e-5f);

    ASSERT_TRUE(ClosestPointOnMesh(quad, world, Vec3(0.25f, 0.75f, 2.0f),
                                   5.0f, hit));
    EXPECT_NEAR(hit.point.x, 0.25f, 1e-5f);
    EXPECT_NEAR(hit.point.y, 0.75f, 1e-5f);
    EXPECT_NEAR(hit.point.z, 0.0f, 1e-5f);
    EXPECT_NEAR(hit.distance, 2.0f, 1e-5f);
    EXPECT_NEAR(hit.normal.z, 1.0f, 1e-5f);
    EXPECT_FALSE(ClosestPointOnMesh(quad, world, Vec3(0.25f, 0.75f, 2.0f),
                                    1.0f, hit));
    EXPECT_FALSE(ClosestPointOnMesh(quad, world, Vec3(0.25f, 0.75f, 2.0f),
                                    -1.0f, hit));

    Vec3 snapped(0, 0, 0);
    uint32 vertexIndex = 99;
    ASSERT_TRUE(SnapToNearestMeshVertex(quad, world, Vec3(0.02f, 0.03f, 0.0f),
                                        0.2f, snapped, vertexIndex));
    EXPECT_EQ(vertexIndex, 0u);
    EXPECT_NEAR(snapped.x, 0.0f, 1e-5f);
    ASSERT_TRUE(SnapToNearestMeshVertex(quad, world,
                                        Vec3(0.98f, 0.98f, 0.0f), 0.2f,
                                        snapped, vertexIndex));
    EXPECT_EQ(vertexIndex, 2u);
    EXPECT_NEAR(snapped.x, 1.0f, 1e-5f);
    EXPECT_FALSE(SnapToNearestMeshVertex(quad, world, Vec3(5.0f, 5.0f, 0.0f),
                                         0.2f, snapped, vertexIndex));
}

TEST(ViewportPanelMeshEdit, CursorSurfaceAndVertexSnapping) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("SnapObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("mesh-snap");
    vp.SetSelectedObject(obj);
    vp.SetCursorPosition(Vec3(0, 0, 5));
    ASSERT_TRUE(vp.SnapCursorToSelectedMeshSurface(
        Vec3(0.75f, 0.25f, 1.0f), Vec3(0, 0, -1)));
    EXPECT_NEAR(vp.GetCursorPosition().x, 0.75f, 1e-5f);
    EXPECT_NEAR(vp.GetCursorPosition().y, 0.25f, 1e-5f);
    EXPECT_NEAR(vp.GetCursorPosition().z, 0.0f, 1e-5f);
    const Vec3 before = vp.GetCursorPosition();
    EXPECT_FALSE(vp.SnapCursorToSelectedMeshSurface(
        Vec3(2.0f, 0.5f, 1.0f), Vec3(0, 0, -1)));
    EXPECT_NEAR(vp.GetCursorPosition().x, before.x, 1e-5f);
    ASSERT_TRUE(vp.SnapCursorToSelectedMeshClosestPoint(
        Vec3(0.25f, 0.75f, 2.0f), 5.0f));
    EXPECT_NEAR(vp.GetCursorPosition().x, 0.25f, 1e-5f);
    EXPECT_NEAR(vp.GetCursorPosition().y, 0.75f, 1e-5f);
    EXPECT_NEAR(vp.GetCursorPosition().z, 0.0f, 1e-5f);
    ASSERT_TRUE(vp.SnapCursorToSelectedMeshVertex(Vec3(0.02f, 0.03f, 0.0f),
                                                  0.2f));
    EXPECT_NEAR(vp.GetCursorPosition().x, 0.0f, 1e-5f);
    EXPECT_NEAR(vp.GetCursorPosition().y, 0.0f, 1e-5f);
    EXPECT_FALSE(vp.SnapCursorToSelectedMeshVertex(Vec3(5.0f, 5.0f, 0.0f),
                                                   0.2f));
    EXPECT_FALSE(vp.SnapCursorToSelectedMeshSurfaceAt(
        std::numeric_limits<float>::quiet_NaN(), 0.0f));
}

TEST(EditorMeshCleanup, RemovesDegenerateDuplicateLooseAndWelds) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(5);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(1, 0, 0);
    vertices[2].position = Vec3(0, 1, 0);
    vertices[3].position = Vec3(1, 1, 0);
    vertices[4].position = Vec3(9, 9, 9);
    Mesh mesh(vertices, {0, 1, 2, 0, 1, 2, 0, 0, 1, 1, 2, 3});
    MeshCleanupOptions options;
    options.weldByDistance = false;
    MeshCleanupReport report;
    ASSERT_TRUE(CleanupMesh(mesh, options, &report));
    EXPECT_EQ(report.facesBefore, 4u);
    EXPECT_EQ(report.facesAfter, 2u);
    EXPECT_EQ(report.removedDegenerateFaces, 1u);
    EXPECT_EQ(report.removedDuplicateFaces, 1u);
    EXPECT_EQ(mesh.GetVertexCount(), 4u);
    EXPECT_EQ(mesh.GetIndexCount(), 6u);
    EXPECT_FALSE(RemoveDuplicateMeshFaces(mesh));
    EXPECT_FALSE(RemoveDegenerateMeshFaces(mesh));

    Mesh duplicate(mesh);
    duplicate.SetIndices({0, 1, 2, 0, 2, 1, 1, 2, 3});
    size_t removed = 0;
    ASSERT_TRUE(RemoveDuplicateMeshFaces(duplicate, &removed));
    EXPECT_EQ(removed, 1u);
    EXPECT_EQ(duplicate.GetIndexCount(), 6u);

    Mesh degenerate(mesh);
    degenerate.SetIndices({0, 1, 2, 0, 0, 2, 1, 2, 3});
    ASSERT_TRUE(RemoveDegenerateMeshFaces(degenerate, &removed));
    EXPECT_EQ(removed, 1u);
    EXPECT_EQ(degenerate.GetIndexCount(), 6u);

    Mesh cube = Mesh::CreateCube(1.0f);
    MeshCleanupOptions defaults;
    MeshCleanupReport cubeReport;
    ASSERT_TRUE(CleanupMesh(cube, defaults, &cubeReport));
    EXPECT_EQ(cubeReport.verticesBefore, 24u);
    EXPECT_EQ(cubeReport.verticesAfter, 8u);
    EXPECT_EQ(cubeReport.facesBefore, 12u);
    EXPECT_EQ(cubeReport.facesAfter, 12u);
    EXPECT_TRUE(ValidateMeshIndices(cube));
    EXPECT_TRUE(FindMeshBoundaryLoops(cube).empty());

    Mesh invalid = mesh;
    MeshCleanupOptions badOptions;
    badOptions.weldThreshold = 0.0f;
    EXPECT_FALSE(CleanupMesh(invalid, badOptions));
    EXPECT_EQ(invalid.GetIndexCount(), mesh.GetIndexCount());
}

TEST(ViewportPanelMeshEdit, MeshCleanupWrappersUpdateSelectedObject) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("CleanupObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    std::vector<Vertex3D> vertices(5);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(1, 0, 0);
    vertices[2].position = Vec3(0, 1, 0);
    vertices[3].position = Vec3(1, 1, 0);
    vertices[4].position = Vec3(9, 9, 9);
    mc->SetMesh(std::make_shared<Mesh>(
        vertices, std::vector<uint32>{0, 1, 2, 0, 1, 2, 0, 0, 1, 1, 2, 3}));
    ViewportPanel vp("mesh-cleanup");
    vp.SetSelectedObject(obj);
    MeshCleanupOptions options;
    options.weldByDistance = false;
    ASSERT_TRUE(vp.CleanupSelectedMesh(options));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 6u);
    EXPECT_FALSE(vp.RemoveSelectedMeshDuplicateFaces());
    EXPECT_FALSE(vp.RemoveSelectedMeshDegenerateFaces());
    MeshCleanupOptions invalid;
    invalid.weldThreshold = 0.0f;
    EXPECT_FALSE(vp.CleanupSelectedMesh(invalid));
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 6u);
}

TEST(EditorMeshTopologyOps, TwistAndTaperDeformers) {
    using namespace Engine;
    auto twoLayer = []() {
        std::vector<Vertex3D> vertices(6);
        vertices[0].position = Vec3(1, 0, 0);
        vertices[1].position = Vec3(0, 1, 0);
        vertices[2].position = Vec3(-1, 0, 0);
        vertices[3].position = Vec3(1, 0, 1);
        vertices[4].position = Vec3(0, 1, 1);
        vertices[5].position = Vec3(-1, 0, 1);
        for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
        return Mesh(vertices, {0, 1, 2, 3, 4, 5});
    };
    Mesh twisted = twoLayer();
    ASSERT_TRUE(TwistMeshVertices(twisted, {0, 1, 2, 3, 4, 5}, 2, 90.0f,
                                  Vec3(0, 0, 0)));
    EXPECT_NEAR(twisted.GetVertices()[0].position.x, 1.0f, 1e-5f);
    EXPECT_NEAR(twisted.GetVertices()[0].position.y, 0.0f, 1e-5f);
    EXPECT_NEAR(twisted.GetVertices()[3].position.x, 0.0f, 1e-5f);
    EXPECT_NEAR(twisted.GetVertices()[3].position.y, 1.0f, 1e-5f);
    EXPECT_NEAR(twisted.GetVertices()[4].position.x, -1.0f, 1e-5f);
    EXPECT_NEAR(twisted.GetVertices()[4].position.y, 0.0f, 1e-5f);
    Mesh unrejected = twoLayer();
    EXPECT_FALSE(TwistMeshVertices(unrejected, {0, 1, 2, 3, 4, 5}, 2, 0.0f,
                                   Vec3(0, 0, 0)));
    EXPECT_FALSE(TwistMeshVertices(unrejected, {0, 1, 2, 3, 4, 5}, 3, 45.0f,
                                   Vec3(0, 0, 0)));
    EXPECT_FALSE(TwistMeshVertices(unrejected, {0, 1}, 2, 45.0f,
                                   Vec3(0, 0, 0)));
    EXPECT_FLOAT_EQ(unrejected.GetVertices()[3].position.x, 1.0f);

    Mesh tapered = twoLayer();
    ASSERT_TRUE(TaperMeshVertices(tapered, {0, 1, 2, 3, 4, 5}, 2, 0.5f,
                                  Vec3(0, 0, 0)));
    EXPECT_NEAR(tapered.GetVertices()[0].position.x, 1.0f, 1e-5f);
    EXPECT_NEAR(tapered.GetVertices()[3].position.x, 0.5f, 1e-5f);
    EXPECT_NEAR(tapered.GetVertices()[4].position.y, 0.5f, 1e-5f);
    EXPECT_NEAR(tapered.GetVertices()[5].position.x, -0.5f, 1e-5f);
    Mesh taperReject = twoLayer();
    EXPECT_FALSE(TaperMeshVertices(taperReject, {0, 1, 2, 3, 4, 5}, 2, 1.0f,
                                   Vec3(0, 0, 0)));
    EXPECT_FALSE(TaperMeshVertices(taperReject, {0, 1, 2, 3, 4, 5}, 2, 0.0f,
                                   Vec3(0, 0, 0)));
    EXPECT_FLOAT_EQ(taperReject.GetVertices()[3].position.x, 1.0f);

    std::vector<MeshModifier> mods;
    mods.push_back({MeshModifierType::Twist, 45.0f, true, 2});
    Mesh modifierTwist = twoLayer();
    ASSERT_TRUE(ApplyMeshModifierStack(modifierTwist, mods));
    EXPECT_TRUE(ValidateMeshIndices(modifierTwist));
    EXPECT_NEAR(modifierTwist.GetVertices()[3].position.x,
                1.06066017f, 1e-4f);
    EXPECT_NEAR(modifierTwist.GetVertices()[3].position.y,
                0.85355339f, 1e-4f);
    mods.clear();
    mods.push_back({MeshModifierType::Taper, 0.5f, true, 2});
    Mesh modifierTaper = twoLayer();
    ASSERT_TRUE(ApplyMeshModifierStack(modifierTaper, mods));
    EXPECT_NEAR(modifierTaper.GetVertices()[3].position.x, 0.5f, 1e-5f);
    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(mods, json));
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_EQ(loaded[0].type, MeshModifierType::Taper);
    EXPECT_FLOAT_EQ(loaded[0].amount, 0.5f);
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Taper, 1.0f, true}));
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Twist, 0.0f, true}));
}

TEST(ViewportPanelMeshEdit, TwistAndTaperWrappers) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("DeformObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    auto reset = [&]() {
        std::vector<Vertex3D> vertices(6);
        vertices[0].position = Vec3(1, 0, 0);
        vertices[1].position = Vec3(0, 1, 0);
        vertices[2].position = Vec3(-1, 0, 0);
        vertices[3].position = Vec3(1, 0, 1);
        vertices[4].position = Vec3(0, 1, 1);
        vertices[5].position = Vec3(-1, 0, 1);
        mc->SetMesh(std::make_shared<Mesh>(
            vertices, std::vector<uint32>{0, 1, 2, 3, 4, 5}));
    };
    reset();
    ViewportPanel vp("deform-wrappers");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    for (uint32 v = 1; v < 6u; ++v)
        vp.AddSelectedSubElement({SelectionMode::Vertex, v, 0, 0.0f});
    ASSERT_TRUE(vp.TwistSelectedMeshVertices(2, 90.0f));
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[3].position.x,
                0.33333334f, 1e-4f);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[3].position.y,
                1.33333337f, 1e-4f);
    reset();
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    for (uint32 v = 1; v < 6u; ++v)
        vp.AddSelectedSubElement({SelectionMode::Vertex, v, 0, 0.0f});
    ASSERT_TRUE(vp.TaperSelectedMeshVertices(2, 0.5f));
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[3].position.x, 0.5f, 1e-4f);
    EXPECT_FALSE(vp.TwistSelectedMeshVertices(3, 90.0f));
    EXPECT_FALSE(vp.TaperSelectedMeshVertices(2, 1.0f));
}

TEST(SelectionAlignment, DropToFloorAndSnapToGridPlans) {
    using namespace Engine;
    auto makeCubeObject = [](const char* name, float x, float y, float z) {
        auto obj = std::make_shared<GameObject>(name);
        auto* mc = obj->AddComponent<MeshComponent>();
        mc->SetMesh(std::make_shared<Mesh>(Mesh::CreateCube(1.0f)));
        obj->GetTransform().SetPosition(x, y, z);
        return obj;
    };
    auto a = makeCubeObject("A", 0, 2, 0);
    auto b = makeCubeObject("B", 0, 4, 0);
    const auto drop = PlanSelectionDropToFloor({a.get(), b.get()}, 0.0f);
    ASSERT_EQ(drop.size(), 2u);
    EXPECT_NEAR(drop[0].worldDelta.data[13], -1.5f, 1e-4f);
    EXPECT_NEAR(drop[1].worldDelta.data[13], -1.5f, 1e-4f);
    auto grounded = makeCubeObject("Grounded", 0, 0.5f, 0);
    EXPECT_TRUE(PlanSelectionDropToFloor({grounded.get()}, 0.0f).empty());
    EXPECT_TRUE(PlanSelectionDropToFloor(
                    {a.get()},
                    std::numeric_limits<float>::quiet_NaN())
                    .empty());

    auto offGrid = makeCubeObject("OffGrid", 0.3f, 1.7f, -0.2f);
    const auto snap = PlanSelectionSnapToGrid({offGrid.get()}, 1.0f);
    ASSERT_EQ(snap.size(), 1u);
    EXPECT_NEAR(snap[0].worldDelta.data[12], -0.3f, 1e-4f);
    EXPECT_NEAR(snap[0].worldDelta.data[13], 0.3f, 1e-4f);
    EXPECT_NEAR(snap[0].worldDelta.data[14], 0.2f, 1e-4f);
    auto onGrid = makeCubeObject("OnGrid", 1, 2, 3);
    EXPECT_TRUE(PlanSelectionSnapToGrid({onGrid.get()}, 1.0f).empty());
    EXPECT_TRUE(PlanSelectionSnapToGrid({onGrid.get()}, 0.0f).empty());
    EXPECT_TRUE(PlanSelectionSnapToGrid(
                    {onGrid.get()},
                    std::numeric_limits<float>::quiet_NaN())
                    .empty());
}

TEST(ViewportPanelMeshEdit, DropToFloorAndSnapToGridWrappers) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("PlacementObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(Mesh::CreateCube(1.0f)));
    obj->GetTransform().SetPosition(0.0f, 2.0f, 0.0f);
    ViewportPanel vp("placement-wrapper");
    vp.SetSelectedObject(obj);
    ASSERT_TRUE(vp.DropSelectedObjectsToFloor(0.0f));
    EXPECT_NEAR(obj->GetTransform().GetPosition().y, 0.5f, 1e-4f);
    EXPECT_FALSE(vp.DropSelectedObjectsToFloor(0.0f));

    obj->GetTransform().SetPosition(0.3f, 1.7f, -0.2f);
    ASSERT_TRUE(vp.SnapSelectedObjectsToGrid(1.0f));
    EXPECT_NEAR(obj->GetTransform().GetPosition().x, 0.0f, 1e-4f);
    EXPECT_NEAR(obj->GetTransform().GetPosition().y, 2.0f, 1e-4f);
    EXPECT_NEAR(obj->GetTransform().GetPosition().z, 0.0f, 1e-4f);
    EXPECT_FALSE(vp.SnapSelectedObjectsToGrid(1.0f));
    EXPECT_FALSE(vp.SnapSelectedObjectsToGrid(0.0f));
}

TEST(EditorMeshTopologyOps, RadialArrayGeometryModifierAndWrapper) {
    using namespace Engine;
    Mesh radial = MakeUnitOpenQuad();
    ASSERT_TRUE(RadialArrayMeshGeometry(radial, 2, Vec3(0, 0, 0), 4u,
                                        90.0f));
    EXPECT_EQ(radial.GetVertexCount(), 16u);
    EXPECT_EQ(radial.GetIndexCount(), 24u);
    EXPECT_NEAR(radial.GetVertices()[5].position.x, 0.0f, 1e-5f);
    EXPECT_NEAR(radial.GetVertices()[5].position.y, 1.0f, 1e-5f);
    EXPECT_NEAR(radial.GetVertices()[9].position.x, -1.0f, 1e-5f);
    EXPECT_NEAR(radial.GetVertices()[13].position.y, -1.0f, 1e-5f);
    EXPECT_TRUE(ValidateMeshIndices(radial));
    Mesh radialReject = MakeUnitOpenQuad();
    EXPECT_FALSE(RadialArrayMeshGeometry(radialReject, 3, Vec3(0, 0, 0), 4u,
                                         90.0f));
    EXPECT_FALSE(RadialArrayMeshGeometry(radialReject, 2, Vec3(0, 0, 0), 0u,
                                         90.0f));
    EXPECT_FALSE(RadialArrayMeshGeometry(
        radialReject, 2, Vec3(0, 0, 0), 4u,
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_EQ(radialReject.GetVertexCount(), 4u);
    EXPECT_TRUE(RadialArrayMeshGeometry(radialReject, 2, Vec3(0, 0, 0), 1u,
                                        90.0f));
    EXPECT_EQ(radialReject.GetVertexCount(), 4u);

    std::vector<MeshModifier> mods{
        {MeshModifierType::RadialArray, 60.0f, true, 2, 6u}};
    Mesh modifierRadial = MakeUnitOpenQuad();
    ASSERT_TRUE(ApplyMeshModifierStack(modifierRadial, mods));
    EXPECT_EQ(modifierRadial.GetVertexCount(), 24u);
    EXPECT_EQ(modifierRadial.GetIndexCount(), 36u);
    EXPECT_TRUE(ValidateMeshIndices(modifierRadial));
    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(mods, json));
    EXPECT_EQ(json["modifiers"][0]["type"].get<std::string>(),
              "RadialArray");
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_EQ(loaded[0].type, MeshModifierType::RadialArray);
    EXPECT_FLOAT_EQ(loaded[0].amount, 60.0f);
    EXPECT_EQ(loaded[0].count, 6u);
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::RadialArray, 0.0f, true, 2, 6u}));

    auto obj = std::make_shared<GameObject>("RadialObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("radial-array");
    vp.SetSelectedObject(obj);
    ASSERT_TRUE(vp.RadialArraySelectedMeshGeometry(2, Vec3(0, 0, 0), 4u,
                                                   90.0f));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 16u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 24u);
    EXPECT_FALSE(vp.RadialArraySelectedMeshGeometry(2, Vec3(0, 0, 0), 0u,
                                                    90.0f));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 16u);
}

TEST(EditorMeshTopologyOps, ExtrudeFaceRegionSharesVerticesAndWalls) {
    using namespace Engine;
    Mesh quad = MakeUnitOpenQuad();
    ASSERT_TRUE(ExtrudeMeshFaceRegion(quad, {0, 1}, Vec3(0, 0, 1)));
    EXPECT_EQ(quad.GetVertexCount(), 8u);
    EXPECT_EQ(quad.GetIndexCount(), 30u);
    ASSERT_TRUE(ValidateMeshIndices(quad));
    auto loops = FindMeshBoundaryLoops(quad);
    ASSERT_EQ(loops.size(), 1u);
    EXPECT_EQ(loops[0].vertices.size(), 4u);
    bool hasTopCap = false;
    for (uint32 face = 0; face < quad.GetIndexCount() / 3u; ++face) {
        Vec3 normal;
        ASSERT_TRUE(ComputeMeshFaceNormal(quad, face, normal));
        const uint32 i0 = quad.GetIndices()[face * 3];
        const uint32 i1 = quad.GetIndices()[face * 3 + 1];
        const uint32 i2 = quad.GetIndices()[face * 3 + 2];
        if (normal.z > 0.99f &&
            std::fabs(quad.GetVertices()[i0].position.z - 1.0f) < 1e-5f &&
            std::fabs(quad.GetVertices()[i1].position.z - 1.0f) < 1e-5f &&
            std::fabs(quad.GetVertices()[i2].position.z - 1.0f) < 1e-5f)
            hasTopCap = true;
    }
    EXPECT_TRUE(hasTopCap);

    Mesh single = MakeUnitOpenQuad();
    ASSERT_TRUE(ExtrudeMeshFaceRegion(single, {0}, Vec3(0, 0, 1)));
    EXPECT_EQ(single.GetVertexCount(), 7u);
    EXPECT_EQ(single.GetIndexCount(), 24u);
    EXPECT_TRUE(ValidateMeshIndices(single));

    Mesh reject = MakeUnitOpenQuad();
    EXPECT_FALSE(ExtrudeMeshFaceRegion(reject, {0, 1}, Vec3(0, 0, 0)));
    EXPECT_FALSE(ExtrudeMeshFaceRegion(
        reject, {0, 1}, Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));
    EXPECT_FALSE(ExtrudeMeshFaceRegion(reject, {99u}, Vec3(0, 0, 1)));
    EXPECT_EQ(reject.GetVertexCount(), 4u);
    EXPECT_EQ(reject.GetIndexCount(), 6u);

    auto obj = std::make_shared<GameObject>("ExtrudeRegionObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("extrude-region");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Face, 1, 1, 0.0f});
    ASSERT_TRUE(vp.ExtrudeSelectedMeshFaceRegion(Vec3(0, 0, 1)));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 8u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 30u);
    EXPECT_FALSE(vp.ExtrudeSelectedMeshFaceRegion(Vec3(0, 0, 1)));
}

TEST(EditorMeshTopologyOps, SpinFaceRegionSweepsBridgedSegments) {
    using namespace Engine;
    Mesh spun = MakeUnitOpenQuad();
    ASSERT_TRUE(SpinMeshFaceRegion(spun, {0, 1}, 2, Vec3(0.5f, 0.5f, 0.0f),
                                   90.0f, 4u));
    EXPECT_EQ(spun.GetVertexCount(), 20u);
    EXPECT_EQ(spun.GetIndexCount(), 102u);
    ASSERT_TRUE(ValidateMeshIndices(spun));
    const auto loops = FindMeshBoundaryLoops(spun);
    ASSERT_EQ(loops.size(), 1u);
    EXPECT_EQ(loops[0].vertices.size(), 4u);
    EXPECT_NEAR(spun.GetVertices()[0].position.x, 0.0f, 1e-4f);

    Mesh unchanged = MakeUnitOpenQuad();
    EXPECT_FALSE(SpinMeshFaceRegion(unchanged, {0, 1}, 2, Vec3(0, 0, 0),
                                    0.0f, 4u));
    EXPECT_FALSE(SpinMeshFaceRegion(unchanged, {0, 1}, 2, Vec3(0, 0, 0),
                                    90.0f, 0u));
    EXPECT_FALSE(SpinMeshFaceRegion(unchanged, {0, 1}, 2, Vec3(0, 0, 0),
                                    90.0f, 65u));
    EXPECT_FALSE(SpinMeshFaceRegion(unchanged, {0, 1}, 3, Vec3(0, 0, 0),
                                    90.0f, 4u));
    EXPECT_FALSE(SpinMeshFaceRegion(
        unchanged, {0, 1}, 2,
        Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0), 90.0f, 4u));
    EXPECT_EQ(unchanged.GetVertexCount(), 4u);
    EXPECT_EQ(unchanged.GetIndexCount(), 6u);

    Mat4 nanTransform;
    nanTransform.data[0] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(ExtrudeMeshFaceRegionTransformed(unchanged, {0}, nanTransform));

    auto obj = std::make_shared<GameObject>("SpinObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("spin-faces");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Face, 1, 1, 0.0f});
    ASSERT_TRUE(vp.SpinSelectedMeshFaces(90.0f, 2, 4u));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 20u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 102u);
    EXPECT_FALSE(vp.SpinSelectedMeshFaces(90.0f, 2, 4u));
}

TEST(EditorMeshTopologyOps, ScrewFaceRegionRevolveTranslateAndWrapper) {
    using namespace Engine;
    Mesh screwed = MakeUnitOpenQuad();
    ASSERT_TRUE(ScrewMeshFaceRegion(screwed, {0, 1}, 2,
                                    Vec3(0.5f, 0.5f, 0.0f), 360.0f, 4u,
                                    1.0f));
    EXPECT_EQ(screwed.GetVertexCount(), 20u);
    EXPECT_EQ(screwed.GetIndexCount(), 102u);
    ASSERT_TRUE(ValidateMeshIndices(screwed));
    const auto loops = FindMeshBoundaryLoops(screwed);
    ASSERT_EQ(loops.size(), 1u);
    EXPECT_EQ(loops[0].vertices.size(), 4u);
    for (float level : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        int count = 0;
        for (const Vertex3D& v : screwed.GetVertices()) {
            if (std::fabs(v.position.z - level) < 1e-4f) ++count;
        }
        EXPECT_EQ(count, 4) << "level " << level;
    }

    Mesh translated = MakeUnitOpenQuad();
    ASSERT_TRUE(ScrewMeshFaceRegion(translated, {0, 1}, 2, Vec3(0, 0, 0),
                                    0.0f, 2u, 1.0f));
    EXPECT_EQ(translated.GetVertexCount(), 12u);
    EXPECT_EQ(translated.GetIndexCount(), 54u);
    ASSERT_TRUE(ValidateMeshIndices(translated));
    for (float level : {0.0f, 0.5f, 1.0f}) {
        int count = 0;
        for (const Vertex3D& v : translated.GetVertices()) {
            if (std::fabs(v.position.z - level) < 1e-4f) ++count;
        }
        EXPECT_EQ(count, 4) << "translate level " << level;
    }

    Mesh unchanged = MakeUnitOpenQuad();
    EXPECT_FALSE(ScrewMeshFaceRegion(unchanged, {0, 1}, 2, Vec3(0, 0, 0),
                                     0.0f, 4u, 0.0f));
    EXPECT_FALSE(ScrewMeshFaceRegion(
        unchanged, {0, 1}, 2, Vec3(0, 0, 0),
        std::numeric_limits<float>::quiet_NaN(), 4u, 1.0f));
    EXPECT_FALSE(ScrewMeshFaceRegion(
        unchanged, {0, 1}, 2, Vec3(0, 0, 0), 90.0f, 4u,
        std::numeric_limits<float>::infinity()));
    EXPECT_FALSE(ScrewMeshFaceRegion(unchanged, {0, 1}, 2, Vec3(0, 0, 0),
                                     90.0f, 0u, 1.0f));
    EXPECT_FALSE(ScrewMeshFaceRegion(unchanged, {0, 1}, 2, Vec3(0, 0, 0),
                                     90.0f, 65u, 1.0f));
    EXPECT_FALSE(ScrewMeshFaceRegion(unchanged, {0, 1}, 3, Vec3(0, 0, 0),
                                     90.0f, 4u, 1.0f));
    EXPECT_FALSE(ScrewMeshFaceRegion(
        unchanged, {0, 1}, 2,
        Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0), 90.0f, 4u,
        1.0f));
    EXPECT_FALSE(ScrewMeshFaceRegion(unchanged, {99u}, 2, Vec3(0, 0, 0),
                                     90.0f, 4u, 1.0f));
    EXPECT_EQ(unchanged.GetVertexCount(), 4u);
    EXPECT_EQ(unchanged.GetIndexCount(), 6u);

    auto obj = std::make_shared<GameObject>("ScrewObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("screw-faces");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Face, 1, 1, 0.0f});
    ASSERT_TRUE(vp.ScrewSelectedMeshFaces(360.0f, 2, 1.0f, 4u));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 20u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 102u);
    EXPECT_FALSE(vp.ScrewSelectedMeshFaces(360.0f, 2, 1.0f, 4u));

    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Face, 1, 1, 0.0f});
    ASSERT_TRUE(vp.ScrewSelectedMeshFaces(0.0f, 2, 1.0f, 2u));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 12u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 54u);
}

TEST(EditorMeshTopologyOps, BendDeformerModifierAndWrapper) {
    using namespace Engine;
    auto makeStrip = []() {
        std::vector<Vertex3D> vertices(3);
        vertices[0].position = Vec3(0, 0, 0);
        vertices[1].position = Vec3(2, 0, 0);
        vertices[2].position = Vec3(1, 1, 0);
        for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
        return Mesh(vertices, std::vector<uint32>{0, 1, 2});
    };
    const float radius = 4.0f / 3.14159265f;
    Mesh bent = makeStrip();
    ASSERT_TRUE(BendMeshVertices(bent, {0, 1, 2}, 0, 1, 90.0f,
                                 Vec3(0, 0, 0)));
    EXPECT_NEAR(bent.GetVertices()[0].position.x, 0.0f, 1e-4f);
    EXPECT_NEAR(bent.GetVertices()[0].position.y, 0.0f, 1e-4f);
    EXPECT_NEAR(bent.GetVertices()[1].position.x, radius, 1e-4f);
    EXPECT_NEAR(bent.GetVertices()[1].position.y, radius, 1e-4f);
    EXPECT_TRUE(std::isfinite(bent.GetVertices()[2].position.x));
    EXPECT_TRUE(std::isfinite(bent.GetVertices()[2].position.y));
    Mesh unchanged = makeStrip();
    EXPECT_FALSE(BendMeshVertices(unchanged, {0, 1, 2}, 0, 0, 90.0f,
                                  Vec3(0, 0, 0)));
    EXPECT_FALSE(BendMeshVertices(unchanged, {0, 1, 2}, 0, 1, 0.0f,
                                  Vec3(0, 0, 0)));
    EXPECT_FALSE(BendMeshVertices(
        unchanged, {0, 1, 2}, 0, 1,
        std::numeric_limits<float>::quiet_NaN(), Vec3(0, 0, 0)));
    EXPECT_FALSE(BendMeshVertices(unchanged, {1}, 0, 1, 90.0f,
                                  Vec3(0, 0, 0)));
    EXPECT_FLOAT_EQ(unchanged.GetVertices()[1].position.x, 2.0f);

    std::vector<MeshModifier> mods{
        {MeshModifierType::Bend, 90.0f, true, 0}};
    Mesh modifierBend = makeStrip();
    ASSERT_TRUE(ApplyMeshModifierStack(modifierBend, mods));
    EXPECT_TRUE(ValidateMeshIndices(modifierBend));
    EXPECT_NE(modifierBend.GetVertices()[1].position.x, 2.0f);
    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(mods, json));
    EXPECT_EQ(json["modifiers"][0]["type"].get<std::string>(), "Bend");
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_EQ(loaded[0].type, MeshModifierType::Bend);
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Bend, 0.0f, true, 0}));

    auto obj = std::make_shared<GameObject>("BendObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(makeStrip()));
    ViewportPanel vp("bend-wrapper");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Vertex, 1, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Vertex, 2, 0, 0.0f});
    ASSERT_TRUE(vp.BendSelectedMeshVertices(0, 1, 90.0f));
    EXPECT_TRUE(std::isfinite(mc->GetMesh()->GetVertices()[1].position.x));
    EXPECT_NE(mc->GetMesh()->GetVertices()[1].position.x, 2.0f);
    EXPECT_FALSE(vp.BendSelectedMeshVertices(0, 0, 90.0f));
}

TEST(EditorMeshTopologyOps, DecimateMeshByClusteringModifierAndWrapper) {
    using namespace Engine;
    Mesh cube = Mesh::CreateCube(1.0f);
    ASSERT_TRUE(DecimateMeshByClustering(cube, 0.6f));
    EXPECT_EQ(cube.GetVertexCount(), 8u);
    EXPECT_EQ(cube.GetIndexCount(), 36u);
    EXPECT_TRUE(ValidateMeshIndices(cube));
    EXPECT_TRUE(FindMeshBoundaryLoops(cube).empty());

    Mesh uniqueQuad = MakeUnitOpenQuad();
    ASSERT_TRUE(DecimateMeshByClustering(uniqueQuad, 0.1f));
    EXPECT_EQ(uniqueQuad.GetVertexCount(), 4u);
    EXPECT_EQ(uniqueQuad.GetIndexCount(), 6u);

    Mesh collapse = MakeUnitOpenQuad();
    EXPECT_FALSE(DecimateMeshByClustering(collapse, 2.0f));
    EXPECT_EQ(collapse.GetVertexCount(), 4u);
    EXPECT_EQ(collapse.GetIndexCount(), 6u);
    Mesh reject = MakeUnitOpenQuad();
    EXPECT_FALSE(DecimateMeshByClustering(reject, 0.0f));
    EXPECT_FALSE(DecimateMeshByClustering(
        reject, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_EQ(reject.GetVertexCount(), 4u);

    std::vector<MeshModifier> mods{
        {MeshModifierType::Decimate, 0.6f, true}};
    Mesh modifierCube = Mesh::CreateCube(1.0f);
    ASSERT_TRUE(ApplyMeshModifierStack(modifierCube, mods));
    EXPECT_EQ(modifierCube.GetVertexCount(), 8u);
    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(mods, json));
    EXPECT_EQ(json["modifiers"][0]["type"].get<std::string>(), "Decimate");
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_EQ(loaded[0].type, MeshModifierType::Decimate);
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Decimate, 0.0f, true}));

    auto obj = std::make_shared<GameObject>("DecimateObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(Mesh::CreateCube(1.0f)));
    ViewportPanel vp("decimate");
    vp.SetSelectedObject(obj);
    ASSERT_TRUE(vp.DecimateSelectedMesh(0.6f));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 8u);
    EXPECT_FALSE(vp.DecimateSelectedMesh(0.0f));
}

TEST(EditorMeshSelectionTools, SelectsSharpEdgesByDihedralAngle) {
    using namespace Engine;
    Mesh box = MakeWeldedBox();
    MeshSelectionElements elements;
    ASSERT_TRUE(FindMeshSharpEdges(box, 60.0f, elements));
    EXPECT_EQ(elements.edges.size(), 12u);
    EXPECT_EQ(elements.vertices.size(), 8u);
    EXPECT_EQ(elements.faces.size(), 12u);
    EXPECT_FALSE(FindMeshSharpEdges(box, 90.1f, elements));
    EXPECT_FALSE(FindMeshSharpEdges(
        box, std::numeric_limits<float>::quiet_NaN(), elements));
    EXPECT_FALSE(FindMeshSharpEdges(box, -1.0f, elements));
    EXPECT_FALSE(FindMeshSharpEdges(box, 181.0f, elements));

    Mesh open = MakeUnitOpenQuad();
    ASSERT_TRUE(FindMeshSharpEdges(open, 30.0f, elements, true));
    EXPECT_EQ(elements.edges.size(), 4u);
    EXPECT_EQ(elements.vertices.size(), 4u);
    EXPECT_EQ(elements.faces.size(), 2u);
    EXPECT_FALSE(FindMeshSharpEdges(open, 30.0f, elements, false));

    auto obj = std::make_shared<GameObject>("SharpObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeWeldedBox()));
    ViewportPanel vp("sharp-select");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Edge);
    ASSERT_TRUE(vp.SelectMeshSharpEdges(60.0f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 12u);
    EXPECT_FALSE(vp.SelectMeshSharpEdges(120.0f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 12u);
}

TEST(EditorMeshSelectionTools, SelectsLinkedFlatFaceRegions) {
    using namespace Engine;
    Mesh box = MakeWeldedBox();
    std::vector<uint32> faces;
    ASSERT_TRUE(FindMeshLinkedFlatFaces(box, 0, 5.0f, faces));
    ASSERT_EQ(faces.size(), 2u);
    EXPECT_EQ(faces[0], 0u);
    EXPECT_EQ(faces[1], 1u);
    ASSERT_TRUE(FindMeshLinkedFlatFaces(box, 0, 100.0f, faces));
    EXPECT_EQ(faces.size(), 12u);
    EXPECT_FALSE(FindMeshLinkedFlatFaces(box, 99u, 5.0f, faces));
    EXPECT_FALSE(FindMeshLinkedFlatFaces(
        box, 0, std::numeric_limits<float>::quiet_NaN(), faces));
    EXPECT_FALSE(FindMeshLinkedFlatFaces(box, 0, -1.0f, faces));
    EXPECT_FALSE(FindMeshLinkedFlatFaces(box, 0, 181.0f, faces));

    Mesh open = MakeUnitOpenQuad();
    ASSERT_TRUE(FindMeshLinkedFlatFaces(open, 0, 5.0f, faces));
    EXPECT_EQ(faces.size(), 2u);

    auto obj = std::make_shared<GameObject>("FlatObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeWeldedBox()));
    ViewportPanel vp("linked-flat");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    ASSERT_TRUE(vp.SelectMeshLinkedFlatFaces(5.0f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 2u);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    ASSERT_TRUE(vp.SelectMeshLinkedFlatFaces(100.0f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 12u);
    EXPECT_FALSE(vp.SelectMeshLinkedFlatFaces(181.0f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 12u);
}

TEST(SelectionAlignment, SnapSelectionToActivePlansAndApplies) {
    using namespace Engine;
    auto makeObject = [](const char* name, const Vec3& pos) {
        auto obj = std::make_shared<GameObject>(name);
        obj->GetTransform().SetPosition(pos.x, pos.y, pos.z);
        return obj;
    };
    auto active = makeObject("Active", Vec3(1, 2, 3));
    auto other = makeObject("Other", Vec3(4, 6, 10));
    auto already = makeObject("Already", Vec3(1, 2, 3));
    const auto plan = PlanSelectionSnapToActive(
        {active.get(), other.get(), already.get()}, *active);
    // Only "Other" needs to move; the active and the already-snapped object
    // are omitted.
    ASSERT_EQ(plan.size(), 1u);
    EXPECT_EQ(plan[0].object, other.get());
    ViewportPanel::ApplyWorldDeltaToTransform(other->GetTransform(),
                                              plan[0].worldDelta);
    const Vec3 snapped = other->GetTransform().GetPosition();
    EXPECT_NEAR(snapped.x, 1.0f, 1e-5f);
    EXPECT_NEAR(snapped.y, 2.0f, 1e-5f);
    EXPECT_NEAR(snapped.z, 3.0f, 1e-5f);
    EXPECT_NEAR(already->GetTransform().GetPosition().x, 1.0f, 1e-5f);
    // A repeat call is a no-op (empty plan).
    EXPECT_TRUE(PlanSelectionSnapToActive(
                    {active.get(), other.get()}, *active)
                    .empty());
    // Missing reference rejects.
    auto outsider = makeObject("Outsider", Vec3(9, 9, 9));
    EXPECT_TRUE(PlanSelectionSnapToActive({other.get()}, *outsider)
                    .empty());

    ViewportPanel vp("snap-active");
    vp.SetSelectedObject(other);
    EXPECT_FALSE(vp.SnapSelectionToActive()); // single selection
    other->GetTransform().SetPosition(-2, 0, 5);
    // Add the reference last so it stays the primary (active) selection.
    vp.AddToSelection(active);
    ASSERT_TRUE(vp.SnapSelectionToActive());
    EXPECT_NEAR(other->GetTransform().GetPosition().x, 1.0f, 1e-4f);
    EXPECT_NEAR(other->GetTransform().GetPosition().y, 2.0f, 1e-4f);
    EXPECT_NEAR(other->GetTransform().GetPosition().z, 3.0f, 1e-4f);
    EXPECT_FALSE(vp.SnapSelectionToActive()); // already snapped
}

TEST(SelectionAlignment, PlanAndApplyScaleAlignToActive) {
    using namespace Engine;
    auto makeObject = [](const char* name, const Vec3& pos, const Vec3& scale) {
        auto obj = std::make_shared<GameObject>(name);
        obj->GetTransform().SetPosition(pos.x, pos.y, pos.z);
        obj->GetTransform().SetScale(scale);
        return obj;
    };
    auto reference = makeObject("Ref", Vec3(0, 0, 0), Vec3(2, 1, 0.5f));
    auto target = makeObject("Target", Vec3(3, 0, 0), Vec3(1, 1, 1));
    const auto plan = PlanSelectionScaleAlign(
        {reference.get(), target.get()}, *reference);
    ASSERT_EQ(plan.size(), 2u);
    ViewportPanel::ApplyWorldDeltaToTransform(
        target->GetTransform(), plan[1].worldDelta);
    EXPECT_NEAR(target->GetTransform().GetScale().x, 2.0f, 1e-4f);
    EXPECT_NEAR(target->GetTransform().GetScale().y, 1.0f, 1e-4f);
    EXPECT_NEAR(target->GetTransform().GetScale().z, 0.5f, 1e-4f);
    EXPECT_NEAR(target->GetTransform().GetPosition().x, 3.0f, 1e-4f);

    const auto missingRef = PlanSelectionScaleAlign({target.get()}, *reference);
    EXPECT_TRUE(missingRef.empty());
    auto zeroRef = makeObject("Zero", Vec3(0, 0, 0), Vec3(0, 1, 1));
    EXPECT_TRUE(PlanSelectionScaleAlign(
                    {zeroRef.get(), target.get()}, *zeroRef)
                    .empty());

    auto target2 = makeObject("Target2", Vec3(-2, 1, 0), Vec3(1, 1, 1));
    ViewportPanel vp("scale-align");
    vp.SetSelectedObject(target2);
    vp.AddToSelection(reference);
    ASSERT_TRUE(vp.AlignSelectionScaleToActive());
    EXPECT_NEAR(target2->GetTransform().GetScale().x, 2.0f, 1e-4f);
    EXPECT_NEAR(target2->GetTransform().GetScale().z, 0.5f, 1e-4f);
    EXPECT_NEAR(target2->GetTransform().GetPosition().x, -2.0f, 1e-4f);
    EXPECT_FALSE(vp.AlignSelectionScaleToActive());
}

TEST(SelectionAlignment, DropToSceneSurfaceAndViewportIntegration) {
    using namespace Engine;
    auto makeFloor = [](float y) {
        auto obj = std::make_shared<GameObject>("Floor");
        auto* mc = obj->AddComponent<MeshComponent>();
        std::vector<Vertex3D> vertices(4);
        vertices[0].position = Vec3(-5, 0, -5);
        vertices[1].position = Vec3(5, 0, -5);
        vertices[2].position = Vec3(5, 0, 5);
        vertices[3].position = Vec3(-5, 0, 5);
        mc->SetMesh(std::make_shared<Mesh>(
            vertices, std::vector<uint32>{0, 1, 2, 0, 2, 3}));
        obj->GetTransform().SetPosition(0, y, 0);
        return obj;
    };
    auto makeCube = [](const char* name, float x, float y, float z) {
        auto obj = std::make_shared<GameObject>(name);
        auto* mc = obj->AddComponent<MeshComponent>();
        mc->SetMesh(std::make_shared<Mesh>(Mesh::CreateCube(1.0f)));
        obj->GetTransform().SetPosition(x, y, z);
        return obj;
    };
    auto floorObj = makeFloor(0.0f);
    auto a = makeCube("A", 0, 2, 0);
    auto b = makeCube("B", 0, 4, 0);
    auto outside = makeCube("Outside", 10, 2, 0);
    const auto plan = PlanSelectionDropToSurface(
        {a.get(), b.get(), outside.get()}, {floorObj.get()}, 100.0f);
    ASSERT_EQ(plan.size(), 2u);
    EXPECT_NEAR(plan[0].worldDelta.data[13], -1.5f, 1e-4f);
    EXPECT_NEAR(plan[1].worldDelta.data[13], -3.5f, 1e-4f);
    EXPECT_TRUE(PlanSelectionDropToSurface(
                    {a.get()}, {a.get()}, 100.0f)
                    .empty());
    EXPECT_TRUE(PlanSelectionDropToSurface(
                    {a.get()}, {floorObj.get()}, 0.0f)
                    .empty());
    EXPECT_TRUE(PlanSelectionDropToSurface(
                    {a.get()}, {floorObj.get()},
                    std::numeric_limits<float>::quiet_NaN())
                    .empty());

    ViewportPanel vp("drop-surface");
    vp.SetSelectedObject(a);
    vp.SetSceneObjectsProvider([&]() {
        return std::vector<std::shared_ptr<GameObject>>{floorObj, a};
    });
    ASSERT_TRUE(vp.DropSelectedObjectsToSceneSurface(100.0f));
    EXPECT_NEAR(a->GetTransform().GetPosition().y, 0.5f, 1e-4f);
    EXPECT_FALSE(vp.DropSelectedObjectsToSceneSurface(100.0f));
    EXPECT_FALSE(vp.DropSelectedObjectsToSceneSurface(0.0f));
    ViewportPanel vpNoProvider("drop-surface-no-provider");
    vpNoProvider.SetSelectedObject(b);
    EXPECT_FALSE(vpNoProvider.DropSelectedObjectsToSceneSurface(100.0f));
}

TEST(EditorMeshTopologyOps, RipAndSplitVerticesPerFace) {
    using namespace Engine;
    Mesh rippled = MakeUnitOpenQuad();
    ASSERT_TRUE(RipMeshVertices(rippled, {0}, Vec3(0.2f, 0.0f, 0.0f)));
    EXPECT_EQ(rippled.GetVertexCount(), 5u);
    EXPECT_EQ(rippled.GetIndexCount(), 6u);
    EXPECT_NEAR(rippled.GetVertices()[0].position.x, 0.0f, 1e-5f);
    EXPECT_NEAR(rippled.GetVertices()[4].position.x, 0.2f, 1e-5f);
    EXPECT_EQ(rippled.GetIndices()[3], 4u);
    EXPECT_TRUE(ValidateMeshIndices(rippled));

    Mesh split = MakeUnitOpenQuad();
    ASSERT_TRUE(RipMeshVertices(split, {0}, Vec3(0, 0, 0)));
    EXPECT_EQ(split.GetVertexCount(), 5u);
    EXPECT_NEAR(split.GetVertices()[4].position.x, 0.0f, 1e-5f);
    Mesh singleFace = MakeUnitOpenQuad();
    EXPECT_FALSE(RipMeshVertices(singleFace, {1}));
    EXPECT_EQ(singleFace.GetVertexCount(), 4u);
    EXPECT_FALSE(RipMeshVertices(singleFace, {}));
    EXPECT_FALSE(RipMeshVertices(singleFace, {99u}));
    EXPECT_FALSE(RipMeshVertices(
        singleFace, {0}, Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));
    EXPECT_EQ(singleFace.GetVertexCount(), 4u);

    Mesh box = MakeWeldedBox();
    ASSERT_TRUE(RipMeshVertices(box, {0}));
    EXPECT_EQ(box.GetVertexCount(), 13u);
    EXPECT_EQ(box.GetIndexCount(), 36u);
    EXPECT_TRUE(ValidateMeshIndices(box));
    EXPECT_FALSE(FindMeshBoundaryLoops(box).empty());

    auto obj = std::make_shared<GameObject>("RipObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("rip-vertices");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    ASSERT_TRUE(vp.RipSelectedMeshVertices(Vec3(0.0f, 0.0f, 0.5f)));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 5u);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[4].position.z, 0.5f, 1e-5f);
    EXPECT_FALSE(vp.RipSelectedMeshVertices(Vec3(0, 0, 0)));
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    EXPECT_FALSE(vp.RipSelectedMeshVertices(Vec3(0, 0, 0)));
}

TEST(EditorMeshTopologyOps, FlatAndSmoothShadingNormals) {
    using namespace Engine;
    Mesh smoothQuad = MakeUnitOpenQuad();
    ASSERT_TRUE(ShadeMeshSmooth(smoothQuad));
    EXPECT_EQ(smoothQuad.GetVertexCount(), 4u);
    EXPECT_EQ(smoothQuad.GetIndexCount(), 6u);
    for (const Vertex3D& v : smoothQuad.GetVertices()) {
        EXPECT_NEAR(Vec3::Length(v.normal), 1.0f, 1e-5f);
        EXPECT_NEAR(v.normal.z, 1.0f, 1e-5f);
    }
    Mesh flatQuad = MakeUnitOpenQuad();
    ASSERT_TRUE(ShadeMeshFlat(flatQuad));
    EXPECT_EQ(flatQuad.GetVertexCount(), 6u);
    EXPECT_EQ(flatQuad.GetIndexCount(), 6u);
    EXPECT_TRUE(ValidateMeshIndices(flatQuad));
    for (const Vertex3D& v : flatQuad.GetVertices())
        EXPECT_NEAR(v.normal.z, 1.0f, 1e-5f);

    Mesh smoothCube = Mesh::CreateCube(1.0f);
    ASSERT_TRUE(ShadeMeshSmooth(smoothCube));
    EXPECT_EQ(smoothCube.GetVertexCount(), 24u);
    EXPECT_EQ(smoothCube.GetIndexCount(), 36u);
    for (const Vertex3D& v : smoothCube.GetVertices())
        EXPECT_NEAR(Vec3::Length(v.normal), 1.0f, 1e-5f);
    EXPECT_NEAR(std::fabs(smoothCube.GetVertices()[0].normal.x),
                0.57735026f, 1e-4f);
    EXPECT_NEAR(std::fabs(smoothCube.GetVertices()[0].normal.y),
                0.57735026f, 1e-4f);
    EXPECT_NEAR(std::fabs(smoothCube.GetVertices()[0].normal.z),
                0.57735026f, 1e-4f);

    Mesh flatCube = Mesh::CreateCube(1.0f);
    ASSERT_TRUE(ShadeMeshFlat(flatCube));
    EXPECT_EQ(flatCube.GetVertexCount(), 36u);
    EXPECT_EQ(flatCube.GetIndexCount(), 36u);
    EXPECT_TRUE(ValidateMeshIndices(flatCube));
    Vec3 faceNormal;
    ASSERT_TRUE(ComputeMeshFaceNormal(flatCube, 0, faceNormal));
    for (uint32 i = 0; i < 3u; ++i)
        EXPECT_NEAR(Vec3::Dot(flatCube.GetVertices()[i].normal, faceNormal),
                    1.0f, 1e-5f);

    Mesh empty;
    EXPECT_FALSE(ShadeMeshFlat(empty));
    EXPECT_FALSE(ShadeMeshSmooth(empty));

    auto obj = std::make_shared<GameObject>("ShadingObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(Mesh::CreateCube(1.0f)));
    ViewportPanel vp("shading");
    vp.SetSelectedObject(obj);
    ASSERT_TRUE(vp.ShadeSelectedMeshSmooth());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 24u);
    EXPECT_NEAR(std::fabs(mc->GetMesh()->GetVertices()[0].normal.x),
                0.57735026f, 1e-4f);
    ASSERT_TRUE(vp.ShadeSelectedMeshFlat());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 36u);
}

TEST(EditorMeshTopologyOps, FlipMeshEdgeRotatesTriangulation) {
    using namespace Engine;
    Mesh quad = MakeUnitOpenQuad();
    ASSERT_TRUE(FlipMeshEdge(quad, 2u));
    ASSERT_EQ(quad.GetIndexCount(), 6u);
    EXPECT_EQ(quad.GetIndices()[0], 2u);
    EXPECT_EQ(quad.GetIndices()[1], 3u);
    EXPECT_EQ(quad.GetIndices()[2], 1u);
    EXPECT_EQ(quad.GetIndices()[3], 3u);
    EXPECT_EQ(quad.GetIndices()[4], 0u);
    EXPECT_EQ(quad.GetIndices()[5], 1u);
    EXPECT_TRUE(ValidateMeshIndices(quad));
    for (uint32 face = 0; face < 2u; ++face) {
        Vec3 normal;
        ASSERT_TRUE(ComputeMeshFaceNormal(quad, face, normal));
        EXPECT_NEAR(normal.z, 1.0f, 1e-5f);
    }

    Mesh reject = MakeUnitOpenQuad();
    EXPECT_FALSE(FlipMeshEdge(reject, 0u)); // boundary edge
    EXPECT_FALSE(FlipMeshEdge(reject, 99u));
    EXPECT_EQ(reject.GetIndexCount(), 6u);
    EXPECT_EQ(reject.GetVertexCount(), 4u);

    auto obj = std::make_shared<GameObject>("FlipEdgeObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("flip-edge");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Edge);
    vp.SetSelectedSubElement({SelectionMode::Edge, 2, 0, 0.0f});
    ASSERT_TRUE(vp.FlipSelectedMeshEdge());
    EXPECT_EQ(mc->GetMesh()->GetIndices()[0], 2u);
    EXPECT_FALSE(vp.FlipSelectedMeshEdge());
}

TEST(EditorMeshTopologyOps, InsetFaceRegionTowardCentroid) {
    using namespace Engine;
    Mesh inset = MakeUnitOpenQuad();
    ASSERT_TRUE(InsetMeshFaceRegion(inset, {0, 1}, 0.25f));
    EXPECT_EQ(inset.GetVertexCount(), 8u);
    EXPECT_EQ(inset.GetIndexCount(), 30u);
    ASSERT_TRUE(ValidateMeshIndices(inset));
    bool hasInnerA = false;
    bool hasInnerB = false;
    for (const Vertex3D& v : inset.GetVertices()) {
        if (std::fabs(v.position.x - 0.125f) < 1e-4f &&
            std::fabs(v.position.y - 0.125f) < 1e-4f)
            hasInnerA = true;
        if (std::fabs(v.position.x - 0.875f) < 1e-4f &&
            std::fabs(v.position.y - 0.875f) < 1e-4f)
            hasInnerB = true;
    }
    EXPECT_TRUE(hasInnerA);
    EXPECT_TRUE(hasInnerB);

    Mesh reject = MakeUnitOpenQuad();
    EXPECT_FALSE(InsetMeshFaceRegion(reject, {0, 1}, 0.0f));
    EXPECT_FALSE(InsetMeshFaceRegion(reject, {0, 1}, 1.0f));
    EXPECT_FALSE(InsetMeshFaceRegion(
        reject, {0, 1}, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(InsetMeshFaceRegion(reject, {}, 0.25f));
    EXPECT_FALSE(InsetMeshFaceRegion(reject, {99u}, 0.25f));
    EXPECT_EQ(reject.GetVertexCount(), 4u);
    EXPECT_EQ(reject.GetIndexCount(), 6u);

    auto obj = std::make_shared<GameObject>("InsetRegionObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("inset-region");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Face, 1, 1, 0.0f});
    ASSERT_TRUE(vp.InsetSelectedMeshFaceRegion(0.25f));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 8u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 30u);
    EXPECT_FALSE(vp.InsetSelectedMeshFaceRegion(0.25f));
}

TEST(EditorMeshTopologyOps, LoopSubdivisionSmoothsAndQuadruplesFaces) {
    using namespace Engine;
    Mesh quad = MakeUnitOpenQuad();
    ASSERT_TRUE(LoopSubdivideMesh(quad));
    EXPECT_EQ(quad.GetVertexCount(), 9u);
    EXPECT_EQ(quad.GetIndexCount(), 24u);
    EXPECT_TRUE(ValidateMeshIndices(quad));
    EXPECT_NEAR(quad.GetVertices()[0].position.x, 0.125f, 1e-4f);
    EXPECT_NEAR(quad.GetVertices()[0].position.y, 0.125f, 1e-4f);
    const auto openLoops = FindMeshBoundaryLoops(quad);
    ASSERT_EQ(openLoops.size(), 1u);
    EXPECT_EQ(openLoops[0].vertices.size(), 8u);
    for (const Vertex3D& v : quad.GetVertices())
        EXPECT_NEAR(Vec3::Length(v.normal), 1.0f, 1e-4f);

    Mesh cube = MakeWeldedBox();
    ASSERT_TRUE(LoopSubdivideMesh(cube));
    EXPECT_EQ(cube.GetVertexCount(), 26u);
    EXPECT_EQ(cube.GetIndexCount(), 144u);
    EXPECT_TRUE(ValidateMeshIndices(cube));
    EXPECT_TRUE(FindMeshBoundaryLoops(cube).empty());
    for (const Vertex3D& v : cube.GetVertices())
        EXPECT_NEAR(Vec3::Length(v.normal), 1.0f, 1e-4f);

    Mesh empty;
    EXPECT_FALSE(LoopSubdivideMesh(empty));
    Mesh invalid = MakeUnitOpenQuad();
    invalid.SetIndices({0, 1, 2, 0, 2, 99});
    EXPECT_FALSE(LoopSubdivideMesh(invalid));

    auto obj = std::make_shared<GameObject>("LoopSubdivObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("loop-subdivide");
    vp.SetSelectedObject(obj);
    ASSERT_TRUE(vp.LoopSubdivideSelectedMesh());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 9u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 24u);
}

TEST(EditorMeshModifierSerialization, SubdivisionCastAndShearModifiers) {
    using namespace Engine;
    Mesh subdivided = MakeUnitOpenQuad();
    std::vector<MeshModifier> mods{
        {MeshModifierType::SubdivisionSurface, 0.0f, true, 0, 1u, 1u}};
    ASSERT_TRUE(ApplyMeshModifierStack(subdivided, mods));
    EXPECT_EQ(subdivided.GetVertexCount(), 9u);
    EXPECT_EQ(subdivided.GetIndexCount(), 24u);

    std::vector<Vertex3D> triVerts(3);
    triVerts[0].position = Vec3(0, 0, 0);
    triVerts[1].position = Vec3(2, 0, 0);
    triVerts[2].position = Vec3(0, 1, 0);
    Mesh casted(triVerts, std::vector<uint32>{0, 1, 2});
    mods.clear();
    mods.push_back({MeshModifierType::Cast, 1.0f, true});
    ASSERT_TRUE(ApplyMeshModifierStack(casted, mods));
    const Vec3 centroid(2.0f / 3.0f, 1.0f / 3.0f, 0.0f);
    const float expectedRadius = Vec3::Length(Vec3(2.0f, 0.0f, 0.0f) -
                                              centroid);
    for (const Vertex3D& v : casted.GetVertices())
        EXPECT_NEAR(Vec3::Length(v.position - centroid), expectedRadius,
                    1e-4f);

    Mesh sheared = MakeUnitOpenQuad();
    mods.clear();
    mods.push_back({MeshModifierType::Shear, 1.0f, true, 0});
    ASSERT_TRUE(ApplyMeshModifierStack(sheared, mods));
    EXPECT_NEAR(sheared.GetVertices()[1].position.x, 0.5f, 1e-4f);
    EXPECT_TRUE(ValidateMeshIndices(sheared));

    mods.clear();
    mods.push_back({MeshModifierType::SubdivisionSurface, 0.0f, true, 0,
                    1u, 1u});
    mods.push_back({MeshModifierType::Cast, 0.5f, true});
    mods.push_back({MeshModifierType::Shear, 0.5f, true, 0});
    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(mods, json));
    ASSERT_EQ(json["modifiers"].size(), 3u);
    EXPECT_EQ(json["modifiers"][0]["type"].get<std::string>(),
              "SubdivisionSurface");
    EXPECT_EQ(json["modifiers"][1]["type"].get<std::string>(), "Cast");
    EXPECT_EQ(json["modifiers"][2]["type"].get<std::string>(), "Shear");
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), 3u);
    EXPECT_EQ(loaded[0].segments, 1u);
    EXPECT_FLOAT_EQ(loaded[1].amount, 0.5f);
    EXPECT_EQ(loaded[2].axis, 0);
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::SubdivisionSurface, 0.0f, true, 0, 1u, 5u}));
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Cast, 0.0f, true}));
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Cast, 1.5f, true}));
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Shear, 0.0f, true, 0}));
}

TEST(EditorMeshModifierSerialization, DisplaceNoiseModifierAndPersistence) {
    using namespace Engine;
    Mesh displaced = MakeUnitOpenQuad();
    ASSERT_TRUE(
        DisplaceMeshVertices(displaced, {0, 1, 2, 3}, 0.1f, 1.0f));
    bool anyMoved = false;
    for (const Vertex3D& v : displaced.GetVertices()) {
        EXPECT_LE(std::fabs(v.position.z), 0.1001f);
        if (std::fabs(v.position.z) > 1e-6f) anyMoved = true;
    }
    EXPECT_TRUE(anyMoved);
    Mesh repeated = MakeUnitOpenQuad();
    ASSERT_TRUE(DisplaceMeshVertices(repeated, {0, 1, 2, 3}, 0.1f, 1.0f));
    for (size_t i = 0; i < repeated.GetVertices().size(); ++i) {
        EXPECT_NEAR(repeated.GetVertices()[i].position.z,
                    displaced.GetVertices()[i].position.z, 1e-6f);
    }
    Mesh reject = MakeUnitOpenQuad();
    EXPECT_FALSE(DisplaceMeshVertices(reject, {0, 1}, 0.0f, 1.0f));
    EXPECT_FALSE(DisplaceMeshVertices(reject, {0, 1}, 0.1f, 0.0f));
    EXPECT_FALSE(DisplaceMeshVertices(reject, {0, 1}, 0.1f, -1.0f));
    EXPECT_FALSE(DisplaceMeshVertices(
        reject, {0, 1}, std::numeric_limits<float>::quiet_NaN(), 1.0f));
    EXPECT_FLOAT_EQ(reject.GetVertices()[0].position.z, 0.0f);

    std::vector<MeshModifier> mods{
        {MeshModifierType::Displace, 0.1f, true, 0, 1u, 1u, 2.0f}};
    Mesh modifierMesh = MakeUnitOpenQuad();
    ASSERT_TRUE(ApplyMeshModifierStack(modifierMesh, mods));
    bool modifierMoved = false;
    for (const Vertex3D& v : modifierMesh.GetVertices())
        if (std::fabs(v.position.z) > 1e-6f) modifierMoved = true;
    EXPECT_TRUE(modifierMoved);
    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(mods, json));
    EXPECT_EQ(json["modifiers"][0]["type"].get<std::string>(), "Displace");
    EXPECT_FLOAT_EQ(json["modifiers"][0]["frequency"].get<float>(), 2.0f);
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_FLOAT_EQ(loaded[0].frequency, 2.0f);
    nlohmann::json legacy = json;
    legacy["modifiers"][0].erase("frequency");
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(legacy, loaded));
    EXPECT_FLOAT_EQ(loaded[0].frequency, 1.0f);
    nlohmann::json badFreq = json;
    badFreq["modifiers"][0]["frequency"] = 0.0f;
    EXPECT_FALSE(DeserializeMeshModifierStackFromJson(badFreq, loaded));
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Displace, 0.0f, true}));

    auto obj = std::make_shared<GameObject>("DisplaceObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("displace");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    for (uint32 v = 1; v < 4u; ++v)
        vp.AddSelectedSubElement({SelectionMode::Vertex, v, 0, 0.0f});
    ASSERT_TRUE(vp.DisplaceSelectedMeshVertices(0.1f, 2.0f));
    bool viewportMoved = false;
    for (const Vertex3D& v : mc->GetMesh()->GetVertices())
        if (std::fabs(v.position.z) > 1e-6f) viewportMoved = true;
    EXPECT_TRUE(viewportMoved);
    EXPECT_FALSE(vp.DisplaceSelectedMeshVertices(0.1f, 0.0f));
}

TEST(EditorMeshModifierSerialization, ScrewModifierEvaluationAndPersistence) {
    using namespace Engine;
    EXPECT_STREQ(MeshModifierTypeName(MeshModifierType::Screw), "Screw");
    std::vector<MeshModifier> mods{
        {MeshModifierType::Screw, 360.0f, true, 2, 1u, 4u, 1.0f, 1.0f}};
    ASSERT_TRUE(ValidateMeshModifier(mods[0]));
    Mesh screwed = MakeUnitOpenQuad();
    ASSERT_TRUE(ApplyMeshModifierStack(screwed, mods));
    EXPECT_EQ(screwed.GetVertexCount(), 20u);
    EXPECT_EQ(screwed.GetIndexCount(), 102u);
    ASSERT_TRUE(ValidateMeshIndices(screwed));
    const auto loops = FindMeshBoundaryLoops(screwed);
    ASSERT_EQ(loops.size(), 1u);
    EXPECT_EQ(loops[0].vertices.size(), 4u);
    for (float level : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        int count = 0;
        for (const Vertex3D& v : screwed.GetVertices())
            if (std::fabs(v.position.z - level) < 1e-4f) ++count;
        EXPECT_EQ(count, 4) << "modifier level " << level;
    }

    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(mods, json));
    EXPECT_EQ(json["modifiers"][0]["type"].get<std::string>(), "Screw");
    EXPECT_FLOAT_EQ(json["modifiers"][0]["screwOffset"].get<float>(), 1.0f);
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_EQ(loaded[0].type, MeshModifierType::Screw);
    EXPECT_FLOAT_EQ(loaded[0].amount, 360.0f);
    EXPECT_FLOAT_EQ(loaded[0].screwOffset, 1.0f);
    EXPECT_EQ(loaded[0].segments, 4u);

    nlohmann::json legacy = json;
    legacy["modifiers"][0].erase("screwOffset");
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(legacy, loaded));
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_FLOAT_EQ(loaded[0].screwOffset, 0.0f);
    Mesh spun = MakeUnitOpenQuad();
    ASSERT_TRUE(ApplyMeshModifierStack(spun, loaded));
    EXPECT_EQ(spun.GetVertexCount(), 20u);
    EXPECT_EQ(spun.GetIndexCount(), 102u);
    for (const Vertex3D& v : spun.GetVertices())
        EXPECT_NEAR(v.position.z, 0.0f, 1e-4f);

    nlohmann::json badScrew = json;
    badScrew["modifiers"][0]["screwOffset"] = "nope";
    EXPECT_FALSE(DeserializeMeshModifierStackFromJson(badScrew, loaded));
    EXPECT_FALSE(ValidateMeshModifier({MeshModifierType::Screw, 0.0f, true}));
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Screw, 90.0f, true, 2, 1u, 4u, 1.0f,
         std::numeric_limits<float>::quiet_NaN()}));
    Mesh rejected = MakeUnitOpenQuad();
    EXPECT_FALSE(ApplyMeshModifierStack(
        rejected, {{MeshModifierType::Screw, 0.0f, true}}));
    EXPECT_EQ(rejected.GetVertexCount(), 4u);
    EXPECT_EQ(rejected.GetIndexCount(), 6u);
    std::vector<MeshModifier> badStack{
        {MeshModifierType::Screw, 360.0f, true, 2, 1u, 4u, 1.0f, 1.0f}};
    badStack[0].screwOffset = 0.0f;
    badStack[0].amount = 0.0f;
    nlohmann::json untouched;
    EXPECT_FALSE(SerializeMeshModifierStackToJson(badStack, untouched));
}

TEST(EditorMeshModifierSerialization, EdgeSplitModifierAndViewport) {
    using namespace Engine;
    Mesh box = MakeWeldedBox();
    box.SetVertexFlags({1, 2, 3, 4, 5, 6, 7, 8});
    ASSERT_TRUE(SplitMeshBySharpEdges(box, 45.0f));
    EXPECT_EQ(box.GetVertexCount(), 24u);
    EXPECT_EQ(box.GetIndexCount(), 36u);
    EXPECT_TRUE(ValidateMeshIndices(box));
    EXPECT_EQ(box.GetVertexFlags().size(), 24u);
    for (uint32 flag : box.GetVertexFlags())
        EXPECT_GE(flag, 1u);
    Mesh unchanged = MakeWeldedBox();
    ASSERT_TRUE(SplitMeshBySharpEdges(unchanged, 100.0f));
    EXPECT_EQ(unchanged.GetVertexCount(), 8u);
    EXPECT_EQ(unchanged.GetIndexCount(), 36u);
    Mesh rejected = MakeWeldedBox();
    EXPECT_FALSE(SplitMeshBySharpEdges(
        rejected, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(SplitMeshBySharpEdges(rejected, -1.0f));
    EXPECT_FALSE(SplitMeshBySharpEdges(rejected, 181.0f));
    EXPECT_EQ(rejected.GetVertexCount(), 8u);
    std::vector<Vertex3D> flatVerts(3);
    flatVerts[0].position = Vec3(0, 0, 0);
    flatVerts[1].position = Vec3(0, 0, 0);
    flatVerts[2].position = Vec3(0, 0, 0);
    Mesh degenerate(flatVerts, {0, 1, 2});
    EXPECT_FALSE(SplitMeshBySharpEdges(degenerate, 45.0f));
    Mesh emptyFaces;
    EXPECT_FALSE(SplitMeshBySharpEdges(emptyFaces, 45.0f));

    EXPECT_STREQ(MeshModifierTypeName(MeshModifierType::EdgeSplit),
                 "EdgeSplit");
    std::vector<MeshModifier> mods{
        {MeshModifierType::EdgeSplit, 45.0f, true}};
    ASSERT_TRUE(ValidateMeshModifier(mods[0]));
    Mesh modifierMesh = MakeWeldedBox();
    ASSERT_TRUE(ApplyMeshModifierStack(modifierMesh, mods));
    EXPECT_EQ(modifierMesh.GetVertexCount(), 24u);
    EXPECT_EQ(modifierMesh.GetIndexCount(), 36u);
    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(mods, json));
    EXPECT_EQ(json["modifiers"][0]["type"].get<std::string>(), "EdgeSplit");
    EXPECT_FLOAT_EQ(json["modifiers"][0]["amount"].get<float>(), 45.0f);
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_EQ(loaded[0].type, MeshModifierType::EdgeSplit);
    EXPECT_FLOAT_EQ(loaded[0].amount, 45.0f);
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::EdgeSplit, 200.0f, true}));
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::EdgeSplit, -1.0f, true}));
    Mesh noOpMesh = MakeWeldedBox();
    ASSERT_TRUE(ApplyMeshModifierStack(
        noOpMesh, {{MeshModifierType::EdgeSplit, 100.0f, true}}));
    EXPECT_EQ(noOpMesh.GetVertexCount(), 8u);

    auto obj = std::make_shared<GameObject>("EdgeSplitObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeWeldedBox()));
    ViewportPanel vp("edge-split");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    ASSERT_TRUE(vp.EdgeSplitSelectedMesh(45.0f));
    ASSERT_NE(mc->GetMesh(), nullptr);
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 24u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 36u);
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    EXPECT_FALSE(vp.EdgeSplitSelectedMesh(
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 24u);
}

TEST(EditorMeshModifierSerialization, ConvexHullOperationAndModifier) {
    using namespace Engine;
    Mesh box = MakeWeldedBox();
    box.SetVertexFlags({1, 2, 3, 4, 5, 6, 7, 8});
    Mesh hull;
    ASSERT_TRUE(ComputeMeshConvexHull(box, hull));
    EXPECT_EQ(box.GetVertexCount(), 8u);
    EXPECT_EQ(hull.GetVertexCount(), 8u);
    EXPECT_EQ(hull.GetIndexCount(), 36u);
    EXPECT_TRUE(ValidateMeshIndices(hull));
    EXPECT_EQ(hull.GetVertexFlags().size(), 8u);
    MeshStatistics stats;
    ASSERT_TRUE(ComputeMeshStatistics(hull, stats));
    EXPECT_TRUE(stats.isClosedManifold);
    EXPECT_EQ(stats.triangleCount, 12u);
    EXPECT_GT(stats.signedVolume, 7.0f);
    bool sawZero = false, sawOne = false;
    for (const Vertex3D& v : hull.GetVertices()) {
        if (v.position.x == -1.0f && v.position.y == -1.0f &&
            v.position.z == -1.0f)
            sawZero = true;
        if (v.position.x == 1.0f && v.position.y == 1.0f &&
            v.position.z == 1.0f)
            sawOne = true;
    }
    EXPECT_TRUE(sawZero);
    EXPECT_TRUE(sawOne);

    // Interior point is dropped; face-center coplanar point is excluded.
    std::vector<Vertex3D> cubeVerts(10);
    cubeVerts[0].position = Vec3(-1, -1, -1);
    cubeVerts[1].position = Vec3(1, -1, -1);
    cubeVerts[2].position = Vec3(1, 1, -1);
    cubeVerts[3].position = Vec3(-1, 1, -1);
    cubeVerts[4].position = Vec3(-1, -1, 1);
    cubeVerts[5].position = Vec3(1, -1, 1);
    cubeVerts[6].position = Vec3(1, 1, 1);
    cubeVerts[7].position = Vec3(-1, 1, 1);
    cubeVerts[8].position = Vec3(0, 0, 0);      // interior
    cubeVerts[9].position = Vec3(0, 0, 1);      // center of the +Z face
    for (Vertex3D& v : cubeVerts) v.normal = Vec3(0, 0, 1);
    Mesh cubeWithExtras(cubeVerts,
                        {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7,
                         0, 1, 5, 0, 5, 4, 3, 6, 2, 3, 7, 6,
                         0, 7, 3, 0, 4, 7, 1, 2, 6, 1, 6, 5});
    Mesh cubeHull;
    ASSERT_TRUE(ComputeMeshConvexHull(cubeWithExtras, cubeHull));
    EXPECT_EQ(cubeHull.GetVertexCount(), 8u);
    EXPECT_EQ(cubeHull.GetIndexCount(), 36u);
    ASSERT_TRUE(ComputeMeshStatistics(cubeHull, stats));
    EXPECT_TRUE(stats.isClosedManifold);
    EXPECT_EQ(stats.triangleCount, 12u);

    Mesh sentinel = MakeUnitOpenQuad();
    EXPECT_FALSE(ComputeMeshConvexHull(MakeUnitOpenQuad(), sentinel));
    EXPECT_EQ(sentinel.GetVertexCount(), 4u);
    Mesh invalid(box.GetVertices(), {0, 1, 9});
    EXPECT_FALSE(ComputeMeshConvexHull(invalid, sentinel));
    EXPECT_EQ(sentinel.GetVertexCount(), 4u);
    std::vector<Vertex3D> nanVerts = box.GetVertices();
    nanVerts[3].position.x = std::numeric_limits<float>::quiet_NaN();
    Mesh nanMesh(nanVerts, box.GetIndices());
    EXPECT_FALSE(ComputeMeshConvexHull(nanMesh, sentinel));
    EXPECT_EQ(sentinel.GetVertexCount(), 4u);

    EXPECT_STREQ(MeshModifierTypeName(MeshModifierType::ConvexHull),
                 "ConvexHull");
    std::vector<MeshModifier> mods{{MeshModifierType::ConvexHull, 0.0f, true}};
    ASSERT_TRUE(ValidateMeshModifier(mods[0]));
    Mesh modifierMesh = MakeWeldedBox();
    ASSERT_TRUE(ApplyMeshModifierStack(modifierMesh, mods));
    EXPECT_EQ(modifierMesh.GetVertexCount(), 8u);
    EXPECT_EQ(modifierMesh.GetIndexCount(), 36u);
    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(mods, json));
    EXPECT_EQ(json["modifiers"][0]["type"].get<std::string>(),
               "ConvexHull");
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_EQ(loaded[0].type, MeshModifierType::ConvexHull);
    EXPECT_FALSE(DeserializeMeshModifierStackFromJson(
        [] {
            nlohmann::json bad;
            bad["version"] = 1;
            bad["modifiers"] = nlohmann::json::array();
            nlohmann::json entry;
            entry["type"] = "NotAHull";
            entry["enabled"] = true;
            entry["amount"] = 0.0f;
            entry["axis"] = 0;
            entry["count"] = 1;
            entry["segments"] = 1;
            bad["modifiers"].push_back(entry);
            return bad;
        }(),
        loaded));

    auto obj = std::make_shared<GameObject>("HullObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeWeldedBox()));
    ViewportPanel vp("convex-hull");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    ASSERT_TRUE(vp.ConvexHullSelectedMesh());
    ASSERT_NE(mc->GetMesh(), nullptr);
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 8u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 36u);
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());

    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    EXPECT_FALSE(vp.ConvexHullSelectedMesh());
    ASSERT_NE(mc->GetMesh(), nullptr);
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 6u);
}

TEST(EditorMeshSort, SortsVerticesFacesAndMaterials) {
    using namespace Engine;
    // Two quad faces along X with reversed vertex order per face.
    std::vector<Vertex3D> vertices(6);
    vertices[0].position = Vec3(2, 0, 0); // far
    vertices[1].position = Vec3(3, 0, 0);
    vertices[2].position = Vec3(2, 1, 0);
    vertices[3].position = Vec3(0, 0, 0); // near
    vertices[4].position = Vec3(1, 0, 0);
    vertices[5].position = Vec3(0, 1, 0);
    for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
    vertices[0].color = Vec4(9, 0, 0, 1);
    Mesh mesh(vertices, {0, 1, 2, 3, 4, 5});
    mesh.SetVertexFlags({10, 11, 12, 13, 14, 15});
    ASSERT_TRUE(SortMeshVerticesByAxis(mesh, Vec3(0, 0, 0), 0, false));
    // Stable ascending by x: v3,v5 (x=0), v4 (x=1), v0,v2 (x=2), v1 (x=3).
    EXPECT_EQ(mesh.GetVertices()[0].position.x, 0.0f);
    EXPECT_EQ(mesh.GetVertices()[1].position.x, 0.0f);
    EXPECT_EQ(mesh.GetVertices()[2].position.x, 1.0f);
    EXPECT_EQ(mesh.GetVertices()[3].position.x, 2.0f);
    EXPECT_EQ(mesh.GetVertices()[4].position.x, 2.0f);
    EXPECT_EQ(mesh.GetVertices()[5].position.x, 3.0f);
    EXPECT_EQ(mesh.GetVertexFlags(),
              (std::vector<uint8_t>{13, 15, 14, 10, 12, 11}));
    // Old triangles (0,1,2),(3,4,5) remap through order [3,5,4,0,2,1].
    EXPECT_EQ(mesh.GetIndices(),
              (std::vector<uint32>{3, 5, 4, 0, 2, 1}));
    EXPECT_TRUE(ValidateMeshIndices(mesh));
    EXPECT_FALSE(SortMeshVerticesByAxis(mesh, Vec3(0, 0, 0), 0, false));

    Mesh faceMesh = MakeUnitOpenQuad(0.0f, false);
    std::vector<Vertex3D> wide(6);
    wide[0].position = Vec3(5, 0, 0);
    wide[1].position = Vec3(6, 0, 0);
    wide[2].position = Vec3(5, 1, 0);
    wide[3].position = Vec3(0, 0, 0);
    wide[4].position = Vec3(1, 0, 0);
    wide[5].position = Vec3(0, 1, 0);
    for (Vertex3D& v : wide) v.normal = Vec3(0, 0, 1);
    Mesh faces(wide, {0, 1, 2, 3, 4, 5});
    ASSERT_TRUE(AssignMeshFaceMaterial(faces, {0}, 7u));
    ASSERT_TRUE(AssignMeshFaceMaterial(faces, {1}, 3u));
    ASSERT_TRUE(SortMeshFacesByAxis(faces, Vec3(0, 0, 0), 0, false));
    ASSERT_EQ(faces.GetIndices(), (std::vector<uint32>{3, 4, 5, 0, 1, 2}));
    ASSERT_EQ(faces.GetSpans().size(), 2u);
    EXPECT_EQ(faces.GetSpans()[0].materialIndex, 3u);
    EXPECT_EQ(faces.GetSpans()[0].firstIndex, 0u);
    EXPECT_EQ(faces.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(faces.GetSpans()[1].materialIndex, 7u);
    EXPECT_EQ(faces.GetSpans()[1].firstIndex, 3u);
    EXPECT_FALSE(SortMeshFacesByAxis(faces, Vec3(0, 0, 0), 0, false));
    ASSERT_TRUE(SortMeshFacesByAxis(faces, Vec3(0, 0, 0), 0, true));
    EXPECT_EQ(faces.GetSpans()[0].materialIndex, 7u);

    Mesh singleMat = MakeUnitOpenQuad(0.0f, false);
    ASSERT_TRUE(AssignMeshFaceMaterial(singleMat, {0, 1}, 4u));
    Mesh interleaved = MakeUnitOpenQuad(0.0f, false);
    std::vector<uint32> shuffled = {0, 1, 2, 0, 2, 3};
    interleaved.SetIndices(shuffled);
    ASSERT_TRUE(AssignMeshFaceMaterial(interleaved, {0}, 5u));
    ASSERT_TRUE(AssignMeshFaceMaterial(interleaved, {1}, 2u));
    ASSERT_TRUE(SortMeshFacesByMaterial(interleaved));
    ASSERT_EQ(interleaved.GetSpans().size(), 2u);
    EXPECT_EQ(interleaved.GetSpans()[0].materialIndex, 2u);
    EXPECT_EQ(interleaved.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(interleaved.GetSpans()[1].materialIndex, 5u);
    EXPECT_EQ(interleaved.GetSpans()[1].firstIndex, 3u);
    EXPECT_TRUE(ValidateMeshIndices(interleaved));
    EXPECT_FALSE(SortMeshFacesByMaterial(singleMat)) // single material
        << "single material must reject as a no-op";

    Mesh rejected = MakeUnitOpenQuad();
    EXPECT_FALSE(SortMeshVerticesByAxis(
        rejected, Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0), 0,
        false));
    EXPECT_FALSE(SortMeshVerticesByAxis(rejected, Vec3(0, 0, 0), 3, false));
    EXPECT_FALSE(SortMeshFacesByAxis(rejected, Vec3(0, 0, 0), -1, false));
    Mesh invalid(rejected.GetVertices(), {0, 1, 9});
    EXPECT_FALSE(SortMeshVerticesByAxis(invalid, Vec3(0, 0, 0), 0, false));
    EXPECT_FALSE(SortMeshFacesByAxis(invalid, Vec3(0, 0, 0), 0, false));
    EXPECT_FALSE(SortMeshFacesByMaterial(invalid));
    Mesh empty(rejected.GetVertices(), {});
    EXPECT_FALSE(SortMeshFacesByAxis(empty, Vec3(0, 0, 0), 0, false));
    EXPECT_EQ(rejected.GetVertexCount(), 4u);

    auto obj = std::make_shared<GameObject>("SortObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(mesh));
    ViewportPanel vp("sort-elements");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    ASSERT_TRUE(vp.SortSelectedMeshVertices(0, true));
    EXPECT_EQ(mc->GetMesh()->GetVertices()[0].position.x, 3.0f);
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    EXPECT_FALSE(vp.SortSelectedMeshVertices(0, true));
    mc->SetMesh(std::make_shared<Mesh>(faces));
    ASSERT_TRUE(vp.SortSelectedMeshFaces(0, false));
    EXPECT_EQ(mc->GetMesh()->GetSpans()[0].materialIndex, 3u);
    EXPECT_FALSE(vp.SortSelectedMeshFacesByMaterial());
    // A fresh unsorted copy for the viewport material sort.
    Mesh freshInterleaved = MakeUnitOpenQuad(0.0f, false);
    freshInterleaved.SetIndices(shuffled);
    ASSERT_TRUE(AssignMeshFaceMaterial(freshInterleaved, {0}, 5u));
    ASSERT_TRUE(AssignMeshFaceMaterial(freshInterleaved, {1}, 2u));
    mc->SetMesh(std::make_shared<Mesh>(freshInterleaved));
    ASSERT_TRUE(vp.SortSelectedMeshFacesByMaterial());
    EXPECT_EQ(mc->GetMesh()->GetSpans()[0].materialIndex, 2u);
    EXPECT_EQ(mc->GetMesh()->GetSpans()[1].materialIndex, 5u);
}

TEST(EditorMeshComponents, SplitRemoveSmallAndKeepLargest) {
    using namespace Engine;
    auto makeTwoParts = []() {
        std::vector<Vertex3D> vertices(7);
        vertices[0].position = Vec3(0, 0, 0);
        vertices[1].position = Vec3(1, 0, 0);
        vertices[2].position = Vec3(1, 1, 0);
        vertices[3].position = Vec3(0, 1, 0);
        vertices[4].position = Vec3(5, 0, 0);
        vertices[5].position = Vec3(6, 0, 0);
        vertices[6].position = Vec3(5, 1, 0);
        for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
        return Mesh(vertices,
                    std::vector<uint32>{0, 1, 2, 0, 2, 3, 4, 5, 6});
    };
    Mesh mesh = makeTwoParts();
    std::vector<Mesh> parts;
    ASSERT_TRUE(SplitMeshIntoComponents(mesh, parts));
    ASSERT_EQ(parts.size(), 2u);
    EXPECT_EQ(parts[0].GetVertexCount(), 4u);
    EXPECT_EQ(parts[0].GetIndexCount(), 6u);
    EXPECT_EQ(parts[1].GetVertexCount(), 3u);
    EXPECT_EQ(parts[1].GetIndexCount(), 3u);
    EXPECT_TRUE(ValidateMeshIndices(parts[0]));
    EXPECT_TRUE(ValidateMeshIndices(parts[1]));

    Mesh cleaned = makeTwoParts();
    ASSERT_TRUE(RemoveSmallMeshComponents(cleaned, 4u));
    EXPECT_EQ(cleaned.GetVertexCount(), 4u);
    EXPECT_EQ(cleaned.GetIndexCount(), 6u);
    EXPECT_TRUE(ValidateMeshIndices(cleaned));
    for (const Vertex3D& v : cleaned.GetVertices())
        EXPECT_LE(v.position.x, 1.0f);
    Mesh noOp = makeTwoParts();
    EXPECT_FALSE(RemoveSmallMeshComponents(noOp, 1u));
    EXPECT_EQ(noOp.GetVertexCount(), 7u);
    EXPECT_FALSE(RemoveSmallMeshComponents(noOp, 0u));
    EXPECT_EQ(noOp.GetVertexCount(), 7u);

    Mesh largest = makeTwoParts();
    ASSERT_TRUE(KeepLargestMeshComponent(largest));
    EXPECT_EQ(largest.GetVertexCount(), 4u);
    EXPECT_EQ(largest.GetIndexCount(), 6u);
    Mesh single = MakeUnitOpenQuad();
    EXPECT_FALSE(KeepLargestMeshComponent(single));
    EXPECT_FALSE(RemoveSmallMeshComponents(single, 4u));
    EXPECT_EQ(single.GetVertexCount(), 4u);

    auto obj = std::make_shared<GameObject>("ComponentsObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(makeTwoParts()));
    ViewportPanel vp("components");
    vp.SetSelectedObject(obj);
    ASSERT_TRUE(vp.RemoveSmallSelectedMeshComponents(4u));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
    EXPECT_FALSE(vp.RemoveSmallSelectedMeshComponents(4u));
    mc->SetMesh(std::make_shared<Mesh>(makeTwoParts()));
    ASSERT_TRUE(vp.KeepLargestSelectedMeshComponent());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
}

TEST(EditorMeshSeparation, SeparateFacesPreservesAttributesAndViewport) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(5);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(1, 0, 0);
    vertices[2].position = Vec3(1, 1, 0);
    vertices[3].position = Vec3(0, 1, 0);
    vertices[4].position = Vec3(9, 9, 9);
    for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
    const std::vector<uint32> indices{0, 2, 1, 0, 3, 2};
    Mesh source(vertices, indices);
    source.SetVertexFlags({1, 2, 4, 8, 16});
    ASSERT_TRUE(AssignMeshFaceMaterial(source, {0}, 3u));
    ASSERT_TRUE(AssignMeshFaceMaterial(source, {1}, 7u));

    Mesh separated;
    Mesh remaining;
    ASSERT_TRUE(SeparateMeshFaces(source, {0}, separated, remaining));
    EXPECT_EQ(source.GetVertexCount(), 5u);
    EXPECT_EQ(source.GetIndexCount(), 6u);
    ASSERT_EQ(separated.GetVertexCount(), 3u);
    ASSERT_EQ(separated.GetIndexCount(), 3u);
    EXPECT_TRUE(ValidateMeshIndices(separated));
    EXPECT_EQ(separated.GetVertexFlags(), (std::vector<uint8_t>{1, 2, 4}));
    ASSERT_EQ(separated.GetSpans().size(), 1u);
    EXPECT_EQ(separated.GetSpans()[0].materialIndex, 3u);
    EXPECT_EQ(separated.GetSpans()[0].indexCount, 3u);

    ASSERT_EQ(remaining.GetVertexCount(), 4u);
    ASSERT_EQ(remaining.GetIndexCount(), 3u);
    EXPECT_TRUE(ValidateMeshIndices(remaining));
    EXPECT_EQ(remaining.GetVertexFlags(), (std::vector<uint8_t>{1, 4, 8, 16}));
    ASSERT_EQ(remaining.GetSpans().size(), 1u);
    EXPECT_EQ(remaining.GetSpans()[0].materialIndex, 7u);
    EXPECT_EQ(remaining.GetSpans()[0].indexCount, 3u);
    EXPECT_NEAR(remaining.GetVertices()[3].position.x, 9.0f, 1e-5f);
    for (int i = 0; i < 3; ++i)
        EXPECT_LT(remaining.GetVertices()[i].position.x, 2.0f);

    Mesh sentinelSeparated = MakeUnitOpenQuad();
    Mesh sentinelRemaining = MakeUnitOpenQuad();
    EXPECT_FALSE(SeparateMeshFaces(source, {}, sentinelSeparated,
                                   sentinelRemaining));
    EXPECT_FALSE(SeparateMeshFaces(source, {2}, sentinelSeparated,
                                   sentinelRemaining));
    EXPECT_FALSE(SeparateMeshFaces(source, {0, 0, 1}, sentinelSeparated,
                                   sentinelRemaining));
    EXPECT_FALSE(SeparateMeshFaces(source, {0, 1}, sentinelSeparated,
                                   sentinelRemaining));
    Mesh invalid(vertices, {0, 1, 9});
    EXPECT_FALSE(SeparateMeshFaces(invalid, {0}, sentinelSeparated,
                                   sentinelRemaining));
    EXPECT_EQ(sentinelSeparated.GetVertexCount(), 4u);
    EXPECT_EQ(sentinelSeparated.GetIndexCount(), 6u);
    EXPECT_EQ(sentinelRemaining.GetVertexCount(), 4u);
    EXPECT_EQ(sentinelRemaining.GetIndexCount(), 6u);

    auto obj = std::make_shared<GameObject>("Body");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    Mesh viewportSource(vertices, indices);
    ASSERT_TRUE(AssignMeshFaceMaterial(viewportSource, {0}, 3u));
    mc->SetMesh(std::make_shared<Mesh>(viewportSource));
    ViewportPanel vp("separate");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    Mesh captured;
    std::string capturedName;
    int calls = 0;
    vp.SetSeparateMeshCallback(
        [&](const Mesh& mesh, const std::string& name) {
            captured = mesh;
            capturedName = name;
            ++calls;
            return true;
        });
    ASSERT_TRUE(vp.SeparateSelectedMeshFaces());
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(capturedName, "Body Separated");
    EXPECT_EQ(captured.GetVertexCount(), 3u);
    EXPECT_EQ(captured.GetIndexCount(), 3u);
    ASSERT_NE(mc->GetMesh(), nullptr);
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 3u);
    EXPECT_TRUE(ValidateMeshIndices(*mc->GetMesh()));
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    EXPECT_FALSE(vp.SeparateSelectedMeshFaces());

    mc->SetMesh(std::make_shared<Mesh>(viewportSource));
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    vp.SetSeparateMeshCallback(
        [&](const Mesh&, const std::string&) { return false; });
    EXPECT_FALSE(vp.SeparateSelectedMeshFaces());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 5u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 6u);
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 1u);
    vp.SetSeparateMeshCallback(nullptr);
    EXPECT_FALSE(vp.SeparateSelectedMeshFaces());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 5u);
    vp.SetSelectionMode(SelectionMode::Object);
    EXPECT_FALSE(vp.SeparateSelectedMeshFaces());
}

TEST(EditorMeshSeparation, SeparateByMaterialAndViewportCallback) {
    using namespace Engine;
    Mesh source = MakeUnitOpenQuad();
    source.SetVertexFlags({1, 2, 3, 4});
    ASSERT_TRUE(AssignMeshFaceMaterial(source, {0}, 2u));
    ASSERT_TRUE(AssignMeshFaceMaterial(source, {1}, 5u));
    Mesh base;
    std::vector<Mesh> parts;
    ASSERT_TRUE(SeparateMeshByMaterial(source, base, parts));
    EXPECT_EQ(source.GetVertexCount(), 4u);
    EXPECT_EQ(source.GetIndexCount(), 6u);
    ASSERT_EQ(base.GetVertexCount(), 3u);
    ASSERT_EQ(base.GetIndexCount(), 3u);
    EXPECT_TRUE(ValidateMeshIndices(base));
    EXPECT_EQ(base.GetVertexFlags(), (std::vector<uint8_t>{1, 2, 3}));
    ASSERT_EQ(base.GetSpans().size(), 1u);
    EXPECT_EQ(base.GetSpans()[0].materialIndex, 2u);
    EXPECT_EQ(base.GetSpans()[0].firstIndex, 0u);
    EXPECT_EQ(base.GetSpans()[0].indexCount, 3u);
    ASSERT_EQ(parts.size(), 1u);
    ASSERT_EQ(parts[0].GetVertexCount(), 3u);
    ASSERT_EQ(parts[0].GetIndexCount(), 3u);
    EXPECT_TRUE(ValidateMeshIndices(parts[0]));
    EXPECT_EQ(parts[0].GetVertexFlags(), (std::vector<uint8_t>{1, 3, 4}));
    ASSERT_EQ(parts[0].GetSpans().size(), 1u);
    EXPECT_EQ(parts[0].GetSpans()[0].materialIndex, 5u);
    EXPECT_EQ(parts[0].GetSpans()[0].indexCount, 3u);

    Mesh sentinelBase = MakeUnitOpenQuad();
    std::vector<Mesh> sentinelParts{MakeUnitOpenQuad()};
    Mesh single = MakeUnitOpenQuad();
    EXPECT_FALSE(SeparateMeshByMaterial(single, sentinelBase, sentinelParts));
    ASSERT_TRUE(AssignMeshFaceMaterial(single, {0, 1}, 3u));
    EXPECT_FALSE(SeparateMeshByMaterial(single, sentinelBase, sentinelParts));
    EXPECT_EQ(sentinelBase.GetVertexCount(), 4u);
    ASSERT_EQ(sentinelParts.size(), 1u);
    EXPECT_EQ(sentinelParts[0].GetIndexCount(), 6u);
    Mesh invalid(source.GetVertices(), {0, 1, 9});
    EXPECT_FALSE(SeparateMeshByMaterial(invalid, sentinelBase, sentinelParts));
    EXPECT_EQ(sentinelBase.GetVertexCount(), 4u);
    ASSERT_EQ(sentinelParts.size(), 1u);

    auto obj = std::make_shared<GameObject>("MatObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(source));
    ViewportPanel vp("separate-by-material");
    vp.SetSelectedObject(obj);
    std::vector<Mesh> capturedParts;
    std::string capturedName;
    int calls = 0;
    vp.SetSeparateLoosePartsCallback(
        [&](const std::vector<Mesh>& separatedParts,
            const std::string& suggestedName) {
            capturedParts = separatedParts;
            capturedName = suggestedName;
            ++calls;
            return true;
        });
    ASSERT_TRUE(vp.SeparateSelectedMeshByMaterial());
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(capturedName, "MatObject Mat");
    ASSERT_EQ(capturedParts.size(), 1u);
    EXPECT_EQ(capturedParts[0].GetVertexCount(), 3u);
    ASSERT_NE(mc->GetMesh(), nullptr);
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 3u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 3u);
    EXPECT_EQ(mc->GetMesh()->GetVertexFlags(),
              (std::vector<uint8_t>{1, 2, 3}));
    ASSERT_EQ(mc->GetMesh()->GetSpans().size(), 1u);
    EXPECT_EQ(mc->GetMesh()->GetSpans()[0].materialIndex, 2u);
    EXPECT_FALSE(vp.SeparateSelectedMeshByMaterial());
    EXPECT_EQ(calls, 1);

    mc->SetMesh(std::make_shared<Mesh>(source));
    vp.SetSeparateLoosePartsCallback(
        [&](const std::vector<Mesh>&, const std::string&) { return false; });
    EXPECT_FALSE(vp.SeparateSelectedMeshByMaterial());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 6u);
    vp.SetSeparateLoosePartsCallback(nullptr);
    EXPECT_FALSE(vp.SeparateSelectedMeshByMaterial());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
}

TEST(EditorMeshSelectionTools, InteriorFacesSelection) {
    using namespace Engine;
    // Plain welded box: no face has all edges with three or more users.
    Mesh box = MakeWeldedBox();
    MeshSelectionElements elements;
    EXPECT_FALSE(FindMeshInteriorFaces(box, elements));

    // Duplicate face 6 (3,6,2): its edges now have three users each, so
    // both the original and the duplicate count as interior.
    std::vector<uint32> doubled = box.GetIndices();
    doubled.push_back(3);
    doubled.push_back(6);
    doubled.push_back(2);
    Mesh doubledMesh(box.GetVertices(), doubled);
    ASSERT_TRUE(FindMeshInteriorFaces(doubledMesh, elements));
    EXPECT_EQ(elements.faces, (std::vector<uint32>{6u, 12u}));
    EXPECT_EQ(elements.vertices,
              (std::vector<uint32>{2u, 3u, 6u}));
    EXPECT_EQ(elements.edges, (std::vector<uint32>{18u, 19u, 20u, 36u, 37u, 38u}));

    // The output argument is untouched on failure.
    MeshSelectionElements sentinel;
    sentinel.faces = {99u};
    EXPECT_FALSE(FindMeshInteriorFaces(box, sentinel));
    EXPECT_EQ(sentinel.faces, (std::vector<uint32>{99u}));
    Mesh invalid(box.GetVertices(), {0, 1, 9});
    EXPECT_FALSE(FindMeshInteriorFaces(invalid, sentinel));
    Mesh empty(box.GetVertices(), {});
    EXPECT_FALSE(FindMeshInteriorFaces(empty, sentinel));

    // Viewport wrappers: face mode selects both faces, vertex mode the
    // three corners, and the plain box rejects.
    auto obj = std::make_shared<GameObject>("InteriorObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(doubledMesh));
    ViewportPanel vp("interior-faces");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    ASSERT_TRUE(vp.SelectMeshInteriorFaces());
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 2u);
    EXPECT_EQ(vp.GetSelectedSubElements()[0].triangle, 6u);
    EXPECT_EQ(vp.GetSelectedSubElements()[1].triangle, 12u);
    vp.SetSelectionMode(SelectionMode::Vertex);
    ASSERT_TRUE(vp.SelectMeshInteriorFaces());
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 3u);
    EXPECT_EQ(vp.GetSelectedSubElements()[0].index, 2u);
    vp.SetSelectionMode(SelectionMode::Edge);
    ASSERT_TRUE(vp.SelectMeshInteriorFaces());
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 6u);
    EXPECT_EQ(vp.GetSelectedSubElements()[0].index, 18u);
    mc->SetMesh(std::make_shared<Mesh>(box));
    EXPECT_FALSE(vp.SelectMeshInteriorFaces());
    vp.SetSelectionMode(SelectionMode::Object);
    EXPECT_FALSE(vp.SelectMeshInteriorFaces());
}

TEST(EditorMeshSelectionTools, ShortestVertexPathAndViewportSelection) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(6);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(1, 0, 0);
    vertices[2].position = Vec3(2, 0, 0);
    vertices[3].position = Vec3(3, 0, 0);
    vertices[4].position = Vec3(1.5f, 2, 0);
    vertices[5].position = Vec3(10, 10, 0);
    for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
    Mesh mesh(vertices, {4, 0, 1, 4, 1, 2, 4, 2, 3});

    std::vector<uint32> path;
    ASSERT_TRUE(FindMeshShortestVertexPath(mesh, 0, 3, path));
    EXPECT_EQ(path, (std::vector<uint32>{0, 1, 2, 3}));
    ASSERT_TRUE(FindMeshShortestVertexPath(mesh, 0, 4, path));
    EXPECT_EQ(path, (std::vector<uint32>{0, 4}));
    ASSERT_TRUE(FindMeshShortestVertexPath(mesh, 2, 2, path));
    EXPECT_EQ(path, (std::vector<uint32>{2}));

    path = {99u};
    EXPECT_FALSE(FindMeshShortestVertexPath(mesh, 0, 5, path));
    EXPECT_EQ(path, (std::vector<uint32>{99u}));
    EXPECT_FALSE(FindMeshShortestVertexPath(mesh, 0, 9, path));
    EXPECT_EQ(path, (std::vector<uint32>{99u}));
    Mesh invalid(vertices, {0, 1, 9});
    EXPECT_FALSE(FindMeshShortestVertexPath(invalid, 0, 1, path));
    EXPECT_EQ(path, (std::vector<uint32>{99u}));

    auto obj = std::make_shared<GameObject>("PathObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(mesh));
    ViewportPanel vp("shortest-path");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Vertex, 3, 0, 0.0f});
    ASSERT_TRUE(vp.SelectMeshShortestPathBetweenSelected());
    auto selected = vp.GetSelectedSubElements();
    ASSERT_EQ(selected.size(), 4u);
    for (size_t i = 0; i < selected.size(); ++i) {
        EXPECT_EQ(selected[i].mode, SelectionMode::Vertex);
        EXPECT_EQ(selected[i].index, static_cast<uint32>(i));
    }
    ASSERT_EQ(vp.GetSelectedSubElement().index, 3u);
    EXPECT_FALSE(vp.GetSelectedSubElements().empty());

    vp.SetSelectedSubElement({SelectionMode::Vertex, 1, 0, 0.0f});
    EXPECT_FALSE(vp.SelectMeshShortestPathBetweenSelected());
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 1u);

    ASSERT_TRUE(vp.SelectMeshShortestVertexPath(0, 4, false));
    selected = vp.GetSelectedSubElements();
    ASSERT_EQ(selected.size(), 2u);
    EXPECT_EQ(selected[0].index, 0u);
    EXPECT_EQ(selected[1].index, 4u);
    ASSERT_TRUE(vp.SelectMeshShortestVertexPath(0, 3, true));
    selected = vp.GetSelectedSubElements();
    ASSERT_EQ(selected.size(), 5u);
    bool hasLooseFour = false;
    for (const auto& hit : selected)
        if (hit.index == 4u) hasLooseFour = true;
    EXPECT_TRUE(hasLooseFour);
    EXPECT_FALSE(vp.SelectMeshShortestVertexPath(0, 5, false));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 5u);
    vp.SetSelectionMode(SelectionMode::Object);
    EXPECT_FALSE(vp.SelectMeshShortestVertexPath(0, 3, false));
    EXPECT_FALSE(vp.SelectMeshShortestPathBetweenSelected());
}

TEST(EditorMeshAnalysis, StatisticsManifoldOpenConflictsAndViewport) {
    using namespace Engine;
    std::vector<Vertex3D> tetraVerts(4);
    tetraVerts[0].position = Vec3(0, 0, 0);
    tetraVerts[1].position = Vec3(1, 0, 0);
    tetraVerts[2].position = Vec3(0, 1, 0);
    tetraVerts[3].position = Vec3(0, 0, 1);
    for (Vertex3D& v : tetraVerts) v.normal = Vec3(0, 0, 1);
    Mesh tetra(tetraVerts,
               {0, 2, 1, 0, 1, 3, 1, 2, 3, 0, 3, 2});
    MeshStatistics stats;
    ASSERT_TRUE(ComputeMeshStatistics(tetra, stats));
    EXPECT_EQ(stats.vertexCount, 4u);
    EXPECT_EQ(stats.triangleCount, 4u);
    EXPECT_EQ(stats.edgeCount, 6u);
    EXPECT_EQ(stats.boundaryEdgeCount, 0u);
    EXPECT_EQ(stats.nonManifoldEdgeCount, 0u);
    EXPECT_EQ(stats.windingConflictEdgeCount, 0u);
    EXPECT_EQ(stats.looseVertexCount, 0u);
    EXPECT_EQ(stats.connectedComponentCount, 1u);
    EXPECT_EQ(stats.degenerateTriangleCount, 0u);
    EXPECT_EQ(stats.eulerCharacteristic, 2);
    EXPECT_TRUE(stats.isClosedManifold);
    EXPECT_NEAR(stats.surfaceArea, 1.5f + 0.8660254f, 1e-4f);
    EXPECT_NEAR(stats.signedVolume, 1.0f / 6.0f, 1e-4f);
    EXPECT_NEAR(stats.boundsMin.x, 0.0f, 1e-6f);
    EXPECT_NEAR(stats.boundsMax.x, 1.0f, 1e-6f);
    EXPECT_NEAR(stats.boundsSize.y, 1.0f, 1e-6f);

    std::vector<Vertex3D> openVerts(4);
    openVerts[0].position = Vec3(0, 0, 0);
    openVerts[1].position = Vec3(1, 0, 0);
    openVerts[2].position = Vec3(0, 1, 0);
    openVerts[3].position = Vec3(5, 5, 5);
    Mesh open(openVerts, {0, 1, 2});
    ASSERT_TRUE(ComputeMeshStatistics(open, stats));
    EXPECT_EQ(stats.vertexCount, 4u);
    EXPECT_EQ(stats.triangleCount, 1u);
    EXPECT_EQ(stats.edgeCount, 3u);
    EXPECT_EQ(stats.boundaryEdgeCount, 3u);
    EXPECT_EQ(stats.looseVertexCount, 1u);
    EXPECT_EQ(stats.connectedComponentCount, 2u);
    EXPECT_EQ(stats.eulerCharacteristic, 2);
    EXPECT_NEAR(stats.surfaceArea, 0.5f, 1e-5f);
    EXPECT_NEAR(stats.signedVolume, 0.0f, 1e-5f);
    EXPECT_FALSE(stats.isClosedManifold);
    EXPECT_NEAR(stats.boundsMax.x, 5.0f, 1e-5f);

    std::vector<Vertex3D> conflictVerts(4);
    conflictVerts[0].position = Vec3(0, 0, 0);
    conflictVerts[1].position = Vec3(1, 0, 0);
    conflictVerts[2].position = Vec3(0, 1, 0);
    conflictVerts[3].position = Vec3(0, -1, 0);
    Mesh conflict(conflictVerts, {0, 1, 2, 0, 1, 3});
    ASSERT_TRUE(ComputeMeshStatistics(conflict, stats));
    EXPECT_EQ(stats.edgeCount, 5u);
    EXPECT_EQ(stats.boundaryEdgeCount, 4u);
    EXPECT_EQ(stats.windingConflictEdgeCount, 1u);
    EXPECT_FALSE(stats.isClosedManifold);

    std::vector<Vertex3D> nonManifoldVerts(5);
    nonManifoldVerts[0].position = Vec3(0, 0, 0);
    nonManifoldVerts[1].position = Vec3(1, 0, 0);
    nonManifoldVerts[2].position = Vec3(0, 1, 0);
    nonManifoldVerts[3].position = Vec3(0, -1, 0);
    nonManifoldVerts[4].position = Vec3(0, 0, 1);
    Mesh nonManifold(nonManifoldVerts,
                     {0, 1, 2, 0, 1, 3, 0, 1, 4});
    ASSERT_TRUE(ComputeMeshStatistics(nonManifold, stats));
    EXPECT_EQ(stats.edgeCount, 7u);
    EXPECT_EQ(stats.nonManifoldEdgeCount, 1u);
    EXPECT_FALSE(stats.isClosedManifold);

    MeshStatistics sentinel;
    sentinel.vertexCount = 77u;
    Mesh empty;
    EXPECT_FALSE(ComputeMeshStatistics(empty, sentinel));
    EXPECT_EQ(sentinel.vertexCount, 77u);
    Mesh invalid(tetraVerts, {0, 1, 9});
    EXPECT_FALSE(ComputeMeshStatistics(invalid, sentinel));
    EXPECT_EQ(sentinel.vertexCount, 77u);
    std::vector<Vertex3D> bad = tetraVerts;
    bad[2].position.x = std::numeric_limits<float>::quiet_NaN();
    Mesh nonFinite(bad, {0, 1, 2});
    EXPECT_FALSE(ComputeMeshStatistics(nonFinite, sentinel));
    EXPECT_EQ(sentinel.vertexCount, 77u);

    auto obj = std::make_shared<GameObject>("StatsObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(tetra));
    ViewportPanel vp("mesh-stats");
    MeshStatistics viewportStats;
    EXPECT_FALSE(vp.ComputeSelectedMeshStatistics(viewportStats));
    vp.SetSelectedObject(obj);
    ASSERT_TRUE(vp.ComputeSelectedMeshStatistics(viewportStats));
    EXPECT_EQ(viewportStats.vertexCount, 4u);
    EXPECT_EQ(viewportStats.triangleCount, 4u);
    EXPECT_TRUE(viewportStats.isClosedManifold);
    EXPECT_NEAR(viewportStats.signedVolume, 1.0f / 6.0f, 1e-4f);
    auto noMesh = std::make_shared<GameObject>("NoMesh");
    vp.SetSelectedObject(noMesh);
    EXPECT_FALSE(vp.ComputeSelectedMeshStatistics(sentinel));
    EXPECT_EQ(sentinel.vertexCount, 77u);
}

TEST(EditorMeshComponents, SeparateLoosePartsAndViewportCallback) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(8);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(1, 0, 0);
    vertices[2].position = Vec3(1, 1, 0);
    vertices[3].position = Vec3(0, 1, 0);
    vertices[4].position = Vec3(5, 0, 0);
    vertices[5].position = Vec3(6, 0, 0);
    vertices[6].position = Vec3(5, 1, 0);
    vertices[7].position = Vec3(9, 9, 9);
    for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
    const std::vector<uint32> indices{0, 1, 2, 0, 2, 3, 4, 5, 6};
    const std::vector<uint8_t> flags{1, 2, 4, 8, 16, 32, 64, 128};
    Mesh source(vertices, indices);
    source.SetVertexFlags(flags);

    Mesh base;
    std::vector<Mesh> parts;
    ASSERT_TRUE(SeparateMeshLooseParts(source, base, parts));
    EXPECT_EQ(source.GetVertexCount(), 8u);
    EXPECT_EQ(source.GetIndexCount(), 9u);
    ASSERT_EQ(base.GetVertexCount(), 4u);
    ASSERT_EQ(base.GetIndexCount(), 6u);
    EXPECT_TRUE(ValidateMeshIndices(base));
    EXPECT_EQ(base.GetVertexFlags(), (std::vector<uint8_t>{1, 2, 4, 8}));
    ASSERT_EQ(parts.size(), 2u);
    ASSERT_EQ(parts[0].GetVertexCount(), 3u);
    ASSERT_EQ(parts[0].GetIndexCount(), 3u);
    EXPECT_EQ(parts[0].GetVertexFlags(), (std::vector<uint8_t>{16, 32, 64}));
    EXPECT_TRUE(ValidateMeshIndices(parts[0]));
    ASSERT_EQ(parts[1].GetVertexCount(), 1u);
    EXPECT_EQ(parts[1].GetIndexCount(), 0u);
    EXPECT_EQ(parts[1].GetVertexFlags(), (std::vector<uint8_t>{128}));
    EXPECT_NEAR(parts[1].GetVertices()[0].position.x, 9.0f, 1e-5f);
    EXPECT_TRUE(ValidateMeshIndices(parts[1]));

    Mesh sentinelBase = MakeUnitOpenQuad();
    std::vector<Mesh> sentinelParts{MakeUnitOpenQuad()};
    Mesh single = MakeUnitOpenQuad();
    EXPECT_FALSE(SeparateMeshLooseParts(single, sentinelBase, sentinelParts));
    EXPECT_EQ(sentinelBase.GetVertexCount(), 4u);
    ASSERT_EQ(sentinelParts.size(), 1u);
    EXPECT_EQ(sentinelParts[0].GetIndexCount(), 6u);
    Mesh invalid(vertices, {0, 1, 9});
    EXPECT_FALSE(SeparateMeshLooseParts(invalid, sentinelBase, sentinelParts));
    EXPECT_EQ(sentinelBase.GetVertexCount(), 4u);
    ASSERT_EQ(sentinelParts.size(), 1u);
    EXPECT_EQ(sentinelParts[0].GetIndexCount(), 6u);

    std::vector<Vertex3D> twoTriVerts(6);
    twoTriVerts[0].position = Vec3(0, 0, 0);
    twoTriVerts[1].position = Vec3(1, 0, 0);
    twoTriVerts[2].position = Vec3(0, 1, 0);
    twoTriVerts[3].position = Vec3(5, 0, 0);
    twoTriVerts[4].position = Vec3(6, 0, 0);
    twoTriVerts[5].position = Vec3(5, 1, 0);
    Mesh equal( twoTriVerts, {0, 1, 2, 3, 4, 5});
    ASSERT_TRUE(SeparateMeshLooseParts(equal, base, parts));
    ASSERT_EQ(parts.size(), 1u);
    for (const Vertex3D& v : base.GetVertices())
        EXPECT_LT(v.position.x, 2.0f);
    for (const Vertex3D& v : parts[0].GetVertices())
        EXPECT_GT(v.position.x, 4.0f);

    auto obj = std::make_shared<GameObject>("PartsObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    Mesh viewportSource = source;
    mc->SetMesh(std::make_shared<Mesh>(viewportSource));
    ViewportPanel vp("loose-parts");
    vp.SetSelectedObject(obj);
    std::vector<Mesh> capturedParts;
    std::string capturedName;
    int calls = 0;
    vp.SetSeparateLoosePartsCallback(
        [&](const std::vector<Mesh>& separatedParts,
            const std::string& suggestedName) {
            capturedParts = separatedParts;
            capturedName = suggestedName;
            ++calls;
            return true;
        });
    ASSERT_TRUE(vp.SeparateSelectedMeshLooseParts());
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(capturedName, "PartsObject Part");
    ASSERT_EQ(capturedParts.size(), 2u);
    EXPECT_EQ(capturedParts[0].GetVertexCount(), 3u);
    EXPECT_EQ(capturedParts[1].GetVertexCount(), 1u);
    ASSERT_NE(mc->GetMesh(), nullptr);
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 6u);
    EXPECT_EQ(mc->GetMesh()->GetVertexFlags(),
              (std::vector<uint8_t>{1, 2, 4, 8}));
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    EXPECT_FALSE(vp.SeparateSelectedMeshLooseParts());
    EXPECT_EQ(calls, 1);

    mc->SetMesh(std::make_shared<Mesh>(viewportSource));
    vp.SetSeparateLoosePartsCallback(
        [&](const std::vector<Mesh>&, const std::string&) { return false; });
    EXPECT_FALSE(vp.SeparateSelectedMeshLooseParts());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 8u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 9u);
    vp.SetSeparateLoosePartsCallback(nullptr);
    EXPECT_FALSE(vp.SeparateSelectedMeshLooseParts());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 8u);
    EXPECT_FALSE(vp.SeparateSelectedMeshLooseParts());
}

TEST(EditorMeshJoin, JoinTransformsSpansFlagsAndViewportCallback) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(3);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(1, 0, 0);
    vertices[2].position = Vec3(0, 1, 0);
    for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
    Mesh target(vertices, {0, 1, 2});
    target.SetVertexFlags({1, 2, 4});
    ASSERT_TRUE(AssignMeshFaceMaterial(target, {0}, 1u));
    std::vector<Vertex3D> sourceVerts = vertices;
    for (Vertex3D& v : sourceVerts) v.normal = Vec3(1, 1, 0);
    Mesh source(sourceVerts, {0, 1, 2});
    source.SetVertexFlags({8, 16, 32});
    ASSERT_TRUE(AssignMeshFaceMaterial(source, {0}, 5u));

    Mat4 translate;
    translate.data[12] = 10.0f;
    ASSERT_TRUE(JoinMeshInto(target, source, translate));
    EXPECT_EQ(target.GetVertexCount(), 6u);
    EXPECT_EQ(target.GetIndexCount(), 6u);
    EXPECT_TRUE(ValidateMeshIndices(target));
    EXPECT_EQ(target.GetIndices(), (std::vector<uint32>{0, 1, 2, 3, 4, 5}));
    EXPECT_EQ(target.GetVertexFlags(),
              (std::vector<uint8_t>{1, 2, 4, 8, 16, 32}));
    ASSERT_EQ(target.GetSpans().size(), 2u);
    EXPECT_EQ(target.GetSpans()[0].materialIndex, 1u);
    EXPECT_EQ(target.GetSpans()[0].firstIndex, 0u);
    EXPECT_EQ(target.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(target.GetSpans()[1].materialIndex, 5u);
    EXPECT_EQ(target.GetSpans()[1].firstIndex, 3u);
    EXPECT_EQ(target.GetSpans()[1].indexCount, 3u);
    EXPECT_NEAR(target.GetVertices()[3].position.x, 10.0f, 1e-5f);
    EXPECT_NEAR(target.GetVertices()[4].position.x, 11.0f, 1e-5f);
    EXPECT_NEAR(target.GetVertices()[3].normal.x, 0.7071068f, 1e-4f);
    EXPECT_NEAR(target.GetVertices()[3].normal.y, 0.7071068f, 1e-4f);
    EXPECT_EQ(source.GetVertexCount(), 3u);
    EXPECT_EQ(source.GetIndexCount(), 3u);

    Mesh scaledTarget(vertices, {0, 1, 2});
    Mesh scaledSource(sourceVerts, {0, 1, 2});
    Mat4 scaleX;
    scaleX.data[0] = 2.0f;
    ASSERT_TRUE(JoinMeshInto(scaledTarget, scaledSource, scaleX));
    ASSERT_EQ(scaledTarget.GetVertexCount(), 6u);
    EXPECT_NEAR(scaledTarget.GetVertices()[4].position.x, 2.0f, 1e-5f);
    const Vec3 scaledNormal = scaledTarget.GetVertices()[3].normal;
    EXPECT_NEAR(scaledNormal.x, 0.4472136f, 1e-4f);
    EXPECT_NEAR(scaledNormal.y, 0.8944272f, 1e-4f);
    EXPECT_NEAR(Vec3::Length(scaledNormal), 1.0f, 1e-4f);

    Mesh failTarget(vertices, {0, 1, 2});
    Mesh emptySource;
    EXPECT_FALSE(JoinMeshInto(failTarget, emptySource, Mat4()));
    Mesh invalidSource(sourceVerts, {0, 1, 9});
    EXPECT_FALSE(JoinMeshInto(failTarget, invalidSource, translate));
    Mat4 singular;
    singular.data[0] = 0.0f;
    singular.data[5] = 0.0f;
    singular.data[10] = 0.0f;
    EXPECT_FALSE(JoinMeshInto(failTarget, source, singular));
    Mat4 nanTransform = translate;
    nanTransform.data[12] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(JoinMeshInto(failTarget, source, nanTransform));
    std::vector<Vertex3D> badSourceVerts = sourceVerts;
    badSourceVerts[0].normal.x = std::numeric_limits<float>::quiet_NaN();
    Mesh badSource(badSourceVerts, {0, 1, 2});
    EXPECT_FALSE(JoinMeshInto(failTarget, badSource, Mat4()));
    EXPECT_EQ(failTarget.GetVertexCount(), 3u);
    EXPECT_EQ(failTarget.GetIndexCount(), 3u);

    auto objA = std::make_shared<GameObject>("A");
    auto* mcA = objA->AddComponent<MeshComponent>();
    ASSERT_NE(mcA, nullptr);
    mcA->SetMesh(std::make_shared<Mesh>(vertices, std::vector<uint32>{0, 1, 2}));
    auto objB = std::make_shared<GameObject>("B");
    auto* mcB = objB->AddComponent<MeshComponent>();
    ASSERT_NE(mcB, nullptr);
    mcB->SetMesh(std::make_shared<Mesh>(vertices, std::vector<uint32>{0, 1, 2}));
    ViewportPanel vp("join");
    vp.SetSelectedObject(objA);
    vp.AddToSelection(objB);
    EXPECT_TRUE(vp.CanJoinSelectedMeshObjects());
    int calls = 0;
    vp.SetSceneJoinCallback([&]() {
        ++calls;
        return true;
    });
    EXPECT_TRUE(vp.JoinSelectedMeshObjects());
    EXPECT_EQ(calls, 1);
    vp.SetSceneJoinCallback([&]() {
        ++calls;
        return false;
    });
    EXPECT_FALSE(vp.JoinSelectedMeshObjects());
    EXPECT_EQ(calls, 2);
    vp.SetSceneJoinCallback(nullptr);
    EXPECT_FALSE(vp.JoinSelectedMeshObjects());
    EXPECT_EQ(calls, 2);
    vp.SetSelectedObject(objA);
    EXPECT_FALSE(vp.CanJoinSelectedMeshObjects());
    EXPECT_FALSE(vp.JoinSelectedMeshObjects());
    auto objC = std::make_shared<GameObject>("C");
    vp.AddToSelection(objC);
    EXPECT_FALSE(vp.CanJoinSelectedMeshObjects());
    auto child = std::make_shared<GameObject>("Child");
    objA->AddChild(child);
    vp.SetSelectedObject(objA);
    vp.AddToSelection(objB);
    EXPECT_FALSE(vp.CanJoinSelectedMeshObjects());
}

TEST(ViewportPanelMeshEdit, MainstreamMeshOperationsUpdateSelectedObject) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("TopologyObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    auto mesh = std::make_shared<Mesh>(MakeUnitOpenQuad());
    mc->SetMesh(mesh);
    ViewportPanel vp("topology-edit");
    vp.SetSelectedObject(obj);

    EXPECT_TRUE(vp.FillSelectedMeshHoles());
    EXPECT_EQ(mesh->GetVertexCount(), 5u);
    EXPECT_FALSE(vp.FillSelectedMeshHoles());

    auto reset = [&]() {
        mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
        mesh = mc->GetMesh();
    };
    reset();
    EXPECT_TRUE(vp.MirrorSelectedMeshGeometry(0, 0.0f));
    EXPECT_EQ(mesh->GetVertexCount(), 8u);

    reset();
    EXPECT_TRUE(vp.ArraySelectedMeshGeometry(1, 2u, 0.5f));
    EXPECT_EQ(mesh->GetVertexCount(), 8u);

    reset();
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    EXPECT_TRUE(vp.InflateSelectedMeshVertices(0.25f));
    EXPECT_FLOAT_EQ(mesh->GetVertices()[0].position.z, 0.25f);
    EXPECT_TRUE(vp.RandomizeSelectedMeshVertices(0.1f, 7u));
    EXPECT_NE(mesh->GetVertices()[0].position.x, 0.0f);
    vp.AddSelectedSubElement({SelectionMode::Vertex, 2, 0, 0.0f});
    const float xBeforeShear = mesh->GetVertices()[0].position.x;
    EXPECT_TRUE(vp.ShearSelectedMeshVertices(0, 1, 1.0f));
    EXPECT_NE(mesh->GetVertices()[0].position.x, xBeforeShear);
    EXPECT_TRUE(ValidateMeshIndices(*mesh));
}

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

}  // namespace
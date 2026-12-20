#include "EngineHost.h"
#include "editor_bridge/capi.h"

#include "Engine/Core/Content/ContentAsset.h"
#include "Engine/Core/Content/ProjectPaths.h"
#include "Engine/Core/Content/RevisionStore.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Editor/ScreenGizmoGeometry.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

namespace fs = std::filesystem;
using namespace Engine;
using namespace Engine::Content;

/// A quad-ish triangle on the z=0 plane, facing +Z, so a mesh entity can sit
/// between the camera and the gizmo plane.
std::string GizmoMeshJson() {
    nlohmann::json v0 = {{"position", {-2.0f, -2.0f, 0.0f}},
                         {"normal", {0.0f, 0.0f, 1.0f}},
                         {"uv0", {0.0f, 0.0f}},
                         {"tangent", {1.0f, 0.0f, 0.0f}},
                         {"flags", 7}};
    nlohmann::json v1 = v0;
    v1["position"] = {2.0f, -2.0f, 0.0f};
    nlohmann::json v2 = v0;
    v2["position"] = {0.0f, 2.0f, 0.0f};
    nlohmann::json transform = nlohmann::json::array(
        {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
    nlohmann::json doc = {
        {"format", "mesh"},
        {"formatVersion", 1},
        {"sourceFile", "gizmo_tri.obj"},
        {"vertices", {v0, v1, v2}},
        {"indices", {0, 1, 2}},
        {"primitives",
         nlohmann::json::array({{{"firstIndex", 0},
                                 {"indexCount", 3},
                                 {"materialIndex", nullptr},
                                 {"nodeName", "Root"},
                                 {"sourceTransform", transform}}})},
        {"materialNames", nlohmann::json::array()},
        {"imageUris", nlohmann::json::array()}};
    return doc.dump();
}

struct GizmoProject {
    GizmoProject() {
        const auto stamp =
            std::chrono::steady_clock::now().time_since_epoch().count();
        root = fs::temp_directory_path() /
               ("nova_gizmo_depth_" + std::to_string(stamp));
        fs::create_directories(root / "assets");
        ProjectRoot project;
        PathError pathError = PathError::None;
        std::string diagnostic;
        const bool created =
            ProjectRoot::Create(root.string(), &project, &pathError,
                                &diagnostic);
        ok = created;

        const std::string meshPath = "assets/gizmo_tri.01234567.mesh";
        std::ofstream meshOut(root / meshPath,
                              std::ios::binary | std::ios::trunc);
        const std::string meshBytes = GizmoMeshJson();
        meshOut.write(meshBytes.data(),
                      static_cast<std::streamsize>(meshBytes.size()));
        meshOut.close();

        ContentRegistry registry;
        const ResourceGUID guid = registry.Import(meshPath, AssetType::Mesh);
        meshGuid = guid.ToHex();
        const std::string manifestJson = registry.SerializeManifest();

        // Front mesh at z=+3 (closer to a camera looking down -Z) and a far
        // mesh at z=-3, both facing the camera.
        const std::string sceneJson =
            "{\"format\":\"engine.scene\",\"version\":1,\"entities\":["
            "{\"id\":1,\"name\":\"Front\",\"position\":[0,0,3],"
            "\"components\":[{\"type\":\"Mesh\",\"data\":{\"meshGuid\":\"" +
            meshGuid + "\"}}]},"
            "{\"id\":2,\"name\":\"Far\",\"position\":[0,0,-3],"
            "\"components\":[{\"type\":\"Mesh\",\"data\":{\"meshGuid\":\"" +
            meshGuid + "\"}}]}]}";
        std::ofstream manifestOut(root / "assets" / "manifest.json",
                                  std::ios::binary | std::ios::trunc);
        manifestOut.write(manifestJson.data(),
                          static_cast<std::streamsize>(manifestJson.size()));
        manifestOut.close();
        std::ofstream sceneOut(root / "assets" / "Main.scene",
                               std::ios::binary | std::ios::trunc);
        sceneOut.write(sceneJson.data(),
                       static_cast<std::streamsize>(sceneJson.size()));
        sceneOut.close();

        RevisionStore revisions;
        (void)revisions.Open(project);
        const RevisionPublishResult published =
            revisions.Publish(project, manifestJson, sceneJson);
        ok = ok && published.ok && published.committed;
    }

    ~GizmoProject() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }

    fs::path root;
    std::string meshGuid;
    bool ok = false;
};

class GizmoDepthHost : public ::testing::Test {
protected:
    std::string Diagnostic() const {
        if (!host) return "<no host>";
        char buffer[512] = {};
        (void)EngineHost_GetLastDiagnostic(host, buffer, sizeof(buffer));
        return std::string(buffer);
    }

    void SetUp() override {
        ASSERT_TRUE(project.ok) << "the scratch project must publish";
        ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
        ASSERT_NE(host = EngineHost_Create(&result), nullptr);
        ASSERT_EQ(EngineHost_OpenProjectRooted(
                      host, project.root.string().c_str(),
                      "assets/manifest.json", "assets/Main.scene", &result),
                  0)
            << Diagnostic();
    }

    void TearDown() override {
        if (host) EngineHost_Destroy(host);
    }

    /// Straight-on view down -Z from z=+8 with the default perspective pose,
    /// so world +X projects to screen +X and world +Y to screen -Y.
    ///
    /// The camera state is applied at the start of the next frame, so this
    /// pumps once and the caller's next pump already renders with it.
    void SetStraightOnCamera() {
        EditorCameraState camera{};
        camera.struct_size = sizeof(EditorCameraState);
        camera.projection = 0;
        camera.focus_x = 0.0f;
        camera.focus_y = 0.0f;
        camera.focus_z = 0.0f;
        camera.yaw = -90.0f;
        camera.pitch = 0.0f;
        camera.distance = 8.0f;
        camera.field_of_view = 60.0f;
        camera.orthographic_size = 2.0f;
        camera.near_plane = 0.1f;
        camera.far_plane = 100.0f;
        ASSERT_EQ(EngineHost_SetEditorCameraState(host, &camera), 0);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0)
            << Diagnostic();
    }

    GizmoProject project;
    EngineHostHandle host = nullptr;
    RuntimeResult result{};
};

} // namespace

TEST_F(GizmoDepthHost, PresentationGizmoUsesTwoDepthAwarePasses) {
    SetStraightOnCamera();
    auto* impl = static_cast<editor_bridge::EngineHost*>(host);

    // Select the front mesh (scene entity id 1) so the gizmo has a pivot and
    // is drawn over real 3D geometry.
    impl->SetSelectionSceneIdsForTest({1});
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0)
        << Diagnostic();
    ASSERT_EQ(impl->SelectionHighlightCountForTest(), 1u)
        << "the selected scene id must resolve to a presentation object";

    const auto probe = impl->ScreenGizmoProbeForTest();
    ASSERT_TRUE(probe.valid) << "the presentation frame must draw the gizmo";
    EXPECT_GT(probe.visibleLines, 0u)
        << "the opaque depth-tested pass must submit the visible handles";
    EXPECT_EQ(probe.visibleLines, probe.occludedLines)
        << "the ghost pass mirrors the visible geometry one-to-one";
    EXPECT_GT(probe.occludedAlpha, 0.25f);
    EXPECT_LT(probe.occludedAlpha, 0.30f);
    EXPECT_TRUE(probe.visiblePassDepthTested);
    EXPECT_FALSE(probe.occludedPassDepthTested)
        << "the ghost pass must ignore scene depth";
}

TEST_F(GizmoDepthHost, GizmoKeepsItsPixelLengthAcrossWorldDepth) {
    auto* impl = static_cast<editor_bridge::EngineHost*>(host);
    SetStraightOnCamera();

    impl->SetSelectionSceneIdsForTest({1});
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0)
        << Diagnostic();
    const auto nearProbe = impl->ScreenGizmoProbeForTest();
    ASSERT_TRUE(nearProbe.valid);

    // Same pivot column, far side of the orbit focus: the world-space handle
    // grows, the pixel-space handle does not. That is the whole difference
    // between the removed screen-space overlay and the depth-aware placement.
    impl->SetSelectionSceneIdsForTest({2});
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0)
        << Diagnostic();
    const auto farProbe = impl->ScreenGizmoProbeForTest();
    ASSERT_TRUE(farProbe.valid);

    const float32 expected = std::clamp(
        std::min(static_cast<float32>(impl->PresentationTargetWidth()),
                 static_cast<float32>(impl->PresentationTargetHeight())) *
            0.09f,
        38.0f, 70.0f);

    int axis = -1;
    for (int candidate = 0; candidate < 3; ++candidate) {
        if (nearProbe.axisVisible[candidate] &&
            farProbe.axisVisible[candidate]) {
            axis = candidate;
            break;
        }
    }
    ASSERT_GE(axis, 0) << "at least one handle must project in both frames";

    EXPECT_NEAR(expected,
                std::hypot(nearProbe.tipX[axis] - nearProbe.originX,
                           nearProbe.tipY[axis] - nearProbe.originY),
                1.5f)
        << "the near handle keeps the frozen pixel length";
    EXPECT_NEAR(expected,
                std::hypot(farProbe.tipX[axis] - farProbe.originX,
                           farProbe.tipY[axis] - farProbe.originY),
                1.5f)
        << "the far handle must keep the same frozen pixel length";

    // The gizmo must be anchored to world space, not a cached screen pixel:
    // the two pivots differ by 6 world units along the view axis.
    auto* scene = impl->PresentationSceneForTesting();
    ASSERT_NE(scene, nullptr);
    auto* far = scene->FindByEntityId(2);
    ASSERT_NE(far, nullptr);
    EXPECT_NEAR(far->GetTransform().GetWorldMatrix().data[14], -3.0f, 1e-3f);
}

TEST_F(GizmoDepthHost, HoveringAnAxisMatchesTheDrawnHandle) {
    auto* impl = static_cast<editor_bridge::EngineHost*>(host);
    SetStraightOnCamera();

    impl->SetSelectionSceneIdsForTest({1});
    // The queued camera state takes effect on the next pump, so settle it
    // before using the probe as the hover reference.
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0)
        << Diagnostic();
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0)
        << Diagnostic();
    const auto reference = impl->ScreenGizmoProbeForTest();
    ASSERT_TRUE(reference.valid);

    int axis = -1;
    for (int candidate = 0; candidate < 3; ++candidate) {
        if (reference.axisVisible[candidate]) {
            axis = candidate;
            break;
        }
    }
    ASSERT_GE(axis, 0) << "at least one handle must project";

    // The probe reports canonical top-left presentation pixels and the hover
    // pointer is the same space, so this is a direct, honest mapping.
    const float hoverX =
        reference.originX + (reference.tipX[axis] - reference.originX) * 0.7f;
    const float hoverY =
        reference.originY + (reference.tipY[axis] - reference.originY) * 0.7f;
    impl->SetHoverPointerForTest(hoverX, hoverY, true);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0)
        << Diagnostic();
    const auto hovered = impl->ScreenGizmoProbeForTest();
    ASSERT_TRUE(hovered.valid);
    EXPECT_EQ(axis, hovered.hoveredAxis)
        << "the drawn handle must be the one the hit test selects"
        << "; refOrigin=" << reference.originX << "," << reference.originY
        << " refTip=" << reference.tipX[axis] << "," << reference.tipY[axis]
        << " hoverOrigin=" << hovered.originX << "," << hovered.originY
        << " hoverTip=" << hovered.tipX[axis] << "," << hovered.tipY[axis]
        << " hover=" << hoverX << "," << hoverY
        << " targetSize=" << impl->PresentationTargetWidth() << "x"
        << impl->PresentationTargetHeight();
    EXPECT_FALSE(hovered.centerHovered);

    // Just outside the frozen 9 px hover radius the axis highlight must clear.
    // Move perpendicular to the handle: sliding along it would stay on the
    // handle and prove nothing.
    const float dx = reference.tipX[axis] - reference.originX;
    const float dy = reference.tipY[axis] - reference.originY;
    const float length = std::hypot(dx, dy);
    ASSERT_GT(length, 1.0f);
    const float perpX = -dy / length;
    const float perpY = dx / length;
    impl->SetHoverPointerForTest(hoverX + perpX * 20.0f,
                                 hoverY + perpY * 20.0f, true);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0)
        << Diagnostic();
    const auto cleared = impl->ScreenGizmoProbeForTest();
    ASSERT_TRUE(cleared.valid);
    EXPECT_EQ(-1, cleared.hoveredAxis);

    impl->SetHoverPointerForTest(0.0f, 0.0f, false);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0)
        << Diagnostic();
}

TEST_F(GizmoDepthHost, CustomGizmoOpValidatesDrawsAndClears) {
    auto* impl = static_cast<editor_bridge::EngineHost*>(host);
    SetStraightOnCamera();

    const char* payload =
        R"({"pivot":[0,0,0],"activeId":1,"segments":[)"
        R"({"from":[0,0,0],"to":[1,0,0],"color":[1,0,0,1],"id":1},)"
        R"({"from":[0,0,0],"to":[0,1,0],"color":[0,0.5,1,1],"id":2}]})";
    result = RuntimeResult{};
    ASSERT_EQ(EngineHost_Dispatch(
                  host, ENGINE_HOST_OP_SET_CUSTOM_GIZMO, 1, 0, payload,
                  nullptr, nullptr, nullptr, &result),
              0)
        << Diagnostic();
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0)
        << Diagnostic();
    const auto probe = impl->ScreenGizmoProbeForTest();
    ASSERT_TRUE(probe.valid);
    EXPECT_TRUE(probe.customGizmoEnabled);
    EXPECT_EQ(probe.customSegments, 2u);
    EXPECT_EQ(probe.customActiveId, 1);
    EXPECT_GT(probe.visibleLines, 0u);
    EXPECT_EQ(probe.visibleLines, probe.occludedLines);
    EXPECT_TRUE(probe.visiblePassDepthTested);
    EXPECT_FALSE(probe.occludedPassDepthTested);

    // Malformed payloads are rejected atomically and keep the previous shape.
    for (const char* bad : {
             R"({"segments":[]})",
             R"({"segments":[{"from":[0,0,0],"to":[1,0,0],"color":[2,0,0,1]}]})",
             R"({"pivot":[0,"x",0],"segments":[{"from":[0,0,0],"to":[1,0,0]}]})",
             "not json",
         }) {
        result = RuntimeResult{};
        EXPECT_EQ(EngineHost_Dispatch(
                      host, ENGINE_HOST_OP_SET_CUSTOM_GIZMO, 1, 0, bad,
                      nullptr, nullptr, nullptr, &result),
                  -1)
            << bad;
        EXPECT_EQ(result.status, ENGINE_HOST_STATUS_INVALID_STATE);
    }
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    const auto kept = impl->ScreenGizmoProbeForTest();
    ASSERT_TRUE(kept.valid);
    EXPECT_EQ(kept.customSegments, 2u);

    // arg0=0 clears the custom shape; without selection the gizmo is gone.
    result = RuntimeResult{};
    ASSERT_EQ(EngineHost_Dispatch(
                  host, ENGINE_HOST_OP_SET_CUSTOM_GIZMO, 0, 0, nullptr,
                  nullptr, nullptr, nullptr, &result),
              0)
        << Diagnostic();
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    const auto cleared = impl->ScreenGizmoProbeForTest();
    EXPECT_FALSE(cleared.valid);
    EXPECT_FALSE(cleared.customGizmoEnabled);
    EXPECT_EQ(cleared.customSegments, 0u);
}

TEST_F(GizmoDepthHost, AnOccludedHandleKeepsItsHoverHit) {
    auto* impl = static_cast<editor_bridge::EngineHost*>(host);
    SetStraightOnCamera();

    // Entity 2 (z=-3) sits behind entity 1 (z=+3) along the view axis. With
    // the straight-on camera the front mesh covers the far pivot, so the far
    // gizmo's opaque pass is hidden by real scene depth while its ghost pass
    // (depth test off) is still submitted for picking.
    impl->SetSelectionSceneIdsForTest({2});
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0)
        << Diagnostic();
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0)
        << Diagnostic();  // the queued camera settles on the next frame

    const auto probe = impl->ScreenGizmoProbeForTest();
    ASSERT_TRUE(probe.valid) << "the occluded gizmo must still be drawn";
    EXPECT_EQ(probe.visibleLines, probe.occludedLines)
        << "the ghost pass must mirror the hidden opaque geometry one-to-one";
    EXPECT_FALSE(probe.occludedPassDepthTested);

    int axis = -1;
    for (int candidate = 0; candidate < 3; ++candidate) {
        if (probe.axisVisible[candidate]) {
            axis = candidate;
            break;
        }
    }
    ASSERT_GE(axis, 0) << "the occluded gizmo must expose a pickable handle";

    // The managed drag hit test is screen-space and does not consult depth;
    // hovering the ghost handle must therefore resolve to the same axis as it
    // would when unoccluded (proved by HoveringAnAxisMatchesTheDrawnHandle).
    const float hoverX =
        probe.originX + (probe.tipX[axis] - probe.originX) * 0.7f;
    const float hoverY =
        probe.originY + (probe.tipY[axis] - probe.originY) * 0.7f;
    impl->SetHoverPointerForTest(hoverX, hoverY, true);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0)
        << Diagnostic();
    const auto hovered = impl->ScreenGizmoProbeForTest();
    ASSERT_TRUE(hovered.valid);
    EXPECT_EQ(axis, hovered.hoveredAxis)
        << "the occluded ghost handle must remain a drag target"
        << "; origin=" << probe.originX << "," << probe.originY
        << " tip=" << probe.tipX[axis] << "," << probe.tipY[axis]
        << " hover=" << hoverX << "," << hoverY;

    impl->SetHoverPointerForTest(0.0f, 0.0f, false);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0)
        << Diagnostic();
}

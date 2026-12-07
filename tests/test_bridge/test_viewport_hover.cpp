#include "EngineHost.h"
#include "EditorSession.h"

#include "Engine/Core/Content/ContentAsset.h"
#include "Engine/Core/Content/ProjectPaths.h"
#include "Engine/Core/Content/RevisionStore.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/Scene/Scene.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using namespace Engine;
using namespace Engine::Content;

std::string HoverMeshJson()
{
    nlohmann::json v = {{"position", {0.0f, 0.0f, 0.0f}},
                        {"normal", {0.0f, 0.0f, 1.0f}},
                        {"uv0", {0.0f, 0.0f}},
                        {"tangent", {1.0f, 0.0f, 0.0f}},
                        {"flags", 7}};
    nlohmann::json v1 = v;
    v1["position"] = {1.0f, 0.0f, 0.0f};
    nlohmann::json v2 = v;
    v2["position"] = {0.0f, 1.0f, 0.0f};
    nlohmann::json transform = nlohmann::json::array(
        {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
    nlohmann::json doc = {
        {"format", "mesh"},
        {"formatVersion", 1},
        {"sourceFile", "hover_tri.obj"},
        {"vertices", {v, v1, v2}},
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

} // namespace

TEST(EngineHostHoverTest, ObjectIdHoverIsCurrentFrameOnlyAndNeverSelects)
{
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    const auto stamp =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() /
                          ("vp3_hover_" + std::to_string(stamp));
    fs::create_directories(root / "assets");
    ProjectRoot project;
    PathError pathError = PathError::None;
    std::string pathDiagnostic;
    ASSERT_TRUE(ProjectRoot::Create(root.string(), &project, &pathError,
                                     &pathDiagnostic)) << pathDiagnostic;

    const std::string meshPath = "assets/hover_tri.89abcdef.mesh";
    {
        std::ofstream f(root / meshPath, std::ios::binary | std::ios::trunc);
        const std::string bytes = HoverMeshJson();
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    ContentRegistry registry;
    const ResourceGUID guid = registry.Import(meshPath, AssetType::Mesh);
    const std::string manifestJson = registry.SerializeManifest();
    const std::string sceneJson =
        "{\"format\":\"engine.scene\",\"version\":1,\"entities\":["
        "{\"id\":1,\"name\":\"HoverFront\",\"position\":[0,0,0],"
        "\"components\":[{\"type\":\"Mesh\",\"data\":{\"meshGuid\":\"" +
        guid.ToHex() + "\"}}]},"
        "{\"id\":2,\"name\":\"HoverBack\",\"position\":[0.5,0,-1],"
        "\"components\":[{\"type\":\"Mesh\",\"data\":{\"meshGuid\":\"" +
        guid.ToHex() + "\"}}]}]}";
    {
        std::ofstream f(root / "assets" / "manifest.json",
                        std::ios::binary | std::ios::trunc);
        f.write(manifestJson.data(),
                static_cast<std::streamsize>(manifestJson.size()));
        std::ofstream s(root / "assets" / "Main.scene",
                        std::ios::binary | std::ios::trunc);
        s.write(sceneJson.data(), static_cast<std::streamsize>(sceneJson.size()));
    }
    RevisionStore revisions;
    (void)revisions.Open(project);
    const RevisionPublishResult published =
        revisions.Publish(project, manifestJson, sceneJson);
    ASSERT_TRUE(published.ok && published.committed) << published.diagnostic;

    for (int useRenderGraph = 0; useRenderGraph <= 1; ++useRenderGraph) {
        RuntimeResult result{};
        EngineHostHandle host = EngineHost_Create(&result);
        ASSERT_NE(host, nullptr);
        ASSERT_EQ(EngineHost_OpenProjectRooted(host, root.string().c_str(),
                                                "assets/manifest.json",
                                                "assets/Main.scene", &result), 0);
        EngineHost_SetProductionUseRenderGraph(host, useRenderGraph);

        EditorCameraState camera{};
        camera.struct_size = sizeof(EditorCameraState);
        camera.projection = 0;
        camera.focus_x = 0.0f;
        camera.focus_y = 0.0f;
        camera.focus_z = 0.0f;
        camera.yaw = -90.0f;
        camera.pitch = 0.0f;
        camera.distance = 2.0f;
        camera.field_of_view = 60.0f;
        camera.orthographic_size = 2.0f;
        camera.near_plane = 0.1f;
        camera.far_plane = 100.0f;
        ASSERT_EQ(EngineHost_SetEditorCameraState(host, &camera), 0);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

        auto* impl = static_cast<editor_bridge::EngineHost*>(host);
        const int width = impl->PresentationTargetWidth();
        const int height = impl->PresentationTargetHeight();
        ASSERT_GT(width, 0);
        ASSERT_GT(height, 0);

        uint64_t sceneEntityId = 0;
        RuntimeResult idResult{};
        ASSERT_GE(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_ENTITY_SCENE_ID, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&sceneEntityId),
                                   sizeof(sceneEntityId), &idResult), 0);
        ASSERT_NE(sceneEntityId, 0u);
        uint64_t secondSceneEntityId = 0;
        RuntimeResult secondIdResult{};
        ASSERT_GE(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_ENTITY_SCENE_ID, 1,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&secondSceneEntityId),
                                   sizeof(secondSceneEntityId), &secondIdResult), 0);
        ASSERT_NE(secondSceneEntityId, 0u);
        ASSERT_NE(secondSceneEntityId, sceneEntityId);

        // First hover sample at frame center makes the runtime populate the
        // Object-ID attachment; scan it for a stable visible mesh pixel.
        impl->SetHoverPointerForTest(static_cast<float>(width / 2),
                                     static_cast<float>(height / 2), true);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        std::vector<int32_t> ids;
        ASSERT_GT(impl->ReadPresentationPickIdsForTest(ids), 0);
        ASSERT_EQ(static_cast<int32_t>(ids.size()), width * height);

        int32_t hitX = -1, hitY = -1;
        for (int32_t y = 1; y + 1 < height; ++y) {
            for (int32_t x = 1; x + 1 < width; ++x) {
                const size_t o = static_cast<size_t>(y) * width + x;
                if (ids[o] <= 0) continue;
                if (ids[o - 1] == ids[o] && ids[o + 1] == ids[o] &&
                    ids[o - width] == ids[o] && ids[o + width] == ids[o]) {
                    hitX = x; hitY = y; break;
                }
            }
            if (hitX >= 0) break;
        }
        ASSERT_GE(hitX, 0) << "fixture must contain a visible mesh pixel";
        const int32_t hitObjectId = ids[static_cast<size_t>(hitY) * width + hitX];

        impl->SetHoverPointerForTest(0.0f, 0.0f, false);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        std::vector<uint8_t> baselinePixels;
        ASSERT_GT(impl->ReadPresentationPixels(baselinePixels), 0);

        const uint64_t revisionBefore =
            impl->HoverStateForTest().queryRevision;
        impl->SetHoverPointerForTest(static_cast<float>(hitX),
                                     static_cast<float>(height - 1 - hitY), true);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        const auto hover = impl->HoverStateForTest();
        EXPECT_TRUE(hover.inside);
        EXPECT_GT(hover.queryRevision, revisionBefore);
        EXPECT_EQ(hover.hoverObjectId, static_cast<uint32_t>(hitObjectId));
        EXPECT_EQ(hover.hoverEntityId, static_cast<uint32_t>(sceneEntityId));
        EXPECT_GT(hover.hoverFrameId, 0u);
        EXPECT_EQ(hover.surfaceGeneration,
                  impl->PresentationSurfaceGeneration());

        // VP3-C dirty gate: a static pointer must reuse the cached Object-ID
        // instead of issuing a second synchronous GPU readback.
        const uint64_t readbacksAfterFirst = hover.readbackCount;
        ASSERT_GT(readbacksAfterFirst, 0u);
        const uint64_t pickPassesAfterFirst = hover.pickPassCount;
        ASSERT_GT(pickPassesAfterFirst, 0u);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        const auto stillHover = impl->HoverStateForTest();
        EXPECT_EQ(stillHover.hoverObjectId, hover.hoverObjectId);
        EXPECT_EQ(stillHover.hoverEntityId, hover.hoverEntityId);
        EXPECT_EQ(stillHover.readbackCount, readbacksAfterFirst)
            << "a static hover point must not stall on a second readback";
        EXPECT_EQ(stillHover.pickPassCount, pickPassesAfterFirst)
            << "a static hover point must reuse the previous Object-ID attachment";

        std::vector<uint8_t> hoverPixels;
        ASSERT_GT(impl->ReadPresentationPixels(hoverPixels), 0);
        ASSERT_EQ(baselinePixels.size(), hoverPixels.size());
        size_t changedPixels = 0;
        for (size_t i = 0; i + 2 < baselinePixels.size(); i += 4) {
            if (baselinePixels[i] != hoverPixels[i] ||
                baselinePixels[i + 1] != hoverPixels[i + 1] ||
                baselinePixels[i + 2] != hoverPixels[i + 2])
                ++changedPixels;
        }
        EXPECT_GT(changedPixels, 0u)
            << "hover highlight must change visible framebuffer pixels";

        // VP3-D: stable Scene Entity ID maps to this frame's Object-ID token
        // and produces visible selection pixels without a pick request.
        impl->SetSelectionSceneIdsForTest(
            {sceneEntityId, secondSceneEntityId});
        impl->SetHoverPointerForTest(0.0f, 0.0f, false);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        EXPECT_EQ(impl->SelectionHighlightCountForTest(), 2u);
        EXPECT_TRUE(impl->LastSelectionMaskUsedForTest())
            << "the R8 mask pass should resolve membership before the outline";
        std::vector<uint8_t> selectedPixels;
        ASSERT_GT(impl->ReadPresentationPixels(selectedPixels), 0);
        ASSERT_EQ(baselinePixels.size(), selectedPixels.size());
        size_t selectedChangedPixels = 0;
        for (size_t i = 0; i + 2 < baselinePixels.size(); i += 4) {
            if (baselinePixels[i] != selectedPixels[i] ||
                baselinePixels[i + 1] != selectedPixels[i + 1] ||
                baselinePixels[i + 2] != selectedPixels[i + 2])
                ++selectedChangedPixels;
        }
        EXPECT_GT(selectedChangedPixels, 0u)
            << "selection highlight must change visible framebuffer pixels";

        // VP3-D mask cache: the host republishes the same selection every
        // frame, so a static pointer plus an unchanged Object-ID attachment
        // must reuse the R8 mask instead of re-rasterizing the fullscreen
        // membership lookup.
        const uint32_t maskBuilds = impl->SelectionMaskBuildCountForTest();
        ASSERT_GT(maskBuilds, 0u);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        EXPECT_TRUE(impl->LastSelectionMaskUsedForTest())
            << "the cached mask must still feed the outline";
        EXPECT_EQ(impl->SelectionMaskBuildCountForTest(), maskBuilds)
            << "a static frame must reuse the previous selection mask";
        impl->SetSelectionSceneIdsForTest({sceneEntityId});
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        EXPECT_GT(impl->SelectionMaskBuildCountForTest(), maskBuilds)
            << "a selection membership change must rebuild the mask";

        // A new Object-ID pass invalidates the mask even when the selection did
        // not change, because the pick attachment it mirrors was rewritten.
        const uint32_t buildsAfterSelection =
            impl->SelectionMaskBuildCountForTest();
        impl->SetHoverPointerForTest(static_cast<float>(hitX),
                                     static_cast<float>(height - 1 - hitY),
                                     true);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        EXPECT_GT(impl->SelectionMaskBuildCountForTest(), buildsAfterSelection)
            << "a pick-pass rebuild must invalidate the cached selection mask";
        impl->SetSelectionSceneIdsForTest({});

        // Hover must not publish a pick result or change selection state.
        RuntimeResult noPick{};
        std::vector<uint8_t> packet(ENGINE_HOST_PICK_RESULT_PACKET_BYTES, 0xCD);
        EXPECT_LT(EngineHost_Fetch(host, ENGINE_HOST_OP_PICK, 0, nullptr, nullptr,
                                   nullptr, packet.data(),
                                   static_cast<int32_t>(packet.size()), &noPick), 0);

        int32_t emptyX = -1, emptyY = -1;
        for (int32_t y = 0; y < height && emptyX < 0; ++y)
            for (int32_t x = 0; x < width; ++x)
                if (ids[static_cast<size_t>(y) * width + x] < 0) {
                    emptyX = x; emptyY = y; break;
                }
        ASSERT_GE(emptyX, 0);
        impl->SetHoverPointerForTest(static_cast<float>(emptyX),
                                     static_cast<float>(height - 1 - emptyY), true);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        const auto emptyHover = impl->HoverStateForTest();
        EXPECT_TRUE(emptyHover.inside);
        EXPECT_EQ(emptyHover.hoverEntityId, 0u);
        EXPECT_EQ(emptyHover.hoverObjectId, 0u);

        impl->SetHoverPointerForTest(0.0f, 0.0f, false);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        EXPECT_FALSE(impl->HoverStateForTest().inside);
        EXPECT_EQ(impl->HoverHighlightEntityIdForTest(), 0u);

        // Resize commits a new surface generation and invalidates hover.
        impl->SetHoverPointerForTest(static_cast<float>(hitX),
                                     static_cast<float>(height - 1 - hitY), true);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        float resized[2] = {640.0f, 480.0f};
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_SIZE,
                                      0, 0, nullptr, nullptr, nullptr, resized,
                                      &result), 0);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        const auto afterResize = impl->HoverStateForTest();
        EXPECT_FALSE(afterResize.inside);
        EXPECT_EQ(afterResize.hoverEntityId, 0u);
        EXPECT_EQ(afterResize.hoverObjectId, 0u);

        EngineHost_SetProductionUseRenderGraph(host, 0);
        EngineHost_Destroy(host);
    }

    std::error_code ec;
    fs::remove_all(root, ec);
}

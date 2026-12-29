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

#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <limits>
#include <string>

namespace {

namespace fs = std::filesystem;
using namespace Engine;
using namespace Engine::Content;

std::string MeshJson() {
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
        {"sourceFile", "host_tri.obj"},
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

/// Two triangles that share the 3D edge B-C but carry different UVs on it. The
/// duplicated B/C vertices reproduce how importers split vertices along a UV
/// seam, so the seam overlay must match edges by position instead of index.
std::string SeamMeshJson() {
    nlohmann::json a = {{"position", {0.0f, 0.0f, 0.0f}},
                        {"normal", {0.0f, 0.0f, 1.0f}},
                        {"uv0", {0.0f, 0.0f}},
                        {"tangent", {1.0f, 0.0f, 0.0f}},
                        {"flags", 7}};
    nlohmann::json b = a;
    b["position"] = {1.0f, 0.0f, 0.0f};
    b["uv0"] = {1.0f, 0.0f};
    nlohmann::json c = a;
    c["position"] = {0.0f, 1.0f, 0.0f};
    c["uv0"] = {0.0f, 1.0f};
    nlohmann::json bSeam = b;
    bSeam["uv0"] = {0.6f, 0.0f};
    nlohmann::json cSeam = c;
    cSeam["uv0"] = {0.4f, 1.0f};
    nlohmann::json f = a;
    f["position"] = {1.0f, 1.0f, 0.0f};
    f["uv0"] = {0.5f, 1.0f};
    nlohmann::json transform = nlohmann::json::array(
        {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
    nlohmann::json doc = {
        {"format", "mesh"},
        {"formatVersion", 1},
        {"sourceFile", "seam_quad.obj"},
        {"vertices", {a, b, c, bSeam, cSeam, f}},
        {"indices", {0, 1, 2, 3, 5, 4}},
        {"primitives",
         nlohmann::json::array({{{"firstIndex", 0},
                                 {"indexCount", 6},
                                 {"materialIndex", nullptr},
                                 {"nodeName", "Root"},
                                 {"sourceTransform", transform}}})},
        {"materialNames", nlohmann::json::array()},
        {"imageUris", nlohmann::json::array()}};
    return doc.dump();
}

} // namespace

TEST(EngineHostMeshRuntimeTest, HostPumpsCommittedMeshThroughSharedRenderer) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);

    const auto stamp =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() /
                          ("gd_g4_host_" + std::to_string(stamp));
    fs::create_directories(root / "assets");
    ProjectRoot project;
    PathError pathError = PathError::None;
    std::string pathDiagnostic;
    ASSERT_TRUE(ProjectRoot::Create(root.string(), &project, &pathError,
                                    &pathDiagnostic))
        << pathDiagnostic;

    const std::string meshPath = "assets/host_tri.89abcdef.mesh";
    {
        std::ofstream f(root / meshPath, std::ios::binary | std::ios::trunc);
        const std::string bytes = MeshJson();
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    // A committed red material for the v1.49 preview fetch below.
    const std::string materialPath = "assets/preview_red.m0.material.json";
    {
        std::ofstream f(root / materialPath, std::ios::binary | std::ios::trunc);
        const std::string bytes =
            R"JSON({"format":"material","formatVersion":1,"slot":0,"name":"PreviewRed","baseColorFactor":[1,0,0,1],"metallicFactor":0,"roughnessFactor":0.9,"emissiveFactor":[0,0,0],"alphaCutoff":0.5,"alphaMode":"OPAQUE","doubleSided":true,"baseColorTexture":{"present":false},"normalTexture":{"present":false},"occlusionTexture":{"present":false},"emissiveTexture":{"present":false},"metallicRoughnessTexture":{"present":false}})JSON";
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    ContentRegistry registry;
    (void)registry.Import(materialPath, AssetType::Material);
    const ResourceGUID guid = registry.Import(meshPath, AssetType::Mesh);
    const std::string manifestJson = registry.SerializeManifest();
    const std::string sceneJson =
        R"({"format":"engine.scene","version":1,"entities":[{"name":"MeshHost","position":[0,0,0],"components":[{"type":"Mesh","data":{"meshGuid":")" +
        guid.ToHex() +
        R"(","roughness":1.0,"metallic":0.25}}]},{"name":"Probe","position":[0,1,0],"components":[{"type":"LightProbe","data":{"enabled":true,"range":2.5}}]},{"name":"Probe2","position":[0.5,1,0],"components":[{"type":"LightProbe","data":{"enabled":true,"range":2.5}}]}]})";
    {
        std::ofstream f(root / "assets" / "manifest.json",
                        std::ios::binary | std::ios::trunc);
        f.write(manifestJson.data(),
                static_cast<std::streamsize>(manifestJson.size()));
        std::ofstream s(root / "assets" / "Main.scene",
                        std::ios::binary | std::ios::trunc);
        s.write(sceneJson.data(), static_cast<std::streamsize>(sceneJson.size()));
        fs::create_directories(root / "assets" / "config");
        std::ofstream cfg(root / "assets" / "config" / "engine_settings.json",
                          std::ios::binary | std::ios::trunc);
        cfg << R"({"Graphics":{"targetFPS":77}})";
    }
    RevisionStore revisions;
    (void)revisions.Open(project);
    const RevisionPublishResult published =
        revisions.Publish(project, manifestJson, sceneJson);
    ASSERT_TRUE(published.ok && published.committed) << published.diagnostic;

    RuntimeResult result{};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, root.string().c_str(),
                                           "assets/manifest.json",
                                           "assets/Main.scene", &result),
              0);

    auto* engineHost = static_cast<editor_bridge::EngineHost*>(host);
    // Exposure set before the first production frame must survive lazy
    // renderer initialization (op 116 / Rendered view mode).
    const float earlyExposure[1] = {2.0f};
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_RENDER_EXPOSURE, 0,
                                  0, nullptr, nullptr, nullptr, earlyExposure,
                                  &result),
              0);
    // Project-scoped assets/config/engine_settings.json is applied to the
    // embedded Application (targetFPS=77 in this fixture).
    EXPECT_EQ(engineHost->ProductionTargetFpsCapForTesting(), 77);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    EXPECT_FLOAT_EQ(engineHost->ProductionExposureForTesting(), 2.0f);
    // External edits to the project settings file are picked up by the same
    // hot-reload probe the standalone Application uses. A snapshot reload
    // resets fields absent from the file to their defaults, so the runtime
    // op-116 exposure returns to the default 1.0 here.
    {
        const fs::path settingsPath =
            root / "assets" / "config" / "engine_settings.json";
        {
            std::ofstream cfg(settingsPath, std::ios::binary | std::ios::trunc);
            cfg << R"({"Graphics":{"targetFPS":99}})";
        }
        std::error_code mtimeEc;
        const auto current = fs::last_write_time(settingsPath, mtimeEc);
        if (!mtimeEc) {
            fs::last_write_time(settingsPath,
                                current + std::chrono::seconds(2), mtimeEc);
        }
        engineHost->PollProjectEngineSettingsForTesting();
        EXPECT_EQ(engineHost->ProductionTargetFpsCapForTesting(), 99);
    }
    EXPECT_FLOAT_EQ(engineHost->ProductionExposureForTesting(), 1.0f);
    const float neutralExposure[1] = {1.0f};
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_RENDER_EXPOSURE, 0,
                                  0, nullptr, nullptr, nullptr, neutralExposure,
                                  &result),
              0);
    EXPECT_FLOAT_EQ(engineHost->ProductionExposureForTesting(), 1.0f);
    int32_t status = -1;
    uint64_t identity = 0;
    uint64_t payloadDigest = 0;
    ASSERT_TRUE(engineHost->QueryRuntimeMeshForTesting(
        guid.ToHex().c_str(), &status, &identity, &payloadDigest))
        << "runtime mesh map has no entry";
    EXPECT_EQ(status, static_cast<int32_t>(MeshRuntimeStatus::Ready));
    EXPECT_EQ(identity, MeshComponent::FoldGuid(guid));
    EXPECT_NE(payloadDigest, 0u);

    EngineHost_SetProductionUseRenderGraph(host, 1);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    int32_t rgStatus = -1;
    uint64_t rgIdentity = 0;
    uint64_t rgPayload = 0;
    ASSERT_TRUE(engineHost->QueryRuntimeMeshForTesting(
        guid.ToHex().c_str(), &rgStatus, &rgIdentity, &rgPayload));
    EXPECT_EQ(rgStatus, static_cast<int32_t>(MeshRuntimeStatus::Ready));
    EXPECT_EQ(rgIdentity, identity);
    EXPECT_EQ(rgPayload, payloadDigest);
    const auto retirementTicket =
        engineHost->RenderGraphRetirementTicketForTest();
    EXPECT_TRUE(retirementTicket.completed);
    EXPECT_GT(retirementTicket.execution_id, 0u);
    EXPECT_EQ(retirementTicket.surface_generation,
              engineHost->PresentationSurfaceGeneration());
    EngineHost_SetProductionUseRenderGraph(host, 0);

    // ── ABI v1.26 (UI-EC EC-05): presentation ops 78..82 ──
    // Dispatch-only rules: a fetch-only op through Dispatch must be rejected.
    EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_GET_VIEW_MODE, 0, 0,
                                  nullptr, nullptr, nullptr, nullptr, &result),
              -1);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_INVALID_STATE);

    // An enum value with no production renderer behind it is rejected, not
    // silently clamped: fake channels are worse than a disabled control.
    // Velocity (17) stays rejected because no motion-vector buffer exists.
    EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEW_MODE, 17, 0,
                                  nullptr, nullptr, nullptr, nullptr, &result),
              -1);
    const int32_t modeRejectLength =
        EngineHost_GetLastDiagnostic(host, nullptr, 0);
    EXPECT_GT(modeRejectLength, 0);
    char modeReject[256] = {};
    EXPECT_EQ(EngineHost_GetLastDiagnostic(host, modeReject,
                                           sizeof(modeReject)),
              modeRejectLength);
    EXPECT_NE(std::string(modeReject).find("production renderer"),
              std::string::npos);

    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEW_MODE, 2, 0,
                                  nullptr, nullptr, nullptr, nullptr, &result),
              0);
    {
        int32_t mode = -1;
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_VIEW_MODE, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&mode),
                                   static_cast<int32_t>(sizeof(mode)), &result),
                  0);
        EXPECT_EQ(mode, 2);   // Wireframe
    }

    // X-Ray (4) and Specular (15) now have real production output: X-Ray
    // disables depth occlusion in the GL context, Specular reads the per-mesh
    // material strength. Both must round-trip through the presentation op.
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEW_MODE, 4, 0,
                                  nullptr, nullptr, nullptr, nullptr, &result),
              0);
    {
        int32_t mode = -1;
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_VIEW_MODE, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&mode),
                                   static_cast<int32_t>(sizeof(mode)), &result),
                  0);
        EXPECT_EQ(mode, 4);   // X-Ray
    }
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEW_MODE, 15, 0,
                                  nullptr, nullptr, nullptr, nullptr, &result),
              0);
    {
        int32_t mode = -1;
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_VIEW_MODE, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&mode),
                                   static_cast<int32_t>(sizeof(mode)), &result),
                  0);
        EXPECT_EQ(mode, 15);  // Specular
    }

    // Cavity (5) and the AO debug channel (16) run a real screen-space post
    // pass over the presentation depth texture, so both are production modes.
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEW_MODE, 5, 0,
                                  nullptr, nullptr, nullptr, nullptr, &result),
              0);
    {
        int32_t mode = -1;
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_VIEW_MODE, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&mode),
                                   static_cast<int32_t>(sizeof(mode)), &result),
                  0);
        EXPECT_EQ(mode, 5);   // Cavity
    }
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEW_MODE, 16, 0,
                                  nullptr, nullptr, nullptr, nullptr, &result),
              0);
    {
        int32_t mode = -1;
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_VIEW_MODE, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&mode),
                                   static_cast<int32_t>(sizeof(mode)), &result),
                  0);
        EXPECT_EQ(mode, 16);  // GBuffer_AO
    }

    // -- Cavity/AO executable proof -------------------------------------
    // The last pumped frame is normal shading; that is the brightness baseline.
    auto meanRed = [](const std::vector<uint8_t>& px) {
        if (px.size() < 4) return 0.0;
        double sum = 0.0;
        for (size_t i = 0; i + 3 < px.size(); i += 4) sum += px[i];
        return sum / static_cast<double>(px.size() / 4);
    };
    std::vector<uint8_t> normalPixels;
    ASSERT_GT(engineHost->ReadPresentationPixels(normalPixels), 0);
    const double normalMean = meanRed(normalPixels);

    // -- E2.3 IBL is real ------------------------------------------------
    // The production context must have loaded the committed HDR and baked the
    // irradiance/prefilter/BRDF chain; a missing asset or failed FBO would
    // leave this false and silently fall back to the single ambient term.
    EXPECT_TRUE(engineHost->ProductionIBLActiveForTesting());

    // -- v1.48 IBL source rebake ------------------------------------------
    // Switching the environment source to a missing file is an accepted
    // dispatch, yet the state must honestly report baked=0/active=0 with the
    // attempted path; switching back to the committed HDR rebakes for real.
    {
        EnvironmentStateV1 before{};
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_ENVIRONMENT_STATE, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&before),
                                   static_cast<int32_t>(sizeof(before)), &result),
                  0);
        EXPECT_EQ(before.baked, 1u);
        const std::string originalSource = before.source_path;
        ASSERT_FALSE(originalSource.empty());

        const char* missing = "assets/environment/does_not_exist.hdr";
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_ENVIRONMENT_SOURCE,
                                      0, 0, missing, nullptr, nullptr, nullptr,
                                      &result),
                  0);
        EnvironmentStateV1 missingState{};
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_ENVIRONMENT_STATE, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&missingState),
                                   static_cast<int32_t>(sizeof(missingState)),
                                   &result),
                  0);
        EXPECT_EQ(missingState.baked, 0u);
        EXPECT_EQ(missingState.active, 0u);
        EXPECT_STREQ(missingState.source_path, missing);
        EXPECT_FALSE(engineHost->ProductionIBLActiveForTesting());

        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_ENVIRONMENT_SOURCE,
                                      0, 0, originalSource.c_str(), nullptr,
                                      nullptr, nullptr, &result),
                  0);
        EnvironmentStateV1 restored{};
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_ENVIRONMENT_STATE, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&restored),
                                   static_cast<int32_t>(sizeof(restored)),
                                   &result),
                  0);
        EXPECT_EQ(restored.baked, 1u);
        EXPECT_EQ(restored.active, 1u);
        EXPECT_STREQ(restored.source_path, originalSource.c_str());
        EXPECT_TRUE(engineHost->ProductionIBLActiveForTesting());
    }

    // -- v1.49 material preview -------------------------------------------
    // The preview is fetch-only: Dispatch must reject it, Fetch must render
    // the committed red material (center region red-dominant), and an
    // unknown material path must fail instead of fabricating pixels.
    EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_GET_MATERIAL_PREVIEW, 0, 0,
                                  materialPath.c_str(), nullptr, nullptr,
                                  nullptr, &result),
              -1);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_INVALID_STATE);
    {
        std::vector<uint8_t> packet(ENGINE_HOST_MATERIAL_PREVIEW_PACKET_BYTES);
        const int32_t fetched = EngineHost_Fetch(
            host, ENGINE_HOST_OP_GET_MATERIAL_PREVIEW, 0, materialPath.c_str(),
            nullptr, nullptr, packet.data(),
            static_cast<int32_t>(packet.size()), &result);
        ASSERT_EQ(fetched, ENGINE_HOST_MATERIAL_PREVIEW_PACKET_BYTES);
        int32_t w = 0;
        int32_t h = 0;
        std::memcpy(&w, packet.data(), sizeof(w));
        std::memcpy(&h, packet.data() + 4, sizeof(h));
        EXPECT_EQ(w, ENGINE_HOST_MATERIAL_PREVIEW_SIZE);
        EXPECT_EQ(h, ENGINE_HOST_MATERIAL_PREVIEW_SIZE);
        const uint8_t* pixels =
            packet.data() + ENGINE_HOST_FRAME_PACKET_HEADER_BYTES;
        double rSum = 0.0;
        double gSum = 0.0;
        double bSum = 0.0;
        int count = 0;
        for (int32_t y = h / 2 - 4; y < h / 2 + 4; ++y) {
            for (int32_t x = w / 2 - 4; x < w / 2 + 4; ++x) {
                const size_t off =
                    (static_cast<size_t>(y) * static_cast<size_t>(w) +
                     static_cast<size_t>(x)) * 4;
                rSum += pixels[off];
                gSum += pixels[off + 1];
                bSum += pixels[off + 2];
                ++count;
            }
        }
        EXPECT_GT(rSum / count, gSum / count + 25.0);
        EXPECT_GT(rSum / count, bSum / count + 25.0);
    }
    {
        std::vector<uint8_t> packet(ENGINE_HOST_MATERIAL_PREVIEW_PACKET_BYTES);
        const int32_t fetched = EngineHost_Fetch(
            host, ENGINE_HOST_OP_GET_MATERIAL_PREVIEW, 0,
            "assets/no_such_material.material.json", nullptr, nullptr,
            packet.data(), static_cast<int32_t>(packet.size()), &result);
        EXPECT_LE(fetched, 0);
    }

    // -- v1.50 light probe bake -------------------------------------------
    {
        uint64_t probeSceneId = 0;
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_ENTITY_SCENE_ID, 1,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&probeSceneId),
                                   static_cast<int32_t>(sizeof(probeSceneId)),
                                   &result),
                  0);
        ASSERT_NE(probeSceneId, 0u);
        const std::string probeIdText = std::to_string(probeSceneId);

        LightProbeStateV1 before{};
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_LIGHT_PROBE_STATE,
                                   0, probeIdText.c_str(), nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&before),
                                   static_cast<int32_t>(sizeof(before)),
                                   &result),
                  0);
        EXPECT_EQ(before.baked, 0u);
        EXPECT_EQ(before.enabled, 1u);
        EXPECT_FLOAT_EQ(before.range, 2.5f);

        // v1.50 sampling baseline: Normal shading before the bake (probe
        // has no capture yet, so the shader keeps its ambient terms).
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEW_MODE, 0, 0,
                                      nullptr, nullptr, nullptr, nullptr,
                                      &result),
                  0);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        std::vector<uint8_t> beforeBakePixels;
        ASSERT_GT(engineHost->ReadPresentationPixels(beforeBakePixels), 0);

        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_BAKE_LIGHT_PROBE,
                                      0, 0, probeIdText.c_str(), nullptr,
                                      nullptr, nullptr, &result),
                  0);
        LightProbeStateV1 after{};
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_LIGHT_PROBE_STATE,
                                   0, probeIdText.c_str(), nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&after),
                                   static_cast<int32_t>(sizeof(after)),
                                   &result),
                  0);
        EXPECT_EQ(after.baked, 1u);
        EXPECT_EQ(after.enabled, 1u);

        // Second baked probe exercises the two-probe blend path.
        uint64_t probe2SceneId = 0;
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_ENTITY_SCENE_ID, 2,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&probe2SceneId),
                                   static_cast<int32_t>(sizeof(probe2SceneId)),
                                   &result),
                  0);
        ASSERT_NE(probe2SceneId, 0u);
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_BAKE_LIGHT_PROBE,
                                      0, 0,
                                      std::to_string(probe2SceneId).c_str(),
                                      nullptr, nullptr, nullptr, &result),
                  0);

        // The baked probe must actually change the shaded frame: nearest
        // probe sampling blends the ambient term by range falloff.
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        std::vector<uint8_t> afterBakePixels;
        ASSERT_GT(engineHost->ReadPresentationPixels(afterBakePixels), 0);
        ASSERT_EQ(afterBakePixels.size(), beforeBakePixels.size());
        // Measure only the central region (where the mesh and the probe's
        // range falloff actually apply) so the mostly-background frame does
        // not dilute the signal.
        const int32_t frameW = engineHost->PresentationTargetWidth();
        const int32_t frameH = engineHost->PresentationTargetHeight();
        ASSERT_GT(frameW, 8);
        ASSERT_GT(frameH, 8);
        double absDiffSum = 0.0;
        int64_t diffCount = 0;
        for (int32_t y = frameH / 4; y < frameH * 3 / 4; ++y) {
            for (int32_t x = frameW / 4; x < frameW * 3 / 4; ++x) {
                const size_t off =
                    (static_cast<size_t>(y) * static_cast<size_t>(frameW) +
                     static_cast<size_t>(x)) * 4;
                absDiffSum +=
                    std::abs(static_cast<int>(afterBakePixels[off]) -
                             static_cast<int>(beforeBakePixels[off])) +
                    std::abs(static_cast<int>(afterBakePixels[off + 1]) -
                             static_cast<int>(beforeBakePixels[off + 1])) +
                    std::abs(static_cast<int>(afterBakePixels[off + 2]) -
                             static_cast<int>(beforeBakePixels[off + 2]));
                ++diffCount;
            }
        }
        const double meanAbsDiff =
            absDiffSum / static_cast<double>(diffCount) / 3.0;
        // Unwired sampling renders the identical frame twice (diff exactly
        // 0); the baked probe blends the ambient term toward its capture.
        EXPECT_GT(meanAbsDiff, 0.25);
        // The probe atlas must capture the baked environment too. A
        // black-only capture replaces the ambient term with black on faces
        // turned away from the direct light, so the mesh renders (0,0,0);
        // the background clear (13,13,18) is nowhere near black, so a
        // near-black pixel count catches that regression.
        int nearBlack = 0;
        for (size_t i = 0; i + 2 < afterBakePixels.size(); i += 4) {
            const int avg = (static_cast<int>(afterBakePixels[i]) +
                             static_cast<int>(afterBakePixels[i + 1]) +
                             static_cast<int>(afterBakePixels[i + 2])) /
                            3;
            if (avg < 3) ++nearBlack;
        }
        EXPECT_LT(nearBlack, 64);

        // Honest fallback: with IBL disabled the probe capture fills the
        // scene's real ambient color instead of black, so the mesh stays lit.
        engineHost->SetProductionIBLEnabledForTesting(false);
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_BAKE_LIGHT_PROBE,
                                      0, 0, probeIdText.c_str(), nullptr,
                                      nullptr, nullptr, &result),
                  0);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        std::vector<uint8_t> ambientProbePixels;
        ASSERT_GT(engineHost->ReadPresentationPixels(ambientProbePixels), 0);
        int ambientNearBlack = 0;
        for (size_t i = 0; i + 2 < ambientProbePixels.size(); i += 4) {
            const int avg = (static_cast<int>(ambientProbePixels[i]) +
                             static_cast<int>(ambientProbePixels[i + 1]) +
                             static_cast<int>(ambientProbePixels[i + 2])) /
                            3;
            if (avg < 3) ++ambientNearBlack;
        }
        EXPECT_LT(ambientNearBlack, 64);
        engineHost->SetProductionIBLEnabledForTesting(true);
        // Re-bake both probes with IBL restored for the rest of the test.
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_BAKE_LIGHT_PROBE,
                                      0, 0, probeIdText.c_str(), nullptr,
                                      nullptr, nullptr, &result),
                  0);
        ASSERT_EQ(EngineHost_Dispatch(
                      host, ENGINE_HOST_OP_BAKE_LIGHT_PROBE, 0, 0,
                      std::to_string(probe2SceneId).c_str(), nullptr, nullptr,
                      nullptr, &result),
                  0);

        // Restore the AO debug channel the following sections expect.
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEW_MODE, 16,
                                      0, nullptr, nullptr, nullptr, nullptr,
                                      &result),
                  0);

        LightProbeStateV1 unknown{};
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_LIGHT_PROBE_STATE,
                                   0, "999999", nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&unknown),
                                   static_cast<int32_t>(sizeof(unknown)),
                                   &result),
                  0);
        EXPECT_EQ(unknown.baked, 0u);
        EXPECT_EQ(unknown.enabled, 0u);
        EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_BAKE_LIGHT_PROBE,
                                      0, 0, "999999", nullptr, nullptr,
                                      nullptr, &result),
                  -1);
    }

    // -- v1.51 navmesh -----------------------------------------------------
    {
        NavMeshStateV1 before{};
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_NAVMESH_STATE, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&before),
                                   static_cast<int32_t>(sizeof(before)),
                                   &result),
                  0);
        EXPECT_EQ(before.built, 0u);

        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_BAKE_NAVMESH, 0, 0,
                                      nullptr, nullptr, nullptr, nullptr,
                                      &result),
                  0);
        // Custom agent parameters: finer cells rebake successfully too.
        const float customParams[3] = {0.25f, 0.35f, 1.8f};
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_BAKE_NAVMESH, 0, 0,
                                      nullptr, nullptr, nullptr, customParams,
                                      &result),
                  0);
        const float badParams[3] = {0.0f, 0.35f, 1.8f};
        EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_BAKE_NAVMESH, 0, 0,
                                      nullptr, nullptr, nullptr, badParams,
                                      &result),
                  -1);
        NavMeshStateV1 baked{};
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_NAVMESH_STATE, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&baked),
                                   static_cast<int32_t>(sizeof(baked)),
                                   &result),
                  0);
        EXPECT_EQ(baked.built, 1u);
        EXPECT_GT(baked.walkable_cells, 0u);

        const float query[6] = {-0.4f, 0.0f, -0.4f, 0.4f, 0.0f, 0.4f};
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_FIND_NAVMESH_PATH,
                                      0, 0, nullptr, nullptr, nullptr, query,
                                      &result),
                  0);
        std::vector<uint8_t> pathPacket(8 + 4096 * 12);
        const int32_t fetched = EngineHost_Fetch(
            host, ENGINE_HOST_OP_GET_NAVMESH_PATH, 0, nullptr, nullptr,
            nullptr, pathPacket.data(),
            static_cast<int32_t>(pathPacket.size()), &result);
        ASSERT_GT(fetched, 8);
        uint32_t pointCount = 0;
        std::memcpy(&pointCount, pathPacket.data(), sizeof(pointCount));
        EXPECT_GE(pointCount, 2u);
        EXPECT_LE(pointCount, 4096u);
        float firstX = 0.0f;
        float lastX = 0.0f;
        std::memcpy(&firstX, pathPacket.data() + 8, sizeof(firstX));
        std::memcpy(&lastX,
                    pathPacket.data() + 8 +
                        static_cast<size_t>(pointCount - 1) * 12,
                    sizeof(lastX));
        EXPECT_LT(firstX, lastX);

        const float farQuery[6] = {100.0f, 0.0f, 100.0f, 101.0f, 0.0f, 101.0f};
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_FIND_NAVMESH_PATH,
                                      0, 0, nullptr, nullptr, nullptr,
                                      farQuery, &result),
                  0);
        const int32_t fetchedFar = EngineHost_Fetch(
            host, ENGINE_HOST_OP_GET_NAVMESH_PATH, 0, nullptr, nullptr,
            nullptr, pathPacket.data(),
            static_cast<int32_t>(pathPacket.size()), &result);
        ASSERT_EQ(fetchedFar, 8);
        std::memcpy(&pointCount, pathPacket.data(), sizeof(pointCount));
        EXPECT_EQ(pointCount, 0u);
    }

    // -- v1.53 shadow mapping ----------------------------------------------
    {
        ShadowStateV1 shadowBefore{};
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_SHADOW_STATE, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&shadowBefore),
                                   static_cast<int32_t>(sizeof(shadowBefore)),
                                   &result),
                  0);
        EXPECT_EQ(shadowBefore.enabled, 0u);
        // The host pumped production frames above, so the GL depth mapper
        // must have come up during production initialization.
        EXPECT_EQ(shadowBefore.valid, 1u);
        EXPECT_EQ(shadowBefore.map_size, 2048u);

        // Fetch-only op must not dispatch.
        EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_GET_SHADOW_STATE,
                                      0, 0, nullptr, nullptr, nullptr,
                                      nullptr, &result),
                  -1);
        // Flag must be exactly 0/1.
        EXPECT_EQ(EngineHost_Dispatch(host,
                                      ENGINE_HOST_OP_SET_SHADOW_ENABLED, 2, 0,
                                      nullptr, nullptr, nullptr, nullptr,
                                      &result),
                  -1);
        ASSERT_EQ(EngineHost_Dispatch(host,
                                      ENGINE_HOST_OP_SET_SHADOW_ENABLED, 1, 0,
                                      nullptr, nullptr, nullptr, nullptr,
                                      &result),
                  0);
        ShadowStateV1 shadowOn{};
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_SHADOW_STATE, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&shadowOn),
                                   static_cast<int32_t>(sizeof(shadowOn)),
                                   &result),
                  0);
        EXPECT_EQ(shadowOn.enabled, 1u);
        EXPECT_EQ(shadowOn.valid, 1u);

        ASSERT_EQ(EngineHost_Dispatch(host,
                                      ENGINE_HOST_OP_SET_SHADOW_ENABLED, 0, 0,
                                      nullptr, nullptr, nullptr, nullptr,
                                      &result),
                  0);
        ShadowStateV1 shadowOff{};
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_SHADOW_STATE, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&shadowOff),
                                   static_cast<int32_t>(sizeof(shadowOff)),
                                   &result),
                  0);
        EXPECT_EQ(shadowOff.enabled, 0u);
    }

    // -- v1.54 transform overrides -----------------------------------------
    {
        auto countDiffering = [](const std::vector<uint8_t>& a,
                                 const std::vector<uint8_t>& b) {
            int64_t differing = 0;
            const size_t n = std::min(a.size(), b.size());
            for (size_t i = 0; i + 2 < n; i += 4) {
                if (a[i] != b[i] || a[i + 1] != b[i + 1] ||
                    a[i + 2] != b[i + 2])
                    ++differing;
            }
            return differing;
        };

        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        std::vector<uint8_t> overrideBefore;
        ASSERT_GT(engineHost->ReadPresentationPixels(overrideBefore), 0);

        // Override every scene entity by +3x: whichever of them render
        // must move in the very next presented frame, without any
        // projection patch round-trip.
        std::vector<std::string> overrideIds;
        for (int32_t index = 0; index < 8; ++index) {
            uint64_t entityId = 0;
            if (EngineHost_Fetch(host, ENGINE_HOST_OP_GET_ENTITY_SCENE_ID,
                                 index, nullptr, nullptr, nullptr,
                                 reinterpret_cast<uint8_t*>(&entityId),
                                 static_cast<int32_t>(sizeof(entityId)),
                                 &result) <= 0 ||
                entityId == 0)
                continue;
            overrideIds.push_back(std::to_string(entityId));
        }
        ASSERT_FALSE(overrideIds.empty());
        const float shifted[9] = {3.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                  0.0f, 1.0f, 1.0f, 1.0f};
        for (const auto& idText : overrideIds) {
            ASSERT_EQ(EngineHost_Dispatch(
                          host, ENGINE_HOST_OP_SET_TRANSFORM_OVERRIDE, 0, 0,
                          idText.c_str(), nullptr, nullptr, shifted, &result),
                      0);
        }
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        std::vector<uint8_t> overrideDuring;
        ASSERT_GT(engineHost->ReadPresentationPixels(overrideDuring), 0);
        EXPECT_GT(countDiffering(overrideBefore, overrideDuring), 0)
            << "transform overrides must move the rendered scene next frame";

        ASSERT_EQ(EngineHost_Dispatch(
                      host, ENGINE_HOST_OP_CLEAR_TRANSFORM_OVERRIDES, 0, 0,
                      nullptr, nullptr, nullptr, nullptr, &result),
                  0);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        std::vector<uint8_t> overrideAfter;
        ASSERT_GT(engineHost->ReadPresentationPixels(overrideAfter), 0);
        // Clearing stops overriding; entities keep the last applied
        // override pose until the next projection patch overwrites it
        // (in the editor the bridge patch lands within a frame).
        EXPECT_EQ(countDiffering(overrideDuring, overrideAfter), 0)
            << "clearing overrides must stop re-applying without snapping";

        // Malformed inputs fail closed.
        EXPECT_EQ(EngineHost_Dispatch(
                      host, ENGINE_HOST_OP_SET_TRANSFORM_OVERRIDE, 0, 0,
                      "not-a-number", nullptr, nullptr, shifted, &result),
                  -1);
        EXPECT_EQ(EngineHost_Dispatch(
                      host, ENGINE_HOST_OP_SET_TRANSFORM_OVERRIDE, 0, 0,
                      "99999999999999999999999", nullptr, nullptr, shifted,
                      &result),
                  -1);
        EXPECT_EQ(EngineHost_Dispatch(
                      host, ENGINE_HOST_OP_SET_TRANSFORM_OVERRIDE, 0, 0,
                      overrideIds.front().c_str(), nullptr, nullptr, nullptr,
                      &result),
                  -1);
        float nanTrs[9] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                           0.0f, 1.0f, 1.0f, 1.0f};
        nanTrs[0] = std::numeric_limits<float>::quiet_NaN();
        EXPECT_EQ(EngineHost_Dispatch(
                      host, ENGINE_HOST_OP_SET_TRANSFORM_OVERRIDE, 0, 0,
                      overrideIds.front().c_str(), nullptr, nullptr, nanTrs,
                      &result),
                  -1);
    }

    // -- v1.55 op capabilities ---------------------------------------------
    {
        OpCapabilitiesV1 caps{};
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_OP_CAPABILITIES, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&caps),
                                   static_cast<int32_t>(sizeof(caps)),
                                   &result),
                  0);
        EXPECT_EQ(caps.struct_size, sizeof(OpCapabilitiesV1));
        EXPECT_EQ(caps.version, 1u);
        auto hasBit = [&caps](int32_t op) {
            return (caps.words[op / 64] >> (op % 64)) & 1ull;
        };
        EXPECT_EQ(hasBit(ENGINE_HOST_OP_GET_PRESENTATION_FRAME), 1ull);
        EXPECT_EQ(hasBit(ENGINE_HOST_OP_GET_OP_CAPABILITIES), 1ull);
        EXPECT_EQ(hasBit(ENGINE_HOST_OP_SET_TRANSFORM_OVERRIDE), 1ull);
        EXPECT_EQ(hasBit(ENGINE_HOST_OP_GET_SHADOW_STATE), 1ull);
        EXPECT_EQ(hasBit(200), 0ull);
        EXPECT_EQ(hasBit(255), 0ull);
        // Fetch-only: dispatch must reject; undersized buffer must fail.
        EXPECT_EQ(EngineHost_Dispatch(host,
                                      ENGINE_HOST_OP_GET_OP_CAPABILITIES, 0, 0,
                                      nullptr, nullptr, nullptr, nullptr,
                                      &result),
                  -1);
        uint8_t tiny[8] = {};
        EXPECT_LE(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_OP_CAPABILITIES, 0,
                                   nullptr, nullptr, nullptr, tiny,
                                   static_cast<int32_t>(sizeof(tiny)),
                                   &result),
                  0);
    }

    // -- GPU shared texture producer (op 92) --------------------------------
    {
        auto fetchShared = [&](PresentationSharedTextureV1* out) {
            return EngineHost_Fetch(
                host, ENGINE_HOST_OP_GET_PRESENTATION_SHARED_TEXTURE, 0,
                nullptr, nullptr, nullptr, reinterpret_cast<uint8_t*>(out),
                static_cast<int32_t>(sizeof(*out)), &result);
        };
        PresentationSharedTextureV1 shared{};
        ASSERT_GT(fetchShared(&shared), 0);
        EXPECT_EQ(shared.struct_size, sizeof(PresentationSharedTextureV1));
        EXPECT_EQ(shared.version, 1u);
        if (shared.available == 0 && shared.status == 1) {
            // WGL_NV_DX_interop2 is not exposed by this machine/driver:
            // the honest unavailable answer is the supported outcome, and
            // the PBO readback path (exercised all over this test) is the
            // fallback. Skip only this section's remaining asserts.
            std::printf("[shared-texture] interop unavailable on this "
                        "machine (status=1); producer section skipped\n");
        } else {
        ASSERT_EQ(shared.available, 1u)
            << "producer reported neither available nor interop-unsupported "
               "(status="
            << shared.status << ")";
        EXPECT_EQ(shared.backend, 3u); // GL via D3D11/WGL interop
        EXPECT_NE(shared.handle, 0u);
        EXPECT_GT(shared.width, 0u);
        EXPECT_GT(shared.height, 0u);
        const uint64_t frameBefore = shared.frame_id;
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        PresentationSharedTextureV1 sharedAfter{};
        ASSERT_GT(fetchShared(&sharedAfter), 0);
        EXPECT_EQ(sharedAfter.available, 1u);
        EXPECT_EQ(sharedAfter.handle, shared.handle);
        EXPECT_GT(sharedAfter.frame_id, frameBefore)
            << "published frame id must advance after a pumped frame";
        }
    }

    // -- v1.56 animation scrub ---------------------------------------------
    {
        AnimationScrubStateV1 scrubBefore{};
        ASSERT_GT(EngineHost_Fetch(host,
                                   ENGINE_HOST_OP_GET_ANIMATION_SCRUB_STATE, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&scrubBefore),
                                   static_cast<int32_t>(sizeof(scrubBefore)),
                                   &result),
                  0);
        EXPECT_EQ(scrubBefore.enabled, 0u);
        EXPECT_FLOAT_EQ(scrubBefore.time_seconds, 0.0f);

        // Fetch-only op must not dispatch; flag and time validate.
        EXPECT_EQ(EngineHost_Dispatch(
                      host, ENGINE_HOST_OP_GET_ANIMATION_SCRUB_STATE, 0, 0,
                      nullptr, nullptr, nullptr, nullptr, &result),
                  -1);
        EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_ANIMATION_SCRUB,
                                      2, 0, nullptr, nullptr, nullptr,
                                      nullptr, &result),
                  -1);
        const float negativeTime[1] = {-1.0f};
        EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_ANIMATION_SCRUB,
                                      1, 0, nullptr, nullptr, nullptr,
                                      negativeTime, &result),
                  -1);
        const float scrubTime[1] = {0.75f};
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_ANIMATION_SCRUB,
                                      1, 0, nullptr, nullptr, nullptr,
                                      scrubTime, &result),
                  0);
        AnimationScrubStateV1 scrubOn{};
        ASSERT_GT(EngineHost_Fetch(host,
                                   ENGINE_HOST_OP_GET_ANIMATION_SCRUB_STATE, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&scrubOn),
                                   static_cast<int32_t>(sizeof(scrubOn)),
                                   &result),
                  0);
        EXPECT_EQ(scrubOn.enabled, 1u);
        EXPECT_FLOAT_EQ(scrubOn.time_seconds, 0.75f);

        // -- v1.58 animation transport ------------------------------------
        {
            float speed2[1] = {2.0f};
            EXPECT_EQ(EngineHost_Dispatch(
                          host, ENGINE_HOST_OP_GET_ANIMATION_TRANSPORT_STATE,
                          0, 0, nullptr, nullptr, nullptr, nullptr, &result),
                      -1);
            EXPECT_EQ(EngineHost_Dispatch(
                          host, ENGINE_HOST_OP_SET_ANIMATION_TRANSPORT, 2, 0,
                          nullptr, nullptr, nullptr, speed2, &result),
                      -1);
            float speed0[1] = {0.0f};
            EXPECT_EQ(EngineHost_Dispatch(
                          host, ENGINE_HOST_OP_SET_ANIMATION_TRANSPORT, 1, 1,
                          nullptr, nullptr, nullptr, speed0, &result),
                      -1);
            ASSERT_EQ(EngineHost_Dispatch(
                          host, ENGINE_HOST_OP_SET_ANIMATION_TRANSPORT, 1, 1,
                          nullptr, nullptr, nullptr, speed2, &result),
                      0);
            AnimationTransportStateV1 transport{};
            ASSERT_GT(EngineHost_Fetch(
                          host, ENGINE_HOST_OP_GET_ANIMATION_TRANSPORT_STATE,
                          0, nullptr, nullptr, nullptr,
                          reinterpret_cast<uint8_t*>(&transport),
                          static_cast<int32_t>(sizeof(transport)), &result),
                      0);
            EXPECT_EQ(transport.playing, 1u);
            EXPECT_EQ(transport.loop, 1u);
            EXPECT_FLOAT_EQ(transport.speed, 2.0f);
            EXPECT_FLOAT_EQ(transport.time_seconds, 0.75f);
            EXPECT_FLOAT_EQ(transport.duration_seconds,
                            scrubOn.duration_seconds);

            // Pure advance math: clamp+stop, loop wrap, empty, speed.
            bool playing = true;
            EXPECT_FLOAT_EQ(editor_bridge::EngineHost::AdvanceTransportTime(
                                0.9f, 0.2f, 1.0f, 1.0f, false, playing),
                            1.0f);
            EXPECT_FALSE(playing);
            playing = true;
            EXPECT_NEAR(editor_bridge::EngineHost::AdvanceTransportTime(
                            0.9f, 0.2f, 1.0f, 1.0f, true, playing),
                        0.1f, 1e-5f);
            EXPECT_TRUE(playing);
            EXPECT_FLOAT_EQ(editor_bridge::EngineHost::AdvanceTransportTime(
                                0.5f, 0.2f, 1.0f, 0.0f, true, playing),
                            0.5f);
            EXPECT_FALSE(playing);
            playing = true;
            EXPECT_FLOAT_EQ(editor_bridge::EngineHost::AdvanceTransportTime(
                                0.0f, 0.25f, 2.0f, 10.0f, false, playing),
                            0.5f);
            EXPECT_TRUE(playing);

            // Disabling the scrub lock pauses the transport.
            ASSERT_EQ(EngineHost_Dispatch(
                          host, ENGINE_HOST_OP_SET_ANIMATION_TRANSPORT, 1, 0,
                          nullptr, nullptr, nullptr, speed2, &result),
                      0);
            ASSERT_EQ(EngineHost_Dispatch(host,
                                          ENGINE_HOST_OP_SET_ANIMATION_SCRUB,
                                          0, 0, nullptr, nullptr, nullptr,
                                          scrubTime, &result),
                      0);
            AnimationTransportStateV1 paused{};
            ASSERT_GT(EngineHost_Fetch(
                          host, ENGINE_HOST_OP_GET_ANIMATION_TRANSPORT_STATE,
                          0, nullptr, nullptr, nullptr,
                          reinterpret_cast<uint8_t*>(&paused),
                          static_cast<int32_t>(sizeof(paused)), &result),
                      0);
            EXPECT_EQ(paused.playing, 0u);
        }

        // -- v1.59 animation clip selection plumbing -----------------------
        {
            EXPECT_EQ(EngineHost_Dispatch(
                          host, ENGINE_HOST_OP_GET_ANIMATION_CLIPS, 0, 0,
                          "1", nullptr, nullptr, nullptr, &result),
                      -1);
            std::vector<uint8_t> clipsBuf(4096);
            EXPECT_EQ(EngineHost_Fetch(
                          host, ENGINE_HOST_OP_GET_ANIMATION_CLIPS, 0,
                          "notanumber", nullptr, nullptr, clipsBuf.data(),
                          static_cast<int32_t>(clipsBuf.size()), &result),
                      -1);
            EXPECT_EQ(EngineHost_Fetch(
                          host, ENGINE_HOST_OP_GET_ANIMATION_CLIPS, 0,
                          "999999999", nullptr, nullptr, clipsBuf.data(),
                          static_cast<int32_t>(clipsBuf.size()), &result),
                      -1);
            if (Engine::Scene* scene =
                    engineHost->PresentationSceneForTesting()) {
                for (auto* object : scene->GetAllEntities()) {
                    if (!object || object->GetSceneEntityId() == 0)
                        continue;
                    const std::string idText =
                        std::to_string(object->GetSceneEntityId());
                    const int32_t got = EngineHost_Fetch(
                        host, ENGINE_HOST_OP_GET_ANIMATION_CLIPS, 0,
                        idText.c_str(), nullptr, nullptr, clipsBuf.data(),
                        static_cast<int32_t>(clipsBuf.size()), &result);
                    ASSERT_GT(got, 0);
                    AnimationClipsHeaderV1 header{};
                    std::memcpy(&header, clipsBuf.data(),
                                sizeof(header));
                    EXPECT_EQ(header.struct_size,
                              static_cast<uint32_t>(sizeof(header)));
                    EXPECT_EQ(header.count, 0u)
                        << "fixture mesh is not skinned";
                    EXPECT_EQ(header.active_index, 0xFFFFFFFFu);
                    EXPECT_EQ(EngineHost_Dispatch(
                                  host, ENGINE_HOST_OP_SET_ANIMATION_CLIP, 0,
                                  0, idText.c_str(), nullptr, nullptr,
                                  nullptr, &result),
                              -1);
                    break;
                }
            }
        }

        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_ANIMATION_SCRUB,
                                      0, 0, nullptr, nullptr, nullptr,
                                      scrubTime, &result),
                  0);
    }

    // -- v1.57 rendered view mode + exposure --------------------------------
    {
        // Mode 23 (Rendered) is accepted at the boundary; unknown values
        // still reject.
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEW_MODE, 23,
                                      0, nullptr, nullptr, nullptr, nullptr,
                                      &result),
                  0);
        EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEW_MODE, 24,
                                      0, nullptr, nullptr, nullptr, nullptr,
                                      &result),
                  -1);
        const float goodExposure[1] = {2.5f};
        ASSERT_EQ(EngineHost_Dispatch(host,
                                      ENGINE_HOST_OP_SET_RENDER_EXPOSURE, 0, 0,
                                      nullptr, nullptr, nullptr, goodExposure,
                                      &result),
                  0);
        const float zeroExposure[1] = {0.0f};
        EXPECT_EQ(EngineHost_Dispatch(host,
                                      ENGINE_HOST_OP_SET_RENDER_EXPOSURE, 0, 0,
                                      nullptr, nullptr, nullptr, zeroExposure,
                                      &result),
                  -1);
        const float hugeExposure[1] = {100.0f};
        EXPECT_EQ(EngineHost_Dispatch(host,
                                      ENGINE_HOST_OP_SET_RENDER_EXPOSURE, 0, 0,
                                      nullptr, nullptr, nullptr, hugeExposure,
                                      &result),
                  -1);
        float nanExposure[1] = {0.0f};
        nanExposure[0] = std::numeric_limits<float>::quiet_NaN();
        EXPECT_EQ(EngineHost_Dispatch(host,
                                      ENGINE_HOST_OP_SET_RENDER_EXPOSURE, 0, 0,
                                      nullptr, nullptr, nullptr, nanExposure,
                                      &result),
                  -1);
        EXPECT_EQ(EngineHost_Dispatch(host,
                                      ENGINE_HOST_OP_SET_RENDER_EXPOSURE, 0, 0,
                                      nullptr, nullptr, nullptr, nullptr,
                                      &result),
                  -1);
        // Real GPU pixel proof: exposure persisted in project settings and
        // hot-reloaded through EngineHost changes Rendered-mode brightness.
        const fs::path settingsPath =
            root / "assets" / "config" / "engine_settings.json";
        auto writeExposureSettings = [&](float exposure) {
            std::ofstream cfg(settingsPath,
                              std::ios::binary | std::ios::trunc);
            cfg << "{\"Graphics\":{\"targetFPS\":99,\"exposure\":"
                << exposure << "}}";
            std::error_code mtimeEc;
            const auto current = fs::last_write_time(settingsPath, mtimeEc);
            if (!mtimeEc) {
                fs::last_write_time(settingsPath,
                                    current + std::chrono::seconds(2),
                                    mtimeEc);
            }
        };
        auto litMean = [](const std::vector<uint8_t>& px) {
            double sum = 0.0;
            int count = 0;
            for (size_t i = 0; i + 2 < px.size(); i += 4) {
                const double avg =
                    (px[i] + px[i + 1] + px[i + 2]) / 3.0;
                if (avg > 25.0) {
                    sum += avg;
                    ++count;
                }
            }
            return count > 0 ? sum / count : 0.0;
        };
        writeExposureSettings(0.25f);
        engineHost->PollProjectEngineSettingsForTesting();
        EXPECT_FLOAT_EQ(engineHost->ProductionExposureForTesting(), 0.25f);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        std::vector<uint8_t> lowPixels;
        ASSERT_GT(engineHost->ReadPresentationPixels(lowPixels), 0);
        writeExposureSettings(2.0f);
        engineHost->PollProjectEngineSettingsForTesting();
        EXPECT_FLOAT_EQ(engineHost->ProductionExposureForTesting(), 2.0f);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        std::vector<uint8_t> highPixels;
        ASSERT_GT(engineHost->ReadPresentationPixels(highPixels), 0);
        EXPECT_GT(litMean(highPixels), litMean(lowPixels) + 5.0);
        writeExposureSettings(1.0f);
        engineHost->PollProjectEngineSettingsForTesting();

        // Exposure is Rendered-mode filmic tonemapping only: the Shaded
        // (Normal) channel must render identically at both exposures.
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEW_MODE, 0, 0,
                                      nullptr, nullptr, nullptr, nullptr,
                                      &result),
                  0);
        writeExposureSettings(0.25f);
        engineHost->PollProjectEngineSettingsForTesting();
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        std::vector<uint8_t> normalLow;
        ASSERT_GT(engineHost->ReadPresentationPixels(normalLow), 0);
        writeExposureSettings(2.0f);
        engineHost->PollProjectEngineSettingsForTesting();
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        std::vector<uint8_t> normalHigh;
        ASSERT_GT(engineHost->ReadPresentationPixels(normalHigh), 0);
        ASSERT_EQ(normalLow.size(), normalHigh.size());
        int normalDiffering = 0;
        for (size_t i = 0; i < normalLow.size(); ++i) {
            if (normalLow[i] != normalHigh[i]) ++normalDiffering;
        }
        EXPECT_EQ(normalDiffering, 0);
        writeExposureSettings(1.0f);
        engineHost->PollProjectEngineSettingsForTesting();

        // Restore the AO debug channel (16) the trailing sections expect,
        // plus neutral exposure.
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEW_MODE, 16,
                                      0, nullptr, nullptr, nullptr, nullptr,
                                      &result),
                  0);
        const float neutralExposure[1] = {1.0f};
        ASSERT_EQ(EngineHost_Dispatch(host,
                                      ENGINE_HOST_OP_SET_RENDER_EXPOSURE, 0, 0,
                                      nullptr, nullptr, nullptr,
                                      neutralExposure, &result),
                  0);
    }

    // -- v1.52 editor script host ------------------------------------------
    {
        const fs::path scriptDir = root / "assets" / "scripts";
        fs::create_directories(scriptDir);
        const fs::path scriptPath = scriptDir / "editor_test.lua";
        {
            std::ofstream f(scriptPath, std::ios::binary | std::ios::trunc);
            const std::string script =
                "editor_log(\"hello\")\n"
                "editor_select(\"MeshHost\")\n"
                "editor_set_position(\"MeshHost\", 1, 2, 3)\n";
            f.write(script.data(), static_cast<std::streamsize>(script.size()));
        }
        EXPECT_EQ(EngineHost_Dispatch(host,
                                      ENGINE_HOST_OP_GET_EDITOR_SCRIPT_RESULT,
                                      0, 0, nullptr, nullptr, nullptr,
                                      nullptr, &result),
                  -1);
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_EXECUTE_EDITOR_SCRIPT,
                                      0, 0, scriptPath.string().c_str(),
                                      nullptr, nullptr, nullptr, &result),
                  0);
        std::vector<uint8_t> jsonBytes(65536);
        const int32_t fetched = EngineHost_Fetch(
            host, ENGINE_HOST_OP_GET_EDITOR_SCRIPT_RESULT, 0, nullptr,
            nullptr, nullptr, jsonBytes.data(),
            static_cast<int32_t>(jsonBytes.size()), &result);
        ASSERT_GT(fetched, 0);
        const std::string text(jsonBytes.begin(), jsonBytes.begin() + fetched);
        EXPECT_NE(text.find("\"select\""), std::string::npos);
        EXPECT_NE(text.find("MeshHost"), std::string::npos);
        EXPECT_NE(text.find("hello"), std::string::npos);

        const fs::path badPath = scriptDir / "broken.lua";
        {
            std::ofstream f(badPath, std::ios::binary | std::ios::trunc);
            const std::string broken = "editor_select(\n";
            f.write(broken.data(), static_cast<std::streamsize>(broken.size()));
        }
        EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_EXECUTE_EDITOR_SCRIPT,
                                      0, 0, badPath.string().c_str(), nullptr,
                                      nullptr, nullptr, &result),
                  -1);

        const fs::path script2Path = scriptDir / "editor_test2.lua";
        {
            std::ofstream f(script2Path, std::ios::binary | std::ios::trunc);
            const std::string script =
                "local p = editor_snapshot[\"MeshHost\"]\n"
                "editor_log(\"snap:\" .. tostring(p.x))\n"
                "editor_create_entity(\"ScriptProbe\")\n"
                "editor_delete_entity(\"ScriptProbe\")\n";
            f.write(script.data(), static_cast<std::streamsize>(script.size()));
        }
        const char* snapshotChunk =
            "editor_snapshot = {[\"MeshHost\"]={x=1.5,y=0,z=0}}";
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_EXECUTE_EDITOR_SCRIPT,
                                      0, 0, script2Path.string().c_str(),
                                      nullptr, snapshotChunk, nullptr, &result),
                  0);
        const int32_t fetched2 = EngineHost_Fetch(
            host, ENGINE_HOST_OP_GET_EDITOR_SCRIPT_RESULT, 0, nullptr,
            nullptr, nullptr, jsonBytes.data(),
            static_cast<int32_t>(jsonBytes.size()), &result);
        ASSERT_GT(fetched2, 0);
        const std::string text2(jsonBytes.begin(), jsonBytes.begin() + fetched2);
        EXPECT_NE(text2.find("snap:"), std::string::npos);
        EXPECT_NE(text2.find("createEntity"), std::string::npos);
        EXPECT_NE(text2.find("deleteEntity"), std::string::npos);

        auto fetchChunkedResult = [&](std::string* out) -> int32_t {
            out->clear();
            std::vector<uint8_t> chunk(4096);
            int32_t total = -1;
            int32_t offset = 0;
            for (;;) {
                const int32_t reported = EngineHost_Fetch(
                    host, ENGINE_HOST_OP_GET_EDITOR_SCRIPT_RESULT, offset,
                    "chunk", nullptr, nullptr, chunk.data(),
                    static_cast<int32_t>(chunk.size()), &result);
                if (reported < 0) return -1;
                if (total < 0) total = reported;
                if (reported != total) return -1;
                if (offset >= total) break;
                const int32_t take = std::min<int32_t>(
                    static_cast<int32_t>(chunk.size()), total - offset);
                if (take <= 0) return -1;
                out->append(reinterpret_cast<const char*>(chunk.data()),
                            static_cast<size_t>(take));
                offset += take;
                if (offset >= total) break;
            }
            return total;
        };

        // Results larger than the legacy 64 KiB buffer stream through chunks.
        const fs::path largePath = scriptDir / "editor_large.lua";
        {
            std::ofstream f(largePath, std::ios::binary | std::ios::trunc);
            const std::string script =
                "local pad = string.rep('L', 240)\n"
                "for i = 1, 400 do editor_log(pad .. tostring(i)) end\n";
            f.write(script.data(), static_cast<std::streamsize>(script.size()));
        }
        ASSERT_EQ(EngineHost_Dispatch(host,
                                      ENGINE_HOST_OP_EXECUTE_EDITOR_SCRIPT,
                                      0, 0, largePath.string().c_str(),
                                      nullptr, nullptr, nullptr, &result),
                  0);
        std::vector<uint8_t> legacyBuffer(65536);
        EXPECT_LT(EngineHost_Fetch(
                      host, ENGINE_HOST_OP_GET_EDITOR_SCRIPT_RESULT, 0,
                      nullptr, nullptr, nullptr, legacyBuffer.data(),
                      static_cast<int32_t>(legacyBuffer.size()), &result),
                  0);
        std::string largeJson;
        const int32_t largeTotal = fetchChunkedResult(&largeJson);
        ASSERT_GT(largeTotal, 65536);
        EXPECT_EQ(static_cast<int32_t>(largeJson.size()), largeTotal);
        EXPECT_NE(largeJson.find("\"ok\":true"), std::string::npos);
        EXPECT_NE(largeJson.find("LLLL"), std::string::npos);
        const auto parsedLarge = nlohmann::json::parse(largeJson, nullptr, false);
        ASSERT_FALSE(parsedLarge.is_discarded());
        ASSERT_EQ(parsedLarge["ops"].size(), 400u);
        EXPECT_EQ(parsedLarge["ops"][0]["op"], "log");
        ASSERT_TRUE(parsedLarge.contains("profile"));
        EXPECT_GE(parsedLarge["profile"].value("instructions", uint64_t{0}),
                  uint64_t{1});
        EXPECT_GT(parsedLarge["profile"].value("memoryPeakBytes", uint64_t{0}),
                  uint64_t{0});
        EXPECT_GT(parsedLarge["profile"].value("allocatedBytes", uint64_t{0}),
                  uint64_t{0});

        // Editor script host uses a 16 MiB memory quota and bounded errors.
        const fs::path memoryPath = scriptDir / "editor_memory.lua";
        {
            std::ofstream f(memoryPath, std::ios::binary | std::ios::trunc);
            const std::string script =
                "local huge = string.rep('M', 20 * 1024 * 1024)\n"
                "editor_log(tostring(#huge))\n";
            f.write(script.data(), static_cast<std::streamsize>(script.size()));
        }
        EXPECT_EQ(EngineHost_Dispatch(host,
                                      ENGINE_HOST_OP_EXECUTE_EDITOR_SCRIPT,
                                      0, 0, memoryPath.string().c_str(),
                                      nullptr, nullptr, nullptr, &result),
                  -1);
        std::string memoryJson;
        ASSERT_GT(fetchChunkedResult(&memoryJson), 0);
        EXPECT_NE(memoryJson.find("memory budget"), std::string::npos);

        const fs::path hugeErrorPath = scriptDir / "editor_huge_error.lua";
        {
            std::ofstream f(hugeErrorPath, std::ios::binary | std::ios::trunc);
            const std::string script =
                "error(string.rep('E', 20000))\n";
            f.write(script.data(), static_cast<std::streamsize>(script.size()));
        }
        EXPECT_EQ(EngineHost_Dispatch(host,
                                      ENGINE_HOST_OP_EXECUTE_EDITOR_SCRIPT,
                                      0, 0, hugeErrorPath.string().c_str(),
                                      nullptr, nullptr, nullptr, &result),
                  -1);
        std::string hugeErrorJson;
        ASSERT_GT(fetchChunkedResult(&hugeErrorJson), 0);
        EXPECT_LT(hugeErrorJson.size(), 12000u);
        EXPECT_NE(hugeErrorJson.find("[truncated]"), std::string::npos);
    }

    // The AO debug channel replaces the frame with the raw AO term. Cleared
    // background depth maps to AO = 1.0 (white), so a real post-pass makes the
    // frame far brighter than normal shading; a no-op would look unchanged.
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    EXPECT_TRUE(engineHost->LastProductionAOPostRanForTesting());
    std::vector<uint8_t> aoPixels;
    ASSERT_GT(engineHost->ReadPresentationPixels(aoPixels), 0);
    EXPECT_GT(meanRed(aoPixels), 200.0);
    EXPECT_GT(meanRed(aoPixels), normalMean + 40.0);

    // Cavity composites multiplicatively over the shaded frame, so the
    // background stays close to its normal brightness instead of turning white.
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEW_MODE, 5, 0,
                                  nullptr, nullptr, nullptr, nullptr, &result),
              0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    EXPECT_TRUE(engineHost->LastProductionAOPostRanForTesting());
    std::vector<uint8_t> cavityPixels;
    ASSERT_GT(engineHost->ReadPresentationPixels(cavityPixels), 0);
    EXPECT_GT(meanRed(cavityPixels), 1.0);
    EXPECT_LT(meanRed(cavityPixels), meanRed(aoPixels) - 40.0);
    EXPECT_NEAR(meanRed(cavityPixels), normalMean, 40.0);

    // -- E2.2 SSAO on the Shaded channel (op 93) -------------------------
    // Enabling SSAO must run the same depth-curvature pass on ViewMode::Normal
    // and darken (never brighten) the shaded frame; strength 0 is a no-op
    // composite, and disabling it stops the pass entirely.
    const float ssaoFull[1] = {1.0f};
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_SSAO, 1, 0,
                                  nullptr, nullptr, nullptr, ssaoFull, &result),
              0);
    EXPECT_TRUE(engineHost->ProductionSSAOEnabledForTesting());
    EXPECT_FLOAT_EQ(engineHost->ProductionSSAOStrengthForTesting(), 1.0f);
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEW_MODE, 0, 0,
                                  nullptr, nullptr, nullptr, nullptr, &result),
              0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    EXPECT_TRUE(engineHost->LastProductionAOPostRanForTesting());
    std::vector<uint8_t> ssaoPixels;
    ASSERT_GT(engineHost->ReadPresentationPixels(ssaoPixels), 0);
    EXPECT_LE(meanRed(ssaoPixels), normalMean + 1.0);

    const float ssaoZero[1] = {0.0f};
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_SSAO, 1, 0,
                                  nullptr, nullptr, nullptr, ssaoZero, &result),
              0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    EXPECT_TRUE(engineHost->LastProductionAOPostRanForTesting());
    std::vector<uint8_t> ssaoZeroPixels;
    ASSERT_GT(engineHost->ReadPresentationPixels(ssaoZeroPixels), 0);
    EXPECT_NEAR(meanRed(ssaoZeroPixels), normalMean, 2.0);
    EXPECT_LE(meanRed(ssaoPixels), meanRed(ssaoZeroPixels) + 1.0);

    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_SSAO, 0, 0,
                                  nullptr, nullptr, nullptr, nullptr, &result),
              0);
    EXPECT_FALSE(engineHost->ProductionSSAOEnabledForTesting());
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    EXPECT_FALSE(engineHost->LastProductionAOPostRanForTesting());

    // Out-of-range strength and an invalid enabled flag are rejected instead
    // of being silently clamped.
    const float ssaoTooStrong[1] = {1.5f};
    EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_SSAO, 1, 0,
                                  nullptr, nullptr, nullptr, ssaoTooStrong,
                                  &result),
              -1);
    EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_SSAO, 2, 0,
                                  nullptr, nullptr, nullptr, nullptr, &result),
              -1);

    // Roughness (13) and Metallic (14) are real material-factor channels. The
    // scene authored roughness=1.0 and metallic=0.25, so the two channel frames
    // must differ exactly on the mesh pixels; a no-op would render identically.
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEW_MODE, 13, 0,
                                  nullptr, nullptr, nullptr, nullptr, &result),
              0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    std::vector<uint8_t> roughnessPixels;
    ASSERT_GT(engineHost->ReadPresentationPixels(roughnessPixels), 0);

    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEW_MODE, 14, 0,
                                  nullptr, nullptr, nullptr, nullptr, &result),
              0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    std::vector<uint8_t> metallicPixels;
    ASSERT_GT(engineHost->ReadPresentationPixels(metallicPixels), 0);

    ASSERT_EQ(roughnessPixels.size(), metallicPixels.size());
    int differing = 0;
    int maxDelta = 0;
    for (size_t i = 0; i + 3 < roughnessPixels.size(); i += 4) {
        const int delta = std::abs(static_cast<int>(roughnessPixels[i]) -
                                   static_cast<int>(metallicPixels[i]));
        if (delta > 0) ++differing;
        if (delta > maxDelta) maxDelta = delta;
    }
    EXPECT_GT(differing, 0);
    // 1.0 - 0.25 = 0.75 of full range, so a real factor channel differs by
    // roughly 191; allow slack for 8-bit readback.
    EXPECT_GE(maxDelta, 150);

    // Output buffer smaller than the 4-byte value is rejected.
    {
        int16_t small = 0;
        EXPECT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_VIEW_MODE, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&small),
                                   static_cast<int32_t>(sizeof(small)), &result),
                  -1);
    }

    // Overlay mask (op 77): bit 7 (parent/child relationship lines) travels
    // through the existing payload unchanged, and the default mask remains
    // origin + camera frustums + light proxies.
    EXPECT_EQ(engineHost->ProductionOverlayMaskForTesting(), 1u | 8u | 16u);
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS,
                                  1 | 128, 0, nullptr, nullptr, nullptr,
                                  nullptr, &result),
              0);
    EXPECT_EQ(engineHost->ProductionOverlayMaskForTesting(), 1u | 128u);
    // v1.45 adds bit 11 (real skeleton pose) on the same mask. The bridge must
    // forward it untouched; a scene without SkinningComponents simply draws no
    // bones, but the bit itself is never stripped.
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS,
                                  1 | 2048, 0, nullptr, nullptr, nullptr,
                                  nullptr, &result),
              0);
    EXPECT_EQ(engineHost->ProductionOverlayMaskForTesting(), 1u | 2048u);
    // v1.46 adds bit 12 (per-vertex bone weights) on the same mask.
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS,
                                  1 | 4096, 0, nullptr, nullptr, nullptr,
                                  nullptr, &result),
              0);
    EXPECT_EQ(engineHost->ProductionOverlayMaskForTesting(), 1u | 4096u);
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS,
                                  1 | 8 | 16, 0, nullptr, nullptr, nullptr,
                                  nullptr, &result),
              0);

    // v1.47 op 97/98: a scene without any SkinningComponent reports an honest
    // empty bone list, and the filter name travels to the application. The name
    // is never validated by the bridge, so a stale picker entry cannot fail the
    // dispatch; the renderer simply draws nothing for meshes that lack it.
    {
        std::vector<uint8_t> bones(65536, 0);
        const int32_t boneBytes = EngineHost_Fetch(
            host, ENGINE_HOST_OP_GET_SKINNING_BONES, 0, nullptr, nullptr,
            nullptr, bones.data(), static_cast<int32_t>(bones.size()),
            &result);
        EXPECT_EQ(boneBytes, 0);
        EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);
        EXPECT_EQ(engineHost->ProductionWeightBoneNameForTesting(),
                  std::string());
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_WEIGHT_BONE, 0,
                                      0, "Hips", nullptr, nullptr, nullptr,
                                      &result),
                  0);
        EXPECT_EQ(engineHost->ProductionWeightBoneNameForTesting(),
                  std::string("Hips"));
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_WEIGHT_BONE, 0,
                                      0, "", nullptr, nullptr, nullptr,
                                      &result),
                  0);
        EXPECT_EQ(engineHost->ProductionWeightBoneNameForTesting(),
                  std::string());
        // op 97 is fetch-only: Dispatch must refuse it.
        EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_GET_SKINNING_BONES,
                                      0, 0, nullptr, nullptr, nullptr, nullptr,
                                      &result),
                  -1);
    }

    // v1.37 style payload: opacity/tint/marker scale clamp and travel through
    // the same op-77 call. The null-floatArg call above must stay neutral.
    EXPECT_FLOAT_EQ(engineHost->ProductionOverlayOpacityForTesting(), 1.0f);
    EXPECT_FLOAT_EQ(engineHost->ProductionOverlayTintRForTesting(), 1.0f);
    EXPECT_FLOAT_EQ(engineHost->ProductionOverlayMarkerScaleForTesting(), 1.0f);
    EXPECT_FLOAT_EQ(engineHost->ProductionOverlayLineWidthForTesting(), 1.0f);
    {
        const float style[5] = {1.4f, -0.5f, 0.78f, 0.55f, 9.0f};
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS,
                                      1 | 8 | 16, 0, nullptr, nullptr, nullptr,
                                      style, &result),
                  0);
        EXPECT_FLOAT_EQ(engineHost->ProductionOverlayOpacityForTesting(), 1.0f);
        EXPECT_FLOAT_EQ(engineHost->ProductionOverlayTintRForTesting(), 0.0f);
        EXPECT_FLOAT_EQ(engineHost->ProductionOverlayTintGForTesting(), 0.78f);
        EXPECT_FLOAT_EQ(engineHost->ProductionOverlayTintBForTesting(), 0.55f);
        EXPECT_FLOAT_EQ(engineHost->ProductionOverlayMarkerScaleForTesting(), 4.0f);
    }
    {
        const float style[5] = {0.35f, 1.0f, 0.78f, 0.55f, 2.0f};
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS,
                                      1 | 8 | 16, 0, nullptr, nullptr, nullptr,
                                      style, &result),
                  0);
        EXPECT_FLOAT_EQ(engineHost->ProductionOverlayOpacityForTesting(), 0.35f);
        EXPECT_FLOAT_EQ(engineHost->ProductionOverlayTintRForTesting(), 1.0f);
        EXPECT_FLOAT_EQ(engineHost->ProductionOverlayMarkerScaleForTesting(), 2.0f);
    }
    // v1.39 extended payload: the line width is only read when arg1 opts in,
    // so a v1.37/v1.38 five-float caller never has a sixth element read.
    {
        const float style[6] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 9.5f};
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS,
                                      1 | 8 | 16,
                                      ENGINE_HOST_OVERLAY_ARG_STYLE_EXTENDED,
                                      nullptr, nullptr, nullptr, style, &result),
                  0);
        EXPECT_FLOAT_EQ(engineHost->ProductionOverlayLineWidthForTesting(), 6.0f);
    }
    {
        const float style[5] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS,
                                      1 | 8 | 16, 0, nullptr, nullptr, nullptr,
                                      style, &result),
                  0);
        EXPECT_FLOAT_EQ(engineHost->ProductionOverlayLineWidthForTesting(), 1.0f);
    }
    // Legacy mask-only call restores the neutral style too.
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS,
                                  1 | 8 | 16, 0, nullptr, nullptr, nullptr,
                                  nullptr, &result),
              0);
    EXPECT_FLOAT_EQ(engineHost->ProductionOverlayOpacityForTesting(), 1.0f);
    EXPECT_FLOAT_EQ(engineHost->ProductionOverlayTintGForTesting(), 1.0f);
    EXPECT_FLOAT_EQ(engineHost->ProductionOverlayMarkerScaleForTesting(), 1.0f);

    // Fly speed: range-checked at the boundary, then applied to the camera on
    // the next frame and readable back from the host.
    float outOfRangeSpeed = 0.0f;
    EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_FLY_SPEED, 0, 0,
                                  nullptr, nullptr, nullptr, &outOfRangeSpeed,
                                  &result),
              -1);
    float flySpeedIn = 0.75f;
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_FLY_SPEED, 0, 0,
                                  nullptr, nullptr, nullptr, &flySpeedIn,
                                  &result),
              0);
    {
        float flySpeedOut = 0.0f;
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_FLY_SPEED, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&flySpeedOut),
                                   static_cast<int32_t>(sizeof(flySpeedOut)),
                                   &result),
                  0);
        EXPECT_FLOAT_EQ(flySpeedOut, 0.75f);
    }

    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    {
        float applied = 0.0f;
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_FLY_SPEED, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&applied),
                                   static_cast<int32_t>(sizeof(applied)),
                                   &result),
                  0);
        EXPECT_FLOAT_EQ(applied, 0.75f);
    }

    // Draw calls come from the renderer counter of the last frame; the mesh
    // scene must have submitted at least one call.
    {
        uint32_t drawCalls = 0;
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_DRAW_CALLS, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&drawCalls),
                                   static_cast<int32_t>(sizeof(drawCalls)),
                                   &result),
                  0);
        EXPECT_GT(drawCalls, 0u);
        // Non-destructive: a second read must return the same count.
        uint32_t again = 0;
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_DRAW_CALLS, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&again),
                                   static_cast<int32_t>(sizeof(again)),
                                   &result),
                  0);
        EXPECT_EQ(again, drawCalls);
    }

    // The embedded headless Application must resolve the host-owned render
    // context so the draw-call budget and stats sinks apply in EngineHost.
    EXPECT_TRUE(engineHost->ProductionRenderContextBoundForTesting());
    engineHost->SetDrawCallLimitForTesting(1);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    {
        uint32_t limitedDrawCalls = 0;
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_DRAW_CALLS, 0,
                                   nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&limitedDrawCalls),
                                   static_cast<int32_t>(sizeof(limitedDrawCalls)),
                                   &result),
                  0);
        EXPECT_LE(limitedDrawCalls, 1u);
    }
    engineHost->SetDrawCallLimitForTesting(0);

    // -- E2.3 IBL actually changes the shaded result ----------------------
    // Compare the same frame with baked IBL and with the honest single-ambient
    // fallback. A no-op binding would render identically. Baked probes from
    // the v1.50 section legitimately own the ambient term at full weight, so
    // disable them for this comparison and restore them afterwards.
    for (int32_t probeIndex = 1; probeIndex <= 2; ++probeIndex) {
        uint64_t probeId = 0;
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_ENTITY_SCENE_ID,
                                   probeIndex, nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&probeId),
                                   static_cast<int32_t>(sizeof(probeId)),
                                   &result),
                  0);
        const std::string request =
            std::to_string(probeId) + ";LightProbe;enabled";
        ASSERT_EQ(EngineHost_Dispatch(
                      host, ENGINE_HOST_OP_SET_COMPONENT_PROPERTY_BY_ID, 0, 0,
                      request.c_str(), "false", nullptr, nullptr, &result),
                  0);
    }
    EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEW_MODE, 0, 0,
                                  nullptr, nullptr, nullptr, nullptr, &result),
              0);
    engineHost->SetProductionIBLEnabledForTesting(true);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    EXPECT_TRUE(engineHost->ProductionIBLActiveForTesting());
    std::vector<uint8_t> iblOnPixels;
    ASSERT_GT(engineHost->ReadPresentationPixels(iblOnPixels), 0);

    engineHost->SetProductionIBLEnabledForTesting(false);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    EXPECT_FALSE(engineHost->ProductionIBLActiveForTesting());
    std::vector<uint8_t> iblOffPixels;
    ASSERT_GT(engineHost->ReadPresentationPixels(iblOffPixels), 0);

    ASSERT_EQ(iblOnPixels.size(), iblOffPixels.size());
    int iblDiffering = 0;
    int iblMaxDelta = 0;
    for (size_t i = 0; i + 3 < iblOnPixels.size(); i += 4) {
        const int delta = std::abs(static_cast<int>(iblOnPixels[i]) -
                                   static_cast<int>(iblOffPixels[i]));
        if (delta > 0) ++iblDiffering;
        if (delta > iblMaxDelta) iblMaxDelta = delta;
    }
    EXPECT_GT(iblDiffering, 0);
    EXPECT_GE(iblMaxDelta, 3);

    // Restore IBL and the default mode before shutdown.
    for (int32_t probeIndex = 1; probeIndex <= 2; ++probeIndex) {
        uint64_t probeId = 0;
        ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_ENTITY_SCENE_ID,
                                   probeIndex, nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&probeId),
                                   static_cast<int32_t>(sizeof(probeId)),
                                   &result),
                  0);
        const std::string request =
            std::to_string(probeId) + ";LightProbe;enabled";
        ASSERT_EQ(EngineHost_Dispatch(
                      host, ENGINE_HOST_OP_SET_COMPONENT_PROPERTY_BY_ID, 0, 0,
                      request.c_str(), "true", nullptr, nullptr, &result),
                  0);
    }
    engineHost->SetProductionIBLEnabledForTesting(true);
    EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEW_MODE, 0, 0,
                                  nullptr, nullptr, nullptr, nullptr, &result),
              0);

        // -- v1.60 mesh vertex positions -----------------------------------
        {
            EXPECT_EQ(EngineHost_Dispatch(
                          host, ENGINE_HOST_OP_SET_MESH_VERTEX_POSITIONS, 0, 0,
                          "not json", nullptr, nullptr, nullptr, &result),
                      -1);
            EXPECT_EQ(EngineHost_Dispatch(
                          host, ENGINE_HOST_OP_SET_MESH_VERTEX_POSITIONS, 0, 0,
                          "{\"entity\":999999999,\"moves\":[[0,9,9,9]]}",
                          nullptr, nullptr, nullptr, &result),
                      -1);
            if (Engine::Scene* scene =
                    engineHost->PresentationSceneForTesting()) {
                for (auto* object : scene->GetAllEntities()) {
                    if (!object || object->GetSceneEntityId() == 0)
                        continue;
                    const std::string payload =
                        "{\"entity\":" +
                        std::to_string(object->GetSceneEntityId()) +
                        ",\"moves\":[[0,9,9,9],[99,0,0,0]]}";
                    EXPECT_EQ(EngineHost_Dispatch(
                                  host,
                                  ENGINE_HOST_OP_SET_MESH_VERTEX_POSITIONS,
                                  0, 0, payload.c_str(), nullptr, nullptr,
                                  nullptr, &result),
                              -1)
                        << "out-of-range index must reject all-or-nothing";
                    const std::string payloadOk =
                        "{\"entity\":" +
                        std::to_string(object->GetSceneEntityId()) +
                        ",\"moves\":[[0,9,9,9]]}";
                    EXPECT_EQ(EngineHost_Dispatch(
                                  host,
                                  ENGINE_HOST_OP_SET_MESH_VERTEX_POSITIONS,
                                  0, 0, payloadOk.c_str(), nullptr, nullptr,
                                  nullptr, &result),
                              0);
                    const std::string entityOnly =
                        "{\"entity\":" +
                        std::to_string(object->GetSceneEntityId());
                    EXPECT_EQ(EngineHost_Dispatch(
                                  host, ENGINE_HOST_OP_DELETE_MESH_FACES, 0, 0,
                                  (entityOnly + ",\"faces\":[99]}").c_str(),
                                  nullptr, nullptr, nullptr, &result),
                              -1);
                    EXPECT_EQ(EngineHost_Dispatch(
                                  host, ENGINE_HOST_OP_EXTRUDE_MESH_FACES, 0,
                                  0,
                                  (entityOnly +
                                   ",\"faces\":[0],\"offset\":[0,0,1]}")
                                      .c_str(),
                                  nullptr, nullptr, nullptr, &result),
                              0);
                    EXPECT_EQ(EngineHost_Dispatch(
                                  host, ENGINE_HOST_OP_DELETE_MESH_FACES, 0, 0,
                                  (entityOnly + ",\"faces\":[0]}").c_str(),
                                  nullptr, nullptr, nullptr, &result),
                              0);
                    EXPECT_EQ(EngineHost_Dispatch(
                                  host, ENGINE_HOST_OP_DELETE_MESH_VERTICES,
                                  0, 0,
                                  (entityOnly + ",\"vertices\":[0]}").c_str(),
                                  nullptr, nullptr, nullptr, &result),
                              0);
                    // v1.62 op 125: write the edited mesh back to its asset.
                    EXPECT_EQ(EngineHost_Dispatch(
                                  host, ENGINE_HOST_OP_SAVE_MESH_ASSET, 0, 0,
                                  "not-a-number", nullptr, nullptr, nullptr,
                                  &result),
                              -1);
                    EXPECT_EQ(EngineHost_Dispatch(
                                  host, ENGINE_HOST_OP_SAVE_MESH_ASSET, 0, 0,
                                  "999999999", nullptr, nullptr, nullptr,
                                  &result),
                              -1);
                    EXPECT_EQ(EngineHost_Dispatch(
                                  host, ENGINE_HOST_OP_SAVE_MESH_ASSET, 0, 0,
                                  std::to_string(object->GetSceneEntityId())
                                      .c_str(),
                                  nullptr, nullptr, nullptr, &result),
                              0);
                    {
                        std::ifstream saved(root / meshPath,
                                            std::ios::binary);
                        const std::string savedBytes(
                            (std::istreambuf_iterator<char>(saved)),
                            std::istreambuf_iterator<char>());
                        // Vertex 0 was moved to (9,9,9), then extruded by
                        // (0,0,1): the surviving cap copy sits at (9,9,10).
                        EXPECT_NE(savedBytes.find("9.0"), std::string::npos)
                            << "saved asset must carry the edited positions";
                        EXPECT_NE(savedBytes.find("\"formatVersion\":1"),
                                  std::string::npos)
                            << "unskinned edited asset stays a v1 mesh";
                    }
                    // v1.63 op 126: whole-geometry replace (undo restore).
                    const std::string replaceBad =
                        entityOnly +
                        ",\"positions\":[[0,0,0],[1,0,0]]"
                        ",\"normals\":[[0,0,1],[0,0,1]]"
                        ",\"uvs\":[[0,0],[1,0]],\"indices\":[0,1,99]}";
                    EXPECT_EQ(EngineHost_Dispatch(
                                  host, ENGINE_HOST_OP_REPLACE_MESH_GEOMETRY,
                                  0, 0, replaceBad.c_str(), nullptr, nullptr,
                                  nullptr, &result),
                              -1);
                    const std::string replaceOk =
                        entityOnly +
                        ",\"positions\":[[0,0,0],[1,0,0],[1,1,0]]"
                        ",\"normals\":[[0,0,1],[0,0,1],[0,0,1]]"
                        ",\"uvs\":[[0,0],[1,0],[1,1]],\"indices\":[0,1,2]}";
                    EXPECT_EQ(EngineHost_Dispatch(
                                  host, ENGINE_HOST_OP_REPLACE_MESH_GEOMETRY,
                                  0, 0, replaceOk.c_str(), nullptr, nullptr,
                                  nullptr, &result),
                              0);
                    EXPECT_EQ(EngineHost_Dispatch(
                                  host, ENGINE_HOST_OP_SAVE_MESH_ASSET, 0, 0,
                                  std::to_string(object->GetSceneEntityId())
                                      .c_str(),
                                  nullptr, nullptr, nullptr, &result),
                              0);
                    // v1.64 op 127: split edge (0,1) at its midpoint.
                    EXPECT_EQ(EngineHost_Dispatch(
                                  host, ENGINE_HOST_OP_SPLIT_MESH_EDGES, 0, 0,
                                  (entityOnly + ",\"edges\":[[0,99]]}").c_str(),
                                  nullptr, nullptr, nullptr, &result),
                              -1);
                    EXPECT_EQ(EngineHost_Dispatch(
                                  host, ENGINE_HOST_OP_SPLIT_MESH_EDGES, 0, 0,
                                  (entityOnly + ",\"edges\":[[0,1]]}").c_str(),
                                  nullptr, nullptr, nullptr, &result),
                              0);
                    EXPECT_EQ(EngineHost_Dispatch(
                                  host, ENGINE_HOST_OP_SAVE_MESH_ASSET, 0, 0,
                                  std::to_string(object->GetSceneEntityId())
                                      .c_str(),
                                  nullptr, nullptr, nullptr, &result),
                              0);
                    break;
                }
            }
        }

    ASSERT_EQ(EngineHost_Shutdown(host, &result), 0);
    EngineHost_Destroy(host);
    if (!std::getenv("VP3_KEEP_FIXTURE")) {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
}

TEST(EditorSessionMeshPersistenceTest, SaveProjectColdReopenRestoresMeshGuid) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    const auto stamp =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() /
                          ("gd_g4_session_" + std::to_string(stamp));
    fs::create_directories(root / "assets");
    const std::string manifest =
        R"({"version":1,"assets":[]})";
    const std::string scene =
        R"({"format":"engine.scene","version":1,"entities":[]})";
    {
        std::ofstream m(root / "assets" / "manifest.json",
                        std::ios::binary | std::ios::trunc);
        m.write(manifest.data(), static_cast<std::streamsize>(manifest.size()));
        std::ofstream s(root / "assets" / "Main.scene",
                        std::ios::binary | std::ios::trunc);
        s.write(scene.data(), static_cast<std::streamsize>(scene.size()));
    }
    const ResourceGUID guid =
        ResourceGUID::FromHex("00112233445566778899aabbccddeeff");

    EditorSessionHandle session = EditorSession_Create();
    ASSERT_NE(session, nullptr);
    ASSERT_EQ(EditorSession_OpenProjectRooted(session, root.string().c_str(),
                                              "assets/manifest.json",
                                              "assets/Main.scene"),
              1);
    auto* native = static_cast<editor_bridge::EditorSession*>(session);
    ASSERT_NE(native->GetEditScene(), nullptr);
    {
        auto object = std::make_shared<GameObject>("SavedMesh");
        auto* mc = object->AddComponent<MeshComponent>();
        mc->SetMeshGuid(guid);
        native->GetEditScene()->AddObject(object);
    }
    ASSERT_EQ(EditorSession_SaveProject(session), 1);
    EditorSession_Destroy(session);

    session = EditorSession_Create();
    ASSERT_NE(session, nullptr);
    ASSERT_EQ(EditorSession_OpenProjectRooted(session, root.string().c_str(),
                                              "assets/manifest.json",
                                              "assets/Main.scene"),
              1);
    native = static_cast<editor_bridge::EditorSession*>(session);
    ASSERT_NE(native->GetEditScene(), nullptr);
    ASSERT_EQ(native->GetEditScene()->GetObjects().size(), 1u);
    auto* restored =
        native->GetEditScene()->GetObjects()[0]->GetComponent<MeshComponent>();
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(restored->GetMeshGuid(), guid);
    EXPECT_EQ(restored->GetRuntimeStatus(), MeshRuntimeStatus::NotRequested);
    EditorSession_Destroy(session);
    if (!std::getenv("VP3_KEEP_FIXTURE")) {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
}

TEST(EngineHostMeshRuntimeTest, Production3DObjectIdPickHitsMesh) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);

    const auto stamp =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() /
                          ("vp3_mesh_pick_" + std::to_string(stamp));
    fs::create_directories(root / "assets");
    std::printf("[VP3-FIXTURE] %s\n", root.string().c_str());
    ProjectRoot project;
    PathError pathError = PathError::None;
    std::string pathDiagnostic;
    ASSERT_TRUE(ProjectRoot::Create(root.string(), &project, &pathError,
                                    &pathDiagnostic))
        << pathDiagnostic;

    const std::string meshPath = "assets/vp3_tri.89abcdef.mesh";
    {
        std::ofstream f(root / meshPath, std::ios::binary | std::ios::trunc);
        const std::string bytes = MeshJson();
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    ContentRegistry registry;
    const ResourceGUID guid = registry.Import(meshPath, AssetType::Mesh);
    const std::string manifestJson = registry.SerializeManifest();
    const std::string sceneJson =
        R"({"format":"engine.scene","version":1,"entities":[{"name":"PickMesh","position":[0,0,0],"components":[{"type":"Mesh","data":{"meshGuid":")" +
        guid.ToHex() + R"("}}]}]})";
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

    struct RegionFetch {
        RegionPickResultHeader header{};
        std::vector<uint64_t> ids;
        bool ok = false;
    };
    auto regionPickAt = [](EngineHostHandle host, float x0, float y0,
                           float x1, float y1, RegionFetch& out) {
        RuntimeResult result{};
        float rect[4] = {x0, y0, x1, y1};
        if (EngineHost_Dispatch(host, ENGINE_HOST_OP_PICK,
                                ENGINE_HOST_PICK_ARG_REGION, 0,
                                nullptr, nullptr, nullptr, rect, &result) <= 0)
            return false;
        if (EngineHost_PumpOneFrame(host, 0.016f, &result) != 0) return false;
        std::vector<uint8_t> headerBuffer(ENGINE_HOST_REGION_PICK_HEADER_BYTES, 0xCD);
        if (EngineHost_Fetch(host, ENGINE_HOST_OP_FETCH_VIEWPORT_REGION_PICK_RESULT,
                             0, nullptr, nullptr, nullptr, headerBuffer.data(),
                             static_cast<int32_t>(headerBuffer.size()), &result) < 0)
            return false;
        std::memcpy(&out.header, headerBuffer.data(), sizeof(out.header));
        out.ids.clear();
        if (out.header.total_count == 0) {
            out.ok = true;
            return true;
        }
        std::vector<uint8_t> packetBuffer(
            ENGINE_HOST_REGION_PICK_PACKET_BYTES(out.header.total_count), 0xCD);
        if (EngineHost_Fetch(host, ENGINE_HOST_OP_FETCH_VIEWPORT_REGION_PICK_RESULT,
                             0, nullptr, nullptr, nullptr, packetBuffer.data(),
                             static_cast<int32_t>(packetBuffer.size()), &result) < 0)
            return false;
        RegionPickResultHeader header{};
        std::memcpy(&header, packetBuffer.data(), sizeof(header));
        if (header.written_count != header.total_count) return false;
        const uint8_t* ids = packetBuffer.data() + ENGINE_HOST_REGION_PICK_HEADER_BYTES;
        for (uint32_t i = 0; i < header.total_count; ++i) {
            RegionPickEntity entity{};
            std::memcpy(&entity, ids + i * sizeof(RegionPickEntity), sizeof(entity));
            out.ids.push_back(entity.entity_id);
        }
        out.header = header;
        out.ok = true;
        return true;
    };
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
        camera.position_x = 0.3f;
        camera.position_y = 0.3f;
        camera.position_z = 2.0f;
        camera.focus_x = 0.3f;
        camera.focus_y = 0.3f;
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

        float xy[2] = {399.0f, 299.0f};
        ASSERT_GT(EngineHost_Dispatch(host, ENGINE_HOST_OP_PICK, 0, 0,
                                      nullptr, nullptr, nullptr, xy, &result), 0);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        auto* hitHostImpl = static_cast<editor_bridge::EngineHost*>(host);
        EXPECT_TRUE(hitHostImpl->LastPickCpuCandidateForTest());
        EXPECT_GT(hitHostImpl->LastPick3DObjectCountForTest(), 0u);

        std::vector<uint8_t> packet(ENGINE_HOST_PICK_RESULT_PACKET_BYTES, 0xCD);
        auto fetch = RuntimeResult{};
        ASSERT_GE(EngineHost_Fetch(host, ENGINE_HOST_OP_PICK, 0, nullptr, nullptr,
                                   nullptr, packet.data(),
                                   static_cast<int32_t>(packet.size()), &fetch), 0);
        PickResultPacket decoded{};
        std::memcpy(&decoded, packet.data(), sizeof(decoded));
        EXPECT_EQ(decoded.status, ENGINE_HOST_PICK_HIT)
            << "renderer=" << (useRenderGraph ? "RenderGraph" : "Direct");
        EXPECT_GE(decoded.entity_id, 1u)
            << "renderer=" << (useRenderGraph ? "RenderGraph" : "Direct");
        EXPECT_NE(decoded.entity_index, ENGINE_HOST_PICK_INDEX_NONE)
            << "renderer=" << (useRenderGraph ? "RenderGraph" : "Direct");

        EditorCameraState missCamera = camera;
        missCamera.focus_x = 100.0f;
        missCamera.focus_y = 100.0f;
        missCamera.focus_z = 0.0f;
        ASSERT_EQ(EngineHost_SetEditorCameraState(host, &missCamera), 0);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        ASSERT_GT(EngineHost_Dispatch(host, ENGINE_HOST_OP_PICK, 0, 0,
                                      nullptr, nullptr, nullptr, xy, &result), 0);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        auto* hostImpl = static_cast<editor_bridge::EngineHost*>(host);
        EXPECT_FALSE(hostImpl->LastPickCpuCandidateForTest());
        EXPECT_EQ(hostImpl->LastPick3DObjectCountForTest(), 0u);
        auto missFetch = RuntimeResult{};
        ASSERT_GE(EngineHost_Fetch(host, ENGINE_HOST_OP_PICK, 0, nullptr, nullptr,
                                   nullptr, packet.data(),
                                   static_cast<int32_t>(packet.size()),
                                   &missFetch), 0);
        std::memcpy(&decoded, packet.data(), sizeof(decoded));
        EXPECT_EQ(decoded.status, ENGINE_HOST_PICK_NO_HIT)
            << "CPU broadphase must reject a ray that does not intersect the mesh";

        EngineHost_SetProductionUseRenderGraph(host, 0);
        EngineHost_Destroy(host);
    }

    if (!std::getenv("VP3_KEEP_FIXTURE")) {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
}

TEST(EngineHostMeshRuntimeTest, Production3DQuadLayoutUsesPerPaneCameras) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);

    const auto stamp =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() /
                          ("vp3_quad_" + std::to_string(stamp));
    fs::create_directories(root / "assets");
    ProjectRoot project;
    PathError pathError = PathError::None;
    std::string pathDiagnostic;
    ASSERT_TRUE(ProjectRoot::Create(root.string(), &project, &pathError,
                                    &pathDiagnostic))
        << pathDiagnostic;

    const std::string meshPath = "assets/vp3_quad.89abcdef.mesh";
    {
        std::ofstream f(root / meshPath, std::ios::binary | std::ios::trunc);
        const std::string bytes = MeshJson();
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    ContentRegistry registry;
    const ResourceGUID guid = registry.Import(meshPath, AssetType::Mesh);
    const std::string manifestJson = registry.SerializeManifest();
    const std::string sceneJson =
        R"({"format":"engine.scene","version":1,"entities":[{"name":"QuadMesh","position":[0,0,0],"components":[{"type":"Mesh","data":{"meshGuid":")" +
        guid.ToHex() + R"("}}]}]})";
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

    RuntimeResult result{};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, root.string().c_str(),
                                           "assets/manifest.json",
                                           "assets/Main.scene", &result), 0);

    EditorCameraState live{};
    live.struct_size = sizeof(EditorCameraState);
    live.projection = 0;
    live.position_x = 0.3f;
    live.position_y = 0.3f;
    live.position_z = 2.0f;
    live.focus_x = 0.3f;
    live.focus_y = 0.3f;
    live.focus_z = 0.0f;
    live.yaw = -90.0f;
    live.pitch = 0.0f;
    live.distance = 2.0f;
    live.field_of_view = 60.0f;
    live.orthographic_size = 2.0f;
    live.near_plane = 0.1f;
    live.far_plane = 100.0f;
    ASSERT_EQ(EngineHost_SetEditorCameraState(host, &live), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    // Layout validation: bad values are rejected, not clamped.
    int32_t layout = -1;
    int32_t active = -1;
    ASSERT_EQ(EngineHost_GetViewportLayout(host, &layout, &active), 0);
    EXPECT_EQ(layout, ENGINE_HOST_VIEWPORT_LAYOUT_SINGLE);
    EXPECT_EQ(active, 1);
    EXPECT_EQ(EngineHost_SetViewportLayout(host, 7, 1), -1);
    EXPECT_EQ(EngineHost_SetViewportLayout(host, ENGINE_HOST_VIEWPORT_LAYOUT_QUAD,
                                           0), -1);
    EXPECT_EQ(EngineHost_SetViewportLayout(host, ENGINE_HOST_VIEWPORT_LAYOUT_QUAD,
                                           1), 0);

    // Pane 2 and 4 copy the live framing (the XY-plane triangle is visible from
    // that axis); pane 3 targets a far-away focus so it must render no mesh.
    EditorCameraState paneSee = live;
    EditorCameraState paneMiss = live;
    paneMiss.focus_x = 100.0f;
    paneMiss.focus_y = 100.0f;
    paneMiss.focus_z = 0.0f;
    paneMiss.projection = 1;
    paneMiss.orthographic_size = 2.0f;
    ASSERT_EQ(EngineHost_SetViewportCameraState(host, 2, &paneSee), 0);
    ASSERT_EQ(EngineHost_SetViewportCameraState(host, 3, &paneMiss), 0);
    ASSERT_EQ(EngineHost_SetViewportCameraState(host, 4, &paneSee), 0);

    // The Object-ID attachment is only populated on frames that carry a pick
    // request, so drive one point pick in pane 1 and drain its result. The
    // rendered frame then holds per-pane IDs for the readback below.
    float pickXy[2] = {200.0f, 150.0f};
    ASSERT_GT(EngineHost_Dispatch(host, ENGINE_HOST_OP_PICK, 0, 0, nullptr,
                                  nullptr, nullptr, pickXy, &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    std::vector<uint8_t> pickPacket(ENGINE_HOST_PICK_RESULT_PACKET_BYTES, 0xCD);
    RuntimeResult pickFetch{};
    ASSERT_GE(EngineHost_Fetch(host, ENGINE_HOST_OP_PICK, 0, nullptr, nullptr,
                               nullptr, pickPacket.data(),
                               static_cast<int32_t>(pickPacket.size()),
                               &pickFetch), 0);

    EditorCameraState slotState{};
    slotState.struct_size = sizeof(EditorCameraState);
    ASSERT_EQ(EngineHost_GetViewportCameraState(host, 2, &slotState), 0);
    EXPECT_FLOAT_EQ(slotState.focus_x, 0.3f);
    EXPECT_FLOAT_EQ(slotState.focus_y, 0.3f);
    ASSERT_EQ(EngineHost_GetViewportCameraState(host, 1, &slotState), 0);
    EXPECT_FLOAT_EQ(slotState.focus_x, 0.3f)
        << "slot 1 must stay aliased to the live editor camera";

    auto* impl = static_cast<editor_bridge::EngineHost*>(host);
    std::vector<int32_t> ids;
    ASSERT_GT(impl->ReadPresentationPickIdsForTest(ids), 0);
    const int32_t width = impl->PresentationTargetWidth();
    const int32_t height = impl->PresentationTargetHeight();
    ASSERT_GT(width, 2);
    ASSERT_GT(height, 2);
    ASSERT_EQ(static_cast<int32_t>(ids.size()), width * height);

    auto paneHasObjectId = [&](int32_t slot) {
        int32_t px = 0;
        int32_t py = 0;
        int32_t pw = 0;
        int32_t ph = 0;
        impl->ViewportPaneRectForTest(slot, &px, &py, &pw, &ph);
        if (pw <= 0 || ph <= 0) return false;
        // Presentation readback is bottom-up; convert the canonical pane.
        const int32_t glY0 = height - (py + ph);
        for (int32_t y = glY0 + 1; y + 1 < glY0 + ph; ++y) {
            for (int32_t x = px + 1; x + 1 < px + pw; ++x) {
                const size_t offset =
                    static_cast<size_t>(y) * width + static_cast<size_t>(x);
                // The Object-ID attachment clears to the -1 no-hit sentinel;
                // real entities always carry a positive id.
                if (ids[offset] > 0) return true;
            }
        }
        return false;
    };

    EXPECT_TRUE(paneHasObjectId(1))
        << "top-left pane must render the live camera";
    EXPECT_TRUE(paneHasObjectId(2))
        << "top-right pane must use the slot-2 camera";
    EXPECT_FALSE(paneHasObjectId(3))
        << "bottom-left pane must use the far-away slot-3 camera";
    EXPECT_TRUE(paneHasObjectId(4))
        << "bottom-right pane must use the slot-4 camera";

    // v1.34 CPU pick/snap detail must follow the pane camera and its NDC box,
    // not the live frame. Pane 1 sees the mesh at its centre; pane 3's far-away
    // camera must report no hit even though the full-frame NDC centre would.
    ViewportPickDetailV1 detail{};
    detail.struct_size = sizeof(detail);
    ASSERT_EQ(EngineHost_GetViewportPickDetail(
                  host, static_cast<float>(width) / 4.0f,
                  static_cast<float>(height) / 4.0f, &detail), 0);
    EXPECT_EQ(detail.valid, 1u) << "pane 1 detail must hit the mesh";
    ViewportPickDetailV1 miss{};
    miss.struct_size = sizeof(miss);
    ASSERT_EQ(EngineHost_GetViewportPickDetail(
                  host, static_cast<float>(width) / 4.0f,
                  static_cast<float>(height) * 3.0f / 4.0f, &miss), 0);
    EXPECT_EQ(miss.valid, 0u)
        << "pane 3 detail must use the far-away slot-3 camera";

    // v1.34: quad no longer forces the Direct renderer. Enable the RenderGraph
    // path and verify the per-pane viewport still produces per-pane Object-ID.
    EngineHost_SetProductionUseRenderGraph(host, 1);
    float rgPickXy[2] = {200.0f, 150.0f};
    ASSERT_GT(EngineHost_Dispatch(host, ENGINE_HOST_OP_PICK, 0, 0, nullptr,
                                  nullptr, nullptr, rgPickXy, &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    RuntimeResult rgPickFetch{};
    ASSERT_GE(EngineHost_Fetch(host, ENGINE_HOST_OP_PICK, 0, nullptr, nullptr,
                               nullptr, pickPacket.data(),
                               static_cast<int32_t>(pickPacket.size()),
                               &rgPickFetch), 0);
    EXPECT_TRUE(impl->LastProductionUsedRenderGraphForTesting())
        << "quad must keep RenderGraph when it is explicitly enabled";
    ids.clear();
    ASSERT_GT(impl->ReadPresentationPickIdsForTest(ids), 0);
    EXPECT_TRUE(paneHasObjectId(2))
        << "RenderGraph quad must still render the slot-2 pane";
    EXPECT_FALSE(paneHasObjectId(3))
        << "RenderGraph quad must keep pane 3's far-away camera";

    // v1.34: the projection fetch takes the pane slot as arg0 so the managed
    // gizmo/marquee uses the same per-pane matrix as the render pass. Slot 3
    // (far-away camera) must differ from slot 1; single layout must fall back
    // to the live matrix for every slot.
    float slot1Vp[16] = {};
    float slot3Vp[16] = {};
    const int32_t vpBytes = static_cast<int32_t>(sizeof(float) * 16);
    ASSERT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_EDITOR_VIEW_PROJECTION, 1,
                               nullptr, nullptr, nullptr,
                               reinterpret_cast<uint8_t*>(slot1Vp), vpBytes,
                               &result), vpBytes);
    ASSERT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_EDITOR_VIEW_PROJECTION, 3,
                               nullptr, nullptr, nullptr,
                               reinterpret_cast<uint8_t*>(slot3Vp), vpBytes,
                               &result), vpBytes);
    bool projectionDiffers = false;
    for (int i = 0; i < 16; ++i) {
        if (slot1Vp[i] != slot3Vp[i]) projectionDiffers = true;
    }
    EXPECT_TRUE(projectionDiffers)
        << "slot 3 projection must come from the pane camera";

    // Active pane routing is presentation state and round-trips.
    ASSERT_EQ(EngineHost_SetViewportLayout(host, ENGINE_HOST_VIEWPORT_LAYOUT_QUAD,
                                           3), 0);
    ASSERT_EQ(EngineHost_GetViewportLayout(host, &layout, &active), 0);
    EXPECT_EQ(layout, ENGINE_HOST_VIEWPORT_LAYOUT_QUAD);
    EXPECT_EQ(active, 3);

    ASSERT_EQ(EngineHost_SetViewportLayout(host, ENGINE_HOST_VIEWPORT_LAYOUT_SINGLE,
                                           1), 0);
    ASSERT_EQ(EngineHost_GetViewportLayout(host, &layout, &active), 0);
    EXPECT_EQ(layout, ENGINE_HOST_VIEWPORT_LAYOUT_SINGLE);
    EXPECT_EQ(active, 1);

    // v1.35: asymmetric split is presentation state. Ratios outside 0.1..0.9
    // and non-finite values are rejected instead of clamped.
    float splitX = -1.0f;
    float splitY = -1.0f;
    ASSERT_EQ(EngineHost_GetViewportSplit(host, &splitX, &splitY), 0);
    EXPECT_FLOAT_EQ(splitX, 0.5f);
    EXPECT_FLOAT_EQ(splitY, 0.5f);
    EXPECT_EQ(EngineHost_SetViewportSplit(host, 0.09f, 0.5f), -1);
    EXPECT_EQ(EngineHost_SetViewportSplit(host, 0.5f, 0.91f), -1);
    EXPECT_EQ(EngineHost_SetViewportSplit(
                  host, std::numeric_limits<float>::quiet_NaN(), 0.5f), -1);
    ASSERT_EQ(EngineHost_SetViewportSplit(host, 0.25f, 0.75f), 0);
    ASSERT_EQ(EngineHost_GetViewportSplit(host, &splitX, &splitY), 0);
    EXPECT_FLOAT_EQ(splitX, 0.25f);
    EXPECT_FLOAT_EQ(splitY, 0.75f);

    ASSERT_EQ(EngineHost_SetViewportLayout(host, ENGINE_HOST_VIEWPORT_LAYOUT_QUAD,
                                           1), 0);
    const int32_t splitPixelX =
        std::max(1, static_cast<int32_t>(std::floor(width * 0.25f)));
    const int32_t splitPixelY =
        std::max(1, static_cast<int32_t>(std::floor(height * 0.75f)));
    int32_t rx = 0;
    int32_t ry = 0;
    int32_t rw = 0;
    int32_t rh = 0;
    impl->ViewportPaneRectForTest(1, &rx, &ry, &rw, &rh);
    EXPECT_EQ(rx, 0);
    EXPECT_EQ(ry, 0);
    EXPECT_EQ(rw, splitPixelX);
    EXPECT_EQ(rh, splitPixelY);
    impl->ViewportPaneRectForTest(2, &rx, &ry, &rw, &rh);
    EXPECT_EQ(rx, splitPixelX);
    EXPECT_EQ(ry, 0);
    EXPECT_EQ(rw, width - splitPixelX);
    EXPECT_EQ(rh, splitPixelY);
    impl->ViewportPaneRectForTest(3, &rx, &ry, &rw, &rh);
    EXPECT_EQ(rx, 0);
    EXPECT_EQ(ry, splitPixelY);
    EXPECT_EQ(rw, splitPixelX);
    EXPECT_EQ(rh, height - splitPixelY);
    impl->ViewportPaneRectForTest(4, &rx, &ry, &rw, &rh);
    EXPECT_EQ(rx, splitPixelX);
    EXPECT_EQ(ry, splitPixelY);
    EXPECT_EQ(rw, width - splitPixelX);
    EXPECT_EQ(rh, height - splitPixelY);

    // Hit testing must use the same split pixels as PaneRect; x=0.3w is
    // right-of-centre under a 0.25 split but left-of-centre under the
    // symmetric default.
    const float w = static_cast<float>(width);
    const float h = static_cast<float>(height);
    EXPECT_EQ(impl->ViewportPaneAtPointForTest(w * 0.2f, h * 0.1f), 1);
    EXPECT_EQ(impl->ViewportPaneAtPointForTest(w * 0.3f, h * 0.1f), 2);
    EXPECT_EQ(impl->ViewportPaneAtPointForTest(w * 0.2f, h * 0.8f), 3);
    EXPECT_EQ(impl->ViewportPaneAtPointForTest(w * 0.3f, h * 0.8f), 4);
    ASSERT_EQ(EngineHost_SetViewportSplit(host, 0.5f, 0.5f), 0);
    EXPECT_EQ(impl->ViewportPaneAtPointForTest(w * 0.3f, h * 0.1f), 1);

    // v1.40: two-pane layouts reuse the same layout exports. Columns uses
    // camera slots 1..2 and the vertical ratio; rows uses the horizontal
    // ratio. active_slot is rejected outside 1..2 instead of clamped.
    EXPECT_EQ(EngineHost_SetViewportLayout(
                  host, ENGINE_HOST_VIEWPORT_LAYOUT_COLUMNS, 3), -1);
    EXPECT_EQ(EngineHost_SetViewportLayout(
                  host, ENGINE_HOST_VIEWPORT_LAYOUT_ROWS, 0), -1);
    ASSERT_EQ(EngineHost_SetViewportLayout(
                  host, ENGINE_HOST_VIEWPORT_LAYOUT_COLUMNS, 1), 0);
    ASSERT_EQ(EngineHost_GetViewportLayout(host, &layout, &active), 0);
    EXPECT_EQ(layout, ENGINE_HOST_VIEWPORT_LAYOUT_COLUMNS);
    EXPECT_EQ(active, 1);
    const int32_t halfX = std::max(
        1, std::min(width - 1,
                    static_cast<int32_t>(std::floor(width * 0.5f))));
    impl->ViewportPaneRectForTest(1, &rx, &ry, &rw, &rh);
    EXPECT_EQ(rx, 0);
    EXPECT_EQ(ry, 0);
    EXPECT_EQ(rw, halfX);
    EXPECT_EQ(rh, height);
    impl->ViewportPaneRectForTest(2, &rx, &ry, &rw, &rh);
    EXPECT_EQ(rx, halfX);
    EXPECT_EQ(ry, 0);
    EXPECT_EQ(rw, width - halfX);
    EXPECT_EQ(rh, height);
    EXPECT_EQ(impl->ViewportPaneAtPointForTest(w * 0.2f, h * 0.1f), 1);
    EXPECT_EQ(impl->ViewportPaneAtPointForTest(w * 0.7f, h * 0.1f), 2);

    // Pane 2 must render through its own slot-2 camera, not the live frame
    // stretched across both columns. Slot 2 was seeded with the visible
    // framing above, so both panes carry Object-IDs.
    float columnPickXy[2] = {w * 0.75f, h * 0.5f};
    ASSERT_GT(EngineHost_Dispatch(host, ENGINE_HOST_OP_PICK, 0, 0, nullptr,
                                  nullptr, nullptr, columnPickXy, &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    RuntimeResult columnFetch{};
    ASSERT_GE(EngineHost_Fetch(host, ENGINE_HOST_OP_PICK, 0, nullptr, nullptr,
                               nullptr, pickPacket.data(),
                               static_cast<int32_t>(pickPacket.size()),
                               &columnFetch), 0);
    ids.clear();
    ASSERT_GT(impl->ReadPresentationPickIdsForTest(ids), 0);
    EXPECT_TRUE(paneHasObjectId(1))
        << "columns left pane must render the live camera";
    EXPECT_TRUE(paneHasObjectId(2))
        << "columns right pane must render the slot-2 camera";

    ASSERT_EQ(EngineHost_SetViewportLayout(
                  host, ENGINE_HOST_VIEWPORT_LAYOUT_ROWS, 2), 0);
    ASSERT_EQ(EngineHost_GetViewportLayout(host, &layout, &active), 0);
    EXPECT_EQ(layout, ENGINE_HOST_VIEWPORT_LAYOUT_ROWS);
    EXPECT_EQ(active, 2);
    const int32_t halfY = std::max(
        1, std::min(height - 1,
                    static_cast<int32_t>(std::floor(height * 0.5f))));
    impl->ViewportPaneRectForTest(1, &rx, &ry, &rw, &rh);
    EXPECT_EQ(rx, 0);
    EXPECT_EQ(ry, 0);
    EXPECT_EQ(rw, width);
    EXPECT_EQ(rh, halfY);
    impl->ViewportPaneRectForTest(2, &rx, &ry, &rw, &rh);
    EXPECT_EQ(rx, 0);
    EXPECT_EQ(ry, halfY);
    EXPECT_EQ(rw, width);
    EXPECT_EQ(rh, height - halfY);
    EXPECT_EQ(impl->ViewportPaneAtPointForTest(w * 0.5f, h * 0.2f), 1);
    EXPECT_EQ(impl->ViewportPaneAtPointForTest(w * 0.5f, h * 0.8f), 2);
    ASSERT_EQ(EngineHost_SetViewportLayout(
                  host, ENGINE_HOST_VIEWPORT_LAYOUT_SINGLE, 1), 0);

    EngineHost_Destroy(host);

    if (!std::getenv("VP3_KEEP_FIXTURE")) {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
}

TEST(EngineHostMeshRuntimeTest, Production3DObjectIdPickOverlapDirectAndRenderGraph) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    const auto stamp =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() /
                          ("vp3_overlap_" + std::to_string(stamp));
    fs::create_directories(root / "assets");
    ProjectRoot project;
    PathError pathError = PathError::None;
    std::string pathDiagnostic;
    ASSERT_TRUE(ProjectRoot::Create(root.string(), &project, &pathError,
                                    &pathDiagnostic))
        << pathDiagnostic;

    const std::string meshPath = "assets/vp3_overlap.89abcdef.mesh";
    {
        std::ofstream f(root / meshPath, std::ios::binary | std::ios::trunc);
        const std::string bytes = MeshJson();
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    ContentRegistry registry;
    const ResourceGUID guid = registry.Import(meshPath, AssetType::Mesh);
    const std::string manifestJson = registry.SerializeManifest();
    const std::string sceneJson =
        "{\"format\":\"engine.scene\",\"version\":1,\"entities\":[" +
        std::string("{\"id\":1,\"name\":\"FrontParent\",\"position\":[0,0,0],\"components\":[{\"type\":\"Mesh\",\"data\":{\"meshGuid\":\"") +
        guid.ToHex() + "\"}}]}," +
        "{\"id\":2,\"name\":\"BackChild\",\"parent\":1,\"position\":[0.5,0,-1],\"components\":[{\"type\":\"Mesh\",\"data\":{\"meshGuid\":\"" +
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

    auto pickAt = [](EngineHostHandle host, float x, float y,
                     PickResultPacket& packet) {
        RuntimeResult result{};
        float xy[2] = {x, y};
        if (EngineHost_Dispatch(host, ENGINE_HOST_OP_PICK, 0, 0,
                                nullptr, nullptr, nullptr, xy, &result) <= 0)
            return false;
        if (EngineHost_PumpOneFrame(host, 0.016f, &result) != 0) return false;
        std::vector<uint8_t> buffer(ENGINE_HOST_PICK_RESULT_PACKET_BYTES, 0xCD);
        if (EngineHost_Fetch(host, ENGINE_HOST_OP_PICK, 0, nullptr, nullptr,
                             nullptr, buffer.data(),
                             static_cast<int32_t>(buffer.size()), &result) < 0)
            return false;
        std::memcpy(&packet, buffer.data(), sizeof(packet));
        return true;
    };

    struct RegionFetch {
        RegionPickResultHeader header{};
        std::vector<uint64_t> ids;
        bool ok = false;
    };
    auto regionPickAt = [](EngineHostHandle host, float x0, float y0,
                           float x1, float y1, RegionFetch& out) {
        RuntimeResult result{};
        float rect[4] = {x0, y0, x1, y1};
        if (EngineHost_Dispatch(host, ENGINE_HOST_OP_PICK,
                                ENGINE_HOST_PICK_ARG_REGION, 0,
                                nullptr, nullptr, nullptr, rect, &result) <= 0)
            return false;
        if (EngineHost_PumpOneFrame(host, 0.016f, &result) != 0) return false;
        std::vector<uint8_t> headerBuffer(ENGINE_HOST_REGION_PICK_HEADER_BYTES, 0xCD);
        if (EngineHost_Fetch(host, ENGINE_HOST_OP_FETCH_VIEWPORT_REGION_PICK_RESULT,
                             0, nullptr, nullptr, nullptr, headerBuffer.data(),
                             static_cast<int32_t>(headerBuffer.size()), &result) < 0)
            return false;
        std::memcpy(&out.header, headerBuffer.data(), sizeof(out.header));
        out.ids.clear();
        if (out.header.total_count == 0) {
            out.ok = true;
            return true;
        }
        std::vector<uint8_t> packetBuffer(
            ENGINE_HOST_REGION_PICK_PACKET_BYTES(out.header.total_count), 0xCD);
        if (EngineHost_Fetch(host, ENGINE_HOST_OP_FETCH_VIEWPORT_REGION_PICK_RESULT,
                             0, nullptr, nullptr, nullptr, packetBuffer.data(),
                             static_cast<int32_t>(packetBuffer.size()), &result) < 0)
            return false;
        RegionPickResultHeader header{};
        std::memcpy(&header, packetBuffer.data(), sizeof(header));
        if (header.written_count != header.total_count) return false;
        const uint8_t* ids = packetBuffer.data() + ENGINE_HOST_REGION_PICK_HEADER_BYTES;
        for (uint32_t i = 0; i < header.total_count; ++i) {
            RegionPickEntity entity{};
            std::memcpy(&entity, ids + i * sizeof(RegionPickEntity), sizeof(entity));
            out.ids.push_back(entity.entity_id);
        }
        out.header = header;
        out.ok = true;
        return true;
    };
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
        camera.focus_x = 0.3f;
        camera.focus_y = 0.3f;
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

        const int32_t entityCount = EngineHost_Dispatch(host,
            ENGINE_HOST_OP_GET_ENTITY_COUNT, 0, 0, nullptr, nullptr, nullptr,
            nullptr, &result);
        EXPECT_EQ(entityCount, 2);
        auto sceneIdAt = [&](int32_t index) {
            uint64_t id = 0;
            RuntimeResult idResult{};
            if (EngineHost_Fetch(host, ENGINE_HOST_OP_GET_ENTITY_SCENE_ID, index,
                                 nullptr, nullptr, nullptr,
                                 reinterpret_cast<uint8_t*>(&id), sizeof(id),
                                 &idResult) < 0)
                return uint64_t{0};
            return id;
        };
        EditorCameraState appliedCamera{};
        appliedCamera.struct_size = sizeof(appliedCamera);
        EXPECT_EQ(EngineHost_GetEditorCameraState(host, &appliedCamera), 0);
        EXPECT_EQ(appliedCamera.focus_x, 0.3f);
        EXPECT_EQ(appliedCamera.focus_y, 0.3f);
        EXPECT_EQ(appliedCamera.distance, 2.0f);
        const uint64_t frontId = sceneIdAt(0);
        const uint64_t backId = sceneIdAt(1);
        ASSERT_NE(frontId, 0u);
        ASSERT_NE(backId, 0u);
        EXPECT_NE(frontId, backId);

        auto* impl = static_cast<editor_bridge::EngineHost*>(host);
        PickResultPacket warmup{};
        ASSERT_TRUE(pickAt(host, 400.0f, 300.0f, warmup));
        std::vector<int32_t> ids;
        ASSERT_GT(impl->ReadPresentationPickIdsForTest(ids), 0);
        const int32_t width = impl->PresentationTargetWidth();
        const int32_t height = impl->PresentationTargetHeight();
        ASSERT_GT(width, 0);
        ASSERT_GT(height, 0);
        ASSERT_EQ(static_cast<int32_t>(ids.size()), width * height);

        auto findPixel = [&](int32_t target, int32_t& px, int32_t& py) {
            for (int32_t y = 1; y + 1 < height; ++y)
                for (int32_t x = 1; x + 1 < width; ++x) {
                    const size_t o = static_cast<size_t>(y) * width + x;
                    if (ids[o] != target) continue;
                    if (ids[o - 1] == target && ids[o + 1] == target &&
                        ids[o - width] == target && ids[o + width] == target) {
                        px = x; py = y; return true;
                    }
                }
            for (int32_t y = 0; y < height; ++y)
                for (int32_t x = 0; x < width; ++x)
                    if (ids[static_cast<size_t>(y) * width + x] == target) {
                        px = x; py = y; return true;
                    }
            return false;
        };
        std::map<int32_t, int32_t> objectToEntityIndex;
        for (int32_t objectId : ids) {
            if (objectId < 1 || objectToEntityIndex.count(objectId)) continue;
            int32_t px = -1, py = -1;
            ASSERT_TRUE(findPixel(objectId, px, py));
            PickResultPacket packet{};
            ASSERT_TRUE(pickAt(host, static_cast<float>(px),
                               static_cast<float>(height - 1 - py), packet));
            ASSERT_EQ(packet.status, ENGINE_HOST_PICK_HIT);
            ASSERT_EQ(packet.entity_id, static_cast<uint32_t>(objectId));
            ASSERT_NE(packet.entity_index, ENGINE_HOST_PICK_INDEX_NONE);
            objectToEntityIndex[objectId] = static_cast<int32_t>(packet.entity_index);
        }
        ASSERT_EQ(objectToEntityIndex.size(), 2u);

        int32_t frontObjectId = -1, backObjectId = -1;
        for (const auto& kv : objectToEntityIndex) {
            if (kv.second == 0) frontObjectId = kv.first;
            else if (kv.second == 1) backObjectId = kv.first;
        }
        ASSERT_GE(frontObjectId, 1);
        ASSERT_GE(backObjectId, 1);
        EXPECT_TRUE(impl->LastPickCpuCandidateForTest());
        EXPECT_GT(impl->LastPick3DObjectCountForTest(), 0u);

        int32_t backMinX = width, backMaxX = -1, backMinY = height, backMaxY = -1;
        for (int32_t y = 0; y < height; ++y)
            for (int32_t x = 0; x < width; ++x)
                if (ids[static_cast<size_t>(y) * width + x] == backObjectId) {
                    backMinX = std::min(backMinX, x); backMaxX = std::max(backMaxX, x);
                    backMinY = std::min(backMinY, y); backMaxY = std::max(backMaxY, y);
                }
        int32_t overlapX = -1, overlapY = -1;
        for (int32_t y = backMinY; y <= backMaxY && overlapX < 0; ++y)
            for (int32_t x = backMinX; x <= backMaxX; ++x)
                if (ids[static_cast<size_t>(y) * width + x] == frontObjectId &&
                    ids[static_cast<size_t>(y) * width + x - 1] == frontObjectId &&
                    ids[static_cast<size_t>(y) * width + x + 1] == frontObjectId &&
                    ids[static_cast<size_t>(y - 1) * width + x] == frontObjectId &&
                    ids[static_cast<size_t>(y + 1) * width + x] == frontObjectId) {
                    overlapX = x; overlapY = y; break;
                }
        ASSERT_GE(overlapX, 0)
            << "fixture must contain an overlapping screen-region ID";

        PickResultPacket packet{};
        ASSERT_TRUE(pickAt(host, static_cast<float>(overlapX),
                           static_cast<float>(height - 1 - overlapY), packet));
        EXPECT_EQ(packet.status, ENGINE_HOST_PICK_HIT);
        EXPECT_EQ(packet.entity_id, static_cast<uint32_t>(frontObjectId))
            << "overlap must resolve the nearer front mesh";
        EXPECT_EQ(packet.entity_index, 0u);

        int32_t backX = -1, backY = -1;
        ASSERT_TRUE(findPixel(backObjectId, backX, backY));
        ASSERT_TRUE(pickAt(host, static_cast<float>(backX),
                           static_cast<float>(height - 1 - backY), packet));
        EXPECT_EQ(packet.status, ENGINE_HOST_PICK_HIT);
        EXPECT_EQ(packet.entity_id, static_cast<uint32_t>(backObjectId))
            << "back-only region must resolve the back mesh entity";
        EXPECT_EQ(packet.entity_index, 1u);
        EXPECT_GT(packet.frame_id, 0u);

        EXPECT_GT(packet.frame_id, 0u);

        RegionFetch whole{};
        ASSERT_TRUE(regionPickAt(host, 0.0f, 0.0f,
                                 static_cast<float>(width),
                                 static_cast<float>(height), whole));
        EXPECT_EQ(whole.header.status, ENGINE_HOST_REGION_PICK_COMPLETED);
        EXPECT_EQ(whole.header.total_count, 2u);
        EXPECT_EQ(whole.header.written_count, 2u);
        EXPECT_EQ(whole.ids.size(), 2u);
        std::vector<uint64_t> sortedRegionIds = whole.ids;
        std::sort(sortedRegionIds.begin(), sortedRegionIds.end());
        EXPECT_EQ(sortedRegionIds[0], std::min(frontId, backId));
        EXPECT_EQ(sortedRegionIds[1], std::max(frontId, backId));
        EXPECT_GT(whole.header.frame_id, 0u);
        EXPECT_EQ(whole.header.surface_generation,
                  impl->PresentationSurfaceGeneration());
        EXPECT_GT(whole.header.request_sequence, 0u);

        RegionFetch reverse{};
        ASSERT_TRUE(regionPickAt(host, static_cast<float>(width),
                                 static_cast<float>(height), 0.0f, 0.0f,
                                 reverse));
        EXPECT_EQ(reverse.header.total_count, 2u);
        EXPECT_EQ(reverse.ids.size(), 2u);

        RegionFetch overlap{};
        ASSERT_TRUE(regionPickAt(host, static_cast<float>(overlapX - 2),
                                 static_cast<float>(overlapY - 2),
                                 static_cast<float>(overlapX + 3),
                                 static_cast<float>(overlapY + 3), overlap));
        ASSERT_EQ(overlap.header.status, ENGINE_HOST_REGION_PICK_COMPLETED);
        ASSERT_EQ(overlap.ids.size(), 1u);
        EXPECT_EQ(overlap.ids[0], frontId)
            << "fully occluded back mesh must not be selected by AABB overlap";

        int32_t emptyX = -1, emptyY = -1;
        for (int32_t y = 0; y < height && emptyX < 0; ++y)
            for (int32_t x = 0; x < width; ++x)
                if (ids[static_cast<size_t>(y) * width + x] < 0) {
                    emptyX = x; emptyY = y; break;
                }
        ASSERT_GE(emptyX, 0);
        RegionFetch empty{};
        ASSERT_TRUE(regionPickAt(host, static_cast<float>(emptyX),
                                 static_cast<float>(emptyY),
                                 static_cast<float>(emptyX + 1),
                                 static_cast<float>(emptyY + 1), empty));
        EXPECT_EQ(empty.header.status, ENGINE_HOST_REGION_PICK_COMPLETED);
        EXPECT_EQ(empty.header.total_count, 0u);
        EXPECT_TRUE(empty.ids.empty());

        RuntimeResult regionAccepted{};
        float stageOne[4] = {0.0f, 0.0f, static_cast<float>(width),
                             static_cast<float>(height)};
        ASSERT_GT(EngineHost_Dispatch(host, ENGINE_HOST_OP_PICK,
                                      ENGINE_HOST_PICK_ARG_REGION, 0,
                                      nullptr, nullptr, nullptr, stageOne,
                                      &regionAccepted), 0);
        RuntimeResult regionPump{};
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &regionPump), 0);
        std::vector<uint8_t> headerOnly(ENGINE_HOST_REGION_PICK_HEADER_BYTES, 0xCD);
        RuntimeResult capacityQuery{};
        ASSERT_GE(EngineHost_Fetch(host, ENGINE_HOST_OP_FETCH_VIEWPORT_REGION_PICK_RESULT,
                                   0, nullptr, nullptr, nullptr, headerOnly.data(),
                                   static_cast<int32_t>(headerOnly.size()),
                                   &capacityQuery), 0);
        RegionPickResultHeader queried{};
        std::memcpy(&queried, headerOnly.data(), sizeof(queried));
        EXPECT_EQ(queried.total_count, 2u);
        EXPECT_EQ(queried.written_count, 0u)
            << "header-only fetch must not claim delivery or consume the result";
        RuntimeResult capacityRetry{};
        ASSERT_GE(EngineHost_Fetch(host, ENGINE_HOST_OP_FETCH_VIEWPORT_REGION_PICK_RESULT,
                                   0, nullptr, nullptr, nullptr, headerOnly.data(),
                                   static_cast<int32_t>(headerOnly.size()),
                                   &capacityRetry), 0);
        RegionPickResultHeader retried{};
        std::memcpy(&retried, headerOnly.data(), sizeof(retried));
        EXPECT_EQ(retried.written_count, 0u)
            << "the result must remain outstanding until complete delivery";
        std::vector<uint8_t> complete(ENGINE_HOST_REGION_PICK_PACKET_BYTES(2), 0xCD);
        RuntimeResult completeFetch{};
        ASSERT_GE(EngineHost_Fetch(host, ENGINE_HOST_OP_FETCH_VIEWPORT_REGION_PICK_RESULT,
                                   0, nullptr, nullptr, nullptr, complete.data(),
                                   static_cast<int32_t>(complete.size()),
                                   &completeFetch), 0);
        RuntimeResult thirdFetch{};
        EXPECT_LT(EngineHost_Fetch(host, ENGINE_HOST_OP_FETCH_VIEWPORT_REGION_PICK_RESULT,
                                   0, nullptr, nullptr, nullptr, complete.data(),
                                   static_cast<int32_t>(complete.size()),
                                   &thirdFetch), 0)
            << "a region result is consumed exactly once";

        RuntimeResult busyRegion{};
        float busyRect[4] = {0.0f, 0.0f, static_cast<float>(width),
                              static_cast<float>(height)};
        float pointXY[2] = {static_cast<float>(overlapX),
                            static_cast<float>(height - 1 - overlapY)};
        ASSERT_GT(EngineHost_Dispatch(host, ENGINE_HOST_OP_PICK,
                                      ENGINE_HOST_PICK_ARG_REGION, 0,
                                      nullptr, nullptr, nullptr, busyRect,
                                      &busyRegion), 0);
        RuntimeResult busyPoint{};
        EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_PICK, 0, 0,
                                      nullptr, nullptr, nullptr, pointXY,
                                      &busyPoint), -1);
        EXPECT_EQ(busyPoint.status, ENGINE_HOST_STATUS_PICK_BUSY)
            << "region and point picks share capacity=1";
        RuntimeResult busyPump{};
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &busyPump), 0);
        std::vector<uint8_t> busyHeader(ENGINE_HOST_REGION_PICK_HEADER_BYTES, 0xCD);
        RuntimeResult busyFetch{};
        ASSERT_GE(EngineHost_Fetch(host, ENGINE_HOST_OP_FETCH_VIEWPORT_REGION_PICK_RESULT,
                                   0, nullptr, nullptr, nullptr, busyHeader.data(),
                                   static_cast<int32_t>(busyHeader.size()),
                                   &busyFetch), 0);
        std::vector<uint8_t> busyComplete(ENGINE_HOST_REGION_PICK_PACKET_BYTES(2), 0xCD);
        RuntimeResult busyCompleteFetch{};
        ASSERT_GE(EngineHost_Fetch(host, ENGINE_HOST_OP_FETCH_VIEWPORT_REGION_PICK_RESULT,
                                   0, nullptr, nullptr, nullptr, busyComplete.data(),
                                   static_cast<int32_t>(busyComplete.size()),
                                   &busyCompleteFetch), 0);
        const auto viewportResult = impl->GetLastViewportResult();
        EXPECT_EQ(viewportResult.status,
                  editor_bridge::ViewportCompletionStatus::Completed);
        EXPECT_GT(viewportResult.request_sequence, 0u);
        EXPECT_EQ(viewportResult.surface_generation,
                  impl->PresentationSurfaceGeneration());

        RuntimeResult rapidResult{};
        float rapidA[2] = {static_cast<float>(overlapX),
                           static_cast<float>(height - 1 - overlapY)};
        const int64_t acceptedA = EngineHost_Dispatch(host, ENGINE_HOST_OP_PICK,
            0, 0, nullptr, nullptr, nullptr, rapidA, &rapidResult);
        ASSERT_GT(acceptedA, 0);
        EXPECT_EQ(rapidResult.status, ENGINE_HOST_STATUS_EDIT_ACCEPTED);

        RuntimeResult busyResult{};
        float rapidB[2] = {static_cast<float>(backX),
                           static_cast<float>(height - 1 - backY)};
        EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_PICK, 0, 0,
                                      nullptr, nullptr, nullptr, rapidB,
                                      &busyResult), -1);
        EXPECT_EQ(busyResult.status, ENGINE_HOST_STATUS_PICK_BUSY);

        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &rapidResult), 0);
        std::vector<uint8_t> rapidPacket(ENGINE_HOST_PICK_RESULT_PACKET_BYTES, 0xCD);
        auto rapidFetch = RuntimeResult{};
        ASSERT_GE(EngineHost_Fetch(host, ENGINE_HOST_OP_PICK, 0, nullptr, nullptr,
                                   nullptr, rapidPacket.data(),
                                   static_cast<int32_t>(rapidPacket.size()),
                                   &rapidFetch), 0);
        PickResultPacket rapidDecoded{};
        std::memcpy(&rapidDecoded, rapidPacket.data(), sizeof(rapidDecoded));
        EXPECT_EQ(rapidDecoded.request_id, static_cast<uint64_t>(acceptedA));
        EXPECT_EQ(rapidDecoded.entity_id, static_cast<uint32_t>(frontObjectId));
        EXPECT_EQ(rapidDecoded.entity_index, 0u);
        auto secondFetch = RuntimeResult{};
        EXPECT_LT(EngineHost_Fetch(host, ENGINE_HOST_OP_PICK, 0, nullptr, nullptr,
                                   nullptr, rapidPacket.data(),
                                   static_cast<int32_t>(rapidPacket.size()),
                                   &secondFetch), 0);

        ASSERT_TRUE(pickAt(host, static_cast<float>(backX),
                           static_cast<float>(height - 1 - backY), packet));
        EXPECT_EQ(packet.status, ENGINE_HOST_PICK_HIT);
        EXPECT_EQ(packet.entity_id, static_cast<uint32_t>(backObjectId));
        EXPECT_GT(packet.request_id, static_cast<uint64_t>(acceptedA));
        const std::string visibleRequest =
            std::to_string(backId) + ";Mesh;visible";
        RuntimeResult hideResult{};
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_COMPONENT_PROPERTY_BY_ID,
                                      0, 0, visibleRequest.c_str(), "false",
                                      nullptr, nullptr, &hideResult), 0);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &hideResult), 0);
        ASSERT_TRUE(pickAt(host, static_cast<float>(backX),
                           static_cast<float>(height - 1 - backY), packet));
        EXPECT_EQ(packet.status, ENGINE_HOST_PICK_NO_HIT)
            << "hidden mesh must not contribute an Object-ID";
        std::vector<int32_t> hiddenIds;
        ASSERT_GT(impl->ReadPresentationPickIdsForTest(hiddenIds), 0);
        for (int32_t id : hiddenIds)
            EXPECT_NE(id, backObjectId)
                << "hidden mesh ID leaked into the Object-ID attachment";

        RegionFetch hiddenRegion{};
        ASSERT_TRUE(regionPickAt(host, 0.0f, 0.0f,
                                 static_cast<float>(width),
                                 static_cast<float>(height), hiddenRegion));
        EXPECT_EQ(hiddenRegion.header.status, ENGINE_HOST_REGION_PICK_COMPLETED);
        ASSERT_EQ(hiddenRegion.ids.size(), 1u);
        EXPECT_EQ(hiddenRegion.ids[0], frontId)
            << "hidden entities must not be selected by region marquee";

        RuntimeResult resizeResult{};
        float resized[2] = {640.0f, 480.0f};
        ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_SIZE,
                                      0, 0, nullptr, nullptr, nullptr, resized,
                                      &resizeResult), 0);
        RuntimeResult staleAccept{};
        float staleRect[4] = {0.0f, 0.0f, 640.0f, 480.0f};
        ASSERT_GT(EngineHost_Dispatch(host, ENGINE_HOST_OP_PICK,
                                      ENGINE_HOST_PICK_ARG_REGION, 0,
                                      nullptr, nullptr, nullptr, staleRect,
                                      &staleAccept), 0);
        RuntimeResult stalePump{};
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &stalePump), 0);
        std::vector<uint8_t> staleHeader(ENGINE_HOST_REGION_PICK_HEADER_BYTES, 0xCD);
        RuntimeResult staleFetch{};
        ASSERT_GE(EngineHost_Fetch(host, ENGINE_HOST_OP_FETCH_VIEWPORT_REGION_PICK_RESULT,
                                   0, nullptr, nullptr, nullptr, staleHeader.data(),
                                   static_cast<int32_t>(staleHeader.size()),
                                   &staleFetch), 0);
        RegionPickResultHeader staleDecoded{};
        std::memcpy(&staleDecoded, staleHeader.data(), sizeof(staleDecoded));
        EXPECT_EQ(staleDecoded.status, ENGINE_HOST_REGION_PICK_STALE)
            << "a resize in the request frame must invalidate the old rectangle";
        EXPECT_EQ(staleDecoded.total_count, 0u);

        EngineHost_SetProductionUseRenderGraph(host, 0);
        EngineHost_Destroy(host);
    }

    if (!std::getenv("VP3_KEEP_FIXTURE")) {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
}

TEST(EngineHostMeshRuntimeTest, BoundsOverlayCoversCameraLightAndColliderMetadata) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);

    const auto stamp =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() /
                          ("gd_bounds_proxy_" + std::to_string(stamp));
    fs::create_directories(root / "assets");
    ProjectRoot project;
    PathError pathError = PathError::None;
    std::string pathDiagnostic;
    ASSERT_TRUE(ProjectRoot::Create(root.string(), &project, &pathError,
                                    &pathDiagnostic))
        << pathDiagnostic;

    // The registry carries one mesh so the manifest is a normal non-empty
    // document, but the scene references no renderable at all. Any pixel the
    // bounds overlay adds must come from the camera/light/collider proxies.
    const std::string meshPath = "assets/unused_bounds.89abcdef.mesh";
    {
        std::ofstream f(root / meshPath, std::ios::binary | std::ios::trunc);
        const std::string bytes = MeshJson();
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    ContentRegistry registry;
    (void)registry.Import(meshPath, AssetType::Mesh);
    const std::string manifestJson = registry.SerializeManifest();
    const std::string sceneJson =
        R"({"format":"engine.scene","version":1,"entities":[)"
        R"({"id":1,"name":"ProxyCamera","position":[0,0,0],)"
        R"("components":[{"type":"Camera","data":{}}]},)"
        R"({"id":2,"name":"ProxyLight","position":[2,0,0],)"
        R"("components":[{"type":"Light","data":{}}]},)"
        R"({"id":3,"name":"ProxyCollider","position":[-2,0,0],)"
        R"("components":[{"type":"Collider","data":{"radius":0.75}}]})"
        R"(]})";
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

    RuntimeResult result{};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, root.string().c_str(),
                                           "assets/manifest.json",
                                           "assets/Main.scene", &result),
              0);
    auto *impl = static_cast<editor_bridge::EngineHost *>(host);

    auto *scene = impl->PresentationSceneForTesting();
    ASSERT_NE(scene, nullptr);
    ASSERT_NE(scene->FindObject("ProxyCamera"), nullptr);
    ASSERT_NE(scene->FindObject("ProxyLight"), nullptr);
    ASSERT_NE(scene->FindObject("ProxyCollider"), nullptr);
    EXPECT_TRUE(scene->FindObject("ProxyCamera")->HasComponentByName("Camera"));
    EXPECT_TRUE(scene->FindObject("ProxyLight")->HasComponentByName("Light"));
    EXPECT_TRUE(
        scene->FindObject("ProxyCollider")->HasComponentByName("Collider"));
    EXPECT_TRUE(scene->FindObject("ProxyCamera")->GetComponentByName("Mesh") ==
                nullptr);

    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS,
                                  0, 0, nullptr, nullptr, nullptr, nullptr,
                                  &result),
              0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    std::vector<uint8_t> baseline;
    ASSERT_GT(impl->ReadPresentationPixels(baseline), 0);

    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS,
                                  2, 0, nullptr, nullptr, nullptr, nullptr,
                                  &result),
              0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    std::vector<uint8_t> withBounds;
    ASSERT_GT(impl->ReadPresentationPixels(withBounds), 0);
    ASSERT_EQ(baseline.size(), withBounds.size());

    size_t differingPixels = 0;
    for (size_t i = 0; i + 3 < withBounds.size(); i += 4) {
        int delta = 0;
        for (size_t channel = 0; channel < 4; ++channel) {
            const int diff =
                static_cast<int>(withBounds[i + channel]) -
                static_cast<int>(baseline[i + channel]);
            delta = std::max(delta, diff < 0 ? -diff : diff);
        }
        if (delta > 2) ++differingPixels;
    }
    // Three proxy boxes project to dozens of world-scale pixels at the
    // default editor camera. A handful would already prove "something drew",
    // but 40+ rules out a stray frame-id or dithering difference.
    EXPECT_GT(differingPixels, 40u)
        << "bounds overlay must draw camera, light and collider proxies";

    // Restore the historical default mask before teardown so the next test
    // starts from the same overlay state as a fresh host.
    (void)EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS,
                              1 | 8 | 16, 0, nullptr, nullptr, nullptr, nullptr,
                              &result);
    EngineHost_Destroy(host);

    if (!std::getenv("VP3_KEEP_FIXTURE")) {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
}

TEST(EngineHostMeshRuntimeTest, MeshAttributeOverlaysDrawTangentsAndUvSeams) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);

    const auto stamp =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() /
                          ("gd_mesh_attr_overlay_" + std::to_string(stamp));
    fs::create_directories(root / "assets");
    ProjectRoot project;
    PathError pathError = PathError::None;
    std::string pathDiagnostic;
    ASSERT_TRUE(ProjectRoot::Create(root.string(), &project, &pathError,
                                    &pathDiagnostic))
        << pathDiagnostic;

    const std::string meshPath = "assets/seam_quad.89abcdef.mesh";
    {
        std::ofstream f(root / meshPath, std::ios::binary | std::ios::trunc);
        const std::string bytes = SeamMeshJson();
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    ContentRegistry registry;
    const ResourceGUID guid = registry.Import(meshPath, AssetType::Mesh);
    const std::string manifestJson = registry.SerializeManifest();
    const std::string sceneJson =
        R"({"format":"engine.scene","version":1,"entities":[{"name":"SeamMesh","position":[0,0,0],"components":[{"type":"Mesh","data":{"meshGuid":")" +
        guid.ToHex() +
        R"(","roughness":1.0,"metallic":0.0}}]}]})";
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

    RuntimeResult result{};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, root.string().c_str(),
                                           "assets/manifest.json",
                                           "assets/Main.scene", &result),
              0);
    auto *impl = static_cast<editor_bridge::EngineHost *>(host);
    auto *scene = impl->PresentationSceneForTesting();
    ASSERT_NE(scene, nullptr);
    ASSERT_NE(scene->FindObject("SeamMesh"), nullptr);

    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS,
                                  0, 0, nullptr, nullptr, nullptr, nullptr,
                                  &result),
              0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    std::vector<uint8_t> baseline;
    ASSERT_GT(impl->ReadPresentationPixels(baseline), 0);

    const auto differingPixels = [&baseline](const std::vector<uint8_t> &next) {
        size_t differing = 0;
        for (size_t i = 0; i + 3 < baseline.size() && i + 3 < next.size();
             i += 4) {
            int delta = 0;
            for (size_t channel = 0; channel < 4; ++channel) {
                const int diff = static_cast<int>(next[i + channel]) -
                                 static_cast<int>(baseline[i + channel]);
                delta = std::max(delta, diff < 0 ? -diff : diff);
            }
            if (delta > 2) ++differing;
        }
        return differing;
    };

    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS,
                                  512, 0, nullptr, nullptr, nullptr, nullptr,
                                  &result),
              0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    std::vector<uint8_t> tangents;
    ASSERT_GT(impl->ReadPresentationPixels(tangents), 0);
    EXPECT_GT(differingPixels(tangents), 10u)
        << "tangent overlay must draw authored tangents and bitangents";

    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS,
                                  1024, 0, nullptr, nullptr, nullptr, nullptr,
                                  &result),
              0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    std::vector<uint8_t> seams;
    ASSERT_GT(impl->ReadPresentationPixels(seams), 0);
    EXPECT_GT(differingPixels(seams), 10u)
        << "UV seam overlay must find the shared edge with mismatched UVs";

    // Restore the historical default mask before teardown.
    (void)EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS,
                              1 | 8 | 16, 0, nullptr, nullptr, nullptr, nullptr,
                              &result);
    EngineHost_Destroy(host);

    if (!std::getenv("VP3_KEEP_FIXTURE")) {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
}

TEST(EngineHostMeshRuntimeTest, SharedTextureReportsRealProducerOrHonestFallback) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);

    const auto stamp =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() /
                          ("gd_shared_texture_" + std::to_string(stamp));
    fs::create_directories(root / "assets");
    ProjectRoot project;
    PathError pathError = PathError::None;
    std::string pathDiagnostic;
    ASSERT_TRUE(ProjectRoot::Create(root.string(), &project, &pathError,
                                    &pathDiagnostic))
        << pathDiagnostic;

    const std::string meshPath = "assets/shared_tri.89abcdef.mesh";
    {
        std::ofstream f(root / meshPath, std::ios::binary | std::ios::trunc);
        const std::string bytes = MeshJson();
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    ContentRegistry registry;
    const ResourceGUID guid = registry.Import(meshPath, AssetType::Mesh);
    const std::string manifestJson = registry.SerializeManifest();
    const std::string sceneJson =
        R"({"format":"engine.scene","version":1,"entities":[{"name":"SharedTex","position":[0,0,0],"components":[{"type":"Mesh","data":{"meshGuid":")" +
        guid.ToHex() +
        R"(","roughness":1.0,"metallic":0.25}}]}]})";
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

    RuntimeResult result{};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, root.string().c_str(),
                                           "assets/manifest.json",
                                           "assets/Main.scene", &result),
              0);
    auto* impl = static_cast<editor_bridge::EngineHost*>(host);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    auto fetchSharedTexture = [&]() {
        std::vector<uint8_t> buffer(sizeof(PresentationSharedTextureV1), 0xCD);
        RuntimeResult fetchResult{};
        const int32_t length = EngineHost_Fetch(
            host, ENGINE_HOST_OP_GET_PRESENTATION_SHARED_TEXTURE, 0, nullptr,
            nullptr, nullptr, buffer.data(),
            static_cast<int32_t>(buffer.size()), &fetchResult);
        EXPECT_EQ(length,
                  static_cast<int32_t>(sizeof(PresentationSharedTextureV1)));
        PresentationSharedTextureV1 state{};
        std::memcpy(&state, buffer.data(), sizeof(state));
        return state;
    };

    PresentationSharedTextureV1 state = fetchSharedTexture();
    ASSERT_EQ(state.struct_size, sizeof(PresentationSharedTextureV1));
    ASSERT_EQ(state.version, 1u);
    EXPECT_EQ(state.width,
              static_cast<uint32_t>(impl->PresentationTargetWidth()));
    EXPECT_EQ(state.height,
              static_cast<uint32_t>(impl->PresentationTargetHeight()));

    if (state.available == 0) {
        // No WGL_NV_DX_interop2 (or no reachable D3D11 adapter): the host must
        // say so instead of advertising a handle, and the PBO path must still
        // be the one that actually produces pixels.
        EXPECT_EQ(state.status, 1u);
        EXPECT_EQ(state.backend, 0u);
        EXPECT_EQ(state.handle, 0u);
        EXPECT_FALSE(impl->SharedTextureAvailableForTest());
        std::vector<uint8_t> pixels;
        EXPECT_GT(impl->ReadPresentationPixels(pixels), 0);
        EngineHost_Destroy(host);
        if (!std::getenv("VP3_KEEP_FIXTURE")) {
            std::error_code ec;
            fs::remove_all(root, ec);
        }
        return;
    }

    ASSERT_EQ(state.status, 0u);
    ASSERT_EQ(state.backend, 3u);
    ASSERT_NE(state.handle, 0u);
    ASSERT_EQ(state.format, 0u);
    ASSERT_GE(state.generation, 1u);
    ASSERT_TRUE(impl->SharedTextureAvailableForTest());
    // The producer is created on this probe, after the frame that already
    // rendered, so the first publish is the next pump.
    const uint32_t creationGeneration = state.generation;

    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    state = fetchSharedTexture();
    ASSERT_GT(state.frame_id, 0u);
    ASSERT_EQ(state.generation, creationGeneration);
    ASSERT_TRUE(impl->ConsumeSharedTextureForTest());

    // The consumer released key 0 in ConsumeForTest, so the producer must be
    // able to publish the next frame into the same handle.
    const uint64_t consumedFrame = state.frame_id;
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    state = fetchSharedTexture();
    ASSERT_GT(state.frame_id, consumedFrame);

    // A committed viewport resize must re-register the texture and advance the
    // generation instead of silently exporting a stale size.
    const uint32_t resizedFrom = state.generation;
    float resized[2] = {640.0f, 480.0f};
    RuntimeResult resizeResult{};
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_SIZE, 0, 0,
                                  nullptr, nullptr, nullptr, resized,
                                  &resizeResult),
              0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    state = fetchSharedTexture();
    ASSERT_GT(state.generation, resizedFrom);
    ASSERT_EQ(state.width, 640u);
    ASSERT_EQ(state.height, 480u);
    ASSERT_NE(state.handle, 0u);
    // The resized producer has not published yet; the next pump must do so.
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    state = fetchSharedTexture();
    ASSERT_GT(state.frame_id, 0u);

    // Device-lost: op 92 must report status 2 with no handle, the PBO readback
    // path must keep producing pixels, and a resize must recreate a new
    // producer generation instead of reusing the lost handle.
    const uint32_t lostGeneration = state.generation;
    impl->SimulateSharedTextureDeviceLostForTest();
    ASSERT_FALSE(impl->SharedTextureAvailableForTest());
    state = fetchSharedTexture();
    EXPECT_EQ(state.available, 0u);
    EXPECT_EQ(state.backend, 0u);
    EXPECT_EQ(state.handle, 0u);
    EXPECT_EQ(state.status, 2u);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    state = fetchSharedTexture();
    EXPECT_EQ(state.status, 2u);
    EXPECT_EQ(state.available, 0u);
    {
        std::vector<uint8_t> pixels;
        EXPECT_GT(impl->ReadPresentationPixels(pixels), 0);
    }
    float recovered[2] = {800.0f, 600.0f};
    RuntimeResult recoverResult{};
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_SIZE, 0, 0,
                                  nullptr, nullptr, nullptr, recovered,
                                  &recoverResult),
              0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    state = fetchSharedTexture();
    if (state.available == 1u) {
        EXPECT_EQ(state.status, 0u);
        EXPECT_EQ(state.backend, 3u);
        EXPECT_GT(state.generation, lostGeneration);
        EXPECT_NE(state.handle, 0u);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
        state = fetchSharedTexture();
        EXPECT_GT(state.frame_id, 0u);
    } else {
        // A host without interop stays honestly on the PBO path.
        EXPECT_EQ(state.backend, 0u);
        EXPECT_EQ(state.handle, 0u);
    }

    EngineHost_Destroy(host);
    if (!std::getenv("VP3_KEEP_FIXTURE")) {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
}

TEST(EngineHostMeshRuntimeTest, SharedTextureBeforeAnyPublishedFrameNeverAdvertisesAFrame) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);

    RuntimeResult result{};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);

    std::vector<uint8_t> buffer(sizeof(PresentationSharedTextureV1), 0xCD);
    RuntimeResult fetchResult{};
    ASSERT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_PRESENTATION_SHARED_TEXTURE,
                               0, nullptr, nullptr, nullptr, buffer.data(),
                               static_cast<int32_t>(buffer.size()), &fetchResult),
              static_cast<int32_t>(sizeof(PresentationSharedTextureV1)));
    PresentationSharedTextureV1 state{};
    std::memcpy(&state, buffer.data(), sizeof(state));
    EXPECT_EQ(state.struct_size, sizeof(state));
    EXPECT_EQ(state.version, 1u);
    if (state.available == 0) {
        // No interop capability: no handle may be advertised.
        EXPECT_EQ(state.backend, 0u);
        EXPECT_EQ(state.handle, 0u);
        EXPECT_EQ(state.status, 1u);
    } else {
        // A producer can exist on the idle host, but no frame has been
        // published yet, so the presenter must wait for frame_id != 0.
        EXPECT_EQ(state.backend, 3u);
        EXPECT_NE(state.handle, 0u);
        EXPECT_EQ(state.status, 0u);
        EXPECT_EQ(state.frame_id, 0u);
        EXPECT_GE(state.generation, 1u);
    }

    EngineHost_Destroy(host);
}

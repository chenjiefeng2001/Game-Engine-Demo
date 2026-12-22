#include <gtest/gtest.h>
#include "editor_bridge/capi.h"
#include "EngineHost.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/LightComponent.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/GameObject/SpriteComponent.h"
#include "Engine/Core/Scene/Scene.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

namespace {

using nlohmann::json;

/// Owns a host for a test body so an assertion failure still destroys it.
/// A leaked persistent host makes every later EngineHost test fail with
/// "failed to initialize GLFW" because the platform is process-wide.
struct HostLease {
    EngineHostHandle host = nullptr;
    ~HostLease() {
        if (host) EngineHost_Destroy(host);
    }
};

struct ProjectionProject {
    std::filesystem::path root;

    ProjectionProject() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        root = std::filesystem::temp_directory_path() /
               ("nova_scene_projection_" + std::to_string(stamp));
        std::filesystem::create_directories(root / "assets" / "gp01");
        std::ofstream(root / "assets" / "gp01" / "manifest.json")
            << R"({"version":1,"assets":[{"guid":"d2000000000000000000000000000001","path":"assets/gp01/game.lua","type":"Script"},{"guid":"d3000000000000000000000000000001","path":"assets/gp01/tex/player.png","type":"Texture"},{"guid":"d4000000000000000000000000000001","path":"assets/gp01/mesh/test.mesh","type":"Mesh"}]})";
        std::ofstream(root / "assets" / "gp01" / "game.lua")
            << "function OnUpdate(dt)\n"
               "  local h = Engine.entity.find('Mover')\n"
               "  if h then Engine.transform.set_position(h, 7.0, 0.0, 0.0) end\n"
               "end\n";
        std::ofstream(root / "assets" / "gp01" / "Main.scene")
            << R"({"format":"engine.scene","version":2,"entities":[{"id":1,"name":"Mover","position":[0,0,0],"script":"d2000000000000000000000000000001"}]})";
    }

    ~ProjectionProject() {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }
};

json Entity(uint64_t id, const std::string& name, uint64_t parent = 0,
            double x = 0.0) {
    json value{
        {"id", id},
        {"name", name},
        {"position", {x, 0.0, 0.0}},
        {"rotation", {0.0, 0.0, 0.0, 1.0}},
        {"scale", {1.0, 1.0, 1.0}},
        {"components", json::array()},
    };
    if (parent != 0) value["parent"] = parent;
    return value;
}

json Full(uint64_t revision, uint64_t generation, const json& entities) {
    return {
        {"format", "nova.scene-projection"},
        {"version", 1},
        {"mode", "full"},
        {"baseRevision", 0},
        {"targetRevision", revision},
        {"projectionGeneration", generation},
        {"sceneId", "00000000000000000000000000000001"},
        {"entities", entities},
    };
}

json Patch(uint64_t base, uint64_t target, uint64_t generation,
           const json& upserts = json::array(),
           const json& deleted = json::array()) {
    return {
        {"format", "nova.scene-projection"},
        {"version", 1},
        {"mode", "patch"},
        {"baseRevision", base},
        {"targetRevision", target},
        {"projectionGeneration", generation},
        {"sceneId", "00000000000000000000000000000001"},
        {"upserts", upserts},
        {"deletedIds", deleted},
    };
}

class SceneProjectionHost : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
        ASSERT_NE(host = EngineHost_Create(&result), nullptr);
        ASSERT_EQ(EngineHost_OpenProjectRooted(
                      host, project.root.string().c_str(),
                      "assets/gp01/manifest.json", "assets/gp01/Main.scene",
                      &result), 0);
        ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    }

    void TearDown() override {
        if (host) EngineHost_Destroy(host);
    }

    int64_t Apply(const json& projection, bool expectSuccess = true) {
        const std::string text = projection.dump();
        RuntimeResult accepted{};
        const int32_t editId = EngineHost_Dispatch(
            host, ENGINE_HOST_OP_APPLY_SCENE_PROJECTION, 0, 0,
            text.c_str(), nullptr, nullptr, nullptr, &accepted);
        EXPECT_GT(editId, 0);
        EXPECT_EQ(accepted.status, ENGINE_HOST_STATUS_EDIT_ACCEPTED);
        if (editId <= 0) return -1;

        RuntimeResult pumped{};
        EXPECT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &pumped), 0);
        RuntimeResult completed{};
        EXPECT_EQ(EngineHost_PollPendingEdit(host, editId, &completed), 0);
        if (expectSuccess) {
            EXPECT_EQ(completed.status, ENGINE_HOST_STATUS_SUCCESS)
                << EngineHost_GetLastDiagnostic(host, nullptr, 0);
        } else {
            EXPECT_EQ(completed.status, ENGINE_HOST_STATUS_SESSION_FAILED);
        }
        return editId;
    }

    SceneProjectionStateV1 State() {
        SceneProjectionStateV1 state{};
        RuntimeResult fetched{};
        EXPECT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_SCENE_PROJECTION_STATE,
                                   0, nullptr, nullptr, nullptr,
                                   reinterpret_cast<uint8_t*>(&state),
                                   sizeof(state), &fetched), sizeof(state));
        EXPECT_EQ(fetched.status, ENGINE_HOST_STATUS_SUCCESS);
        return state;
    }

    std::string NameById(uint64_t id) {
        char buffer[4096]{};
        RuntimeResult fetched{};
        const std::string argument = std::to_string(id);
        const int32_t length = EngineHost_Fetch(
            host, ENGINE_HOST_OP_GET_ENTITY_NAME_BY_ID, 0,
            argument.c_str(), nullptr, nullptr,
            reinterpret_cast<uint8_t*>(buffer), sizeof(buffer), &fetched);
        EXPECT_GT(length, 0);
        if (length <= 0) {
            char diagnostic[512]{};
            EngineHost_GetLastDiagnostic(host, diagnostic, sizeof(diagnostic));
            ADD_FAILURE() << "name fetch failed: " << diagnostic;
        }
        return std::string(buffer);
    }

    Engine::SpriteComponent* SpriteById(uint64_t id) {
        auto* impl = static_cast<editor_bridge::EngineHost*>(host);
        auto* object = impl->PresentationSceneForTesting()->FindByEntityId(id);
        EXPECT_NE(object, nullptr) << "entity " << id << " must exist";
        if (!object) return nullptr;
        auto* sprite = object->GetComponent<Engine::SpriteComponent>();
        EXPECT_NE(sprite, nullptr) << "entity " << id << " must have a sprite";
        return sprite;
    }

    Engine::MeshComponent* MeshById(uint64_t id) {
        auto* impl = static_cast<editor_bridge::EngineHost*>(host);
        auto* object = impl->PresentationSceneForTesting()->FindByEntityId(id);
        EXPECT_NE(object, nullptr) << "entity " << id << " must exist";
        if (!object) return nullptr;
        auto* mesh = object->GetComponent<Engine::MeshComponent>();
        EXPECT_NE(mesh, nullptr) << "entity " << id << " must have a mesh";
        return mesh;
    }

    Engine::LightComponent* LightById(uint64_t id) {
        auto* impl = static_cast<editor_bridge::EngineHost*>(host);
        auto* object = impl->PresentationSceneForTesting()->FindByEntityId(id);
        EXPECT_NE(object, nullptr) << "entity " << id << " must exist";
        if (!object) return nullptr;
        auto* light = object->GetComponent<Engine::LightComponent>();
        EXPECT_NE(light, nullptr) << "entity " << id << " must have a light";
        return light;
    }

    Engine::GameObject* ObjectById(uint64_t id) {
        auto* impl = static_cast<editor_bridge::EngineHost*>(host);
        auto* object = impl->PresentationSceneForTesting()->FindByEntityId(id);
        EXPECT_NE(object, nullptr) << "entity " << id << " must exist";
        return object;
    }

    ProjectionProject project;
    EngineHostHandle host = nullptr;
    RuntimeResult result{};
};

TEST_F(SceneProjectionHost, FullPatchMetadataAndStableIdentity) {
    const json initial = json::array({Entity(10, "Parent"), Entity(20, "Child", 10, 4.0)});
    ASSERT_NO_FATAL_FAILURE(Apply(Full(5, 1, initial)));

    auto state = State();
    EXPECT_EQ(state.applied_revision, 5u);
    EXPECT_EQ(state.projection_generation, 1u);
    EXPECT_EQ(state.entity_count, 2u);
    EXPECT_GT(state.scene_generation, 0u);
    EXPECT_EQ(NameById(10), "Parent");
    EXPECT_EQ(NameById(20), "Child");

    const json upserts = json::array({Entity(20, "Child Renamed", 10, 9.0)});
    ASSERT_NO_FATAL_FAILURE(Apply(Patch(5, 6, 1, upserts)));
    state = State();
    EXPECT_EQ(state.applied_revision, 6u);
    EXPECT_EQ(state.projection_generation, 1u);
    EXPECT_EQ(NameById(20), "Child Renamed");

    RenderFrameMetadataV1 metadata{};
    RuntimeResult fetched{};
    ASSERT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_RENDER_FRAME_METADATA,
                               0, nullptr, nullptr, nullptr,
                               reinterpret_cast<uint8_t*>(&metadata),
                               sizeof(metadata), &fetched), sizeof(metadata));
    EXPECT_EQ(metadata.struct_size, sizeof(metadata));
    EXPECT_EQ(metadata.version, 1u);
    EXPECT_EQ(metadata.document_revision, 6u);
    EXPECT_EQ(metadata.projection_generation, 1u);
    EXPECT_EQ(metadata.scene_generation, state.scene_generation);
    EXPECT_EQ(metadata.entity_count, 2u);
    EXPECT_GT(metadata.frame_id, 0u);

    uint32_t drawCalls = 0;
    ASSERT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_DRAW_CALLS, 0,
                               nullptr, nullptr, nullptr,
                               reinterpret_cast<uint8_t*>(&drawCalls),
                               sizeof(drawCalls), &fetched), sizeof(drawCalls));
    EXPECT_GT(drawCalls, 0u) << "the background submission must be counted";
    EXPECT_EQ(metadata.draw_calls, drawCalls);
}

TEST_F(SceneProjectionHost, LightProjectionRoundtripsThroughPatchAndSaveReopen) {
    json lightEntity = Entity(90, "Native Light");
    lightEntity["components"] = json::array({
        {{"type", "Light"}, {"data", {
            {"type", "Point"},
            {"color", {0.2, 0.3, 0.4}},
            {"intensity", 2.5},
            {"radius", 7.0},
        }}},
    });
    ASSERT_NO_FATAL_FAILURE(Apply(Full(5, 1, json::array({lightEntity}))));
    auto* light = LightById(90);
    ASSERT_NE(light, nullptr);
    EXPECT_EQ(light->Type, Engine::LightType::Point);
    EXPECT_FLOAT_EQ(light->Intensity, 2.5f);
    EXPECT_FLOAT_EQ(light->Radius, 7.0f);
    EXPECT_FLOAT_EQ(light->Color.x, 0.2f);

    lightEntity["components"][0]["data"]["intensity"] = 4.5;
    ASSERT_NO_FATAL_FAILURE(Apply(Patch(5, 6, 1, json::array({lightEntity}))));
    light = LightById(90);
    ASSERT_NE(light, nullptr);
    EXPECT_FLOAT_EQ(light->Intensity, 4.5f);

    RuntimeResult saved{};
    ASSERT_GE(EngineHost_Dispatch(host, ENGINE_HOST_OP_SAVE_PROJECT,
                                  0, 0, nullptr, nullptr, nullptr,
                                  nullptr, &saved), 0);
    ASSERT_EQ(EngineHost_CloseProject(host, &saved), 0);
    ASSERT_EQ(EngineHost_OpenProjectRooted(
                  host, project.root.string().c_str(),
                  "assets/gp01/manifest.json", "assets/gp01/Main.scene",
                  &saved), 0);
    light = LightById(90);
    ASSERT_NE(light, nullptr);
    EXPECT_EQ(light->Type, Engine::LightType::Point);
    EXPECT_FLOAT_EQ(light->Intensity, 4.5f);
    EXPECT_FLOAT_EQ(light->Radius, 7.0f);
}

TEST_F(SceneProjectionHost, ActiveSelfProjectionTogglesAndSurvivesSaveReopen) {
    json parent = Entity(10, "Parent");
    parent["activeSelf"] = true;
    json inactive = Entity(20, "Inactive", 10);
    inactive["activeSelf"] = false;
    json child = Entity(30, "Active Child", 20);
    child["activeSelf"] = true;
    json legacy = Entity(40, "Legacy Default");
    ASSERT_NO_FATAL_FAILURE(Apply(Full(5, 1,
        json::array({parent, inactive, child, legacy}))));

    auto* parentObject = ObjectById(10);
    auto* inactiveObject = ObjectById(20);
    auto* childObject = ObjectById(30);
    auto* legacyObject = ObjectById(40);
    ASSERT_NE(parentObject, nullptr);
    ASSERT_NE(inactiveObject, nullptr);
    ASSERT_NE(childObject, nullptr);
    ASSERT_NE(legacyObject, nullptr);
    EXPECT_TRUE(parentObject->IsActive());
    EXPECT_FALSE(inactiveObject->IsActive());
    EXPECT_TRUE(childObject->IsActive());
    EXPECT_FALSE(childObject->IsActiveInHierarchy())
        << "ActiveSelf is local; an inactive ancestor still deactivates the hierarchy";
    EXPECT_TRUE(legacyObject->IsActive());

    parent["activeSelf"] = false;
    inactive["activeSelf"] = true;
    ASSERT_NO_FATAL_FAILURE(Apply(Patch(5, 6, 1,
        json::array({parent, inactive}))));

    parentObject = ObjectById(10);
    inactiveObject = ObjectById(20);
    childObject = ObjectById(30);
    ASSERT_NE(parentObject, nullptr);
    ASSERT_NE(inactiveObject, nullptr);
    ASSERT_NE(childObject, nullptr);
    EXPECT_FALSE(parentObject->IsActive());
    EXPECT_TRUE(inactiveObject->IsActive());
    EXPECT_TRUE(childObject->IsActive());
    EXPECT_FALSE(childObject->IsActiveInHierarchy())
        << "the toggled intermediate is active, but its top-level ancestor remains inactive";

    RuntimeResult saved{};
    ASSERT_GE(EngineHost_Dispatch(host, ENGINE_HOST_OP_SAVE_PROJECT,
                                  0, 0, nullptr, nullptr, nullptr,
                                  nullptr, &saved), 0);
    std::ifstream scene(project.root / "assets" / "gp01" / "Main.scene");
    json persisted;
    scene >> persisted;
    const auto activeSelfOf = [&persisted](uint64_t id) {
        const auto found = std::find_if(
            persisted["entities"].begin(), persisted["entities"].end(),
            [id](const json& entity) {
                return entity.value("id", uint64_t{0}) == id;
            });
        EXPECT_NE(found, persisted["entities"].end());
        return found == persisted["entities"].end()
            ? true : found->value("activeSelf", true);
    };
    EXPECT_FALSE(activeSelfOf(10));
    EXPECT_TRUE(activeSelfOf(20));
    EXPECT_TRUE(activeSelfOf(30));
    EXPECT_TRUE(activeSelfOf(40));

    ASSERT_EQ(EngineHost_CloseProject(host, &saved), 0);
    ASSERT_EQ(EngineHost_OpenProjectRooted(
                  host, project.root.string().c_str(),
                  "assets/gp01/manifest.json", "assets/gp01/Main.scene",
                  &saved), 0);
    parentObject = ObjectById(10);
    inactiveObject = ObjectById(20);
    childObject = ObjectById(30);
    legacyObject = ObjectById(40);
    ASSERT_NE(parentObject, nullptr);
    ASSERT_NE(inactiveObject, nullptr);
    ASSERT_NE(childObject, nullptr);
    ASSERT_NE(legacyObject, nullptr);
    EXPECT_FALSE(parentObject->IsActive());
    EXPECT_TRUE(inactiveObject->IsActive());
    EXPECT_TRUE(childObject->IsActive());
    EXPECT_TRUE(legacyObject->IsActive());
}

TEST_F(SceneProjectionHost, ActiveSelfWrongTypeIsRejectedAtomically) {
    json valid = Entity(10, "Valid");
    valid["activeSelf"] = false;
    ASSERT_NO_FATAL_FAILURE(Apply(Full(5, 1, json::array({valid}))));
    const auto before = State();
    ASSERT_NE(ObjectById(10), nullptr);
    EXPECT_FALSE(ObjectById(10)->IsActive());

    json invalid = Entity(10, "Invalid");
    invalid["activeSelf"] = "false";
    ASSERT_NO_FATAL_FAILURE(Apply(Full(6, 2, json::array({invalid})), false));
    const auto after = State();
    EXPECT_EQ(after.applied_revision, before.applied_revision);
    EXPECT_EQ(after.projection_generation, before.projection_generation);
    EXPECT_EQ(after.entity_count, before.entity_count);
    EXPECT_EQ(NameById(10), "Valid");
    ASSERT_NE(ObjectById(10), nullptr);
    EXPECT_FALSE(ObjectById(10)->IsActive());
}

TEST_F(SceneProjectionHost, PrefabRevisionMustBeNonNegativeInRealProjection) {
    json positive = Entity(10, "Prefab Root");
    positive["prefabInstance"] = {
        {"guid", "d2000000000000000000000000000001"},
        {"sourceRevision", 1},
        {"sourceDigest", "0123456789abcdef"},
        {"sourcePath", "prefabs/hero.prefab"},
        {"localToScene", {{"1", 10}}},
        {"syncState", "clean"},
        {"overrides", json::array()},
    };
    ASSERT_NO_FATAL_FAILURE(Apply(Full(5, 1, json::array({positive}))));
    const auto before = State();
    EXPECT_EQ(before.applied_revision, 5u);

    json negative = Entity(10, "Invalid Prefab Root");
    negative["prefabInstance"] = positive["prefabInstance"];
    negative["prefabInstance"]["sourceRevision"] = -1;
    ASSERT_NO_FATAL_FAILURE(Apply(Full(6, 2, json::array({negative})), false));
    const auto after = State();
    EXPECT_EQ(after.applied_revision, before.applied_revision);
    EXPECT_EQ(after.projection_generation, before.projection_generation);
    EXPECT_EQ(NameById(10), "Prefab Root");
}

TEST_F(SceneProjectionHost, RejectedSnapshotAndRevisionGapAreAtomic) {
    ASSERT_NO_FATAL_FAILURE(Apply(Full(5, 1,
        json::array({Entity(10, "Keep"), Entity(20, "Keep Too")}))));
    const auto before = State();

    const json duplicateIds = json::array({Entity(30, "A"), Entity(30, "B")});
    ASSERT_NO_FATAL_FAILURE(Apply(Full(6, 2, duplicateIds), false));
    auto afterInvalid = State();
    EXPECT_EQ(afterInvalid.applied_revision, before.applied_revision);
    EXPECT_EQ(afterInvalid.projection_generation, before.projection_generation);
    EXPECT_EQ(afterInvalid.entity_count, before.entity_count);
    EXPECT_EQ(NameById(10), "Keep");

    ASSERT_NO_FATAL_FAILURE(Apply(Patch(4, 7, 1,
        json::array({Entity(10, "Must Not Apply")})), false));
    auto afterGap = State();
    EXPECT_EQ(afterGap.applied_revision, before.applied_revision);
    EXPECT_EQ(afterGap.projection_generation, before.projection_generation);
    EXPECT_EQ(NameById(10), "Keep");

    ASSERT_NO_FATAL_FAILURE(Apply(Patch(5, 6, 1,
        json::array({Entity(10, "Updated")}), json::array({20})), true));
    const auto afterPatch = State();
    EXPECT_EQ(afterPatch.applied_revision, 6u);
    EXPECT_EQ(afterPatch.entity_count, 1u);
    EXPECT_EQ(NameById(10), "Updated");
}

TEST_F(SceneProjectionHost, NativeSnapshotRejectsMissingParentsAndParentCycles) {
    ASSERT_NO_FATAL_FAILURE(Apply(Full(5, 1,
        json::array({Entity(10, "Keep"), Entity(20, "Child", 10)}))));
    const auto before = State();

    ASSERT_NO_FATAL_FAILURE(Apply(Full(6, 2,
        json::array({Entity(30, "Missing Parent", 99)})), false));
    auto afterMissing = State();
    EXPECT_EQ(afterMissing.applied_revision, before.applied_revision);
    EXPECT_EQ(afterMissing.entity_count, before.entity_count);
    EXPECT_EQ(NameById(10), "Keep");

    ASSERT_NO_FATAL_FAILURE(Apply(Full(6, 2,
        json::array({Entity(30, "A", 40), Entity(40, "B", 30)})), false));
    auto afterCycle = State();
    EXPECT_EQ(afterCycle.applied_revision, before.applied_revision);
    EXPECT_EQ(afterCycle.entity_count, before.entity_count);
    EXPECT_EQ(NameById(20), "Child");
}

TEST_F(SceneProjectionHost, SelectionIdsUseExactStrArgAndChildIndexResolution) {
    constexpr uint64_t largeId = 0x100000000ull + 123;
    constexpr uint64_t childId = 0x200000000ull + 456;
    ASSERT_NO_FATAL_FAILURE(Apply(Full(5, 1,
        json::array({Entity(largeId, "Large"), Entity(childId, "Child", largeId)}))));

    float input[39]{};
    input[22] = 1.0f;
    input[23] = static_cast<float>(largeId); // lossy legacy slot; strArg is authoritative
    const std::string exactId = std::to_string(largeId);
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_CAMERA_INPUT, 2, 0,
                                  exactId.c_str(), nullptr, nullptr,
                                  input, &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    auto* impl = static_cast<editor_bridge::EngineHost*>(host);
    EXPECT_EQ(impl->SelectionHighlightCountForTest(), 1u);

    uint64_t resolvedChild = 0;
    auto* presentation = impl->PresentationSceneForTesting();
    auto* childObject = presentation->FindByEntityId(childId);
    ASSERT_NE(childObject, nullptr);
    RuntimeResult fetched{};
    const std::string objectId = std::to_string(childObject->GetID());
    ASSERT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_ENTITY_SCENE_ID, -1,
                               objectId.c_str(), nullptr, nullptr,
                               reinterpret_cast<uint8_t*>(&resolvedChild),
                               sizeof(resolvedChild), &fetched), sizeof(resolvedChild));
    EXPECT_EQ(resolvedChild, childId);

    // The legacy index mode remains root-only and must not be redefined by the
    // object-id mode used by point picks.
    uint64_t indexedRoot = 0;
    ASSERT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_ENTITY_SCENE_ID, 0,
                               nullptr, nullptr, nullptr,
                               reinterpret_cast<uint8_t*>(&indexedRoot),
                               sizeof(indexedRoot), &fetched), sizeof(indexedRoot));
    EXPECT_EQ(indexedRoot, largeId);
}

TEST_F(SceneProjectionHost, SelectionHighlightAcceptsMoreThanSixtyFourIds) {
    // The outline no longer uses a 64-entry uniform array: the selection is
    // uploaded as a sorted SSBO and binary-searched in the fragment shader.
    // This guards the bridge-side count validation and the native storage that
    // used to truncate to 64.
    json entities = json::array();
    std::string selectionText;
    for (int index = 0; index < 70; ++index) {
        const uint64_t id = 1000ull + static_cast<uint64_t>(index);
        entities.push_back(Entity(id, "Bulk" + std::to_string(index)));
        if (!selectionText.empty()) selectionText += ',';
        selectionText += std::to_string(id);
    }
    ASSERT_NO_FATAL_FAILURE(Apply(Full(1, 1, entities)));

    float input[39]{};
    input[22] = 70.0f;
    RuntimeResult dispatchResult{};
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_CAMERA_INPUT, 2, 0,
                                  selectionText.c_str(), nullptr, nullptr,
                                  input, &dispatchResult), 0);
    RuntimeResult pumped{};
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &pumped), 0);
    auto* impl = static_cast<editor_bridge::EngineHost*>(host);
    EXPECT_EQ(impl->SelectionHighlightCountForTest(), 70u)
        << "all 70 selected entities must survive the old 64-id cap";
}

TEST_F(SceneProjectionHost, SpriteAssetPathAndPresentationResolveNatively) {
    json sprite = Entity(55, "Sprite");
    sprite["spritePath"] = "assets/gp01/tex/player.png";
    sprite["spriteVisible"] = false;
    sprite["spriteLayer"] = 0;
    ASSERT_NO_FATAL_FAILURE(Apply(Full(5, 1, json::array({sprite}))));

    auto* component = SpriteById(55);
    ASSERT_NE(component, nullptr) << "the managed path must resolve to the manifest GUID";
    EXPECT_FALSE(component->IsVisible());
    EXPECT_EQ(component->GetSortingLayer(), 0);
}

TEST_F(SceneProjectionHost, PatchUpsertRemovesOmittedComponentsAndSpritePresentation) {
    json sprite = Entity(56, "Removable");
    sprite["spritePath"] = "assets/gp01/tex/player.png";
    sprite["spriteVisible"] = false;
    sprite["spriteLayer"] = 8;
    json meshComponent;
    meshComponent["type"] = "Mesh";
    meshComponent["data"] = {
        {"meshPath", "assets/gp01/mesh/test.mesh"},
        {"visible", false},
    };
    json lightComponent;
    lightComponent["type"] = "Light";
    lightComponent["data"] = {
        {"type", "Point"},
        {"color", {0.2, 0.4, 0.6}},
        {"intensity", 3.5},
        {"radius", 7.25},
    };
    sprite["components"] = json::array({meshComponent, lightComponent});
    ASSERT_NO_FATAL_FAILURE(Apply(Full(5, 1, json::array({sprite}))));
    ASSERT_NE(SpriteById(56), nullptr);
    ASSERT_NE(MeshById(56), nullptr);
    ASSERT_NE(LightById(56), nullptr);

    const json removed = Entity(56, "Removable");
    ASSERT_NO_FATAL_FAILURE(Apply(Patch(5, 6, 1, json::array({removed}))));
    auto* object = ObjectById(56);
    ASSERT_NE(object, nullptr);
    EXPECT_EQ(object->GetComponent<Engine::SpriteComponent>(), nullptr);
    EXPECT_EQ(object->GetComponent<Engine::MeshComponent>(), nullptr);
    EXPECT_EQ(object->GetComponent<Engine::LightComponent>(), nullptr);

    RuntimeResult saved{};
    ASSERT_GE(EngineHost_Dispatch(host, ENGINE_HOST_OP_SAVE_PROJECT,
                                  0, 0, nullptr, nullptr, nullptr,
                                  nullptr, &saved), 0);
    ASSERT_EQ(EngineHost_CloseProject(host, &saved), 0);
    ASSERT_EQ(EngineHost_OpenProjectRooted(
                  host, project.root.string().c_str(),
                  "assets/gp01/manifest.json", "assets/gp01/Main.scene",
                  &saved), 0);
    object = ObjectById(56);
    ASSERT_NE(object, nullptr);
    EXPECT_EQ(object->GetComponent<Engine::SpriteComponent>(), nullptr);
    EXPECT_EQ(object->GetComponent<Engine::MeshComponent>(), nullptr);
    EXPECT_EQ(object->GetComponent<Engine::LightComponent>(), nullptr);
}

TEST_F(SceneProjectionHost, PatchPreservesSpritePresentationForNonUpsertedEntity) {
    json untouched = Entity(10, "Untouched");
    untouched["spritePath"] = "assets/gp01/tex/player.png";
    untouched["spriteVisible"] = false;
    untouched["spriteLayer"] = 9;
    json updated = Entity(20, "Updated");
    updated["spritePath"] = "assets/gp01/tex/player.png";
    updated["spriteVisible"] = true;
    updated["spriteLayer"] = 3;
    ASSERT_NO_FATAL_FAILURE(Apply(Full(5, 1, json::array({untouched, updated}))));

    auto* untouchedSprite = SpriteById(10);
    auto* updatedSprite = SpriteById(20);
    ASSERT_NE(untouchedSprite, nullptr);
    ASSERT_NE(updatedSprite, nullptr);
    EXPECT_FALSE(untouchedSprite->IsVisible());
    EXPECT_EQ(untouchedSprite->GetSortingLayer(), 9);
    EXPECT_TRUE(updatedSprite->IsVisible());
    EXPECT_EQ(updatedSprite->GetSortingLayer(), 3);

    updated["name"] = "Updated Again";
    updated["spriteVisible"] = true;
    updated["spriteLayer"] = 6;
    ASSERT_NO_FATAL_FAILURE(Apply(Patch(5, 6, 1, json::array({updated}))));

    updatedSprite = SpriteById(20);
    untouchedSprite = SpriteById(10);
    ASSERT_NE(updatedSprite, nullptr);
    ASSERT_NE(untouchedSprite, nullptr);
    EXPECT_EQ(NameById(20), "Updated Again");
    EXPECT_TRUE(updatedSprite->IsVisible());
    EXPECT_EQ(updatedSprite->GetSortingLayer(), 6);
    EXPECT_FALSE(untouchedSprite->IsVisible())
        << "a patch upsert must not reset another entity's presentation";
    EXPECT_EQ(untouchedSprite->GetSortingLayer(), 9);
}

TEST_F(SceneProjectionHost, PatchAndReopenPreserveMeshVisibility) {
    json mesh = Entity(90, "Hidden Mesh");
    json meshComponent;
    meshComponent["type"] = "Mesh";
    meshComponent["data"] = {
        {"meshPath", "assets/gp01/mesh/test.mesh"},
        {"visible", false},
    };
    mesh["components"] = json::array({meshComponent});
    json sprite = Entity(91, "Patch Target");
    sprite["spritePath"] = "assets/gp01/tex/player.png";
    ASSERT_NO_FATAL_FAILURE(Apply(Full(5, 1, json::array({mesh, sprite}))));

    auto* hiddenMesh = MeshById(90);
    ASSERT_NE(hiddenMesh, nullptr);
    EXPECT_FALSE(hiddenMesh->m_Visible);

    sprite["name"] = "Patch Target Updated";
    ASSERT_NO_FATAL_FAILURE(Apply(Patch(5, 6, 1, json::array({sprite}))));
    hiddenMesh = MeshById(90);
    ASSERT_NE(hiddenMesh, nullptr);
    EXPECT_FALSE(hiddenMesh->m_Visible)
        << "a non-upserted mesh must retain its projected visibility";

    RuntimeResult saved{};
    ASSERT_GE(EngineHost_Dispatch(host, ENGINE_HOST_OP_SAVE_PROJECT,
                                  0, 0, nullptr, nullptr, nullptr,
                                  nullptr, &saved), 0);
    ASSERT_EQ(EngineHost_CloseProject(host, &saved), 0);
    ASSERT_EQ(EngineHost_OpenProjectRooted(
                  host, project.root.string().c_str(),
                  "assets/gp01/manifest.json", "assets/gp01/Main.scene",
                  &saved), 0);
    hiddenMesh = MeshById(90);
    ASSERT_NE(hiddenMesh, nullptr);
    EXPECT_FALSE(hiddenMesh->m_Visible);
}

TEST_F(SceneProjectionHost, MissingSpritePresentationFieldsUseCompatibleDefaults) {
    json legacy = Entity(55, "Legacy Sprite");
    legacy["spritePath"] = "assets/gp01/tex/player.png";
    ASSERT_NO_FATAL_FAILURE(Apply(Full(5, 1, json::array({legacy}))));

    auto* sprite = SpriteById(55);
    ASSERT_NE(sprite, nullptr);
    EXPECT_TRUE(sprite->IsVisible());
    EXPECT_EQ(sprite->GetSortingLayer(), 1);
}

TEST_F(SceneProjectionHost, GameViewSurfaceIsIndependentAndFrameTagged) {
    float gameSize[2] = {320.0f, 180.0f};
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_GAME_VIEW, 1, 0,
                                  nullptr, nullptr, nullptr,
                                  gameSize, &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    std::vector<uint8_t> packet(ENGINE_HOST_FRAME_PACKET_MAX_BYTES, 0xCD);
    RuntimeResult fetch{};
    const int32_t bytes = EngineHost_Fetch(
        host, ENGINE_HOST_OP_GET_GAME_VIEW_FRAME, 0,
        nullptr, nullptr, nullptr, packet.data(),
        static_cast<int32_t>(packet.size()), &fetch);
    ASSERT_GT(bytes, ENGINE_HOST_FRAME_PACKET_HEADER_BYTES);
    int32_t width = 0, height = 0;
    uint64_t frameId = 0;
    std::memcpy(&width, packet.data(), sizeof(width));
    std::memcpy(&height, packet.data() + 4, sizeof(height));
    std::memcpy(&frameId, packet.data() + 8, sizeof(frameId));
    EXPECT_EQ(width, 320);
    EXPECT_EQ(height, 180);
    EXPECT_GT(frameId, 0u);
    EXPECT_EQ(bytes, ENGINE_HOST_FRAME_PACKET_BYTES_FOR(width, height));

    const int32_t repeat = EngineHost_Fetch(
        host, ENGINE_HOST_OP_GET_GAME_VIEW_FRAME, 0,
        nullptr, nullptr, nullptr, packet.data(),
        static_cast<int32_t>(packet.size()), &fetch);
    EXPECT_EQ(repeat, 0);
    EXPECT_EQ(fetch.status, ENGINE_HOST_STATUS_NO_NEW_FRAME);

    // The PiP surface must not disturb the editor presentation target: the next
    // main frame readback still carries the editor viewport dimensions, and the
    // op-46 gizmo projection keeps the editor aspect (not the 16:9 PiP aspect).
    std::vector<uint8_t> mainPacket(ENGINE_HOST_FRAME_PACKET_MAX_BYTES, 0xCD);
    ASSERT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_PRESENTATION_FRAME, 0,
                               nullptr, nullptr, nullptr, mainPacket.data(),
                               static_cast<int32_t>(mainPacket.size()), &fetch),
              ENGINE_HOST_FRAME_PACKET_BYTES_FOR(
                  ENGINE_HOST_PRESENTATION_DEFAULT_WIDTH,
                  ENGINE_HOST_PRESENTATION_DEFAULT_HEIGHT));
    int32_t mainWidth = 0, mainHeight = 0;
    std::memcpy(&mainWidth, mainPacket.data(), sizeof(mainWidth));
    std::memcpy(&mainHeight, mainPacket.data() + 4, sizeof(mainHeight));
    EXPECT_GT(mainWidth, 0);
    EXPECT_GT(mainHeight, 0);
    EXPECT_NE(mainWidth, 320);
    EXPECT_NE(mainHeight, 180);
    float viewProjection[16] = {};
    ASSERT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_EDITOR_VIEW_PROJECTION,
                               0, nullptr, nullptr, nullptr,
                               reinterpret_cast<uint8_t*>(viewProjection),
                               sizeof(viewProjection), &fetch),
              static_cast<int32_t>(sizeof(viewProjection)));

    // A later enable at a different size reallocates the PiP surface and tags
    // frames with the new dimensions.
    float biggerSize[2] = {640.0f, 360.0f};
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_GAME_VIEW, 1, 0,
                                  nullptr, nullptr, nullptr,
                                  biggerSize, &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    ASSERT_GT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_GAME_VIEW_FRAME, 0,
                               nullptr, nullptr, nullptr, packet.data(),
                               static_cast<int32_t>(packet.size()), &fetch),
              ENGINE_HOST_FRAME_PACKET_HEADER_BYTES);
    std::memcpy(&width, packet.data(), sizeof(width));
    std::memcpy(&height, packet.data() + 4, sizeof(height));
    EXPECT_EQ(width, 640);
    EXPECT_EQ(height, 360);

    EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_GAME_VIEW, 0, 0,
                                  nullptr, nullptr, nullptr,
                                  nullptr, &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    EXPECT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_GAME_VIEW_FRAME, 0,
                               nullptr, nullptr, nullptr, packet.data(),
                               static_cast<int32_t>(packet.size()), &fetch), 0);
    EXPECT_EQ(fetch.status, ENGINE_HOST_STATUS_NO_NEW_FRAME);

    float badSize[2] = {0.0f, 180.0f};
    EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_GAME_VIEW, 1, 0,
                                  nullptr, nullptr, nullptr,
                                  badSize, &result), -1);
}

TEST_F(SceneProjectionHost, FetchContractsRejectSmallBuffersAndDispatch) {
    uint8_t small[sizeof(SceneProjectionStateV1) - 1]{};
    std::memset(small, 0xCD, sizeof(small));
    RuntimeResult result{};
    EXPECT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_SCENE_PROJECTION_STATE,
                               0, nullptr, nullptr, nullptr,
                               small, sizeof(small), &result), -1);
    EXPECT_EQ(small[0], 0xCDu);

    EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_GET_SCENE_PROJECTION_STATE,
                                  0, 0, nullptr, nullptr, nullptr,
                                  nullptr, &result), -1);
    EXPECT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_APPLY_SCENE_PROJECTION,
                                  0, 0, "", nullptr, nullptr,
                                  nullptr, &result), -1);
}

TEST_F(SceneProjectionHost, RuntimePlayRejectsProjectionWithoutChangingScene) {
    auto* impl = static_cast<editor_bridge::EngineHost*>(host);
    auto* editScene = impl->PresentationSceneForTesting();
    ASSERT_NE(editScene, nullptr);
    auto* editMover = editScene->FindByEntityId(1);
    ASSERT_NE(editMover, nullptr);
    const float editX = editMover->GetTransform().GetPosition().x;

    ASSERT_EQ(EngineHost_Play(host, -1, &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    auto* runtimeScene = impl->PresentationSceneForTesting();
    ASSERT_NE(runtimeScene, nullptr);
    EXPECT_NE(runtimeScene, editScene);
    auto* runtimeMover = runtimeScene->FindByEntityId(1);
    ASSERT_NE(runtimeMover, nullptr);
    EXPECT_NEAR(runtimeMover->GetTransform().GetPosition().x, 7.0f, 1e-4f);
    EXPECT_FLOAT_EQ(editMover->GetTransform().GetPosition().x, editX)
        << "runtime mutations must never enter the edit scene";

    const auto before = State();

    ASSERT_NO_FATAL_FAILURE(Apply(Full(6, 2,
        json::array({Entity(10, "Runtime Must Not Replace Edit")})), false));
    const auto after = State();
    EXPECT_EQ(after.applied_revision, before.applied_revision);
    EXPECT_EQ(after.projection_generation, before.projection_generation);
    EXPECT_EQ(NameById(1), "Mover");
    EXPECT_EQ(EngineHost_Stop(host, &result), 0);
    EXPECT_EQ(impl->PresentationSceneForTesting(), editScene);
}

TEST_F(SceneProjectionHost, SavedProjectionReopensAsNativeSceneV2) {
    ASSERT_NO_FATAL_FAILURE(Apply(Full(5, 1,
        json::array({Entity(77, "Persisted", 0, 12.0)}))));
    RuntimeResult saved{};
    ASSERT_GE(EngineHost_Dispatch(host, ENGINE_HOST_OP_SAVE_PROJECT,
                                  0, 0, nullptr, nullptr, nullptr,
                                  nullptr, &saved), 0);

    std::ifstream scene(project.root / "assets" / "gp01" / "Main.scene");
    json persisted;
    scene >> persisted;
    EXPECT_EQ(persisted.value("version", 0), 2);
    ASSERT_EQ(persisted["entities"].size(), 1u);
    EXPECT_EQ(persisted["entities"][0].value("id", uint64_t{0}), 77u);

    ASSERT_EQ(EngineHost_CloseProject(host, &saved), 0);
    ASSERT_EQ(EngineHost_OpenProjectRooted(
                  host, project.root.string().c_str(),
                  "assets/gp01/manifest.json", "assets/gp01/Main.scene",
                  &saved), 0);
    EXPECT_EQ(NameById(77), "Persisted");
}

TEST_F(SceneProjectionHost, SavedProjectionReopensSpritePresentation) {
    json hidden = Entity(77, "Hidden Sprite");
    hidden["spritePath"] = "assets/gp01/tex/player.png";
    hidden["spriteVisible"] = false;
    hidden["spriteLayer"] = 0;
    json foreground = Entity(78, "Foreground Sprite");
    foreground["spritePath"] = "assets/gp01/tex/player.png";
    foreground["spriteVisible"] = true;
    foreground["spriteLayer"] = 8;
    ASSERT_NO_FATAL_FAILURE(Apply(Full(5, 1, json::array({hidden, foreground}))));

    RuntimeResult saved{};
    ASSERT_GE(EngineHost_Dispatch(host, ENGINE_HOST_OP_SAVE_PROJECT,
                                  0, 0, nullptr, nullptr, nullptr,
                                  nullptr, &saved), 0);

    std::ifstream scene(project.root / "assets" / "gp01" / "Main.scene");
    json persisted;
    scene >> persisted;
    ASSERT_EQ(persisted.value("version", 0), 2);
    ASSERT_EQ(persisted["entities"].size(), 2u);
    const auto hiddenJson = std::find_if(
        persisted["entities"].begin(), persisted["entities"].end(),
        [](const json& entity) {
            return entity.value("id", uint64_t{0}) == 77u;
        });
    ASSERT_NE(hiddenJson, persisted["entities"].end());
    EXPECT_EQ(hiddenJson->value("spriteVisible", true), false);
    EXPECT_EQ(hiddenJson->value("spriteLayer", 1), 0);

    ASSERT_EQ(EngineHost_CloseProject(host, &saved), 0);
    ASSERT_EQ(EngineHost_OpenProjectRooted(
                  host, project.root.string().c_str(),
                  "assets/gp01/manifest.json", "assets/gp01/Main.scene",
                  &saved), 0);

    auto* hiddenSprite = SpriteById(77);
    auto* foregroundSprite = SpriteById(78);
    ASSERT_NE(hiddenSprite, nullptr);
    ASSERT_NE(foregroundSprite, nullptr);
    EXPECT_FALSE(hiddenSprite->IsVisible());
    EXPECT_EQ(hiddenSprite->GetSortingLayer(), 0);
    EXPECT_TRUE(foregroundSprite->IsVisible());
    EXPECT_EQ(foregroundSprite->GetSortingLayer(), 8);
}

TEST(EngineHostSceneProjectionObservation, AsyncPresentationReadbackIsBoundedAndFrameTagged) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    ProjectionProject project;
    RuntimeResult result{};
    HostLease lease;
    lease.host = EngineHost_Create(&result);
    EngineHostHandle host = lease.host;
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, project.root.string().c_str(),
                                           "assets/gp01/manifest.json",
                                           "assets/gp01/Main.scene", &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    std::vector<uint8_t> packet(ENGINE_HOST_FRAME_PACKET_MAX_BYTES, 0xCD);
    RuntimeResult fetch{};
    // The DMA may already have finished by the first fetch (runner speed), so
    // the pending assertions only apply when it has not: a pending readback
    // must report NO_NEW_FRAME and leave the buffer untouched.
    int32_t completed = EngineHost_Fetch(
        host, ENGINE_HOST_OP_GET_PRESENTATION_FRAME, 2,
        nullptr, nullptr, nullptr, packet.data(),
        static_cast<int32_t>(packet.size()), &fetch);
    if (completed == 0) {
        EXPECT_EQ(fetch.status, ENGINE_HOST_STATUS_NO_NEW_FRAME);
        EXPECT_EQ(packet[0], 0xCDu) << "a pending readback must not write a packet";
        for (int32_t attempt = 0; attempt < 200 && completed == 0; ++attempt) {
            ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
            completed = EngineHost_Fetch(
                host, ENGINE_HOST_OP_GET_PRESENTATION_FRAME, 2,
                nullptr, nullptr, nullptr, packet.data(),
                static_cast<int32_t>(packet.size()), &fetch);
            if (completed == 0) std::this_thread::yield();
        }
    }
    ASSERT_GT(completed, ENGINE_HOST_FRAME_PACKET_HEADER_BYTES);
    EXPECT_EQ(fetch.status, ENGINE_HOST_STATUS_SUCCESS);
    int32_t width = 0, height = 0;
    uint64_t frameId = 0;
    std::memcpy(&width, packet.data(), sizeof(width));
    std::memcpy(&height, packet.data() + 4, sizeof(height));
    std::memcpy(&frameId, packet.data() + 8, sizeof(frameId));
    EXPECT_GT(width, 0);
    EXPECT_GT(height, 0);
    EXPECT_GT(frameId, 0u);
    EXPECT_EQ(completed, ENGINE_HOST_FRAME_PACKET_BYTES_FOR(width, height));
}

namespace {

// Polls the async path until a packet completes. Returns 0 when the pool never
// produced one within the attempt budget, -1 on a rejected fetch, the packet
// length otherwise. `diagnostic` receives the host's last diagnostic text.
// Presentation async is `arg0 = 2`; Game View async is `arg0 = 1`.
int32_t PumpAndFetchAsync(EngineHostHandle host, bool gameView,
                          std::vector<uint8_t>& packet, RuntimeResult& fetch,
                          std::string& diagnostic) {
    RuntimeResult pumped{};
    if (EngineHost_PumpOneFrame(host, 0.016f, &pumped) != 0) {
        char text[256] = {};
        EngineHost_GetLastDiagnostic(host, text, sizeof(text));
        diagnostic = std::string("pump failed: ") + text;
        return -1;
    }
    for (int32_t attempt = 0; attempt < 600; ++attempt) {
        const int32_t completed = EngineHost_Fetch(
            host,
            gameView ? ENGINE_HOST_OP_GET_GAME_VIEW_FRAME
                     : ENGINE_HOST_OP_GET_PRESENTATION_FRAME,
            gameView ? 1 : 2, nullptr, nullptr, nullptr, packet.data(),
            static_cast<int32_t>(packet.size()), &fetch);
        if (completed > 0) return completed;
        if (completed < 0) {
            char text[256] = {};
            EngineHost_GetLastDiagnostic(host, text, sizeof(text));
            diagnostic = std::string("fetch rejected: ") + text;
            return -1;
        }
        std::this_thread::yield();
    }
    diagnostic = "the async ring never completed a frame";
    return 0;
}

/// Owns a host for a test body so an assertion failure still destroys it.
} // namespace

struct PacketHeader {
    int32_t width = 0;
    int32_t height = 0;
    uint64_t frameId = 0;
};

PacketHeader ReadHeader(const std::vector<uint8_t>& packet) {
    PacketHeader header;
    std::memcpy(&header.width, packet.data(), sizeof(header.width));
    std::memcpy(&header.height, packet.data() + 4, sizeof(header.height));
    std::memcpy(&header.frameId, packet.data() + 8, sizeof(header.frameId));
    return header;
}

TEST(EngineHostFrameTransport, TopLeftReadbackRowsReverseOnlyTheRowOrder) {
    const int32_t width = 2;
    const int32_t height = 2;
    std::vector<uint8_t> source(width * height * 4, 0);
    std::vector<uint8_t> destination(source.size(), 0xCD);
    for (int32_t i = 0; i < width * 4; ++i) source[i] = 1;
    for (int32_t i = width * 4; i < width * height * 4; ++i) source[i] = 2;

    editor_bridge::EngineHost::CopyReadbackRows(source.data(), destination.data(), width, height,
                                 false);
    EXPECT_EQ(destination[0], 1u) << "the legacy path keeps GL row order";
    EXPECT_EQ(destination[width * 4], 2u);

    std::fill(destination.begin(), destination.end(), 0xCD);
    editor_bridge::EngineHost::CopyReadbackRows(source.data(), destination.data(), width, height,
                                 true);
    EXPECT_EQ(destination[0], 2u)
        << "top-left mode must emit GL's last row first";
    EXPECT_EQ(destination[width * 4], 1u);
    EXPECT_EQ(destination[width * 4 + 3], 1u) << "the whole row must move";
}

TEST(EngineHostSceneProjectionObservation,
     AsyncTopLeftPresentationReadbackKeepsThePacketContract) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    ProjectionProject project;
    RuntimeResult result{};
    HostLease lease;
    ASSERT_NE(lease.host = EngineHost_Create(&result), nullptr);
    EngineHostHandle host = lease.host;
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, project.root.string().c_str(),
                                           "assets/gp01/manifest.json",
                                           "assets/gp01/Main.scene", &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    std::vector<uint8_t> packet(ENGINE_HOST_FRAME_PACKET_MAX_BYTES, 0xCD);
    RuntimeResult fetch{};
    // Same timing caveat as the bottom-up test: only assert the pending
    // contract when the copy has not completed yet.
    int32_t completed = EngineHost_Fetch(
        host, ENGINE_HOST_OP_GET_PRESENTATION_FRAME, 3,
        nullptr, nullptr, nullptr, packet.data(),
        static_cast<int32_t>(packet.size()), &fetch);
    if (completed == 0) {
        EXPECT_EQ(fetch.status, ENGINE_HOST_STATUS_NO_NEW_FRAME);
        EXPECT_EQ(packet[0], 0xCDu) << "a pending readback must not write a packet";
        for (int32_t attempt = 0; attempt < 200 && completed == 0; ++attempt) {
            ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
            completed = EngineHost_Fetch(
                host, ENGINE_HOST_OP_GET_PRESENTATION_FRAME, 3,
                nullptr, nullptr, nullptr, packet.data(),
                static_cast<int32_t>(packet.size()), &fetch);
            if (completed == 0) std::this_thread::yield();
        }
    }
    ASSERT_GT(completed, ENGINE_HOST_FRAME_PACKET_HEADER_BYTES);
    EXPECT_EQ(fetch.status, ENGINE_HOST_STATUS_SUCCESS);
    const auto header = ReadHeader(packet);
    EXPECT_GT(header.width, 0);
    EXPECT_GT(header.height, 0);
    EXPECT_GT(header.frameId, 0u);
    EXPECT_EQ(completed,
              ENGINE_HOST_FRAME_PACKET_BYTES_FOR(header.width, header.height));
}

TEST(EngineHostSceneProjectionObservation, AsyncPresentationRingAdvancesMonotonically) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    ProjectionProject project;
    RuntimeResult result{};
    HostLease lease;
    ASSERT_NE(lease.host = EngineHost_Create(&result), nullptr);
    EngineHostHandle host = lease.host;
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, project.root.string().c_str(),
                                           "assets/gp01/manifest.json",
                                           "assets/gp01/Main.scene", &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    std::vector<uint8_t> packet(ENGINE_HOST_FRAME_PACKET_MAX_BYTES, 0xCD);
    uint64_t previous = 0;
    for (int32_t frame = 0; frame < 4; ++frame) {
        RuntimeResult fetch{};
        std::string diagnostic;
        const int32_t bytes = PumpAndFetchAsync(
            host, false, packet, fetch, diagnostic);
        ASSERT_GT(bytes, ENGINE_HOST_FRAME_PACKET_HEADER_BYTES) << diagnostic;
        EXPECT_EQ(fetch.status, ENGINE_HOST_STATUS_SUCCESS) << diagnostic;
        const auto header = ReadHeader(packet);
        EXPECT_GT(header.width, 0);
        EXPECT_GT(header.height, 0);
        EXPECT_EQ(bytes, ENGINE_HOST_FRAME_PACKET_BYTES_FOR(
                             header.width, header.height));
        EXPECT_GT(header.frameId, previous)
            << "the async ring must never serve a frame at or older than the "
               "one it already handed out";
        previous = header.frameId;
    }

    // A consumer that polls again without pumping must be told "no new frame"
    // and must not receive a byte of a stale copy.
    std::vector<uint8_t> untouched(ENGINE_HOST_FRAME_PACKET_MAX_BYTES, 0xCD);
    RuntimeResult idle{};
    EXPECT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_PRESENTATION_FRAME, 2,
                               nullptr, nullptr, nullptr, untouched.data(),
                               static_cast<int32_t>(untouched.size()), &idle), 0);
    EXPECT_EQ(untouched[0], 0xCDu);
}

TEST(EngineHostSceneProjectionObservation, AsyncGameViewUsesTheSharedRingAndDropsStalePixels) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    ProjectionProject project;
    RuntimeResult result{};
    HostLease lease;
    ASSERT_NE(lease.host = EngineHost_Create(&result), nullptr);
    EngineHostHandle host = lease.host;
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, project.root.string().c_str(),
                                           "assets/gp01/manifest.json",
                                           "assets/gp01/Main.scene", &result), 0);
    float gameSize[2] = {320.0f, 180.0f};
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_GAME_VIEW, 1, 0,
                                  nullptr, nullptr, nullptr, gameSize,
                                  &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    std::vector<uint8_t> packet(ENGINE_HOST_FRAME_PACKET_MAX_BYTES, 0xCD);
    uint64_t previous = 0;
    for (int32_t frame = 0; frame < 3; ++frame) {
        RuntimeResult fetch{};
        std::string diagnostic;
        const int32_t bytes = PumpAndFetchAsync(
            host, true, packet, fetch, diagnostic);
        ASSERT_GT(bytes, ENGINE_HOST_FRAME_PACKET_HEADER_BYTES) << diagnostic;
        const auto header = ReadHeader(packet);
        EXPECT_EQ(header.width, 320);
        EXPECT_EQ(header.height, 180);
        EXPECT_GT(header.frameId, previous);
        previous = header.frameId;
    }

    // The PiP ring is independent of the editor viewport ring: fetching the
    // main surface must not consume the Game View copy nor change its ids.
    std::vector<uint8_t> mainPacket(ENGINE_HOST_FRAME_PACKET_MAX_BYTES, 0xCD);
    RuntimeResult mainFetch{};
    std::string mainDiagnostic;
    const int32_t mainBytes =
        PumpAndFetchAsync(host, false, mainPacket, mainFetch, mainDiagnostic);
    ASSERT_GT(mainBytes, ENGINE_HOST_FRAME_PACKET_HEADER_BYTES)
        << mainDiagnostic;
    const auto mainHeader = ReadHeader(mainPacket);
    EXPECT_NE(mainHeader.width, 320);

    // Disabling the PiP tears its surface and ring down: the async fetch must
    // report "no new frame" and leave the caller's buffer untouched.
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_GAME_VIEW, 0, 0,
                                  nullptr, nullptr, nullptr, nullptr,
                                  &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    std::vector<uint8_t> untouched(ENGINE_HOST_FRAME_PACKET_MAX_BYTES, 0xCD);
    RuntimeResult disabled{};
    EXPECT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_GAME_VIEW_FRAME, 1,
                               nullptr, nullptr, nullptr, untouched.data(),
                               static_cast<int32_t>(untouched.size()),
                               &disabled), 0);
    EXPECT_EQ(disabled.status, ENGINE_HOST_STATUS_NO_NEW_FRAME);
    EXPECT_EQ(untouched[0], 0xCDu)
        << "a torn-down PiP surface must not hand out a stale frame";
}

TEST(EngineHostSceneProjectionObservation, AsyncPresentationResizePublishesTheNewSurface) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    ProjectionProject project;
    RuntimeResult result{};
    HostLease lease;
    ASSERT_NE(lease.host = EngineHost_Create(&result), nullptr);
    EngineHostHandle host = lease.host;
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, project.root.string().c_str(),
                                           "assets/gp01/manifest.json",
                                           "assets/gp01/Main.scene", &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    std::vector<uint8_t> packet(ENGINE_HOST_FRAME_PACKET_MAX_BYTES, 0xCD);
    RuntimeResult fetch{};
    std::string diagnostic;
    ASSERT_GT(PumpAndFetchAsync(host, false, packet, fetch, diagnostic),
              ENGINE_HOST_FRAME_PACKET_HEADER_BYTES) << diagnostic;
    const auto before = ReadHeader(packet);
    EXPECT_EQ(before.width, ENGINE_HOST_PRESENTATION_DEFAULT_WIDTH);
    EXPECT_EQ(before.height, ENGINE_HOST_PRESENTATION_DEFAULT_HEIGHT);

    float newSize[2] = {640.0f, 480.0f};
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_SIZE, 0, 0,
                                  nullptr, nullptr, nullptr, newSize,
                                  &result), 0);
    RuntimeResult secondFetch{};
    std::string secondDiagnostic;
    const int32_t second =
        PumpAndFetchAsync(host, false, packet, secondFetch, secondDiagnostic);
    ASSERT_GT(second, ENGINE_HOST_FRAME_PACKET_HEADER_BYTES)
        << secondDiagnostic;
    const auto after = ReadHeader(packet);
    EXPECT_EQ(after.width, 640)
        << "a completed copy from the retired surface must never be served";
    EXPECT_EQ(after.height, 480);
    EXPECT_GT(after.frameId, before.frameId);
}

TEST(EngineHostSceneProjectionObservation, NoProjectStateIsExplicit) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    RuntimeResult result{};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);

    SceneProjectionStateV1 state{};
    EXPECT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_SCENE_PROJECTION_STATE,
                               0, nullptr, nullptr, nullptr,
                               reinterpret_cast<uint8_t*>(&state),
                               sizeof(state), &result), sizeof(state));
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);
    EXPECT_EQ(state.applied_revision, 0u);
    EXPECT_EQ(state.projection_generation, 0u);
    EXPECT_EQ(state.scene_generation, 0u);
    EXPECT_EQ(state.entity_count, 0u);

    RenderFrameMetadataV1 metadata{};
    EXPECT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_RENDER_FRAME_METADATA,
                               0, nullptr, nullptr, nullptr,
                               reinterpret_cast<uint8_t*>(&metadata),
                               sizeof(metadata), &result), sizeof(metadata));
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);
    EXPECT_EQ(metadata.frame_id, 0u);
    EXPECT_EQ(metadata.entity_count, 0u);

    EngineHost_Destroy(host);
}

} // namespace

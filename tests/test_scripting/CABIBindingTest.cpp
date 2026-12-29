/**
 * @file CABIBindingTest.cpp
 * @brief Real C ABI contract checks for the scripting runtime (U2.10).
 *
 * Replaces the former placeholder struct mocks: this suite links the real
 * EngineAgent static library, asserts the frozen C ABI version/layout, drives
 * session/entity creation through the exported C entry points, and verifies
 * that Lua's gameplay transform surface matches the EngineAgentTransform view.
 */
#include <gtest/gtest.h>

#include "Engine/Scripting/GameplayAPI.h"
#include "Engine/Scripting/LuaEngine.h"
#include "Engine/Scripting/ScriptAPI.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/Scene/Scene.h"
#include "engine_agent/capi.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace {

static_assert(std::is_standard_layout_v<EngineAgentCreateDesc>);
static_assert(std::is_trivially_copyable_v<EngineAgentCreateDesc>);
static_assert(std::is_standard_layout_v<EngineAgentErrorInfo>);
static_assert(std::is_trivially_copyable_v<EngineAgentErrorInfo>);
static_assert(std::is_standard_layout_v<EngineAgentTransform>);
static_assert(std::is_trivially_copyable_v<EngineAgentTransform>);
static_assert(sizeof(EngineAgentCreateDesc) == 80, "frozen C ABI layout");
static_assert(sizeof(EngineAgentErrorInfo) == 336, "frozen C ABI layout");
static_assert(sizeof(EngineAgentEntityHandle) == 8);
static_assert(sizeof(EngineAgentTransform) == 36);
static_assert(offsetof(EngineAgentTransform, position) == 0);
static_assert(offsetof(EngineAgentTransform, rotation) == 12);
static_assert(offsetof(EngineAgentTransform, scale) == 24);

} // namespace

TEST(CABITest, EngineAgentAbiVersionAndFrozenLayoutMatch) {
    EXPECT_EQ(EngineAgent_GetAbiVersion(), ENGINE_AGENT_ABI_VERSION);
    EXPECT_EQ(EngineAgent_GetAbiVersion(), (1 << 16) | 11);
    EXPECT_EQ(sizeof(EngineAgentCreateDesc), 80u);
    EXPECT_EQ(offsetof(EngineAgentCreateDesc, actor_tag), 16u);
    EXPECT_EQ(sizeof(EngineAgentErrorInfo), 336u);
    EXPECT_EQ(offsetof(EngineAgentErrorInfo, message), 80u);
    EXPECT_EQ(sizeof(EngineAgentTransform), 36u);
    EXPECT_EQ(ENGINE_AGENT_HANDLE_KIND_ENTITY, 1);
    EXPECT_EQ(ENGINE_AGENT_PERMISSION_ALL, 0x3Fu);

    EXPECT_EQ(EngineAgent_InitCreateDesc(nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EngineAgentCreateDesc desc{};
    ASSERT_EQ(EngineAgent_InitCreateDesc(&desc), ENGINE_AGENT_OK);
    EXPECT_EQ(desc.struct_size, sizeof(EngineAgentCreateDesc));
    EXPECT_EQ(desc.max_entities_per_transaction, 1024u);
    EXPECT_STREQ(desc.actor_tag, "agent:default");

    EngineAgentCreateDesc bad = desc;
    bad.struct_size = sizeof(EngineAgentCreateDesc) - 1;
    EXPECT_EQ(EngineAgent_Create(&bad), nullptr);
    EXPECT_EQ(EngineAgent_Create(nullptr), nullptr);
}

TEST(CABITest, EngineAgentSessionEntitiesAndFailClosedCleanup) {
    EngineAgentCreateDesc desc{};
    ASSERT_EQ(EngineAgent_InitCreateDesc(&desc), ENGINE_AGENT_OK);
    std::memset(desc.actor_tag, 0, sizeof(desc.actor_tag));
    std::strcpy(desc.actor_tag, "agent:script-test");
    desc.permission_mask = ENGINE_AGENT_PERMISSION_READ_ONLY |
                           ENGINE_AGENT_PERMISSION_SCENE_AUTHORING;
    EngineAgentSessionHandle session = EngineAgent_Create(&desc);
    ASSERT_NE(session, nullptr);

    char tag[ENGINE_AGENT_ACTOR_TAG_CAP]{};
    ASSERT_EQ(EngineAgent_GetActorTag(session, tag, sizeof(tag)),
              ENGINE_AGENT_OK);
    EXPECT_STREQ(tag, "agent:script-test");
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 0);

    const EngineAgentEntityHandle entity =
        EngineAgent_CreateEntity(session, "ScriptProbe");
    ASSERT_NE(entity.value, 0u);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 1);
    EXPECT_EQ(EngineAgent_DestroyEntity(session, entity), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 0);
    EXPECT_EQ(EngineAgent_DestroyEntity(session, entity),
              ENGINE_AGENT_ERR_INVALID_HANDLE);

    EngineAgent_Destroy(session);
    // Post-destroy handle access fails closed instead of dereferencing.
    EXPECT_EQ(EngineAgent_GetEntityCount(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
}

TEST(CABITest, LuaGameplayTransformMatchesRuntimeAndAgentTransformLayout) {
    Engine::Scene scene;
    Engine::Scripting::GameplayAPI::SetScene(&scene);
    Engine::Scripting::LuaEngine engine;
    ASSERT_TRUE(engine.Init());
    Engine::Scripting::ScriptAPI::RegisterAll(engine);
    Engine::Scripting::GameplayAPI::RegisterDomains(engine);

    ASSERT_TRUE(engine.RunString(
        "handle = Engine.entity.spawn('AgentViewProbe')\n"
        "assert(handle and handle > 0)\n"
        "assert(Engine.transform.set_position(handle, 1.5, -2.25, 3.0))\n"
        "assert(Engine.transform.set_rotation(handle, 10, 20, 30))\n"
        "assert(Engine.transform.set_scale(handle, 2.0, 2.5, 3.5))\n"))
        << engine.GetLastError().message;

    ASSERT_EQ(scene.GetObjectCount(), 1u);
    const Engine::GameObject* object = scene.GetObjects()[0].get();
    ASSERT_NE(object, nullptr);
    const Engine::Vec3 position = object->GetTransform().GetPosition();
    const Engine::Vec3 rotation = object->GetTransform().GetRotationEuler();
    const Engine::Vec3 scale = object->GetTransform().GetScale();

    // The EngineAgentTransform frozen view must observe the same values when
    // populated through its fixed offsets.
    EngineAgentTransform view{};
    view.position[0] = position.x;
    view.position[1] = position.y;
    view.position[2] = position.z;
    view.rotation[0] = rotation.x;
    view.rotation[1] = rotation.y;
    view.rotation[2] = rotation.z;
    view.scale[0] = scale.x;
    view.scale[1] = scale.y;
    view.scale[2] = scale.z;
    EXPECT_FLOAT_EQ(view.position[0], 1.5f);
    EXPECT_FLOAT_EQ(view.position[1], -2.25f);
    EXPECT_FLOAT_EQ(view.position[2], 3.0f);
    EXPECT_FLOAT_EQ(view.rotation[1], 20.0f);
    EXPECT_FLOAT_EQ(view.scale[2], 3.5f);
    EXPECT_TRUE(engine.RunString("assert(Engine.transform.translate(handle, 0.5, 0, 0))"));
    const Engine::Vec3 moved = object->GetTransform().GetPosition();
    EXPECT_FLOAT_EQ(moved.x, 2.0f);

    engine.Shutdown();
    Engine::Scripting::GameplayAPI::Reset();
}

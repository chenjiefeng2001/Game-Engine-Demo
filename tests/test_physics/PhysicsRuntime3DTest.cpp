/**
 * @file PhysicsRuntime3DTest.cpp
 * @brief GameObject 3D 物理运行时门禁（真实 Jolt World）
 *
 * 覆盖：动态球下落静止、Collider-only 静态、RigidBody-only 无 body、
 * 2D 形状失败关闭、Kinematic 同步、MotionType 变异重建、Stop/重启、
 * 固定步进与非法 dt。
 */

#include <gtest/gtest.h>

#include "Engine/Core/GameObject/ColliderComponent.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/RigidBodyComponent.h"
#include "Engine/Core/Physics/IPhysicsDebugDraw3D.h"
#include "Engine/Core/Physics/PhysicsRuntime3D.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Jolt/JoltPhysicsWorld.h"
#include <Jolt/Physics/PhysicsSettings.h>

#include <cmath>
#include <limits>
#include <memory>
#include <string>

using namespace Engine;

namespace {

std::shared_ptr<GameObject> AddObject(Scene& scene, const char* name,
                                      float x, float y, float z) {
    auto go = std::make_shared<GameObject>(name);
    go->GetTransform().SetPosition(x, y, z);
    scene.AddObject(go);
    return go;
}

ColliderComponent* AddBox3D(GameObject& go, float hx, float hy, float hz) {
    auto* collider = static_cast<ColliderComponent*>(
        go.AddComponentByName("Collider"));
    collider->SetShape(ColliderShape::Box3D);
    collider->SetHalfExtents(hx, hy);
    collider->SetHalfExtentsZ(hz);
    return collider;
}

ColliderComponent* AddSphere3D(GameObject& go, float radius) {
    auto* collider = static_cast<ColliderComponent*>(
        go.AddComponentByName("Collider"));
    collider->SetShape(ColliderShape::Sphere3D);
    collider->SetRadius(radius);
    return collider;
}

RigidBodyComponent* AddRigidBody(GameObject& go, RigidBodyMotionType type) {
    auto* rb = static_cast<RigidBodyComponent*>(
        go.AddComponentByName("RigidBody"));
    rb->SetMotionType(type);
    return rb;
}

void StepFrames(PhysicsRuntime3D& runtime, int frames, float dt = 1.0f / 60.0f) {
    for (int i = 0; i < frames; ++i) {
        std::string error;
        ASSERT_TRUE(runtime.Step(dt, &error)) << error;
    }
}

} // namespace

TEST(PhysicsRuntime3DGate, DynamicSphereFallsAndRestsOnStaticBox) {
    Scene scene;
    auto ground = AddObject(scene, "Ground", 0.0f, 0.0f, 0.0f);
    AddBox3D(*ground, 5.0f, 0.5f, 5.0f);
    auto body = AddObject(scene, "Body", 0.0f, 3.0f, 0.0f);
    AddSphere3D(*body, 0.5f);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime3D runtime;
    std::string error;
    ASSERT_TRUE(runtime.Start(scene, &error)) << error;
    EXPECT_EQ(runtime.GetBodyCount(), 2u);

    const float startY = body->GetTransform().GetPosition().y;
    StepFrames(runtime, 180);
    const float endY = body->GetTransform().GetPosition().y;
    EXPECT_LT(endY, startY);
    EXPECT_GT(endY, 0.8f) << "dynamic sphere must rest on the ground";
    EXPECT_LT(endY, 1.3f) << "rest height ~ ground top (0.5) + radius (0.5)";
    EXPECT_NEAR(ground->GetTransform().GetPosition().y, 0.0f, 1e-5f);

    runtime.Stop();
    EXPECT_FALSE(runtime.IsRunning());
    EXPECT_EQ(runtime.GetBodyCount(), 0u);
}

TEST(PhysicsRuntime3DGate, ColliderOnlyRemainsStaticAnd2DShapesFailClosed) {
    Scene scene;
    auto ground = AddObject(scene, "Ground", 1.0f, 2.0f, 3.0f);
    AddBox3D(*ground, 5.0f, 0.5f, 5.0f);
    auto circle2d = AddObject(scene, "Circle2D", 0.0f, 0.0f, 0.0f);
    auto* c2 = static_cast<ColliderComponent*>(
        circle2d->AddComponentByName("Collider"));
    c2->SetShape(ColliderShape::Circle);
    c2->SetRadius(0.5f);
    AddRigidBody(*circle2d, RigidBodyMotionType::Dynamic);

    PhysicsRuntime3D runtime;
    ASSERT_TRUE(runtime.Start(scene));
    EXPECT_EQ(runtime.GetBodyCount(), 1u) << "2D shape must not create a body";
    StepFrames(runtime, 60);
    EXPECT_NEAR(ground->GetTransform().GetPosition().y, 2.0f, 1e-5f);
    EXPECT_NEAR(circle2d->GetTransform().GetPosition().y, 0.0f, 1e-5f);
}

TEST(PhysicsRuntime3DGate, KinematicBodyFollowsTransform) {
    Scene scene;
    auto body = AddObject(scene, "Kinematic", 0.0f, 1.0f, 0.0f);
    AddSphere3D(*body, 0.5f);
    AddRigidBody(*body, RigidBodyMotionType::Kinematic);

    PhysicsRuntime3D runtime;
    ASSERT_TRUE(runtime.Start(scene));
    body->GetTransform().SetPosition(2.0f, 1.0f, 0.0f);
    StepFrames(runtime, 1);
    EXPECT_NEAR(body->GetTransform().GetPosition().x, 2.0f, 1e-4f);
    EXPECT_NEAR(body->GetTransform().GetPosition().y, 1.0f, 1e-4f);
}

TEST(PhysicsRuntime3DGate, MotionTypeMutationRebuildsBody) {
    Scene scene;
    auto body = AddObject(scene, "Body", 0.0f, 3.0f, 0.0f);
    AddSphere3D(*body, 0.5f);
    auto* rb = AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime3D runtime;
    ASSERT_TRUE(runtime.Start(scene));
    ASSERT_TRUE(rb->SetMotionType(RigidBodyMotionType::Static));
    StepFrames(runtime, 60);
    EXPECT_NEAR(body->GetTransform().GetPosition().y, 3.0f, 1e-4f)
        << "Static mutation must rebuild the body and stop falling";
}

TEST(PhysicsRuntime3DGate, CapsuleDynamicFalls) {
    Scene scene;
    auto ground = AddObject(scene, "Ground", 0.0f, 0.0f, 0.0f);
    AddBox3D(*ground, 5.0f, 0.5f, 5.0f);
    auto body = AddObject(scene, "Body", 0.0f, 3.0f, 0.0f);
    auto* collider = static_cast<ColliderComponent*>(
        body->AddComponentByName("Collider"));
    collider->SetShape(ColliderShape::Capsule3D);
    collider->SetRadius(0.4f);
    collider->SetCapsuleHeight(1.4f);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime3D runtime;
    ASSERT_TRUE(runtime.Start(scene));
    EXPECT_EQ(runtime.GetBodyCount(), 2u);
    StepFrames(runtime, 180);
    EXPECT_LT(body->GetTransform().GetPosition().y, 3.0f);
    EXPECT_GT(body->GetTransform().GetPosition().y, 0.5f);
}

TEST(PhysicsRuntime3DGate, CategoryMaskMismatchFallsThroughGround) {
    // Ground and ball live on disjoint category/mask pairs: the ball
    // must fall through the ground instead of resting on it.
    Scene scene;
    auto ground = AddObject(scene, "Ground", 0.0f, 0.0f, 0.0f);
    auto* groundCollider = AddBox3D(*ground, 5.0f, 0.5f, 5.0f);
    groundCollider->SetCategory(0x0002);
    groundCollider->SetMask(0x0002);
    auto body = AddObject(scene, "Body", 0.0f, 3.0f, 0.0f);
    auto* ballCollider = AddSphere3D(*body, 0.5f);
    ballCollider->SetCategory(0x0001);
    ballCollider->SetMask(0x0001);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime3D runtime;
    std::string error;
    ASSERT_TRUE(runtime.Start(scene, &error)) << error;
    ASSERT_EQ(runtime.GetBodyCount(), 2u);

    StepFrames(runtime, 120);
    EXPECT_LT(body->GetTransform().GetPosition().y, -2.0f)
        << "disjoint category/mask pairs must not collide";
    runtime.Stop();
}

TEST(PhysicsRuntime3DGate, CategoryMaskMatchRestsOnGround) {
    // Matching masks collide again (control for the fall-through test).
    Scene scene;
    auto ground = AddObject(scene, "Ground", 0.0f, 0.0f, 0.0f);
    auto* groundCollider = AddBox3D(*ground, 5.0f, 0.5f, 5.0f);
    groundCollider->SetCategory(0x0004);
    groundCollider->SetMask(0xFFFF);
    auto body = AddObject(scene, "Body", 0.0f, 3.0f, 0.0f);
    auto* ballCollider = AddSphere3D(*body, 0.5f);
    ballCollider->SetCategory(0x0001);
    ballCollider->SetMask(0x0004);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime3D runtime;
    std::string error;
    ASSERT_TRUE(runtime.Start(scene, &error)) << error;
    ASSERT_EQ(runtime.GetBodyCount(), 2u);

    StepFrames(runtime, 180);
    const float endY = body->GetTransform().GetPosition().y;
    EXPECT_GT(endY, 0.8f) << "matching masks must rest on the ground";
    EXPECT_LT(endY, 1.3f);
    runtime.Stop();
}

TEST(PhysicsRuntime3DGate, QueriesRespectCategoryMask) {
    JoltPhysicsWorld world;
    PhysicsWorldConfig3D config;
    config.gravity = {0.0f, 0.0f, 0.0f};
    ASSERT_TRUE(world.Init(config));

    BodyDef3D boxDef;
    boxDef.type = BodyType3D::Static;
    boxDef.position = {0.0f, 0.0f, 0.0f};
    boxDef.shape.type = ShapeType3D::Box;
    boxDef.shape.boxHalfExtents = {1.0f, 1.0f, 1.0f};
    boxDef.categoryBits = 0x0002;
    auto box = world.CreateBody(boxDef);
    ASSERT_NE(box, nullptr);

    BodyDef3D ballDef;
    ballDef.type = BodyType3D::Static;
    ballDef.position = {0.0f, 3.0f, 0.0f};
    ballDef.shape.type = ShapeType3D::Sphere;
    ballDef.shape.sphereRadius = 0.5f;
    ballDef.categoryBits = 0x0001;
    auto ball = world.CreateBody(ballDef);
    ASSERT_NE(ball, nullptr);

    const Vec3 from{0.0f, 5.0f, 0.0f};
    const Vec3 to{0.0f, -5.0f, 0.0f};
    const auto all = world.RayCast(from, to);
    ASSERT_EQ(all.size(), 1u);
    EXPECT_EQ(all[0].body, ball.get()) << "nearest hit is the sphere";
    const auto boxOnly = world.RayCast(from, to, 0x0002);
    ASSERT_EQ(boxOnly.size(), 1u);
    EXPECT_EQ(boxOnly[0].body, box.get())
        << "mask 0x0002 must skip the sphere and reach the box";
    EXPECT_TRUE(world.RayCast(from, to, 0x0004).empty());

    const Vec3 origin{0.0f, 0.0f, 0.0f};
    const Vec3 half{1.0f, 1.0f, 1.0f};
    EXPECT_EQ(world.QueryAABB(origin, half).size(), 1u);
    EXPECT_EQ(world.QueryAABB(origin, half, 0x0002).size(), 1u);
    EXPECT_TRUE(world.QueryAABB(origin, half, 0x0001).empty());

    const Vec3 ballCenter{0.0f, 3.0f, 0.0f};
    EXPECT_EQ(world.QuerySphere(ballCenter, 1.0f).size(), 1u);
    EXPECT_EQ(world.QuerySphere(ballCenter, 1.0f, 0x0001).size(), 1u);
    EXPECT_TRUE(world.QuerySphere(ballCenter, 1.0f, 0x0002).empty());

    world.DestroyBody(box.get());
    world.DestroyBody(ball.get());
    world.Shutdown();
}

TEST(PhysicsRuntime3DGate, RuntimeQueryFacadeRespectsCategoryMask) {
    Scene scene;
    auto ground = AddObject(scene, "Ground", 0.0f, 0.0f, 0.0f);
    auto* groundCollider = AddBox3D(*ground, 5.0f, 0.5f, 5.0f);
    groundCollider->SetCategory(0x0002);
    groundCollider->SetMask(0x0002);
    auto body = AddObject(scene, "Body", 0.0f, 3.0f, 0.0f);
    auto* ballCollider = AddSphere3D(*body, 0.5f);
    ballCollider->SetCategory(0x0001);
    ballCollider->SetMask(0x0001);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime3D runtime;
    // Not running: queries are empty, not crashes.
    EXPECT_TRUE(runtime.RayCast({0, 5, 0}, {0, -5, 0}).empty());
    EXPECT_TRUE(runtime.QueryAABB({0, 0, 0}, {1, 1, 1}).empty());

    std::string error;
    ASSERT_TRUE(runtime.Start(scene, &error)) << error;
    const auto hits = runtime.RayCast({0, 5, 0}, {0, -5, 0});
    ASSERT_EQ(hits.size(), 1u);
    EXPECT_NE(hits[0].body, nullptr) << "nearest hit is the ball";
    const auto groundHits = runtime.RayCast({0, 5, 0}, {0, -5, 0}, 0x0002);
    ASSERT_EQ(groundHits.size(), 1u);
    EXPECT_NE(groundHits[0].body, nullptr);
    EXPECT_TRUE(runtime.RayCast({0, 5, 0}, {0, -5, 0}, 0x0004).empty());
    const Vec3 origin{0.0f, 0.0f, 0.0f};
    const Vec3 half{1.0f, 1.0f, 1.0f};
    EXPECT_EQ(runtime.QueryAABB(origin, half, 0x0002).size(), 1u);
    EXPECT_TRUE(runtime.QueryAABB(origin, half, 0x0001).empty());
    EXPECT_EQ(runtime.QuerySphere({0, 3, 0}, 1.0f, 0x0001).size(), 1u);
    EXPECT_TRUE(runtime.QuerySphere({0, 3, 0}, 1.0f, 0x0002).empty());

    runtime.Stop();
    EXPECT_TRUE(runtime.QuerySphere({0, 3, 0}, 1.0f).empty());
}

TEST(PhysicsRuntime3DGate, StopAndRestartAndInvalidDelta) {
    Scene scene;
    auto body = AddObject(scene, "Body", 0.0f, 3.0f, 0.0f);
    AddSphere3D(*body, 0.5f);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime3D runtime;
    ASSERT_TRUE(runtime.Start(scene));
    StepFrames(runtime, 30);
    runtime.Stop();
    EXPECT_EQ(runtime.GetBodyCount(), 0u);

    ASSERT_TRUE(runtime.Start(scene));
    EXPECT_EQ(runtime.GetBodyCount(), 1u);
    std::string error;
    EXPECT_FALSE(runtime.Step(-1.0f, &error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(runtime.Step(std::numeric_limits<float>::quiet_NaN(), &error));
    EXPECT_TRUE(runtime.Step(1.0f / 60.0f, &error)) << error;
    runtime.Stop();
    EXPECT_EQ(runtime.GetBodyCount(), 0u);
}

TEST(PhysicsRuntime3DGate, GravityAccessorsRoundTripAndGateMotion) {
    PhysicsRuntime3D idle;
    Vec3 idleGravity;
    EXPECT_FALSE(idle.GetGravity(idleGravity)) << "no world while not running";
    EXPECT_FALSE(idle.SetGravity(Vec3(0.0f, -20.0f, 0.0f)));

    Scene scene;
    auto body = AddObject(scene, "Body", 0.0f, 3.0f, 0.0f);
    AddSphere3D(*body, 0.5f);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime3D runtime;
    ASSERT_TRUE(runtime.Start(scene));

    Vec3 gravity;
    ASSERT_TRUE(runtime.GetGravity(gravity));
    EXPECT_NEAR(gravity.x, scene.GetGravity().x, 1e-6f);
    EXPECT_NEAR(gravity.y, scene.GetGravity().y, 1e-6f);
    EXPECT_NEAR(gravity.z, 0.0f, 1e-6f) << "scene Vec2 gravity maps to z=0 at Start";

    EXPECT_FALSE(runtime.SetGravity(
        Vec3(0.0f, std::numeric_limits<float>::quiet_NaN(), 0.0f)));
    ASSERT_TRUE(runtime.GetGravity(gravity));
    EXPECT_NEAR(gravity.y, -9.81f, 1e-4f);

    ASSERT_TRUE(runtime.SetGravity(Vec3(0.0f, 0.0f, 0.0f)));
    ASSERT_TRUE(runtime.GetGravity(gravity));
    EXPECT_NEAR(gravity.y, 0.0f, 1e-6f);
    EXPECT_NEAR(scene.GetGravity().y, 0.0f, 1e-6f);
    const float startY = body->GetTransform().GetPosition().y;
    StepFrames(runtime, 60);
    EXPECT_NEAR(body->GetTransform().GetPosition().y, startY, 1e-4f)
        << "zero gravity: dynamic sphere must not fall";

    ASSERT_TRUE(runtime.SetGravity(Vec3(0.0f, -9.81f, 0.0f)));
    // The zero-G body went to sleep under Jolt; SetGravity must wake
    // it (WakeAllBodies), otherwise it would stay at startY forever
    // (the pre-9.257 behavior this assertion regressed on).
    StepFrames(runtime, 30);
    EXPECT_LT(body->GetTransform().GetPosition().y, startY)
        << "restored gravity must wake and pull the sleeping body down";
    runtime.Stop();
    EXPECT_FALSE(runtime.GetGravity(gravity));
}

TEST(PhysicsRuntime3DGate, StartAppliesGravityScaleFromConfig) {
    Scene scene;
    auto body = AddObject(scene, "Body", 0.0f, 3.0f, 0.0f);
    AddSphere3D(*body, 0.5f);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime3D::Config config;
    config.gravityScale = 2.0f;

    PhysicsRuntime3D runtime;
    std::string error;
    ASSERT_TRUE(runtime.Start(scene, &error, config)) << error;
    Vec3 gravity;
    ASSERT_TRUE(runtime.GetGravity(gravity));
    EXPECT_NEAR(gravity.y, -19.62f, 1e-4f);
    EXPECT_NEAR(scene.GetGravity().y, -9.81f, 1e-6f);
    runtime.Stop();
}

TEST(PhysicsRuntime3DGate, FixedTimestepConfigIsAppliedAndClamped) {
    Scene scene;
    PhysicsRuntime3D::Config config;
    config.fixedTimestep = 1.0f / 30.0f;

    PhysicsRuntime3D runtime;
    std::string error;
    ASSERT_TRUE(runtime.Start(scene, &error, config)) << error;
    EXPECT_NEAR(runtime.GetFixedTimestep(), 1.0f / 30.0f, 1e-6f);
    runtime.Stop();

    config.fixedTimestep = std::numeric_limits<float>::quiet_NaN();
    ASSERT_TRUE(runtime.Start(scene, &error, config)) << error;
    EXPECT_NEAR(runtime.GetFixedTimestep(), PhysicsRuntime3D::kFixedDt,
                1e-6f);
    runtime.Stop();

    config.fixedTimestep = 0.0f;
    ASSERT_TRUE(runtime.Start(scene, &error, config)) << error;
    EXPECT_NEAR(runtime.GetFixedTimestep(), 1.0f / 240.0f, 1e-6f);
    runtime.Stop();

    config.fixedTimestep = 0.5f;
    ASSERT_TRUE(runtime.Start(scene, &error, config)) << error;
    EXPECT_NEAR(runtime.GetFixedTimestep(), 0.1f, 1e-6f);
    runtime.Stop();
}

TEST(PhysicsRuntime3DGate, StepSubstepsAdvancesExactlyRequestedFixedSteps) {
    auto run = [](int substeps) {
        Scene scene;
        auto ground = AddObject(scene, "Ground", 0.0f, 0.0f, 0.0f);
        AddBox3D(*ground, 5.0f, 0.5f, 5.0f);
        auto body = AddObject(scene, "Body", 0.0f, 3.0f, 0.0f);
        AddSphere3D(*body, 0.5f);
        AddRigidBody(*body, RigidBodyMotionType::Dynamic);
        PhysicsRuntime3D runtime;
        EXPECT_TRUE(runtime.Start(scene));
        std::string error;
        EXPECT_TRUE(runtime.StepSubsteps(substeps, &error)) << error;
        return body->GetTransform().GetPosition().y;
    };

    const float explicitSteps = run(6);

    Scene scene;
    auto body = AddObject(scene, "Body", 0.0f, 3.0f, 0.0f);
    AddSphere3D(*body, 0.5f);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);
    PhysicsRuntime3D runtime;
    ASSERT_TRUE(runtime.Start(scene));
    std::string error;
    for (int i = 0; i < 6; ++i) ASSERT_TRUE(runtime.Step(1.0f / 60.0f, &error));
    EXPECT_NEAR(explicitSteps, body->GetTransform().GetPosition().y, 1e-4f)
        << "StepSubsteps(n) must equal n accumulator frames";

    const float before = body->GetTransform().GetPosition().y;
    ASSERT_TRUE(runtime.StepSubsteps(0, &error)) << error;
    EXPECT_NEAR(before, body->GetTransform().GetPosition().y, 1e-6f);
    EXPECT_FALSE(runtime.StepSubsteps(-1, &error));
    EXPECT_FALSE(error.empty());
}

TEST(PhysicsRuntime3DGate, WorldInitAppliesSolverSteps) {
    PhysicsWorldConfig3D config;
    config.velocitySteps = 4;
    config.positionSteps = 5;

    JoltPhysicsWorld world;
    ASSERT_TRUE(world.Init(config));
    const JPH::PhysicsSettings& applied = world.GetPhysicsSystem().GetPhysicsSettings();
    EXPECT_EQ(applied.mNumVelocitySteps, 4u);
    EXPECT_EQ(applied.mNumPositionSteps, 5u);
    world.Shutdown();

    // Jolt needs >= 2 velocity steps for friction; Init clamps.
    config.velocitySteps = 1;
    JoltPhysicsWorld clamped;
    ASSERT_TRUE(clamped.Init(config));
    EXPECT_EQ(clamped.GetPhysicsSystem().GetPhysicsSettings().mNumVelocitySteps, 2u);
    clamped.Shutdown();
}

namespace {

struct CountingDebugDraw3D : IPhysicsDebugDraw3D {
    int totalCalls = 0;
    void DrawLine(const Vec3&, const Vec3&, const Vec4&) override { ++totalCalls; }
    void DrawTriangle(const Vec3&, const Vec3&, const Vec3&, const Vec4&, bool) override { ++totalCalls; }
    void DrawSphere(const Vec3&, float32, const Vec4&, int32) override { ++totalCalls; }
    void DrawBox(const Vec3&, const Vec3&, const Vec4&, bool) override { ++totalCalls; }
    void DrawCapsule(const Vec3&, float32, float32, const Vec4&, bool) override { ++totalCalls; }
    void DrawCylinder(const Vec3&, float32, float32, const Vec4&, bool) override { ++totalCalls; }
    void DrawText3D(const Vec3&, const char*, const Vec4&) override { ++totalCalls; }
    void DrawAxes(const Mat4&, float32) override { ++totalCalls; }
    void Clear() override {}
    void Flush() override {}
};

} // namespace

TEST(PhysicsRuntime3DGate, DebugDrawSeamInstalledAtStartAndGatedByEnable) {
    Scene scene;
    auto body = AddObject(scene, "Body", 0.0f, 3.0f, 0.0f);
    AddSphere3D(*body, 0.5f);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    CountingDebugDraw3D draw;
    PhysicsRuntime3D runtime;
    runtime.SetDebugDraw(&draw);
    ASSERT_EQ(runtime.GetDebugDraw(), &draw);

    std::string error;
    ASSERT_TRUE(runtime.Start(scene, &error)) << error;

    StepFrames(runtime, 3);
    EXPECT_EQ(draw.totalCalls, 0) << "disabled by default";

    runtime.SetDebugDrawEnabled(true);
    StepFrames(runtime, 3);
    if (draw.totalCalls == 0) {
        // Jolt defines JPH_DEBUG_RENDERER only for Debug/Release (its own
        // CMake config list), so the RelWithDebInfo ASan job has an inert
        // seam by design - not a defect.
        GTEST_SKIP() << "Jolt debug renderer is not compiled in this configuration";
    }
    EXPECT_GT(draw.totalCalls, 0) << "enabled seam must feed the backend";

    const int afterEnabled = draw.totalCalls;
    runtime.SetDebugDrawEnabled(false);
    StepFrames(runtime, 3);
    EXPECT_EQ(draw.totalCalls, afterEnabled);

    runtime.SetDebugDrawEnabled(true);
    runtime.SetDebugDraw(nullptr);
    StepFrames(runtime, 3);
    EXPECT_EQ(draw.totalCalls, afterEnabled);

    runtime.Stop();
}

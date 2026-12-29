/**
 * @file PhysicsRuntime2DTest.cpp
 * @brief T-1-C GameObject 2D 物理运行时门禁
 *
 * 使用真实 Box2D World，覆盖：动态刚体步进/碰撞、Collider-only 静态、
 * RigidBody-only 无 body、Kinematic 同步、属性变更重建、对象销毁、
 * Stop/重启与固定步进。
 */

#include <gtest/gtest.h>

#include "Engine/Core/GameObject/ColliderComponent.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/RigidBodyComponent.h"
#include "Engine/Core/Physics/IPhysicsDebugDraw.h"
#include "Engine/Core/Physics/PhysicsRuntime2D.h"
#include "Engine/Core/Scene/Scene.h"

#include <cmath>
#include <limits>
#include <memory>
#include <string>

using namespace Engine;

namespace {

std::shared_ptr<GameObject> AddObject(Scene& scene, const char* name,
                                      float x, float y) {
    auto go = std::make_shared<GameObject>(name);
    go->GetTransform().SetPosition(x, y, 0.0f);
    scene.AddObject(go);
    return go;
}

ColliderComponent* AddBoxCollider(GameObject& go, float halfX, float halfY) {
    auto* collider = static_cast<ColliderComponent*>(
        go.AddComponentByName("Collider"));
    collider->SetShape(ColliderShape::Box);
    collider->SetHalfExtents(halfX, halfY);
    return collider;
}

RigidBodyComponent* AddRigidBody(GameObject& go, RigidBodyMotionType type) {
    auto* rb = static_cast<RigidBodyComponent*>(
        go.AddComponentByName("RigidBody"));
    rb->SetMotionType(type);
    return rb;
}

void StepFrames(PhysicsRuntime2D& runtime, int frames, float dt = 1.0f / 60.0f) {
    for (int i = 0; i < frames; ++i) {
        std::string error;
        ASSERT_TRUE(runtime.Step(dt, &error)) << error;
    }
}

} // namespace

TEST(T1C_PhysicsRuntime, DynamicBodyFallsAndRestsOnStaticGround) {
    Scene scene;
    auto ground = AddObject(scene, "Ground", 0.0f, 0.0f);
    AddBoxCollider(*ground, 5.0f, 0.5f);
    auto body = AddObject(scene, "Body", 0.0f, 3.0f);
    AddBoxCollider(*body, 0.5f, 0.5f);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime2D runtime;
    std::string error;
    ASSERT_TRUE(runtime.Start(scene, &error)) << error;
    EXPECT_EQ(runtime.GetBodyCount(), 2u);

    const float startY = body->GetTransform().GetPosition().y;
    StepFrames(runtime, 120);
    const float endY = body->GetTransform().GetPosition().y;
    EXPECT_LT(endY, startY);
    EXPECT_GT(endY, 0.5f) << "dynamic body must not pass through the ground";
    EXPECT_NEAR(ground->GetTransform().GetPosition().y, 0.0f, 1e-5f);

    runtime.Stop();
    EXPECT_FALSE(runtime.IsRunning());
    EXPECT_EQ(runtime.GetBodyCount(), 0u);
}

TEST(T1C_PhysicsRuntime, ColliderOnlyRemainsStatic) {
    Scene scene;
    auto ground = AddObject(scene, "Ground", 1.0f, 2.0f);
    AddBoxCollider(*ground, 5.0f, 0.5f);

    PhysicsRuntime2D runtime;
    ASSERT_TRUE(runtime.Start(scene));
    EXPECT_EQ(runtime.GetBodyCount(), 1u);
    StepFrames(runtime, 60);
    EXPECT_NEAR(ground->GetTransform().GetPosition().x, 1.0f, 1e-5f);
    EXPECT_NEAR(ground->GetTransform().GetPosition().y, 2.0f, 1e-5f);
}

TEST(T1C_PhysicsRuntime, RigidBodyWithoutColliderCreatesNoBody) {
    Scene scene;
    auto body = AddObject(scene, "BodyOnly", 0.0f, 2.0f);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime2D runtime;
    ASSERT_TRUE(runtime.Start(scene));
    EXPECT_EQ(runtime.GetBodyCount(), 0u);
    StepFrames(runtime, 10);
    EXPECT_NEAR(body->GetTransform().GetPosition().y, 2.0f, 1e-5f);
}

TEST(T1C_PhysicsRuntime, KinematicBodyFollowsTransform) {
    Scene scene;
    auto body = AddObject(scene, "Kinematic", 0.0f, 1.0f);
    AddBoxCollider(*body, 0.5f, 0.5f);
    AddRigidBody(*body, RigidBodyMotionType::Kinematic);

    PhysicsRuntime2D runtime;
    ASSERT_TRUE(runtime.Start(scene));
    body->GetTransform().SetPosition(2.0f, 1.0f, 0.0f);
    StepFrames(runtime, 1);
    EXPECT_NEAR(body->GetTransform().GetPosition().x, 2.0f, 1e-5f);
    EXPECT_NEAR(body->GetTransform().GetPosition().y, 1.0f, 1e-5f);
}

TEST(T1C_PhysicsRuntime, MotionTypeMutationRebuildsBody) {
    Scene scene;
    auto ground = AddObject(scene, "Ground", 0.0f, 0.0f);
    AddBoxCollider(*ground, 5.0f, 0.5f);
    auto body = AddObject(scene, "Body", 0.0f, 3.0f);
    AddBoxCollider(*body, 0.5f, 0.5f);
    auto* rb = AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime2D runtime;
    ASSERT_TRUE(runtime.Start(scene));
    ASSERT_TRUE(rb->SetMotionType(RigidBodyMotionType::Static));
    StepFrames(runtime, 60);
    EXPECT_NEAR(body->GetTransform().GetPosition().y, 3.0f, 1e-5f)
        << "Static mutation must rebuild the body and stop falling";
}

TEST(T1C_PhysicsRuntime, RemoveRigidBodyRevertsToStatic) {
    Scene scene;
    auto body = AddObject(scene, "Body", 0.0f, 3.0f);
    AddBoxCollider(*body, 0.5f, 0.5f);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime2D runtime;
    ASSERT_TRUE(runtime.Start(scene));
    ASSERT_TRUE(body->RemoveComponentByName("RigidBody"));
    StepFrames(runtime, 60);
    EXPECT_NEAR(body->GetTransform().GetPosition().y, 3.0f, 1e-5f);
}

TEST(T1C_PhysicsRuntime, DestroyedObjectIsUnboundWithoutCrash) {
    Scene scene;
    auto ground = AddObject(scene, "Ground", 0.0f, 0.0f);
    AddBoxCollider(*ground, 5.0f, 0.5f);
    auto body = AddObject(scene, "Body", 0.0f, 3.0f);
    AddBoxCollider(*body, 0.5f, 0.5f);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime2D runtime;
    ASSERT_TRUE(runtime.Start(scene));
    EXPECT_EQ(runtime.GetBodyCount(), 2u);
    ASSERT_TRUE(scene.RemoveObject(body.get()));
    body.reset();
    StepFrames(runtime, 10);
    EXPECT_EQ(runtime.GetBodyCount(), 1u);
}

TEST(T1C_PhysicsRuntime, StopAndRestartRebuildsRuntimeState) {
    Scene scene;
    auto body = AddObject(scene, "Body", 0.0f, 3.0f);
    AddBoxCollider(*body, 0.5f, 0.5f);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime2D runtime;
    ASSERT_TRUE(runtime.Start(scene));
    StepFrames(runtime, 30);
    runtime.Stop();
    EXPECT_EQ(runtime.GetBodyCount(), 0u);

    ASSERT_TRUE(runtime.Start(scene));
    EXPECT_EQ(runtime.GetBodyCount(), 1u);
    StepFrames(runtime, 1);
    runtime.Stop();
    EXPECT_EQ(runtime.GetBodyCount(), 0u);
}

TEST(T1C_PhysicsRuntime, StepSubstepsAdvancesExactlyRequestedFixedSteps) {
    auto run = [](int substeps) {
        Scene scene;
        auto ground = AddObject(scene, "Ground", 0.0f, 0.0f);
        AddBoxCollider(*ground, 5.0f, 0.5f);
        auto body = AddObject(scene, "Body", 0.0f, 3.0f);
        AddBoxCollider(*body, 0.5f, 0.5f);
        AddRigidBody(*body, RigidBodyMotionType::Dynamic);
        PhysicsRuntime2D runtime;
        EXPECT_TRUE(runtime.Start(scene));
        std::string error;
        EXPECT_TRUE(runtime.StepSubsteps(substeps, &error)) << error;
        return body->GetTransform().GetPosition().y;
    };

    // 6 explicit substeps at 1/60 s must match 6 accumulator-driven frames.
    const float explicitSteps = run(6);

    Scene scene;
    auto body = AddObject(scene, "Body", 0.0f, 3.0f);
    AddBoxCollider(*body, 0.5f, 0.5f);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);
    PhysicsRuntime2D runtime;
    ASSERT_TRUE(runtime.Start(scene));
    std::string error;
    for (int i = 0; i < 6; ++i) ASSERT_TRUE(runtime.Step(1.0f / 60.0f, &error));
    EXPECT_NEAR(explicitSteps, body->GetTransform().GetPosition().y, 1e-4f)
        << "StepSubsteps(n) must equal n accumulator frames";

    // Zero substeps is a no-op; negative counts fail cleanly.
    const float before = body->GetTransform().GetPosition().y;
    ASSERT_TRUE(runtime.StepSubsteps(0, &error)) << error;
    EXPECT_NEAR(before, body->GetTransform().GetPosition().y, 1e-6f);
    EXPECT_FALSE(runtime.StepSubsteps(-1, &error));
    EXPECT_FALSE(error.empty());
}

TEST(T1C_PhysicsRuntime, StepSubstepsClampsToMaxSubSteps) {
    Scene scene;
    auto body = AddObject(scene, "Body", 0.0f, 3.0f);
    AddBoxCollider(*body, 0.5f, 0.5f);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime2D runtime;
    ASSERT_TRUE(runtime.Start(scene));
    std::string error;
    // 100 requested substeps must clamp to kMaxSubSteps.
    ASSERT_TRUE(runtime.StepSubsteps(100, &error)) << error;
    const float clampedY = body->GetTransform().GetPosition().y;

    PhysicsRuntime2D reference;
    Scene refScene;
    auto refBody = AddObject(refScene, "Body", 0.0f, 3.0f);
    AddBoxCollider(*refBody, 0.5f, 0.5f);
    AddRigidBody(*refBody, RigidBodyMotionType::Dynamic);
    ASSERT_TRUE(reference.Start(refScene));
    ASSERT_TRUE(reference.StepSubsteps(PhysicsRuntime2D::kMaxSubSteps, &error))
        << error;
    EXPECT_NEAR(clampedY, refBody->GetTransform().GetPosition().y, 1e-6f);
}

TEST(T1C_PhysicsRuntime, FixedStepIsIndependentOfFrameDelta) {
    auto run = [](float frameDt, int frames) {
        Scene scene;
        auto ground = AddObject(scene, "Ground", 0.0f, 0.0f);
        AddBoxCollider(*ground, 5.0f, 0.5f);
        auto body = AddObject(scene, "Body", 0.0f, 3.0f);
        AddBoxCollider(*body, 0.5f, 0.5f);
        AddRigidBody(*body, RigidBodyMotionType::Dynamic);
        PhysicsRuntime2D runtime;
        EXPECT_TRUE(runtime.Start(scene));
        for (int i = 0; i < frames; ++i) {
            std::string error;
            EXPECT_TRUE(runtime.Step(frameDt, &error)) << error;
        }
        return body->GetTransform().GetPosition().y;
    };

    const float a = run(1.0f / 60.0f, 60);
    const float b = run(1.0f / 120.0f, 120);
    EXPECT_NEAR(a, b, 2e-3f)
        << "same elapsed time must produce the same fixed-step result";
}

TEST(T1C_PhysicsRuntime, InvalidDeltaFailsCleanlyAndRuntimeRecovers) {
    Scene scene;
    auto body = AddObject(scene, "Body", 0.0f, 3.0f);
    AddBoxCollider(*body, 0.5f, 0.5f);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime2D runtime;
    ASSERT_TRUE(runtime.Start(scene));
    std::string error;
    EXPECT_FALSE(runtime.Step(-1.0f, &error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(runtime.Step(std::numeric_limits<float>::quiet_NaN(), &error));
    EXPECT_FALSE(error.empty());
    EXPECT_TRUE(runtime.Step(1.0f / 60.0f, &error)) << error;
    EXPECT_EQ(runtime.GetBodyCount(), 1u);
}

TEST(T1C_PhysicsRuntime, GravityAccessorsRoundTripAndGateMotion) {
    PhysicsRuntime2D idle;
    Vec2 idleGravity;
    EXPECT_FALSE(idle.GetGravity(idleGravity)) << "no world while not running";
    EXPECT_FALSE(idle.SetGravity(Vec2(0.0f, -20.0f)));

    Scene scene;
    auto body = AddObject(scene, "Body", 0.0f, 3.0f);
    AddBoxCollider(*body, 0.5f, 0.5f);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime2D runtime;
    ASSERT_TRUE(runtime.Start(scene));

    Vec2 gravity;
    ASSERT_TRUE(runtime.GetGravity(gravity));
    EXPECT_NEAR(gravity.x, scene.GetGravity().x, 1e-6f);
    EXPECT_NEAR(gravity.y, scene.GetGravity().y, 1e-6f);

    // NaN/inf rejected, value unchanged.
    EXPECT_FALSE(runtime.SetGravity(Vec2(0.0f, std::numeric_limits<float>::quiet_NaN())));
    ASSERT_TRUE(runtime.GetGravity(gravity));
    EXPECT_NEAR(gravity.y, scene.GetGravity().y, 1e-6f);

    // Zero-G round-trips to world and scene, and the body stops falling.
    ASSERT_TRUE(runtime.SetGravity(Vec2(0.0f, 0.0f)));
    ASSERT_TRUE(runtime.GetGravity(gravity));
    EXPECT_NEAR(gravity.y, 0.0f, 1e-6f);
    EXPECT_NEAR(scene.GetGravity().y, 0.0f, 1e-6f);
    const float startY = body->GetTransform().GetPosition().y;
    StepFrames(runtime, 60);
    EXPECT_NEAR(body->GetTransform().GetPosition().y, startY, 1e-5f)
        << "zero gravity: dynamic body must not fall";

    // Restoring scene gravity resumes falling (write-back survives restart).
    ASSERT_TRUE(runtime.SetGravity(Vec2(0.0f, -9.81f)));
    runtime.Stop();
    EXPECT_FALSE(runtime.GetGravity(gravity));
    ASSERT_TRUE(runtime.Start(scene));
    ASSERT_TRUE(runtime.GetGravity(gravity));
    EXPECT_NEAR(gravity.y, -9.81f, 1e-6f);
    StepFrames(runtime, 30);
    EXPECT_LT(body->GetTransform().GetPosition().y, startY);
    runtime.Stop();
}

TEST(T1C_PhysicsRuntime, StartAppliesGravityScaleFromConfig) {
    Scene scene;
    auto body = AddObject(scene, "Body", 0.0f, 3.0f);
    AddBoxCollider(*body, 0.5f, 0.5f);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    PhysicsRuntime2D::Config config;
    config.gravityScale = 2.0f;
    config.velocityIterations = 4;
    config.positionIterations = 2;

    PhysicsRuntime2D runtime;
    std::string error;
    ASSERT_TRUE(runtime.Start(scene, &error, config)) << error;
    Vec2 gravity;
    ASSERT_TRUE(runtime.GetGravity(gravity));
    EXPECT_NEAR(gravity.y, -19.62f, 1e-4f);
    EXPECT_NEAR(scene.GetGravity().y, -9.81f, 1e-6f)
        << "scale applies to the world; the scene value is untouched";
    runtime.Stop();

    // Non-finite scale sanitizes back to 1.
    config.gravityScale = std::numeric_limits<float>::quiet_NaN();
    ASSERT_TRUE(runtime.Start(scene, &error, config)) << error;
    ASSERT_TRUE(runtime.GetGravity(gravity));
    EXPECT_NEAR(gravity.y, -9.81f, 1e-4f);
    runtime.Stop();
}

TEST(T1C_PhysicsRuntime, FixedTimestepConfigIsAppliedAndClamped) {
    Scene scene;
    PhysicsRuntime2D::Config config;
    config.fixedTimestep = 1.0f / 30.0f;

    PhysicsRuntime2D runtime;
    std::string error;
    ASSERT_TRUE(runtime.Start(scene, &error, config)) << error;
    EXPECT_NEAR(runtime.GetFixedTimestep(), 1.0f / 30.0f, 1e-6f);
    runtime.Stop();

    // Non-finite falls back to the documented default.
    config.fixedTimestep = std::numeric_limits<float>::quiet_NaN();
    ASSERT_TRUE(runtime.Start(scene, &error, config)) << error;
    EXPECT_NEAR(runtime.GetFixedTimestep(), PhysicsRuntime2D::kFixedDt,
                1e-6f);
    runtime.Stop();

    // Sub-millisecond steps clamp up, oversized steps clamp down.
    config.fixedTimestep = 0.0f;
    ASSERT_TRUE(runtime.Start(scene, &error, config)) << error;
    EXPECT_NEAR(runtime.GetFixedTimestep(), 1.0f / 240.0f, 1e-6f);
    runtime.Stop();

    config.fixedTimestep = 0.5f;
    ASSERT_TRUE(runtime.Start(scene, &error, config)) << error;
    EXPECT_NEAR(runtime.GetFixedTimestep(), 0.1f, 1e-6f);
    runtime.Stop();
}

namespace {

struct CountingDebugDraw2D : IPhysicsDebugDraw {
    int totalCalls = 0;
    uint32_t flags = DebugDraw_All;
    void DrawPolygon(const Vec2*, int32, const DebugColor&) override { ++totalCalls; }
    void DrawSolidPolygon(const Vec2*, int32, const DebugColor&) override { ++totalCalls; }
    void DrawCircle(const Vec2&, float32, const DebugColor&) override { ++totalCalls; }
    void DrawSolidCircle(const Vec2&, float32, const Vec2&, const DebugColor&) override { ++totalCalls; }
    void DrawSegment(const Vec2&, const Vec2&, const DebugColor&) override { ++totalCalls; }
    void DrawTransform(const Vec2&, float32) override { ++totalCalls; }
    void DrawPoint(const Vec2&, float32, const DebugColor&) override { ++totalCalls; }
    void SetFlags(uint32 value) override { flags = value; }
    uint32_t GetFlags() const override { return flags; }
};

} // namespace

TEST(T1C_PhysicsRuntime, DebugDrawSeamInstalledAtStartAndGatedByEnable) {
    Scene scene;
    auto body = AddObject(scene, "Body", 0.0f, 3.0f);
    AddBoxCollider(*body, 0.5f, 0.5f);
    AddRigidBody(*body, RigidBodyMotionType::Dynamic);

    CountingDebugDraw2D draw;
    PhysicsRuntime2D runtime;
    runtime.SetDebugDraw(&draw);
    ASSERT_EQ(runtime.GetDebugDraw(), &draw);

    std::string error;
    ASSERT_TRUE(runtime.Start(scene, &error)) << error;

    // Disabled by default: stepping submits nothing.
    StepFrames(runtime, 3);
    EXPECT_EQ(draw.totalCalls, 0);

    runtime.SetDebugDrawEnabled(true);
    StepFrames(runtime, 3);
    EXPECT_GT(draw.totalCalls, 0) << "enabled seam must feed the backend";

    const int afterEnabled = draw.totalCalls;
    runtime.SetDebugDrawEnabled(false);
    StepFrames(runtime, 3);
    EXPECT_EQ(draw.totalCalls, afterEnabled);

    // Uninstall while enabled: no further calls, no dangling backend.
    runtime.SetDebugDrawEnabled(true);
    runtime.SetDebugDraw(nullptr);
    EXPECT_EQ(runtime.GetDebugDraw(), nullptr);
    StepFrames(runtime, 3);
    EXPECT_EQ(draw.totalCalls, afterEnabled);

    runtime.Stop();
}

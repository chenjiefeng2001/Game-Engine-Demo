#include "Engine/Core/Physics/PhysicsRuntime3D.h"

#include "Engine/Core/GameObject/ColliderComponent.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/Physics/IPhysicsBody3D.h"
#include "Engine/Core/Physics/PhysicsColliderAdapter3D.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Jolt/JoltPhysicsWorld.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <utility>

namespace Engine {

namespace {

    void CollectObjects(const GameObject& go,
                        std::vector<std::shared_ptr<GameObject>>& out) {
        for (const auto& child : go.GetChildren()) {
            if (!child) continue;
            out.push_back(child);
            CollectObjects(*child, out);
        }
    }

    std::vector<std::shared_ptr<GameObject>> SnapshotScene(Scene& scene) {
        std::vector<std::shared_ptr<GameObject>> objects;
        for (const auto& object : scene.GetObjects()) {
            if (!object) continue;
            objects.push_back(object);
            CollectObjects(*object, objects);
        }
        return objects;
    }

} // namespace

PhysicsRuntime3D::PhysicsRuntime3D() = default;

PhysicsRuntime3D::~PhysicsRuntime3D() {
    Stop();
}

bool PhysicsRuntime3D::Start(Scene& scene, std::string* error) {
    return Start(scene, error, Config{});
}

bool PhysicsRuntime3D::Start(Scene& scene, std::string* error,
                             const Config& runtimeConfig) {
    Stop();
    m_LastError.clear();

    // Same sanitization contract as the 2D runtime.
    const auto clampIterations = [](int32 value) {
        return (std::max)(1, (std::min)(128, value));
    };
    float32 gravityScale = runtimeConfig.gravityScale;
    if (!std::isfinite(gravityScale)) gravityScale = 1.0f;
    gravityScale = (std::max)(0.0f, (std::min)(10.0f, gravityScale));

    // Fixed step sanitization mirrors the 2D runtime: non-finite falls back
    // to 1/60, otherwise clamp to [1/240, 1/10].
    float32 fixedDt = runtimeConfig.fixedTimestep;
    if (!std::isfinite(fixedDt)) fixedDt = kFixedDt;
    fixedDt = (std::max)(1.0f / 240.0f, (std::min)(0.1f, fixedDt));
    m_FixedStepDt = fixedDt;

    PhysicsWorldConfig3D config;
    const Vec2 gravity2d = scene.GetGravity();
    config.gravity = {gravity2d.x * gravityScale,
                      gravity2d.y * gravityScale, 0.0f};
    config.velocitySteps = clampIterations(runtimeConfig.velocityIterations);
    config.positionSteps = clampIterations(runtimeConfig.positionIterations);

    auto world = std::make_shared<JoltPhysicsWorld>();
    if (!world || !world->Init(config)) {
        m_LastError = "cannot create 3D physics world";
        if (error) *error = m_LastError;
        return false;
    }

    auto adapter = std::make_unique<PhysicsColliderAdapter3D>();
    adapter->SetWorld(world);
    m_World = std::move(world);
    if (m_DebugDraw) m_World->SetDebugDraw(m_DebugDraw);
    m_Adapter = std::move(adapter);
    m_Scene = &scene;
    m_Accumulator = 0.0f;
    m_Running = true;

    RefreshObservations();
    return true;
}

void PhysicsRuntime3D::Stop() {
    if (m_Adapter) {
        for (auto& weak : m_Observed) {
            if (auto object = weak.lock())
                m_Adapter->UnobserveGameObject(*object);
        }
        m_Adapter->ReleaseWorld();
        m_Adapter.reset();
    }
    // Uninstall before the world dies (see PhysicsRuntime2D::Stop).
    if (m_World) m_World->SetDebugDraw(nullptr);
    if (m_World)
        m_World.reset(); // destructor runs Shutdown in safe order

    m_Observed.clear();
    m_Accumulator = 0.0f;
    m_Scene = nullptr;
    m_Running = false;
}

bool PhysicsRuntime3D::Step(float32 realDt, std::string* error) {
    if (!m_Running || !m_World || !m_Adapter) {
        m_LastError = "physics3D runtime is not running";
        if (error) *error = m_LastError;
        return false;
    }
    if (!std::isfinite(realDt) || realDt < 0.0f) {
        m_LastError = "invalid physics frame delta";
        if (error) *error = m_LastError;
        return false;
    }

    m_Accumulator += (std::min)(realDt, kMaxFrameDt);
    int32 steps = static_cast<int32>(m_Accumulator / m_FixedStepDt);
    steps = (std::min)(steps, kMaxSubSteps);
    m_Accumulator -= static_cast<float32>(steps) * m_FixedStepDt;
    if (m_Accumulator < 0.0f) m_Accumulator = 0.0f;
    return StepSubsteps(steps, error);
}

bool PhysicsRuntime3D::StepSubsteps(int32 steps, std::string* error) {
    if (!m_Running || !m_World || !m_Adapter) {
        m_LastError = "physics3D runtime is not running";
        if (error) *error = m_LastError;
        return false;
    }
    if (steps < 0) {
        m_LastError = "invalid physics3D substep count";
        if (error) *error = m_LastError;
        return false;
    }

    RefreshObservations();

    const auto debugDrawIfEnabled = [&] {
        if (m_DebugDrawEnabled && m_DebugDraw) m_World->DebugDraw();
    };

    const int32 applied = (std::min)(steps, kMaxSubSteps);
    if (applied <= 0) {
        debugDrawIfEnabled();
        return true;
    }

    SyncKinematicBodies();
    for (int32 i = 0; i < applied; ++i)
        m_World->Step(m_FixedStepDt, 1);

    SyncPhysicsToTransforms();
    debugDrawIfEnabled();
    return true;
}

bool PhysicsRuntime3D::GetGravity(Vec3& out) const {
    if (!m_Running || !m_World) return false;
    out = m_World->GetGravity();
    return true;
}

bool PhysicsRuntime3D::SetGravity(const Vec3& gravity) {
    if (!m_Running || !m_World) return false;
    if (!std::isfinite(gravity.x) || !std::isfinite(gravity.y) ||
        !std::isfinite(gravity.z)) return false;
    m_World->SetGravity(gravity);
    m_World->WakeAllBodies(); // Jolt gravity alone does not wake sleepers
    if (m_Scene) m_Scene->SetGravity(Vec2(gravity.x, gravity.y));
    return true;
}

void PhysicsRuntime3D::SetDebugDraw(IPhysicsDebugDraw3D* draw) {
    m_DebugDraw = draw;
    if (m_Running && m_World) m_World->SetDebugDraw(draw);
}

size_t PhysicsRuntime3D::GetBodyCount() const {
    return m_Adapter ? m_Adapter->GetBodyCount() : 0u;
}

std::vector<RayCastResult3D> PhysicsRuntime3D::RayCast(const Vec3& from,
                                                       const Vec3& to,
                                                       uint16 categoryMask) {
    if (!m_Running || !m_World)
        return {};
    return m_World->RayCast(from, to, categoryMask);
}

std::vector<IPhysicsBody3D*> PhysicsRuntime3D::QueryAABB(
    const Vec3& center, const Vec3& halfSize, uint16 categoryMask) {
    if (!m_Running || !m_World)
        return {};
    return m_World->QueryAABB(center, halfSize, categoryMask);
}

std::vector<IPhysicsBody3D*> PhysicsRuntime3D::QuerySphere(
    const Vec3& center, float32 radius, uint16 categoryMask) {
    if (!m_Running || !m_World)
        return {};
    return m_World->QuerySphere(center, radius, categoryMask);
}

void PhysicsRuntime3D::RefreshObservations() {
    if (!m_Scene || !m_Adapter) return;

    const auto objects = SnapshotScene(*m_Scene);
    std::unordered_set<GameObject*> live;
    live.reserve(objects.size());
    for (const auto& object : objects) live.insert(object.get());

    m_Observed.erase(
        std::remove_if(m_Observed.begin(), m_Observed.end(),
                       [&live](const std::weak_ptr<GameObject>& weak) {
                           auto object = weak.lock();
                           return !object ||
                                  live.find(object.get()) == live.end();
                       }),
        m_Observed.end());

    std::unordered_set<GameObject*> observed;
    observed.reserve(m_Observed.size());
    for (const auto& weak : m_Observed) {
        if (auto object = weak.lock()) observed.insert(object.get());
    }

    for (const auto& object : objects) {
        GameObject* raw = object.get();
        if (observed.find(raw) != observed.end()) continue;
        m_Adapter->ObserveGameObject(*object);
        m_Observed.push_back(object);
    }
}

void PhysicsRuntime3D::SyncKinematicBodies() {
    for (const auto& weak : m_Observed) {
        auto object = weak.lock();
        if (!object) continue;
        auto* collider = dynamic_cast<ColliderComponent*>(
            object->GetComponentByName("Collider"));
        if (!collider) continue;
        IPhysicsBody3D* body = m_Adapter->GetBody(*collider);
        if (!body || body->GetType() != BodyType3D::Kinematic) continue;
        body->SetPosition(object->GetTransform().GetPosition());
        body->SetRotation(object->GetTransform().GetRotationEuler());
    }
}

void PhysicsRuntime3D::SyncPhysicsToTransforms() {
    for (const auto& weak : m_Observed) {
        auto object = weak.lock();
        if (!object) continue;
        auto* collider = dynamic_cast<ColliderComponent*>(
            object->GetComponentByName("Collider"));
        if (!collider) continue;
        IPhysicsBody3D* body = m_Adapter->GetBody(*collider);
        if (!body || body->GetType() == BodyType3D::Static) continue;
        const Vec3 position = body->GetPosition();
        object->GetTransform().SetPosition(position.x, position.y,
                                           position.z);
        object->GetTransform().SetRotationQuat(body->GetRotationQuat());
    }
}

} // namespace Engine

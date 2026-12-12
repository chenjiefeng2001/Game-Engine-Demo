#include "Engine/Core/Physics/PhysicsColliderAdapter3D.h"

#include "Engine/Core/GameObject/ColliderComponent.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/RigidBodyComponent.h"
#include "Engine/Core/Log.h"
#include "Engine/Core/Physics/IPhysicsBody3D.h"
#include "Engine/Core/Physics/IPhysicsWorld3D.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Engine {

namespace {

    BodyType3D ToBodyType3D(RigidBodyMotionType type) {
        switch (type) {
            case RigidBodyMotionType::Static:    return BodyType3D::Static;
            case RigidBodyMotionType::Kinematic: return BodyType3D::Kinematic;
            case RigidBodyMotionType::Dynamic:   return BodyType3D::Dynamic;
        }
        return BodyType3D::Static;
    }

    bool IsValidColliderGeometry3D(const ColliderComponent& collider) {
        switch (collider.GetShape()) {
            case ColliderShape::Sphere3D:
                return collider.GetRadius() > 0.0f &&
                       std::isfinite(collider.GetRadius());
            case ColliderShape::Box3D:
                return collider.GetHalfExtentsX() > 0.0f &&
                       collider.GetHalfExtentsY() > 0.0f &&
                       collider.GetHalfExtentsZ() > 0.0f;
            case ColliderShape::Capsule3D:
                return collider.GetRadius() > 0.0f &&
                       collider.GetCapsuleHeight() > 0.0f;
            default:
                return false; // 2D shapes belong to the 2D runtime
        }
    }

} // namespace

    PhysicsColliderAdapter3D::~PhysicsColliderAdapter3D() {
        Clear();
    }

    void PhysicsColliderAdapter3D::SetWorld(
        std::shared_ptr<IPhysicsWorld3D> world) {
        Clear();
        m_World = std::move(world);
    }

    void PhysicsColliderAdapter3D::ReleaseWorld() {
        Clear();
        m_World.reset();
    }

    bool PhysicsColliderAdapter3D::Bind(const ColliderComponent& collider) {
        return BindInternal(collider, BuildBodyDef3D(collider),
                            collider.IsEnabled());
    }

    bool PhysicsColliderAdapter3D::BindGameObject(
        const ColliderComponent& collider) {
        const GameObject* owner = collider.GetOwner();
        if (!owner) return Bind(collider);

        const auto* rigidBody = dynamic_cast<const RigidBodyComponent*>(
            owner->GetComponentByName("RigidBody"));
        const Vec3 position = owner->GetTransform().GetPosition();
        const Vec3 euler = owner->GetTransform().GetRotationEuler();
        const BodyDef3D def =
            BuildBodyDef3D(collider, rigidBody, position, euler);
        const bool active =
            collider.IsEnabled() && (!rigidBody || rigidBody->IsEnabled());
        return BindInternal(collider, def, active);
    }

    bool PhysicsColliderAdapter3D::BindStaticGameObject(
        const ColliderComponent& collider) {
        const GameObject* owner = collider.GetOwner();
        if (!owner) return Bind(collider);
        BodyDef3D def = BuildBodyDef3D(collider);
        def.position = owner->GetTransform().GetPosition();
        def.rotation = owner->GetTransform().GetRotationEuler();
        return BindInternal(collider, def, collider.IsEnabled());
    }

    bool PhysicsColliderAdapter3D::BindInternal(
        const ColliderComponent& collider, const BodyDef3D& def,
        bool active) {
        if (!m_World) {
            Log::Warn("[PhysicsColliderAdapter3D] Bind failed: no Physics3D "
                      "World bound (SetWorld first)");
            return false;
        }
        if (!IsValidColliderGeometry3D(collider)) {
            Log::Warn("[PhysicsColliderAdapter3D] Bind failed: invalid or "
                      "non-3D geometry (no ghost body created)");
            return false;
        }
        if (m_Bodies.find(&collider) != m_Bodies.end()) {
            Log::Warn("[PhysicsColliderAdapter3D] Bind failed: already bound");
            return false;
        }

        std::shared_ptr<IPhysicsBody3D> body = m_World->CreateBody(def);
        if (!body) {
            Log::Warn("[PhysicsColliderAdapter3D] Bind failed: physics "
                      "world rejected BodyDef3D");
            return false;
        }
        // JoltPhysicsWorld ignores def.rotation at creation; apply here.
        if (def.rotation.x != 0.0f || def.rotation.y != 0.0f ||
            def.rotation.z != 0.0f)
            body->SetRotation(def.rotation);
        body->SetActive(active);

        Track(collider);
        m_Bodies[&collider] = std::move(body);
        return true;
    }

    void PhysicsColliderAdapter3D::Track(const ColliderComponent& collider) {
        if (std::find(m_Tracked.begin(), m_Tracked.end(), &collider) ==
            m_Tracked.end())
            m_Tracked.push_back(&collider);
    }

    void PhysicsColliderAdapter3D::Unbind(const ColliderComponent& collider) {
        auto it = m_Bodies.find(&collider);
        if (it != m_Bodies.end()) {
            if (m_World) m_World->DestroyBody(it->second.get());
            m_Bodies.erase(it);
        }
        auto tr = std::find(m_Tracked.begin(), m_Tracked.end(), &collider);
        if (tr != m_Tracked.end()) m_Tracked.erase(tr);
    }

    void PhysicsColliderAdapter3D::Rebuild(const ColliderComponent& collider) {
        if (!m_World) return;
        Unbind(collider);
        Bind(collider);
    }

    void PhysicsColliderAdapter3D::RebuildGameObject(
        const ColliderComponent& collider) {
        if (!m_World) return;
        Unbind(collider);
        BindGameObject(collider);
    }

    void PhysicsColliderAdapter3D::Clear() {
        for (auto& [comp, body] : m_Bodies) {
            (void)comp;
            if (m_World) m_World->DestroyBody(body.get());
        }
        m_Bodies.clear();
    }

    void PhysicsColliderAdapter3D::RebuildAll() {
        if (!m_World) return;
        const std::vector<const ColliderComponent*> tracked = m_Tracked;
        for (const ColliderComponent* comp : tracked)
            RebuildGameObject(*comp);
    }

    void PhysicsColliderAdapter3D::InstallMutationHook(
        ColliderComponent& collider) {
        collider.SetMutationHook([this](ColliderComponent& c, const char* prop) {
            if (std::strcmp(prop, "enabled") == 0) {
                if (IPhysicsBody3D* body = GetBody(c))
                    body->SetActive(c.IsEnabled());
                return;
            }
            RebuildGameObject(c);
        });
    }

    void PhysicsColliderAdapter3D::InstallRigidBodyMutationHook(
        RigidBodyComponent& rigidBody) {
        rigidBody.SetMutationHook(
            [this](RigidBodyComponent& rb, const char* /*prop*/) {
                GameObject* owner = rb.GetOwner();
                if (!owner || owner->IsBeingDestroyed()) return;
                auto* collider = dynamic_cast<ColliderComponent*>(
                    owner->GetComponentByName("Collider"));
                if (collider) RebuildGameObject(*collider);
            });
    }

    void PhysicsColliderAdapter3D::ObserveGameObject(GameObject& go) {
        for (const auto& obs : m_Observations) {
            if (obs.go == &go) return;
        }

        const uint32 listenerId = go.AddComponentLifecycleListener(
            [this](Component& comp, bool attached) {
                GameObject* owner = comp.GetOwner();
                if (auto* collider =
                        dynamic_cast<ColliderComponent*>(&comp)) {
                    if (attached) {
                        Track(*collider);
                        InstallMutationHook(*collider);
                        BindGameObject(*collider);
                    } else {
                        Unbind(*collider);
                        collider->SetMutationHook(nullptr);
                    }
                    return;
                }
                if (auto* rigidBody =
                        dynamic_cast<RigidBodyComponent*>(&comp)) {
                    if (attached) {
                        InstallRigidBodyMutationHook(*rigidBody);
                        if (owner && !owner->IsBeingDestroyed()) {
                            if (auto* collider = dynamic_cast<ColliderComponent*>(
                                    owner->GetComponentByName("Collider"))) {
                                RebuildGameObject(*collider);
                            }
                        }
                    } else {
                        rigidBody->SetMutationHook(nullptr);
                        if (owner && !owner->IsBeingDestroyed()) {
                            if (auto* collider = dynamic_cast<ColliderComponent*>(
                                    owner->GetComponentByName("Collider"))) {
                                Unbind(*collider);
                                BindStaticGameObject(*collider);
                            }
                        }
                    }
                }
            });
        m_Observations.push_back({&go, listenerId});

        if (auto* comp = go.GetComponentByName("RigidBody")) {
            if (auto* rigidBody = dynamic_cast<RigidBodyComponent*>(comp))
                InstallRigidBodyMutationHook(*rigidBody);
        }
        if (auto* comp = go.GetComponentByName("Collider")) {
            if (auto* collider = dynamic_cast<ColliderComponent*>(comp)) {
                Track(*collider);
                InstallMutationHook(*collider);
                BindGameObject(*collider);
            }
        }
    }

    void PhysicsColliderAdapter3D::UnobserveGameObject(GameObject& go) {
        for (auto it = m_Observations.begin(); it != m_Observations.end();
             ++it) {
            if (it->go != &go) continue;
            go.RemoveComponentLifecycleListener(it->listenerId);
            if (auto* comp = go.GetComponentByName("RigidBody")) {
                if (auto* rigidBody = dynamic_cast<RigidBodyComponent*>(comp))
                    rigidBody->SetMutationHook(nullptr);
            }
            if (auto* comp = go.GetComponentByName("Collider")) {
                if (auto* collider = dynamic_cast<ColliderComponent*>(comp)) {
                    collider->SetMutationHook(nullptr);
                    Unbind(*collider);
                }
            }
            m_Observations.erase(it);
            return;
        }
    }

    bool PhysicsColliderAdapter3D::IsBound(
        const ColliderComponent& collider) const {
        return m_Bodies.find(&collider) != m_Bodies.end();
    }

    IPhysicsBody3D* PhysicsColliderAdapter3D::GetBody(
        const ColliderComponent& collider) const {
        auto it = m_Bodies.find(&collider);
        return it != m_Bodies.end() ? it->second.get() : nullptr;
    }

    BodyDef3D PhysicsColliderAdapter3D::BuildBodyDef3D(
        const ColliderComponent& collider) {
        BodyDef3D def;
        def.type = BodyType3D::Static;
        switch (collider.GetShape()) {
            case ColliderShape::Sphere3D:
                def.shape.type = ShapeType3D::Sphere;
                def.shape.sphereRadius = collider.GetRadius();
                break;
            case ColliderShape::Box3D:
                def.shape.type = ShapeType3D::Box;
                def.shape.boxHalfExtents = {
                    collider.GetHalfExtentsX(), collider.GetHalfExtentsY(),
                    collider.GetHalfExtentsZ()};
                break;
            case ColliderShape::Capsule3D:
                def.shape.type = ShapeType3D::Capsule;
                def.shape.capsuleRadius = collider.GetRadius();
                def.shape.capsuleHeight = collider.GetCapsuleHeight();
                break;
            default:
                break; // 2D shapes: invalid geometry gate in BindInternal
        }
        def.shape.isSensor = collider.IsSensor();
        def.categoryBits = collider.GetCategory();
        def.maskBits = collider.GetMask();
        return def;
    }

    BodyDef3D PhysicsColliderAdapter3D::BuildBodyDef3D(
        const ColliderComponent& collider,
        const RigidBodyComponent* rigidBody, const Vec3& position,
        const Vec3& eulerDegrees) {
        BodyDef3D def = BuildBodyDef3D(collider);
        if (rigidBody) {
            def.type = ToBodyType3D(rigidBody->GetMotionType());
            def.linearDamping = rigidBody->GetLinearDamping();
            def.angularDamping = rigidBody->GetAngularDamping();
        }
        def.position = position;
        def.rotation = eulerDegrees;
        return def;
    }

} // namespace Engine

#pragma once

/**
 * @file PhysicsColliderAdapter3D.h
 * @brief Runtime 映射层（3D）：ColliderComponent 的 3D 形状
 *        （Sphere3D/Box3D/Capsule3D）→ IPhysicsWorld3D Body。
 *
 * 与 2D PhysicsColliderAdapter 同构：组件只持声明状态，body 由本
 * 适配器拥有；2D 形状（Circle/Box）在此失败关闭（无 ghost body），
 * 由 2D 运行时负责。enabled 实时 SetActive，其余属性 Rebuild。
 */

#include "Engine/Core/Physics/PhysicsDefs3D.h"
#include <memory>
#include <unordered_map>
#include <vector>

namespace Engine {

    class ColliderComponent;
    class RigidBodyComponent;
    class GameObject;
    class IPhysicsBody3D;
    class IPhysicsWorld3D;

    class PhysicsColliderAdapter3D {
    public:
        PhysicsColliderAdapter3D() = default;
        ~PhysicsColliderAdapter3D();

        PhysicsColliderAdapter3D(const PhysicsColliderAdapter3D&) = delete;
        PhysicsColliderAdapter3D& operator=(const PhysicsColliderAdapter3D&) = delete;

        void SetWorld(std::shared_ptr<IPhysicsWorld3D> world);
        std::shared_ptr<IPhysicsWorld3D> GetWorld() const { return m_World; }
        void ReleaseWorld();

        void ObserveGameObject(GameObject& go);
        void UnobserveGameObject(GameObject& go);

        bool Bind(const ColliderComponent& collider);
        bool BindGameObject(const ColliderComponent& collider);
        void RebuildGameObject(const ColliderComponent& collider);
        void Unbind(const ColliderComponent& collider);
        void Rebuild(const ColliderComponent& collider);
        void RebuildAll();
        void Clear();

        bool IsBound(const ColliderComponent& collider) const;
        IPhysicsBody3D* GetBody(const ColliderComponent& collider) const;
        size_t GetBodyCount() const { return m_Bodies.size(); }
        size_t GetTrackedCount() const { return m_Tracked.size(); }

        static BodyDef3D BuildBodyDef3D(const ColliderComponent& collider);
        static BodyDef3D BuildBodyDef3D(const ColliderComponent& collider,
                                        const RigidBodyComponent* rigidBody,
                                        const Vec3& position,
                                        const Vec3& eulerDegrees);

    private:
        bool BindInternal(const ColliderComponent& collider,
                          const BodyDef3D& def, bool active);
        bool BindStaticGameObject(const ColliderComponent& collider);
        void InstallMutationHook(ColliderComponent& collider);
        void InstallRigidBodyMutationHook(RigidBodyComponent& rigidBody);
        void Track(const ColliderComponent& collider);

        std::shared_ptr<IPhysicsWorld3D> m_World;
        std::unordered_map<const ColliderComponent*,
                           std::shared_ptr<IPhysicsBody3D>>
            m_Bodies;
        std::vector<const ColliderComponent*> m_Tracked;

        struct GameObjectObservation {
            GameObject* go = nullptr;
            uint32 listenerId = 0;
        };
        std::vector<GameObjectObservation> m_Observations;
    };

} // namespace Engine

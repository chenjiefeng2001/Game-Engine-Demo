#pragma once

/**
 * @file PhysicsRuntime3D.h
 * @brief GameObject 生产路径的 3D 物理运行时（Jolt）。
 *
 * 镜像 PhysicsRuntime2D 的生命周期/固定步进契约：Start 在场景上
 * 建 Jolt World 并观察全部对象（3D 形状经 PhysicsColliderAdapter3D
 * 建体，2D 形状失败关闭），Step 固定 1/60s（最多 8 子步、输入钳制
 * 0.25s），Kinematic 由 Transform→Body，Dynamic/Kinematic 步进后
 * Body→Transform。EditorSession 的 Play/Stop 管理生命周期。
 */

#include "Engine/Core/Physics/PhysicsDefs3D.h"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace Engine {

    class Scene;
    class GameObject;
    class IPhysicsWorld3D;
    class PhysicsColliderAdapter3D;

    class PhysicsRuntime3D {
    public:
        static constexpr float32 kFixedDt = 1.0f / 60.0f;
        static constexpr int32 kMaxSubSteps = 8;
        static constexpr float32 kMaxFrameDt = 0.25f;

        PhysicsRuntime3D();
        ~PhysicsRuntime3D();

        PhysicsRuntime3D(const PhysicsRuntime3D&) = delete;
        PhysicsRuntime3D& operator=(const PhysicsRuntime3D&) = delete;

        bool Start(Scene& scene, std::string* error = nullptr);
        void Stop();
        bool Step(float32 realDt, std::string* error = nullptr);

        // Category-filtered queries delegate to the world (empty when
        // not running). categoryMask 0xFFFF disables filtering.
        std::vector<RayCastResult3D> RayCast(const Vec3& from, const Vec3& to,
                                             uint16 categoryMask = 0xFFFF);
        std::vector<IPhysicsBody3D*> QueryAABB(
            const Vec3& center, const Vec3& halfSize,
            uint16 categoryMask = 0xFFFF);
        std::vector<IPhysicsBody3D*> QuerySphere(
            const Vec3& center, float32 radius,
            uint16 categoryMask = 0xFFFF);

        bool IsRunning() const noexcept { return m_Running; }
        size_t GetBodyCount() const;
        size_t GetObservedObjectCount() const { return m_Observed.size(); }
        const std::string& GetLastError() const noexcept { return m_LastError; }

    private:
        void RefreshObservations();
        void SyncKinematicBodies();
        void SyncPhysicsToTransforms();

        std::shared_ptr<IPhysicsWorld3D> m_World;
        std::unique_ptr<PhysicsColliderAdapter3D> m_Adapter;
        Scene* m_Scene = nullptr;
        std::vector<std::weak_ptr<GameObject>> m_Observed;
        float32 m_Accumulator = 0.0f;
        std::string m_LastError;
        bool m_Running = false;
    };

} // namespace Engine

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
 * 所有权唯一归本类；并行设计 PhysicsSystemManager 零调用方、已于
 * 9.253 移除。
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
    class IPhysicsDebugDraw3D;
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

        /// 启动配置（由所有者如 EditorSession 从 EngineSettings 填入）。
        /// 默认值保留接入前的 Jolt 求解步数（10/2），不改变既有行为；
        /// gravityScale 乘在映射后的场景重力上。
        struct Config {
            int32   velocityIterations = 10;
            int32   positionIterations = 2;
            float32 gravityScale       = 1.0f;
            /// Fixed simulation step in seconds; sanitized at Start.
            float32 fixedTimestep      = kFixedDt;
        };

        bool Start(Scene& scene, std::string* error = nullptr);
        bool Start(Scene& scene, std::string* error,
                   const Config& config);
        void Stop();
        bool Step(float32 realDt, std::string* error = nullptr);

        /// 以固定步长精确推进 steps 个子步（无内部累加器，钳制到
        /// kMaxSubSteps）。供已自持固定步调度的所有者（如 EditorSession）
        /// 使用，使物理子步与脚本 OnFixedUpdate 一一对应。
        bool StepSubsteps(int32 steps, std::string* error = nullptr);

        /// 重力由存活的 World 持有：未运行时读写均返回 false。
        /// SetGravity 同时以 (x,y) 写回 Scene（Scene 重力为 Vec2，
        /// Start 时映射为 (x, y, 0)），World 的 z 分量不受 Scene 限制。
        bool GetGravity(Vec3& out) const;
        bool SetGravity(const Vec3& gravity);

        /// Non-owning debug-draw backend (see IPhysicsDebugDraw3D).
        /// Installed on the world at Start, or immediately when
        /// running; while enabled, the world renders its debug
        /// shapes after every Step. The caller must uninstall
        /// (nullptr) before destroying the backend object.
        void SetDebugDraw(IPhysicsDebugDraw3D* draw);
        IPhysicsDebugDraw3D* GetDebugDraw() const noexcept { return m_DebugDraw; }
        void SetDebugDrawEnabled(bool enabled) noexcept { m_DebugDrawEnabled = enabled; }
        bool IsDebugDrawEnabled() const noexcept { return m_DebugDrawEnabled; }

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
        /// Effective fixed step applied after Start sanitization.
        float32 GetFixedTimestep() const noexcept { return m_FixedStepDt; }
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
        float32 m_FixedStepDt = kFixedDt;
        IPhysicsDebugDraw3D* m_DebugDraw = nullptr;
        bool m_DebugDrawEnabled = false;
        std::string m_LastError;
        bool m_Running = false;
    };

} // namespace Engine

#pragma once

/**
 * @file PhysicsRuntime2D.h
 * @brief T-1-C：GameObject 生产路径的 2D 物理运行时
 *
 * 所有权：本对象是 2D 物理世界的唯一所有者（拥有 Box2D World 与
 * PhysicsColliderAdapter）；EditorSession 的 Play/Stop 管理本对象的
 * 生命周期。并行设计 PhysicsSystemManager 零调用方、已于 9.253 移除。
 * 头文件不暴露 Box2D 类型。
 *
 * 步进：固定步长可配置（Config::fixedTimestep，默认 1/60s，钳制 [1/240, 1/10]），最多 8 个子步；输入 realDt 被钳制到 0.25s。
 * 同步：Kinematic 由 Transform → Body；Dynamic/Kinematic 在步进后 Body → Transform。
 */

#include "Engine/Core/Physics/PhysicsDefs.h"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace Engine {

    class Scene;
    class GameObject;
    class IPhysicsWorld;
    class IPhysicsDebugDraw;
    class PhysicsColliderAdapter;

    class PhysicsRuntime2D {
    public:
        static constexpr float32 kFixedDt = 1.0f / 60.0f;
        static constexpr int32 kMaxSubSteps = 8;
        static constexpr float32 kMaxFrameDt = 0.25f;

        PhysicsRuntime2D();
        ~PhysicsRuntime2D();

        PhysicsRuntime2D(const PhysicsRuntime2D&) = delete;
        PhysicsRuntime2D& operator=(const PhysicsRuntime2D&) = delete;

        /// 启动配置（由所有者如 EditorSession 从 EngineSettings 填入；
        /// 默认值与历史行为一致）。gravityScale 乘在场景重力上建世界，
        /// 迭代次数传给每次固定的 World::Step。
        struct Config {
            int32   velocityIterations = 8;
            int32   positionIterations = 3;
            float32 gravityScale       = 1.0f;
            /// Fixed simulation step in seconds; sanitized at Start.
            float32 fixedTimestep      = kFixedDt;
        };

        /// 创建 World、观察场景对象并按 RigidBody+Collider 建体。
        bool Start(Scene& scene, std::string* error = nullptr);
        bool Start(Scene& scene, std::string* error,
                   const Config& config);

        /// 销毁全部 body/World 并清除观察到对象上的变更钩子。
        void Stop();

        /// 固定步长推进；失败时 error 提供诊断且不继续使用无效 World。
        bool Step(float32 realDt, std::string* error = nullptr);

        /// 以固定步长精确推进 steps 个子步（无内部累加器，钳制到
        /// kMaxSubSteps）。供已自持固定步调度的所有者（如 EditorSession）
        /// 使用，使物理子步与脚本 OnFixedUpdate 一一对应。
        bool StepSubsteps(int32 steps, std::string* error = nullptr);

        /// 重力由存活的 World 持有：未运行时读写均返回 false。
        /// SetGravity 同时写回 Scene，使 Stop/Start 后取值不丢失。
        bool GetGravity(Vec2& out) const;
        bool SetGravity(const Vec2& gravity);

        /// Non-owning debug-draw backend (see IPhysicsDebugDraw).
        /// Installed on the world at Start, or immediately when
        /// running; while enabled, the world renders its debug
        /// shapes after every Step. The caller must uninstall
        /// (nullptr) before destroying the backend object.
        void SetDebugDraw(IPhysicsDebugDraw* draw);
        IPhysicsDebugDraw* GetDebugDraw() const noexcept { return m_DebugDraw; }
        void SetDebugDrawEnabled(bool enabled) noexcept { m_DebugDrawEnabled = enabled; }
        bool IsDebugDrawEnabled() const noexcept { return m_DebugDrawEnabled; }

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

        std::shared_ptr<IPhysicsWorld> m_World;
        std::unique_ptr<PhysicsColliderAdapter> m_Adapter;
        Scene* m_Scene = nullptr;
        std::vector<std::weak_ptr<GameObject>> m_Observed;
        float32 m_Accumulator = 0.0f;
        float32 m_FixedStepDt = kFixedDt;
        IPhysicsDebugDraw* m_DebugDraw = nullptr;
        bool m_DebugDrawEnabled = false;
        int32 m_VelocityIterations = 8;
        int32 m_PositionIterations = 3;
        std::string m_LastError;
        bool m_Running = false;
    };

} // namespace Engine

#pragma once

/**
 * @file Box2DPhysicsWorld.h
 * @brief Box2D 物理世界实现（公开头文件）
 *
 * 公开头文件，sandbox 测试可直接 include 此文件创建物理世界。
 * 仅包含轻量级 ID 头文件，不暴露 Box2D 内部实现类型。
 * 完整的 Box2D 包含在实现文件中。
 */

#include "Engine/Core/Physics/IPhysicsWorld.h"
#include <memory>
#include <vector>
#include <unordered_set>

#include <box2d/id.h>  // b2WorldId (4 字节值类型)

namespace Engine {

    class Box2DPhysicsBody;

    class Box2DPhysicsWorld : public IPhysicsWorld {
    public:
        explicit Box2DPhysicsWorld(const Vec2& gravity = Vec2(0.0f, -9.81f));
        ~Box2DPhysicsWorld() override;

        // ── IPhysicsWorld ──

        void Step(float32 dt, int32 velocityIterations = 8,
                  int32 positionIterations = 3) override;

        std::shared_ptr<IPhysicsBody> CreateBody(const BodyDef& def) override;
        void DestroyBody(IPhysicsBody* body) override;

        std::shared_ptr<IJoint> CreateJoint(const JointDef& def) override;
        void DestroyJoint(IJoint* joint) override;

        std::vector<RayCastResult> RayCast(const Vec2& from,
                                            const Vec2& to) override;

        std::vector<IPhysicsBody*> QueryAABB(const Vec2& center,
                                               const Vec2& halfSize) override;

        void SetGravity(const Vec2& gravity) override;
        Vec2 GetGravity() const override;
        void WakeAllBodies() override;

        void SetContactBeginCallback(ContactCallback callback) override;
        void SetContactEndCallback(ContactCallback callback) override;
        void SetContactPreSolveCallback(ContactFilterCallback callback) override;
        void SetContactPersistCallback(ContactPersistCallback callback) override;

        void SetDebugDraw(IPhysicsDebugDraw* draw) override;
        void DebugDraw() override;
        void* GetNativeWorld() override;

        // ── 内部接口（处理 Step 后的碰撞事件） ──

        /**
         * @brief 处理碰撞开始事件（由 Step 内部调用）
         */
        void OnContactBegin(const ContactInfo& info);

        /**
         * @brief 处理碰撞结束事件（由 Step 内部调用）
         */
        void OnContactEnd(const ContactInfo& info);

        /**
         * @brief 询问是否允许碰撞（由 PreSolve 回调触发）
         */
        bool OnContactPreSolve(const void* bodyA, const void* bodyB);

        /**
         * @brief 处理碰撞持续数据（由 Step 内部调用）
         */
        void OnContactPersist(const ContactPersistData& data);

    private:
        /// 处理 Step 后的碰撞事件轮询
        void PollContactEvents();

        b2WorldId m_WorldId = {};

        // 持有所有刚体和关节的所有权
        std::unordered_set<std::shared_ptr<Box2DPhysicsBody>> m_Bodies;
        std::unordered_set<std::shared_ptr<class Box2DJoint>> m_Joints;

        // 碰撞回调
        ContactCallback         m_ContactBeginCallback;
        ContactCallback         m_ContactEndCallback;
        ContactFilterCallback   m_ContactPreSolveCallback;
        ContactPersistCallback  m_ContactPersistCallback;

        // 调试绘制（用户提供的抽象接口）
        IPhysicsDebugDraw* m_UserDebugDraw = nullptr;
    };

} // namespace Engine

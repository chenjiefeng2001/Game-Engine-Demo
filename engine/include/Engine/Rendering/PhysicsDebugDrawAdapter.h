#pragma once

/**
 * @file PhysicsDebugDrawAdapter.h
 * @brief 物理调试绘制生产适配器（9.256，P3b）
 *
 * 将 IPhysicsDebugDraw / IPhysicsDebugDraw3D 的图元分解为线段并
 * 缓冲；Application 在生产帧的 DebugDraw 窗口内调用
 * ReplayAndClear 把线段提交到收集器（收集器要求 Begin/EndFrame
 * 窗口内提交，而物理步进发生在窗口之外，故缓冲是必需的中间层）。
 *
 * 所有权：适配器实例由 Application 持有（帧生命周期与之绑定），
 * EditorSession 在 Play 开始时把指针装入双运行时，Stop 时运行时
 * 自行从世界卸载——适配器比运行时长寿，无悬垂风险。
 *
 * 覆盖范围（与 OpenGLPhysicsDebugDraw3D 的既有分解约定一致）：
 *  - 2D：多边形/实心多边形描边、圆、线段、变换轴、点（z=0 平面）；
 *    实心填充不支持（收集器只有线段），以描边代替。
 *  - 3D：线段、三角描边、球三环、盒 12 边、胶囊（Y 轴：双球 +
 *    4 竖线）、圆柱（Y 轴：双环 + 8 竖线）、坐标轴；文本无操作。
 */

#include "Engine/Core/Physics/IPhysicsDebugDraw.h"
#include "Engine/Core/Physics/IPhysicsDebugDraw3D.h"
#include "Engine/Rendering/DebugDraw/DebugDraw.h"

#include <cstdint>
#include <vector>

namespace Engine {
namespace Rendering {

    struct PhysicsDebugSegment {
        Vec3 from;
        Vec3 to;
        Vec4 color;
    };

    class PhysicsDebugDraw2DAdapter final : public IPhysicsDebugDraw {
    public:
        void DrawPolygon(const Vec2* vertices, int32 vertexCount,
                         const DebugColor& color) override;
        void DrawSolidPolygon(const Vec2* vertices, int32 vertexCount,
                              const DebugColor& color) override;
        void DrawCircle(const Vec2& center, float32 radius,
                        const DebugColor& color) override;
        void DrawSolidCircle(const Vec2& center, float32 radius,
                             const Vec2& axis, const DebugColor& color) override;
        void DrawSegment(const Vec2& from, const Vec2& to,
                         const DebugColor& color) override;
        void DrawTransform(const Vec2& position, float32 angle) override;
        void DrawPoint(const Vec2& point, float32 size,
                       const DebugColor& color) override;
        void SetFlags(uint32 flags) override { m_Flags = flags; }
        uint32 GetFlags() const override { return m_Flags; }

        /** 提交缓冲线段到本帧收集器并清空（须在 Begin/EndFrame 窗口内）。 */
        void ReplayAndClear(DebugDraw::DebugDraw& draw);
        void ClearBuffered() { m_Segments.clear(); }
        size_t BufferedSegmentCount() const noexcept { return m_Segments.size(); }

    private:
        void AppendSegment(const Vec2& from, const Vec2& to, const DebugColor& color);
        void AppendCircle(const Vec2& center, float32 radius, const DebugColor& color);

        std::vector<PhysicsDebugSegment> m_Segments;
        uint32 m_Flags = DebugDraw_All;
    };

    class PhysicsDebugDraw3DAdapter final : public IPhysicsDebugDraw3D {
    public:
        void DrawLine(const Vec3& from, const Vec3& to, const Vec4& color) override;
        void DrawTriangle(const Vec3& v0, const Vec3& v1, const Vec3& v2,
                          const Vec4& color, bool wireframe) override;
        void DrawSphere(const Vec3& center, float radius, const Vec4& color,
                        int32 segments) override;
        void DrawBox(const Vec3& center, const Vec3& halfExtents,
                     const Vec4& color, bool wireframe) override;
        void DrawCapsule(const Vec3& center, float radius, float height,
                         const Vec4& color, bool wireframe) override;
        void DrawCylinder(const Vec3& center, float radius, float height,
                          const Vec4& color, bool wireframe) override;
        void DrawText3D(const Vec3& position, const char* text,
                        const Vec4& color) override;
        void DrawAxes(const Mat4& transform, float length) override;
        void Clear() override { m_Segments.clear(); }
        void Flush() override {}

        /** 提交缓冲线段到本帧收集器并清空（须在 Begin/EndFrame 窗口内）。 */
        void ReplayAndClear(DebugDraw::DebugDraw& draw);
        size_t BufferedSegmentCount() const noexcept { return m_Segments.size(); }

    private:
        void AppendSegment(const Vec3& from, const Vec3& to, const Vec4& color);
        void AppendRing(const Vec3& center, const Vec3& uAxis, const Vec3& vAxis,
                        float radius, int32 segments, const Vec4& color);
        void AppendSphere(const Vec3& center, float radius, int32 segments,
                          const Vec4& color);

        std::vector<PhysicsDebugSegment> m_Segments;
    };

} // namespace Rendering
} // namespace Engine

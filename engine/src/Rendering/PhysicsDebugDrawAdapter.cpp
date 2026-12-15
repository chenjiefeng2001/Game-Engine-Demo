#include "Engine/Rendering/PhysicsDebugDrawAdapter.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr float kTwoPi = 6.283185307179586f;

} // namespace

namespace Engine {
namespace Rendering {

// ── 2D adapter ────────────────────────────────────────────────────

void PhysicsDebugDraw2DAdapter::AppendSegment(const Vec2& from, const Vec2& to,
                                              const DebugColor& color) {
    m_Segments.push_back(PhysicsDebugSegment{
        Vec3(from.x, from.y, 0.0f), Vec3(to.x, to.y, 0.0f),
        Vec4(color.r, color.g, color.b, color.a)});
}

void PhysicsDebugDraw2DAdapter::AppendCircle(const Vec2& center, float32 radius,
                                             const DebugColor& color) {
    constexpr int kSegments = 24;
    Vec2 prev;
    for (int i = 0; i <= kSegments; ++i) {
        const float a = static_cast<float>(i) / kSegments * kTwoPi;
        const Vec2 p(center.x + std::cos(a) * radius,
                     center.y + std::sin(a) * radius);
        if (i > 0) AppendSegment(prev, p, color);
        prev = p;
    }
}

void PhysicsDebugDraw2DAdapter::DrawPolygon(const Vec2* vertices, int32 vertexCount,
                                            const DebugColor& color) {
    if (!vertices || vertexCount < 2) return;
    for (int32 i = 0; i < vertexCount; ++i) {
        AppendSegment(vertices[i], vertices[(i + 1) % vertexCount], color);
    }
}

void PhysicsDebugDraw2DAdapter::DrawSolidPolygon(const Vec2* vertices,
                                                 int32 vertexCount,
                                                 const DebugColor& color) {
    // The production collector is line-only; solid fill degrades to outline.
    DrawPolygon(vertices, vertexCount, color);
}

void PhysicsDebugDraw2DAdapter::DrawCircle(const Vec2& center, float32 radius,
                                           const DebugColor& color) {
    AppendCircle(center, radius, color);
}

void PhysicsDebugDraw2DAdapter::DrawSolidCircle(const Vec2& center, float32 radius,
                                                const Vec2& axis,
                                                const DebugColor& color) {
    AppendCircle(center, radius, color);
    AppendSegment(Vec2(center.x - axis.x * radius, center.y - axis.y * radius),
                  Vec2(center.x + axis.x * radius, center.y + axis.y * radius),
                  color);
}

void PhysicsDebugDraw2DAdapter::DrawSegment(const Vec2& from, const Vec2& to,
                                            const DebugColor& color) {
    AppendSegment(from, to, color);
}

void PhysicsDebugDraw2DAdapter::DrawTransform(const Vec2& position, float32 angle) {
    constexpr float kAxisLength = 0.5f;
    const Vec2 x(std::cos(angle) * kAxisLength, std::sin(angle) * kAxisLength);
    const Vec2 y(-std::sin(angle) * kAxisLength, std::cos(angle) * kAxisLength);
    AppendSegment(position, Vec2(position.x + x.x, position.y + x.y),
                  DebugColor(1.0f, 0.0f, 0.0f, 1.0f));
    AppendSegment(position, Vec2(position.x + y.x, position.y + y.y),
                  DebugColor(0.0f, 1.0f, 0.0f, 1.0f));
}

void PhysicsDebugDraw2DAdapter::DrawPoint(const Vec2& point, float32 size,
                                          const DebugColor& color) {
    const float half = (std::max)(0.02f, size * 0.01f);
    AppendSegment(Vec2(point.x - half, point.y), Vec2(point.x + half, point.y), color);
    AppendSegment(Vec2(point.x, point.y - half), Vec2(point.x, point.y + half), color);
}

void PhysicsDebugDraw2DAdapter::ReplayAndClear(DebugDraw::DebugDraw& draw) {
    for (const PhysicsDebugSegment& segment : m_Segments) {
        (void)draw.Line(segment.from, segment.to, segment.color);
    }
    m_Segments.clear();
}

// ── 3D adapter ────────────────────────────────────────────────────

void PhysicsDebugDraw3DAdapter::AppendSegment(const Vec3& from, const Vec3& to,
                                              const Vec4& color) {
    m_Segments.push_back(PhysicsDebugSegment{from, to, color});
}

void PhysicsDebugDraw3DAdapter::AppendRing(const Vec3& center, const Vec3& uAxis,
                                           const Vec3& vAxis, float radius,
                                           int32 segments, const Vec4& color) {
    const int32 clamped = (std::max)(8, (std::min)(32, segments));
    Vec3 prev;
    for (int32 i = 0; i <= clamped; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(clamped) * kTwoPi;
        const float c = std::cos(a) * radius;
        const float s = std::sin(a) * radius;
        const Vec3 p(center.x + uAxis.x * c + vAxis.x * s,
                     center.y + uAxis.y * c + vAxis.y * s,
                     center.z + uAxis.z * c + vAxis.z * s);
        if (i > 0) AppendSegment(prev, p, color);
        prev = p;
    }
}

void PhysicsDebugDraw3DAdapter::AppendSphere(const Vec3& center, float radius,
                                             int32 segments, const Vec4& color) {
    AppendRing(center, Vec3(1, 0, 0), Vec3(0, 1, 0), radius, segments, color);
    AppendRing(center, Vec3(1, 0, 0), Vec3(0, 0, 1), radius, segments, color);
    AppendRing(center, Vec3(0, 1, 0), Vec3(0, 0, 1), radius, segments, color);
}

void PhysicsDebugDraw3DAdapter::DrawLine(const Vec3& from, const Vec3& to,
                                         const Vec4& color) {
    AppendSegment(from, to, color);
}

void PhysicsDebugDraw3DAdapter::DrawTriangle(const Vec3& v0, const Vec3& v1,
                                             const Vec3& v2, const Vec4& color,
                                             bool wireframe) {
    (void)wireframe; // line-only collector: solid fill degrades to outline
    AppendSegment(v0, v1, color);
    AppendSegment(v1, v2, color);
    AppendSegment(v2, v0, color);
}

void PhysicsDebugDraw3DAdapter::DrawSphere(const Vec3& center, float radius,
                                           const Vec4& color, int32 segments) {
    AppendSphere(center, radius, segments, color);
}

void PhysicsDebugDraw3DAdapter::DrawBox(const Vec3& center, const Vec3& halfExtents,
                                        const Vec4& color, bool wireframe) {
    (void)wireframe;
    const Vec3 corners[8] = {
        {center.x - halfExtents.x, center.y - halfExtents.y, center.z - halfExtents.z},
        {center.x + halfExtents.x, center.y - halfExtents.y, center.z - halfExtents.z},
        {center.x + halfExtents.x, center.y + halfExtents.y, center.z - halfExtents.z},
        {center.x - halfExtents.x, center.y + halfExtents.y, center.z - halfExtents.z},
        {center.x - halfExtents.x, center.y - halfExtents.y, center.z + halfExtents.z},
        {center.x + halfExtents.x, center.y - halfExtents.y, center.z + halfExtents.z},
        {center.x + halfExtents.x, center.y + halfExtents.y, center.z + halfExtents.z},
        {center.x - halfExtents.x, center.y + halfExtents.y, center.z + halfExtents.z},
    };
    constexpr int kEdges[12][2] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 7},
        {7, 6}, {6, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7},
    };
    for (const auto& edge : kEdges) {
        AppendSegment(corners[edge[0]], corners[edge[1]], color);
    }
}

void PhysicsDebugDraw3DAdapter::DrawCapsule(const Vec3& center, float radius,
                                            float height, const Vec4& color,
                                            bool wireframe) {
    if (!wireframe) return; // mirrors OpenGLPhysicsDebugDraw3D
    const float halfH = height * 0.5f;
    AppendSphere(Vec3(center.x, center.y + halfH, center.z), radius, 12, color);
    AppendSphere(Vec3(center.x, center.y - halfH, center.z), radius, 12, color);
    for (int i = 0; i < 4; ++i) {
        const float a = static_cast<float>(i) / 4.0f * kTwoPi;
        const float dx = std::cos(a) * radius;
        const float dz = std::sin(a) * radius;
        AppendSegment(Vec3(center.x + dx, center.y - halfH, center.z + dz),
                      Vec3(center.x + dx, center.y + halfH, center.z + dz), color);
    }
}

void PhysicsDebugDraw3DAdapter::DrawCylinder(const Vec3& center, float radius,
                                             float height, const Vec4& color,
                                             bool wireframe) {
    if (!wireframe) return; // mirrors OpenGLPhysicsDebugDraw3D
    const float halfH = height * 0.5f;
    for (int ring = -1; ring <= 1; ring += 2) {
        AppendRing(Vec3(center.x, center.y + halfH * static_cast<float>(ring),
                        center.z),
                   Vec3(1, 0, 0), Vec3(0, 0, 1), radius, 16, color);
    }
    for (int i = 0; i < 8; ++i) {
        const float a = static_cast<float>(i) / 8.0f * kTwoPi;
        const float dx = std::cos(a) * radius;
        const float dz = std::sin(a) * radius;
        AppendSegment(Vec3(center.x + dx, center.y - halfH, center.z + dz),
                      Vec3(center.x + dx, center.y + halfH, center.z + dz), color);
    }
}

void PhysicsDebugDraw3DAdapter::DrawText3D(const Vec3&, const char*, const Vec4&) {
    // The production collector has no text rendering; mirrors the
    // OpenGLPhysicsDebugDraw3D no-op.
}

void PhysicsDebugDraw3DAdapter::DrawAxes(const Mat4& transform, float length) {
    const Vec3 origin(transform.data[12], transform.data[13], transform.data[14]);
    const Vec3 right(transform.data[0], transform.data[1], transform.data[2]);
    const Vec3 up(transform.data[4], transform.data[5], transform.data[6]);
    const Vec3 fwd(transform.data[8], transform.data[9], transform.data[10]);
    AppendSegment(origin, Vec3(origin.x + right.x * length, origin.y + right.y * length,
                               origin.z + right.z * length),
                  Vec4(1.0f, 0.0f, 0.0f, 1.0f));
    AppendSegment(origin, Vec3(origin.x + up.x * length, origin.y + up.y * length,
                               origin.z + up.z * length),
                  Vec4(0.0f, 1.0f, 0.0f, 1.0f));
    AppendSegment(origin, Vec3(origin.x + fwd.x * length, origin.y + fwd.y * length,
                               origin.z + fwd.z * length),
                  Vec4(0.0f, 0.0f, 1.0f, 1.0f));
}

void PhysicsDebugDraw3DAdapter::ReplayAndClear(DebugDraw::DebugDraw& draw) {
    for (const PhysicsDebugSegment& segment : m_Segments) {
        (void)draw.Line(segment.from, segment.to, segment.color);
    }
    m_Segments.clear();
}

} // namespace Rendering
} // namespace Engine

#pragma once

/**
 * @file EditorMeshSnap.h
 * @brief Surface/vertex snapping queries against a render mesh (9.452).
 *
 * Pure CPU ray-triangle and closest-point queries used by the viewport for
 * surface placement and snap-to-vertex workflows. World matrices and ray
 * inputs are validated; failures leave output hit untouched.
 */

#include "Engine/Editor/EditorMeshEdit.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Engine {

    struct MeshSnapHit {
        Vec3 point{0.0f, 0.0f, 0.0f};
        Vec3 normal{0.0f, 1.0f, 0.0f};
        uint32 faceIndex = 0;
        float distance = 0.0f;
        bool valid = false;
    };

    namespace MeshSnapDetail {
        inline bool MatrixFinite(const Mat4& matrix) {
            for (float value : matrix.data) {
                if (!std::isfinite(value)) return false;
            }
            return true;
        }

        inline Vec3 TransformPoint(const Mat4& matrix, const Vec3& p) {
            return Vec3(
                matrix.data[0] * p.x + matrix.data[4] * p.y +
                    matrix.data[8] * p.z + matrix.data[12],
                matrix.data[1] * p.x + matrix.data[5] * p.y +
                    matrix.data[9] * p.z + matrix.data[13],
                matrix.data[2] * p.x + matrix.data[6] * p.y +
                    matrix.data[10] * p.z + matrix.data[14]);
        }

        inline bool TriangleFace(const std::vector<Vertex3D>& vertices,
                                 const std::vector<uint32>& indices,
                                 size_t face, const Mat4& world,
                                 Vec3& outA, Vec3& outB, Vec3& outC,
                                 Vec3& outNormal) {
            const size_t triCount =
                indices.empty() ? vertices.size() / 3u : indices.size() / 3u;
            if (face >= triCount) return false;
            const auto vertexAt = [&](size_t corner) -> uint32 {
                if (indices.empty())
                    return static_cast<uint32>(face * 3u + corner);
                return indices[face * 3u + corner];
            };
            const uint32 i0 = vertexAt(0);
            const uint32 i1 = vertexAt(1);
            const uint32 i2 = vertexAt(2);
            if (i0 >= vertices.size() || i1 >= vertices.size() ||
                i2 >= vertices.size())
                return false;
            if (!IsFiniteVec3(vertices[i0].position) ||
                !IsFiniteVec3(vertices[i1].position) ||
                !IsFiniteVec3(vertices[i2].position))
                return false;
            outA = TransformPoint(world, vertices[i0].position);
            outB = TransformPoint(world, vertices[i1].position);
            outC = TransformPoint(world, vertices[i2].position);
            const Vec3 ab(outB.x - outA.x, outB.y - outA.y, outB.z - outA.z);
            const Vec3 ac(outC.x - outA.x, outC.y - outA.y, outC.z - outA.z);
            const Vec3 normal = Vec3::Cross(ab, ac);
            const float length = Vec3::Length(normal);
            if (!std::isfinite(length) || length <= 1e-10f) return false;
            outNormal = Vec3(normal.x / length, normal.y / length,
                             normal.z / length);
            return true;
        }

        inline Vec3 ClosestPointOnSegment(const Vec3& p, const Vec3& a,
                                          const Vec3& b) {
            const Vec3 ab(b.x - a.x, b.y - a.y, b.z - a.z);
            const Vec3 ap(p.x - a.x, p.y - a.y, p.z - a.z);
            const float lengthSq = Vec3::Dot(ab, ab);
            if (!std::isfinite(lengthSq) || lengthSq <= 1e-16f) return a;
            float t = Vec3::Dot(ap, ab) / lengthSq;
            t = (std::max)(0.0f, (std::min)(1.0f, t));
            return Vec3(a.x + ab.x * t, a.y + ab.y * t, a.z + ab.z * t);
        }

        inline Vec3 ClosestPointOnTriangle(const Vec3& p, const Vec3& a,
                                           const Vec3& b, const Vec3& c) {
            const Vec3 ab(b.x - a.x, b.y - a.y, b.z - a.z);
            const Vec3 ac(c.x - a.x, c.y - a.y, c.z - a.z);
            const Vec3 ap(p.x - a.x, p.y - a.y, p.z - a.z);
            const float d1 = Vec3::Dot(ab, ap);
            const float d2 = Vec3::Dot(ac, ap);
            if (d1 <= 0.0f && d2 <= 0.0f) return a;
            const Vec3 bp(p.x - b.x, p.y - b.y, p.z - b.z);
            const float d3 = Vec3::Dot(ab, bp);
            const float d4 = Vec3::Dot(ac, bp);
            if (d3 >= 0.0f && d4 <= d3) return b;
            const float vc = d1 * d4 - d3 * d2;
            if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
                const float denom = d1 - d3;
                if (std::fabs(denom) <= 1e-12f) return a;
                const float v = d1 / denom;
                return Vec3(a.x + ab.x * v, a.y + ab.y * v, a.z + ab.z * v);
            }
            const Vec3 cp(p.x - c.x, p.y - c.y, p.z - c.z);
            const float d5 = Vec3::Dot(ab, cp);
            const float d6 = Vec3::Dot(ac, cp);
            if (d6 >= 0.0f && d5 <= d6) return c;
            const float vb = d5 * d2 - d1 * d6;
            if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
                const float denom = d2 - d6;
                if (std::fabs(denom) <= 1e-12f) return a;
                const float w = d2 / denom;
                return Vec3(a.x + ac.x * w, a.y + ac.y * w, a.z + ac.z * w);
            }
            const float va = d3 * d6 - d5 * d4;
            if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
                const float denom = (d4 - d3) + (d5 - d6);
                if (std::fabs(denom) <= 1e-12f) return b;
                const float w = (d4 - d3) / denom;
                return Vec3(b.x + (c.x - b.x) * w, b.y + (c.y - b.y) * w,
                            b.z + (c.z - b.z) * w);
            }
            const float denom = va + vb + vc;
            if (std::fabs(denom) <= 1e-12f) return a;
            const float inv = 1.0f / denom;
            const float v = vb * inv;
            const float w = vc * inv;
            return Vec3(a.x + ab.x * v + ac.x * w,
                        a.y + ab.y * v + ac.y * w,
                        a.z + ab.z * v + ac.z * w);
        }
    } // namespace MeshSnapDetail

    /// Casts a world-space ray against every mesh triangle (double-sided,
    /// nearest positive hit). Returns false on invalid input or miss without
    /// touching @p outHit.
    inline bool RaycastMesh(const Mesh& mesh, const Mat4& worldMatrix,
                            const Vec3& rayOrigin, const Vec3& rayDirection,
                            MeshSnapHit& outHit, float maxDistance = 1e30f) {
        if (!ValidateMeshIndices(mesh) ||
            !MeshSnapDetail::MatrixFinite(worldMatrix) ||
            !IsFiniteVec3(rayOrigin) || !IsFiniteVec3(rayDirection) ||
            !std::isfinite(maxDistance) || maxDistance <= 0.0f)
            return false;
        const float directionLength = Vec3::Length(rayDirection);
        if (!std::isfinite(directionLength) || directionLength <= 1e-8f)
            return false;
        const Vec3 dir(rayDirection.x / directionLength,
                       rayDirection.y / directionLength,
                       rayDirection.z / directionLength);
        const std::vector<Vertex3D>& vertices = mesh.GetVertices();
        const std::vector<uint32>& indices = mesh.GetIndices();
        const size_t triCount =
            indices.empty() ? vertices.size() / 3u : indices.size() / 3u;
        bool found = false;
        MeshSnapHit best;
        float bestT = maxDistance;
        for (size_t face = 0; face < triCount; ++face) {
            Vec3 a, b, c, normal;
            if (!MeshSnapDetail::TriangleFace(vertices, indices, face,
                                              worldMatrix, a, b, c, normal))
                continue;
            const Vec3 edge1(b.x - a.x, b.y - a.y, b.z - a.z);
            const Vec3 edge2(c.x - a.x, c.y - a.y, c.z - a.z);
            const Vec3 pvec = Vec3::Cross(dir, edge2);
            const float det = Vec3::Dot(edge1, pvec);
            if (std::fabs(det) <= 1e-10f) continue;
            const float invDet = 1.0f / det;
            const Vec3 tvec(rayOrigin.x - a.x, rayOrigin.y - a.y,
                            rayOrigin.z - a.z);
            const float u = Vec3::Dot(tvec, pvec) * invDet;
            if (u < -1e-6f || u > 1.0f + 1e-6f) continue;
            const Vec3 qvec = Vec3::Cross(tvec, edge1);
            const float v = Vec3::Dot(dir, qvec) * invDet;
            if (v < -1e-6f || u + v > 1.0f + 1e-6f) continue;
            const float t = Vec3::Dot(edge2, qvec) * invDet;
            if (!std::isfinite(t) || t <= 1e-6f || t > bestT) continue;
            const Vec3 hitPoint(rayOrigin.x + dir.x * t,
                                rayOrigin.y + dir.y * t,
                                rayOrigin.z + dir.z * t);
            if (!IsFiniteVec3(hitPoint)) continue;
            bestT = t;
            best.point = hitPoint;
            best.normal = normal;
            best.faceIndex = static_cast<uint32>(face);
            best.distance = t;
            best.valid = true;
            found = true;
        }
        if (!found) return false;
        outHit = best;
        return true;
    }

    /// Finds the closest point on the mesh surface within @p maxDistance of
    /// @p queryPoint.
    inline bool ClosestPointOnMesh(const Mesh& mesh, const Mat4& worldMatrix,
                                   const Vec3& queryPoint, float maxDistance,
                                   MeshSnapHit& outHit) {
        if (!ValidateMeshIndices(mesh) ||
            !MeshSnapDetail::MatrixFinite(worldMatrix) ||
            !IsFiniteVec3(queryPoint) || !std::isfinite(maxDistance) ||
            maxDistance < 0.0f)
            return false;
        const std::vector<Vertex3D>& vertices = mesh.GetVertices();
        const std::vector<uint32>& indices = mesh.GetIndices();
        const size_t triCount =
            indices.empty() ? vertices.size() / 3u : indices.size() / 3u;
        bool found = false;
        MeshSnapHit best;
        best.distance = maxDistance;
        for (size_t face = 0; face < triCount; ++face) {
            Vec3 a, b, c, normal;
            if (!MeshSnapDetail::TriangleFace(vertices, indices, face,
                                              worldMatrix, a, b, c, normal))
                continue;
            const Vec3 closest = MeshSnapDetail::ClosestPointOnTriangle(
                queryPoint, a, b, c);
            if (!IsFiniteVec3(closest)) continue;
            const float dist = Vec3::Length(
                Vec3(closest.x - queryPoint.x, closest.y - queryPoint.y,
                     closest.z - queryPoint.z));
            if (!std::isfinite(dist) || dist > best.distance) continue;
            if (found && dist > best.distance) continue;
            best.point = closest;
            best.normal = normal;
            best.faceIndex = static_cast<uint32>(face);
            best.distance = dist;
            best.valid = true;
            found = true;
        }
        if (!found) return false;
        outHit = best;
        return true;
    }

    /// Finds the nearest mesh vertex within @p maxDistance of @p queryPoint.
    inline bool SnapToNearestMeshVertex(const Mesh& mesh,
                                        const Mat4& worldMatrix,
                                        const Vec3& queryPoint,
                                        float maxDistance, Vec3& outPoint,
                                        uint32& outVertexIndex) {
        if (!ValidateMeshIndices(mesh) ||
            !MeshSnapDetail::MatrixFinite(worldMatrix) ||
            !IsFiniteVec3(queryPoint) || !std::isfinite(maxDistance) ||
            maxDistance < 0.0f)
            return false;
        const std::vector<Vertex3D>& vertices = mesh.GetVertices();
        bool found = false;
        float bestDistance = maxDistance;
        Vec3 bestPoint(0.0f, 0.0f, 0.0f);
        uint32 bestIndex = 0;
        for (size_t i = 0; i < vertices.size(); ++i) {
            if (!IsFiniteVec3(vertices[i].position)) continue;
            const Vec3 world =
                MeshSnapDetail::TransformPoint(worldMatrix, vertices[i].position);
            if (!IsFiniteVec3(world)) continue;
            const float dist = Vec3::Length(
                Vec3(world.x - queryPoint.x, world.y - queryPoint.y,
                     world.z - queryPoint.z));
            if (!std::isfinite(dist) || dist > bestDistance) continue;
            if (found && dist > bestDistance) continue;
            bestDistance = dist;
            bestPoint = world;
            bestIndex = static_cast<uint32>(i);
            found = true;
        }
        if (!found) return false;
        outPoint = bestPoint;
        outVertexIndex = bestIndex;
        return true;
    }

    /// Finds the closest point on any transformed mesh triangle edge to
    /// @p queryPoint within @p maxDistance. Deterministic face/edge order
    /// (ties keep the first); optionally reports the face index and corner
    /// edge id (`face * 3 + edge`, matching MeshEdgeEndpointsForElement).
    /// Rejects invalid mesh/matrix/query/distance without touching outputs.
    inline bool ClosestPointOnMeshEdge(const Mesh& mesh,
                                       const Mat4& worldMatrix,
                                       const Vec3& queryPoint, float maxDistance,
                                       Vec3& outPoint,
                                       uint32* outFaceIndex = nullptr,
                                       uint32* outEdgeIndex = nullptr) {
        if (!ValidateMeshIndices(mesh) ||
            !MeshSnapDetail::MatrixFinite(worldMatrix) ||
            !IsFiniteVec3(queryPoint) || !std::isfinite(maxDistance) ||
            maxDistance < 0.0f)
            return false;
        const std::vector<Vertex3D>& vertices = mesh.GetVertices();
        const std::vector<uint32>& indices = mesh.GetIndices();
        const size_t triCount =
            indices.empty() ? vertices.size() / 3u : indices.size() / 3u;
        bool found = false;
        float bestDistance = maxDistance;
        Vec3 bestPoint(0.0f, 0.0f, 0.0f);
        uint32 bestFace = 0;
        uint32 bestEdge = 0;
        for (size_t face = 0; face < triCount; ++face) {
            const uint32 corner[3] = {
                indices.empty() ? static_cast<uint32>(face * 3u)
                                : indices[face * 3u + 0],
                indices.empty() ? static_cast<uint32>(face * 3u + 1u)
                                : indices[face * 3u + 1],
                indices.empty() ? static_cast<uint32>(face * 3u + 2u)
                                : indices[face * 3u + 2]};
            if (corner[0] >= vertices.size() || corner[1] >= vertices.size() ||
                corner[2] >= vertices.size())
                continue;
            Vec3 world[3];
            bool finite = true;
            for (int i = 0; i < 3; ++i) {
                if (!IsFiniteVec3(vertices[corner[i]].position)) {
                    finite = false;
                    break;
                }
                world[i] = MeshSnapDetail::TransformPoint(
                    worldMatrix, vertices[corner[i]].position);
                if (!IsFiniteVec3(world[i])) {
                    finite = false;
                    break;
                }
            }
            if (!finite) continue;
            for (uint32 edge = 0; edge < 3u; ++edge) {
                const Vec3& a = world[edge];
                const Vec3& b = world[(edge + 1u) % 3u];
                const float edgeLength = Vec3::Length(
                    Vec3(b.x - a.x, b.y - a.y, b.z - a.z));
                if (!std::isfinite(edgeLength) || edgeLength <= 1e-10f)
                    continue;
                const Vec3 closest =
                    MeshSnapDetail::ClosestPointOnSegment(queryPoint, a, b);
                if (!IsFiniteVec3(closest)) continue;
                const float dist = Vec3::Length(
                    Vec3(closest.x - queryPoint.x, closest.y - queryPoint.y,
                         closest.z - queryPoint.z));
                if (!std::isfinite(dist) || dist > bestDistance) continue;
                if (found && dist >= bestDistance) continue;
                bestDistance = dist;
                bestPoint = closest;
                bestFace = static_cast<uint32>(face);
                bestEdge = static_cast<uint32>(face * 3u + edge);
                found = true;
            }
        }
        if (!found) return false;
        outPoint = bestPoint;
        if (outFaceIndex) *outFaceIndex = bestFace;
        if (outEdgeIndex) *outEdgeIndex = bestEdge;
        return true;
    }

} // namespace Engine

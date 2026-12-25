#pragma once

/**
 * @file EditorUvUnwrap.h
 * @brief UV projections, conformal island unfolding and deterministic packing
 *        (9.409).
 *
 * Pure logic operating on UvDocument + mesh positions:
 *  - planar / box / cylindrical projections,
 *  - per-island angle/length-preserving BFS unfolding,
 *  - texel-density-equalizing shelf packing inside [0,1]^2 with padding.
 * Every operation is all-or-nothing and rejects invalid geometry.
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Editor/EditorMeshEdit.h"
#include "Engine/Editor/EditorUvDocument.h"
#include "Engine/Editor/EditorSurfaceBrush.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <vector>

namespace Engine {

    inline bool ProjectPlanarUvDocument(const Mesh& mesh, UvDocument& doc,
                                        UvProjectionAxis axis,
                                        float32 tileSize = 1.0f,
                                        const Vec2& offset = Vec2(0.0f, 0.0f)) {
        if (!ValidateUvDocumentForMesh(mesh, doc) ||
            !std::isfinite(tileSize) || tileSize <= 0.0f ||
            !IsFiniteUv(offset))
            return false;
        const auto& vertices = mesh.GetVertices();
        for (const Vertex3D& vertex : vertices) {
            if (!IsFinite(vertex.position)) return false;
        }
        std::vector<Vec2> projected(vertices.size());
        for (size_t i = 0; i < vertices.size(); ++i) {
            const Vec3& p = vertices[i].position;
            float32 u = 0.0f;
            float32 v = 0.0f;
            switch (axis) {
                case UvProjectionAxis::X:
                    u = p.z;
                    v = p.y;
                    break;
                case UvProjectionAxis::Y:
                    u = p.x;
                    v = p.z;
                    break;
                case UvProjectionAxis::Z:
                    u = p.x;
                    v = p.y;
                    break;
            }
            projected[i] = Vec2(u / tileSize + offset.x,
                                v / tileSize + offset.y);
        }
        doc.uvs = std::move(projected);
        return true;
    }

    inline Vec3 DominantBoxAxis(const Vec3& normal) {
        const float32 ax = std::fabs(normal.x);
        const float32 ay = std::fabs(normal.y);
        const float32 az = std::fabs(normal.z);
        if (ax >= ay && ax >= az)
            return Vec3(normal.x < 0.0f ? -1.0f : 1.0f, 0.0f, 0.0f);
        if (ay >= az)
            return Vec3(0.0f, normal.y < 0.0f ? -1.0f : 1.0f, 0.0f);
        return Vec3(0.0f, 0.0f, normal.z < 0.0f ? -1.0f : 1.0f);
    }

    /// Box projection. Each vertex uses the dominant axis of its accumulated
    /// incident face normal (falling back to the stored vertex normal, then
    /// +Z for isolated vertices), so axis-aligned cubes project cleanly.
    inline bool ProjectBoxUvDocument(const Mesh& mesh, UvDocument& doc,
                                     float32 tileSize = 1.0f,
                                     const Vec2& offset = Vec2(0.0f, 0.0f)) {
        if (!ValidateUvDocumentForMesh(mesh, doc) ||
            !std::isfinite(tileSize) || tileSize <= 0.0f ||
            !IsFiniteUv(offset))
            return false;
        const auto& vertices = mesh.GetVertices();
        for (const Vertex3D& vertex : vertices) {
            if (!IsFinite(vertex.position)) return false;
        }
        std::vector<Vec3> accumulated(vertices.size(), Vec3(0.0f, 0.0f, 0.0f));
        const auto& indices = doc.triangles;
        for (size_t t = 0; t + 2 < indices.size(); t += 3) {
            const Vec3& p0 = vertices[indices[t + 0]].position;
            const Vec3& p1 = vertices[indices[t + 1]].position;
            const Vec3& p2 = vertices[indices[t + 2]].position;
            const Vec3 faceNormal =
                Vec3::Cross(p1 - p0, p2 - p0);
            for (int k = 0; k < 3; ++k) {
                const uint32 index = indices[t + static_cast<size_t>(k)];
                accumulated[index] = accumulated[index] + faceNormal;
            }
        }
        std::vector<Vec2> projected(vertices.size());
        for (size_t i = 0; i < vertices.size(); ++i) {
            Vec3 normal = accumulated[i];
            if (Vec3::LengthSq(normal) <= 1e-12f) {
                if (IsFinite(vertices[i].normal) &&
                    Vec3::LengthSq(vertices[i].normal) > 1e-12f)
                    normal = vertices[i].normal;
                else
                    normal = Vec3(0.0f, 0.0f, 1.0f);
            }
            const Vec3 axis = DominantBoxAxis(normal);
            const Vec3& p = vertices[i].position;
            float32 u = 0.0f;
            float32 v = 0.0f;
            if (axis.x != 0.0f) {
                u = p.z;
                v = p.y;
            } else if (axis.y != 0.0f) {
                u = p.x;
                v = p.z;
            } else {
                u = p.x;
                v = p.y;
            }
            projected[i] = Vec2(u / tileSize + offset.x,
                                v / tileSize + offset.y);
        }
        doc.uvs = std::move(projected);
        return true;
    }

    /// Cylindrical projection around @p axis. U wraps atan2 into [0,1];
    /// V is the axial coordinate divided by @p tileSize.
    inline bool ProjectCylindricalUvDocument(const Mesh& mesh, UvDocument& doc,
                                             UvProjectionAxis axis,
                                             float32 tileSize = 1.0f,
                                             float32 vOffset = 0.0f) {
        if (!ValidateUvDocumentForMesh(mesh, doc) ||
            !std::isfinite(tileSize) || tileSize <= 0.0f ||
            !std::isfinite(vOffset))
            return false;
        const auto& vertices = mesh.GetVertices();
        for (const Vertex3D& vertex : vertices) {
            if (!IsFinite(vertex.position)) return false;
        }
        const float32 kTwoPi = 6.28318530717958647692f;
        std::vector<Vec2> projected(vertices.size());
        for (size_t i = 0; i < vertices.size(); ++i) {
            const Vec3& p = vertices[i].position;
            float32 angle = 0.0f;
            float32 axial = 0.0f;
            switch (axis) {
                case UvProjectionAxis::X:
                    angle = std::atan2(p.z, p.y);
                    axial = p.x;
                    break;
                case UvProjectionAxis::Y:
                    angle = std::atan2(p.x, p.z);
                    axial = p.y;
                    break;
                case UvProjectionAxis::Z:
                    angle = std::atan2(p.y, p.x);
                    axial = p.z;
                    break;
            }
            float32 u = angle / kTwoPi + 0.5f;
            u = (std::max)(0.0f, (std::min)(1.0f, u));
            projected[i] = Vec2(u, axial / tileSize + vOffset);
        }
        doc.uvs = std::move(projected);
        return true;
    }

    /// Spherical projection: @p axis defines the pole direction. U is the
    /// longitude (atan2 of the two perpendicular axes, clamped 0..1 after
    /// wrapping) and V the latitude (asin of the axial component over the
    /// full radius, 0 at the -pole and 1 at the +pole). Both are divided
    /// by @p tileSize and V is shifted by @p vOffset. Rejects invalid
    /// documents, non-finite positions/parameters and degenerate origins.
    inline bool ProjectSphericalUvDocument(
        const Mesh& mesh, UvDocument& doc, UvProjectionAxis axis,
        float32 tileSize = 1.0f, float32 vOffset = 0.0f) {
        if (!ValidateUvDocumentForMesh(mesh, doc) ||
            !std::isfinite(tileSize) || tileSize <= 0.0f ||
            !std::isfinite(vOffset))
            return false;
        const auto& vertices = mesh.GetVertices();
        for (const Vertex3D& vertex : vertices) {
            if (!IsFinite(vertex.position)) return false;
        }
        const float32 kTwoPi = 6.28318530717958647692f;
        const float32 kPi = 3.14159265358979323846f;
        std::vector<Vec2> projected(vertices.size());
        for (size_t i = 0; i < vertices.size(); ++i) {
            const Vec3& p = vertices[i].position;
            float32 angle = 0.0f;
            float32 axial = 0.0f;
            float32 otherA = 0.0f;
            float32 otherB = 0.0f;
            switch (axis) {
                case UvProjectionAxis::X:
                    axial = p.x;
                    otherA = p.z;
                    otherB = p.y;
                    break;
                case UvProjectionAxis::Y:
                    axial = p.y;
                    otherA = p.x;
                    otherB = p.z;
                    break;
                case UvProjectionAxis::Z:
                    axial = p.z;
                    otherA = p.y;
                    otherB = p.x;
                    break;
            }
            angle = std::atan2(otherA, otherB);
            const float32 radius = Vec3::Length(p);
            float32 ratio = 0.0f;
            if (radius > 1e-12f) ratio = axial / radius;
            ratio = (std::max)(-1.0f, (std::min)(1.0f, ratio));
            if (!std::isfinite(ratio)) ratio = 0.0f;
            float32 u = angle / kTwoPi + 0.5f;
            u = (std::max)(0.0f, (std::min)(1.0f, u));
            const float32 v = 0.5f + std::asin(ratio) / kPi;
            if (!std::isfinite(u) || !std::isfinite(v)) return false;
            projected[i] = Vec2(u / tileSize,
                                v / tileSize + vOffset);
        }
        doc.uvs = std::move(projected);
        return true;
    }

    // ── Angle-preserving island unfolding ─────────────────────────────

    namespace UvUnwrapDetail {
        inline float32 Cross2D(const Vec2& a, const Vec2& b) {
            return a.x * b.y - a.y * b.x;
        }

        inline Vec2 SolveThirdPoint(const Vec2& a, const Vec2& b,
                                    const Vec2& opposite, float32 rA,
                                    float32 rB, bool& ok) {
            ok = false;
            const Vec2 ab = b - a;
            const float32 d = Vec2::Length(ab);
            if (d <= 1e-8f) return Vec2(0.0f, 0.0f);
            const float32 aDist =
                (rA * rA - rB * rB + d * d) / (2.0f * d);
            float32 h2 = rA * rA - aDist * aDist;
            if (h2 < -1e-4f * (rA * rA + 1.0f)) return Vec2(0.0f, 0.0f);
            if (h2 < 0.0f) h2 = 0.0f;
            const float32 h = std::sqrt(h2);
            const Vec2 unit = ab / d;
            const Vec2 base = a + unit * aDist;
            const Vec2 perp(-unit.y, unit.x);
            const Vec2 candidateA = base + perp * h;
            const Vec2 candidateB = base - perp * h;
            const float32 sideOpposite =
                Cross2D(ab, opposite - a);
            if (std::fabs(sideOpposite) <= 1e-9f) {
                ok = true;
                return candidateA;
            }
            const float32 signA = Cross2D(ab, candidateA - a);
            ok = true;
            return signA * sideOpposite <= 0.0f ? candidateA : candidateB;
        }
    } // namespace UvUnwrapDetail

    /// Unfolds each UV island by propagating 2D frames across shared edges,
    /// preserving every triangle's edge lengths and angles relative to the
    /// seed triangle. Works in temp storage and only commits if every triangle
    /// is well-formed. Unused vertices keep their previous UVs.
    inline bool UnfoldUvIslands(const Mesh& mesh, UvDocument& doc,
                                std::vector<UvIsland>* outIslands = nullptr) {
        if (!ValidateUvDocumentForMesh(mesh, doc)) return false;
        const auto& vertices = mesh.GetVertices();
        for (const Vertex3D& vertex : vertices) {
            if (!IsFinite(vertex.position)) return false;
        }
        std::vector<UvIsland> islands;
        if (!ExtractUvIslands(doc, islands)) return false;
        if (islands.empty()) return false;

        std::vector<Vec2> tempUvs = doc.uvs;
        const size_t triangleCount = doc.triangles.size() / 3;
        std::vector<bool> visited(triangleCount, false);
        std::vector<bool> hasUv(vertices.size(), false);

        for (const UvIsland& island : islands) {
            std::map<UvEdge, std::vector<uint32>> edgeToTriangles;
            for (uint32 t : island.triangles) {
                const uint32 a = doc.triangles[t * 3 + 0];
                const uint32 b = doc.triangles[t * 3 + 1];
                const uint32 c = doc.triangles[t * 3 + 2];
                edgeToTriangles[MakeUvEdge(a, b)].push_back(t);
                edgeToTriangles[MakeUvEdge(b, c)].push_back(t);
                edgeToTriangles[MakeUvEdge(c, a)].push_back(t);
            }

            float32 offsetX = 0.0f;
            for (uint32 seedTriangle : island.triangles) {
                if (visited[seedTriangle]) continue;
                const uint32 seed[3] = {doc.triangles[seedTriangle * 3 + 0],
                                        doc.triangles[seedTriangle * 3 + 1],
                                        doc.triangles[seedTriangle * 3 + 2]};
                if (hasUv[seed[0]] || hasUv[seed[1]] || hasUv[seed[2]])
                    return false; // bow-tie component cannot share one UV
                const Vec3& s0 = vertices[seed[0]].position;
                const Vec3& s1 = vertices[seed[1]].position;
                const Vec3& s2 = vertices[seed[2]].position;
                const Vec3 e1 = s1 - s0;
                const Vec3 e2 = s2 - s0;
                const float32 len1 = Vec3::Length(e1);
                if (Vec3::Length(Vec3::Cross(e1, e2)) <= 1e-8f ||
                    len1 <= 1e-8f)
                    return false;
                tempUvs[seed[0]] = Vec2(offsetX, 0.0f);
                tempUvs[seed[1]] = Vec2(offsetX + len1, 0.0f);
                const float32 x2 = Vec3::Dot(e2, e1) / len1;
                const float32 y2Sq = Vec3::LengthSq(e2) - x2 * x2;
                if (y2Sq < -1e-4f * (Vec3::LengthSq(e2) + 1.0f)) return false;
                tempUvs[seed[2]] =
                    Vec2(offsetX + x2, std::sqrt((std::max)(0.0f, y2Sq)));
                hasUv[seed[0]] = true;
                hasUv[seed[1]] = true;
                hasUv[seed[2]] = true;

                std::vector<uint32> queue;
                queue.push_back(seedTriangle);
                visited[seedTriangle] = true;
                size_t head = 0;
                while (head < queue.size()) {
                    const uint32 current = queue[head++];
                    const uint32 tri[3] = {
                        doc.triangles[current * 3 + 0],
                        doc.triangles[current * 3 + 1],
                        doc.triangles[current * 3 + 2]};
                    for (int e = 0; e < 3; ++e) {
                        const uint32 u = tri[e];
                        const uint32 v = tri[(e + 1) % 3];
                        const uint32 w = tri[(e + 2) % 3];
                        const UvEdge edge = MakeUvEdge(u, v);
                        auto it = edgeToTriangles.find(edge);
                        if (it == edgeToTriangles.end()) continue;
                        for (uint32 neighbor : it->second) {
                            if (neighbor == current || visited[neighbor])
                                continue;
                            const uint32 ntri[3] = {
                                doc.triangles[neighbor * 3 + 0],
                                doc.triangles[neighbor * 3 + 1],
                                doc.triangles[neighbor * 3 + 2]};
                            uint32 third = ntri[0];
                            if (third == u || third == v) {
                                third = (ntri[1] == u || ntri[1] == v)
                                            ? ntri[2]
                                            : ntri[1];
                            }
                            if (!hasUv[third]) {
                                if (third == u || third == v) return false;
                                const Vec3& pu = vertices[u].position;
                                const Vec3& pv = vertices[v].position;
                                const Vec3& pw = vertices[third].position;
                                bool ok = false;
                                const Vec2 solved = UvUnwrapDetail::SolveThirdPoint(
                                    tempUvs[u], tempUvs[v], tempUvs[w],
                                    Vec3::Length(pw - pu),
                                    Vec3::Length(pw - pv), ok);
                                if (!ok) return false;
                                tempUvs[third] = solved;
                                hasUv[third] = true;
                            }
                            visited[neighbor] = true;
                            queue.push_back(neighbor);
                        }
                    }
                }
                float32 maxX = offsetX;
                for (uint32 v : island.vertices)
                    maxX = (std::max)(maxX, tempUvs[v].x);
                offsetX = maxX + 1.0f;
            }
        }

        doc.uvs = std::move(tempUvs);
        if (outIslands) {
            if (!ExtractUvIslands(doc, *outIslands)) return false;
        }
        return true;
    }

    // ── Deterministic density-equalizing pack ─────────────────────────

    /// Packs every island into [padding, 1-padding]^2 with at least @p padding
    /// between bounding boxes. Islands are first scaled so UV area is
    /// proportional to 3D surface area (equal texel density), then shelf-packed
    /// in deterministic height-descending order with one global shrink factor.
    /// Fail-closed: invalid document, degenerate islands or impossible padding
    /// leave @p doc untouched.
    /// Average Islands Scale: scales every UV island about its UV bounds
    /// center so all islands share the scene's area-weighted texel density
    /// (total UV area / total 3D surface area). Rejects invalid doc/mesh,
    /// empty islands, degenerate 3D/UV areas or non-finite values; doc and
    /// @p outIslands are untouched on failure.
    inline bool AverageUvIslandScale(
        const Mesh& mesh, UvDocument& doc,
        std::vector<UvIsland>* outIslands = nullptr) {
        if (!ValidateUvDocumentForMesh(mesh, doc)) return false;
        const auto& vertices = mesh.GetVertices();
        for (const Vertex3D& vertex : vertices) {
            if (!IsFinite(vertex.position)) return false;
        }
        std::vector<UvIsland> islands;
        if (!ExtractUvIslands(doc, islands)) return false;
        if (islands.empty()) return false;
        std::vector<float32> surfaceAreas(islands.size(), 0.0f);
        double totalSurface = 0.0;
        double totalUv = 0.0;
        for (size_t i = 0; i < islands.size(); ++i) {
            const UvIsland& island = islands[i];
            float32 surfaceArea = 0.0f;
            for (uint32 t : island.triangles) {
                const Vec3& p0 = vertices[doc.triangles[t * 3u + 0u]].position;
                const Vec3& p1 = vertices[doc.triangles[t * 3u + 1u]].position;
                const Vec3& p2 = vertices[doc.triangles[t * 3u + 2u]].position;
                surfaceArea +=
                    0.5f * Vec3::Length(Vec3::Cross(p1 - p0, p2 - p0));
            }
            if (!std::isfinite(surfaceArea) || surfaceArea <= 1e-10f ||
                !std::isfinite(island.uvArea) || island.uvArea <= 1e-12f)
                return false;
            surfaceAreas[i] = surfaceArea;
            totalSurface += surfaceArea;
            totalUv += island.uvArea;
        }
        if (!std::isfinite(totalSurface) || !std::isfinite(totalUv) ||
            totalSurface <= 1e-12 || totalUv <= 1e-12)
            return false;
        const double averageDensity = totalUv / totalSurface;
        if (!std::isfinite(averageDensity) || averageDensity <= 0.0)
            return false;
        std::vector<Vec2> uvs = doc.uvs;
        for (size_t i = 0; i < islands.size(); ++i) {
            const UvIsland& island = islands[i];
            const double targetUvArea =
                static_cast<double>(surfaceAreas[i]) * averageDensity;
            const double scaleSq = targetUvArea / island.uvArea;
            if (!std::isfinite(scaleSq) || scaleSq <= 0.0) return false;
            const float32 scale = static_cast<float32>(std::sqrt(scaleSq));
            if (!std::isfinite(scale) || scale <= 0.0f) return false;
            const Vec2 center((island.boundsMin.x + island.boundsMax.x) * 0.5f,
                              (island.boundsMin.y + island.boundsMax.y) * 0.5f);
            for (uint32 v : island.vertices) {
                if (v >= uvs.size()) return false;
                const Vec2 d(uvs[v].x - center.x, uvs[v].y - center.y);
                uvs[v] = Vec2(center.x + d.x * scale,
                              center.y + d.y * scale);
                if (!IsFiniteUv(uvs[v])) return false;
            }
        }
        UvDocument result = doc;
        result.uvs = std::move(uvs);
        if (!ValidateUvDocument(result)) return false;
        std::vector<UvIsland> updatedIslands;
        if (outIslands) {
            if (!ExtractUvIslands(result, updatedIslands)) return false;
        }
        doc.uvs = std::move(result.uvs);
        if (outIslands) *outIslands = std::move(updatedIslands);
        return true;
    }

    /// Packs all UV islands into [padding, 1-padding]: equalizes texel density
    /// (UV area = 3D area per island), then shelf-packs with one global scale
    /// and deterministic ordering. When @p allowRotation is true tall islands
    /// (height > width) are rotated 90 degrees around their bounds center to
    /// landscape orientation before packing; density and padding are preserved.
    inline bool PackUvIslands(const Mesh& mesh, UvDocument& doc,
                              float32 padding = 0.01f,
                              std::vector<UvIsland>* outIslands = nullptr,
                              bool allowRotation = false) {
        if (!ValidateUvDocumentForMesh(mesh, doc) ||
            !std::isfinite(padding) || padding < 0.0f ||
            2.0f * padding >= 1.0f)
            return false;
        std::vector<UvIsland> islands;
        if (!ExtractUvIslands(doc, islands)) return false;
        if (islands.empty()) return false;
        const auto& vertices = mesh.GetVertices();
        for (const Vertex3D& vertex : vertices) {
            if (!IsFinite(vertex.position)) return false;
        }

        // Step 1: density equalization (UV area = 3D area for every island).
        std::vector<Vec2> denseUvs = doc.uvs;
        struct DensityBox {
            Vec2 min{0.0f, 0.0f};
            Vec2 max{0.0f, 0.0f};
            float32 width = 0.0f;
            float32 height = 0.0f;
        };
        std::vector<DensityBox> boxes(islands.size());
        for (size_t i = 0; i < islands.size(); ++i) {
            const UvIsland& island = islands[i];
            float32 surfaceArea = 0.0f;
            for (uint32 t : island.triangles) {
                const Vec3& p0 =
                    vertices[doc.triangles[t * 3 + 0]].position;
                const Vec3& p1 =
                    vertices[doc.triangles[t * 3 + 1]].position;
                const Vec3& p2 =
                    vertices[doc.triangles[t * 3 + 2]].position;
                surfaceArea +=
                    0.5f * Vec3::Length(Vec3::Cross(p1 - p0, p2 - p0));
            }
            if (surfaceArea <= 1e-10f || island.uvArea <= 1e-12f)
                return false;
            const Vec2 center(
                (island.boundsMin.x + island.boundsMax.x) * 0.5f,
                (island.boundsMin.y + island.boundsMax.y) * 0.5f);
            const float32 factor = std::sqrt(surfaceArea / island.uvArea);
            if (!std::isfinite(factor) || factor <= 0.0f) return false;
            for (uint32 v : island.vertices) {
                const Vec2 d = denseUvs[v] - center;
                denseUvs[v] = Vec2(center.x + d.x * factor,
                                   center.y + d.y * factor);
                if (!IsFiniteUv(denseUvs[v])) return false;
            }
            Vec2 bmin = denseUvs[island.vertices.front()];
            Vec2 bmax = bmin;
            for (uint32 v : island.vertices) {
                bmin.x = (std::min)(bmin.x, denseUvs[v].x);
                bmin.y = (std::min)(bmin.y, denseUvs[v].y);
                bmax.x = (std::max)(bmax.x, denseUvs[v].x);
                bmax.y = (std::max)(bmax.y, denseUvs[v].y);
            }
            DensityBox box;
            box.min = bmin;
            box.max = bmax;
            box.width = bmax.x - bmin.x;
            box.height = bmax.y - bmin.y;
            if (box.width <= 1e-9f || box.height <= 1e-9f) return false;
            if (allowRotation && box.height > box.width) {
                const Vec2 center(box.min.x + box.width * 0.5f,
                                  box.min.y + box.height * 0.5f);
                for (uint32 v : island.vertices) {
                    const Vec2 rel(denseUvs[v].x - center.x,
                                   denseUvs[v].y - center.y);
                    denseUvs[v] = Vec2(center.x - rel.y,
                                       center.y + rel.x);
                    if (!IsFiniteUv(denseUvs[v])) return false;
                }
                Vec2 rmin = denseUvs[island.vertices.front()];
                Vec2 rmax = rmin;
                for (uint32 v : island.vertices) {
                    rmin.x = (std::min)(rmin.x, denseUvs[v].x);
                    rmin.y = (std::min)(rmin.y, denseUvs[v].y);
                    rmax.x = (std::max)(rmax.x, denseUvs[v].x);
                    rmax.y = (std::max)(rmax.y, denseUvs[v].y);
                }
                box.min = rmin;
                box.max = rmax;
                box.width = rmax.x - rmin.x;
                box.height = rmax.y - rmin.y;
                if (box.width <= 1e-9f || box.height <= 1e-9f) return false;
            }
            boxes[i] = box;
        }

        // Step 2: shelf pack with one global shrink factor. Padding is always
        // measured in final UV units, so density equality is preserved.
        const float32 inner = 1.0f - 2.0f * padding;
        float32 bboxAreaSum = 0.0f;
        for (const DensityBox& box : boxes)
            bboxAreaSum += box.width * box.height;
        if (bboxAreaSum <= 1e-12f) return false;
        float32 scale =
            (std::min)(1.0f, std::sqrt(0.65f * inner * inner / bboxAreaSum));
        if (!std::isfinite(scale) || scale <= 0.0f) return false;

        std::vector<uint32> order(islands.size());
        for (uint32 i = 0; i < order.size(); ++i) order[i] = i;
        std::sort(order.begin(), order.end(), [&boxes](uint32 a, uint32 b) {
            if (boxes[a].height != boxes[b].height)
                return boxes[a].height > boxes[b].height;
            return a < b;
        });

        std::vector<Vec2> positions(islands.size());
        bool packed = false;
        for (int attempt = 0; attempt < 48; ++attempt) {
            const float32 maxCoord = 1.0f - padding;
            const float32 eps = 1e-6f;
            float32 cursorX = padding;
            float32 cursorY = padding;
            float32 shelfHeight = 0.0f;
            bool fits = true;
            for (uint32 index : order) {
                const float32 w = boxes[index].width * scale;
                const float32 h = boxes[index].height * scale;
                if (w > inner + eps || h > inner + eps) {
                    fits = false;
                    break;
                }
                if (cursorX > padding + eps &&
                    cursorX + w > maxCoord + eps) {
                    cursorX = padding;
                    cursorY += shelfHeight + padding;
                    shelfHeight = 0.0f;
                }
                if (cursorX + w > maxCoord + eps ||
                    cursorY + h > maxCoord + eps) {
                    fits = false;
                    break;
                }
                positions[index] = Vec2(cursorX, cursorY);
                cursorX += w + padding;
                shelfHeight = (std::max)(shelfHeight, h);
            }
            if (fits) {
                packed = true;
                break;
            }
            scale *= 0.8f;
            if (scale < 1e-6f) break;
        }
        if (!packed) return false;

        std::vector<Vec2> packedUvs = denseUvs;
        for (size_t i = 0; i < islands.size(); ++i) {
            const UvIsland& island = islands[i];
            for (uint32 v : island.vertices) {
                const Vec2 local = denseUvs[v] - boxes[i].min;
                packedUvs[v] = Vec2(positions[i].x + local.x * scale,
                                    positions[i].y + local.y * scale);
                if (!IsFiniteUv(packedUvs[v])) return false;
            }
        }
        doc.uvs = std::move(packedUvs);
        if (outIslands) {
            if (!ExtractUvIslands(doc, *outIslands)) return false;
        }
        return true;
    }

} // namespace Engine

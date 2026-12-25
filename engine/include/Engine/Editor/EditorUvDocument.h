#pragma once

/**
 * @file EditorUvDocument.h
 * @brief UV document model, island extraction and distortion metrics (9.407).
 *
 * Pure logic shared by the standalone UV editor and headless tests: extracts
 * UV0/UV1/UV2 into a document, splits triangles into vertex-connected islands,
 * computes UV/surface areas, per-triangle stretch (singular values of the UV
 * Jacobian) and pairwise triangle overlap area. Invalid documents fail closed.
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Core/Renderer/Mesh.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace Engine {

    /// Number of UV channels exposed by Vertex3D (uv0, uv1, uv2).
    inline constexpr uint32 kUvChannelCount = 3;

    struct UvDocument {
        uint32 channel = 0;
        /// UV per source vertex (same ordering as Mesh vertices).
        std::vector<Vec2> uvs;
        /// Triangle list (3 indices per face), matching Mesh topology.
        std::vector<uint32> triangles;
    };

    inline bool IsFiniteUv(const Vec2& v) {
        return std::isfinite(v.x) && std::isfinite(v.y);
    }

    /// Validates index ranges, triangle arity and finite UV coordinates.
    inline bool ValidateUvDocument(const UvDocument& doc) {
        if (doc.channel >= kUvChannelCount) return false;
        if (doc.triangles.size() % 3 != 0) return false;
        for (const Vec2& uv : doc.uvs) {
            if (!IsFiniteUv(uv)) return false;
        }
        for (uint32 index : doc.triangles) {
            if (index >= doc.uvs.size()) return false;
        }
        return true;
    }

    inline bool ValidateUvDocumentForMesh(const Mesh& mesh,
                                          const UvDocument& doc) {
        if (!ValidateUvDocument(doc)) return false;
        if (doc.uvs.size() != mesh.GetVertices().size()) return false;
        if (doc.triangles != mesh.GetIndices()) return false;
        return true;
    }

    /// Extracts one UV channel (0 = texCoord, 1 = uv1, 2 = uv2).
    inline bool ExtractUvDocument(const Mesh& mesh, uint32 channel,
                                  UvDocument& outDoc) {
        if (channel >= kUvChannelCount) return false;
        const auto& vertices = mesh.GetVertices();
        const auto& indices = mesh.GetIndices();
        if (vertices.empty() || indices.empty() || indices.size() % 3 != 0)
            return false;
        UvDocument doc;
        doc.channel = channel;
        doc.uvs.reserve(vertices.size());
        for (const Vertex3D& vertex : vertices) {
            const Vec2 uv = channel == 0   ? vertex.texCoord
                            : channel == 1 ? vertex.uv1
                                           : vertex.uv2;
            if (!IsFiniteUv(uv)) return false;
            doc.uvs.push_back(uv);
        }
        for (uint32 index : indices) {
            if (index >= vertices.size()) return false;
        }
        doc.triangles = indices;
        outDoc = std::move(doc);
        return true;
    }

    /// Extracts every available channel in order (0, 1, 2). Returns an empty
    /// vector if the mesh topology itself is invalid or any channel is
    /// non-finite (fail-closed).
    inline std::vector<UvDocument> ExtractAllUvDocuments(const Mesh& mesh) {
        std::vector<UvDocument> result;
        result.reserve(kUvChannelCount);
        for (uint32 channel = 0; channel < kUvChannelCount; ++channel) {
            UvDocument doc;
            if (!ExtractUvDocument(mesh, channel, doc)) return {};
            result.push_back(std::move(doc));
        }
        return result;
    }

    // ── Channel management ───────────────────────────────────────────

    /// Reads one channel from a vertex (0 = texCoord, 1 = uv1, 2 = uv2).
    inline Vec2 GetVertexUvChannel(const Vertex3D& vertex, uint32 channel) {
        return channel == 0 ? vertex.texCoord
               : channel == 1 ? vertex.uv1
                              : vertex.uv2;
    }

    inline void SetVertexUvChannel(Vertex3D& vertex, uint32 channel,
                                   const Vec2& uv) {
        if (channel == 0)
            vertex.texCoord = uv;
        else if (channel == 1)
            vertex.uv1 = uv;
        else
            vertex.uv2 = uv;
    }

    /// Copies every vertex's UV from @p sourceChannel to @p targetChannel.
    /// Rejects invalid meshes, out-of-range/equal channels and non-finite
    /// source UVs without touching the mesh.
    inline bool CopyUvChannel(Mesh& mesh, uint32 sourceChannel,
                              uint32 targetChannel) {
        if (!mesh.IsValid() || sourceChannel >= kUvChannelCount ||
            targetChannel >= kUvChannelCount || sourceChannel == targetChannel)
            return false;
        std::vector<Vertex3D> vertices = mesh.GetVertices();
        for (const Vertex3D& vertex : vertices) {
            if (!IsFiniteUv(GetVertexUvChannel(vertex, sourceChannel)))
                return false;
        }
        for (Vertex3D& vertex : vertices) {
            const Vec2 uv = GetVertexUvChannel(vertex, sourceChannel);
            SetVertexUvChannel(vertex, targetChannel, uv);
        }
        mesh.SetVertices(vertices);
        return true;
    }

    /// Swaps two UV channels on every vertex. Rejects invalid meshes,
    /// out-of-range/equal channels and non-finite values in either channel
    /// without touching the mesh.
    inline bool SwapUvChannels(Mesh& mesh, uint32 channelA, uint32 channelB) {
        if (!mesh.IsValid() || channelA >= kUvChannelCount ||
            channelB >= kUvChannelCount || channelA == channelB)
            return false;
        std::vector<Vertex3D> vertices = mesh.GetVertices();
        for (const Vertex3D& vertex : vertices) {
            if (!IsFiniteUv(GetVertexUvChannel(vertex, channelA)) ||
                !IsFiniteUv(GetVertexUvChannel(vertex, channelB)))
                return false;
        }
        for (Vertex3D& vertex : vertices) {
            const Vec2 a = GetVertexUvChannel(vertex, channelA);
            const Vec2 b = GetVertexUvChannel(vertex, channelB);
            SetVertexUvChannel(vertex, channelA, b);
            SetVertexUvChannel(vertex, channelB, a);
        }
        mesh.SetVertices(vertices);
        return true;
    }

    /// Clears one UV channel to (0,0) on every vertex. Rejects invalid
    /// meshes and out-of-range channels without touching the mesh.
    inline bool ClearUvChannel(Mesh& mesh, uint32 channel) {
        if (!mesh.IsValid() || channel >= kUvChannelCount) return false;
        std::vector<Vertex3D> vertices = mesh.GetVertices();
        for (Vertex3D& vertex : vertices)
            SetVertexUvChannel(vertex, channel, Vec2(0.0f, 0.0f));
        mesh.SetVertices(vertices);
        return true;
    }

    // ── Islands ───────────────────────────────────────────────────────

    struct UvIsland {
        uint32 id = 0;
        /// Face indices (triangle index, not vertex index), ascending.
        std::vector<uint32> triangles;
        /// Unique source vertex indices, ascending.
        std::vector<uint32> vertices;
        Vec2 boundsMin{0.0f, 0.0f};
        Vec2 boundsMax{0.0f, 0.0f};
        /// Sum of absolute UV triangle areas in this island.
        float32 uvArea = 0.0f;
    };

    inline float32 UvTriangleArea(const Vec2& a, const Vec2& b,
                                  const Vec2& c) {
        const float32 cross =
            (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        return 0.5f * std::fabs(cross);
    }

    /// Splits the document into connected components of triangles sharing
    /// vertex indices. Islands are ordered by their first triangle index;
    /// triangle and vertex lists are sorted ascending. Fail-closed on invalid
    /// documents (returns false and leaves @p outIslands untouched).
    inline bool ExtractUvIslands(const UvDocument& doc,
                                 std::vector<UvIsland>& outIslands) {
        if (!ValidateUvDocument(doc)) return false;
        std::vector<UvIsland> islands;
        if (doc.triangles.empty()) {
            outIslands.clear();
            return true;
        }

        std::vector<uint32> parent(doc.uvs.size());
        for (uint32 i = 0; i < parent.size(); ++i) parent[i] = i;
        auto findRoot = [&parent](uint32 v) {
            while (parent[v] != v) {
                parent[v] = parent[parent[v]];
                v = parent[v];
            }
            return v;
        };
        auto unite = [&parent, &findRoot](uint32 a, uint32 b) {
            const uint32 ra = findRoot(a);
            const uint32 rb = findRoot(b);
            if (ra != rb) parent[rb] = ra;
        };

        const size_t triangleCount = doc.triangles.size() / 3;
        for (size_t t = 0; t < triangleCount; ++t) {
            const uint32 a = doc.triangles[t * 3 + 0];
            const uint32 b = doc.triangles[t * 3 + 1];
            const uint32 c = doc.triangles[t * 3 + 2];
            unite(a, b);
            unite(b, c);
        }

        // Map component root to island slot in first-triangle order.
        std::vector<int32> rootToIsland(doc.uvs.size(), -1);
        for (size_t t = 0; t < triangleCount; ++t) {
            const uint32 a = doc.triangles[t * 3 + 0];
            const uint32 b = doc.triangles[t * 3 + 1];
            const uint32 c = doc.triangles[t * 3 + 2];
            const uint32 root = findRoot(a);
            int32 slot = rootToIsland[root];
            if (slot < 0) {
                slot = static_cast<int32>(islands.size());
                rootToIsland[root] = slot;
                UvIsland island;
                island.id = static_cast<uint32>(slot);
                islands.push_back(island);
            }
            UvIsland& island = islands[static_cast<size_t>(slot)];
            island.triangles.push_back(static_cast<uint32>(t));
            island.vertices.push_back(a);
            island.vertices.push_back(b);
            island.vertices.push_back(c);
        }

        for (UvIsland& island : islands) {
            std::sort(island.vertices.begin(), island.vertices.end());
            island.vertices.erase(
                std::unique(island.vertices.begin(), island.vertices.end()),
                island.vertices.end());
            island.boundsMin = doc.uvs[island.vertices.front()];
            island.boundsMax = island.boundsMin;
            for (uint32 vertex : island.vertices) {
                const Vec2& uv = doc.uvs[vertex];
                island.boundsMin.x = (std::min)(island.boundsMin.x, uv.x);
                island.boundsMin.y = (std::min)(island.boundsMin.y, uv.y);
                island.boundsMax.x = (std::max)(island.boundsMax.x, uv.x);
                island.boundsMax.y = (std::max)(island.boundsMax.y, uv.y);
            }
            island.uvArea = 0.0f;
            for (uint32 triangle : island.triangles) {
                island.uvArea += UvTriangleArea(
                    doc.uvs[doc.triangles[triangle * 3 + 0]],
                    doc.uvs[doc.triangles[triangle * 3 + 1]],
                    doc.uvs[doc.triangles[triangle * 3 + 2]]);
            }
        }

        outIslands = std::move(islands);
        return true;
    }

    // ── Overlap area (convex polygon clipping) ────────────────────────

    inline float32 UvSignedArea(const Vec2& a, const Vec2& b,
                                const Vec2& c) {
        return 0.5f * ((b.x - a.x) * (c.y - a.y) -
                       (b.y - a.y) * (c.x - a.x));
    }

    namespace UvDetail {
        inline float32 Cross2D(const Vec2& a, const Vec2& b) {
            return a.x * b.y - a.y * b.x;
        }

        inline bool ClipAgainstEdge(const std::vector<Vec2>& poly,
                                    const Vec2& edgeA, const Vec2& edgeB,
                                    std::vector<Vec2>& out) {
            out.clear();
            if (poly.empty()) return false;
            const Vec2 edge = edgeB - edgeA;
            const float32 eps = 1e-7f;
            for (size_t i = 0; i < poly.size(); ++i) {
                const Vec2& s = poly[i];
                const Vec2& e = poly[(i + 1) % poly.size()];
                const float32 ds =
                    Cross2D(edge, Vec2(s.x - edgeA.x, s.y - edgeA.y));
                const float32 de =
                    Cross2D(edge, Vec2(e.x - edgeA.x, e.y - edgeA.y));
                const bool insideS = ds >= -eps;
                const bool insideE = de >= -eps;
                if (insideS && insideE) {
                    out.push_back(e);
                } else if (insideS != insideE) {
                    const float32 denom = ds - de;
                    if (std::fabs(denom) > 1e-12f) {
                        const float32 t = ds / denom;
                        out.push_back(Vec2(s.x + (e.x - s.x) * t,
                                           s.y + (e.y - s.y) * t));
                    }
                    if (insideE) out.push_back(e);
                }
            }
            return out.size() >= 3;
        }
    } // namespace UvDetail

    /// Area of intersection of two UV triangles (zero when disjoint or just
    /// touching). Deterministic half-plane clipping.
    inline float32 UvTriangleOverlapArea(const Vec2& a0, const Vec2& a1,
                                         const Vec2& a2, const Vec2& b0,
                                         const Vec2& b1, const Vec2& b2) {
        if (UvTriangleArea(a0, a1, a2) <= 1e-10f ||
            UvTriangleArea(b0, b1, b2) <= 1e-10f)
            return 0.0f;

        Vec2 clip0 = b0;
        Vec2 clip1 = b1;
        Vec2 clip2 = b2;
        if (UvSignedArea(b0, b1, b2) < 0.0f) std::swap(clip1, clip2);

        std::vector<Vec2> poly = {a0, a1, a2};
        std::vector<Vec2> next;
        const Vec2 clip[3] = {clip0, clip1, clip2};
        for (int i = 0; i < 3; ++i) {
            if (!UvDetail::ClipAgainstEdge(poly, clip[i], clip[(i + 1) % 3],
                                           next))
                return 0.0f;
            poly.swap(next);
        }
        if (poly.size() < 3) return 0.0f;
        float32 area = 0.0f;
        for (size_t i = 0; i < poly.size(); ++i) {
            const Vec2& p = poly[i];
            const Vec2& q = poly[(i + 1) % poly.size()];
            area += p.x * q.y - q.x * p.y;
        }
        return 0.5f * std::fabs(area);
    }

    // ── Surface area / stretch / overlap metrics ──────────────────────

    struct UvTriangleMetrics {
        float32 surfaceArea = 0.0f;
        float32 uvArea = 0.0f;
        /// uvArea / surfaceArea (1 = area preserving).
        float32 areaScale = 0.0f;
        /// Largest/smallest singular value of the 3D -> UV Jacobian
        /// (1 = conformal, >1 = stretched in one direction).
        float32 anisotropy = 0.0f;
        bool degenerate = true;
    };

    inline bool ComputeUvTriangleMetrics(const Mesh& mesh,
                                         const UvDocument& doc,
                                         uint32 triangleIndex,
                                         UvTriangleMetrics& outMetrics) {
        if (!ValidateUvDocumentForMesh(mesh, doc)) return false;
        if (static_cast<size_t>(triangleIndex) >= doc.triangles.size() / 3)
            return false;
        const auto& vertices = mesh.GetVertices();
        const uint32 i0 = doc.triangles[triangleIndex * 3 + 0];
        const uint32 i1 = doc.triangles[triangleIndex * 3 + 1];
        const uint32 i2 = doc.triangles[triangleIndex * 3 + 2];
        const Vec3& p0 = vertices[i0].position;
        const Vec3& p1 = vertices[i1].position;
        const Vec3& p2 = vertices[i2].position;
        const Vec2& u0 = doc.uvs[i0];
        const Vec2& u1 = doc.uvs[i1];
        const Vec2& u2 = doc.uvs[i2];

        const Vec3 e1 = p1 - p0;
        const Vec3 e2 = p2 - p0;
        const float32 ga = Vec3::Dot(e1, e1);
        const float32 gb = Vec3::Dot(e1, e2);
        const float32 gc = Vec3::Dot(e2, e2);
        const float32 detL = ga * gc - gb * gb;
        const Vec2 d1(u1.x - u0.x, u1.y - u0.y);
        const Vec2 d2(u2.x - u0.x, u2.y - u0.y);
        const float32 ma = Vec2::Dot(d1, d1);
        const float32 mb = Vec2::Dot(d1, d2);
        const float32 mc = Vec2::Dot(d2, d2);
        const float32 detM = d1.x * d2.y - d1.y * d2.x;

        UvTriangleMetrics metrics;
        if (detL <= 1e-20f) {
            outMetrics = metrics;
            return true;
        }
        metrics.surfaceArea = 0.5f * std::sqrt(detL);
        metrics.uvArea = 0.5f * std::fabs(detM);
        if (metrics.surfaceArea <= 1e-12f || metrics.uvArea <= 1e-12f) {
            outMetrics = metrics;
            return true;
        }
        metrics.degenerate = false;
        metrics.areaScale = metrics.uvArea / metrics.surfaceArea;

        // Eigenvalues of A A^T = M (L^T L)^-1 M^T.
        const float32 trace = (gc * ma - 2.0f * gb * mb + ga * mc) / detL;
        const float32 det = (detM * detM) / detL;
        const float32 disc = (std::max)(0.0f, trace * trace - 4.0f * det);
        const float32 sigmaMaxSq =
            (std::max)(0.0f, 0.5f * (trace + std::sqrt(disc)));
        const float32 sigmaMinSq =
            (std::max)(0.0f, 0.5f * (trace - std::sqrt(disc)));
        const float32 sigmaMax = std::sqrt(sigmaMaxSq);
        const float32 sigmaMin = std::sqrt(sigmaMinSq);
        if (sigmaMin <= 1e-8f) {
            metrics.degenerate = true;
            metrics.anisotropy = 0.0f;
        } else {
            metrics.anisotropy = sigmaMax / sigmaMin;
        }
        outMetrics = metrics;
        return true;
    }

    struct UvDocumentMetrics {
        float32 totalSurfaceArea = 0.0f;
        float32 totalUvArea = 0.0f;
        float32 minAreaScale = 0.0f;
        float32 maxAreaScale = 0.0f;
        float32 meanAreaScale = 0.0f;
        float32 minAnisotropy = 0.0f;
        float32 maxAnisotropy = 0.0f;
        float32 meanAnisotropy = 0.0f;
        uint32 validTriangles = 0;
        uint32 degenerateTriangles = 0;
        uint32 overlappingPairs = 0;
        float32 overlappingUvArea = 0.0f;
    };

    /// Computes area/stretch/overlap metrics. Fail-closed: invalid mesh/doc
    /// returns false without writing @p outMetrics.
    inline bool ComputeUvDocumentMetrics(const Mesh& mesh,
                                         const UvDocument& doc,
                                         UvDocumentMetrics& outMetrics) {
        if (!ValidateUvDocumentForMesh(mesh, doc)) return false;
        UvDocumentMetrics metrics;
        const size_t triangleCount = doc.triangles.size() / 3;
        float32 sumAreaScale = 0.0f;
        float32 sumAnisotropy = 0.0f;

        std::vector<float32> triUvArea(triangleCount, 0.0f);
        for (size_t t = 0; t < triangleCount; ++t) {
            UvTriangleMetrics tri;
            if (!ComputeUvTriangleMetrics(mesh, doc, static_cast<uint32>(t),
                                          tri))
                return false;
            metrics.totalSurfaceArea += tri.surfaceArea;
            metrics.totalUvArea += tri.uvArea;
            triUvArea[t] = tri.uvArea;
            if (tri.degenerate) {
                ++metrics.degenerateTriangles;
                continue;
            }
            if (metrics.validTriangles == 0) {
                metrics.minAreaScale = metrics.maxAreaScale = tri.areaScale;
                metrics.minAnisotropy = metrics.maxAnisotropy = tri.anisotropy;
            } else {
                metrics.minAreaScale =
                    (std::min)(metrics.minAreaScale, tri.areaScale);
                metrics.maxAreaScale =
                    (std::max)(metrics.maxAreaScale, tri.areaScale);
                metrics.minAnisotropy =
                    (std::min)(metrics.minAnisotropy, tri.anisotropy);
                metrics.maxAnisotropy =
                    (std::max)(metrics.maxAnisotropy, tri.anisotropy);
            }
            sumAreaScale += tri.areaScale;
            sumAnisotropy += tri.anisotropy;
            ++metrics.validTriangles;
        }
        if (metrics.validTriangles > 0) {
            const float32 n = static_cast<float32>(metrics.validTriangles);
            metrics.meanAreaScale = sumAreaScale / n;
            metrics.meanAnisotropy = sumAnisotropy / n;
        }

        const float32 overlapEps = 1e-7f;
        for (size_t a = 0; a < triangleCount; ++a) {
            if (triUvArea[a] <= overlapEps) continue;
            const uint32 ai0 = doc.triangles[a * 3 + 0];
            const uint32 ai1 = doc.triangles[a * 3 + 1];
            const uint32 ai2 = doc.triangles[a * 3 + 2];
            const Vec2& a0 = doc.uvs[ai0];
            const Vec2& a1 = doc.uvs[ai1];
            const Vec2& a2 = doc.uvs[ai2];
            const float32 aMinX = (std::min)({a0.x, a1.x, a2.x});
            const float32 aMaxX = (std::max)({a0.x, a1.x, a2.x});
            const float32 aMinY = (std::min)({a0.y, a1.y, a2.y});
            const float32 aMaxY = (std::max)({a0.y, a1.y, a2.y});
            for (size_t b = a + 1; b < triangleCount; ++b) {
                if (triUvArea[b] <= overlapEps) continue;
                const uint32 bi0 = doc.triangles[b * 3 + 0];
                const uint32 bi1 = doc.triangles[b * 3 + 1];
                const uint32 bi2 = doc.triangles[b * 3 + 2];
                const Vec2& b0 = doc.uvs[bi0];
                const Vec2& b1 = doc.uvs[bi1];
                const Vec2& b2 = doc.uvs[bi2];
                if ((std::max)(b0.x, (std::max)(b1.x, b2.x)) <= aMinX ||
                    (std::min)(b0.x, (std::min)(b1.x, b2.x)) >= aMaxX ||
                    (std::max)(b0.y, (std::max)(b1.y, b2.y)) <= aMinY ||
                    (std::min)(b0.y, (std::min)(b1.y, b2.y)) >= aMaxY)
                    continue;
                const float32 overlap = UvTriangleOverlapArea(
                    a0, a1, a2, b0, b1, b2);
                if (overlap > overlapEps) {
                    ++metrics.overlappingPairs;
                    metrics.overlappingUvArea += overlap;
                }
            }
        }

        outMetrics = metrics;
        return true;
    }

} // namespace Engine

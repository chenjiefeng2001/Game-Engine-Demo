#pragma once

/**
 * @file EditorUvSelection.h
 * @brief UV selection and 2D transform controller (9.408).
 *
 * Pure logic for the standalone UV editor: vertex/edge/face/island selection,
 * marquee and nearest picks, Move/Rotate/Scale about a pivot, pinning,
 * grid/pixel snapping, single-step undo/redo via sparse deltas, and
 * bidirectional conversion to/from mesh sub-element selection.
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Editor/EditorCanvas2D.h"
#include "Engine/Editor/EditorIncrementalTransaction.h"
#include "Engine/Editor/EditorUvDocument.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <set>
#include <utility>
#include <vector>

namespace Engine {

    enum class UvSelectionMode { Vertex, Edge, Face, Island };

    struct UvEdge {
        uint32 a = 0;
        uint32 b = 0;
        bool operator==(const UvEdge& o) const {
            return a == o.a && b == o.b;
        }
        bool operator!=(const UvEdge& o) const { return !(*this == o); }
        bool operator<(const UvEdge& o) const {
            return a < o.a || (a == o.a && b < o.b);
        }
    };

    inline UvEdge MakeUvEdge(uint32 a, uint32 b) {
        return a <= b ? UvEdge{a, b} : UvEdge{b, a};
    }

    /// Unique topology edges in sorted order (degenerate self-edges skipped).
    inline bool ExtractUvEdges(const UvDocument& doc,
                               std::vector<UvEdge>& outEdges) {
        if (!ValidateUvDocument(doc)) return false;
        std::vector<UvEdge> edges;
        const size_t triangleCount = doc.triangles.size() / 3;
        edges.reserve(triangleCount * 3);
        for (size_t t = 0; t < triangleCount; ++t) {
            const uint32 a = doc.triangles[t * 3 + 0];
            const uint32 b = doc.triangles[t * 3 + 1];
            const uint32 c = doc.triangles[t * 3 + 2];
            if (a != b) edges.push_back(MakeUvEdge(a, b));
            if (b != c) edges.push_back(MakeUvEdge(b, c));
            if (c != a) edges.push_back(MakeUvEdge(c, a));
        }
        std::sort(edges.begin(), edges.end());
        edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
        outEdges = std::move(edges);
        return true;
    }

    inline bool UvPointInTriangle(const Vec2& p, const Vec2& a, const Vec2& b,
                                  const Vec2& c) {
        const float32 d1 =
            (p.x - b.x) * (a.y - b.y) - (a.x - b.x) * (p.y - b.y);
        const float32 d2 =
            (p.x - c.x) * (b.y - c.y) - (b.x - c.x) * (p.y - c.y);
        const float32 d3 =
            (p.x - a.x) * (c.y - a.y) - (c.x - a.x) * (p.y - a.y);
        const bool hasNeg = d1 < -1e-7f || d2 < -1e-7f || d3 < -1e-7f;
        const bool hasPos = d1 > 1e-7f || d2 > 1e-7f || d3 > 1e-7f;
        return !(hasNeg && hasPos);
    }

    class UvSelectionController {
    public:
        UvSelectionController() = default;
        explicit UvSelectionController(UvDocument& document) { Bind(document); }

        /// Binds a valid document and resets selection, pins and history.
        bool Bind(UvDocument& document) {
            if (!ValidateUvDocument(document)) return false;
            m_Document = &document;
            m_Mode = UvSelectionMode::Vertex;
            ClearSelection();
            m_Pinned.clear();
            m_History.Clear();
            return true;
        }

        bool IsBound() const { return m_Document != nullptr; }
        const UvDocument& Document() const { return *m_Document; }
        UvDocument& Document() { return *m_Document; }
        UvSelectionMode Mode() const { return m_Mode; }

        /// Switching modes clears the visible selection; pins and history stay.
        bool SetMode(UvSelectionMode mode) {
            if (!m_Document) return false;
            if (mode != m_Mode) {
                m_Mode = mode;
                ClearSelection();
            }
            return true;
        }

        // ── Selection sets ────────────────────────────────────────────

        void ClearSelection() {
            m_SelectedVertices.clear();
            m_SelectedEdges.clear();
            m_SelectedFaces.clear();
            m_SelectedIslands.clear();
        }

        const std::vector<uint32>& SelectedVertices() const {
            return m_SelectedVertices;
        }
        const std::vector<UvEdge>& SelectedEdges() const {
            return m_SelectedEdges;
        }
        const std::vector<uint32>& SelectedFaces() const {
            return m_SelectedFaces;
        }
        const std::vector<uint32>& SelectedIslands() const {
            return m_SelectedIslands;
        }

        bool SelectVertices(const std::vector<uint32>& indices,
                            bool additive = false) {
            if (!HasValidDocument()) return false;
            for (uint32 index : indices) {
                if (index >= m_Document->uvs.size()) return false;
            }
            if (!additive) ClearSelection();
            AppendUnique(m_SelectedVertices, indices);
            return true;
        }

        bool SelectEdges(const std::vector<UvEdge>& edges,
                         bool additive = false) {
            if (!HasValidDocument()) return false;
            std::vector<UvEdge> topology;
            if (!ExtractUvEdges(*m_Document, topology)) return false;
            for (const UvEdge& edge : edges) {
                if (edge.a > edge.b || edge.b >= m_Document->uvs.size())
                    return false;
                if (!std::binary_search(topology.begin(), topology.end(), edge))
                    return false;
            }
            if (!additive) ClearSelection();
            std::vector<UvEdge>& target = m_SelectedEdges;
            target.insert(target.end(), edges.begin(), edges.end());
            std::sort(target.begin(), target.end());
            target.erase(std::unique(target.begin(), target.end()),
                         target.end());
            return true;
        }

        bool SelectFaces(const std::vector<uint32>& indices,
                         bool additive = false) {
            if (!HasValidDocument()) return false;
            const size_t triangleCount = m_Document->triangles.size() / 3;
            for (uint32 index : indices) {
                if (index >= triangleCount) return false;
            }
            if (!additive) ClearSelection();
            AppendUnique(m_SelectedFaces, indices);
            return true;
        }

        bool SelectIslands(const std::vector<uint32>& indices,
                           bool additive = false) {
            if (!HasValidDocument()) return false;
            std::vector<UvIsland> islands;
            if (!ExtractUvIslands(*m_Document, islands)) return false;
            for (uint32 index : indices) {
                if (index >= islands.size()) return false;
            }
            if (!additive) ClearSelection();
            AppendUnique(m_SelectedIslands, indices);
            return true;
        }

        bool SelectAll() {
            if (!HasValidDocument()) return false;
            switch (m_Mode) {
                case UvSelectionMode::Vertex: {
                    std::vector<uint32> all(m_Document->uvs.size());
                    for (uint32 i = 0; i < all.size(); ++i) all[i] = i;
                    return SelectVertices(all, false);
                }
                case UvSelectionMode::Edge: {
                    std::vector<UvEdge> edges;
                    if (!ExtractUvEdges(*m_Document, edges)) return false;
                    return SelectEdges(edges, false);
                }
                case UvSelectionMode::Face: {
                    const uint32 count =
                        static_cast<uint32>(m_Document->triangles.size() / 3);
                    std::vector<uint32> all(count);
                    for (uint32 i = 0; i < count; ++i) all[i] = i;
                    return SelectFaces(all, false);
                }
                case UvSelectionMode::Island: {
                    std::vector<UvIsland> islands;
                    if (!ExtractUvIslands(*m_Document, islands)) return false;
                    std::vector<uint32> all(islands.size());
                    for (uint32 i = 0; i < all.size(); ++i) all[i] = i;
                    return SelectIslands(all, false);
                }
            }
            return false;
        }

        /// Marquee selection in UV world space. Elements are chosen by a
        /// representative point: vertex UV, edge midpoint, face centroid, or
        /// island centroid.
        bool SelectInRect(const Canvas2DRect& rect, bool additive = false) {
            if (!HasValidDocument() || !rect.IsFinite()) return false;
            switch (m_Mode) {
                case UvSelectionMode::Vertex: {
                    std::vector<uint32> hits;
                    for (uint32 i = 0; i < m_Document->uvs.size(); ++i)
                        if (rect.Contains(m_Document->uvs[i])) hits.push_back(i);
                    return SelectVertices(hits, additive);
                }
                case UvSelectionMode::Edge: {
                    std::vector<UvEdge> edges;
                    if (!ExtractUvEdges(*m_Document, edges)) return false;
                    std::vector<UvEdge> hits;
                    for (const UvEdge& edge : edges) {
                        const Vec2& a = m_Document->uvs[edge.a];
                        const Vec2& b = m_Document->uvs[edge.b];
                        const Vec2 mid((a.x + b.x) * 0.5f,
                                       (a.y + b.y) * 0.5f);
                        if (rect.Contains(mid)) hits.push_back(edge);
                    }
                    return SelectEdges(hits, additive);
                }
                case UvSelectionMode::Face: {
                    std::vector<uint32> hits;
                    const size_t count = m_Document->triangles.size() / 3;
                    for (size_t t = 0; t < count; ++t) {
                        const Vec2& a = m_Document->uvs[
                            m_Document->triangles[t * 3 + 0]];
                        const Vec2& b = m_Document->uvs[
                            m_Document->triangles[t * 3 + 1]];
                        const Vec2& c = m_Document->uvs[
                            m_Document->triangles[t * 3 + 2]];
                        const Vec2 center((a.x + b.x + c.x) / 3.0f,
                                          (a.y + b.y + c.y) / 3.0f);
                        if (rect.Contains(center))
                            hits.push_back(static_cast<uint32>(t));
                    }
                    return SelectFaces(hits, additive);
                }
                case UvSelectionMode::Island: {
                    std::vector<UvIsland> islands;
                    if (!ExtractUvIslands(*m_Document, islands)) return false;
                    std::vector<uint32> hits;
                    for (const UvIsland& island : islands) {
                        Vec2 sum(0.0f, 0.0f);
                        for (uint32 v : island.vertices) {
                            sum.x += m_Document->uvs[v].x;
                            sum.y += m_Document->uvs[v].y;
                        }
                        const float32 n =
                            static_cast<float32>(island.vertices.size());
                        const Vec2 center(sum.x / n, sum.y / n);
                        if (rect.Contains(center)) hits.push_back(island.id);
                    }
                    return SelectIslands(hits, additive);
                }
            }
            return false;
        }

        /// Select More: grows the current mode's selection by one step of
        /// adjacency (vertex edge-neighbors, edges sharing a vertex, faces
        /// sharing an edge). Islands have no adjacency and reject. A no-op
        /// grow (nothing new) returns false and keeps the selection.
        bool GrowSelection() {
            if (!HasValidDocument()) return false;
            switch (m_Mode) {
                case UvSelectionMode::Vertex: {
                    if (m_SelectedVertices.empty()) return false;
                    std::vector<std::vector<uint32>> adjacency(
                        m_Document->uvs.size());
                    for (size_t t = 0; t + 2 < m_Document->triangles.size();
                         t += 3) {
                        const uint32 tri[3] = {m_Document->triangles[t],
                                               m_Document->triangles[t + 1],
                                               m_Document->triangles[t + 2]};
                        for (int e = 0; e < 3; ++e) {
                            const uint32 a = tri[e];
                            const uint32 b = tri[(e + 1) % 3];
                            if (a == b) continue;
                            adjacency[a].push_back(b);
                            adjacency[b].push_back(a);
                        }
                    }
                    std::vector<uint32> grown = m_SelectedVertices;
                    for (uint32 index : m_SelectedVertices) {
                        if (index >= adjacency.size()) return false;
                        for (uint32 neighbor : adjacency[index])
                            grown.push_back(neighbor);
                    }
                    std::sort(grown.begin(), grown.end());
                    grown.erase(std::unique(grown.begin(), grown.end()),
                                grown.end());
                    if (grown.size() == m_SelectedVertices.size())
                        return false; // already everything adjacent
                    m_SelectedVertices = std::move(grown);
                    return true;
                }
                case UvSelectionMode::Edge: {
                    if (m_SelectedEdges.empty()) return false;
                    std::vector<UvEdge> topology;
                    if (!ExtractUvEdges(*m_Document, topology)) return false;
                    std::vector<UvEdge> grown = m_SelectedEdges;
                    for (const UvEdge& selected : m_SelectedEdges) {
                        for (const UvEdge& candidate : topology) {
                            if (candidate.a == selected.a ||
                                candidate.a == selected.b ||
                                candidate.b == selected.a ||
                                candidate.b == selected.b) {
                                grown.push_back(candidate);
                            }
                        }
                    }
                    std::sort(grown.begin(), grown.end());
                    grown.erase(std::unique(grown.begin(), grown.end()),
                                grown.end());
                    if (grown.size() == m_SelectedEdges.size())
                        return false;
                    m_SelectedEdges = std::move(grown);
                    return true;
                }
                case UvSelectionMode::Face: {
                    if (m_SelectedFaces.empty()) return false;
                    const size_t faceCount =
                        m_Document->triangles.size() / 3;
                    auto shareEdge = [&](uint32 f, uint32 g) {
                        int shared = 0;
                        for (int i = 0; i < 3; ++i)
                            for (int j = 0; j < 3; ++j)
                                if (m_Document
                                        ->triangles[f * 3 + static_cast<size_t>(i)] ==
                                    m_Document
                                        ->triangles[g * 3 + static_cast<size_t>(j)])
                                    ++shared;
                        return shared >= 2;
                    };
                    std::vector<uint32> grown = m_SelectedFaces;
                    for (uint32 selected : m_SelectedFaces) {
                        if (selected >= faceCount) return false;
                        for (uint32 candidate = 0;
                             candidate < static_cast<uint32>(faceCount);
                             ++candidate) {
                            if (candidate == selected) continue;
                            if (shareEdge(selected, candidate))
                                grown.push_back(candidate);
                        }
                    }
                    std::sort(grown.begin(), grown.end());
                    grown.erase(std::unique(grown.begin(), grown.end()),
                                grown.end());
                    if (grown.size() == m_SelectedFaces.size()) return false;
                    m_SelectedFaces = std::move(grown);
                    return true;
                }
                case UvSelectionMode::Island:
                    return false; // islands share no UV adjacency
            }
            return false;
        }

        /// Select Less: shrinks the current mode's selection to elements
        /// that still have a selected neighbor (vertex edge-neighbor, edge
        /// sharing a vertex, face sharing an edge). A shrink that would
        /// empty the selection returns false and keeps it unchanged.
        bool ShrinkSelection() {
            if (!HasValidDocument()) return false;
            switch (m_Mode) {
                case UvSelectionMode::Vertex: {
                    if (m_SelectedVertices.empty()) return false;
                    std::vector<std::vector<uint32>> adjacency(
                        m_Document->uvs.size());
                    for (size_t t = 0; t + 2 < m_Document->triangles.size();
                         t += 3) {
                        const uint32 tri[3] = {m_Document->triangles[t],
                                               m_Document->triangles[t + 1],
                                               m_Document->triangles[t + 2]};
                        for (int e = 0; e < 3; ++e) {
                            const uint32 a = tri[e];
                            const uint32 b = tri[(e + 1) % 3];
                            if (a == b) continue;
                            adjacency[a].push_back(b);
                            adjacency[b].push_back(a);
                        }
                    }
                    const std::set<uint32> selected(m_SelectedVertices.begin(),
                                                   m_SelectedVertices.end());
                    std::vector<uint32> kept;
                    for (uint32 index : m_SelectedVertices) {
                        if (index >= adjacency.size()) return false;
                        for (uint32 neighbor : adjacency[index]) {
                            if (selected.count(neighbor) != 0) {
                                kept.push_back(index);
                                break;
                            }
                        }
                    }
                    if (kept.empty() || kept.size() == m_SelectedVertices.size())
                        return false;
                    m_SelectedVertices = std::move(kept);
                    return true;
                }
                case UvSelectionMode::Edge: {
                    if (m_SelectedEdges.empty()) return false;
                    std::vector<uint32> endpoints;
                    for (const UvEdge& edge : m_SelectedEdges) {
                        endpoints.push_back(edge.a);
                        endpoints.push_back(edge.b);
                    }
                    std::vector<UvEdge> kept;
                    for (const UvEdge& edge : m_SelectedEdges) {
                        for (uint32 endpoint : endpoints) {
                            if (endpoint != edge.a && endpoint != edge.b)
                                continue;
                            // Another selected edge touches this endpoint.
                            bool hasNeighbor = false;
                            for (const UvEdge& other : m_SelectedEdges) {
                                if (other == edge) continue;
                                if (other.a == endpoint || other.b == endpoint)
                                    hasNeighbor = true;
                            }
                            if (hasNeighbor) {
                                kept.push_back(edge);
                                break;
                            }
                        }
                    }
                    if (kept.empty() || kept.size() == m_SelectedEdges.size())
                        return false;
                    m_SelectedEdges = std::move(kept);
                    return true;
                }
                case UvSelectionMode::Face: {
                    if (m_SelectedFaces.empty()) return false;
                    const size_t faceCount =
                        m_Document->triangles.size() / 3;
                    auto shareEdge = [&](uint32 f, uint32 g) {
                        int shared = 0;
                        for (int i = 0; i < 3; ++i)
                            for (int j = 0; j < 3; ++j)
                                if (m_Document
                                        ->triangles[f * 3 + static_cast<size_t>(i)] ==
                                    m_Document
                                        ->triangles[g * 3 + static_cast<size_t>(j)])
                                    ++shared;
                        return shared >= 2;
                    };
                    std::vector<uint32> kept;
                    for (uint32 selected : m_SelectedFaces) {
                        if (selected >= faceCount) return false;
                        for (uint32 other : m_SelectedFaces) {
                            if (other == selected) continue;
                            if (shareEdge(selected, other)) {
                                kept.push_back(selected);
                                break;
                            }
                        }
                    }
                    if (kept.empty() || kept.size() == m_SelectedFaces.size())
                        return false;
                    m_SelectedFaces = std::move(kept);
                    return true;
                }
                case UvSelectionMode::Island:
                    return false;
            }
            return false;
        }

        /// Select Overlaps: selects elements involved in overlapping
        /// non-degenerate UV triangles (pairwise intersection area > 1e-7),
        /// mapped to the active mode: faces, their vertices/edges, or the
        /// containing islands. Returns false without touching the selection
        /// when there is no overlap or the document is invalid.
        bool SelectOverlapping(bool additive = false) {
            if (!HasValidDocument()) return false;
            const size_t faceCount = m_Document->triangles.size() / 3;
            const float32 areaEps = 1e-10f;
            const float32 overlapEps = 1e-7f;
            std::vector<float32> areas(faceCount, 0.0f);
            std::vector<float32> minX(faceCount, 0.0f);
            std::vector<float32> maxX(faceCount, 0.0f);
            std::vector<float32> minY(faceCount, 0.0f);
            std::vector<float32> maxY(faceCount, 0.0f);
            for (size_t t = 0; t < faceCount; ++t) {
                const Vec2& a =
                    m_Document->uvs[m_Document->triangles[t * 3 + 0]];
                const Vec2& b =
                    m_Document->uvs[m_Document->triangles[t * 3 + 1]];
                const Vec2& c =
                    m_Document->uvs[m_Document->triangles[t * 3 + 2]];
                areas[t] = UvTriangleArea(a, b, c);
                minX[t] = (std::min)({a.x, b.x, c.x});
                maxX[t] = (std::max)({a.x, b.x, c.x});
                minY[t] = (std::min)({a.y, b.y, c.y});
                maxY[t] = (std::max)({a.y, b.y, c.y});
            }
            std::vector<bool> hit(faceCount, false);
            for (size_t a = 0; a < faceCount; ++a) {
                if (areas[a] <= areaEps) continue;
                const Vec2& a0 =
                    m_Document->uvs[m_Document->triangles[a * 3 + 0]];
                const Vec2& a1 =
                    m_Document->uvs[m_Document->triangles[a * 3 + 1]];
                const Vec2& a2 =
                    m_Document->uvs[m_Document->triangles[a * 3 + 2]];
                for (size_t b = a + 1; b < faceCount; ++b) {
                    if (areas[b] <= areaEps) continue;
                    if (maxX[b] <= minX[a] || minX[b] >= maxX[a] ||
                        maxY[b] <= minY[a] || minY[b] >= maxY[a])
                        continue;
                    const Vec2& b0 =
                        m_Document->uvs[m_Document->triangles[b * 3 + 0]];
                    const Vec2& b1 =
                        m_Document->uvs[m_Document->triangles[b * 3 + 1]];
                    const Vec2& b2 =
                        m_Document->uvs[m_Document->triangles[b * 3 + 2]];
                    if (UvTriangleOverlapArea(a0, a1, a2, b0, b1, b2) >
                        overlapEps) {
                        hit[a] = true;
                        hit[b] = true;
                    }
                }
            }
            std::vector<uint32> faces;
            for (size_t t = 0; t < faceCount; ++t)
                if (hit[t]) faces.push_back(static_cast<uint32>(t));
            return SelectDerivedFromFaces(faces, additive);
        }

        /// Selects UV elements whose triangles have (near-)zero UV area
        /// (<= 1e-10), mapped to the active mode (faces/vertices/edges/
        /// islands). Returns false without touching the selection when none
        /// exist or the document is invalid.
        bool SelectDegenerate(bool additive = false) {
            if (!HasValidDocument()) return false;
            const size_t faceCount = m_Document->triangles.size() / 3;
            const float32 areaEps = 1e-10f;
            std::vector<uint32> faces;
            for (size_t t = 0; t < faceCount; ++t) {
                const Vec2& a =
                    m_Document->uvs[m_Document->triangles[t * 3 + 0]];
                const Vec2& b =
                    m_Document->uvs[m_Document->triangles[t * 3 + 1]];
                const Vec2& c =
                    m_Document->uvs[m_Document->triangles[t * 3 + 2]];
                if (UvTriangleArea(a, b, c) <= areaEps)
                    faces.push_back(static_cast<uint32>(t));
            }
            return SelectDerivedFromFaces(faces, additive);
        }

        /// Selects the nearest vertex within @p radius in UV space.
        bool PickNearestVertex(const Vec2& position, float32 radius,
                               bool additive = false) {
            if (!HasValidDocument() || !IsFiniteUv(position) ||
                !std::isfinite(radius) || radius < 0.0f)
                return false;
            const int32 hit = Canvas2DView::HitTestNearest(
                m_Document->uvs, position, radius);
            if (hit < 0) {
                if (!additive) ClearSelection();
                return false;
            }
            return SelectVertices(
                {static_cast<uint32>(hit)}, additive);
        }

        /// Selects the first triangle containing @p position (deterministic
        /// triangle order). Clears non-additive selection on a miss.
        bool PickFaceAt(const Vec2& position, bool additive = false) {
            if (!HasValidDocument() || !IsFiniteUv(position)) return false;
            const size_t count = m_Document->triangles.size() / 3;
            for (size_t t = 0; t < count; ++t) {
                const Vec2& a =
                    m_Document->uvs[m_Document->triangles[t * 3 + 0]];
                const Vec2& b =
                    m_Document->uvs[m_Document->triangles[t * 3 + 1]];
                const Vec2& c =
                    m_Document->uvs[m_Document->triangles[t * 3 + 2]];
                if (UvPointInTriangle(position, a, b, c))
                    return SelectFaces({static_cast<uint32>(t)}, additive);
            }
            if (!additive) ClearSelection();
            return false;
        }

        // ── Pin / unpin ───────────────────────────────────────────────

        /// Pins every vertex affected by the current selection.
        /// Collects the sorted unique vertex indices affected by the current
        /// selection mode. Fail-closed on an invalid document.
        bool CollectAffectedVertices(std::vector<uint32>& out) const {
            return AffectedVertices(out);
        }

        /// Applies an index-aware finite transform to unpinned affected
        /// vertices as one sparse undo step. Returns false when nothing
        /// changes or any result is non-finite (no document mutation).
        template <typename Fn>
        bool ApplyTransformVertices(const Fn& transform) {
            if (!HasValidDocument()) return false;
            std::vector<uint32> affected;
            if (!AffectedVertices(affected) || affected.empty()) return false;
            std::vector<std::pair<uint32, Vec2>> changes;
            for (uint32 index : affected) {
                if (std::binary_search(m_Pinned.begin(), m_Pinned.end(),
                                       index))
                    continue;
                const Vec2 next = transform(index, m_Document->uvs[index]);
                if (!IsFiniteUv(next)) return false;
                if (next != m_Document->uvs[index])
                    changes.emplace_back(index, next);
            }
            if (changes.empty()) return false;
            SparseDeltaBuffer<Vec2> buffer;
            if (!buffer.Begin(m_Document->uvs)) return false;
            for (const auto& change : changes) {
                if (!buffer.Set(m_Document->uvs, change.first,
                                change.second)) {
                    buffer.Cancel(m_Document->uvs);
                    return false;
                }
            }
            SparseDelta<Vec2> delta;
            if (!buffer.Commit(m_Document->uvs, delta)) return false;
            m_History.Push(std::move(delta));
            return true;
        }

        /// Applies a value-only finite transform to unpinned affected
        /// vertices as one sparse undo step.
        template <typename Fn>
        bool ApplyTransform(const Fn& transform) {
            return ApplyTransformVertices(
                [&](uint32, const Vec2& uv) { return transform(uv); });
        }

        bool PinSelectedVertices() {
            if (!HasValidDocument()) return false;
            std::vector<uint32> affected;
            if (!AffectedVertices(affected) || affected.empty()) return false;
            AppendUnique(m_Pinned, affected);
            std::sort(m_Pinned.begin(), m_Pinned.end());
            m_Pinned.erase(std::unique(m_Pinned.begin(), m_Pinned.end()),
                           m_Pinned.end());
            return true;
        }

        /// Unpins affected vertices; returns true when at least one was pinned.
        bool UnpinSelectedVertices() {
            if (!HasValidDocument()) return false;
            std::vector<uint32> affected;
            if (!AffectedVertices(affected) || affected.empty()) return false;
            const size_t before = m_Pinned.size();
            for (uint32 index : affected) {
                auto it = std::lower_bound(m_Pinned.begin(), m_Pinned.end(),
                                           index);
                if (it != m_Pinned.end() && *it == index)
                    m_Pinned.erase(it);
            }
            return m_Pinned.size() != before;
        }

        void ClearPinned() { m_Pinned.clear(); }
        bool IsPinned(uint32 vertexIndex) const {
            return std::binary_search(m_Pinned.begin(), m_Pinned.end(),
                                      vertexIndex);
        }
        const std::vector<uint32>& PinnedVertices() const { return m_Pinned; }

        // ── 2D transforms (single sparse undo step each) ──────────────

        bool MoveSelected(const Vec2& delta) {
            if (!IsFiniteUv(delta)) return false;
            return ApplyToSelected([&](const Vec2& uv) {
                return Vec2(uv.x + delta.x, uv.y + delta.y);
            });
        }

        bool RotateSelected(float32 degrees, const Vec2& pivot) {
            if (!std::isfinite(degrees) || !IsFiniteUv(pivot)) return false;
            const float32 radians = degrees * 3.14159265358979323846f / 180.0f;
            const float32 c = std::cos(radians);
            const float32 s = std::sin(radians);
            return ApplyToSelected([&](const Vec2& uv) {
                const float32 dx = uv.x - pivot.x;
                const float32 dy = uv.y - pivot.y;
                return Vec2(pivot.x + c * dx - s * dy,
                            pivot.y + s * dx + c * dy);
            });
        }

        bool ScaleSelected(const Vec2& factor, const Vec2& pivot) {
            if (!IsFiniteUv(factor) || !IsFiniteUv(pivot)) return false;
            return ApplyToSelected([&](const Vec2& uv) {
                return Vec2(pivot.x + (uv.x - pivot.x) * factor.x,
                            pivot.y + (uv.y - pivot.y) * factor.y);
            });
        }

        bool ScaleSelected(float32 factor, const Vec2& pivot) {
            if (!std::isfinite(factor)) return false;
            return ScaleSelected(Vec2(factor, factor), pivot);
        }

        bool SnapSelectedToGrid(float32 grid) {
            if (!std::isfinite(grid) || grid <= 0.0f) return false;
            return ApplyToSelected([&](const Vec2& uv) {
                return Vec2(std::round(uv.x / grid) * grid,
                            std::round(uv.y / grid) * grid);
            });
        }

        bool SnapSelectedToPixels(uint32 width, uint32 height) {
            if (width == 0 || height == 0) return false;
            return ApplyToSelected([&](const Vec2& uv) {
                const double x =
                    std::round(static_cast<double>(uv.x) * width) / width;
                const double y =
                    std::round(static_cast<double>(uv.y) * height) / height;
                return Vec2(static_cast<float32>(x),
                            static_cast<float32>(y));
            });
        }

        bool Undo() {
            if (!HasValidDocument()) return false;
            return m_History.Undo(m_Document->uvs);
        }
        bool Redo() {
            if (!HasValidDocument()) return false;
            return m_History.Redo(m_Document->uvs);
        }
        bool CanUndo() const { return m_History.CanUndo(); }
        bool CanRedo() const { return m_History.CanRedo(); }

        // ── 3D viewport selection sync ────────────────────────────────

        /// Imports mesh vertex/face selection into the UV selection sets.
        /// Derived edge/island sets are rebuilt from topology. Invalid indices
        /// leave the previous selection untouched.
        bool SyncFromMeshSelection(const std::vector<uint32>& vertexIndices,
                                   const std::vector<uint32>& faceIndices) {
            if (!HasValidDocument()) return false;
            const size_t triangleCount = m_Document->triangles.size() / 3;
            for (uint32 index : vertexIndices)
                if (index >= m_Document->uvs.size()) return false;
            for (uint32 index : faceIndices)
                if (index >= triangleCount) return false;

            std::vector<uint32> vertices = vertexIndices;
            std::sort(vertices.begin(), vertices.end());
            vertices.erase(std::unique(vertices.begin(), vertices.end()),
                           vertices.end());
            std::vector<uint32> faces = faceIndices;
            std::sort(faces.begin(), faces.end());
            faces.erase(std::unique(faces.begin(), faces.end()), faces.end());

            std::vector<UvEdge> edges;
            if (!ExtractUvEdges(*m_Document, edges)) return false;
            std::vector<UvEdge> selectedEdges;
            for (const UvEdge& edge : edges) {
                if (std::binary_search(vertices.begin(), vertices.end(),
                                       edge.a) &&
                    std::binary_search(vertices.begin(), vertices.end(),
                                       edge.b))
                    selectedEdges.push_back(edge);
            }

            std::vector<UvIsland> islands;
            if (!ExtractUvIslands(*m_Document, islands)) return false;
            std::vector<uint32> selectedIslands;
            for (const UvIsland& island : islands) {
                bool hit = false;
                for (uint32 triangle : island.triangles) {
                    if (std::binary_search(faces.begin(), faces.end(),
                                           triangle)) {
                        hit = true;
                        break;
                    }
                }
                if (!hit) {
                    for (uint32 vertex : island.vertices) {
                        if (std::binary_search(vertices.begin(),
                                               vertices.end(), vertex)) {
                            hit = true;
                            break;
                        }
                    }
                }
                if (hit) selectedIslands.push_back(island.id);
            }

            m_SelectedVertices = std::move(vertices);
            m_SelectedEdges = std::move(selectedEdges);
            m_SelectedFaces = std::move(faces);
            m_SelectedIslands = std::move(selectedIslands);
            return true;
        }

        /// Exports the current mode's selection to mesh vertex/face indices.
        /// Fail-closed: invalid stale indices return false without modifying
        /// the outputs.
        bool SyncToMeshSelection(std::vector<uint32>& outVertexIndices,
                                 std::vector<uint32>& outFaceIndices) const {
            if (!HasValidDocument()) return false;
            const size_t vertexCount = m_Document->uvs.size();
            const size_t triangleCount = m_Document->triangles.size() / 3;
            std::vector<uint32> vertices;
            std::vector<uint32> faces;
            switch (m_Mode) {
                case UvSelectionMode::Vertex:
                    for (uint32 v : m_SelectedVertices) {
                        if (v >= vertexCount) return false;
                        vertices.push_back(v);
                    }
                    break;
                case UvSelectionMode::Edge:
                    for (const UvEdge& edge : m_SelectedEdges) {
                        if (edge.a >= vertexCount || edge.b >= vertexCount)
                            return false;
                        vertices.push_back(edge.a);
                        vertices.push_back(edge.b);
                    }
                    std::sort(vertices.begin(), vertices.end());
                    vertices.erase(
                        std::unique(vertices.begin(), vertices.end()),
                        vertices.end());
                    break;
                case UvSelectionMode::Face:
                    for (uint32 face : m_SelectedFaces) {
                        if (face >= triangleCount) return false;
                        faces.push_back(face);
                        vertices.push_back(m_Document->triangles[face * 3 + 0]);
                        vertices.push_back(m_Document->triangles[face * 3 + 1]);
                        vertices.push_back(m_Document->triangles[face * 3 + 2]);
                    }
                    std::sort(vertices.begin(), vertices.end());
                    vertices.erase(
                        std::unique(vertices.begin(), vertices.end()),
                        vertices.end());
                    break;
                case UvSelectionMode::Island: {
                    std::vector<UvIsland> islands;
                    if (!ExtractUvIslands(*m_Document, islands)) return false;
                    for (uint32 id : m_SelectedIslands) {
                        if (id >= islands.size()) return false;
                        const UvIsland& island = islands[id];
                        vertices.insert(vertices.end(), island.vertices.begin(),
                                        island.vertices.end());
                        faces.insert(faces.end(), island.triangles.begin(),
                                     island.triangles.end());
                    }
                    std::sort(vertices.begin(), vertices.end());
                    vertices.erase(
                        std::unique(vertices.begin(), vertices.end()),
                        vertices.end());
                    std::sort(faces.begin(), faces.end());
                    faces.erase(std::unique(faces.begin(), faces.end()),
                                faces.end());
                    break;
                }
            }
            outVertexIndices = std::move(vertices);
            outFaceIndices = std::move(faces);
            return true;
        }

    private:
        bool HasValidDocument() const {
            return m_Document != nullptr && ValidateUvDocument(*m_Document);
        }

        template <typename T>
        static void AppendUnique(std::vector<T>& target,
                                 const std::vector<T>& items) {
            target.insert(target.end(), items.begin(), items.end());
            std::sort(target.begin(), target.end());
            target.erase(std::unique(target.begin(), target.end()),
                         target.end());
        }

        /// Maps a sorted unique face list to the active selection mode and
        /// selects it. Returns false (selection unchanged) when empty or the
        /// document is invalid.
        bool SelectDerivedFromFaces(const std::vector<uint32>& faces,
                                    bool additive) {
            if (!HasValidDocument() || faces.empty()) return false;
            switch (m_Mode) {
                case UvSelectionMode::Face:
                    return SelectFaces(faces, additive);
                case UvSelectionMode::Vertex: {
                    std::vector<uint32> vertices;
                    vertices.reserve(faces.size() * 3u);
                    for (uint32 face : faces) {
                        for (int i = 0; i < 3; ++i)
                            vertices.push_back(
                                m_Document->triangles[face * 3 +
                                                      static_cast<size_t>(i)]);
                    }
                    std::sort(vertices.begin(), vertices.end());
                    vertices.erase(
                        std::unique(vertices.begin(), vertices.end()),
                        vertices.end());
                    if (vertices.empty()) return false;
                    return SelectVertices(vertices, additive);
                }
                case UvSelectionMode::Edge: {
                    std::vector<UvEdge> edges;
                    edges.reserve(faces.size() * 3u);
                    for (uint32 face : faces) {
                        const uint32 a =
                            m_Document->triangles[face * 3 + 0];
                        const uint32 b =
                            m_Document->triangles[face * 3 + 1];
                        const uint32 c =
                            m_Document->triangles[face * 3 + 2];
                        if (a != b) edges.push_back(MakeUvEdge(a, b));
                        if (b != c) edges.push_back(MakeUvEdge(b, c));
                        if (c != a) edges.push_back(MakeUvEdge(c, a));
                    }
                    std::sort(edges.begin(), edges.end());
                    edges.erase(std::unique(edges.begin(), edges.end()),
                                edges.end());
                    if (edges.empty()) return false;
                    return SelectEdges(edges, additive);
                }
                case UvSelectionMode::Island: {
                    std::vector<UvIsland> islands;
                    if (!ExtractUvIslands(*m_Document, islands)) return false;
                    std::vector<uint32> islandIds;
                    for (const UvIsland& island : islands) {
                        for (uint32 triangle : island.triangles) {
                            if (std::binary_search(faces.begin(), faces.end(),
                                                   triangle)) {
                                islandIds.push_back(island.id);
                                break;
                            }
                        }
                    }
                    if (islandIds.empty()) return false;
                    return SelectIslands(islandIds, additive);
                }
            }
            return false;
        }

        /// Collects the sorted unique vertices affected by the active mode.
        bool AffectedVertices(std::vector<uint32>& out) const {
            if (!HasValidDocument()) return false;
            const size_t vertexCount = m_Document->uvs.size();
            const size_t triangleCount = m_Document->triangles.size() / 3;
            std::vector<uint32> vertices;
            switch (m_Mode) {
                case UvSelectionMode::Vertex:
                    for (uint32 v : m_SelectedVertices) {
                        if (v >= vertexCount) return false;
                        vertices.push_back(v);
                    }
                    break;
                case UvSelectionMode::Edge:
                    for (const UvEdge& edge : m_SelectedEdges) {
                        if (edge.a >= vertexCount || edge.b >= vertexCount)
                            return false;
                        vertices.push_back(edge.a);
                        vertices.push_back(edge.b);
                    }
                    break;
                case UvSelectionMode::Face:
                    for (uint32 face : m_SelectedFaces) {
                        if (face >= triangleCount) return false;
                        vertices.push_back(m_Document->triangles[face * 3 + 0]);
                        vertices.push_back(m_Document->triangles[face * 3 + 1]);
                        vertices.push_back(m_Document->triangles[face * 3 + 2]);
                    }
                    break;
                case UvSelectionMode::Island: {
                    std::vector<UvIsland> islands;
                    if (!ExtractUvIslands(*m_Document, islands)) return false;
                    for (uint32 id : m_SelectedIslands) {
                        if (id >= islands.size()) return false;
                        vertices.insert(vertices.end(),
                                        islands[id].vertices.begin(),
                                        islands[id].vertices.end());
                    }
                    break;
                }
            }
            std::sort(vertices.begin(), vertices.end());
            vertices.erase(std::unique(vertices.begin(), vertices.end()),
                           vertices.end());
            out = std::move(vertices);
            return true;
        }

        template <typename Fn>
        bool ApplyToSelected(const Fn& transform) {
            if (!HasValidDocument()) return false;
            std::vector<uint32> affected;
            if (!AffectedVertices(affected) || affected.empty()) return false;

            std::vector<std::pair<uint32, Vec2>> changes;
            for (uint32 index : affected) {
                if (std::binary_search(m_Pinned.begin(), m_Pinned.end(),
                                       index))
                    continue;
                const Vec2 next = transform(m_Document->uvs[index]);
                if (!IsFiniteUv(next)) return false;
                if (next != m_Document->uvs[index])
                    changes.emplace_back(index, next);
            }
            if (changes.empty()) return false;

            SparseDeltaBuffer<Vec2> buffer;
            if (!buffer.Begin(m_Document->uvs)) return false;
            for (const auto& change : changes) {
                if (!buffer.Set(m_Document->uvs, change.first,
                                change.second)) {
                    buffer.Cancel(m_Document->uvs);
                    return false;
                }
            }
            SparseDelta<Vec2> delta;
            if (!buffer.Commit(m_Document->uvs, delta)) return false;
            m_History.Push(std::move(delta));
            return true;
        }

        UvDocument* m_Document = nullptr;
        UvSelectionMode m_Mode = UvSelectionMode::Vertex;
        std::vector<uint32> m_SelectedVertices;
        std::vector<UvEdge> m_SelectedEdges;
        std::vector<uint32> m_SelectedFaces;
        std::vector<uint32> m_SelectedIslands;
        std::vector<uint32> m_Pinned;
        SparseUndoHistory<Vec2> m_History;
    };

} // namespace Engine

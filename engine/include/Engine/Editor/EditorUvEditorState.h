#pragma once

/**
 * @file EditorUvEditorState.h
 * @brief Pure state/controller backing the dockable UV editor panel (9.411).
 *
 * Owns the target mesh binding, active UV channel, UvDocument, selection
 * controller, mesh writeback and the high-level actions exposed by the panel
 * (projections, unfold, pack, transforms, picking, marquee, pinning and
 * undo/redo). No ImGui dependency, so all behaviour is deterministic and
 * directly unit-testable.
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Editor/EditorCanvas2D.h"
#include "Engine/Editor/EditorMeshEdit.h"
#include "Engine/Editor/EditorUvDiagnostics.h"
#include "Engine/Editor/EditorUvDocument.h"
#include "Engine/Editor/EditorUvSelection.h"
#include "Engine/Editor/EditorUvUnwrap.h"
#include "Engine/Editor/EditorUvLayoutTools.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace Engine {

    class UvEditorState {
    public:
        UvEditorState() = default;
        ~UvEditorState() = default;
        UvEditorState(const UvEditorState&) = delete;
        UvEditorState& operator=(const UvEditorState&) = delete;

        // ── Target lifecycle ───────────────────────────────────────────

        /// Binds a new mesh/channel from scratch. Clears any previous target.
        /// Fail-closed: an invalid mesh/channel/document leaves no target bound.
        bool BindTarget(const std::shared_ptr<Mesh>& mesh,
                        const std::string& name, uint32 channel = 0) {
            ClearTarget();
            if (channel >= kUvChannelCount || !mesh || !mesh->IsValid())
                return false;
            UvDocument document;
            if (!ExtractUvDocument(*mesh, channel, document))
                return false;
            m_TargetMesh = mesh;
            m_TargetName = name;
            m_Document = std::move(document);
            if (!m_Controller.Bind(m_Document)) {
                ClearTarget();
                return false;
            }
            m_Channel = channel;
            m_HasTarget = true;
            m_LastMeshHash = mesh->GetContentHash();
            return true;
        }

        void ClearTarget() {
            m_TargetMesh.reset();
            m_TargetName.clear();
            m_Document = UvDocument{};
            m_Channel = 0;
            m_HasTarget = false;
            m_LastMeshHash = 0;
            m_Controller = UvSelectionController();
        }

        /// Per-frame panel hook: keeps the same target (and its live
        /// selection/history) while pointer and content hash are unchanged.
        /// Any external geometry/UV change reloads the document. Selecting a
        /// non-mesh target clears the panel state.
        bool SyncTarget(const std::shared_ptr<Mesh>& mesh,
                        const std::string& name) {
            if (!mesh || !mesh->IsValid()) {
                ClearTarget();
                return false;
            }
            if (!m_HasTarget || m_TargetMesh != mesh)
                return BindTarget(mesh, name, 0);
            m_TargetName = name;
            if (m_Channel < kUvChannelCount &&
                mesh->GetContentHash() == m_LastMeshHash &&
                ValidateUvDocumentForMesh(*mesh, m_Document))
                return true;
            if (!ReloadFromMesh()) {
                ClearTarget();
                return false;
            }
            return true;
        }

        /// Re-extracts the active channel from the bound mesh, resetting the
        /// selection/history. Invalid extraction leaves the previous state
        /// untouched and returns false.
        bool ReloadFromMesh() {
            if (!HasTarget() || m_Channel >= kUvChannelCount) return false;
            UvDocument document;
            if (!ExtractUvDocument(*m_TargetMesh, m_Channel, document))
                return false;
            const UvSelectionMode mode = m_Controller.Mode();
            UvDocument backup = m_Document;
            m_Document = std::move(document);
            if (!m_Controller.Bind(m_Document)) {
                m_Document = std::move(backup);
                m_Controller.Bind(m_Document);
                m_Controller.SetMode(mode);
                return false;
            }
            m_Controller.SetMode(mode);
            m_LastMeshHash = m_TargetMesh->GetContentHash();
            return true;
        }

        /// Switches the active UV channel and reloads the document.
        /// Fail-closed: invalid channel or extraction leaves state untouched.
        bool SetChannel(uint32 channel) {
            if (!HasTarget() || channel >= kUvChannelCount) return false;
            if (channel == m_Channel) return true;
            UvDocument document;
            if (!ExtractUvDocument(*m_TargetMesh, channel, document))
                return false;
            const UvSelectionMode mode = m_Controller.Mode();
            UvDocument backup = m_Document;
            m_Document = std::move(document);
            if (!m_Controller.Bind(m_Document)) {
                m_Document = std::move(backup);
                m_Controller.Bind(m_Document);
                m_Controller.SetMode(mode);
                return false;
            }
            m_Controller.SetMode(mode);
            m_Channel = channel;
            m_LastMeshHash = m_TargetMesh->GetContentHash();
            return true;
        }

        // ── Channel management (9.554) ───────────────────────────────
        /// Copies the active UV document (including unsaved selection edits)
        /// into @p targetChannel on the bound mesh without changing the active
        /// channel, selection or history. Rejects same/out-of-range channels,
        /// mismatched docs or non-finite UVs without touching the mesh.
        bool CopyChannelTo(uint32 targetChannel) {
            if (!HasDocument() || !HasTarget() ||
                targetChannel >= kUvChannelCount ||
                targetChannel == m_Channel)
                return false;
            if (!ValidateUvDocumentForMesh(*m_TargetMesh, m_Document))
                return false;
            std::vector<Vertex3D> vertices = m_TargetMesh->GetVertices();
            if (vertices.size() != m_Document.uvs.size()) return false;
            for (const Vec2& uv : m_Document.uvs)
                if (!IsFiniteUv(uv)) return false;
            for (size_t i = 0; i < vertices.size(); ++i)
                SetVertexUvChannel(vertices[i], targetChannel,
                                   m_Document.uvs[i]);
            m_TargetMesh->SetVertices(vertices);
            m_LastMeshHash = m_TargetMesh->GetContentHash();
            return true;
        }

        /// Swaps the active channel with @p otherChannel on the bound mesh
        /// and reloads the document from the mesh (selection/history reset,
        /// selection mode kept). Rejects same/out-of-range channels, invalid
        /// docs or non-finite UVs without touching the mesh.
        bool SwapChannelWith(uint32 otherChannel) {
            if (!HasDocument() || !HasTarget() ||
                otherChannel >= kUvChannelCount || otherChannel == m_Channel)
                return false;
            if (!ValidateUvDocumentForMesh(*m_TargetMesh, m_Document))
                return false;
            std::vector<Vertex3D> vertices = m_TargetMesh->GetVertices();
            if (vertices.size() != m_Document.uvs.size()) return false;
            std::vector<Vec2> newActive(vertices.size(), Vec2(0.0f, 0.0f));
            for (size_t i = 0; i < vertices.size(); ++i) {
                if (!IsFiniteUv(m_Document.uvs[i])) return false;
                const Vec2 other =
                    GetVertexUvChannel(vertices[i], otherChannel);
                if (!IsFiniteUv(other)) return false;
                newActive[i] = other;
            }
            UvDocument next;
            next.channel = m_Channel;
            next.uvs = newActive;
            next.triangles = m_Document.triangles;
            if (!ValidateUvDocument(next)) return false;
            for (size_t i = 0; i < vertices.size(); ++i) {
                SetVertexUvChannel(vertices[i], otherChannel,
                                   m_Document.uvs[i]);
                SetVertexUvChannel(vertices[i], m_Channel, newActive[i]);
            }
            m_TargetMesh->SetVertices(vertices);
            const UvSelectionMode mode = m_Controller.Mode();
            UvDocument backup = m_Document;
            m_Document = std::move(next);
            if (!m_Controller.Bind(m_Document)) {
                m_Document = std::move(backup);
                m_Controller.Bind(m_Document);
                m_Controller.SetMode(mode);
                return false;
            }
            m_Controller.SetMode(mode);
            m_LastMeshHash = m_TargetMesh->GetContentHash();
            return true;
        }

        /// Clears @p channel to (0,0). Clearing the active channel writes
        /// through the document and resets selection/history (mode kept);
        /// clearing another channel only touches the mesh. Rejects
        /// out-of-range channels and invalid targets without mutation.
        bool ClearChannel(uint32 channel) {
            if (!HasTarget() || channel >= kUvChannelCount) return false;
            if (channel == m_Channel) {
                return ApplyWholeDocument([](UvDocument& document) {
                    if (document.uvs.empty()) return false;
                    for (Vec2& uv : document.uvs)
                        uv = Vec2(0.0f, 0.0f);
                    return true;
                });
            }
            if (!ClearUvChannel(*m_TargetMesh, channel)) return false;
            m_LastMeshHash = m_TargetMesh->GetContentHash();
            return true;
        }

        bool HasTarget() const { return m_HasTarget && m_TargetMesh != nullptr; }
        bool HasDocument() const {
            return HasTarget() && ValidateUvDocument(m_Document);
        }
        const std::shared_ptr<Mesh>& TargetMesh() const { return m_TargetMesh; }
        const std::string& TargetName() const { return m_TargetName; }
        uint32 Channel() const { return m_Channel; }
        const UvDocument& Document() const { return m_Document; }
        UvSelectionController& Controller() { return m_Controller; }
        const UvSelectionController& Controller() const { return m_Controller; }

        /// Writes the document UVs back into the target mesh's active channel.
        bool ApplyToMesh() {
            if (!HasDocument()) return false;
            if (!ValidateUvDocumentForMesh(*m_TargetMesh, m_Document))
                return false;
            std::vector<Vertex3D> vertices = m_TargetMesh->GetVertices();
            if (vertices.size() != m_Document.uvs.size()) return false;
            for (size_t i = 0; i < vertices.size(); ++i) {
                const Vec2& uv = m_Document.uvs[i];
                if (!IsFiniteUv(uv)) return false;
                switch (m_Channel) {
                    case 0: vertices[i].texCoord = uv; break;
                    case 1: vertices[i].uv1 = uv; break;
                    case 2: vertices[i].uv2 = uv; break;
                    default: return false;
                }
            }
            m_TargetMesh->SetVertices(vertices);
            m_LastMeshHash = m_TargetMesh->GetContentHash();
            return true;
        }

        // ── Whole-document operations (write through to the mesh) ─────

        bool ProjectPlanar(UvProjectionAxis axis, float32 tileSize = 1.0f) {
            return ApplyWholeDocument([&](UvDocument& document) {
                return ProjectPlanarUvDocument(*m_TargetMesh, document, axis,
                                               tileSize);
            });
        }

        bool ProjectBox(float32 tileSize = 1.0f) {
            return ApplyWholeDocument([&](UvDocument& document) {
                return ProjectBoxUvDocument(*m_TargetMesh, document, tileSize);
            });
        }

        bool ProjectCylindrical(UvProjectionAxis axis,
                                float32 tileSize = 1.0f,
                                float32 vOffset = 0.0f) {
            return ApplyWholeDocument([&](UvDocument& document) {
                return ProjectCylindricalUvDocument(*m_TargetMesh, document,
                                                    axis, tileSize, vOffset);
            });
        }

        bool ProjectSpherical(UvProjectionAxis axis, float32 tileSize = 1.0f,
                              float32 vOffset = 0.0f) {
            return ApplyWholeDocument([&](UvDocument& document) {
                return ProjectSphericalUvDocument(*m_TargetMesh, document,
                                                   axis, tileSize, vOffset);
            });
        }

        bool Unfold() {
            return ApplyWholeDocument([&](UvDocument& document) {
                return UnfoldUvIslands(*m_TargetMesh, document);
            });
        }

        bool AverageIslandScale() {
            return ApplyWholeDocument([&](UvDocument& document) {
                return AverageUvIslandScale(*m_TargetMesh, document);
            });
        }

        bool Pack(float32 padding = 0.01f, bool allowRotation = false) {
            return ApplyWholeDocument([&](UvDocument& document) {
                return PackUvIslands(*m_TargetMesh, document, padding,
                                     nullptr, allowRotation);
            });
        }

        // ── Selection + transform operations ──────────────────────────

        bool SetSelectionMode(UvSelectionMode mode) {
            if (!HasDocument()) return false;
            return m_Controller.SetMode(mode);
        }

        bool SelectAll() {
            if (!HasDocument()) return false;
            return m_Controller.SelectAll();
        }

        bool ClearSelection() {
            if (!HasDocument()) return false;
            m_Controller.ClearSelection();
            return true;
        }

        // ── Select More / Less (9.507) ──
        bool GrowSelection() {
            if (!HasDocument()) return false;
            return m_Controller.GrowSelection();
        }

        bool ShrinkSelection() {
            if (!HasDocument()) return false;
            return m_Controller.ShrinkSelection();
        }

        // ── Issue selection + weld/merge (9.551) ─────────────────────
        /// Selects elements involved in overlapping UV faces (active mode).
        bool SelectUvOverlaps(bool additive = false) {
            if (!HasDocument()) return false;
            return m_Controller.SelectOverlapping(additive);
        }

        /// Selects elements belonging to degenerate UV faces (active mode).
        bool SelectUvDegenerate(bool additive = false) {
            if (!HasDocument()) return false;
            return m_Controller.SelectDegenerate(additive);
        }

        /// Welds the current selection by UV distance and writes through to
        /// the bound mesh channel on success.
        bool WeldSelectionUv(float32 tolerance) {
            if (!HasDocument()) return false;
            return CommitSelectionEdit(
                WeldUvSelectionByDistance(m_Controller, tolerance));
        }

        /// Merges the current selection at its centroid and writes through to
        /// the bound mesh channel on success.
        bool MergeSelectionUvAtCenter() {
            if (!HasDocument()) return false;
            return CommitSelectionEdit(MergeUvSelectionAtCenter(m_Controller));
        }

        /// Picks the element under @p uv according to the active mode.
        /// @p radius (UV units) is used for vertex/edge/island proximity.
        /// Misses clear the selection unless @p additive is set.
        bool PickElement(const Vec2& uv, float32 radius, bool additive = false) {
            if (!HasDocument() || !IsFiniteUv(uv) || !std::isfinite(radius) ||
                radius < 0.0f)
                return false;
            switch (m_Controller.Mode()) {
                case UvSelectionMode::Vertex:
                    return m_Controller.PickNearestVertex(uv, radius, additive);
                case UvSelectionMode::Edge:
                    return PickEdge(uv, radius, additive);
                case UvSelectionMode::Face:
                    return m_Controller.PickFaceAt(uv, additive);
                case UvSelectionMode::Island:
                    return PickIsland(uv, radius, additive);
            }
            return false;
        }

        /// Box selection in UV space using Canvas2DRect corner semantics.
        bool SelectMarquee(const Vec2& cornerA, const Vec2& cornerB,
                           bool additive = false) {
            if (!HasDocument() || !IsFiniteUv(cornerA) ||
                !IsFiniteUv(cornerB))
                return false;
            const Canvas2DRect rect = Canvas2DView::Marquee(cornerA, cornerB);
            if (!rect.IsFinite()) return false;
            return m_Controller.SelectInRect(rect, additive);
        }

        bool MoveSelection(const Vec2& delta) {
            return CommitSelectionEdit(m_Controller.MoveSelected(delta));
        }

        bool RotateSelection(float32 degrees, const Vec2& pivot) {
            return CommitSelectionEdit(
                m_Controller.RotateSelected(degrees, pivot));
        }

        bool ScaleSelection(const Vec2& factor, const Vec2& pivot) {
            return CommitSelectionEdit(
                m_Controller.ScaleSelected(factor, pivot));
        }

        bool ScaleSelection(float32 factor, const Vec2& pivot) {
            return CommitSelectionEdit(m_Controller.ScaleSelected(factor, pivot));
        }

        bool SnapSelectionToGrid(float32 grid) {
            return CommitSelectionEdit(m_Controller.SnapSelectedToGrid(grid));
        }

        bool SnapSelectionToPixels(uint32 width, uint32 height) {
            return CommitSelectionEdit(
                m_Controller.SnapSelectedToPixels(width, height));
        }

        bool AlignSelectionUv(UvAlignAxis axis, UvAlignMode mode) {
            if (!HasDocument()) return false;
            return CommitSelectionEdit(
                AlignUvSelection(m_Controller, axis, mode));
        }

        bool DistributeSelectionUv(UvAlignAxis axis) {
            if (!HasDocument()) return false;
            return CommitSelectionEdit(
                DistributeUvSelection(m_Controller, axis));
        }

        bool StraightenSelectionUv(UvAlignAxis axis) {
            if (!HasDocument()) return false;
            return CommitSelectionEdit(
                StraightenUvSelection(m_Controller, axis));
        }

        bool FlipSelectionUv(bool horizontal) {
            if (!HasDocument()) return false;
            return CommitSelectionEdit(
                FlipUvSelection(m_Controller, horizontal));
        }

        bool RotateSelection90(int32 quarterTurns) {
            if (!HasDocument()) return false;
            return CommitSelectionEdit(
                RotateUvSelection90(m_Controller, quarterTurns));
        }

        bool NormalizeSelectionToTile(float32 padding = 0.0f) {
            if (!HasDocument()) return false;
            return CommitSelectionEdit(
                NormalizeUvSelectionToTile(m_Controller, padding));
        }

        bool PinSelection() {
            if (!HasDocument()) return false;
            return m_Controller.PinSelectedVertices();
        }

        bool UnpinSelection() {
            if (!HasDocument()) return false;
            return m_Controller.UnpinSelectedVertices();
        }

        bool Undo() {
            if (!HasDocument()) return false;
            return CommitSelectionEdit(m_Controller.Undo());
        }

        bool Redo() {
            if (!HasDocument()) return false;
            return CommitSelectionEdit(m_Controller.Redo());
        }

        bool CanUndo() const {
            return HasDocument() && m_Controller.CanUndo();
        }
        bool CanRedo() const {
            return HasDocument() && m_Controller.CanRedo();
        }

        bool CollectSelectionForSync(std::vector<uint32>& outVertexIndices,
                                     std::vector<uint32>& outFaceIndices) const {
            if (!HasDocument()) return false;
            return m_Controller.SyncToMeshSelection(outVertexIndices,
                                                    outFaceIndices);
        }

        bool ComputeMetrics(UvDocumentMetrics& outMetrics) const {
            if (!HasDocument()) return false;
            return ComputeUvDocumentMetrics(*m_TargetMesh, m_Document,
                                            outMetrics);
        }

        bool ComputeDiagnostics(UvDiagnostics& outDiagnostics) const {
            if (!HasDocument()) return false;
            return ComputeUvDiagnostics(*m_TargetMesh, m_Document,
                                        outDiagnostics);
        }

    private:
        static float32 PointSegmentDistanceSq(const Vec2& p, const Vec2& a,
                                              const Vec2& b) {
            const Vec2 ab = b - a;
            const float32 lenSq = Vec2::Dot(ab, ab);
            float32 t = 0.0f;
            if (lenSq > 1e-20f) {
                t = Vec2::Dot(p - a, ab) / lenSq;
                t = (std::max)(0.0f, (std::min)(1.0f, t));
            }
            const Vec2 q = a + ab * t;
            const Vec2 d = p - q;
            return Vec2::Dot(d, d);
        }

        bool PickEdge(const Vec2& uv, float32 radius, bool additive) {
            std::vector<UvEdge> edges;
            if (!ExtractUvEdges(m_Document, edges)) return false;
            float32 best = radius * radius;
            bool found = false;
            UvEdge bestEdge;
            for (const UvEdge& edge : edges) {
                const Vec2& a = m_Document.uvs[edge.a];
                const Vec2& b = m_Document.uvs[edge.b];
                const float32 distSq = PointSegmentDistanceSq(uv, a, b);
                if (distSq > best) continue;
                if (found && distSq >= best) continue;
                best = distSq;
                bestEdge = edge;
                found = true;
            }
            if (!found) {
                if (!additive) m_Controller.ClearSelection();
                return false;
            }
            return m_Controller.SelectEdges({bestEdge}, additive);
        }

        bool PickIsland(const Vec2& uv, float32 radius, bool additive) {
            std::vector<UvIsland> islands;
            if (!ExtractUvIslands(m_Document, islands)) return false;
            // A containing triangle wins deterministically (island order).
            for (const UvIsland& island : islands) {
                for (uint32 t : island.triangles) {
                    const Vec2& a =
                        m_Document.uvs[m_Document.triangles[t * 3 + 0]];
                    const Vec2& b =
                        m_Document.uvs[m_Document.triangles[t * 3 + 1]];
                    const Vec2& c =
                        m_Document.uvs[m_Document.triangles[t * 3 + 2]];
                    if (UvPointInTriangle(uv, a, b, c))
                        return m_Controller.SelectIslands({island.id}, additive);
                }
            }
            // Otherwise fall back to the nearest island vertex in radius.
            float32 best = radius * radius;
            bool found = false;
            uint32 bestIsland = 0;
            for (const UvIsland& island : islands) {
                for (uint32 v : island.vertices) {
                    const Vec2 d = uv - m_Document.uvs[v];
                    const float32 distSq = Vec2::Dot(d, d);
                    if (distSq > best) continue;
                    if (found && distSq >= best) continue;
                    best = distSq;
                    bestIsland = island.id;
                    found = true;
                }
            }
            if (!found) {
                if (!additive) m_Controller.ClearSelection();
                return false;
            }
            return m_Controller.SelectIslands({bestIsland}, additive);
        }

        bool CommitSelectionEdit(bool ok) {
            if (!ok) return false;
            return ApplyToMesh();
        }

        template <typename Fn>
        bool ApplyWholeDocument(const Fn& op) {
            if (!HasDocument()) return false;
            const UvSelectionMode mode = m_Controller.Mode();
            UvDocument backup = m_Document;
            if (!op(m_Document)) {
                m_Document = std::move(backup);
                return false;
            }
            if (!ValidateUvDocumentForMesh(*m_TargetMesh, m_Document)) {
                m_Document = std::move(backup);
                return false;
            }
            if (!ApplyToMesh()) {
                m_Document = std::move(backup);
                m_Controller.Bind(m_Document);
                m_Controller.SetMode(mode);
                return false;
            }
            if (!m_Controller.Bind(m_Document)) return false;
            m_Controller.SetMode(mode);
            return true;
        }

        std::shared_ptr<Mesh> m_TargetMesh;
        std::string m_TargetName;
        UvDocument m_Document;
        uint32 m_Channel = 0;
        bool m_HasTarget = false;
        uint64 m_LastMeshHash = 0;
        UvSelectionController m_Controller;
    };

} // namespace Engine

#pragma once

/**
 * @file MaterialGraphEditorState.h
 * @brief Pure editing controller for material graphs (9.416).
 *
 * Wraps a MaterialGraph with selection, bounded snapshot undo/redo, node drag
 * preview transactions, validated node/link commands and clipboard paste.
 * Every mutating command validates before committing and leaves both graph and
 * history untouched on failure. No ImGui dependency.
 */

#include "Engine/Types.h"
#include "Engine/Editor/MaterialGraph/MaterialGraph.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphSerialization.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Engine {
namespace MaterialGraph {

    class MaterialGraphEditorState {
    public:
        explicit MaterialGraphEditorState(size_t maxHistory = 128)
            : m_MaxHistory((std::max)(static_cast<size_t>(1), maxHistory)) {}

        // ── Graph lifecycle ──────────────────────────────────────────────

        /// Replaces the edited graph with a validated copy. Invalid graphs are
        /// rejected without modifying the current graph/history/selection.
        bool SetGraph(const MaterialGraph& graph) {
            if (m_Dragging) return false;
            std::vector<MaterialGraphIssue> issues;
            if (!ValidateMaterialGraph(graph, issues)) return false;
            m_Graph = graph;
            ClearHistory();
            ClearSelection();
            m_LastError.clear();
            return true;
        }

        const MaterialGraph& Graph() const { return m_Graph; }

        // ── Selection ────────────────────────────────────────────────────

        void ClearSelection() {
            m_SelectedNodes.clear();
            m_SelectedLinks.clear();
        }

        bool SelectNode(uint32 nodeId, bool additive = false) {
            if (!FindMaterialNode(m_Graph, nodeId)) return false;
            if (!additive) {
                m_SelectedNodes.clear();
                m_SelectedLinks.clear();
            }
            if (std::find(m_SelectedNodes.begin(), m_SelectedNodes.end(),
                          nodeId) == m_SelectedNodes.end())
                m_SelectedNodes.push_back(nodeId);
            return true;
        }

        bool SelectLink(uint32 linkId, bool additive = false) {
            if (!FindMaterialLink(m_Graph, linkId)) return false;
            if (!additive) {
                m_SelectedNodes.clear();
                m_SelectedLinks.clear();
            }
            if (std::find(m_SelectedLinks.begin(), m_SelectedLinks.end(),
                          linkId) == m_SelectedLinks.end())
                m_SelectedLinks.push_back(linkId);
            return true;
        }

        void SelectAllNodes() {
            m_SelectedLinks.clear();
            m_SelectedNodes.clear();
            for (const MaterialNode& node : m_Graph.nodes)
                m_SelectedNodes.push_back(node.id);
        }

        const std::vector<uint32>& SelectedNodes() const {
            return m_SelectedNodes;
        }
        const std::vector<uint32>& SelectedLinks() const {
            return m_SelectedLinks;
        }
        bool IsNodeSelected(uint32 nodeId) const {
            return std::find(m_SelectedNodes.begin(), m_SelectedNodes.end(),
                             nodeId) != m_SelectedNodes.end();
        }
        bool IsLinkSelected(uint32 linkId) const {
            return std::find(m_SelectedLinks.begin(), m_SelectedLinks.end(),
                             linkId) != m_SelectedLinks.end();
        }

        // ── History ──────────────────────────────────────────────────────

        bool CanUndo() const { return !m_Undo.empty() && !m_Dragging; }
        bool CanRedo() const { return !m_Redo.empty() && !m_Dragging; }
        size_t UndoDepth() const { return m_Undo.size(); }
        size_t RedoDepth() const { return m_Redo.size(); }

        bool Undo() {
            if (m_Dragging || m_Undo.empty()) return false;
            m_Redo.push_back(m_Graph);
            m_Graph = std::move(m_Undo.back());
            m_Undo.pop_back();
            PruneSelection();
            m_LastError.clear();
            return true;
        }

        bool Redo() {
            if (m_Dragging || m_Redo.empty()) return false;
            m_Undo.push_back(m_Graph);
            m_Graph = std::move(m_Redo.back());
            m_Redo.pop_back();
            PruneSelection();
            m_LastError.clear();
            return true;
        }

        void ClearHistory() {
            m_Undo.clear();
            m_Redo.clear();
        }

        // ── Node commands ────────────────────────────────────────────────

        uint32 AddNode(MaterialNodeKind kind, const Vec2& position,
                       const std::string& name = "") {
            if (!CanMutate()) return 0;
            MaterialGraph backup = m_Graph;
            const uint32 id = AddMaterialNode(m_Graph, kind, position, name);
            if (id == 0) {
                m_Graph = std::move(backup);
                m_LastError = "Add node failed.";
                return 0;
            }
            CommitSnapshot(std::move(backup));
            ClearSelection();
            m_SelectedNodes.push_back(id);
            m_LastError.clear();
            return id;
        }

        bool RemoveNode(uint32 nodeId) {
            if (!CanMutate()) return false;
            if (!FindMaterialNode(m_Graph, nodeId)) return false;
            MaterialGraph backup = m_Graph;
            if (!RemoveMaterialNode(m_Graph, nodeId)) {
                m_Graph = std::move(backup);
                return false;
            }
            CommitSnapshot(std::move(backup));
            PruneSelection();
            m_LastError.clear();
            return true;
        }

        bool SetNodePosition(uint32 nodeId, const Vec2& position) {
            if (!CanMutate()) return false;
            const MaterialNode* node = FindMaterialNode(m_Graph, nodeId);
            if (!node || node->position == position) return false;
            MaterialGraph backup = m_Graph;
            if (!SetMaterialNodePosition(m_Graph, nodeId, position)) {
                m_Graph = std::move(backup);
                return false;
            }
            CommitSnapshot(std::move(backup));
            m_LastError.clear();
            return true;
        }

        /// Applies multiple node positions as a single atomic undo step.
        /// Any missing node, non-finite position or no-op fails closed.
        bool ApplyNodePositions(
            const std::unordered_map<uint32, Vec2>& positions) {
            if (!CanMutate() || positions.empty()) return false;
            for (const auto& entry : positions) {
                const MaterialNode* node = FindMaterialNode(m_Graph, entry.first);
                if (!node || !std::isfinite(entry.second.x) ||
                    !std::isfinite(entry.second.y))
                    return false;
            }
            bool changed = false;
            for (const auto& entry : positions) {
                const MaterialNode* node = FindMaterialNode(m_Graph, entry.first);
                if (!(node->position == entry.second)) {
                    changed = true;
                    break;
                }
            }
            if (!changed) return false;
            MaterialGraph backup = m_Graph;
            for (const auto& entry : positions) {
                if (!SetMaterialNodePosition(m_Graph, entry.first,
                                             entry.second)) {
                    m_Graph = std::move(backup);
                    return false;
                }
            }
            CommitSnapshot(std::move(backup));
            m_LastError.clear();
            return true;
        }

        bool MoveSelectedNodes(const Vec2& delta) {
            if (!CanMutate() || m_SelectedNodes.empty() ||
                !std::isfinite(delta.x) || !std::isfinite(delta.y))
                return false;
            MaterialGraph backup = m_Graph;
            bool moved = false;
            for (uint32 id : m_SelectedNodes) {
                MaterialNode* node = FindMaterialNode(m_Graph, id);
                if (!node) continue;
                const Vec2 next(node->position.x + delta.x,
                                node->position.y + delta.y);
                if (!std::isfinite(next.x) || !std::isfinite(next.y)) {
                    m_Graph = std::move(backup);
                    return false;
                }
                if (!(next == node->position)) moved = true;
                node->position = next;
            }
            if (!moved) return false;
            CommitSnapshot(std::move(backup));
            m_LastError.clear();
            return true;
        }

        /// Snaps every selected node's position to the nearest multiple of
        /// @p gridSize on both axes (undoable). Rejects invalid grids,
        /// empty selections, non-finite results and no-op snaps.
        bool SnapSelectedNodesToGrid(float32 gridSize) {
            if (!CanMutate() || m_SelectedNodes.empty() ||
                !std::isfinite(gridSize) || gridSize <= 0.0f)
                return false;
            MaterialGraph backup = m_Graph;
            bool snapped = false;
            for (uint32 id : m_SelectedNodes) {
                MaterialNode* node = FindMaterialNode(m_Graph, id);
                if (!node) continue;
                const Vec2 next(
                    std::round(node->position.x / gridSize) * gridSize,
                    std::round(node->position.y / gridSize) * gridSize);
                if (!std::isfinite(next.x) || !std::isfinite(next.y)) {
                    m_Graph = std::move(backup);
                    return false;
                }
                if (!(next == node->position)) snapped = true;
                node->position = next;
            }
            if (!snapped) return false;
            CommitSnapshot(std::move(backup));
            m_LastError.clear();
            return true;
        }

        bool SetNodeValue(uint32 nodeId, uint32 valueIndex, float32 value) {
            if (!CanMutate()) return false;
            const MaterialNode* node = FindMaterialNode(m_Graph, nodeId);
            if (!node || valueIndex >= 4 || node->values[valueIndex] == value)
                return false;
            MaterialGraph backup = m_Graph;
            if (!SetMaterialNodeValue(m_Graph, nodeId, valueIndex, value)) {
                m_Graph = std::move(backup);
                return false;
            }
            CommitSnapshot(std::move(backup));
            m_LastError.clear();
            return true;
        }

        bool SetNodeValues(uint32 nodeId, const float32 values[4]) {
            if (!CanMutate() || !values) return false;
            const MaterialNode* node = FindMaterialNode(m_Graph, nodeId);
            if (!node) return false;
            bool changed = false;
            for (uint32 i = 0; i < 4; ++i) {
                if (!std::isfinite(values[i])) return false;
                if (node->values[i] != values[i]) changed = true;
            }
            if (!changed) return false;
            MaterialGraph backup = m_Graph;
            if (!SetMaterialNodeValues(m_Graph, nodeId, values)) {
                m_Graph = std::move(backup);
                return false;
            }
            CommitSnapshot(std::move(backup));
            m_LastError.clear();
            return true;
        }

        bool SetNodeTexturePath(uint32 nodeId, const std::string& path) {
            if (!CanMutate()) return false;
            const MaterialNode* node = FindMaterialNode(m_Graph, nodeId);
            if (!node || node->kind != MaterialNodeKind::TextureSample ||
                node->texturePath == path)
                return false;
            MaterialGraph backup = m_Graph;
            if (!SetMaterialNodeTexturePath(m_Graph, nodeId, path)) {
                m_Graph = std::move(backup);
                return false;
            }
            CommitSnapshot(std::move(backup));
            m_LastError.clear();
            return true;
        }

        bool SetNodeEnabled(uint32 nodeId, bool enabled) {
            if (!CanMutate()) return false;
            const MaterialNode* node = FindMaterialNode(m_Graph, nodeId);
            if (!node || node->enabled == enabled) return false;
            MaterialGraph backup = m_Graph;
            if (!SetMaterialNodeEnabled(m_Graph, nodeId, enabled)) {
                m_Graph = std::move(backup);
                return false;
            }
            CommitSnapshot(std::move(backup));
            m_LastError.clear();
            return true;
        }

        bool SetNodeName(uint32 nodeId, const std::string& name) {
            if (!CanMutate()) return false;
            const MaterialNode* node = FindMaterialNode(m_Graph, nodeId);
            if (!node || node->name == name) return false;
            MaterialGraph backup = m_Graph;
            if (!SetMaterialNodeName(m_Graph, nodeId, name)) {
                m_Graph = std::move(backup);
                return false;
            }
            CommitSnapshot(std::move(backup));
            m_LastError.clear();
            return true;
        }

        // ── Link commands ────────────────────────────────────────────────

        uint32 ConnectPins(uint32 fromNode, uint32 fromOutput, uint32 toNode,
                           uint32 toInput) {
            if (!CanMutate()) return 0;
            MaterialGraph backup = m_Graph;
            const uint32 linkId = AddMaterialLink(m_Graph, fromNode, fromOutput,
                                                  toNode, toInput);
            if (linkId == 0) {
                m_Graph = std::move(backup);
                m_LastError = "Connect pins failed.";
                return 0;
            }
            CommitSnapshot(std::move(backup));
            ClearSelection();
            m_SelectedLinks.push_back(linkId);
            m_LastError.clear();
            return linkId;
        }

        bool DisconnectInput(uint32 toNode, uint32 toInput) {
            if (!CanMutate()) return false;
            const MaterialLink* link =
                FindMaterialInputLink(m_Graph, toNode, toInput);
            if (!link) return false;
            const uint32 linkId = link->id;
            MaterialGraph backup = m_Graph;
            if (!DisconnectMaterialInput(m_Graph, toNode, toInput)) {
                m_Graph = std::move(backup);
                return false;
            }
            CommitSnapshot(std::move(backup));
            PruneSelection();
            (void)linkId;
            m_LastError.clear();
            return true;
        }

        bool RemoveLink(uint32 linkId) {
            if (!CanMutate() || !FindMaterialLink(m_Graph, linkId))
                return false;
            MaterialGraph backup = m_Graph;
            if (!RemoveMaterialLink(m_Graph, linkId)) {
                m_Graph = std::move(backup);
                return false;
            }
            CommitSnapshot(std::move(backup));
            PruneSelection();
            m_LastError.clear();
            return true;
        }

        bool DeleteSelection() {
            if (!CanMutate()) return false;
            if (m_SelectedNodes.empty() && m_SelectedLinks.empty())
                return false;
            MaterialGraph backup = m_Graph;
            bool changed = false;
            for (uint32 linkId : m_SelectedLinks) {
                if (RemoveMaterialLink(m_Graph, linkId)) changed = true;
            }
            for (uint32 nodeId : m_SelectedNodes) {
                if (RemoveMaterialNode(m_Graph, nodeId)) changed = true;
            }
            if (!changed) {
                m_Graph = std::move(backup);
                return false;
            }
            CommitSnapshot(std::move(backup));
            ClearSelection();
            m_LastError.clear();
            return true;
        }

        // ── Drag preview transaction ─────────────────────────────────────

        bool BeginNodeDrag() {
            if (m_Dragging || m_SelectedNodes.empty()) return false;
            m_DragBackup = m_Graph;
            m_DragChanged = false;
            m_Dragging = true;
            return true;
        }

        /// Moves the selection preview by @p delta relative to the drag start.
        /// When @p gridSize > 0 each resulting node position snaps to the
        /// nearest multiple of the grid (matches SnapSelectedNodesToGrid).
        /// Grid sizes that are non-finite or negative are rejected.
        bool PreviewMoveSelection(const Vec2& delta, float32 gridSize = 0.0f) {
            if (!m_Dragging || !std::isfinite(delta.x) ||
                !std::isfinite(delta.y) || !std::isfinite(gridSize) ||
                gridSize < 0.0f)
                return false;
            MaterialGraph preview = m_DragBackup;
            bool moved = false;
            for (uint32 id : m_SelectedNodes) {
                MaterialNode* node = FindMaterialNode(preview, id);
                if (!node) continue;
                Vec2 next(node->position.x + delta.x,
                          node->position.y + delta.y);
                if (gridSize > 0.0f) {
                    next = Vec2(std::round(next.x / gridSize) * gridSize,
                                std::round(next.y / gridSize) * gridSize);
                }
                if (!std::isfinite(next.x) || !std::isfinite(next.y))
                    return false;
                if (!(next == node->position)) moved = true;
                node->position = next;
            }
            if (!moved) return false;
            m_Graph = std::move(preview);
            m_DragChanged = true;
            return true;
        }

        bool IsDragging() const { return m_Dragging; }

        /// Ends the drag. Commit pushes the pre-drag snapshot as one undo step;
        /// cancel restores it. Returns true when the graph changed.
        bool EndNodeDrag(bool commit) {
            if (!m_Dragging) return false;
            const bool changed = m_DragChanged;
            if (commit && changed) {
                CommitSnapshot(std::move(m_DragBackup));
                m_LastError.clear();
            } else {
                m_Graph = std::move(m_DragBackup);
            }
            m_DragBackup = MaterialGraph{};
            m_DragChanged = false;
            m_Dragging = false;
            PruneSelection();
            return commit && changed;
        }

        // ── Clipboard ────────────────────────────────────────────────────

        bool CopySelection() {
            if (m_Dragging || m_SelectedNodes.empty()) return false;
            MaterialGraphClipboard next;
            if (!CopyMaterialNodesToClipboard(m_Graph, m_SelectedNodes, next)) {
                m_LastError = "Copy failed.";
                return false;
            }
            m_Clipboard = std::move(next);
            m_LastError.clear();
            return true;
        }

        bool HasClipboard() const { return !m_Clipboard.empty; }
        const MaterialGraphClipboard& Clipboard() const { return m_Clipboard; }

        bool PasteClipboard(const Vec2& offset = Vec2(24.0f, 24.0f)) {
            if (!CanMutate() || m_Clipboard.empty) return false;
            MaterialGraph backup = m_Graph;
            std::vector<uint32> created;
            if (!PasteMaterialGraphClipboard(m_Clipboard, m_Graph, offset,
                                             created)) {
                m_Graph = std::move(backup);
                m_LastError = "Paste failed.";
                return false;
            }
            CommitSnapshot(std::move(backup));
            ClearSelection();
            m_SelectedNodes = std::move(created);
            m_LastError.clear();
            return true;
        }

        bool DuplicateSelection(const Vec2& offset = Vec2(24.0f, 24.0f)) {
            if (!CanMutate() || m_SelectedNodes.empty()) return false;
            MaterialGraphClipboard clip;
            if (!CopyMaterialNodesToClipboard(m_Graph, m_SelectedNodes, clip))
                return false;
            MaterialGraph backup = m_Graph;
            std::vector<uint32> created;
            if (!PasteMaterialGraphClipboard(clip, m_Graph, offset, created)) {
                m_Graph = std::move(backup);
                m_LastError = "Duplicate failed.";
                return false;
            }
            CommitSnapshot(std::move(backup));
            ClearSelection();
            m_SelectedNodes = std::move(created);
            m_LastError.clear();
            return true;
        }

        // ── Diagnostics ──────────────────────────────────────────────────

        bool Validate(std::vector<MaterialGraphIssue>& outIssues) const {
            return ValidateMaterialGraph(m_Graph, outIssues);
        }

        const std::string& LastError() const { return m_LastError; }
        /// Returns and clears the last error message (used to surface a
        /// concrete failure reason exactly once, without stale repeats).
        std::string TakeLastError() {
            std::string error = m_LastError;
            m_LastError.clear();
            return error;
        }

    private:
        bool CanMutate() {
            if (m_Dragging) {
                m_LastError = "Finish or cancel the active drag first.";
                return false;
            }
            return true;
        }

        void CommitSnapshot(MaterialGraph&& before) {
            m_Redo.clear();
            if (m_Undo.size() >= m_MaxHistory) m_Undo.erase(m_Undo.begin());
            m_Undo.push_back(std::move(before));
        }

        void PruneSelection() {
            m_SelectedNodes.erase(
                std::remove_if(m_SelectedNodes.begin(), m_SelectedNodes.end(),
                               [&](uint32 id) {
                                   return FindMaterialNode(m_Graph, id) ==
                                          nullptr;
                               }),
                m_SelectedNodes.end());
            m_SelectedLinks.erase(
                std::remove_if(m_SelectedLinks.begin(), m_SelectedLinks.end(),
                               [&](uint32 id) {
                                   return FindMaterialLink(m_Graph, id) ==
                                          nullptr;
                               }),
                m_SelectedLinks.end());
        }

        MaterialGraph m_Graph;
        std::vector<uint32> m_SelectedNodes;
        std::vector<uint32> m_SelectedLinks;
        std::vector<MaterialGraph> m_Undo;
        std::vector<MaterialGraph> m_Redo;
        size_t m_MaxHistory = 128;
        bool m_Dragging = false;
        bool m_DragChanged = false;
        MaterialGraph m_DragBackup;
        MaterialGraphClipboard m_Clipboard;
        std::string m_LastError;
    };

} // namespace MaterialGraph
} // namespace Engine

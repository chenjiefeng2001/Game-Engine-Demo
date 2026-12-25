#pragma once

/**
 * @file MaterialGraphPanel.h
 * @brief Dockable PBR material graph editor panel (9.419).
 *
 * ImGui shell around MaterialGraphEditorState: toolbar with file/history/edit
 * commands, explicit two-column workspace table, pan/zoom node canvas with
 * deterministic node metrics, pin-to-pin link dragging, node drag preview
 * transactions, searchable node palette, property inspector, validation
 * issues and a CPU-rendered RGBA8 sphere preview uploaded to an OpenGL
 * texture. No emoji, ASCII labels only.
 */

#include "Engine/Types.h"
#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Editor/EditorCanvas2D.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphEditorState.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphLayout.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphPreview.h"

#include <imgui.h>
#include <string>
#include <unordered_map>
#include <vector>

namespace Engine {

    class MaterialGraphPanel {
    public:
        MaterialGraphPanel();
        ~MaterialGraphPanel();
        MaterialGraphPanel(const MaterialGraphPanel&) = delete;
        MaterialGraphPanel& operator=(const MaterialGraphPanel&) = delete;

        void OnImGui();
        void SetVisible(bool visible) { m_Visible = visible; }
        bool IsVisible() const { return m_Visible; }

        bool SyncTarget(const std::shared_ptr<Mesh>& mesh,
                        const std::string& name);
        const std::string& SelectedName() const { return m_SelectedName; }
        MaterialGraph::MaterialGraphEditorState& State() { return m_State; }
        const MaterialGraph::MaterialGraphEditorState& State() const { return m_State; }
        const std::string& Status() const { return m_Status; }
        bool IsStatusOk() const { return m_StatusOk; }
        /// Adds a node of @p kind at the canvas centre (palette action).
        /// Returns true on success. On failure the status text includes the
        /// consumed editor-state LastError when one is present (e.g.
        /// "Add node failed." or "Finish or cancel the active drag first.").
        bool AddNodeAtCanvasCenter(MaterialGraph::MaterialNodeKind kind);

        /// Selects every node in the graph (Ctrl+A). Rejects an empty graph.
        bool SelectAllNodes();
        /// Nudges the selected nodes by (dx, dy) steps (arrow keys): 5 graph
        /// units per step, or 50 with @p largeStep (Shift). Delegates to the
        /// undoable MoveSelectedNodes and invalidates the preview. Rejects an
        /// empty selection and non-finite deltas.
        bool NudgeSelectedNodes(float32 dx, float32 dy,
                                bool largeStep = false);
        /// Snaps the selected nodes to the nearest multiple of @p gridSize
        /// (undoable). Rejects invalid grids, empty selections and no-op
        /// snaps. Invalidates the preview on success.
        bool SnapSelectedNodesToGrid(float32 gridSize);
        /// Clears the undo/redo history. Returns true only when there was
        /// history to clear (no history -> false, no-op).
        bool ClearHistory();
        /// Drag snapping: when enabled the node drag preview snaps the moved
        /// positions to the current grid size; SnapDragGridSize() returns the
        /// effective grid (0 when disabled), fed into PreviewMoveSelection.
        bool SnapDragToGrid() const { return m_SnapDragToGrid; }
        void SetSnapDragToGrid(bool enabled) { m_SnapDragToGrid = enabled; }
        float32 SnapDragGridSize() const {
            return m_SnapDragToGrid ? m_SnapGridSize : 0.0f;
        }
        static constexpr float32 kNodeNudgeStep = 5.0f;
        static constexpr float32 kNodeNudgeLargeStep = 50.0f;

    private:
        enum class DragKind { None, Node, Link };

        void InitializeDefaultGraph();
        void DrawToolbar();
        void DrawWorkspace();
        void DrawCanvas();
        void DrawSidePanel();
        void DrawPreview();
        void DrawPalette();
        void DrawInspector();
        void DrawIssues();
        void RefreshPreview();
        void MarkGraphEdited();
        void InvalidatePreview();
        void FitView(float32 width, float32 height);
        void AddPaletteNode(MaterialGraph::MaterialNodeKind kind);
        bool ApplyComputedPositions(
            const std::unordered_map<uint32, Vec2>& positions,
            const char* okText, const char* failText);
        void SetStatus(bool ok, const char* okText, const char* failText);

        bool m_Visible = false;
        MaterialGraph::MaterialGraphEditorState m_State;

        Canvas2DView m_View;
        bool m_FitRequested = true;
        Vec2 m_LastCanvasCenterWorld{0.0f, 0.0f};
        Vec2 m_LastCanvasSize{0.0f, 0.0f};

        DragKind m_Drag = DragKind::None;
        Vec2 m_DragStartWorld{0.0f, 0.0f};
        Vec2 m_DragTotalDelta{0.0f, 0.0f};
        uint32 m_DragNodeId = 0;
        uint32 m_LinkFromNode = 0;
        uint32 m_LinkFromOutput = 0;
        Vec2 m_LinkCurrentWorld{0.0f, 0.0f};

        char m_FilePath[260] = "material_graph.json";
        char m_SearchBuffer[64] = "";
        int32 m_CategoryFilter = 0;
        float32 m_AlignSpacing = 24.0f;
        float32 m_SnapGridSize = 50.0f;
        bool m_SnapDragToGrid = false;
        float32 m_PreviewTime = 0.0f;

        MaterialGraph::MaterialPreviewSettings m_PreviewSettings;
        MaterialGraph::MaterialPreviewImage m_PreviewImage;
        bool m_PreviewDirty = true;
        bool m_PreviewValid = false;

        std::shared_ptr<Mesh> m_SelectedMesh;
        std::string m_SelectedName;
        bool m_StatusOk = true;
        std::string m_Status = "Material graph ready.";
        std::string m_LastStateError;
    };

} // namespace Engine

#pragma once

/**
 * @file UvEditorPanel.h
 * @brief Dockable UV editor panel (9.411).
 *
 * ImGui shell around UvEditorState: toolbar, explicit two-column workspace
 * table, pan/zoom UV canvas with checker/grid/heat overlay, element picking,
 * marquee, drag-move with single-step undo, pins and UV tool controls.
 */

#include "Engine/Types.h"
#include "Engine/Editor/EditorCanvas2D.h"
#include "Engine/Editor/EditorUvDiagnostics.h"
#include "Engine/Editor/EditorUvEditorState.h"
#include <imgui.h>
#include <memory>
#include <string>
#include <vector>

namespace Engine {

    class UvEditorPanel {
    public:
        UvEditorPanel() = default;
        ~UvEditorPanel() = default;
        UvEditorPanel(const UvEditorPanel&) = delete;
        UvEditorPanel& operator=(const UvEditorPanel&) = delete;

        void OnImGui();
        void SetVisible(bool visible) { m_Visible = visible; }
        bool IsVisible() const { return m_Visible; }

        /// Per-frame target binding from the viewport selection. Reloads the
        /// state when pointer/content changes and invalidates analysis.
        bool SyncTarget(const std::shared_ptr<Mesh>& mesh,
                        const std::string& name);

        UvEditorState& State() { return m_State; }
        const UvEditorState& State() const { return m_State; }

    private:
        enum class DragKind { None, Pan, Marquee, Move };

        void DrawToolbar();
        void DrawWorkspace();
        void DrawCanvas();
        void DrawSidePanel();
        void RefreshAnalysis();
        void InvalidateAnalysis();
        void MarkDocumentEdited();
        void FitView(float32 width, float32 height);
        bool ComputeSelectionCentroid(Vec2& outCentroid) const;
        void SetStatus(bool ok, const char* okText, const char* failText);

        bool m_Visible = false;
        UvEditorState m_State;

        Canvas2DView m_View;
        bool m_FitRequested = true;
        bool m_ShowChecker = true;
        bool m_ShowGrid = true;
        bool m_ShowHeat = false;
        bool m_ShowVertices = true;
        int32 m_CheckerCells = 8;
        float32 m_CheckerOpacity = 0.85f;
        UvDiagnosticMode m_HeatMode = UvDiagnosticMode::Area;

        int32 m_ChannelChoice = 0;
        int32 m_ChannelTargetChoice = 1;
        int32 m_AxisChoice = 2;
        float32 m_TileSize = 1.0f;
        float32 m_PackPadding = 0.01f;
        bool m_PackRotation = false;
        float32 m_MoveDelta[2] = {0.0f, 0.0f};
        float32 m_RotateDegrees = 15.0f;
        float32 m_ScaleFactor = 1.1f;
        float32 m_SnapGrid = 0.0625f;
        float32 m_WeldTolerance = 0.001f;
        float32 m_NormalizePadding = 0.0f;
        int32 m_SnapPixelsX = 1024;
        int32 m_SnapPixelsY = 1024;

        DragKind m_Drag = DragKind::None;
        Vec2 m_DragStartUv{0.0f, 0.0f};
        Vec2 m_DragCurrentUv{0.0f, 0.0f};
        Vec2 m_MovePreview{0.0f, 0.0f};
        bool m_DragAdditive = false;

        const void* m_SyncedTarget = nullptr;
        uint64 m_SyncedHash = 0;

        UvDocumentMetrics m_Metrics{};
        bool m_HasMetrics = false;
        UvDiagnostics m_Diagnostics{};
        bool m_HasDiagnostics = false;
        bool m_AnalysisDirty = true;

        bool m_StatusOk = true;
        std::string m_Status = "No editable mesh selected.";
    };

} // namespace Engine

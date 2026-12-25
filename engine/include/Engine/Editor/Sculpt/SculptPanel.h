#pragma once

/**
 * @file SculptPanel.h
 * @brief Dockable sculpt editor panel (9.439).
 */

#include "Engine/Types.h"
#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Editor/Sculpt/EditorSculptMesh.h"
#include "Engine/Editor/Sculpt/EditorSculptBrush.h"
#include "Engine/Editor/Sculpt/EditorSculptStroke.h"
#include "Engine/Editor/Sculpt/EditorSculptCompositing.h"
#include "Engine/Editor/Sculpt/EditorSculptSerialization.h"

#include <imgui.h>
#include <string>

namespace Engine {
namespace Sculpt {

    class SculptPanel {
    public:
        SculptPanel();
        ~SculptPanel() = default;
        SculptPanel(const SculptPanel&) = delete;
        SculptPanel& operator=(const SculptPanel&) = delete;

        void OnImGui();
        void SetVisible(bool visible) { m_Visible = visible; }
        bool IsVisible() const { return m_Visible; }

        bool SyncTarget(const std::shared_ptr<Engine::Mesh>& mesh,
                        const std::string& name);
        const std::string& SelectedName() const { return m_SelectedName; }

        EditorSculptMesh& Mesh() { return m_Mesh; }
        const EditorSculptMesh& Mesh() const { return m_Mesh; }
        SculptBrushParams& Brush() { return m_Brush; }
        const SculptBrushParams& Brush() const { return m_Brush; }
        const SculptStroke& Stroke() const { return m_Stroke; }
        bool IsStrokeActive() const { return m_Stroke.active; }

        /// Applies the current brush as one dab at @p center (mirror axes and
        /// all other brush parameters come from Brush()), then recomputes
        /// normals. Rejects non-finite centres, invalid brush parameters
        /// (radius <= 0 / non-finite radius, strength or falloff) and invalid
        /// meshes; the mesh is restored on any failure.
        bool ApplySculptDab(const Vec3& center);
        /// Stroke lifecycle: Begin records the first dab, AppendStrokePoint
        /// records another, EndStroke applies every recorded dab in order,
        /// recomputes normals and clears the stroke (restoring the mesh if
        /// the result is invalid). CancelStroke discards the pending points.
        bool BeginStrokeAt(const Vec3& center);
        bool AppendStrokePointAt(const Vec3& center);
        bool EndStroke();
        bool CancelStroke();

    private:
        void DrawToolbar();
        void DrawViewport();
        void DrawDiagnostics();
        void SetStatus(bool ok, const char* okText, const char* failText);

        bool m_Visible = false;
        EditorSculptMesh m_Mesh;
        std::shared_ptr<Engine::Mesh> m_SelectedMesh;
        std::string m_SelectedName;
        SculptBrushParams m_Brush;
        bool m_InvertBrush = false;
        SculptStroke m_Stroke;
        float m_BrushCenter[3] = {0.0f, 0.0f, 0.0f};
        char m_FilePath[260] = "sculpt_mesh.json";
        bool m_StatusOk = true;
        std::string m_Status = "Sculpt ready.";
    };

} // namespace Sculpt
} // namespace Engine

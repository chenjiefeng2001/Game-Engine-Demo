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

#include <deque>
#include <imgui.h>
#include <string>
#include <vector>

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
        /// For the Grab brush each appended point carries the drag delta from
        /// the previous stroke point as its grabDelta, so dragging moves the
        /// surface along the pointer.
        bool BeginStrokeAt(const Vec3& center);
        bool AppendStrokePointAt(const Vec3& center);
        bool EndStroke();
        bool CancelStroke();

        /// Current brush center used by the Sculpt Dab button / viewport
        /// click picking.
        Vec3 BrushCenter() const {
            return Vec3(m_BrushCenter[0], m_BrushCenter[1], m_BrushCenter[2]);
        }
        /// Brush outline centers for the viewport preview: BrushCenter plus
        /// the mirrored copies implied by Brush().mirrorMask, using the same
        /// dedupe rules as ApplySculptBrush (see CollectSculptBrushCenters).
        std::vector<Vec3> BrushOutlineCenters() const;
        /// Maps a viewport-local pixel point (offset from the viewport's
        /// top-left with the given viewport size) to a sculpt-space brush
        /// center using the same XZ projection as the viewport preview
        /// (@p pixelsPerUnit pixels per unit, Y = 0). Rejects non-finite
        /// arguments, non-positive viewport size or pixelsPerUnit, and points
        /// outside the viewport rectangle; @p outCenter is untouched on
        /// failure.
        static bool ViewportPointToBrushCenter(float localX, float localY,
                                               float viewportWidth,
                                               float viewportHeight,
                                               Vec3& outCenter,
                                               float pixelsPerUnit = 40.0f);
        /// Places the brush center at a viewport-local pixel point (same
        /// validation as ViewportPointToBrushCenter). Invalid picks leave the
        /// brush center unchanged.
        bool PickBrushCenterAt(float localX, float localY, float viewportWidth,
                               float viewportHeight);
        /// Viewport drag stroke (used by DrawViewport): Begin picks the
        /// brush center from the viewport-local pixel point, updates
        /// BrushCenter and starts a stroke; Append maps another pixel point,
        /// skips repeated points at the same spot and records a new stroke
        /// point. Both reject invalid viewport points / invalid brush
        /// parameters without touching the current stroke or brush center.
        /// EndStroke applies and clears the accumulated stroke.
        bool BeginViewportStrokeAt(float localX, float localY,
                                   float viewportWidth, float viewportHeight);
        bool AppendViewportStrokePointAt(float localX, float localY,
                                         float viewportWidth,
                                         float viewportHeight);

        // ── Undo / redo history (9.525) ──
        static constexpr size_t kMaxUndoDepth = 32u;
        bool CanUndo() const { return !m_UndoStack.empty(); }
        bool CanRedo() const { return !m_RedoStack.empty(); }
        size_t UndoDepth() const { return m_UndoStack.size(); }
        size_t RedoDepth() const { return m_RedoStack.size(); }
        /// Restores the mesh snapshot before the last edit / re-applies an
        /// undone edit. Both reject (false) when their stack is empty.
        bool Undo();
        bool Redo();

        /// Mask / smoothing operations (undoable): the previous mesh is
        /// recorded only when the operation actually changes the mesh.
        bool SmoothMesh(int iterations = 1);
        /// Loop-subdivides the sculpt mesh (1..3 iterations) to add resolution
        /// for finer strokes/masks; records an undo step on success and leaves
        /// the mesh untouched on invalid iterations or topology.
        bool SubdivideMesh(int iterations = 1);
        /// Vertex-clustering decimation: collapses sculpt vertices within
        /// @p cellSize cells (averaging mask, ORing lock), drops degenerate
        /// faces and records undo on success; invalid/no-merge results reject
        /// without touching the mesh.
        bool DecimateMesh(float32 cellSize);
        /// Mirrors the kept side of the sculpt mesh across @p axis (0=X,1=Y,
        /// 2=Z; positive side when @p keepPositive) welding seam vertices
        /// within @p epsilon and preserving mask/locked; records undo only on
        /// change, rejects invalid input without touching the mesh.
        bool SymmetrizeMesh(int axis, bool keepPositive = true,
                            float32 epsilon = 1e-4f);
        bool ClearMask();
        bool InvertMask();
        bool BlurMask(int iterations = 1);
        /// Expands/contracts the mask across triangle adjacency by @p strength
        /// (0..1] per iteration; locked vertices stay fixed and do not
        /// propagate. Invalid iterations/strength reject without touching the
        /// mesh; records undo only when the mask actually changed.
        bool GrowMask(int iterations = 1, float32 strength = 1.0f);
        bool ShrinkMask(int iterations = 1, float32 strength = 1.0f);

        /// Locks (@p locked = true) or unlocks every vertex within @p radius
        /// of @p center; locked vertices are skipped by all sculpt brushes.
        /// Rejects non-finite centers, non-positive/non-finite radius and
        /// invalid meshes. Records undo only when a flag actually changed.
        bool SetVerticesLockedInRadius(const Vec3& center, float32 radius,
                                       bool locked);
        /// Locks or unlocks every vertex of the sculpt mesh (records undo
        /// only when a flag changed).
        bool SetAllVerticesLocked(bool locked);
        /// Paints the mask value (clamped 0..1) for every unlocked vertex
        /// within @p radius of @p center; locked vertices keep their mask.
        /// Rejects non-finite inputs, radius <= 0 and invalid meshes;
        /// records undo only when a mask value changed.
        bool PaintMaskInRadius(const Vec3& center, float32 radius,
                               float32 value);

        /// Writes the sculpt mesh back into the bound scene mesh. When the
        /// target has the same vertex count and identical triangle indices
        /// only positions/normals are updated (existing UVs, colors, tangents,
        /// spans and flags are preserved); otherwise the target is replaced
        /// with the converted sculpt mesh (spans/flags cleared). Rejects when
        /// no target mesh is bound, the sculpt mesh is invalid or has no
        /// triangles, or the result is invalid (target untouched).
        bool ApplyToSelectedMesh();

        /// Imports the bound scene mesh into the sculpt mesh (positions,
        /// normals, triangle indices; mask/lock reset; name from the selected
        /// object). Records an undo step when the result differs. Rejects when
        /// no valid scene mesh is bound.
        bool ImportSelectedMesh();
        /// Loads a sculpt mesh from @p path, replacing the current mesh and
        /// recording undo when it differs. Invalid files reject without
        /// touching the current mesh.
        bool LoadMeshFile(const std::string& path);

    private:
        void DrawToolbar();
        void DrawViewport();
        void DrawDiagnostics();
        void SetStatus(bool ok, const char* okText, const char* failText);
        void PushUndo(EditorSculptMesh snapshot);
        void RecordUndoIfChanged(EditorSculptMesh& before);

        bool m_Visible = false;
        EditorSculptMesh m_Mesh;
        std::shared_ptr<Engine::Mesh> m_SelectedMesh;
        std::string m_SelectedName;
        SculptBrushParams m_Brush;
        bool m_InvertBrush = false;
        SculptStroke m_Stroke;
        float m_BrushCenter[3] = {0.0f, 0.0f, 0.0f};
        float m_MaskValue = 1.0f;
        int m_SmoothIterations = 1;
        int m_MaskBlurIterations = 1;
        int m_MaskGrowIterations = 1;
        float m_MaskGrowStrength = 1.0f;
        int m_SubdivideIterations = 1;
        float m_DecimateCellSize = 0.25f;
        int m_SymmetrizeAxis = 0;
        bool m_SymmetrizePositive = true;
        std::deque<EditorSculptMesh> m_UndoStack;
        std::deque<EditorSculptMesh> m_RedoStack;
        char m_FilePath[260] = "sculpt_mesh.json";
        bool m_StatusOk = true;
        std::string m_Status = "Sculpt ready.";
    };

} // namespace Sculpt
} // namespace Engine

#pragma once

#include "Engine/Types.h"
#include "Engine/Editor/EditorDefs.h"
#include "Engine/Editor/EditorOverlay.h"
#include "Engine/Editor/ViewportConfig.h"
#include "Engine/Editor/ViewportMeasurement.h"
#include "Engine/Editor/SelectionAlignment.h"
#include "Engine/Editor/EditorMeshEdit.h"
#include "Engine/Core/ViewMode.h"
#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/IRenderContext.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include <mutex>
#include <functional>

#include <imgui.h>
struct GladGLContext;

namespace Engine {

    class GameObject;
    class EditorCamera;
    struct AlignmentUpdate;
    struct MeshCleanupOptions;
    struct MeshStatistics;

    enum class ViewportTool { Select, Hand, Translate, Rotate, Scale };

    class ViewportPanel {
    public:
        explicit ViewportPanel(const std::string& name);
        ~ViewportPanel();
        ViewportPanel(const ViewportPanel&) = delete;
        ViewportPanel& operator=(const ViewportPanel&) = delete;

        void InitResources(IGraphicsFactory* factory, const std::string& vertPath, const std::string& fragPath);
        void SetRenderContext(IRenderContext* ctx) {
            m_RenderContext = ctx;
            m_Overlay.SetDrawCallSink(ctx);
        }
        void SetGLContext(GladGLContext* gl) { m_GL = gl; }
        /// Replaces the selection (single-select entry point; also
        /// clears the sub-element hit, which belongs to the old object).
        void SetSelectedObject(std::shared_ptr<GameObject> obj);

        // ── Multi-selection (9.273) ──
        // The selection is a list of weak references; the PRIMARY
        // selection (last clicked) is what the gizmo and Inspector
        // follow. Ctrl/Shift+click in the viewport toggles membership.
        using SelectionList = std::vector<std::weak_ptr<GameObject>>;
        const SelectionList& GetSelection() const { return m_Selection; }
        std::shared_ptr<GameObject> GetSelectedObject() const { return m_SelectedObject.lock(); }
        /// Adds (deduplicated) and makes obj the primary selection.
        void AddToSelection(std::shared_ptr<GameObject> obj);
        /// Removes obj; the primary falls back to the last remaining.
        void RemoveFromSelection(const GameObject* obj);
        void ClearSelection();
        bool IsSelected(const GameObject* obj) const;

        ViewportConfig&       GetConfig()       { return m_Config; }
        const ViewportConfig& GetConfig() const { return m_Config; }
        /// 9.347: full live-state snapshot (camera pose/projection/roll, tool,
        /// view mode, completed measurements) for host persistence.
        ViewportConfig CaptureConfig() const;
        /// Applies a persisted config to the live panel/camera/tool/measurement
        /// state. Non-finite or out-of-range camera/projection/view-mode/tool
        /// values reject without mutating the panel.
        bool ApplyConfig(const ViewportConfig& config);
        /// 9.349: legacy FBO scene/debug pass view-projection derived from the
        /// live EditorCamera (FOV, clip planes, orthographic half-height,
        /// roll-aware up vector). @p outView optionally receives the view matrix.
        Mat4 ComputeSceneViewProjection(float aspect, Mat4* outView = nullptr) const;
        /// Applies to the render context too (9.315): the context mode is
        /// what the scene render actually consumes, so storing only the
        /// config made the ABI setter a silent no-op.
        void SetViewMode(ViewMode mode) {
            m_Config.CurrentMode = mode;
            if (m_RenderContext) m_RenderContext->SetViewMode(mode);
        }
        ViewMode GetViewMode() const { return m_Config.CurrentMode; }
        void SetShowGrid(bool show) { m_Config.ShowGrid = show; }
        bool IsShowGrid() const { return m_Config.ShowGrid; }

        void SetTool(ViewportTool tool);
        ViewportTool GetTool() const { return m_CurrentTool; }
        void CycleGizmoTool();

        // ── Pivot mode (9.291): gizmo pivot for transform tools ──
        // Median = average of the selection (default), Active = the
        // primary (last clicked) object's origin. Mainstream editors
        // expose exactly this toggle (Unity Center/Pivot).
        enum class PivotMode : uint8 {
            Median = 0,
            Active = 1,
            Individual = 2,
            Bounds = 3,
            Cursor = 4,
        };
        void SetPivotMode(PivotMode mode) { m_PivotMode = mode; }
        PivotMode GetPivotMode() const { return m_PivotMode; }
        void CyclePivotMode() {
            m_PivotMode = static_cast<PivotMode>(
                (static_cast<uint8>(m_PivotMode) + 1u) % 5u);
        }
        /// Median = average; Active/Individual = last entry (the primary
        /// selection is appended last); Cursor = authored 3D cursor;
        /// Bounds = combined AABB center when bounds are supplied (median
        /// fallback); empty input = zero.
        static Vec3 ComputeGizmoPivot(const std::vector<Vec3>& worldPositions,
                                      PivotMode mode,
                                      const Vec3& cursor = Vec3(0, 0, 0),
                                      const WorldBounds* bounds = nullptr);

        // ── 3D cursor workflows (9.325) ──
        void SetCursorPosition(const Vec3& position);
        const Vec3& GetCursorPosition() const { return m_CursorPosition; }
        bool SnapCursorToSelection();
        bool SnapCursorToActive();
        bool SnapCursorToMedianOrigins();
        bool SnapCursorToWorldOrigin();
        bool SnapCursorToGrid();
        bool SelectionToCursor();
        // ── Surface / vertex snapping against the selected mesh (9.452) ──
        bool SnapCursorToSelectedMeshSurface(const Vec3& rayOrigin,
                                             const Vec3& rayDirection);
        bool SnapCursorToSelectedMeshSurfaceAt(float ndcX, float ndcY);
        bool SnapCursorToSelectedMeshClosestPoint(const Vec3& queryPoint,
                                                   float maxDistance);
        bool SnapCursorToSelectedMeshVertex(const Vec3& queryPoint,
                                            float maxDistance);
        /// Snaps the 3D cursor to the closest point on the selected mesh's
        /// edges within maxDistance (rejects invalid input/selection/miss).
        bool SnapCursorToSelectedMeshEdge(const Vec3& queryPoint,
                                          float maxDistance);

        // ── Object-mode proportional editing (9.334) ──
        static constexpr float kMinProportionalRadius = 0.01f;
        static constexpr float kMaxProportionalRadius = 1000.0f;
        void SetProportionalEditingEnabled(bool enabled) {
            m_ProportionalEditingEnabled = enabled;
        }
        bool IsProportionalEditingEnabled() const {
            return m_ProportionalEditingEnabled;
        }
        void ToggleProportionalEditing() {
            m_ProportionalEditingEnabled = !m_ProportionalEditingEnabled;
        }
        void SetProportionalRadius(float radius) {
            if (!std::isfinite(radius) || radius <= 0.0f) return;
            m_ProportionalRadius = (std::max)(
                kMinProportionalRadius,
                (std::min)(kMaxProportionalRadius, radius));
        }
        float GetProportionalRadius() const { return m_ProportionalRadius; }
        /// Connected-only proportional falloff: mesh weights use shortest
        /// edge-path distance through topology instead of Euclidean distance.
        void SetProportionalConnectedOnly(bool connected) {
            m_ProportionalConnectedOnly = connected;
        }
        bool IsProportionalConnectedOnly() const {
            return m_ProportionalConnectedOnly;
        }
        void SetProportionalFalloff(ProportionalFalloff falloff) {
            m_ProportionalFalloff = falloff;
        }
        ProportionalFalloff GetProportionalFalloff() const {
            return m_ProportionalFalloff;
        }
        using SceneObjectsProvider =
            std::function<std::vector<std::shared_ptr<GameObject>>()>;
        void SetSceneObjectsProvider(SceneObjectsProvider cb) {
            m_SceneObjectsProvider = std::move(cb);
        }

        // ── Native ruler/measurement (9.335) ──
        MeasurementState& GetMeasurementState() { return m_Measurement; }
        const MeasurementState& GetMeasurementState() const { return m_Measurement; }
        void ToggleMeasure() { m_Measurement.ToggleEnabled(); }
        bool IsMeasureActive() const { return m_Measurement.IsEnabled(); }
        std::vector<MeasurementSegment> CaptureMeasurements() const {
            return m_Measurement.GetCompleted();
        }
        void SyncMeasurementsToConfig() {
            m_Config.Measurements = m_Measurement.GetCompleted();
        }
        void ApplyMeasurements(const std::vector<MeasurementSegment>& segments) {
            m_Measurement.SetCompleted(segments);
            m_Config.Measurements = m_Measurement.GetCompleted();
        }
        using MeasurePointCallback = std::function<bool(
            float ndcX, float ndcY, int32 entityId, Vec3& outWorld)>;
        void SetMeasurePointCallback(MeasurePointCallback cb) {
            m_MeasurePointCallback = std::move(cb);
        }

        // ── Frame all (Home) ──
        // Bounds come from the owner: the viewport has no scene. Without
        // a callback FrameAll leaves the camera untouched (no invented
        // bounds).
        using SceneBoundsCallback =
            std::function<bool(Vec3& center, float32& radius)>;
        void SetSceneBoundsCallback(SceneBoundsCallback cb) {
            m_SceneBoundsCallback = std::move(cb);
        }
        void FrameAll();

        // ── Selection alignment / distribution (9.324) ──
        // Pure planning lives in SelectionAlignment.h; these apply the
        // whole plan atomically with one undoable TransformChangeCommand.
        bool AlignSelection(SelectionAlignAxis axis, SelectionAlignMode mode,
                            bool relativeToActive = false);
        bool AlignSelectionRotationToActive();
        bool AlignSelectionScaleToActive();
        bool SnapSelectionToActive();
        bool DistributeSelection(SelectionAlignAxis axis,
                                 SelectionDistributeMode mode);
        bool DropSelectedObjectsToFloor(float floorY = 0.0f);
        bool SnapSelectedObjectsToGrid(float gridSize);
        bool DropSelectedObjectsToSceneSurface(float maxDistance = 1000.0f);

        // ── Phase 7-C: gizmo 状态对外入口 ──
        // 此前 m_GizmoLocal / m_SnapEnabled / m_SnapValue 只能由本类的 ImGui
        // 浮层按钮写入（ViewportPanel.cpp 的 TB lambda），外部没有任何 setter，
        // 因此 bridge 的 9 个 Gizmo ABI 即使被调用也落不到这里。
        void SetGizmoSpace(bool local) { m_Config.GizmoLocal = local; }
        bool GetGizmoSpace() const { return m_Config.GizmoLocal; }
        /// X key: flip World/Local (Unity convention).
        void ToggleGizmoSpace() { m_Config.GizmoLocal = !m_Config.GizmoLocal; }

        /// Bounding sphere of an object's CPU mesh in world space
        /// (solid editors frame the bounds, not a fixed distance).
        /// False when the object has no usable mesh geometry.
        static bool TryComputeFocusSphere(GameObject& object,
                                          Vec3& outCenter, float32& outRadius);

        // ── Mesh sub-element selection (9.272) ──
        // Picking is CPU-side against the selected object's mesh,
        // projected with the camera view-projection. Screen coordinates
        // are top-left pixels inside the viewport image.
        struct SubElementHit {
            SelectionMode mode = SelectionMode::Object;
            /// Vertex index / edge id (triangle*3 + edge) / triangle index.
            uint32 index = 0;
            /// Owning triangle for vertex/edge hits (faces use index).
            uint32 triangle = 0;
            float32 distancePx = 0.0f;
        };
        static bool TryPickSubElement(GameObject& object,
                                      const Mat4& viewProjection,
                                      float32 screenX, float32 screenY,
                                      float32 viewportWidth, float32 viewportHeight,
                                      SelectionMode mode, float32 maxRadiusPx,
                                      SubElementHit& out);
        /// World-space anchor of a hit (vertex position, edge midpoint,
        /// face centroid) for overlay markers.
        static bool TryGetSubElementWorldPosition(GameObject& object,
                                                  const SubElementHit& hit,
                                                  Vec3& out);

        // ── Native mesh edit operations (9.336) ──
        /// True when the active sub-element hit maps to editable mesh data.
        bool CanEditSelectedMeshElement() const;
        /// Moves selected vertices (local space), one undo command.
        bool MoveSelectedMeshElement(const Vec3& localDelta);
        /// Deletes by mode: vertex -> vertex, edge -> containing faces,
        /// face -> face; clears sub-selection on success.
        bool DeleteSelectedMeshElements();
        /// Extrudes the selected face by @p localOffset (face mode only).
        bool ExtrudeSelectedMeshFace(const Vec3& localOffset);
        /// Extrudes all selected faces as one connected region (face mode).
        bool ExtrudeSelectedMeshFaceRegion(const Vec3& localOffset);
        /// Insets the selected face region toward its centroid (face mode).
        bool InsetSelectedMeshFaceRegion(float fraction);
        /// Spins selected faces around their centroid with bridged segments.
        bool SpinSelectedMeshFaces(float angleDegrees, int32 axis,
                                   uint32 steps);
        bool ScrewSelectedMeshFaces(float angleDegrees, int32 axis,
                                    float screwOffset, uint32 steps);
        /// Extrudes every selected face along its own face normal by
        /// @p distance (face mode only, per-face direction for multi-select).
        bool ExtrudeSelectedMeshFaces(float distance);
        /// Bevels every selected face: shrunk inner cap moved toward the
        /// centroid by @p insetFraction plus @p depth along the face normal.
        /// @p segments (1..16) subdivides the rim into curved-profile bands.
        bool BevelSelectedMeshFaces(float insetFraction, float depth,
                                    uint32 segments = 1u);
        /// Insets every selected face by @p fraction (no depth offset).
        bool InsetSelectedMeshFaces(float fraction);
        /// Splits the selected edge at its midpoint (edge mode only).
        bool SplitSelectedMeshEdge();
        /// Subdivides every selected face into four triangles through shared
        /// edge midpoints (face mode only).
        bool SubdivideSelectedMeshFaces();
        /// Applies one smooth Loop subdivision iteration to the whole mesh.
        bool LoopSubdivideSelectedMesh();
        /// Welds selected vertices closer than @p threshold (vertex mode).
        bool MergeSelectedMeshVerticesByDistance(float threshold);
        /// Dissolves selected vertices, filling each ring with a fan
        /// (vertex mode).
        bool DissolveSelectedMeshVertices();
        /// Box-projects the selected mesh's UVs along the dominant normals.
        bool BoxProjectSelectedMeshUvs(float tileSize = 1.0f);
        /// Planar-projects the selected mesh's UVs along one axis.
        bool PlanarProjectSelectedMeshUvs(UvProjectionAxis axis,
                                          float tileSize = 1.0f);
        /// Applies a 4x4 transform to the selected sub-element's vertices.
        bool TransformSelectedMeshElement(const Mat4& transform);
        /// Rotates the selected sub-element's vertices around their centroid.
        bool RotateSelectedMeshElementAroundCentroid(float degrees);
        /// Scales the selected sub-element's vertices around their centroid.
        bool ScaleSelectedMeshElementAroundCentroid(float factor);
        /// Rotates selected vertices around the configured pivot mode
        /// (Median/Active/Bounds/Cursor) on one axis (0=X,1=Y,2=Z).
        bool RotateSelectedMeshElement(float degrees, int32 axis);
        /// Scales selected vertices around the configured pivot mode; axis
        /// -1 is uniform, 0/1/2 is single-axis.
        bool ScaleSelectedMeshElement(float factor, int32 axis = -1);
        /// Pulls selected vertices toward a sphere around their centroid.
        bool ToSphereSelectedMeshVertices(float factor);
        /// Twists selected vertices around an axis line.
        bool TwistSelectedMeshVertices(int32 axis, float degrees);
        /// Tapers selected vertices along an axis.
        bool TaperSelectedMeshVertices(int32 axis, float factor);
        /// Bends selected vertices from one axis into another.
        bool BendSelectedMeshVertices(int32 bendAxis, int32 offsetAxis,
                                      float degrees);
        /// Moves the selection so its centroid lands on the 3D cursor.
        bool SnapSelectedMeshVerticesToCursor();
        /// Recomputes the selected mesh's vertex normals from its faces.
        bool RecalculateSelectedMeshNormals();
        /// Makes selected mesh face winding consistent and closed shells
        /// outward, then recalculates normals.
        bool RecalculateSelectedMeshFacesOutside();
        bool ShadeSelectedMeshFlat();
        bool ShadeSelectedMeshSmooth();
        bool EdgeSplitSelectedMesh(float thresholdDegrees);
        /// Snaps the selected sub-element's vertices to a uniform grid.
        bool SnapSelectedMeshVerticesToGrid(float grid);
        /// Merges the selected vertices into one at their centroid.
        bool MergeSelectedMeshVerticesAtCenter();
        /// Scales/offsets the selected mesh's UVs.
        bool TransformSelectedMeshUvs(const Vec2& offset, float scale);
        /// Mirrors the selected sub-element's vertices across one axis.
        bool MirrorSelectedMeshVertices(int axis);
        /// Symmetrizes the selected mesh across one axis (keeps +side).
        bool SymmetrizeSelectedMesh(int axis);
        /// Per-face UV unwrap and pack of the selected mesh.
        bool UnwrapSelectedMeshUvs(float padding = 0.01f);

        // ── Mainstream mesh topology / transform operations (9.445) ──
        /// Fills every closed manifold boundary loop with triangle fans.
        bool FillSelectedMeshHoles();
        /// Bridges the selected mesh's two boundary loops with a strip.
        bool BridgeSelectedMeshHoles();
        /// Mirrors the whole selected mesh across an axis (0=X,1=Y,2=Z).
        bool MirrorSelectedMeshGeometry(int32 axis,
                                        float weldThreshold = 0.001f);
        /// Duplicates the whole selected mesh along an axis.
        bool ArraySelectedMeshGeometry(int32 axis, uint32 count,
                                       float spacing);
        /// Radial array copies around an axis line through @p pivot.
        bool RadialArraySelectedMeshGeometry(int32 axis, const Vec3& pivot,
                                             uint32 count,
                                             float stepAngleDegrees);
        /// Deterministically jitters selected vertices.
        bool RandomizeSelectedMeshVertices(float strength, uint32 seed = 1u);
        /// Applies a shear transform to selected vertices.
        bool ShearSelectedMeshVertices(int32 displacementAxis,
                                       int32 alongAxis, float factor);
        /// Inflates selected vertices along their vertex normals.
        bool InflateSelectedMeshVertices(float amount);
        /// Displaces selected vertices with procedural normal noise.
        bool DisplaceSelectedMeshVertices(float amplitude, float frequency);
        /// Pokes every selected face (three triangles around a new center).
        bool PokeSelectedMeshFaces();
        /// Solidifies the whole selected mesh by @p thickness inward.
        bool SolidifySelectedMesh(float thickness);
        bool ConvexHullSelectedMesh();
        /// Sorts the selected mesh's vertices (all modes) by the signed
        /// offset from the mesh origin along @p axis (undoable).
        bool SortSelectedMeshVertices(int axis, bool descending = false);
        /// Sorts the selected mesh's faces by centroid offset along @p axis.
        bool SortSelectedMeshFaces(int axis, bool descending = false);
        /// Groups the selected mesh's faces by material slot.
        bool SortSelectedMeshFacesByMaterial();
        /// Clips the whole selected mesh by a world/local plane.
        bool ClipSelectedMeshByPlane(const Vec3& planePoint,
                                     const Vec3& planeNormal,
                                     bool keepPositive = true,
                                     bool fillCap = true);
        /// Bisects the selected mesh with a plane while keeping both sides.
        bool BisectSelectedMeshByPlane(const Vec3& planePoint,
                                       const Vec3& planeNormal);

        // ── Modifier stack (9.388) ──
        /// Modifier stack of the selected object (created on first use).
        MeshModifierStack* SelectedModifierStack();
        /// Applies the selected object's modifier stack (undoable).
        bool ApplySelectedModifierStack();
        /// Saves/loads the selected object's modifier stack as JSON.
        bool SaveSelectedModifierStackToFile(const std::string& path) const;
        bool LoadSelectedModifierStackFromFile(const std::string& path);
        /// Duplicates the selected faces (face mode only).
        bool DuplicateSelectedMeshFaces();
        /// Separates selected faces into a new mesh/object (face mode only).
        bool SeparateSelectedMeshFaces();
        /// Reverses the winding of every selected face (face mode only).
        bool FlipSelectedMeshFaces();
        /// Assigns a material slot to every selected face (face mode only).
        bool AssignMaterialToSelectedMeshFaces(uint32 materialIndex);
        /// Collapses selected edges, welding their endpoints (edge mode).
        bool CollapseSelectedMeshEdges();
        /// Splits the whole edge loop through the selected edge (edge mode).
        bool LoopCutSelectedMeshEdge();
        /// Rotates the triangulation diagonal across the active edge.
        bool FlipSelectedMeshEdge();

        // ── Native mesh asset writeback (9.344) ──
        // The host owns asset path resolution/persistence; the viewport only
        // invokes the callback for the selected mesh object.
        using SaveMeshAssetCallback = std::function<bool(GameObject&)>;
        void SetSaveMeshAssetCallback(SaveMeshAssetCallback cb) {
            m_SaveMeshAssetCallback = std::move(cb);
        }
        /// Host hook invoked by SeparateSelectedMeshFaces to create the new
        /// object holding the separated mesh. Returning false aborts the
        /// operation without modifying the source mesh.
        using SeparateMeshCallback =
            std::function<bool(const Mesh& separatedMesh,
                               const std::string& suggestedName)>;
        void SetSeparateMeshCallback(SeparateMeshCallback cb) {
            m_SeparateMeshCallback = std::move(cb);
        }
        /// Host hook invoked by SeparateSelectedMeshLooseParts to create one
        /// object per separated loose part. Returning false aborts without
        /// modifying the source mesh.
        using SeparateLoosePartsCallback =
            std::function<bool(const std::vector<Mesh>& parts,
                               const std::string& suggestedBaseName)>;
        void SetSeparateLoosePartsCallback(SeparateLoosePartsCallback cb) {
            m_SeparateLoosePartsCallback = std::move(cb);
        }
        bool CanSaveSelectedMeshAsset() const;
        bool SaveSelectedMeshAsset();

        /// Applies a world-space delta (the gizmo's pivot transform
        /// change) to one object: newWorld = delta * oldWorld, then
        /// decomposed back into local position/rotation/scale through
        /// the parent inverse (9.274 multi-object gizmo).
        static void ApplyWorldDeltaToTransform(class TransformComponent& transform,
                                               const Mat4& worldDelta);
        void SetSelectedSubElement(const SubElementHit& hit) {
            m_SubSelection = hit;
            m_SubElementSelection.clear();
            if (hit.mode != SelectionMode::Object)
                m_SubElementSelection.push_back(hit);
        }
        void AddSelectedSubElement(const SubElementHit& hit);
        const SubElementHit& GetSelectedSubElement() const { return m_SubSelection; }
        const std::vector<SubElementHit>& GetSelectedSubElements() const {
            return m_SubElementSelection;
        }
        void ClearSelectedSubElement() {
            m_SubSelection = SubElementHit{};
            m_SubElementSelection.clear();
        }
        // ── Mesh sub-element selection helpers (9.389) ──
        // Edit-mode "select all / none / invert" over the current selection
        // mode; they operate on the selected object's mesh and clear the
        // selection when no mesh element exists.
        bool SelectAllMeshSubElements();
        bool ClearMeshSubElementSelection();
        bool InvertMeshSubElementSelection();
        /// Connects three selected vertices into a new triangle (vertex mode).
        bool ConnectSelectedMeshVertices();
        /// Adds every edge of the edge loop through the selected edge.
        bool SelectMeshEdgeLoop();
        /// Selects every element connected (transitively) to the selection.
        bool SelectLinkedMeshSubElements();
        /// Laplacian-smooths the selected sub-element's vertices.
        bool SmoothSelectedMeshVertices(float factor = 0.5f);
        /// Extrudes the selected boundary edges outward along the face
        /// normal (edge mode).
        bool ExtrudeSelectedMeshEdges(float distance = 0.5f);
        /// Paints the selected sub-element's vertices with @p color.
        bool SetSelectedMeshVertexColor(const Vec4& color);
        /// Inverts RGB (and optionally alpha) of the selected vertices, or
        /// of every referenced vertex when no sub-element selection exists.
        bool InvertSelectedMeshVertexColors(bool invertAlpha = false);
        /// Mirrors the selected mesh's UVs on one axis.
        bool FlipSelectedMeshUvs(bool horizontal);
        /// Rotates the selected mesh's UVs around their centre.
        bool RotateSelectedMeshUvs(float degrees);
        /// Snaps the selected mesh's UVs to a uniform grid.
        bool SnapSelectedMeshUvsToGrid(float grid);
        /// Fits the selected mesh's UVs into [0,1].
        bool NormalizeSelectedMeshUvs(float padding = 0.0f);
        /// Deletes vertices no face references from the selected mesh.
        bool DeleteLooseSelectedMeshVertices();
        /// Selects every face covered by a span with @p materialIndex
        /// (face mode). Replaces the current sub-element selection.
        bool SelectMeshFacesByMaterial(uint32 materialIndex);
        /// Expands the sub-element selection to adjacent elements
        /// (vertices: edge-connected; faces: sharing an edge; edges:
        /// sharing a vertex).
        bool GrowMeshSubElementSelection();
        /// Removes selected elements that touch an unselected neighbour.
        bool ShrinkMeshSubElementSelection();
        // ── Mainstream mesh selection filters (9.448) ──
        /// Selects boundary vertices/edges/faces for the current mode.
        bool SelectMeshBoundary();
        /// Selects non-manifold vertices/edges/faces and loose vertices.
        bool SelectMeshNonManifold();
        /// Selects vertices not referenced by any face (vertex mode).
        bool SelectMeshLooseVertices();
        /// Selects faces within an angle of a reference normal (face mode).
        bool SelectMeshFacesByNormal(const Vec3& referenceNormal,
                                     float maxAngleDegrees);
        /// Selects faces whose every edge has three or more users
        /// (interior/hidden geometry) for the current selection mode.
        bool SelectMeshInteriorFaces();
        /// Deterministically selects a seeded fraction (0,1] of elements in
        /// the active sub-element mode and replaces the sub-element selection.
        bool SelectMeshRandomElements(float32 fraction, uint32 seed = 1u);
        /// Selects faces with triangle area in [minArea, maxArea] (face mode).
        bool SelectMeshFacesByArea(float minArea, float maxArea);
        /// Selects the geometric shortest vertex path between two vertices
        /// (vertex mode); replaces the selection unless @p additive is true.
        bool SelectMeshShortestVertexPath(uint32 startVertex,
                                          uint32 endVertex,
                                          bool additive = false);
        /// Selects the shortest vertex path from the first other selected
        /// vertex to the active selected vertex (vertex mode).
        bool SelectMeshShortestPathBetweenSelected();
        /// Computes deterministic topology/geometry statistics for the
        /// selected object's mesh.
        bool ComputeSelectedMeshStatistics(MeshStatistics& outStats) const;
        /// Splits/rips selected vertices per incident face (vertex mode).
        bool RipSelectedMeshVertices(const Vec3& ripOffset = Vec3(0, 0, 0));
        /// Welds selected vertices into the active vertex (vertex mode).
        bool MergeSelectedMeshVerticesToActive();
        /// Selects sharp edges (dihedral angle threshold) and their
        /// incident vertices/faces for the current selection mode.
        bool SelectMeshSharpEdges(float thresholdDegrees,
                                  bool includeBoundary = true);
        /// Selects the connected flat face region containing the active face.
        bool SelectMeshLinkedFlatFaces(float maxAngleDegrees);
        /// Selects mesh sub-elements inside a screen-space rectangle of the
        /// current selection mode (touch by default, or fully-inside).
        bool SelectMeshSubElementsInScreenRect(
            const Mat4& viewProjection, float viewportWidth,
            float viewportHeight, float minX, float minY, float maxX,
            float maxY, bool additive = false, bool fullyInside = false);
        /// Selects mesh sub-elements inside a screen-space circle of the
        /// current selection mode (touch by default, or fully-inside).
        bool SelectMeshSubElementsInScreenCircle(
            const Mat4& viewProjection, float viewportWidth,
            float viewportHeight, float centerX, float centerY, float radius,
            bool additive = false, bool fullyInside = false);
        /// Selects mesh sub-elements inside a screen-space lasso polygon of
        /// the current selection mode (touch by default, or fully-inside).
        bool SelectMeshSubElementsInScreenLasso(
            const Mat4& viewProjection, float viewportWidth,
            float viewportHeight, const std::vector<Vec2>& lassoPoints,
            bool additive = false, bool fullyInside = false);
        // ── Mesh cleanup (9.453) ──
        bool RemoveSelectedMeshDegenerateFaces();
        /// Removes interior faces (all edges used by >= 3 faces) from the
        /// selected mesh.
        bool RemoveSelectedMeshInteriorFaces();
        bool RemoveSelectedMeshDuplicateFaces();
        bool CleanupSelectedMesh(const MeshCleanupOptions& options);
        bool DecimateSelectedMesh(float cellSize);
        bool RemoveSmallSelectedMeshComponents(uint32 minVertices);
        bool KeepLargestSelectedMeshComponent();
        bool SeparateSelectedMeshLooseParts();
        bool SeparateSelectedMeshByMaterial();
        // Single source of truth: the persisted ViewportConfig
        // (9.323). The toolbar and ABI both read/write these fields, so
        // a saved layout round-trips the real editor state.
        void SetGizmoSnapEnabled(bool enabled) { m_Config.SnapEnabled = enabled; }
        bool GetGizmoSnapEnabled() const { return m_Config.SnapEnabled; }
        void SetGizmoSnapValue(float value) {
            if (!std::isfinite(value) || value <= 0.0f) return;
            m_Config.SnapValue = value;
        }
        float GetGizmoSnapValue() const { return m_Config.SnapValue; }

        /// Camera fly speed mirrors into the persisted config (and back).
        void SetCameraFlySpeed(float speed);
        float GetCameraFlySpeed() const { return m_Config.CameraFlySpeed; }
        /// Rotation snap in degrees for the rotate gizmo (9.308). Was
        /// hardcoded to 45; clamped to [1,180], non-finite rejected.
        void SetRotationSnapDegrees(float degrees) {
            if (!std::isfinite(degrees)) return;
            m_RotationSnapDegrees = (std::max)(1.0f, (std::min)(180.0f, degrees));
        }
        float GetRotationSnapDegrees() const { return m_RotationSnapDegrees; }

        /// 把 ABI 的 4 值 Gizmo 模式（Select/Translate/Rotate/Scale）映射到
        /// ViewportTool。**不能直接强转**：ViewportTool 多一个 Hand
        /// （Select=0,Hand=1,Translate=2,Rotate=3,Scale=4），强转会把
        /// Translate 变成 Hand、Scale 变成 Rotate，静默错位。
        /// 越界值退回 Select。
        static bool TryGizmoModeFromAbi(int32_t mode, ViewportTool& outTool);
        static int32_t GizmoModeToAbi(ViewportTool tool);

        void SetSelectionMode(SelectionMode mode) { m_SelectionMode = mode; }
        SelectionMode GetSelectionMode() const { return m_SelectionMode; }
        /// Maps the mainstream 1/2/3/4 shortcut to vertex/edge/face/object
        /// mode, clearing the sub-element selection on a real change.
        /// Returns false for other digits or when the mode did not change.
        bool ApplySelectionModeShortcut(int digit);
        /// Category filter applied to viewport picks (context-menu
        /// editable; the pick owner queries it, 9.301).
        SelectionMask& GetSelectionMask() { return m_SelMask; }
        const SelectionMask& GetSelectionMask() const { return m_SelMask; }
        void SetSnapMode(SnapMode mode);
        SnapMode GetSnapMode() const;

        void OnUpdate(float32 dt, bool isFocusedViewport = false);
        void OnImGui();
        void Cleanup();

        const std::string& GetName() const { return m_Config.Name; }
        EditorCamera& GetCamera();
        const EditorCamera& GetCamera() const;
        float32 GetWidth() const  { return (float32)m_Width; }
        float32 GetHeight() const { return (float32)m_Height; }
        bool    IsHovered() const { return m_Hovered; }
        bool    IsFocused() const { return m_Focused; }

        // ── 渲染注入器回调 (3-param: viewProj, camPos, isPicking) ──
        using SceneRenderCallback = std::function<void(const float* viewProj, const float* camPos, bool isPicking)>;
        void SetSceneRenderCallback(SceneRenderCallback cb) { m_SceneRenderCallback = std::move(cb); }
        // Optional legacy-editor debug submission hook. Invoked after scene + grid,
        // before FBO unbind. The callback owns the DebugDraw Begin/collect/End sequence.
        using DebugRenderCallback = std::function<void(const float* viewProj, const float* cameraPos)>;
        void SetDebugRenderCallback(DebugRenderCallback cb) { m_DebugRenderCallback = std::move(cb); }
        /// additive = Ctrl/Shift held at pick time (multi-select).
        using PickCallback = std::function<void(float, float, int32, bool)>;
        /// Rect pick (marquee): unique entity IDs inside the dragged
        /// rectangle; additive = Ctrl/Shift held at release.
        using MultiPickCallback =
            std::function<void(const std::vector<int32>&, bool)>;
        void SetPickCallback(PickCallback cb) { m_PickCallback = std::move(cb); }
        void SetMultiPickCallback(MultiPickCallback cb) { m_MultiPickCallback = std::move(cb); }

        /// Unique, valid entity IDs from an ID-attachment pixel block
        /// (drops <=0 and >65535, keeps first-seen order).
        static std::vector<int32> UniqueEntityIds(const int32* pixels, size_t count);
        using SceneCreateCallback = std::function<void(const std::string&)>;
        using SceneDeleteCallback = std::function<void()>;
        using SceneDuplicateCallback = std::function<void()>;
        using SceneJoinCallback = std::function<bool()>;
        using SceneIsolateCallback = std::function<void()>; // Ctrl+I local view
        using SceneHideCallback = std::function<void()>;    // H hide / Alt+H show all
        using SceneSelectionCallback = std::function<void()>; // select all/none/invert
        using SceneCopyPasteCallback = std::function<void()>; // Ctrl+C / Ctrl+V
        using ScenePasteAvailableCallback = std::function<bool()>;
        using DropAssetCallback = std::function<void(const std::string&, const float*)>;
        /// Drops @p physicalPath at viewport-local pixel (@p localX, @p localY)
        /// inside a @p viewportWidth x @p viewportHeight area: casts a camera
        /// ray to the y=0 ground plane (or along the ray at camera distance)
        /// and invokes the registered DropAssetCallback. Invalid coordinates,
        /// paths or missing camera/callback fail closed with false.
        bool DropAssetAtScreenPosition(const std::string& physicalPath,
                                       float localX, float localY,
                                       float viewportWidth,
                                       float viewportHeight);
        void SetSceneCreateCallback(SceneCreateCallback cb) { m_SceneCreateCallback = std::move(cb); }
        void SetSceneDeleteCallback(SceneDeleteCallback cb) { m_SceneDeleteCallback = std::move(cb); }
        void SetSceneDuplicateCallback(SceneDuplicateCallback cb) { m_SceneDuplicateCallback = std::move(cb); }
        void SetSceneJoinCallback(SceneJoinCallback cb) { m_SceneJoinCallback = std::move(cb); }
        /// True when the selected object owns a valid non-empty mesh and its
        /// local transform is not already the identity.
        bool CanApplySelectedMeshTransform() const;
        /// Bakes the selected object's local transform into its mesh
        /// vertices (positions, normals, tangents) and resets the transform
        /// to identity, keeping the world-space geometry unchanged.
        bool ApplySelectedMeshTransform();
        /// Resets the selected object's local translation/rotation/scale to
        /// identity (undoable).
        bool ResetSelectedObjectTransform();
        /// True when the active selected object owns a valid non-empty mesh.
        bool CanSetSelectedMeshOrigin() const;
        /// Moves the selected mesh's local origin to its bounds center while
        /// preserving world-space geometry; records transform + mesh undo.
        bool SetSelectedMeshOriginToGeometry();
        /// Moves the selected mesh's local origin to the 3D cursor while
        /// preserving world-space geometry; records transform + mesh undo.
        bool SetSelectedMeshOriginToCursor();
        /// True when at least two unique selected objects have valid meshes,
        /// the active object is among them, and non-active sources have no
        /// children (so deletion cannot discard hierarchy).
        bool CanJoinSelectedMeshObjects() const;
        /// Joins selected mesh objects into the active object via the host
        /// callback (absent/invalid selection returns false).
        bool JoinSelectedMeshObjects();
        void SetSceneIsolateCallback(SceneIsolateCallback cb) { m_SceneIsolateCallback = std::move(cb); }
        void SetSceneHideCallback(SceneHideCallback cb) { m_SceneHideCallback = std::move(cb); }
        void SetSceneUnhideCallback(SceneHideCallback cb) { m_SceneUnhideCallback = std::move(cb); }
        void SetSceneSelectAllCallback(SceneSelectionCallback cb) { m_SceneSelectAllCallback = std::move(cb); }
        void SetSceneSelectNoneCallback(SceneSelectionCallback cb) { m_SceneSelectNoneCallback = std::move(cb); }
        void SetSceneSelectInvertCallback(SceneSelectionCallback cb) { m_SceneSelectInvertCallback = std::move(cb); }
        void SetSceneCopyCallback(SceneCopyPasteCallback cb) { m_SceneCopyCallback = std::move(cb); }
        void SetScenePasteCallback(SceneCopyPasteCallback cb) { m_ScenePasteCallback = std::move(cb); }
        void SetScenePasteAvailableCallback(ScenePasteAvailableCallback cb) { m_ScenePasteAvailableCallback = std::move(cb); }
        void SetDropAssetCallback(DropAssetCallback cb) { m_DropAssetCallback = std::move(cb); }
        using ResizeCallback = std::function<void(int32, int32)>;
        void SetResizeCallback(ResizeCallback cb) { m_ResizeCallback = std::move(cb); }
        using LayerDrawCallback = std::function<void(EditorCamera*, float32)>;
        void SetLayerDrawCallback(LayerDrawCallback cb) { m_LayerDrawCallback = std::move(cb); }
        using SceneRefreshCallback = std::function<void()>;
        void SetSceneRefreshCallback(SceneRefreshCallback cb) { m_SceneRefreshCallback = std::move(cb); }

        void MarkDirty() { m_RenderDirty = true; }

        // ── Phase 7: FBO readback for Avalonia texture interop ──
        void EnableReadback(bool enable) { m_ReadbackEnabled = enable; }
        bool IsReadbackEnabled() const { return m_ReadbackEnabled; }
        /// 线程安全：拷贝最近一次 readback 的 RGBA 像素数据到 dst
        /// 返回拷贝的字节数；dst 为 nullptr 或 size 不足时返回所需字节数
        int32 CopyReadbackPixels(uint8* dst, int32 dstSize) const;
        int32 GetReadbackWidth() const { return m_ReadbackWidth; }
        int32 GetReadbackHeight() const { return m_ReadbackHeight; }

    private:
        void InitMRTFramebuffer();
        void Render3DScene();
        void HandleMousePicking(int localX, int localY);
        void HandleMeasurePicking(int localX, int localY);
        void HandleRectPicking(const ImVec2& a, const ImVec2& b);
        void HandleViewportContextMenu();
        void DrawGizmos();
        void DrawOverlay();
        void DrawViewportStats();
        void FocusOnSelected();
        std::vector<GameObject*> SelectedRootObjects() const;
        bool ApplyAlignmentUpdates(const std::vector<AlignmentUpdate>& updates);

        ViewportConfig m_Config;
        ViewportTool m_CurrentTool = ViewportTool::Select;

        uint32 m_Width = 0, m_Height = 0;
        bool m_Hovered = false, m_Focused = false;
        ImVec2 m_ViewportBounds[2];

        IRenderContext*   m_RenderContext = nullptr;
        IGraphicsFactory* m_Factory = nullptr;
        GladGLContext*    m_GL = nullptr;

        // * MRT FBO (RAII)
        uint32 m_FBO_ID = 0, m_ColorTexture = 0, m_IdTexture = 0, m_DepthBuffer = 0;
        bool m_NeedsFBOUpdate = false;

        // ── * Dirty Rendering（按需重绘：仅 Camera/Scene 变化时渲染） ──
        bool m_RenderDirty = true;

        // ── * FBO Resize 防抖 (100ms) ──
        float m_ResizeTimer = 0.0f;
        uint32 m_PendingWidth = 0, m_PendingHeight = 0;

        // ── 分辨率缩放（全屏时降低内部渲染分辨率提升性能） ──
        float m_ResolutionScale = 1.0f;
        uint32 m_DisplayWidth = 0, m_DisplayHeight = 0;  // 实际显示尺寸
        uint32 m_RenderWidth = 0, m_RenderHeight = 0;     // FBO 渲染尺寸

        std::unique_ptr<EditorCamera> m_Camera;
        EditorOverlay                m_Overlay;
        std::weak_ptr<GameObject>    m_SelectedObject; // primary (gizmo/inspector)
        SelectionList               m_Selection;

        ResizeCallback      m_ResizeCallback;
        SceneRenderCallback m_SceneRenderCallback;
        DebugRenderCallback m_DebugRenderCallback;
        PickCallback        m_PickCallback;
        MultiPickCallback   m_MultiPickCallback;
        ImVec2              m_LeftPressPos{0.0f, 0.0f};
        bool                m_LeftPressInViewport = false;
        SceneCreateCallback m_SceneCreateCallback;
        SceneDeleteCallback m_SceneDeleteCallback;
        SceneDuplicateCallback m_SceneDuplicateCallback;
        SceneIsolateCallback m_SceneIsolateCallback;
        SceneHideCallback    m_SceneHideCallback;
        SceneHideCallback    m_SceneUnhideCallback;
        SceneSelectionCallback m_SceneSelectAllCallback;
        SceneSelectionCallback m_SceneSelectNoneCallback;
        SceneSelectionCallback m_SceneSelectInvertCallback;
        SceneCopyPasteCallback m_SceneCopyCallback;
        SceneCopyPasteCallback m_ScenePasteCallback;
        ScenePasteAvailableCallback m_ScenePasteAvailableCallback;
        DropAssetCallback   m_DropAssetCallback;
        LayerDrawCallback   m_LayerDrawCallback;
        SceneRefreshCallback m_SceneRefreshCallback;

        SelectionMode m_SelectionMode = SelectionMode::Object;
        SelectionMask m_SelMask;
        SubElementHit m_SubSelection;
        std::vector<SubElementHit> m_SubElementSelection;
        PivotMode m_PivotMode = PivotMode::Median;
        Vec3 m_CursorPosition = {0.0f, 0.0f, 0.0f};
        Vec2 m_LastViewportMouseNdc = {0.0f, 0.0f};
        SceneBoundsCallback m_SceneBoundsCallback;

        // Gizmo drag undo capture (9.276): pre-drag transforms of the
        // selection, pushed as one TransformChangeCommand on release.
        struct GizmoDragSnapshot {
            uint64 objectID = 0;
            Vec3 position;
            Vec3 rotation;
            Vec3 scale;
        };
        bool m_GizmoWasUsing = false;
        std::vector<GizmoDragSnapshot> m_GizmoDragStart;
        float m_RotationSnapDegrees = 45.0f;

        // 9.334: object-mode proportional editing state + drag targets.
        bool m_ProportionalEditingEnabled = false;
        bool m_ProportionalConnectedOnly = false;
        float m_ProportionalRadius = 1.0f;
        ProportionalFalloff m_ProportionalFalloff = ProportionalFalloff::Smooth;
        SceneObjectsProvider m_SceneObjectsProvider;
        struct ProportionalDragTarget {
            std::weak_ptr<GameObject> object;
            float weight = 0.0f;
        };
        std::vector<ProportionalDragTarget> m_GizmoProportionalTargets;
        Vec3 m_GizmoProportionalPivot = {0.0f, 0.0f, 0.0f};

        // 9.335: native ruler/measurement session state + surface pick callback.
        MeasurementState m_Measurement;
        /// Per-object modifier stacks (entity id -> ordered modifiers),
        /// applied on demand from the viewport menu (9.388).
        std::unordered_map<uint64, MeshModifierStack> m_ModifierStacks;
        MeasurePointCallback m_MeasurePointCallback;

        // 9.344: selected-mesh asset writeback host hook.
        SaveMeshAssetCallback m_SaveMeshAssetCallback;
        // 9.484: separated-face object creation host hook.
        SeparateMeshCallback m_SeparateMeshCallback;
        // 9.487: separated-loose-parts object creation host hook.
        SeparateLoosePartsCallback m_SeparateLoosePartsCallback;
        // 9.488: join selected mesh objects host hook.
        SceneJoinCallback m_SceneJoinCallback;

        // 9.336: sub-element translate drag (single undo snapshot on release).
        bool m_SubElementWasUsing = false;
        MeshGeometryData m_SubElementDragBefore;
        uint64 m_SubElementDragBeforeHash = 0;
        bool SetSelectedMeshOriginToLocalPoint(const Vec3& localOrigin);
        bool ApplyMeshEdit(const std::function<bool(class Mesh&)>& op,
                           bool clearSubSelection);
        // 9.502: active lasso drag state (Shift+Alt drag in edit mode).
        bool m_LassoDragging = false;
        std::vector<Vec2> m_LassoPoints;
        std::vector<SubElementHit> ActiveSubElements() const;
        std::vector<uint32> SelectedVertexIndices(const class Mesh& mesh) const;
        bool TryGetSubElementSelectionCenter(GameObject& object,
                                             Vec3& outCenter) const;

        // ── Phase 7: FBO readback ──
        bool m_ReadbackEnabled = false;
        std::vector<uint8> m_ReadbackPixels;
        mutable std::mutex m_ReadbackMutex;
        int32 m_ReadbackWidth = 0;
        int32 m_ReadbackHeight = 0;
    };

} // namespace Engine
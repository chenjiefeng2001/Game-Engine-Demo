# UI-VP-A - Professional Viewport Contract

**Status**: FROZEN
**Based on**: UI-VP0 accepted audit
**Baseline**: P8 CLOSED; UI-R CLOSED; UI-HR3 PARTIAL; ABI v1.21 / 75 ops
**This document freezes decisions only. Production implementation is separately authorized.**

## 1. Ownership and rendering

- Production Viewport continues to use P4-B Renderer paths.
- GL commands execute only on the EngineHost runtime thread.
- Avalonia UI never owns or directly calls GL.
- Direct and RenderGraph must produce functionally consistent viewport and picking
  results.
- Scene Composition remains the sole Scene authority; ViewportState stores no
  duplicate Scene entity data.
- ABI changes, if needed, are append-only and preserve 0-69 and v1.21 / 75 ops.
- Scene v2 compatibility is preserved; destructive Scene format changes require
  separate approval.

## 2. 3D picking

Frozen strategy: **CPU broadphase + GPU Object-ID narrowphase**.

- CPU broadphase uses world-space entity bounds/BVH to select candidates for the
  ray or marquee.
- GPU narrowphase uses a Renderer-owned Object-ID pass with real depth/visibility.
- GPU writes temporary 32-bit pick tokens, not 64-bit Scene Entity IDs.
- The current-frame token table maps tokens back to stable Scene Entity IDs.
- Readback is asynchronous; results carry frame sequence and Scene identity
  validation. Stale results are discarded.
- Marquee first version uses CPU region broadphase and GPU ID region readback,
  with visible-pixel semantics.
- The existing 2D Sprite pick pass is not a substitute for 3D picking.
- Gizmo handles have priority over entity picking and must not accidentally
  submit entity picks.
- No Through Selection, Pick Cycling, vertex/edge/face, marquee occlusion cycling
  in the first version.

Selection input:

- LMB: single select.
- Ctrl+LMB: add/remove.
- Shift+LMB: visible-order range per shared HR3 Selection API.
- Empty click clears selection.
- Ctrl+A and Escape route to the shared Selection API.
- Pick results use stable Scene Entity IDs.

## 3. Shared Selection API dependency

VP3 requires the HR3 SelectionService interface to be stable before use; HR3
does not need to be fully UIA-closed.

Frozen interface semantics:

- Selected Scene Entity IDs set.
- Primary Selected Entity ID.
- Selection Anchor ID.
- Single, Toggle, Range, Select All, Clear.
- Filter/delete reconciliation.
- Selection change notification.
- Focused Entity ID is separate from Primary/Anchor.
- Hierarchy and Viewport share one SelectionService; no second selection model.

VP1/VP2 may proceed in parallel with HR3. VP7 performs final Hierarchy/Inspector/
Viewport/Prefab integration. HR3 remains PARTIAL until its own closure.

## 4. View modes and overlays

First version supports real **Lit** only.

- No clickable Unlit/Wireframe/Shaded-Wireframe placeholder.
- Legacy ImGui ViewMode is not production evidence.
- Editor overlays may be toggled independently:
  Grid, Origin/Axis, Selection Outline, Transform Gizmo, Camera/other DebugDraw.
- Game View hides editor overlays without mutating Scene entities or runtime
  resources.
- Future View Mode additions require Renderer implementation, Direct/RenderGraph
  parity and pixel evidence.

## 5. Multi-selection transform

Frozen Pivot/Center behavior, default **Center**:

| Mode | Aggregate pivot | Local orientation |
|---|---|---|
| Pivot | Primary Entity world-space transform origin | Primary Entity world rotation |
| Center | Union world bounds center of all valid selected entities | Primary Entity world rotation |
| Center fallback | Center of selected entity world positions | Primary Entity world rotation |

- Translate applies one world-space delta to the top-level selected group.
- Rotate/Scale operate around the aggregate pivot while preserving relative
  member transforms.
- Local uses Primary Entity rotation; World uses world coordinate axes.
- Descendants already covered by a selected ancestor are excluded.
- One drag = one Snapshot Transaction; Escape cancels; Undo/Redo restores the
  complete group operation.
- No per-entity independent pivot, multi-pivot editing or arbitrary custom pivot
  in the first version.

## 6. Grid and snapping

First version: world-aligned Grid and basic snapping.

- Grid visible, size, opacity, major/minor lines, origin and X/Y/Z axes.
- Adaptive grid density follows camera zoom.
- Translate Snap in world units.
- Rotate Snap in degrees.
- Scale Snap in ratio/increment.
- Each snap type has independent enable state and current value UI.
- World/Local and Pivot/Center are visible in the viewport toolbar.
- Surface/Vertex snapping is deferred until reliable geometry/normal queries
  exist.
- Toolbar shows only real capabilities; compact mode uses overflow.

## 7. Camera and viewport state

Native EditorCamera remains authoritative for pose/projection. Viewport UI may
manage preferences but not a competing camera pose.

Persistent ViewportState:

- Camera pose, projection, FOV/ortho size, near/far, navigation speed.
- Tool mode, coordinate space, pivot mode.
- Grid/snap settings.
- View mode (Lit), overlay flags.
- Orientation and toolbar/overlay layout.

Non-persistent ViewportInteractionState:

- Mouse capture, active drag, gizmo handle.
- Pending pick token/frame.
- Marquee rectangle and transient navigation input.

Camera responsibilities:

- Perspective/Orthographic.
- Orbit, Pan, Dolly/Zoom, Free Look.
- Frame Selected/All with finite fallback for empty selection.
- Orientation gizmo/axis views.
- Focus pivot.

## 8. Viewport toolbar and layout

Toolbar groups:

1. Select/Translate/Rotate/Scale.
2. World/Local; Pivot/Center.
3. Grid/Snap.
4. Camera/Projection.
5. Lit-only view mode.
6. Editor overlay/show flags.
7. Performance/options.

Compact Viewport moves lower-priority tools into Overflow. UI-R Wide/Standard/
Compact constraints remain unchanged.

## 9. Phase dependency and acceptance

| Phase | Dependency |
|---|---|
| VP1 Architecture/State | VP-A frozen |
| VP2 Camera Navigation | may run with HR3 |
| HR3 Shared Selection API | required before VP3 |
| VP3 Picking/Selection | Shared Selection API |
| VP4 Transform Gizmo | single-object first; multi per Section 5 |
| VP5 Grid/Snap | VP4 state model |
| VP6 Display/Overlay | Lit + real overlays only |
| VP7 Editor Integration | HR3/HR7 interfaces |
| VP8 Performance/Persistence | after interaction stabilizes |
| VP9 Integrated Closure | all prior gates |

Required evidence:

- Camera/Frame Selected math tests.
- Picking: correct Scene Entity ID, Direct/RenderGraph consistency, no
  synchronous UI readback.
- Gizmo single/multi + World/Local + Undo/Redo/Cancel.
- Snap final transform values, not just toggle state.
- UIA Debug/Release for navigation, picking, marquee, gizmo, grid/snap and sync.
- UI-R multi-resolution compatibility.
- Pixels for Lit, Grid, Selection Outline, Gizmo and multi-selection.
- Save/restart ViewportState validation.

## 10. Explicit out of scope

Nested Prefab, Prefab Variant, 3D picking through/cycling, vertex/edge/face
selection, surface/vertex snap, advanced PBR debug modes, multi-viewport,
camera pilot, Vulkan/D3D12 production viewport, multiplayer scene merge and
advanced post/cinematic cameras are out of the first UI-VP scope.

**UI-VP-A: FROZEN**

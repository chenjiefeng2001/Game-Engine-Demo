# UI-VP0 - Viewport Architecture Audit

**Status**: CLOSED / VERIFIED
**Type**: read-only audit
**Baseline**: P8 CLOSED; UI-R CLOSED; UI-HR PARTIAL; ABI v1.21 / 75 ops

## 1. Renderer / presentation path

- Production 3D path: `Application::RenderProduction3DFrame`.
- 3D camera: `m_Production3DCamera`, external input mode enabled in
  `Application.cpp`.
- Runtime thread performs GL work through `EngineHost::PumpOneFrame` /
  `RuntimeLoop`.
- Presentation target feeds an Avalonia `Image`; UI thread must not own GL.
- Direct / RenderGraph path selector exists; viewport resize currently requests
  a presentation size via UI surface.
- DebugDraw exists for editor overlays (AXIS in current production frame).
- Sprite `ProductionPick` already has a separate ID/color pick pass and entity-ID
  shader path. It is **2D sprite pick**, not 3D mesh object picking.

## 2. EditorCamera

Available:

- perspective/orthographic projection type;
- view/projection matrices, FOV/perspective projection rebuild on viewport size;
- focus point, distance, yaw/pitch, screen-to-ray;
- snap mode/grid size and snap math;
- fly speed and external input state;
- native camera remains the authoritative camera.

Missing/needs decision:

- Frame Selected/Frame All camera API;
- camera state persistence;
- orthographic size/near/far UI policy;
- view orientation gizmo;
- authoritative camera input state separation from UI state.

## 3. Selection / 3D picking

- HR3 SelectionService exists at model level, but HR3 UI/UIA is still PARTIAL.
- Viewport currently uses a 2D canonical pick path returning one entity index.
- 3D camera already exposes `ScreenToRay`, but no 3D mesh raycast or GPU object
  ID pass for production 3D meshes exists.
- No marquee selection, multi-selection highlight, selection outline or
  occlusion/selection-through policy.
- AABB-only picking is insufficient for the requested professional contract.

## 4. Gizmo and transforms

- Translate/Rotate/Scale gizmo exists as Avalonia overlay with projection math,
  drag lifecycle, snapshot transaction, undo/redo, cancel.
- Current gizmo is single-selection oriented; multi-selection aggregate pivot
  and per-entity/local/world handling are not implemented.
- Pivot/Center modes, plane/screen handles, universal gizmo and snapping
  presentation are incomplete.

## 5. Display / overlays / toolbar

- A legacy ImGui `ViewMode` system exists, but production 3D Direct/RenderGraph
  paths do not currently prove Lit/Unlit/Wireframe/Shaded-wireframe parity.
- No professional Avalonia viewport toolbar, orientation gizmo, overflow menu,
  show-flags model or selection outline overlay.
- Grid toggle exists, but full adaptive grid, axis/origin and snapping UI are not
  verified.
- Editor-only Game View / immersive modes do not exist.

## 6. Responsive / DPI

- UI-R provides Wide/Standard/Compact shell, limits and persistence.
- Viewport resize has a surface-size authority and Uniform fallback, but
  DPI 125/150/200%, ultra-wide and toolbar overflow are not verified.
- Pointer mapping uses displayed geometry; any future stretch/letterbox policy
  must keep geometry and picking consistent.

## 7. Blocking branch decisions

VP0 is complete, but VP-A cannot be frozen safely until these choices are made:

1. **3D picking strategy**: GPU object-ID pass for production meshes, CPU
   triangle raycast, or hybrid GPU broadphase + CPU narrowphase. The existing
   sprite ID pass proves some capability, but no 3D object-ID path exists.
2. **Selection dependency**: HR3 Selection UI/Shared API must be closed before
   VP3/VP7; Viewport must not create a second selection authority.
3. **View modes**: true production wireframe/unlit must be implemented or
   explicitly excluded from the first UI-VP scope; legacy ImGui modes cannot be
   reused as proof.
4. **Multi-selection transform**: aggregate pivot/space policy must be frozen.
5. **Grid/snap UI**: existing camera snap math is insufficient evidence for a
   visible, adaptive grid and toolbar controls.

No UI-VP production code was changed in VP0. P8/UI-R/UI-HR histories are not
reopened.

**UI-VP0: CLOSED / VERIFIED**

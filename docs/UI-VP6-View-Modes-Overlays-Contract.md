# UI-VP6 — View Modes / Display / Editor Overlays

**Status**: CLOSED / PASS — VP7 READY
**Date**: 2026-11-17
**ABI**: v1.25 / 78 ops

## Frozen decisions

- **View mode**: production **Lit** only. Unlit, Wireframe and Shaded-Wireframe
  remain unavailable; no placeholder controls are exposed. Future modes require
  a real renderer implementation, Direct/RenderGraph parity and pixel evidence.
- **Overlay independence**: every exposed editor overlay has its own state:
  - World Grid;
  - Origin axes;
  - Selection / hover;
  - Transform gizmo;
  - Camera/orientation gizmo;
  - Mesh bounds;
  - Colliders.
- **Native overlay ownership**:
  - grid stays on the existing `SET_VIEWPORT_GRID` op;
  - origin, mesh bounds and colliders use the additive
    `SET_VIEWPORT_OVERLAYS = 77` op (bit0 origin, bit1 mesh bounds, bit2
    colliders), ABI **v1.25 / 78 ops**;
  - selection/hover remains driven by the existing selection-highlight path;
  - transform and orientation camera gizmos remain managed overlay controls.
- **Bounds overlay**: all visible mesh world AABBs, depth-tested through the
  production DebugDraw path. The first version is all-mesh, not selected-only.
- **Collider overlay**: real `ColliderComponent` declarative data (Circle/Box)
  drawn from entity world transforms in the 2D XY plane. No fake collision
  geometry is invented when no component exists.
- **Physics debug overlay**: not exposed because the production EngineHost has no
  active production physics runtime in this scope. Per the capability-driven
  rule, no placeholder button is shown.
- **Game View**:
  - hides grid, native origin/bounds/collider overlays, selection/hover,
    transform and camera gizmos, marquee and viewport editor toolbar;
  - does not mutate Scene data or the shared selection set;
  - restores the previous editor overlay state on exit;
  - keeps the Lit viewport and camera navigation available.
- **Toolbar / capability-driven UI**: only implemented overlay toggles are
  exposed. A viewport `Overlays` flyout provides compact-overflow access, and
  the Viewport tab exposes the same settings for standard layouts.
- No Unlit/Wireframe placeholder, no fake overlay button, no scene-format or
  packet-layout change.

## Evidence

- Full VP6 focused suite: **31/31 PASS Debug and Release**
  (23 math + 8 real-editor UIA).
- VP6 real-editor case: overlay pixel changes for mesh bounds and colliders,
  RenderGraph collider overlay, transform/camera gizmo hide/restore,
  Game View pixel/toolbar/gizmo hide/restore, selection retention, compact
  overlay access, and Lit-only/no-fake-control assertions.
- Existing focused regression: 27/27 PASS Debug and Release.
- Native `test_bridge` Debug and Release PASS; `test_pick_transport` and
  `test_viewport_resize` Debug PASS.
- Editor builds: 0 errors Debug and Release.

## Boundaries

- Bounds are mesh AABBs (not CPU collider/triangle bounds); all meshes are shown.
- Collider overlay is declarative 2D component geometry on the XY plane.
- Physics debug is deferred until a production physics runtime is owned by the
  EngineHost.
- DPI matrix, persistence of overlay settings and advanced overlays remain VP8.

**UI-VP6 CLOSED — COMPLETE. VP7 READY.**

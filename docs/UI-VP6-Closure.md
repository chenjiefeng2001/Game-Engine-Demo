# UI-VP6 — View Modes / Display / Overlays Closure

**Status**: CLOSED / PASS — ACCEPTED
**Date**: 2026-11-17
**ABI**: v1.25 / 78 ops

## Delivered

- Production Lit viewport confirmed; no Unlit/Wireframe placeholder buttons.
- Independent editor overlay states:
  - World Grid;
  - Origin axes;
  - Selection/Hover;
  - Transform Gizmo;
  - Camera/orientation Gizmo;
  - Mesh Bounds;
  - Colliders.
- Native production overlays:
  - additive `SET_VIEWPORT_OVERLAYS = 77` (origin/bounds/colliders);
  - depth-tested DebugDraw path shared by Direct and RenderGraph;
  - mesh world AABB wire bounds;
  - real ColliderComponent Circle/Box data.
- Game View:
  - removes grid, native editor overlays, selection/hover, transform/camera
    gizmos, marquee and viewport toolbar;
  - retains the shared selection set and Scene data;
  - restores prior overlay state on exit.
- Overlay controls:
  - viewport Overlays flyout for compact overflow;
  - Viewport tab checkboxes for standard layouts;
  - top-toolbar Game View and Camera Gizmo controls.
- ABI remains additive: v1.25 / 78 ops, no new exports, status codes or packet
  layouts.

## Evidence

| Test | Result |
|---|---|
| VP6/VP5/VP4 focused suite (`ViewportGizmoMathTests` + `ViewportGizmoUITests`) | 31/31 PASS Debug and Release |
| Math tests | 23/23 PASS |
| Editor UIA | 8/8 PASS |
| Existing focused regression | 27/27 PASS Debug and Release |
| Native `test_bridge` | PASS Debug and Release |
| Native `test_pick_transport` / `test_viewport_resize` | PASS Debug |

VP6 real-editor UIA `Overlays_and_game_view_hide_real_editor_layers` verifies:

- mesh-bounds and collider overlays produce distinct rendered pixels;
- RenderGraph also renders the collider overlay;
- transform gizmo overlay hides/restores;
- camera/orientation gizmo hides/restores;
- Game View hides gizmo, toolbar and native overlays (pixel count drops) and
  restores them; selection remains at 1;
- the Viewport tab reports `View Mode: Lit (production)`;
- no Unlit/Wireframe button exists;
- compact layout keeps the overlay overflow entry usable.

## Boundaries / known issue

- Physics debug overlay is not exposed until a production EngineHost physics
  runtime exists; the UI does not fake capability.
- Bounds are all-mesh world AABBs; collider overlays use declarative 2D
  component data.
- Overlay persistence, DPI matrix and advanced view modes remain future scope.
- B6 `MeshGuidValue` timeout remains an independent known issue.

`UI-VP6 — CLOSED — COMPLETE — PRODUCTION OVERLAY & GAME VIEW WORKFLOW DELIVERED`

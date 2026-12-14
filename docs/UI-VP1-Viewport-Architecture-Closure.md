# UI-VP1 - Viewport Architecture & State Model

**Status**: CLOSED - COMPLETE (VP1-A/B/C/D CLOSED; VP1-E PASS; production viewport architecture and runtime integration verified)
**Baseline**: VP-A FROZEN; ABI v1.22 / 75 ops

## Delivered

`editor_avalonia/Viewport/ViewportState.cs`:

- `ViewportState`: tool, coordinate space, pivot mode, camera projection/focus/
  yaw/pitch/distance/FOV/ortho/clip, grid/snap display, navigation speed.
- `ViewportInteractionState`: mouse capture, navigation/gizmo/marquee/pick
  transient state with `ClearTransient()`.
- `ViewportCapabilities`: capability-driven toolbar baseline. Lit/Perspective/
  Orthographic/Orbit-Pan-Dolly enabled; 3D picking, marquee, multi-transform,
  grid/snap/outline/game view not enabled until implemented.
- `ViewportInputRouter`: explicit priority UI control > Gizmo > Scene Picking >
  Camera Navigation.
- `ViewportStateValidator`: finite camera/navigation/grid values and near/far
  consistency.
- Persistent state is separate from transient interaction state.

## Tests

`ViewportStateTests` Debug 3/3 PASS:
- defaults and transient clearing;
- invalid camera/grid rejection;
- input priority ordering.

## Integrated this pass
- `MainViewModel.Viewport` now owns Tool, CoordinateSpace, Grid Visible,
  Translate Snap, Camera Projection and Gizmo state; old duplicate backing
  fields removed.
- Gizmo drag lifecycle updates `ViewportInteractionState` and clears it on
  commit/cancel.
- `ViewportProjection` now reads/writes `ViewportState.Camera` but Native
  EngineHost projection sync is still LegacyOnly.
- Managed Debug/Release builds pass and ViewportStateTests remain 3/3 Debug.

## Integrated in VP1-E

- Production frame callback syncs the published native camera snapshot into
  `MainViewModel.Viewport.Camera`; managed projection changes submit through the
  Camera ABI rather than the legacy-only path.
- Native Camera SET/GET, navigation revision, Resize/Recreate, Pick lease and
  surface retirement are covered by Debug and Release integration tests.
- Direct/RenderGraph surface retirement and Debug Editor one-shot failure
  recovery are accepted in `docs/UI-VP1-E-Final-Integration-Acceptance.md`.

## Remaining beyond VP1

- VP2 mouse-driven navigation interaction acceptance.
- VP3 production 3D Object-ID picking / HR3 Shared Selection API.
- VP4 multi-transform, VP5 grid/snap, VP6 overlays, VP7 UI integration,
  VP8 performance/persistence, VP9 integrated closure.
- PICK-01 remains `NO_HIT / entity_id=0` and belongs to VP3.

## Final VP1 acceptance (2026-11-15)

- Native Camera Snapshot ABI, Runtime pending/apply, published snapshot and
  revision behavior are accepted.
- Managed Camera synchronization runs in the production frame callback; projection
  uses the Camera ABI instead of the legacy-only path.
- Direct and RenderGraph surface lifecycle, Pick lease, Closing/Destroyed and
  Release isolation are accepted.
- Debug and Release integration baselines:
  `test_bridge` 174/174, `test_viewport_resize` 17/17 Debug / 15/15 Release,
  `test_renderer` 24/24, managed Release viewport 6/6.
- PICK-01 (`NO_HIT / entity_id=0`) remains VP3 scope and is not marked fixed.

**UI-VP1: CLOSED - COMPLETE. VP2 READY. VP3 BLOCKED on HR3/Object-ID.**
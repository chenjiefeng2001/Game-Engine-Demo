# UI-VP5 — World Grid / Snapping

**Status**: CLOSED / PASS — VP6 READY
**Date**: 2026-11-17
**ABI**: v1.24 / 77 ops (VP5 adds one additive Dispatch op)

## Frozen decisions

- The world grid is a production-renderer feature on the XZ plane (`y = 0`),
  rendered through the existing depth-tested DebugDraw pass into the
  presentation FBO. Direct and RenderGraph therefore share the same grid
  rendering path.
- Grid state is owned by `ViewportState.GridSnap` and mirrored to native through
  the additive Dispatch op `SET_VIEWPORT_GRID = 76`:
  `floatArg = [visible, baseCellSize, opacity]`.
  - Native defaults grid off until a managed project-open publishes the
    viewport state.
  - Base cell size is clamped to `[0.01, 1000]`; opacity to `[0,1]`.
- Adaptive spacing:
  - `target = max(baseCellSize, cameraDistance * 0.08)`;
  - effective cell starts at the base size and doubles until it reaches the
    target; user grid size is never divided below its configured value.
  - Every 8th grid line is a major line; minor/major colors differ.
  - World X and Z origin lines are colored and drawn across the visible grid
    extent; the existing origin axis remains the Y reference.
- Grid controls:
  - toolbar `ViewportGridToggle` (persistent `IsChecked`);
  - Viewport tab: show/hide, base cell size and opacity.
- Snapping is managed-side and reuses the VP4 transform context:
  - Translate snap quantizes the aggregate pivot's final world coordinate
    along the active axis, both axes for plane handles, and all three axes for
    the screen-center handle.
  - Rotate snap quantizes the drag angle to the configured degree step.
  - Scale snap quantizes the scale factor to the configured ratio step.
  - Translate/Rotate/Scale enables and steps are independent.
  - Snapping is applied before the one native Snapshot Transaction, so Undo/
    Redo and Escape keep their existing semantics.
- Grid and snap settings are session UI state in this version; persistence is
  VP8 scope.
- No surface/vertex snapping, no volume grid, no hardware-DPI matrix changes.

## ABI

`ENGINE_HOST_ABI_VERSION` moves from v1.23 to **v1.24**; op `76`
`ENGINE_HOST_OP_SET_VIEWPORT_GRID` is appended and `ENGINE_HOST_OP_COUNT`
moves from 76 to **77**. No exports, status codes, packet layouts, or
`RuntimeResult` change.

**UI-VP5 CLOSED — COMPLETE.**

# UI-VP5 — World Grid / Snapping Closure

**Status**: CLOSED / PASS — ACCEPTED
**Date**: 2026-11-17
**ABI**: v1.24 / 77 ops

## Delivered

- Production depth-tested world grid on the XZ plane:
  - adaptive power-of-two cell spacing driven by camera distance;
  - configured base cell size never subdivided;
  - minor/major line hierarchy and opacity;
  - colored world X/Z origin lines and the existing origin axis.
- Direct and RenderGraph both use the same DebugDraw grid pass in
  `Application::RenderProduction3DFrame`; no second renderer path.
- Additive ABI op `SET_VIEWPORT_GRID = 76` (visible, base cell, opacity).
- Toolbar grid toggle and independent Translate/Rotate/Scale snap toggles.
- Viewport tab settings for grid visibility, cell size, opacity, and all three
  snap enable/step values.
- Managed snap:
  - final translation values snapped on the active world axis/plane;
  - rotation degrees snapped to step;
  - scale factor snapped to ratio step;
  - multi-selection snaps the aggregate pivot and keeps group spacing;
  - snap remains inside one native transaction; Undo/Redo/Escape unchanged.

## Evidence

### Managed focused suite

| Run | Result |
|---|---|
| `ViewportGizmoMathTests` (23) | PASS Debug and Release |
| VP5 real-editor UIA (3) | PASS Debug and Release |
| VP4 real-editor UIA (4) | PASS Debug and Release |
| Combined gizmo + grid/snap focused suite (30) | 30/30 PASS Debug and Release |
| Existing focused regression (27) | 27/27 PASS Debug and Release |
| Editor build Debug / Release | 0 errors |

VP5 UIA cases:

1. `Grid_toggle_size_opacity_and_renderer_paths`
   - grid-on pixels exceed grid-off pixels; grid returns when re-enabled;
   - setting base cell size to 2 reduces rendered grid pixels;
   - opacity/cell values persist through UI;
   - RenderGraph path still produces grid pixels.
2. `Snap_translate_rotate_scale_undo_and_redo`
   - translate step 0.5 lands PosX exactly at 2.5; Undo -> 2.0; Redo -> 2.5;
   - rotate step 15 quantizes RotX to a 15° multiple;
   - scale step 0.5 quantizes a 100 px drag to ScaleX 2.0; Undo -> 1.0.
3. `Multi_selection_translate_snap_keeps_group_spacing`
   - both selected members land on 0.5 increments;
   - one Undo restores both original positions.

Math evidence includes `SnapHelpersQuantizeWorldValuesAndFactors` covering
axis/plane/world translation, degrees and scale-factor snapping.

### Native

- `test_bridge` Debug and Release PASS.
- `test_pick_transport` and `test_viewport_resize` Debug PASS.
- Native grid defaults off before managed project-open, keeping the pick
  transport pixel heuristic independent of grid overlay colors.
- ABI layout tests updated to v1.24 / op 77; no packet/export changes.

## Boundaries / known issue

- Grid is a flat XZ plane only; no surface/vertex snap, volume grid or
  adaptive axis labels.
- Grid/snap UI values are not persisted across cold restart (VP8).
- Hardware DPI matrix remains VP8.
- B6 `MeshGuidValue` timeout remains an independent known issue.

`UI-VP5 — CLOSED — COMPLETE — WORLD GRID AND SNAPPING DELIVERED`

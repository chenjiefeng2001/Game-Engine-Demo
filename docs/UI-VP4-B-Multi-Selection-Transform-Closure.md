# UI-VP4-B — Multi-selection Transform

**Status**: CLOSED / PASS
**Date**: 2026-11-17

## Delivered

- Group resolution:
  - targets are the shared selection's stable Scene Entity IDs;
  - `ViewportGizmoMath.TopLevelSelection` excludes any entity covered by a
    selected ancestor, with cycle/depth protection;
- Pivot modes:
  - `Center` (default) uses the average world position of the top-level group;
  - `Pivot` uses the primary selected entity's world origin;
  - toolbar Center/Pivot toggle (`GizmoPivotToggle`) updates the overlay origin.
- Group Translate:
  - one world-space delta is converted into each member's parent space;
- Group Rotate:
  - every member rotates around the aggregate pivot; positions and world
    rotations are composed, then converted back to local TRS;
- Group Scale:
  - each member's primary-axis local scale component is multiplied;
  - member offsets are spread along the primary local axis by the same factor;
  - no shear is introduced.
- All members are previewed inside the same native Snapshot Transaction; one
  Undo restores the complete group operation.

## Evidence

- `ViewportGizmoMathTests` 14/14 PASS (Debug and Release), including:
  - top-level ancestor filtering;
  - Center/Pivot pivot selection;
  - group rotation around an off-pivot member;
  - group scale position spread and local component scaling.
- Real editor UIA: `Gizmo_multi_selection_center_pivot_group_translate_and_undo`
  PASS (Debug and Release):
  - two real stable Scene Entity IDs selected through Hierarchy UIA;
  - badge count 2;
  - Center and Pivot overlay origins differ;
  - group translate changes both members' PosX;
  - one Undo restores both members to their original positions.
- Focused managed regression matrix: 27/27 PASS (Debug and Release).
- Total VP4 focused run: 16/16 PASS in Debug and Release
  (14 math + 2 real-editor UIA).

## Boundaries

- Center uses world positions as the fallback; mesh world bounds are not yet
  propagated to the managed selection layer.
- Scale uses the primary local axis for position spread and each member's
  same-index local scale component; rotated members are not sheared.
- No local-space member axes for scale; no per-member pivots.
- No snapping (VP5) and no gizmo visual polish (VP4-C).
- No ABI change.

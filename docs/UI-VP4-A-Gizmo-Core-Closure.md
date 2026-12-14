# UI-VP4-A — Single-object Gizmo Core

**Status**: CLOSED / PASS
**Date**: 2026-11-17

## Delivered

- Stable Scene Entity ID path:
  - the gizmo resolves the primary selected Scene Entity ID, never
    `SelectedEntityIndex`;
  - preview transforms use `GetEntityTransformById` /
    `SetEntityTransformById`.
- World/Local axes:
  - World uses the world basis; Local uses the primary entity's composed world
    rotation;
  - Translate and Rotate consume the selected space;
  - Scale always uses local axes (world non-uniform scale would require shear).
- Screen-space handles:
  - axes are projected from the production `GET_EDITOR_VIEW_PROJECTION` matrix;
  - the overlay is translated into Border coordinates so a centered 1:1
    `ViewportImage` does not offset the handles;
  - handles are fixed at 84 px with a 12 px hit threshold;
  - translate 90 px = 1 unit, rotate 0.5°/px, scale 90 px = +1 factor.
- Transaction semantics:
  - one drag is one `BeginSceneEdit -> previews -> CommitSceneEdit`;
  - Escape and collection-detach cleanup call `CancelSceneEdit`;
  - no history when the committed scene is unchanged.
- Toolbar state:
  - World/Local toggle (`GizmoSpaceToggle`);
  - overlay is hidden for Select mode, no selection, or disabled
    `TransformGizmo` display state.
- Transform math:
  - local/world composition now matches GLM Euler conventions (quaternion W
    sign corrected to `cx*cy*cz + sx*sy*sz`);
  - inverse parent mapping rotates first, then divides by scale, so non-uniform
    parent scale round-trips correctly;
  - GLM-compatible `eulerAngles` conversion is used for writes.

## Evidence

- Managed math: `ViewportGizmoMathTests` 14/14 PASS (Debug and Release).
- Real editor UIA: `Gizmo_translate_rotate_scale_stable_scene_id_space_and_undo`
  PASS (Debug and Release):
  - World translate changes PosX; Undo restores 2.0;
  - Local space changes the projected X-axis direction and moves X/Y;
  - Rotate changes RotX; Undo restores;
  - Scale changes ScaleX; Undo restores;
  - the target entity is a real stable Scene Entity persisted by
    `EditorSession_SaveProject`.
- Focused managed regression matrix (state/camera/hierarchy/ABI/region/logging):
  27/27 PASS (Debug and Release).
- Known issue: the legacy B6 mesh UIA flow still times out at `MeshGuidValue`;
  it is unrelated to VP4 and is not counted as gizmo evidence.

## Boundaries

- No rotate rings, axis labels, plane handles, center handle, or depth occlusion.
- No snapping/grid consumption (VP5).
- No multi-selection in this gate; see VP4-B.
- No ABI change.

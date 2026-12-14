# UI-VP4-C — Gizmo Interaction, Visuals and Depth

**Status**: CLOSED / PASS
**Date**: 2026-11-17
**ABI**: v1.23 / 76 ops unchanged

## C1 — Rotation rings

- Three screen-projected rings are generated from the World/Local axes of the
  primary entity at the current Center/Pivot origin.
- Each ring has 32 screen segments. Hit testing uses the nearest visible
  polyline segment; there is no separate ring hit model.
- Drag uses the signed screen-space angle around the projected pivot, then
  applies the same world-axis rotation around the aggregate pivot used by
  VP4-B. One drag remains one native transaction.
- The interaction is stable when an axis points at the camera (projected
  full circle) and when the ring is edge-on (projected line). Ring samples
  that the depth pass rejects are not drawn or hittable.

## C2 — X/Y/Z labels

- Labels are drawn by `ViewportGizmoOverlayControl` at the projected axis ends.
- Labels follow World/Local axis orientation; the real-editor UIA test asserts
  that the X label screen position changes when the space toggles.
- A label is rendered only while its axis-end sample is depth-visible. The same
  condition is part of axis hit testing, so label visuals and label hit regions
  stay aligned.
- Labels remain upright and compact-layout compatible; the compact resize
  check asserts `label0` is still present.

## C3 — Plane and center handles

- Plane quads for XY, XZ and YZ at 18-36 px from the origin.
- Screen-plane center handle (9 px radius) for:
  - Translate: camera-right/camera-up screen-plane movement.
  - Rotate: rotation around the camera forward axis.
  - Scale: uniform scale around the aggregate pivot.
- Hit priority is shared:
  - axis line/label -> plane quad -> center for Translate/Scale;
  - ring -> center for Rotate.
- The plane drag solver inverts the projected 2-axis screen basis; it rejects
  degenerate bases instead of producing unstable transforms.
- Group plane translation/scaling reuses the VP4-B target context and keeps the
  selected objects' relative composition.

## C4 — Actual scene-depth occlusion

- The presenter's depth renderbuffer is read through the existing
  `GET_PRESENTATION_FRAME` fetch op with additive mode `arg0 = 1` and a region
  string `x,y,w,h`. The op, exports, packet layouts and ABI version are
  unchanged.
- The gizmo requests only a padded rectangle around its screen bounds; native
  caps the region at 512x512 and rejects invalid/out-of-bounds regions.
- Pivot depth is computed from the production view-projection matrix. Samples
  whose scene depth is closer than `pivotDepth - 0.0008` are occluded.
- Occluded axis/ring/plane samples are neither drawn nor hit-tested; drawing
  omits occluded segments. The screen-space center handle is intentionally
  always visible and hittable.
- If depth fetch is unavailable, handles fail open; the override is visible as
  `depth=0` in `GizmoScreenHints`.

## Evidence

- `ViewportGizmoMathTests` (22 tests, Debug and Release) covers:
  - geometry/hit priority and screen-space handles;
  - fully occluded handles disappearing from visuals and hit rules;
  - background depth/bias behavior;
  - ring/plane/center drag math and complex parent-chain round trips.
- Real editor UIA, Debug and Release:
  - `Gizmo_translate_rotate_scale_stable_scene_id_space_and_undo`;
  - `Gizmo_multi_selection_center_pivot_group_translate_and_undo`;
  - `Gizmo_plane_center_and_label_handles_drive_transactions`;
  - `Gizmo_depth_occlusion_hides_occluded_handles_and_restores`.
- The depth test imports a real camera-facing mesh in front of the target;
  `axisEnds=000` and no rotation-ring hints are reported in both Direct and
  RenderGraph, then moving the mesh restores axes, rings, labels and depth
  diagnostics (`depth=1`).
- Compact 916x639 resize keeps labels and working handles.
- Native `test_bridge` Debug and Release PASS. Native
  `test_pick_transport` and `test_viewport_resize` Debug PASS.

## Known limits

- Depth comparison uses the aggregate pivot depth for handle samples (a single
  consistent rule for all handles) rather than per-vertex handle depth.
- Plane fill is drawn as one polygon when any sample is visible; inside-silhouette
  depth clipping is not per-pixel.
- Hardware DPI, grid, and snapping remain VP5/VP8.
- B6 `MeshGuidValue` timeout remains a separate known issue.

# UI-VP4 — Transform Tools / Gizmo

**Status**: CLOSED — VP4-A/B/C/D CLOSED / ACCEPTED
**Baseline**: VP3 CLOSED; ABI v1.23 / 76 ops at VP4 closure (current UI-VP6 baseline is v1.25 / 78 ops)
**Branch**: `avalonia`

## Frozen decisions

- The selection authority remains the shared HR3 `HierarchySelectionService`.
  Every gizmo target is addressed by stable Scene Entity ID; entity indices are
  not used by the Avalonia gizmo path.
- Single-object is delivered first, then multi-selection per UI-VP-A §5.
- Translate/Rotate use World or Local axes according to the toolbar state.
  Scale always uses the primary entity's local axes; world-axis non-uniform scale
  is not representable without shear and is not offered in v1.
- Pivot/Center:
  - `Center` (default) uses the average world position of the top-level selected
    entities (position fallback; mesh-bound center is not available yet).
  - `Pivot` uses the primary selected entity's world-space origin.
- Descendants covered by a selected ancestor are excluded from the transform
  group. A selection of parent + child transforms the parent once.
- One drag is one native Snapshot Transaction:
  `BeginSceneEdit -> SetEntityTransformById previews -> CommitSceneEdit`.
  Escape or window deactivation cancels and restores the before state without
  history.
- Gizmo hit testing has priority over scene picking. A gizmo handle hit must not
  submit a pick request.
- Screen-space handles are constant-length (84 px) and hit-tested with a 12 px
  threshold. Translate sensitivity is 1 world unit / 90 px along the projected
  axis; Rotate sensitivity is 0.5° / px; Scale is `1 + px / 90`, clamped above
  0.01.
- Grid and snapping remain VP5. No snap state is consumed by VP4.
- Handle geometry is shared by drawing and hit testing (`GizmoHandleLayout`):
  axes, 32-segment rotation rings, 18-36 px plane quads, a screen-center
  handle and X/Y/Z labels. There is no second hit-rule set.
- Rotation rings use World/Local axes at the current aggregate pivot. Ring
  interaction uses screen angle around the projected pivot, which is stable
  when an axis points at the camera (full ring) or is edge-on (line ring).
- Plane handles translate/scale the two axes of XY/XZ/YZ. The center handle
  performs screen-plane translate, screen-plane rotate and uniform scale.
- Depth occlusion reads the actual presentation FBO depth through the existing
  `GET_PRESENTATION_FRAME` fetch op using additive mode `arg0 = 1` and a bounded
  `x,y,w,h` region. No new op, export or ABI version is introduced.
  - The region is capped at 512x512; the gizmo only requests a small padded
    rectangle around its screen bounds.
  - Depth bias is fixed at 0.0008; depth testing is never disabled globally.
  - Axis/ring/plane samples are visibility-clipped with the same flags used
    by hit testing. The center handle is intentionally screen-space and
    always visible/hittable.
  - If the depth fetch is unavailable, handles fail open (visible); the
    diagnostic `depth=0` is exposed in `GizmoScreenHints`.
- No ABI change. No second selection model. No scene-format change.

## Gate status

| Gate | Status | Record |
|---|---|---|
| VP4-A Single-object gizmo core | CLOSED / PASS | `docs/UI-VP4-A-Gizmo-Core-Closure.md` |
| VP4-B Multi-selection transform | CLOSED / PASS | `docs/UI-VP4-B-Multi-Selection-Transform-Closure.md` |
| VP4-C Gizmo interaction / visuals / depth | CLOSED / PASS | `docs/UI-VP4-C-Gizmo-Interaction-Closure.md` |
| VP4-D Integrated UIA / regression / closure | CLOSED / PASS | `docs/UI-VP4-D-Integrated-Acceptance-Closure.md` |

## Boundaries

- Gizmo overlays are Avalonia screen-space drawing; occlusion hides/segments
  handles from the actual scene depth, but the overlay itself is not composited
  by the GL scene renderer.
- Multi-scale spreads member positions along the primary local axis and scales
  each member's local axis component; no shear is introduced.
- The transform group is flat after ancestor filtering; no nested transform
  groups or independent multi-pivots.
- Hardware DPI matrix remains VP8; surface/vertex snapping and grid rendering are
  VP5.

**UI-VP4-A/B/C/D CLOSED; UI-VP4 CLOSED — COMPLETE.**

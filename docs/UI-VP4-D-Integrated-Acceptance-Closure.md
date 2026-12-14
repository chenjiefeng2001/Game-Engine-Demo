# UI-VP4-D — Integrated Acceptance / Closure

**Status**: CLOSED / PASS — UI-VP4 CLOSED — COMPLETE
**Date**: 2026-11-17
**ABI**: v1.23 / 76 ops unchanged

## Accepted interaction matrix

| Scenario | Evidence |
|---|---|
| Single Translate X/Y/Z | UIA single-object test + math tests |
| Single Rotate three axes | UIA ring drag + world/local rotation math |
| Single Scale axis / uniform | UIA axis + center uniform + math tests |
| Multi Translate | UIA two-entity group drag; both members change; one Undo restores both |
| Multi Rotate around pivot | UIA group ring drag; UIA Undo restores both members; math pivot tests |
| Multi Scale | UIA group center uniform scale; math plane/uniform spread tests |
| World / Local | UIA axis direction and X-label position change after space toggle |
| Pivot / Center | UIA Center/Pivot origin delta; math aggregate-pivot tests |
| Plane XY / XZ / YZ | UIA XY translate and XY scale; geometry tests for all three quads |
| Screen plane | UIA center translate |
| Escape cancel | UIA mid-drag Escape; PosX remains 2.0 |
| Mouse Release commit | UIA drags commit exactly one Undo per operation |
| Undo / Redo | UIA Undo -> Redo -> Undo; group Undo |
| Scene / entity cleanup | UIA selected-entity delete clears `GizmoScreenHints`; project-refresh paths share the same selection reset |
| Viewport resize | UIA 916x639 compact resize keeps depth, labels, hit testing and transform working |
| Direct / RenderGraph | UIA switches `ViewportRendererPathSelector` to RenderGraph; depth=1, translate/Undo and mesh occlusion (`axisEnds=000`) pass in both paths |
| Debug / Release | Full VP4 suite passes in both configurations |

## Transform math regression

`ViewportGizmoMathTests` — 22/22 PASS Debug and Release:

- GLM-aligned Euler -> quaternion W sign and quaternion -> Euler round trip;
- inverse parent mapping rotates before dividing by non-uniform scale;
- one-level and multi-level parent rotation + non-uniform scale round trips;
- child world translation matches the requested world delta;
- mixed parent/child group translation preserves relative composition;
- group rotation around an off-pivot member;
- group axis/plane/uniform scale and drag solvers;
- plane drag 2x2 inverse and degenerate rejection;
- handle geometry/hit priority, labels, rings, planes and center;
- fully occluded visuals/hit rules and controlled depth bias.

## Automated baselines

| Run | Result |
|---|---|
| VP4 focused (`ViewportGizmoMathTests` + `ViewportGizmoUITests`) | 26/26 PASS Debug and Release |
| Focused managed regression (state/camera/hierarchy/ABI/region/logging) | 27/27 PASS Debug and Release |
| Native `test_bridge` | PASS Debug and Release |
| Native `test_pick_transport` / `test_viewport_resize` | PASS Debug |
| Avalonia Editor build | 0 errors Debug and Release |

The VP4 UIA suite contains four real-editor tests:
single-object tool/space/undo/redo/escape/renderer/compact/delete;
multi-selection group transform/pivot; plane/center/label handles;
actual mesh-depth occlusion and restoration.

## Closure decision

- All UI-VP4 completion criteria are met within the frozen viewport scope:
  three tools, axis/ring/plane/center handles, World/Local, Pivot/Center,
  single/multi selection, actual depth occlusion consistent with hit testing,
  fixed screen-space handle sizes, complex parent transforms, Escape/commit/
  Undo/Redo, Direct/RenderGraph UIA parity, Debug/Release UIA.
- VP1, VP2 and VP3 are not reopened.
- ABI remains v1.23 / 76 ops. VP5 is the next viewport phase.

## Remaining known issue (outside VP4)

`B6 MeshGuidValue` timeout remains `KNOWN ISSUE — NOT CLOSED`; it is isolated
from VP4 and is not counted as a VP4 pass.

`UI-VP4 — CLOSED — COMPLETE — PRODUCTION TRANSFORM GIZMO DELIVERED`

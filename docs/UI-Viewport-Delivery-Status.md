# UI-VP - Professional Scene Viewport Delivery Status

**Status**: VP0 CLOSED; VP-A FROZEN; UI-VP1/VP2 CLOSED; UI-VP3 CLOSED — COMPLETE; HR3 PARTIAL; UI-VP4/VP5/VP6/VP7 CLOSED — COMPLETE; UI-VP8 CLOSED — COMPLETE; VP9 CLOSED — COMPLETE; F1–F4 CLOSED — F4-1/F4-2 FIXED AND VERIFIED ON THE POST-REFACTOR NOVA BUILD; B6 CLOSED
**Branch**: `avalonia`
**Baseline**: P8 CLOSED; UI-R CLOSED; UI-HR3 PARTIAL; ABI v1.25 / 78 ops

**UI-EC follow-on**: The editor capability completion program (`docs/UI-EC-Program-Plan.md`) started after F4. EC-00/EC-01/EC-02 core are closed at the managed authoring layer; native scene projection, transport, gizmo and build remain EC-04..EC-09. See `docs/UI-EC-Delivery-Status.md`.

| Stage | Status | Dependency |
|---|---|---|
| VP0 Architecture Audit | CLOSED / ACCEPTED | done |
| VP-A Professional Viewport Contract | FROZEN | decisions resolved |
| VP1 Architecture & State Model | CLOSED - COMPLETE (A/B/C/D CLOSED; E PASS) | `docs/UI-VP1-Viewport-Architecture-Closure.md`, `docs/UI-VP1-B-Camera-State-Integration.md`, `docs/UI-VP1-D-Runtime-Contract-Partial.md` |
| VP2 Camera Navigation | CLOSED - ACCEPTED / SCOPE-BOUND | `docs/UI-VP2-Camera-Navigation.md` |
| HR3 Shared Selection API | INTEGRATED / PARTIAL (selection/hover/outline/UIA integrated; non-selection HR3 items remain) | UI-HR3 completion |
| VP3 3D Picking & Selection | CLOSED — COMPLETE (VP3-A/B/C/D/E/E0/F/G) | `docs/UI-VP3-3D-Picking-Selection-Partial.md` |
| VP4 Transform Tools / Gizmo | CLOSED — COMPLETE (A/B/C/D) | `docs/UI-VP4-Transform-Tools-Contract.md`, `docs/UI-VP4-A-Gizmo-Core-Closure.md`, `docs/UI-VP4-B-Multi-Selection-Transform-Closure.md`, `docs/UI-VP4-C-Gizmo-Interaction-Closure.md`, `docs/UI-VP4-D-Integrated-Acceptance-Closure.md` |
| VP5 Grid / Snap | CLOSED — COMPLETE | `docs/UI-VP5-Grid-Snap-Contract.md`, `docs/UI-VP5-Closure.md` |
| VP6 Display / Overlay | CLOSED — COMPLETE | `docs/UI-VP6-View-Modes-Overlays-Contract.md`, `docs/UI-VP6-Closure.md` |
| VP7 Editor Integration | CLOSED — COMPLETE | `docs/UI-VP7-Editor-Integration-Contract.md`, `docs/UI-VP7-Closure.md` |
| VP8 Performance / Persistence / DPI | CLOSED — COMPLETE (A/B/C/D gates PASS in Debug and Release; performance-gate hardening 2026-11-21 PASS) | `docs/UI-VP8-Performance-Persistence-DPI-Contract.md`, `docs/UI-VP8-Closure.md`, `docs/UI-VP8-Performance-Gate-Hardening.md` |
| VP9 Integrated Verification | CLOSED — COMPLETE (integrated matrix PASS in Debug and Release) | `docs/UI-VP-A-Viewport-Contract.md` §9, `docs/UI-VP9-Integrated-Verification-Closure.md` |
| F1–F4 Viewport Finalization | CLOSED — F4-1/F4-2 fixed and verified on the post-refactor Nova build (184/184 managed Debug/Release + F4 UIA Debug/Release); legacy contracts retained; B6 CLOSED | `docs/UI-Viewport-F1-Closure-Audit.md`, `docs/UI-Viewport-F2-B6-AddMesh-Chain-Trace.md`, `docs/UI-Viewport-F3-RC-Evidence-Checklist.md`, `docs/UI-Viewport-F4-Repository-Handoff.md`, `docs/UI-Viewport-F4-Finalization.md` |

## Frozen decisions

- 3D picking: CPU broadphase + GPU Object-ID narrowphase; VP1-D keeps synchronous readback; PBO/async readback deferred to VP3/VP8.
- Shared Selection API required before VP3; HR3 does not need full UIA closure.
- First view mode: Lit only; no fake Unlit/Wireframe UI.
- Multi-selection transform: Primary Pivot / Aggregate Center, default Center.
- Grid/Snap: world grid + translate/rotate/scale snap; surface/vertex deferred.
- Renderer/GL ownership: runtime thread only; Direct/RenderGraph parity required.
- Stable Scene Entity ID for all selection and pick results.
- ABI additive only; Scene v2 preserved.

## Current action

VP1, VP2 and VP3 are closed. VP3 delivered production mesh Object-ID picking,
precise GPU-region marquee for Direct/RenderGraph, CPU AABB broadphase, shared
selection synchronization, hover/selection outlines, Ctrl/Shift semantics and
real Editor validation for both renderers.

VP4-A through VP4-D are CLOSED. The Avalonia gizmo now uses stable Scene Entity
IDs, World/Local axes, screen-space handles, one native transaction per drag,
Center/Pivot aggregate pivot, ancestor-covered descendant filtering, group
Translate/Rotate/Scale with one-step Undo, three-axis rotation rings, X/Y/Z
labels, XY/XZ/YZ plane handles, a screen-plane center handle, and actual
presentation-FBO depth occlusion with shared visual/hit rules. Real-editor UIA
covers Debug/Release, Direct/RenderGraph, compact resize, delete cleanup and
mesh-occluded handle restoration.

VP5 is CLOSED. Production now renders a depth-tested adaptive world grid on the
XZ plane through the same DebugDraw path used by Direct and RenderGraph.
Translate/Rotate/Scale snapping have independent toolbar toggles and step
controls in the Viewport tab; group translation snaps the aggregate pivot and
keeps member spacing. VP5 adds the single additive ABI op
`SET_VIEWPORT_GRID = 76`; at VP5 closure the ABI baseline was v1.24 / 77 ops.

VP6 is CLOSED. Production overlays now have independent controls for grid,
origin, selection/hover, transform gizmo, camera gizmo, mesh bounds and
colliders, plus a Game View that hides editor-only layers without mutating
Scene data or selection. Native origin/bounds/collider overlays use the
additive `SET_VIEWPORT_OVERLAYS = 77` op; the current ABI baseline is
v1.25 / 78 ops. Unlit/Wireframe remain intentionally unavailable; no placeholder
controls are exposed, and Physics Debug is withheld until a production physics
runtime exists.

HR3 non-selection features remain PARTIAL. VP7 (editor integration), VP8
(performance / persistence / DPI) and VP9 (integrated verification) are CLOSED.

> **Reading note on B6.** Historical sections below (VP4, VP5, VP6, VP7, VP8,
> VP9) each end with "B6 `MeshGuidValue` remains an independent known issue". The
> frozen per-phase acceptance records still carry that sentence verbatim
> (`UI-VP3-*`, `UI-VP4-*`, `UI-VP5-Closure.md`, `UI-VP6-Closure.md`,
> `UI-VP7-Editor-Integration-Contract.md`,
> `UI-VP8-Performance-Persistence-DPI-Contract.md`), because they are records of
> their own date. A few later documents carry the same sentence **plus** an
> appended follow-up pointer instead of a rewrite: `UI-VP7-Closure.md`,
> `UI-VP9-Integrated-Verification-Closure.md`, the `UI-VP8-Closure.md` addendum,
> and `UI-VP8-Performance-Gate-Hardening.md` §Boundaries.
>
> B6 is **CLOSED** as of 2026-11-21 by the F2 native fix — see
> "UI-VP F2 — B6 add-mesh root cause fixed" below and
> `docs/UI-Viewport-F2-B6-AddMesh-Chain-Trace.md`. The audit trail of which
> historical files carry the stale sentence is in
> `docs/UI-Viewport-F1-Closure-Audit.md` §5. Do not read any of those
> per-phase sentences as a current open issue.

## UI-VP8 performance / persistence / DPI closure (2026-11-19)

- VP8-A DPI: the viewport bitmap is created at `96 × RenderScaling` DPI and
  rebuilt on size **or** DPI change; receipts publish `scale`, `dip`,
  `bmpDpi`, `exact` and `overflow`. Pointer paths (point pick, marquee, gizmo
  hit) map in **DIP**; gizmo depth occlusion converts DIP → frame pixels
  explicitly. `RequestPickAtPoint` fails closed when bitmap DPI and control
  scaling disagree.
- Real system-scaling matrix 100/125/150/175/200 % on both configs: at every
  step `px = dip × scale`, `bmpDpi = 96 × scale`, `exact=1`, `overflow=0x0`,
  the surface is rebuilt (frame id advances) and the **real OS cursor**
  measures the pick boundary at 42.5–43.5 DIP (drift ≤ 1 DIP against a 6 DIP
  tolerance). Original scaling captured before the run and restored after,
  re-read as 100 %.
- VP8-B persistence: schema-versioned `viewport_workspace.json`
  (`AVALONIA_VIEWPORT_WORKSPACE_PATH`) holds gizmo tool/space/pivot, grid/snap
  and the display toggles. Camera and layout keep their own stores; window
  `X`/`Y` became nullable. Hover, selection and in-progress gizmo drags are
  provably absent from the file.
- VP8-B real defect fixed: `ViewportWorkspaceHints` was a stale derived
  snapshot, so "restart remembers my settings" evidence would have been
  meaningless; every durable setter now raises it.
- VP8-C performance: `FrameTelemetry` records the seven production spans
  (`present`, `pick.point`, `pick.region`, `hover`, `outline`, `gizmo.hit`,
  `grid.publish`) in a fixed 512-sample ring and publishes `n` (in ring) plus
  `r` (lifetime records), so a gate can prove the ring holds only
  measurement-segment samples. Hints are published every 15 frames.
- VP8-C evidence: Debug `present` p50 3.998–4.035 / p95 4.947–5.11 ms, Release
  1.318 / 1.615 ms, all seven spans inside their generous caps; multi-object
  interaction `gizmo.hit` ratio 0.70–1.21 (Debug) / 1.00–1.16 (Release) and
  `outline` 0.83–1.09 against a 4× cap; Release presentation 2.1–2.9× faster than
  Debug on p50 (2.5–3.1× on p95).
- VP8-D stability: 8 churn cycles (absolute resize inside the Standard band →
  Direct↔Graph → create/delete/undo/redo) bound GPU growth to +27.9 MB
  (Debug) / +29.0 MB (Release) against a 96 MB cap, working set +26.5 / +7.8
  MB against 220 MB, handles +8 / +7 against +120, threads flat; `pfail=0`,
  `alloc=1`, `glfw=1/1/0`, `resize=9/0`, `ents` migrates 4→5→4→5→4. The GPU
  curve is non-monotonic (deferred driver reclamation of retired surfaces
  dominates the per-cycle delta), which is why the cap is a generous
  end-to-end bound rather than a per-cycle budget.
- VP8-D lifecycle: two close/reopen cycles via real `File → _Close` and a real
  toolbar Open click; frames stop after close (observed for ≥0.9 s), resume
  after reopen, GLFW is never re-initialized, the probe GL name is reused,
  generation advances exactly +2 per cycle (3 → 5), and the process exits 0.
- VP8-D measurement corrections: PDH wildcard array reads return garbage for
  `\GPU Process Memory(*)`, so the probe expands the path and reads explicit
  instances; `resize=d/r` needs a slash parser; `edit=a/e/f` only counts
  graphics-deferred ops, so scene edits are proven by `ents` + `acc`. Harness
  fixes: re-acquire the window peer after a close (stale `AutomationElement`),
  wait for gizmo labels instead of asserting a single frame's text, and never
  let a transiently unreadable selection badge collapse a multi-selection to
  one item.
- Gate isolation: because workspace preferences are now a real persisted file,
  the six gates that build their own `ProcessStartInfo` (B6 mesh, VP4 gizmo,
  VP5 grid, VP6 overlays, P5-F1M renderer, T6 console) also isolate
  `AVALONIA_VIEWPORT_WORKSPACE_PATH` into their scratch directory. Without that
  they inherited the previous gate's grid size / coordinate space and failed
  for a test-isolation reason, not a product one.
- ABI unchanged: **v1.25 / 78 ops**. Scene format unchanged
  (`SceneSerializerV1` untouched).
- Gate matrix: `ViewportDpiMatrixUITests` 1/1, `ViewportPersistenceUITests`
  2/2, `ViewportPerformanceUITests` 3/3, `ViewportStabilityUITests` 2/2 — all
  PASS in Debug and Release; `ViewportPersistenceAndTelemetryTests` 11/11 in
  both configs. Native `test_bridge` re-run after the harness edits: PASS in
  Debug (39.5 s) and Release (1 m 49.7 s), confirming VP8 changed no engine
  behaviour.
- Full regression on the final binaries, unfiltered: Debug 96/97 in 17 m 02 s,
  Release 96/97 in 14 m 51 s — the only failure in each is the known B6
  `MeshGuidValue` timeout.
- `UI-VP8 — CLOSED — COMPLETE`. B6 `MeshGuidValue` remains an independent
  known issue.

## UI-VP9 integrated verification closure (2026-11-20)

- One end-to-end matrix (`Integrated_viewport_matrix_end_to_end`) chains VP1–VP8
  inside a single real editor session; all driving goes through
  `ViewportUiHarness` (real OS mouse/keyboard under `PER_MONITOR_AWARE_V2`) and
  every assertion reads a value the product publishes.
- Covered in one session: `F`/`Shift+F` framing math against entity and
  aggregate bounds; point pick with a real selection change verified through the
  Inspector's own entity name; Direct↔RenderGraph parity on the same pixel;
  pick evidence only on a later presented frame (no synchronous readback; the
  click must be matched by its published `ptScr` and by a consumed later frame);
  marquee (selection `1 → 2` plus a `pick.region` telemetry increment);
  gizmo single/multi translate, World/Local, Rotate/Scale,
  Undo/Redo/Escape; translate/rotate/scale snap **final values**; real screen
  pixel diffs for outline, gizmo and multi-selection; Game View hide/restore;
  all seven performance spans live in the same session; OS resource counters;
  save → close → relaunch (no reseed) restoring camera, every workspace key and
  the scene; DPI-exactness; UI-R Compact/Wide/Standard bands; clean exit 0.
- `nonClear` is deliberately not used for outline/gizmo/multi-select: it counts
  only pixels differing from the clear colour, so recolouring (outline) and the
  Avalonia gizmo overlay are invisible to it (measured `50351` vs `50351`).
  Those three use a same-source capture diff (18 015 / 17 961 / 2 883 /
  2 937 / 1 649 px).
- Product-side change: `AutomationProperties.AutomationId="InspectorEntityName"`
  on the Inspector's selected-entity name, so a gate can prove *which* entity the
  derived Inspector shows.
- Gate-only defects found and fixed (product behaviour was correct in each case):
  hierarchy row index is not entity identity across undo rebuilds; `Select()`
  on the already-primary row produces no selection change and leaves a
  permanently stale Inspector; camera reads must settle (measured mid-animation
  values); `F` legitimately ends inside the mesh (`axisEnds=000` is correct
  occlusion); World≡Local for an unrotated entity; ring drags decompose into a
  different Euler component; `-0.0` ≠ `"0.0"`; a click to gain focus can clear
  the selection; `ViewportPickHints` is a **retained** surface (waiting for
  "some outcome" accepts the previous click, so a click must be matched by its
  published `ptScr` and by a consumed later frame); a region pick is not
  published there at all (evidenced by `1 → 2` selection plus the `pick.region`
  counter); `busy` is a correct refusal to retry, not a miss; and a transient
  gizmo-hide frame under load must be re-polled instead of asserted.
- Evidence: Debug `[VP9] PASS` camera `focus=-1.8,-0.8 distance=18.823`,
  bands `Compact 81655px / Wide 90511px / Standard 50097px`, present
  p50 3.580 / p95 4.026 ms; Release identical geometry with present
  1.181 / 1.635 ms (3.0× faster). Gate 2 m 26 s (Debug) / 2 m 18 s (Release).
- Full unfiltered suite on the final binaries: Debug 97/98 in 20 m 32 s,
  Release 97/98 in 19 m 10 s — the only failure in each is the known B6
  `MeshGuidValue` timeout. Native `test_bridge` PASS in both configs
  (1 m 03 s / 36.8 s), staged `EditorBridge.dll` hashes verified identical.
- The Release full-suite triage that closed this phase is recorded: `Dpi_matrix_…`
  and `Multi_object_interaction_cost_…` failed in the first Release run and
  **passed when re-run alone**, which proved they were evidence-timing defects
  (the retained `ViewportPickHints` / region-not-published / `busy` / transient
  gizmo-hide items above), not product or DPI defects. After the driving-layer
  fixes all three pass inside the full suite: gate 2 m 26 s / 2 m 24 s, DPI
  1 m 17 s / 1 m 15 s, multi-object 7 m 27 s / 6 m 38 s (Debug / Release).
  The DPI hit boundary now reports the same `43.5 dip` reference and `0–1 dip`
  drift in both configs (the unsound probe had reported `170 dip` at 150 %).
- ABI unchanged: **v1.25 / 78 ops**. Scene format unchanged
  (`SceneSerializerV1` untouched).
- `UI-VP9 — CLOSED — COMPLETE`. B6 `MeshGuidValue` was an independent
  known issue at VP9 closure; it is closed later by the F2 native fix
  (`docs/UI-Viewport-F2-B6-AddMesh-Chain-Trace.md`).

## UI-VP F2 — B6 add-mesh root cause fixed (2026-11-21)

- Closure record: `docs/UI-Viewport-F2-B6-AddMesh-Chain-Trace.md`.
- Root cause was **not** a UI/gate/timing problem: `EngineHost::FetchCapacityForOp`
  never registered fetch ops 71 (`GET_COMPONENT_TYPE_AT_BY_ID`) and 72
  (`GET_COMPONENT_PROPERTY_BY_ID`), so `EngineHost::Fetch` rejected every call
  with `INVALID_STATE` / `"unknown or non-fetch editor op"`.
  `MainViewModel.HasComponentById` (op 71) therefore answered `false`, `RefreshMesh`
  set `HasMesh = false`, and the entire Mesh panel never entered the automation
  tree — hence `MeshGuidValue` absent.
- Fix: two `case` labels in the capacity table returning `512`, in
  `bridge/src/EngineHost.cpp`. No ABI change (`v1.25 / 78 ops`), no scene-format
  change, **no managed or test source change**, no timeout, no retry, no skip.
- Evidence, isolated cold start: B6 Debug **PASS** 24 s, Release **PASS** 21 s
  (`MeshGuidValue` = imported GUID, `MeshStatusValue` = `Ready`, restart phase
  included); both re-verified once more on the final staged binaries
  (Debug 25.9 s / Release 21.1 s total for a one-test run).
- Evidence, native: `test_bridge` **178/178** Debug and Release;
  `test_pick_transport` 9/9 both; `test_viewport_resize` 17/17 Debug, 15/15
  Release.
- Evidence, full managed suite: **98 / 98 / 0** in **both** configurations
  (expanded re-run 2026-11-21 on hash-pinned binaries: Debug 13.62 min,
  Release 12.49 min) — the `98 / 97 / 1` baseline changed by exactly the one test
  this fix targets.
- Evidence, F3 gates re-executed after the binary change: I1–I9 isolated PASS in
  both configs, C1 5/5 PASS in both (Debug 6.4496 min, Release 6.0542 min), five
  refresh summaries per config all `failures=0`, `tool` evidence parseable.
- New native pins: `EditorBridge.dll` `16AEB761…` Debug (10:12:15) /
  `046E441B…` Release (10:12:58). Managed `AvaloniaEditor.exe` `4A6DDF09…` and
  the gold test DLL (`E9143C68…` / `398F0FC1…`) are **unchanged**, which is the
  proof that no test source moved.
- Open, deliberately not fixed here: `EditorHostService.GetComponentPropertyById`
  still collapses a negative bridge code into `string.Empty`
  (`EditorHostService.cs:2395`) — observability work, not part of B6; and
  `ResolvePendingSelectionIntent` still does not feed the selection service, so the
  badge reads `0` after an asset-browser add (F2 §6).

## UI-VP8 performance gate hardening (2026-11-21)

- Closure record: `docs/UI-VP8-Performance-Gate-Hardening.md`. VP8 remains
  CLOSED; this phase closed a **gate** defect that surfaced after VP9, plus one
  separately approved product fix.
- Problem: `Multi_object_interaction_cost_stays_within_ratio_of_single_object`
  failed in four cold-start runs at four different places (`EnsureSelectTool`,
  `ViewportImage is not in the UIA tree`, `SelectionOutlineCheck enabled`,
  `GizmoSelectBtn enabled`). All four were the same class — an AutomationId
  lookup returning nothing — while the product state denied each one
  (`viewport_workspace.json` still recorded `"Tool":0`).
- Root cause: `ViewportPerformanceUITests` captured the window root once and
  reused it across marquee drags, hovers, picks, 12 axis-handle clicks and
  several wheel dollies, although Avalonia rebuilds the automation tree and a
  cached `AutomationElement` then returns `null` from `FindFirst` forever. The
  repository already had `RefreshMainWindow` for that case; the performance gate
  simply never called it. A full suite passed because earlier tests warm the
  window and the UIA cache; a standalone run is the cold-start path.
- A second, independent defect: `BurstOutline` discarded the `bool` result of
  `SelectBottomTab(root, "Viewport")`, so a failed tab switch was reported as
  "SelectionOutlineCheck does not exist".
- Gate fixes (no product, threshold, ABI or scene-format change):
  `RefreshMainWindowStrict` (throws with the visible top-level windows instead of
  falling back to a stale element), `SelectBottomTabStrict` (throws when the tab
  is missing or never becomes selected), `ClickWhenEnabledStrict` +
  `DescribeToolbar` (failure messages carry each toolbar button's
  `enabled/offscreen/rect`), a `SessionRoot` holder that refreshes before every
  driving stage and reports `refreshes=/failures=`, `EnsureSelectTool` accepting
  only a parseable `tool=0`, and `WaitForSelectionBadge` requiring a parseable
  integer equal to the expected count.
- Fifth gate defect, found only on a later re-run of the frozen binaries:
  `BurstGizmoHit` treated "gizmo not drawn" (empty `GizmoScreenHints`) and "drawn
  but axis ends occluded" (`visible;` without `labelN=`) as one case and dollied
  the camera back 2 notches up to 4 times for both. Transient empty reads
  therefore accumulated inside the 10-iteration burst; the preserved scratch
  recorded `viewport_camera.json` `"Distance":115.24716`, at which the quad is a
  few dozen pixels and the axis ends are deterministically occluded — a
  positive-feedback loop that ended in `no axis label is visible` at
  `measure.gizmo.label-10`. The two causes are now separated (missing overlay
  re-arms Translate + selection; only real occlusion dollies back) and the dolly
  budget is per **burst** (`GizmoDollyNotchBudget = 8`), with a full evidence
  dump on exhaustion.
- Product defect found and fixed (separately approved):
  `SyncHierarchySelectionFromVm` re-posted itself from its own dispatcher
  callback — an unbounded background loop that cleared/rewrote `SelectedItems`
  and called `ScrollIntoView` every iteration, visible as hierarchy rows jumping
  continuously after select-all. It now runs one synchronisation pass plus a
  single one-shot background retry through `SyncHierarchySelectionFromVmCore`,
  scrolls only when the primary `SceneId` changes, and `HierarchyList` no longer
  auto-scrolls on selection.
- Evidence, isolated cold start on the final sources: Debug **PASS** 1 m 37 s,
  Release **PASS** 1 m 44 s, both `refreshes=41 failures=0`, tab switches all
  `ok`, `tool raw='1'→0`, badges `1` and `8` parseable.
- Evidence, three-class scope combination on the final sources: 5/5 PASS in both
  configs — Debug `2 m 21 / 1 m 26 / 1 m 25 / 44 s / 49 s` (6 m 48 s total),
  Release `2 m 15 / 1 m 19 / 1 m 20 / 43 s / 50 s` (6 m 30 s total).
  Multi-object ratio well inside the unchanged 4× cap (`gizmo.hit` 1.81 / 1.73,
  `outline` 1.58 / 0.78).
- The VP9 matrix evidence reproduced unchanged (same camera geometry,
  `nonClear 48423/31341/48423/31341`, `changed 18017/17963/2883/2937/1649`,
  bands `81655/90511/50097 px exact=1`), so the phase disturbed nothing it did
  not own.
- ABI unchanged: **v1.25 / 78 ops**. Scene format unchanged. B6 `MeshGuidValue`
  was still an independent known issue at this point; it is closed later by the
  F2 native fix (see "UI-VP F2 — B6 add-mesh root cause fixed").

## UI-VP7 editor integration closure (2026-11-18)

- One selection authority: `HierarchySelectionService` still drives Hierarchy,
  Inspector and Viewport; VP7 added no second selection list.
- Keyboard command layer (window + Hierarchy pane, Tunnel-routed so `ListBox`
  class handling cannot collapse a multi-selection): Ctrl+A, Ctrl+Z /
  Ctrl+Shift+Z / Ctrl+Y, Delete, F2, F / Shift+F, Escape, Enter, arrows.
  Text-entry guard: Delete / Ctrl+Z / Ctrl+Y / F never fire while a `TextBox`
  holds focus.
- Batch delete executes top-level selected Scene IDs in one
  `BeginSceneEdit`/`CommitSceneEdit`; failure cancels the whole batch; the
  result is one Undo step and selection advances to a surviving neighbour.
- Visual selection re-sync: every projection rebuild (reload, structural edit,
  prefab mutation, undo/redo) re-aligns `ListBox.SelectedItems` by stable Scene
  Entity ID, writing the primary row last so anchor and highlight agree.
- Frame Selected frames the aggregate bounds of the top-level selection; single
  selection keeps VP2 behaviour; Enter/double-click/hierarchy `F` all route
  through the same ViewModel command.
- Prefab badges from real backend metadata only (priority `CONFLICT` > `NO-SRC`
  > `RECOVERY` > `OUTDATED` > `OVR` > `PENDING` > `PFX`); plain entities get
  none, legacy-source instances never get `NO-SRC`.
- Hierarchy header publishes a hierarchy-scoped prefab summary computed from the
  same projection pass; it is deliberately not the Inspector instance string.
- Hierarchy context menu exposes create-from-selection / apply-overrides /
  revert-instance, enabled only for real instances.
- Close/Fault teardown clears the shared selection, the hierarchy rows, the
  header summary and the Inspector prefab block (no stale highlight).
- Inspector multi-selection summary reads the shared count and follows the
  primary member's transform.
- Undo/Redo reconcile selection by stable Scene Entity ID, so repeated
  undo/redo keeps a valid, non-stale selection.
- ABI unchanged: **v1.25 / 78 ops**. Scene format unchanged.
- Baselines: new real Debug/Release UIA `EditorIntegrationUITests` 3/3 PASS;
  focused managed suite 38/38 Debug; native `test_bridge` Debug and Release
  PASS; Editor builds 0 errors Debug and Release.
- `UI-VP7 — CLOSED — COMPLETE`. B6 `MeshGuidValue` remains an independent
  known issue.
## UI-VP1-D surface transaction update (2026-11-14)

- Resize and same-size recreate now share one Coordinator request path; no
  second runtime queue.
- Candidate FBO is created independently and validated before commit. Failed
  or stale candidates never modify the active FBO.
- Active ownership and SurfaceGeneration advance as one commit; the old FBO is
  queued for retirement.
- Old surfaces release only after a GPU fence is signaled and CPU/GPU/readback/
  RenderGraph references are zero. Normal frames use non-blocking polling;
  shutdown uses a bounded controlled drain.
- Pick invalidation is now applied only on a committed surface swap, so a failed
  candidate leaves the old surface usable for a subsequent pick.
- Focused Debug evidence: `test_viewport_resize` 17/17 PASS; contract 4/4;
  retirement 2/2; `test_bridge` 175/175; `test_renderer` 24/24.
- Synchronous Pick acquires/releases a scoped surface lease and publishes
  exactly one Coordinator result (Completed/Stale/Failed).
- RenderGraph emits a GraphRetirementTicket (execution id + surface generation)
  after Execute; the bridge retires graph references only when the matching
  ticket completes.
- D-S8a Debug Editor (Direct): project loaded (12 objects / 34 assets), viewport
  responsive, normal window Resize advanced frames and changed viewport size.
- D-S8b Debug Editor (RenderGraph): selected through UIA before injection;
  Recreate committed 1->2 with Signaled-fence release; candidate failure kept
  generation 1/1 and Active Surface; next Resize recovered 1->2. Editor stayed
  responsive (frame 1175, viewport 688x588).
- Debug one-shot control is compiled only under `_DEBUG && !NDEBUG`, consumed
  once, and gated by `EDITOR_BRIDGE_DEBUG_RECREATE_ONCE` /
  `EDITOR_BRIDGE_DEBUG_FAIL_CANDIDATE_ONCE`.
- Real Direct Editor: Recreate advanced generation 0->1, retired and released
  after fence; injected candidate failure kept generation 1/1 and Active FBO,
  published Failed, created no retired record; next Resize recovered 1->2.
- Release: `test_viewport_resize` 15/15 PASS; debug env/event strings absent from
  Release binaries.
- D-S8c Release Editor: launched, loaded 12 objects / 34 assets, rendered,
  resized to 662x548 with advancing frames, closed with normal subsystem
  shutdown and exited.
- Release Camera/Pick: Native `test_bridge` camera + pick lifecycle 5/5 PASS;
  Managed P/Invoke integration 2/2 PASS; Release `test_bridge` 175/175 PASS.
- PICK-01 was later closed in VP3: the transport test now samples a pickable sprite
  pixel, while transport and lease behavior remain unchanged.

## UI-VP2 camera navigation (2026-11-15)

- RMB orbit, MMB pan and wheel dolly validated in the real Debug Editor; focus,
  yaw/pitch and distance persisted through the Camera ABI.
- Frame Selected / Frame All, Perspective/Orthographic (P), standard views and
  clickable orientation gizmo are implemented in the View menu / viewport.
- Camera state persistence restores across Editor sessions.
- Layouts at 916x639 (Compact) and 1400x900 (Standard) keep the viewport and
  orientation gizmo visible.
- Validation: Debug/Release `test_bridge` 175/175, Debug/Release viewport resize
  17/17 / 15/15, managed Release viewport suite 12/12.
- Boundaries: hardware DPI 125/150/200 matrix, marquee and 3D selection remain
  outside VP2. PICK-01 remains VP3 scope.

## UI-VP3 3D picking / shared selection (2026-11-17)

- Production mesh Object-ID pass added for Direct and RenderGraph
  (`mesh_pick.vert` + integer attachment 1 + `RenderObjectIds`).
- CPU ray/AABB broadphase gates the 3D narrowphase; missing rays produce
  `NO_HIT` and no 3D ID draws.
- Pick attachment is cleared before each pick request to prevent stale IDs.
- Viewport pick hits now update the shared `HierarchySelectionService`;
  hierarchy list multi-selection syncs from the shared set.
- Left-click pick runs on release; Ctrl toggles, Shift adds.
- Marquee release submits one precise Region Pick; no per-move readbacks.
- PICK-01 fixed: the transport test no longer samples an arbitrary DebugDraw
  axis pixel; `test_pick_transport` 9/9 Debug/Release.
- Current baselines: `test_bridge` 178/178 Debug/Release, managed focused viewport/selection/ABI 23/23 (Debug/Release), `test_viewport_resize`
  17/17 / 15/15, `test_renderer` 24/24.
- VP3-A is CLOSED for the scoped native and real Editor matrix:
  Direct/RenderGraph multi/overlap/parent-child/hidden and capacity=1
  PICK_BUSY rapid-click behavior PASS. Latest-Wins remains disabled.
- VP3-B is CLOSED with ABI v1.23 / 76 ops:
  `FETCH_VIEWPORT_REGION_PICK_RESULT = 75`; 64B header + stable Scene Entity
  ID array; two-stage header/count then complete delivery; capacity=1 and
  PICK_BUSY shared with point picks. Native region cases cover full/reverse,
  partial/occlusion, hidden, empty, resize-stale, header-only, complete-once,
  and Direct/RenderGraph parity.
- Real Debug Editor precise marquee PASS: L->R and R->L both 2 entities; Ctrl
  toggle 0; Shift add 2; empty clear 0; Direct and RenderGraph; compact resized
  viewport 984x448; hierarchy/Inspector/badge synchronized.
- VP3 later closed hover, viewport outline/multi-highlight and HR3 UIA
  keyboard/add-to-selection; HR3 non-selection features remain PARTIAL.

## UI-VP4 transform gizmo closure (2026-11-17)

- `ViewportGizmoHandles` is the single handle/hit geometry for axes, 32-segment
  rotation rings, XY/XZ/YZ planes, screen-center and X/Y/Z labels.
- Stable Scene Entity ID transforms, World/Local, Center/Pivot, ancestor
  filtering, group Translate/Rotate/Scale and one-drag one-transaction are
  retained; ABI was v1.23 / 76 ops at VP4 closure.
- Actual presentation-FBO depth is read through the existing
  `GET_PRESENTATION_FRAME` fetch op additive mode `arg0=1`, region-capped at
  512x512, bias 0.0008. Occluded samples are not drawn and not hittable.
- Real Debug/Release Editor UIA:
  - single tools/space/labels/undo/redo/Escape/Direct->RenderGraph/compact/
    delete cleanup;
  - multi-selection Center/Pivot/group translate/rotate/scale/undo;
  - plane/center/label handle transactions;
  - real mesh occlusion (`axisEnds=000`, rings/labels hidden) restoring after
    moving the occluder.
- Baselines: VP4 focused 26/26 (22 math + 4 real-editor UIA) Debug/Release;
  focused regression 27/27 Debug/Release; native `test_bridge` Debug/Release
  PASS; `test_pick_transport` / `test_viewport_resize` Debug PASS.
- `UI-VP4 — CLOSED — COMPLETE`. B6 `MeshGuidValue` remains an independent
  known issue.

## UI-VP5 grid/snap closure (2026-11-17)

- Additive Dispatch op `SET_VIEWPORT_GRID = 76`; ABI v1.24 / 77 ops.
- Depth-tested adaptive XZ grid through the shared DebugDraw pass for Direct and
  RenderGraph; base cell size, opacity and visibility mirrored from managed
  `ViewportState`.
- Toolbar grid and independent Translate/Rotate/Scale snap toggles; Viewport tab
  exposes grid size/opacity and snap steps.
- Snap quantizes final translate positions, rotate degrees and scale ratio;
  multi-selection snaps the aggregate pivot and preserves group spacing.
- Real Debug/Release UIA: grid pixels on/off, cell-size pixel delta,
  RenderGraph grid, translate/rotate/scale snap final values, Undo/Redo, and
  multi-selection snap.
- Baselines: combined gizmo + grid/snap focused suite 30/30 Debug/Release
  (23 math + 7 Editor UIA); focused regression 27/27 Debug/Release; native
  `test_bridge` Debug/Release PASS; `test_pick_transport` /
  `test_viewport_resize` Debug PASS.
- `UI-VP5 — CLOSED — COMPLETE`. B6 `MeshGuidValue` remains an independent
  known issue.

## UI-VP6 display/overlay closure (2026-11-17)

- Production Lit view mode only; no Unlit/Wireframe placeholder controls.
- Independent overlays: grid, origin axes, selection/hover, transform gizmo,
  camera/orientation gizmo, mesh bounds and colliders.
- Additive Dispatch op `SET_VIEWPORT_OVERLAYS = 77` (origin/bounds/colliders);
  ABI v1.25 / 78 ops.
- Native overlays render through the shared depth-tested DebugDraw path; bounds
  use mesh world AABBs and colliders use real `ColliderComponent` data.
- Game View hides grid/overlays/selection/gizmos/marquee/toolbar without
  changing Scene data or the shared selection, then restores state on exit.
- Viewport Overlays flyout + Viewport tab controls provide capability-driven
  compact overflow; Physics Debug is withheld (no production physics runtime).
- Real Debug/Release UIA: bounds/collider pixel deltas, RenderGraph collider
  overlay, transform/camera gizmo hide/restore, Game View hide/restore with
  selection retention, Lit-only/no-fake controls, compact overlay entry.
- Baselines: full VP4-VP6 focused suite 31/31 Debug/Release (23 math + 8
  Editor UIA); focused regression 27/27 Debug/Release; native `test_bridge`
  Debug/Release PASS; `test_pick_transport` / `test_viewport_resize` Debug
  PASS.
- `UI-VP6 — CLOSED — COMPLETE`. B6 `MeshGuidValue` remains an independent
  known issue.

## F4 finalization (2026-11-24)

F4-1 (empty-string / null boundary) and F4-2 (selection badge / count sync) are
CLOSED. The acceptance target is the post-refactor Nova editor: `null` text is
rejected at `PropertyDefinition.TryCoerce`, empty and whitespace remain real
values, the hierarchy footer is pruned against the live model, and a workspace
primary echo no longer collapses a local multi-selection. The legacy
UI-Viewport bridge boundary and pending-intent fix are retained and tested as
recorded in `docs/UI-Viewport-F4-Finalization.md`.

Evidence: Nova non-real suite 184/184 in Debug and Release; Nova F4 real UIA
PASS in both configs; legacy focused F4 3/3 in both configs. One interactive
layout-menu test flaked under the full batch and passed standalone on the same
binary; no threshold was relaxed.

**VP-A: FROZEN; UI-VP1/VP2/VP3/VP4/VP5/VP6/VP7/VP8/VP9 CLOSED; F1–F4 CLOSED; B6 CLOSED.**
**UI-VIEWPORT — CLOSED — PRODUCTION READY — FINAL ACCEPTANCE COMPLETE.**

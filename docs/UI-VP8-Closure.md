# UI-VP8 — Performance / Persistence / DPI Closure

**Status**: CLOSED / PASS — ACCEPTED
**Date**: 2026-11-19
**Branch**: `avalonia`
**ABI**: v1.25 / 78 ops (unchanged; VP8 added no operations)
**Scene format**: unchanged (Scene v2 preserved; the serializer was not touched)
**Contract**: `docs/UI-VP8-Performance-Persistence-DPI-Contract.md`

## Delivered

VP8 is an **acceptance** phase: every claim below is backed by a gate that runs
a real editor process and reads its evidence through OS UI Automation, the OS
input stack and OS performance counters. Nothing is estimated.

### VP8-A — DPI

- `ViewportFramePresenter` creates the `WriteableBitmap` at `96 × RenderScaling`
  DPI and rebuilds it on a size **or** DPI change; receipts carry `Scale`,
  `DisplayWidthDip`, `DisplayHeightDip`, `IsDipExact`.
- `TopLevel.ScalingChanged` is wired (and unsubscribed on close), so a DPI
  change that leaves the DIP layout identical still produces a new
  framebuffer.
- Point pick, marquee region pick and gizmo hit testing all map in **DIP**
  (`DisplayedDipSize`); gizmo depth occlusion converts DIP → frame pixels
  explicitly at the surface scale.
- `RequestPickAtPoint` fails closed when the bitmap DPI and the control scaling
  disagree — that pair can only produce a wrong hit.

### VP8-B — Persistence

- Separate, schema-versioned `viewport_workspace.json`
  (`AVALONIA_VIEWPORT_WORKSPACE_PATH`) holding gizmo tool / space / pivot,
  grid visibility / size / opacity, translate/rotate/scale snap enable + step
  and the display toggles. Camera and layout keep their own stores; window
  `X`/`Y` became nullable in `LayoutState`.
- Transient state is **not** persisted: hover, the selection set and an
  in-progress gizmo drag cannot resurrect an unconfirmed edit after restart.
- Real defect found and fixed: `ViewportWorkspaceHints` was a stale derived
  snapshot that never moved when the user changed a preference, so any
  "restart remembers my settings" evidence would have been untrustworthy.
  `RaiseWorkspaceHints()` now runs on every durable setter.

### VP8-C — Performance

- `FrameTelemetry.Measure(...)` wraps the seven production spans: `present`,
  `pick.point`, `pick.region`, `hover`, `outline`, `gizmo.hit`,
  `grid.publish`; `RingCapacity = 512`.
- The published hint carries both `n` (samples in the ring) and `r` (records
  since process start). Together they let the gate prove the ring holds
  **only** measurement-segment samples: for the every-frame span, `r` must grow
  by at least the ring capacity during the segment.
- Publication is throttled to every 15 frames so the measurement surface does
  not become a material part of the load it measures.

### VP8-D — Stability

- Product evidence: `ViewportStabilityHints` (`frame`, `native`, `pump`,
  `pfail`, `gen`, `probe`/`probeSize`/`rbOk`, `alloc`, `glfw`, `acc`, `edit`,
  `emg`/`tdown`, `resize`, `surf`, `ents`), plus `ViewportFrameStats`.
- OS evidence: `ProcessResourceProbe` reads `\GPU Process Memory(pid_…)\Local Usage`
  through `PdhExpandWildCardPathW` + explicit-instance
  `PdhGetFormattedCounterValue`, plus working set / private bytes / handles /
  threads.

Three real measurement defects were found and fixed while building this gate
(all in the harness/probe, none in the product):

1. `resize={d}/{r}` is slash-separated but was parsed with the `x`-pair parser,
   so it silently read `0/0`.
2. `PdhGetFormattedCounterArrayW` on the GPU wildcard counter returns garbage
   (values such as `3.2e16` and negatives) while the explicit instance path is
   exact and stable; the probe now expands the wildcard path and reads one
   explicit counter per instance, rejecting negative values instead of summing.
3. `edit=a/e/f` counts only graphics-deferred ops (pick / assign-sprite /
   frame fetch); scene create/delete execute synchronously and never enter that
   queue. Scene-edit evidence is the `ents` migration plus `acc` growth.

Two real harness defects were also fixed in the gates themselves, plus one that
was destroying the state under test:

4. Closing a project rebuilds the window's automation tree; the previously
   cached `AutomationElement` goes stale and `FindFirst` returns `null`
   forever, which looked like "the Open button vanished". `RefreshMainWindow`
   re-acquires the same HWND's window peer after every close.
5. `GizmoScreenHints` is rewritten every frame and is deliberately cleared for
   one frame when a host operation transiently fails, so a single read can
   observe "no axis label". `WaitForGizmoLabels` waits for the product to
   report labels, matching the existing `WaitForGizmoOrigin` convention.
6. The same race applies to `HierarchySelectionCountBadge`. The VP8-C driver
   originally re-selected item 0 whenever one read came back unparseable, which
   silently collapsed an 8-object marquee selection to 1 and quietly invalidated
   the "multi-object" half of the ratio comparison — the gate was destroying the
   state it was supposed to measure. It now polls for a parseable count, fails
   if none ever appears, and therefore can only re-select when the product
   explicitly reports **zero** entities.

One **cross-gate** defect was introduced by VP8-B itself and fixed in the same
phase: `viewport_workspace.json` defaults to the real user configuration
directory, and six older gate files construct their own `ProcessStartInfo`
instead of going through `ViewportUiHarness` (`B6MeshEditorUITests`,
`EditorIntegrationUITests`, `ManagedImportE2ETests`,
`P5F1MRendererSelectionUITests`, `T6ConsoleUITests`, `ViewportGizmoUITests`
— the last one hosting the VP4 gizmo, VP5 grid and VP6 overlay gates). Those
gates therefore started on preferences written by a *previous* gate, i.e.
`GridSize=2`, `CoordinateSpace=Local`, `BoundsOverlay=false`, `ColliderOverlay=false`,
and their "start from the default, change it, observe the change" assertions
failed for that reason:
`space toggle reports Local`, `larger grid cells reduce rendered grid pixels:
14913 vs 14913` (2 → 2 is a no-op) and `mesh bounds overlay adds pixels: 157544
vs 159317` (the toggle *removed* an already-enabled overlay).

All six launch helpers now point `AVALONIA_VIEWPORT_WORKSPACE_PATH` at their own
scratch directory, next to the layout and camera stores they already isolated.
This is a test-isolation bug, not a product regression: with the stray user-level
file removed the affected gates pass, and the product correctly remembering
preferences is precisely what VP8-B delivers.

## Evidence — VP8-A DPI matrix

Both configurations produce the identical invariant set. `px = dip × scale`,
`bmpDpi = 96 × scale`, `exact=1`, `overflow=0x0` at every step; the pick
boundary is measured with the **real OS cursor** and converted to DIP.

| Step | Window scale | px | dip | bmpDpi | exact | overflow | Pick boundary (DIP) | Drift |
|---|---|---|---|---|---|---|---|---|
| 100 % | 1.00 | 624×369 | 624×369 | 96×96 | 1 | 0×0 | 42.5 | reference |
| 125 % | 1.25 | 783×462 | 626.4×369.6 | 120×120 | 1 | 0×0 | 43.5 | 1 DIP |
| 150 % | 1.50 | 937×555 | 624.667×370 | 144×144 | 1 | 0×0 | 43.5 | 1 DIP |
| 175 % | 1.75 | 1096×650 | 626.286×371.429 | 168×168 | 1 | 0×0 | 43.5 | 1 DIP |
| 200 % | 2.00 | 1254×745 | 627×372.5 | 192×192 | 1 | 0×0 | 42.5 | 0 DIP |

Tolerance is 6 DIP; the observed maximum is 1 DIP. The centre hit converges on
the same DIP point at every scale (`(573,296)` at 100 %, `(572.8,296)` at
125 %, `(572.7,296)` at 150 %, `(572.6,295.4)` at 175 %, `(573,296)` at 200 %),
and the presented frame id advances at every step (surface really rebuilt).
The original scaling was captured before the run and restored afterwards,
re-read as `rel=-2` (100 %).

## Evidence — VP8-B persistence

`WorkspacePreferences_survive_restart_and_never_persist_transient_state` sets
eight preferences that all differ from their defaults through **real toolbar
controls**, verifies the evidence surface moves immediately, kills the process,
inspects the written JSON, relaunches, and reads the state back from the UI
itself and from the checkbox toggles.

- All eight preferences round-trip (tool 1, space 1, pivot 1, grid off,
  three snaps on, camera gizmo off, bounds on).
- The on-disk file carries `"SchemaVersion":1` and contains none of
  `MouseCaptured`, `GizmoDragActive`, `MarqueeActive`, `PendingPick`,
  `ActiveGizmoEntityId`, `Hover`, `HoveredEntityId`, `SelectedEntityIds`,
  `SelectionOutlineIds`, `Camera`, `GameViewActive`, `Interaction`.
- After restart the saved scene reloads (entity present) while the selection
  badge reads `0` — project content returns, interaction state does not.
- Closing the project does not reset the preferences.
- `Corrupt_workspace_config_recovers_to_defaults_without_crashing` proves
  malformed configuration falls back to defaults instead of failing launch.

Debug and Release both PASS. `ViewportPersistenceAndTelemetryTests` 11/11 PASS
in **both** configurations (run inside the unfiltered suites) covers the store
round-trip, clamping of out-of-range values, unknown-version recovery, the frozen
hint format, the fixed-capacity ring and the exact required span names.

## Evidence — VP8-C performance

All numbers are `p50/p95/max` in milliseconds from production ring samples.

Debug (`Every_interaction_span_reports_real_percentiles_within_budget`,
final re-run):

```
present(n=512,p50=3.998,p95=4.947,max=6.365,r=1155)
pick.point(n=8,p50=0.079,p95=0.447,max=0.447,r=8)
pick.region(n=8,p50=0.093,p95=0.481,max=0.481,r=8)
hover(n=61,p50=0.001,p95=0.001,max=0.127,r=61)
outline(n=18,p50=0.012,p95=1.857,max=1.857,r=18)
gizmo.hit(n=9,p50=0.008,p95=1.079,max=1.079,r=9)
grid.publish(n=11,p50=0.133,p95=0.576,max=0.576,r=11)
```

Release (same gate, final matrix run):

```
present(n=512,p50=1.318,p95=1.615,max=1.955,r=1215)
pick.point(n=8,p50=0.011,p95=0.499,max=0.499,r=8)
pick.region(n=8,p50=0.016,p95=0.19,max=0.19,r=8)
hover(n=62,p50=0.001,p95=0.001,max=0.1,r=62)
outline(n=18,p50=0.008,p95=1.747,max=1.747,r=18)
gizmo.hit(n=9,p50=0.01,p95=0.82,max=0.82,r=9)
grid.publish(n=11,p50=0.035,p95=0.444,max=0.444,r=11)
```

Ring purity is proved per run: `present` recorded `+765` (Debug gate set) and
`+750` (Debug re-run) / `+810` (Release final) records across segments spanning
`frames 399→1153`, `412→1154` and `419→1224` respectively — more than the
512-sample capacity in every case, so every sample still in the ring was
produced during the measurement segment.

Multi-object relative baseline (8 entities vs 1, same machine, same build):

| Config | Span | single p95 | multi p95 | ratio (cap 4×) |
|---|---|---|---|---|
| Debug | `gizmo.hit` | 1.354 | 0.946 | 0.70 |
| Debug | `outline` | 2.596 | 2.142 | 0.83 |
| Release | `gizmo.hit` | 0.814 | 0.818 | 1.00 |
| Release | `outline` | 1.605 | 1.747 | 1.09 |

Across repeated runs the ratio stays between 0.70× and 1.21× — selection size
does not scale interaction cost. Release vs Debug presentation (cap 3×):

| Config | present p50 | present p95 | max |
|---|---|---|---|
| Debug | 3.46 – 4.035 | 4.688 – 5.438 | 6.365 – 15.56 |
| Release | 1.203 – 1.318 | 1.529 – 1.615 | 1.955 – 2.424 |

Across the paired runs Release is 2.1–2.9× faster than Debug on `present` p50
and 2.5–3.1× on p95 — the 3× cap is a *not-worse* bound, and the shipping build
lands on the faster side of it, not merely inside it.

## Evidence — VP8-D stability

Churn (`Repeated_resize_renderer_and_edit_churn_keeps_resources_bounded`):
one warm-up cycle, then 8 identical cycles of absolute-size resize
(1260×745 ↔ 1340×800 outer, both inside the `Standard` layout band) →
Direct/RenderGraph toggle → create/delete/undo/redo, sampled after each cycle.

| Config | GPU start → end | Growth (cap 96 MB) | WS start → end | Growth (cap 220 MB) |
|---|---|---|---|---|
| Debug | 173 735 936 → 202 936 320 | +27.9 MB | 776 642 560 → 804 470 784 | +26.5 MB |
| Release | 171 773 952 → 202 190 848 | +29.0 MB | 646 926 336 → 655 106 048 | +7.8 MB |

Handles grew `810→818` (Debug) and `772→779` (Release), cap +120; threads
stayed flat at `52` (Debug) and `46` (Release), cap +8. Final evidence surface
both configs: `pfail=0`, `gen=1`, `probe=1 64x64`, `rbOk=1`, `alloc=1`,
`glfw=1/1/0`, `late=0`, `acc=19`, `edit=0/0/0`, `emg=0`, `tdown=0`,
`resize=9/0`, `surf=738x420` (the resized surface, checked ±4 px against the
real `ViewportImageScreenRect`), `ents=4` after create/delete/undo/redo.

Note the GPU curve is not monotonic (peak at cycle 7, trough at cycle 4):
driver-side deferred reclamation of retired presentation targets dominates the
per-cycle delta, which is exactly why the cap is 96 MB rather than a per-cycle
budget. Over the longer 8-cycle window the trend is bounded in both configs.

Lifecycle
(`Close_and_reopen_cycles_keep_glfw_lifetime_and_restore_rendering`): two
close/reopen cycles via real `File → _Close` and a real click on the toolbar
open button.

- Debug: cycle 0 `frame=60 surf=624x369 ents=10 gen=3`; cycle 1 `frame=105
  gen=5`; final exit code 0.
- Release: identical shape (`gen=3` then `gen=5`, `ents=10`, `surf=624x369`),
  exit code 0.
- Per-cycle invariants: frames stop after close (frame id unchanged for ≥6×150 ms,
  observed, not assumed), frames resume after reopen, hierarchy projection and
  selection badge clear on close, GLFW users/init/terminate unchanged
  (`1/1/0` — no GL re-init on close), probe GL name reused, `alloc=1`,
  `pfail=0`, no emergency/teardown failure, generation advances exactly +2
  (one close + one committed open).

## Evidence — gate matrix

| Gate | Debug | Release |
|---|---|---|
| `ViewportDpiMatrixUITests` (1) | PASS (1 m 02 s) | PASS (1 m 00 s) |
| `ViewportPersistenceUITests` (2) | 2/2 PASS (11 s + 2 s) | 2/2 PASS (11 s + 2 s) |
| `ViewportPerformanceUITests` (3) | 3/3 PASS (45 s + 7 m 25 s + 41 s) | 3/3 PASS (44 s + 5 m 57 s + 41 s) |
| `ViewportStabilityUITests` (2) | 2/2 PASS (37 s + 12 s) | 2/2 PASS (32 s + 11 s) |
| `ViewportPersistenceAndTelemetryTests` (11) | 11/11 PASS | 11/11 PASS |

Debug VP8 gate set: 8/8 PASS in 12 m 58 s (`vp8_debug_all.log`), perf gates
re-confirmed 3/3 in 10 m 01 s after the `WaitForGizmoLabels` correction, and
every VP8 gate also passed inside the unfiltered 97-test suite
(`vp8_full_debug3.log`). Release VP8 gate set: 8/8 PASS in 10 m 32 s
(`vp8_release_final.log`), with per-step DPI evidence identical to Debug and
`gen=3 → 5` lifecycle on both cycles; likewise green inside the unfiltered
Release suite (`vp8_full_release.log`).

Native baseline re-run after the harness edits (unchanged engine, so this
confirms VP8 touched no native behaviour):
`cmake --build build/Debug --target test_bridge` then
`ctest -C Debug -R '^test_bridge$'` → PASS 39.5 s;
`ctest -C Release -R '^test_bridge$'` → PASS 1 m 49.7 s.
The `ctest` runs need the matching OpenAL build on `PATH`
(`build/Debug/third_party/openal-soft/{Debug,Release}`), otherwise the process
exits `0xc0000135` (missing DLL) — an environment issue, not a test failure.

## Evidence — full regression (final binaries)

The two configurations were rebuilt from the final sources and the whole managed
suite was run with no `--filter`, so VP8 did not ship on a gate-only green.

| Config | Total | Passed | Failed | Time |
|---|---|---|---|---|
| Debug | 97 | 96 | 1 | 17 m 02 s |
| Release | 97 | 96 | 1 | 14 m 51 s |

Both runs executed every VP8 gate (DPI matrix, both persistence gates, all three
performance gates, churn and lifecycle) inside the same unfiltered suite, so the
matrix below and the full-suite result come from the same binaries.

The single failure in both configurations is `B6 Mesh_..._after_editor_restart`
(`System.TimeoutException: timeout waiting for MeshGuidValue == …`), the
independent known B6 `MeshGuidValue` issue carried since before this phase. It
is unrelated to DPI, persistence, telemetry or stability and is not a VP8
deliverable.

Three full-suite failures found on the way were genuine **test-isolation**
defects introduced by VP8-B and fixed in this phase (see the cross-gate item
above): VP4 `Gizmo_translate_rotate_scale_…` (`space toggle reports Local`), VP5
`Grid_toggle_size_opacity_and_renderer_paths` (`larger grid cells reduce
rendered grid pixels: 14913 vs 14913`), VP6
`Overlays_and_game_view_hide_real_editor_layers` (`mesh bounds overlay adds
pixels: 157544 vs 159317`). All three pass once every launch helper isolates
`AVALONIA_VIEWPORT_WORKSPACE_PATH`.

## Boundaries

- No ABI change: no new export, status code or packet layout; `ENGINE_HOST_ABI_VERSION`
  stays `v1.25` with `ENGINE_HOST_OP_COUNT = 78`.
- No scene-format change: `SceneSerializerV1` was not modified
  (`kFormatVersion = 2` unchanged); no compatibility defect was found.
- The DPI matrix runs on the primary display path only (single active display
  configuration). Multi-monitor per-window DPI is out of scope.
- VP8-D resize ladder deliberately stays inside the `Standard` layout band;
  crossing into `Compact` is a different layout branch, not a resource
  question.
- `B6 MeshGuidValue` timeout remains an independent known issue.
- VP1–VP7 remain CLOSED and were not reopened.

`UI-VP8 — CLOSED — COMPLETE — DPI, WORKSPACE PERSISTENCE AND PERFORMANCE /
STABILITY ACCEPTED ON REAL MEASUREMENT`

## Post-closure addendum (2026-11-21)

After VP9 closed, `Multi_object_interaction_cost_stays_within_ratio_of_single_object`
began failing intermittently in isolated cold-start runs while the product state
denied every reported cause. Five gate defects were found and fixed
(AutomationId refresh/fallback, silent tab-switch failure, undiagnosable toolbar
clicks, unparseable-passes for `tool`/selection badge, and a gizmo dolly
positive-feedback loop). One separately approved product defect was also fixed
(the hierarchy selection-synchronisation loop). Thresholds, iteration counts and
measurement windows are unchanged; ABI and scene format are untouched.

Evidence, isolated and combined, in both configurations, on hash-pinned final
binaries: `docs/UI-VP8-Performance-Gate-Hardening.md`. The numbers in this
document remain the VP8 acceptance record and are not superseded by that phase.

## B6 follow-up (2026-11-21, after this closure)

The `B6 MeshGuidValue` timeout recorded above as an independent known issue has
been **closed** by a four-line native fix in `EngineHost::FetchCapacityForOp`
(fetch ops 71/72 were never registered, so the inspector could not see a Mesh
component). No threshold, timeout, retry, test source or ABI element changed.
Full suite is now `98 / 98 / 0` in both configurations. Record:
`docs/UI-Viewport-F2-B6-AddMesh-Chain-Trace.md`. This closure's own numbers are
untouched by that fix — it did not touch any viewport path.



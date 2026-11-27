# UI-VP8 Performance Gate Hardening — Closure Record

**Status**: CLOSED / PASS — ACCEPTED (five gate defects found and fixed; final isolated and combined runs green in both configurations)
**Date**: 2026-11-21
**Branch**: `avalonia`
**Decision**: `UI-VP8 Performance Gate Hardening / Decision: A — APPROVED`
**ABI**: v1.25 / 78 ops (unchanged; this phase added no operation)
**Scene format**: unchanged (`kFormatVersion = 2`; the serializer was not touched)
**Covers**: `ViewportPerformanceUITests` (`Multi_object_interaction_cost_stays_within_ratio_of_single_object`,
`Every_interaction_span_reports_real_percentiles_within_budget`,
`Release_presentation_cost_is_not_worse_than_debug_beyond_ratio`)

## Why this phase exists

After the VP9 closure, `Multi_object_interaction_cost_stays_within_ratio_of_single_object`
failed in **four separate cold-start runs, each at a different place**:

| Run | Failure point | Reported error |
|---|---|---|
| Debug (three-class batch) | `EnsureSelectTool` · end of `WarmUp` | `timeout waiting for the select tool is active` |
| Release (three-class batch) | `BurstHover` · measurement segment | `ViewportImage is not in the UIA tree` |
| Debug (standalone) | `BurstOutline` · middle of `WarmUp` | `timeout waiting for SelectionOutlineCheck enabled` |
| Debug (standalone, after refresh was added) | `ReadMeshProjectedCentre` | `timeout waiting for GizmoSelectBtn enabled` |

All four are the **same class**: an AutomationId lookup returns nothing. They are
not numeric assertion failures, and the product denied every one of them —
`viewport_workspace.json` in the preserved multi-object scratch still recorded
`"Tool":0`, i.e. the tool *was* Select.

The mechanism is already documented in the repository from VP8 itself: Avalonia
rebuilds the window's automation tree when panels are re-created, and a cached
`AutomationElement` then degrades into a stale reference whose `FindFirst`
returns `null` forever. `ViewportUiHarness.RefreshMainWindow` exists for exactly
that reason, but `ViewportPerformanceUITests` **never called it** — `MeasureSession`
captured the root once and reused it across a marquee drag, 8 hovers, 6 clicks,
12 axis-handle clicks and several wheel dollies.

The pre-existing passing result in the previous full suite did not contradict
this: a full suite warms the window and the UIA cache through earlier tests,
while a standalone run is the cold-start path.

A second, independent defect made the failures hard to read:
`BurstOutline` called `ViewportUiHarness.SelectBottomTab(root, "Viewport")` and
discarded its `bool` result. When the tab switch failed, `SelectionOutlineCheck`
(located only on that tab) was simply absent, and "the tab did not switch" was
reported as "the control does not exist" — a false-evidence path.

## Changes made

### Gate infrastructure (`ViewportUiHarness.cs`)

- `RefreshMainWindowStrict(current, process, stage)` — returns the live top-level
  window for that process or **throws**, listing the visible top-level windows and
  the stage name. It never falls back to the stale element.
- `SelectBottomTabStrict(root, name, stage)` — throws when the tab is absent **or**
  when `SelectionItemPattern.IsSelected` never becomes true, and reports the
  available tab names. The bool-returning `SelectBottomTab` is kept unchanged for
  the other suites.
- `ClickWhenEnabledStrict(root, automationId, toolbarAutomationId, stage)` +
  `DescribeToolbar(...)` — on timeout the message carries the UIA state of every
  button in the toolbar (`automationId`, `enabled`, `offscreen`, `rect`), so
  "not in the tree" and "in the tree but disabled" can be told apart.

### Gate driver (`ViewportPerformanceUITests.cs`)

- `SessionRoot` holder: `Refresh(stage)` at the start of **every** driving stage,
  with `refreshes=` / `failures=` counters and a closing
  `root refresh summary` line. `MeasureSession`, `MeasurePresent` and the
  single-object gate all take their root from it.
- `BurstOutline` switches to **Viewport** strictly and returns to **Console**
  strictly; both log `tab switch ok`.
- `EnsureSelectTool` accepts only a **parseable** `tool` that equals `0`. Empty
  and unparseable reads re-poll with a fresh root instead of being treated as
  "already Select"; the failure message carries the last raw hints text.
- `WaitForSelectionBadge` replaces the inline `== expected` wait: only a
  parseable integer equal to the expected count passes, and it logs
  `raw/parsed/expected`. A single unreadable sample can no longer collapse an
  8-object marquee selection to 1.
- `ReadMeshProjectedCentre` and `EnsureSelectionAndTool` refresh before each
  toolbar click and use the strict tool-button wrapper.

**Thresholds, iteration counts, hop counts and measurement windows are
unchanged.** No product code was touched for this part of the phase.

### Product defect found and fixed (approved separately as decision A)

While investigating the failures the user reported that the hierarchy rows
**kept jumping up and down after a select-all**. The root cause was a real
product defect, not a gate artefact:

`SyncHierarchySelectionFromVm` re-posted itself from its own `Dispatcher.Post`
callback (it cleared `_hierarchySyncPosted` and then called the method again),
forming an **unbounded background loop**. Every iteration cleared and rewrote
`ListBox.SelectedItems` and called `ScrollIntoView`, so a multi-row selection
oscillated continuously.

Fix (`MainWindow.axaml.cs`, `MainWindow.axaml`):

- `SyncHierarchySelectionFromVmCore()` performs one synchronisation pass and does
  **not** re-post; the one-shot background pass calls *Core*, so the loop
  terminates after a single retry.
- `ScrollIntoView` runs only when the primary row's `SceneId` actually changes
  (`_scrolledHierarchySceneId`), not on every synchronisation.
- `OnHierarchyAnchorChanged` records the scrolled target so the two paths cannot
  fight each other.
- `HierarchyList` gets `AutoScrollToSelectedItem="False"`, so selecting rows does
  not itself move the scroll offset.

This is presentation-only: selection state, primary/anchor semantics and the
ProjectionChanged contract are untouched.

### Fifth gate defect: the gizmo dolly feedback loop (found on the frozen binaries)

After the first green runs, a final standalone Release re-run on the **same
frozen binaries** failed at `measure.gizmo.label-10` with
`no axis label is visible`. That is not flakiness to be re-run away — it is a
gate defect that the earlier greens happened not to hit.

| Observation | Real meaning | Correct response |
|---|---|---|
| `GizmoScreenHints` empty / not `visible;` | the gizmo was **not drawn** (tool, selection or a transient overlay failure) | re-establish Translate + selection |
| `visible;` but no `labelN=` | axis ends are **occluded** by the entity — correct depth semantics (`axisEnds=000`) | dolly back, with a bounded budget |

Because the old code dollied back 2 notches up to 4 times for **either** cause,
a single transient empty read cost 8 notches. Inside a 10-iteration burst
(`measure.gizmo.label-0 … label-10`) those accumulated: the preserved scratch
`engine_vp8perf8_60eadb4db18a46a5ab18030f643d89a1` records
`viewport_camera.json` at `"Distance":115.24716` (`Yaw 45 / Pitch -30`). At that
distance the 8-entity quad is a few dozen pixels, so the axis ends are
**deterministically** occluded and every later poll dollies further back — a
positive-feedback loop that turns a one-off transient into a guaranteed failure.
Nothing about the product was wrong: `viewport_workspace.json` in the same
scratch still shows `"Tool":1` and selection intact.

Fix (gate only, in `BurstGizmoHit` + a new `EnsureGizmoLabels`):

- The two cases are separated before any camera motion. Missing overlay re-arms
  `EnsureSelectionAndTool`; only genuine occlusion (`visible;` without labels)
  dollies back.
- Dolly motion has a **budget for the whole burst** (`GizmoDollyNotchBudget = 8`
  notches), not per poll, so the loop cannot compound across iterations.
- Exhausting the budget fails with the real diagnosis — "axis ends stay occluded
  after N dolly notches … the gizmo is drawn, so this is real occlusion" — plus
  a one-shot dump of `ViewportWorkspaceHints`, `ViewportCameraHints`,
  `ViewportStabilityHints`, `HierarchySelectionCountBadge` and
  `ViewportFrameStats`, instead of the old bare `hints` string.

Thresholds, iteration counts (10 gizmo clicks) and measurement windows are
unchanged; the gate still measures the same product spans.

## Verification

Order followed exactly as approved: rebuild → **isolated** Debug → **isolated**
Release → three-class scope combination in both configurations. Because the
fifth defect above was found after the first greens, the entire sequence was
**re-run from scratch on the final sources**. The binaries that produced the
numbers below are pinned by hash, and a rebuild after the last source edit
reproduced them byte-identically
(`EditorAvalonia.IntegrationTests.dll` SHA-256
`E9143C68…DADFBB9` Debug / `398F0FC1…ED1BA7F9` Release); `AvaloniaEditor.exe`
was unchanged throughout (Debug `05:25:47`, Release `05:25:48`), since no product
file changed during this phase's re-run.

> **Later binary drift, not a re-measurement.** After this phase closed, the F2
> B6 fix rebuilt the native bridge: `EditorBridge.dll` is now `16AEB761…`
> (Debug, `10:12:15`) / `046E441B…` (Release, `10:12:58`). `AvaloniaEditor.exe`
> stayed at `05:25:47 / 05:25:48` and the test DLLs kept
> `E9143C68… / 398F0FC1…` — i.e. **no product or test source moved**. The
> numbers in this document are the VP8 acceptance record for the gates as they
> were measured; they are not restated or retuned by F2
> (`docs/UI-Viewport-F2-B6-AddMesh-Chain-Trace.md` §5.5–§5.6 records the
> post-fix gate re-run separately, with its own values).

### Isolated cold-start runs (no preceding test warms the window)

| Config | Result | Test time | Total | Refresh summary |
|---|---|---|---|---|
| Debug | **PASS** | 1 m 37 s | 1 m 38 s | `41 / 0` ×2 |
| Release | **PASS** | 1 m 44 s | 1 m 46 s | `41 / 0` ×2 |

Both sessions reported `refreshes=41 failures=0` for the single-object and the
multi-object session, so no driving stage ever had to fall back or abort.
`41` is the count of driving stages per session, not a retry count.

### Required evidence

| Item | Debug | Release |
|---|---|---|
| Root refresh count / failures | `41 / 0` (single), `41 / 0` (multi) | `41 / 0`, `41 / 0` |
| Tab switch results | `Console`, `Viewport`, `Console` ×2 (warmup + measure) — all `tab switch ok` | identical |
| `tool` read / parse | `raw='1' parsed=1`, then `raw='0' parsed=0` | identical |
| Selection badge | single `raw='1' parsed=1 expected=1`, multi `raw='8' parsed=8 expected=8` | identical |

### Three-class scope combination (`ViewportIntegrationUITests` + `ViewportDpiMatrixUITests` + `ViewportPerformanceUITests`)

Final run, both configurations, same binaries as the isolated runs:

| Test | Debug | Release |
|---|---|---|
| `Integrated_viewport_matrix_end_to_end` | PASS 2 m 21 s | PASS 2 m 15 s |
| `Dpi_matrix_keeps_frame_geometry_and_pick_boundary_scale_invariant` | PASS 1 m 26 s | PASS 1 m 19 s |
| `Multi_object_interaction_cost_stays_within_ratio_of_single_object` | PASS 1 m 25 s | PASS 1 m 20 s |
| `Every_interaction_span_reports_real_percentiles_within_budget` | PASS 44 s | PASS 43 s |
| `Release_presentation_cost_is_not_worse_than_debug_beyond_ratio` | PASS 49 s | PASS 50 s |
| **Total** | **5/5 PASS**, 6 m 48 s | **5/5 PASS**, 6 m 30 s |

Refresh summaries inside those runs: full-checklist session `36 / 0`,
single `41 / 0`, multi `41 / 0`, presentation `2 / 0`, Debug↔Release `2 / 0`.

The first green round (before the fifth defect was found) is kept for the record
but is **not** the acceptance basis: Debug `5/5 PASS` 8 m 49 s, Release
`5/5 PASS` 7 m 01 s.

### Numerical evidence (thresholds unchanged)

Multi-object relative baseline (cap 4×), final run:

| Config | Span | single p95 | multi p95 | ratio |
|---|---|---|---|---|
| Debug (isolated) | `gizmo.hit` | 0.972 | 1.760 | 1.81 |
| Debug (isolated) | `outline` | 1.853 | 2.930 | 1.58 |
| Release (isolated) | `gizmo.hit` | 0.934 | 1.283 | 1.37 |
| Release (isolated) | `outline` | 4.220 | 2.310 | 0.55 |
| Debug (in 5/5 scope) | `gizmo.hit` / `outline` | — | — | 1.81 / 1.58 |
| Release (in 5/5 scope) | `gizmo.hit` / `outline` | — | — | 1.73 / 0.78 |

Across all runs of this phase the ratio stayed between `0.55×` and `1.81×` —
still far below the unchanged 4× cap. `present` on the final runs (Debug)
`p50 3.231 – 4.688`, `p95 3.777 – 6.437`; (Release) `p50 1.223 – 2.058`,
`p95 1.569 – 2.774`. Every span stays orders of magnitude inside its generous
cap; ring purity was re-proved per run (`present` recorded `+525 … +645` against
a 512-sample capacity, and `WaitForPresentRingPurity` fails if the ring holds
samples from outside the measurement window).

### VP9 evidence reproduced unchanged

The integrated matrix still reports the same geometry and pixel evidence as the
VP9 closure, i.e. this phase did not disturb anything it did not own:

```
camera focus=-1.8,-0.8,0 distance=18.823 yaw=69 pitch=-30
nonClear(lit/gridOff/gridOn/game)=48423/31341/48423/31341
changed(outline/outlineBack/gizmo/gizmoGone/multi)=18017/17963/2883/2937/1649
layoutBands=Compact:81655px | Wide:90511px | Standard:50097px  exact=1
```

DPI matrix: reference `42.5 dip` at 100 %, then
`43.5 / 43.5 / 43.5 / 42.5` (drift `1/1/1/0` dip) — inside the 6 DIP tolerance,
unchanged from the VP9 record.

## Boundaries

- No ABI change: no new export, status code or packet layout;
  `ENGINE_HOST_ABI_VERSION` stays `v1.25`, `ENGINE_HOST_OP_COUNT = 78`.
- No scene-format change: `SceneSerializerV1` untouched, `kFormatVersion = 2`.
- No performance threshold, iteration count, hop count or measurement window was
  changed — the hardening only guarantees the driver can **reach** the stages it
  already drove.
- The only product-side edit is the hierarchy selection-synchronisation fix
  described above (presentation only, separately approved as decision A).
- Five gate defects were fixed (`RefreshMainWindowStrict`, strict tab switching,
  strict toolbar click + toolbar dump, parseable `tool`/badge reads, bounded
  gizmo dolly with cause separation). None of them changes what is measured;
  each one only prevents the driver from mis-driving or mis-reporting.
- VP1–VP7 and VP9 remain CLOSED and were not reopened; no P8 / UI-R frozen
  contract was modified.
- `B6 MeshGuidValue` remains an independent known issue and is **not** closed or
  affected by this phase.
  (Follow-up 2026-11-21, after this closure: B6 was root-caused and closed by a
  four-line native capacity-table fix in `EngineHost::FetchCapacityForOp`
  (fetch ops 71/72); full suite became `98/98` in both configurations. Record:
  `docs/UI-Viewport-F2-B6-AddMesh-Chain-Trace.md`.)
- Everything in this phase is **uncommitted**; the three dirty submodules
  (`third_party/d3d12ma`, `openal-soft`, `vma`) are preserved as-is.

`UI-VP8 Performance Gate Hardening — CLOSED — PASS — ACCEPTED ON REAL MEASUREMENT
IN BOTH CONFIGURATIONS, ISOLATED AND COMBINED`

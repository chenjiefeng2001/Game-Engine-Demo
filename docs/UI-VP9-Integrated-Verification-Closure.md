# UI-VP9 — Integrated Verification Closure

**Status**: CLOSED / PASS — ACCEPTED
**Date**: 2026-11-21 (final dual-configuration evidence run)
**Branch**: `avalonia`
**ABI**: v1.25 / 78 ops (unchanged; VP9 added no operations)
**Scene format**: unchanged (Scene v2 preserved; `SceneSerializerV1` was not touched)
**Contract**: `docs/UI-VP-A-Viewport-Contract.md` §9

## Delivered

VP9 is an **integration** phase, not a re-run of VP1–VP8. It exists because
"each phase passes its own gate" does not prove "the phases still hold when
chained in one session": after `F` reframes the camera does the pick still
land on the entity it names? After a snap drag, does Undo restore the *original*
value? Does a RenderGraph pick agree with a Direct pick on the same pixel?
Those cross-boundary questions are only answerable inside a single continuous
editor session.

The deliverable is one matrix, `Integrated_viewport_matrix_end_to_end`
(`tests/EditorAvalonia.IntegrationTests/ViewportIntegrationUITests.cs`), which
runs a real editor process and drives it exclusively through
`ViewportUiHarness`: real OS input (`RealClickAt`, `RealDragFromTo`,
`RealDragWithButton`, `RealPanFromTo`, `RealWheelAt`, `RealCancelDrag`,
`RealHoverAt`, `PressKey`) inside `PER_MONITOR_AWARE_V2`, and every assertion
reads a value the product itself publishes (`ViewportCameraHints`,
`ViewportPickHints`, `ViewportWorkspaceHints`, `ViewportChromeHints`,
`GizmoScreenHints`, `ViewportStabilityHints`, `ViewportDpiHints`,
`ViewportPerfHints`, `ViewportFrameStats`). No estimate, no screenshot-only
claim.

### Matrix coverage

| Contract item (§9) | Evidence in this matrix |
|---|---|
| Camera / Frame Selected math | real `F` on one entity (distance < 5, `focus.x` = entity X ± 0.75), real `F` on two entities (larger distance, focus = bounds midpoint ± 1.0), real `Shift+F` with one entity selected after a real wheel pull-back (returns the **aggregate** distance ± 1.0 and the whole-scene midpoint) |
| Point picking: correct ID | real click on the product-projected entity centre → `outcome=mapped`, exactly 1 selected, Inspector entity name changes **to a different entity** than the one selected before the click |
| Direct / RenderGraph parity | same screen point on RenderGraph selects through the same mapped pick pipeline; selector really switches the production path and is restored to Direct |
| No synchronous UI readback | the click must be **registered for this exact screen point** (`outcome=mapped` **and** `ptScr` matching the point the gate sent, `frame ≥ frame-at-click`), and `CurrentFrameId > frame-at-click + 1` must hold before the selection is read — the pick result is consumed only on a later presented frame |
| Marquee | real drag across the viewport interior → selection count `1 → 2` **and** the `pick.region` telemetry counter (`r`) increases after the drag (region picks are submitted through `Vm.RequestViewportRegionPick`, not published on `ViewportPickHints`) |
| Gizmo single + Undo/Redo/Cancel | world-X axis drag changes `PosX`, Undo restores it, Redo reapplies the moved value, Undo restores again; a real Escape mid-drag restores the pre-drag position |
| Gizmo multi | both members move, deltas are equal within 0.05 (rigid group), `pivot=0`, group Undo restores **each member by name** |
| World / Local | entity rotated 45° by a real Inspector edit, World X and Local X screen directions differ (`\|dot\| < 0.999`), probe rotation cleared back to 0 |
| Rotate / Scale + Undo | ring drag changes a rotation component, Undo returns the neutral rotation; centre-drag scale changes `ScaleX`, Undo returns `1.0` |
| Snap final values | translate step 0.5 → dragged `PosX` is a multiple of 0.5 → Undo restores the pre-drag value; rotate step 15° → a rotation component is a non-zero multiple of 15 → Undo neutral; scale step 0.5 → `ScaleX` multiple of 0.5 → Undo `1.0`. Toggle state is never the evidence. |
| Pixels: Lit / Grid | Lit pass `nonClear ≥ 512`; grid off < grid on with the pixels returning on re-enable |
| Pixels: Outline / Gizmo / multi | real screen-capture diffs (see below), not `nonClear` |
| Game View | editor overlays disappear (`nonClear` drops) and return on exit |
| Performance evidence | all seven spans carry real samples in the **same session**, each p95 < 200 ms |
| Resource growth | OS counters (`ProcessResourceProbe`) read a real working set at the end of the matrix |
| Save / restart | save via real toolbar button, close (camera + workspace files must exist), relaunch **without reseeding**, camera focus/distance and every workspace key return field-by-field, scene entities return, selection badge is `0` |
| DPI | `exact=1`, `overflow ≤ 1.5` in the integrated session |
| UI-R bands | Compact 1060×660, Wide 1600×900, Standard 1260×750: real pixels, DIP-exact, surface rebuilt to the viewport size, badge band matches the requested band |
| Clean shutdown | exit code `0` |

### Pixel evidence is a real capture diff, deliberately

`nonClear` counts pixels that differ from the clear colour. It therefore cannot
see **recolouring** (selection outline) and cannot see anything Avalonia draws
outside the native framebuffer (the transform gizmo). Measured: the outline
toggle left `nonClear` at `50351` vs `50351` while the entity was selected.
Outline, gizmo and multi-select evidence are instead a same-source screen
capture diff (`CaptureViewportPixels` + `ChangedPixels` + `WaitForChangedPixels`)
that excludes the top-left per-frame diagnostic text (skip 200 px left / 24 px
top). The cursor is parked outside the viewport first because hover shares the
highlight shader channel.

## Real defects found and fixed while building this gate

All of the following are **gate/harness** defects — the product behaviour under
test was correct in every case. They are recorded because each one would have
produced a false PASS or a false FAIL.

1. **Row index is not entity identity.** Undo rebuilds the entity table, and the
   hierarchy row order changes with it: the same scene produced
   `0:(8.0,8.0) 1:(-1.8,-0.8)` in one sample and `0*=(-1.8,-0.8) 1=(8.0,8.0)`
   in the next. Index-based driving compared one entity's displacement against
   another entity's baseline, so a correct rigid group translate (both members
   +0.5644) was measured as `+10.36 / −9.24`, and the VP5 snap step waited for a
   `PosX == -1.8` that no entity had. The gate now resolves rows **by product
   entity name** (`ViewportUiHarness.HierarchyRowNames` /
   `HierarchyIndexOfName`) and re-verifies the identity through the Inspector's
   own published name (`InspectorEntityName`).
2. **`SelectionItemPattern.Select()` on the already-primary row is not a
   selection change.** `SelectionChanged` does not fire, so the VM's primary
   stays on the *previous* entity while the ListBox highlight and the badge both
   say `1`. The derived Inspector surface then publishes the **old** entity's
   transform, and "wait until the value is stable" happily accepts that permanent
   stale value. `SelectRowVerified` selects a different row first, then the
   target, and requires the target to be the sole selected row for several
   consecutive samples before returning.
3. **Animated camera reads must settle.** A single read after a fixed delay
   returns mid-animation values (measured `30 → 34.04` while the landing point
   was ~`47.7`, and `16.829` for a `13.5` Frame All landing). `WaitForCameraSettled`
   requires two consecutive distance reads within 0.02.
4. **`F` legitimately ends inside the mesh.** After `F`/`Shift+F` the camera
   distance is ~2.5–6, so the entity's own surface fully occludes the gizmo
   (`axisEnds=000`). That is correct occlusion, not a missing axis; the gate
   performs a real wheel dolly back to ≥ 14 units before requiring a grabbable
   axis.
5. **World and Local are identical for an unrotated entity** — local axes *are*
   world axes. A rotated probe (real Inspector `RotZ=45`, then cleared) is
   required before the direction delta can be asserted.
6. **Rotation lands on a different Euler component.** A ring drag on an entity
   carrying Z rotation decomposes into another component (measured `RotZ 0 →
   31.9`). The contract is "the final rotation is quantised", so the gate
   asserts *some* component changed and is a non-zero multiple of the step.
7. **`-0.0` is not the string `0.0`.** Undo restores to a value the product
   formats as `-0.0`; string equality against `0.0` can never succeed. Rotation
   neutrality is judged numerically (`|value| < 0.001`).
8. **Clicking the viewport centre is a real pick.** Clicking it to "get keyboard
   focus" after selecting an entity can clear the selection (correct product
   behaviour when the centre is sky), after which `F` has nothing to frame. The
   gate acquires focus **before** selecting, and hierarchy selection (UIA) does
   not steal keyboard focus.
9. **Cell/scene setup for a deterministic pick.** Two coplanar quads 1.2 units
   apart overlap heavily, so "which one did the click hit" is the product's
   front-most depth semantics, not a gate decision. The second entity is moved to
   `(8, 8)` by a real Inspector edit (`Text` + Apply button), never by injection.
10. **`ViewportPickHints` is a retained surface, not a queue.** `outcome` is
    written by the **request** path (`PublishViewportPickHints("mapped", …)`) and
    only the *result* arrives on a later presented frame via
    `TryConsumeViewportPick`. Waiting for "the surface has some outcome" therefore
    accepted the **previous** click's text, and reading the selection
    immediately after the click read the state from *before* the result was
    applied. Measured in Release: the point-pick block reported
    `Vp9Obj1 -> Vp9Obj1` (looks like "the click did not change the selection")
    while the click had in fact landed on `Vp9Obj0`. The driving layer now
    requires the click to be **registered for this exact screen point**
    (`outcome=mapped` **and** `ptScr` matching, `frame >= frameAtClick`) and then
    waits for the result to be consumed (`CurrentFrameId > frameAtClick + 1`)
    before any selection read.
11. **A region pick is not published on `ViewportPickHints`.** Only the point
    pick entry calls `PublishViewportPickHints`; `FinishMarqueeSelection`
    submits through `Vm.RequestViewportRegionPick` directly. Waiting for
    `outcome=region` on that surface can never succeed (measured
    `TimeoutException` after the marquee landed 2 entities correctly). The
    marquee is now evidenced by two independent product facts: the selection
    count moving `1 → 2`, and `pick.region`'s `r` counter (wrapped by
    `FrameTelemetry.Measure` in `RequestViewportRegionPick`) increasing after
    the drag.
12. **A focus click on empty sky is a real pick that clears the selection.**
    Acquiring viewport keyboard focus by clicking the image centre, then building
    a UIA selection, left the late `no-hit` result to clear that selection —
    so `F` had nothing to frame (measured Release `TimeoutException: timeout
    waiting for F frames the selected entity before the pixel evidence`). The
    gate now acquires focus first, waits until the resulting pick has been
    consumed, and only then selects by entity name.
13. **`busy` is a correct refusal, not a miss.** When a previous request is still
    awaiting its frame result, `RequestViewportPick` refuses the new one
    (`pick ignored: request #… is still awaiting its frame result`). Consecutive
    clicks in the DPI boundary probe could therefore read the *first* result as
    the *second* probe. Both call sites now retry like a user would, and a probe
    counts as a hit only when the click was registered **and** the selection
    count is ≥ 1.
14. **Transient gizmo-hide frame under load.** `UpdateGizmoOverlay` clears
    `GizmoScreenHints` for one frame when a host call fails transiently
    (`RuntimeNotReady`), then rewrites it. In the Release 8-object session the
    perf gate sampled exactly that frame and reported "no axis label is visible".
    `BurstGizmoHit` now retries `WaitForGizmoLabels` and, like VP4/VP6, performs
    real wheel dollies out of the aggregate pivot when the axis ends are
    occluded by the entities' own surfaces (correct depth semantics, not a missing
    gizmo).

## Evidence — gate matrix

`[VP9] PASS` line is the gate's own summary; every field in it is read back from
the product during the run.

| Field | Debug | Release |
|---|---|---|
| Camera at save | `projection=0 focus=-1.8,-0.8,0 distance=18.823 yaw=69 pitch=-30` | identical |
| `nonClear` lit / gridOff / gridOn / game | `48423 / 31341 / 48423 / 31339` | `48421 / 31339 / 48421 / 31339` |
| Capture-diff outline on→off | 18 015 px | 18 015 px |
| Capture-diff outline off→on | 17 961 px | 17 961 px |
| Capture-diff gizmo on | 2 883 px | 2 883 px |
| Capture-diff gizmo off | 2 937 px | 2 937 px |
| Capture-diff single→multi highlight | 1 649 px | 1 649 px |
| Layout bands (`nonClear`, surface, viewport, exact) | Compact `81655px 806×508 = 806×508 exact=1`; Wide `90511px 1018×520 = 1018×520 exact=1`; Standard `50097px 678×370 = 678×370 exact=1` | identical |
| Resources at end of matrix | `gpuLocal=158261248 (1 inst) ws=764600320 priv=776876032 handles=834 threads=42` | `gpuLocal=160227328 (1 inst) ws=629202944 priv=557129728 handles=785 threads=42` |
| Gate wall time (standalone run) | 2 m 26 s | 2 m 18 s |

`nonClear` differs by 2 px between the two runs (`48423/31341` vs `48421/31339`).
That is edge-pixel nondeterminism in the lit pass, not a geometry change: the
camera, the layout bands, the surface sizes and all five capture diffs are
identical, and both runs assert the same inequalities.

Production span percentiles measured inside the same session (ms):

| Span | Debug n / p50 / p95 | Release n / p50 / p95 |
|---|---|---|
| `present` | 512 / 3.580 / 4.026 (max 9.733, `r=3315`) | 512 / 1.181 / 1.635 (max 2.513, `r=3480`) |
| `pick.point` | 5 / 0.090 / 0.310 | 5 / 0.010 / 0.363 |
| `pick.region` | 1 / 0.236 / 0.236 | 1 / 0.155 / 0.155 |
| `hover` | 55 / 0.001 / 0.001 (max 0.087) | 58 / 0.001 / 0.003 (max 0.071) |
| `outline` | 65 / 0.005 / 0.053 (max 1.581) | 65 / 0.006 / 0.039 (max 1.333) |
| `gizmo.hit` | 9 / 0.009 / 0.915 | 9 / 0.008 / 1.290 |
| `grid.publish` | 5 / 0.178 / 0.640 | 5 / 0.036 / 0.355 |

Release `present` is 3.03× faster on p50 and 2.46× on p95 than Debug, which
matches the expected shipping-build shape; every span stays two orders of
magnitude below the 200 ms pathological bound the gate asserts, and the
p50/p95 spread is session noise rather than a per-configuration effect.

## Evidence — full regression (final binaries)

The VP9 gate is not accepted on a filtered green. Both configurations were
built from the final sources and the entire managed suite was run with no
`--filter`, so the integrated matrix, every VP1–VP8 gate and the native-adjacent
managed suites all ran on the same binaries.

| Config | Total | Passed | Failed | Time |
|---|---|---|---|---|
| Debug | 98 | 97 | 1 | 20 m 32 s |
| Release | 98 | 97 | 1 | 19 m 10 s |

The single failure in both configurations is
`B6 Mesh_asset_can_be_added_saved_and_reloaded_after_editor_restart`
(`System.TimeoutException: timeout waiting for MeshGuidValue == …`), the
independent known B6 `MeshGuidValue` issue carried since before the UI-VP
series. It is unrelated to viewport integration and is **not** closed by this
phase.

The first Release full-suite run on the previous binaries failed four tests, and
the triage that followed is part of this closure. `Dpi_matrix_…` and
`Multi_object_interaction_cost_stays_within_ratio_of_single_object` both
**passed when re-run alone**, which is what identified their failures as
evidence-timing defects rather than product defects; together with the VP9
gate they shared one root cause, items 10–14 above. After the driving-layer
fixes, all three pass inside the *full* suite in both configurations:

| Gate | Debug (full suite) | Release (full suite) |
|---|---|---|
| `Integrated_viewport_matrix_end_to_end` | 2 m 26 s | 2 m 24 s |
| `Dpi_matrix_keeps_frame_geometry_and_pick_boundary_scale_invariant` | 1 m 17 s | 1 m 15 s |
| `Multi_object_interaction_cost_stays_within_ratio_of_single_object` | 7 m 27 s | 6 m 38 s |

The DPI boundary is now measured identically in both configs — reference
`43.5 dip`, then `43.5 / 43.5 / 43.5` and `42.5` at the final step (`drift 0–1
dip`) — where the unsound probe had reported `170 dip` at 150 %.

Native baseline re-run (unchanged engine, confirming VP9 touched no native
behaviour): `cmake --build build/Debug --config <Config> --target EditorBridge`
then `ctest --test-dir build/Debug -C <Config> -R '^test_bridge$'` →
**Debug PASS 1 m 03 s**, **Release PASS 36.8 s**. The matching
`build/Debug/third_party/openal-soft/<Config>` directory must be on `PATH`,
otherwise the process exits `0xc0000135` (missing DLL) — an environment issue,
not a test failure. Staged `EditorBridge.dll` hashes were verified identical to
the freshly built ones in both configurations.

## Boundaries

- No ABI change: no new export, status code or packet layout;
  `ENGINE_HOST_ABI_VERSION` stays `v1.25` with `ENGINE_HOST_OP_COUNT = 78`.
- No scene-format change: `SceneSerializerV1` was not modified
  (`kFormatVersion = 2` unchanged); no compatibility defect was found.
- The only product-side edit made for this phase is an
  `AutomationProperties.AutomationId` on the Inspector's selected-entity name
  (`MainWindow.axaml`, `InspectorEntityName`), added so a gate can verify
  *which* entity the derived Inspector actually shows. It is an automation
  surface, not behaviour.
- VP1–VP8 remain CLOSED and were not reopened; no P8 / UI-R frozen contract was
  modified.
- Single active display configuration; multi-monitor per-window DPI remains out
  of scope (unchanged from VP8).
- `B6 MeshGuidValue` timeout remains an independent known issue.
  (Follow-up 2026-11-21: closed by a native capacity-table fix in
  `EngineHost::FetchCapacityForOp`; full suite `98/98` in both configurations.
  Record: `docs/UI-Viewport-F2-B6-AddMesh-Chain-Trace.md`.)
- Everything in this phase is **uncommitted**; preservation of
  `third_party/d3d12ma`, `openal-soft` and `vma` dirty submodule state is
  unchanged.

`UI-VP9 — CLOSED — COMPLETE — VP1..VP8 ACCEPTED TOGETHER ON REAL
MEASUREMENT IN DEBUG AND RELEASE`

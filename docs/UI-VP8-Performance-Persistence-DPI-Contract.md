# UI-VP8 — Performance / Persistence / DPI Contract

**Status**: CLOSED / PASS — ACCEPTED (2026-11-19)
**Branch**: `avalonia`
**ABI**: v1.25 / 78 ops (unchanged — VP8 adds no operations)
**Scene format**: unchanged (Scene v2 preserved)
**Scope**: production acceptance only; VP1–VP7 are CLOSED and are not reopened.

## Why this phase exists

VP7 closed the editor-integration surface. Three user-visible risks remained
unproven by any real measurement:

1. **DPI** — the viewport bitmap and the pointer→pick mapping were built for
   100 % scaling. At 125–200 % the image could be cropped and picks could land
   off by (scale − 1) × distance.
2. **Persistence** — workspace preferences (gizmo tool/space/pivot, grid/snap,
   display toggles) were lost on every restart, while camera and layout already
   persisted.
3. **Performance / stability** — no real percentile data existed for the
   interaction spans, and no long-run resource bound had ever been measured.

VP8-A/B/C/D each convert one of those into a real gate. **VP8-E is the
cross-phase acceptance matrix**: the same four gate classes are executed
against real editor processes in **both Debug and Release**, and their
evidence must agree (same invariants, both configs green).

## VP8-A — DPI

### Production change

`ViewportFramePresenter` now creates the `WriteableBitmap` at
`96 × RenderScaling` DPI and rebuilds it when the control size **or** the DPI
changes. The presentation receipt carries the new fields:

| Field | Meaning |
|---|---|
| `Scale` | the `RenderScaling` actually used for this bitmap |
| `DisplayWidthDip` / `DisplayHeightDip` | the bitmap's natural size in DIP (`px / scale`) |
| `IsDipExact` | `px == round(dip × scale)` |

`TopLevel.ScalingChanged` is wired (and unsubscribed in `OnClosed`); it
re-dispatches the viewport physical size and republishes `ViewportDpiHints`
from the **real receipt**, so a DPI change with an unchanged DIP layout still
produces a new framebuffer.

All pointer paths map in **DIP** (`DisplayedDipSize`):

- point pick / marquee: pointer DIP → canonical DIP → native;
- gizmo hit test: canonical DIP;
- gizmo depth occlusion: DIP → frame pixels converted **explicitly** at the
  surface scale, never assumed 1:1.

`RequestPickAtPoint` fail-closes when the bitmap DPI and the control scaling
disagree — that combination can only produce a wrong hit.

### Gate: `ViewportDpiMatrixUITests`

Real system display scaling is changed (ladder 100/125/150/175/200 %), the
matrix is measured, and the original scaling is restored and re-read. Per step:

- `px == dip × scale`, `bmpDpi == 96 × scale`, `exact=1`, `overflow=0x0`;
- the layout stays usable (Inspector + hierarchy visible);
- the **real OS cursor** is moved to the projected terms and the pick boundary
  is measured in DIP; it must stay within **6 DIP** of the 100 % reference;
- a new frame is presented after the change (surface really rebuilt), and the
  viewport still has real non-clear pixels.

Mouse input uses `SetCursorPos` + `mouse_event` inside a
`PER_MONITOR_AWARE_V2` thread context, because those APIs are DPI-virtualised
on a DPI-unaware thread. `ScreenToClientPhysical` is the only coordinate
conversion used.

## VP8-B — Persistence

### Shape

A separate `viewport_workspace.json` (`AVALONIA_VIEWPORT_WORKSPACE_PATH`),
schema-versioned:

- gizmo tool / coordinate space / pivot mode;
- grid visibility, cell size, opacity;
- translate / rotate / scale snap enable + step;
- display toggles (origin, selection outline, transform gizmo, camera gizmo,
  bounds, colliders).

Camera stays in `ViewportCameraStateStore`; layout stays in
`LayoutStateStore`. Window `X`/`Y` were added there as **nullable** so a
missing position is distinguishable from `0`.

### Explicitly not persisted

Hover target/highlight, the selection set, and an in-progress gizmo drag are
transient by contract. Persisting them would resurrect an edit state the user
never confirmed. The gate proves this by inspection of the on-disk file.

### Real defect found and fixed

`ViewportWorkspaceHints` was a stale derived snapshot: it did not change when
the user changed a preference, so any "restart restores my settings" evidence
would have been untrustworthy. `RaiseWorkspaceHints()` is now wired into every
durable setter (plus a bindable `GizmoPivotAtPivotMode`).

## VP8-C — Performance

### Instrumentation

`FrameTelemetry.Measure(...)` wraps the seven required spans on the production
path: `present`, `pick.point`, `pick.region`, `hover`, `outline`,
`gizmo.hit`, `grid.publish`. `RingCapacity = 512`.

`TelemetrySnapshot.ToHintString()` publishes **both**:

- `n` — samples currently in the ring;
- `r` — records taken since process start.

Together they let a gate prove the ring is filled **only** from the measurement
segment (for a every-frame span, `r` must grow by ≥ 512 during it). Publishing
`n` alone could not distinguish "old warm-up samples" from "fresh ones".

`ViewportPerfHints` is published every 15 frames (`PerfHintPublishEveryFrames`)
so the measurement surface does not become a material part of the load it
measures. VP8-D uses the same throttle with an independent counter.

### Gate: `ViewportPerformanceUITests`

Three criteria, all from real samples:

1. **coverage** — all 7 spans recorded in the segment, no span outside
   `FrameTelemetry.RequiredSpans`;
2. **absolute budget** — generous per-span p50/p95/max caps that catch
   pathological latency (a freeze or tens of ms per interaction) without
   becoming a machine-speed ranking;
3. **relative baseline** — same machine, same build: multi-object interaction
   ≤ ~4× single-object, and Release presentation ≤ 3× Debug.

Scene content is prepared through the real session ABI before launch;
interaction and selection are driven only through real UIA controls and the
real OS cursor.

## VP8-D — Stability

### Evidence surfaces

- product: `ViewportStabilityHints` (`frame`, `native`, `tick`, `pump`,
  `pfail`, `gen`, `probe`/`probeSize`/`rbOk`, `alloc`, `glfw`, `late`, `acc`,
  `edit`, `ectx`, `emg`, `tdown`, `resize`, `surf`, `ents`),
  `ViewportFrameStats`, `ViewportDpiHints`, `ViewportWorkspaceHints`;
- OS: `ProcessResourceProbe` — PDH
  `\GPU Process Memory(pid_…)\Local Usage`, read by expanding the wildcard path
  with `PdhExpandWildCardPathW` and then querying one **explicit instance**
  counter at a time (the array-read form returns garbage for this counter), plus
  working set / private bytes / handles / threads.

`probe`/`probeSize` are the native 64×64 readback probe FBO, **not** the
presentation surface; presentation identity is proved separately by `surf`
(compared against the real `ViewportImageScreenRect` ±4 px) plus real pick
hits. Frame-id advance alone cannot distinguish "surface changed" from "old
bitmap stretched".

C++-only seams (`ENGINE_HOST_P1_TEST_SEAM`, `EDITOR_BRIDGE_DEBUG_*`) are not
reachable from UIA gates; the gate uses product evidence only.

### Gate: `ViewportStabilityUITests`

1. `Repeated_resize_renderer_and_edit_churn_keeps_resources_bounded` —
   warm-up cycle, then 8 identical cycles of (absolute-size resize →
   Direct/RenderGraph toggle → create/delete/undo/redo). Caps: GPU dedicated
   memory +96 MB, working set +220 MB, handles +120, threads +8; plus
   `alloc == 1`, `pfail == 0`, no emergency/teardown failure, resize rejected
   count 0, GLFW init unchanged, surface still real.
   The resize ladder is **absolute** (1260×745 ↔ 1340×800 outer) and stays
   inside the `Standard` band: crossing into `Compact` hides the Inspector and
   bottom tabs, which is a different layout branch, not a resource question.
2. `Close_and_reopen_cycles_keep_glfw_lifetime_and_restore_rendering` —
   2 close/reopen cycles. Close must stop frame advance; reopen must advance
   frames, restore entities, keep GLFW users/init/terminate unchanged, keep the
   probe GL name, keep `alloc == 1`, and the generation must advance exactly
   +2 per cycle. Final window close must exit with code 0.

Two real measurement corrections were required to make this gate honest:

- **PDH wildcard arrays are unreliable for this counter.** The array read
  returns garbage (values like 3.2×10¹⁶ and negatives) while the explicit
  instance path is exact and stable. The probe now expands the wildcard path
  with `PdhExpandWildCardPathW` and reads one explicit counter per instance,
  rejecting negative values instead of summing them.
- **`resize={d}/{r}` is slash-separated.** The harness must parse it with a
  slash parser; the shared `x`-pair parser silently read `0/0`.

Two further gate-side defects surfaced while making the matrix stable — both
are harness artefacts, not product behaviour:

- **Closing a project invalidates the cached window element.** Avalonia rebuilds
  the window's automation tree when the session is reset, so a previously
  cached `AutomationElement` returns `null` from `FindFirst` forever and the
  open button appears to have vanished. `RefreshMainWindow` re-acquires the same
  HWND's window peer after every close.
- **`GizmoScreenHints` is a per-frame snapshot, not a stable state.** It is
  rewritten every frame and deliberately cleared for one frame when a host
  operation transiently fails, so a single read can observe "no axis label" on
  a loaded machine. `WaitForGizmoLabels` waits for the product to report labels
  — the same convention already used by `WaitForGizmoOrigin`.
- **A blank read must never be interpreted as empty state.** The same race
  affects `HierarchySelectionCountBadge` and `ViewportWorkspaceHints.tool`. The
  first VP8-C driver treated an unparseable badge as "nothing selected" and
  re-selected item 0, silently collapsing an 8-object marquee selection to 1 —
  i.e. the gate destroyed the state it was measuring. Both are now polled until
  they parse, and re-selection happens only when the product explicitly reports
  zero entities.

### Test isolation, not just product behaviour

`viewport_workspace.json` defaults to the real user configuration directory, so
VP8-B made every older gate inherit whatever the previous gate had written
(`GridSize=2`, `CoordinateSpace=Local`, `BoundsOverlay=false`). Those gates
assert "change a setting → observe the change", so a non-default starting point
makes them fail for a non-product reason. Six gate files that construct their
own `ProcessStartInfo` (`B6MeshEditorUITests`, `EditorIntegrationUITests`,
`ManagedImportE2ETests`, `P5F1MRendererSelectionUITests`, `T6ConsoleUITests`,
`ViewportGizmoUITests`) now set `AVALONIA_VIEWPORT_WORKSPACE_PATH` to a path
inside their own scratch directory, alongside the layout and camera stores they
already isolated. Verified by deleting the stray user-level file and re-running
the affected gates: all PASS.

## Boundaries

- VP8 does not add ABI ops; there is no new export, status code or packet
  layout.
- No scene-format change (no compatibility defect was found).
- `B6 MeshGuidValue` remains an independent known issue.
- Multi-monitor DPI: the matrix runs on the primary display path only.

## Evidence

See `docs/Project-Gap-Register.md` and `bridge/include/editor_bridge/capi.h` for the
frozen ABI surface and delivered viewport/game-view features; the acceptance
matrix is in the real-process gates under `tests/Nova.Editor.IntegrationTests`.

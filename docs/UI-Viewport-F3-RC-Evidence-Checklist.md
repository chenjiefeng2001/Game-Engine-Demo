# UI-Viewport F3 — Release-Candidate Evidence Checklist

**Status**: **EXECUTED — ALL ROWS GREEN** (2026-11-21) after the F2 native fix.
**Date**: 2026-11-21
**Branch**: `avalonia`
**Purpose**: define exactly what must be observed, and in what order, before the
viewport work can be called an RC freeze. Every item names the artefact that
must exist afterwards; "it passed earlier" is not an acceptable substitute.

`docs/UI-Viewport-F3-RC-Evidence-Checklist.md` was written before the B6 fix and
has since been **executed in full**. See §5 for the verdict table filled from real
runs, and `docs/UI-Viewport-F2-B6-AddMesh-Chain-Trace.md` §5 for the fix itself.

## 0. Freeze preconditions (must be true before any run below)

| # | Precondition | How it is proven | Current state |
|---|---|---|---|
| P1 | Source tree is final; no further edits are pending | `git status` captured immediately before the build; a build hash list is recorded | tree has 51 modified + 300 untracked files, all uncommitted by design; `bridge/src/EngineHost.cpp` carries the four-line F2 fix |
| P2 | Choose-order is respected: build → Debug → Release, newest source last | timestamps/hashes of the produced binaries recorded | done: `EditorBridge.dll` rebuilt Debug `10:12:15` then Release `10:12:58`, both after the source edit; managed binaries untouched |
| P3 | ABI and scene format are locked | `capi.h:554` produces `0x00010019` (v1.25), `capi.h:750` `78`, `engine/src/Core/Content/SceneSerializerV1.cpp:29` `kFormatVersion = 2` | matches |
| P4 | The RC scope (what is being frozen) is written down before the run | this document | written, then executed after the F2 fix |
| P5 | Known-failure ledger is explicit, with a decision per entry | `docs/UI-Viewport-F4-Repository-Handoff.md` §7 | B6 was the open known issue; it is now fixed and green (§5), so the ledger has **no** open managed failure |

## 1. Build gate (both configurations, from final sources)

| Item | Command | Must record |
|---|---|---|
| Editor Debug | `dotnet build editor_avalonia\AvaloniaEditor.csproj -c Debug` | exit code, errors (0), NU1900 warnings expected |
| Editor Release | `dotnet build editor_avalonia\AvaloniaEditor.csproj -c Release` | same |
| Tests Debug | `dotnet build tests\EditorAvalonia.IntegrationTests\EditorAvalonia.IntegrationTests.csproj -c Debug` | same |
| Tests Release | `dotnet build tests\EditorAvalonia.IntegrationTests\EditorAvalonia.IntegrationTests.csproj -c Release` | same |
| Binary identity | SHA-256 of `AvaloniaEditor.exe` and `EditorAvalonia.IntegrationTests.dll` per config | the exact hashes the evidence runs used |
| Native bridge | `cmake --build build/Debug --config <Config> --target EditorBridge` | exit code, staged `EditorBridge.dll` hash equals the built one |

Rule: the test project must be rebuilt **after** the newest source edit; a
`--no-build` run on an older dll is not evidence (this rule already caught one
false green during VP8 hardening).

## 2. Isolated gate runs (per configuration, cold start)

Each of the following must be run alone, in a fresh process, in **both**
configurations. "Alone" means the filter selects exactly this test, so no earlier
test warms the window or the UIA cache.

| # | Test | Evidence it must publish |
|---|---|---|
| I1 | `ViewportIntegrationUITests.Integrated_viewport_matrix_end_to_end` | `[VP9] PASS config=…` line with camera, `nonClear`, `changed`, layout bands, spans, resources |
| I2 | `ViewportDpiMatrixUITests.Dpi_matrix_keeps_frame_geometry_and_pick_boundary_scale_invariant` | reference boundary at 100 % + per-scale boundary and drift |
| I3 | `ViewportPerformanceUITests.Multi_object_interaction_cost_stays_within_ratio_of_single_object` | `root refresh summary refreshes=… failures=0`, per-session badge/tool evidence, `gizmo.hit` / `outline` ratios |
| I4 | `ViewportPerformanceUITests.Every_interaction_span_reports_real_percentiles_within_budget` | seven spans with `n / p50 / p95 / max / r`, ring purity line |
| I5 | `ViewportPerformanceUITests.Release_presentation_cost_is_not_worse_than_debug_beyond_ratio` | paired Debug/Release `present` values and the derived ratio |
| I6 | `ViewportPersistenceUITests.WorkspacePreferences_survive_restart_and_never_persist_transient_state` | persisted vs non-persisted keys, cash evidence that transient state is absent |
| I7 | `ViewportPersistenceUITests.Corrupt_workspace_config_recovers_to_defaults_without_crashing` | recovery outcome |
| I8 | `ViewportStabilityUITests.Repeated_resize_renderer_and_edit_churn_keeps_resources_bounded` | per-cycle resource counters and the growth bound |
| I9 | `ViewportStabilityUITests.Close_and_reopen_cycles_keep_glfw_lifetime_and_restore_rendering` | reopen count, restored FBO identity, exit code 0 |

Note on I5: it intentionally runs Debug **and** Release in one test. It is still
an isolated run because nothing else precedes it in that process.

## 3. Combined runs (per configuration)

| # | Command scope | Must record |
|---|---|---|
| C1 | `ViewportIntegrationUITests` + `ViewportDpiMatrixUITests` + `ViewportPerformanceUITests` | 5/5 PASS, per-test time, total time, per-session refresh summaries |
| C2 | The **entire** managed suite, no `--filter` | total / passed / failed, total time, and the name of every failure |

C2 is mandatory. At VP9 closure the suite was `98 total / 97 passed / 1 failed`
(the single failure being B6); VP8 closed on `97` tests (`96 passed / 1 failed`)
because the suite grew after it. The post-fix run is `98 / 98 / 0` in **both**
configurations; the difference is exactly the one test F2 fixed, and no gate
parameter or test source changed — see §5 and
`docs/UI-Viewport-F2-B6-AddMesh-Chain-Trace.md` §5.

## 4. Native evidence

| # | Item | Must record |
|---|---|---|
| N1 | `cmake --build build/Debug --target test_bridge` then `ctest -C <Config> -R '^test_bridge$'` in both configs | PASS time per config; `ctest` needs `build/Debug/third_party/openal-soft/<Config>` on `PATH` or it exits `0xc0000135` (missing DLL, not a test failure) |
| N2 | ABI lockstep test (`test_editor_capi`) and pick-transport status | PASS/FAIL with the historical `PICK-01` RED status preserved verbatim |

## 5. Freeze verdict table — filled from the real runs of 2026-11-21

| Gate | Debug | Release |
|---|---|---|
| Build (4 projects, 0 errors) | PASS | PASS |
| I1 | PASS 2 m 11 s | PASS 2 m 06 s |
| I2 | PASS 1 m 07 s | PASS 1 m 05 s |
| I3 | PASS 1 m 23 s | PASS 1 m 18 s |
| I4 | PASS 43 s | PASS 42 s |
| I5 | PASS 50 s | PASS 51 s |
| I6 | PASS 15 s | PASS 14 s |
| I7 | PASS 3 s | PASS 3 s |
| I8 | PASS 41 s | PASS 38 s |
| I9 | PASS 15 s | PASS 13 s |
| C1 (5/5) | PASS 5/5, total 6.4496 min | PASS 5/5, total 6.0542 min |
| C2 (98 total) | **PASS 98/98**, expanded re-run 13.62 min | **PASS 98/98**, expanded re-run 12.49 min |
| N1 (`test_bridge`) | PASS 178/178 (freeze run 42.8 s; final re-verify 142.8 s) | PASS 178/178 (freeze run 30.9 s; final re-verify 137.5 s) |
| N2 (`test_pick_transport`) | PASS 9/9 (re-verified 2026-11-21 on the final binaries, 8.5 s) | PASS 9/9 (re-verified, 8.5 s) |
| N2b (`test_viewport_resize`) | PASS 17/17 (re-verified, 14.3 s) | PASS 15/15 (re-verified, 12.5 s) |
| ABI `v1.25 / 78 ops` observed | `capi.h:554`, `capi.h:750`; value `0x00010019`, 78 ops | same |
| Scene `kFormatVersion = 2` observed | `engine/src/Core/Content/SceneSerializerV1.cpp:29` | same |
| Native pin `EditorBridge.dll` SHA-256 | `16AEB761…` `10:12:15` | `046E441B…` `10:12:58` |
| Managed pin `AvaloniaEditor.exe` SHA-256 | `4A6DDF09…` `05:25:47` (unchanged) | `4A6DDF09…` `05:25:48` (unchanged) |
| Test DLL pin | `E9143C68…` (unchanged) | `398F0FC1…` (unchanged) |

`tests/test_bridge/test_editor_capi.cpp` is compiled **into** `test_bridge`
(`tests/CMakeLists.txt:166`), not a separate binary, so the ABI lockstep cases
run inside N1; the historical `PICK-01` RED status in `test_pick_transport` is
preserved verbatim and is not reinterpreted by this freeze.

The N1 wall times differ between the two passes (`42.8 s` vs `142.8 s` Debug,
`30.9 s` vs `137.5 s` Release) with the **same** `178 tests from 19 suites`
`[ PASSED ] 178` result and exit code `0`. These suites create real OpenGL
contexts, so wall time tracks host load; the row records both passes rather than
picking the flattering one. Counts, suite total and exit code are identical.

Per-gate evidence files for this sweep are in `$TEMP\f3_I<n>_<Config>.txt`, and
the combined evidence in `$TEMP\vp8_postfix_<config>.txt`. The expanded C2 re-runs
behind the C2 row above are `$TEMP\c2_full_Debug.txt` / `$TEMP\c2_full_Release.txt`.
Each file is the raw `dotnet test` console output of the single run it names;
nothing here is derived from a screenshot or an earlier run.

After those runs, `dotnet build` was repeated for all four projects
(`editor_avalonia` and the test project, each `-c Debug` and `-c Release`): exit
code `0`, `0 Error(s)`, two expected warnings per project, and **no hash drift** in
`AvaloniaEditor.exe` or `EditorAvalonia.IntegrationTests.dll` either
configuration. The binaries the evidence was produced on are therefore the
binaries the final sources still produce.

### 5.1 Per-gate details actually observed

| Gate | Debug | Release |
|---|---|---|
| I1 | `[VP9] PASS config=Debug camera=projection=0 focus=-1.8,-0.8,0 distance=18.823 yaw=69 pitch=-30`, `nonClear(lit/gridOff/gridOn/game)=48423/31341/48423/31341`, `changed(...)=18017/17963/2883/2937/1649`, three layout bands all `exact=1` | identical pixel and layout numbers with `config=Release`; only resource counters differ |
| I2 | reference `42.5 dip`; steps `100/125/150/175/200 %` → `42.5 / 43.5 / 43.5 / 43.5 / 42.5` dip, drift `0/1/1/1/0`; every step `exact=1 overflow=0x0 bmpDpi=96×scale` | identical (same five boundaries, same drift vector) |
| I3 | `refreshes=41 failures=0`; tab switches `Console → Viewport → Console` twice, all `ok`; `tool raw='1' parsed=1` then `raw='0' parsed=0`; `gizmo.hit` ratio `0.88`, `outline` ratio `0.97` | `refreshes=41 failures=0`; same tab sequence all `ok`; same `tool` pair; `gizmo.hit` `1.22`, `outline` `0.91` |
| I4 | seven spans with `n/p50/p95/max/r`, `present n=512 p50=3.34 p95=3.734`, ring purity `recorded +555` | `present n=512 p50=1.202 p95=1.576`, ring purity `recorded +600` |
| I5 | `debug=present(n=512,p50=4.543,p95=6.269)` vs `release=present(n=512,p50=1.389,p95=1.866)` → ≈3.27× | `debug p50=4.484` vs `release p50=1.373` → ≈3.27× |
| I6 | two launches on one scratch dir, `[VP8B] PASS scratch=…engine_vp8persist_… config=Debug`, transient heap re-initialised per session | same with `config=Release` |
| I7 | `[VP8B] corrupt-config recovery PASS scratch=…engine_vp8corrupt_… config=Debug` | same with `config=Release` |
| I8 | `[VP8D] churn PASS cycles=8 last=frame=840 … pfail=0 gen=1 probe=1 64x64 rbOk=1 alloc=1 glfw=1/1/0 late=0 resize=9/0` | same shape, `frame=855` |
| I9 | `[VP8D] lifecycle PASS final=frame=105 … gen=5 pfail=0 probe=1 64x64 rbOk=1 alloc=1 glfw=1/1/0` | same shape |

The expected C2 shape was `98 / 97 / 1` with B6 as the only failure. The actual
shape is `98 / 98 / 0` in **both** configurations, and the difference is exactly
the one test this phase fixed. Because no threshold, iteration count, measurement
window, timeout or test source changed, the green cannot be a relaxation.

`test_pick_transport` / `test_viewport_resize` binaries need
`build/Debug/third_party/openal-soft/<Config>/OpenAL32.dll` beside them or they
exit `0xc0000135` (missing DLL, not a test failure); that is a known packaging
quirk and was staged locally for these runs.

## 6. What the checklist explicitly refuses

- No threshold change, no iteration-count change, no measurement-window change to
  make a row pass.
- No test skip, quarantine or timeout increase.
- No PASS inferred from a screenshot, a log line, or a previous run.
- B6 was carried as an explicit known failure while it was open; it is now fixed
  at the native capacity table (§5, F2 §4) and green in both configurations, not
  excused.
- No Git commit is implied or authorised by this document.

`UI-VP F3 — EXECUTED — I1–I9 + C1 + C2 GREEN IN BOTH CONFIGS — B6 CLOSED — NO GIT ACTION`

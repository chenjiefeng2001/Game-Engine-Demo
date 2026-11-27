# UI-Viewport F2 — B6 `MeshGuidValue` Add-Mesh Chain Root Cause

**Status**: **ROOT CAUSE PROVEN — FIX APPLIED — B6 GREEN** (2026-11-21)
**Subject**: `B6MeshEditorUITests.Mesh_asset_can_be_added_saved_and_reloaded_after_editor_restart`,
previously failing at `tests/EditorAvalonia.IntegrationTests/B6MeshEditorUITests.cs:59`.
**Constraint honoured**: no timeout increase, no retry, no skip, no quarantine,
and **no change to any test source**. The fix is two `case` labels in one native
switch; the managed suite and all gate files are byte-identical to their
pre-fix state, which the gold test DLL hashes below prove directly.

## 1. The root cause, in one sentence

`EngineHost::FetchCapacityForOp` (`bridge/src/EngineHost.cpp:2378-2433`) never
registered `ENGINE_HOST_OP_GET_COMPONENT_TYPE_AT_BY_ID` (71) or
`ENGINE_HOST_OP_GET_COMPONENT_PROPERTY_BY_ID` (72), so `EngineHost::Fetch`
(`:3352-3358`) rejected **every** call to those two ops with
`ENGINE_HOST_STATUS_INVALID_STATE` and the diagnostic
`"unknown or non-fetch editor op"`. `MainViewModel.HasComponentById`
(`:4022-4028`) is built on op 71, so it answered `false` for an entity that
really did carry the Mesh component; `RefreshMesh` (`:1163-1182`) then set
`HasMesh = false` and returned early, the whole Mesh panel
(`editor_avalonia/MainWindow.axaml:619`) stayed invisible, and `MeshGuidValue`
(`:630`) was therefore **not in the automation tree at all** — which is exactly
the timeout B6 reported.

## 2. Evidence collected before the fix

### 2.1 One real editor session (UIA), no test source touched

Diagnostic script `$TEMP\b6_diag_f2.ps1`, log `$TEMP\b6_diag_f2_092212.txt`,
scratch `$TEMP\b6diag_c6fe6581cec9486db4a674491aec68db`, real
`AvaloniaEditor.exe --m1import-host`, Debug binary of 05:25:47.

| Observation point | Value |
|---|---|
| `MeshGuidValue` for 20 s after the click (40 samples @ 0.5 s) | **`<absent>` every sample** |
| `MeshNameValue` / `MeshStatusValue` | `<absent>` |
| `InspectorEntityName` | **`Mesh`** — so a selection *does* exist and the Transform block is live |
| `HierarchyList` rows | **`1`** — the entity *is* in the projection |
| `SelectionCountBadge` | `0` (separate observation, §6) |
| Console lines | no `ADD MESH FAILED:`, no error at all |
| Freshly re-acquired window root, and after a Console tab switch | identical — so this is **not** a stale-root artifact (excludes H4) |
| Native log for the same run | `entity created: Mesh` / `component added: Mesh -> Mesh` / `component prop set: Mesh[Mesh.meshGuid] = f8f01ad654cf46c1895d21b42ebcc24e` |

The inspector's Transform block rendered (it is driven by
`GetEntityTransformById`, op 53, which *is* registered), while the Mesh block was
absent. That asymmetry already pointed at a per-op failure rather than at
selection or at the event pipeline.

### 2.2 A direct native probe, no UI, no editor, no gate

`$TEMP\b6probe` (throwaway console app, P/Invoke only, staged
`EditorBridge.dll`). It opens the same project, creates the same entity, adds
the same `Mesh` component and sets the same GUID, then calls both component
surfaces. Before the fix, both configurations behaved identically:

```
dll          = ...\bin\Debug\net9.0\EditorBridge.dll   (2026-11-20 07:24:47)
abiVersion 0x00010019                       (= v1.25)
open         = 0 status=0
createEntity = index 0
addComponent = 0
setGuid      = 0 ("f8f01ad654cf46c1895d21b42ebcc24e")
sceneId      = 1

=== A) legacy index-based surface (op 21 Dispatch / op 22 Fetch) ===
  HasComponent(index,"Mesh")            = 1
  GetComponentProperty(index,"Mesh")    = "f8f01ad654cf46c1895d21b42ebcc24e"

=== B) By-Id surface used by MainViewModel.RefreshMesh ===
  GetComponentCountById(1)              = 1
  fetch op=71 -> -1 status=2 stage=11 diag="unknown or non-fetch editor op"
  GetComponentTypeAtById(1,0)           = <FAILED>
  fetch op=72 -> -1 status=2 stage=11 diag="unknown or non-fetch editor op"
  GetComponentPropertyById(1,Mesh,meshGuid) = <FAILED>

=== C) same property fetch with a 64 KB buffer ===
  fetch op=72 -> -1 status=2 stage=11 diag="unknown or non-fetch editor op"
```

Release reproduced it byte for byte (`bin\Release\net9.0\EditorBridge.dll`,
2026-11-20 08:39:42). The rejection was therefore neither
configuration-specific nor a buffer-size question: `capacity` was irrelevant
because the op was rejected before the capacity comparison was reached
(`EngineHost.cpp:3345` pre-fix; the F2 insertion above it moves it to `:3352`).

### 2.3 Static confirmation, and why the binaries could not be stale

- Inventory of the two switches: `ExecuteFetchOp` handled **28** ops, the
  capacity table registered **26**. The difference was **exactly** ops 71 and 72
  (`GET_COMPONENT_TYPE_AT_BY_ID`, `GET_COMPONENT_PROPERTY_BY_ID`). Every other
  fetch op had a capacity entry; no capacity entry lacked a handler.
- `EngineHost.cpp` mtime `2026-11-20 06:53:43`; staged Debug DLL
  `2026-11-20 07:24:47`, Release `08:39:42` — both **after** the source, so the
  probed DLL was built from this exact source, not from an older tree.
- The two ops are new in this working tree: `git show HEAD:bridge/include/editor_bridge/capi.h`
  has `ENGINE_HOST_OP_COUNT = 70` and none of 70-74. The diff adds the enum
  values and the `ExecuteFetchOp` cases, but had **not** added the capacity
  cases — so this defect was introduced by the current, uncommitted
  UI/viewport work, not inherited.

## 3. Hypothesis verdicts

| # | Hypothesis | Verdict | Discriminator that settled it |
|---|---|---|---|
| H1 | the entity-created event never drives the reload | **Refuted** | `InspectorEntityName` = `Mesh` and `HierarchyList` = 1 row: the reload and the pending-selection intent *did* run |
| H2 | the property Fetch fails silently, leaving `MeshGuid` empty | **Confirmed, one layer deeper than stated** | op 72 returned `-1`; `EditorHostService.cs:2395` turned that into `""`. But the panel was never rendered, so the empty string was not what the gate saw |
| H3 | `HasMesh` is false because the component query is keyed differently | **Confirmed — this is the root cause** | op 71 returned `-1`, so `HasComponentById` could never return `true` |
| H4 | gate-side stale root | **Refuted** | a freshly re-acquired window root showed the same absence |
| H5 | selection identity / dropped intent | **Not implicated** | selection was present (`InspectorEntityName` = `Mesh`) |

## 4. The fix, as applied

Two `case` labels in the capacity table, and nothing else:

```cpp
// bridge/src/EngineHost.cpp, FetchCapacityForOp
case ENGINE_HOST_OP_GET_COMPONENT_PROPERTY:
// F2 B6: the By-Id read surface is Fetch-only and shares the same bound as
// the index-based property read. Without these two registrations
// `Fetch` rejects them as "unknown or non-fetch editor op" before the
// capacity comparison is ever reached, so the inspector can never learn
// that an entity carries a Mesh component.
case ENGINE_HOST_OP_GET_COMPONENT_TYPE_AT_BY_ID:
case ENGINE_HOST_OP_GET_COMPONENT_PROPERTY_BY_ID:
    return 512;
```

Why this is **not** an ABI change:

- Op ids, `ENGINE_HOST_OP_COUNT = 78` (`capi.h:750`) and
  `ENGINE_HOST_ABI_VERSION = v1.25` (`capi.h:554`) are untouched — the ops
  already existed and were already documented in the enum.
- `RuntimeResult` layout is untouched; no export was added or changed.
- The capacity table is the host's *internal* answer to "how big a buffer does
  this op require". It is not part of any struct or export signature. Both
  callers already passed ≥ 512 bytes, so `512` was satisfied by the existing
  call sites without touching managed code.
- `EngineHost.cpp` was already modified in this working tree; this edit adds
  four lines to that same file and no new file.

Deliberately **not** done, and still open as observability work:
`EditorHostService.GetComponentPropertyById` (`:2395`) still collapses a
negative bridge code into `string.Empty` instead of surfacing it. That is not
needed for B6 and touches the path every other property read uses, so it is
left alone here.

## 5. Verification, measured on the post-fix binaries

### 5.1 The probe again — same command, same project, same GUID

```
dll          = ...\EditorBridge.dll   (2026-11-21 10:12:15 Debug / 10:12:58 Release)
abiVersion 0x00010019                       (= v1.25, unchanged)
open         = 0 status=0
createEntity = index 0
addComponent = 0
setGuid      = 0 ("f8f01ad654cf46c1895d21b42ebcc24e")
sceneId      = 1

=== A) legacy index-based surface ===
  HasComponent(index,"Mesh")            = 1
  GetComponentProperty(index,"Mesh")    = "f8f01ad654cf46c1895d21b42ebcc24e"

=== B) By-Id surface used by MainViewModel.RefreshMesh ===
  GetComponentCountById(1)              = 1
  GetComponentTypeAtById(1,0)           = "Mesh"
  GetComponentPropertyById(1,Mesh,meshGuid) = "f8f01ad654cf46c1895d21b42ebcc24e"

=== C) 64 KB buffer ===
  64KB buffer -> "f8f01ad654cf46c1895d21b42ebcc24e"

final diagnostic = ""
```

The two ops that were rejected now return the real component type and the real
property value, and the last diagnostic is empty. Debug and Release produced the
same output.

### 5.2 Isolated B6, cold start, both configurations

`$env:B6UI_CONFIG=<Config>` plus the exact test filter, no neighbouring test:

| Config | Result | Time | Scratch |
|---|---|---|---|
| Debug (freeze run) | **PASS** | 24 s | `$TEMP\engine_b6ui_7d43758f2c4e4d71acad24cbee0b1115` |
| Release (freeze run) | **PASS** | 21 s | `$TEMP\engine_b6ui_f1845a33c5a3475fbc3c1d7e6f1ab7d3` |
| Debug (final re-verify) | **PASS** | 1 test, 25.9 s total (test body 24 s) | `$TEMP\engine_b6ui_28b25fc592be45fbbaa0a7e768517bf9` |
| Release (final re-verify) | **PASS** | 1 test, 21.1 s total (test body 20 s) | `$TEMP\engine_b6ui_215949daa2534f16a90aa3a4c33ac30f` |

`MeshGuidValue` now appears and equals the imported GUID; `MeshStatusValue` is
`Ready`; the second phase (restart → re-select → same value) also passed inside
the same test run. Logs of the final re-verify: `$TEMP\b6_final_Debug.txt` /
`$TEMP\b6_final_Release.txt`, each showing two `[M1IMPORT-HOST] ready` lines for
the **same** scratch dir (the restart phase) and the native
`component prop set: Mesh[Mesh.meshGuid] = <guid>` line matching the value the
assertion then read.

### 5.3 Native evidence — `test_bridge`, both configurations

| Config | Tests | Result |
|---|---|---|
| Debug | 178 (19 suites) | **178 passed** (42.8 s) |
| Release | 178 (19 suites) | **178 passed** (30.9 s) |

`test_pick_transport` (9/9 both configs) and `test_viewport_resize`
(17/17 Debug, 15/15 Release) also pass — both exercise the same fetch surface.
Both native binaries were re-run once more on the final staged DLLs before this
document was frozen (`178 tests from 19 test suites` / `[ PASSED ] 178`, exit `0`
in each config; wall time varies by host load, see F3 §5), so the native green is
not carried over from the earlier pass.
Note: these binaries need `build/Debug/third_party/openal-soft/<Config>/OpenAL32.dll`
next to them or they exit `0xc0000135` (missing DLL, not a test failure); that
was staged locally for the run and is a known packaging quirk, unchanged by this
fix.

### 5.4 Full managed suite — the shape changed exactly as predicted

Raw console logs: `$TEMP\c2_full_Debug.txt`, `$TEMP\c2_full_Release.txt` (re-run
expanded on 2026-11-21 for this document; the `$TEMP\full_*` files of 2026-11-20
are the earlier pre-fix runs and are not used here).

| Config | Total | Passed | Failed | Time |
|---|---|---|---|---|
| Debug | 98 | **98** | **0** | 13.62 min |
| Release | 98 | **98** | **0** | 12.49 min |

The pre-fix baseline was `98 / 97 / 1`, the single failure being B6. The delta is
one test, it is the test this document is about, and nothing else changed
status. No threshold, iteration count, measurement window or timeout was
touched, so the green cannot be explained by gate relaxation.

### 5.5 F3 gates re-run after the binary change

The native change invalidated the previous binary pin, so F3's full checklist was
re-executed rather than carried over.

**Isolated I1–I9** (each alone, cold start, both configurations) — all PASS:

| # | Test | Debug | Release |
|---|---|---|---|
| I1 | `Integrated_viewport_matrix_end_to_end` | PASS 2 m 11 s | PASS 2 m 06 s |
| I2 | `Dpi_matrix_..._scale_invariant` | PASS 1 m 07 s | PASS 1 m 05 s |
| I3 | `Multi_object_interaction_cost_..._ratio` | PASS 1 m 23 s | PASS 1 m 18 s |
| I4 | `Every_interaction_span_..._percentiles` | PASS 43 s | PASS 42 s |
| I5 | `Release_presentation_cost_..._ratio` | PASS 50 s | PASS 51 s |
| I6 | `WorkspacePreferences_survive_restart...` | PASS 15 s | PASS 14 s |
| I7 | `Corrupt_workspace_config_recovers...` | PASS 3 s | PASS 3 s |
| I8 | `Repeated_resize_..._resources_bounded` | PASS 41 s | PASS 38 s |
| I9 | `Close_and_reopen_cycles_...` | PASS 15 s | PASS 13 s |

**Combined C1** (`ViewportIntegrationUITests` + `ViewportDpiMatrixUITests` +
`ViewportPerformanceUITests`) — **5/5 PASS** in both configurations
(Debug `6.4496 min`, Release `6.0542 min`), with five per-session refresh
summaries in each config (`refreshes=41 failures=0` twice — the single-object and
multi-object sessions, `refreshes=36 failures=0` — the span session,
`refreshes=2 failures=0` twice — the two paired debug/release sessions) and real
`tool` evidence (`tool evidence raw='1' parsed=1` / `raw='0' parsed=0`).

**Post-fix numbers, for the record** (they are a new run, not a restatement of
the VP8 hardening document):

- Isolated Debug: `present` `p50 3.226–3.341` / `p95 3.671–4.552` (I1/I3-single/
  I3-multi/I4); isolated Release: `p50 1.171–1.202` / `p95 1.483–1.576`.
- Isolated I3 ratios: Debug `gizmo.hit` `0.88×`, `outline` `0.97×`; Release
  `gizmo.hit` `1.22×`, `outline` `0.91×` (single→multi, p95).
- Isolated I5 pairing: Debug `present p50 4.543` vs Release `1.389`
  (≈3.27×), and in the Release-config run of the same test Debug `4.484` vs
  Release `1.373` (≈3.27×) — both inside the unchanged gate window.
- Combined C1, performance-test spans only: Debug `present p50 3.450–3.456` /
  `p95 3.866–3.890`; Release `p50 1.201–1.250` / `p95 1.695–1.735`; combined
  single→multi `gizmo.hit` ratio `1.31×` Debug / `1.76×` Release.
  (The `[VP9]` matrix line inside the same combined run reported its own
  `present p50 3.586 / 1.168`; that is the integrated-matrix session, not the
  performance session.)
- Ring purity lines appeared in every performance/stability session; the recorded
  counts were `+525` to `+600` (Debug I3 `+525`, Debug I4 `+555`, Release I4
  `+600`, combined C1 Debug `+570` / Release `+585`).

These values are **not** a retune of the VP8 record; `docs/UI-VP8-Performance-Gate-Hardening.md`
keeps its own pinned numbers and its own hash pins for the VP8 runs. What changed
is the native DLL, so this section re-pins the binaries (§5.6) and supersedes the
pins only for the post-B6-fix state.

### 5.6 Binary identity of the verified state

| Artefact | Debug | Release |
|---|---|---|
| `EditorBridge.dll` (native, staged = `build/Debug/bridge/<Config>`) | SHA-256 `16AEB761…`, `2026-11-21 10:12:15` | SHA-256 `046E441B…`, `2026-11-21 10:12:58` |
| `AvaloniaEditor.exe` | SHA-256 `4A6DDF09…`, `05:25:47` (**unchanged**) | SHA-256 `4A6DDF09…`, `05:25:48` (**unchanged**) |
| `AvaloniaEditor.dll` | `1ACB19EE…`, `05:25:47` (**unchanged**) | `3137A324…`, `05:25:48` (**unchanged**) |
| `EditorAvalonia.IntegrationTests.dll` | `E9143C68…`, **unchanged** | `398F0FC1…`, **unchanged** |

Both staged DLLs are byte-identical to the CMake output for their configuration
(S3 identity restored by an explicit copy, because `AvaloniaEditor.csproj`
resolves `..\build\bridge\$(Configuration)\EditorBridge.dll` while this tree
builds into `build\Debug\bridge\$(Configuration)\` — a pre-existing staging-path
mismatch, recorded here and not "fixed" by moving the build tree). The managed
binaries are unchanged because no managed source changed; the gold test DLL hash
is identical to the pre-fix pin, which is the direct proof that no test file was
edited.

## 6. Second, independent observation (O-2): the create path never feeds the selection service

`SelectionCountBadge` stayed `0` in the same session where
`InspectorEntityName` became `Mesh`. That is coherent with the code, not a
side effect of the capacity bug: the badge reads
`HierarchySelectionCount` → `_hierarchySelection.SelectedEntityIds.Count`
(`MainViewModel.cs:113-116`), and `SelectHierarchyNode` (`:310-316`) only sets
`SelectedEntity`; the selection *service* is fed exclusively by
`UpdateHierarchySelection` / `SelectViewportEntity` (`:147-161`), which are
driven by hierarchy-row clicks (`MainWindow.axaml.cs:820`, `:851`).

Consequence: after `AddSelectedMeshToScene`, the Inspector shows the new entity
but the multi-selection set is empty, so anything that reads
`TopLevelSelectedSceneEntityIds()` sees nothing. `DeleteSelected` has a
`_selectedEntity` fallback (`:2859-2865`), so it degrades gracefully today.
This is **not** fixed here and is **not** part of B6; it is recorded so it is not
mistaken for the B6 cause later, and so the badge never gets used as a proxy for
"a selection exists" in a future gate.

## 7. Blast radius: what else this fix makes truthful

Ops 71/72 also feed two surfaces that were silently wrong before:

- the **Hierarchy presentation summary** (`MainViewModel.cs:2680-2690`), where a
  failing op 71 previously left the summary at the literal `"Entity"`;
- the **Camera and RigidBody inspector blocks** (`:4030-4069`), both gated by the
  same `HasComponentById`.

Both are now correct, which is why the entire managed suite (C2) was mandatory
rather than optional. It was run in both configurations and returned `98 / 98`.

## 8. What F2 forbade, and what it now establishes

Forbidden (unchanged, all honoured):

- raising `UiTimeout`;
- adding retries around `WaitForInspectorValue`;
- skipping or quarantining B6;
- touching `MeshComponent` (the native property surface was always correct);
- asserting a root cause without an observation.

Established: the root cause is a missing internal capacity registration for two
already-declared fetch ops; it was proven twice (UI observation and direct native
probe) on hash-identified binaries, fixed in four lines, and re-proven green in
both configurations — isolated B6, `test_bridge` 178/178, the F3 I1–I9 gates,
C1 5/5, and the full suite at `98 / 98`.

## 9. Exit criteria

| Criterion | Result |
|---|---|
| Native add-mesh chain proven correct on real evidence | PASS (§2.1) |
| Discriminating observation executed as designed | PASS (§2.1) |
| Root cause proven by an independent native probe | PASS (§2.2) |
| Cause located with file:line, and its introduction identified | PASS (§2.3) |
| Fix applied without an ABI, scene-format or test-source change | PASS (§4) |
| Probe re-run shows ops 71/72 serving real values | PASS (§5.1) |
| Isolated B6 green in both configurations | PASS (§5.2) |
| Native `test_bridge` 178/178 in both configurations | PASS (§5.3) |
| Full managed suite `98 / 98` in both configurations | PASS (§5.4) |
| F3 gates I1–I9 and C1 re-run after the binary change | PASS (§5.5) |
| Post-fix binaries hash-pinned | PASS (§5.6) |
| Git action performed | **NONE** |

`UI-VP F2 — ROOT CAUSE PROVEN (NATIVE CAPACITY TABLE OMITTED OPS 71/72) — FIX APPLIED — B6 GREEN 98/98 BOTH CONFIGS — NO GIT ACTION`

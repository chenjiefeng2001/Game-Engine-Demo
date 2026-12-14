# UI-Viewport F4 — Repository Handoff Plan (no Git actions performed)

**Status**: PLAN ONLY — NOTHING COMMITTED, NOTHING STAGED, NO GIT COMMAND RUN.
The F2 native fix adds four lines to `bridge/src/EngineHost.cpp`, which was
already in this tree's modified set; it changes no file category and no commit
shape below.
**Date**: 2026-11-21
**Branch**: `avalonia` (last commit `bb76cea`, 2026-11-13)
**Constraint honoured**: the viewport finalization track has **no** Git
authorization. This document describes what a future, separately authorised
handoff would have to contain; it does not perform any part of it.

## 1. Current working-tree inventory (measured, not estimated)

Measured with `git status --porcelain` and `git status --porcelain -uall`:

| Area | Modified (`M`) | Untracked (expanded) |
|---|---|---|
| `bridge/` | 6 | 2 |
| `editor_avalonia/` | 13 | 15 |
| `engine/` | 14 | 1 |
| `tests/` | 13 | 25 |
| `assets/` | 0 | 3 |
| `docs/` | 2 | 59 |
| `third_party/` (submodule pointers) | 3 | 0 |
| `crashes/` | 0 | 195 |
| **Total entries** | **51** | **300 files** (96 entries in collapsed mode) |

`git status --porcelain` reports 51 `M` and 96 `??`; the 96 collapse to 300 files,
of which 195 are the crash dumps in §4.

## 2. Change classification

### 2.1 First-party source (must ship with the viewport work)

| Subsystem | Files | Why it belongs to this work |
|---|---|---|
| `bridge/` | `include/editor_bridge/capi.h`, `src/EngineHost.{h,cpp}`, `src/EditorSession.{h,cpp}`, `src/capi.cpp`, plus new `src/ViewportResourceRetirement.h`, `src/ViewportRuntimeContract.h` | VP3–VP6 additive ops (76 `SET_VIEWPORT_GRID`, 77 `SET_VIEWPORT_OVERLAYS`), pick/region fetch, viewport runtime contract and resource retirement, plus the four-line F2 capacity registration for fetch ops 71/72. **ABI stays `v1.25 / 78`** — the diff moves `OP_COUNT` 70 → 78, i.e. the additive ops only; F2 added no op. |
| `engine/` | `include/Engine/...` (Application, `Core/GameObject/GameObject`, `Core/RHI/MeshRenderer`, `Core/Scene/Scene`, `Editor/EditorCamera`, `OpenGL/OpenGLFramebuffer`, `Rendering/RenderGraph`), `src/...` (the same seven, `.cpp`), new `include/Engine/Rendering/GraphRetirement.h` (7 modified headers + 7 modified sources + 1 new header) | mesh Object-ID surface, editor camera contract, framebuffer/DIP surface, render-graph retirement. **`SceneSerializerV1.cpp` is not in the diff** — scene format untouched at `kFormatVersion = 2`. |
| `editor_avalonia/` | `MainWindow.axaml(.cs)`, `MainViewModel.cs`, `App.axaml`, `AvaloniaEditor.csproj`, `Native/EditorBridgeApi.cs`, `Services/*` (D3/R2 pick gates, host service, display geometry, frame presenter), plus new `Diagnostics/`, `Hierarchy/`, `Layout/`, `Services/RegionPickResult.cs`, `Viewport/` | the actual UI-VP delivery: hierarchy projection/selection, responsive layout, viewport state/camera/workspace stores, gizmo math+overlay, frame telemetry. |
| `tests/` | `EditorAvalonia.IntegrationTests/` (6 modified, 19 new `.cs`), `test_bridge/` (5 modified, 5 new viewport tests), `test_content/EditorCameraExternalInputTest.cpp` (new), `CMakeLists.txt`, `test_renderer/RenderGraphSG6Test.cpp` | the gates that produce the evidence in VP8/VP9/F3. Tree totals under `tests/`: **13 modified + 25 new** files. |
| `assets/` | `shaders/mesh_pick.vert`, `object_id_highlight.{vert,frag}` | production pick + highlight shaders used by the gates. |

### 2.2 Documentation (must ship; see §3 for the risk)

59 untracked documents, partitioned so the counts sum exactly to 59:
29 `UI-VP*`, 5 `UI-Viewport*` (F1–F4 plus `UI-Viewport-Delivery-Status.md`),
11 `P8-G*`, 6 `UI-HR*` plus `UI-Hierarchy-Reconstruction-Delivery-Status.md`,
and 7 `UI-R*` = five `UI-R0…R6*` + `UI-RA-Grid-Responsive-Contract.md` +
`UI-Responsive-Layout-Delivery-Status.md`.
Two tracked documents are modified: `docs/P8-Scene-Composition-Delivery-Status.md`
(+29/−6) and `docs/Project-Gap-Register.md` (+2/−2, invariant preserved).

### 2.3 Submodules — **do not stage, do not commit**

| Submodule | Pointer | State |
|---|---|---|
| `third_party/d3d12ma` | unchanged position | content-modified worktree |
| `third_party/openal-soft` | unchanged position | content-modified worktree |
| `third_party/vma` | unchanged position | content-modified worktree |

`git status` shows them as ` M third_party/<name>` purely because their worktrees
are dirty; their **committed pointers are unchanged** (`git submodule status`
lists no `+`/`-`/`U`). Any future commit must therefore either (a) exclude them
(a plain `git add` of explicit paths does that automatically), or (b) be
explicitly authorised to bump them. This document recommends (a): the three dirty
worktrees are pre-existing environment state, not viewport deliverables.

## 3. The single biggest handoff risk: all viewport documentation is untracked

`git ls-files docs | grep UI-VP` returns **nothing**. A fresh clone of `bb76cea`
contains no VP0–VP9 closure record, no viewport contract, no delivery-status
index — the phases would be CLOSED in the working tree and invisible to anyone
else. Any meaningful RC freeze must include the 59 untracked documents, or at
minimum the 29 `UI-VP*` files plus `UI-Viewport-Delivery-Status.md`.

The F1 audit (`docs/UI-Viewport-F1-Closure-Audit.md` §1) additionally records one
header that was never updated at closure:
`docs/UI-VP7-Editor-Integration-Contract.md` still says `FROZEN / IN PROGRESS`
while its closure doc and the index say CLOSED — COMPLETE. That header should be
fixed in the same handoff (header-only, no behaviour claim).

## 4. `crashes/` exclusion decision

| Fact | Value |
|---|---|
| Files | 195 (39 `.dmp`) |
| Size | 1 826 MB (1 825.6 MB is `.dmp`) |
| Time range | `2026-09-30 17:49` — `2026-11-14 18:13` |
| Tracked? | no (`git ls-files crashes` is empty; `crashes/` is untracked) |
| Ignored? | **no** — there is no `crash` entry in `.gitignore`, which is why it appears as `?? crashes/` |

**Decision: exclude, and do not commit.** These are local engine crash reports
from September and mid-November; none is evidence for any viewport phase, several
predate the current binaries, and 1.8 GB of minidumps must never enter history.
Two acceptable ways to keep the exclusion durable, both requiring authorization
this track does not have:

- add `crashes/` to `.gitignore` (a tracked-file change), or
- add it to `.git/info/exclude` (local-only, no repository change).

The second is the lower-risk option and is what this plan recommends; the first
is preferable for the project as a whole and should be raised with whoever owns
repository policy.

## 5. Handoff commit shape (proposed, not executed)

If and when authorization exists, one commit per coherent unit is safer than a
single 153-entry commit (48 modified non-submodule files + 105 untracked non-crash
files; the 59 documents are inside that 105):

1. `engine/` + `assets/` + `bridge/` first-party source (ABI additive, scene
   format untouched) — with the `test_bridge` results as the message body.
2. `editor_avalonia/` first-party source.
3. `tests/` (the gates that produce the evidence).
4. `docs/` — tracked modifications **and** the 59 untracked documents, so the
   closure record is not orphaned.
5. Nothing for `third_party/*` (dirty worktrees preserved).
6. Nothing for `crashes/` (excluded per §4).

Each commit message should cite the closure document it implements, not a vague
"viewport work".

## 6. Pre-handoff checks (all currently satisfied, re-verify before any commit)

| Check | Current value |
|---|---|
| ABI version / op count | `v1.25` / `78` (`capi.h:554`, `:750`) |
| Scene format | `2` (`engine/src/Core/Content/SceneSerializerV1.cpp:29`), serializer unmodified |
| `docs/Project-Gap-Register.md` numstat | `2/2` |
| Docs encoding | UTF-8, no BOM, zero `U+FFFD` in every viewport document touched by this track |
| Submodule pointers | unchanged (3 dirty worktrees only) |
| Binary pins (post-B6-fix) | native `EditorBridge.dll` `16AEB761…` Debug / `046E441B…` Release; managed `4A6DDF09…` unchanged; test DLL `E9143C68…` / `398F0FC1…` unchanged |
| Test-source changes by this track | **none** (the gold test DLL hashes are identical to the pre-fix pin) |
| Commits made by this track | **none** |

## 7. Known-issue ledger (decision per entry)

| Issue | Location | Status | Decision |
|---|---|---|---|
| B6 `MeshGuidValue` timeout | `tests/EditorAvalonia.IntegrationTests/B6MeshEditorUITests.cs:59` | **CLOSED** 2026-11-21 | Root-caused to fetch ops 71/72 missing from `EngineHost::FetchCapacityForOp`; fixed natively, B6 green in both configs. No timeout/retry/skip. Record: `docs/UI-Viewport-F2-B6-AddMesh-Chain-Trace.md`. |
| `GetComponentPropertyById` collapses a negative bridge code into `string.Empty` | `editor_avalonia/Services/EditorHostService.cs:2395` | **CLOSED 2026-11-24** | Negative codes now return `null`; empty/whitespace stay real values. Boundary: `editor_avalonia/Services/ComponentPropertyBoundary.cs`; Nova text null rejection: `PropertyDefinition.TryCoerce`; record: `docs/UI-Viewport-F4-Finalization.md`. |
| `ResolvePendingSelectionIntent` does not feed the selection service, so `SelectionCountBadge` reads `0` after an asset-browser add | `editor_avalonia/ViewModels/MainViewModel.cs:2810-2830` | **CLOSED 2026-11-24** | Resolution feeds `HierarchySelectionService` first; Nova footer prune/echo fix in `HierarchyPanelViewModel`; UIA gate: `RealProcessF4Tests`; record: `docs/UI-Viewport-F4-Finalization.md`. |
| `docs/UI-VP7-Editor-Integration-Contract.md` header still says `FROZEN / IN PROGRESS` | header line of that file | open — documentation cosmetics | Deliberately untouched by this track; a future handoff may correct the header only (no behaviour claim). |
| Two sub-part records carry headers that predate their parent phase's closure: `UI-VP1-B-Camera-State-Integration.md` (`PARTIAL`, "VP1 cannot close") and `UI-VP3-C-Hover-Picking.md` (`NATIVE VERIFIED`, pixel evidence native-only) | those two files' header lines | closed by later parts, header stale | Superseded by `UI-VP1-D/E` and `UI-VP3-D` respectively; listed in `docs/UI-Viewport-F1-Closure-Audit.md` §1 and deliberately left verbatim. |
| `crashes/` untracked and un-ignored (195 files, 1.83 GB) | repository root | decided — exclude | Must not be committed; durable exclusion needs authorization (§4). |

No row in this ledger is an open managed-test failure. The `98 / 98 / 0` result in
both configurations is the current state (`docs/UI-Viewport-F3-RC-Evidence-Checklist.md` §5).

## 8. F4 exit criteria

| Criterion | Result |
|---|---|
| Working tree inventoried with exact counts | PASS (§1) |
| Every change classified into first-party / docs / submodule / excluded | PASS (§2) |
| Untracked-documentation risk quantified and named | PASS (§3) |
| `crashes/` decision made, with two durable options | PASS (§4) |
| Commit shape proposed without performing it | PASS (§5) |
| Known-issue ledger with a decision per entry | PASS (§7) |
| Git actions performed | **NONE** |

`UI-VP F4 — HANDOFF PLAN COMPLETE — B6 CLOSED IN LEDGER — NO GIT ACTION PERFORMED`

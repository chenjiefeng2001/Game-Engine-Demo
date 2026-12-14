# UI-Viewport F1 — Static Closure Audit

**Status**: STATIC AUDIT ONLY — NO RUN EVIDENCE FROM F1 (later runs are cited, not performed here)
**Date**: 2026-11-21
**Branch**: `avalonia`
**Scope**: F1 of the UI-Viewport finalization track (F1–F4). This document
contains **no** performance numbers and **no** new test runs. Every claim below
is read out of the working tree; where a claim needs a gate it points at the
gate that already exists instead of restating a result.

## 1. Phase status lines (as published in the repository)

| Phase | Published status | Closure document | File present |
|---|---|---|---|
| VP0 Architecture Audit | CLOSED / VERIFIED | `docs/UI-VP0-Viewport-Architecture-Audit.md` | yes (untracked) |
| VP-A Viewport Contract | FROZEN | `docs/UI-VP-A-Viewport-Contract.md` (§9 = VP9 scope) | yes (untracked) |
| VP1 Architecture & State Model | CLOSED / COMPLETE (A/B/C/D; E PASS) | `docs/UI-VP1-Viewport-Architecture-Closure.md`, `…/UI-VP1-B-Camera-State-Integration.md`, `…/UI-VP1-D-Runtime-Contract-Partial.md`, `…/UI-VP1-E-Final-Integration-Acceptance.md` | yes (all untracked) |
| VP2 Camera Navigation | CLOSED / ACCEPTED (scope-bound) | `docs/UI-VP2-Camera-Navigation.md` | yes (untracked) |
| HR3 Shared Selection API | INTEGRATED / PARTIAL | `docs/UI-HR3-Selection-Partial.md` | yes (untracked) |
| VP3 3D Picking & Selection | CLOSED — COMPLETE | `docs/UI-VP3-3D-Picking-Selection-Partial.md` (+ C/D/E/E0/F/G parts) | yes (all untracked) |
| VP4 Transform Tools / Gizmo | CLOSED — COMPLETE | `docs/UI-VP4-D-Integrated-Acceptance-Closure.md` (+ A/B/C) | yes (all untracked) |
| VP5 Grid / Snap | CLOSED — COMPLETE | `docs/UI-VP5-Closure.md` | yes (untracked) |
| VP6 Display / Overlay | CLOSED — COMPLETE | `docs/UI-VP6-Closure.md` | yes (untracked) |
| VP7 Editor Integration | CLOSED — COMPLETE | `docs/UI-VP7-Closure.md` | yes (untracked) |
| VP8 Performance / Persistence / DPI | CLOSED — COMPLETE (+ gate hardening 2026-11-21) | `docs/UI-VP8-Closure.md`, `…/UI-VP8-Performance-Persistence-DPI-Contract.md`, `…/UI-VP8-Performance-Gate-Hardening.md` | yes (all untracked) |
| VP9 Integrated Verification | CLOSED — COMPLETE | `docs/UI-VP9-Integrated-Verification-Closure.md` | yes (untracked) |
| Delivery status (index) | all of the above | `docs/UI-Viewport-Delivery-Status.md` | yes (untracked) |

No phase document contradicts the status table in
`docs/UI-Viewport-Delivery-Status.md`: each of the twelve phase `**Status**`
headers above (VP0, VP-A, VP1, VP2, HR3, VP3–VP9) was read directly from its
file, not copied from the index, and the index's own header was read the same way.

**One inconsistency, recorded rather than silently repaired**:
`docs/UI-VP7-Editor-Integration-Contract.md` still says `FROZEN / IN PROGRESS`
while `docs/UI-VP7-Closure.md` and the index say CLOSED — COMPLETE. That is a
contract header that was never updated at closure; behaviour is described in the
closure doc, and the delivery index (the authoritative status surface) says
CLOSED. It is listed here so the finalization track does not pretend the tree is
clean. It needs a header-only fix, and that fix is **not** made in F1 (F1 is
static audit only).

Scope of that word "one": it counts inconsistencies between a **closure-level**
header and the index. Two *sub-part* records also carry headers that predate
their parent phase's closure, and they are deliberately left verbatim:

| Record | Header | Parent closure that supersedes it |
|---|---|---|
| `docs/UI-VP1-B-Camera-State-Integration.md` | `PARTIAL / … RUNTIME REQUEST CONTRACT PENDING`, and its body ends "VP1 cannot close" | `docs/UI-VP1-Viewport-Architecture-Closure.md` — `CLOSED - COMPLETE (VP1-A/B/C/D CLOSED; VP1-E PASS)`, with the runtime contract delivered in `UI-VP1-D-*` and accepted in `UI-VP1-E-*` |
| `docs/UI-VP3-C-Hover-Picking.md` | `IMPLEMENTED / NATIVE VERIFIED; pixel evidence is native-only` | `docs/UI-VP3-3D-Picking-Selection-Partial.md:109` — `VP3-A … VP3-C … are CLOSED`, with the real-Editor pixel evidence delivered by VP3-D on the same Object-ID attachment |

Neither is a contradictory claim about the present: both are dated part records
whose "pending" item was completed by a later part of the same phase. They are
listed so the reader does not rediscover them and conclude the audit missed them,
and they are **not** rewritten here.

## 2. Hard invariants

| Invariant | Where it is declared | Observed value in the working tree | Verdict |
|---|---|---|---|
| ABI version | `bridge/include/editor_bridge/capi.h:554` | `#define ENGINE_HOST_ABI_VERSION ((1 << 16) \| 25)` → `v1.25` | matches |
| ABI op count | `bridge/include/editor_bridge/capi.h:750` | `ENGINE_HOST_OP_COUNT = 78` | matches |
| Last ABI-adding phase | `capi.h` comment block above the macro | `v1.23 → v1.24 (VP5)` op `76 SET_VIEWPORT_GRID`; `v1.24 → v1.25 (VP6)` op `77 SET_VIEWPORT_OVERLAYS` | VP7/VP8/VP9 added no op |
| Scene format version | `engine/src/Core/Content/SceneSerializerV1.cpp:29` | `constexpr int kFormatVersion = 2` | matches (`Scene v2`) |
| Serializer compatibility rule | same file `:115` | `if (version < 1 \|\| version > kFormatVersion)` → reject | unchanged |

Cross-check against the diff: the only ABI-surface edits in the working tree are
`bridge/include/editor_bridge/capi.h` (+102/−2), `bridge/src/capi.cpp` (+11/−0)
and `tests/test_bridge/test_editor_capi.cpp` — i.e. the VP3–VP6 additive ops and
their native tests, nothing after VP6. There is **no** `SceneSerializerV1`
modification in the working tree, so `kFormatVersion = 2` above is the pre-existing
value and not a re-introduction.

## 3. Test-surface inventory (static)

- `tests/EditorAvalonia.IntegrationTests` declares **98** `[TestMethod]`s across 21
  files — the same 98 that VP9's full-suite run reported
  (`98 total / 97 passed / 1 failed` in both configurations, the single failure
  being B6 `MeshGuidValue`). After the F2 native fix the full suite is
  **98 / 98 / 0** in both configurations; see
  `docs/UI-Viewport-F2-B6-AddMesh-Chain-Trace.md` §5 and F3 §5.
- The viewport gates that back the phase statuses:
  `ViewportIntegrationUITests` (1), `ViewportDpiMatrixUITests` (1),
  `ViewportPerformanceUITests` (3), `ViewportStabilityUITests` (2),
  `ViewportPersistenceUITests` (2), `ViewportGizmoUITests` (8),
  `ViewportCameraNavigationTests` (6), `ViewportPersistenceAndTelemetryTests` (11),
  plus the managed-only suites (`ViewportGizmoMathTests` 23, `ViewportStateTests`
  3, `RegionPickResultTests` 2, `HierarchySelectionTests` 7,
  `HierarchyProjectionTests` 3).
- Nothing in F1 re-runs them. Their evidence is the recorded runs in
  `docs/UI-VP8-Closure.md` (VP8), `docs/UI-VP9-Integrated-Verification-Closure.md`
  (VP9 full suite) and `docs/UI-VP8-Performance-Gate-Hardening.md` (the
  post-VP9 gate fix). The post-B6-fix re-execution of I1–I9 and C1/C2 is recorded
  in F2 §5 and F3 §5.

## 4. Repository state facts (for handoff)

Measured with `git status --porcelain` / `git status -uall` in the working tree:

| Fact | Value |
|---|---|
| Last commit | `bb76cea` — *docs: record P6, P7 and P8 gate closures and reconciliation status* (2026-11-13) |
| Changed tracked entries | 51 (`M`) |
| Untracked entries (expanded, `-uall`) | 300 files, in 96 collapsed entries |
| Untracked, by area | `docs` 59 · `crashes` 195 · `tests` 25 · `editor_avalonia` 15 · `assets` 3 · `bridge` 2 · `engine` 1 |
| Dirty submodules | `third_party/d3d12ma`, `third_party/openal-soft`, `third_party/vma` (content-modified, position unchanged) |
| `docs/Project-Gap-Register.md` numstat | `2/2` (invariant preserved) |

**All viewport documentation is untracked.** `git ls-files docs | grep UI-VP`
returns nothing: 29 `UI-VP*` files plus 5 `UI-Viewport*` (the F1–F4
audit/handoff records plus `UI-Viewport-Delivery-Status.md`), 11 `P8-G*`,
6 `UI-HR*` plus `UI-Hierarchy-Reconstruction-Delivery-Status.md`,
and 7 `UI-R*` (five `UI-R0…R6*`, `UI-RA-Grid-Responsive-Contract.md`, and
`UI-Responsive-Layout-Delivery-Status.md`) — **59 documents in total**, a
mutually exclusive partition that sums exactly. A fresh clone of
`bb76cea` contains **none** of the VP0–VP9 closure records. This is not a
viewport defect, but it is the single largest handoff risk in this repository and
it must be resolved before an RC freeze can be called meaningful.

The untracked `crashes/` directory holds 195 files / 1 826 MB (39 `.dmp` files);
the newest entry is `2026-11-14`, so it does not belong to any viewport phase and
should be excluded from the RC commit set (decision recorded in F4, not here).

## 5. What F1 deliberately does not claim

- No statement about performance, DPI, persistence or stability is repeated here
  from memory; each one lives in its closure document with its own numbers.
- No new gate was written or run for F1.
- The `UI-VP7-Editor-Integration-Contract.md` header inconsistency is reported,
  not fixed.
- B6 `MeshGuidValue` was an independent known issue
  (`tests/EditorAvalonia.IntegrationTests/B6MeshEditorUITests.cs:59`,
  60 s `UiTimeout`). It has since been **fixed at the native capacity table**
  (`bridge/src/EngineHost.cpp`, ops 71/72) and passes in both configurations
  without any change to B6's timeout, retry or source — F2 §1–§5.
- F1 deliberately did **not** rewrite the historical per-phase records that
  carry the pre-fix B6 sentence. For the handoff reader, those are:
  `UI-VP3-3D-Picking-Selection-Partial.md:113`, `UI-VP3-F-HR3-Selection-UIA.md:20`,
  `UI-VP3-G-Integrated-Acceptance.md:39`, `UI-VP4-A-Gizmo-Core-Closure.md:52`,
  `UI-VP4-C-Gizmo-Interaction-Closure.md:89`,
  `UI-VP4-D-Integrated-Acceptance-Closure.md:71`, `UI-VP5-Closure.md:72`,
  `UI-VP6-Closure.md:65`, `UI-VP7-Editor-Integration-Contract.md:103`,
  `UI-VP8-Performance-Persistence-DPI-Contract.md:231`,
  `UI-VP8-Performance-Gate-Hardening.md:267`, plus the per-phase summaries inside
  `UI-Viewport-Delivery-Status.md`. Each is a frozen record of its own date; the
  current status is the F2 record and the top-of-index reading note.

## 6. F1 exit criteria

| Criterion | Result |
|---|---|
| Every VP0–VP9 phase has a closure document that exists on disk | PASS (12 phase rows plus the index row, all listed in §1, all 13 paths verified to exist) |
| Index status table agrees with every closure document header | PASS, except the VP7 contract header noted in §1 |
| ABI `v1.25 / 78 ops` declared and observed | PASS |
| Scene format `v2` declared and observed, serializer untouched | PASS |
| Test-surface count consistent with the VP9 full-suite record (98) | PASS |
| Nothing committed; submodule dirt preserved | PASS |
| Untracked documentation risk identified with a count | PASS (59 docs) |
| B6 known issue status | **closed** — fixed natively, 98/98 in both configs (F2 §5) |

`UI-VP F1 — STATIC CLOSURE AUDIT COMPLETE — B6 CLOSED AFTER F2 — NO NEW RUN EVIDENCE FROM F1`

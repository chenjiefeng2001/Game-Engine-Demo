# P8 G8-6 - Final Acceptance Report

**Status**: CLOSED / ACCEPTED
**Final state**: `P8 - CLOSED - COMPLETE - SCENE COMPOSITION & PREFAB WORKFLOW DELIVERED - SCOPE-BOUND`

## 1. Accepted delivery index

| Gate | Status | Primary evidence |
|---|---|---|
| G0 | CLOSED/ACCEPTED | Scene Composition Map |
| Gate A | FROZEN | Composition Contract |
| G1 | CLOSED | Parent-Child Core |
| G2 | CLOSED | Hierarchy Editor |
| G3 | CORE ACCEPTED | Duplicate / Subtree Clone |
| G4 | CLOSED | Prefab Asset Model, Reader/Writer, Editor Workflow |
| G5 | CORE ACCEPTED | Prefab Instance + ABI v1.16 / 63 |
| G6 | CLOSED | Override, Revert, Apply, Recovery |
| G7-0..G7-7 | CLOSED | Source Reconciliation + ABI/UI + Persistence |
| G8-0..G8-5 | CLOSED/VERIFIED | integrated baseline, scenario contract, native/UIA/persistence/regression |

ABI: **v1.20 / 70 ops**, operation IDs 0-69 unchanged.

## 2. G8 additions

- `G8IntegratedHierarchyPrefabWorkflow` native integration:
  hierarchy, duplicate/undo/redo, capture, instantiate, mapping, override,
  revert, Apply, conflict, Keep Local, reconciliation, cold restart.
- `ExecutorRejectsExternalChildBeforeDeletingMappedSubtree` (G7-7 final assertion):
  external non-Instance child blocks deletion fail-closed; mapped and external
  entities plus metadata remain unchanged.
- `Prefab_lifecycle_create_instantiate_and_restart` UIA:
  real Create Prefab + Instantiate + hierarchy persistence across editor restart.

## 3. Executed evidence

- Native selected `PrefabInstanceTest.*`: **34/34 PASS** Debug, **34/34 PASS**
  Release.
- Targeted UIA: **4/4 PASS** Debug, **4/4 PASS** Release.
- `test_content`: not rerun (no content changes).
- Full native inventory: not rerun by G8 selective policy.
- Accepted pre-G8 baseline: Native 1307/1305, PICK-01 + SDK skip;
  `test_content` 183 (182+1 skip); `test_bridge` 160/160; Managed static 387.
- G8 managed static count: **388** (static, not executed).

No new stable failure was observed. The historical GPU MaterialEdit transient is
not a G8 failure.

## 4. Apply / Recovery / Reconciliation

- Apply -> new Source -> second Instance OutOfDate -> Keep Local -> Execute is
  covered by G8 integrated native flow.
- Conflict/unsupported/missing-source/recovery-required safety is covered by
  accepted G6/G7 tests and the G8 protected-subtree assertion.
- Recovery fault injection is not rerun; accepted G6 Recovery evidence remains
  authoritative.
- Source Identity advances only for the explicitly operated Instance; A/B/C
  isolation is covered by G7-6 and G8 integration.

## 5. UIA coverage

UIA-1: create/instantiate/save/restart. UIA-2: override/revert/apply/history.
UIA-3: reconciliation conflict/take-source/keep-local/persistence.
UIA does not cover every field combination; native tests cover field and
structural cases. No full UIA suite rerun.

## 6. Known limits / unverified items

- 3D Picking not implemented; drag UIA is historically indirect.
- Nested Prefab / Variant, Skinning/Material/Texture Overrides, automatic
  all-Instance update, multiplayer/scene merge unsupported.
- G4 Prefab file not in current hash; orphan candidate cleanup is a follow-up.
- Apply uses Recovery Record rather than a natural cross-domain atomic commit.
- PICK-01, SDK skip and historical GPU flake remain exceptions.
- Full Native inventory and unrelated UIA suites were intentionally not rerun.
- Keep Local/Manual Edit UIA coverage is Keep Local restart only; Manual Edit is
  covered by native persistence tests, not a separate UIA case.

## 7. Git state

- Branch: `avalonia`.
- HEAD before G8 work: `bb76cea`.
- G7-6/G7-7 docs, G8 docs and test additions remain uncommitted.
- Dirty `third_party/d3d12ma`, `openal-soft`, `vma` and `crashes/` are untouched.
- No commit/push/merge/tag was performed in this G8 pass.

## 8. Final acceptance

G8-6 was accepted within the stated selective-test scope. Final states:

- `P8-G8-6 - PASS - CLOSED - FINAL ACCEPTANCE VERIFIED`
- `P8 - CLOSED - COMPLETE - SCENE COMPOSITION & PREFAB WORKFLOW DELIVERED - SCOPE-BOUND`

No new feature expansion and no historical Gate reopen is authorized.

# P8 G7-6 - Persistence / History / Cold Restart Closure

**Status**: SUBMITTED - PENDING ACCEPTANCE
**Gate**: P8-G7-6 Persistence / History / Cold Restart
**Baseline**: G7-5 CLOSED / G7-A FROZEN
**Scope**: persistence, cold restart, isolation and repeated-reconciliation verification; no ABI or production-surface change.

## 1. Persisted reconciliation state

Verified:

- unresolved conflict records and latest-source identity survive Save/reopen;
- Source Identity (`sourceRevision`, `sourceDigest`, `sourcePath`) survives;
- Local ID Mapping and retained Override values survive;
- conflict state is cleared only after successful resolution/executor commit;
- `syncState` is reconstructed as `conflict`, `overrides` or `clean`.

Existing G7-3 coverage:
`ConflictStatePersistsColdStartAndResolutionUndoRedo` saves an unresolved
conflict, reopens, resolves it, and checks Undo/Redo restoration.

## 2. Resolution modes after restart

New focused tests:

### `ReconciliationResolutionModesSurviveColdRestart`

- creates two conflicting Transform fields;
- resolves `position.x` with Keep Local;
- resolves `position.y` with Manual Edit;
- executes Reconciliation;
- saves and reopens;
- asserts Source Identity, two Override values and final Scene values survive.

### `TakeSourceResolutionSurvivesColdRestart`

- resolves the conflict with Take Source;
- executes Reconciliation;
- saves and reopens;
- asserts Latest Scene value, empty Overrides, Source Identity and Mapping survive.

## 3. Multi-instance isolation / repeated execution

`RepeatedReconciliationIsStableAndInstanceScoped`:

- publishes one Latest Source;
- reconciles instance A;
- asserts instance B keeps its old Source Identity and old Scene value;
- executes A a second time and asserts byte-identical Source Identity and
  Local Mapping stability;
- reconciles B independently;
- saves/reopens and asserts both instances keep distinct Scene IDs, the same
  Latest Source and independent mappings.

## 4. Undo / Redo consistency

Existing evidence remains authoritative:

- G7-3 `ConflictStatePersistsColdStartAndResolutionUndoRedo` restores conflict
  metadata, Scene value and `syncState` through Undo/Redo;
- G7-4 `ExecutorAppliesFieldMergeAndCommitsSourceIdentity` restores pre/post
  Source Identity and Scene value through Undo/Redo.

No new Undo/Redo history semantics were introduced by G7-6.

## 5. Real-process persistence UIA

New targeted test:

`Prefab_keep_local_reconciliation_survives_editor_restart`

Flow: out-of-date -> Preview -> Keep Local -> Apply -> Save -> real editor
restart -> Up-to-date status + local Scene value `PosX=3.0` + retained
Override.

Targeted UIA Debug: PASS.
Targeted UIA Release: PASS.

The prior G7-5 Take Source UIA remains the second targeted workflow case:
targeted UIA cases are 2/2 in each configuration when run individually.
Existing unrelated UIA tests were not rerun.

## 6. Evidence

- Native Debug/Release: `1306 executed / 1304 PASS`; 1 known PICK-01 and 1 SDK
  skip.
- `test_content`: `183 tests / 182 PASS + 1 skip`.
- `test_bridge`: `159/159`.
- Managed static: `387`; CTest entries: `22`.
- ABI unchanged: v1.20 / 70 ops.
- ABI layout/packet structures unchanged.

Existing PICK-01 and SDK skip are historical registrations.

## 7. Scope limits / next gate

G7-6 adds verification only. It does not change reconciliation protocols,
ABI, Inspector controls, Prefab publication, or unrelated UIA behavior. G7-7
owns whole-P8 integrated closure, including the previously noted external
child-entity protection assertion around Instance subtree deletion.

**Next**: P8-G7-7 Integrated Closure.
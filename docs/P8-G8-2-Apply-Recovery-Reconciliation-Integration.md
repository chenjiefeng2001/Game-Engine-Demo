# P8 G8-2 - Apply / Recovery / Reconciliation Integration

**Status**: CLOSED / VERIFIED
**Scope**: cross-phase state transitions, not a rerun of G6 Fault Matrix or G7 Diff tests.

## A. Apply then Reconciliation

`G8IntegratedHierarchyPrefabWorkflow`:

- Instance A gets an override and Apply; new Prefab Source is published;
- Instance B remains on old Source and observes OutOfDate;
- B Preview, conflict, Keep Local, Execute;
- A's Scene and Metadata remain unchanged;
- B commits new Source Identity and keeps its local Override;
- Save/reopen confirms independent Instance state.

Existing G7-4 and G7-6 tests additionally cover single Apply, field merge,
add/delete mapping and multi-instance isolation.

## B. Apply Recovery then Source Query

No new fault injection was added. Accepted G6 evidence remains authoritative:

- `StartupRecoveryCompletesPhase2AndIsIdempotent`
- `StartupRecoveryRetriesAfterPhase2PublishFailure`
- `Phase1FaultPointsKeepOldCurrentOrExposeRecovery`
- `Phase2FaultPointsKeepPhase1OrRecovery`

Those tests establish that Recovery completes Phase 2 with a valid current
Source and is idempotent. G7-1/G7-5 status tests establish that a later Instance
derives OutOfDate/SourceUnavailable from the current committed Source. G8 does
not claim a new combined fault-injection run.

## C. Conflict / unavailable / recovery safety

Reused accepted evidence:

- `ExecutorRejectsUnresolvedConflicts` — conflict blocks execute;
- `ReconciliationSourcesReadBaseLatestAndLocal` — missing Base does not fall back
  to Latest;
- G6 recovery tests — RecoveryRequired blocks ordinary edit/apply paths and
  fails closed;
- conflict persistence tests — errors do not silently clear Overrides/conflict.

## D. Entity structure protection

G7-7/G8 targeted evidence:

- Latest entity add/delete and Parent updates are covered by G7-4;
- mapping updates are covered by `ExecutorAddsLatestEntityAndUpdatesMapping` and
  `ExecutorDeletesLatestRemovedEntityAndMapping`;
- external child fail-closed is covered by
  `ExecutorRejectsExternalChildBeforeDeletingMappedSubtree`;
- G8 integrated flow verifies that no unrelated Instance is contaminated.

## Exit check

- Apply -> Reconciliation ordering works;
- no cross-instance pollution;
- Source Identity advances only for the operated Instance;
- external non-Instance children are never deleted;
- unresolved/recovery states fail closed.

**G8-2: CLOSED / VERIFIED**

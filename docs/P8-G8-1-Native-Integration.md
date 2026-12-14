# P8 G8-1 - Native End-to-End Integration

**Status**: CLOSED / VERIFIED
**Scope**: cross-gate native integration; existing low-level G1-G7 tests are reused,
not duplicated.

## New integrated coverage

`tests/test_bridge/test_prefab_instance.cpp`

`G8IntegratedHierarchyPrefabWorkflow` combines:

1. root + child creation and parent set;
2. Duplicate Subtree and unique Scene IDs;
3. subtree delete inside a Scene transaction;
4. Undo restores the duplicate, Redo removes it;
5. capture root+child into a committed Prefab;
6. instantiate twice with independent Local ID mappings;
7. Transform override, field Revert, re-edit;
8. Apply publishes the source and clears overrides;
9. second Instance detects OutOfDate, resolves a field conflict via Keep Local,
   executes Reconciliation;
10. Save / reopen verifies both Instances, distinct mappings, Source Identity,
    override value and Scene values.

New external-child protection assertion:

`ExecutorRejectsExternalChildBeforeDeletingMappedSubtree`

- mapped child is a Latest deletion candidate;
- non-Instance child exists under the instance root;
- executor fails closed with `subtree/mapping mismatch`;
- mapped child, external child, Source Identity and mapping remain unchanged.

## Invariants checked

- Scene Entity IDs unique;
- Prefab Local IDs unique;
- instance root anchor preserved;
- Local ID Mapping one-to-one and complete;
- parent links valid;
- Asset GUID stable;
- Source Identity digest/path/revision consistent;
- Override metadata matches values;
- unresolved conflict blocks execute;
- external subtree cannot be deleted through reconciliation;
- Save/reopen preserves identity and state.

## Reused evidence

G1-G3: hierarchy, duplicate, delete, Undo/Redo.
G4: capture, strict Writer/Reader, asset registration.
G5: instantiate, independent IDs, Scene v2 persistence.
G6: override, revert, two-phase Apply/Recovery.
G7: source resolution, diff, conflict, resolution, executor, persistence.

No duplicate low-level tests were added. G8 adds only cross-module combinations.

**G8-1: CLOSED / VERIFIED**

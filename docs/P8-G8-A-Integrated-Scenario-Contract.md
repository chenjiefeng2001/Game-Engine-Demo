# P8 G8-A - Integrated Scenario Contract

**Status**: FROZEN
**Based on**: G8-0 baseline
**Scope**: final integration acceptance scenarios; G1-G7 contracts remain frozen.

## Scenario A - Hierarchy + Duplicate

Required evidence:

1. multi-level parent/child creation;
2. Keep Local / Keep World reparent;
3. Duplicate Entity and Duplicate Subtree;
4. internal parent remapping;
5. subtree delete;
6. Undo / Redo;
7. Save / Cold Restart.

Exit: unique Scene IDs, correct parents, source entity unchanged, unrelated
entities unaffected, hierarchy restored.

## Scenario B - Capture / Publish / Instantiate

Required evidence:

1. capture selected Scene subtree;
2. commit Prefab asset;
3. content-addressed file + manifest + RevisionStore publish;
4. AssetBrowser row;
5. instantiate repeatedly;
6. independent IDs and Local ID mappings;
7. Save / Cold Restart.

Exit: stable Prefab GUID, independent Scene IDs, complete mapping, source
identity correct, no runtime/GPU resource duplication.

## Scenario C - Override / Revert

Required evidence:

1. Transform override;
2. Mesh guid, Camera, Collider, RigidBody where applicable;
3. automatic Override tracking;
4. Base-value and field Revert;
5. instance Revert;
6. Undo / Redo;
7. Save / Restart.

Exit: values and override counts consistent, no Prefab Revision change, anchor
and Scene IDs preserved, unsupported fields fail closed.

## Scenario D - Apply / Recovery

Required evidence:

1. multi-override Apply;
2. Phase 1 Prefab publish;
3. Phase 2 metadata publish;
4. Source Identity update and Override clear;
5. other Instance unchanged;
6. cold restart;
7. recovery idempotence/cleanup.

Exit: success only after Phase 2, GUID stable, metadata/revision consistent,
recovery record cleaned, interrupted recovery safe.

## Scenario E - Source Update / Reconciliation

Required evidence:

1. Source change and OutOfDate;
2. Base/Latest/Local resolution;
3. Preview;
4. automatic field merge;
5. conflict detection;
6. Take Source / Keep Local / Manual Edit;
7. Execute;
8. Save / Restart.

Exit: Source Identity updated, Mapping correct, Keep Local Override rebased,
conflict cleared, other Instances untouched.

## Scenario F - Multi-instance Isolation

Instances A/B/C:

- A: no overrides;
- B: multiple overrides;
- C: reconciliation conflict.

Exit: A reconciliation does not mutate B/C; B Apply does not auto-update A/C;
C conflict does not block A; root/mapping/Scene IDs and Source Identity remain
per-instance.

## Evidence mapping

| Scenario | Evidence |
|---|---|
| A | G1/G2/G3 accepted tests; G8 integrated native test duplicate/undo/redo |
| B | G4/G5 accepted tests; G8 integrated native test capture/instantiate/restart |
| C | G6 accepted tests; G8 integrated native test override/revert |
| D | G6 accepted tests; G8 Apply->Reconciliation integrated flow |
| E | G7 accepted tests; G8 integrated native reconciliation |
| F | G7-6 multi-instance test; G8 integrated two-instance restart |

**G8-A: FROZEN**

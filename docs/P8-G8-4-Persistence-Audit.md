# P8 G8-4 - Persistence / Serialization / Identity Audit

**Status**: CLOSED / VERIFIED
**Scope**: audit of existing persistence evidence plus the G8 Save/restart checks;
no new serialization features.

## 1. Persisted fields

| Field | Persisted | Evidence |
|---|---|---|
| Scene v2 entity IDs | yes | G1/G4 serializer tests |
| Parent references | yes | G1/G4 Scene v2 tests |
| Prefab GUID | yes | G4/G5 |
| Source revision/digest/path | yes | G5/G6/G7 |
| Local ID Mapping | yes | G5/G7 |
| Override localId/component/field/value | yes | G6 |
| Reconciliation latest digest/path | yes | G7-3 |
| Conflict records / stable IDs | yes, only unresolved | G7-3/G7-6 |
| syncState | yes, G6 enum only | G6/G7 |
| Recovery Record | yes | G6-4 |
| RevisionStore current | yes | G3/G6 |

`out_of_date` and `source_unavailable` are runtime-derived and are not persisted
as new enum values.

## 2. Cold-start state audit

| State | Expected / observed |
|---|---|
| clean | Scene + Source Identity restored; derived status up-to-date |
| overrides | Override list/values restored (`ReconciliationResolutionModesSurviveColdRestart`, Keep Local UIA restart) |
| out_of_date | Source digest/path re-resolved; status derived (`ReconciliationStatusAndPreviewJson`) |
| conflict | Conflict records/IDs restored (`ConflictStatePersistsColdStartAndResolutionUndoRedo`) |
| source_unavailable | Base read fails without Latest substitution (`ReconciliationSourcesReadBaseLatestAndLocal`) |
| apply_pending | Startup Recovery completes or remains explicit (G6-4-5) |
| recovery_required | fail-closed until explicit recovery (G6-4-5/G6-4-7) |

## 3. Compatibility audit

- Scene v1 loads and remains readable (`ContentPipelineTest` v1 cases).
- Scene v2 hierarchy and Prefab metadata remain valid.
- Legacy Prefab Instance is marked and cannot be silently bound to Latest
  (`ApplyCandidateValidatesExactSourceAndLegacyIdentity`).
- Legacy Source cannot be used for reconciliation/apply source lookup.
- ABI version and op count remain v1.20 / 70; no layout change.

## 4. Identity consistency

- Prefab GUID remains stable across Apply and Reconciliation.
- Instance Root Anchor and Scene Entity IDs remain stable where the Local ID
  survives.
- Local ID Mapping is one-to-one and complete on save/reload.
- Overrides after reconciliation are normalized against the Latest base.
- Apply and Reconciliation use separate state machines; Recovery Records are
  not created by reconciliation.

No new persistence bug was found. No new tests were added in this audit; G8
relies on the named accepted tests and the G8 native integration test.

**G8-4: CLOSED / VERIFIED**

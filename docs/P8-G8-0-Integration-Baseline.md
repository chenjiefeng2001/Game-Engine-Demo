# P8 G8-0 - Integration Baseline

**Status**: CLOSED / VERIFIED
**Type**: read-only evidence consolidation
**Baseline**: P8-G0 through G7 CLOSED

## 1. Evidence index

| Area | Accepted records |
|---|---|
| Scene hierarchy | G1 Parent-Child, G2 Hierarchy Editor, G3 Duplicate / Subtree Clone |
| Prefab asset | G4-0/G4-A, G4-1 Native Model, G4-2 Reader/Writer, G4-3 Asset Integration, G4-4 Editor Workflow, G4-5 Closure |
| Prefab instance | G5 Instance Metadata, Local ID Mapping, Scene v2 cold restart, ABI v1.16 / 63, ABI count reconciliation |
| Overrides | G6-1 Model, G6-2 Inspector Tracking, G6-3 Revert, G6-4 Apply/Recovery, G6-5 Closure |
| Source reconciliation | G7-0/G7-A, G7-1 Resolver, G7-2 Diff, G7-3 Conflict Resolution, G7-4 Executor, G7-5 ABI/UI, G7-6 Persistence, G7-7 Integrated Closure |

All records are under `docs/` and were reviewed for consistent source identity,
ABI, transaction and failure rules. No G1-G7 implementation was re-audited here.

## 2. Frozen integration baseline

- ABI: **v1.20 / 70 ops**, operation IDs 0-69 used, no gaps/renumbering.
- Scene: v2 runtime model; v1 compatibility retained by serializer tests.
- Asset types: Texture=0, Script=1, Mesh=2, Material=3, Prefab=4.
- Prefab format: `engine.prefab`, formatVersion=1, canonical JSON, full-byte digest.
- Instance metadata: Prefab GUID, source revision/digest/path, legacy flag,
  Local ID mapping, overrides, sync state, optional reconciliation state.
- Override metadata: localId/component/field/value; Base is derived from Source
  Identity, not stored separately.
- Reconciliation state: latest digest/path + stable conflict records only while
  unresolved.
- Recovery: Apply uses Phase 1/Phase 2 and Recovery Record; reconciliation does
  not publish or create recovery records.
- Source status: `out_of_date` and `source_unavailable` remain runtime-derived.

## 3. Prior accepted evidence

Latest accepted pre-G8 baseline:

- Native Debug/Release: `1307 executed / 1305 PASS`, 1 PICK-01, 1 SDK skip.
- `test_content`: 183 (182 PASS + 1 skip).
- `test_bridge`: 160/160.
- Managed static: 387.
- Targeted UIA: Take Source workflow and Keep Local restart workflow pass in
  Debug and Release.
- ABI: v1.20 / 70 ops.

Known exceptions:

- PICK-01 `EditorHostAbiTest.D3PickRequestPumpFetchHappyPath`.
- SDK/shaderc conditional skip.
- Historical GPU flake `MeshProductionPixelTest.MaterialEditUpdatesProductionPixels`.
- G6 FaultPoint 3/4 remains historical first-publish evidence.
- G2 3D Picking is not implemented; Drag UIA is indirectly covered by Outdent.
- G3 has partial historical coverage; no new claim is made here.
- Nested Prefab, Prefab Variant, Material/Texture/Skinning Overrides, automatic
  all-Instance update, multiplayer and scene merge remain unsupported.

## 4. Exit check

- G1-G7 evidence is complete and indexed.
- No new stable G7 failure exists.
- ABI, asset type, prefab format, RevisionStore and source identity baseline is
  explicit.
- All historical limitations have an owner or explicit unsupported status.

**G8-0: CLOSED / VERIFIED**

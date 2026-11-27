# P8 G8-3 - Editor End-to-End UIA Results

**Status**: CLOSED / VERIFIED
**Scope**: targeted real-process editor paths; not a full UIA suite rerun.

## Targeted results

Debug: **4/4 PASS**
Release: **4/4 PASS**

| Scenario | Test | Verified path |
|---|---|---|
| UIA-1 | `Prefab_lifecycle_create_instantiate_and_restart` | hierarchy source -> UI Create Prefab -> AssetBrowser row -> Instantiate button -> 4-node hierarchy -> Save -> real editor restart -> hierarchy and asset row restored |
| UIA-2 | `Prefab_instance_inspector_tracks_override_metadata` | Inspector edits, Override metadata, field/instance Revert, Apply, History |
| UIA-3 | `Prefab_reconciliation_status_preview_and_apply` | OutOfDate -> Preview -> stable conflict row -> Take Source -> Apply -> Up-to-date |
| UIA-3 persistence | `Prefab_keep_local_reconciliation_survives_editor_restart` | Preview -> Keep Local -> Apply -> Save -> restart -> Up-to-date + local value + Override retained |

UIA-1 uses a prepared native hierarchy and the real Create Prefab/Instantiate
buttons; instance status identity after restart is additionally covered by
UIA-2 and the native G8 integration test. The test does not claim UI automation
of every field type or Nested Prefab/Variant workflows.

Unrelated B6/T6/P2/D3 UIA tests were not rerun. Managed static tests are not used
as UIA evidence.

**G8-3: CLOSED / VERIFIED**

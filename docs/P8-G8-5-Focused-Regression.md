# P8 G8-5 - Focused Regression & Known Limit Review

**Status**: CLOSED / VERIFIED
**Policy**: selective regression; no full unrelated inventory rerun.

## Executed

Native bridge integration subset (Debug and Release):

- filter: `PrefabInstanceTest.*`
- result: **34/34 PASS** in each configuration.

This includes G1-G7 Prefab/Instance/Override/Apply/Reconciliation tests plus the
new G8 integrated flow and external-child protection assertion.

Targeted real-process UIA (Debug and Release):

- `Prefab_lifecycle_create_instantiate_and_restart`
- `Prefab_instance_inspector_tracks_override_metadata`
- `Prefab_reconciliation_status_preview_and_apply`
- `Prefab_keep_local_reconciliation_survives_editor_restart`
- result: **4/4 PASS** in each configuration.

Managed static count: **388** `[TestMethod]` declarations (static inventory,
not an execution claim).

## Not rerun by design

- full `test_bridge` / `test_content` inventory;
- unrelated Shader, Audio, Physics, Workspace, T6 and D3 UIA;
- G6 Fault Matrix fault injection;
- full workspace inventory.

Accepted pre-G8 baseline remains: Native `1307 executed / 1305 PASS`, 1 PICK-01,
1 SDK skip; `test_content` 183 (182 PASS + 1 skip); `test_bridge` 160/160;
Managed static 387. G8 adds one native integration test and one UIA test; the
total full-suite counts were not re-inventoried, so no combined P8 total is
claimed.

## Known limit review

| Item | Status |
|---|---|
| 3D Picking | not implemented (G2 scope) |
| Drag UIA independent verification | historical Outdent coverage only |
| Nested Prefab / Prefab Variant | unsupported |
| Skinning / Material / Texture Override | unsupported |
| G4 Prefab file not in current hash | accepted asset design limitation |
| Orphan candidate cleanup | follow-up governance |
| Apply cross-domain atomicity | Recovery Record, not inherently atomic |
| Multiplayer / scene merge | unsupported |
| PICK-01 | known historical failure |
| SDK shaderc skip | conditional environment |
| GPU MaterialEdit transient | historical flake; not a G8 stable failure |

No known limit is relabeled PASS. No Gate is reopened.

**G8-5: CLOSED / VERIFIED**

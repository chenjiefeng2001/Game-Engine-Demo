# UI-Viewport F4 — Finalization Record (F4-1 / F4-2)

**Status**: CLOSED — PRODUCTION READY
**Date**: 2026-11-24
**Branch**: `avalonia` (last commit `bb76cea`)
**ABI**: v1.25 / 78 ops — unchanged
**Scene format**: v2 — unchanged (`SceneSerializerV1::kFormatVersion = 2`)
**Git**: no commit, no push, no stage action performed by this work.

The acceptance target for this round is the post-refactor Nova editor
(`src/Nova.Editor.App`). The same two contracts were also fixed in the legacy
UI-Viewport app (`editor_avalonia`), where the original F4 ledger entries live;
both implementations are recorded below so neither is silently dropped.

## F4-1 — Empty-string / null boundary

### Original issue

Legacy: `EditorHostService.GetComponentPropertyById` (line 2395) collapsed a
negative bridge code into `string.Empty`. A missing entity/component/property was
indistinguishable from a real empty value, so Inspector defaults
(`MeshStatus = Unloaded`, `CameraZoom = 1`, `RigidBodyMotionType = Dynamic`, …)
could hide a failed read as valid data.

Post-refactor: `PropertyDefinition.TryCoerce` used `input?.ToString() ?? ""`
for text, so a `null` write was silently accepted as an empty value. The Nova
scene model is managed, so there is no native fetch code on this path.

### Contract (frozen)

| Input / read | Result |
|---|---|
| Valid value | passed through unchanged |
| Empty value | success with `""`; never defaulted by the boundary |
| Whitespace | a real value; never trimmed or treated as missing |
| Missing entity/component/property (legacy) | `null` |
| `null` write (Nova) | rejected with "requires a value"; model untouched |
| Invalid input | rejected; no silent conversion |
| Repeated identical write | `unchanged`; no second history entry |

### Legacy implementation

- `editor_avalonia/Services/ComponentPropertyBoundary.cs` (new):
  `Decode(code, buffer)` returns `null` for `< 0`, otherwise the UTF-8 value
  (empty allowed).
- `editor_avalonia/Services/EditorHostService.cs`: both
  `GetComponentPropertyById` and `GetComponentProperty` return `string?` and use
  the boundary helper; the legacy session implementation returns `null` for an
  unsupported read.
- `editor_avalonia/ViewModels/MainViewModel.cs`: Mesh/Camera/RigidBody readers
  state their display defaults explicitly after the nullable read.
- Focused tests: `tests/EditorAvalonia.IntegrationTests/F4FinalizationTests.cs`
  (`F4_1_managed_decode...`, `F4_1_native_fetch...`). The native test uses a
  real `EngineHost`, Camera `viewport` (editable free-form string) and Mesh
  `runtimeError` (read-only empty diagnostic), through op 72 and op 22.
- Result: **2/2 PASS Debug and Release** (the third test in that class is F4-2).

### Nova post-refactor implementation

- `src/Nova.Editor.Services/Model/PropertyDefinition.cs`: `Text` coercion now
  rejects `null` with `'<Label>' requires a value.` before the length check;
  empty and whitespace strings remain valid.
- Focused tests: `tests/Nova.Editor.IntegrationTests/F4FinalizationTests.cs`
  (`F4_1_text_property_boundary...`): null rejected with no history entry,
  empty/whitespace preserved, valid round-trip, repeat = `unchanged`, >512
  rejected, undo restores the previous real value.
- Result: **1/1 PASS Debug and Release** (included in the 184-test managed run).

## F4-2 — Selection badge / count synchronization

### Original issue

Legacy: `ResolvePendingSelectionIntent` set the Inspector cursor but never fed
`HierarchySelectionService`, so `SelectionCountBadge` stayed at `0` after the
real asset-browser "Add Mesh to Scene".

Post-refactor: the equivalent is the hierarchy selection footer
(`"{0} shown · {1} total · {2} selected"`, automation id
`nova.hierarchy.footer`). Resolved selection had no pending-intent defect, but a
deleted node could survive in the local selection set, and a workspace
single-primary echo could collapse a local multi-selection. Both are closed.

### Contract (frozen)

- The count is a projection of the authoritative selection set; no second
  counter and no duplicate set.
- Pending intent does not change the count before resolution.
- A resolved intent feeds the authority first, then the Inspector.
- Clear -> `0`; Add/Remove/Toggle/Range follow the same set.
- A deleted/replaced node is pruned before the footer publishes.
- A workspace primary echo equal to the local primary does not collapse a local
  multi-selection.
- Undo/redo and scene switch publish a count consistent with live nodes.
- The Inspector primary and the count read the same authority.

### Legacy implementation

- `editor_avalonia/Hierarchy/PendingSelectionResolution.cs` (new): applies a
  resolved scene id through `SelectSingle` and returns the published state.
- `editor_avalonia/ViewModels/MainViewModel.cs`: `ResolvePendingSelectionIntent`
  calls the helper, updates the hierarchy node, then the Inspector.
- Focused managed test `F4_2_pending_resolution_updates_the_authority_exactly_once`:
  first resolution = 1, re-apply silent, multi -> single, clear -> 0, zero id
  rejected. **PASS Debug and Release.**
- Legacy real-editor UIA was superseded by the Nova acceptance target; the
  legacy proof is the managed authority test above plus the retained
  `PendingSelectionResolution` contract.

### Nova post-refactor implementation

- `src/Nova.Editor.Views/ViewModels/HierarchyPanelViewModel.cs`:
  - `PruneSelection()` runs in `Project()` against the authoritative model, so a
    deleted/replaced id cannot remain in the footer count; the primary is
    repaired deterministically.
  - `OnWorkspaceSelectionChanged` ignores a workspace selection that merely
    echoes the local primary, preserving local multi-selection.
- `src/Nova.Editor.Views/Docking/HierarchyPanelView.axaml.cs`: the footer now has
  `AutomationId = "nova.hierarchy.footer"` and stays a polite live region.
- Focused managed test `F4_2_selection_count_tracks_live_nodes...`: create,
  SelectAll, Toggle, delete, undo/redo, scene switch and count/live-node
  invariants. **PASS Debug and Release.**
- Real-editor UIA `Nova_selection_footer_tracks_the_live_uia_selection_set`
  (`tests/Nova.Editor.IntegrationTests/RealProcessF4Tests.cs`): reads the footer
  via UIA, clicks the real `+ Entity`, deletes via the real Edit menu, then
  undo/redo and a scene switch; the footer stays parseable and drops after the
  delete. **PASS Debug and Release.**

## Verification matrix

| Gate | Debug | Release |
|---|---|---|
| Nova managed build | PASS | PASS |
| Nova non-real integration (includes both F4 tests) | 184/184 | 184/184 |
| Nova F4 real UIA | PASS | PASS |
| Nova full integration (interactive) | 205/207* | 206/207* |
| Legacy focused F4 (managed + native) | 3/3 | 3/3 |
| Legacy full UI-Viewport suite | not re-run this round (target changed to Nova) | — |
| Native `test_bridge` / pick / resize | native sources untouched; last verified 23/23 ctest Release | — |

*Interactive full-suite note: the failures are layout-menu focus flakes in
`Real_shell_menu_undo_and_redo_replay_a_reset...`,
`Real_reset_layout_clears_hidden_and_unknown_panels...` and
`A_real_mouse_tab_drag_is_one_layout_step...`. Every one of them **passed
standalone on the same final binaries** in the respective configuration; none
touches F4 code. The F4 UIA test itself passed in both configs. No threshold was
relaxed and no test was skipped.

### Binary pins (SHA-256, final builds)

| Binary | SHA-256 |
|---|---|
| Nova app Debug | `016A4F57F056123C5A9D3CBE24D4523504B10760506FB658C70D96DDC2CFD6FF` |
| Nova app Release | `93E89C29972F778819AE11E7B1E7FC820B47F3ABB68E5679BBF8A5AE92974F5B` |
| Nova tests Debug | `B6E5481ADE16BFB303F8004250BE26A7986178D0AC9E40DBA540637CA173989F` |
| Nova tests Release | `F24838C2CAD13B40F20FF10EFC2A9FC1F2375B7958CD7F42B52CA781CA6E04CC` |
| Legacy editor Debug | `F4EF88D30E2926C17DA56D4AAF7C7E515F92D89E6CF5012083265A0E4223D182` |
| Legacy editor Release | `A74CB5A9B7CF31E4C037ED1FA537CD1A9D31D611947AE61B4B4105CFB725AB7E` |
| Legacy tests Debug | `B65E6D1269F1C3C5BC2FF9A0FE060420FD4F605AD59B5C51DBFCF228F4E701B1` |
| Legacy tests Release | `2A0AD0CB9AF3286CD0D4E6CC15416797FB200766090C0484A0AFB108E7F57A3B` |

The full Release suite binary above is the same one used for the 206/207 run and
the standalone flake re-run; no source changed after these pins.

## VP6 closure check

`docs/Project-Gap-Register.md` independently records **CLOSED / PASS — ACCEPTED**
(2026-11-17, ABI v1.25/78) with its own focused suite, native test and real UIA
evidence. The status is registered in `docs/Project-Gap-Register.md`; the underlying
behaviour is gated by `tests/Nova.Editor.IntegrationTests/SceneViewportWiringTests.cs`.
This record does not infer VP6 from any later PASS; the phase closure stands on its own evidence.

## Working-tree handoff (no Git action)

Measured after the final builds (2026-11-24):

| Item | Value |
|---|---|
| HEAD | `bb76cea` |
| Staged | 0 |
| Modified (tracked) | 156 |
| Untracked entries / expanded files | 167 / 404 |
| `crashes/` | 195 files, 1.91 GB — excluded, not deleted |
| Dirty third-party worktrees | `d3d12ma`, `openal-soft`, `vma`, `imgui` — preserved as-is |

The counts include the complete pre-existing UI-Viewport, UI-HR, UI-R and
工单 A/B working-tree payload; they are not a fresh F4-only delta. F4's own
payload is:

- first-party source: `editor_avalonia/Services/EditorHostService.cs`,
  `editor_avalonia/Services/ComponentPropertyBoundary.cs`,
  `editor_avalonia/Hierarchy/PendingSelectionResolution.cs`,
  `editor_avalonia/ViewModels/MainViewModel.cs`,
  `src/Nova.Editor.Services/Model/PropertyDefinition.cs`,
  `src/Nova.Editor.Views/ViewModels/HierarchyPanelViewModel.cs`,
  `src/Nova.Editor.Views/Docking/HierarchyPanelView.axaml.cs`;
- tests: `tests/EditorAvalonia.IntegrationTests/F4FinalizationTests.cs`,
  `tests/Nova.Editor.IntegrationTests/F4FinalizationTests.cs`,
  `tests/Nova.Editor.IntegrationTests/RealProcessF4Tests.cs`, plus the two
  test `.csproj` link entries and the shared `FindMenuItemElement` normalization;
- docs: `docs/UI-Viewport-F4-Finalization.md`,
  `docs/UI-Viewport-F4-Repository-Handoff.md`,
  `docs/Project-Gap-Register.md`, `docs/Project-Gap-Register.md`.

No reset, clean, checkout, stage, commit, merge, tag or push was performed.
`crashes/` and the dirty submodule worktrees were not touched.

`UI-VIEWPORT F4 — CLOSED — PRODUCTION READY — F4-1/F4-2 FIXED — NO GIT ACTION`

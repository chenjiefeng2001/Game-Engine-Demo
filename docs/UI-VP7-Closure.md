# UI-VP7 — Editor Integration Closure

**Status**: CLOSED / PASS — ACCEPTED
**Date**: 2026-11-18
**ABI**: v1.25 / 78 ops (unchanged; VP7 added no operations)
**Contract**: `docs/UI-VP7-Editor-Integration-Contract.md`

## Delivered

- **VP7-1 keyboard command layer.** Window-level handlers cover Ctrl+A,
  Ctrl+Z, Ctrl+Shift+Z, Ctrl+Y, Delete, F2, F / Shift+F and Escape; the
  Hierarchy pane adds Enter (activate), arrows (navigate/expand), F2 and
  Delete. The pane handlers are registered on the `Tunnel` route so
  `ListBox.OnKeyDown` class handling (`Clear` + `Select` on Enter/Space)
  cannot collapse a multi-selection before the command layer sees it.
  `IsTextEntryFocused()` gates every editing command on a focused `TextBox`.
- **VP7-2 batch delete.** `DeleteEntitiesCore` resolves the top-level selected
  Scene IDs (ancestor covers descendant), deletes inside one
  `BeginSceneEdit`/`CommitSceneEdit`, and calls `CancelSceneEdit` when any
  delete fails. The batch is one Undo step; selection advances to the nearest
  surviving neighbour computed before the edit.
- **VP7-3 projection re-sync.** `RebuildHierarchy()` raises
  `HierarchyProjectionChanged`; the view re-aligns `ListBox.SelectedItems`
  from `SelectedSceneEntityIds` by stable Scene Entity ID, adds the primary
  row last (so it also becomes `SelectedItem`/anchor) and re-posts one
  coalesced background sync for freshly realised containers.
- **VP7-4 Frame Selected.** `FrameViewportSelected()` frames the aggregate
  bounds of the top-level selection through `TryCollectCameraBounds`; a single
  selection keeps VP2 semantics. `F`, Shift+F, Hierarchy Enter, double-click
  and the View menu all route through the same ViewModel method. Framing
  evidence is read from the shell-published `ViewportCameraHints`
  diagnostics surface, not from the ViewModel.
- **VP7-5 prefab badges.** `HostHierarchySource.PresentationOf` maps real
  backend metadata to one badge with the frozen priority `CONFLICT` >
  `NO-SRC` > `RECOVERY` > `OUTDATED` > `OVR` > `PENDING` > `PFX`. Concatenated
  badges are avoided; `NO-SRC` is never emitted for legacy-source instances.
- **VP7-6 hierarchy prefab summary.** The same projection pass counts
  instances and attention cases and publishes `HierarchyPrefabSummary`
  (`N prefab instance(s) - all up to date` / `- M need attention`). It is
  independent of the Inspector single-instance string.
- **VP7-7 prefab context menu.** `Create Prefab From Selection`,
  `Apply Prefab Overrides` and `Revert Prefab Instance` live in the real
  hierarchy `ContextMenu`; the two instance-only entries bind
  `IsEnabled="{Binding IsPrefabInstance}"`, so plain entities see them
  disabled rather than a placeholder.
- **VP7-8 teardown.** `ClearProjectProjection` clears the shared selection,
  `SelectedHierarchyNode`, the hierarchy rows/roots/`AllEntities`, the
  collapsed set and the header summary, and raises the projection event so no
  stale highlight survives close or fault.
- **VP7-9 Inspector multi summary.** `InspectorSelectionCount` reports the
  shared count; the transform block follows the primary member.
- **VP7-10 undo/redo selection.** `UndoScene`/`RedoScene` reconcile by stable
  Scene Entity ID against the rebuilt projection, so repeated undo/redo cycles
  keep a valid, non-stale selection.

## Evidence

| Gate | Result |
|---|---|
| Editor build Debug | 0 errors (9 pre-existing warnings) |
| Editor build Release | 0 errors (9 pre-existing warnings) |
| `EditorIntegrationUITests` Debug | 3/3 PASS |
| `EditorIntegrationUITests` Release | 3/3 PASS |
| Focused managed suite (`HierarchySelectionTests`, `ViewportGizmoMathTests`, `ViewportStateTests`, `RegionPickResultTests`, `HierarchyProjectionTests`) | 38/38 PASS Debug |
| Full managed suite (78 tests) | 77/78 PASS Debug and Release — only the known B6 `MeshGuidValue` timeout fails |
| Native `test_bridge` | PASS Debug (32.4 s) and Release (24.4 s) |

Real-editor UIA (production process launched with `--m1import-host`, scene
prepared through the same bridge ABI the editor uses, every claim read back
through OS UI Automation):

- `Keyboard_commands_delete_undo_redo_resync_and_text_guard` — Ctrl+A highlights
  4 rows and the Inspector reports `Selected: 4 entities`; undo/redo of a
  transform edit keeps all 4 rows highlighted; three selected rows delete in one
  batch and selection advances to `Delta`; one undo restores them; Ctrl+Y
  removes them again; a second undo keeps exactly one valid row; Delete and
  Ctrl+Y do nothing while `PosX` holds focus.
- `Frame_selected_frames_the_shared_multi_selection` — single-selection `F`
  lands within 3.0 distance at focus ≈ 2; adding the second entity pulls the
  camera past 8.0 at focus ≈ −3; a second single frame returns close; hierarchy
  Enter reproduces the aggregate framing.
- `Prefab_badges_summary_context_menu_and_close_clears_selection` — exactly one
  badged row (the real instance), plain rows carry none; header summary reads
  `1 prefab instance(s)` and differs from `PrefabInstanceStatus`; a real
  override is created (`1 override(s)`) and reverted through the hierarchy
  context menu (`0 override(s)`, `PosX` back to `0.0`); instance rows get
  enabled apply/revert, plain rows get them disabled while create stays
  available; closing the project leaves 0 selection badge, 0 rows, empty
  hierarchy summary, empty Inspector prefab block and no
  `InspectorSelectionCount`.

## Boundaries / known issue

- No ABI or scene-format change: batch delete, framing and prefab actions all
  reuse existing v1.25 operations.
- Prefab badges refresh on projection rebuild; a native prefab *event* push is
  VP8 scope.
- Index-based Inspector child gaps (Sprite/Script read, component add/remove),
  multi-object duplicate/rename/reparent batching, collider Inspector,
  highlight truncation indicator, Q/W/E/R hotkeys and the DPI matrix stay out
  of scope.
- HR3 non-selection outliner features remain PARTIAL.
- B6 `MeshGuidValue` timeout remains an independent known issue.
  (Follow-up 2026-11-21: closed by a native capacity-table fix in
  `EngineHost::FetchCapacityForOp`; suite `98/98` both configs. Record:
  `docs/UI-Viewport-F2-B6-AddMesh-Chain-Trace.md`.)

`UI-VP7 — CLOSED — COMPLETE — THREE-PANE SELECTION & COMMAND INTEGRATION DELIVERED`

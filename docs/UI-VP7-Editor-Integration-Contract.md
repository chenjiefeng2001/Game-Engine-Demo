# UI-VP7 — Editor Integration (Hierarchy / Inspector / Viewport / Prefab)

**Status**: FROZEN / IN PROGRESS
**Date**: 2026-11-18
**ABI**: v1.25 / 78 ops (unchanged; VP7 adds no operations)
**Dependency**: HR3 shared selection, VP3 picking, VP4 gizmo, VP5 grid/snap, VP6 overlays

## 1. Purpose

VP7 is the last viewport gate before VP8/VP9. It closes the loop between the
three editor panes so that a single selection set drives Hierarchy, Inspector
and Viewport, and that ordinary editing commands (delete, undo/redo, frame,
rename) are reachable from the pane the user is working in.

VP7 is **integration only**. It does not add renderer features, view modes,
scene-format fields, or new ABI operations. Every behaviour below is built on
capabilities that already exist at v1.25 / 78 ops.

## 2. Frozen decisions

- **Single selection authority.** `HierarchySelectionService` remains the only
  selection model. VP7 adds no second selection list, no per-pane selection
  cache and no "last clicked row" shadow state.
- **One command layer.** Window-level keyboard commands live in
  `MainWindow.axaml.cs` and are capability-gated (EngineHost only where the
  command needs native scene edits). No command is exposed twice (menu,
  toolbar and key must route through the same ViewModel method).
- **Text-entry guard is mandatory.** Delete / Ctrl+Z / Ctrl+Y / F must not fire
  while a `TextBox` (search, rename, prefab name, inspector fields, script
  text) holds keyboard focus.
- **Batch structural edits are single transactions.** Batch delete computes
  top-level selected IDs (ancestor covers descendant), executes inside one
  `BeginSceneEdit`/`CommitSceneEdit`, and cancels the whole transaction when
  any delete fails. It must be undoable in one step.
- **Selection survives projection rebuilds.** Any operation that clears and
  rebuilds `HierarchyRows` (reload, structural edit, prefab mutation, undo)
  re-syncs the ListBox visual selection from the shared set by stable Scene
  Entity ID. Row highlight is never allowed to be stale after a rebuild.
- **Frame Selected uses the shared selection.** Framing a multi-selection
  frames the aggregate bounds of the top-level selected entities; framing a
  single selection behaves as VP2.
- **Prefab badges are capability-driven and honest.** A badge is shown only
  when the backend returns real prefab metadata for that entity. Priority:
  `CONFLICT` > `NO-SRC` > `RECOVERY` > `OUTDATED` > `OVR` > `PENDING` > `PFX`.
  No badge is invented for a plain entity, and no legacy backend pretends to
  have prefab state.
- **The hierarchy header reports hierarchy-scoped prefab state.** The
  scene-wide summary is computed from the same projection pass that builds the
  rows (instance count and how many need attention). It must not reuse the
  Inspector's single-instance reconciliation string.
- **No placeholder controls.** Prefab context-menu entries are enabled only
  when the selected entity is an instance; rename/keyboard actions that need
  a native capability are hidden or refused on backends that lack it.

## 3. Scope (closed list)

| # | Item | Acceptance |
|---|---|---|
| VP7-1 | Keyboard command layer: `Delete`, `Ctrl+Z`, `Ctrl+Y` / `Ctrl+Shift+Z`, `F` (frame selected), `F2` (rename focus), `Escape` (clear selection) | Real editor: commands act, text boxes are not hijacked |
| VP7-2 | Batch delete of the shared selection, one transaction, one Undo step, selection advances to a surviving neighbour | Real editor: 3 selected rows → 3 removed → undo restores 3 |
| VP7-3 | Visual selection re-sync after every rebuild (reload, structural edit, prefab mutation, undo/redo) | Real editor: Ctrl+A then reload keeps all rows highlighted |
| VP7-4 | Frame Selected from Hierarchy/Enter/F and aggregate multi-selection framing | Real editor: camera distance/focus changes for multi-selection |
| VP7-5 | Hierarchy prefab badges: conflict, source unavailable, recovery, out-of-date, overrides, pending, plain instance | Real editor: instance row shows a badge; plain row shows none |
| VP7-6 | Hierarchy header prefab summary scoped to the hierarchy | Real editor: summary text differs from the Inspector instance string |
| VP7-7 | Prefab actions in the Hierarchy context menu (create from selection, revert instance, apply overrides) | Real editor: entries disabled for non-instances, usable for instances |
| VP7-8 | Session teardown clears the shared selection and the rownode | Close project → selection count 0, no stale highlight |
| VP7-9 | Inspector multi-selection summary + primary-driven transform read | Real editor: count matches shared set; transform read follows primary |
| VP7-10 | Undo/redo re-select by stable Scene Entity ID after a batch delete | Real editor: two consecutive undo/redo steps keep a valid selection |

## 4. Out of scope (explicit)

- New ABI operations (baseline stays **v1.25 / 78 ops**). Batch delete, prefab
  actions and framing all reuse existing ops.
- Index-based Inspector gaps for children: Sprite/Script read, component
  add/remove for nested entities (needs additive ID ops → VP8).
- Multi-object duplicate/rename/reparent batching beyond delete.
- Prefab *event* push (badges still refresh on projection rebuild; a native
  prefab event is VP8).
- Per-row out-of-date detection is limited to what the status op already
  persists; "changed but not yet reconciled" source diffing stays G7 UI scope.
- Collider Inspector editor, viewport highlight truncation indicator, tool
  hotkeys (Q/W/E/R) and DPI matrix.

## 5. Evidence required

- Focused math/unit suite unchanged and green.
- New real-editor UIA (Debug **and** Release):
  - keyboard delete of a multi-selection + single-step undo;
  - Ctrl+Z / Ctrl+Y from the window;
  - text box focus does not trigger delete;
  - frame-selected changes the camera for a multi-selection;
  - prefab badge present on an instance row, absent on a plain row;
  - hierarchy header summary is hierarchy-scoped;
  - context-menu prefab entries enabled only for instances;
  - close project clears the selection.
- Native `test_bridge` Debug/Release PASS (no ABI change, regression only).
- Editor builds 0 errors Debug and Release.

## 6. Boundaries carried forward

- HR3 non-selection outliner features remain PARTIAL (typed columns,
  copy/paste, empty parent, full context inventory).
- B6 `MeshGuidValue` timeout remains an independent known issue.

**UI-VP7: FROZEN — integration scope above only.**

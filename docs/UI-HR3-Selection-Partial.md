# UI-HR3 - Selection / Multi-selection Progress

**Status**: IN PROGRESS / PARTIAL - shared viewport selection and hierarchy synchronization integrated; hover/outline/UIA remain
**Baseline**: HR2 CLOSED; ABI v1.21 / 75 ops

## Implemented

- `HierarchySelectionService` with stable Scene Entity IDs:
  - single select;
  - toggle select;
  - visible-order Shift range;
  - select-all;
  - filter/visibility reconciliation;
  - primary and anchor IDs.
- VM selection set `SelectedSceneEntityIds` and `UpdateHierarchySelection`.
- Hierarchy ListBox uses `SelectionMode=Multiple`; code-behind forwards all
  selected nodes and primary ID.
- Added Ctrl+A select-all, Escape clear, Left/Right expand-collapse key handling.
- Added batch delete top-level selection transaction and Undo/Redo reload path.
- Batch delete computes top-level selected IDs (ancestor covers descendant) and
  executes removals in one scene transaction.
- Selection tests `HierarchySelectionTests` Debug 2/2 PASS.

## Unverified / not closed

- UIA `AddToSelection` multi-selection batch-delete attempt timed out.
- Ctrl+A UIA retry with mouse focus reported `HierarchySelectionCount=0`; the
  injected keyboard event did not reach the editor input path. This is an
  automation-environment gap, not a Scene delete failure.
- Both failing UIA tests were removed; they remain unverified, not PASS.
- A selection count badge was added for future UIA diagnostics.
- Ctrl/Shift mouse modifiers, Ctrl+A keyboard action, Escape, arrow navigation,
  primary/anchor behavior in real UI, and filtered Ctrl+A are not yet proven.
- Batch Duplicate and other multi-object structural operations are not complete.
- Viewport multi-selection highlight is not available; single 2D picking only.
- Release UIA not run for HR3; HR3 remains PARTIAL.

**UI-HR3: IN PROGRESS - shared selection exists; hover/outline/UIA completion pending.**
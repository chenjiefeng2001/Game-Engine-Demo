# UI-VP3-E — Shared Selection Integration

**Status**: CLOSED / PASS

## Implemented

- Selection authority remains `HierarchySelectionService`; Viewport, Hierarchy
  and Inspector consume the same stable Scene Entity ID set.
- `HierarchySelectionService.Changed` is the single notification source;
  `MainViewModel` raises the bound properties from that handler only.
- Added production paths:
  - `SelectAllHierarchy` (Ctrl+A);
  - `ClearHierarchySelection` (Escape);
  - `SelectHierarchyRangeTo` (Shift + Up/Down);
  - Up/Down hierarchy navigation;
  - Left/Right collapse/expand;
  - `ReconcileVisible` on collection refresh (delete, filter, scene switch);
  - `SelectionIntentResolved` reset on project clear and delete.
- Inspector shows an explicit multi-selection count when more than one entity
  is selected. Primary remains the deterministic entity from the service.
- Viewport selection IDs are forwarded to the native highlight pass every pump.

## Verification

- `HierarchySelectionTests`: 7/7 PASS.
- Focused managed suite: 23/23 PASS (Debug + Release).
- Real Editor UIA: AddToSelection badge 2, Escape badge 0; marquee and
  point-pick synchronization unchanged.

## Boundaries

- Multi-object property editing is not introduced implicitly.
- P8 Prefab/Scene transaction contracts are untouched.

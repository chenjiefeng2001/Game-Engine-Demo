# UI-HR2 - Professional Tree UI Closure

**Status**: CLOSED / PASS - SCOPE-BOUND
**Baseline**: UI-HR1 projection accepted; ABI v1.21 / 75 ops.

## 1. Implemented

- `HierarchyProjection` is now consumed by `MainViewModel.RebuildHierarchy()`.
- Visible rows are derived from stable Scene Entity IDs and DFS projection.
- Expand/collapse feeds projection through `_collapsedHierarchy`.
- Search text now also drives hierarchy projection; matching ancestors remain
  as context.
- `AllEntities` is rebuilt by stable-ID tree traversal rather than root indices
  only; root indices remain only for legacy Sprite/Script access.
- Selection by Scene ID is preserved across projection rebuild.
- Row template now has:
  - expand/collapse control;
  - type icon from embedded StreamGeometry icon library (no emoji);
  - trimmed entity name;
  - Prefab/override/conflict/recovery badge.
- Type icon derives from real component metadata; Prefab badge derives from
  instance JSON/syncState.
- Context menu and sibling reorder remain available.

## 2. Verified

- `HierarchyProjectionTests` Debug 3/3 PASS.
- Existing real-process UIA
  `Prefab_lifecycle_create_instantiate_and_restart` Debug 1/1 PASS after the
  projection/row template changes.
- Managed Debug build PASS.

## 3. Completion evidence

- `ApplyHierarchyRows` now diffs by stable Scene ID: stale rows are removed,
  changed rows are moved/replaced in place, and new rows are inserted; unchanged
  rows are reused instead of clearing the whole collection.
- Selection/scroll anchor: after projection refresh the selected Scene ID is
  scrolled back into view via `ListBox.ScrollIntoView`; top-offset persistence
  remains HR8 scope.
- Duplicate-row regression: `Hierarchy_projection_refresh_has_no_duplicate_rows`
  performs create/child/outdent/duplicate through the real editor and asserts
  exactly 3 visible rows with 3 distinct labels.
- Release UIA: duplicate-row test and Prefab lifecycle test pass in Release.
- Native event -> `HierarchyChange` wiring remains HR8 performance work; the
  current projection refresh already performs incremental row reconciliation.

**UI-HR2: PARTIAL - projection consumed and row UI upgraded; incremental refresh/scroll/dedicated regression still pending.**

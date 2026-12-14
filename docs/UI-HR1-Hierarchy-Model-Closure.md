# UI-HR1 - Hierarchy Data Model & Projection Closure

**Status**: MODEL + PROJECTION IMPLEMENTED / UI CONSUMPTION PENDING
**Scope**: stable ID projection foundation; HR2 will replace the existing flat
ListBox rendering.

## Delivered

`editor_avalonia/Hierarchy/HierarchyProjection.cs`:

- `HierarchyNodeIdentity` — stable `uint64 SceneEntityId`; Scene Root uses a
  presentation-only identity with no Entity ID.
- `HierarchyEntitySnapshot` / `HierarchyNodePresentation`.
- `IHierarchySceneSource` — root/child/name/presentation source boundary.
- `HierarchyProjectionNode` and immutable `HierarchyVisibleRow` output.
- DFS tree build; expand/collapse; visible-row projection.
- Search filter with ancestor context, independent from persisted expansion.
- `HierarchyChange` / `HierarchyProjectionState` stable-ID change set for
  Added/Removed/Renamed/ParentChanged/ComponentsChanged/PrefabStateChanged.
- Selection identity and scroll-anchor fields preserved by state changes.
- No second mutable parent/child authority; Scene source remains authoritative.

## Tests

`tests/EditorAvalonia.IntegrationTests/HierarchyProjectionTests.cs`:

1. stable IDs, DFS order/depth, collapsed visibility;
2. filter retains ancestor context and excludes unrelated siblings;
3. change set preserves selection/expand state and removes only stable ID.

Debug: 3/3 PASS.

## Not yet done

- The existing `HierarchyRows` ListBox has not yet been replaced by the
  projection; HR2 owns tree UI consumption.
- Scroll-anchor capture/restore and incremental Scene event wiring are model API
  only, not yet connected to Editor events.
- Virtualization is the HR2/HR8 consumer concern.

**UI-HR1 MODEL/PROJECTION: IMPLEMENTED; UI CONSUMPTION PENDING HR2**

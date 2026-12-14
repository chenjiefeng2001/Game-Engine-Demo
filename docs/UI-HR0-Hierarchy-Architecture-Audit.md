# UI-HR0 - Hierarchy Architecture Audit

**Status**: CLOSED / VERIFIED
**Type**: read-only audit
**Baseline**: P8 CLOSED; UI-R CLOSED; ABI v1.20 / 70 ops

## 1. Current UI architecture

- `editor_avalonia/ViewModels/MainViewModel.cs`
  - `HierarchyRoots` / `HierarchyRows` / `AllEntities`.
  - `HierarchyNodeVm` stores Scene ID, parent ID, depth, name, children and
    expand state.
  - `RebuildHierarchy()` clears all collections and rebuilds every row from
    `GetCounts().entities` + `GetEntityChildCount/GetEntityChildId`.
  - `ToggleHierarchyNode()` always performs a full rebuild.
- `editor_avalonia/MainWindow.axaml`
  - Hierarchy is a flat `ListBox` bound to `HierarchyRows`, not a TreeView.
  - Row template: expand glyph, name only.
  - No type/status icon, no columns, no context menu, no multi-select.
- `editor_avalonia/MainWindow.axaml.cs`
  - Pointer drag captures one source row and drops on one target row, calling
    insert-as-child only.
  - No before/after sibling drop indicator.
  - No drag ghost, multi-object drag, auto-expand or auto-scroll.
- Search box binds `SearchText`, but hierarchy rows are not filtered; the flat
  entity filter is separate.
- Expanded/collapsed state is memory-only (`_collapsedHierarchy`), not persisted.

## 2. Scene data source

- Scene Composition remains authoritative.
- Stable identity is `uint64 SceneEntityId`.
- `GetEntityChildCount/GetEntityChildId` expose ordered children by stable ID.
- Parent insertion appends to the native `m_Children` vector.
- Scene serialization preserves the current entity/vector order, but there is:
  - no public Scene API for sibling index/move;
  - no ABI operation for sibling reorder;
  - no explicit frozen sibling-order contract beyond incidental serialized
    ordering.
- Reparent KeepWorld/KeepLocal, Duplicate and Delete are native
  `EditorSession` operations; no UI-side hierarchy authority exists.

## 3. Selection and Inspector

- Selection is single-item (`SelectedEntity` / `SelectedHierarchyNode`).
- `EntityVm.Index` is root/top-level operation index.
- Nested hierarchy nodes are created with `Index = -1`
  (`BuildHierarchyNode(..., rootIndex: -1)`).
- Transform/name use Scene IDs (`GetEntityTransformById`, `GetEntityNameById`).
- Camera, RigidBody, Mesh, Sprite and Script use index-based operations.
- Therefore nested children currently cannot open/edit those Inspector
  components correctly:
  `_selectedEntity.Index >= 0` branch is skipped for child entities.
- ABI has no `GetComponentPropertyById` / `SetComponentPropertyById` or
  `GetComponentCountById` / `GetComponentTypeAtById`.
- This is a hard blocker for HR7 without additive ABI authorization.

## 4. Selection / multi-selection / viewport

- Hierarchy click selects one entity.
- Viewport pick returns one entity index (2D path); no 3D picking.
- No shared multi-selection model; no multi-highlight.
- No viewport->hierarchy auto-scroll beyond selected single row handling.
- No selection anchor/range selection.

## 5. Search / filter / icons / status

- Search currently filters a flat entity list, not the hierarchy projection.
- No search syntax, filter presets, ancestor context, or filtered selection
  semantics.
- Rows have no type icons (only expand text glyph).
- Prefab state is shown only in Inspector; no row badge for overrides,
  out-of-date, conflict or unavailable source.
- Components are only queried for selected entity, not for every row.

## 6. Performance / accessibility / persistence

- Full rebuild on every toggle/selection refresh; no virtualization project.
- No 1K/10K/50K test scene or measurements.
- Rows have AutomationIds only for the list, not per entity; no keyboard
  multi-select/reorder/context-menu tests.
- Tree expand state, search, columns, scroll anchor and default parent are not
  persisted.
- UI-R responsive constraints are in place, but hierarchy internal columns do
  not exist yet.

## 7. Known issues carried forward

- G4-4 duplicate-row refresh issue: must not regress.
- G2 drag gesture UIA coverage remains indirect.
- 3D Picking absent.
- Child Inspector component access root-index limitation.
- No sibling reorder API/ABI.
- Editor-only visibility/picking state does not exist; `GameObject` visible/active
  state is not an editor overline model.

## 8. Gate conclusion

The hierarchy is a derived single-selection flat list. It is not yet a
professional outliner, and two required capabilities cannot be completed inside
UI-only code without explicit authorization:

1. sibling order/reorder and Scene v2 order contract;
2. stable-ID child component Inspector access.

**UI-HR0: CLOSED / VERIFIED**

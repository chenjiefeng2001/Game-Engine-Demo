# UI-HR-A - Professional Outliner Contract

**Status**: FROZEN / IMPLEMENTATION BLOCKED ON AUTHORIZATION
**Based on**: UI-HR0 audit
**Unchanged**: P8, UI-R, ABI v1.20 / 70 ops until explicit additive authorization.

## 1. Data authority

- Scene Composition is the only hierarchy authority.
- Every row identity is `uint64 SceneEntityId`.
- Scene Root is a presentation-only row with no Entity ID and no mutation
  actions.
- HierarchyProjection derives visible rows from Scene queries; it never stores
  a second mutable parent/child authority.
- UI row order is the native child order.

## 2. Presentation contract

- Flattened, virtualizable visible-row projection.
- Row: expand state, type icon, name, badges, optional columns.
- Name trims with tooltip; no emoji; embedded StreamGeometry icon library.
- Scene Root supports expand/collapse and empty-state create.
- Empty Parent is a normal Scene Entity and one transaction with its children
  reparenting.
- No virtual Unreal-style folders in this version.

## 3. Selection contract

- `SelectedSceneEntityIds`, primary ID, anchor ID.
- Ctrl toggle; Shift range over currently visible rows; Ctrl+A selects visible
  filtered rows; Escape clears.
- Structural operations remove descendant IDs already covered by a selected
  ancestor.
- Filtering hides rows but does not silently drop selection; Inspector shows
  retained selection and visible feedback.
- Inspector primary target uses Scene Entity ID.
- Viewport sync is single-selection only until a multi-selection render/highlight
  path exists. 3D picking remains out of scope.

## 4. Context/operations contract

- Create Empty/Child/Empty Parent, Rename (F2/inline), Duplicate/Tree, Delete
  subtree, Outdent, Reparent.
- All mutations go through existing `EditorSession` ID APIs and one snapshot
  transaction.
- Context menu entries are capability-driven; no fake operations.
- Copy/Paste and sibling reorder are deferred until their native/ABI actions
  exist.

## 5. Search/filter contract

- Instant name search plus frozen limited syntax:
  `type:camera`, `component:rigidbody`, `prefab:instance`,
  `sync:conflict`, `sync:clean`.
- Filters: All, Roots, With Children, Cameras, Mesh, Physics, Prefab Instances,
  Overrides, Out-of-date, Conflict, Missing Dependencies where real data exists.
- Matches keep ancestors as context; filter expansion is independent from user
  expand state.
- Ctrl+A applies to visible/matched rows only.

## 6. Icons/status contract

- Type icons from real components/registry; unknown type gets generic entity
  icon.
- Prefab badges: overrides, out-of-date, conflict, source unavailable,
  recovery-required.
- No visibility/picking icon until editor-only native state and real picking
  support exist.
- Optional columns: Name, Type, Prefab Status, Component Summary; settings
  persisted in user layout state, not Scene.
- UI-R Wide/Standard/Compact compatibility must be preserved.

## 7. Required native/ABI additions (BLOCKED)

### A. Sibling order

Needed for HR4 `Move Up/Down`, Set First/Last and drag between siblings:

- native Scene/GameObject sibling-index mutation API;
- explicit Scene v2 sibling order semantics (serialized child order is currently
  incidental);
- managed dispatch op(s) for reorder.

### B. Stable-ID Inspector

Needed for HR7 child component editing:

- `GetComponentCountById`
- `GetComponentTypeAtById`
- `GetComponentPropertyById`
- `SetComponentPropertyById`
- plus Sprite/Script/Component mutation operations where still index-based.

Existing transform/name/transform-gizmo paths are already stable-ID based.

### C. Multi-selection viewport sync / editor visibility

Needed for complete HR3/HR6/HR7:

- a shared selection/highlight path beyond single 2D pick;
- editor-only visibility state with parent inheritance if visibility is exposed.

3D Picking remains explicitly unsupported.

## 8. Proposed additive ABI envelope (requires separate authorization)

Do not implement until approved:

- version v1.21;
- append-only operations for sibling move and ID-based component access;
- no renumbering of 0-69;
- RuntimeResult/packet layouts unchanged.

Exact op IDs and count are to be frozen in a separate ABI amendment.

## 9. Branch decision

Implementation is paused at HR-A because:

1. HR4 cannot be completed without sibling-order API/ABI authorization.
2. HR7 child Inspector cannot be completed without ID-based component ABI.
3. Complete viewport multi-selection and Visibility/Pickability cannot be
   claimed without native selection/render/state work.
4. Implementing only visuals would violate the plan's "icons are not features"
   rule.

Required decision from owner:

- authorize minimal additive native/ABI amendments and then continue HR1-HR9; or
- accept a reduced scope (single selection, no sibling reorder, child Inspector
  read-only/limited, no visibility/picking) and continue with UI-only stages.

No UI-HR production code was changed in this audit/contract pass.

**UI-HR-A: FROZEN - AWAITING BRANCH AUTHORIZATION**

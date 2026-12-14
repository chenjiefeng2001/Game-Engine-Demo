# UI-HR-A Amendment - ID Access + Sibling Order

**Status**: ACCEPTED / IMPLEMENTED (foundation); HR1 projection added
**Authorization**: owner-approved full UI-HR implementation

## 1. ABI amendment

ABI is now **v1.21 / 75 ops**, append-only:

| ID | Operation |
|---|---|
| 70 | `GET_COMPONENT_COUNT_BY_ID` |
| 71 | `GET_COMPONENT_TYPE_AT_BY_ID` |
| 72 | `GET_COMPONENT_PROPERTY_BY_ID` |
| 73 | `SET_COMPONENT_PROPERTY_BY_ID` |
| 74 | `MOVE_ENTITY_SIBLING` |
| 75 | `ENGINE_HOST_OP_COUNT` |

Operations 0-69 are unchanged. RuntimeResult and packet layouts are unchanged.

## 2. Native sibling order

- `GameObject::MoveChildToIndex` and
  `Scene::SetEntitySiblingIndex` added.
- Root and child sibling vectors both support index moves.
- `EditorSession::MoveEntitySibling` wraps changes in the existing scene
  transaction and refreshes bindings/dirty state.
- Serialized Scene v2 order persists through Save/restart.
- Test `SiblingReorderPersistsAndSupportsUndoRedo` passes Debug/Release.

## 3. Stable-ID component access

- `EditorSession` now provides count/type/property/read/set by Scene Entity ID.
- Set-by-ID preserves Prefab override tracking and is transaction-wrapped.
- Inspector Camera/RigidBody/Mesh refresh now uses stable Scene Entity IDs,
  including nested child entities; transform/name already did.
- Test `IdBasedComponentAccessEditsChildEntity` passes Debug/Release.

Remaining Inspector limitation: Add/Remove component and Sprite/Script selection
are still index-based for children; these need further additive ID operations.

## 4. Hierarchy UI foundation

- Hierarchy list now uses multi-selection mode.
- Added context menu actions:
  Create Child, Duplicate Tree, Move Up/Down, Set First/Last Sibling,
  Delete Subtree.
- Move Up/Down/First/Last route through the new persistent sibling API and
  scene transactions.
- Existing P8 inspector UIA test still passes Debug after layout/ABI changes.

## 5. Not yet completed

- Full hierarchy projection/virtualization and stable expand/search projection.
- Ctrl/Shift range selection and batch structural operations using the multi
  selection.
- Context menu full inventory (Rename, Copy/Paste, Empty Parent, Focus).
- Row icons, Prefab badges, typed search/filter columns.
- Viewport multi-selection highlight and editor-only visibility.
- Large-scene 1K/10K/50K performance validation.
- Full hierarchy UIA matrix and final closure.

**UI-HR-A amendment foundation is implemented; HR1-HR9 remain in progress.**

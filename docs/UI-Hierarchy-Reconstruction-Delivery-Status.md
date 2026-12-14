# UI-HR - Professional Hierarchy / Scene Outliner Delivery Status

**Status**: HR0-HR2 CLOSED; HR3 PARTIAL; HR4-HR9 IN PROGRESS
**Branch**: `avalonia`
**HEAD**: `bb76cea` (UI-HR docs uncommitted; prior UI-R changes also uncommitted)
**Baseline**: P8 CLOSED; UI-R CLOSED; ABI v1.20 / 70 ops

## 1. Stage status

| Stage | Status | Evidence |
|---|---|---|
| UI-HR0 Hierarchy Architecture Audit | CLOSED / VERIFIED | `docs/UI-HR0-Hierarchy-Architecture-Audit.md` |
| UI-HR-A Professional Outliner Contract | FROZEN / AUTHORIZED | `docs/UI-HR-A-Professional-Outliner-Contract.md`, `docs/UI-HR-A-AMENDMENT.md` |
| UI-HR1 Data Model & Projection | MODEL/PROJECTION IMPLEMENTED; UI CONSUMPTION PENDING | `docs/UI-HR1-Hierarchy-Model-Closure.md` |
| UI-HR2 Tree UI Foundation | CLOSED / PASS | `docs/UI-HR2-Tree-UI-Closure.md` |
| UI-HR3 Selection & Multi-selection | PARTIAL / UIA INPUT BLOCKED | `docs/UI-HR3-Selection-Partial.md` |
| UI-HR4 Drag / Drop / Reorder | IN PROGRESS | sibling API/ABI + context reorder implemented; drag indicators pending |
| UI-HR5 Context Menu & Operations | NOT STARTED | depends on HR3/HR4 |
| UI-HR6 Search / Filter / Status | NOT STARTED | can resume after scope decision |
| UI-HR7 Viewport / Inspector / Prefab | IN PROGRESS | ID component read/set and child Camera/RigidBody/Mesh refresh implemented; remaining ID ops pending |
| UI-HR8 Performance / Persistence | NOT STARTED | depends on projection |
| UI-HR9 Integrated Closure | NOT STARTED | downstream |

## 2. Blocking findings

- Hierarchy is a flat ListBox rebuilt from root indices.
- Nested child nodes carry `Index = -1`; Camera/RigidBody/Mesh/Sprite/Script
  Inspector access remains index-based.
- No sibling reorder native API or ABI op; Scene order is incidental serialized
  child-vector order.
- Single selection only; no shared multi-selection or viewport multi-highlight.
- No editor-only Visibility/Pickability state; 3D Picking absent.
- Search filters a separate flat entity list, not hierarchy rows.
- No row type/status icons or context menu.

## 3. Required authorization

- Minimal additive ABI amendment for ID-based component access.
- Native sibling-order API + ABI op, with explicit Scene v2 order semantics.
- Decision on viewport multi-selection/visibility scope and 3D Picking exclusion.

ABI amended additively to v1.21 / 75 ops; ops 0-69 unchanged. HR1 projection tests are 3/3 Debug PASS.

## 4. Current state

No UI-HR production code changes. P8 and UI-R history untouched.
Pending owner branch decision:

- authorize minimal native/ABI amendments and continue full UI-HR; or
- approve reduced UI-only scope and continue accordingly.

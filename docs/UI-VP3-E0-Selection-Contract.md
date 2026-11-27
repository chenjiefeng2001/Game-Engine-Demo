# UI-VP3-E0 — Shared Selection Contract Stabilization

**Status**: CLOSED / PASS

## Implemented

- `HierarchySelectionService` is now the single authority for the VP3 selection
  contract:
  - `SelectSingle`, `Add`, `Toggle`, `Remove`, `SelectRange`, `SelectAll`,
    `SetSelection`, `Clear`, `SetPrimary`, `SetAnchor`, `ReconcileVisible`;
  - `OrderedEntityIds` exposes a deterministic sorted order;
  - `Changed` fires **once per real state mutation** and is silent for no-ops.
- Invariants enforced by the service:
  - zero IDs are never inserted;
  - Primary is always in the selection or 0;
  - Anchor is repaired on removal/reconcile;
  - Primary/Anchor fallbacks use the minimum stable Scene Entity ID;
  - repeated operations do not emit duplicate notifications.
- Production consumers:
  - `MainViewModel` subscribes once to `Changed` and raises
    `SelectedSceneEntityIds` / `HierarchySelectionCount` from the handler;
  - per-call duplicate `Raise` blocks removed;
  - `UpdateHierarchySelection` uses the service's coerced Primary;
  - `ReloadCollectionsFromSession` calls `ReconcileVisible`;
  - `ClearProjectProjection` and `DeleteSelected` reset
    `SelectionIntentResolved`;
  - projected rect collection deduplicates Scene Entity IDs.

## Verification

- `HierarchySelectionTests`: 7/7 PASS.
- Focused managed viewport/selection/ABI suite: 23/23 PASS (Debug + Release).
- No ABI change. No pick-capacity change.

## Deferred

- Range selection UI wiring and full Inspector multi-selection semantics are
  VP3-E scope, not E0.

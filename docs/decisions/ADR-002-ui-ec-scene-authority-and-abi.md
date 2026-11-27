# ADR-002: UI-EC Scene Authority and ABI Batch

- Status: Accepted (EC-00)
- Date: 2026-11-24
- Program: UI-EC (Nova Editor Capability Completion)
- Supersedes: none

## Context

The audited Nova editor (`src/Nova.Editor.*`) has two scene representations:

1. The managed `SceneDocument` used by Hierarchy, Inspector, selection, commands
   and undo/redo.
2. The native EngineHost scene opened from `assets/gp01/Main.scene`, which the
   Scene panel renders through `NativeViewportFrameSource`.

The ABI is frozen at v1.25 with 78 ops. The EngineHost dispatch seam already
contains component, prefab, transform and scene-edit ops, but the Nova editor
does not project the native scene into the managed document. Simply enabling
component buttons against the managed model would create a second, invisible
authoring path; simply pointing every managed command at native ids would break
the offline workspace and the existing green gates.

EC-00 therefore had to choose an authority model and an ABI policy before EC-01
could add component authoring.

## Decision

1. **EC-00/EC-01 authoring authority is the managed `SceneDocument`.**
   Component contracts, property values, add/remove transactions, undo/redo and
   the managed scene roundtrip (`EditorSceneSerializer`, format 1) are owned by
   the managed editor. These are real authoring operations, not UI-only state.

2. **Native viewport authority is unchanged and explicitly labelled.**
   The EngineHost continues to own frames, camera, pick, grid/overlays and the
   native scene used for rendering. `SupportsSceneSelectionMapping` stays false
   until a native scene projection exists. UI must not claim native selection,
   transport, render-mode or physics sync that is not implemented.

3. **No ABI additions in EC-00/EC-01.**
   ABI v1.25 / 78 ops and `SceneSerializerV1::kFormatVersion = 2` remain frozen.
   The existing EngineHost ops 19-23 and 70-73 are the intended bridge for a
   later native scene projection; no op id is reallocated or given new
   semantics.

4. **Native scene projection is an EC-06 deliverable.**
   EC-06 (3D/Material/Physics) must add a stable native scene projection
   (scene id -> managed node, component read/write, transform writeback) before
   native-rendered edits can claim WYSIWYG. Until then, component authoring is
   verified at the managed model and serializer layer, and the Inspector must
   not imply that adding a Mesh or Collider changes the rendered gp01 scene.

5. **One additive ABI batch, not per-feature versions.**
   EC-04/EC-05/EC-06/EC-07 requirements will be inventoried and released as a
   single additive batch (candidate v1.26) only when the native projection and
   transport contracts are ready. Old ids and struct layouts never change.

## Consequences

- EC-01 can ship a complete, testable component authoring loop without waiting
  for a native scene serialization migration.
- The Scene viewport remains a native demo scene until EC-06. This is visible in
  the capability registry (`viewport.scene-selection-mapping` is unavailable)
  rather than hidden behind enabled-looking controls.
- The managed editor scene format (format 1) is separate from native scene v2;
  neither format is broken or silently migrated.
- EC-06 must carry the integration cost of mapping managed node ids to native
  scene entity ids, and must add writeback/undo semantics through the existing
  scene-edit ops. That work is not pre-paid by EC-01.

## Rejected alternatives

- **Native authority immediately (plan option B).** Rejected for EC-00/EC-01
  because it requires a projection bridge, id mapping, native component property
  mapping and native undo integration in one step, while the managed workspace
  is the only path covered by the existing 191 non-real integration tests.
- **Dual authority per domain.** Rejected: it creates two owners for transforms
  and components and makes Save/Reload and undo ambiguous.

## EC-ALIGN addendum (2026-11-25)

The authority decision is now implemented end to end. `SceneDocument` is the
edit authority; native scene v2 is rebuilt through ABI v1.27 ops 83..85 and
saved with existing op 18. A managed sidecar preserves editor-only state across
restart. See `docs/EC-ALIGN-Delivery-Status.md` for the delivered surface,
proof, and remaining gaps (gizmo write, second surface, cross-domain asset
reconciliation).

## Follow-up gates

- EC-06 must prove: managed node -> native scene id, component read/write,
  transform writeback, selection mapping and viewport visibility in one
  end-to-end test before `SupportsSceneSelectionMapping` can flip.
- EC-04 must use the existing `EngineHost_Play/Stop` plus a documented state
  machine; any missing query op joins the v1.26 batch.
- EC-05 gizmo work must reuse VP4 math and the existing legacy gizmo exports;
  no second gizmo implementation.

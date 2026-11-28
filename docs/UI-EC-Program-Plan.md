# UI-EC — Nova Editor Capability Completion

- Status: ACTIVE
- Start: 2026-11-24
- Authority: one continuous authorization for EC-00 through EC-09, with ABI
  backward compatibility, old-project readability, third-party dirty state
  preservation and no Git commit/push/merge/tag unless separately authorized.
- Input baseline: the committed source tree at HEAD `bb76cea` (component
  contracts in `src/Nova.UI.Core/Capabilities` and `ComponentRegistry.cs`).
- Decision record: `docs/decisions/ADR-002-ui-ec-scene-authority-and-abi.md`.

## 1. Target

```
NOVA EDITOR — FULL PRODUCTION AUTHORING WORKFLOW
```

The target is not a panel count. Every exposed control must have a real backend,
a real state model, persistence and an end-to-end test. Unsupported capabilities
must be hidden or disabled with a registry reason; no fake buttons and no
hard-coded performance numbers.

## 2. Non-negotiable constraints

| Constraint | Rule |
|---|---|
| ABI | v1.28 / 88 ops after EC-ALIGN; ids never reallocated; new ops only append; old struct layouts unchanged |
| Native scene | `SceneSerializerV1::kFormatVersion = 2` unchanged; no destructive migration |
| Managed scene | `EditorSceneSerializer` format 1 is a separate editor-authoring format; version-checked and validated |
| Selection | `HierarchySelectionService` remains the only selection authority |
| Pick | Point/Region capacity 1; `PICK_BUSY` preserved |
| UI | capability registry is the only feature-availability source; no Unicode emoji; monochrome vector icons |
| XAML | `x:CompileBindings="True"` + `x:DataType`; composite controls use `Grid`/`NovaGrid` + token spacing |
| Third-party | existing dirty submodules are preserved; no reset/clean/checkout of their state |
| Git | no commit/push/merge/tag unless separately authorized |
| Closed phases | P8, UI-R, UI-VP1..VP9, UI-HR0..HR2 are not reopened |

## 3. Capability model (EC-00)

`EditorCapability` records:

```
FeatureId
DisplayName
Availability = Supported | BackendUnavailable | AbiUnavailable |
               AssetMissing | PlatformUnsupported | ConfigurationInvalid
RequiredBackend
RequiredAbi
UnavailableReason
```

`EditorCapabilityRegistry` is owned by `EditorWorkspace`. It reads the attached
viewport capabilities through a provider, so attaching the engine after startup
cannot leave a stale snapshot. `ComponentRegistry` provides the component catalog
(contract id, category, add/remove rules, multiplicity, dependencies, fields).

## 4. Work packages and current status

| Package | Scope | Depends on | Status |
|---|---|---|---|
| EC-00 | Capability / component registry, scene-authority ADR, ABI inventory | — | **CLOSED — VERIFIED** |
| EC-01 | Component contracts, schema-driven Inspector, Add/Remove, undo/redo, managed scene roundtrip | EC-00 | **CLOSED — MANAGED AUTHORING + VERIFIED** |
| EC-02 | Asset import, identity, preview, dependency, DnD | EC-00 | **CLOSED — MANAGED PIPELINE + VERIFIED (viewport drop -> EC-06)** |
| EC-03 | Prefab create/instantiate/apply/revert/unpack, overrides | EC-01, EC-02 | **IN PROGRESS — MANAGED CORE + VERIFIED** |
| EC-04 | Transport state machine, runtime world isolation, Game View | ABI batch | **IN PROGRESS — TRANSPORT CORE + VERIFIED** |
| EC-05 | Gizmo, render modes, overlays, PiP, draw calls, fly speed | ABI batch, VP4/VP5 | **IN PROGRESS — PRESENTATION + GIZMO CORE + VERIFIED** |
| EC-06 | 3D mesh/material/physics, native scene projection | EC-01, EC-02, EC-04 | OPEN |
| EC-07 | Project/player/build settings, build pipeline | EC-02, EC-04 | OPEN |
| EC-08 | Animation, audio, particles, UI, tilemap/terrain/nav, profiler, VCS, plugins, console/localization/shortcuts/scripting/networking/CI | real backends | OPEN |
| EC-09 | T1/T2/T3 final acceptance, migration, hashes, docs | all | OPEN |

## 5. EC-00 delivered contract

- `src/Nova.UI.Core/Capabilities/EditorCapability.cs`
  - capability vocabulary, feature ids, backend facts, registry.
- `src/Nova.Editor.Services/Model/ComponentRegistry.cs`
  - one descriptor per component contract; addable set is registry-derived.
- `EditorWorkspace.Capabilities`
  - live viewport provider; component authoring backend flag.
- Shell/toolbar/Inspector bind their enabled state and reasons to the registry.
- Tests:
  - `Nova.UI.Core.Tests/EditorCapabilityTests.cs` (4);
  - `Nova.Editor.IntegrationTests/ComponentEditingTests.cs` (9, shared with EC-01).

## 6. EC-01 delivered contract

### Model

- `SceneNode.Components` is ordered; `AttachComponent` / `DetachComponent` /
  `InsertComponent` preserve card order.
- `SceneNodeSchema` owns per-component property definitions:
  Transform, Sprite, Camera, Light, Mesh, MeshRenderer, Collider, RigidBody.
  `Physics3D` is a world/body system, not an attachable component.
- `SceneNodeSchema.ForNode(node)` is the Inspector projection; adding a
  component makes its rows editable through the normal coercion path.
- `EditorSceneSerializer` (format 1) roundtrips node ids, types, component sets,
  typed property values and hierarchy; it rejects unknown formats and bad value
  kinds.

### Transactions

- `AddComponentCommand` attaches the contract and creates only missing keys.
- `RemoveComponentCommand` captures values and display index; undo restores both.
- `EditorWorkspace.TryAddComponent` / `TryRemoveComponent` validate registry
  availability, multiplicity and dependencies before creating a command.
- Undo/redo republish structure and selection; stale Inspector drafts are
  discarded because the schema no longer contains the key.

### UI

- `+ Add Component` opens a registry-derived flyout; Transform is absent,
  already-attached unique components are filtered out, Physics3D is absent.
- Each card has a remove action only when the registry allows removal; Transform
  never exposes one.
- Card titles/icons come from the component descriptor, not a hand-written list.
- The toolbar transport buttons and the Add Component button bind to capability
  state and show the registry reason when unavailable.

## 7. Test strategy (three end-to-end groups, no coverage padding)

### T1 — Editor Authoring Roundtrip

Import asset -> preview -> create entity -> add/remove components -> assign
mesh/material -> prefab create/instantiate/apply/revert -> save -> restart ->
reload. Assert entity/component/prefab identity and asset references.

### T2 — Runtime / Viewport Integration

Select -> move/rotate/scale -> snap -> render modes -> overlays -> play/pause/
step/stop -> Game View -> direct/RenderGraph. Assert edit/runtime isolation and
that viewport state matches the backend, including real draw-call counts.

### T3 — Project Build / Release

Project/player settings -> build profile -> asset dependency closure -> Debug/
Release build -> launch output -> save/restart. Assert the output runs without
the editor and uses project assets.

Additional tests only for core transactions, ABI layout, scene migration and
registry/state-machine invariants. No tests for trivial getters/private mapping.

## 8. Remaining package scope

> EC-03 managed prefab core and EC-04 transport core are implemented; the
> remaining work under those packages (nested/duplicate/revision conflict,
> Game View/runtime-state separation) is recorded in
> Current EC delivery facts are registered in `docs/Project-Gap-Register.md`;
> the frozen ABI surface is `bridge/include/editor_bridge/capi.h`.

### EC-02 Asset import / preview / DnD

Source -> validation -> importer -> import settings -> RevisionStore -> asset
database -> preview -> browser. Stable GUID/revision identity; move/rename/
reimport/delete/dependency/missing detection/reconciliation. Supported formats
only; unsupported formats get an explicit reason and no fake entry. Preview for
image, mesh, material, audio, scene, shader. DnD targets: viewport, sprite
texture, mesh renderer mesh/material, hierarchy, asset folder; all through real
transactions.

### EC-03 Prefab

Create/instantiate/duplicate/apply/revert/unpack/nested/instance hierarchy/
missing source/revision conflict. Reuse the existing P8 prefab model and native
transactions; no second data model. Overrides are itemized; undo/redo preserves
instance identity; save/reload preserves relationships.

Delivered: create/instantiate/duplicate/apply/revert/unpack with undo,
per-instance revision conflict, bulk stale-instance listing and one-entry
Revert-all (`CompositeCommand`), and structural Apply (added/removed children
and sibling order become the template). Remaining: nested prefab metadata stack.

### EC-04 Transport / Game View

State machine: Stopped -> Starting -> Playing -> Pausing -> Paused <-> Step ->
Stopping -> Stopped. Repeated commands deterministic; one runtime world. Edit
world isolated from runtime; stop restores edit context; runtime mutations never
enter scene serialization. Game View resolution/aspect/maximize/restore.

Delivered: native-exports transport with managed frame gating; while
`TransportState != Stopped` the workspace rejects every authoring mutation and
the Inspector renders read-only with a reason banner. Remaining: Game View,
per-panel runtime badges, real-process transport evidence.

### EC-05 Viewport tools

Enable Move/Rotate/Scale/Select with World/Local, Pivot/Center, single/multi
selection, real mouse input, undo and tool switching. Reuse VP4 math, handles and
depth occlusion. Render modes are presentation-only. Overlays have real draw or
query backends. PiP/draw calls/fly speed come from the backend, never constants.

Delivered (ABI v1.26 / 83 ops):

- ops 78/79 view mode (set/get) — production 3D shader channels + polygon mode;
- op 80 draw calls — non-destructive per-frame readback;
- ops 81/82 fly speed — `EditorCamera::SetFlySpeed`, readable back;
- managed wiring through `IViewportFrameSource` and the Scene panel.
- EC-ALIGN: managed VP4 axis gizmo move/rotate/scale uses op 46 projection and
  one undoable transaction per drag; Escape cancels; full Euler/scale fidelity;
  draw calls include sprite/background/highlight/DebugDraw; async PBO readback.

Remaining: multi-selection group gizmo transforms, plane/center handles, PiP/
second surface, and viewport asset drop (EC-06).

### EC-06 3D / material / physics

Native scene projection first (managed node <-> native scene id), then mesh/
MeshRenderer assets, material/shader creation and preview, collider/rigidbody/
Physics3D edit and runtime isolation. Only actual runtime behavior is marked
Supported.

### EC-07 Project / player / build

Project identity/asset roots/scene registry/default scene/rendering/physics/
import settings. Player identity/resolution/aspect/runtime camera/config. Build
targets only where a real toolchain exists; scene dependency closure; missing
asset checks; repeatable builds; output launch verification.

### EC-08 Advanced modules

EC-08A animation/timeline; EC-08B audio; EC-08C particles; EC-08D UI/canvas;
EC-08E tilemap/terrain/navigation; EC-08F profiler/frame debugger; EC-08G
material/shader completion and lighting/GI; EC-08H version control; EC-08I
plugins; EC-08J console/localization/shortcuts/multi-window/scripting/crash
telemetry; EC-08K networking; EC-08L CI. Each subpackage has a backend
feasibility gate: implement the backend or mark `BackendUnavailable` and hide
the UI. No UI-only modules.

### EC-09 Final acceptance

T1/T2/T3 in Debug and Release; native test_bridge/pick/resize; B6; UIA; ABI
layout; managed/native format migration; binary hashes; documentation; working
tree classification; no Git actions.

## 9. ABI / format inventory for the v1.26 batch

Existing EngineHost ops that EC-02..EC-07 may use without a version bump:

| Area | Existing ops |
|---|---|
| Entity/component | 1-6, 19-23, 47-59, 70-74 |
| Prefab | 60-69 |
| Asset | 7-12, 32-36 |
| Material | 33-34 |
| Scene edit / undo | 39-45 |
| Camera / viewport | 28-31, 46, 75-77 |
| Runtime | `EngineHost_Play`, `Stop`, `Reload`, `PumpOneFrame` |

The v1.26 batch is reserved for capabilities that no existing op covers
(transport query/state, render modes, draw-call export, fly speed, second
surface, project/build settings, asset preview, native scene projection gaps).
No op is added until the inventory is complete and the native/managed layouts
are both written. The candidate list is frozen in
`docs/UI-EC-ABI-v1.26-Inventory.md`.

## 10. Risks and mitigations

| Risk | Mitigation |
|---|---|
| Two scene owners | ADR-002: managed authority now; EC-06 native projection gate |
| ABI batch too large | one additive batch, versioned structs, old-op regression |
| Scene migration breaks projects | native v2 untouched; managed format versioned with validation |
| Asset identity drift | GUID/revision identity, path display-only, reconciliation tests |
| Prefab nested undo loses identity | reuse P8 transactions, identity assertions |
| Runtime pollutes edit scene | world isolation and T2 assertions |
| Build toolchain absent | expose only real targets; backend first |
| EC-08 fake UI | per-subpackage backend gate + registry reason |
| UIA focus flakes | isolate/retry focus, never relax thresholds |
| Test explosion | T1/T2/T3 + high-risk unit tests only |
| Third-party dirty state | preserve, never reset/clean/commit |

## 11. Closing rule

A work package closes only when:

1. its capability is real (backend or explicit `BackendUnavailable`);
2. its tests pass in Debug and Release;
3. docs and the gap register record the exact evidence;
4. no old ABI/scene/project contract is broken;
5. no fake control remains enabled.

The program closes only when EC-09 has run T1/T2/T3 end to end and the final
state is:

```
UI-VP0..VP9  CLOSED / unchanged
UI-EC
  EC-00 Capability Foundation      CLOSED
  EC-01 Component / Inspector      CLOSED
  EC-02 Asset Pipeline            CLOSED
  EC-03 Prefab / Instantiation    CLOSED
  EC-04 Runtime / Game View       CLOSED
  EC-05 Viewport / Render Modes   CLOSED
  EC-06 3D / Material / Physics   CLOSED
  EC-07 Project / Build           CLOSED
  EC-08 Advanced Modules          CLOSED (per sub-gate)
  EC-09 Final Acceptance          CLOSED

NOVA EDITOR — FULL PRODUCTION AUTHORING WORKFLOW
```

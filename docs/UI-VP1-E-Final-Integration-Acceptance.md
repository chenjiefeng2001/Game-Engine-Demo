# UI-VP1-E - Final Production Integration Acceptance

**Status**: PASS (2026-11-15)

## Scope

VP1-E validates the production runtime integration of Camera, Resize, Pick,
Surface transactions, RenderGraph retirement, lifecycle/teardown and managed
ViewportState synchronization. It does not claim production 3D Object-ID hit
correctness (VP3) or user interaction parity with HR3 (VP2/VP3/VP7).

## Production integration

- Camera: `SetEditorCameraState` enters the Coordinator, Runtime Pump applies it,
  and `GetEditorCameraState` returns the last published snapshot.
- `EditorCamera::OnUpdate` advances `StateRevision` only when the camera is dirty;
  native navigation is therefore observable through the same snapshot.
- Managed `MainViewModel.Viewport.Camera` is synchronized on every production
  frame via `OnFrameAdvanced`; managed projection changes submit through the
  Camera ABI instead of the legacy-only path.
- Resize/Recreate: independent Candidate FBO, atomic Active swap, single
  generation advance, GPU-fence retirement, failed-candidate preservation.
- Pick: Coordinator request identity, synchronous readback lease, generation
  revalidation, exactly-one result, resize invalidation, Closing cancellation.
- RenderGraph: `GraphRetirementTicket` gates graph references before retired
  surface release; Direct and RenderGraph use the same retirement owner.
- Lifecycle: Closing cancels open requests; Destroy drains or safely abandons;
  Release builds exclude the debug one-shot control.

## Evidence matrix

| Area | Evidence | Result |
|---|---|---|
| Camera SET/GET | Native `EngineHostViewportCameraRuntimeRelease.*` 2/2 | PASS |
| Camera managed | Release P/Invoke `ManagedCameraSetGetLatestWinsAndPublishedState` | PASS |
| Camera native navigation | `NativeNavigationUpdatesPublishedRevision` | PASS |
| Pick lifecycle | Native `EngineHostViewportPickLifecycleRelease.*` 3/3 | PASS |
| Pick managed | Release P/Invoke `ManagedPickLifecycleProducesOneFetchableResult` | PASS |
| Resize / Recreate | `test_viewport_resize` Debug 17/17, Release 15/15 | PASS |
| Surface transaction | Candidate failure/stale/atomic/fence/debug injection | PASS |
| RenderGraph retirement | `test_renderer` Debug/Release 24/24; RG Editor injection | PASS |
| Direct Editor | Normal lifecycle + Recreate/Failure/Recovery | PASS |
| RenderGraph Editor | Normal lifecycle + Recreate/Failure/Recovery | PASS |
| Release Editor | launch/load/render/resize/shutdown | PASS |
| Debug Bridge | `test_bridge` 175/175 | PASS |
| Release Bridge | `test_bridge` 175/175 | PASS |
| Managed Release | `ViewportState`/ABI/Camera/Pick 6/6 | PASS |
| Debug exclusion | no debug env/event strings in Release binaries | PASS |

## Known boundaries

- PICK-01 remains `NO_HIT / entity_id=0`; transport, lease and lifecycle pass.
  Production 3D Object-ID hit remains VP3 scope.
- Real mouse-driven camera orbit is a VP2 interaction acceptance; the runtime
  input -> snapshot revision path is covered by native tests.
- `ViewportZoom`, legacy camera position helpers and legacy gizmo/pick methods
  remain legacy-only where the production UI does not use them.
- Full managed UI Automation suite and HR3 multi-select synchronization are not
  part of VP1-E.

## Decision

VP1-E production runtime integration: PASS.
VP1-A/B/C/D: CLOSED. UI-VP1: CLOSED - COMPLETE.
VP2 is READY. VP3 remains blocked on HR3 Shared Selection API/Object-ID work.
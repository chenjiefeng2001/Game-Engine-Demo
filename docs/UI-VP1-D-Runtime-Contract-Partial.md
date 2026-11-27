# UI-VP1-D - Unified Runtime Request / Result Contract (Partial)

**Status**: VP1-D CLOSED - D-S8a/b/c/d PASS; VP1-E PASS (see UI-VP1-E-Final-Integration-Acceptance.md)

## Delivered

`bridge/src/ViewportRuntimeContract.h`:

- `ViewportRequestKind`: CameraState, Resize, Pick, SurfaceRecreate, SceneSwitch,
  ViewportDestroy.
- `ViewportCompletionStatus`: Completed, Failed, Cancelled, Stale, Rejected.
- `ViewportRequestEnvelope`: request_sequence, viewport_id, surface_generation,
  scene_generation, kind.
- `ViewportResultEnvelope`: matching sequence/viewport/generations + status.
- `ViewportRuntimeCoordinator`: monotonic sequence allocation, per-kind open
  request, stale/current result validation, surface/scene generation counters.

## Tests

`tests/test_bridge/test_viewport_runtime_contract.cpp` Debug 4/4 PASS:
- sequence monotonicity and result matching;
- stale generation mismatch;
- scene generation invalidation.

## Camera migration completed
- Camera SET registers a `CameraState` envelope; a new request marks the prior
  open Camera request Stale; Runtime apply publishes Completed.
- Resize Pending now carries request_sequence/surface_generation/
  scene_generation; Enqueue marks prior open Resize Stale; Runtime apply publishes
  Completed/Failed.
- Successful Surface resize advances Surface Generation; successful Scene open
  advances Scene Generation and invalidates old Camera request.
- Coordinator methods are mutex-protected and sequence allocation is atomic.
- Existing Get/Set C exports and revision semantics are unchanged.

## Retirement model and surface-generation evidence

- `bridge/src/ViewportResourceRetirement.h` defines a reference-counted
  retirement queue: CPU/GPU/readback leases must all reach zero before
  `TakeEligible` releases a record exactly once.
- `tests/test_bridge/test_viewport_retirement.cpp` Debug 2/2 PASS.
- `EngineHost::ApplyPendingViewportSize` advances
  `ViewportRuntimeCoordinator::SurfaceGeneration` only after the presentation
  target has been validated at the requested size; failed resize keeps the
  previous generation.
- Combined focused run: `ViewportRuntimeContract.*` 4/4 and
  `ViewportResourceRetirement.*` 2/2 PASS (Debug).
## Transactional surface commit (D-S1/D-S2/D-S3)

- `EnqueueViewportResize` and same-size recreate share the existing Resize
  Coordinator entry; every request carries sequence/surface/scene generations.
- `ApplyPendingViewportSize` builds and validates an independent Candidate FBO.
  Candidate failure leaves the active FBO, dimensions and generation unchanged
  and preserves Resize Retry/fail-closed frame behavior.
- `CommitPresentationSurface` revalidates the request, swaps ownership,
  advances SurfaceGeneration, and queues the previous FBO before returning.
- `PollRetiredPresentationSurfaces` uses non-blocking `glClientWaitSync`;
  release requires a signaled fence plus zero CPU/GPU/readback/RenderGraph
  references. A failed or unavailable fence never degrades to frame-delay release.
- `DrainRetiredPresentationSurfacesForShutdown` performs a bounded shutdown
  drain; if safety cannot be confirmed it abandons rather than deletes resources.
- Pick coordinates are invalidated only after a successful commit; a failed
  candidate keeps the old surface usable for pick.
- Focused Debug evidence: `EngineHostViewportResizeTest` 11/11 PASS
  (candidate failure, stale candidate, generation-once, fence-not-signaled,
  failed-resize + pick, Direct/RenderGraph parity). Contract 4/4 and retirement
  queue 2/2 remain PASS.
- Not claimed: explicit Pick readback lease for asynchronous readback,
  RenderGraph external reference accounting, in-flight Destroy proof, managed
  Editor end-to-end.
## D-S4 synchronous Pick lease

- Pick execution validates the active target, captures the lease generation,
  and acquires a scoped active-surface lease before `glReadPixels`.
- The result is revalidated against lifecycle/surface generation after readback;
  the lease is released on every path.
- Pick now allocates a Coordinator `Pick` request on execution and publishes
  exactly one final result: Completed, Stale (resize/generation), or Failed.
- Debug evidence: `SynchronousPickLeaseIsBalanced`,
  `PickAndRecreateDoNotShareCriticalSection`; no PBO or fake async path added.

## D-S5 RenderGraph retirement contract

- `engine/include/Engine/Rendering/GraphRetirement.h` defines
  `GraphRetirementTicket` (execution id, surface generation, target FBO,
  completed flag).
- `RenderGraph::SetSurfaceIdentity` and idle/completed/parallel Execute paths
  update the ticket; a new surface identity starts incomplete and completes only
  after all submitted graph command lists return.
- `Application` forwards the active surface generation into RenderGraph; the
  bridge retains graph references until the matching ticket completes.
- Debug evidence: `test_renderer` graph-ticket test 1/1 PASS and
  `EngineHostMeshRuntimeTest.HostPumpsCommittedMeshThroughSharedRenderer`
  observes a completed ticket matching the active surface generation.
- This ticket is a submission/completion proof for the current synchronous
  queue. It is not a general per-transient RefCount.

## D-S7 GPU-in-flight shutdown

- Added deterministic `EDITOR_BRIDGE_FORCE_SURFACE_FENCE_UNSIGNALED` injection.
- While the fence is unsignaled, retired surfaces remain resident across frames.
- Shutdown drain times out, abandons without calling GL delete, and records
  no release; the runtime thread remains the only release owner.
- Debug evidence: `UnsignaledGpuFenceSurvivesClosingUntilSafeDrain` and
  `UnsafeShutdownDrainAbandonsWithoutRelease`.

## D-S8a Direct Debug Editor smoke

- Direct path: `AvaloniaEditor.exe --m1import-host <absolute gate_p3>` stays
  responsive; project loaded 12 objects / 34 assets; hierarchy and viewport visible.
- Normal Resize changed viewport extents (862x607 -> 746x608 -> 666x548) and
  frames advanced (459 -> 1435 -> 503 across launches).
- RenderGraph path (D-S8b partial): selected through UIA, Editor switched to
  RenderGraph, remained responsive; after Resize viewport was 726x588 at frame 905.
- Deterministic same-size Recreate and candidate failure are now executed in the
  real Direct Editor via the approved debug one-shot channel (D-S8c/D-S8d below).
- PICK-01 remains: `D3PickRequestPumpFetchHappyPath` returns NO_HIT with
  `entity_id=0`. Transport, request association and lease complete, but the
  rendered color pixel has no Object-ID hit; this points at the renderer ID pass
  / VP3 dependency rather than the VP1-D surface contract.
- Current Debug baseline: `test_viewport_resize` 17/17, contract 4/4,
  retirement 2/2, `test_bridge` 175/175, `test_renderer` 24/24,
  `test_pick_transport` 8/9. Focused Release viewport tests 15/15.

## D-S8a Debug one-shot control (approved plan 1)

- Compile gate: `ENGINE_HOST_DEBUG_CONTROL` is enabled only for
  `_DEBUG && !NDEBUG`. Release binaries contain no control strings or behavior.
- Runtime gate: both operations are consumed once per host and require explicit
  environment variables:
  - `EDITOR_BRIDGE_DEBUG_RECREATE_ONCE`
  - `EDITOR_BRIDGE_DEBUG_FAIL_CANDIDATE_ONCE`
- Recreate is submitted through the existing Coordinator/Resize Handler, not a
  direct bypass. Records emitted: `SURFACE_RECREATE_REQUESTED`,
  `SURFACE_CANDIDATE_CREATED`, `SURFACE_CANDIDATE_VALIDATED`,
  `SURFACE_ATOMIC_COMMIT`, `SURFACE_GENERATION_ADVANCED`,
  `SURFACE_OLD_RESOURCE_RETIRED`, `SURFACE_OLD_RESOURCE_RELEASED`.
- Candidate failure is injected only after Candidate allocation and attachments
  exist, after a valid frame and before commit. It destroys the Candidate, keeps
  the Active FBO, leaves generation unchanged, publishes Failed and suppresses
  only that debug request's automatic retry. The next external Resize succeeds.
  Event `SURFACE_CANDIDATE_INJECTED_FAILURE` records preserved Active surface,
  Failed status, retired_count=0 and no fence requirement.
- Debug tests: `test_viewport_resize` 17/17 PASS, including
  `DebugRecreateOnceUsesCoordinatorPath` and
  `DebugCandidateFailureOnceKeepsOldSurfaceAndRecovers`.
- Release: `test_viewport_resize` 15/15 PASS; debug tests are compiled out.
  Release `EditorBridge.dll`/test binary contain none of the debug env names or
  surface debug event strings. Focused Release `test_bridge` 7/7 PASS; full
  Release Editor launch remains pending.

## Real Debug Editor one-shot evidence (Direct)

- Scenario A (`RECREATE_ONCE`, absolute `gate_p3`): process responsive;
  generation 0 -> 1, Candidate validated, atomic commit Completed, old resource
  retired then released with Signaled fence.
- Scenario B (`FAIL_CANDIDATE_ONCE`): after startup frames, window Resize produced
  `SURFACE_CANDIDATE_INJECTED_FAILURE` with old/new generation 1/1,
  active_surface_preserved=1, commit_status=Failed, retired_count=0/fence NotRequired.
- Scenario C: the next Resize created a valid Candidate and committed
  generation 1 -> 2; subsequent Resize generation 2 -> 3 -> 4. No stale retired
  record was produced by the failed Candidate.
## D-S8b RenderGraph debug one-shot validation

- Debug Editor was launched with the one-shot environment flag, then UIA selected
  RenderGraph well before injection (700-1100 ms after launch).
- Recreate: `SURFACE_RECREATE_REQUESTED` target 862x607, atomic commit
  generation 1 -> 2, old resource retired and released only after Signaled fence.
- Candidate failure: after RG selection and startup frames, Resize produced
  `SURFACE_CANDIDATE_INJECTED_FAILURE` with old/new generation 1/1,
  active_surface_preserved=1, Failed status, retired_count=0.
- Recovery: next Resize committed 1 -> 2; old generation 1 retired/released after
  Signaled fence. Editor remained responsive, screenshot showed RenderGraph
  selected, frame 1175, viewport 688x588.
- The GraphRetirementTicket unit path remains covered by `test_renderer` 24/24;
  no premature release or permanent retirement was observed in the real RG run.

## D-S8c Release Editor run

- Release Editor launched successfully with absolute `gate_p3`; project loaded
  12 objects / 34 assets; hierarchy and viewport rendered.
- Window Resize changed viewport to 662x548 at frame 869; process stayed
  responsive.
- Graceful window close produced normal Engine subsystem shutdown; process exited.
- Debug control strings are absent from Release binaries and Release tests run
  15/15.
- Camera SET/GET and Pick lifecycle are now covered by dedicated Release Native
  and Managed P-Integration tests using the production runtime. Release Editor
  itself remains an interactive smoke path, so these API checks are the
  authoritative Release evidence.
- D-S8c is PASS.
## D-S8c Release Camera/Pick API evidence

- Implemented the previously declared C exports
  `EngineHost_GetEditorCameraState` / `EngineHost_SetEditorCameraState`; no ABI
  version or op count change.
- Production Pump now calls `ApplyPendingEditorCameraState`; GET initially
  publishes the current EditorCamera snapshot and GET never returns pending.
- Camera projection now consumes FOV/ortho size/near/far instead of hardcoded
  values.
- Release Native `test_bridge` 175/175 PASS, including:
  - `EngineHostViewportCameraRuntimeRelease.SetGetAndLatestWinsUseRuntimePump`
  - `EngineHostViewportCameraRuntimeRelease.NativeNavigationUpdatesPublishedRevision`
  - `EngineHostViewportPickLifecycleRelease.RequestPumpLeaseAndFetchExactlyOnce`
  - `...ResizeInvalidatesOldPickAndKeepsLeaseBalanced`
  - `...ClosingCancelsPendingPick`
- Release Managed P/Invoke integration 2/2 PASS:
  - `ManagedCameraSetGetLatestWinsAndPublishedState`
  - `ManagedPickLifecycleProducesOneFetchableResult`
- Pick accepts documented `NO_HIT` as a valid lifecycle result; no 3D-hit claim.
## D-S8d final integration evidence index

- Resize tests: `test_viewport_resize` Debug 17/17, Release 15/15.
- Bridge: `test_bridge` Debug 175/175; Release 175/175.
- Managed Release Camera/Pick P/Invoke: 2/2.
- Renderer: `test_renderer` Debug 24/24; GraphRetirementTicket unit included.
- PICK-01: `test_pick_transport` 8/9; NO_HIT/`entity_id=0` remains VP3 scope.
- Direct Editor: normal lifecycle + debug recreate/failure/recovery PASS.
- RenderGraph Editor: normal lifecycle + debug recreate/failure/recovery PASS.
- Release Editor: launch/project/render/resize/graceful shutdown PASS.
- Release Native Camera/Pick: 5/5 PASS; Managed P/Invoke: 2/2 PASS.
- Debug gate: `_DEBUG && !NDEBUG`; Release binaries have no debug env/event
  strings.

## Remaining / not claimed

- Async/PBO readback and cross-frame readback leases are deliberately deferred
  to VP3/VP8; VP1-D only guarantees a synchronous scoped lease.
- GraphRetirementTicket proves completion for the current synchronous graph
  submission. A future async graph would need per-execution durable tickets or
  explicit leases; generic transient RefCount was not required.
- PICK-01 Object-ID content remains a VP3 dependency.
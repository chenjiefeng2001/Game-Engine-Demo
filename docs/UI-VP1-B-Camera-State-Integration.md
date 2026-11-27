# UI-VP1-B - Camera State Integration

**Status**: PARTIAL / MANAGED SYNC + LAYOUT TESTS IMPLEMENTED; RUNTIME REQUEST CONTRACT PENDING

## Delivered

- Native `EditorCamera` now owns FOV, Orthographic Size, Near/Far Clip and
  State Revision; projection matrix uses live values.
- Packed `EditorCameraState` ABI v1.22 with static_assert size 64 and offsets.
- `EngineHost_GetEditorCameraState` / `SetEditorCameraState` additive C exports;
  SET queues a full snapshot and is applied on the runtime pump; GET returns the
  last published state and never pending state.
- Managed P/Invoke struct `Pack=1`; `EditorHostService` Get/Set wrappers added for
  EngineHost and safe Legacy fallback.
- `MainViewModel.SubmitViewportCameraToHost` sends full `ViewportState.Camera`;
  `SyncViewportCameraFromHost` only accepts published revision newer than the
  last applied managed revision, avoiding GET->SET loops.
- `ViewportProjection` now updates unified Camera state and submits a snapshot.
- Layout test `ViewportCameraAbiTests` Debug 1/1 PASS; Managed Debug/Release
  build PASS.

## Revision policy

- Managed requested revision is the last published revision.
- Runtime applies latest-wins pending snapshot and bumps state revision.
- GET returns only the applied/published snapshot; clients ignore non-newer
  revisions.
- Invalid projection/camera values are rejected at the Native boundary.

## Not completed

- No production UIA/roundtrip test proving real projection画面 after SET/GET.
- VP1-D unified Request/Result sequence and generation lifecycle still absent;
  camera pending state remains a dedicated queue rather than part of a shared
  request envelope.
- Surface Recreate / Scene Switch / Viewport Destroy invalidation not implemented.
- VP1 cannot close.
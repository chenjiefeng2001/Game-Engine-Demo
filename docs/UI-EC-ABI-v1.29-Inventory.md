# UI-EC ABI v1.29 Inventory (90 ops)

- Previous: v1.28 / 88 ops (`docs/UI-EC-ABI-v1.28-Inventory.md`)
- Current: v1.29 / 90 ops
- Compatibility: **append-only**. Ops 0..87, all exports, status values,
  `RuntimeResult` (76B), `RenderFrameMetadataV1` (64B),
  `SceneProjectionStateV1` (40B) and the frozen pick/region packets are
  unchanged. Native scene format v2 unchanged.
- Managed negotiation keeps v1.28 / 88 accepted so older hosts still present.

## Added op ids

| Op | Id | Direction | Payload / result |
|---|---:|---|---|
| `ENGINE_HOST_OP_GET_RUNTIME_GAME_CAMERA` | 88 | Fetch | `RuntimeGameCameraStateV1` (48B): `has_runtime_camera`, `is_fallback`, `active_camera_id`, `scene_generation`. Read-only observation of the Game View camera binding. |
| `ENGINE_HOST_OP_GET_TRANSPORT_STATE` | 89 | Fetch | `TransportStateV1` (32B): native-authoritative `Stopped/Playing/Paused` state, play/stop/pause/step counters and monotonic generation. Read-only. |

## Runtime Game Camera semantics

- The Game View surface resolves the first enabled `Camera` component in the
  presentation scene into an independent `Engine::EditorCamera` with its own
  view/projection matrices; the editor production camera is never mutated by
  the PiP render.
- When no usable scene camera exists, `is_fallback = 1` and the legacy editor
  camera is used explicitly; the PiP banner reports the fallback.
- Camera state is reported through op 88 only after a Game View frame was
  accepted; a pending poll never advances the readout.

## Transport authority semantics

- Native play/stop counters are incremented only on successful transitions.
- Managed `NativeViewportSession.ReconcileTransport()` reads op 89 on frame
  advances; a native `Stopped` always wins over a stale managed Playing state.
- Pause/Step remain managed frame gating; native `state` is `Playing` while the
  runtime world is alive and `Stopped` otherwise.

## Verification

- `tests/test_bridge/test_runtime_observation.cpp` pins ABI version/op ids,
  fetch-only classification, capacity and fallback/transport defaults.
- `tests/test_bridge/test_editor_capi.cpp` pins the append-only tail.
- `tests/Nova.Editor.IntegrationTests/NativeTransportReconciliationTests.cs`
  mirrors the managed ABI and record shapes.
- `tests/Nova.Editor.IntegrationTests/RealProcessGameCameraTests.cs` is an
  honest Inconclusive gate for the OS-level camera-independence scenario;
  run it on a dedicated interactive runner via
  `tools/run-viewport-realprocess-gates.ps1`.

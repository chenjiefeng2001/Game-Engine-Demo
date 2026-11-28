# UI-EC ABI v1.28 Inventory (88 ops)

- Previous: v1.27 / 86 ops (`docs/UI-EC-ABI-v1.27-Inventory.md`)
- Current: v1.28 / 88 ops (superseded by v1.29 / 90 ops — `docs/UI-EC-ABI-v1.29-Inventory.md`)
- Compatibility: append-only. Ops 0..85, exports, status values, packet layouts,
  `RuntimeResult` (76B) and `RenderFrameMetadataV1` (64B) / `SceneProjectionStateV1`
  (40B) are unchanged.
- Native scene format: v2 unchanged.

## Added op ids

| Op | Id | Direction | Payload / result |
|---|---:|---|---|
| `ENGINE_HOST_OP_SET_GAME_VIEW` | 86 | Dispatch | `arg0` = enable flag. When enabling, `floatArg[0..1]` are the requested width/height (required, finite, > 0, within `ENGINE_HOST_PRESENTATION_MAX_*`). Disabling ignores arguments and releases the surface. |
| `ENGINE_HOST_OP_GET_GAME_VIEW_FRAME` | 87 | Fetch | Same 16B header + RGBA8 body as `GET_PRESENTATION_FRAME` (`width`, `height`, `frameId`). Returns `NO_NEW_FRAME` (code 0, no bytes written) while disabled or after the current frame id was already consumed. |

## Game View surface semantics

- The second surface is an independent `OpenGLFramebuffer` at the requested
  size; it never aliases the editor presentation target or its Object-ID
  attachment.
- It renders the same presentation scene (edit scene, or the Play clone while
  Play is active) with editor chrome removed: no grid, no overlays, no
  selection/hover fill, no gizmo, no pick pass.
- The 3D camera is shared with the editor viewport. The PiP pass renders with
  `deltaSeconds = 0` so it does not advance camera motion a second time, and the
  editor viewport size/aspect is restored before the next frame.
- Frame ids are monotonically derived from the host frame counter; a successful
  `SET_GAME_VIEW` resize retags subsequent frames with the new dimensions.
- Disabling the surface frees the FBO; project close tears it down.

## Verification

- `tests/test_bridge/test_editor_capi.cpp` pins version 1.28, op ids 86/87 and
  `ENGINE_HOST_OP_COUNT == 88`.
- `tests/test_bridge/test_scene_projection.cpp` `GameViewSurfaceIsIndependentAndFrameTagged`
  covers enable, size tagging, frame id, no-new-frame repeat, PiP/main-surface
  independence, resize, disable and invalid dimensions.
- `tests/Nova.UI.Core.Tests/SceneViewportCapabilityTests.cs` pins the v1.28 / 88
  negotiation and `SupportsPictureInPicture`.
- `tests/Nova.Editor.IntegrationTests/SceneViewportWiringTests.cs` pins that the
  PiP toggle reaches the frame source with the expected size.
- `tests/Nova.Editor.IntegrationTests/ScenePersistenceTests.cs` pins the managed
  ABI mirror (v1.28 / 88, ops 86/87).

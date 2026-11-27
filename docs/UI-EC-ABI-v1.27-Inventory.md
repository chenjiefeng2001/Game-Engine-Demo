# UI-EC ABI v1.27 Inventory (86 ops)

- Previous: v1.26 / 83 ops
- Current: v1.27 / 86 ops
- Compatibility: append-only. Ops 0..82, exports, status values, packet layouts and
  `RuntimeResult` (76B) are unchanged.
- Native scene format: v2 unchanged.

## Added op ids

| Op | Id | Direction | Payload / result |
|---|---:|---|---|
| `ENGINE_HOST_OP_APPLY_SCENE_PROJECTION` | 83 | Dispatch | `strArg` = UTF-8 `nova.scene-projection` v1 envelope. Full `entities[]` or patch `upserts[]`/`deletedIds[]`. Accepted ids return `EDIT_ACCEPTED`; execution is deferred to the next `PumpOneFrame`, then polled with `EngineHost_PollPendingEdit`. Rejected while Play is active. |
| `ENGINE_HOST_OP_GET_RENDER_FRAME_METADATA` | 84 | Fetch | 64B packed `RenderFrameMetadataV1`: frame/document revision/projection+scene+surface generations/viewport/draw calls/entity count. |
| `ENGINE_HOST_OP_GET_SCENE_PROJECTION_STATE` | 85 | Fetch | 40B packed `SceneProjectionStateV1`: applied revision, projection generation, scene generation, entity count. Returns zeros before a project is attached. |

## Projection envelope

```json
{
  "format": "nova.scene-projection",
  "version": 1,
  "mode": "full | patch",
  "baseRevision": 0,
  "targetRevision": 5,
  "projectionGeneration": 2,
  "sceneId": "guid-without-dashes",
  "entities": [],
  "upserts": [],
  "deletedIds": []
}
```

Native validation is fail-closed:

- invalid format/version/mode;
- target revision or generation zero;
- generation regression; patch generation mismatch;
- patch base revision mismatch or non-increasing target;
- duplicate/invalid v2 entity ids, parents or cycles;
- asset paths that cannot be resolved to native GUIDs do not invent an id (the
  component is loaded without that asset and a warning is retained).

A rejected edit never replaces the current edit scene.

## Structs

| Struct | Size | Frozen offsets |
|---|---:|---|
| `RenderFrameMetadataV1` | 64B | frame 8, document 16, projection 24, scene 32, surface 40, viewport 48, draw calls 52, entity count 56 |
| `SceneProjectionStateV1` | 40B | applied revision 8, projection 16, scene 24, entity count 32 |

## Existing surfaces reused (no new id)

- Op 18 `SAVE_PROJECT` persists the acknowledged native v2 projection.
- Op 31 `SET_CAMERA_INPUT` keeps its 39-float layout. Selection ids additionally
  travel as comma-separated uint64 values in `strArg`; the float slots remain
  backward-compatible but are not authoritative for 64-bit ids.
- Op 47 `GET_ENTITY_SCENE_ID` retains index mode; `arg0=-1` plus `strArg=<object id>`
  is an additive object-id mode used by point picks (including child entities).
- Op 28 `GET_PRESENTATION_FRAME` retains synchronous mode; `arg0=2` uses a
  bounded PBO + fence readback and returns `NO_NEW_FRAME` while pending.
- Op 46 `GET_EDITOR_VIEW_PROJECTION` supplies the managed gizmo projection seam.
- Op 80 `GET_DRAW_CALLS` and op 84 report the same per-frame submission count.

## Verification

- `tests/test_bridge/test_editor_capi.cpp` pins version/op ids/offsets.
- `tests/test_bridge/test_scene_projection.cpp` covers full/patch atomicity,
  exact ids, child resolution, metadata, runtime rejection, save/reopen,
  no-project state, small buffers and async readback.
- `tests/Nova.Editor.IntegrationTests/TransformGizmoMathTests.cs` pins
  hierarchy composition, axis translation/rotation/scale, snap and full
  transform roundtrip.
- `tests/Nova.Editor.IntegrationTests/ScenePersistenceTests.cs` pins the managed
  mirror layouts and v1.27 / 86 negotiation.

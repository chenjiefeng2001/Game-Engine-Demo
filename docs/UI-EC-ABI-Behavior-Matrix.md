# UI-EC ABI Behavior Matrix

- Date: 2026-11-25
- Baseline: EngineHost ABI v1.26 / 83 ops; EC-ALIGN additions are v1.27 ops
  83..85 (`docs/UI-EC-ABI-v1.27-Inventory.md`) plus v1.28 ops 86..87
  (`docs/UI-EC-ABI-v1.28-Inventory.md`).
- EC-ALIGN supersedes these matrix rows: managed scene projection + selection
  mapping are live; Save Scene (Ctrl+S) persists managed sidecar + native v2;
  Move/Rotate/Scale axis gizmo writes are undoable; Play presents the runtime
  World; draw calls include sprite/background/highlight/DebugDraw; async PBO
  readback is available through `GET_PRESENTATION_FRAME(arg0=2)`.
- Purpose: distinguish implemented behavior from inventory intent and UI-only state.

## 1. Frozen existing ops

| Op | Name | Native behavior | Managed consumer | Status |
|---:|---|---|---|---|
| 1 | CREATE_ENTITY | Creates a native root entity; id is native-generated | none in Nova projection | Native only |
| 5 | GET_ENTITY_COUNT | Root object count | none | Native only |
| 19 | ADD_COMPONENT | Adds native contract component by root index | none | Native only |
| 20 | REMOVE_COMPONENT | Removes native contract component by root index | none | Native only |
| 23 | SET_COMPONENT_PROPERTY | Index-based component property write | none | Native only |
| 26 | ASSIGN_SPRITE | Index-based sprite GUID assignment | none | Native only |
| 28 | GET_PRESENTATION_FRAME | Full-frame RGBA readback + 16B header | `NativeViewportSession.TryFetchFrame` | Complete |
| 29 | PICK | Dispatch request / Fetch 32B result; shared capacity=1 | point pick only | Complete; region not consumed |
| 30 | SET_VIEWPORT_SIZE | Last-wins queued resize | `TryResize` | Complete |
| 31 | SET_CAMERA_INPUT | 39-float input payload | delta/wheel/keys only | **Partial: buttons/modifiers not forwarded** |
| 46 | GET_EDITOR_VIEW_PROJECTION | 16 float column-major matrix | not consumed | Native only |
| 47 | GET_ENTITY_SCENE_ID | Root index → stable native scene id | none | Native only |
| 48 | GET_TOTAL_ENTITY_COUNT | Recursive entity count | none | Native only |
| 49 | GET_ENTITY_PARENT_ID | Parent scene id | none | Native only |
| 50 | GET_ENTITY_CHILD_COUNT | Child count | none | Native only |
| 51 | GET_ENTITY_CHILD_ID | Child scene id by index | none | Native only |
| 52 | GET_ENTITY_NAME_BY_ID | UTF-8 name | none | Native only |
| 53 | GET_ENTITY_TRANSFORM_BY_ID | 9 float transform | none | Native only |
| 54 | SET_ENTITY_TRANSFORM_BY_ID | 9 float transform write | none | Native only |
| 55 | SET_ENTITY_PARENT | Reparent by stable id | none | Native only |
| 56 | DELETE_ENTITY_BY_ID | Delete stable id | none | Native only |
| 57 | RENAME_ENTITY_BY_ID | Rename stable id | none | Native only |
| 70 | GET_COMPONENT_COUNT_BY_ID | Component count | none | Native only |
| 71 | GET_COMPONENT_TYPE_AT_BY_ID | Component type string | none | Native only |
| 72 | GET_COMPONENT_PROPERTY_BY_ID | Component property JSON/string | none | Native only |
| 73 | SET_COMPONENT_PROPERTY_BY_ID | Component property write | none | Native only |
| 75 | FETCH_VIEWPORT_REGION_PICK_RESULT | Header + stable scene ids | none | Native only |
| 76 | SET_VIEWPORT_GRID | Production grid config | `SetGrid` | Complete |
| 77 | SET_VIEWPORT_OVERLAYS | Origin/bounds/collider mask | `SetOverlays` | Complete |
| 78 | SET_VIEW_MODE | Presentation mode; unsupported values rejected | `SetViewMode` | Complete |
| 79 | GET_VIEW_MODE | 4B int32 readback | `TryGetViewMode` | Complete |
| 80 | GET_DRAW_CALLS | Non-destructive last-frame delta | `TryGetDrawCalls` | Complete (sprite/background/highlight/DebugDraw included, bound to the status row) |
| 81 | SET_FLY_SPEED | Camera speed `[0.05,100]` | `SetFlySpeed` | Complete |
| 82 | GET_FLY_SPEED | 4B float readback | `TryGetFlySpeed` | Complete |

## 2. Exports

| Export | Behavior | Status |
|---|---|---|
| `EngineHost_Play` | Clones edit scene to runtime scene and starts scripts/physics | Complete; runtime scene is the presentation scene while Play is active |
| `EngineHost_Stop` | Destroys runtime scene and restores edit binding | Complete |
| `EngineHost_PumpOneFrame` | Update + presentation render (edit or Play scene) + pick + Game View + frame publish | Complete |
| `EngineHost_Get/SetEditorCameraState` | Editor camera snapshot / full pose restore (projection, focus, yaw, pitch, distance, FOV, ortho, clip planes) | Complete |
| `EditorSession_SetGizmo*` | Legacy local fields only | **Not consumed by production renderer** |

## 3. UI-only or missing chains

| UI capability | Actual chain | Status |
|---|---|---|
| Hierarchy → Viewport | managed `SceneDocument` → full/patch projection (ops 83, 85) | Complete |
| Inspector → Renderer | same projection path for components/transforms | Complete |
| Viewport pick → Hierarchy | op 29 / 47 exact ids → `SelectionService` | Complete |
| Move/Rotate/Scale | managed VP4 gizmo over op 46 projection, one undo transaction per drag | Complete |
| World/Local/Snap | managed math + snapped writes | Complete |
| Game View | ops 86/87 independent Game View/PiP surface | Complete (editor camera; dedicated game camera pending) |
| DrawCalls text | op 80 → metadata → status row | Complete |
| Runtime edit lock | workspace methods guarded; Router Delete/Undo/Redo bypass remains | **Partial: router-level guards still open** |

## 4. Alignment additions

The alignment batch is additive and starts at op 83. Existing ids and layouts remain frozen.

| Op | Name | Native behavior | Managed consumer | Status |
|---:|---|---|---|---|
| 83 | APPLY_SCENE_PROJECTION | Full snapshot or patch applied atomically on the next pump; rejected while Play is active | `SceneProjectionBridge` | Complete |
| 84 | GET_RENDER_FRAME_METADATA | 64B packed frame/document/projection/scene/surface/viewport/draw-call/entity metadata | status row + diagnostics | Complete |
| 85 | GET_SCENE_PROJECTION_STATE | 40B applied revision/generation/scene generation/entity count | save barrier + ack | Complete |
| 86 | SET_GAME_VIEW | Enable/disable the independent Game View surface; enable requires finite positive size within the supported max | `SceneViewportViewModel.ShowPictureInPicture` | Complete |
| 87 | GET_GAME_VIEW_FRAME | Header + RGBA8 readback of the Game View surface; `NO_NEW_FRAME` when disabled or already consumed | `ScenePanelView` PiP presenter | Complete |

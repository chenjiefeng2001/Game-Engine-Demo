# UI-EC ABI v1.26 Inventory

- Status: **PARTIALLY IMPLEMENTED** — ops 78..82 are built and pinned; 83..91 remain candidates
- Date: 2026-11-24
- Baseline: ABI v1.25 / 78 ops; after this batch: ABI v1.26 / 83 ops
- Related: `docs/decisions/ADR-002-ui-ec-scene-authority-and-abi.md`,
  `docs/UI-EC-Program-Plan.md` §9

This document freezes the *candidate* additive surface for EC-05/EC-06/EC-07.
The implementation below only covers what has a real backend today. The
remaining rows stay proposals and are not registered in the native dispatcher.

## 1. Rules

- Op ids `0-77` never change meaning or layout.
- New ops append from `78`; `ENGINE_HOST_OP_COUNT` becomes the next free id.
- Existing structs keep their layout. New structs start with `struct_size`.
- String payloads stay out+cap / UTF-8; no STL or pointers cross the ABI.
- `EditorSession_*` legacy exports remain untouched.
- A new ABI version (`1.26`) is reported only when the batch is actually built.
- Scene format stays v2; no scene migration is part of this batch.
- A mode/op is only registered when the renderer actually produces it. Enums
  that exist without data (roughness/metallic/AO/velocity/diagnostic views) are
  rejected at the boundary instead of silently rendering the lit image.

## 2. Existing ops reused before any new op

| Capability | Existing surface |
|---|---|
| Native scene tree read | 5, 47-53, 70-73 |
| Transform writeback | 54 |
| Reparent / delete / rename | 55-57 |
| Duplicate | 58-59 |
| Prefab P8 | 60-69 |
| Component add/remove/property | 19-23, 70-73 |
| Scene edit undo/redo | 39-45 |
| Camera/viewport | 28-31, 46, 75-77 |
| Play/Stop/Reload/Pump | `EngineHost_Play/Stop/Reload/PumpOneFrame` exports |

EC-06 native scene projection should be implemented on this set first.

## 3. Candidate new ops

| Id | Op | Payload | Return | Status |
|---|---|---|---|---|
| 78 | `SET_VIEW_MODE` | `arg0` = ViewMode value | 0/-1 | **IMPLEMENTED** (v1.26) |
| 79 | `GET_VIEW_MODE` | — | int32 in Fetch | **IMPLEMENTED** (v1.26) |
| 80 | `GET_DRAW_CALLS` | — | uint32 in Fetch | **IMPLEMENTED** (v1.26) |
| 81 | `SET_FLY_SPEED` | `floatArg[0]` | 0/-1 | **IMPLEMENTED** (v1.26) |
| 82 | `GET_FLY_SPEED` | — | float32 in Fetch | **IMPLEMENTED** (v1.26) |
| 83 | `SET_GIZMO_MODE` | `arg0`=Select/Move/Rotate/Scale | 0/-1 | proposed — not registered |
| 84 | `SET_GIZMO_SPACE` | `arg0`=World/Local | 0/-1 | proposed — not registered |
| 85 | `SET_GIZMO_SNAP` | `arg0`=enabled, `floatArg[0]`=step | 0/-1 | proposed — not registered |
| 86 | `GET_GIZMO_STATE` | — | packed struct in Fetch | proposed — deferred |
| 87 | `GET_TRANSPORT_STATE` | — | int | deferred; managed state machine is authoritative |
| 88 | `PAUSE_RUNTIME` / `RESUME_RUNTIME` / `STEP_RUNTIME` | dt | 0/-1 | deferred; frame gating is managed |
| 90/91 | `GET_GAME_VIEW_FRAME` / size | frame packet | — | deferred until a second surface exists |

Numbers 83..91 are **not reserved**; the next append starts at 83 in whatever
order the next package decides.

Project/player/build settings and asset preview are **not** in this batch until
their ownership (managed project file vs native project) is decided in EC-07.

## 4. Versioned structs

The implemented ops are value-only (one 4-byte scalar in or out): no struct, no
packet, `RuntimeResult` stays 76 bytes. If a packed return is later needed:

```
struct EngineGizmoStateV1 {
    uint32_t struct_size;
    uint32_t mode;
    uint32_t space;
    uint32_t snap_enabled;
    float snap_step;
};
```

`struct_size` is checked by both sides; unknown tail bytes are ignored by old
managed code only when the struct is explicitly optional. No existing
`RuntimeResult` or `EditorCameraState` field changes.

## 5. Release gate

1. Native unit/ctest for every new op, including invalid args and no-project
   state. — **done for 78..82** in
   `tests/test_bridge/test_mesh_runtime_host.cpp`.
2. Managed P/Invoke layout test for every new struct. — n/a (no new struct);
   op/version pins updated in `ViewportCameraAbiTests` /
   `T6BLoggingAbiTests`.
3. Existing 0-77 regression: all current tests green. — `test_bridge` 178/178,
   Core 207/207, non-real Integration 221/221 (Debug + Release).
4. `EngineHost_GetApiVersion` and `EditorBridgeApi.ExpectedAbiVersion` updated
   together; old managed host still rejects a mismatched newer bridge.
5. No capability flips to Supported until the op is wired end to end and a
   real-process test is green. — RenderModes / DrawCallStats / FlySpeed are
   wired through `IViewportFrameSource` and covered by
   `SceneViewportWiringTests`; the F4 real-process smoke is green.
6. Scene v2 roundtrip remains unchanged.

## 6. Current decision

- EC-05 render modes / draw calls / fly speed: **delivered** (ops 78..82).
- EC-05 gizmo state: **OPEN** — the EngineHost has no session handle for the
  legacy `EditorSession_*` gizmo exports, and the legacy gizmo state is not
  consumed by rendering yet. Tool buttons stay disabled with a reason.
- EC-05 PiP: **OPEN** — no second surface exists.
- EC-06 native scene projection starts on existing ops; it does not wait for
  this batch.
- EC-04 Game View remains **OPEN** until a second surface exists (op 90/91).
- No fake buttons or constant statistics were added for anything above.

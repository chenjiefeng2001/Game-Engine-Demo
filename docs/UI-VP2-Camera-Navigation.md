# UI-VP2 - Camera Navigation

**Status**: CLOSED - ACCEPTED (2026-11-16; scope-bound: DPI matrix deferred to VP8, 3D selection/marquee deferred to VP3)

## Delivered

- Orbit: RMB free look and Alt+LMB orbit use the existing runtime camera input.
- Pan: MMB and Alt+LMB pan update the camera focus point.
- Dolly: wheel updates the runtime camera distance.
- RMB free look supports WASD/EQ movement through the existing EditorCamera input.
- Frame Selected (`F`) and Frame All (`Shift+F` / `Home`) are available from the
  View menu and keyboard; both use the Camera Snapshot ABI.
- Standard views: Front, Back, Left, Right, Top, Bottom, Isometric.
- Projection: Perspective/Orthographic menu and `P` shortcut use the Camera ABI.
- Frame commands build scene bounds from the hierarchical local transforms
  (parent rotation/scale composition included).
- Orientation gizmo: per-frame RGB axis display; clicking an axis snaps to
  Right/Top/Front, clicking elsewhere snaps to Isometric.
- Viewport pointer capture keeps orbit/pan active outside the control edge;
  window deactivation releases all camera input state.
- Camera state persistence: projection, focus, yaw/pitch, distance, FOV,
  ortho size and clip planes are saved on close and restored on the next project
  open through the Camera ABI.

## Validation

- Real Debug Editor:
  - RMB orbit changed yaw/pitch and persisted them.
  - MMB pan changed focus without changing yaw/pitch.
  - Wheel changed distance 10 -> 8.
  - View menu Frame Selected focused the selected Pad_W.
  - View menu Frame All focused scene bounds at distance 23.75.
  - View menu Top produced yaw -90 / pitch -89.
  - `P` toggled Orthographic (Projection=1).
  - Orientation gizmo click snapped to Top.
  - Close -> reopen restored the persisted camera.
  - 916x639 (Compact) and 1400x900 (Standard) layouts kept viewport and
    orientation gizmo visible.
- Debug/Release `test_bridge`: 175/175.
- Debug `test_viewport_resize`: 17/17; Release 15/15.
- Managed Release viewport suite: 12/12.
- Native `RightMouseWasdMovesFocus` plus revision/navigation tests.

## Boundaries

- VP2 is accepted and closed for camera navigation, projection, gizmo and
  persistence. Hardware DPI 125/150/200 is deferred to VP8; marquee/3D picking
  remains VP3.
- PICK-01 (`NO_HIT / entity_id=0`) remains VP3 scope.
- VP3 remains blocked on HR3 Shared Selection API / production Object-ID pass.
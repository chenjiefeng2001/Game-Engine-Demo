# UI-VP3-C — Hover Picking / Highlight

**Status**: IMPLEMENTED / NATIVE VERIFIED; real Editor input exercised, pixel
evidence is native-only (see Limitations)

## Implemented

- Native-owned `ViewportHoverState` in `EngineHost`:
  - `HoverEntityId` is the stable Scene Entity ID;
  - `HoverObjectId` is the Object-ID attachment token used by the shader;
  - `HoverFrameId`, `SurfaceGeneration`, `SceneGeneration`, `QueryRevision`,
    and last pointer pixel are retained for stale-result reasoning.
- Hover uses the existing production Object-ID pass and `ReadPickPixel`.
- No pick request is created. `capacity=1`, `PICK_BUSY`, and the 32B point /
  64B region result packets are unchanged.
- Hover is sampled at most once per rendered frame, from the latest pointer
  position, during `PumpOneFrame` on the native runtime thread.
- Visual: one screen-space fullscreen-triangle pass samples the current R32I
  Object-ID attachment and writes a subtle hover tint + 4-neighbour outline
  into the color attachment. Shared by Direct and RenderGraph because the ID
  pass already runs outside the graph.
- Pointer input rides the existing `SET_CAMERA_INPUT` command as additive
  floats 19/20/21 with `arg0=1`; legacy `arg0=0` callers are unaffected.
- Hover is cleared on pointer leave, gizmo drag, active marquee/camera drag,
  surface recreate, teardown, and entity-invalid readback.

## Native tests

`EngineHostHoverTest.ObjectIdHoverIsCurrentFrameOnlyAndNeverSelects`:

- Direct + RenderGraph;
- Object-ID token and stable Scene Entity ID mapping;
- hover frame/generation metadata;
- empty-hover clear;
- no pick result published while hovering;
- surface resize invalidates hover;
- actual framebuffer pixel delta proves the highlight shader runs.

## Limitations

- Real Debug/Release Editor hover input was exercised and selection badge
  stayed 0; automated pixel capture could not reliably isolate the viewport
  from other desktop windows, so pixel-level hover evidence is native-only.
- VP3-D will add the stronger Selection Outline pass on the same Object-ID
  attachment and will re-run real Editor pixel evidence for both visual states.

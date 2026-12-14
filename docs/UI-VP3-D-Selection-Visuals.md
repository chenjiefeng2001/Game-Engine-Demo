# UI-VP3-D — Selection Outline / Multi-selection Highlight

**Status**: CLOSED / PASS

## Implemented

- The existing Object-ID highlight shader now renders both hover and selection
  states in one screen-space pass:
  - stable Scene Entity IDs are mapped to current-frame Object-ID tokens;
  - up to 16 selected entities are passed to the shader;
  - selected pixels receive a stronger fill and selected-region border pixels
    receive a stronger outline;
  - selected + hovered keeps the selection visual as primary.
- Mapping is done on the native runtime thread in `EngineHost`;
  `Application::SetSelectionHighlightObjectIds` stores only Object-ID tokens.
- No new ABI, no new pick queue, no UI-thread GL.
- Shared selection IDs come from `HierarchySelectionService` via the existing
  camera-input command payload (additive floats, versioned by `arg0`).

## Verification

- Native `EngineHostHoverTest` now also asserts:
  - two stable Scene Entity IDs map to two Object-ID tokens;
  - `SelectionHighlightCountForTest() == 2`;
  - selected pixels produce a measurable framebuffer color delta;
  - hover and selection are independent.
- Real Debug Editor: marquee/Ctrl/Shift/empty flows still pass after the
  selection-highlight pass, Direct and RenderGraph, standard and resized
  layouts.

## Boundaries

- Selection outline follows visible Object-ID pixels, not AABB centers.
- Fully occluded geometry does not receive a false outline.
- The shader does not modify the Object-ID attachment and does not affect
  picking.

# UI-R1-R4 - Layout Foundation / Adaptive Workspace / Panels / Persistence

**Status**: CLOSED / VERIFIED (scope-bound)
**Scope**: Avalonia managed UI only; no ABI/Scene/Renderer changes.

## UI-R1 - Foundation

Added:

- `editor_avalonia/Layout/ResponsiveLayoutPolicy.cs`:
  - Wide / Standard / Compact evaluation;
  - panel min/max and preferred sizes;
  - centralized breakpoints.
- bounded MainGrid column/row constraints;
- existing MainGrid splitters retained as the single resize owner;
- embedded icon resources in `App.axaml` (`IconHierarchy`, `IconInspector`,
  `IconAssets`, `IconConsole`) using StreamGeometry, no emoji;
- global Button content centering in the Button style;
- status-bar LayoutModeBadge.

## UI-R2 - Main workspace adaptive layout

- Wide/Standard: both side panels and bottom tabs visible; Viewport gets `*`.
- Compact: Viewport remains visible; compact selector chooses Hierarchy or
  Inspector one at a time; Asset/Console select the bottom tabs; side panels hide
  the bottom workspace to preserve Viewport space.
- Mode transitions restore the Inspector Grid position/rowspan and never remove
  the Viewport host.
- Splitter-preferred sizes are captured when changing modes and restored on
  expanding back.

## UI-R3 - Panel content adaptation

- Hierarchy rows use Grid with glyph + `*` name and character ellipsis.
- Hierarchy action buttons use WrapPanel instead of a clipped single row.
- Inspector Camera/RigidBody/Mesh/Material label/editor pairs use `Auto,*`
  columns with bounded labels; edit controls consume remaining width.
- AssetBrowser rows use proportional star columns with minimums, trimming and
  tooltips; top/bottom action rows wrap.
- Asset filter/search fields have Min/Max widths instead of one fixed width.
- Console uses its existing scrolling list; bottom tabs remain the scroll owner.

Settings window: not present in the current editor. No Settings layout change or
claim is made.

## UI-R4 - DPI / Resize / Persistence

- Avalonia layout remains DIP-based.
- Responsive policy evaluates client DIP, not monitor physical resolution.
- Viewport DIP -> native physical pixel path is untouched.
- Continuous SizeChanged events are protected against re-entrant layout work;
  mode changes only trigger full column/row updates.
- `LayoutStateStore` persists width/height, maximized state, preferred splitter
  sizes and compact panel selection to
  `%LOCALAPPDATA%/AvaloniaEditor/layout.json` (or
  `AVALONIA_LAYOUT_STATE_PATH` in tests).
- Invalid/NaN/out-of-range values clamp; layout mode is always recomputed from
  the restored client size.
- Window X/Y position is not persisted in this iteration; this is a documented
  limitation, not an ABI/Scene change.

## Verification

- Debug/Release Managed build clean.
- UIA responsive test passes Debug/Release.
- Existing P8 targeted UIA passes Debug/Release.
- Screenshots: `artifacts/ui-r/compact-inspector.png`,
  `compact-assets.png`, `standard.png`, `wide.png`.

## Known unresolved

- 125/150/200% DPI hardware matrix and cross-monitor DPI switch not executed in
  this environment.
- Window position/multi-monitor work-area restoration is not persisted yet.
- Ultra-wide 2560x1080 exceeds the current test desktop; not captured.

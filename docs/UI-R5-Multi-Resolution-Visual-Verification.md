# UI-R5 - Multi-Resolution Visual Verification

**Status**: CLOSED / VERIFIED (scope-bound)
**Test**: `Responsive_layout_modes_keep_panels_accessible`
**Harness**: real Avalonia editor process + Windows UI Automation; screenshots via screen capture.

## 1. Executed matrix

| Window | Expected mode | Result |
|---|---|---|
| 900 x 600 | Compact | PASS |
| 1440 x 900 | Standard | PASS |
| 1680 x 1000 | Wide | PASS |

Large/ultra-wide 1920/2560 and intermediate 1100 were not captured in this run;
the policy covers them by the same DIP breakpoints.

## 2. Assertions

- Compact Inspector selector makes `InspectorScroll` visible.
- Compact Assets selector makes `AssetList` visible.
- Standard: Hierarchy and Inspector visible, and UIA bounds do not overlap.
- Wide mode selected after resize.
- Restart after close preserves Wide layout state and returns to Wide.
- Screenshots captured after each stable mode.

## 3. Screenshot index

| File | Size / mode |
|---|---|
| `artifacts/ui-r/compact-inspector.png` | 900 x 600 Compact, Inspector |
| `artifacts/ui-r/compact-assets.png` | 900 x 600 Compact, Asset Browser |
| `artifacts/ui-r/standard.png` | 1440 x 900 Standard |
| `artifacts/ui-r/wide.png` | 1680 x 1000 Wide |

Visual review: no overlap or zero-size Viewport; Standard shows Hierarchy,
Viewport and Inspector; Compact shows Viewport plus one selected panel; Wide
shows all three panels and bottom tabs. Viewport presentation now follows the
available viewport surface: Standard frame was 838x520 (> default 800 width),
Wide was 1078x620, and the test asserts both exceed the old fixed 800x600
baseline. Hierarchy action buttons wrap at Standard width; Asset action buttons
wrap.

## 4. DPI

Current run uses the desktop's active scale. 100/125/150/200% physical DPI
matrix and cross-monitor move/removal were not executed. The layout remains
Avalonia DIP-based; the Viewport DIP -> physical pixel path is unchanged. This
is recorded as an external unverified item, not a PASS.

## 5. Result

UI-R5 visual/bounds evidence passes for the executed representative matrix.
DPI multi-scale and ultra-wide hardware coverage remains a documented limitation.

**UI-R5: CLOSED / VERIFIED (SCOPE-BOUND)**

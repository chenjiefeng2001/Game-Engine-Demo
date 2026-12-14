# UI-R0 - Responsive Layout Audit

**Status**: CLOSED / VERIFIED
**Type**: read-only audit
**Baseline**: P8 CLOSED; ABI v1.20 / 70 ops unchanged

## 1. Main window map

`editor_avalonia/MainWindow.axaml`, root is a DockPanel containing:

1. menu (Auto height);
2. toolbar (Auto height);
3. status bar (Auto height, bottom);
4. `MainGrid` 5-column workspace:
   - Hierarchy (fixed 240, min 200);
   - splitter 8;
   - Viewport (`*`, min 320);
   - splitter 8;
   - Inspector (fixed 280, min 240);
   - rows: workspace `*`, splitter 8, bottom tabs fixed 220 (min 140/max 360).

## 2. Findings

| ID | Finding | Impact |
|---|---|---|
| R0-01 | Left/right widths fixed at 240/280 with only weak minimums | narrow windows starve Viewport |
| R0-02 | No centralized breakpoint or layout-mode policy | no consistent responsive behavior |
| R0-03 | No compact/folded panel mode | side panels cannot yield space |
| R0-04 | Inspector labels used fixed 120/100 widths | narrow Inspector labels/values compete |
| R0-05 | Asset rows used fixed 64/120/170/72 columns | paths/names overflow or disappear |
| R0-06 | Asset and Hierarchy action rows were single-line StackPanels | buttons clipped at narrow widths |
| R0-07 | `test_content`/ABI not relevant; viewport already uses Avalonia DIP -> native pixel path | avoid renderer changes |
| R0-08 | No standalone Settings window in current editor | no Settings layout target exists |
| R0-09 | Window/layout state was not persisted | restart loses geometry and panel ratios |
| R0-10 | Existing GridSplitters work but had no responsive ownership | user resize and mode changes could fight |

## 3. Preserved boundaries

- No Renderer/RenderGraph/Physics/Scene/Prefab/ABI/EngineHost changes.
- Existing Viewport image, letterbox, DIP-to-physical resize path retained.
- UI-H2 history not reopened.

## 4. Fix targets

- central ResponsiveLayoutPolicy with Wide/Standard/Compact;
- pixel constraints converted to bounded responsive sizes;
- Compact side-panel selector with icon-library buttons (no emoji);
- adaptive Hierarchy/Inspector/AssetBrowser rows;
- versioned layout state persistence separate from Scene/ABI;
- targeted UIA bounds/accessibility and screenshot evidence.

**UI-R0: CLOSED / VERIFIED**

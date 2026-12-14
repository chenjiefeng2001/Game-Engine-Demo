# UI-RA - Grid & Responsive Contract

**Status**: FROZEN
**Based on**: UI-R0 audit

## 1. Ownership

- One MainGrid owns left/center/right/bottom dimensions.
- Menu, toolbar and status bar remain Auto-height DockPanel surfaces.
- Viewport is the only primary `*` consumer in the center column.
- Every panel has bounded Min/Max constraints and a single scroll owner.
- No negative margins or absolute panel placement.

## 2. Central policy

`ResponsiveLayoutPolicy` is the single source for:

- breakpoints;
- minimum/maximum panel sizes;
- preferred splitter widths;
- layout mode (Compact / Standard / Wide);
- compact selector behavior.

Modes (client-area DIP):

- Wide: width >= 1500 and height >= 800;
- Standard: width >= 1200 and height >= 700;
- Compact: otherwise.

## 3. Constraints

- Window: min 900 x 600 DIP.
- Hierarchy: 190-340, preferred 240 (Standard 210).
- Inspector: 260-440, preferred 320 (Standard 280).
- Viewport: min 420 DIP (360 in compact with one side panel).
- Bottom workspace: 140-360 DIP, preferred 220/190; compact 160 when shown.
- Splitters remain 8 DIP and never produce negative widths.

## 4. Mode behavior

Wide / Standard:

- Hierarchy + Viewport + Inspector visible;
- bottom Asset/Console tabs visible;
- horizontal and vertical GridSplitters active;
- user widths preserved across same-mode resize.

Compact:

- Viewport always visible;
- exactly one of Hierarchy/Inspector may be shown, selected by the toolbar
  icon selector;
- Asset/Console are shown through the bottom TabControl when selected there;
- side panel selection hides the bottom workspace to protect Viewport;
- no second side panel is forced into the Viewport.

## 5. Icon/content rules

- Compact selector uses embedded Material-style `StreamGeometry` icon resources,
  not emoji.
- Icon-only buttons keep tooltips and AutomationIds.
- Text buttons must center content both horizontally and vertically; no text
  offset outside the button center.
- Long hierarchy/asset names use trimming plus tooltip; no overflow.
- Inspector label/field pairs use bounded label columns or Auto labels; values
  consume remaining width.

## 6. Persistence

Versioned, non-Scene state file stores:

- window width/height;
- maximized flag;
- preferred hierarchy/inspector/bottom sizes;
- compact panel selection.

Invalid values are clamped. Layout mode is recomputed from the restored client
size. Scene and ABI are untouched.

## 7. Verification contract

- UIA bounds must prove key panels are visible and non-overlapping in Standard.
- Compact selector must expose Inspector and AssetBrowser.
- Resize/mode switching must not lose Viewport or cause zero-size panels.
- Screenshots are captured for Compact/Standard/Wide.
- DPI matrix is a separate hardware-dependent verification item; Avalonia DIP
  layout is not replaced by physical-pixel layout.

**UI-RA: FROZEN**

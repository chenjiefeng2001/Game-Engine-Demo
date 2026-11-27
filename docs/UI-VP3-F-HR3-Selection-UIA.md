# UI-VP3-F — HR3 Selection UIA

**Status**: CLOSED / PASS (Selection scope)

## Verified flows

Real Debug and Release Editor processes were driven with UI Automation:

- Hierarchy first item select: badge 1.
- `SelectionItemPattern.AddToSelection` on the second item: badge 2.
- Ctrl+A: all visible entities selected.
- Escape: selection cleared.
- Viewport point pick, Ctrl/Shift marquee, and empty-space clear remain
  synchronized with Hierarchy and Inspector.

## Notes

- The Inspector multi-selection count is visible in layouts where the Inspector
  panel is present; compact/asset-focused layouts may hide the panel.
- B6 `MeshGuidValue` timeout remains a separate known issue and is not counted
  as a VP3-F failure.
- Other HR3 features outside selection remain PARTIAL.

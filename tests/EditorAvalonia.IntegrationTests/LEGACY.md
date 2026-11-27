# Legacy test harness (not an acceptance target)

This project drives the pre-refactor `editor_avalonia/` desktop app through
Windows UI Automation. It is kept for historical reference only.

- It is **not** part of the EC-ALIGN / UI-EC acceptance gates and must not be
  used as evidence for current product behavior.
- The refactored editor is covered by `tests/Nova.Editor.IntegrationTests`
  (including the real-process suites) and `tests/Nova.UI.*`.
- The app under test loads `EditorBridge.dll` from its own `bin` directory;
  copy a freshly built bridge there before running this harness.

See `editor_avalonia/LEGACY.md` for details.

# Legacy: pre-refactor editor (not an acceptance target)

This directory contains the Avalonia editor that predates the current editor
(`src/Nova.Editor.App` + `src/Nova.Editor.*` + `src/Nova.UI.*`).

- It is kept for historical reference only.
- It is **not** part of the EC-ALIGN / UI-EC acceptance gates and must not be
  used as evidence for current product behavior.
- Authoritative suites: `tests/Nova.Editor.IntegrationTests`,
  `tests/Nova.UI.*`, `tests/Nova.Editor.PerformanceTests`, and the native
  `tests/test_bridge`.
- The refactored app resolves `EditorBridge.dll` from the build output through
  `NativeBridgeLocator`. This legacy app instead loads the DLL beside its own
  executable, so running it for archaeology requires rebuilding `EditorBridge`
  and copying the fresh `EditorBridge.dll` + `OpenAL32.dll` into its `bin`
  directory first. Otherwise a stale bridge can silently run and produce
  misleading failures.

using System.Collections.Immutable;
using System.Globalization;

namespace Nova.UI.Core.Localization;
/// <summary>
/// Immutable key/text catalog. Nova UI deliberately keeps the default language
/// as data, not as string literals inside views: a view asks a catalog for a key,
/// so a second language is a catalog swap rather than an XAML rewrite.
///
/// Lookups never throw. A missing key falls back to the key itself, which makes
/// the gap visible in the UI instead of crashing the shell.
/// </summary>
public sealed class TextCatalog
{
    private readonly ImmutableDictionary<string, string> _entries;

    public TextCatalog(string id, IEnumerable<KeyValuePair<string, string>> entries)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(id);

        Id = id;
        _entries = entries.ToImmutableDictionary(
            pair => pair.Key,
            pair => pair.Value,
            StringComparer.Ordinal);
    }

    public string Id { get; }

    public IReadOnlyDictionary<string, string> Entries => _entries;

    public int Count => _entries.Count;

    public bool TryGet(string key, out string text)
        => _entries.TryGetValue(key, out text!);

    public string Get(string key)
        => string.IsNullOrEmpty(key) ? string.Empty
            : _entries.TryGetValue(key, out var text) ? text : key;

    /// <summary>Looks up a key and formats it with <see cref="CultureInfo.InvariantCulture"/>.</summary>
    public string Format(string key, params object?[] arguments)
        => string.Format(CultureInfo.InvariantCulture, Get(key), arguments);

    public bool Contains(string key) => _entries.ContainsKey(key);
}

/// <summary>
/// Process-wide language seam. Views read through <see cref="Get"/>; a host may
/// install another catalog at startup, and every read observes the same instance
/// for the lifetime of a call.
/// </summary>
public static class NovaStrings
{
    private static TextCatalog _current = TextCatalogFactory.English;

    public static TextCatalog Current => _current;

    public static void Use(TextCatalog catalog)
        => _current = catalog ?? throw new ArgumentNullException(nameof(catalog));

    public static void Reset() => _current = TextCatalogFactory.English;

    public static string Get(string key) => _current.Get(key);

    public static string Format(string key, params object?[] arguments)
        => _current.Format(key, arguments);

    public static bool TryGet(string key, out string text) => _current.TryGet(key, out text);
}

public static class TextCatalogFactory
{
    public const string EnglishId = "en";

    /// <summary>
    /// The English catalog is the only shipped language in v0.2. Keys are grouped
    /// by surface so a translator can see context, and tests assert the catalog
    /// covers every key the shell asks for.
    /// </summary>
    public static TextCatalog English { get; } = new(EnglishId, Entries());

    private static IEnumerable<KeyValuePair<string, string>> Entries()
    {
        yield return New("shell.file", "_File");
        yield return New("shell.edit", "_Edit");
        yield return New("shell.scene", "_Scene");
        yield return New("shell.view", "_View");
        yield return New("shell.help", "_Help");

        yield return New("shell.file.save-scene", "_Save Scene");
        yield return New("shell.file.save-layout", "_Save Layout");
        yield return New("shell.file.reset-layout", "_Reset Layout");
        yield return New("shell.file.close-project", "_Close Project");
        yield return New("shell.file.exit", "E_xit");

        yield return New("shell.edit.undo", "_Undo");
        yield return New("shell.edit.redo", "_Redo");
        yield return New("shell.edit.undo-layout", "_Undo Layout");
        yield return New("shell.edit.redo-layout", "_Redo Layout");
        yield return New("shell.edit.add-entity", "Add _Entity");
        yield return New("shell.edit.delete-entity", "_Delete Entity");
        yield return New("shell.edit.duplicate-entity", "_Duplicate Entity");

        yield return New("shell.scene.main", "Main Scene");
        yield return New("shell.scene.arena", "Arena Only");

        yield return New("shell.view.toggle-theme", "Toggle _Theme");
        yield return New("shell.view.hidden-panels", "_Hidden Panels");
        yield return New("shell.view.diagnostics", "_Diagnostics");

        yield return New("shell.help.about", "Nova UI v0.2 — Editor Foundation");

        yield return New("shell.toolbar.add-entity", "+ Entity");
        yield return New("shell.toolbar.undo", "Undo");
        yield return New("shell.toolbar.redo", "Redo");
        yield return New("shell.toolbar.save-layout", "Save Layout");
        yield return New("shell.toolbar.reset-layout", "Reset Layout");
        yield return New("shell.toolbar.theme", "Theme");
        yield return New("shell.toolbar.play", "Play");
        yield return New("shell.toolbar.pause", "Pause");
        yield return New("shell.toolbar.step", "Step");
        yield return New("shell.toolbar.stop", "Stop");
        yield return New("transport.playing", "Playing");
        yield return New("transport.paused", "Paused");
        yield return New("transport.starting", "Starting");
        yield return New("transport.pausing", "Pausing");
        yield return New("transport.stopping", "Stopping");
        yield return New("transport.stopped", "Stopped");
        yield return New("transport.edit-lock", "Runtime is active - stop to edit the edit world.");
        yield return New("transport.edit-lock.banner", "READ-ONLY: runtime is active");
        yield return New("viewport.pick.busy", "Pick busy");
        yield return New("viewport.pick.unavailable", "Pick unavailable");
        yield return New("viewport.marquee.unavailable", "Marquee select unavailable");
        yield return New("viewport.marquee.result", "{0} selected by marquee");
        yield return New("viewport.game-view", "GAME");
        yield return New("shell.view.game-view-pip", "_Game View (PiP)");
        yield return New("shell.toolbar.layout", "Layout");
        yield return New("shell.toolbar.layout.tip", "Layout options");
        yield return New("shell.toolbar.layout.default", "Default Layout");
        yield return New("shell.toolbar.layout.wide", "Wide Layout (unavailable)");
        yield return New("shell.toolbar.unsaved", "Unsaved layout changes");
        yield return New("shell.toolbar.unsaved-scene", "Unsaved scene changes");
        yield return New("shell.toolbar.unsaved-marker", "*");

        yield return New("shell.status.starting", "Starting…");
        yield return New("shell.status.product", "Nova UI v0.2");
        yield return New("shell.status.name", "Status");
        yield return New("shell.status.hierarchy", "Entity count");
        yield return New("shell.degraded.title", "Workspace layout unavailable");
        yield return New("shell.degraded.retry", "Retry layout");

        yield return New("panel.hierarchy.title", "Hierarchy");
        yield return New("panel.hierarchy.help", "Scene entity tree: select a node to edit its properties");

        yield return New("hierarchy.search.watermark", "Search nodes  (t:type)");
        yield return New("hierarchy.footer", "{0} shown · {1} total · {2} selected");
        yield return New("hierarchy.automation.branch", "{0}, {1}, depth {2}, {3}");
        yield return New("hierarchy.automation.leaf", "{0}, {1}, depth {2}");
        yield return New("hierarchy.automation.expanded", "expanded");
        yield return New("hierarchy.automation.collapsed", "collapsed");
        yield return New("hierarchy.expand", "Expand");
        yield return New("hierarchy.collapse", "Collapse");
        yield return New("hierarchy.eye.show", "Show in outliner");
        yield return New("hierarchy.eye.hide", "Hide in outliner");
        yield return New("hierarchy.lock.enable", "Lock drag");
        yield return New("hierarchy.lock.disable", "Unlock drag");
        yield return New("hierarchy.rename.hint", "Rename node");
        yield return New("hierarchy.add.tooltip", "Add entity under the selection");
        yield return New("panel.console.help", "Editor console output: log, warning and error messages");
        yield return New("panel.scene.title", "Scene");
        yield return New("panel.inspector.title", "Inspector");
        yield return New("panel.console.title", "Console");
        yield return New("panel.assets.title", "Assets");
        yield return New("panel.assets.help", "Project asset browser: read-only folder tree");

        yield return New("assets.footer", "{0} files · {1} folders");
        yield return New("assets.preview.empty", "Select an asset to preview its metadata");
        yield return New("assets.import", "Import");
        yield return New("assets.import.tip", "Import supported files into the asset root");
        yield return New("assets.import.no-root", "No asset root is available");
        yield return New("assets.import.done", "{0} asset(s) imported");
        yield return New("assets.import.failed", "{0} imported · {1}");
        yield return New("assets.move.unknown", "The dragged asset is no longer in the catalog");
        yield return New("assets.move.failed", "Could not move the asset to {0}");
        yield return New("assets.move.done", "Moved to {0}");
        yield return New("assets.empty", "No assets folder next to Nova.sln");
        yield return New("assets.empty.filter", "No assets match the search");
        yield return New("assets.search.watermark", "Search assets");
        yield return New("assets.zoom", "Zoom");
        yield return New("assets.kind.folder", "Folder");
        yield return New("assets.automation.folder", "{0}, folder, depth {1}");
        yield return New("assets.automation.file", "{0}, file, depth {1}");

        yield return New("console.clear", "Clear");
        yield return New("console.collapse", "Collapse");
        yield return New("console.error-pause", "Error Pause");
        yield return New("console.search.watermark", "Search console");
        yield return New("console.chip.info", "Info {0}");
        yield return New("console.chip.warning", "Warn {0}");
        yield return New("console.chip.error", "Error {0}");
        yield return New("console.paused", "Paused");
        yield return New("console.detail", "Details");
        yield return New("console.detail.empty", "Select a log entry to inspect it");

        yield return New("viewport.tool.select", "Select");
        yield return New("viewport.tool.move", "Move");
        yield return New("viewport.tool.rotate", "Rotate");
        yield return New("viewport.tool.scale", "Scale");
        yield return New("viewport.tool.select.tip", "Select (Q)");
        yield return New("viewport.tool.move.tip", "Move (W)");
        yield return New("viewport.tool.rotate.tip", "Rotate (E)");
        yield return New("viewport.tool.scale.tip", "Scale (R)");
        yield return New("viewport.tool.unavailable", "Engine host ABI v1.25 has no gizmo op: select-only mode");
        yield return New("viewport.space.world", "World");
        yield return New("viewport.space.local", "Local");
        yield return New("viewport.space.tip", "Gizmo space (engine host ABI has no op; local only)");
        yield return New("viewport.snap.enable", "Enable snapping");
        yield return New("viewport.snap.translation", "Translation step");
        yield return New("viewport.snap.step", "Snap {0}");
        yield return New("viewport.snap.tip", "Snap settings");
        yield return New("viewport.view.options", "View");
        yield return New("viewport.view.options.tip", "View options");
        yield return New("viewport.view.modes", "Render modes (unavailable)");
        yield return New("viewport.section.display", "Display");
        yield return New("viewport.section.rendering", "Rendering");
        yield return New("viewport.section.camera", "Camera");
        yield return New("viewport.render.mode", "Render mode");
        yield return New("viewport.gizmo.toggle", "Show gizmo");
        yield return New("viewport.gizmo.always", "Gizmo visibility is native-owned in this ABI slice");
        yield return New("viewport.axis.tripod", "Axis tripod");
        yield return New("viewport.grid.toggle", "Show grid");
        yield return New("viewport.overlay.origin", "Origin axes");
        yield return New("viewport.overlay.bounds", "Selection bounds");
        yield return New("viewport.overlay.colliders", "Collider outlines");
        yield return New("viewport.camera.options", "Camera");
        yield return New("viewport.camera.options.tip", "Camera settings");
        yield return New("viewport.camera.fov", "Field of view");
        yield return New("viewport.camera.ortho", "Orthographic");
        yield return New("viewport.camera.fly-speed", "Fly speed (unavailable)");
        yield return New("viewport.projection.perspective", "Perspective");
        yield return New("viewport.projection.ortho", "Orthographic");
        yield return New("viewport.axis.x", "Look down X");
        yield return New("viewport.axis.glyph.x", "X");
        yield return New("viewport.axis.glyph.y", "Y");
        yield return New("viewport.axis.glyph.z", "Z");
        yield return New("viewport.axis.y", "Look down Y");
        yield return New("viewport.axis.z", "Look down Z");
        yield return New("viewport.axis.preview", "Axis view: {0}");
        yield return New("viewport.overflow", "More");
        yield return New("viewport.overflow.tip", "More viewport options");
        yield return New("viewport.capability.unavailable", "Not exposed by ABI v1.25");
        yield return New("viewport.source.live", "Engine - {0}");
        yield return New("viewport.source.offline", "Offline");
        yield return New("viewport.stats.draw-calls", "DrawCalls -");
        yield return New("viewport.stats.frame-id", "frame -");
        yield return New("viewport.stats.frame-readout", "frame {0} {1}");
        yield return New("viewport.readback.async", "async");
        yield return New("viewport.readback.sync", "sync");
        yield return New("viewport.game-view.frame-readout", "view {0} {1}");
        yield return New("viewport.game-view.camera", "Camera: {0}");
        yield return New("viewport.game-view.camera-fallback", "No scene camera - editor view");
        yield return New("viewport.placeholder.title", "VIEWPORT");
        yield return New("viewport.placeholder.detail", "No graphics host attached");
        yield return New("viewport.state.offline", "Offline");
        yield return New("viewport.offline.status", "Viewport · no graphics host");
        yield return New("viewport.readout.empty-dip", "0 × 0 DIP");
        yield return New("viewport.readout.empty-pixels", "0 × 0 px @ 1.00");
        yield return New("viewport.readout.separator", "·");

        yield return New("inspector.no-selection", "No selection");
        yield return New("inspector.no-project", "No project");
        yield return New("inspector.text-watermark", "value");
        yield return New("inspector.enabled", "Enabled");
        yield return New("inspector.entity.layer", "Layer");
        yield return New("inspector.component.reset", "Reset component");
        yield return New("inspector.component.reset.tip", "Reset to defaults (undoable)");
        yield return New("inspector.component.collapse", "Collapse component");
        yield return New("inspector.component.remove", "Remove component");
        yield return New("inspector.component.removed", "{0} removed");
        yield return New("inspector.add-component", "Add Component");
        yield return New("inspector.add-component.added", "{0} added");
        yield return New("inspector.add-component.empty", "No components can be added");
        yield return New("prefab.title", "Prefab");
        yield return New("prefab.create", "Create Prefab");
        yield return New("prefab.create.from-selection", "Create from selection");
        yield return New("prefab.name.watermark", "Prefab name (optional)");
        yield return New("prefab.instantiate", "Instantiate");
        yield return New("prefab.empty", "No prefab sources yet");
        yield return New("prefab.create.done", "Prefab created");
        yield return New("prefab.instantiate.done", "{0} instantiated");
        yield return New("prefab.instance", "Prefab instance");
        yield return New("prefab.overrides", "{0} overrides");
        yield return New("prefab.missing", "source missing");
        yield return New("prefab.conflict", "The prefab source changed after this instance was created. Apply or Revert to reconcile.");
        yield return New("prefab.apply", "Apply");
        yield return New("prefab.revert", "Revert");
        yield return New("prefab.unpack", "Unpack");
        yield return New("prefab.apply.done", "Prefab overrides applied");
        yield return New("prefab.revert.done", "Prefab instance reverted");
        yield return New("prefab.unpack.done", "Prefab instance unpacked");
        yield return New("prefab.conflicts.count", "{0} stale instance(s)");
        yield return New("prefab.conflicts.next", "Select next stale instance");
        yield return New("prefab.conflicts.revert-all", "Revert all stale instances");
        yield return New("prefab.conflicts.none", "No stale prefab instances");
        yield return New("prefab.conflicts.reverted", "{0} stale instance(s) reverted");
        yield return New("inspector.transform.position", "Position");
        yield return New("inspector.transform.scale", "Scale");
        yield return New("inspector.range.tip", "range {0} .. {1}");

        yield return New("status.no-project", "No project open");
        yield return New("status.offline.autosave-paused",
            "Offline · autosave paused ({0})");
        yield return New("status.offline.default-layout", "Offline · default layout ({0})");
        yield return New("status.offline.restored", "Offline · layout restored");
        yield return New("status.command.failed", "Command failed");
        yield return New("status.scene-switch.failed", "Scene switch failed");
        yield return New("status.close.failed", "Close failed");
        yield return New("status.layout.saved", "Layout saved");
        yield return New("status.scene.saved", "Scene saved");
        yield return New("status.scene.save-failed", "Scene save failed: {0}");
        yield return New("status.layout.undo", "Layout undone (panel content is not restored)");
        yield return New("status.layout.redo", "Layout redone (panel content is not restored)");

        yield return New("devtools.lines", "{0} diagnostics line(s) written to the console");
        yield return New("devtools.reported", "{0} diagnostics line(s)");

        yield return New("dock.window.title", "Nova Floating Panel");
        yield return New("dock.window.titled", "Nova — {0}");
        yield return New("dock.menu.float", "Float Panel");
        yield return New("dock.menu.hide", "Hide Panel");
        yield return New("dock.menu.close", "Close Panel");
        yield return New("dock.menu.no-workspace", "No workspace");
        yield return New("dock.menu.no-hidden", "No hidden panels");
        yield return New("dock.unresolved", "{0} panel(s) unavailable in this build");
        yield return New("dock.unresolved.paused",
            "{0} panel(s) unavailable in this build · autosave paused, use Save Layout");
        yield return New("dock.panel.unavailable", "This panel is not available in this build.");
        yield return New("dock.panel.failure", "Panel view failed: {0}");
        yield return New("dock.recovery.float", "This floating panel could not be rendered.");
        yield return New("dock.recovery.float-diagnostic",
            "This floating panel could not be rendered. {0}");
        yield return New("dock.recovery.retry", "Retry panel");
        yield return New("dock.projection.degraded", "Dock projection degraded");
        yield return New("dock.projection.degraded-diagnostic", "Dock projection degraded.");
        yield return New("dock.projection.digest", "Committed digest: {0}");
        yield return New("dock.projection.retry-hint",
            "Call Retry() to rebuild from the committed layout.");
        yield return New("dock.projection.failed-default", "Visual application failed.");
        yield return New("dock.degraded.float-one",
            "A floating panel could not be rendered. Retry to restore it.");
        yield return New("dock.degraded.float-many",
            "{0} floating panels could not be rendered. Retry to restore them.");
        yield return New("dock.degraded.main",
            "The dock layout could not be rendered. Retry to restore the current workspace.");
        yield return New("dock.degraded.main-with-diagnostic",
            "The dock layout could not be rendered. {0}");
        yield return New("dock.restore.failed", "Dock restore failed: {0}");
        yield return New("dock.restore.failed-log", "Dock restore failed; using defaults: {0}");
        yield return New("dock.restore.merged",
            "{0} floating panel root(s) were merged into the main workspace during restore.");
        yield return New("layout.init.failed", "Layout initialization failed: {0}");
        yield return New("layout.save.failed", "Layout save failed: {0}");
        yield return New("layout.not-saved", "Layout not saved: {0}");
        yield return New("layout.undo.failed", "Layout undo failed: {0}");
        yield return New("layout.redo.failed", "Layout redo failed: {0}");

        static KeyValuePair<string, string> New(string key, string value)
            => new(key, value);
    }
}

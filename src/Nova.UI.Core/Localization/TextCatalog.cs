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
        yield return New("shell.window", "_Window");
        yield return New("shell.window.plugins", "_Plugins");
        yield return New("shell.window.agent-trace", "_Agent Trace");
        yield return New("plugins.title", "Plugins");
        yield return New("plugins.heading", "Plugin Manager");
        yield return New("plugins.summary", "Declarative plugin manifests and runtime load status for this project.");
        yield return New("plugins.empty", "No plugin manifests found in the project plugins directory.");
        yield return New("plugins.refresh", "Refresh");
        yield return New("plugins.close", "Close");
        yield return New("plugins.state.loaded", "Loaded");
        yield return New("plugins.state.validated", "Validated");
        yield return New("plugins.state.rejected", "Rejected");
        yield return New("plugins.state.failed", "Failed");
        yield return New("plugins.none", "none");
        yield return New("plugins.entry.header", "{0} v{1} - {2}");
        yield return New("plugins.entry.kind", "Kind: {0}");
        yield return New("plugins.kind.native", "Native");
        yield return New("plugins.kind.script", "Script");
        yield return New("plugins.kind.wasm", "WASM");
        yield return New("plugins.entry.permissions", "Permissions: {0}");
        yield return New("plugins.entry.dependencies", "Dependencies: {0}");
        yield return New("plugins.entry.load", "Load order {0}, {1} us");
        yield return New("plugins.entry.runtime", "Runtime: enabled {0}, running {1}, updates {2}, reloads {3}");
        yield return New("plugins.boolean.yes", "yes");
        yield return New("plugins.boolean.no", "no");
        yield return New("plugins.entry.fault", "Fault: {0}");
        yield return New("plugins.entry.validated-note", "Manifest validated; not loaded by this host");
        yield return New("agenttrace.title", "Agent Trace");
        yield return New("agenttrace.heading", "Agent Trace Replay");
        yield return New("agenttrace.summary", "Read-only timeline of an EngineAgent JSONL trace with deterministic replay verification.");
        yield return New("agenttrace.path", "Trace file");
        yield return New("agenttrace.load", "Load");
        yield return New("agenttrace.verify", "Verify replay");
        yield return New("agenttrace.rollback", "Rollback agent commands");
        yield return New("agenttrace.close", "Close");
        yield return New("agenttrace.error", "Trace rejected: {0}");
        yield return New("agenttrace.loaded", "{0} record(s) from {1}");
        yield return New("agenttrace.timeline", "Timeline");
        yield return New("agenttrace.detail", "Selected step");
        yield return New("agenttrace.no-selection", "Select a row to inspect its deterministic context.");
        yield return New("agenttrace.row", "#{0}  {1}  status {2}  frame {3}");
        yield return New("agenttrace.detail.summary", "Sequence: {0}   Action: {1}   Status: {2}");
        yield return New("agenttrace.detail.context", "Actor: {0}   Frame: {1}   Seed: {2}   Fixed dt: {3}");
        yield return New("agenttrace.detail.elapsed", "Elapsed: {0:0.###} s");
        yield return New("agenttrace.detail.hash", "State hash: {0}   Previous: {1}");
        yield return New("agenttrace.detail.change", "State change: {0}");
        yield return New("agenttrace.detail.changed", "changed since previous step");
        yield return New("agenttrace.detail.unchanged", "unchanged since previous step");
        yield return New("agenttrace.detail.initial", "initial recorded state");
        yield return New("agenttrace.detail.detail", "Detail: {0}");
        yield return New("agenttrace.none", "none");
        yield return New("agenttrace.status.ok", "Replay verified; final hash {0}");
        yield return New("agenttrace.status.rejected", "Replay rejected: {0}");
        yield return New("agenttrace.status.idle", "Load a trace file to inspect its timeline.");
        yield return New("agenttrace.rollback.done", "Rolled back {0} trailing agent command(s).");
        yield return New("agenttrace.rollback.none", "No trailing agent commands to roll back.");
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
        yield return New("shell.edit.copy-entity", "_Copy Entity");
        yield return New("shell.edit.paste-entity", "_Paste Entity");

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
        yield return New("transport.edit-lock.save", "Scene save is in progress.");
        yield return New("transport.edit-lock.shutdown", "Editor shutdown is in progress.");
        yield return New("transport.edit-lock.banner", "READ-ONLY: runtime is active");
        yield return New("transport.play.projection-failed", "Play blocked: native scene projection failed: {0}");
        yield return New("transport.play.projection-unavailable", "Projection bridge is unavailable");
        yield return New("transport.play.projection-unknown", "Unknown projection error");
        yield return New("transport.play.native-rejected", "Native host rejected Play");
        yield return New("transport.play.failed", "Play failed: {0}");
        yield return New("viewport.pick.busy", "Pick busy");
        yield return New("viewport.pick.unavailable", "Pick unavailable");
        yield return New("viewport.marquee.unavailable", "Marquee select unavailable");
        yield return New("viewport.marquee.result", "{0} selected by marquee");
        yield return New("viewport.game-view", "GAME");
        yield return New("shell.view.game-view-pip", "_Game View (PiP)");
        yield return New("shell.view.game-debug", "_Game Debug");
        yield return New("shell.view.toggle-hierarchy", "_Hierarchy");
        yield return New("shell.view.toggle-inspector", "_Inspector");
        yield return New("shell.view.toggle-console", "_Console");
        yield return New("shell.view.measurements", "_Measurements");
        yield return New("shell.view.script-log", "Script _Log");
        yield return New("shell.view.animation-timeline", "Animation _Timeline");
        yield return New("shell.view.viewport", "_Viewport");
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
        yield return New("hierarchy.context.set-active", "Set as Active Object");
        yield return New("panel.console.help", "Editor console output: log, warning and error messages");
        yield return New("panel.scene.title", "Scene");
        yield return New("panel.inspector.title", "Inspector");
        yield return New("panel.console.title", "Console");
        yield return New("panel.assets.title", "Assets");
        yield return New("panel.measurements.title", "Measurements");
        yield return New("panel.scriptlog.title", "Script Log");
        yield return New("panel.animationtimeline.title", "Animation Timeline");
        yield return New("panel.animationtimeline.empty",
            "Select a skinned or morph-animated entity to scrub its clips.");
        yield return New("panel.scriptlog.empty", "No script output yet. Run a Lua editor script from the Assets panel.");
        yield return New("viewport.scriptlog.clear", "Clear");
        yield return New("panel.measurements.empty", "No measurements yet. Turn on Measure and click surface points in the viewport.");
        yield return New("panel.assets.help", "Project asset browser: folders, preview, import, drag and drop");

        yield return New("assets.footer", "{0} files · {1} folders");
        yield return New("assets.preview.empty", "Select an asset to preview its metadata");
        yield return New("assets.preview.wasm-valid", "WebAssembly binary, version 1");
        yield return New("assets.preview.wasm-sections", "Sections: {0}");
        yield return New("assets.preview.wasm-invalid", "Invalid WebAssembly binary");
        yield return New("assets.preview.material", "Material preview");
        yield return New("assets.import", "Import");
        yield return New("assets.import.tip", "Import supported files into the asset root");
        yield return New("assets.import.no-root", "No asset root is available");
        yield return New("assets.import.done", "{0} asset(s) imported");
        yield return New("assets.import.failed", "{0} imported · {1}");
        yield return New("assets.import.progress", "Importing assets: {0} / {1}");
        yield return New("assets.index.warning", "Asset identity index was not saved: {0}");
        yield return New("assets.index.load-failed", "Asset identity index could not be read: {0}");
        yield return New("assets.move.unknown", "The dragged asset is no longer in the catalog");
        yield return New("assets.move.failed", "Could not move the asset to {0}");
        yield return New("assets.move.rejected", "Could not move the asset: {0}");
        yield return New("assets.move.invalid", "Invalid asset path: {0}");
        yield return New("assets.move.protected.scene", "The active scene cannot be moved from the asset browser");
        yield return New("assets.move.protected.manifest", "The active scene manifest cannot be moved from the asset browser");
        yield return New("assets.move.protected.prefab", "Prefab sources cannot be moved from the asset browser");
        yield return New("assets.move.unsupported-type", "{0} assets do not have a move-safe reference consumer");
        yield return New("assets.assign", "Assign to selected");
        yield return New("assets.run-script", "Run Editor Script");
        yield return New("viewport.script.applied", "Editor script applied ({0} ops)");
        yield return New("viewport.script.failed", "Editor script failed");
        yield return New("viewport.script.unsupported", "Editor script runner only accepts Lua script assets");
        yield return New("viewport.script.profile", "Script profile: {0} us, {1} instructions, {2} B peak, {3} B allocated");
        yield return New("assets.assign.done", "Assigned {0} to the selected entity");
        yield return New("assets.assign.failed", "Could not assign the asset: {0}");
        yield return New("assets.assign.unknown-error", "unknown error");
        yield return New("assets.assign.no-selection", "Select an entity in the Hierarchy first");
        yield return New("assets.assign.unsupported", "{0} assets cannot be assigned to the current entity");
        yield return New("assets.assign.material-requires-mesh", "Add a Mesh component to this entity before assigning a Material");
        yield return New("assets.operation.no-project", "No project is open");
        yield return New("assets.operation.scene-busy", "The scene is busy; try again");
        yield return New("assets.operation.root-unavailable", "The asset root is unavailable");
        yield return New("assets.operation.not-in-catalog", "'{0}' is not in the asset catalog");
        yield return New("assets.operation.invalid-target", "'{0}' is not a usable target");
        yield return New("assets.copy-path", "Copy path");
        yield return New("assets.reveal", "Show in Explorer");
        yield return New("assets.reveal.failed", "Could not reveal the asset: {0}");
        yield return New("assets.create-folder", "Create folder");
        yield return New("assets.create-folder.default", "New Folder");
        yield return New("assets.create-folder.name", "Folder name");
        yield return New("assets.create-folder.done", "Created folder {0}");
        yield return New("assets.create-folder.failed", "Could not create the folder");
        yield return New("assets.rename", "Rename");
        yield return New("assets.rename.name", "New asset name");
        yield return New("assets.rename.done", "Renamed to {0}");
        yield return New("assets.rename.failed", "Could not rename the asset: {0}");
        yield return New("assets.delete", "Delete");
        yield return New("assets.delete.done", "Deleted {0}");
        yield return New("assets.delete.failed", "Could not delete the asset: {0}");
        yield return New("assets.reimport", "Reimport");
        yield return New("assets.reimport.done", "Reimported {0}");
        yield return New("assets.reimport.failed", "Could not reimport the asset");
        yield return New("assets.more", "More asset actions");
        yield return New("assets.move.done", "Moved to {0}");
        yield return New("assets.empty", "No assets folder is available");
        yield return New("assets.empty.filter", "No assets match the search");
        yield return New("assets.empty.folder", "This folder has no assets");
        yield return New("assets.scanning", "Scanning assets...");
        yield return New("assets.scanning.progress", "Scanning assets: {0} / {1}");
        yield return New("assets.scan.done", "{0} assets indexed");
        yield return New("assets.scan.cancelled", "Asset scan cancelled");
        yield return New("assets.scan.failed", "Asset scan failed: {0}");
        yield return New("assets.refresh", "Refresh assets");
        yield return New("assets.refresh.tip", "Rescan the asset folder");
        yield return New("assets.search.watermark", "Search assets");
        yield return New("assets.zoom", "Zoom");
        yield return New("assets.sort", "Sort");
        yield return New("assets.sort.name", "Name");
        yield return New("assets.sort.kind", "Type");
        yield return New("assets.sort.size", "Size");
        yield return New("assets.kind.folder", "Folder");
        yield return New("assets.kind.image", "Image");
        yield return New("assets.kind.mesh", "Mesh");
        yield return New("assets.kind.scene", "Scene");
        yield return New("assets.kind.shader", "Shader");
        yield return New("assets.kind.audio", "Audio");
        yield return New("assets.kind.material", "Material");
        yield return New("assets.kind.script", "Script");
        yield return New("assets.kind.code", "Code");
        yield return New("assets.kind.wasm", "WASM Module");
        yield return New("assets.kind.prefab", "Prefab");
        yield return New("assets.kind.unknown", "Unknown");
        yield return New("assets.validator.kind.image", "an image");
        yield return New("assets.validator.kind.mesh", "a mesh");
        yield return New("assets.validator.kind.material", "a material");
        yield return New("assets.validator.kind.script", "a script");
        yield return New("assets.validator.kind.code", "source code");
        yield return New("assets.validator.kind.wasm", "a WASM module");
        yield return New("assets.validator.kind.scene", "a scene");
        yield return New("assets.validator.kind.prefab", "a prefab");
        yield return New("assets.validator.kind.audio", "an audio clip");
        yield return New("assets.validator.kind.shader", "a shader");
        yield return New("assets.validator.kind.folder", "a folder");
        yield return New("assets.validator.kind.unknown", "an unknown asset");
        yield return New("assets.missing-deps", "{0} missing dependencies");
        yield return New("assets.error.source-missing", "Source file '{0}' does not exist");
        yield return New("assets.error.unsupported", "The '{0}' extension has no importer in this build");
        yield return New("assets.error.no-extension", "Files without an extension are not importable");
        yield return New("assets.error.root-unavailable", "The asset root is unavailable");
        yield return New("assets.error.exists", "Asset '{0}' already exists");
        yield return New("assets.error.import-failed", "Import failed: {0}");
        yield return New("assets.error.move-failed", "Move failed: {0}");
        yield return New("assets.error.delete-failed", "Delete failed: {0}");
        yield return New("assets.error.create-folder-failed", "Create folder failed: {0}");
        yield return New("assets.error.path.empty", "Asset path is empty");
        yield return New("assets.error.path.rooted", "Asset path must stay relative to the asset root");
        yield return New("assets.error.path.traversal", "Asset path contains an invalid segment");
        yield return New("assets.error.path.hidden", "Asset path targets internal metadata");
        yield return New("assets.error.path.outside-root", "Asset path escapes the asset root");
        yield return New("assets.error.path.reparse", "Asset path crosses a symbolic link");
        yield return New("assets.error.path.invalid-segment", "Asset path contains an invalid character");
        yield return New("assets.error.prefab-save", "Prefab source could not be saved: {0}");
        yield return New("assets.delete.referenced", "This asset is still referenced by the scene or a prefab");
        yield return New("assets.preview.missing", "Missing");
        yield return New("assets.preview.missing-source", "The source file is missing");
        yield return New("assets.preview.no-provider", "No preview provider is registered for this asset type");
        yield return New("assets.preview.bytes", "{0} bytes");
        yield return New("assets.preview.dimensions-unavailable", "Dimensions unavailable");
        yield return New("assets.preview.image-size", "{0} x {1} px");
        yield return New("assets.preview.vertices", "{0} vertices");
        yield return New("assets.preview.faces", "{0} faces");
        yield return New("assets.preview.bounds", "bounds {0} .. {1}");
        yield return New("assets.preview.entities", "{0} entities");
        yield return New("assets.preview.dependencies", "{0} dependencies");
        yield return New("assets.preview.missing-deps", "{0} missing: {1}");
        yield return New("assets.preview.missing-count", "{0} missing");
        yield return New("assets.preview.nodes", "{0} nodes");
        yield return New("assets.preview.non-empty-lines", "{0} non-empty lines");
        yield return New("assets.preview.duration-unavailable", "Duration unavailable");
        yield return New("assets.preview.audio-meta", "{0} Hz · {1} ch · {2} bit");
        yield return New("assets.preview.seconds", "{0} s");
        yield return New("assets.preview.truncated", "Preview truncated");
        yield return New("assets.preview.read-failed", "Preview failed: {0}");
        yield return New("assets.automation.folder", "{0}, folder, depth {1}");
        yield return New("assets.automation.file", "{0}, file, depth {1}");
        yield return New("assets.folder.expand", "Expand {0}");
        yield return New("assets.folder.collapse", "Collapse {0}");

        yield return New("console.clear", "Clear");
        yield return New("console.collapse", "Collapse");
        yield return New("console.error-pause", "Error Pause");
        yield return New("console.clear-on-play", "Clear on Play");
        yield return New("console.transport.started", "Play mode started");
        yield return New("console.transport.paused", "Play mode paused");
        yield return New("console.transport.stopped", "Play mode stopped");
        yield return New("console.search.watermark", "Search console");
        yield return New("console.search.clear", "Clear search");
        yield return New("console.search.exclude.watermark", "Exclude (supports regex)");
        yield return New("console.regex", "Regex");
        yield return New("console.regex.tip", "Treat the search and exclude text as regular expressions");
        yield return New("console.context.watermark", "Context / object");
        yield return New("command.palette.title", "Commands");
        yield return New("shell.toolbar.command-palette", "Commands");
        yield return New("command.palette.watermark", "Type a command name");
        yield return New("command.palette.empty", "No matching commands");
        yield return New("command.palette.hint", "Enter to run, Esc to close");
        yield return New("command.palette.a11y.search", "Command search");
        yield return New("command.palette.a11y.list", "Matching commands");
        yield return New("command.palette.entry", "{0}  ({1})");
        yield return New("console.chip.info", "Info {0}");
        yield return New("console.chip.warning", "Warn {0}");
        yield return New("console.chip.error", "Error {0}");
        yield return New("console.detail", "Details");
        yield return New("console.detail.empty", "Select a log entry to inspect it");
        yield return New("console.chip.info.name", "Info");
        yield return New("console.chip.warning.name", "Warnings");
        yield return New("console.chip.error.name", "Errors");
        yield return New("console.empty", "No log entries");
        yield return New("console.empty.filter", "No matching log entries");
        yield return New("console.copy", "Copy");
        yield return New("console.copy.selected", "Copy this entry");
        yield return New("console.copy.visible", "Copy visible entries");
        yield return New("console.category.all", "All categories");
        yield return New("console.category.multiple", "{0} categories");
        yield return New("console.category.name", "Log category");
        yield return New("console.category.show-all", "Show all categories");
        yield return New("console.verbose", "Verbose");
        yield return New("console.verbose.tip", "Show native trace and debug lines");
        yield return New("console.hidden", "{0} hidden by filters");
        yield return New("console.hidden.tip", "Clear the filters that hide these rows");
        yield return New("console.clear-filters", "Clear filters");
        yield return New("console.jump.latest", "Jump to latest");
        yield return New("console.paused.reason.error", "Paused after an error");
        yield return New("console.paused.reason.scroll", "Reading older output");
        yield return New("console.engine.dropped", "{0} engine line(s) dropped by the ring buffer");
        yield return New("console.engine.faulted", "Engine log bridge faulted: {0}");
        yield return New("console.engine.recovered", "Engine log bridge recovered");
        yield return New("console.detail.copy", "Copy this entry");
        yield return New("console.open-source", "Open source");
        yield return New("console.detail.meta", "{0} · {1} · {2}");
        yield return New("console.repeat", "x{0}");
        yield return New("console.truncated", "Truncated");
        yield return New("console.truncated.tip",
            "A log field was truncated by the buffer limit");
        yield return New("console.auto-scroll", "Auto-scroll");
        yield return New("console.column.time", "Time");
        yield return New("console.column.category", "Category");
        yield return New("console.column.message", "Message");
        yield return New("console.column.resize", "Drag to resize this column");
        yield return New("console.frame", "frame {0}");
        yield return New("console.thread", "thread {0}");
        yield return New("console.source", "Log source");
        yield return New("console.source.tip", "Choose the local engine or a player log stream");
        yield return New("console.source.none", "No log source");
        yield return New("console.source.local", "Local engine");
        yield return New("console.source.local.ready", "Engine host connected");
        yield return New("console.source.local.unavailable", "Engine host unavailable");
        yield return New("console.source.connecting", "Connecting...");
        yield return New("console.source.connected", "Connected");
        yield return New("console.source.disconnected", "Disconnected");
        yield return New("console.source.faulted", "Log source failed: {0}");
        yield return New("console.source.unknown-error", "unknown error");
        yield return New("console.source.connect", "Connect");
        yield return New("console.source.disconnect", "Disconnect");
        yield return New("console.source.endpoint", "Player endpoint");
        yield return New("console.source.endpoint.watermark", "tcp://127.0.0.1:45123");
        yield return New("console.source.invalid-endpoint", "Invalid log endpoint: {0}");
        yield return New("console.source.failed", "Could not connect to player log: {0}");
        yield return New("console.source.switched", "Log source: {0}");
        yield return New("console.tail", "Tail");
        yield return New("console.tail.tip", "Follow the newest player log line");
        yield return New("console.paused.reason.user", "Paused");
        yield return New("console.save", "Save log");
        yield return New("console.save.tip", "Save the visible console entries to a text file");
        yield return New("console.save.title", "Save console log");
        yield return New("console.save.file-type", "Text files");
        yield return New("console.save.done", "Console log saved");
        yield return New("console.save.failed", "Console log save failed: {0}");

        yield return New("viewport.tool.select", "Select");
        yield return New("viewport.tool.move", "Move");
        yield return New("viewport.tool.rotate", "Rotate");
        yield return New("viewport.tool.scale", "Scale");
        yield return New("viewport.command.category", "Viewport");
        yield return New("viewport.command.toggle-projection", "Toggle Projection");
        yield return New("viewport.command.cycle-space", "Cycle Gizmo Space");
        yield return New("viewport.command.toggle-measure", "Toggle Ruler");
        yield return New("viewport.tool.select.tip", "Select (Q)");
        yield return New("viewport.tool.move.tip", "Move (W)");
        yield return New("viewport.tool.rotate.tip", "Rotate (E)");
        yield return New("viewport.tool.scale.tip", "Scale (R)");
        yield return New("viewport.measure.toggle", "Measure (M)");
        yield return New("viewport.measure.hint", "Click two surface points to measure");
        yield return New("viewport.measure.hint.angle", "Click three surface points to measure an angle");
        yield return New("viewport.measure.mode", "Measure mode");
        yield return New("viewport.measure.mode.distance", "Distance");
        yield return New("viewport.measure.mode.angle", "Angle");
        yield return New("viewport.measure.length", "{0:0.###}");
        yield return New("viewport.measure.delta", "X {0:0.###}  Y {1:0.###}  Z {2:0.###}");
        yield return New("viewport.measure.angle.value", "{0:0.##}\u00B0");
        yield return New("viewport.measure.no-hit", "Measurement needs a surface hit");
        yield return New("viewport.measure.clear", "Clear annotations");
        yield return New("viewport.measure.remove-last", "Remove last");
        yield return New("viewport.measure.annotations", "Annotations");
        yield return New("viewport.measure.remove", "Remove");
        yield return New("viewport.measure.annotation.distance", "Distance {0:0.###}");
        yield return New("viewport.measure.annotation.angle", "Angle {0:0.##}\u00B0");
        yield return New("viewport.tool.unavailable", "Engine host ABI v1.25 has no gizmo op: select-only mode");
        yield return New("viewport.space.world", "World");
        yield return New("viewport.space.local", "Local");
        yield return New("viewport.space.view", "View");
        yield return New("viewport.space.gimbal", "Gimbal");
        yield return New("viewport.space.normal", "Normal");
        yield return New("viewport.pivot.median", "Median");
        yield return New("viewport.pivot.active", "Active");
        yield return New("viewport.pivot.individual", "Individual");
        yield return New("viewport.pivot.bounds", "Bounding box center");
        yield return New("viewport.pivot.cursor", "3D Cursor");
        yield return New("viewport.cursor.title", "3D cursor");
        yield return New("viewport.cursor.reset", "Reset cursor to origin");
        yield return New("viewport.cursor.no-hit", "3D cursor needs a surface hit");
        yield return New("viewport.cursor.set",
            "3D cursor set to X {0:0.###}  Y {1:0.###}  Z {2:0.###}");
        yield return New("viewport.cursor.to-selected", "Cursor to Selected");
        yield return New("viewport.cursor.to-selected.requires-selection",
            "Select an entity to move the 3D cursor to it");
        yield return New("viewport.cursor.to-selected.done",
            "3D cursor moved to the selection center");
        yield return New("viewport.cursor.to-active", "Cursor to Active");
        yield return New("viewport.cursor.to-active.requires-selection",
            "Select an active entity to move the 3D cursor to its origin");
        yield return New("viewport.cursor.to-active.done",
            "3D cursor moved to the active entity origin");
        yield return New("viewport.cursor.to-median", "Cursor to Median of Origins");
        yield return New("viewport.cursor.to-median.requires-selection",
            "Select entities to move the 3D cursor to their median origin");
        yield return New("viewport.cursor.to-median.done",
            "3D cursor moved to the median of origins");
        yield return New("viewport.cursor.to-grid", "Cursor to Grid");
        yield return New("viewport.cursor.to-grid.done",
            "3D cursor snapped to the grid");
        yield return New("viewport.cursor.to-origin", "Cursor to World Origin");
        yield return New("viewport.cycle.pending", "Cycling selection...");
        yield return New("viewport.cycle.result", "Cycled selection ({0} candidates)");
        yield return New("viewport.local-view.toggle", "Local view (isolate selection)");
        yield return New("viewport.local-view.active", "Local view: {0} objects");
        yield return New("viewport.local-view.exit", "Local view off");
        yield return New("viewport.local-view.requires-selection",
            "Select at least one object for Local View");
        yield return New("viewport.local-view.unavailable",
            "Local view needs a live viewport");
        yield return New("viewport.tag-filter.title", "Tag filter");
        yield return New("viewport.tag-filter.all", "All tags");
        yield return New("viewport.tag-filter.active", "Showing tag {0}");
        yield return New("viewport.tag-filter.clear", "Tag filter off");
        yield return New("viewport.pivot.title", "Transform pivot");
        yield return New("viewport.transform.hint",
            "Drag: Shift fine, Ctrl fast, X/Y/Z axis, type a value then Enter");
        yield return New("viewport.space.tip",
            "Gizmo orientation: World, Local, View, Gimbal, Normal (Scale stays local)");
        yield return New("viewport.snap.enable", "Enable snapping");
        yield return New("viewport.snap.translation", "Translation step");
        yield return New("viewport.snap.rotation", "Rotation step (deg)");
        yield return New("viewport.snap.scale", "Scale step");
        yield return New("viewport.snap.mode", "Snap mode");
        yield return New("viewport.snap.mode.absolute", "Absolute");
        yield return New("viewport.snap.mode.incremental", "Incremental");
        yield return New("viewport.snap.mode.surface", "Surface");
        yield return New("viewport.snap.mode.vertex", "Vertex");
        yield return New("viewport.snap.mode.edge", "Edge");
        yield return New("viewport.snap.mode.face", "Face center");
        yield return New("viewport.snap.step", "Snap {0}");
        yield return New("viewport.snap.tip", "Snap settings");
        yield return New("viewport.proportional.enable", "Proportional editing (O)");
        yield return New("viewport.proportional.radius", "Falloff radius");
        yield return New("viewport.proportional.falloff", "Falloff curve");
        yield return New("viewport.proportional.label", "Prop {0:0.##}");
        yield return New("viewport.falloff.constant", "Constant");
        yield return New("viewport.falloff.linear", "Linear");
        yield return New("viewport.falloff.smooth", "Smooth");
        yield return New("viewport.falloff.sharp", "Sharp");
        yield return New("viewport.falloff.sphere", "Sphere");
        yield return New("viewport.falloff.root", "Root");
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
        yield return New("viewport.axis.tripod.hint",
            "Click an axis to snap the view; drag to orbit; Shift+drag to roll");
        yield return New("viewport.cube", "View cube");
        yield return New("viewport.cube.hint",
            "Click a face to snap the view; drag to orbit; Shift+drag to roll");
        yield return New("viewport.grid.toggle", "Show grid");
        yield return New("viewport.grid.plane", "Grid plane");
        yield return New("viewport.grid.cell-size", "Grid cell size");
        yield return New("viewport.grid.opacity", "Grid opacity");
        yield return New("viewport.overlay.origin", "Origin axes");
        yield return New("viewport.overlay.bounds", "Selection bounds");
        yield return New("viewport.overlay.colliders", "Collider outlines");
        yield return New("viewport.overlay.cameras", "Camera frustums");
        yield return New("viewport.overlay.lights", "Light icons");
        yield return New("viewport.overlay.selection", "Selection outline");
        yield return New("viewport.overlay.empty", "Empty objects");
        yield return New("viewport.overlay.normals", "Show normals");
        yield return New("viewport.overlay.tangents", "Show tangents");
        yield return New("viewport.overlay.uv-seams", "Show UV seams");
        yield return New("viewport.overlay.bones", "Skeleton bones");
        yield return New("viewport.overlay.weights", "Vertex weights");
        yield return New("viewport.overlay.probes", "Light probes");
        yield return New("viewport.overlay.navmesh", "NavMesh");
        yield return New("viewport.navmesh.bake", "Bake NavMesh");
        yield return New("viewport.navmesh.baked", "NavMesh baked ({0} walkable cells)");
        yield return New("viewport.navmesh.bake-failed", "NavMesh bake failed");
        yield return New("viewport.navmesh.not-baked", "NavMesh: not baked");
        yield return New("viewport.navmesh.cell", "NavMesh cell size");
        yield return New("viewport.navmesh.radius", "NavMesh agent radius");
        yield return New("viewport.navmesh.height", "NavMesh agent height");
        yield return New("viewport.navmesh.stale", "NavMesh: stale (rebake)");
        yield return New("viewport.navmesh.path-found", "NavMesh path ({0} waypoints)");
        yield return New("viewport.navmesh.path-failed", "No navmesh path found");
        yield return New("viewport.context.find-path-cursor", "Find Path to 3D Cursor");
        yield return New("viewport.weights.bone", "Weight bone");
        yield return New("viewport.weights.all-bones", "All bones (max influence)");
        yield return New("viewport.weights.selected", "Weights: {0}");
        yield return New("viewport.overlay.relationships", "Relationship lines");
        yield return New("viewport.overlay.opacity", "Overlay opacity");
        yield return New("viewport.ssao.toggle", "Screen-space AO");
        yield return New("viewport.ssao.strength", "AO strength");
        yield return New("viewport.lighting.ibl.toggle", "Image-based lighting");
        yield return New("viewport.lighting.ibl.active", "IBL: Active");
        yield return New("viewport.lighting.ibl.unavailable", "IBL: Unavailable");
        yield return New("viewport.lighting.ibl.disabled", "IBL: Off");
        yield return New("viewport.lighting.shadow.toggle", "Shadows");
        yield return New("viewport.lighting.shadow.casting", "Shadows: Casting");
        yield return New("viewport.lighting.shadow.unavailable", "Shadows: Unavailable");
        yield return New("viewport.lighting.shadow.disabled", "Shadows: Off");
        yield return New("viewport.vertexinspect.toggle", "Inspect vertices");
        yield return New("viewport.vertexinspect.selected",
            "Vertex {0}: ({1:0.###}, {2:0.###}, {3:0.###}) N=({4:0.###}, {5:0.###}, {6:0.###}) UV=({7:0.###}, {8:0.###})");
        yield return New("viewport.vertexinspect.none", "No vertex within reach");
        yield return New("viewport.vertexinspect.unavailable", "Vertex data unavailable for this mesh");
        yield return New("viewport.meshedit.toggle", "Mesh edit");
        yield return New("viewport.meshedit.vertex", "Vertex");
        yield return New("viewport.meshedit.edge", "Edge");
        yield return New("viewport.meshedit.face", "Face");
        yield return New("viewport.meshedit.move", "Move selection");
        yield return New("viewport.meshedit.unavailable", "Mesh data unavailable for editing");
        yield return New("viewport.meshedit.notriangles", "No triangle data for edge/face picking");
        yield return New("viewport.meshedit.none", "No mesh element under cursor");
        yield return New("viewport.meshedit.selected-vertex", "{0} vertices selected");
        yield return New("viewport.meshedit.selected-edge", "{0} edges selected");
        yield return New("viewport.meshedit.selected-face", "{0} faces selected");
        yield return New("viewport.meshedit.moved", "Moved {0} vertices");
        yield return New("viewport.meshedit.move-failed", "Vertex move failed");
        yield return New("viewport.meshedit.delete", "Delete selection");
        yield return New("viewport.meshedit.extrude", "Extrude faces");
        yield return New("viewport.meshedit.deleted-faces", "{0} faces deleted");
        yield return New("viewport.meshedit.deleted-vertices", "{0} vertices deleted");
        yield return New("viewport.meshedit.extruded", "{0} faces extruded");
        yield return New("viewport.meshedit.topology-failed", "Topology edit failed");
        yield return New("viewport.meshedit.extrude-face-only", "Extrude needs face mode");
        yield return New("viewport.meshedit.save", "Save mesh edits");
        yield return New("viewport.meshedit.saved", "Mesh edits saved");
        yield return New("viewport.meshedit.save-failed", "Mesh save failed");
        yield return New("viewport.meshedit.undo", "Undo edit");
        yield return New("viewport.meshedit.redo", "Redo edit");
        yield return New("viewport.meshedit.undone", "Edit undone");
        yield return New("viewport.meshedit.redone", "Edit redone");
        yield return New("viewport.meshedit.undo-failed", "Mesh undo/redo failed");
        yield return New("viewport.meshedit.split", "Split {0} edges");
        yield return New("viewport.meshedit.split-edge-only", "Split needs edge mode");
        yield return New("viewport.meshedit.grow", "Grow selection");
        yield return New("viewport.meshedit.linked", "Select linked");
        yield return New("viewport.meshedit.loop", "Select edge loop");
        yield return New("viewport.meshedit.loopcut", "Loop cut");
        yield return New("viewport.meshedit.loose", "Delete loose vertices");
        yield return New("viewport.meshedit.no-loose", "No loose vertices");
        yield return New("viewport.animscrub.toggle", "Scrub animation");
        yield return New("viewport.animtransport.play", "Play animation");
        yield return New("viewport.animtransport.loop", "Loop animation");
        yield return New("viewport.animtransport.restart", "Restart animation");
        yield return New("viewport.animclip.label", "Animation clip");
        yield return New("viewport.animtransport.speed", "Playback speed");
        yield return New("viewport.animscrub.separator", " / ");
        yield return New("viewport.screenshot.title", "Save viewport PNG");
        yield return New("viewport.screenshot.saved", "Saved {0}");
        yield return New("viewport.screenshot.failed", "Screenshot failed");
        yield return New("viewport.screenshot.noframe", "No frame to save yet");
        yield return New("viewport.rendered.exposure", "Rendered exposure");
        yield return New("viewport.ibl.source", "Environment HDR path");
        yield return New("viewport.ibl.apply", "Apply Environment");
        yield return New("viewport.ibl.browse", "Browse...");
        yield return New("viewport.overlay.tint", "Overlay tint");
        yield return New("viewport.overlay.tint.neutral", "Neutral");
        yield return New("viewport.overlay.tint.warm", "Warm");
        yield return New("viewport.overlay.tint.cool", "Cool");
        yield return New("viewport.overlay.tint.green", "Green");
        yield return New("viewport.overlay.marker-scale", "Marker size");
        yield return New("viewport.overlay.line-width", "Overlay line width");
        yield return New("viewport.normal.source", "Normal source");
        yield return New("viewport.selection.shape", "Selection shape");
        yield return New("viewport.selection.through", "Select through");
        yield return New("viewport.selection.enclose", "Enclose selection");
        yield return New("viewport.camera.options", "Camera");
        yield return New("viewport.camera.options.tip", "Camera settings");
        yield return New("viewport.camera.fov", "Field of view");
        yield return New("viewport.camera.ortho", "Orthographic");
        yield return New("viewport.camera.ortho-size", "Orthographic size");
        yield return New("viewport.camera.auto-perspective", "Auto perspective");
        yield return New("viewport.camera.turntable", "Turntable orbit");
        yield return New("viewport.camera.turntable.hint",
            "On: orbit around world up. Off: trackball around the current view axes");
        yield return New("viewport.camera.near", "Near clip");
        yield return New("viewport.camera.far", "Far clip");
        yield return New("viewport.camera.roll", "Roll (deg)");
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
        yield return New("viewport.axis.preview-opposite", "Opposite axis view: {0}");
        yield return New("viewport.roll.preview", "Roll: {0}");
        yield return New("viewport.overflow", "More");
        yield return New("viewport.overflow.tip", "More viewport options");
        yield return New("viewport.capability.unavailable", "Not exposed by ABI v1.25");
        yield return New("viewport.source.live", "Engine - {0}");
        yield return New("viewport.source.offline", "Offline");
        yield return New("viewport.stats.draw-calls", "DrawCalls -");
        yield return New("viewport.stats.triangles", "Triangles -");
        yield return New("viewport.stats.vertices", "Vertices -");
        yield return New("viewport.stats.scene-counts", "Scene objects and selected nodes");
        yield return New("viewport.stats.frame-id", "frame -");
        yield return New("viewport.stats.frame-readout", "frame {0} {1}");
        yield return New("viewport.readback.async", "async");
        yield return New("viewport.readback.sync", "sync");
        yield return New("viewport.readback.shared", "shared GPU");
        yield return New("viewport.game-view.frame-readout", "view {0} {1}");
        yield return New("viewport.game-view.camera", "Camera: {0}");
        yield return New("viewport.game-view.camera-fallback", "No scene camera - editor view");
        yield return New("viewport.context.focus", "Focus Selected");
        yield return New("viewport.context.bake-light-probe", "Bake Light Probe");
        yield return New("viewport.lightprobe.baked", "Light probe baked");
        yield return New("viewport.lightprobe.bake-failed", "Light probe bake failed");
        yield return New("viewport.context.duplicate", "Duplicate");
        yield return New("viewport.context.rename", "Rename");
        yield return New("viewport.rename.title", "Rename Entity");
        yield return New("viewport.context.copy", "Copy");
        yield return New("viewport.context.paste", "Paste");
        yield return New("viewport.context.create-child", "Create Empty Child");
        yield return New("viewport.context.delete", "Delete");
        yield return New("viewport.context.create-entity", "Create Entity");
        yield return New("viewport.context.create-entity-here", "Create Entity Here");
        yield return New("viewport.context.create-entity-cursor", "Create Entity at 3D Cursor");
        yield return New("viewport.context.set-cursor", "Set 3D Cursor Here");
        yield return New("viewport.place.cursor-fallback",
            "No surface under the cursor - placed at the 3D cursor");
        yield return New("viewport.drop.material-needs-mesh",
            "Drop the Material on a Mesh entity");
        yield return New("viewport.drop.material-assigned",
            "Assigned {0} to {1}");
        yield return New("viewport.context.frame-all", "Frame All");
        yield return New("viewport.context.camera-view", "Align View to Camera");
        yield return New("viewport.context.align", "Align");
        yield return New("viewport.command.isolate", "Isolate Selection");
        yield return New("viewport.command.select-similar", "Select Similar");
        yield return New("viewport.command.select-all", "Select All");
        yield return New("viewport.command.invert-selection", "Invert Selection");
        yield return New("viewport.command.select-none", "Deselect All");
        yield return New("viewport.command.camera-view", "Camera View");
        yield return New("viewport.command.quad-view", "Toggle Quad View");
        yield return New("viewport.command.cycle-shading", "Cycle Shading");
        yield return New("viewport.shading.tip", "Cycle shading (Shift+Z)");
        yield return New("viewport.shading.current", "Shading: {0}");
        yield return New("viewport.camera-view.tip",
            "Toggle camera view (Ctrl+NumPad0)");
        yield return New("viewport.hints.numpad",
            "NumPad: 1/3/7 view · Ctrl opposite · 2/4/6/8 orbit · 5 projection · 0 frame · Ctrl+0 camera · / local view");
        yield return New("viewport.hints.toggle", "Navigation hints");
        yield return New("viewport.select-similar.requires-selection",
            "Select an entity to match similar entities");
        yield return New("viewport.align.x-min", "Min X");
        yield return New("viewport.align.x-center", "Center X");
        yield return New("viewport.align.x-max", "Max X");
        yield return New("viewport.align.y-min", "Min Y");
        yield return New("viewport.align.y-center", "Center Y");
        yield return New("viewport.align.y-max", "Max Y");
        yield return New("viewport.align.z-min", "Min Z");
        yield return New("viewport.align.z-center", "Center Z");
        yield return New("viewport.align.z-max", "Max Z");
        yield return New("viewport.align.requires-two",
            "Select at least two entities to align");
        yield return New("viewport.align.requires-active",
            "Select an active entity within the selection");
        yield return New("viewport.align.unchanged", "Selection is already aligned");
        yield return New("viewport.context.align-active", "Align to Active");
        yield return New("viewport.align-active.x-min", "Min X (active)");
        yield return New("viewport.align-active.x-center", "Center X (active)");
        yield return New("viewport.align-active.x-max", "Max X (active)");
        yield return New("viewport.align-active.y-min", "Min Y (active)");
        yield return New("viewport.align-active.y-center", "Center Y (active)");
        yield return New("viewport.align-active.y-max", "Max Y (active)");
        yield return New("viewport.align-active.z-min", "Min Z (active)");
        yield return New("viewport.align-active.z-center", "Center Z (active)");
        yield return New("viewport.align-active.z-max", "Max Z (active)");
        yield return New("viewport.align-active.rotation",
            "Align Rotation to Active");
        yield return New("viewport.align.rotation-unchanged",
            "Rotation is already aligned");
        yield return New("viewport.context.align-cursor",
            "Selection to 3D Cursor");
        yield return New("viewport.align.cursor", "Selection to 3D Cursor");
        yield return New("viewport.align.cursor.requires-selection",
            "Select an entity to move to the 3D cursor");
        yield return New("viewport.align.cursor.unchanged",
            "Selection is already at the 3D cursor");
        yield return New("viewport.context.distribute", "Distribute");
        yield return New("viewport.distribute.x-centers", "Distribute X (centers)");
        yield return New("viewport.distribute.x-gaps", "Distribute X (gaps)");
        yield return New("viewport.distribute.y-centers", "Distribute Y (centers)");
        yield return New("viewport.distribute.y-gaps", "Distribute Y (gaps)");
        yield return New("viewport.distribute.z-centers", "Distribute Z (centers)");
        yield return New("viewport.distribute.z-gaps", "Distribute Z (gaps)");
        yield return New("viewport.distribute.requires-three",
            "Select at least three entities to distribute");
        yield return New("viewport.distribute.unchanged",
            "Selection is already distributed");
        yield return New("viewport.camera-view.none",
            "Select a Camera to align the view");
        yield return New("viewport.camera-view.done", "View aligned to {0}");
        yield return New("viewport.camera-view.exit", "Camera view off");
        yield return New("viewport.bookmark.title", "Camera bookmarks");
        yield return New("viewport.bookmark.name", "View {0}");
        yield return New("viewport.bookmark.save", "Save");
        yield return New("viewport.bookmark.apply", "Apply");
        yield return New("viewport.bookmark.delete", "Delete");
        yield return New("viewport.bookmark.applied", "Applied bookmark {0}");
        yield return New("viewport.bookmark.none", "No camera bookmark selected");
        yield return New("viewport.smooth-view.toggle", "Smooth view transitions");
        yield return New("viewport.layout.mode", "Viewport layout");
        yield return New("viewport.layout.single", "Single view");
        yield return New("viewport.layout.quad", "Quad view");
        yield return New("viewport.layout.columns", "Two columns");
        yield return New("viewport.layout.rows", "Two rows");
        yield return New("viewport.layout.active", "Active pane");
        yield return New("viewport.layout.split-x", "Vertical split");
        yield return New("viewport.layout.split-y", "Horizontal split");
        yield return New("viewport.game-debug.title", "Game debug");
        yield return New("viewport.game-debug.tip", "Game debug menu (F3)");
        yield return New("viewport.game-debug.transport", "Runtime transport");
        yield return New("viewport.game-debug.state", "State");
        yield return New("viewport.game-debug.pause", "Pause");
        yield return New("viewport.game-debug.resume", "Resume");
        yield return New("viewport.game-debug.step", "Step");
        yield return New("viewport.game-debug.stop", "Stop");
        yield return New("viewport.game-debug.stats", "Runtime stats");
        yield return New("viewport.game-debug.hint", "Overlays and render mode apply to the runtime view.");
        yield return New("viewport.game-debug.close", "Close");
        yield return New("viewport.placeholder.title", "VIEWPORT");
        yield return New("viewport.placeholder.detail", "No graphics host attached");
        yield return New("viewport.state.offline", "Offline");
        yield return New("viewport.offline.status", "Viewport · no graphics host");
        yield return New("viewport.readout.empty-dip", "0 × 0 DIP");
        yield return New("viewport.readout.empty-pixels", "0 × 0 px @ 1.00");
        yield return New("viewport.readout.separator", "·");
        yield return New("viewport.readout.counts", "{0} objects · {1} selected");

        yield return New("inspector.no-selection", "No selection");
        yield return New("inspector.no-project", "No project");
        yield return New("inspector.empty", "Select an entity to inspect its components.");
        yield return New("inspector.search.watermark", "Search properties");
        yield return New("inspector.text-watermark", "value");
        yield return New("inspector.entity.name", "Entity name");
        yield return New("inspector.entity.tag", "Tag");
        yield return New("inspector.entity.layer", "Layer");
        yield return New("inspector.entity.active-self", "Active Self");
        yield return New("inspector.rename.done", "Entity renamed");
        yield return New("inspector.lock.selection.enable", "Lock selection");
        yield return New("inspector.lock.selection.release", "Unlock selection");
        yield return New("inspector.lock.selection.active", "Inspector is pinned to the locked selection");
        yield return New("inspector.lock.selection.done", "Selection locked");
        yield return New("inspector.collider.half-extents", "Half Extents");
        yield return New("inspector.asset.none", "No asset");
        yield return New("inspector.asset.missing", "Missing asset");
        yield return New("inspector.asset.locate", "Locate asset");
        yield return New("inspector.asset.browse", "Browse assets");
        yield return New("inspector.asset.pick", "Choose an asset in the Assets panel");
        yield return New("inspector.asset.assigned", "Assigned {0}");
        yield return New("inspector.color.title", "Color");
        yield return New("inspector.color.hex", "Hex");
        yield return New("inspector.color.apply", "Apply");
        yield return New("inspector.color.cancel", "Cancel");
        yield return New("inspector.bitmask.title", "Layers");
        yield return New("inspector.bitmask.tip", "Edit the 16-bit layer mask");
        yield return New("inspector.bitmask.all", "All");
        yield return New("inspector.bitmask.none", "None");
        yield return New("inspector.bitmask.apply", "Apply");
        yield return New("inspector.bitmask.cancel", "Cancel");
        yield return New("inspector.component.menu", "Component actions");
        yield return New("inspector.component.a11y.collapse-all", "Collapse all components");
        yield return New("inspector.component.a11y.expand-all", "Expand all components");
        yield return New("inspector.component.copy", "Copy");
        yield return New("inspector.component.paste", "Paste");
        yield return New("inspector.component.copied", "{0} copied");
        yield return New("inspector.component.pasted", "{0} pasted");
        yield return New("inspector.component.paste.empty", "Nothing to paste for this component");
        yield return New("inspector.add-component.search", "Search components");
        yield return New("inspector.entity.active-self.tip", "Enable or disable this entity without changing component visibility.");
        yield return New("editor.error.title", "Editor error");
        yield return New("editor.error.detail", "{0}");
        yield return New("editor.error.dismiss", "Dismiss");
        yield return New("project.load.failed", "Project load failed: {0}. An offline sample was loaded; the project was not modified.");
        yield return New("hub.title", "Nova Project Hub");
        yield return New("hub.heading", "Projects");
        yield return New("hub.subtitle", "Open an existing project or create a new one from a template.");
        yield return New("hub.recent", "Recent projects");
        yield return New("hub.empty", "No recent projects yet.");
        yield return New("hub.open", "Open Existing Project...");
        yield return New("hub.create", "Create Project");
        yield return New("hub.browse", "Choose Folder...");
        yield return New("hub.remove", "Remove from list");
        yield return New("hub.location", "Project folder");
        yield return New("hub.name", "Project name");
        yield return New("hub.template", "Template");
        yield return New("hub.modified", "Modified {0:yyyy-MM-dd HH:mm}");
        yield return New("hub.invalid", "Unavailable: {0}");
        yield return New("hub.no-preview", "No preview");
        yield return New("hub.error.folder", "Choose a valid project folder.");
        yield return New("hub.error.parent", "Choose a parent folder for the new project.");
        yield return New("hub.error.name", "Enter a project name.");
        yield return New("hub.error.create", "Project creation failed: {0}");
        yield return New("hub.error.unknown", "unknown error");
        yield return New("hub.template.empty.name", "Empty");
        yield return New("hub.template.empty.description", "Start with an empty scene.");
        yield return New("hub.template.sprite.name", "2D Sprite");
        yield return New("hub.template.sprite.description", "A player entity with a generated sprite texture.");
        yield return New("hub.template.scene3d.name", "3D Scene");
        yield return New("hub.template.scene3d.description", "Camera, light, floor collider and a dynamic body.");
        yield return New("hub.template.script.name", "Script Demo");
        yield return New("hub.template.script.description", "A Lua OnCreate/OnUpdate starter script on a Director entity.");
        yield return New("sprite.asset.empty", "Assign sprite rejected: the asset path is empty.");
        yield return New("sprite.asset.project-relative", "Assign sprite rejected: the asset path must be project-relative.");
        yield return New("sprite.asset.invalid-segment", "Assign sprite rejected: the asset path contains an invalid segment.");
        yield return New("sprite.asset.invalid", "Assign sprite rejected: the asset path is invalid.");
        yield return New("unsaved.title", "Unsaved scene changes");
        yield return New("unsaved.message", "Save the current scene before continuing?");
        yield return New("unsaved.save", "Save");
        yield return New("unsaved.discard", "Discard");
        yield return New("unsaved.cancel", "Cancel");
        yield return New("inspector.component.reset", "Reset component");
        yield return New("inspector.component.reset.tip", "Reset to defaults (undoable)");
        yield return New("inspector.component.reset.done", "{0} reset");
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
        yield return New("prefab.apply.disabled", "Apply is unavailable for this selection");
        yield return New("prefab.revert.disabled", "Revert is unavailable for this selection");
        yield return New("prefab.unpack.disabled", "Unpack is unavailable for this selection");
        yield return New("prefab.apply.done", "Prefab overrides applied");
        yield return New("prefab.revert.done", "Prefab instance reverted");
        yield return New("prefab.unpack.done", "Prefab instance unpacked");
        yield return New("prefab.conflicts.count", "{0} stale instance(s)");
        yield return New("prefab.conflicts.next", "Select next stale instance");
        yield return New("prefab.conflicts.revert-all", "Revert all stale instances");
        yield return New("prefab.conflicts.none", "No stale prefab instances");
        yield return New("prefab.conflicts.reverted", "{0} stale instance(s) reverted");
        yield return New("inspector.transform.position", "Position");
        yield return New("inspector.transform.rotation", "Rotation");
        yield return New("inspector.transform.scale", "Scale");
        yield return New("inspector.range.tip", "range {0} .. {1}");
        yield return New("inspector.selection.multiple", "{0} selected");
        yield return New("inspector.selection.multiple.hint",
            "The Inspector shows and edits the primary entity only.");
        yield return New("inspector.add-component.root", "The scene root cannot have components");
        yield return New("inspector.native-components", "Native-only components: {0}");
        yield return New("inspector.native-components.hint",
            "Preserved by the scene bridge; read-only in this Inspector.");
        yield return New("inspector.prop.position-x", "Position X");
        yield return New("inspector.prop.position-y", "Position Y");
        yield return New("inspector.prop.position-z", "Position Z");
        yield return New("inspector.prop.rotation-x", "Rotation X");
        yield return New("inspector.prop.rotation-y", "Rotation Y");
        yield return New("inspector.prop.rotation-z", "Rotation Z");
        yield return New("inspector.prop.scale-x", "Scale X");
        yield return New("inspector.prop.scale-y", "Scale Y");
        yield return New("inspector.prop.scale-z", "Scale Z");
        yield return New("inspector.prop.visible", "Visible");
        yield return New("inspector.prop.asset", "Asset");
        yield return New("inspector.prop.layer", "Layer");
        yield return New("inspector.prop.enabled", "Enabled");
        yield return New("inspector.prop.zoom", "Zoom");
        yield return New("inspector.prop.viewport", "Viewport");
        yield return New("inspector.prop.bounds", "Bounds");
        yield return New("inspector.prop.fov", "Field of view");
        yield return New("inspector.prop.near", "Near clip");
        yield return New("inspector.prop.far", "Far clip");
        yield return New("inspector.prop.type", "Type");
        yield return New("inspector.prop.color", "Color");
        yield return New("inspector.prop.intensity", "Intensity");
        yield return New("inspector.prop.radius", "Radius");
        yield return New("inspector.prop.script", "Script");
        yield return New("inspector.prop.mesh-asset", "Mesh asset");
        yield return New("inspector.prop.mesh-material", "Material override");
        yield return New("inspector.prop.mesh", "Mesh");
        yield return New("inspector.prop.roughness", "Roughness");
        yield return New("inspector.prop.metallic", "Metallic");
        yield return New("inspector.prop.shape", "Shape");
        yield return New("inspector.prop.half-x", "Half X");
        yield return New("inspector.prop.half-y", "Half Y");
        yield return New("inspector.prop.half-z", "Half Z");
        yield return New("inspector.prop.capsule-height", "Capsule Height");
        yield return New("inspector.prop.is-sensor", "Is sensor");
        yield return New("inspector.prop.category", "Category");
        yield return New("inspector.prop.mask", "Mask");
        yield return New("inspector.prop.motion-type", "Motion type");
        yield return New("inspector.prop.linear-damping", "Linear damping");
        yield return New("inspector.prop.angular-damping", "Angular damping");
        yield return New("component.name.transform", "Transform");
        yield return New("component.name.sprite-renderer", "Sprite Renderer");
        yield return New("component.name.script", "Script");
        yield return New("component.name.camera", "Camera");
        yield return New("component.name.light", "Light");
        yield return New("component.name.lightprobe", "Light Probe");
        yield return New("component.name.mesh", "Mesh");
        yield return New("component.name.mesh-renderer", "Mesh Renderer");
        yield return New("component.name.collider", "Collider");
        yield return New("component.name.rigidbody", "RigidBody");
        yield return New("component.name.physics3d", "Physics 3D");
        yield return New("component.category.core", "Core");
        yield return New("component.category.rendering", "Rendering");
        yield return New("component.category.camera", "Camera");
        yield return New("component.category.physics", "Physics");
        yield return New("component.category.audio", "Audio");
        yield return New("component.category.animation", "Animation");
        yield return New("component.category.gameplay", "Gameplay");
        yield return New("component.category.ui", "UI");
        yield return New("component.reason.transform", "Every entity owns exactly one Transform");
        yield return New("component.reason.mesh-renderer",
            "Mesh Renderer is a legacy alias; add the Mesh component instead");
        yield return New("component.reason.physics3d",
            "Physics3D is a world/body system, not an attachable editor component");

        // Inspector commit/accessibility copy. Kept in the catalog so the stale-row
        // guard and the inline error row stay localized and stable across rebuilds.
        yield return New("inspector.error.stale-row",
            "The selection changed before this edit was applied. The value was not changed.");
        yield return New("inspector.lock.title", "Read-only");
        yield return New("inspector.lock.banner", "Editing is unavailable while {0}");
        yield return New("inspector.component.a11y.expand", "Expand {0}");
        yield return New("inspector.component.a11y.collapse", "Collapse {0}");
        yield return New("inspector.component.a11y.reset", "Reset {0}");
        yield return New("inspector.component.a11y.remove", "Remove {0}");
        yield return New("inspector.component.a11y.copy", "Copy {0}");
        yield return New("inspector.component.a11y.paste", "Paste {0}");

        // Shared Inspector validation copy. EditorWorkspace, the asset validator
        // and the property schema all use these keys so a rejected edit reports
        // the same localized reason regardless of which writer produced it.
        yield return New("inspector.asset.required", "'{0}' requires a value.");
        yield return New("inspector.asset.empty", "'{0}' requires a non-empty asset path.");
        yield return New("inspector.asset.project-relative", "'{0}' must be a project-relative path.");
        yield return New("inspector.asset.too-long", "'{0}' is limited to {1} characters.");
        yield return New("inspector.asset.invalid-segment", "'{0}' contains an invalid asset path segment.");
        yield return New("inspector.asset.kind", "'{0}' expects a {1} file.");
        yield return New("inspector.asset.unsupported-key", "asset path key '{0}' is not supported.");
        yield return New("inspector.asset.kind-mismatch",
            "asset '{0}' is {1}, but '{2}' expects {3}.");
        yield return New("inspector.color.invalid", "'{0}' expects #RRGGBB or #RRGGBBAA.");
        yield return New("inspector.number.integer", "'{0}' expects a whole number.");
        yield return New("inspector.number.expected", "'{0}' expects a number.");
        yield return New("inspector.number.finite", "'{0}' must be finite.");
        yield return New("inspector.text.required", "'{0}' requires a value.");
        yield return New("inspector.text.max-length", "'{0}' is limited to {1} characters.");
        yield return New("inspector.boolean.expected", "'{0}' expects true/false.");
        yield return New("inspector.choice.invalid", "'{0}' must be one of: {1}.");
        yield return New("inspector.viewport.invalid",
            "'{0}' expects \"x y width height\" with positive width and height.");
        yield return New("inspector.bounds.invalid",
            "'{0}' expects \"x0 y0 x1 y1\" with x1 >= x0 and y1 >= y0, or an empty value.");
        yield return New("inspector.edit.stale",
            "edit rejected: the inspected document or node is stale");
        yield return New("inspector.layer.custom", "Custom ({0})");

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

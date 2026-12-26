namespace Nova.UI;

/// <summary>
/// A command that can be applied, reverted, and re-applied. Commands own the
/// mutation; controls never write model objects directly.
/// </summary>
public interface IUndoableCommand
{
    UiId Id { get; }
    string Label { get; }

    /// <summary>
    /// Workspace/document token used by <see cref="ICommandHistory"/> to reject
    /// commands from another context. Empty means "unbound" (tests/legacy).
    /// </summary>
    Guid ContextId => Guid.Empty;

    /// <summary>
    /// Optional attribution tag (for example "agent:copilot"). Empty means a
    /// human/legacy command. Agent tags are created via
    /// <see cref="AgentActorTags.Create"/>.
    /// </summary>
    string ActorTag => string.Empty;

    bool CanExecute();

    /// <summary>
    /// Whether the current model state still allows reverting this command.
    /// This is not the same as <see cref="CanExecute"/> for add/delete commands.
    /// </summary>
    bool CanUndo() => true;

    void Execute();
    void Undo();
}

public interface ICommandHistory
{
    bool CanUndo { get; }
    bool CanRedo { get; }
    int UndoCount { get; }
    int RedoCount { get; }

    event EventHandler? Changed;
    event EventHandler<UndoableCommandEventArgs>? Executed;
    event EventHandler<UndoableCommandEventArgs>? Undone;
    event EventHandler<UndoableCommandEventArgs>? Redone;

    /// <summary>Executes and, on success, records the command. A throwing command is not recorded.</summary>
    void Execute(IUndoableCommand command);

    void Undo();
    void Redo();
    void Clear();

    /// <summary>Clears the stacks and binds the history to a new session context.</summary>
    void Reset(Guid contextId);
}

public sealed class UndoableCommandEventArgs : EventArgs
{
    public UndoableCommandEventArgs(IUndoableCommand command)
        => Command = command ?? throw new ArgumentNullException(nameof(command));

    public IUndoableCommand Command { get; }
}

/// <summary>Stable helper for agent actor tags in the form "agent:&lt;id&gt;".</summary>
public static class AgentActorTags
{
    public const string Prefix = "agent:";

    public static string Create(string agentId)
    {
        if (string.IsNullOrWhiteSpace(agentId))
            throw new ArgumentException("Agent id is required.", nameof(agentId));
        var trimmed = agentId.Trim();
        if (trimmed.StartsWith(Prefix, StringComparison.Ordinal))
            trimmed = trimmed[Prefix.Length..];
        if (trimmed.Length == 0)
            throw new ArgumentException("Agent id is required.", nameof(agentId));
        foreach (var ch in trimmed)
        {
            if (char.IsWhiteSpace(ch) || char.IsControl(ch) || ch == ':')
                throw new ArgumentException(
                    "Agent id cannot contain control, whitespace or ':' characters.",
                    nameof(agentId));
        }
        return Prefix + trimmed;
    }

    public static bool IsAgent(string? actorTag)
    {
        if (string.IsNullOrWhiteSpace(actorTag)) return false;
        if (!actorTag.StartsWith(Prefix, StringComparison.Ordinal)) return false;
        var id = actorTag[Prefix.Length..];
        if (id.Length == 0) return false;
        foreach (var ch in id)
        {
            if (char.IsWhiteSpace(ch) || char.IsControl(ch) || ch == ':')
                return false;
        }
        return true;
    }
}

/// <summary>Read-only history projection used by UI/tests to show provenance.</summary>
public sealed record CommandHistoryEntry(UiId Id, string Label, string ActorTag)
{
    public bool IsAgent => AgentActorTags.IsAgent(ActorTag);
}

public readonly record struct CommandResult(
    bool Success, string? Message = null, string? Code = null)
{
    public static CommandResult Ok(string? message = null) => new(true, message);

    public static CommandResult Fail(string message) => new(false, message);
    public static CommandResult Failure(string code, string? message = null)
        => new(false, message ?? code, code);
}

/// <summary>
/// Named entry point for keyboard, menu, toolbar, and automation dispatch.
/// A gesture is metadata; actual key binding is installed by the host.
/// </summary>
public sealed record CommandDescriptor(
    UiId Id,
    string Label,
    Func<bool> CanExecute,
    Action Execute,
    string? Gesture = null,
    string? Description = null,
    string? Category = null);

public sealed class CommandRoutedEventArgs : EventArgs
{
    public CommandRoutedEventArgs(CommandDescriptor descriptor, CommandResult result)
    {
        Descriptor = descriptor;
        Result = result;
    }

    public CommandDescriptor Descriptor { get; }
    public CommandResult Result { get; }
}

public interface ICommandRouter
{
    IReadOnlyList<CommandDescriptor> Commands { get; }

    bool Register(CommandDescriptor descriptor);

    bool CanExecute(UiId id);

    CommandResult Execute(UiId id);

    event EventHandler<CommandRoutedEventArgs>? Executed;
}

public static class NovaCommandIds
{
    public static readonly UiId Undo = new("editor.undo");
    public static readonly UiId Redo = new("editor.redo");
    public static readonly UiId AddNode = new("scene.add-node");
    public static readonly UiId DeleteNode = new("scene.delete-node");
    public static readonly UiId DuplicateNode = new("scene.duplicate-node");
    public static readonly UiId CopyNode = new("scene.copy-node");
    public static readonly UiId PasteNode = new("scene.paste-node");
    public static readonly UiId SaveScene = new("scene.save");
    public static readonly UiId SaveLayout = new("layout.save");
    public static readonly UiId ResetLayout = new("layout.reset");
    public static readonly UiId UndoLayout = new("layout.undo");
    public static readonly UiId RedoLayout = new("layout.redo");
    public static readonly UiId ToggleTheme = new("theme.toggle");
    public static readonly UiId ToggleHierarchy = new("view.toggle-hierarchy");
    public static readonly UiId ToggleInspector = new("view.toggle-inspector");
    public static readonly UiId ToggleConsole = new("view.toggle-console");

    /// <summary>
    /// Writes the editor's health snapshot (dock projection, persistence,
    /// history, log size) to the console. A pull action: no cost unless invoked.
    /// </summary>
    public static readonly UiId ShowDiagnostics = new("view.diagnostics");
    public static readonly UiId OpenMainScene = new("scene.open-main");
    public static readonly UiId OpenArenaScene = new("scene.open-arena");
    public static readonly UiId CloseProject = new("project.close");
    public static readonly UiId Play = new("transport.play");
    public static readonly UiId Pause = new("transport.pause");
    public static readonly UiId Step = new("transport.step");
    public static readonly UiId Stop = new("transport.stop");
    public static readonly UiId ToggleGameView = new("view.toggle-game");
    public static readonly UiId AddComponent = new("component.add");

    // Viewport tool/view commands. They are registered by the shell so the
    // toolbar, command palette, shortcuts and automation all share one
    // descriptor instead of hard-coding gesture switch cases.
    public static readonly UiId ViewportSelectTool = new("viewport.tool.select");
    public static readonly UiId ViewportMoveTool = new("viewport.tool.move");
    public static readonly UiId ViewportRotateTool = new("viewport.tool.rotate");
    public static readonly UiId ViewportScaleTool = new("viewport.tool.scale");
    public static readonly UiId ViewportFrameSelected = new("viewport.frame-selected");
    public static readonly UiId ViewportFrameAll = new("viewport.frame-all");
    public static readonly UiId ViewportToggleProjection = new("viewport.toggle-projection");
    public static readonly UiId ViewportCycleSpace = new("viewport.cycle-space");
    public static readonly UiId ViewportToggleMeasure = new("viewport.toggle-measure");
    public static readonly UiId ViewportIsolateSelection = new("viewport.isolate-selection");
    public static readonly UiId ViewportSelectSimilar = new("viewport.select-similar");
    public static readonly UiId ViewportSelectAll = new("viewport.select-all");
    public static readonly UiId ViewportInvertSelection = new("viewport.invert-selection");
    public static readonly UiId ViewportSelectNone = new("viewport.select-none");
    public static readonly UiId ViewportToggleCameraView = new("viewport.toggle-camera-view");
    public static readonly UiId ViewportLookDownX = new("viewport.look-down-x");
    public static readonly UiId ViewportLookDownY = new("viewport.look-down-y");
    public static readonly UiId ViewportLookDownZ = new("viewport.look-down-z");
    public static readonly UiId ViewportToggleQuadView = new("viewport.toggle-quad-view");
    public static readonly UiId ViewportCycleShading = new("viewport.cycle-shading");
    public static readonly UiId ViewportAlignXMin = new("viewport.align.x-min");
    public static readonly UiId ViewportAlignXCenter = new("viewport.align.x-center");
    public static readonly UiId ViewportAlignXMax = new("viewport.align.x-max");
    public static readonly UiId ViewportAlignYMin = new("viewport.align.y-min");
    public static readonly UiId ViewportAlignYCenter = new("viewport.align.y-center");
    public static readonly UiId ViewportAlignYMax = new("viewport.align.y-max");
    public static readonly UiId ViewportAlignZMin = new("viewport.align.z-min");
    public static readonly UiId ViewportAlignZCenter = new("viewport.align.z-center");
    public static readonly UiId ViewportAlignZMax = new("viewport.align.z-max");
    public static readonly UiId ViewportDistributeXCenters = new("viewport.distribute.x-centers");
    public static readonly UiId ViewportDistributeXGaps = new("viewport.distribute.x-gaps");
    public static readonly UiId ViewportDistributeYCenters = new("viewport.distribute.y-centers");
    public static readonly UiId ViewportDistributeYGaps = new("viewport.distribute.y-gaps");
    public static readonly UiId ViewportDistributeZCenters = new("viewport.distribute.z-centers");
    public static readonly UiId ViewportDistributeZGaps = new("viewport.distribute.z-gaps");
    public static readonly UiId ViewportAlignActiveXMin = new("viewport.align-active.x-min");
    public static readonly UiId ViewportAlignActiveXCenter = new("viewport.align-active.x-center");
    public static readonly UiId ViewportAlignActiveXMax = new("viewport.align-active.x-max");
    public static readonly UiId ViewportAlignActiveYMin = new("viewport.align-active.y-min");
    public static readonly UiId ViewportAlignActiveYCenter = new("viewport.align-active.y-center");
    public static readonly UiId ViewportAlignActiveYMax = new("viewport.align-active.y-max");
    public static readonly UiId ViewportAlignActiveZMin = new("viewport.align-active.z-min");
    public static readonly UiId ViewportAlignActiveZCenter = new("viewport.align-active.z-center");
    public static readonly UiId ViewportAlignActiveZMax = new("viewport.align-active.z-max");
    public static readonly UiId ViewportAlignActiveRotation = new("viewport.align-active.rotation");
    public static readonly UiId ViewportAlignToCursor = new("viewport.align.cursor");
    public static readonly UiId ViewportCursorToSelected = new("viewport.cursor-to-selected");
    public static readonly UiId ViewportCursorToActive = new("viewport.cursor-to-active");
    public static readonly UiId ViewportCursorToMedian = new("viewport.cursor-to-median");
    public static readonly UiId ViewportCursorToGrid = new("viewport.cursor-to-grid");
    public static readonly UiId ViewportCursorToWorldOrigin = new("viewport.cursor-to-world-origin");
}

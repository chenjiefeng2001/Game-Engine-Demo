using Nova.UI;
using Nova.UI.Core.Commands;

namespace Nova.Editor.Services.Collaboration;

/// <summary>
/// Sink used to relay human-first preemption to an attached native agent
/// (implemented by the C# EngineAgent SDK or a host adapter).
/// </summary>
public interface IAgentPreemptionSink
{
    void PreemptedByUser(string actorTag, string source);
    void PreemptionCleared(string actorTag);
}

public sealed class AgentPreemptedEventArgs : EventArgs
{
    public AgentPreemptedEventArgs(string actorTag, string source, int count)
    {
        ActorTag = actorTag;
        Source = source;
        Count = count;
    }

    public string ActorTag { get; }
    public string Source { get; }
    public int Count { get; }
}

/// <summary>
/// Human-first co-pilot arbitration for the Nova editor:
///   - commands executed through the coordinator are attributed as
///     "agent:&lt;id&gt;" in CommandHistory
///   - human gizmo drags / property typing preempt the agent immediately
///   - executes are fail-closed while preempted or while authoring is locked
///   - one-click rollback undoes the contiguous trailing agent segment
/// </summary>
public sealed class AgentCoPilotCoordinator
{
    public const string DefaultAgentId = "copilot";
    public const string GizmoDragSource = "gizmo-drag";

    private readonly CommandHistory _history;
    private readonly IAgentPreemptionSink? _sink;
    private readonly Func<bool>? _authoringGate;
    private int _humanInteractionDepth;
    private bool _scopeOwnsPreemption;
    private string _lastPreemptSource = string.Empty;

    public AgentCoPilotCoordinator(
        CommandHistory history,
        string agentId = DefaultAgentId,
        IAgentPreemptionSink? sink = null,
        Func<bool>? authoringGate = null)
    {
        ArgumentNullException.ThrowIfNull(history);
        _history = history;
        _sink = sink;
        _authoringGate = authoringGate;
        ActorTag = AgentActorTags.Create(agentId);
    }

    public CommandHistory History => _history;
    public string ActorTag { get; }
    public bool IsPreempted { get; private set; }
    public int PreemptionCount { get; private set; }
    public string LastPreemptSource => _lastPreemptSource;
    public int HumanInteractionDepth => _humanInteractionDepth;
    public bool IsAuthoringAllowed => !IsPreempted && (_authoringGate?.Invoke() ?? true);

    public event EventHandler<AgentPreemptedEventArgs>? PreemptedByUser;
    public event EventHandler? PreemptionCleared;

    /// <summary>
    /// Executes @p command with agent attribution. Rejects when preempted by
    /// human input or when the host authoring gate is closed; a rejected
    /// command never mutates the document or history.
    /// </summary>
    public CommandResult ExecuteAgentCommand(IUndoableCommand command)
    {
        ArgumentNullException.ThrowIfNull(command);
        if (IsPreempted)
            return CommandResult.Failure(
                "agent.preempted", "Agent is preempted by user input.");
        if (_authoringGate is not null && !_authoringGate())
            return CommandResult.Failure(
                "agent.authoring-locked", "Authoring is currently locked.");
        try
        {
            _history.Execute(new AgentAttributedCommand(ActorTag, command));
            return CommandResult.Ok();
        }
        catch (InvalidOperationException ex)
        {
            return CommandResult.Failure("agent.rejected", ex.Message);
        }
    }

    /// <summary>One-click rollback of the contiguous trailing agent segment.</summary>
    public int RollbackTrailingAgentCommands()
        => _history.RollbackTrailingActor(ActorTag);

    /// <summary>
    /// Marks human input as taking priority over the agent. Continuous typing
    /// calls this repeatedly; preemption is raised once until cleared.
    /// </summary>
    public void NotifyHumanInput(string source)
    {
        if (string.IsNullOrWhiteSpace(source))
            throw new ArgumentException("Human input source is required.", nameof(source));
        var trimmed = source.Trim();
        _lastPreemptSource = trimmed;
        if (IsPreempted) return;
        IsPreempted = true;
        PreemptionCount++;
        try { _sink?.PreemptedByUser(ActorTag, trimmed); }
        catch { /* native/IPC observers cannot break human input */ }
        RaisePreempted(trimmed);
    }

    /// <summary>Releases preemption so the agent may run again.</summary>
    public void ClearPreemption()
    {
        _humanInteractionDepth = 0;
        _scopeOwnsPreemption = false;
        if (!IsPreempted) return;
        IsPreempted = false;
        try { _sink?.PreemptionCleared(ActorTag); }
        catch { /* observers cannot break input release */ }
        RaiseCleared();
    }

    /// <summary>
    /// Scoped human interaction (for example a gizmo drag). Preempts on the
    /// outer scope and clears when the last scope is disposed.
    /// </summary>
    public IDisposable BeginHumanInteraction(string source)
    {
        if (string.IsNullOrWhiteSpace(source))
            throw new ArgumentException("Human input source is required.", nameof(source));
        var trimmed = source.Trim();
        if (_humanInteractionDepth == 0)
        {
            _scopeOwnsPreemption = !IsPreempted;
            NotifyHumanInput(trimmed);
        }
        else
        {
            _lastPreemptSource = trimmed;
        }
        _humanInteractionDepth++;
        return new HumanInteractionScope(this);
    }

    public IDisposable BeginGizmoDrag()
        => BeginHumanInteraction(GizmoDragSource);

    public void NotifyTyping(string field)
    {
        var name = string.IsNullOrWhiteSpace(field) ? "field" : field.Trim();
        NotifyHumanInput("typing:" + name);
    }

    private void EndHumanInteraction()
    {
        if (_humanInteractionDepth > 0) _humanInteractionDepth--;
        if (_humanInteractionDepth == 0 && _scopeOwnsPreemption)
        {
            _scopeOwnsPreemption = false;
            ClearPreemption();
        }
    }

    private void RaisePreempted(string source)
    {
        var handlers = PreemptedByUser;
        if (handlers is null) return;
        var args = new AgentPreemptedEventArgs(ActorTag, source, PreemptionCount);
        foreach (var handler in handlers.GetInvocationList())
        {
            try { ((EventHandler<AgentPreemptedEventArgs>)handler)(this, args); }
            catch { /* observers cannot break preemption */ }
        }
    }

    private void RaiseCleared()
    {
        var handlers = PreemptionCleared;
        if (handlers is null) return;
        foreach (var handler in handlers.GetInvocationList())
        {
            try { ((EventHandler)handler)(this, EventArgs.Empty); }
            catch { /* observers cannot break preemption clear */ }
        }
    }

    private sealed class HumanInteractionScope : IDisposable
    {
        private AgentCoPilotCoordinator? _owner;

        public HumanInteractionScope(AgentCoPilotCoordinator owner) => _owner = owner;

        public void Dispose()
        {
            var owner = Interlocked.Exchange(ref _owner, null);
            owner?.EndHumanInteraction();
        }
    }
}

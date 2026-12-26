using Nova.EngineAgent.Sdk;

namespace Nova.Editor.Services.Collaboration;

/// <summary>
/// Bridges the Nova co-pilot preemption sink contract to the native
/// EngineAgent session C ABI: human input sets the native preemption gate and
/// clearing it releases the gate so the agent may mutate again. Exceptions from
/// the native client propagate to callers; AgentCoPilotCoordinator already
/// isolates sink failures so human input itself is never blocked.
/// </summary>
public sealed class EngineAgentPreemptionSink : IAgentPreemptionSink
{
    private readonly EngineAgentClient _client;

    public EngineAgentPreemptionSink(EngineAgentClient client)
    {
        ArgumentNullException.ThrowIfNull(client);
        _client = client;
    }

    public EngineAgentClient Client => _client;

    public void PreemptedByUser(string actorTag, string source)
        => _client.NotifyHumanInput();

    public void PreemptionCleared(string actorTag)
        => _client.ClearPreemption();
}

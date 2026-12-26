using Nova.Editor.Services;
using Nova.Editor.Services.Collaboration;
using Nova.UI;
using Nova.UI.Core.Commands;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class AgentCoPilotCoordinatorTests
{
    private sealed class CounterCommand : IUndoableCommand
    {
        private readonly int[] _value;
        private readonly int _delta;
        public CounterCommand(int[] value, int delta)
        {
            _value = value;
            _delta = delta;
        }
        public UiId Id => new("test.copilot-counter");
        public string Label => $"Add {_delta}";
        public bool CanExecute() => true;
        public void Execute() => _value[0] += _delta;
        public void Undo() => _value[0] -= _delta;
    }

    private sealed class RecordingSink : IAgentPreemptionSink
    {
        public List<(string Actor, string Source)> Preempted { get; } = new();
        public List<string> Cleared { get; } = new();
        public void PreemptedByUser(string actorTag, string source)
            => Preempted.Add((actorTag, source));
        public void PreemptionCleared(string actorTag)
            => Cleared.Add(actorTag);
    }

    [TestMethod]
    public void Coordinator_attributes_agent_commands_and_rolls_back_segment()
    {
        var value = new[] { 0 };
        var history = new CommandHistory();
        var coordinator = new AgentCoPilotCoordinator(history, "test");

        Assert.AreEqual("agent:test", coordinator.ActorTag);
        Assert.IsTrue(coordinator.ExecuteAgentCommand(
            new CounterCommand(value, 2)).Success);
        Assert.IsTrue(coordinator.ExecuteAgentCommand(
            new CounterCommand(value, 3)).Success);
        Assert.AreEqual(5, value[0]);
        history.Execute(new CounterCommand(value, 10)); // human
        Assert.IsTrue(coordinator.ExecuteAgentCommand(
            new CounterCommand(value, 100)).Success);
        Assert.AreEqual(115, value[0]);

        var entries = history.UndoEntries;
        Assert.AreEqual(4, entries.Count);
        Assert.AreEqual("agent:test", entries[0].ActorTag);
        Assert.IsTrue(entries[0].IsAgent);
        Assert.IsFalse(entries[2].IsAgent);
        Assert.IsTrue(entries[3].IsAgent);

        Assert.AreEqual(1, coordinator.RollbackTrailingAgentCommands());
        Assert.AreEqual(15, value[0]);
        Assert.AreEqual(0, coordinator.RollbackTrailingAgentCommands());
        Assert.AreEqual(15, value[0]);
    }

    [TestMethod]
    public void Human_input_preempts_blocks_agent_and_scoped_interaction_is_nested()
    {
        var value = new[] { 0 };
        var history = new CommandHistory();
        var sink = new RecordingSink();
        var coordinator = new AgentCoPilotCoordinator(history, "test", sink);
        var events = new List<string>();
        coordinator.PreemptedByUser += (_, e) => events.Add($"preempt:{e.Source}");
        coordinator.PreemptionCleared += (_, _) => events.Add("cleared");

        coordinator.NotifyTyping("position.x");
        Assert.IsTrue(coordinator.IsPreempted);
        Assert.AreEqual("typing:position.x", coordinator.LastPreemptSource);
        Assert.AreEqual(1, coordinator.PreemptionCount);
        Assert.AreEqual(1, sink.Preempted.Count);
        Assert.AreEqual(("agent:test", "typing:position.x"), sink.Preempted[0]);
        Assert.AreEqual(1, events.Count);

        var blocked = coordinator.ExecuteAgentCommand(new CounterCommand(value, 5));
        Assert.IsFalse(blocked.Success);
        Assert.AreEqual("agent.preempted", blocked.Code);
        Assert.AreEqual(0, value[0]);
        Assert.AreEqual(0, history.UndoCount);

        coordinator.NotifyHumanInput("typing:position.y");
        Assert.AreEqual(1, coordinator.PreemptionCount);
        Assert.AreEqual(1, sink.Preempted.Count);
        Assert.AreEqual("typing:position.y", coordinator.LastPreemptSource);

        coordinator.ClearPreemption();
        Assert.IsFalse(coordinator.IsPreempted);
        Assert.AreEqual(1, sink.Cleared.Count);
        Assert.AreEqual("cleared", events[^1]);
        Assert.IsTrue(coordinator.ExecuteAgentCommand(
            new CounterCommand(value, 5)).Success);
        Assert.AreEqual(5, value[0]);

        // Scoped gizmo drag: outer preempts, inner keeps it, last dispose clears.
        var outer = coordinator.BeginGizmoDrag();
        Assert.IsTrue(coordinator.IsPreempted);
        Assert.AreEqual("gizmo-drag", coordinator.LastPreemptSource);
        Assert.AreEqual(1, coordinator.HumanInteractionDepth);
        var inner = coordinator.BeginHumanInteraction("gizmo-axis");
        Assert.AreEqual(2, coordinator.HumanInteractionDepth);
        inner.Dispose();
        Assert.IsTrue(coordinator.IsPreempted);
        Assert.AreEqual(1, coordinator.HumanInteractionDepth);
        outer.Dispose();
        Assert.IsFalse(coordinator.IsPreempted);
        Assert.AreEqual(0, coordinator.HumanInteractionDepth);

        // A direct manual preemption is not cleared by a nested scope ending.
        coordinator.NotifyHumanInput("typing:name");
        using (coordinator.BeginHumanInteraction("gizmo-drag"))
        {
            Assert.IsTrue(coordinator.IsPreempted);
        }
        Assert.IsTrue(coordinator.IsPreempted);
        coordinator.ClearPreemption();
    }

    [TestMethod]
    public void Authoring_gate_blocks_agent_execution_and_rollback()
    {
        var value = new[] { 0 };
        var allowed = true;
        var history = new CommandHistory(authoringGate: () => allowed);
        var coordinator = new AgentCoPilotCoordinator(
            history, "gate", authoringGate: () => allowed);

        allowed = false;
        var blocked = coordinator.ExecuteAgentCommand(new CounterCommand(value, 1));
        Assert.IsFalse(blocked.Success);
        Assert.AreEqual("agent.authoring-locked", blocked.Code);
        Assert.AreEqual(0, value[0]);
        Assert.AreEqual(0, history.UndoCount);

        allowed = true;
        Assert.IsTrue(coordinator.ExecuteAgentCommand(
            new CounterCommand(value, 4)).Success);
        allowed = false;
        Assert.ThrowsException<InvalidOperationException>(() =>
            coordinator.RollbackTrailingAgentCommands());
        Assert.AreEqual(4, value[0]);
    }

    [TestMethod]
    public void Workspace_property_typing_preempts_and_history_is_tagged()
    {
        var path = Path.Combine(Path.GetTempPath(),
            $"nova-agent-copilot-{Guid.NewGuid():N}.json");
        var workspace = EditorWorkspace.CreateSample(path);
        try
        {
            var player = workspace.Document.Find(new UiId("entity.player"))!;
            Assert.IsTrue(workspace.TryEditProperty(
                player.Id, "position.x", 4d).Success);
            Assert.IsTrue(workspace.CoPilot.IsPreempted);
            Assert.AreEqual("typing:position.x",
                workspace.CoPilot.LastPreemptSource);

            var blocked = workspace.CoPilot.ExecuteAgentCommand(
                new CounterCommand(new[] { 0 }, 1));
            Assert.IsFalse(blocked.Success);
            Assert.AreEqual("agent.preempted", blocked.Code);

            workspace.CoPilot.ClearPreemption();
            var value = new[] { 0 };
            Assert.IsTrue(workspace.CoPilot.ExecuteAgentCommand(
                new CounterCommand(value, 3)).Success);
            Assert.AreEqual(3, value[0]);
            var entries = workspace.History.UndoEntries;
            Assert.AreEqual("agent:copilot", entries[^1].ActorTag);
            Assert.IsTrue(entries[^1].IsAgent);
            Assert.AreEqual(1, workspace.CoPilot.RollbackTrailingAgentCommands());
            Assert.AreEqual(0, value[0]);

            using (workspace.CoPilot.BeginGizmoDrag())
            {
                Assert.IsTrue(workspace.CoPilot.IsPreempted);
                Assert.AreEqual("gizmo-drag",
                    workspace.CoPilot.LastPreemptSource);
                Assert.IsFalse(workspace.CoPilot.ExecuteAgentCommand(
                    new CounterCommand(value, 1)).Success);
            }
            Assert.IsFalse(workspace.CoPilot.IsPreempted);
            Assert.IsTrue(workspace.CoPilot.ExecuteAgentCommand(
                new CounterCommand(value, 1)).Success);
        }
        finally
        {
            try { File.Delete(path); } catch { /* best effort */ }
        }
    }
}

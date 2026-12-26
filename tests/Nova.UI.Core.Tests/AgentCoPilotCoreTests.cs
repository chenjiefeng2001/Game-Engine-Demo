using Nova.UI;
using Nova.UI.Core.Commands;

namespace Nova.UI.Core.Tests;

[TestClass]
public sealed class AgentCoPilotCoreTests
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

        public UiId Id => new("test.agent-counter");
        public string Label => $"Add {_delta}";
        public bool CanExecute() => true;
        public void Execute() => _value[0] += _delta;
        public void Undo() => _value[0] -= _delta;
    }

    [TestMethod]
    public void Agent_actor_tags_validate_and_normalize()
    {
        Assert.AreEqual("agent:copilot", AgentActorTags.Create("copilot"));
        Assert.AreEqual("agent:alpha", AgentActorTags.Create("  agent:alpha  "));
        Assert.IsTrue(AgentActorTags.IsAgent("agent:alpha"));
        Assert.IsFalse(AgentActorTags.IsAgent(""));
        Assert.IsFalse(AgentActorTags.IsAgent("agent:"));
        Assert.IsFalse(AgentActorTags.IsAgent("human:alpha"));
        Assert.IsFalse(AgentActorTags.IsAgent("agent:a b"));
        Assert.IsFalse(AgentActorTags.IsAgent("agent:a:b"));
        Assert.ThrowsException<ArgumentException>(() => AgentActorTags.Create(""));
        Assert.ThrowsException<ArgumentException>(() =>
            AgentActorTags.Create("bad id"));
        Assert.ThrowsException<ArgumentException>(() =>
            AgentActorTags.Create("bad:id"));
        Assert.ThrowsException<ArgumentException>(() =>
            AgentActorTags.Create("agent:"));
    }

    [TestMethod]
    public void Attributed_wrapper_preserves_command_semantics_and_tag()
    {
        var value = new[] { 0 };
        var inner = new CounterCommand(value, 5);
        var wrapped = new AgentAttributedCommand("agent:test", inner);

        Assert.AreEqual(inner.Id, wrapped.Id);
        Assert.AreEqual(inner.Label, wrapped.Label);
        Assert.AreEqual("agent:test", wrapped.ActorTag);
        Assert.AreSame(inner, wrapped.Inner);
        Assert.IsTrue(wrapped.CanExecute());
        Assert.IsTrue(wrapped.CanUndo());
        wrapped.Execute();
        Assert.AreEqual(5, value[0]);
        wrapped.Undo();
        Assert.AreEqual(0, value[0]);
        Assert.ThrowsException<ArgumentException>(() =>
            new AgentAttributedCommand("human", inner));
        Assert.ThrowsException<ArgumentException>(() =>
            new AgentAttributedCommand("agent:", inner));
        Assert.ThrowsException<ArgumentNullException>(() =>
            new AgentAttributedCommand("agent:test", null!));
    }

    [TestMethod]
    public void History_exposes_actor_entries_and_rolls_back_contiguous_agent_segment()
    {
        var value = new[] { 0 };
        var history = new CommandHistory();
        history.Execute(new CounterCommand(value, 1)); // human
        history.Execute(new AgentAttributedCommand(
            "agent:test", new CounterCommand(value, 2)));
        history.Execute(new AgentAttributedCommand(
            "agent:test", new CounterCommand(value, 3)));
        Assert.AreEqual(6, value[0]);

        var entries = history.UndoEntries;
        Assert.AreEqual(3, entries.Count);
        Assert.IsFalse(entries[0].IsAgent);
        Assert.IsTrue(entries[1].IsAgent);
        Assert.AreEqual("agent:test", entries[1].ActorTag);
        Assert.AreEqual("Add 2", entries[1].Label);
        Assert.IsTrue(entries[2].IsAgent);

        Assert.ThrowsException<ArgumentException>(() =>
            history.RollbackTrailingActor("human"));
        Assert.ThrowsException<ArgumentException>(() =>
            history.RollbackTrailingActor("agent:"));
        Assert.AreEqual(2, history.RollbackTrailingActor("agent:test"));
        Assert.AreEqual(1, value[0]);
        Assert.AreEqual(1, history.UndoCount);
        Assert.AreEqual(2, history.RedoCount);
        Assert.AreEqual(0, history.RollbackTrailingActor("agent:other"));
        Assert.AreEqual(1, value[0]);
    }

    [TestMethod]
    public void Rollback_stops_at_human_boundary_and_respects_authoring_gate()
    {
        var value = new[] { 0 };
        var history = new CommandHistory();
        history.Execute(new AgentAttributedCommand(
            "agent:a", new CounterCommand(value, 1)));
        history.Execute(new CounterCommand(value, 10)); // human boundary
        history.Execute(new AgentAttributedCommand(
            "agent:a", new CounterCommand(value, 100)));
        Assert.AreEqual(111, value[0]);

        Assert.AreEqual(1, history.RollbackTrailingActor("agent:a"));
        Assert.AreEqual(11, value[0]);
        Assert.AreEqual(2, history.UndoCount);
        Assert.AreEqual(0, history.RollbackTrailingActor("agent:a"));

        var allowed = true;
        var gated = new CommandHistory(authoringGate: () => allowed);
        gated.Execute(new AgentAttributedCommand(
            "agent:g", new CounterCommand(value, 5)));
        allowed = false;
        Assert.ThrowsException<InvalidOperationException>(() =>
            gated.RollbackTrailingActor("agent:g"));
        Assert.AreEqual(16, value[0]);
        Assert.AreEqual(1, gated.UndoCount);
    }

    [TestMethod]
    public void Rollback_prunes_stale_top_agent_entry()
    {
        var value = new[] { 0 };
        var history = new CommandHistory();
        history.Execute(new AgentAttributedCommand(
            "agent:s", new StaleAgentCommand(value, 7)));
        history.Execute(new AgentAttributedCommand(
            "agent:s", new StaleAgentCommand(value, 1) { AllowUndo = false }));

        Assert.AreEqual(1, history.RollbackTrailingActor("agent:s"));
        // Stale top pruned, first entry (+7) undone: 8 - 7 = 1.
        Assert.AreEqual(1, value[0]);
        Assert.AreEqual(0, history.UndoCount);
    }

    private sealed class StaleAgentCommand : IUndoableCommand
    {
        private readonly int[] _value;
        private readonly int _delta;
        public StaleAgentCommand(int[] value, int delta)
        {
            _value = value;
            _delta = delta;
        }
        public bool AllowUndo { get; set; } = true;
        public UiId Id => new("test.stale-agent");
        public string Label => "Stale";
        public bool CanExecute() => true;
        public bool CanUndo() => AllowUndo;
        public void Execute() => _value[0] += _delta;
        public void Undo() => _value[0] -= _delta;
    }
}

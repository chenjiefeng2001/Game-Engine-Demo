using Nova.UI;
using Nova.UI.Core.Commands;

namespace Nova.UI.Core.Tests;

[TestClass]
public sealed class CommandHistoryTests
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

        public UiId Id => new("test.counter");
        public string Label => $"Add {_delta}";
        public bool CanExecute() => true;
        public void Execute() => _value[0] += _delta;
        public void Undo() => _value[0] -= _delta;
    }

    [TestMethod]
    public void Execute_undo_redo_restores_values_and_stack_shape()
    {
        var value = new[] { 0 };
        var history = new CommandHistory();
        history.Execute(new CounterCommand(value, 2));
        history.Execute(new CounterCommand(value, 3));
        Assert.AreEqual(5, value[0]);
        Assert.AreEqual(2, history.UndoCount);

        history.Undo();
        Assert.AreEqual(2, value[0]);
        Assert.AreEqual(1, history.UndoCount);
        Assert.AreEqual(1, history.RedoCount);

        history.Redo();
        Assert.AreEqual(5, value[0]);
        Assert.AreEqual(2, history.UndoCount);
        Assert.AreEqual(0, history.RedoCount);
    }

    [TestMethod]
    public void New_command_after_undo_clears_redo()
    {
        var value = new[] { 0 };
        var history = new CommandHistory();
        history.Execute(new CounterCommand(value, 1));
        history.Undo();
        history.Execute(new CounterCommand(value, 10));

        Assert.AreEqual(10, value[0]);
        Assert.IsFalse(history.CanRedo);
    }

    [TestMethod]
    public void History_depth_is_bounded()
    {
        var value = new[] { 0 };
        var history = new CommandHistory(maxDepth: 3);

        for (var i = 0; i < 10; i++)
            history.Execute(new CounterCommand(value, 1));

        Assert.AreEqual(3, history.UndoCount);
        while (history.CanUndo) history.Undo();
        Assert.AreEqual(7, value[0]);
    }

    [TestMethod]
    public void Command_that_throws_is_not_recorded()
    {
        var history = new CommandHistory();
        Assert.ThrowsException<InvalidOperationException>(
            () => history.Execute(new ThrowingCommand()));
        Assert.AreEqual(0, history.UndoCount);
    }

    [TestMethod]
    public void History_rejects_a_command_from_another_context_before_mutating()
    {
        var value = new[] { 0 };
        var contextA = Guid.NewGuid();
        var contextB = Guid.NewGuid();
        var history = new CommandHistory(contextId: contextA);
        var foreign = new ContextCommand(value, contextB, 7);

        Assert.ThrowsException<InvalidOperationException>(() => history.Execute(foreign));
        Assert.AreEqual(0, value[0]);
        Assert.AreEqual(0, history.UndoCount);
    }

    [TestMethod]
    public void Stale_top_command_is_pruned_without_blocking_earlier_undo()
    {
        var value = new[] { 0 };
        var history = new CommandHistory();
        var undoable = new ContextCommand(value, default, 3);
        var stale = new ContextCommand(value, default, 4) { AllowUndo = false };
        history.Execute(undoable);
        history.Execute(stale);

        Assert.IsTrue(history.CanUndo);
        history.Undo();

        Assert.AreEqual(4, value[0]);
        Assert.AreEqual(0, history.UndoCount);
        Assert.AreEqual(1, history.RedoCount);
    }

    [TestMethod]
    public void Authoring_gate_blocks_execute_undo_and_redo()
    {
        var value = new[] { 0 };
        var allowed = true;
        var history = new CommandHistory(authoringGate: () => allowed);
        history.Execute(new CounterCommand(value, 2));
        history.Undo();
        allowed = false;

        Assert.ThrowsException<InvalidOperationException>(() => history.Execute(new CounterCommand(value, 1)));
        Assert.ThrowsException<InvalidOperationException>(() => history.Undo());
        Assert.ThrowsException<InvalidOperationException>(() => history.Redo());
        Assert.AreEqual(0, value[0]);
    }

    [TestMethod]
    public void Can_undo_and_can_redo_reflect_the_authoring_gate()
    {
        var value = new[] { 0 };
        var allowed = true;
        var history = new CommandHistory(authoringGate: () => allowed);
        history.Execute(new CounterCommand(value, 2));
        Assert.IsTrue(history.CanUndo);

        allowed = false;
        Assert.IsFalse(history.CanUndo);
        Assert.IsFalse(history.CanRedo);
    }

    [TestMethod]
    public void Throwing_undo_predicate_is_pruned_without_blocking_earlier_undo()
    {
        var value = new[] { 0 };
        var history = new CommandHistory();
        history.Execute(new CounterCommand(value, 2));
        history.Execute(new ContextCommand(value, default, 0)
        {
            ThrowOnCanUndo = true,
        });

        Assert.IsTrue(history.CanUndo);
        history.Undo();

        Assert.AreEqual(0, value[0]);
        Assert.AreEqual(0, history.UndoCount);
        Assert.AreEqual(1, history.RedoCount);
    }

    [TestMethod]
    public void Throwing_redo_predicate_is_pruned_without_escaping()
    {
        var value = new[] { 0 };
        var history = new CommandHistory();
        var command = new ContextCommand(value, default, 3);
        history.Execute(command);
        history.Undo();
        command.ThrowOnCanExecute = true;

        Assert.IsFalse(history.CanRedo);
        history.Redo();

        Assert.AreEqual(0, value[0]);
        Assert.AreEqual(0, history.RedoCount);
        Assert.IsFalse(history.CanRedo);
    }

    [TestMethod]
    public void Throwing_authoring_gate_fails_closed()
    {
        var history = new CommandHistory(
            authoringGate: () => throw new InvalidOperationException("gate down"));

        Assert.IsFalse(history.CanUndo);
        Assert.IsFalse(history.CanRedo);
        Assert.ThrowsException<InvalidOperationException>(
            () => history.Execute(new CounterCommand(new[] { 0 }, 1)));
        Assert.ThrowsException<InvalidOperationException>(() => history.Undo());
        Assert.ThrowsException<InvalidOperationException>(() => history.Redo());
    }

    private sealed class ContextCommand : IUndoableCommand
    {
        private readonly int[] _value;
        private readonly int _delta;

        public ContextCommand(int[] value, Guid contextId, int delta)
        {
            _value = value;
            ContextId = contextId;
            _delta = delta;
        }

        public UiId Id => new("test.context");
        public string Label => "Context";
        public Guid ContextId { get; }
        public bool AllowUndo { get; set; } = true;
        public bool ThrowOnCanExecute { get; set; }
        public bool ThrowOnCanUndo { get; set; }
        public bool CanExecute() => ThrowOnCanExecute
            ? throw new InvalidOperationException("predicate failed")
            : true;
        public bool CanUndo() => ThrowOnCanUndo
            ? throw new InvalidOperationException("predicate failed")
            : AllowUndo;
        public void Execute() => _value[0] += _delta;
        public void Undo() => _value[0] -= _delta;
    }

    private sealed class ThrowingCommand : IUndoableCommand
    {
        public UiId Id => new("test.throw");
        public string Label => "Throw";
        public bool CanExecute() => true;
        public void Execute() => throw new InvalidOperationException("boom");
        public void Undo() { }
    }
}

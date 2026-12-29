using System.Globalization;
using System.Numerics;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Viewport;
using Nova.UI;

namespace Nova.Editor.Services.Commands;

/// <summary>
/// Applies a validated Lua editor-script operation list as one undoable
/// transaction. Structural and transform steps execute in script order; any
/// failure rolls back every child command already applied.
/// </summary>
public sealed class EditorScriptCommand : IUndoableCommand
{
    public abstract record Step;
    public sealed record AddEntityStep(SceneNode Node) : Step;
    public sealed record DeleteEntityStep(SceneNode Node) : Step;
    public sealed record SetPositionStep(SceneNode Node, double X, double Y,
        double Z) : Step;
    public sealed record TranslateStep(IReadOnlyList<SceneNode> Nodes,
        Vector3 Delta) : Step;

    private static readonly string[] TransformKeys =
    [
        "position.x", "position.y", "position.z",
        "rotation.x", "rotation.y", "rotation.z",
        "scale.x", "scale.y", "scale.z",
    ];

    private readonly SceneDocument _document;
    private readonly IReadOnlyList<Step> _steps;
    private readonly List<IUndoableCommand> _applied = [];
    private bool _executed;

    public EditorScriptCommand(SceneDocument document, IEnumerable<Step> steps)
    {
        _document = document ?? throw new ArgumentNullException(nameof(document));
        ArgumentNullException.ThrowIfNull(steps);
        var list = steps.ToArray();
        if (list.Length == 0)
            throw new ArgumentException("An editor script needs at least one step.", nameof(steps));
        _steps = list;
    }

    public UiId Id => new("editor.script");
    public string Label => "Editor Script";
    public Guid ContextId => _document.ContextId;
    public IReadOnlyList<IUndoableCommand> AppliedCommands => _applied;

    public bool CanExecute() => _document.Contains(_document.Root.Id);
    public bool CanUndo() => _executed;

    public void Execute()
    {
        _applied.Clear();
        _executed = false;
        try
        {
            foreach (var step in _steps)
                ExecuteStep(step);
            _executed = true;
        }
        catch
        {
            RollbackApplied(throwAggregate: false);
            throw;
        }
    }

    public void Undo()
    {
        if (!_executed) return;
        RollbackApplied(throwAggregate: true);
        _executed = false;
    }

    private void ExecuteStep(Step step)
    {
        switch (step)
        {
            case AddEntityStep add:
                ApplyChild(new AddNodeCommand(_document, _document.Root, add.Node));
                break;
            case DeleteEntityStep delete:
                ApplyChild(new DeleteNodeCommand(_document, delete.Node));
                break;
            case SetPositionStep set:
                ApplyPosition(set.Node, "position.x", set.X);
                ApplyPosition(set.Node, "position.y", set.Y);
                ApplyPosition(set.Node, "position.z", set.Z);
                break;
            case TranslateStep translate:
                foreach (var node in translate.Nodes)
                {
                    if (!_document.Contains(node.Id))
                        throw new InvalidOperationException(
                            $"editor script translate target '{node.Id}' is no longer attached");
                    var start = TransformGizmoMath.ReadTransform(node);
                    var end = TransformGizmoMath.TranslateWorld(node, translate.Delta);
                    for (var index = 0; index < TransformKeys.Length; index++)
                    {
                        if (!start.HasProperty(index) || !end.HasProperty(index))
                            continue;
                        if (Math.Abs(start[index] - end[index]) < 1e-9)
                            continue;
                        ApplyProperty(node, TransformKeys[index], end[index]);
                    }
                }
                break;
            default:
                throw new InvalidOperationException("unsupported editor script step");
        }
    }

    private void ApplyPosition(SceneNode node, string key, double value)
    {
        if (!_document.Contains(node.Id))
            throw new InvalidOperationException(
                $"editor script set-position target '{node.Id}' is no longer attached");
        if (!node.HasProperty(key))
            return;
        var current = Convert.ToDouble(node.GetProperty(key) ?? 0d,
            CultureInfo.InvariantCulture);
        if (Math.Abs(current - value) < 1e-9)
            return;
        ApplyProperty(node, key, value);
    }

    private void ApplyProperty(SceneNode node, string key, object? value)
    {
        if (!_document.Contains(node.Id))
            throw new InvalidOperationException(
                $"editor script property target '{node.Id}' is no longer attached");
        if (!node.HasProperty(key))
            return;
        var command = new EditPropertyCommand(_document, node, key, value);
        if (!command.CanExecute())
            return;
        ApplyChild(command);
    }

    private void ApplyChild(IUndoableCommand command)
    {
        if (!command.CanExecute())
            throw new InvalidOperationException(
                $"editor script step cannot execute ({command.Label})");
        command.Execute();
        _applied.Add(command);
    }

    private void RollbackApplied(bool throwAggregate)
    {
        List<Exception>? errors = null;
        var failed = new List<IUndoableCommand>();
        for (var index = _applied.Count - 1; index >= 0; index--)
        {
            var child = _applied[index];
            try
            {
                child.Undo();
            }
            catch (Exception ex)
            {
                (errors ??= []).Add(ex);
                failed.Add(child);
            }
        }
        _applied.Clear();
        for (var index = failed.Count - 1; index >= 0; index--)
            _applied.Add(failed[index]);
        if (errors is not null && throwAggregate)
            throw new AggregateException("editor script undo was incomplete", errors);
    }
}

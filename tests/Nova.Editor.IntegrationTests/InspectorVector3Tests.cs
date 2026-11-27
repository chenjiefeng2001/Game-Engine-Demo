using Avalonia.Data;
using Nova.Editor.Services;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Controls;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class InspectorVector3Tests
{
    [TestMethod]
    public void Scrub_math_uses_the_step_shift_precision_and_schema_range()
    {
        // One DIP is one step at the plain rate; Shift is 0.1x.
        Assert.AreEqual(
            5d,
            NovaVector3Field.ScrubValue(0, 50, 0.1, precise: false, null, null),
            1e-9);
        Assert.AreEqual(
            0.5d,
            NovaVector3Field.ScrubValue(0, 50, 0.1, precise: true, null, null),
            1e-9);
        Assert.AreEqual(
            10d,
            NovaVector3Field.ScrubValue(9.5, 50, 0.1, precise: false, 0, 10),
            1e-9);
        Assert.AreEqual(
            0d,
            NovaVector3Field.ScrubValue(0.2, -50, 0.1, precise: false, 0, 10),
            1e-9);
    }

    [TestMethod]
    public void Vector3_edit_commits_through_the_property_row_and_undoes()
    {
        var path = Path.Combine(Path.GetTempPath(), $"nova-v3-{Guid.NewGuid():N}.json");
        var workspace = EditorWorkspace.CreateSample(path);
        var shell = new EditorShellViewModel(workspace);

        var selected = shell.SelectedNode;
        Assert.IsNotNull(selected, "the sample workspace selects its first entity");
        Assert.AreEqual(0d, Convert.ToDouble(selected!.Node.GetProperty("position.x")));

        var transform = shell.Components.Single(component => component.Title == "Transform");
        var position = transform.Rows.OfType<Vector3RowViewModel>().First();

        var field = new NovaVector3Field();
        field.Bind(
            NovaVector3Field.XProperty,
            new Binding(nameof(Vector3RowViewModel.X))
            {
                Source = position,
                Mode = BindingMode.TwoWay,
            });
        field.Bind(
            NovaVector3Field.YProperty,
            new Binding(nameof(Vector3RowViewModel.Y))
            {
                Source = position,
                Mode = BindingMode.TwoWay,
            });

        field.X = 4.25d;
        field.Y = -1.5d;

        Assert.AreEqual(4.25d, Convert.ToDouble(selected.Node.GetProperty("position.x")));
        Assert.AreEqual(-1.5d, Convert.ToDouble(selected.Node.GetProperty("position.y")));
        Assert.IsTrue(workspace.History.CanUndo, "a vector axis edit is an undoable property command");

        workspace.History.Undo();
        Assert.AreEqual(0d, Convert.ToDouble(selected.Node.GetProperty("position.y")));
        workspace.History.Undo();
        Assert.AreEqual(0d, Convert.ToDouble(selected.Node.GetProperty("position.x")));
    }
}

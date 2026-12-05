using Avalonia.Controls;
using Nova.UI.Avalonia.Icons;
using Nova.UI.Controls;

namespace Nova.UI.Controls.Tests;

[TestClass]
public sealed class InspectorControlFixTests
{
    [TestMethod]
    public void Number_field_preview_updates_text_without_committing_a_value()
    {
        var field = new NovaNumberField { Value = 5d };
        var commits = 0;
        field.ValueCommitted += (_, _) => commits++;

        field.SetPreview(9d);

        Assert.AreEqual(5d, field.Value);
        Assert.AreEqual(0, commits);
        Assert.AreEqual("9", field.Text);
        Assert.IsFalse(field.IsInvalid);
    }

    [TestMethod]
    public void Number_field_explicit_commit_raises_one_value_committed()
    {
        var field = new NovaNumberField { Value = 5d };
        var commits = 0;
        double? committed = null;
        field.ValueCommitted += (_, value) => { commits++; committed = value; };

        field.SetPreview(9d);
        Assert.IsTrue(field.Commit());
        Assert.AreEqual(9d, field.Value);
        Assert.AreEqual(1, commits);
        Assert.AreEqual(9d, committed);
    }

    [TestMethod]
    public void Number_field_commit_on_lost_focus_can_be_disabled()
    {
        var field = new NovaNumberField();
        Assert.IsTrue(field.CommitOnLostFocus);

        field.CommitOnLostFocus = false;

        Assert.IsFalse(field.GetValue(NovaNumberField.CommitOnLostFocusProperty));
    }

    [TestMethod]
    public void Text_field_commits_on_blur_by_default()
    {
        var field = new NovaTextField();

        Assert.IsTrue(field.CommitOnLostFocus);
    }

    [TestMethod]
    public void Number_field_is_invalid_is_a_styled_property()
    {
        var field = new NovaNumberField();

        field.IsInvalid = true;

        Assert.IsTrue(field.GetValue(NovaNumberField.IsInvalidProperty));
        field.SetValue(NovaNumberField.IsInvalidProperty, false);
        Assert.IsFalse(field.IsInvalid);
    }

    [TestMethod]
    public void Vector3_axis_fields_use_explicit_commit_and_expose_scrub_state()
    {
        var field = new NovaVector3Field();
        var grid = (NovaGrid)field.Content!;
        var axes = grid.Children.OfType<Grid>().ToArray();

        Assert.AreEqual(3, axes.Length);
        foreach (var axis in axes)
        {
            var number = axis.Children.OfType<NovaNumberField>().Single();
            Assert.IsFalse(number.CommitOnLostFocus, "scrub axes must not commit on blur");
        }

        Assert.IsFalse(field.IsScrubbing);
        Assert.IsNull(field.CurrentScrubValue);
    }

    [TestMethod]
    public void Vector3_scrub_math_clamps_to_the_schema_range_and_supports_precision()
    {
        const double step = 0.1;
        Assert.AreEqual(5d, NovaVector3Field.ScrubValue(0, 50, step, false, null, null), 1e-9);
        Assert.AreEqual(0.5d, NovaVector3Field.ScrubValue(0, 50, step, true, null, null), 1e-9);
        Assert.AreEqual(10d, NovaVector3Field.ScrubValue(9.5, 50, step, false, 0, 10), 1e-9);
        Assert.AreEqual(0d, NovaVector3Field.ScrubValue(0.2, -50, step, false, 0, 10), 1e-9);
    }

    [TestMethod]
    public void Property_row_exposes_an_inline_error_channel()
    {
        var row = new NovaPropertyRow();

        row.Error = "stale row";

        Assert.AreEqual("stale row", row.GetValue(NovaPropertyRow.ErrorProperty));
        var grid = (NovaGrid)row.Content!;
        var editor = grid.Children.OfType<NovaGrid>().Single();
        Assert.AreEqual(2, editor.RowDefinitions.Count, "description and error share the details row");
    }
}

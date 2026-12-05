using Avalonia.Controls;
using Avalonia.Media;
using Nova.UI.Avalonia.Icons;
using Nova.UI.Controls;

namespace Nova.UI.Controls.Tests;

[TestClass]
public sealed class ModernInspectorControlTests
{
    [TestMethod]
    public void Slider_field_previews_during_drag_and_commits_once_on_release()
    {
        var field = new NovaSliderNumberField
        {
            Value = 4d,
            Minimum = 0d,
            Maximum = 10d,
            Step = 1d,
        };
        var commits = 0;
        field.ValueCommitted += (_, _) => commits++;
        var grid = (NovaGrid)field.Content!;
        var number = grid.Children.OfType<NovaNumberField>().Single();

        field.BeginDragForTest();
        field.PreviewForTest(8d);

        Assert.AreEqual(4d, field.Value, "dragging must not write the model");
        Assert.AreEqual(0, commits);
        Assert.AreEqual("8", number.Text);

        field.EndDragForTest();

        Assert.AreEqual(8d, field.Value);
        Assert.AreEqual(1, commits);
    }

    [TestMethod]
    public void Slider_field_typed_commit_clamps_and_writes_once()
    {
        var field = new NovaSliderNumberField
        {
            Value = 4d,
            Minimum = 0d,
            Maximum = 10d,
            Step = 1d,
        };
        var commits = 0;
        field.ValueCommitted += (_, _) => commits++;
        var grid = (NovaGrid)field.Content!;
        var number = grid.Children.OfType<NovaNumberField>().Single();

        number.SetPreview(99d);
        Assert.IsTrue(number.Commit());

        Assert.AreEqual(10d, field.Value);
        Assert.AreEqual(1, commits);
    }

    [TestMethod]
    public void Vector2_field_embeds_axis_labels_inside_two_inputs()
    {
        var field = new NovaVector2Field();
        var grid = (NovaGrid)field.Content!;

        Assert.AreEqual(2, grid.ColumnDefinitions.Count);
        var axes = grid.Children.OfType<Grid>().ToArray();
        Assert.AreEqual(2, axes.Length);
        CollectionAssert.AreEqual(
            new[] { "X", "Y" },
            axes.Select(cell => cell.Children.OfType<TextBlock>().Single().Text).ToArray());
        foreach (var axis in axes)
        {
            var number = axis.Children.OfType<NovaNumberField>().Single();
            Assert.AreEqual(18d, number.Padding.Left, 1e-9);
        }
    }

    [TestMethod]
    public void Rect_field_is_a_two_by_two_compact_grid_with_embedded_labels()
    {
        var field = new NovaRectField { X = 1, Y = 2, WidthValue = 3, HeightValue = 4 };
        var grid = (NovaGrid)field.Content!;

        Assert.AreEqual(2, grid.ColumnDefinitions.Count);
        Assert.AreEqual(2, grid.RowDefinitions.Count);
        var cells = grid.Children.OfType<Grid>().ToArray();
        Assert.AreEqual(4, cells.Length);
        CollectionAssert.AreEqual(
            new[] { "X", "Y", "W", "H" },
            cells.Select(cell => cell.Children.OfType<TextBlock>().Single().Text).ToArray());
        Assert.AreEqual(4d, cells[3].Children.OfType<NovaNumberField>().Single().Value);
    }

    [TestMethod]
    public void Slider_field_hides_the_track_below_the_inspector_breakpoint()
    {
        var field = new NovaSliderNumberField { Value = 4d, Minimum = 0d, Maximum = 10d };
        var grid = (NovaGrid)field.Content!;
        var slider = grid.Children.OfType<Slider>().Single();
        var number = grid.Children.OfType<NovaNumberField>().Single();

        Assert.IsTrue(
            slider.Classes.Contains(NovaControlClasses.Slider),
            "the compact theme template is keyed by the nova-slider class");

        field.ApplyLayoutForTest(200d);
        Assert.IsFalse(slider.IsVisible);
        Assert.AreEqual(0d, grid.ColumnDefinitions[0].Width.Value);
        Assert.AreEqual(double.NaN, number.Width);

        field.ApplyLayoutForTest(260d);
        Assert.IsTrue(slider.IsVisible);
        Assert.AreEqual(54d, grid.ColumnDefinitions[1].Width.Value);
        Assert.AreEqual(54d, number.Width);
    }

    [TestMethod]
    public void Compact_inputs_expose_nova_style_classes_and_no_focus_adorner()
    {
        var check = new NovaCheckBox();
        var combo = new NovaComboBox();

        Assert.IsTrue(check.Classes.Contains("nova-checkbox"));
        Assert.IsTrue(combo.Classes.Contains("nova-combo-box"));
        Assert.IsNull(check.FocusAdorner);
        Assert.IsNull(combo.FocusAdorner);
    }

    [TestMethod]
    public void Bitmask_field_applies_pending_bits_as_one_value()
    {
        var field = new NovaBitMaskField();
        var commits = 0;
        field.ValueCommitted += (_, _) => commits++;

        field.SetPendingForTest(0b101);
        Assert.AreEqual(0, commits, "pending edits do not commit");
        field.ApplyPendingForTest();

        Assert.AreEqual(0b101, field.Value);
        Assert.AreEqual(1, commits);
        Assert.AreEqual("1, 3", field.Summary);
    }

    [TestMethod]
    public void Bitmask_summary_has_all_and_none_labels()
    {
        var field = new NovaBitMaskField { Value = 0 };
        Assert.AreEqual(Nova.UI.Core.Localization.NovaStrings.Get("inspector.bitmask.none"),
            field.Summary);

        field.Value = 0xFFFF;
        Assert.AreEqual(Nova.UI.Core.Localization.NovaStrings.Get("inspector.bitmask.all"),
            field.Summary);
    }

    [TestMethod]
    public void Color_field_parses_native_rrggbbaa_and_formats_round_trip()
    {
        Assert.IsTrue(NovaColorField.TryParse("#112233FF", out var h, out var s, out var v, out var a));
        Assert.AreEqual(255, a);
        var text = NovaColorField.Format(h, s, v, a);
        Assert.AreEqual("#112233FF", text);

        var red = NovaColorField.ToColor(0, 1, 1, 255);
        Assert.AreEqual(Colors.Red, red);
    }

    [TestMethod]
    public void Color_field_applies_one_commit()
    {
        var field = new NovaColorField { Hex = "#112233FF" };
        var commits = 0;
        field.ColorCommitted += (_, _) => commits++;

        field.ApplyForTest();

        Assert.AreEqual(1, commits);
        Assert.AreEqual("#112233FF", field.Hex);
    }

    [TestMethod]
    public void Asset_field_exposes_missing_state_and_icon()
    {
        var field = new NovaAssetReferenceField
        {
            Path = "sprites/missing.png",
            Icon = NovaIconKind.Image,
            IsMissing = true,
            Status = "Missing asset",
        };

        Assert.AreEqual("sprites/missing.png", field.Path);
        Assert.AreEqual(NovaIconKind.Image, field.Icon);
        Assert.IsTrue(field.IsMissing);
        Assert.AreEqual("Missing asset", field.Status);
    }
}

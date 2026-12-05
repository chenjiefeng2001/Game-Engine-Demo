using Avalonia.Controls;
using Avalonia.Layout;
using Nova.UI.Avalonia;
using Nova.UI.Avalonia.Icons;
using Nova.UI.Controls;
using Nova.UI.Core.Tokens;

namespace Nova.UI.Controls.Tests;

[TestClass]
public sealed class ControlContractTests
{
    [TestMethod]
    public void Button_variants_map_to_stable_style_classes()
    {
        Assert.AreEqual("nova-primary", NovaControlClasses.For(NovaButtonKind.Primary));
        Assert.AreEqual("nova-subtle", NovaControlClasses.For(NovaButtonKind.Subtle));
        Assert.AreEqual("nova-danger", NovaControlClasses.For(NovaButtonKind.Danger));
        Assert.AreEqual(string.Empty, NovaControlClasses.For(NovaButtonKind.Default));
    }

    [TestMethod]
    public void Property_row_uses_shared_grid_columns_and_token_spacing()
    {
        var row = new NovaPropertyRow();
        var grid = (NovaGrid)row.Content!;

        Assert.AreEqual(NovaTokens.Dark.GetNumber(TokenKeys.SpacingSm), grid.ColumnSpacing, 1e-9);
        Assert.AreEqual("NovaInspectorLabel", grid.ColumnDefinitions[0].SharedSizeGroup);

        var editor = grid.Children.OfType<NovaGrid>().Single();
        Assert.AreEqual(NovaTokens.Dark.GetNumber(TokenKeys.SpacingXxs), editor.RowSpacing, 1e-9);
        Assert.AreEqual(2, editor.RowDefinitions.Count);
    }

    [TestMethod]
    public void Vector_icon_uses_the_builtin_PathIcon_theme()
    {
        var icon = new NovaPathIcon();

        // A subclass without StyleKeyOverride has no control theme and paints
        // nothing even though Data is populated.
        Assert.AreEqual(typeof(PathIcon), icon.StyleKey);
        Assert.AreEqual(14d, icon.Width, 1e-9);
        Assert.AreEqual(14d, icon.Height, 1e-9);

        icon.Kind = NovaIconKind.Lock;
        Assert.IsNull(icon.Data, "detached icons must defer Geometry.Parse");
    }

    [TestMethod]
    public void Vector3_field_is_one_row_of_three_equal_axis_columns()
    {
        var field = new NovaVector3Field();
        var grid = (NovaGrid)field.Content!;

        Assert.AreEqual(3, grid.ColumnDefinitions.Count);
        Assert.AreEqual(3, grid.Children.Count);
        foreach (var column in grid.ColumnDefinitions)
            Assert.AreEqual(GridUnitType.Star, column.Width.GridUnitType);

        var axes = grid.Children.OfType<Grid>().ToArray();
        CollectionAssert.AreEqual(new[] { "X", "Y", "Z" }, axes
            .Select(cell => cell.Children.OfType<TextBlock>().Single().Text)
            .ToArray());

        foreach (var cell in axes)
        {
            var number = cell.Children.OfType<NovaNumberField>().Single();
            Assert.AreEqual(18d, number.Padding.Left, 1e-9,
                "the axis letter is embedded inside the field's left border");
            Assert.IsInstanceOfType(cell.Children[1], typeof(TextBlock));
        }

        // The axis letter is the drag-scrub handle; the platform cursor is
        // applied on attach so a headless control still constructs.
        var xLabel = axes[0].Children.OfType<TextBlock>().Single();
        Assert.IsNull(xLabel.Cursor);
        Assert.AreEqual("X", xLabel.Text);
    }

    [TestMethod]
    public void Text_and_number_inputs_use_the_shared_24_dip_centered_slot()
    {
        var text = new NovaTextField();
        var number = new NovaNumberField();

        Assert.AreEqual(24d, text.Height, 1e-9);
        Assert.AreEqual(24d, number.Height, 1e-9);
        Assert.AreEqual(0d, text.Padding.Top, 1e-9);
        Assert.AreEqual(0d, text.Padding.Bottom, 1e-9);
        Assert.AreEqual(0d, number.Padding.Top, 1e-9);
        Assert.AreEqual(0d, number.Padding.Bottom, 1e-9);
        Assert.AreEqual(VerticalAlignment.Center, text.VerticalContentAlignment);
        Assert.AreEqual(VerticalAlignment.Center, number.VerticalContentAlignment);
    }

    [TestMethod]
    public void Vector3_field_collapses_the_z_column_when_it_is_hidden()
    {
        var field = new NovaVector3Field();
        var grid = (NovaGrid)field.Content!;

        field.IsZVisible = false;

        Assert.AreEqual(0d, grid.ColumnDefinitions[2].Width.Value, 1e-9);
        Assert.IsFalse(grid.Children.OfType<Grid>().Last().IsVisible);
    }

    [TestMethod]
    public void Responsive_grid_wraps_tiles_from_the_available_width()
    {
        var grid = new NovaResponsiveGrid { TileWidth = 96, TileHeight = 82, Spacing = 8 };
        for (var index = 0; index < 5; index++)
            grid.Children.Add(new Border());

        grid.Measure(new global::Avalonia.Size(320, 600));

        // (320 + 8) / (96 + 8) = 3.15 -> three columns, two rows.
        Assert.AreEqual(172d, grid.DesiredSize.Height, 1e-9);
        grid.Arrange(new global::Avalonia.Rect(0, 0, 320, 172));

        Assert.AreEqual(0d, grid.Children[0].Bounds.X, 1e-9);
        Assert.AreEqual(104d, grid.Children[1].Bounds.X, 1e-9);
        Assert.AreEqual(208d, grid.Children[2].Bounds.X, 1e-9);
        Assert.AreEqual(0d, grid.Children[3].Bounds.X, 1e-9);
        Assert.AreEqual(90d, grid.Children[3].Bounds.Y, 1e-9);
        Assert.AreEqual(104d, grid.Children[4].Bounds.X, 1e-9);
        Assert.IsTrue(grid.Classes.Contains(NovaControlClasses.ResponsiveGrid));
    }

    [TestMethod]
    public void P0_control_surface_is_declared()
    {
        string[] expected =
        [
            "Button", "IconButton", "TextField", "NumberField", "Toggle", "Select",
            "PropertyRow", "InspectorSection", "TreeView", "ListView", "Splitter",
        ];

        foreach (var control in expected)
            CollectionAssert.Contains(NovaControlClasses.P0Controls.ToList(), control);
    }

    [TestMethod]
    public void Token_resource_keys_round_trip_for_every_token_type()
    {
        foreach (var token in NovaTokens.Dark.Tokens.Values)
        {
            var key = NovaResourceKeys.Of(token);
            StringAssert.StartsWith(key, "Nova.");
            StringAssert.Contains(key, token.Key);
        }
    }

    [TestMethod]
    public void Style_vocabulary_is_unique_and_non_empty()
    {
        var classes = new[]
        {
            NovaControlClasses.Button, NovaControlClasses.Primary, NovaControlClasses.Subtle,
            NovaControlClasses.Danger, NovaControlClasses.TextField, NovaControlClasses.NumberField,
            NovaControlClasses.Invalid, NovaControlClasses.PropertyRow, NovaControlClasses.InspectorSection,
            NovaControlClasses.Surface, NovaControlClasses.Elevated, NovaControlClasses.Toolbar,
            NovaControlClasses.Status,
            NovaControlClasses.Divider, NovaControlClasses.Mono, NovaControlClasses.Muted,
            NovaControlClasses.SectionTitle, NovaControlClasses.PropertyLabel,
        };

        Assert.AreEqual(classes.Length, classes.Distinct(StringComparer.Ordinal).Count());
        Assert.IsTrue(classes.All(c => !string.IsNullOrWhiteSpace(c)));
    }
}

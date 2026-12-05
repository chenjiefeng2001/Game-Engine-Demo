using System.Collections.ObjectModel;
using System.Reflection;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Nova.UI.Controls;

namespace Nova.UI.Controls.Tests;

/// <summary>
/// The asset card grid must only materialize the tiles that intersect the
/// effective viewport. These tests pin the realized-window math and drive the
/// real container protocol against an ItemsControl (no rendering backend).
/// </summary>
[TestClass]
public sealed class VirtualizingGridTests
{
    private const double TileWidth = 120d;
    private const double TileHeight = 48d;
    private const double Spacing = 8d;

    [TestMethod]
    public void Layout_math_derives_columns_and_extent_from_the_available_width()
    {
        var layout = NovaVirtualGridLayout.Solve(
            10_000, 800d, 0d, 600d, TileWidth, TileHeight, Spacing, bufferRows: 2);

        Assert.AreEqual(6, layout.Columns);
        Assert.AreEqual(1667, layout.Rows);
        Assert.AreEqual(93_344d, layout.ExtentHeight, 1e-9);
        Assert.AreEqual(0, layout.FirstIndex);
        Assert.IsTrue(layout.RealizedCount <= 120,
            $"the first page realized {layout.RealizedCount} tiles");
    }

    [TestMethod]
    public void Layout_math_realizes_a_bounded_window_at_any_scroll_offset()
    {
        var layout = NovaVirtualGridLayout.Solve(
            10_000, 800d, 0d, 1d, TileWidth, TileHeight, Spacing, bufferRows: 2);
        var extent = layout.ExtentHeight;

        for (var offset = 0d; offset <= extent; offset += 997d)
        {
            var window = NovaVirtualGridLayout.Solve(
                10_000, 800d, offset, 600d, TileWidth, TileHeight, Spacing, 2);
            Assert.IsTrue(window.RealizedCount > 0,
                $"offset {offset} realized nothing");
            Assert.IsTrue(window.RealizedCount <= 120,
                $"offset {offset} realized {window.RealizedCount} tiles");
            Assert.IsTrue(window.FirstIndex >= 0);
            Assert.IsTrue(window.LastIndex < 10_000);
        }
    }

    [TestMethod]
    public void Layout_math_clamps_the_last_page_to_the_item_count()
    {
        var full = NovaVirtualGridLayout.Solve(
            10_000, 800d, 0d, 1d, TileWidth, TileHeight, Spacing, 2);
        var lastPage = NovaVirtualGridLayout.Solve(
            10_000, 800d, full.ExtentHeight - 600d, 600d, TileWidth, TileHeight, Spacing, 2);

        Assert.AreEqual(9_999, lastPage.LastIndex);
        Assert.IsTrue(lastPage.FirstIndex < 10_000);
    }

    [TestMethod]
    public void Layout_math_returns_an_empty_window_when_the_viewport_is_unknown()
    {
        var layout = NovaVirtualGridLayout.Solve(
            10_000, 800d, 0d, 0d, TileWidth, TileHeight, Spacing, 2);

        Assert.AreEqual(6, layout.Columns);
        Assert.AreEqual(0, layout.FirstIndex);
        Assert.AreEqual(-1, layout.LastIndex);
        Assert.AreEqual(0, layout.RealizedCount);
    }

    [TestMethod]
    public void Panel_realizes_only_the_viewport_window_for_ten_thousand_items()
    {
        var grid = CreateGrid(10_000, new Rect(0d, 0d, 800d, 600d));
        grid.Measure(new Size(800d, double.PositiveInfinity));

        var expected = NovaVirtualGridLayout.Solve(
            10_000, 800d, 0d, 600d, TileWidth, TileHeight, Spacing, 2);

        Assert.AreEqual(expected.RealizedCount, grid.RealizedContainerCount,
            "the panel must realize exactly the layout window");
        Assert.AreEqual(0, grid.FirstRealizedIndex);
        Assert.AreEqual(expected.LastIndex, grid.LastRealizedIndex);
        Assert.AreEqual(expected.ExtentHeight, grid.DesiredSize.Height, 1e-6);
        Assert.IsTrue(grid.RealizedContainerCount < 120,
            $"10k items realized {grid.RealizedContainerCount} containers");
    }

    [TestMethod]
    public void Panel_recycles_the_old_window_after_the_viewport_moves()
    {
        var grid = CreateGrid(10_000, new Rect(0d, 0d, 800d, 600d));
        grid.Measure(new Size(800d, double.PositiveInfinity));

        var scrolled = new Rect(0d, 60_000d, 800d, 600d);
        grid.SetViewportForTest(scrolled);
        grid.Measure(new Size(800d, double.PositiveInfinity));

        var expected = NovaVirtualGridLayout.Solve(
            10_000, 800d, scrolled.Top, scrolled.Height,
            TileWidth, TileHeight, Spacing, 2);

        Assert.AreEqual(expected.FirstIndex, grid.FirstRealizedIndex);
        Assert.AreEqual(expected.LastIndex, grid.LastRealizedIndex);
        Assert.AreEqual(expected.RealizedCount, grid.RealizedContainerCount);
        Assert.IsTrue(grid.RealizedContainerCount <= 120,
            "scroll must stay inside the bounded realized window");
        Assert.IsNull(ContainerFrom(grid, 0),
            "tiles that scrolled out of view must be recycled");
    }

    [TestMethod]
    public void Panel_keyboard_navigation_moves_one_row_per_up_down_step()
    {
        var grid = CreateGrid(100, new Rect(0d, 0d, 800d, 600d));
        grid.Measure(new Size(800d, double.PositiveInfinity));

        var from = ScrollIntoView(grid, 10);
        var up = GetControl(grid, NavigationDirection.Up, from, wrap: false);

        Assert.IsNotNull(up);
        Assert.AreEqual(4, IndexOf(grid, (Control)up!));

        var backDown = GetControl(grid, NavigationDirection.Down, up, wrap: false);
        Assert.IsNotNull(backDown);
        Assert.AreEqual(10, IndexOf(grid, (Control)backDown!));
    }

    [TestMethod]
    public void Panel_keyboard_navigation_stops_at_the_row_edges_without_wrap()
    {
        var grid = CreateGrid(100, new Rect(0d, 0d, 800d, 600d));
        grid.Measure(new Size(800d, double.PositiveInfinity));

        var firstOfRow = ScrollIntoView(grid, 6);
        var left = GetControl(grid, NavigationDirection.Left, firstOfRow, wrap: false);
        Assert.IsNotNull(left);
        Assert.AreEqual(6, IndexOf(grid, left!),
            "left from the first column must not leak into the previous row");
        Assert.IsNotNull(GetControl(grid, NavigationDirection.Right, firstOfRow, wrap: false));
    }

    private static NovaVirtualizingGrid CreateGrid(int count, Rect viewport)
    {
        var items = new ObservableCollection<int>(Enumerable.Range(0, count));
        var owner = new ItemsControl { ItemsSource = items };
        var grid = new NovaVirtualizingGrid
        {
            TileWidth = TileWidth,
            TileHeight = TileHeight,
            Spacing = Spacing,
            BufferRows = 2,
        };

        var attach = typeof(VirtualizingPanel).GetMethod(
            "Attach", BindingFlags.Instance | BindingFlags.NonPublic);
        Assert.IsNotNull(attach, "VirtualizingPanel.Attach is required");
        attach.Invoke(grid, new object[] { owner });
        grid.SetViewportForTest(viewport);
        return grid;
    }

    private static Control ScrollIntoView(Control grid, int index)
    {
        var method = typeof(NovaVirtualizingGrid).GetMethod(
            "ScrollIntoView", BindingFlags.Instance | BindingFlags.NonPublic);
        Assert.IsNotNull(method, "ScrollIntoView override is required");
        var result = method.Invoke(grid, new object[] { index }) as Control;
        Assert.IsNotNull(result, $"index {index} was not realized");
        return result;
    }

    private static Control? GetControl(
        Control grid, NavigationDirection direction, Control? from, bool wrap)
    {
        var method = typeof(NovaVirtualizingGrid).GetMethod(
            "GetControl", BindingFlags.Instance | BindingFlags.NonPublic);
        Assert.IsNotNull(method, "GetControl override is required");
        return method.Invoke(grid, new object?[] { direction, from, wrap })
            as Control;
    }

    private static Control? ContainerFrom(Control grid, int index)
    {
        var method = typeof(NovaVirtualizingGrid).GetMethod(
            "ContainerFromIndex", BindingFlags.Instance | BindingFlags.NonPublic);
        Assert.IsNotNull(method, "ContainerFromIndex override is required");
        return method.Invoke(grid, new object[] { index }) as Control;
    }

    private static int IndexOf(Control grid, Control container)
    {
        var method = typeof(NovaVirtualizingGrid).GetMethod(
            "IndexFromContainer", BindingFlags.Instance | BindingFlags.NonPublic);
        Assert.IsNotNull(method, "IndexFromContainer override is required");
        return (int)method.Invoke(grid, new object[] { container })!;
    }
}

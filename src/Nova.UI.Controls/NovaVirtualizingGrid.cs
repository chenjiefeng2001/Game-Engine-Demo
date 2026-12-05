using System.Collections.Specialized;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;

namespace Nova.UI.Controls;

/// <summary>
/// Fixed-tile virtualizing grid used by the asset card browser. Only the tiles
/// that intersect the effective viewport (plus a small row buffer) are realized;
/// the rest of the catalog stays as data. The item-container protocol mirrors
/// <see cref="VirtualizingStackPanel"/>: containers are created/recycled through
/// <see cref="VirtualizingPanel.ItemContainerGenerator"/> and removed from the
/// realized list before <c>ClearItemContainer</c> runs.
/// </summary>
public class NovaVirtualizingGrid : VirtualizingPanel
{
    public static readonly StyledProperty<double> TileWidthProperty =
        AvaloniaProperty.Register<NovaVirtualizingGrid, double>(nameof(TileWidth), 96d);

    public static readonly StyledProperty<double> TileHeightProperty =
        AvaloniaProperty.Register<NovaVirtualizingGrid, double>(nameof(TileHeight), 82d);

    public static readonly StyledProperty<double> SpacingProperty =
        AvaloniaProperty.Register<NovaVirtualizingGrid, double>(nameof(Spacing), 8d);

    public static readonly StyledProperty<int> BufferRowsProperty =
        AvaloniaProperty.Register<NovaVirtualizingGrid, int>(nameof(BufferRows), 2);

    private static readonly AttachedProperty<object?> RecycleKeyProperty =
        AvaloniaProperty.RegisterAttached<NovaVirtualizingGrid, Control, object?>(
            "RecycleKey");

    private static readonly object s_itemIsItsOwnContainer = new();

    private readonly Dictionary<int, Control> _realized = new();
    private readonly Dictionary<Control, int> _indexByControl = new();
    private readonly List<int> _recycleScratch = new();
    private Dictionary<object, Stack<Control>>? _recyclePool;
    private int _columns = 1;
    private int _firstRealizedIndex = -1;
    private int _lastRealizedIndex = -1;
    private double _extentHeight;
    private Rect _viewport;
    private bool _isInLayout;
    private Control? _scrollToControl;
    private int _scrollToIndex = -1;

    static NovaVirtualizingGrid()
    {
        AffectsMeasure<NovaVirtualizingGrid>(
            TileWidthProperty, TileHeightProperty, SpacingProperty, BufferRowsProperty);
        AffectsArrange<NovaVirtualizingGrid>(
            TileWidthProperty, TileHeightProperty, SpacingProperty);
    }

    public NovaVirtualizingGrid()
    {
        Classes.Add(NovaControlClasses.VirtualizingGrid);
        EffectiveViewportChanged += OnEffectiveViewportChanged;
    }

    protected override Type StyleKeyOverride => typeof(Panel);

    public double TileWidth
    {
        get => GetValue(TileWidthProperty);
        set => SetValue(TileWidthProperty, value);
    }

    public double TileHeight
    {
        get => GetValue(TileHeightProperty);
        set => SetValue(TileHeightProperty, value);
    }

    public double Spacing
    {
        get => GetValue(SpacingProperty);
        set => SetValue(SpacingProperty, value);
    }

    /// <summary>Rows realized beyond the visible window to avoid edge flicker.</summary>
    public int BufferRows
    {
        get => GetValue(BufferRowsProperty);
        set => SetValue(BufferRowsProperty, value);
    }

    /// <summary>Columns derived from the last measure pass.</summary>
    public int Columns => _columns;

    /// <summary>Index of the first realized tile, or -1 when none is realized.</summary>
    public int FirstRealizedIndex => _realized.Count == 0 ? -1 : _firstRealizedIndex;

    /// <summary>Index of the last realized tile, or -1 when none is realized.</summary>
    public int LastRealizedIndex => _realized.Count == 0 ? -1 : _lastRealizedIndex;

    /// <summary>Number of currently realized tile containers.</summary>
    public int RealizedContainerCount => _realized.Count;

    protected override Size MeasureOverride(Size availableSize)
    {
        var items = Items;
        if (items.Count == 0)
        {
            RecycleAll();
            _columns = 1;
            _extentHeight = 0d;
            _firstRealizedIndex = -1;
            _lastRealizedIndex = -1;
            return default;
        }

        var tileWidth = EffectiveTileWidth;
        var tileHeight = EffectiveTileHeight;
        var spacing = EffectiveSpacing;
        var columns = NovaVirtualGridLayout.ColumnCount(availableSize.Width, tileWidth, spacing);
        var rows = (items.Count + columns - 1) / columns;
        var extentWidth = double.IsInfinity(availableSize.Width) ||
                          double.IsNaN(availableSize.Width) ||
                          availableSize.Width <= 0d
            ? columns * tileWidth + (columns - 1) * spacing
            : availableSize.Width;
        var extentHeight = rows * tileHeight + (rows - 1) * spacing;
        _extentHeight = extentHeight;

        var viewport = ResolveViewport(availableSize, extentWidth, extentHeight);
        var layout = NovaVirtualGridLayout.Solve(
            items.Count,
            availableSize.Width,
            viewport.Top,
            viewport.Height,
            tileWidth,
            tileHeight,
            spacing,
            BufferRows);

        _columns = layout.Columns;
        _firstRealizedIndex = layout.FirstIndex;
        _lastRealizedIndex = layout.LastIndex;

        var keepScrollIndex = _scrollToIndex;
        if (keepScrollIndex >= layout.FirstIndex && keepScrollIndex <= layout.LastIndex)
        {
            keepScrollIndex = -1;
            _scrollToIndex = -1;
            _scrollToControl = null;
        }

        _isInLayout = true;
        try
        {
            RecycleOutside(layout.FirstIndex, layout.LastIndex, keepScrollIndex);
            for (var index = layout.FirstIndex; index <= layout.LastIndex; index++)
            {
                var control = GetOrCreate(items, index);
                _realized[index] = control;
                control.Measure(new Size(tileWidth, tileHeight));
            }

            // The scroll target is kept realized across the viewport update that
            // BringIntoView is about to trigger.
            if (keepScrollIndex >= 0 && keepScrollIndex < items.Count &&
                !_realized.ContainsKey(keepScrollIndex))
            {
                _realized[keepScrollIndex] = GetOrCreate(items, keepScrollIndex);
                _realized[keepScrollIndex].Measure(new Size(tileWidth, tileHeight));
                if (_firstRealizedIndex < 0)
                {
                    _firstRealizedIndex = keepScrollIndex;
                    _lastRealizedIndex = keepScrollIndex;
                }
            }

            return new Size(layout.ExtentWidth, layout.ExtentHeight);
        }
        finally
        {
            _isInLayout = false;
        }
    }

    protected override Size ArrangeOverride(Size finalSize)
    {
        if (_realized.Count == 0)
            return finalSize;

        var tileWidth = EffectiveTileWidth;
        var tileHeight = EffectiveTileHeight;
        var spacing = EffectiveSpacing;
        var columns = NovaVirtualGridLayout.ColumnCount(finalSize.Width, tileWidth, spacing);
        if (columns != _columns)
            _columns = columns;

        var pitchX = tileWidth + spacing;
        var pitchY = tileHeight + spacing;

        foreach (var pair in _realized)
        {
            var column = pair.Key % columns;
            var row = pair.Key / columns;
            pair.Value.Arrange(new Rect(
                column * pitchX,
                row * pitchY,
                tileWidth,
                tileHeight));
        }

        return finalSize;
    }

    protected override void OnItemsChanged(
        IReadOnlyList<object?> items, NotifyCollectionChangedEventArgs e)
    {
        // The catalog projection rebuilds the card list in one clear/add pass;
        // recycling everything and re-realizing from the viewport is both
        // cheaper and safer than trying to preserve containers across the reset.
        RecycleAll();
        InvalidateMeasure();
    }

    protected override void OnItemsControlChanged(ItemsControl? oldValue)
    {
        base.OnItemsControlChanged(oldValue);
        _realized.Clear();
        _indexByControl.Clear();
        _recyclePool = null;
        _scrollToControl = null;
        _scrollToIndex = -1;
        _columns = 1;
        _firstRealizedIndex = -1;
        _lastRealizedIndex = -1;
        _extentHeight = 0d;
        _viewport = default;
    }

    protected override Control? ScrollIntoView(int index)
    {
        if (_isInLayout || index < 0 || index >= Items.Count || !IsEffectivelyVisible)
            return null;

        var tileWidth = EffectiveTileWidth;
        var tileHeight = EffectiveTileHeight;
        var spacing = EffectiveSpacing;
        var control = GetOrCreate(Items, index);
        _realized[index] = control;

        var columns = Math.Max(1, _columns);
        var column = index % columns;
        var row = index / columns;
        control.Measure(new Size(tileWidth, tileHeight));
        control.Arrange(new Rect(
            column * (tileWidth + spacing),
            row * (tileHeight + spacing),
            tileWidth,
            tileHeight));

        _scrollToControl = control;
        _scrollToIndex = index;
        control.BringIntoView();
        return control;
    }

    protected override Control? ContainerFromIndex(int index)
    {
        if (index < 0 || index >= Items.Count)
            return null;
        if (_realized.TryGetValue(index, out var realized))
            return realized;
        if (_scrollToIndex == index)
            return _scrollToControl;
        if (Items[index] is Control own &&
            own.GetValue(RecycleKeyProperty) == s_itemIsItsOwnContainer)
        {
            return own;
        }

        return null;
    }

    protected override int IndexFromContainer(Control container)
    {
        if (_indexByControl.TryGetValue(container, out var index))
            return index;
        if (container == _scrollToControl)
            return _scrollToIndex;
        return -1;
    }

    protected override IEnumerable<Control>? GetRealizedContainers()
        => _realized.Values;

    protected override IInputElement? GetControl(
        NavigationDirection direction, IInputElement? from, bool wrap)
    {
        var count = Items.Count;
        if (count == 0)
            return null;

        var fromControl = from as Control;
        if (fromControl is null &&
            direction is not NavigationDirection.First and not NavigationDirection.Last)
        {
            return null;
        }

        var columns = Math.Max(1, _columns);
        var fromIndex = fromControl is not null ? IndexFromContainer(fromControl) : -1;
        var toIndex = fromIndex;

        switch (direction)
        {
            case NavigationDirection.First:
                toIndex = 0;
                break;
            case NavigationDirection.Last:
                toIndex = count - 1;
                break;
            case NavigationDirection.Next:
                toIndex = fromIndex + 1;
                break;
            case NavigationDirection.Previous:
                toIndex = fromIndex - 1;
                break;
            case NavigationDirection.Left:
                if (fromIndex >= 0 && fromIndex % columns != 0)
                    toIndex = fromIndex - 1;
                break;
            case NavigationDirection.Right:
                if (fromIndex >= 0 && fromIndex % columns != columns - 1)
                    toIndex = fromIndex + 1;
                break;
            case NavigationDirection.Up:
                if (fromIndex >= columns)
                    toIndex = fromIndex - columns;
                break;
            case NavigationDirection.Down:
                if (fromIndex >= 0 && fromIndex + columns < count)
                    toIndex = fromIndex + columns;
                break;
            default:
                return null;
        }

        if (toIndex == fromIndex)
            return from;

        if (toIndex < 0 || toIndex >= count)
        {
            if (!wrap)
                return null;
            toIndex = toIndex < 0 ? count - 1 : 0;
        }

        return toIndex == fromIndex ? from : ScrollIntoView(toIndex);
    }

    internal void SetViewportForTest(Rect viewport)
    {
        _viewport = viewport;
        InvalidateMeasure();
    }

    private void OnEffectiveViewportChanged(
        object? sender, EffectiveViewportChangedEventArgs e)
    {
        var bounds = Bounds.Size;
        var viewport = bounds.Width > 0d && bounds.Height > 0d
            ? e.EffectiveViewport.Intersect(new Rect(bounds))
            : e.EffectiveViewport;

        if (viewport != _viewport)
        {
            _viewport = viewport;
            InvalidateMeasure();
        }
    }

    private Rect ResolveViewport(
        Size availableSize, double extentWidth, double extentHeight)
    {
        var bounds = Bounds.Size;
        var extent = new Rect(0d, 0d, extentWidth, extentHeight);
        var limit = bounds.Width > 0d && bounds.Height > 0d ? new Rect(bounds) : extent;
        if (_viewport.Width > 0d && _viewport.Height > 0d)
        {
            var intersection = _viewport.Intersect(limit);
            if (intersection.Width > 0d && intersection.Height > 0d)
                return intersection;
        }

        // Before the first effective-viewport notification the scroll viewer
        // measures us with an infinite height; realizing nothing is correct,
        // but a finite viewport-sized measure should still show a first page.
        var fallbackHeight = double.IsInfinity(availableSize.Height) ? 0d : availableSize.Height;
        return new Rect(0d, 0d, extent.Width, fallbackHeight);
    }

    private void RecycleOutside(int firstIndex, int lastIndex, int keepIndex)
    {
        _recycleScratch.Clear();
        foreach (var pair in _realized)
        {
            if (pair.Key == keepIndex)
                continue;
            if (pair.Key < firstIndex || pair.Key > lastIndex)
                _recycleScratch.Add(pair.Key);
        }

        foreach (var index in _recycleScratch)
            Recycle(index);
    }

    private void RecycleAll()
    {
        if (_realized.Count == 0)
        {
            _scrollToControl = null;
            _scrollToIndex = -1;
            return;
        }

        _recycleScratch.Clear();
        _recycleScratch.AddRange(_realized.Keys);
        foreach (var index in _recycleScratch)
            Recycle(index);
        _recycleScratch.Clear();
        _scrollToControl = null;
        _scrollToIndex = -1;
    }

    private void Recycle(int index)
    {
        if (!_realized.Remove(index, out var control))
            return;
        _indexByControl.Remove(control);

        if (ReferenceEquals(_scrollToControl, control))
        {
            _scrollToControl = null;
            _scrollToIndex = -1;
        }

        var recycleKey = control.GetValue(RecycleKeyProperty);
        if (recycleKey is null || ReferenceEquals(recycleKey, s_itemIsItsOwnContainer))
        {
            RemoveInternalChild(control);
            return;
        }

        ItemContainerGenerator?.ClearItemContainer(control);
        PushToRecyclePool(recycleKey, control);
        control.SetCurrentValue(Visual.IsVisibleProperty, false);
    }

    private Control GetOrCreate(IReadOnlyList<object?> items, int index)
    {
        if (_realized.TryGetValue(index, out var existing))
            return existing;

        var generator = ItemContainerGenerator!;
        var item = items[index];

        if (!generator.NeedsContainer(item, index, out var recycleKey))
            return GetItemAsOwnContainer(item, index);

        if (recycleKey is not null &&
            _recyclePool?.TryGetValue(recycleKey, out var pool) == true &&
            pool.Count > 0)
        {
            var recycled = pool.Pop();
            recycled.SetCurrentValue(Visual.IsVisibleProperty, true);
            generator.PrepareItemContainer(recycled, item, index);
            generator.ItemContainerPrepared(recycled, item, index);
            _indexByControl[recycled] = index;
            return recycled;
        }

        var container = generator.CreateContainer(item, index, recycleKey);
        container.SetValue(RecycleKeyProperty, recycleKey);
        generator.PrepareItemContainer(container, item, index);
        AddInternalChild(container);
        generator.ItemContainerPrepared(container, item, index);
        _indexByControl[container] = index;
        return container;
    }

    private Control GetItemAsOwnContainer(object? item, int index)
    {
        var control = (Control)item!;
        var generator = ItemContainerGenerator!;
        if (!control.IsSet(RecycleKeyProperty))
        {
            generator.PrepareItemContainer(control, control, index);
            AddInternalChild(control);
            control.SetValue(RecycleKeyProperty, s_itemIsItsOwnContainer);
            generator.ItemContainerPrepared(control, item, index);
        }

        control.SetCurrentValue(Visual.IsVisibleProperty, true);
        _indexByControl[control] = index;
        return control;
    }

    private void PushToRecyclePool(object recycleKey, Control control)
    {
        _recyclePool ??= new Dictionary<object, Stack<Control>>();
        if (!_recyclePool.TryGetValue(recycleKey, out var pool))
        {
            pool = new Stack<Control>();
            _recyclePool.Add(recycleKey, pool);
        }

        pool.Push(control);
    }

    private double EffectiveTileWidth => Math.Max(24d, TileWidth);
    private double EffectiveTileHeight => Math.Max(24d, TileHeight);
    private double EffectiveSpacing => Math.Max(0d, Spacing);
}

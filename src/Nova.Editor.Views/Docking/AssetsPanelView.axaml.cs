using System.Collections.Specialized;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using Nova.Editor.Services.Assets;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Avalonia;
using Nova.UI.Avalonia.Docking;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.Docking;

/// <summary>
/// Asset browser view: folder tree plus a responsive card grid with search,
/// sort, zoom, preview, import, guarded move/CRUD and keyboard selection. Cards
/// publish the shared drag payload consumed by the hierarchy and inspector.
/// </summary>
public partial class AssetsPanelView : UserControl, IDockPanelView
{
    private const double DragThreshold = 4d;

    private Point _dragOrigin;
    private AssetCardViewModel? _dragCard;
    private bool _dragArmed;
    private bool _disposed;
    private bool _syncingSelection;
    private FileSystemWatcher? _watcher;
    private Bitmap? _materialPreviewBitmap;
    private bool _previewDragging;
    private double _previewDragStartX;
    private double _previewDragStartYaw;
    private long _previewLastRenderTicks;
    private DispatcherTimer? _watchDebounce;
    private double _wideTreeWidth = 150d;
    private double _widePreviewWidth = 240d;
    private bool _treeCollapsedByWidth;
    private bool _previewCollapsedByWidth;

    public AssetsPanelView() => InitializeComponent();

    /// <summary>Reveals the search box after an Inspector Browse request.</summary>
    public void FocusSearch()
    {
        if (_disposed) return;
        AssetsSearchBox.Focus();
        AssetsSearchBox.SelectAll();
    }

    public AssetsPanelView(EditorShellViewModel viewModel) : this()
    {
        ViewModel = viewModel;
        DataContext = viewModel.Assets;

        NovaAutomation.SetName(AssetsTree, "panel.assets.title");
        NovaAutomation.SetHelpText(AssetsTree, "panel.assets.help");
        NovaAutomation.SetAutomationId(AssetsTree, "nova.assets.tree");
        NovaAutomation.SetAutomationId(AssetsTitleText, "nova.assets.title");
        NovaAutomation.SetAutomationId(AssetsFooterText, "nova.assets.footer");
        NovaAutomation.SetAutomationId(AssetsSearchBox, "nova.assets.search");
        NovaAutomation.SetName(AssetsSearchBox, "assets.search.watermark");
        NovaAutomation.SetAutomationId(AssetsZoomSlider, "nova.assets.zoom");
        NovaAutomation.SetName(AssetsZoomSlider, "assets.zoom");
        NovaAutomation.SetAutomationId(AssetsImportButton, "nova.assets.import");
        NovaAutomation.SetName(AssetsImportButton, "assets.import");
        NovaAutomation.SetAutomationId(AssetsRefreshButton, "nova.assets.refresh");
        NovaAutomation.SetName(AssetsRefreshButton, "assets.refresh");
        NovaAutomation.SetAutomationId(AssetsAssignButton, "nova.assets.assign");
        NovaAutomation.SetName(AssetsAssignButton, "assets.assign");
        NovaAutomation.SetAutomationId(AssetsSortBox, "nova.assets.sort");
        NovaAutomation.SetName(AssetsSortBox, "assets.sort");
        NovaAutomation.SetAutomationId(AssetsMoreButton, "nova.assets.more");
        NovaAutomation.SetName(AssetsMoreButton, "assets.more");
        NovaAutomation.SetAutomationId(AssetsCreateFolderButton, "nova.assets.create-folder");
        NovaAutomation.SetName(AssetsCreateFolderButton, "assets.create-folder");
        NovaAutomation.SetAutomationId(AssetsRenameButton, "nova.assets.rename");
        NovaAutomation.SetName(AssetsRenameButton, "assets.rename");
        NovaAutomation.SetAutomationId(AssetsReimportButton, "nova.assets.reimport");
        NovaAutomation.SetName(AssetsReimportButton, "assets.reimport");
        NovaAutomation.SetAutomationId(AssetsDeleteButton, "nova.assets.delete");
        NovaAutomation.SetName(AssetsDeleteButton, "assets.delete");
        NovaAutomation.SetAutomationId(AssetsBodyGrid, "nova.assets.body");
        NovaAutomation.SetAutomationId(AssetsTreeSplitter, "nova.assets.tree.splitter");
        NovaAutomation.SetAutomationId(AssetsPreviewSplitter, "nova.assets.preview.splitter");
        NovaAutomation.SetAutomationId(AssetsPreviewTitle, "nova.assets.preview.title");
        NovaAutomation.SetAutomationId(AssetsPreviewEmpty, "nova.assets.preview.empty");
        NovaAutomation.SetLiveSetting(AssetsFooterText, AutomationLiveSetting.Polite);
        NovaAutomation.SetLiveSetting(AssetsTitleText, AutomationLiveSetting.Off);

        AssetsGrid.AddHandler(PointerPressedEvent, OnGridPointerPressed, RoutingStrategies.Tunnel);
        AssetsGrid.AddHandler(PointerMovedEvent, OnGridPointerMoved, RoutingStrategies.Tunnel);
        AssetsGrid.AddHandler(PointerReleasedEvent, OnGridPointerReleased, RoutingStrategies.Tunnel);
        viewModel.Assets.SelectedCards.CollectionChanged += OnSelectedCardsChanged;
        viewModel.Assets.CopyTextRequested += OnCopyTextRequested;
        viewModel.Assets.RevealRequested += OnRevealRequested;
        viewModel.Assets.PropertyChanged += OnAssetsPropertyChanged;
        SizeChanged += OnAssetsPanelSizeChanged;

        // The folder tree is a filesystem snapshot; reading it must never block
        // startup. The first scan is the one async catalog scan for this panel.
        Dispatcher.UIThread.Post(
            () => _ = ViewModel?.Assets.RebuildAsync(),
            DispatcherPriority.Background);
        StartWatcher();
    }

    public EditorShellViewModel? ViewModel { get; }

    public AssetBrowserViewModel? Assets => ViewModel?.Assets;

    public string Title => NovaStrings.Get("panel.assets.title");

    Control IDockPanelView.Content => this;

    public void Dispose()
    {
        if (_disposed)
            return;

        _disposed = true;
        _watchDebounce?.Stop();
        _watchDebounce = null;
        _watcher?.Dispose();
        _watcher = null;
        SizeChanged -= OnAssetsPanelSizeChanged;
        if (ViewModel is { } viewModel)
        {
            viewModel.Assets.SelectedCards.CollectionChanged -= OnSelectedCardsChanged;
            viewModel.Assets.CopyTextRequested -= OnCopyTextRequested;
            viewModel.Assets.RevealRequested -= OnRevealRequested;
            viewModel.Assets.PropertyChanged -= OnAssetsPropertyChanged;
        }
        _materialPreviewBitmap?.Dispose();
        _materialPreviewBitmap = null;
        DataContext = null;
    }

    private void StartWatcher()
    {
        if (Assets is not { HasRoot: true } assets)
            return;

        try
        {
            _watcher = new FileSystemWatcher(assets.RootPath)
            {
                IncludeSubdirectories = true,
                NotifyFilter = NotifyFilters.FileName
                               | NotifyFilters.DirectoryName
                               | NotifyFilters.LastWrite
                               | NotifyFilters.Size,
                EnableRaisingEvents = true,
            };
            _watcher.Changed += OnFileSystemChanged;
            _watcher.Created += OnFileSystemChanged;
            _watcher.Deleted += OnFileSystemChanged;
            _watcher.Renamed += OnFileSystemRenamed;
            _watchDebounce = new DispatcherTimer(
                TimeSpan.FromMilliseconds(350),
                DispatcherPriority.Background,
                (_, _) =>
                {
                    _watchDebounce?.Stop();
                    if (!_disposed)
                        _ = ViewModel?.Assets.RebuildAsync();
                });
        }
        catch (Exception ex) when (ex is IOException
                                       or UnauthorizedAccessException
                                       or ArgumentException)
        {
            _watcher?.Dispose();
            _watcher = null;
        }
    }

    private void OnFileSystemChanged(object sender, FileSystemEventArgs e)
        => ScheduleWatcherRefresh();

    private void OnFileSystemRenamed(object sender, RenamedEventArgs e)
        => ScheduleWatcherRefresh();

    private void ScheduleWatcherRefresh()
    {
        if (_disposed || _watchDebounce is null)
            return;
        Dispatcher.UIThread.Post(() =>
        {
            if (_disposed || _watchDebounce is null)
                return;
            _watchDebounce.Stop();
            _watchDebounce.Start();
        });
    }

    private void OnAssetsPanelSizeChanged(object? sender, SizeChangedEventArgs e)
    {
        var width = e.NewSize.Width;
        if (width <= 0d)
            return;

        if (width < 520d && !_previewCollapsedByWidth)
        {
            _widePreviewWidth = AssetsBodyGrid.ColumnDefinitions[4].Width.Value;
            AssetsBodyGrid.ColumnDefinitions[4].Width = new GridLength(0d);
            _previewCollapsedByWidth = true;
        }
        else if (width >= 520d && _previewCollapsedByWidth)
        {
            AssetsBodyGrid.ColumnDefinitions[4].Width = new GridLength(
                Math.Max(160d, _widePreviewWidth));
            _previewCollapsedByWidth = false;
        }

        if (width < 340d && !_treeCollapsedByWidth)
        {
            _wideTreeWidth = AssetsBodyGrid.ColumnDefinitions[0].Width.Value;
            AssetsBodyGrid.ColumnDefinitions[0].Width = new GridLength(0d);
            _treeCollapsedByWidth = true;
        }
        else if (width >= 340d && _treeCollapsedByWidth)
        {
            AssetsBodyGrid.ColumnDefinitions[0].Width = new GridLength(
                Math.Max(110d, _wideTreeWidth));
            _treeCollapsedByWidth = false;
        }
    }

    private void OnAssetsTreeSplitterDragDelta(object? sender, VectorEventArgs e)
    {
        var column = AssetsBodyGrid.ColumnDefinitions[0];
        column.Width = new GridLength(Math.Clamp(
            column.Width.Value + e.Vector.X, 110d, 340d));
    }

    private void OnAssetsPreviewSplitterDragDelta(object? sender, VectorEventArgs e)
    {
        var column = AssetsBodyGrid.ColumnDefinitions[4];
        column.Width = new GridLength(Math.Clamp(
            column.Width.Value - e.Vector.X, 160d, 420d));
    }

    private void OnFolderToggleClick(object? sender, RoutedEventArgs e)
    {
        if (sender is Control { DataContext: AssetRowViewModel folder })
        {
            Assets?.ToggleFolder(folder);
            e.Handled = true;
        }
    }

    private void OnGridSelectionChanged(object? sender, SelectionChangedEventArgs e)
    {
        if (_syncingSelection || Assets is not { } assets)
            return;

        var selected = AssetsGrid.SelectedItems?
            .OfType<AssetCardViewModel>()
            .ToArray() ?? [];
        assets.SetSelectedCards(selected, AssetsGrid.SelectedItem as AssetCardViewModel);
    }

    private void OnSelectedCardsChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        if (_syncingSelection || Assets is not { } assets)
            return;

        _syncingSelection = true;
        try
        {
            if (AssetsGrid.SelectedItems is { } selected)
            {
                selected.Clear();
                foreach (var card in assets.SelectedCards)
                    selected.Add(card);
            }
        }
        finally
        {
            _syncingSelection = false;
        }
    }

    private void OnGridKeyDown(object? sender, KeyEventArgs e)
    {
        if (Assets is not { } assets)
            return;

        if (e.Key == Key.C && e.KeyModifiers.HasFlag(KeyModifiers.Control))
        {
            if (assets.CopySelectedPathCommand.CanExecute(null))
                assets.CopySelectedPathCommand.Execute(null);
            e.Handled = true;
            return;
        }

        if (e.Key != Key.Enter)
            return;

        if (assets.SelectedCard is { IsFolder: true } folder)
            assets.Activate(folder);
        else if (assets.AssignSelectedCommand.CanExecute(null))
            assets.AssignSelectedCommand.Execute(null);

        e.Handled = true;
    }

    private async void OnCopyTextRequested(string text)
    {
        try
        {
            var clipboard = TopLevel.GetTopLevel(this)?.Clipboard;
            if (clipboard is not null)
                await clipboard.SetTextAsync(text);
        }
        catch
        {
            // Clipboard access can fail on a locked-down desktop.
        }
    }

    private void OnRevealRequested(string path)
    {
        try
        {
            var fullPath = Path.GetFullPath(path);
            Process.Start(new ProcessStartInfo("explorer.exe", $"/select,\"{fullPath}\"")
            {
                UseShellExecute = true,
            });
        }
        catch (Exception ex)
        {
            ViewModel?.Workspace.Log.Warning(NovaStrings.Format(
                "assets.reveal.failed", ex.Message));
        }
    }

    /// <summary>
    /// Material preview bitmaps are created here, in the view layer that owns
    /// the render interface; the view model only carries raw GL rows. The
    /// previous surface is released after the compositor can have drained it.
    /// </summary>
    private void OnAssetsPropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (_disposed || e.PropertyName != nameof(AssetBrowserViewModel.MaterialPreview) ||
            sender is not AssetBrowserViewModel assets)
            return;

        var previous = _materialPreviewBitmap;
        _materialPreviewBitmap = assets.MaterialPreview is { } preview
            ? SceneViewportViewModel.CreatePreviewBitmap(
                preview.Width, preview.Height, preview.Rgba)
            : null;
        AssetsMaterialPreview.Source = _materialPreviewBitmap;
        if (previous is not null && !ReferenceEquals(previous, _materialPreviewBitmap))
            Dispatcher.UIThread.Post(() => previous.Dispose());
    }

    // Dragging the preview image orbits the sphere (0.5 degrees per pixel);
    // re-renders are throttled to ~60 Hz so a fast drag cannot flood the
    // native fetch queue.
    private void OnMaterialPreviewPressed(object? sender, PointerPressedEventArgs e)
    {
        if (Assets is null || !e.GetCurrentPoint(AssetsMaterialPreview)
                .Properties.IsLeftButtonPressed)
            return;
        _previewDragging = true;
        _previewDragStartX = e.GetPosition(AssetsMaterialPreview).X;
        _previewDragStartYaw = Assets.MaterialPreviewYaw;
        e.Pointer.Capture(AssetsMaterialPreview);
        e.Handled = true;
    }

    private void OnMaterialPreviewMoved(object? sender, PointerEventArgs e)
    {
        if (!_previewDragging || Assets is null)
            return;
        var now = Stopwatch.GetTimestamp();
        if (now - _previewLastRenderTicks < Stopwatch.Frequency / 60)
            return;
        _previewLastRenderTicks = now;
        var dx = e.GetPosition(AssetsMaterialPreview).X - _previewDragStartX;
        Assets.MaterialPreviewYaw = _previewDragStartYaw + dx * 0.5d;
        Assets.RefreshMaterialPreview();
        e.Handled = true;
    }

    private void OnMaterialPreviewReleased(object? sender, PointerReleasedEventArgs e)
    {
        if (!_previewDragging || Assets is null)
            return;
        _previewDragging = false;
        e.Pointer.Capture(null);
        var dx = e.GetPosition(AssetsMaterialPreview).X - _previewDragStartX;
        Assets.MaterialPreviewYaw = _previewDragStartYaw + dx * 0.5d;
        Assets.RefreshMaterialPreview();
        e.Handled = true;
    }

    private void OnGridPointerPressed(object? sender, PointerPressedEventArgs e)
    {
        if (!e.GetCurrentPoint(AssetsGrid).Properties.IsLeftButtonPressed)
            return;

        _dragCard = FindCard(e.Source);
        // Folder cards are navigation targets, not movable catalog records.
        _dragArmed = _dragCard is { IsFolder: false };
        _dragOrigin = e.GetPosition(AssetsGrid);
        if (_dragCard is not null && !_dragCard.IsSelected)
            Assets?.SelectCard(_dragCard);
    }

    private void OnGridPointerMoved(object? sender, PointerEventArgs e)
    {
        if (!_dragArmed
            || _dragCard is null
            || !e.GetCurrentPoint(AssetsGrid).Properties.IsLeftButtonPressed)
        {
            return;
        }

        var delta = e.GetPosition(AssetsGrid) - _dragOrigin;
        if (Math.Abs(delta.X) < DragThreshold && Math.Abs(delta.Y) < DragThreshold)
            return;

        _dragArmed = false;
        var data = new DataObject();
        data.Set(AssetBrowserViewModel.DragFormat, _dragCard.DragPayload);
        _ = DragDrop.DoDragDrop(e, data, DragDropEffects.Copy);
    }

    private void OnGridPointerReleased(object? sender, PointerReleasedEventArgs e)
    {
        _dragArmed = false;
        _dragCard = null;
    }

    private void OnGridDoubleTapped(object? sender, TappedEventArgs e)
    {
        if (FindCard(e.Source) is { IsFolder: true } card)
            Assets?.Activate(card);
    }

    private async void OnImportClick(object? sender, RoutedEventArgs e)
    {
        if (Assets is null || TopLevel.GetTopLevel(this)?.StorageProvider is not { } storage)
            return;

        var files = await storage.OpenFilePickerAsync(new FilePickerOpenOptions
        {
            Title = NovaStrings.Get("assets.import"),
            AllowMultiple = true,
            FileTypeFilter = AssetCatalog.ImportableExtensions
                .Select(extension => new FilePickerFileType(
                    extension.TrimStart('.').ToUpperInvariant())
                {
                    Patterns = ["*" + extension],
                })
                .ToArray(),
        });
        var paths = files
            .Select(file => file.TryGetLocalPath())
            .Where(path => !string.IsNullOrEmpty(path))
            .Cast<string>()
            .ToArray();
        if (paths.Length > 0)
            await Assets.ImportAsync(paths);
    }

    private void OnGridDragOver(object? sender, DragEventArgs e)
    {
        if (Assets is null || !e.Data.Contains(AssetBrowserViewModel.DragFormat))
            return;

        var target = FindCard(e.Source);
        if (target is not { IsFolder: true } || target.RelativePath.Length == 0)
        {
            e.DragEffects = DragDropEffects.None;
            return;
        }

        e.DragEffects = DragDropEffects.Move;
        e.Handled = true;
    }

    private void OnGridDrop(object? sender, DragEventArgs e)
    {
        if (Assets is null || !e.Data.Contains(AssetBrowserViewModel.DragFormat))
            return;

        var target = FindCard(e.Source);
        if (target is not { IsFolder: true })
            return;

        var payload = e.Data.Get(AssetBrowserViewModel.DragFormat) as string;
        if (string.IsNullOrEmpty(payload))
            return;

        const string prefix = AssetBrowserViewModel.DragFormat + ":";
        var relative = payload.StartsWith(prefix, StringComparison.Ordinal)
            ? payload[prefix.Length..]
            : payload;
        Assets.MoveAsset(relative, target.RelativePath);
        e.DragEffects = DragDropEffects.Move;
        e.Handled = true;
    }

    private static AssetCardViewModel? FindCard(object? source)
    {
        var control = source as Control;
        while (control is not null)
        {
            if (control.DataContext is AssetCardViewModel card)
                return card;
            control = control.Parent as Control;
        }

        return null;
    }
}

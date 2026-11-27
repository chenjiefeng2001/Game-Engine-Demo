using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Avalonia;
using Nova.UI.Avalonia.Docking;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.Docking;

/// <summary>
/// Read-only asset browser: folder tree plus a responsive card grid with search
/// and zoom. Cards publish a text drag payload; there is no editor drop target
/// yet, so starting a drag never mutates disk or the scene.
/// </summary>
public partial class AssetsPanelView : UserControl, IDockPanelView
{
    private const double DragThreshold = 4d;

    private Point _dragOrigin;
    private AssetCardViewModel? _dragCard;
    private bool _dragArmed;
    private bool _disposed;

    public AssetsPanelView() => InitializeComponent();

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
        NovaAutomation.SetAutomationId(AssetsPreviewTitle, "nova.assets.preview.title");
        NovaAutomation.SetAutomationId(AssetsPreviewEmpty, "nova.assets.preview.empty");
        NovaAutomation.SetLiveSetting(AssetsFooterText, AutomationLiveSetting.Polite);
        NovaAutomation.SetLiveSetting(AssetsTitleText, AutomationLiveSetting.Off);

        AssetsGrid.AddHandler(PointerPressedEvent, OnGridPointerPressed, RoutingStrategies.Tunnel);
        AssetsGrid.AddHandler(PointerMovedEvent, OnGridPointerMoved, RoutingStrategies.Tunnel);
        AssetsGrid.AddHandler(PointerReleasedEvent, OnGridPointerReleased, RoutingStrategies.Tunnel);

        // The folder tree is a filesystem snapshot; reading it must never block
        // startup, so the first scan runs after the visual tree is up.
        Dispatcher.UIThread.Post(
            () => ViewModel?.Assets.Rebuild(),
            DispatcherPriority.Background);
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
        DataContext = null;
    }

    private void OnGridPointerPressed(object? sender, PointerPressedEventArgs e)
    {
        if (!e.GetCurrentPoint(AssetsGrid).Properties.IsLeftButtonPressed)
            return;

        _dragCard = FindCard(e.Source);
        _dragArmed = _dragCard is not null;
        _dragOrigin = e.GetPosition(AssetsGrid);
        if (_dragCard is not null)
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
        });
        var paths = files
            .Select(file => file.TryGetLocalPath())
            .Where(path => !string.IsNullOrEmpty(path))
            .Cast<string>()
            .ToArray();
        if (paths.Length > 0)
            Assets.Import(paths);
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

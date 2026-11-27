using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Nova.Editor.Services;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Avalonia;
using Nova.UI.Avalonia.Docking;
using Nova.UI.Controls;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.Docking;

public partial class InspectorPanelView : UserControl, IDockPanelView
{
    private readonly List<IDisposable> _bindings = [];
    private bool _disposed;

    public InspectorPanelView() => InitializeComponent();

    public InspectorPanelView(EditorShellViewModel viewModel) : this()
    {
        ViewModel = viewModel;
        DataContext = viewModel;
        _bindings.Add(NovaUiBinding.Bind(
            InspectorHeaderText,
            TextBlock.TextProperty,
            viewModel.Workspace.UiState,
            EditorUiIds.InspectorHeader,
            "text"));
        _bindings.Add(NovaUiBinding.Bind(
            InspectorTypeText,
            TextBlock.TextProperty,
            viewModel.Workspace.UiState,
            EditorUiIds.InspectorType,
            "text"));

        // The inspector header is a live region: selecting a different node is a
        // meaningful change that a screen-reader user should hear, but it must not
        // interrupt typing elsewhere, so it is polite.
        NovaAutomation.MarkStatus(InspectorHeaderText, AutomationLiveSetting.Polite);
        NovaAutomation.SetAutomationId(InspectorHeaderText, "nova.inspector.header");
        NovaAutomation.SetAutomationId(InspectorTypeText, "nova.inspector.type");
        NovaAutomation.SetName(InspectorHeaderText, "panel.inspector.title");
    }

    public EditorShellViewModel? ViewModel { get; }

    public string Title => NovaStrings.Get("panel.inspector.title");

    Control IDockPanelView.Content => this;

    public void Dispose()
    {
        if (_disposed)
            return;

        _disposed = true;
        foreach (var binding in _bindings)
            binding.Dispose();
        _bindings.Clear();
        DataContext = null;
    }

    private void OnTextCommitted(object? sender, string text)
    {
        if (sender is NovaTextField { DataContext: PropertyRowViewModel row })
            row.CommitText(text);
    }

    private void OnToggleComponentClick(object? sender, Avalonia.Interactivity.RoutedEventArgs e)
    {
        if (sender is Control { DataContext: InspectorComponentViewModel component })
            component.IsExpanded = !component.IsExpanded;
    }

    private void OnResetComponentClick(object? sender, Avalonia.Interactivity.RoutedEventArgs e)
    {
        if (sender is Control { DataContext: InspectorComponentViewModel component })
            component.Reset();
    }

    private void OnAddComponentClick(object? sender, Avalonia.Interactivity.RoutedEventArgs e)
    {
        if (sender is Control { DataContext: AddComponentEntryViewModel entry })
            ViewModel?.AddComponent(entry.TypeId);
    }

    private void OnApplyPrefabClick(object? sender, Avalonia.Interactivity.RoutedEventArgs e)
        => ViewModel?.ApplyPrefab();

    private void OnRevertPrefabClick(object? sender, Avalonia.Interactivity.RoutedEventArgs e)
        => ViewModel?.RevertPrefab();

    private void OnUnpackPrefabClick(object? sender, Avalonia.Interactivity.RoutedEventArgs e)
        => ViewModel?.UnpackPrefab();

    private static bool IsAssetDropTarget(PropertyRowViewModel row)
        => row.Key is "sprite.asset" or "mesh.asset"
            or "meshRenderer.mesh" or "meshRenderer.material";

    private void OnTextDragOver(object? sender, DragEventArgs e)
    {
        if (sender is Control { DataContext: PropertyRowViewModel row }
            && IsAssetDropTarget(row)
            && e.Data.Contains(AssetBrowserViewModel.DragFormat))
        {
            e.DragEffects = DragDropEffects.Copy;
            e.Handled = true;
            return;
        }

        e.DragEffects = DragDropEffects.None;
    }

    private void OnTextDrop(object? sender, DragEventArgs e)
    {
        if (sender is not Control { DataContext: PropertyRowViewModel row }
            || !IsAssetDropTarget(row)
            || !e.Data.Contains(AssetBrowserViewModel.DragFormat))
        {
            return;
        }

        var payload = e.Data.Get(AssetBrowserViewModel.DragFormat) as string;
        if (string.IsNullOrEmpty(payload))
            return;

        const string prefix = AssetBrowserViewModel.DragFormat + ":";
        var relative = payload.StartsWith(prefix, StringComparison.Ordinal)
            ? payload[prefix.Length..]
            : payload;
        row.CommitText(relative);
        e.Handled = true;
    }
}

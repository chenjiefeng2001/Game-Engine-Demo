using System.Collections.Specialized;
using System.ComponentModel;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.VisualTree;
using Nova.Editor.Services;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Avalonia;
using Nova.UI.Avalonia.Docking;
using Nova.UI.Controls;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.Docking;

public partial class InspectorPanelView : UserControl, IDockPanelView
{
    private EditorShellViewModel? _viewModel;
    private bool _disposed;
    private ComponentPopupState? _componentPopup;
    private readonly InspectorPopupState _popupState = new();
    private int _addComponentFocusIndex = -1;

    private sealed record ComponentPopupState(
        NovaFlyoutButton Owner,
        InspectorComponentViewModel Component);

    public InspectorPanelView() => InitializeComponent();

    public InspectorPanelView(EditorShellViewModel viewModel) : this()
    {
        ViewModel = viewModel;
        _viewModel = viewModel;
        DataContext = viewModel;
        viewModel.AddComponentRequested += OnAddComponentRequested;
        viewModel.PropertyChanged += OnViewModelPropertyChanged;
        viewModel.Components.CollectionChanged += OnInspectorComponentsChanged;
        // The header/type text is bound directly to the shell VM in XAML. A
        // second UiState binding here used to overwrite that binding and make
        // InspectorTitle/InspectorSubtitle notifications dead.

        // The inspector header is a live region: selecting a different node is a
        // meaningful change that a screen-reader user should hear, but it must not
        // interrupt typing elsewhere, so it is polite.
        NovaAutomation.MarkStatus(InspectorHeaderText, AutomationLiveSetting.Polite);
        NovaAutomation.SetAutomationId(InspectorHeaderText, "nova.inspector.header");
        NovaAutomation.SetAutomationId(InspectorTypeText, "nova.inspector.type");
        NovaAutomation.SetAutomationId(InspectorActiveToggle, "nova.inspector.active-self");
        NovaAutomation.SetName(InspectorActiveToggle, "inspector.entity.active-self");
        NovaAutomation.SetName(InspectorHeaderText, "panel.inspector.title");

        // The lock reason appears on runtime/save/shutdown transitions; announce
        // it politely without moving keyboard focus out of an editor.
        NovaAutomation.SetLiveSetting(InspectorLockText, AutomationLiveSetting.Polite);
    }

    public EditorShellViewModel? ViewModel { get; }

    public string Title => NovaStrings.Get("panel.inspector.title");

    Control IDockPanelView.Content => this;

    public void Dispose()
    {
        if (_disposed)
            return;

        _disposed = true;
        if (_viewModel is not null)
        {
            _viewModel.AddComponentRequested -= OnAddComponentRequested;
            _viewModel.PropertyChanged -= OnViewModelPropertyChanged;
            _viewModel.Components.CollectionChanged -= OnInspectorComponentsChanged;
        }
        _componentPopup = null;
        _popupState.CloseComponent();
        _popupState.CloseAddComponent();
        _viewModel = null;
        DataContext = null;
    }

    private void OnAddComponentRequested()
    {
        // The shell owns the reveal path when the panel is hidden or parked in a
        // background tab; opening a flyout on an invisible button would be lost.
        if (IsEffectivelyVisible)
            TryShowAddComponentFlyout();
    }

    /// <summary>
    /// Shell entry point used after the Inspector has been revealed. Returns
    /// false when the panel is not visible or has nothing to add.
    /// </summary>
    public bool TryShowAddComponentFlyout()
    {
        if (_disposed || !IsEffectivelyVisible)
            return false;

        var button = AddComponentButton;
        if (!button.IsEnabled || button.Flyout is null)
            return false;

        // Search is scoped to one popover session; a stale filter must not make
        // the button look permanently disabled after the component was added.
        if (_viewModel is not null)
            _viewModel.AddComponentSearchText = string.Empty;
        button.Flyout.ShowAt(button);
        AddComponentSearchBox.Focus();
        return true;
    }

    private void OnViewModelPropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (_disposed)
            return;

        if (e.PropertyName is nameof(EditorShellViewModel.InspectorTitle)
            or nameof(EditorShellViewModel.HasInspectorLock)
            or nameof(EditorShellViewModel.CanEditScene)
            or nameof(EditorShellViewModel.SelectedNode)
            or nameof(EditorShellViewModel.HasNoSelection))
        {
            ClosePopupsForInvalidTarget();
        }
    }

    private void OnInspectorComponentsChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        if (_disposed)
            return;

        if (_componentPopup is { } popup && _viewModel is not null
            && !_viewModel.Components.Contains(popup.Component))
        {
            HideComponentPopup();
        }
    }

    /// <summary>
    /// One popover at a time, keyed by the entity/component snapshot taken when
    /// it opened. A selection change, authoring lock, or target removal closes it
    /// instead of leaving commands pointed at stale state.
    /// </summary>
    private void ClosePopupsForInvalidTarget()
    {
        if (_viewModel is null)
            return;

        var selectedId = _viewModel.SelectedNode?.Id.Value;
        var targetStillExists = _componentPopup is { } popup
            && _viewModel.Components.Contains(popup.Component);
        if (_popupState.ShouldCloseComponent(
                selectedId,
                _viewModel.HasInspectorLock,
                _viewModel.CanEditScene,
                targetStillExists))
        {
            HideComponentPopup();
        }

        if (_popupState.ShouldCloseAddComponent(
                selectedId,
                _viewModel.HasInspectorLock,
                _viewModel.CanEditScene))
        {
            HideAddComponentPopup();
        }
    }

    private void OnComponentMenuOpened(object? sender, EventArgs e)
    {
        if (sender is not NovaFlyoutButton { DataContext: InspectorComponentViewModel component } button)
            return;

        HideAddComponentPopup();
        _popupState.OpenComponent(
            _viewModel?.SelectedNode?.Id.Value,
            component.ComponentType);
        _componentPopup = new ComponentPopupState(button, component);
    }

    private void OnComponentMenuClosed(object? sender, EventArgs e)
    {
        _popupState.CloseComponent();
        _componentPopup = null;
    }

    private void OnAddComponentFlyoutOpened(object? sender, EventArgs e)
    {
        HideComponentPopup();
        _popupState.OpenAddComponent(_viewModel?.SelectedNode?.Id.Value);
        _addComponentFocusIndex = -1;
        AddComponentSearchBox.Focus();
    }

    private void OnAddComponentFlyoutClosed(object? sender, EventArgs e)
    {
        _popupState.CloseAddComponent();
        _addComponentFocusIndex = -1;
        ResetAddComponentSearch();
    }

    private void ResetAddComponentSearch()
    {
        if (_viewModel is not null)
            _viewModel.AddComponentSearchText = string.Empty;
    }

    private void HideComponentPopup()
    {
        var popup = _componentPopup;
        _componentPopup = null;
        _popupState.CloseComponent();
        popup?.Owner.Flyout?.Hide();
    }

    private void HideAddComponentPopup()
    {
        if (!_popupState.IsAddComponentOpen)
            return;

        _popupState.CloseAddComponent();
        AddComponentButton.Flyout?.Hide();
    }

    private void OnAddComponentSearchKeyDown(object? sender, KeyEventArgs e)
    {
        var entries = AddComponentList
            .GetVisualDescendants()
            .OfType<Button>()
            .Where(button => button.IsEnabled && button.IsEffectivelyVisible)
            .ToList();
        if (entries.Count == 0)
            return;

        switch (e.Key)
        {
            case Key.Down:
                _addComponentFocusIndex = Math.Min(_addComponentFocusIndex + 1, entries.Count - 1);
                entries[_addComponentFocusIndex].Focus();
                e.Handled = true;
                break;
            case Key.Up:
                _addComponentFocusIndex = Math.Max(_addComponentFocusIndex - 1, 0);
                entries[_addComponentFocusIndex].Focus();
                e.Handled = true;
                break;
            case Key.Enter:
                if (_addComponentFocusIndex < 0)
                    _addComponentFocusIndex = 0;
                else if (_addComponentFocusIndex >= entries.Count)
                    _addComponentFocusIndex = entries.Count - 1;
                entries[_addComponentFocusIndex].Focus();
                if (entries[_addComponentFocusIndex].DataContext is AddComponentEntryViewModel entry
                    && entry.IsEnabled)
                {
                    ViewModel?.AddComponent(entry.TypeId);
                    AddComponentButton.Flyout?.Hide();
                }
                e.Handled = true;
                break;
        }
    }

    private void OnInspectorNameCommitted(object? sender, string text)
    {
        if (sender is not NovaTextField field || _viewModel is null)
            return;

        if (!_viewModel.RenameSelected(text))
            field.Text = _viewModel.InspectorTitle;
        field.MarkCommitted(field.Text ?? string.Empty);
    }

    private void OnAssetPathCommitted(object? sender, string path)
    {
        if (sender is NovaAssetReferenceField { DataContext: PropertyRowViewModel row })
            row.CommitText(path);
    }

    private void OnAssetBrowseRequested(object? sender, EventArgs e)
        => BeginAssetPick(sender);

    private void OnAssetLocateRequested(object? sender, EventArgs e)
        => BeginAssetPick(sender);

    private void BeginAssetPick(object? sender)
    {
        if (sender is Control { DataContext: PropertyRowViewModel row })
            _viewModel?.BeginAssetPick(row.Key);
    }

    private void OnColorCommitted(object? sender, string hex)
    {
        if (sender is NovaColorField { DataContext: PropertyRowViewModel row })
            row.CommitText(hex);
    }

    private void OnTextCommitted(object? sender, string text)
    {
        if (sender is not NovaTextField { DataContext: PropertyRowViewModel row } field)
            return;

        // After the row applies (or rejects) the edit, Text reflects the value
        // now in the model. Resync the baseline so a later Escape or blur does
        // not treat that value as a pending draft.
        row.CommitText(text);
        field.MarkCommitted(field.Text ?? string.Empty);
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

    private void OnAddComponentButtonClick(object? sender, Avalonia.Interactivity.RoutedEventArgs e)
    {
        if (_viewModel is not null)
            _viewModel.AddComponentSearchText = string.Empty;
    }

    private void OnAddComponentClick(object? sender, Avalonia.Interactivity.RoutedEventArgs e)
    {
        if (sender is Control { DataContext: AddComponentEntryViewModel entry })
        {
            ViewModel?.AddComponent(entry.TypeId);
            ResetAddComponentSearch();
            AddComponentButton.Flyout?.Hide();
        }
    }

    private void OnApplyPrefabClick(object? sender, Avalonia.Interactivity.RoutedEventArgs e)
        => ViewModel?.ApplyPrefab();

    private void OnRevertPrefabClick(object? sender, Avalonia.Interactivity.RoutedEventArgs e)
        => ViewModel?.RevertPrefab();

    private void OnUnpackPrefabClick(object? sender, Avalonia.Interactivity.RoutedEventArgs e)
        => ViewModel?.UnpackPrefab();

    private static bool IsAssetDropTarget(PropertyRowViewModel row)
        => row.Key is "sprite.asset" or "script.asset"
            or "mesh.asset" or "meshRenderer.mesh";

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
        if (sender is NovaTextField field)
            field.MarkCommitted(field.Text ?? string.Empty);
        e.Handled = true;
    }
}

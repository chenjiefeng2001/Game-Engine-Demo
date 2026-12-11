using System;
using System.Linq;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Avalonia.VisualTree;
using Nova.Editor.Services;
using Nova.Editor.Services.Commands;
using Nova.Editor.Services.Model;
using Nova.Editor.Views.ViewModels;
using Nova.UI;
using Nova.UI.Avalonia;
using Nova.UI.Avalonia.Docking;
using Nova.UI.Core.Hierarchy;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.Docking;

/// <summary>
/// Modern outliner: multi-column rows over a virtualizing list, hover-only
/// affordances, context search, 3-zone drag &amp; drop and tree keyboard
/// navigation. All behavior lives in <see cref="HierarchyPanelViewModel"/>; this
/// file only translates input and keeps the list control in sync.
/// </summary>
public partial class HierarchyPanelView : UserControl, IDockPanelView
{
    private const string DragFormat = "nova/hierarchy-node";
    private const string AssetDragFormat = "nova/asset-path";
    private const double DragThreshold = 4d;
    private static readonly TimeSpan HoverExpandDelay = TimeSpan.FromMilliseconds(500);

    private readonly List<IDisposable> _bindings = [];
    private HierarchyPanelViewModel? _viewModel;
    private DispatcherTimer? _hoverExpandTimer;
    private HierarchyRowViewModel? _hoverExpandRow;
    private HierarchyRowViewModel? _dragRow;
    private Point _dragOrigin;
    private bool _dragArmed;
    private bool _syncingSelection;
    private int _anchorIndex = -1;
    private bool _disposed;

    public HierarchyPanelView() => InitializeComponent();

    public HierarchyPanelView(EditorShellViewModel viewModel) : this()
    {
        ViewModel = viewModel;
        _viewModel = viewModel.Hierarchy;
        DataContext = _viewModel;

        _viewModel.RowsRebuilt += OnRowsRebuilt;
        _viewModel.RevealRequested += OnRevealRequested;

        AddHandler(DragDrop.DragOverEvent, OnTreeDragOver);
        AddHandler(DragDrop.DropEvent, OnTreeDrop);
        AddHandler(DragDrop.DragLeaveEvent, OnTreeDragLeave);

        NovaAutomation.SetName(HierarchyTree, "panel.hierarchy.title");
        NovaAutomation.SetHelpText(HierarchyTree, "panel.hierarchy.help");
        NovaAutomation.SetAutomationId(HierarchyTree, "nova.hierarchy.tree");
        NovaAutomation.SetAutomationId(HierarchyFooterText, "nova.hierarchy.footer");
        NovaAutomation.SetLiveSetting(HierarchyFooterText, AutomationLiveSetting.Polite);
        NovaAutomation.SetLiveSetting(HierarchyTitleText, AutomationLiveSetting.Off);
        NovaAutomation.SetName(HierarchySearchBox, "hierarchy.search.watermark");
        NovaAutomation.SetName(AddEntityButton, "hierarchy.add.tooltip");

        ApplySelectionToTree();
    }

    public EditorShellViewModel? ViewModel { get; }

    public string Title => NovaStrings.Get("panel.hierarchy.title");

    Control IDockPanelView.Content => this;

    public void Dispose()
    {
        if (_disposed)
            return;

        _disposed = true;
        StopHoverExpand();
        if (_viewModel is not null)
        {
            _viewModel.RowsRebuilt -= OnRowsRebuilt;
            _viewModel.RevealRequested -= OnRevealRequested;
        }

        foreach (var binding in _bindings)
            binding.Dispose();
        _bindings.Clear();
        DataContext = null;
        _viewModel = null;
    }

    // ── Selection plumbing ────────────────────────────────────────────────

    private void OnSelectionChanged(object? sender, SelectionChangedEventArgs e)
    {
        if (_syncingSelection || _viewModel is null)
            return;

        var rows = HierarchyTree.SelectedItems?
            .OfType<HierarchyRowViewModel>()
            .ToArray() ?? Array.Empty<HierarchyRowViewModel>();
        var primary = HierarchyTree.SelectedItem as HierarchyRowViewModel;

        _viewModel.SetSelectionFromView(
            rows.Select(row => row.Id).ToArray(),
            primary?.Id);

        var anchor = primary is null ? -1 : _viewModel.IndexOf(primary.Id);
        if (anchor >= 0)
            _anchorIndex = anchor;
    }

    private void ApplySelectionToTree()
    {
        if (_viewModel is null)
            return;

        _syncingSelection = true;
        try
        {
            HierarchyTree.SelectedItems?.Clear();
            foreach (var row in HierarchyTree.ItemsView?.OfType<HierarchyRowViewModel>() ?? [])
            {
                if (!_viewModel.SelectedIds.Contains(row.Id))
                    continue;

                HierarchyTree.SelectedItems?.Add(row);
                if (string.Equals(row.Id, _viewModel.PrimarySelection, StringComparison.Ordinal))
                    HierarchyTree.SelectedItem = row;
            }
        }
        finally
        {
            _syncingSelection = false;
        }
    }

    private void OnRowsRebuilt(object? sender, EventArgs e) => ApplySelectionToTree();

    private void OnRevealRequested(object? sender, string entityId)
    {
        if (_viewModel is null)
            return;

        var index = _viewModel.IndexOf(entityId);
        if (index < 0)
            return;

        HierarchyTree.ScrollIntoView(index);
        ApplySelectionToTree();
    }

    // ── Keyboard ──────────────────────────────────────────────────────────

    private void OnTreeKeyDown(object? sender, KeyEventArgs e)
    {
        if (_viewModel is null)
            return;

        var selected = HierarchyTree.SelectedItem as HierarchyRowViewModel;
        var index = selected is null ? -1 : _viewModel.IndexOf(selected.Id);
        var control = e.KeyModifiers.HasFlag(KeyModifiers.Control);
        var shift = e.KeyModifiers.HasFlag(KeyModifiers.Shift);

        switch (e.Key)
        {
            case Key.A when control:
                _viewModel.SelectAll();
                ApplySelectionToTree();
                e.Handled = true;
                break;

            case Key.F2 when selected is not null:
                _viewModel.BeginRename(selected);
                FocusRenameEditor(selected);
                e.Handled = true;
                break;

            case Key.Delete:
                _viewModel.DeleteSelection();
                ApplySelectionToTree();
                e.Handled = true;
                break;

            case Key.Space when control:
                _viewModel.ToggleAt(index);
                ApplySelectionToTree();
                e.Handled = true;
                break;

            case Key.Right:
                _viewModel.ExpandOrEnter(index);
                ApplySelectionToTree();
                e.Handled = true;
                break;

            case Key.Left:
                _viewModel.CollapseOrParent(index);
                ApplySelectionToTree();
                e.Handled = true;
                break;

            case Key.Up:
                if (shift)
                {
                    _viewModel.SelectRange(_anchorIndex < 0 ? index : _anchorIndex, Math.Max(0, index - 1));
                    ApplySelectionToTree();
                }
                else
                {
                    var next = _viewModel.MoveFocus(index, -1);
                    _anchorIndex = next;
                    ApplySelectionToTree();
                }

                e.Handled = true;
                break;

            case Key.Down:
                if (shift)
                {
                    _viewModel.SelectRange(_anchorIndex < 0 ? index : _anchorIndex, index + 1);
                    ApplySelectionToTree();
                }
                else
                {
                    var next = _viewModel.MoveFocus(index, 1);
                    _anchorIndex = next;
                    ApplySelectionToTree();
                }

                e.Handled = true;
                break;

            case Key.Escape:
                if (!string.IsNullOrEmpty(_viewModel.SearchText))
                {
                    _viewModel.SearchText = string.Empty;
                    e.Handled = true;
                }

                break;
        }
    }

    private void FocusRenameEditor(HierarchyRowViewModel row)
    {
        Dispatcher.UIThread.Post(() =>
        {
            var container = HierarchyTree.ContainerFromItem(row);
            var editor = container?
                .GetVisualDescendants()
                .OfType<TextBox>()
                .FirstOrDefault();
            editor?.Focus();
            editor?.SelectAll();
        });
    }

    private void OnRenameKeyDown(object? sender, KeyEventArgs e)
    {
        if (sender is not TextBox { DataContext: HierarchyRowViewModel row } || _viewModel is null)
            return;

        if (e.Key == Key.Enter)
        {
            _viewModel.CommitRename(row);
            e.Handled = true;
        }
        else if (e.Key == Key.Escape)
        {
            _viewModel.CancelRename(row);
            e.Handled = true;
        }
    }

    private void OnRenameLostFocus(object? sender, RoutedEventArgs e)
    {
        if (sender is TextBox { DataContext: HierarchyRowViewModel row } && _viewModel is not null)
            _viewModel.CommitRename(row);
    }

    // ── Row buttons ───────────────────────────────────────────────────────

    private void OnExpandClick(object? sender, RoutedEventArgs e)
    {
        if (_viewModel is null || sender is not Button { Tag: HierarchyRowViewModel row })
            return;

        // Alt+Click expands/collapses the whole subtree.
        if (e is PointerEventArgs { KeyModifiers: var modifiers }
            && modifiers.HasFlag(KeyModifiers.Alt))
        {
            _viewModel.SetSubtreeExpanded(row.Id, !row.IsExpanded);
        }
        else
        {
            _viewModel.ToggleExpanded(row.Id);
        }

        e.Handled = true;
    }

    private void OnToggleVisibilityClick(object? sender, RoutedEventArgs e)
    {
        if (_viewModel is not null && sender is Button { Tag: HierarchyRowViewModel row })
        {
            _viewModel.ToggleVisibility(row);
            e.Handled = true;
        }
    }

    private void OnToggleLockClick(object? sender, RoutedEventArgs e)
    {
        if (_viewModel is not null && sender is Button { Tag: HierarchyRowViewModel row })
        {
            _viewModel.ToggleLock(row);
            e.Handled = true;
        }
    }

    // ── Row context menu ─────────────────────────────────────────────────
    // Right-click semantics mirror Blender's outliner: acting on a row makes
    // it active first (keeping a multi-selection it belongs to, selecting
    // only it otherwise), so Rename/Duplicate/Delete always hit the row the
    // user actually clicked instead of whatever was primary before.

    private static HierarchyRowViewModel? MenuRow(object? sender)
        => (sender as MenuItem)?.DataContext as HierarchyRowViewModel;

    private void OnSetActiveClick(object? sender, RoutedEventArgs e)
    {
        if (_viewModel is null || MenuRow(sender) is not { } row)
            return;

        _viewModel.SetActive(row.Id);
        ApplySelectionToTree();
        e.Handled = true;
    }

    private void OnContextRenameClick(object? sender, RoutedEventArgs e)
    {
        if (_viewModel is null || MenuRow(sender) is not { } row)
            return;

        _viewModel.SetActive(row.Id);
        ApplySelectionToTree();
        _viewModel.BeginRename(row);
        FocusRenameEditor(row);
        e.Handled = true;
    }

    private void OnContextDuplicateClick(object? sender, RoutedEventArgs e)
    {
        if (_viewModel is null || MenuRow(sender) is not { } row)
            return;

        _viewModel.SetActive(row.Id);
        ApplySelectionToTree();
        if (ViewModel is { CanDuplicateNode: true } shell)
            shell.DuplicateNodeCommand.Execute(null);
        e.Handled = true;
    }

    private void OnContextDeleteClick(object? sender, RoutedEventArgs e)
    {
        if (_viewModel is null || MenuRow(sender) is not { } row)
            return;

        _viewModel.SetActive(row.Id);
        _viewModel.DeleteSelection();
        ApplySelectionToTree();
        e.Handled = true;
    }

    private void OnContextCopyClick(object? sender, RoutedEventArgs e)
    {
        if (_viewModel is null || MenuRow(sender) is not { } row)
            return;

        _viewModel.SetActive(row.Id);
        ApplySelectionToTree();
        if (ViewModel is { CanCopyNode: true } shell)
            shell.CopyNodeCommand.Execute(null);
        e.Handled = true;
    }

    private void OnContextPasteClick(object? sender, RoutedEventArgs e)
    {
        if (_viewModel is null || MenuRow(sender) is not { } row)
            return;

        // Paste inserts after the active node, so activating the clicked row
        // first makes the paste land directly beneath it.
        _viewModel.SetActive(row.Id);
        ApplySelectionToTree();
        if (ViewModel is { CanPasteNode: true } shell)
            shell.PasteNodeCommand.Execute(null);
        e.Handled = true;
    }

    private void OnContextCreateChildClick(object? sender, RoutedEventArgs e)
    {
        if (_viewModel is null || MenuRow(sender) is not { } row ||
            ViewModel is not { } shell || !shell.Workspace.CanEditScene)
        {
            return;
        }

        _viewModel.SetActive(row.Id);
        var document = shell.Workspace.Document;
        var parent = document.Find(new UiId(row.Id)) ?? document.Root;
        var node = SceneNodeSchema.CreateNode(
            new UiId("entity." + Guid.NewGuid().ToString("N")), "Entity", "Entity");
        shell.Workspace.History.Execute(new AddNodeCommand(document, parent, node));
        shell.Workspace.Selection.Select(node.Id);
        e.Handled = true;
    }

    private void OnContextFrameClick(object? sender, RoutedEventArgs e)
    {
        if (_viewModel is null || MenuRow(sender) is not { } row)
            return;

        _viewModel.SetActive(row.Id);
        ApplySelectionToTree();
        ViewModel?.Scene.FocusSelected();
        e.Handled = true;
    }

    private void OnContextIsolateClick(object? sender, RoutedEventArgs e)
    {
        if (_viewModel is null || MenuRow(sender) is not { } row)
            return;

        _viewModel.SetActive(row.Id);
        ApplySelectionToTree();
        if (ViewModel is { CanViewportIsolateSelection: true } shell)
            shell.ViewportIsolateSelectionCommand.Execute(null);
        e.Handled = true;
    }

    private void OnAddEntityClick(object? sender, RoutedEventArgs e)
        => ViewModel?.AddNodeCommand.Execute(null);

    private void OnCreatePrefabClick(object? sender, RoutedEventArgs e)
        => _viewModel?.CreatePrefabFromSelection();

    private void OnNextPrefabConflictClick(object? sender, RoutedEventArgs e)
        => _viewModel?.SelectNextPrefabConflict();

    private void OnRevertAllPrefabConflictsClick(object? sender, RoutedEventArgs e)
        => _viewModel?.RevertAllPrefabConflicts();

    private void OnInstantiatePrefabClick(object? sender, RoutedEventArgs e)
    {
        if (sender is Control { DataContext: PrefabEntryViewModel entry })
            _viewModel?.InstantiatePrefab(entry);
    }

    // ── Drag & drop ───────────────────────────────────────────────────────

    private void OnTreePointerPressed(object? sender, PointerPressedEventArgs e)
    {
        if (_viewModel is null)
            return;

        var point = e.GetCurrentPoint(HierarchyTree);
        if (!point.Properties.IsLeftButtonPressed)
            return;

        var row = FindRow(e.Source);
        if (row is null)
            return;

        _dragRow = row;
        _dragOrigin = point.Position;
        _dragArmed = true;
    }

    private async void OnTreePointerMoved(object? sender, PointerEventArgs e)
    {
        if (!_dragArmed || _dragRow is null)
            return;

        var point = e.GetCurrentPoint(HierarchyTree);
        if (!point.Properties.IsLeftButtonPressed)
        {
            _dragArmed = false;
            return;
        }

        if (Math.Abs(point.Position.X - _dragOrigin.X) < DragThreshold
            && Math.Abs(point.Position.Y - _dragOrigin.Y) < DragThreshold)
        {
            return;
        }

        _dragArmed = false;
        var data = new DataObject();
        data.Set(DragFormat, _dragRow.Id);
        await DragDrop.DoDragDrop(e, data, DragDropEffects.Move);
    }

    private void OnTreePointerReleased(object? sender, PointerReleasedEventArgs e)
        => _dragArmed = false;

    private void OnTreeDragOver(object? sender, DragEventArgs e)
    {
        if (_viewModel is null)
            return;

        if (e.Data.Contains(AssetDragFormat))
        {
            var relative = ReadAssetPath(e);
            var target = FindRow(e.Source);
            ClearDropHints();
            if (relative is null
                || ViewModel is not { } shell
                || (!shell.Workspace.CanAssignAsset(relative)
                    && !shell.Workspace.CanInstantiatePrefabAsset(relative)))
            {
                StopHoverExpand();
                e.DragEffects = DragDropEffects.None;
                e.Handled = true;
                return;
            }

            if (target is not null)
            {
                SetDropHint(target, HierarchyDropZone.Inside);
                ArmHoverExpand(target);
            }

            e.DragEffects = DragDropEffects.Copy;
            e.Handled = true;
            return;
        }

        if (!e.Data.Contains(DragFormat))
            return;

        var row = FindRow(e.Source);
        var source = e.Data.Get(DragFormat) as string;
        if (row is null || source is null)
        {
            ClearDropHints();
            e.DragEffects = DragDropEffects.None;
            return;
        }

        var zone = ZoneFor(e, row);
        if (!_viewModel.CanDrop(source, row.Id, zone))
        {
            ClearDropHints();
            e.DragEffects = DragDropEffects.None;
            return;
        }

        SetDropHint(row, zone);
        ArmHoverExpand(row);
        e.DragEffects = DragDropEffects.Move;
    }

    private void OnTreeDrop(object? sender, DragEventArgs e)
    {
        if (_viewModel is null)
            return;

        if (e.Data.Contains(AssetDragFormat))
        {
            var relative = ReadAssetPath(e);
            var row = FindRow(e.Source);
            ClearDropHints();
            StopHoverExpand();
            if (relative is null || ViewModel is null)
                return;

            var result = ViewModel.Workspace.CanInstantiatePrefabAsset(relative)
                ? ViewModel.Workspace.InstantiatePrefabFromAsset(
                    relative, row is null ? null : new Nova.UI.UiId(row.Id))
                : row is null
                    ? ViewModel.Workspace.AddEntityFromAsset(relative)
                    : ViewModel.Workspace.AssignAsset(new Nova.UI.UiId(row.Id), relative);
            if (!result.Success)
                ViewModel.Workspace.Log.Warning(result.Message ?? "asset drop failed");
            e.DragEffects = DragDropEffects.Copy;
            e.Handled = true;
            return;
        }

        if (!e.Data.Contains(DragFormat))
            return;

        var dragged = FindRow(e.Source);
        var source = e.Data.Get(DragFormat) as string;
        ClearDropHints();
        StopHoverExpand();

        if (dragged is null || source is null)
            return;

        var zone = ZoneFor(e, dragged);
        _viewModel.Drop(source, dragged.Id, zone);
        e.DragEffects = DragDropEffects.Move;
    }

    private static string? ReadAssetPath(DragEventArgs e)
    {
        var payload = e.Data.Get(AssetDragFormat) as string;
        if (string.IsNullOrEmpty(payload))
            return null;

        var prefix = AssetDragFormat + ":";
        return payload.StartsWith(prefix, StringComparison.Ordinal)
            ? payload[prefix.Length..]
            : payload;
    }

    private void OnTreeDragLeave(object? sender, RoutedEventArgs e)
    {
        ClearDropHints();
        StopHoverExpand();
    }

    private void SetDropHint(HierarchyRowViewModel row, HierarchyDropZone zone)
    {
        if (!ReferenceEquals(_lastDropRow, row) || _lastDropZone != zone)
        {
            ClearDropHints();
            row.DropHint = zone switch
            {
                HierarchyDropZone.Before => HierarchyDropHint.Before,
                HierarchyDropZone.After => HierarchyDropHint.After,
                _ => HierarchyDropHint.Inside,
            };
            _lastDropRow = row;
            _lastDropZone = zone;
        }
    }

    private HierarchyRowViewModel? _lastDropRow;
    private HierarchyDropZone _lastDropZone;

    private void ClearDropHints()
    {
        if (_lastDropRow is not null)
            _lastDropRow.DropHint = HierarchyDropHint.None;
        _lastDropRow = null;
    }

    private void ArmHoverExpand(HierarchyRowViewModel row)
    {
        if (_viewModel is null || !row.HasChildren || row.IsExpanded)
        {
            StopHoverExpand();
            return;
        }

        if (ReferenceEquals(_hoverExpandRow, row))
            return;

        StopHoverExpand();
        _hoverExpandRow = row;
        _hoverExpandTimer = new DispatcherTimer { Interval = HoverExpandDelay };
        _hoverExpandTimer.Tick += (_, _) =>
        {
            StopHoverExpand();
            if (_viewModel is not null && _hoverExpandRow is not null)
                _viewModel.ToggleExpanded(_hoverExpandRow.Id);
        };
        _hoverExpandTimer.Start();
    }

    private void StopHoverExpand()
    {
        _hoverExpandTimer?.Stop();
        _hoverExpandTimer = null;
        _hoverExpandRow = null;
    }

    private HierarchyDropZone ZoneFor(DragEventArgs e, HierarchyRowViewModel row)
    {
        var container = HierarchyTree.ContainerFromItem(row) as Control;
        if (container is null)
            return HierarchyDropZone.Inside;

        var position = e.GetPosition(container);
        return HierarchyDrop.ZoneFor(position.Y, container.Bounds.Height);
    }

    private static HierarchyRowViewModel? FindRow(object? source)
    {
        var current = source as Visual;
        while (current is not null)
        {
            if (current is ListBoxItem { DataContext: HierarchyRowViewModel row })
                return row;
            current = current.GetVisualParent();
        }

        return null;
    }
}

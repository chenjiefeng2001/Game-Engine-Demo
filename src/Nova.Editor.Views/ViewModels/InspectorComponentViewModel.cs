using System.Collections.ObjectModel;
using Nova.UI.Avalonia.Icons;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.ViewModels;

/// <summary>
/// One component card in the inspector: a collapsible group of property rows
/// (scalars and inline vectors) with a localized title, an enable switch where
/// the native contract exposes one, and context-menu actions.
/// </summary>
public sealed class InspectorComponentViewModel : ObservableObject
{
    private bool _isExpanded = true;
    private bool _isVisible = true;
    private readonly Action<string>? _reset;
    private readonly Action<string>? _copy;
    private readonly Action<string>? _paste;
    private readonly Func<string, bool>? _canPaste;

    public InspectorComponentViewModel(
        string componentType,
        string title,
        NovaIconKind icon,
        IEnumerable<object> rows,
        bool canRemove = false,
        Action<string>? remove = null,
        Action<string>? reset = null,
        bool isExpanded = true,
        PropertyRowViewModel? enabledRow = null,
        Action<string>? copy = null,
        Action<string>? paste = null,
        Func<string, bool>? canPaste = null)
    {
        ComponentType = componentType;
        Title = title;
        Icon = icon;
        CanRemove = canRemove;
        EnabledRow = enabledRow;
        _reset = reset;
        _copy = copy;
        _paste = paste;
        _canPaste = canPaste;
        _isExpanded = isExpanded;

        ResetCommand = new RelayCommand(() => Reset(), () => CanReset);
        CopyCommand = new RelayCommand(() => _copy?.Invoke(ComponentType), () => _copy is not null);
        PasteCommand = new RelayCommand(
            () => _paste?.Invoke(ComponentType),
            () => _paste is not null && (_canPaste?.Invoke(ComponentType) ?? true));
        RemoveCommand = new RelayCommand(
            () => remove?.Invoke(componentType),
            () => CanRemove);

        foreach (var row in rows)
            Rows.Add(row);
    }

    public string ComponentType { get; }

    public string Title { get; }

    public NovaIconKind Icon { get; }

    public bool CanRemove { get; }

    /// <summary>False for schema-preview cards on nodes without attached components.</summary>
    public bool CanReset => _reset is not null;

    public PropertyRowViewModel? EnabledRow { get; }

    public bool HasEnabledRow => EnabledRow is not null;

    public RelayCommand ResetCommand { get; }

    public RelayCommand CopyCommand { get; }

    public RelayCommand PasteCommand { get; }

    public RelayCommand RemoveCommand { get; }

    public ObservableCollection<object> Rows { get; } = new();

    public bool IsVisible
    {
        get => _isVisible;
        private set => Set(ref _isVisible, value);
    }

    public bool IsExpanded
    {
        get => _isExpanded;
        set
        {
            if (!Set(ref _isExpanded, value))
                return;
            Raise(nameof(IsCollapsed));
            Raise(nameof(CollapseIcon));
            Raise(nameof(CollapseAutomationName));
        }
    }

    public bool IsCollapsed => !IsExpanded;

    public NovaIconKind CollapseIcon => IsExpanded
        ? NovaIconKind.ChevronDown
        : NovaIconKind.ChevronRight;

    public bool HasRows => Rows.Count > 0;

    /// <summary>Stable, non-translated id prefix derived from the component type.</summary>
    public string AutomationIdPrefix => "nova.inspector.component." + ComponentType;

    public string ToggleAutomationId => AutomationIdPrefix + ".toggle";

    public string ResetAutomationId => AutomationIdPrefix + ".reset";

    public string RemoveAutomationId => AutomationIdPrefix + ".remove";

    public string MenuAutomationId => AutomationIdPrefix + ".menu";

    /// <summary>Dynamic Expand/Collapse name qualified with the component title.</summary>
    public string CollapseAutomationName => IsExpanded
        ? NovaStrings.Format("inspector.component.a11y.collapse", Title)
        : NovaStrings.Format("inspector.component.a11y.expand", Title);

    public string ResetAutomationName
        => NovaStrings.Format("inspector.component.a11y.reset", Title);

    public string RemoveAutomationName
        => NovaStrings.Format("inspector.component.a11y.remove", Title);

    public string CopyAutomationName
        => NovaStrings.Format("inspector.component.a11y.copy", Title);

    public string PasteAutomationName
        => NovaStrings.Format("inspector.component.a11y.paste", Title);

    /// <summary>
    /// Resets this component through the workspace's single reset command, so one
    /// click produces exactly one undo entry. Without a delegate there is no
    /// transaction owner, so reset is intentionally a no-op rather than emitting
    /// one undo entry per row.
    /// </summary>
    public void Reset() => _reset?.Invoke(ComponentType);

    /// <summary>Applies the property search to this card and its rows.</summary>
    public void ApplySearch(string? search)
    {
        var term = search?.Trim() ?? string.Empty;
        var titleMatch = term.Length == 0
            || Title.Contains(term, StringComparison.OrdinalIgnoreCase)
            || ComponentType.Contains(term, StringComparison.OrdinalIgnoreCase);
        var anyVisible = false;

        foreach (var row in Rows)
        {
            switch (row)
            {
                case PropertyRowViewModel property:
                    property.SetSearchMatch(titleMatch
                        || property.Label.Contains(term, StringComparison.OrdinalIgnoreCase)
                        || property.Key.Contains(term, StringComparison.OrdinalIgnoreCase));
                    anyVisible |= property.IsVisible;
                    break;
                case Vector3RowViewModel vector:
                    vector.SetSearchMatch(titleMatch
                        || vector.Label.Contains(term, StringComparison.OrdinalIgnoreCase));
                    anyVisible |= vector.IsVisible;
                    break;
                case Vector2RowViewModel vector2:
                    vector2.SetSearchMatch(titleMatch
                        || vector2.Label.Contains(term, StringComparison.OrdinalIgnoreCase));
                    anyVisible |= vector2.IsVisible;
                    break;
            }
        }

        IsVisible = term.Length == 0 || titleMatch || anyVisible;
        if (term.Length > 0 && IsVisible && IsCollapsed)
            IsExpanded = true;
    }

    public void Refresh()
    {
        foreach (var row in Rows)
        {
            switch (row)
            {
                case PropertyRowViewModel property:
                    property.RefreshFromModel();
                    break;
                case Vector3RowViewModel vector:
                    vector.Refresh();
                    break;
                case Vector2RowViewModel vector2:
                    vector2.Refresh();
                    break;
            }
        }
    }

    /// <summary>Re-evaluates clipboard and remove availability after a shell state change.</summary>
    public void RefreshCommands()
    {
        PasteCommand.RaiseCanExecuteChanged();
        CopyCommand.RaiseCanExecuteChanged();
        ResetCommand.RaiseCanExecuteChanged();
        RemoveCommand.RaiseCanExecuteChanged();
    }
}

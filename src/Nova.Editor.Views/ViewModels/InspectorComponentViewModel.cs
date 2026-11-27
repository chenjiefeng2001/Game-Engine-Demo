using System.Collections.ObjectModel;
using Nova.UI.Avalonia.Icons;

namespace Nova.Editor.Views.ViewModels;

/// <summary>
/// One component card in the inspector: a collapsible group of property rows
/// (scalars and inline vectors) with a localized title, a real reset action and
/// the EC-01 remove action. Both route through the workspace command history.
/// </summary>
public sealed class InspectorComponentViewModel : ObservableObject
{
    private bool _isExpanded = true;

    public InspectorComponentViewModel(
        string componentType,
        string title,
        NovaIconKind icon,
        IEnumerable<object> rows,
        bool canRemove = false,
        Action<string>? remove = null)
    {
        ComponentType = componentType;
        Title = title;
        Icon = icon;
        CanRemove = canRemove;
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

    public RelayCommand RemoveCommand { get; }

    public ObservableCollection<object> Rows { get; } = new();

    public bool IsExpanded
    {
        get => _isExpanded;
        set
        {
            if (!Set(ref _isExpanded, value))
                return;
            Raise(nameof(IsCollapsed));
            Raise(nameof(CollapseIcon));
        }
    }

    public bool IsCollapsed => !IsExpanded;

    public NovaIconKind CollapseIcon => IsExpanded
        ? NovaIconKind.ChevronDown
        : NovaIconKind.ChevronRight;

    public bool HasRows => Rows.Count > 0;

    /// <summary>
    /// Resets every editor in the card to its schema default. Each write is a
    /// normal property commit, so the whole reset stays undoable.
    /// </summary>
    public void Reset()
    {
        foreach (var row in Rows)
        {
            switch (row)
            {
                case PropertyRowViewModel property:
                    property.ResetToDefault();
                    break;
                case Vector3RowViewModel vector:
                    vector.ResetToDefault();
                    break;
            }
        }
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
            }
        }
    }
}

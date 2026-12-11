using System.Collections.Generic;
using Avalonia;
using Nova.UI.Avalonia.Icons;
using Nova.UI.Core.Hierarchy;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.ViewModels;

public enum HierarchyDropHint
{
    None,
    Before,
    Inside,
    After,
}

/// <summary>
/// One outliner row. Rows are reused across projections (keyed by stable node
/// id), so selection, inline rename and hover survive structural updates.
/// </summary>
public sealed class HierarchyRowViewModel : ObservableObject
{
    public const double RowHeight = 24d;
    public const double IndentPerDepth = 12d;

    private string _name = string.Empty;
    private string _type = "Entity";
    private int _depth;
    private bool _hasChildren;
    private bool _isExpanded;
    private bool _isAncestorGhost;
    private bool _isVisible = true;
    private bool _isLocked;
    private bool _isSelected;
    private bool _isActive;
    private bool _isEditing;
    private bool _isOdd;
    private string _editName = string.Empty;
    private HierarchyDropHint _dropHint;

    public HierarchyRowViewModel(string id)
        => Id = id ?? throw new ArgumentNullException(nameof(id));

    public string Id { get; }

    public string Name
    {
        get => _name;
        set
        {
            if (!Set(ref _name, value))
                return;
            Raise(nameof(IsPlayer));
            Raise(nameof(AutomationName));
        }
    }

    public string Type
    {
        get => _type;
        set
        {
            if (!Set(ref _type, value))
                return;
            Raise(nameof(TypeIcon));
            Raise(nameof(AutomationName));
        }
    }

    public int Depth
    {
        get => _depth;
        set
        {
            if (!Set(ref _depth, value))
                return;
            Raise(nameof(Indent));
            Raise(nameof(Guides));
            Raise(nameof(AutomationName));
        }
    }

    public bool HasChildren
    {
        get => _hasChildren;
        set
        {
            if (!Set(ref _hasChildren, value))
                return;
            Raise(nameof(ExpandIcon));
            Raise(nameof(AutomationName));
        }
    }

    public bool IsExpanded
    {
        get => _isExpanded;
        set
        {
            if (!Set(ref _isExpanded, value))
                return;
            Raise(nameof(ExpandIcon));
            Raise(nameof(AutomationName));
        }
    }

    /// <summary>Visible only because it is on the path to a search match.</summary>
    public bool IsAncestorGhost
    {
        get => _isAncestorGhost;
        set
        {
            if (!Set(ref _isAncestorGhost, value))
                return;
            Raise(nameof(RowOpacity));
        }
    }

    public bool IsVisible
    {
        get => _isVisible;
        set
        {
            if (!Set(ref _isVisible, value))
                return;
            Raise(nameof(EyeIcon));
            Raise(nameof(EyeToolTip));
            Raise(nameof(RowOpacity));
        }
    }

    public bool IsLocked
    {
        get => _isLocked;
        set
        {
            if (!Set(ref _isLocked, value))
                return;
            Raise(nameof(LockIcon));
            Raise(nameof(LockToolTip));
        }
    }

    public bool IsSelected
    {
        get => _isSelected;
        set => Set(ref _isSelected, value);
    }

    /// <summary>
    /// The active (primary) object: the row the Active pivot, Cursor to
    /// Active and Align-to-Active operations read. Distinct from
    /// <see cref="IsSelected"/> — a multi-selection has exactly one active row.
    /// </summary>
    public bool IsActive
    {
        get => _isActive;
        set => Set(ref _isActive, value);
    }

    public bool IsEditing
    {
        get => _isEditing;
        set
        {
            if (!Set(ref _isEditing, value))
                return;
            Raise(nameof(IsNotEditing));
        }
    }

    public bool IsNotEditing => !IsEditing;

    public string EditName
    {
        get => _editName;
        set => Set(ref _editName, value);
    }

    /// <summary>3-zone drag hint painted by the row template.</summary>
    public HierarchyDropHint DropHint
    {
        get => _dropHint;
        set
        {
            if (!Set(ref _dropHint, value))
                return;
            Raise(nameof(IsDropBefore));
            Raise(nameof(IsDropInside));
            Raise(nameof(IsDropAfter));
        }
    }

    public bool IsDropBefore => DropHint == HierarchyDropHint.Before;

    public bool IsDropInside => DropHint == HierarchyDropHint.Inside;

    public bool IsDropAfter => DropHint == HierarchyDropHint.After;

    /// <summary>Alternating stripe flag; the view paints a low-opacity band.</summary>
    public bool IsOdd
    {
        get => _isOdd;
        set => Set(ref _isOdd, value);
    }

    public Thickness Indent => new(Depth * IndentPerDepth, 0, 0, 0);

    /// <summary>One guide per ancestor level; each is a 12 DIP column.</summary>
    public IReadOnlyList<double> Guides { get; private set; } = Array.Empty<double>();

    public NovaIconKind ExpandIcon => IsExpanded
        ? NovaIconKind.ChevronDown
        : NovaIconKind.ChevronRight;

    public NovaIconKind EyeIcon => IsVisible ? NovaIconKind.Eye : NovaIconKind.EyeOff;

    public NovaIconKind LockIcon => IsLocked ? NovaIconKind.Lock : NovaIconKind.Unlock;

    public string EyeToolTip => IsVisible
        ? NovaStrings.Get("hierarchy.eye.hide")
        : NovaStrings.Get("hierarchy.eye.show");

    public string LockToolTip => IsLocked
        ? NovaStrings.Get("hierarchy.lock.disable")
        : NovaStrings.Get("hierarchy.lock.enable");

    public string ExpandToolTip => IsExpanded
        ? NovaStrings.Get("hierarchy.collapse")
        : NovaStrings.Get("hierarchy.expand");

    public NovaIconKind TypeIcon => Type switch
    {
        "Camera" => NovaIconKind.Camera,
        "Light" => NovaIconKind.Light,
        "Scene" => NovaIconKind.Scene,
        _ => NovaIconKind.Entity,
    };

    /// <summary>
    /// The player entity carries a red marker line so the controlled object stays
    /// identifiable in a crowded outliner.
    /// </summary>
    public bool IsPlayer => string.Equals(Name, "Player", StringComparison.Ordinal);

    public double RowOpacity => IsAncestorGhost ? 0.55d : IsVisible ? 1d : 0.45d;

    /// <summary>Screen-reader label: name, type, depth and expansion state.</summary>
    public string AutomationName
        => HasChildren
            ? NovaStrings.Format(
                "hierarchy.automation.branch",
                Name,
                Type,
                Depth,
                IsExpanded ? NovaStrings.Get("hierarchy.automation.expanded")
                           : NovaStrings.Get("hierarchy.automation.collapsed"))
            : NovaStrings.Format("hierarchy.automation.leaf", Name, Type, Depth);

    internal void CaptureExpansionState(bool expanded)
    {
        IsExpanded = expanded;
    }

    internal void RebuildGuides()
    {
        if (Depth <= 0)
        {
            if (Guides.Count != 0)
            {
                Guides = Array.Empty<double>();
                Raise(nameof(Guides));
            }

            return;
        }

        if (Guides.Count == Depth)
            return;

        var guides = new double[Depth];
        Guides = guides;
        Raise(nameof(Guides));
    }
}

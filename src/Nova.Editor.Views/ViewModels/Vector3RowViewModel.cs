namespace Nova.Editor.Views.ViewModels;

/// <summary>
/// An inline Vector3 editor backed by two or three scalar property rows. The
/// axis values are the underlying rows' model values, so every scrub or typed
/// edit commits through the same <see cref="PropertyRowViewModel"/> path.
/// </summary>
public sealed class Vector3RowViewModel : ObservableObject
{
    private readonly PropertyRowViewModel _x;
    private readonly PropertyRowViewModel _y;
    private readonly PropertyRowViewModel? _z;
    private readonly PropertyRowViewModel?[] _axes;

    public Vector3RowViewModel(
        string label,
        PropertyRowViewModel x,
        PropertyRowViewModel y,
        PropertyRowViewModel? z = null)
    {
        Label = label;
        _x = x;
        _y = y;
        _z = z;
        _axes = [_x, _y, _z];
        foreach (var axis in _axes)
        {
            if (axis is not null)
                axis.PropertyChanged += OnAxisPropertyChanged;
        }
    }

    private void OnAxisPropertyChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
        if (e.PropertyName is not (nameof(PropertyRowViewModel.Error)
            or nameof(PropertyRowViewModel.HasError)
            or nameof(PropertyRowViewModel.IsVisible)))
        {
            return;
        }

        Raise(nameof(Error));
        Raise(nameof(HasError));
        Raise(nameof(IsValid));
        Raise(nameof(IsVisible));
    }

    private PropertyRowViewModel?[] Axes => _axes;

    public string Label { get; }

    public bool HasZ => _z is not null;

    public bool IsVisible => Axes.Any(axis => axis?.IsVisible ?? false);

    public bool IsValid => !_x.HasError && !_y.HasError && !(_z?.HasError ?? false);

    public void SetSearchMatch(bool matches)
    {
        _x.SetSearchMatch(matches);
        _y.SetSearchMatch(matches);
        _z?.SetSearchMatch(matches);
        Raise(nameof(IsVisible));
    }

    /// <summary>
    /// Aggregated commit error from the axis rows, shown in the vector's inline
    /// error row when a scrub or typed value cannot be applied.
    /// </summary>
    public string? Error
    {
        get
        {
            foreach (var row in Axes)
            {
                if (!string.IsNullOrEmpty(row?.Error))
                    return row!.Error;
            }

            return null;
        }
    }

    public bool HasError => !string.IsNullOrEmpty(Error);

    public string AutomationId => "nova.inspector.vector." + Label;

    public double? Minimum => _x.Minimum;

    public double? Maximum => _x.Maximum;

    public double Step => _x.Step;

    public string Format => _x.Format;

    public double? X
    {
        get => _x.NumberValue;
        set => _x.NumberValue = value;
    }

    public double? Y
    {
        get => _y.NumberValue;
        set => _y.NumberValue = value;
    }

    public double? Z
    {
        get => _z?.NumberValue;
        set
        {
            if (_z is not null)
                _z.NumberValue = value;
        }
    }

    public void Refresh()
    {
        _x.RefreshFromModel();
        _y.RefreshFromModel();
        _z?.RefreshFromModel();
        Raise(nameof(X));
        Raise(nameof(Y));
        Raise(nameof(Z));
        Raise(nameof(IsValid));
        Raise(nameof(Error));
        Raise(nameof(HasError));
        Raise(nameof(IsVisible));
    }
}

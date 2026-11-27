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
    }

    public string Label { get; }

    public bool HasZ => _z is not null;

    public bool IsValid => !_x.HasError && !_y.HasError && !(_z?.HasError ?? false);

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
    }

    public void ResetToDefault()
    {
        _x.ResetToDefault();
        _y.ResetToDefault();
        _z?.ResetToDefault();
        Raise(nameof(X));
        Raise(nameof(Y));
        Raise(nameof(Z));
    }
}

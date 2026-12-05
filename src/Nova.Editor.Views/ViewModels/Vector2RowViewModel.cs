namespace Nova.Editor.Views.ViewModels;

/// <summary>Two scalar rows projected as one inline Vector2 editor.</summary>
public sealed class Vector2RowViewModel : ObservableObject
{
    private readonly PropertyRowViewModel _x;
    private readonly PropertyRowViewModel _y;

    public Vector2RowViewModel(string label, PropertyRowViewModel x, PropertyRowViewModel y)
    {
        Label = label;
        _x = x;
        _y = y;
        _x.PropertyChanged += OnAxisPropertyChanged;
        _y.PropertyChanged += OnAxisPropertyChanged;
    }

    public string Label { get; }

    public bool IsVisible => _x.IsVisible && _y.IsVisible;

    public bool IsValid => !_x.HasError && !_y.HasError;

    public string? Error => _x.Error ?? _y.Error;

    public bool HasError => !string.IsNullOrEmpty(Error);

    public string AutomationId => "nova.inspector.vector2." + Label;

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

    public void SetSearchMatch(bool matches)
    {
        _x.SetSearchMatch(matches);
        _y.SetSearchMatch(matches);
        Raise(nameof(IsVisible));
    }

    public void Refresh()
    {
        _x.RefreshFromModel();
        _y.RefreshFromModel();
        Raise(nameof(X));
        Raise(nameof(Y));
        Raise(nameof(IsVisible));
        Raise(nameof(IsValid));
        Raise(nameof(Error));
        Raise(nameof(HasError));
    }

    private void OnAxisPropertyChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
        if (e.PropertyName is not (nameof(PropertyRowViewModel.Error)
            or nameof(PropertyRowViewModel.HasError)
            or nameof(PropertyRowViewModel.IsVisible)))
        {
            return;
        }

        Raise(nameof(IsVisible));
        Raise(nameof(IsValid));
        Raise(nameof(Error));
        Raise(nameof(HasError));
    }
}

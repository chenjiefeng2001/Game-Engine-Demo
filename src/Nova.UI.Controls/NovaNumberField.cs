using Avalonia;
using Avalonia.Controls;
using Avalonia.Data;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Interactivity;
using Nova.UI.Core.State;
using Nova.UI.Core.Tokens;

namespace Nova.UI.Controls;

/// <summary>
/// Numeric field with an intermediate editing state. Invalid text is preserved
/// while typing; the model value only changes on Enter/blur/spinner.
/// </summary>
public class NovaNumberField : TextBox
{
    public static readonly StyledProperty<double?> ValueProperty =
        AvaloniaProperty.Register<NovaNumberField, double?>(
            nameof(Value), defaultBindingMode: BindingMode.TwoWay);

    public static readonly StyledProperty<double?> MinimumProperty =
        AvaloniaProperty.Register<NovaNumberField, double?>(nameof(Minimum));

    public static readonly StyledProperty<double?> MaximumProperty =
        AvaloniaProperty.Register<NovaNumberField, double?>(nameof(Maximum));

    public static readonly StyledProperty<double> StepProperty =
        AvaloniaProperty.Register<NovaNumberField, double>(nameof(Step), 1d);

    public static readonly StyledProperty<string> FormatProperty =
        AvaloniaProperty.Register<NovaNumberField, string>(nameof(Format), "0.###");

    public static readonly StyledProperty<bool> IsInvalidProperty =
        AvaloniaProperty.Register<NovaNumberField, bool>(nameof(IsInvalid));

    public static readonly StyledProperty<bool> CommitOnLostFocusProperty =
        AvaloniaProperty.Register<NovaNumberField, bool>(nameof(CommitOnLostFocus), true);

    private NumberEditState _edit;
    private bool _updating;
    private bool _suppressNextBlurCommit;

    public NovaNumberField()
    {
        _edit = new NumberEditState(Format);
        Classes.Add(NovaControlClasses.NumberField);
        TextAlignment = TextAlignment.Right;
        Height = NovaTokens.Dark.GetNumber(TokenKeys.ControlHeight);
        MinHeight = Height;
        Padding = new Thickness(8, 0);
        VerticalContentAlignment = VerticalAlignment.Center;
    }

    protected override Type StyleKeyOverride => typeof(TextBox);

    public double? Value
    {
        get => GetValue(ValueProperty);
        set => SetValue(ValueProperty, value);
    }

    public double? Minimum
    {
        get => GetValue(MinimumProperty);
        set => SetValue(MinimumProperty, value);
    }

    public double? Maximum
    {
        get => GetValue(MaximumProperty);
        set => SetValue(MaximumProperty, value);
    }

    public double Step
    {
        get => GetValue(StepProperty);
        set => SetValue(StepProperty, value);
    }

    public string Format
    {
        get => GetValue(FormatProperty);
        set => SetValue(FormatProperty, value);
    }

    public bool IsInvalid
    {
        get => GetValue(IsInvalidProperty);
        set => SetValue(IsInvalidProperty, value);
    }

    /// <summary>
    /// When false, losing focus leaves the draft text in place instead of
    /// committing it. Inspectors discard the draft on a row/selection rebuild.
    /// </summary>
    public bool CommitOnLostFocus
    {
        get => GetValue(CommitOnLostFocusProperty);
        set => SetValue(CommitOnLostFocusProperty, value);
    }

    /// <summary>Raised only after a successful commit.</summary>
    public event EventHandler<double>? ValueCommitted;

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);

        if (change.Property == ValueProperty && !_updating)
        {
            var valueChanged = !Nullable.Equals(
                change.OldValue as double?, change.NewValue as double?);
            _edit.SetValue(Value);
            SetText(_edit.Text);
            // A failed commit re-raises the unchanged model value; keep the
            // invalid border until the next real value clears it.
            if (valueChanged) SetInvalid(false);
        }
        else if (change.Property == FormatProperty && !_updating)
        {
            var value = _edit.Value;
            _edit = new NumberEditState(Format);
            _edit.SetValue(value);
            SetText(_edit.Text);
            SetInvalid(false);
        }
        else if (change.Property == TextProperty && !_updating)
        {
            // A new draft after Escape invalidates the old blur suppression.
            _suppressNextBlurCommit = false;
            _edit.SetText(Text);
            SetInvalid(!_edit.HasValidValue && !string.IsNullOrWhiteSpace(Text));
        }
        else if (change.Property == IsInvalidProperty)
        {
            if (IsInvalid) Classes.Add(NovaControlClasses.Invalid);
            else Classes.Remove(NovaControlClasses.Invalid);
        }
    }

    protected override void OnLostFocus(RoutedEventArgs e)
    {
        base.OnLostFocus(e);

        if (_suppressNextBlurCommit)
        {
            _suppressNextBlurCommit = false;
            return;
        }

        if (CommitOnLostFocus)
            Commit();
    }

    protected override void OnKeyDown(KeyEventArgs e)
    {
        switch (e.Key)
        {
            case Key.Enter:
                Commit();
                e.Handled = true;
                return;
            case Key.Up:
                StepBy(Step);
                e.Handled = true;
                return;
            case Key.Down:
                StepBy(-Step);
                e.Handled = true;
                return;
            case Key.Escape:
                _edit.Revert();
                SetText(_edit.Text);
                SetInvalid(false);
                // Escape is a rejection: do not let the subsequent blur commit
                // the draft that was just discarded.
                _suppressNextBlurCommit = true;
                e.Handled = true;
                return;
        }

        base.OnKeyDown(e);
    }

    public bool Commit()
    {
        if (!_edit.TryCommit(Minimum, Maximum, out var value))
        {
            SetInvalid(true);
            return false;
        }

        SetInvalid(false);
        SetText(_edit.Text);
        SetCurrentValue(ValueProperty, value);
        ValueCommitted?.Invoke(this, value);
        return true;
    }

    /// <summary>
    /// Updates only the visible edit text during a scrub. The bound
    /// <see cref="ValueProperty"/> is untouched and no
    /// <see cref="ValueCommitted"/> is raised, so a drag produces no undo entries.
    /// The scrub owner commits once on release with
    /// <c>SetCurrentValue(ValueProperty, value)</c>.
    /// </summary>
    public void SetPreview(double? value)
    {
        _edit.SetPreview(value);
        SetText(_edit.Text);
    }

    public bool StepBy(double delta)
    {
        if (!_edit.TryStep(delta, Minimum, Maximum, out var value))
            return false;

        SetInvalid(false);
        SetText(_edit.Text);
        SetCurrentValue(ValueProperty, value);
        ValueCommitted?.Invoke(this, value);
        return true;
    }

    private void SetText(string text)
    {
        _updating = true;
        try
        {
            SetCurrentValue(TextProperty, text);
        }
        finally
        {
            _updating = false;
        }
    }

    private void SetInvalid(bool invalid)
        => SetCurrentValue(IsInvalidProperty, invalid);
}

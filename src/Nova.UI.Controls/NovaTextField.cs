using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Layout;
using Nova.UI.Core.Tokens;

namespace Nova.UI.Controls;

/// <summary>
/// Text field with a single invalid-state hook and an explicit commit signal.
/// <para>
/// By default a change is committed on Enter or blur, so clicking into another
/// row does not discard a draft. A caller that needs explicit-only commits can
/// set <see cref="CommitOnLostFocus"/> to false. Escape restores the value the
/// field had when it gained focus (or the last committed/bound value) and
/// suppresses the following blur commit.
/// </para>
/// </summary>
public class NovaTextField : TextBox
{
    public static readonly StyledProperty<bool> IsInvalidProperty =
        AvaloniaProperty.Register<NovaTextField, bool>(nameof(IsInvalid));

    public static readonly StyledProperty<bool> CommitOnLostFocusProperty =
        AvaloniaProperty.Register<NovaTextField, bool>(nameof(CommitOnLostFocus), true);

    private string _committedText = string.Empty;
    private string _focusBaseline = string.Empty;
    private bool _suppressNextBlurCommit;
    private bool _updating;

    public NovaTextField()
    {
        Classes.Add(NovaControlClasses.TextField);
        Height = NovaTokens.Dark.GetNumber(TokenKeys.ControlHeight);
        MinHeight = Height;
        Padding = new Thickness(8, 0);
        VerticalContentAlignment = VerticalAlignment.Center;
    }

    protected override Type StyleKeyOverride => typeof(TextBox);

    public bool IsInvalid
    {
        get => GetValue(IsInvalidProperty);
        set => SetValue(IsInvalidProperty, value);
    }

    /// <summary>
    /// When false, losing focus leaves the draft in place instead of committing
    /// it. The owning row is responsible for discarding the draft on rebuild.
    /// </summary>
    public bool CommitOnLostFocus
    {
        get => GetValue(CommitOnLostFocusProperty);
        set => SetValue(CommitOnLostFocusProperty, value);
    }

    /// <summary>Raised when the user presses Enter (or blur, when enabled).</summary>
    public event EventHandler<string>? TextCommitted;

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);

        if (change.Property == IsInvalidProperty)
        {
            if (IsInvalid) Classes.Add(NovaControlClasses.Invalid);
            else Classes.Remove(NovaControlClasses.Invalid);
        }
        else if (change.Property == TextProperty && IsFocused && !_updating)
        {
            // A freshly typed draft supersedes the previous Escape rejection.
            _suppressNextBlurCommit = false;
        }
        else if (change.Property == TextProperty && !IsFocused && !_updating)
        {
            // A binding pushed a new model value into the field (e.g. after a
            // refresh). Resync the baseline so a discarded draft is not treated
            // as a pending edit on the next focus cycle.
            _committedText = Text ?? string.Empty;
            _focusBaseline = _committedText;
        }
    }

    protected override void OnGotFocus(GotFocusEventArgs e)
    {
        base.OnGotFocus(e);
        _focusBaseline = Text ?? string.Empty;
        _suppressNextBlurCommit = false;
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
            CommitIfChanged();
    }

    protected override void OnKeyDown(KeyEventArgs e)
    {
        if (e.Key == Key.Enter)
        {
            CommitIfChanged(force: true);
            e.Handled = true;
            return;
        }

        if (e.Key == Key.Escape)
        {
            RestoreBaseline();
            e.Handled = true;
            return;
        }

        base.OnKeyDown(e);
    }

    public void CommitIfChanged(bool force = false)
    {
        var text = Text ?? string.Empty;
        if (!force && string.Equals(text, _committedText, StringComparison.Ordinal))
            return;

        _committedText = text;
        _focusBaseline = text;
        TextCommitted?.Invoke(this, text);
    }

    /// <summary>
    /// Records a value as the current baseline. Call after a successful external
    /// commit or when a binding updates the field, so Escape and blur compare
    /// against the value that is actually in the model.
    /// </summary>
    public void MarkCommitted(string text)
    {
        _committedText = text ?? string.Empty;
        _focusBaseline = _committedText;
        _suppressNextBlurCommit = false;
    }

    private void RestoreBaseline()
    {
        _updating = true;
        try
        {
            SetCurrentValue(TextProperty, _focusBaseline);
        }
        finally
        {
            _updating = false;
        }

        _committedText = _focusBaseline;
        IsInvalid = false;
        _suppressNextBlurCommit = true;
    }
}

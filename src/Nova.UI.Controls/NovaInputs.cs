using Avalonia;
using Avalonia.Controls;

namespace Nova.UI.Controls;

/// <summary>
/// Compact 14 DIP check box inside a 22 DIP hit area. The Nova theme replaces
/// Fluent's 32 DIP row and its full-row checked background, which was painting
/// the blue/white bar behind editor labels.
/// </summary>
public class NovaCheckBox : CheckBox
{
    public NovaCheckBox()
    {
        Classes.Add(NovaControlClasses.CheckBox);
        FocusAdorner = null;
    }

    protected override Type StyleKeyOverride => typeof(CheckBox);
}

/// <summary>
/// Button that re-exposes flyout open/close as ordinary events. Avalonia 11.2
/// keeps FlyoutBase.IsOpen but does not surface Opened/Closed events on the
/// flyout itself, so the owning button is the single state source.
/// </summary>
public class NovaFlyoutButton : Button
{
    public event EventHandler? Opened;

    public event EventHandler? Closed;

    protected override void OnFlyoutOpened()
    {
        base.OnFlyoutOpened();
        Opened?.Invoke(this, EventArgs.Empty);
    }

    protected override void OnFlyoutClosed()
    {
        base.OnFlyoutClosed();
        Closed?.Invoke(this, EventArgs.Empty);
    }
}

/// <summary>
/// Compact 24 DIP select with the shared well surface and a 12 DIP chevron.
/// </summary>
public class NovaComboBox : ComboBox
{
    public NovaComboBox()
    {
        Classes.Add(NovaControlClasses.ComboBox);
        FocusAdorner = null;
    }

    protected override Type StyleKeyOverride => typeof(ComboBox);
}

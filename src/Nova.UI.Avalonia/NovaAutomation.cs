using Avalonia.Automation;
using Avalonia.Controls;
using Nova.UI.Core.Localization;

namespace Nova.UI.Avalonia;

/// <summary>
/// Accessibility metadata for Nova controls. Names and help text come from the
/// text catalog (so they translate with the rest of the UI), while automation ids
/// are stable identities that never translate.
///
/// Avalonia raises the automation peer's name from <c>AutomationProperties.Name</c>;
/// setting it explicitly stops screen readers from announcing raw XAML content or
/// an empty string for icon-only and class-driven controls.
/// </summary>
public static class NovaAutomation
{
    public static void SetName(Control control, string textKey)
    {
        ArgumentNullException.ThrowIfNull(control);
        AutomationProperties.SetName(control, NovaStrings.Get(textKey));
    }

    public static void SetHelpText(Control control, string textKey)
    {
        ArgumentNullException.ThrowIfNull(control);
        AutomationProperties.SetHelpText(control, NovaStrings.Get(textKey));
    }

    public static void SetAutomationId(Control control, string id)
    {
        ArgumentNullException.ThrowIfNull(control);
        AutomationProperties.SetAutomationId(control, id);
    }

    /// <summary>
    /// Marks a text element as a live region. Status rows use
    /// <see cref="AutomationLiveSetting.Polite"/> so assistive technology hears
    /// command results without stealing focus; errors use <c>Assertive</c>.
    /// </summary>
    public static void SetLiveSetting(Control control, AutomationLiveSetting setting)
    {
        ArgumentNullException.ThrowIfNull(control);
        AutomationProperties.SetLiveSetting(control, setting);
    }

    /// <summary>
    /// Decorates a status text block: name + polite live region. Text blocks carry
    /// no automation name of their own, so the name is derived from the current
    /// text at call time and the live setting carries later updates.
    /// </summary>
    public static void MarkStatus(TextBlock text, AutomationLiveSetting setting = AutomationLiveSetting.Polite)
    {
        ArgumentNullException.ThrowIfNull(text);
        AutomationProperties.SetName(text, text.Text ?? string.Empty);
        AutomationProperties.SetLiveSetting(text, setting);
    }
}

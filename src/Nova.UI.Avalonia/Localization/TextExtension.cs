using Avalonia.Markup.Xaml;
using Nova.UI.Core.Localization;

namespace Nova.UI.Avalonia.Localization;

/// <summary>
/// XAML access to the text catalog: <c>Text="{loc:Text shell.file}"</c>.
///
/// Resolution happens when the XAML is loaded, so the host must install a
/// catalog before building its windows. A swapped catalog applies to new views, and
/// the key itself is shown when a translation is missing.
/// </summary>
public sealed class TextExtension : MarkupExtension
{
    public TextExtension()
    {
    }

    public TextExtension(string key) => Key = key;

    public string Key { get; set; } = string.Empty;

    public override object ProvideValue(IServiceProvider serviceProvider)
        => NovaStrings.Get(Key);
}

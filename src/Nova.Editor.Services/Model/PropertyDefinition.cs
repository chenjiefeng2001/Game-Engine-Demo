using Nova.UI.Core.Localization;

namespace Nova.Editor.Services.Model;

public enum PropertyEditorKind
{
    Number,
    Text,
    Boolean,
    Choice,
    Slider,
    Rect,
    Color,
    Asset,
    BitMask,
}

/// <summary>
/// Editor-facing property metadata. It is not a reflection system: v0.2 keeps
/// the schema explicit so command validation and UI rendering are deterministic.
/// </summary>
public sealed record PropertyDefinition(
    string Key,
    string Label,
    PropertyEditorKind Kind,
    object? DefaultValue = null,
    double? Minimum = null,
    double? Maximum = null,
    double Step = 1,
    string Format = "0.###",
    IReadOnlyList<string>? Options = null,
    bool Integer = false)
{
    public bool TryCoerce(object? input, out object? value, out string? error)
    {
        value = null;
        error = null;

        switch (Kind)
        {
            case PropertyEditorKind.Number:
            case PropertyEditorKind.Slider:
            case PropertyEditorKind.BitMask:
                {
                    double number;
                    if (input is double d) number = d;
                    else if (input is float f) number = f;
                    else if (input is int i) number = i;
                    else if (input is string s &&
                             double.TryParse(s, System.Globalization.NumberStyles.Float,
                                 System.Globalization.CultureInfo.InvariantCulture, out var parsed))
                        number = parsed;
                    else
                    {
                        error = NovaStrings.Format("inspector.number.expected", Label);
                        return false;
                    }

                    if (double.IsNaN(number) || double.IsInfinity(number))
                    {
                        error = NovaStrings.Format("inspector.number.finite", Label);
                        return false;
                    }

                    if (Integer && number != Math.Truncate(number))
                    {
                        error = NovaStrings.Format("inspector.number.integer", Label);
                        return false;
                    }

                    if (Minimum.HasValue) number = Math.Max(number, Minimum.Value);
                    if (Maximum.HasValue) number = Math.Min(number, Maximum.Value);
                    value = number;
                    return true;
                }
            case PropertyEditorKind.Text:
            case PropertyEditorKind.Rect:
            case PropertyEditorKind.Asset:
                {
                    if (input is null)
                    {
                        error = NovaStrings.Format("inspector.text.required", Label);
                        return false;
                    }

                    var text = input.ToString() ?? string.Empty;
                    if (text.Length > 512)
                    {
                        error = NovaStrings.Format("inspector.text.max-length", Label, 512);
                        return false;
                    }
                    value = text;
                    return true;
                }
            case PropertyEditorKind.Color:
                {
                    if (input is not string color || !IsHexColor(color))
                    {
                        error = NovaStrings.Format("inspector.color.invalid", Label);
                        return false;
                    }
                    value = color;
                    return true;
                }
            case PropertyEditorKind.Boolean:
                {
                    if (input is bool boolean)
                    {
                        value = boolean;
                        return true;
                    }
                    if (bool.TryParse(input?.ToString(), out var parsedBool))
                    {
                        value = parsedBool;
                        return true;
                    }
                    error = NovaStrings.Format("inspector.boolean.expected", Label);
                    return false;
                }
            case PropertyEditorKind.Choice:
                {
                    var text = input?.ToString() ?? string.Empty;
                    // Imported custom layers are authored as "Custom (8)" and are
                    // valid even though they are not in the fixed option list.
                    if (Options is null || Options.Count == 0
                        || Options.Contains(text, StringComparer.Ordinal)
                        || IsCustomLayerValue(text))
                    {
                        value = text;
                        return true;
                    }
                    error = NovaStrings.Format(
                        "inspector.choice.invalid", Label, string.Join(", ", Options));
                    return false;
                }
            default:
                error = $"Unsupported editor kind '{Kind}'.";
                return false;
        }
    }

    private static bool IsHexColor(string text)
    {
        if (text.Length is not (7 or 9) || text[0] != '#')
            return false;
        for (var index = 1; index < text.Length; index++)
        {
            if (!Uri.IsHexDigit(text[index]))
                return false;
        }
        return true;
    }

    private static bool IsCustomLayerValue(string text)
    {
        const string prefix = "Custom (";
        return text.StartsWith(prefix, StringComparison.Ordinal)
               && text.EndsWith(')')
               && int.TryParse(text.AsSpan(prefix.Length, text.Length - prefix.Length - 1),
                   out var layer)
               && layer >= 0;
    }
}

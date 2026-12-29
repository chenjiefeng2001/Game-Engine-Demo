using System.Globalization;

namespace Nova.Editor.Services.Model;

/// <summary>Pure text/number coercion helpers shared by workspace property writes.</summary>
public static class WorkspaceValueParsing
{
    public static bool IsHexColor(object? input)
    {
        if (input is not string text || text.Length is not (7 or 9) || text[0] != '#')
            return false;
        for (var index = 1; index < text.Length; index++)
        {
            if (!Uri.IsHexDigit(text[index]))
                return false;
        }
        return true;
    }

    /// <summary>Native CameraComponent viewport is "x y width height".</summary>
    public static bool IsViewport(object? input)
        => TryParseNumberList(input, 4, out var values)
           && values[2] > 0d
           && values[3] > 0d;

    /// <summary>Native CameraComponent bounds is "x0 y0 x1 y1" or empty.</summary>
    public static bool IsBounds(object? input)
    {
        if (input is string text && string.IsNullOrWhiteSpace(text))
            return true;

        return TryParseNumberList(input, 4, out var values)
               && values[2] >= values[0]
               && values[3] >= values[1];
    }

    public static bool TryParseNumberList(
        object? input, int count, out double[] values)
    {
        values = [];
        if (input is not string text)
            return false;

        var parts = text.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
        if (parts.Length != count)
            return false;

        var parsed = new double[count];
        for (var index = 0; index < count; index++)
        {
            if (!double.TryParse(
                    parts[index],
                    NumberStyles.Float,
                    CultureInfo.InvariantCulture,
                    out parsed[index])
                || !double.IsFinite(parsed[index]))
            {
                return false;
            }
        }

        values = parsed;
        return true;
    }

    public static string Format(object? value) => value switch
    {
        null => "null",
        IFormattable formattable => formattable.ToString(
            null, CultureInfo.InvariantCulture),
        _ => value.ToString() ?? string.Empty,
    };
}

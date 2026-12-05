using System.Diagnostics;
using System.Globalization;

namespace Nova.Editor.Services.Diagnostics;

/// <summary>
/// Parsed <c>file:line</c> source location from an engine log record. Windows
/// drive letters are preserved; only the last colon is treated as the line
/// separator.
/// </summary>
public readonly record struct SourceLocation(string Path, int Line)
{
    public static bool TryParse(string? source, out SourceLocation location)
    {
        location = default;
        if (string.IsNullOrWhiteSpace(source))
            return false;

        var text = source.Trim();
        var colon = text.LastIndexOf(':');
        if (colon <= 0 || colon == text.Length - 1)
            return false;

        if (!int.TryParse(
                text.AsSpan(colon + 1),
                NumberStyles.None,
                CultureInfo.InvariantCulture,
                out var line)
            || line <= 0)
        {
            return false;
        }

        var path = text[..colon];
        if (string.IsNullOrWhiteSpace(path))
            return false;

        location = new SourceLocation(path, line);
        return true;
    }
}

/// <summary>
/// Opens a source location in an external editor. The console never executes
/// arbitrary text: the file must exist, and the command uses ArgumentList so a
/// path cannot become a shell fragment.
/// </summary>
public static class SourceNavigator
{
    public static bool TryOpen(string? source, out string? error)
    {
        error = null;
        if (!SourceLocation.TryParse(source, out var location))
        {
            error = "the selected row has no file:line source";
            return false;
        }

        var path = Path.GetFullPath(location.Path);
        if (!File.Exists(path))
        {
            error = $"source file not found: {path}";
            return false;
        }

        // Prefer VS Code's goto form; fall back to the OS file association.
        try
        {
            var start = new ProcessStartInfo("code")
            {
                UseShellExecute = false,
                CreateNoWindow = true,
            };
            start.ArgumentList.Add("--goto");
            start.ArgumentList.Add($"{path}:{location.Line}");
            Process.Start(start);
            return true;
        }
        catch
        {
            // `code` is optional; the default editor is the fallback.
        }

        try
        {
            Process.Start(new ProcessStartInfo(path) { UseShellExecute = true });
            return true;
        }
        catch (Exception ex)
        {
            error = ex.Message;
            return false;
        }
    }
}

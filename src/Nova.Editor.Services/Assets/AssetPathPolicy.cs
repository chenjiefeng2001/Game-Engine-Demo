using Nova.UI.Core.Localization;

namespace Nova.Editor.Services.Assets;

public enum AssetPathError
{
    None,
    Empty,
    Rooted,
    Traversal,
    Hidden,
    OutsideRoot,
    ReparsePoint,
    InvalidSegment,
}

/// <summary>
/// One policy for catalog paths, drag payloads, index entries and filesystem
/// enumeration. The asset root is a security boundary: a relative path must
/// never be able to escape it through a drive, UNC path, traversal segment,
/// hidden metadata directory or reparse point.
/// </summary>
public static class AssetPathPolicy
{
    public const string InternalDirectory = ".nova";

    public static bool IsHiddenSegment(string segment)
        => segment.Length > 0 && segment[0] == '.';

    public static bool IsVisibleRelative(string? relativePath)
    {
        if (string.IsNullOrWhiteSpace(relativePath))
            return false;

        var normalized = relativePath.Replace('\\', '/').Trim('/');
        if (normalized.Length == 0)
            return false;

        return normalized.Split('/', StringSplitOptions.RemoveEmptyEntries)
            .All(segment => !IsHiddenSegment(segment));
    }

    public static bool IsVisibleRelative(ReadOnlySpan<char> relativePath)
        => IsVisibleRelative(relativePath.ToString());

    public static bool TryNormalize(
        string? input,
        out string normalized,
        out AssetPathError error)
    {
        normalized = string.Empty;
        error = AssetPathError.None;

        if (string.IsNullOrWhiteSpace(input))
        {
            error = AssetPathError.Empty;
            return false;
        }

        var candidate = input.Trim().Replace('\\', '/');
        if (candidate.Length == 0)
        {
            error = AssetPathError.Empty;
            return false;
        }

        if (candidate.StartsWith("//", StringComparison.Ordinal)
            || Path.IsPathRooted(candidate)
            || (candidate.Length >= 2 && candidate[1] == ':'))
        {
            error = AssetPathError.Rooted;
            return false;
        }

        var segments = candidate.Split('/');
        foreach (var segment in segments)
        {
            if (segment.Length == 0
                || string.Equals(segment, ".", StringComparison.Ordinal)
                || string.Equals(segment, "..", StringComparison.Ordinal))
            {
                error = AssetPathError.Traversal;
                return false;
            }

            if (IsHiddenSegment(segment))
            {
                error = AssetPathError.Hidden;
                return false;
            }

            if (segment.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
            {
                error = AssetPathError.InvalidSegment;
                return false;
            }
        }

        normalized = string.Join('/', segments);
        return true;
    }

    /// <summary>
    /// Full-path containment check. This complements <see cref="TryNormalize"/>
    /// because callers may receive an absolute path from an index or a native
    /// payload.
    /// </summary>
    public static bool IsWithinRoot(string rootPath, string fullPath)
    {
        if (string.IsNullOrWhiteSpace(rootPath) || string.IsNullOrWhiteSpace(fullPath))
            return false;

        try
        {
            var root = Path.GetFullPath(rootPath)
                .TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)
                + Path.DirectorySeparatorChar;
            var target = Path.GetFullPath(fullPath);
            var comparison = OperatingSystem.IsWindows()
                ? StringComparison.OrdinalIgnoreCase
                : StringComparison.Ordinal;
            return target.StartsWith(root, comparison)
                   && !string.Equals(
                       target.TrimEnd(Path.DirectorySeparatorChar),
                       root.TrimEnd(Path.DirectorySeparatorChar),
                       comparison);
        }
        catch (Exception ex) when (ex is ArgumentException
                                       or NotSupportedException
                                       or PathTooLongException)
        {
            return false;
        }
    }

    /// <summary>
    /// Conservative symlink/junction guard. Existing reparse points below the
    /// asset root are rejected; following them would let a path appear to be
    /// inside the root while resolving outside it.
    /// </summary>
    public static bool ContainsReparsePoint(string rootPath, string fullPath)
    {
        try
        {
            var root = Path.GetFullPath(rootPath);
            if (Directory.Exists(root)
                && (File.GetAttributes(root) & FileAttributes.ReparsePoint) != 0)
            {
                return true;
            }

            var target = Path.GetFullPath(fullPath);
            var relative = Path.GetRelativePath(root, target);
            if (relative.StartsWith("..", StringComparison.Ordinal)
                || Path.IsPathRooted(relative))
            {
                return true;
            }

            var current = root;
            foreach (var segment in relative.Split(
                         Path.DirectorySeparatorChar,
                         Path.AltDirectorySeparatorChar))
            {
                if (segment.Length == 0 || segment == ".")
                    continue;
                current = Path.Combine(current, segment);
                if (!File.Exists(current) && !Directory.Exists(current))
                    break;

                if ((File.GetAttributes(current) & FileAttributes.ReparsePoint) != 0)
                    return true;
            }

            return false;
        }
        catch (Exception ex) when (ex is IOException
                                       or UnauthorizedAccessException
                                       or ArgumentException
                                       or NotSupportedException)
        {
            // Fail closed for an existing target we cannot inspect.
            return true;
        }
    }

    public static bool IsSafeFullPath(
        string rootPath,
        string fullPath,
        out AssetPathError error)
    {
        error = AssetPathError.None;
        if (!IsWithinRoot(rootPath, fullPath))
        {
            error = AssetPathError.OutsideRoot;
            return false;
        }
        if (ContainsReparsePoint(rootPath, fullPath))
        {
            error = AssetPathError.ReparsePoint;
            return false;
        }
        return true;
    }

    public static string Describe(AssetPathError error) => error switch
    {
        AssetPathError.Empty => NovaStrings.Get("assets.error.path.empty"),
        AssetPathError.Rooted => NovaStrings.Get("assets.error.path.rooted"),
        AssetPathError.Traversal => NovaStrings.Get("assets.error.path.traversal"),
        AssetPathError.Hidden => NovaStrings.Get("assets.error.path.hidden"),
        AssetPathError.OutsideRoot => NovaStrings.Get("assets.error.path.outside-root"),
        AssetPathError.ReparsePoint => NovaStrings.Get("assets.error.path.reparse"),
        AssetPathError.InvalidSegment => NovaStrings.Get("assets.error.path.invalid-segment"),
        _ => string.Empty,
    };
}

public static class AssetMovePolicy
{
    /// <summary>
    /// Kinds whose managed references are understood by the scene and prefab
    /// consumers. Scene/prefab ownership files are protected separately.
    /// </summary>
    public static bool IsMovableKind(AssetKind kind)
        => kind is AssetKind.Image
            or AssetKind.Mesh
            or AssetKind.Material
            or AssetKind.Script
            or AssetKind.Wasm;
}

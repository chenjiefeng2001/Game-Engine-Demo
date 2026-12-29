using System.Text.Json;
using Nova.Editor.Services.Assets;

namespace Nova.Editor.Services.Projects;

public sealed record ProjectSceneInfo(
    string ProjectRoot,
    string SceneRelativePath,
    string SceneFullPath,
    string ManifestFullPath);

/// <summary>
/// Resolves a project's default scene from <c>.nova/project.json</c> or by
/// discovering <c>assets&#47;*&#47;Main.scene</c>, instead of hardcoding a single
/// repository demo path in the application entry point.
/// </summary>
public static class ProjectLocator
{
    public const string MetadataRelativePath = ".nova/project.json";

    public static bool TryResolveScene(
        string projectRoot,
        string? requestedScene,
        out ProjectSceneInfo? info,
        out string? error)
    {
        info = null;
        error = null;
        if (string.IsNullOrWhiteSpace(projectRoot))
        {
            error = "project root is empty";
            return false;
        }

        string root;
        try
        {
            root = Path.GetFullPath(projectRoot);
        }
        catch (Exception ex) when (ex is ArgumentException or NotSupportedException
                                       or PathTooLongException)
        {
            error = "invalid project root: " + ex.Message;
            return false;
        }
        if (!Directory.Exists(root))
        {
            error = "project root does not exist";
            return false;
        }

        var candidate = requestedScene;
        var fromMetadata = false;
        if (string.IsNullOrWhiteSpace(candidate))
        {
            candidate = ReadMetadataScene(root, out fromMetadata);
        }
        if (!string.IsNullOrWhiteSpace(candidate))
        {
            if (!TryResolveRelativeScene(root, candidate!, out info, out error))
            {
                if (fromMetadata || !string.IsNullOrWhiteSpace(requestedScene))
                    return false;
            }
            else
            {
                return true;
            }
        }

        // Deterministic discovery: prefer assets/<folder>/Main.scene, then any
        // scene with a sibling manifest sorted by project-relative path.
        var assetsRoot = Path.Combine(root, "assets");
        if (!Directory.Exists(assetsRoot))
        {
            error = "project has no assets directory";
            return false;
        }
        var discovered = Directory
            .EnumerateFiles(assetsRoot, "Main.scene", SearchOption.AllDirectories)
            .OrderBy(path => Path.GetRelativePath(root, path),
                StringComparer.OrdinalIgnoreCase)
            .Concat(Directory
                .EnumerateFiles(assetsRoot, "*.scene", SearchOption.AllDirectories)
                .OrderBy(path => Path.GetRelativePath(root, path),
                    StringComparer.OrdinalIgnoreCase))
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .ToArray();
        foreach (var scenePath in discovered)
        {
            var manifestPath = Path.Combine(
                Path.GetDirectoryName(scenePath) ?? root, "manifest.json");
            if (!File.Exists(manifestPath))
                continue;
            var relative = Path.GetRelativePath(root, scenePath)
                .Replace('\\', '/');
            info = new ProjectSceneInfo(root, relative, scenePath, manifestPath);
            return true;
        }

        error = "project has no scene with a manifest";
        return false;
    }

    public static string? ReadMetadataScene(string root, out bool found)
    {
        found = false;
        var metadata = Path.Combine(root, ".nova", "project.json");
        if (!File.Exists(metadata))
            return null;
        try
        {
            using var parsed = JsonDocument.Parse(File.ReadAllText(metadata));
            if (parsed.RootElement.ValueKind != JsonValueKind.Object)
                return null;
            if (!parsed.RootElement.TryGetProperty("scene", out var scene) ||
                scene.ValueKind != JsonValueKind.String)
                return null;
            found = true;
            return scene.GetString();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException
                                       or JsonException)
        {
            return null;
        }
    }

    private static bool TryResolveRelativeScene(
        string root, string relative, out ProjectSceneInfo? info, out string? error)
    {
        info = null;
        error = null;
        var normalized = relative.Replace('\\', '/').Trim();
        while (normalized.StartsWith("./", StringComparison.Ordinal))
            normalized = normalized[2..];
        if (normalized.Length == 0 || normalized.StartsWith('/') ||
            Path.IsPathRooted(normalized) ||
            (normalized.Length >= 2 && normalized[1] == ':') ||
            normalized.Split('/').Any(segment =>
                segment.Length == 0 || segment is "." or ".."))
        {
            error = "scene path must be project-relative without traversal";
            return false;
        }
        var scenePath = Path.GetFullPath(
            Path.Combine(root, normalized.Replace('/', Path.DirectorySeparatorChar)));
        if (!AssetPathPolicy.IsWithinRoot(root, scenePath))
        {
            error = "scene path escapes the project root";
            return false;
        }
        if (!File.Exists(scenePath))
        {
            error = "scene file does not exist: " + normalized;
            return false;
        }
        var manifestPath = Path.Combine(
            Path.GetDirectoryName(scenePath) ?? root, "manifest.json");
        if (!File.Exists(manifestPath))
        {
            error = "scene manifest does not exist beside " + normalized;
            return false;
        }
        info = new ProjectSceneInfo(root, normalized, scenePath, manifestPath);
        return true;
    }
}

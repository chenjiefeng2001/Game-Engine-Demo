using System.Text;
using System.Text.Json;

namespace Nova.Editor.Services.Projects;

public sealed record RecentProjectEntry(
    string Path,
    string SceneRelativePath,
    DateTimeOffset LastOpenedUtc,
    string? ThumbnailPath = null);

public sealed record RecentProjectSnapshot(
    RecentProjectEntry Entry,
    string Name,
    bool IsValid,
    string? ValidationError,
    DateTimeOffset LastModifiedUtc,
    string? ThumbnailPath);

/// <summary>
/// Small bounded recent-project list stored under the user's local app data.
/// Loading never trusts stored paths: each row is revalidated against the
/// filesystem and broken entries are surfaced instead of crashing the hub.
/// </summary>
public sealed class RecentProjectStore
{
    public const int MaxEntries = 12;
    private readonly string _filePath;

    public RecentProjectStore(string? filePath = null)
    {
        _filePath = string.IsNullOrWhiteSpace(filePath)
            ? DefaultPath()
            : Path.GetFullPath(filePath);
    }

    public string FilePath => _filePath;

    public static string DefaultPath()
    {
        var local = Environment.GetFolderPath(
            Environment.SpecialFolder.LocalApplicationData);
        if (string.IsNullOrWhiteSpace(local))
            local = Path.Combine(Path.GetTempPath(), "NovaEditor");
        return Path.Combine(local, "NovaEditor", "recent-projects.json");
    }

    public IReadOnlyList<RecentProjectEntry> Load()
    {
        if (!File.Exists(_filePath))
            return [];
        try
        {
            using var parsed = JsonDocument.Parse(File.ReadAllText(_filePath));
            var root = parsed.RootElement;
            if (root.ValueKind != JsonValueKind.Object ||
                !root.TryGetProperty("projects", out var projects) ||
                projects.ValueKind != JsonValueKind.Array)
                return [];
            var result = new List<RecentProjectEntry>();
            foreach (var item in projects.EnumerateArray())
            {
                if (item.ValueKind != JsonValueKind.Object ||
                    !item.TryGetProperty("path", out var path) ||
                    path.ValueKind != JsonValueKind.String ||
                    string.IsNullOrWhiteSpace(path.GetString()))
                    continue;
                string normalized;
                try
                {
                    normalized = Path.GetFullPath(path.GetString()!);
                }
                catch (Exception ex) when (ex is ArgumentException
                                               or NotSupportedException
                                               or PathTooLongException)
                {
                    continue;
                }
                var scene = item.TryGetProperty("scene", out var sceneElement) &&
                            sceneElement.ValueKind == JsonValueKind.String
                    ? sceneElement.GetString() ?? string.Empty
                    : string.Empty;
                var opened = item.TryGetProperty("lastOpenedUtc", out var openedElement) &&
                             openedElement.ValueKind == JsonValueKind.String &&
                             DateTimeOffset.TryParse(openedElement.GetString(),
                                 out var parsedOpened)
                    ? parsedOpened
                    : DateTimeOffset.MinValue;
                var thumbnail = item.TryGetProperty("thumbnail", out var thumbElement) &&
                                thumbElement.ValueKind == JsonValueKind.String
                    ? thumbElement.GetString()
                    : null;
                if (result.Any(entry => string.Equals(entry.Path, normalized,
                        StringComparison.OrdinalIgnoreCase)))
                    continue;
                result.Add(new RecentProjectEntry(
                    normalized, scene, opened, thumbnail));
                if (result.Count >= MaxEntries)
                    break;
            }
            return result
                .OrderByDescending(entry => entry.LastOpenedUtc)
                .ToArray();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException
                                       or JsonException)
        {
            return [];
        }
    }

    public IReadOnlyList<RecentProjectEntry> AddOrUpdate(
        string projectRoot, string sceneRelativePath, string? thumbnailPath = null)
    {
        string normalized;
        try
        {
            normalized = Path.GetFullPath(projectRoot);
        }
        catch (Exception ex) when (ex is ArgumentException or NotSupportedException
                                       or PathTooLongException)
        {
            return Load();
        }
        var entries = Load().ToList();
        entries.RemoveAll(entry => string.Equals(
            entry.Path, normalized, StringComparison.OrdinalIgnoreCase));
        entries.Insert(0, new RecentProjectEntry(
            normalized,
            sceneRelativePath.Replace('\\', '/'),
            DateTimeOffset.UtcNow,
            string.IsNullOrWhiteSpace(thumbnailPath)
                ? DiscoverThumbnail(normalized)
                : Path.GetFullPath(thumbnailPath)));
        if (entries.Count > MaxEntries)
            entries.RemoveRange(MaxEntries, entries.Count - MaxEntries);
        Save(entries);
        return entries;
    }

    public IReadOnlyList<RecentProjectEntry> Remove(string projectRoot)
    {
        var entries = Load().ToList();
        entries.RemoveAll(entry => string.Equals(
            entry.Path, projectRoot, StringComparison.OrdinalIgnoreCase));
        Save(entries);
        return entries;
    }

    public IReadOnlyList<RecentProjectSnapshot> Snapshot()
    {
        var snapshots = new List<RecentProjectSnapshot>();
        foreach (var entry in Load())
        {
            var valid = ProjectLocator.TryResolveScene(
                entry.Path, entry.SceneRelativePath, out var info, out var error);
            var modified = DateTimeOffset.MinValue;
            try
            {
                var directory = new DirectoryInfo(entry.Path);
                if (directory.Exists)
                    modified = directory.LastWriteTimeUtc;
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
            {
                modified = DateTimeOffset.MinValue;
            }
            var name = Path.GetFileName(entry.Path.TrimEnd(
                Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar));
            if (string.IsNullOrWhiteSpace(name))
                name = entry.Path;
            var thumbnail = ResolveThumbnail(entry);
            snapshots.Add(new RecentProjectSnapshot(
                entry, name, valid && info is not null, error,
                modified, thumbnail));
        }
        return snapshots;
    }

    private static string? ResolveThumbnail(RecentProjectEntry entry)
    {
        if (!string.IsNullOrWhiteSpace(entry.ThumbnailPath) &&
            File.Exists(entry.ThumbnailPath))
            return entry.ThumbnailPath;
        var discovered = DiscoverThumbnail(entry.Path);
        return discovered is not null && File.Exists(discovered)
            ? discovered
            : null;
    }

    private static string? DiscoverThumbnail(string projectRoot)
    {
        try
        {
            var assets = Path.Combine(projectRoot, "assets");
            if (!Directory.Exists(assets))
                return null;
            return Directory
                .EnumerateFiles(assets, "*.png", SearchOption.AllDirectories)
                .OrderBy(path => Path.GetRelativePath(projectRoot, path),
                    StringComparer.OrdinalIgnoreCase)
                .FirstOrDefault();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    private void Save(IReadOnlyList<RecentProjectEntry> entries)
    {
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(_filePath)!);
            var temp = _filePath + ".tmp";
            var json = JsonSerializer.Serialize(new
            {
                format = 1,
                projects = entries.Select(entry => new
                {
                    path = entry.Path,
                    scene = entry.SceneRelativePath,
                    lastOpenedUtc = entry.LastOpenedUtc.ToString("O"),
                    thumbnail = entry.ThumbnailPath,
                }).ToArray(),
            }, new JsonSerializerOptions { WriteIndented = true });
            File.WriteAllText(temp, json,
                new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
            File.Move(temp, _filePath, overwrite: true);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            // Recent history is a convenience; an unwritable profile must not
            // block opening or creating a project.
        }
    }
}

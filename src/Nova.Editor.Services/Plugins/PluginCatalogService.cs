using System.Globalization;
using System.Text;
using System.Text.Json;
using Nova.Editor.Services.Assets;

namespace Nova.Editor.Services.Plugins;

public enum PluginCatalogState
{
    Validated,
    Loaded,
    RejectedManifest,
    RejectedEntry,
    RejectedMissingDependency,
    RejectedCycle,
    RejectedMetadata,
    LoadFailed,
}

public sealed record PluginDependencyInfo(
    string Name, string VersionConstraint, bool Optional);

public sealed record PluginCatalogEntry(
    string Id,
    string Name,
    string Version,
    string Kind,
    string Description,
    string Directory,
    string EntryPath,
    IReadOnlyList<string> Permissions,
    IReadOnlyList<PluginDependencyInfo> Dependencies,
    PluginCatalogState State,
    string Diagnostic,
    int LoadOrder,
    long LoadMicros,
    bool HasRuntimeState,
    bool Enabled,
    bool Running,
    long UpdateCalls,
    long ReloadCount)
{
    public bool IsUsable => State is PluginCatalogState.Validated
        or PluginCatalogState.Loaded;
}

public sealed record PluginCatalogSnapshot(
    string PluginsRoot,
    IReadOnlyList<PluginCatalogEntry> Entries,
    string? Error);

/// <summary>
/// Read-only managed projection of the declarative plugin manifest format
/// (U3.3). Validates plugin.json, SemVer constraints, permissions and the
/// dependency DAG, then merges an optional native runtime-report.json produced
/// by <c>PluginManager::WriteReportJson</c> so the editor shows real loaded /
/// fault state instead of inventing execution.
/// </summary>
public static class PluginCatalogService
{
    public const string ManifestFileName = "plugin.json";
    public const string RuntimeReportFileName = "runtime-report.json";

    private static readonly HashSet<string> KnownPermissions =
        new(StringComparer.Ordinal)
        {
            "editor.ui", "scene.read", "scene.write", "asset.read",
            "asset.write", "render.pass", "importer", "native.load",
        };

    private sealed class MutableEntry
    {
        public required string Id;
        public required string Name;
        public required string Version;
        public string Kind = "native";
        public string Description = string.Empty;
        public string Directory = string.Empty;
        public string EntryPath = string.Empty;
        public List<string> Permissions = [];
        public List<PluginDependencyInfo> Dependencies = [];
        public PluginCatalogState State = PluginCatalogState.Validated;
        public string Diagnostic = string.Empty;
        public int LoadOrder = -1;
        public long LoadMicros;
        public bool HasRuntimeState;
        public bool Enabled = true;
        public bool Running;
        public long UpdateCalls;
        public long ReloadCount;
        public bool Pending;
        public SemVer ParsedVersion;
    }

    public static PluginCatalogSnapshot Scan(string pluginsRoot)
    {
        var root = string.IsNullOrWhiteSpace(pluginsRoot)
            ? string.Empty
            : Path.GetFullPath(pluginsRoot);
        if (string.IsNullOrWhiteSpace(root) || !Directory.Exists(root))
            return new PluginCatalogSnapshot(root, [], null);

        var entries = new List<MutableEntry>();
        IEnumerable<string> directories;
        try
        {
            directories = Directory.EnumerateDirectories(root)
                .Where(directory => File.Exists(
                    Path.Combine(directory, ManifestFileName)))
                .OrderBy(directory => directory, StringComparer.OrdinalIgnoreCase)
                .ToArray();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            return new PluginCatalogSnapshot(root, [], ex.Message);
        }

        foreach (var directory in directories)
            entries.Add(ReadEntry(directory));

        RejectDuplicateIds(entries);
        ValidateDependencies(entries);
        var ordered = OrderByDependencies(entries);
        MergeRuntimeReport(root, entries);

        var projected = entries
            .Select(entry => new PluginCatalogEntry(
                entry.Id,
                entry.Name,
                entry.Version,
                entry.Kind,
                entry.Description,
                entry.Directory,
                entry.EntryPath,
                entry.Permissions.ToArray(),
                entry.Dependencies.ToArray(),
                entry.State,
                entry.Diagnostic,
                entry.LoadOrder,
                entry.LoadMicros,
                entry.HasRuntimeState,
                entry.Enabled,
                entry.Running,
                entry.UpdateCalls,
                entry.ReloadCount))
            .ToArray();
        return new PluginCatalogSnapshot(root, projected, null);
    }

    public static string ComputeSignature(PluginCatalogSnapshot snapshot)
    {
        var builder = new StringBuilder();
        builder.Append(snapshot.PluginsRoot).Append('\n');
        builder.Append(snapshot.Error ?? string.Empty).Append('\n');
        foreach (var entry in snapshot.Entries)
        {
            builder.Append(entry.Id).Append('\u001f')
                .Append(entry.Name).Append('\u001f')
                .Append(entry.Version).Append('\u001f')
                .Append(entry.Kind).Append('\u001f')
                .Append(entry.Description).Append('\u001f')
                .Append(entry.EntryPath).Append('\u001f')
                .Append(entry.State).Append('\u001f')
                .Append(entry.Diagnostic).Append('\u001f')
                .Append(entry.LoadOrder).Append('\u001f')
                .Append(entry.LoadMicros).Append('\u001f')
                .Append(entry.HasRuntimeState).Append('\u001f')
                .Append(entry.Enabled).Append('\u001f')
                .Append(entry.Running).Append('\u001f')
                .Append(entry.UpdateCalls).Append('\u001f')
                .Append(entry.ReloadCount).Append('\u001f')
                .Append(string.Join(",", entry.Permissions)).Append('\u001f')
                .Append(string.Join(";", entry.Dependencies.Select(
                    dependency => dependency.Name + "@" +
                                  dependency.VersionConstraint + ":" +
                                  dependency.Optional)))
                .Append('\n');
        }
        return builder.ToString();
    }

    private static MutableEntry ReadEntry(string directory)
    {
        var entry = new MutableEntry
        {
            Id = string.Empty,
            Name = string.Empty,
            Version = string.Empty,
            Directory = directory,
            Pending = true,
        };
        try
        {
            using var document = JsonDocument.Parse(File.ReadAllText(
                Path.Combine(directory, ManifestFileName)));
            var root = document.RootElement;
            if (root.ValueKind != JsonValueKind.Object)
                return Reject(entry, PluginCatalogState.RejectedManifest,
                    "manifest is not a JSON object");
            if (!root.TryGetProperty("format", out var format) ||
                format.ValueKind != JsonValueKind.Number ||
                !format.TryGetInt32(out var formatVersion) ||
                formatVersion != 1)
                return Reject(entry, PluginCatalogState.RejectedManifest,
                    "unsupported manifest format");
            if (root.TryGetProperty("kind", out var kindProperty))
            {
                if (kindProperty.ValueKind != JsonValueKind.String)
                    return Reject(entry, PluginCatalogState.RejectedManifest,
                        "manifest kind must be a string");
                entry.Kind = kindProperty.GetString() ?? string.Empty;
                if (entry.Kind is not ("native" or "script" or "wasm"))
                    return Reject(entry, PluginCatalogState.RejectedManifest,
                        "unknown manifest kind: " + entry.Kind);
            }
            if (!root.TryGetProperty("id", out var idProperty) ||
                idProperty.ValueKind != JsonValueKind.String)
                return Reject(entry, PluginCatalogState.RejectedManifest,
                    "manifest requires string id");
            entry.Id = idProperty.GetString() ?? string.Empty;
            if (!IsValidId(entry.Id))
                return Reject(entry, PluginCatalogState.RejectedManifest,
                    "invalid manifest id");
            if (root.TryGetProperty("name", out var nameProperty))
            {
                if (nameProperty.ValueKind != JsonValueKind.String)
                    return Reject(entry, PluginCatalogState.RejectedManifest,
                        "manifest name must be a string");
                entry.Name = nameProperty.GetString() ?? string.Empty;
            }
            else
            {
                entry.Name = entry.Id;
            }
            if (entry.Name.Length == 0 ||
                Encoding.UTF8.GetByteCount(entry.Name) > 128)
                return Reject(entry, PluginCatalogState.RejectedManifest,
                    "manifest name must be 1..128 chars");
            if (root.TryGetProperty("description", out var description))
            {
                if (description.ValueKind != JsonValueKind.String)
                    return Reject(entry, PluginCatalogState.RejectedManifest,
                        "manifest description must be a string");
                entry.Description = description.GetString() ?? string.Empty;
                if (Encoding.UTF8.GetByteCount(entry.Description) > 1024)
                    return Reject(entry, PluginCatalogState.RejectedManifest,
                        "manifest text field too long");
            }
            foreach (var (field, maxBytes) in new[]
                     {
                         ("author", 128),
                         ("website", 256),
                     })
            {
                if (!root.TryGetProperty(field, out var textProperty))
                    continue;
                if (textProperty.ValueKind != JsonValueKind.String)
                    return Reject(entry, PluginCatalogState.RejectedManifest,
                        "manifest " + field + " must be a string");
                if (Encoding.UTF8.GetByteCount(
                        textProperty.GetString() ?? string.Empty) > maxBytes)
                    return Reject(entry, PluginCatalogState.RejectedManifest,
                        "manifest text field too long");
            }
            if (!root.TryGetProperty("version", out var versionProperty) ||
                versionProperty.ValueKind != JsonValueKind.String ||
                !SemVer.TryParse(versionProperty.GetString(), out var parsed))
                return Reject(entry, PluginCatalogState.RejectedManifest,
                    "manifest requires semver version");
            entry.Version = versionProperty.GetString()!;
            entry.ParsedVersion = parsed;
            if (!root.TryGetProperty("entry", out var entryProperty) ||
                entryProperty.ValueKind != JsonValueKind.String)
                return Reject(entry, PluginCatalogState.RejectedManifest,
                    "manifest requires entry library path");
            var relativeEntry = entryProperty.GetString() ?? string.Empty;
            if (!IsSafeRelativePath(relativeEntry))
                return Reject(entry, PluginCatalogState.RejectedManifest,
                    "manifest entry must be plugin-relative");
            var extension = Path.GetExtension(relativeEntry)
                .ToLowerInvariant();
            if (entry.Kind == "script" && extension != ".lua")
                return Reject(entry, PluginCatalogState.RejectedManifest,
                    "script plugin entry must be a .lua file");
            if (entry.Kind == "wasm" && extension != ".wasm")
                return Reject(entry, PluginCatalogState.RejectedManifest,
                    "wasm plugin entry must be a .wasm file");

            if (root.TryGetProperty("permissions", out var permissions))
            {
                if (permissions.ValueKind != JsonValueKind.Array ||
                    permissions.GetArrayLength() > 32)
                    return Reject(entry, PluginCatalogState.RejectedManifest,
                        "permissions must be an array of <=32 entries");
                foreach (var permission in permissions.EnumerateArray())
                {
                    if (permission.ValueKind != JsonValueKind.String)
                        return Reject(entry, PluginCatalogState.RejectedManifest,
                            "permission entries must be strings");
                    var value = permission.GetString() ?? string.Empty;
                    if (!KnownPermissions.Contains(value))
                        return Reject(entry, PluginCatalogState.RejectedManifest,
                            "unknown permission: " + value);
                    if (!entry.Permissions.Contains(value, StringComparer.Ordinal))
                        entry.Permissions.Add(value);
                }
            }
            if (root.TryGetProperty("dependencies", out var dependencies))
            {
                if (dependencies.ValueKind != JsonValueKind.Array ||
                    dependencies.GetArrayLength() > 64)
                    return Reject(entry, PluginCatalogState.RejectedManifest,
                        "dependencies must be an array of <=64 entries");
                foreach (var dependency in dependencies.EnumerateArray())
                {
                    string depName = string.Empty;
                    string constraint = string.Empty;
                    var optional = false;
                    if (dependency.ValueKind == JsonValueKind.String)
                    {
                        depName = dependency.GetString() ?? string.Empty;
                    }
                    else if (dependency.ValueKind == JsonValueKind.Object)
                    {
                        if (!dependency.TryGetProperty("name", out var depNameProp) ||
                            depNameProp.ValueKind != JsonValueKind.String)
                            return Reject(entry, PluginCatalogState.RejectedManifest,
                                "dependency object requires name");
                        depName = depNameProp.GetString() ?? string.Empty;
                        if (dependency.TryGetProperty("version", out var depVer))
                        {
                            if (depVer.ValueKind != JsonValueKind.String)
                                return Reject(entry,
                                    PluginCatalogState.RejectedManifest,
                                    "dependency version must be a string");
                            constraint = depVer.GetString() ?? string.Empty;
                        }
                        if (dependency.TryGetProperty("optional", out var opt))
                        {
                            if (opt.ValueKind is not (JsonValueKind.True
                                or JsonValueKind.False))
                                return Reject(entry,
                                    PluginCatalogState.RejectedManifest,
                                    "dependency optional must be a boolean");
                            optional = opt.GetBoolean();
                        }
                    }
                    else
                    {
                        return Reject(entry, PluginCatalogState.RejectedManifest,
                            "dependency entries must be strings or objects");
                    }
                    if (depName.Length == 0 || depName == entry.Id)
                        return Reject(entry, PluginCatalogState.RejectedManifest,
                            "invalid dependency name");
                    if (constraint.Length > 0 &&
                        !VersionSatisfies(new SemVer(0, 0, 0, string.Empty),
                            constraint, out var constraintError))
                    {
                        if (!string.IsNullOrEmpty(constraintError))
                            return Reject(entry,
                                PluginCatalogState.RejectedManifest,
                                constraintError);
                    }
                    entry.Dependencies.Add(new PluginDependencyInfo(
                        depName, constraint, optional));
                }
            }
            // Native plugins loaded by the managed editor runtime must
            // declare the explicit trust permission, mirroring
            // PluginManager::LoadPluginsFromDirectory(..., true). The gate
            // runs after full manifest validation and before entry
            // resolution so malformed manifests still report manifest faults.
            if (entry.Kind == "native" &&
                !entry.Permissions.Contains("native.load",
                    StringComparer.Ordinal))
                return Reject(entry, PluginCatalogState.RejectedManifest,
                    "native plugin requires permission: native.load");

            string entryPath;
            try
            {
                entryPath = Path.GetFullPath(
                    Path.Combine(directory, relativeEntry.Replace('/',
                        Path.DirectorySeparatorChar)));
            }
            catch (Exception ex) when (ex is ArgumentException
                                           or NotSupportedException
                                           or PathTooLongException)
            {
                return Reject(entry, PluginCatalogState.RejectedEntry,
                    "entry library missing");
            }
            if (!File.Exists(entryPath))
                return Reject(entry, PluginCatalogState.RejectedEntry,
                    "entry library missing");
            if (!AssetPathPolicy.IsWithinRoot(directory, entryPath) ||
                AssetPathPolicy.ContainsReparsePoint(directory, entryPath))
                return Reject(entry, PluginCatalogState.RejectedManifest,
                    "manifest entry escapes plugin directory");
            entry.EntryPath = entryPath;
            return entry;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException
                                       or JsonException)
        {
            return Reject(entry, PluginCatalogState.RejectedManifest,
                "manifest unreadable: " + ex.Message);
        }
    }

    private static MutableEntry Reject(
        MutableEntry entry, PluginCatalogState state, string diagnostic)
    {
        entry.State = state;
        entry.Diagnostic = diagnostic;
        entry.Pending = false;
        return entry;
    }

    private static void RejectDuplicateIds(List<MutableEntry> entries)
    {
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (var entry in entries)
        {
            if (entry.Id.Length == 0) continue;
            if (!seen.Add(entry.Id))
            {
                Reject(entry, PluginCatalogState.RejectedManifest,
                    "duplicate plugin id: " + entry.Id);
            }
        }
    }

    private static void ValidateDependencies(List<MutableEntry> entries)
    {
        var byId = new Dictionary<string, MutableEntry>(StringComparer.Ordinal);
        foreach (var entry in entries)
        {
            if (entry.Id.Length > 0)
                byId.TryAdd(entry.Id, entry);
        }

        var changed = true;
        while (changed)
        {
            changed = false;
            foreach (var entry in entries)
            {
                if (!entry.Pending) continue;
                foreach (var dependency in entry.Dependencies)
                {
                    var satisfied = false;
                    var diagnostic = "missing dependency: " + dependency.Name;
                    if (byId.TryGetValue(dependency.Name, out var target))
                    {
                        if (!target.Pending)
                        {
                            if (target.State == PluginCatalogState.Validated ||
                                target.State == PluginCatalogState.Loaded)
                                satisfied = true;
                            else
                                diagnostic = "dependency unavailable: " +
                                             dependency.Name;
                        }
                        else if (VersionSatisfies(target.ParsedVersion,
                                 dependency.VersionConstraint, out _))
                        {
                            satisfied = true;
                        }
                        else
                        {
                            diagnostic = "dependency version mismatch: " +
                                         dependency.Name;
                        }
                    }
                    if (!satisfied && !dependency.Optional)
                    {
                        Reject(entry,
                            PluginCatalogState.RejectedMissingDependency,
                            diagnostic);
                        changed = true;
                        break;
                    }
                }
            }
        }
        foreach (var entry in entries)
        {
            if (entry.Pending && entry.State == PluginCatalogState.Validated)
                entry.State = PluginCatalogState.Validated;
        }
    }

    private static bool OrderByDependencies(List<MutableEntry> entries)
    {
        var pending = entries.Where(entry => entry.Pending).ToList();
        if (pending.Count == 0) return true;
        var byId = pending.GroupBy(entry => entry.Id, StringComparer.Ordinal)
            .ToDictionary(group => group.Key, group => group.First(),
                StringComparer.Ordinal);
        var indegree = pending.ToDictionary(entry => entry,
            _ => 0);
        var dependents = pending.ToDictionary(entry => entry,
            _ => new List<MutableEntry>());
        foreach (var entry in pending)
        {
            foreach (var dependency in entry.Dependencies)
            {
                if (!byId.TryGetValue(dependency.Name, out var target))
                    continue;
                if (!target.Pending) continue;
                indegree[entry]++;
                dependents[target].Add(entry);
            }
        }
        var ready = pending.Where(entry => indegree[entry] == 0)
            .OrderBy(entry => entry.Id, StringComparer.Ordinal)
            .ToList();
        var order = new List<MutableEntry>();
        while (ready.Count > 0)
        {
            var current = ready[0];
            ready.RemoveAt(0);
            order.Add(current);
            foreach (var dependent in dependents[current])
            {
                if (--indegree[dependent] == 0)
                {
                    ready.Add(dependent);
                    ready.Sort((a, b) =>
                        string.CompareOrdinal(a.Id, b.Id));
                }
            }
        }
        if (order.Count != pending.Count)
        {
            var ordered = new HashSet<MutableEntry>(order);
            foreach (var entry in pending)
            {
                if (ordered.Contains(entry)) continue;
                Reject(entry, PluginCatalogState.RejectedCycle,
                    "plugin dependency cycle detected");
            }
        }
        for (var i = 0; i < order.Count; i++)
        {
            order[i].LoadOrder = i;
            order[i].Pending = false;
        }
        return order.Count == pending.Count;
    }

    private static void MergeRuntimeReport(
        string pluginsRoot, List<MutableEntry> entries)
    {
        var reportPath = Path.Combine(pluginsRoot, RuntimeReportFileName);
        if (!File.Exists(reportPath)) return;
        try
        {
            using var document = JsonDocument.Parse(File.ReadAllText(reportPath));
            if (document.RootElement.ValueKind != JsonValueKind.Object ||
                !document.RootElement.TryGetProperty("plugins", out var plugins) ||
                plugins.ValueKind != JsonValueKind.Array)
                return;
            foreach (var report in plugins.EnumerateArray())
            {
                if (report.ValueKind != JsonValueKind.Object) continue;
                var id = report.TryGetProperty("id", out var idProp) &&
                         idProp.ValueKind == JsonValueKind.String
                    ? idProp.GetString() ?? string.Empty
                    : report.TryGetProperty("name", out var nameProp) &&
                      nameProp.ValueKind == JsonValueKind.String
                        ? nameProp.GetString() ?? string.Empty
                        : string.Empty;
                var entry = entries.FirstOrDefault(candidate =>
                    string.Equals(candidate.Id, id, StringComparison.Ordinal));
                if (entry is null) continue;
                // Only merge runtime state into a manifest that is valid on
                // its own. A stale report from an earlier run must not turn a
                // rejected manifest into Loaded or attach execution counters
                // to a plugin that cannot currently be loaded.
                if (entry.State is not (PluginCatalogState.Validated
                    or PluginCatalogState.Loaded))
                    continue;
                if (report.TryGetProperty("version", out var versionProp))
                {
                    if (versionProp.ValueKind != JsonValueKind.String)
                        continue;
                    var reportVersion = versionProp.GetString() ?? string.Empty;
                    if (reportVersion.Length > 0 &&
                        !string.Equals(reportVersion, entry.Version,
                            StringComparison.Ordinal))
                        continue;
                }
                if (report.TryGetProperty("kind", out var kindProp))
                {
                    if (kindProp.ValueKind != JsonValueKind.String)
                        continue;
                    var reportKind = kindProp.GetString() ?? string.Empty;
                    if (reportKind.Length > 0 &&
                        !string.Equals(reportKind, entry.Kind,
                            StringComparison.Ordinal))
                        continue;
                }
                entry.HasRuntimeState = true;
                var state = report.TryGetProperty("state", out var stateProp) &&
                            stateProp.ValueKind == JsonValueKind.String
                    ? stateProp.GetString() ?? string.Empty
                    : string.Empty;
                entry.Enabled = state == "loaded";
                entry.Running = state == "loaded";
                if (report.TryGetProperty("enabled", out var enabledProp) &&
                    enabledProp.ValueKind is JsonValueKind.True or JsonValueKind.False)
                    entry.Enabled = enabledProp.GetBoolean();
                if (report.TryGetProperty("running", out var runningProp) &&
                    runningProp.ValueKind is JsonValueKind.True or JsonValueKind.False)
                    entry.Running = runningProp.GetBoolean();
                if (report.TryGetProperty("updateCalls", out var updatesProp) &&
                    updatesProp.ValueKind == JsonValueKind.Number &&
                    updatesProp.TryGetInt64(out var updates) && updates >= 0)
                    entry.UpdateCalls = updates;
                if (report.TryGetProperty("reloadCount", out var reloadsProp) &&
                    reloadsProp.ValueKind == JsonValueKind.Number &&
                    reloadsProp.TryGetInt64(out var reloads) && reloads >= 0)
                    entry.ReloadCount = reloads;
                if (report.TryGetProperty("loadOrder", out var orderProp) &&
                    orderProp.ValueKind == JsonValueKind.Number &&
                    orderProp.TryGetInt32(out var order) && order >= 0)
                    entry.LoadOrder = order;
                if (report.TryGetProperty("loadMicros", out var microsProp) &&
                    microsProp.ValueKind == JsonValueKind.Number &&
                    microsProp.TryGetInt64(out var micros) && micros >= 0)
                    entry.LoadMicros = micros;
                var diagnostic = report.TryGetProperty("diagnostic", out var diagProp) &&
                                 diagProp.ValueKind == JsonValueKind.String
                    ? diagProp.GetString() ?? string.Empty
                    : string.Empty;
                if (state == "loaded")
                {
                    entry.State = PluginCatalogState.Loaded;
                    entry.Diagnostic = diagnostic;
                }
                else if (entry.State is PluginCatalogState.Validated
                             or PluginCatalogState.Loaded)
                {
                    entry.State = state switch
                    {
                        "rejected_manifest" => PluginCatalogState.RejectedManifest,
                        "rejected_entry" => PluginCatalogState.RejectedEntry,
                        "rejected_missing_dependency" =>
                            PluginCatalogState.RejectedMissingDependency,
                        "rejected_cycle" => PluginCatalogState.RejectedCycle,
                        "rejected_metadata" => PluginCatalogState.RejectedMetadata,
                        "rejected_abi" => PluginCatalogState.RejectedMetadata,
                        "load_failed" => PluginCatalogState.LoadFailed,
                        _ => entry.State,
                    };
                    if (diagnostic.Length > 0)
                        entry.Diagnostic = diagnostic;
                }
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException
                                       or JsonException)
        {
            // A malformed optional report must not hide manifest diagnostics.
        }
    }

    private static bool IsValidId(string id)
    {
        if (id.Length is 0 or > 128) return false;
        foreach (var ch in id)
        {
            var asciiLetterOrDigit =
                ch is (>= 'a' and <= 'z') or (>= 'A' and <= 'Z')
                    or (>= '0' and <= '9');
            if (!(asciiLetterOrDigit || ch is '.' or '_' or '-'))
                return false;
        }
        return true;
    }

    private static bool IsSafeRelativePath(string path)
    {
        // Match ParsePluginManifestJson: 1..256 UTF-8 bytes, relative, no
        // ".." segment. Empty segments are normalized by path resolution in
        // both implementations; whitespace-only paths reach entry resolution
        // and are classified RejectedEntry like the native loader.
        if (string.IsNullOrEmpty(path) ||
            Encoding.UTF8.GetByteCount(path) > 256)
            return false;
        var normalized = path.Replace('\\', '/');
        if (normalized.StartsWith('/') || Path.IsPathRooted(path) ||
            (normalized.Length >= 2 && normalized[1] == ':'))
            return false;
        return !normalized.Split('/').Any(part => part == "..");
    }

    private readonly record struct SemVer(
        int Major, int Minor, int Patch, string Prerelease)
    {
        public static bool TryParse(string? text, out SemVer version)
        {
            version = default;
            if (string.IsNullOrWhiteSpace(text)) return false;
            var value = text.Trim();
            if (value.StartsWith('v') || value.StartsWith('V'))
                value = value[1..];
            var plus = value.IndexOf('+');
            if (plus >= 0) value = value[..plus];
            var prerelease = string.Empty;
            var dash = value.IndexOf('-');
            if (dash >= 0)
            {
                prerelease = value[(dash + 1)..];
                value = value[..dash];
                if (prerelease.Length == 0) return false;
            }
            var parts = value.Split('.');
            if (parts.Length != 3) return false;
            if (!int.TryParse(parts[0], NumberStyles.None,
                    CultureInfo.InvariantCulture, out var major) ||
                !int.TryParse(parts[1], NumberStyles.None,
                    CultureInfo.InvariantCulture, out var minor) ||
                !int.TryParse(parts[2], NumberStyles.None,
                    CultureInfo.InvariantCulture, out var patch) ||
                major < 0 || minor < 0 || patch < 0)
                return false;
            version = new SemVer(major, minor, patch, prerelease);
            return true;
        }

        public int CompareTo(SemVer other)
        {
            var cmp = Major.CompareTo(other.Major);
            if (cmp != 0) return cmp;
            cmp = Minor.CompareTo(other.Minor);
            if (cmp != 0) return cmp;
            cmp = Patch.CompareTo(other.Patch);
            if (cmp != 0) return cmp;
            if (Prerelease == other.Prerelease) return 0;
            if (Prerelease.Length == 0) return 1;
            if (other.Prerelease.Length == 0) return -1;
            var left = Prerelease.Split('.');
            var right = other.Prerelease.Split('.');
            for (var i = 0; i < Math.Max(left.Length, right.Length); i++)
            {
                if (i >= left.Length) return -1;
                if (i >= right.Length) return 1;
                var ln = int.TryParse(left[i], NumberStyles.None,
                    CultureInfo.InvariantCulture, out var lv);
                var rn = int.TryParse(right[i], NumberStyles.None,
                    CultureInfo.InvariantCulture, out var rv);
                if (ln && rn)
                {
                    if (lv != rv) return lv.CompareTo(rv);
                }
                else if (ln != rn)
                {
                    return ln ? -1 : 1;
                }
                else
                {
                    var lexical = string.CompareOrdinal(left[i], right[i]);
                    if (lexical != 0) return lexical < 0 ? -1 : 1;
                }
            }
            return 0;
        }
    }

    private static bool VersionSatisfies(
        SemVer version, string constraint, out string error)
    {
        error = string.Empty;
        var trimmed = constraint.Trim();
        if (trimmed.Length == 0 || trimmed is "*" or "x" or "X")
            return true;
        if (trimmed[0] is '^' or '~')
        {
            var caret = trimmed[0] == '^';
            if (!SemVer.TryParse(trimmed[1..].Trim(), out var bound))
            {
                error = "invalid version in constraint: " + trimmed;
                return false;
            }
            if (version.CompareTo(bound) < 0) return false;
            var upper = caret
                ? bound.Major > 0
                    ? new SemVer(bound.Major + 1, 0, 0, string.Empty)
                    : bound.Minor > 0
                        ? new SemVer(0, bound.Minor + 1, 0, string.Empty)
                        : new SemVer(0, 0, bound.Patch + 1, string.Empty)
                : new SemVer(bound.Major, bound.Minor + 1, 0, string.Empty);
            return version.CompareTo(upper) < 0;
        }
        var tokens = trimmed.Replace(',', ' ').Split(
            ' ', StringSplitOptions.RemoveEmptyEntries);
        foreach (var rawToken in tokens)
        {
            var op = "==";
            var value = rawToken;
            if (rawToken.StartsWith(">=", StringComparison.Ordinal) ||
                rawToken.StartsWith("<=", StringComparison.Ordinal) ||
                rawToken.StartsWith("==", StringComparison.Ordinal) ||
                rawToken.StartsWith("!=", StringComparison.Ordinal))
            {
                op = rawToken[..2];
                value = rawToken[2..];
            }
            else if (rawToken.Length > 0 &&
                     rawToken[0] is '>' or '<' or '=')
            {
                op = rawToken[..1];
                value = rawToken[1..];
            }
            if (!SemVer.TryParse(value.Trim(), out var bound))
            {
                error = "invalid version in constraint: " + rawToken;
                return false;
            }
            var cmp = version.CompareTo(bound);
            var satisfied = op switch
            {
                ">=" => cmp >= 0,
                "<=" => cmp <= 0,
                ">" => cmp > 0,
                "<" => cmp < 0,
                "!=" => cmp != 0,
                _ => cmp == 0,
            };
            if (!satisfied) return false;
        }
        return true;
    }
}

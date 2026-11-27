using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace Nova.Editor.Services.Assets;

public enum AssetKind
{
    Folder,
    Image,
    Mesh,
    Scene,
    Shader,
    Audio,
    Material,
    Script,
    Prefab,
    Unknown,
}

/// <summary>
/// EC-02 managed asset identity. The GUID survives rename/move inside the
/// catalog; the relative path is display/lookup information only. This catalog
/// deliberately does not write project metadata yet; persistent project storage
/// is EC-07, and native RevisionStore remains authoritative for committed builds.
/// </summary>
public sealed class AssetRecord
{
    internal AssetRecord(Guid id, string fullPath, string relativePath)
    {
        Id = id;
        FullPath = fullPath;
        RelativePath = relativePath;
        Kind = AssetCatalog.Classify(relativePath);
    }

    public Guid Id { get; }
    public string FullPath { get; internal set; }
    public string RelativePath { get; internal set; }
    public string Name => Path.GetFileName(RelativePath);
    public AssetKind Kind { get; internal set; }
    public long Size { get; internal set; }
    public string ContentHash { get; internal set; } = string.Empty;
    public bool Exists { get; internal set; }
    public string? Status { get; internal set; }
    public IReadOnlyList<Guid> Dependencies { get; internal set; } = [];
    public IReadOnlyList<string> MissingDependencies { get; internal set; } = [];

    public string DragPayload => AssetCatalog.DragFormat + ":" + RelativePath;
}

public sealed record AssetImportResult(bool Success, AssetRecord? Asset, string? Error)
{
    public static AssetImportResult Ok(AssetRecord asset) => new(true, asset, null);
    public static AssetImportResult Fail(string error) => new(false, null, error);
}

public sealed record AssetPreview(
    string Title,
    string Kind,
    IReadOnlyList<string> Lines,
    string? Error = null)
{
    public bool HasError => !string.IsNullOrEmpty(Error);
}

/// <summary>
/// In-memory asset catalog over a project asset root. Supports import, move,
/// rename, reimport, delete, missing detection and previews. Everything mutates
/// real files or real metadata; unsupported files are rejected with a reason and
/// are never represented as fake assets.
/// </summary>
public sealed class AssetCatalog
{
    public const string DragFormat = "nova/asset-path";
    private const int IndexFormat = 1;
    private const string IndexDirectory = ".nova";
    private const string IndexFileName = "assets.index.json";

    private static readonly HashSet<string> ImageExtensions =
        new(StringComparer.OrdinalIgnoreCase)
        {
            ".png", ".jpg", ".jpeg", ".bmp", ".gif", ".tga",
        };

    private static readonly HashSet<string> MeshExtensions =
        new(StringComparer.OrdinalIgnoreCase) { ".obj", ".gltf", ".glb" };

    private static readonly HashSet<string> SceneExtensions =
        new(StringComparer.OrdinalIgnoreCase) { ".scene" };

    private static readonly HashSet<string> ShaderExtensions =
        new(StringComparer.OrdinalIgnoreCase) { ".glsl", ".frag", ".vert", ".shader" };

    private static readonly HashSet<string> AudioExtensions =
        new(StringComparer.OrdinalIgnoreCase) { ".wav", ".ogg", ".mp3", ".flac" };

    private static readonly HashSet<string> MaterialExtensions =
        new(StringComparer.OrdinalIgnoreCase) { ".mat", ".material" };

    private static readonly HashSet<string> ScriptExtensions =
        new(StringComparer.OrdinalIgnoreCase) { ".lua", ".cs", ".py", ".js" };

    private static readonly HashSet<string> PrefabExtensions =
        new(StringComparer.OrdinalIgnoreCase) { ".prefab" };

    private static readonly HashSet<string> SupportedExtensions = new(
        ImageExtensions
            .Concat(MeshExtensions)
            .Concat(SceneExtensions)
            .Concat(ShaderExtensions)
            .Concat(AudioExtensions)
            .Concat(MaterialExtensions)
            .Concat(ScriptExtensions)
            .Concat(PrefabExtensions),
        StringComparer.OrdinalIgnoreCase);

    private readonly Dictionary<string, AssetRecord> _byPath =
        new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<Guid, AssetRecord> _byId = new();

    public AssetCatalog(string rootPath)
    {
        RootPath = rootPath ?? throw new ArgumentNullException(nameof(rootPath));
        LoadIndex();
    }

    public string RootPath { get; }

    private string IndexPath => Path.Combine(RootPath, IndexDirectory, IndexFileName);

    public bool HasRoot => RootPath.Length > 0 && Directory.Exists(RootPath);

    public IReadOnlyList<AssetRecord> Assets => _byPath.Values
        .OrderBy(record => record.RelativePath, StringComparer.OrdinalIgnoreCase)
        .ToArray();

    public static bool IsSupported(string path)
        => SupportedExtensions.Contains(Path.GetExtension(path));

    public static string DescribeUnsupported(string path)
    {
        var extension = Path.GetExtension(path);
        return string.IsNullOrEmpty(extension)
            ? "files without an extension are not importable"
            : $"the '{extension}' extension has no importer in this build";
    }

    public static AssetKind Classify(string path)
    {
        var extension = Path.GetExtension(path);
        if (ImageExtensions.Contains(extension)) return AssetKind.Image;
        if (MeshExtensions.Contains(extension)) return AssetKind.Mesh;
        if (SceneExtensions.Contains(extension)) return AssetKind.Scene;
        if (ShaderExtensions.Contains(extension)) return AssetKind.Shader;
        if (AudioExtensions.Contains(extension)) return AssetKind.Audio;
        if (MaterialExtensions.Contains(extension)) return AssetKind.Material;
        if (ScriptExtensions.Contains(extension)) return AssetKind.Script;
        if (PrefabExtensions.Contains(extension)) return AssetKind.Prefab;
        return AssetKind.Unknown;
    }

    /// <summary>Scans the root; existing records keep their GUID across scans.</summary>
    public void Rebuild()
    {
        if (!HasRoot)
        {
            _byPath.Clear();
            _byId.Clear();
            return;
        }

        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var fullPath in Directory
                     .EnumerateFiles(RootPath, "*", SearchOption.AllDirectories)
                     .Order(StringComparer.OrdinalIgnoreCase))
        {
            var relative = Path.GetRelativePath(RootPath, fullPath).Replace('\\', '/');
            if (relative.Split(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)
                .Any(part => part.StartsWith(".", StringComparison.Ordinal)))
            {
                continue;
            }

            seen.Add(relative);
            var record = Ensure(relative);
            Refresh(record);
        }

        foreach (var record in _byPath.Values)
        {
            if (seen.Contains(record.RelativePath))
                continue;

            record.Exists = false;
            record.Status = "missing";
        }

        RefreshDependencies();
    }

    public AssetRecord Ensure(string relativePath)
    {
        var normalized = Normalize(relativePath);
        if (_byPath.TryGetValue(normalized, out var existing))
        {
            existing.FullPath = Path.Combine(RootPath, normalized);
            return existing;
        }

        var fullPath = Path.Combine(RootPath, normalized);
        var id = DeterministicId(normalized);
        // A deterministic id can collide only for a hash collision; resolve by
        // hashing the path again with a salt rather than sharing identity.
        var salt = 0;
        while (_byId.ContainsKey(id))
        {
            id = DeterministicId(normalized + "#" + (++salt).ToString());
        }

        var record = new AssetRecord(id, fullPath, normalized);
        _byPath[normalized] = record;
        _byId[id] = record;
        return record;
    }

    public AssetRecord? FindByRelativePath(string relativePath)
        => _byPath.TryGetValue(Normalize(relativePath), out var record) ? record : null;

    public AssetRecord? FindById(Guid id)
        => _byId.TryGetValue(id, out var record) ? record : null;

    /// <summary>
    /// Copies a supported source into the asset root. Destination collisions are
    /// rejected instead of silently overwriting another asset.
    /// </summary>
    public AssetImportResult Import(string sourcePath, string? destinationRelative = null)
    {
        if (!File.Exists(sourcePath))
            return AssetImportResult.Fail($"source file '{sourcePath}' does not exist");
        if (!IsSupported(sourcePath))
            return AssetImportResult.Fail(DescribeUnsupported(sourcePath));
        if (!HasRoot)
            return AssetImportResult.Fail("the asset root is unavailable");

        var relative = destinationRelative is { Length: > 0 }
            ? Normalize(destinationRelative)
            : Path.GetFileName(sourcePath);
        var target = Path.Combine(RootPath, relative);
        if (File.Exists(target))
            return AssetImportResult.Fail($"asset '{relative}' already exists");

        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.Copy(sourcePath, target, overwrite: false);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            return AssetImportResult.Fail($"import failed: {ex.Message}");
        }

        var record = Ensure(relative);
        Refresh(record);
        RefreshDependencies();
        SaveIndex();
        return AssetImportResult.Ok(record);
    }

    public bool Move(AssetRecord record, string newRelativePath)
    {
        ArgumentNullException.ThrowIfNull(record);
        var normalized = Normalize(newRelativePath);
        if (string.Equals(record.RelativePath, normalized, StringComparison.OrdinalIgnoreCase))
            return true;
        if (_byPath.TryGetValue(normalized, out var collision) && !ReferenceEquals(collision, record))
            return false;

        var target = Path.Combine(RootPath, normalized);
        if (File.Exists(target))
            return false;

        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.Move(record.FullPath, target);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            record.Status = $"move failed: {ex.Message}";
            return false;
        }

        _byPath.Remove(record.RelativePath);
        record.RelativePath = normalized;
        record.FullPath = target;
        record.Kind = Classify(normalized);
        record.Exists = true;
        record.Status = null;
        _byPath[normalized] = record;
        RefreshDependencies();
        SaveIndex();
        return true;
    }

    public bool Rename(AssetRecord record, string newName)
        => Move(record, Path.Combine(Path.GetDirectoryName(record.RelativePath) ?? string.Empty, newName));

    public bool Delete(AssetRecord record)
    {
        ArgumentNullException.ThrowIfNull(record);
        try
        {
            if (File.Exists(record.FullPath))
                File.Delete(record.FullPath);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            record.Status = $"delete failed: {ex.Message}";
            return false;
        }

        _byPath.Remove(record.RelativePath);
        _byId.Remove(record.Id);
        record.Exists = false;
        record.Status = "deleted";
        RefreshDependencies();
        SaveIndex();
        return true;
    }

    public bool Reimport(AssetRecord record)
    {
        ArgumentNullException.ThrowIfNull(record);
        if (!File.Exists(record.FullPath))
        {
            record.Exists = false;
            record.Status = "missing";
            return false;
        }

        Refresh(record);
        return true;
    }

    public AssetPreview Preview(AssetRecord record)
    {
        ArgumentNullException.ThrowIfNull(record);
        if (!record.Exists || !File.Exists(record.FullPath))
            return new AssetPreview(record.Name, "Missing", [], "the source file is missing");

        try
        {
            return record.Kind switch
            {
                AssetKind.Image => PreviewImage(record),
                AssetKind.Mesh => PreviewMesh(record),
                AssetKind.Scene => PreviewScene(record),
                AssetKind.Shader or AssetKind.Script or AssetKind.Material => PreviewText(record),
                AssetKind.Audio => PreviewAudio(record),
                AssetKind.Prefab => PreviewPrefab(record),
                _ => new AssetPreview(
                    record.Name,
                    "Unknown",
                    [],
                    "no preview provider is registered for this asset type"),
            };
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException
                                       or InvalidDataException or JsonException)
        {
            return new AssetPreview(record.Name, record.Kind.ToString(), [], ex.Message);
        }
    }

    private void LoadIndex()
    {
        if (!File.Exists(IndexPath))
            return;

        try
        {
            using var document = JsonDocument.Parse(File.ReadAllText(IndexPath));
            var root = document.RootElement;
            if (root.ValueKind != JsonValueKind.Object
                || !root.TryGetProperty("format", out var format)
                || !format.TryGetInt32(out var version)
                || version != IndexFormat
                || !root.TryGetProperty("assets", out var assets)
                || assets.ValueKind != JsonValueKind.Array)
            {
                return;
            }

            foreach (var entry in assets.EnumerateArray())
            {
                if (entry.ValueKind != JsonValueKind.Object
                    || !entry.TryGetProperty("id", out var idElement)
                    || !Guid.TryParse(idElement.GetString(), out var id)
                    || !entry.TryGetProperty("path", out var pathElement)
                    || pathElement.ValueKind != JsonValueKind.String)
                {
                    continue;
                }

                string normalized;
                try
                {
                    normalized = Normalize(pathElement.GetString()!);
                }
                catch (ArgumentException)
                {
                    continue;
                }

                if (_byPath.ContainsKey(normalized) || _byId.ContainsKey(id))
                    continue;

                var record = new AssetRecord(id, Path.Combine(RootPath, normalized), normalized);
                _byPath[normalized] = record;
                _byId[id] = record;
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException
                                       or JsonException or ArgumentException)
        {
            // A damaged index must not stop the editor; a rescan rebuilds paths.
            _byPath.Clear();
            _byId.Clear();
        }
    }

    private void SaveIndex()
    {
        if (!HasRoot)
            return;

        try
        {
            Directory.CreateDirectory(Path.Combine(RootPath, IndexDirectory));
            var json = JsonSerializer.Serialize(new
            {
                format = IndexFormat,
                assets = _byPath.Values
                    .OrderBy(record => record.RelativePath, StringComparer.OrdinalIgnoreCase)
                    .Select(record => new
                    {
                        id = record.Id.ToString("N"),
                        path = record.RelativePath,
                    })
                    .ToArray(),
            });
            var temp = IndexPath + ".tmp";
            File.WriteAllText(temp, json);
            File.Move(temp, IndexPath, overwrite: true);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            // Identity remains valid in memory; the next successful mutation
            // retries persistence.
        }
    }

    private void RefreshDependencies()
    {
        foreach (var record in _byPath.Values)
        {
            record.Dependencies = [];
            record.MissingDependencies = [];
        }

        foreach (var record in _byPath.Values)
        {
            if (record.Kind is not (AssetKind.Scene or AssetKind.Material or AssetKind.Prefab)
                || !record.Exists)
            {
                continue;
            }

            List<string> references;
            try
            {
                if (new FileInfo(record.FullPath).Length > 4 * 1024 * 1024)
                    continue;
                using var document = JsonDocument.Parse(File.ReadAllText(record.FullPath));
                references = [];
                CollectReferences(document.RootElement, references);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException
                                           or JsonException)
            {
                continue;
            }

            var dependencies = new HashSet<Guid>();
            var missing = new List<string>();
            foreach (var reference in references.Distinct(StringComparer.OrdinalIgnoreCase))
            {
                if (TryResolveReference(reference, record, out var id))
                    dependencies.Add(id);
                else
                    missing.Add(reference);
            }

            record.Dependencies = dependencies.ToArray();
            record.MissingDependencies = missing.ToArray();
        }
    }

    private bool TryResolveReference(string reference, AssetRecord owner, out Guid id)
    {
        id = Guid.Empty;
        if (string.IsNullOrWhiteSpace(reference))
            return false;

        try
        {
            var normalized = Normalize(reference);
            if (_byPath.TryGetValue(normalized, out var byPath))
            {
                if (!byPath.Exists)
                    return false;
                id = byPath.Id;
                return byPath.Id != owner.Id;
            }
        }
        catch (ArgumentException)
        {
            // Not a path; fall through to GUID forms.
        }

        if (Guid.TryParse(reference, out var guid)
            && _byId.TryGetValue(guid, out var byGuid))
        {
            id = byGuid.Id;
            return byGuid.Id != owner.Id;
        }

        if (reference.Length == 32
            && Guid.TryParseExact(reference, "N", out var compact)
            && _byId.TryGetValue(compact, out var byCompact))
        {
            id = byCompact.Id;
            return byCompact.Id != owner.Id;
        }

        return false;
    }

    private static void CollectReferences(JsonElement element, List<string> references)
    {
        switch (element.ValueKind)
        {
            case JsonValueKind.Object:
                foreach (var property in element.EnumerateObject())
                {
                    if (property.Value.ValueKind == JsonValueKind.String
                        && IsReferenceKey(property.Name))
                    {
                        references.Add(property.Value.GetString()!);
                    }
                    else
                    {
                        CollectReferences(property.Value, references);
                    }
                }
                break;

            case JsonValueKind.Array:
                foreach (var item in element.EnumerateArray())
                    CollectReferences(item, references);
                break;
        }
    }

    private static bool IsReferenceKey(string key)
        => key.EndsWith(".asset", StringComparison.OrdinalIgnoreCase)
           || key.EndsWith(".mesh", StringComparison.OrdinalIgnoreCase)
           || key.EndsWith(".material", StringComparison.OrdinalIgnoreCase)
           || key.Equals("texture", StringComparison.OrdinalIgnoreCase)
           || key.Equals("shader", StringComparison.OrdinalIgnoreCase)
           || key.Equals("sprite", StringComparison.OrdinalIgnoreCase)
           || key.Equals("mesh", StringComparison.OrdinalIgnoreCase);

    private void Refresh(AssetRecord record)
    {
        var file = new FileInfo(record.FullPath);
        if (!file.Exists)
        {
            record.Exists = false;
            record.Status = "missing";
            record.Size = 0;
            record.ContentHash = string.Empty;
            return;
        }

        record.Exists = true;
        record.Status = null;
        record.Size = file.Length;
        record.ContentHash = HashFile(file);
        record.Kind = Classify(record.RelativePath);
    }

    private static string HashFile(FileInfo file)
    {
        using var stream = file.OpenRead();
        return Convert.ToHexString(SHA256.HashData(stream));
    }

    private static string Normalize(string relativePath)
    {
        var normalized = relativePath.Replace('\\', '/').TrimStart('/');
        if (normalized.Length == 0
            || normalized.Split('/').Any(part => part is "." or ".." or ""))
        {
            throw new ArgumentException($"invalid asset path '{relativePath}'", nameof(relativePath));
        }

        return normalized;
    }

    private static Guid DeterministicId(string value)
    {
        var hash = SHA256.HashData(Encoding.UTF8.GetBytes(value));
        return new Guid(hash.AsSpan(0, 16));
    }

    private static AssetPreview PreviewImage(AssetRecord record)
    {
        var header = ReadHeader(record.FullPath, 4096);
        var (width, height) = ImageSize(header);
        var lines = new List<string> { record.Size + " bytes" };
        if (width > 0 && height > 0)
            lines.Insert(0, $"{width} x {height} px");
        else
            lines.Insert(0, "dimensions unavailable");
        return new AssetPreview(record.Name, "Image", lines);
    }

    private static AssetPreview PreviewMesh(AssetRecord record)
    {
        var extension = Path.GetExtension(record.Name);
        if (!string.Equals(extension, ".obj", StringComparison.OrdinalIgnoreCase))
            return new AssetPreview(record.Name, "Mesh", [record.Size + " bytes"]);

        var vertices = 0;
        var faces = 0;
        double minX = double.MaxValue, minY = double.MaxValue, minZ = double.MaxValue;
        double maxX = double.MinValue, maxY = double.MinValue, maxZ = double.MinValue;
        var linesRead = 0;
        foreach (var line in File.ReadLines(record.FullPath))
        {
            if (++linesRead > 500_000)
                break;
            if (line.StartsWith("v ", StringComparison.Ordinal))
            {
                var parts = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
                if (parts.Length >= 4
                    && double.TryParse(parts[1], System.Globalization.CultureInfo.InvariantCulture, out var x)
                    && double.TryParse(parts[2], System.Globalization.CultureInfo.InvariantCulture, out var y)
                    && double.TryParse(parts[3], System.Globalization.CultureInfo.InvariantCulture, out var z))
                {
                    vertices++;
                    minX = Math.Min(minX, x); maxX = Math.Max(maxX, x);
                    minY = Math.Min(minY, y); maxY = Math.Max(maxY, y);
                    minZ = Math.Min(minZ, z); maxZ = Math.Max(maxZ, z);
                }
            }
            else if (line.StartsWith("f ", StringComparison.Ordinal))
            {
                faces++;
            }
        }

        var bounds = vertices == 0
            ? "bounds unavailable"
            : string.Format(
                System.Globalization.CultureInfo.InvariantCulture,
                "bounds {0:0.###},{1:0.###},{2:0.###} .. {3:0.###},{4:0.###},{5:0.###}",
                minX, minY, minZ, maxX, maxY, maxZ);
        return new AssetPreview(record.Name, "Mesh",
            [$"{vertices} vertices", $"{faces} faces", bounds, record.Size + " bytes"]);
    }

    private static AssetPreview PreviewScene(AssetRecord record)
    {
        using var stream = File.OpenRead(record.FullPath);
        using var document = JsonDocument.Parse(stream);
        var root = document.RootElement;
        var entities = root.TryGetProperty("entities", out var array)
                       && array.ValueKind == JsonValueKind.Array
            ? array.GetArrayLength()
            : root.TryGetProperty("root", out var rootNode)
                ? CountNodes(rootNode)
                : 0;
        var lines = new List<string>
        {
            $"{entities} entities",
            $"{record.Dependencies.Count} dependencies",
        };
        if (record.MissingDependencies.Count > 0)
            lines.Add($"{record.MissingDependencies.Count} missing: "
                      + string.Join(", ", record.MissingDependencies.Take(3)));
        lines.Add(record.Size + " bytes");
        return new AssetPreview(record.Name, "Scene", lines);
    }

    private static int CountNodes(JsonElement node)
    {
        if (node.ValueKind != JsonValueKind.Object)
            return 0;
        var count = 1;
        if (node.TryGetProperty("children", out var children)
            && children.ValueKind == JsonValueKind.Array)
        {
            foreach (var child in children.EnumerateArray())
                count += CountNodes(child);
        }

        return count;
    }

    private static AssetPreview PreviewPrefab(AssetRecord record)
    {
        using var stream = File.OpenRead(record.FullPath);
        using var document = JsonDocument.Parse(stream);
        var nodes = document.RootElement.TryGetProperty("template", out var template)
            ? CountNodes(template)
            : 0;
        var lines = new List<string>
        {
            $"{nodes} nodes",
            $"{record.Dependencies.Count} dependencies",
        };
        if (record.MissingDependencies.Count > 0)
            lines.Add($"{record.MissingDependencies.Count} missing");
        lines.Add(record.Size + " bytes");
        return new AssetPreview(record.Name, "Prefab", lines);
    }

    private static AssetPreview PreviewText(AssetRecord record)
    {
        var lines = File.ReadLines(record.FullPath).Take(200_000).ToArray();
        var nonEmpty = lines.Count(line => !string.IsNullOrWhiteSpace(line));
        return new AssetPreview(record.Name, record.Kind.ToString(),
            [$"{nonEmpty} non-empty lines", record.Size + " bytes"]);
    }

    private static AssetPreview PreviewAudio(AssetRecord record)
    {
        var header = ReadHeader(record.FullPath, 64 * 1024);
        if (header.Length >= 44
            && header[0] == 'R' && header[1] == 'I' && header[2] == 'F' && header[3] == 'F'
            && header[8] == 'W' && header[9] == 'A' && header[10] == 'V' && header[11] == 'E')
        {
            var channels = BinaryPrimitives.ReadUInt16LittleEndian(header.AsSpan(22, 2));
            var sampleRate = BinaryPrimitives.ReadUInt32LittleEndian(header.AsSpan(24, 4));
            var byteRate = BinaryPrimitives.ReadUInt32LittleEndian(header.AsSpan(28, 4));
            var bits = BinaryPrimitives.ReadUInt16LittleEndian(header.AsSpan(34, 2));
            var seconds = byteRate > 0 ? (double)record.Size / byteRate : 0;
            return new AssetPreview(record.Name, "Audio",
            [
                $"{seconds:0.###} s",
                $"{sampleRate} Hz · {channels} ch · {bits} bit",
                record.Size + " bytes",
            ]);
        }

        return new AssetPreview(record.Name, "Audio", ["duration unavailable", record.Size + " bytes"]);
    }

    private static byte[] ReadHeader(string path, int bytes)
    {
        using var stream = File.OpenRead(path);
        var buffer = new byte[Math.Min(bytes, (int)Math.Min(stream.Length, bytes))];
        var read = stream.Read(buffer, 0, buffer.Length);
        return read == buffer.Length ? buffer : buffer[..read];
    }

    private static (int Width, int Height) ImageSize(byte[] header)
    {
        if (header.Length >= 24
            && header[0] == 0x89 && header[1] == 'P' && header[2] == 'N' && header[3] == 'G')
        {
            return (
                (int)BinaryPrimitives.ReadUInt32BigEndian(header.AsSpan(16, 4)),
                (int)BinaryPrimitives.ReadUInt32BigEndian(header.AsSpan(20, 4)));
        }

        if (header.Length >= 10
            && header[0] == 'G' && header[1] == 'I' && header[2] == 'F')
        {
            return (
                BinaryPrimitives.ReadUInt16LittleEndian(header.AsSpan(6, 2)),
                BinaryPrimitives.ReadUInt16LittleEndian(header.AsSpan(8, 2)));
        }

        if (header.Length >= 26
            && header[0] == 'B' && header[1] == 'M')
        {
            return (
                BinaryPrimitives.ReadInt32LittleEndian(header.AsSpan(18, 4)),
                Math.Abs(BinaryPrimitives.ReadInt32LittleEndian(header.AsSpan(22, 4))));
        }

        if (header.Length >= 18 && header[0] == 0 && header[1] == 0 && header[2] == 2)
        {
            return (
                BinaryPrimitives.ReadUInt16LittleEndian(header.AsSpan(12, 2)),
                BinaryPrimitives.ReadUInt16LittleEndian(header.AsSpan(14, 2)));
        }

        if (header.Length >= 4 && header[0] == 0xFF && header[1] == 0xD8)
        {
            var offset = 2;
            while (offset + 9 < header.Length)
            {
                if (header[offset] != 0xFF) { offset++; continue; }
                var marker = header[offset + 1];
                if (marker is 0xC0 or 0xC1 or 0xC2 or 0xC3 or 0xC5 or 0xC6 or 0xC7
                    or 0xC9 or 0xCA or 0xCB or 0xCD or 0xCE or 0xCF)
                {
                    return (
                        BinaryPrimitives.ReadUInt16BigEndian(header.AsSpan(offset + 7, 2)),
                        BinaryPrimitives.ReadUInt16BigEndian(header.AsSpan(offset + 5, 2)));
                }

                if (offset + 4 >= header.Length) break;
                var length = BinaryPrimitives.ReadUInt16BigEndian(header.AsSpan(offset + 2, 2));
                if (length < 2) break;
                offset += 2 + length;
            }
        }

        return (0, 0);
    }
}

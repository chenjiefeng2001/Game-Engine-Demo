using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Nova.UI.Core.Localization;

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
    Code,
    Wasm,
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

public readonly record struct AssetScanProgress(
    int ScannedFiles,
    int TotalFiles,
    string RelativePath);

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
        new(StringComparer.OrdinalIgnoreCase) { ".obj", ".gltf", ".glb", ".fbx", ".ply" };

    private static readonly HashSet<string> SceneExtensions =
        new(StringComparer.OrdinalIgnoreCase) { ".scene" };

    private static readonly HashSet<string> ShaderExtensions =
        new(StringComparer.OrdinalIgnoreCase)
        {
            ".glsl", ".frag", ".vert", ".shader", ".comp",
        };

    private static readonly HashSet<string> AudioExtensions =
        new(StringComparer.OrdinalIgnoreCase) { ".wav", ".ogg", ".mp3", ".flac" };

    private static readonly HashSet<string> MaterialExtensions =
        new(StringComparer.OrdinalIgnoreCase) { ".mat", ".material" };

    private static readonly HashSet<string> ScriptExtensions =
        new(StringComparer.OrdinalIgnoreCase) { ".lua" };

    // Source files outside the executable Lua/WASM script kinds are catalogued
    // and previewable, but never executable by the Lua VM or bindable to the
    // managed Script component.
    private static readonly HashSet<string> CodeExtensions =
        new(StringComparer.OrdinalIgnoreCase) { ".cs", ".py", ".js" };

    // WASM has a real hardened scene-script host (Engine::Wasm::
    // WasmScriptInstance) and can bind to the scene Script component. Keep it
    // as its own asset kind so it is never sent to the Lua editor-script runner
    // or mistaken for a Lua source file.
    private static readonly HashSet<string> WasmExtensions =
        new(StringComparer.OrdinalIgnoreCase) { ".wasm" };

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
            .Concat(CodeExtensions)
            .Concat(WasmExtensions)
            .Concat(PrefabExtensions),
        StringComparer.OrdinalIgnoreCase);

    /// <summary>Extensions the asset pipeline can actually import.</summary>
    public static IReadOnlyList<string> ImportableExtensions { get; } =
        SupportedExtensions
            .Append(".material.json")
            .Order(StringComparer.OrdinalIgnoreCase)
            .ToArray();

    private readonly Dictionary<string, AssetRecord> _byPath =
        new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<Guid, AssetRecord> _byId = new();

    public AssetCatalog(string rootPath)
    {
        RootPath = rootPath ?? throw new ArgumentNullException(nameof(rootPath));
        LoadIndex();
    }

    public string RootPath { get; }

    /// <summary>
    /// Last failed identity-index write. The catalog keeps working in memory,
    /// but callers must surface this warning because a moved asset may otherwise
    /// lose its GUID after restart.
    /// </summary>
    public string? LastIndexError { get; private set; }

    private string IndexPath => Path.Combine(RootPath, IndexDirectory, IndexFileName);

    public bool HasRoot => RootPath.Length > 0 && Directory.Exists(RootPath);

    public IReadOnlyList<AssetRecord> Assets => _byPath.Values
        .OrderBy(record => record.RelativePath, StringComparer.OrdinalIgnoreCase)
        .ToArray();

    public static bool IsSupported(string path)
        => SupportedExtensions.Contains(Path.GetExtension(path))
           || path.EndsWith(".material.json", StringComparison.OrdinalIgnoreCase);

    public static string DescribeUnsupported(string path)
        => AssetText.Unsupported(path);

    public static AssetKind Classify(string path)
    {
        if (path.EndsWith(".material.json", StringComparison.OrdinalIgnoreCase))
            return AssetKind.Material;
        var extension = Path.GetExtension(path);
        if (ImageExtensions.Contains(extension)) return AssetKind.Image;
        if (MeshExtensions.Contains(extension)) return AssetKind.Mesh;
        if (SceneExtensions.Contains(extension)) return AssetKind.Scene;
        if (ShaderExtensions.Contains(extension)) return AssetKind.Shader;
        if (AudioExtensions.Contains(extension)) return AssetKind.Audio;
        if (MaterialExtensions.Contains(extension)) return AssetKind.Material;
        if (ScriptExtensions.Contains(extension)) return AssetKind.Script;
        if (CodeExtensions.Contains(extension)) return AssetKind.Code;
        if (WasmExtensions.Contains(extension)) return AssetKind.Wasm;
        if (PrefabExtensions.Contains(extension)) return AssetKind.Prefab;
        return AssetKind.Unknown;
    }

    /// <summary>
    /// Scans the root synchronously. Existing records keep their GUID across
    /// scans. Per-file failures are isolated so one unreadable asset cannot
    /// abort the whole catalog.
    /// </summary>
    public void Rebuild()
    {
        RebuildCore(CancellationToken.None, progress: null);
        Changed?.Invoke(this, EventArgs.Empty);
    }

    /// <summary>
    /// Background scan into a scratch catalog followed by one UI-thread adopt.
    /// The live catalog is never mutated while the scan is running, so the
    /// inspector/validator cannot observe a half-built dictionary.
    /// </summary>
    public async Task RebuildAsync(
        CancellationToken cancellationToken = default,
        IProgress<AssetScanProgress>? progress = null)
    {
        var scratch = new AssetCatalog(RootPath);
        await Task.Run(
            () => scratch.RebuildCore(cancellationToken, progress),
            cancellationToken);
        cancellationToken.ThrowIfCancellationRequested();
        Adopt(scratch);
    }

    public event EventHandler? Changed;

    public void NotifyChanged() => Changed?.Invoke(this, EventArgs.Empty);

    private void Adopt(AssetCatalog source)
    {
        _byPath.Clear();
        _byId.Clear();
        foreach (var (path, record) in source._byPath)
            _byPath[path] = record;
        foreach (var (id, record) in source._byId)
            _byId[id] = record;
        LastIndexError = source.LastIndexError ?? LastIndexError;
        Changed?.Invoke(this, EventArgs.Empty);
    }

    private void RebuildCore(
        CancellationToken cancellationToken,
        IProgress<AssetScanProgress>? progress)
    {
        if (!HasRoot)
        {
            _byPath.Clear();
            _byId.Clear();
            return;
        }

        List<string> files;
        try
        {
            files = Directory
                .EnumerateFiles(
                    RootPath,
                    "*",
                    new EnumerationOptions
                    {
                        RecurseSubdirectories = true,
                        IgnoreInaccessible = true,
                        AttributesToSkip =
                            FileAttributes.Hidden
                            | FileAttributes.System
                            | FileAttributes.ReparsePoint,
                    })
                .Order(StringComparer.OrdinalIgnoreCase)
                .ToList();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            files = [];
        }

        var visible = new List<(string FullPath, string Relative)>(files.Count);
        foreach (var fullPath in files)
        {
            cancellationToken.ThrowIfCancellationRequested();
            var relative = Path.GetRelativePath(RootPath, fullPath).Replace('\\', '/');
            if (!AssetPathPolicy.IsVisibleRelative(relative))
                continue;
            if (!AssetPathPolicy.IsSafeFullPath(RootPath, fullPath, out _))
                continue;
            visible.Add((fullPath, relative));
        }

        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var scanned = 0;
        foreach (var (_, relative) in visible)
        {
            cancellationToken.ThrowIfCancellationRequested();
            try
            {
                seen.Add(relative);
                var record = Ensure(relative);
                Refresh(record);
            }
            catch (Exception ex) when (ex is IOException
                                           or UnauthorizedAccessException
                                           or ArgumentException)
            {
                // One inaccessible/vanished file must not abort the scan.
            }

            ++scanned;
            if (scanned % 32 == 0 || scanned == visible.Count)
            {
                progress?.Report(new AssetScanProgress(
                    scanned, visible.Count, relative));
            }
        }

        foreach (var record in _byPath.Values)
        {
            if (seen.Contains(record.RelativePath))
                continue;

            record.Exists = false;
            record.Status = "missing";
        }

        // Clean records introduced by an older permissive index.
        foreach (var path in _byPath.Keys
                     .Where(path => !AssetPathPolicy.IsVisibleRelative(path)
                                    || !AssetPathPolicy.IsWithinRoot(
                                        RootPath, Path.Combine(RootPath, path)))
                     .ToArray())
        {
            if (_byPath.Remove(path, out var removed))
                _byId.Remove(removed.Id);
        }

        RefreshDependencies();
    }

    public AssetRecord Ensure(string relativePath)
    {
        var normalized = Normalize(relativePath);
        var fullPath = Path.Combine(RootPath, normalized);
        if (!AssetPathPolicy.IsSafeFullPath(RootPath, fullPath, out var pathError))
            throw new ArgumentException(
                AssetPathPolicy.Describe(pathError), nameof(relativePath));

        if (_byPath.TryGetValue(normalized, out var existing))
        {
            existing.FullPath = fullPath;
            return existing;
        }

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
    {
        if (!AssetPathPolicy.TryNormalize(relativePath, out var normalized, out _))
            return null;
        return _byPath.TryGetValue(normalized, out var record) ? record : null;
    }

    public AssetRecord? FindById(Guid id)
        => _byId.TryGetValue(id, out var record) ? record : null;

    /// <summary>
    /// Copies a supported source into the asset root. Destination collisions are
    /// rejected instead of silently overwriting another asset.
    /// </summary>
    public AssetImportResult Import(string sourcePath, string? destinationRelative = null)
    {
        if (!TryPrepareImport(
                sourcePath, destinationRelative,
                out var relative, out var target, out var error))
        {
            return error!;
        }

        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.Copy(sourcePath, target, overwrite: false);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            return AssetImportResult.Fail(NovaStrings.Format(
                "assets.error.import-failed", ex.Message));
        }

        return CompleteImport(relative);
    }

    /// <summary>
    /// Copy-only background import. Validation and catalog mutation stay on
    /// the caller thread; only the potentially large file copy runs off-thread.
    /// </summary>
    public async Task<AssetImportResult> ImportAsync(
        string sourcePath,
        string? destinationRelative = null,
        CancellationToken cancellationToken = default)
    {
        if (!TryPrepareImport(
                sourcePath, destinationRelative,
                out var relative, out var target, out var error))
        {
            return error!;
        }

        try
        {
            await Task.Run(
                () =>
                {
                    Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                    File.Copy(sourcePath, target, overwrite: false);
                },
                cancellationToken);
        }
        catch (Exception ex) when (ex is IOException
                                       or UnauthorizedAccessException
                                       or OperationCanceledException)
        {
            return AssetImportResult.Fail(NovaStrings.Format(
                "assets.error.import-failed", ex.Message));
        }

        return CompleteImport(relative);
    }

    private bool TryPrepareImport(
        string sourcePath,
        string? destinationRelative,
        out string relative,
        out string target,
        out AssetImportResult? error)
    {
        relative = string.Empty;
        target = string.Empty;
        error = null;

        if (!File.Exists(sourcePath))
        {
            error = AssetImportResult.Fail(NovaStrings.Format(
                "assets.error.source-missing", sourcePath));
            return false;
        }
        if (!IsSupported(sourcePath))
        {
            error = AssetImportResult.Fail(DescribeUnsupported(sourcePath));
            return false;
        }
        if (!HasRoot)
        {
            error = AssetImportResult.Fail(
                NovaStrings.Get("assets.error.root-unavailable"));
            return false;
        }

        try
        {
            relative = destinationRelative is { Length: > 0 }
                ? Normalize(destinationRelative)
                : Normalize(Path.GetFileName(sourcePath));
        }
        catch (ArgumentException ex)
        {
            error = AssetImportResult.Fail(ex.Message);
            return false;
        }

        target = Path.Combine(RootPath, relative);
        if (!AssetPathPolicy.IsSafeFullPath(RootPath, target, out var pathError))
        {
            error = AssetImportResult.Fail(AssetPathPolicy.Describe(pathError));
            return false;
        }
        if (File.Exists(target))
        {
            error = AssetImportResult.Fail(NovaStrings.Format(
                "assets.error.exists", relative));
            return false;
        }

        return true;
    }

    private AssetImportResult CompleteImport(string relative)
    {
        var record = Ensure(relative);
        Refresh(record);
        RefreshDependencies();
        SaveIndex();
        Changed?.Invoke(this, EventArgs.Empty);
        return AssetImportResult.Ok(record);
    }

    public bool CreateFolder(string relativePath, out string? error)
    {
        error = null;
        if (!HasRoot)
        {
            error = NovaStrings.Get("assets.error.root-unavailable");
            return false;
        }
        if (!AssetPathPolicy.TryNormalize(relativePath, out var normalized, out var pathError))
        {
            error = AssetPathPolicy.Describe(pathError);
            return false;
        }

        var target = Path.Combine(RootPath, normalized);
        if (!AssetPathPolicy.IsSafeFullPath(RootPath, target, out pathError))
        {
            error = AssetPathPolicy.Describe(pathError);
            return false;
        }
        if (File.Exists(target) || Directory.Exists(target))
        {
            error = NovaStrings.Format("assets.error.exists", normalized);
            return false;
        }

        try
        {
            Directory.CreateDirectory(target);
            Changed?.Invoke(this, EventArgs.Empty);
            return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            error = NovaStrings.Format("assets.error.create-folder-failed", ex.Message);
            return false;
        }
    }

    /// <summary>Removes one record from the in-memory/index maps without deleting its file.</summary>
    public void RemoveRecord(AssetRecord record)
    {
        ArgumentNullException.ThrowIfNull(record);
        _byPath.Remove(record.RelativePath);
        _byId.Remove(record.Id);
        SaveIndex();
        Changed?.Invoke(this, EventArgs.Empty);
    }

    /// <summary>Restores an exact record (same GUID) after an undoable delete.</summary>
    public void RestoreRecord(AssetRecord record)
    {
        ArgumentNullException.ThrowIfNull(record);
        if (!AssetPathPolicy.IsVisibleRelative(record.RelativePath))
            return;
        record.Exists = File.Exists(record.FullPath);
        record.Status = record.Exists ? null : "missing";
        _byPath[record.RelativePath] = record;
        _byId[record.Id] = record;
        SaveIndex();
        Changed?.Invoke(this, EventArgs.Empty);
    }

    public bool Move(AssetRecord record, string newRelativePath)
    {
        ArgumentNullException.ThrowIfNull(record);
        string normalized;
        try
        {
            normalized = Normalize(newRelativePath);
        }
        catch (ArgumentException ex)
        {
            record.Status = NovaStrings.Format("assets.error.move-failed", ex.Message);
            return false;
        }

        if (string.Equals(record.RelativePath, normalized, StringComparison.OrdinalIgnoreCase))
            return true;
        if (_byPath.TryGetValue(normalized, out var collision) && !ReferenceEquals(collision, record))
            return false;

        var target = Path.Combine(RootPath, normalized);
        if (!AssetPathPolicy.IsSafeFullPath(RootPath, target, out var pathError))
        {
            record.Status = NovaStrings.Format(
                "assets.error.move-failed", AssetPathPolicy.Describe(pathError));
            return false;
        }
        if (!AssetPathPolicy.IsSafeFullPath(RootPath, record.FullPath, out pathError))
        {
            record.Status = NovaStrings.Format(
                "assets.error.move-failed", AssetPathPolicy.Describe(pathError));
            return false;
        }
        if (File.Exists(target))
            return false;

        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.Move(record.FullPath, target);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            record.Status = NovaStrings.Format("assets.error.move-failed", ex.Message);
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
        Changed?.Invoke(this, EventArgs.Empty);
        return true;
    }

    public bool Rename(AssetRecord record, string newName)
        => Move(record, Path.Combine(Path.GetDirectoryName(record.RelativePath) ?? string.Empty, newName));

    public bool Delete(AssetRecord record)
    {
        ArgumentNullException.ThrowIfNull(record);
        if (!AssetPathPolicy.IsSafeFullPath(RootPath, record.FullPath, out var pathError))
        {
            record.Status = NovaStrings.Format(
                "assets.error.delete-failed", AssetPathPolicy.Describe(pathError));
            return false;
        }

        try
        {
            if (File.Exists(record.FullPath))
                File.Delete(record.FullPath);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            record.Status = NovaStrings.Format("assets.error.delete-failed", ex.Message);
            return false;
        }

        _byPath.Remove(record.RelativePath);
        _byId.Remove(record.Id);
        record.Exists = false;
        record.Status = "deleted";
        RefreshDependencies();
        SaveIndex();
        Changed?.Invoke(this, EventArgs.Empty);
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
        Changed?.Invoke(this, EventArgs.Empty);
        return true;
    }

    public AssetPreview Preview(AssetRecord record)
    {
        ArgumentNullException.ThrowIfNull(record);
        if (!record.Exists || !File.Exists(record.FullPath))
            return new AssetPreview(
                record.Name,
                NovaStrings.Get("assets.preview.missing"),
                [],
                NovaStrings.Get("assets.preview.missing-source"));

        try
        {
            return record.Kind switch
            {
                AssetKind.Image => PreviewImage(record),
                AssetKind.Mesh => PreviewMesh(record),
                AssetKind.Scene => PreviewScene(record),
                AssetKind.Shader or AssetKind.Script or AssetKind.Code
                    or AssetKind.Material => PreviewText(record),
                AssetKind.Audio => PreviewAudio(record),
                AssetKind.Wasm => PreviewWasm(record),
                AssetKind.Prefab => PreviewPrefab(record),
                _ => new AssetPreview(
                    record.Name,
                    AssetText.Kind(AssetKind.Unknown),
                    [],
                    NovaStrings.Get("assets.preview.no-provider")),
            };
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException
                                       or InvalidDataException or JsonException)
        {
            return new AssetPreview(
                record.Name,
                AssetText.Kind(record.Kind),
                [],
                NovaStrings.Format("assets.preview.read-failed", ex.Message));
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

                if (!AssetPathPolicy.IsVisibleRelative(normalized))
                    continue;

                var indexedFullPath = Path.Combine(RootPath, normalized);
                if (!AssetPathPolicy.IsSafeFullPath(
                        RootPath, indexedFullPath, out _))
                {
                    continue;
                }

                if (_byPath.ContainsKey(normalized) || _byId.ContainsKey(id))
                    continue;

                var record = new AssetRecord(id, indexedFullPath, normalized);
                _byPath[normalized] = record;
                _byId[id] = record;
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException
                                       or JsonException or ArgumentException)
        {
            // A damaged index must not stop the editor; a rescan rebuilds paths.
            LastIndexError = NovaStrings.Format("assets.index.load-failed", ex.Message);
            _byPath.Clear();
            _byId.Clear();
        }
    }

    public bool TrySaveIndex(out string? error)
    {
        error = null;
        if (!HasRoot)
        {
            LastIndexError = NovaStrings.Get("assets.error.root-unavailable");
            error = LastIndexError;
            return false;
        }

        var temp = IndexPath + ".tmp";
        try
        {
            Directory.CreateDirectory(Path.Combine(RootPath, IndexDirectory));
            var json = JsonSerializer.Serialize(new
            {
                format = IndexFormat,
                assets = _byPath.Values
                    .Where(record => AssetPathPolicy.IsVisibleRelative(record.RelativePath))
                    .Where(record => AssetPathPolicy.IsWithinRoot(
                        RootPath, record.FullPath))
                    .OrderBy(record => record.RelativePath, StringComparer.OrdinalIgnoreCase)
                    .Select(record => new
                    {
                        id = record.Id.ToString("N"),
                        path = record.RelativePath,
                    })
                    .ToArray(),
            });
            File.WriteAllText(temp, json);
            File.Move(temp, IndexPath, overwrite: true);

            // Read-back validation catches a truncated/locked destination that
            // File.Move reported as successful on a faulty filesystem.
            using var check = JsonDocument.Parse(File.ReadAllText(IndexPath));
            var root = check.RootElement;
            if (root.ValueKind != JsonValueKind.Object
                || !root.TryGetProperty("format", out var format)
                || !format.TryGetInt32(out var version)
                || version != IndexFormat
                || !root.TryGetProperty("assets", out var assets)
                || assets.ValueKind != JsonValueKind.Array)
            {
                throw new InvalidDataException(
                    "asset index failed its post-write validation");
            }

            LastIndexError = null;
            return true;
        }
        catch (Exception ex) when (ex is IOException
                                       or UnauthorizedAccessException
                                       or ArgumentException
                                       or InvalidDataException
                                       or JsonException)
        {
            try
            {
                if (File.Exists(temp))
                    File.Delete(temp);
            }
            catch (Exception cleanup) when (cleanup is IOException or UnauthorizedAccessException)
            {
                // Best-effort cleanup; the write error is the actionable one.
            }

            LastIndexError = ex.Message;
            error = ex.Message;
            return false;
        }
    }

    private void SaveIndex()
    {
        // Mutation callers must not fail halfway through a file move. The error
        // is retained on LastIndexError and surfaced by the shell as a warning.
        TrySaveIndex(out _);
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
        // Content hash is intentionally lazy: no current UI consumer needs it,
        // and hashing every file made startup scale with asset bytes instead of
        // asset count. Call RefreshContentHash when a future change detector
        // actually needs the revision.
        record.ContentHash = string.Empty;
        record.Kind = Classify(record.RelativePath);
    }

    /// <summary>Computes the SHA-256 revision on demand for one asset.</summary>
    public string RefreshContentHash(AssetRecord record)
    {
        ArgumentNullException.ThrowIfNull(record);
        if (!record.Exists || !File.Exists(record.FullPath))
        {
            record.ContentHash = string.Empty;
            return string.Empty;
        }

        using var stream = File.OpenRead(record.FullPath);
        record.ContentHash = Convert.ToHexString(SHA256.HashData(stream));
        return record.ContentHash;
    }

    private static string Normalize(string relativePath)
    {
        if (!AssetPathPolicy.TryNormalize(relativePath, out var normalized, out var error))
        {
            throw new ArgumentException(
                AssetPathPolicy.Describe(error), nameof(relativePath));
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
        var lines = new List<string> { AssetText.Bytes(record.Size) };
        if (width > 0 && height > 0)
            lines.Insert(0, NovaStrings.Format("assets.preview.image-size", width, height));
        else
            lines.Insert(0, NovaStrings.Get("assets.preview.dimensions-unavailable"));
        return new AssetPreview(record.Name, AssetText.Kind(AssetKind.Image), lines);
    }

    private static AssetPreview PreviewMesh(AssetRecord record)
    {
        var extension = Path.GetExtension(record.Name);
        if (!string.Equals(extension, ".obj", StringComparison.OrdinalIgnoreCase))
            return new AssetPreview(
                record.Name,
                AssetText.Kind(AssetKind.Mesh),
                [AssetText.Bytes(record.Size)]);

        var vertices = 0;
        var faces = 0;
        double minX = double.MaxValue, minY = double.MaxValue, minZ = double.MaxValue;
        double maxX = double.MinValue, maxY = double.MinValue, maxZ = double.MinValue;
        var linesRead = 0;
        var truncated = false;
        foreach (var line in File.ReadLines(record.FullPath))
        {
            if (++linesRead > 500_000)
            {
                truncated = true;
                break;
            }

            var trimmed = line.TrimStart();
            if (trimmed.StartsWith("v ", StringComparison.Ordinal))
            {
                var parts = trimmed.Split(' ', StringSplitOptions.RemoveEmptyEntries);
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
            else if (trimmed.StartsWith("f ", StringComparison.Ordinal))
            {
                faces++;
            }
        }

        var bounds = vertices == 0
            ? NovaStrings.Get("assets.preview.dimensions-unavailable")
            : NovaStrings.Format(
                "assets.preview.bounds",
                string.Format(
                    System.Globalization.CultureInfo.InvariantCulture,
                    "{0:0.###},{1:0.###},{2:0.###}",
                    minX, minY, minZ),
                string.Format(
                    System.Globalization.CultureInfo.InvariantCulture,
                    "{0:0.###},{1:0.###},{2:0.###}",
                    maxX, maxY, maxZ));
        var meshLines = new List<string>
        {
            NovaStrings.Format("assets.preview.vertices", vertices),
            NovaStrings.Format("assets.preview.faces", faces),
            bounds,
            AssetText.Bytes(record.Size),
        };
        if (truncated)
            meshLines.Add(NovaStrings.Get("assets.preview.truncated"));
        return new AssetPreview(record.Name, AssetText.Kind(AssetKind.Mesh), meshLines);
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
            NovaStrings.Format("assets.preview.entities", entities),
            NovaStrings.Format("assets.preview.dependencies", record.Dependencies.Count),
        };
        if (record.MissingDependencies.Count > 0)
            lines.Add(NovaStrings.Format(
                "assets.preview.missing-deps",
                record.MissingDependencies.Count,
                string.Join(", ", record.MissingDependencies.Take(3))));
        lines.Add(AssetText.Bytes(record.Size));
        return new AssetPreview(record.Name, AssetText.Kind(AssetKind.Scene), lines);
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
            NovaStrings.Format("assets.preview.nodes", nodes),
            NovaStrings.Format("assets.preview.dependencies", record.Dependencies.Count),
        };
        if (record.MissingDependencies.Count > 0)
            lines.Add(NovaStrings.Format(
                "assets.preview.missing-count", record.MissingDependencies.Count));
        lines.Add(AssetText.Bytes(record.Size));
        return new AssetPreview(record.Name, AssetText.Kind(AssetKind.Prefab), lines);
    }

    private static AssetPreview PreviewWasm(AssetRecord record)
    {
        using var stream = File.OpenRead(record.FullPath);
        var header = new byte[8];
        if (stream.Read(header, 0, header.Length) != header.Length ||
            header[0] != 0x00 || header[1] != 0x61 ||
            header[2] != 0x73 || header[3] != 0x6D ||
            header[4] != 0x01 || header[5] != 0x00 ||
            header[6] != 0x00 || header[7] != 0x00 ||
            !TryCountWasmSections(stream, out var sectionCount))
        {
            return new AssetPreview(
                record.Name,
                AssetText.Kind(AssetKind.Wasm),
                [],
                NovaStrings.Get("assets.preview.wasm-invalid"));
        }
        return new AssetPreview(
            record.Name,
            AssetText.Kind(AssetKind.Wasm),
            [
                NovaStrings.Get("assets.preview.wasm-valid"),
                NovaStrings.Format("assets.preview.wasm-sections", sectionCount),
                AssetText.Bytes(record.Size),
            ]);
    }

    private static bool TryCountWasmSections(FileStream stream, out int count)
    {
        count = 0;
        long position = 8;
        var fileLength = stream.Length;
        while (position < fileLength)
        {
            var sectionId = stream.ReadByte();
            if (sectionId < 0 || sectionId > 12)
                return false;
            position++;
            if (!TryReadWasmU32(stream, fileLength, ref position, out var size))
                return false;
            if (size > (ulong)(fileLength - position))
                return false;
            stream.Seek(size, SeekOrigin.Current);
            position += size;
            count++;
        }
        return position == fileLength;
    }

    private static bool TryReadWasmU32(FileStream stream, long fileLength,
        ref long position, out uint value)
    {
        value = 0;
        var shift = 0;
        for (var index = 0; index < 5; index++)
        {
            if (position >= fileLength)
                return false;
            var next = stream.ReadByte();
            if (next < 0)
                return false;
            position++;
            if (index == 4 && (next & 0xF0) != 0)
                return false;
            value |= (uint)(next & 0x7F) << shift;
            if ((next & 0x80) == 0)
                return true;
            shift += 7;
        }
        return false;
    }

    private static AssetPreview PreviewText(AssetRecord record)
    {
        var lines = File.ReadLines(record.FullPath).Take(200_000).ToArray();
        var nonEmpty = lines.Count(line => !string.IsNullOrWhiteSpace(line));
        var previewLines = new List<string>
        {
            NovaStrings.Format("assets.preview.non-empty-lines", nonEmpty),
            AssetText.Bytes(record.Size),
        };
        if (lines.Length == 200_000)
            previewLines.Add(NovaStrings.Get("assets.preview.truncated"));
        return new AssetPreview(
            record.Name, AssetText.Kind(record.Kind), previewLines);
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
            return new AssetPreview(record.Name, AssetText.Kind(AssetKind.Audio),
            [
                NovaStrings.Format("assets.preview.seconds", seconds.ToString(
                    "0.###", System.Globalization.CultureInfo.InvariantCulture)),
                NovaStrings.Format(
                    "assets.preview.audio-meta", sampleRate, channels, bits),
                AssetText.Bytes(record.Size),
            ]);
        }

        return new AssetPreview(
            record.Name,
            AssetText.Kind(AssetKind.Audio),
            [
                NovaStrings.Get("assets.preview.duration-unavailable"),
                AssetText.Bytes(record.Size),
            ]);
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

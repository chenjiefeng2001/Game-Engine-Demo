using System.Globalization;
using System.Text.Json;
using Nova.Editor.Services.Model;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Services.Viewport;

/// <summary>Native content revision referenced by the authoritative current pointer.</summary>
public sealed record NativeContentRevision(
    long Revision,
    string ManifestPath,
    string ScenePath,
    string ManifestHash,
    string SceneHash);

/// <summary>Lossless managed authoring state loaded for one scene.</summary>
public sealed record ManagedSceneSnapshot(
    SceneDocument Document,
    long DocumentRevision,
    long? NativeRevision,
    bool NativeSyncPending,
    bool NeedsNativeResync,
    ViewportCameraSnapshot? Camera,
    float? FlySpeed);

public readonly record struct SceneSaveResult(
    bool Success,
    bool ManagedCommitted,
    bool NativeCommitted,
    long DocumentRevision,
    long? NativeRevision,
    string? Error = null)
{
    public static SceneSaveResult Failed(long revision, string error)
        => new(false, false, false, revision, null, error);
}

/// <summary>
/// Managed authoring sidecar. Native scene v2 remains the runtime/project
/// persistence format; this file preserves editor-only state (prefab metadata,
/// arbitrary properties, component order and camera pose) that the native
/// projection intentionally does not flatten. Pending/finalized writes keep the
/// managed document recoverable if the native commit fails.
/// </summary>
public sealed class ManagedSceneStore
{
    private const int FormatVersion = 1;
    private readonly string _root;
    private readonly string _sceneRelativePath;
    private readonly string _sidecarPath;

    public ManagedSceneStore(string projectRoot, string sceneRelativePath)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(projectRoot);
        ArgumentException.ThrowIfNullOrWhiteSpace(sceneRelativePath);
        _root = Path.GetFullPath(projectRoot);
        _sceneRelativePath = sceneRelativePath.Replace('\\', '/');
        var sceneName = Path.GetFileNameWithoutExtension(_sceneRelativePath);
        _sidecarPath = Path.Combine(_root, ".engine-content", "editor", "scenes",
            sceneName + ".json");
    }

    public string SidecarPath => _sidecarPath;

    /// <summary>Project-relative scene path this store is bound to.</summary>
    public string SceneRelativePath => _sceneRelativePath;

    /// <summary>Legacy manifest beside the scene; protected from asset moves.</summary>
    public string ManifestRelativePath
    {
        get
        {
            var directory = Path.GetDirectoryName(_sceneRelativePath) ?? string.Empty;
            return string.IsNullOrEmpty(directory)
                ? "manifest.json"
                : directory.Replace('\\', '/') + "/manifest.json";
        }
    }

    public string LegacyScenePath => Path.Combine(_root, _sceneRelativePath);

    public string LegacyManifestPath => Path.Combine(
        _root, Path.GetDirectoryName(_sceneRelativePath)!
            .Replace('\\', '/'), "manifest.json");

    /// <summary>
    /// Reads the native current pointer and verifies its revision files. A
    /// missing pointer means the project is still on legacy scene files.
    /// </summary>
    public NativeContentRevision? ReadNativeRevision()
    {
        var currentPath = Path.Combine(_root, ".engine-content", "current");
        if (!File.Exists(currentPath))
            return null;

        using var current = JsonDocument.Parse(File.ReadAllText(currentPath));
        var root = current.RootElement;
        if (root.ValueKind != JsonValueKind.Object ||
            !root.TryGetProperty("format", out var format) ||
            format.GetInt32() != 1 ||
            !root.TryGetProperty("revision", out var revisionElement) ||
            !revisionElement.TryGetInt64(out var revision) || revision <= 0)
        {
            throw new InvalidDataException("native content current pointer is invalid");
        }

        var manifestRelative = RequireString(root, "manifest");
        var sceneRelative = RequireString(root, "scene");
        var expectedManifest = $"revisions/{revision}/manifest.json";
        var expectedScene = $"revisions/{revision}/scene.scene";
        if (!string.Equals(manifestRelative, expectedManifest, StringComparison.Ordinal) ||
            !string.Equals(sceneRelative, expectedScene, StringComparison.Ordinal))
        {
            throw new InvalidDataException("native content current paths do not match its revision");
        }

        var manifestHash = RequireString(root, "manifestHash");
        var sceneHash = RequireString(root, "sceneHash");
        var manifestPath = Path.Combine(_root, ".engine-content",
            manifestRelative.Replace('/', Path.DirectorySeparatorChar));
        var scenePath = Path.Combine(_root, ".engine-content",
            sceneRelative.Replace('/', Path.DirectorySeparatorChar));
        if (!File.Exists(manifestPath) || !File.Exists(scenePath))
            throw new InvalidDataException("native content current references missing files");
        if (!string.Equals(Hash(File.ReadAllBytes(manifestPath)), manifestHash,
                StringComparison.OrdinalIgnoreCase) ||
            !string.Equals(Hash(File.ReadAllBytes(scenePath)), sceneHash,
                StringComparison.OrdinalIgnoreCase))
        {
            throw new InvalidDataException("native content current checksum mismatch");
        }

        return new NativeContentRevision(revision, manifestPath, scenePath,
            manifestHash, sceneHash);
    }

    public (string ManifestPath, string ScenePath) ResolveNativeInputs()
    {
        var native = ReadNativeRevision();
        return native is null
            ? (LegacyManifestPath, LegacyScenePath)
            : (native.ManifestPath, native.ScenePath);
    }

    public ManagedSceneSnapshot? Load()
    {
        if (!File.Exists(_sidecarPath))
            return null;

        using var parsed = JsonDocument.Parse(File.ReadAllText(_sidecarPath));
        var root = parsed.RootElement;
        if (root.ValueKind != JsonValueKind.Object ||
            !root.TryGetProperty("format", out var format) ||
            format.GetString() != "nova.editor-scene" ||
            !root.TryGetProperty("version", out var version) ||
            version.GetInt32() != FormatVersion ||
            !root.TryGetProperty("scene", out var scene) ||
            scene.GetString() != _sceneRelativePath ||
            !root.TryGetProperty("document", out var documentElement))
        {
            throw new InvalidDataException("managed scene sidecar envelope is invalid");
        }

        if (!root.TryGetProperty("documentRevision", out var revisionElement) ||
            !revisionElement.TryGetInt64(out var documentRevision) || documentRevision <= 0)
        {
            throw new InvalidDataException("managed scene sidecar revision is invalid");
        }

        var document = EditorSceneSerializer.Deserialize(documentElement.GetRawText());
        var nativeRevision = root.TryGetProperty("nativeRevision", out var nativeElement) &&
                             nativeElement.ValueKind == JsonValueKind.Number
            ? nativeElement.GetInt64() : (long?)null;
        var pending = root.TryGetProperty("nativeSyncPending", out var pendingElement) &&
                      pendingElement.ValueKind == JsonValueKind.True;
        var native = ReadNativeRevision();
        var sceneHash = OptionalString(root, "nativeSceneHash");
        var manifestHash = OptionalString(root, "nativeManifestHash");

        if (!pending && native is not null && nativeRevision is { } stored &&
            stored < native.Revision)
        {
            throw new InvalidDataException(
                $"native content revision {native.Revision} advanced beyond managed scene revision {stored}");
        }
        if (!pending && native is not null && nativeRevision == native.Revision &&
            (!string.Equals(sceneHash, native.SceneHash, StringComparison.OrdinalIgnoreCase) ||
             !string.Equals(manifestHash, native.ManifestHash, StringComparison.OrdinalIgnoreCase)))
        {
            throw new InvalidDataException("native content checksum differs from the managed scene snapshot");
        }

        var needsResync = pending || native is null ||
                          nativeRevision != native.Revision ||
                          !string.Equals(sceneHash, native.SceneHash, StringComparison.OrdinalIgnoreCase) ||
                          !string.Equals(manifestHash, native.ManifestHash, StringComparison.OrdinalIgnoreCase);

        return new ManagedSceneSnapshot(
            document,
            documentRevision,
            nativeRevision,
            pending,
            needsResync,
            ReadCamera(root),
            root.TryGetProperty("flySpeed", out var speed) &&
            speed.ValueKind == JsonValueKind.Number && speed.TryGetSingle(out var value)
                ? value : null);
    }

    public Task SavePendingAsync(
        SceneDocument document,
        long documentRevision,
        ViewportCameraSnapshot? camera,
        float? flySpeed,
        NativeContentRevision? previousNative,
        CancellationToken cancellationToken = default)
        => WriteAsync(document, documentRevision, camera, flySpeed,
            previousNative, pending: true, cancellationToken);

    public Task FinalizeAsync(
        SceneDocument document,
        long documentRevision,
        ViewportCameraSnapshot? camera,
        float? flySpeed,
        NativeContentRevision native,
        CancellationToken cancellationToken = default)
        => WriteAsync(document, documentRevision, camera, flySpeed,
            native, pending: false, cancellationToken);

    private async Task WriteAsync(
        SceneDocument document,
        long documentRevision,
        ViewportCameraSnapshot? camera,
        float? flySpeed,
        NativeContentRevision? native,
        bool pending,
        CancellationToken cancellationToken)
    {
        ArgumentNullException.ThrowIfNull(document);
        if (documentRevision <= 0)
            throw new ArgumentOutOfRangeException(nameof(documentRevision));

        var envelope = new Dictionary<string, object?>
        {
            ["format"] = "nova.editor-scene",
            ["version"] = FormatVersion,
            ["scene"] = _sceneRelativePath,
            ["documentRevision"] = documentRevision,
            ["nativeRevision"] = native?.Revision,
            ["nativeSyncPending"] = pending,
            ["nativeSceneHash"] = native?.SceneHash,
            ["nativeManifestHash"] = native?.ManifestHash,
            ["flySpeed"] = flySpeed,
        };
        if (camera is { } value)
        {
            envelope["camera"] = new
            {
                projection = value.Projection,
                focusX = value.FocusX,
                focusY = value.FocusY,
                focusZ = value.FocusZ,
                yaw = value.Yaw,
                pitch = value.Pitch,
                distance = value.Distance,
                fieldOfView = value.FieldOfView,
                orthographicSize = value.OrthographicSize,
                nearPlane = value.NearPlane,
                farPlane = value.FarPlane,
            };
        }

        var documentJson = JsonDocument.Parse(EditorSceneSerializer.Serialize(document));
        using (documentJson)
        {
            envelope["document"] = documentJson.RootElement.Clone();
        }
        var json = JsonSerializer.Serialize(envelope, new JsonSerializerOptions
        {
            WriteIndented = true,
            DefaultIgnoreCondition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull,
        });
        Directory.CreateDirectory(Path.GetDirectoryName(_sidecarPath)!);
        var temporary = _sidecarPath + ".tmp";
        try
        {
            await File.WriteAllTextAsync(temporary, json, cancellationToken)
                .ConfigureAwait(false);
            File.Move(temporary, _sidecarPath, overwrite: true);
        }
        finally
        {
            if (File.Exists(temporary))
                File.Delete(temporary);
        }
    }

    private static ViewportCameraSnapshot? ReadCamera(JsonElement root)
    {
        if (!root.TryGetProperty("camera", out var camera) ||
            camera.ValueKind != JsonValueKind.Object)
            return null;
        return new ViewportCameraSnapshot(
            camera.GetProperty("projection").GetInt32(),
            camera.GetProperty("focusX").GetSingle(),
            camera.GetProperty("focusY").GetSingle(),
            camera.GetProperty("focusZ").GetSingle(),
            camera.GetProperty("yaw").GetSingle(),
            camera.GetProperty("pitch").GetSingle(),
            camera.GetProperty("distance").GetSingle(),
            camera.GetProperty("fieldOfView").GetSingle(),
            camera.GetProperty("orthographicSize").GetSingle(),
            camera.GetProperty("nearPlane").GetSingle(),
            camera.GetProperty("farPlane").GetSingle());
    }

    private static string RequireString(JsonElement element, string name)
        => element.TryGetProperty(name, out var value) && value.ValueKind == JsonValueKind.String
            ? value.GetString()!
            : throw new InvalidDataException($"managed scene sidecar is missing string '{name}'");

    private static string? OptionalString(JsonElement element, string name)
        => element.TryGetProperty(name, out var value) && value.ValueKind == JsonValueKind.String
            ? value.GetString() : null;

    private static string Hash(byte[] bytes)
    {
        ulong hash = 1469598103934665603ul;
        foreach (var value in bytes)
        {
            hash ^= value;
            hash *= 1099511628211ul;
        }
        return hash.ToString("x16", CultureInfo.InvariantCulture);
    }
}

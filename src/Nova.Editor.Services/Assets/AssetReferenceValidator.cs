using Nova.Editor.Services.Model;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Services.Assets;

/// <summary>
/// One place for project-relative asset reference validation. The schema says
/// which property keys carry an asset path and which asset kind each key needs;
/// every writer (inspector edits, asset drops, Add Entity) uses this same rule
/// so an invalid path can never enter the managed document.
/// <para>
/// Messages are plain deterministic strings on purpose: TextCatalog is owned by
/// the shell agent, which will route them to catalog keys without changing the
/// model API.
/// </para>
/// </summary>
public static class AssetReferenceValidator
{
    private const string AssetsPrefix = "assets/";
    private const int MaxPathLength = 512;

    /// <summary>Returns the expected asset kind and whether an empty (clear) value is legal.</summary>
    public static bool TryGetSpec(string key, out AssetKind expectedKind, out bool allowEmpty)
    {
        switch (key)
        {
            case "sprite.asset":
                expectedKind = AssetKind.Image;
                allowEmpty = false;
                return true;
            case "script.asset":
                expectedKind = AssetKind.Script;
                allowEmpty = true;
                return true;
            case "mesh.asset":
            case "meshRenderer.mesh":
                expectedKind = AssetKind.Mesh;
                allowEmpty = true;
                return true;
            case "mesh.material":
            case "meshRenderer.material":
                expectedKind = AssetKind.Material;
                allowEmpty = true;
                return true;
            default:
                expectedKind = AssetKind.Unknown;
                allowEmpty = false;
                return false;
        }
    }

    /// <summary>
    /// Normalizes slashes, repeated <c>./</c>, and a leading <c>assets/</c>
    /// segment. Rooted paths, drive specs, empty segments and <c>..</c> are
    /// rejected. Only exactly empty input is accepted for keys that allow clear.
    /// </summary>
    public static bool TryNormalize(
        string key, object? input, out string normalized, out string? error)
    {
        normalized = string.Empty;
        error = null;

        if (!TryGetSpec(key, out var expectedKind, out var allowEmpty))
        {
            error = NovaStrings.Format("inspector.asset.unsupported-key", key);
            return false;
        }
        if (input is null)
        {
            error = NovaStrings.Format("inspector.asset.required", key);
            return false;
        }

        var text = input.ToString() ?? string.Empty;
        if (text.Length == 0)
        {
            if (allowEmpty)
                return true;
            error = EmptyAssetError(key);
            return false;
        }
        if (text.Length > MaxPathLength)
        {
            error = NovaStrings.Format("inspector.asset.too-long", key, MaxPathLength);
            return false;
        }

        var candidate = text.Replace('\\', '/').Trim();
        while (candidate.StartsWith("./", StringComparison.Ordinal))
            candidate = candidate[2..];

        if (candidate.Length == 0
            || candidate.StartsWith('/')
            || candidate.StartsWith('\\')
            || Path.IsPathRooted(candidate)
            || (candidate.Length >= 2 && candidate[1] == ':'))
        {
            error = RelativeAssetError(key);
            return false;
        }

        if (candidate.StartsWith(AssetsPrefix, StringComparison.OrdinalIgnoreCase))
        {
            candidate = candidate[AssetsPrefix.Length..];
            while (candidate.StartsWith("./", StringComparison.Ordinal))
                candidate = candidate[2..];
        }

        if (candidate.Length == 0)
        {
            if (allowEmpty)
                return true;
            error = EmptyAssetError(key);
            return false;
        }

        var segments = candidate.Split('/', StringSplitOptions.None);
        if (segments.Any(segment => segment.Length == 0 || segment is "." or ".."))
        {
            error = SegmentAssetError(key);
            return false;
        }

        if (!HasExpectedExtension(key, candidate, expectedKind))
        {
            error = NovaStrings.Format("inspector.asset.kind", key, KindName(expectedKind));
            return false;
        }

        normalized = string.Join('/', segments);
        return true;
    }

    /// <summary>
    /// Normalizes and, when a catalog is attached with a usable root, checks
    /// that the asset exists and has the kind the key expects.
    /// </summary>
    public static bool TryValidate(
        string key,
        object? input,
        AssetCatalog? catalog,
        out string normalized,
        out string? error)
    {
        if (!TryNormalize(key, input, out normalized, out error))
            return false;
        if (normalized.Length == 0 || catalog is null || !catalog.HasRoot)
            return true;
        if (!TryGetSpec(key, out var expected, out _))
        {
            error = NovaStrings.Format("inspector.asset.unsupported-key", key);
            return false;
        }

        var record = catalog.FindByRelativePath(normalized);
        // The catalog is authoritative about the kind of an asset it knows, but
        // a missing entry is not a reason to reject authoring: a typed path may
        // legitimately refer to an asset that has not been imported yet. Path
        // shape and extension are already validated above.
        if (record is { Exists: true } &&
            !AcceptsKind(key, expected, record.Kind))
        {
            error = NovaStrings.Format(
                "inspector.asset.kind-mismatch",
                normalized, KindName(record.Kind), key, KindName(expected));
            return false;
        }

        return true;
    }

    /// <summary>
    /// Sprite edits keep their established, task-specific wording; every other
    /// asset key uses the shared generic reason with the property name filled in.
    /// </summary>
    private static string EmptyAssetError(string key)
        => string.Equals(key, "sprite.asset", StringComparison.Ordinal)
            ? NovaStrings.Get("sprite.asset.empty")
            : NovaStrings.Format("inspector.asset.empty", key);

    private static string RelativeAssetError(string key)
        => string.Equals(key, "sprite.asset", StringComparison.Ordinal)
            ? NovaStrings.Get("sprite.asset.project-relative")
            : NovaStrings.Format("inspector.asset.project-relative", key);

    private static string SegmentAssetError(string key)
        => string.Equals(key, "sprite.asset", StringComparison.Ordinal)
            ? NovaStrings.Get("sprite.asset.invalid-segment")
            : NovaStrings.Format("inspector.asset.invalid-segment", key);

    /// <summary>
    /// Cheap extension gate that works even when no catalog is attached; the
    /// catalog (when present) remains authoritative for existence and kind.
    /// </summary>
    private static bool HasExpectedExtension(string key, string path,
        AssetKind expected)
    {
        var extension = Path.GetExtension(path).ToLowerInvariant();
        if (string.Equals(key, "script.asset", StringComparison.Ordinal))
            return extension is ".lua" or ".wasm";
        return expected switch
        {
            AssetKind.Image => extension is ".png" or ".jpg" or ".jpeg"
                or ".bmp" or ".gif" or ".tga",
            AssetKind.Script => extension is ".lua",
            AssetKind.Wasm => extension is ".wasm",
            AssetKind.Mesh => extension is ".obj" or ".gltf" or ".glb" or ".fbx" or ".ply",
            AssetKind.Material => extension is ".mat" or ".material"
                || path.EndsWith(".material.json", StringComparison.OrdinalIgnoreCase),
            _ => true,
        };
    }

    private static bool AcceptsKind(string key, AssetKind expected,
        AssetKind actual)
    {
        if (string.Equals(key, "script.asset", StringComparison.Ordinal))
            return actual is AssetKind.Script or AssetKind.Wasm;
        return actual == expected;
    }

    private static string KindName(AssetKind kind) => kind switch
    {
        AssetKind.Image => NovaStrings.Get("assets.validator.kind.image"),
        AssetKind.Mesh => NovaStrings.Get("assets.validator.kind.mesh"),
        AssetKind.Material => NovaStrings.Get("assets.validator.kind.material"),
        AssetKind.Script => NovaStrings.Get("assets.validator.kind.script"),
        AssetKind.Code => NovaStrings.Get("assets.validator.kind.code"),
        AssetKind.Wasm => NovaStrings.Get("assets.validator.kind.wasm"),
        AssetKind.Scene => NovaStrings.Get("assets.validator.kind.scene"),
        AssetKind.Prefab => NovaStrings.Get("assets.validator.kind.prefab"),
        AssetKind.Audio => NovaStrings.Get("assets.validator.kind.audio"),
        AssetKind.Shader => NovaStrings.Get("assets.validator.kind.shader"),
        AssetKind.Folder => NovaStrings.Get("assets.validator.kind.folder"),
        _ => NovaStrings.Get("assets.validator.kind.unknown"),
    };
}

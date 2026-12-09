using Nova.Editor.Services.Model;

namespace Nova.Editor.Services.Assets;

/// <summary>
/// Project-wide asset reference rewrite (EC-02 follow-up). A move/rename keeps
/// the asset GUID, so scenes do not strictly need rewriting, but the managed
/// authoring document stores <em>paths</em> in component properties; leaving
/// those stale would silently point at a missing file.
/// <para>
/// Only keys that the schema actually declares as asset references are
/// rewritten. Values are matched after normalizing the leading <c>assets/</c>
/// prefix so both spellings in the project resolve to the same asset.
/// </para>
/// </summary>
public static class AssetReferenceRewriter
{
    /// <summary>Managed property keys that hold a project-relative asset path.</summary>
    public static readonly IReadOnlyList<string> ReferenceKeys =
    [
        "sprite.asset",
        "script.asset",
        "mesh.asset",
        "mesh.material",
        "meshRenderer.mesh",
        "meshRenderer.material",
    ];

    /// <summary>True when the property key is a tracked asset reference.</summary>
    public static bool IsReferenceKey(string key)
        => ReferenceKeys.Contains(key, StringComparer.Ordinal);

    /// <summary>
    /// True when the value names <paramref name="relativePath"/>, ignoring case,
    /// slash direction, and a leading <c>assets/</c> segment.
    /// </summary>
    public static bool References(string? value, string relativePath)
    {
        if (string.IsNullOrWhiteSpace(value) || relativePath.Length == 0)
            return false;
        return string.Equals(
            Normalize(value), Normalize(relativePath), StringComparison.OrdinalIgnoreCase);
    }

    /// <summary>
    /// Returns the rewritten value, preserving whether the original spelled the
    /// path with the <c>assets/</c> prefix. The rewrite is skipped when the value
    /// already names the target, so an entry never oscillates.
    /// </summary>
    public static string Rewrite(string value, string oldRelativePath, string newRelativePath)
    {
        var normalizedOld = Normalize(oldRelativePath);
        var normalizedNew = Normalize(newRelativePath);
        var normalizedValue = Normalize(value);
        if (!string.Equals(normalizedValue, normalizedOld, StringComparison.OrdinalIgnoreCase))
            return value;

        var slashForm = value.Replace('\\', '/');
        var trimmed = slashForm.TrimStart('/');
        var hasAssetsPrefix = trimmed.StartsWith("assets/", StringComparison.OrdinalIgnoreCase);
        var prefix = hasAssetsPrefix ? slashForm[..(slashForm.Length - trimmed.Length)] + "assets/" : string.Empty;
        return prefix + normalizedNew;
    }

    /// <summary>Strips a leading <c>assets/</c> segment and normalizes slashes.</summary>
    public static string Normalize(string path)
    {
        var normalized = path.Replace('\\', '/').Trim();
        while (normalized.StartsWith("./", StringComparison.Ordinal))
            normalized = normalized[2..];
        normalized = normalized.TrimStart('/');
        if (normalized.StartsWith("assets/", StringComparison.OrdinalIgnoreCase))
            normalized = normalized["assets/".Length..];
        return normalized;
    }

    /// <summary>
    /// Rewrites every tracked reference on one node, including prefab override
    /// records. Returns the number of changed properties.
    /// </summary>
    public static int RewriteNode(SceneNode node, string oldRelativePath, string newRelativePath)
    {
        ArgumentNullException.ThrowIfNull(node);
        var changed = 0;
        foreach (var key in ReferenceKeys)
        {
            if (node.GetProperty(key) is not string value) continue;
            var rewritten = Rewrite(value, oldRelativePath, newRelativePath);
            if (ReferenceEquals(rewritten, value) || rewritten == value) continue;
            node.SetProperty(key, rewritten);
            changed++;
        }

        foreach (var key in node.PrefabOverrides.Keys.ToArray())
        {
            if (!key.StartsWith("property:", StringComparison.Ordinal))
                continue;
            if (!IsReferenceKey(key["property:".Length..]))
                continue;
            if (node.PrefabOverrides[key] is not string value) continue;
            var rewritten = Rewrite(value, oldRelativePath, newRelativePath);
            if (rewritten == value) continue;
            node.SetPrefabOverride(key, rewritten);
            changed++;
        }

        return changed;
    }
}

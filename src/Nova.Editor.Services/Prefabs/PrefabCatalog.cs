using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Nova.Editor.Services.Model;
using Nova.UI;

namespace Nova.Editor.Services.Prefabs;

/// <summary>
/// EC-03 managed prefab store. Prefab files are explicit, versioned JSON that
/// wrap the same node payload as <see cref="EditorSceneSerializer"/>; instance
/// nodes carry the prefab id and a template-local id. This is the editor
/// authoring model, not the native P8 prefab model, and it never invents a
/// second component or scene ownership model.
/// </summary>
public sealed class PrefabCatalog
{
    public const int CurrentFormat = 1;
    private const string Extension = ".prefab";
    private static readonly JsonSerializerOptions Options = new()
    {
        WriteIndented = false,
    };

    private readonly List<PrefabAsset> _prefabs = new();

    public PrefabCatalog(string? rootPath)
    {
        RootPath = rootPath ?? string.Empty;
    }

    public string RootPath { get; }
    public bool HasRoot => RootPath.Length > 0;
    public IReadOnlyList<PrefabAsset> Prefabs => _prefabs
        .OrderBy(prefab => prefab.Name, StringComparer.OrdinalIgnoreCase)
        .ToArray();

    public void Rebuild()
    {
        _prefabs.Clear();
        if (!HasRoot || !Directory.Exists(RootPath))
            return;

        foreach (var fullPath in Directory
                     .EnumerateFiles(RootPath, "*" + Extension,
                         new EnumerationOptions
                         {
                             RecurseSubdirectories = true,
                             IgnoreInaccessible = true,
                         })
                     .Order(StringComparer.OrdinalIgnoreCase))
        {
            try
            {
                var asset = Load(fullPath, RootPath);
                if (_prefabs.All(existing => existing.Id != asset.Id))
                    _prefabs.Add(asset);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException
                                           or JsonException or InvalidDataException
                                           or ArgumentException)
            {
                // A damaged prefab file must not stop the editor. It is omitted
                // from the catalog and will be reported as missing by instances.
            }
        }
    }

    public PrefabAsset? Find(Guid id)
        => _prefabs.FirstOrDefault(prefab => prefab.Id == id);

    public PrefabAsset? FindByPath(string relativePath)
        => _prefabs.FirstOrDefault(prefab => string.Equals(
            prefab.RelativePath, relativePath, StringComparison.OrdinalIgnoreCase));

    /// <summary>
    /// Creates a prefab from the current state of a scene subtree and links the
    /// source subtree as its first instance. The template is a detached clone.
    /// </summary>
    public PrefabAsset Create(SceneNode source, string? name = null)
    {
        ArgumentNullException.ThrowIfNull(source);

        var template = CloneDetached(source);
        StripPrefabMetadata(template);
        AssignLocalIds(template, "root");

        var displayName = string.IsNullOrWhiteSpace(name) ? source.Name + " Prefab" : name.Trim();
        var relativePath = UniqueRelativePath(displayName);
        var asset = new PrefabAsset(Guid.NewGuid(), displayName, relativePath, template)
        {
            FullPath = HasRoot ? Path.Combine(RootPath, relativePath) : string.Empty,
        };
        asset.Revision = ComputeRevision(template);

        // Persist the detached source before linking the live instance or
        // registering the asset. A failed write must leave both untouched.
        if (HasRoot && !Save(asset))
            throw new IOException(asset.Error ?? "prefab source could not be saved");

        AssignLocalIds(source, "root");
        LinkInstance(source, asset.Id, isRoot: true);
        SetSourceRevision(source, asset.Revision);
        _prefabs.Add(asset);
        return asset;
    }

    /// <summary>Creates a detached instance subtree; the caller adds it to a document.</summary>
    public SceneNode Instantiate(PrefabAsset asset)
    {
        ArgumentNullException.ThrowIfNull(asset);
        if (asset.MissingSource)
            throw new InvalidOperationException(
                $"prefab '{asset.Name}' is missing its source file");

        var clone = SceneNodeCloner.CloneWithNewIds(asset.Template);
        LinkInstance(clone, asset.Id, isRoot: true);
        SetSourceRevision(clone, asset.Revision);
        return clone;
    }

    /// <summary>
    /// Pushes the current instance state into the prefab template, saves it and
    /// clears the instance overrides. New instances then start from this state.
    /// </summary>
    public void ApplyOverrides(SceneNode instanceRoot, PrefabAsset asset)
    {
        ArgumentNullException.ThrowIfNull(instanceRoot);
        ArgumentNullException.ThrowIfNull(asset);
        if (asset.MissingSource)
            throw new InvalidOperationException(
                $"prefab '{asset.Name}' is missing its source file");

        // Apply is a full snapshot: property/component/name state and the child
        // structure both come from the live instance. Replacing the template
        // (instead of mutating it node by node) is what lets added/removed
        // children and sibling order become part of the prefab source.
        EnsureLocalIds(instanceRoot);
        var template = CloneDetached(instanceRoot);
        PrepareTemplateFromInstance(template);

        // Save a candidate asset first. The live template, instance revision and
        // overrides remain unchanged until the source file is durably written.
        var candidate = new PrefabAsset(asset.Id, asset.Name, asset.RelativePath, template)
        {
            FullPath = asset.FullPath,
        };
        candidate.Revision = ComputeRevision(template);
        if (HasRoot && !Save(candidate))
            throw new IOException(candidate.Error ?? "prefab source could not be saved");

        asset.Template = candidate.Template;
        asset.Revision = candidate.Revision;
        asset.FullPath = candidate.FullPath;
        asset.MissingSource = candidate.MissingSource;
        asset.Error = candidate.Error;
        SetSourceRevision(instanceRoot, asset.Revision);
        ClearOverrides(instanceRoot);
    }

    /// <summary>
    /// Restores every instance node from the prefab template. Revert is the
    /// mirror of Apply: the child structure (additions, deletions and sibling
    /// order) is prefab state too, so it is reconciled from the detached
    /// template instead of only visiting nodes that already exist.
    /// </summary>
    public void RevertOverrides(SceneNode instanceRoot, PrefabAsset asset)
    {
        ArgumentNullException.ThrowIfNull(instanceRoot);
        ArgumentNullException.ThrowIfNull(asset);
        if (asset.MissingSource)
            throw new InvalidOperationException(
                $"prefab '{asset.Name}' is missing its source file");

        if (string.IsNullOrWhiteSpace(asset.Template.PrefabLocalId))
            asset.Template.PrefabLocalId = "root";
        EnsureLocalIds(asset.Template);

        CopyState(asset.Template, instanceRoot);
        instanceRoot.ClearPrefabOverrides();
        RevertChildren(asset.Template, instanceRoot, asset.Id, asset.Revision);

        // Only after the structure matches the template does the recorded
        // source revision advance; that is what clears the conflict.
        SetSourceRevision(instanceRoot, asset.Revision);
    }

    /// <summary>
    /// Reconciles one level of children by template-local id. Existing instance
    /// nodes keep their UiId and all prefab identity metadata; surplus children
    /// are removed and missing ones are cloned with fresh ids.
    /// </summary>
    private static void RevertChildren(
        SceneNode template,
        SceneNode instance,
        Guid prefabId,
        long revision)
    {
        var templateChildren = new List<(string LocalId, SceneNode Node)>();
        var seenTemplateIds = new HashSet<string>(StringComparer.Ordinal);
        foreach (var child in template.Children)
        {
            if (child.PrefabLocalId is { } localId
                && !string.IsNullOrWhiteSpace(localId)
                && seenTemplateIds.Add(localId))
            {
                templateChildren.Add((localId, child));
            }
        }

        var instanceByLocalId = new Dictionary<string, SceneNode>(StringComparer.Ordinal);
        foreach (var child in instance.Children.ToArray())
        {
            if (child.PrefabLocalId is not { } localId
                || !seenTemplateIds.Contains(localId)
                || instanceByLocalId.ContainsKey(localId))
            {
                instance.RemoveChild(child);
                continue;
            }
            instanceByLocalId[localId] = child;
        }

        for (var index = 0; index < templateChildren.Count; index++)
        {
            var (localId, templateChild) = templateChildren[index];
            if (!instanceByLocalId.TryGetValue(localId, out var instanceChild))
            {
                instanceChild = SceneNodeCloner.CloneWithNewIds(templateChild);
                instanceChild.PrefabLocalId = localId;
                instanceChild.PrefabSourceId = prefabId;
                instanceChild.PrefabSourceRevision = revision;
                instanceChild.PrefabSourceDigest = instance.PrefabSourceDigest;
                instanceChild.PrefabSourcePath = instance.PrefabSourcePath;
                instanceChild.PrefabLegacySourceIdentity = instance.PrefabLegacySourceIdentity;
                instanceChild.PrefabNativeSyncState = instance.PrefabNativeSyncState;
                instanceChild.IsPrefabRoot = false;
                instanceChild.NativePrefab = null;
                instanceChild.ClearPrefabOverrides();
                instanceByLocalId[localId] = instanceChild;
            }

            var currentIndex = instance.IndexOf(instanceChild);
            if (currentIndex < 0)
            {
                instance.AddChild(instanceChild, index);
            }
            else if (currentIndex != index)
            {
                instance.RemoveChild(instanceChild);
                instance.AddChild(instanceChild, index);
            }

            CopyState(templateChild, instanceChild);
            instanceChild.ClearPrefabOverrides();
            RevertChildren(templateChild, instanceChild, prefabId, revision);
        }
    }

    /// <summary>Removes prefab identity from a subtree; the nodes become local.</summary>
    public void Unpack(SceneNode instanceRoot)
    {
        ArgumentNullException.ThrowIfNull(instanceRoot);
        foreach (var node in Traverse(instanceRoot))
        {
            node.PrefabSourceId = null;
            node.PrefabLocalId = null;
            node.PrefabSourceRevision = null;
            node.PrefabSourceDigest = null;
            node.PrefabSourcePath = null;
            node.PrefabLegacySourceIdentity = false;
            node.PrefabNativeSyncState = null;
            node.NativePrefab = null;
            node.IsPrefabRoot = false;
            node.ClearPrefabOverrides();
        }
    }

    public bool Save(PrefabAsset asset)
    {
        ArgumentNullException.ThrowIfNull(asset);
        if (!HasRoot)
            return true;

        try
        {
            Directory.CreateDirectory(RootPath);
            using var templateDocument = JsonDocument.Parse(
                EditorSceneSerializer.SerializeNode(asset.Template));
            var json = JsonSerializer.Serialize(
                new
                {
                    format = CurrentFormat,
                    id = asset.Id.ToString("N"),
                    name = asset.Name,
                    template = templateDocument.RootElement,
                },
                Options);

            var target = Path.Combine(RootPath, asset.RelativePath);
            var temp = target + ".tmp";
            File.WriteAllText(temp, json);
            File.Move(temp, target, overwrite: true);
            asset.FullPath = target;
            asset.MissingSource = false;
            asset.Error = null;
            asset.Revision = ComputeRevision(asset.Template);
            return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            asset.Error = ex.Message;
            return false;
        }
    }

    /// <summary>Re-adds an asset created by a command that was undone and redone.</summary>
    public void Register(PrefabAsset asset, bool save)
    {
        ArgumentNullException.ThrowIfNull(asset);
        if (save && HasRoot && !Save(asset))
            throw new IOException(asset.Error ?? "prefab source could not be saved");
        if (_prefabs.All(existing => existing.Id != asset.Id))
            _prefabs.Add(asset);
    }

    /// <summary>Marks a subtree as an instance of a prefab source.</summary>
    public static void Link(SceneNode instanceRoot, Guid prefabId)
    {
        AssignLocalIds(instanceRoot, "root");
        LinkInstance(instanceRoot, prefabId, isRoot: true);
    }

    public bool Delete(PrefabAsset asset)
    {
        ArgumentNullException.ThrowIfNull(asset);
        try
        {
            if (asset.FullPath.Length > 0 && File.Exists(asset.FullPath))
                File.Delete(asset.FullPath);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            asset.Error = ex.Message;
            return false;
        }

        _prefabs.Remove(asset);
        asset.MissingSource = true;
        return true;
    }

    public void MarkMissing(Guid id)
    {
        if (Find(id) is { } asset)
        {
            asset.MissingSource = true;
            asset.Error = "prefab source is missing";
        }
    }

    public static string? LocalIdOf(SceneNode node) => node.PrefabLocalId;

    public static SceneNode? FindTemplateNode(SceneNode templateRoot, string localId)
        => Traverse(templateRoot).FirstOrDefault(node =>
            string.Equals(node.PrefabLocalId, localId, StringComparison.Ordinal));

    private static PrefabAsset Load(string fullPath, string rootPath)
    {
        using var document = JsonDocument.Parse(File.ReadAllText(fullPath));
        var root = document.RootElement;
        if (root.ValueKind != JsonValueKind.Object
            || !root.TryGetProperty("format", out var format)
            || !format.TryGetInt32(out var version)
            || version != CurrentFormat)
        {
            throw new InvalidDataException("unsupported prefab format");
        }
        if (!root.TryGetProperty("id", out var idElement)
            || !Guid.TryParse(idElement.GetString(), out var id))
        {
            throw new InvalidDataException("prefab id is missing");
        }
        if (!root.TryGetProperty("name", out var nameElement)
            || nameElement.ValueKind != JsonValueKind.String
            || !root.TryGetProperty("template", out var templateElement)
            || templateElement.ValueKind != JsonValueKind.Object)
        {
            throw new InvalidDataException("prefab name/template is missing");
        }

        var template = EditorSceneSerializer.DeserializeNode(templateElement.GetRawText());
        if (string.IsNullOrWhiteSpace(template.PrefabLocalId))
            AssignLocalIds(template, "root");

        // Nested sources keep their path relative to the prefab root so a
        // subfolder cannot collapse onto a same-named root-level prefab.
        var relativePath = Path.GetRelativePath(rootPath, fullPath)
            .Replace('\\', '/');
        var asset = new PrefabAsset(
            id,
            nameElement.GetString()!,
            relativePath,
            template)
        {
            FullPath = fullPath,
            Revision = ComputeRevision(template),
        };
        return asset;
    }

    private string UniqueRelativePath(string name)
    {
        var slug = Slug(name);
        var candidate = slug + Extension;
        var suffix = 2;
        while (_prefabs.Any(prefab => string.Equals(
                   prefab.RelativePath, candidate, StringComparison.OrdinalIgnoreCase))
               || (HasRoot && File.Exists(Path.Combine(RootPath, candidate))))
        {
            candidate = $"{slug}-{suffix++}{Extension}";
        }

        return candidate;
    }

    private static string Slug(string name)
    {
        var builder = new StringBuilder(name.Length);
        foreach (var character in name.Trim().ToLowerInvariant())
        {
            if (char.IsLetterOrDigit(character))
                builder.Append(character);
            else if (builder.Length > 0 && builder[^1] != '-')
                builder.Append('-');
        }

        var slug = builder.ToString().Trim('-');
        return slug.Length == 0 ? "prefab" : slug;
    }

    private static void AssignLocalIds(SceneNode node, string localId)
    {
        node.PrefabLocalId = localId;
        for (var index = 0; index < node.Children.Count; index++)
            AssignLocalIds(node.Children[index], localId + "/" + index.ToString());
    }

    private static void LinkInstance(SceneNode node, Guid prefabId, bool isRoot)
    {
        node.PrefabSourceId = prefabId;
        node.IsPrefabRoot = isRoot;
        node.NativePrefab = null;
        node.PrefabNativeSyncState = null;
        node.ClearPrefabOverrides();
        foreach (var child in node.Children)
            LinkInstance(child, prefabId, isRoot: false);
    }

    private static void ClearOverrides(SceneNode node)
    {
        foreach (var item in Traverse(node))
            item.ClearPrefabOverrides();
    }

    private static void StripPrefabMetadata(SceneNode node)
    {
        foreach (var item in Traverse(node))
        {
            item.PrefabSourceId = null;
            item.PrefabLocalId = null;
            item.PrefabSourceRevision = null;
            item.PrefabSourceDigest = null;
            item.PrefabSourcePath = null;
            item.PrefabLegacySourceIdentity = false;
            item.PrefabNativeSyncState = null;
            item.NativePrefab = null;
            item.IsPrefabRoot = false;
            item.ClearPrefabOverrides();
        }
    }

    /// <summary>
    /// Turns a detached instance snapshot into a prefab template: prefab
    /// identity/overrides are stripped while template-local ids stay stable.
    /// Nodes created inside the instance after the last apply have no local id,
    /// so they receive one derived from their stable UiId.
    /// </summary>
    private static void PrepareTemplateFromInstance(SceneNode template)
    {
        foreach (var item in Traverse(template))
        {
            item.PrefabSourceId = null;
            item.PrefabSourceRevision = null;
            item.PrefabSourceDigest = null;
            item.PrefabSourcePath = null;
            item.PrefabLegacySourceIdentity = false;
            item.PrefabNativeSyncState = null;
            item.NativePrefab = null;
            item.IsPrefabRoot = false;
            item.ClearPrefabOverrides();
        }

        template.PrefabLocalId = string.IsNullOrWhiteSpace(template.PrefabLocalId)
            ? "root"
            : template.PrefabLocalId;
        EnsureLocalIds(template);
    }

    private static void EnsureLocalIds(SceneNode node)
    {
        foreach (var child in node.Children)
        {
            if (string.IsNullOrWhiteSpace(child.PrefabLocalId))
                child.PrefabLocalId = "added-" + child.Id.Value;
            EnsureLocalIds(child);
        }
    }

    private static void SetSourceRevision(SceneNode node, long revision)
    {
        foreach (var item in Traverse(node))
            item.PrefabSourceRevision = revision;
    }
    private static void CopyState(SceneNode from, SceneNode to)
    {
        to.Name = from.Name;
        to.ActiveSelf = from.ActiveSelf;
        to.SetComponents(from.Components);
        to.ClearProperties();
        foreach (var (key, value) in from.Properties)
            to.SetProperty(key, value);
        to.CopyNativeComponentsFrom(from.NativeComponents);
    }

    private static SceneNode CloneDetached(SceneNode source)
        => EditorSceneSerializer.DeserializeNode(
            EditorSceneSerializer.SerializeNode(source));

    private static IEnumerable<SceneNode> Traverse(SceneNode root)
    {
        yield return root;
        foreach (var descendant in root.Descendants())
            yield return descendant;
    }

    private static long ComputeRevision(SceneNode template)
    {
        var json = EditorSceneSerializer.SerializeNode(template);
        var hash = SHA256.HashData(Encoding.UTF8.GetBytes(json));
        // Native scene v2 stores sourceRevision as a signed non-negative int64.
        // Clear the sign bit so every SHA-256 prefix is a valid 63-bit revision.
        return BitConverter.ToInt64(hash, 0) & long.MaxValue;
    }
}

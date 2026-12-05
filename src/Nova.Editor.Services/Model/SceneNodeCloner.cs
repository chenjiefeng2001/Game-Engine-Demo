using Nova.UI;

namespace Nova.Editor.Services.Model;

/// <summary>
/// Deep subtree clone with fresh node ids. Used by duplicate and prefab
/// instantiation; prefab metadata and overrides are preserved so a duplicated
/// instance remains an instance.
/// </summary>
public static class SceneNodeCloner
{
    public static SceneNode CloneWithNewIds(SceneNode source)
    {
        ArgumentNullException.ThrowIfNull(source);

        var clone = new SceneNode(
            new UiId("entity.copy." + Guid.NewGuid().ToString("N")),
            source.Name,
            source.Type)
        {
            ActiveSelf = source.ActiveSelf,
            PrefabSourceId = source.PrefabSourceId,
            PrefabLocalId = source.PrefabLocalId,
            PrefabSourceRevision = source.PrefabSourceRevision,
            IsPrefabRoot = source.IsPrefabRoot,
            PrefabSourceDigest = source.PrefabSourceDigest,
            PrefabSourcePath = source.PrefabSourcePath,
            PrefabLegacySourceIdentity = source.PrefabLegacySourceIdentity,
            PrefabNativeSyncState = source.PrefabNativeSyncState,
            NativePrefab = source.NativePrefab,
        };

        foreach (var component in source.Components)
            clone.AttachComponent(component);
        foreach (var (key, value) in source.Properties)
            clone.SetProperty(key, value);
        clone.CopyNativeComponentsFrom(source.NativeComponents);
        clone.CopyPrefabOverridesFrom(source.PrefabOverrides);

        foreach (var child in source.Children)
            clone.AddChild(CloneWithNewIds(child));

        return clone;
    }
}

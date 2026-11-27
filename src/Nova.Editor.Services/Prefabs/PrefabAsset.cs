using Nova.Editor.Services.Model;

namespace Nova.Editor.Services.Prefabs;

/// <summary>
/// A managed prefab source. The template is a detached scene subtree; instance
/// nodes carry the prefab id plus a template-local id so overrides can be
/// resolved without a second prefab data model.
/// </summary>
public sealed class PrefabAsset
{
    internal PrefabAsset(Guid id, string name, string relativePath, SceneNode template)
    {
        Id = id;
        Name = name;
        RelativePath = relativePath;
        Template = template;
    }

    public Guid Id { get; }
    public string Name { get; internal set; }
    public string RelativePath { get; internal set; }
    public string FullPath { get; internal set; } = string.Empty;
    public SceneNode Template { get; internal set; }
    public long Revision { get; internal set; }
    public bool MissingSource { get; internal set; }
    public string? Error { get; internal set; }

    public string AutomationName => Name;
}

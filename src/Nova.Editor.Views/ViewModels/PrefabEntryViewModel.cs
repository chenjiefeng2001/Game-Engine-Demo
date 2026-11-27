using Nova.Editor.Services.Prefabs;

namespace Nova.Editor.Views.ViewModels;

/// <summary>One prefab source in the Hierarchy Prefab flyout.</summary>
public sealed class PrefabEntryViewModel
{
    public PrefabEntryViewModel(PrefabAsset asset)
    {
        Id = asset.Id;
        Name = asset.Name;
        RelativePath = asset.RelativePath;
        MissingSource = asset.MissingSource;
    }

    public Guid Id { get; }
    public string Name { get; }
    public string RelativePath { get; }
    public bool MissingSource { get; }
    public bool CanInstantiate => !MissingSource;
}

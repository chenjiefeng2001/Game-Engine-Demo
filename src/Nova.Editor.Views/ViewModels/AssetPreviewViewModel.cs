using Nova.Editor.Services.Assets;

namespace Nova.Editor.Views.ViewModels;

/// <summary>Inspector-style projection of one asset preview.</summary>
public sealed class AssetPreviewViewModel
{
    public AssetPreviewViewModel(AssetPreview preview)
    {
        Title = preview.Title;
        Kind = preview.Kind;
        Error = preview.Error ?? string.Empty;
        foreach (var line in preview.Lines)
            Lines.Add(line);
    }

    public string Title { get; }
    public string Kind { get; }
    public string Error { get; }
    public List<string> Lines { get; } = new();
    public bool HasError => Error.Length > 0;
    public bool HasLines => Lines.Count > 0;
}

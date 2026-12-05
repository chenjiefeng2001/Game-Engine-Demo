namespace Nova.UI.Core.Layout;

/// <summary>
/// Persisted navigation state for the Assets panel. Kept in UI.Core so the
/// layout serializer does not depend on the Views assembly.
/// </summary>
public sealed record AssetBrowserState
{
    public string SearchText { get; init; } = string.Empty;
    public string FolderPath { get; init; } = string.Empty;
    public double Zoom { get; init; } = 1d;
    public string SortMode { get; init; } = "Name";
}

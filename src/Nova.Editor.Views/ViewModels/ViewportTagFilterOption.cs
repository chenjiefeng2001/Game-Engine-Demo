namespace Nova.Editor.Views.ViewModels;

/// <summary>
/// One entry in the viewport tag-filter dropdown. <see cref="Tag"/> is null for
/// the "all tags" entry; the label is already localized so the ComboBox never
/// has to know about the catalog.
/// </summary>
public sealed record ViewportTagFilterOption(string Label, string? Tag)
{
    public override string ToString() => Label;
}

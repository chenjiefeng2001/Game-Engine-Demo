using Nova.Editor.Services.Model;
using Nova.UI;

namespace Nova.Editor.Views.ViewModels;

/// <summary>
/// Lightweight snapshot of the selected scene node for the shell chrome. The
/// outliner itself projects through <see cref="HierarchyPanelViewModel"/>; this
/// type intentionally does not build a child tree, so selecting a root of a
/// 10k-node scene stays O(1).
/// </summary>
public sealed class NodeViewModel
{
    public NodeViewModel(SceneNode node, bool expanded)
    {
        Node = node;
        Id = node.Id;
        Name = node.Name;
        Type = node.Type;
        IsExpanded = expanded;
        TypeGlyph = node.Type switch
        {
            "Camera" => "C",
            "Light" => "L",
            "Scene" => "S",
            _ => "E",
        };
    }

    public SceneNode Node { get; }
    public UiId Id { get; }
    public string Name { get; }
    public string Type { get; }
    public string TypeGlyph { get; }
    public bool IsExpanded { get; set; }
}

using System;
using System.Collections.Generic;
using System.Linq;

namespace AvaloniaEditor.Hierarchy;

public enum HierarchyNodeKind
{
    SceneRoot,
    Entity
}

public enum HierarchyChangeKind
{
    Added,
    Removed,
    Renamed,
    ParentChanged,
    ComponentsChanged,
    PrefabStateChanged
}

public readonly record struct HierarchyNodeIdentity(ulong EntityId)
{
    public bool IsSceneRoot => EntityId == 0;
}

public sealed record HierarchyNodePresentation(
    string ComponentSummary = "",
    string PrefabBadge = "",
    bool HasPrefabInstance = false);

public sealed record HierarchyEntitySnapshot(
    ulong EntityId,
    ulong ParentEntityId,
    string Name,
    HierarchyNodePresentation Presentation)
{
    public HierarchyNodeIdentity Identity => new(EntityId);
}

public sealed class HierarchyProjectionNode
{
    public required HierarchyNodeIdentity Identity { get; init; }
    public required ulong ParentEntityId { get; init; }
    public required string Name { get; init; }
    public required int Depth { get; init; }
    public required bool HasChildren { get; init; }
    public required bool IsExpanded { get; init; }
    public required HierarchyNodeKind Kind { get; init; }
    public required HierarchyNodePresentation Presentation { get; init; }
    public List<HierarchyProjectionNode> Children { get; } = new();
}

public sealed record HierarchyVisibleRow(
    HierarchyNodeIdentity Identity,
    ulong ParentEntityId,
    string Name,
    int Depth,
    bool HasChildren,
    bool IsExpanded,
    HierarchyNodeKind Kind,
    HierarchyNodePresentation Presentation);

public sealed class HierarchyProjection
{
    public required IReadOnlyList<HierarchyProjectionNode> Roots { get; init; }
    public required IReadOnlyList<HierarchyVisibleRow> VisibleRows { get; init; }
    public required bool HasFilter { get; init; }
    public required string FilterText { get; init; }
    public required IReadOnlySet<ulong> ContextEntityIds { get; init; }
}

public interface IHierarchySceneSource
{
    IReadOnlyList<ulong> RootEntityIds { get; }
    IReadOnlyList<ulong> ChildrenOf(ulong entityId);
    string NameOf(ulong entityId);
    HierarchyNodePresentation PresentationOf(ulong entityId);
}

public sealed record HierarchyProjectionOptions(
    bool IncludeSceneRoot = false,
    string SceneRootName = "Scene");

public static class HierarchyProjectionBuilder
{
    public static HierarchyProjection Build(
        IHierarchySceneSource source,
        IReadOnlySet<ulong> collapsedEntityIds,
        string filterText,
        HierarchyProjectionOptions? options = null)
    {
        ArgumentNullException.ThrowIfNull(source);
        ArgumentNullException.ThrowIfNull(collapsedEntityIds);
        options ??= new HierarchyProjectionOptions();

        var roots = new List<HierarchyProjectionNode>();
        var seen = new HashSet<ulong>();
        var context = new HashSet<ulong>();
        foreach (var rootId in source.RootEntityIds)
        {
            if (rootId == 0 || !seen.Add(rootId)) continue;
            var node = BuildNode(source, rootId, 0, 0, collapsedEntityIds,
                                 filterText, seen, context);
            if (node is not null) roots.Add(node);
        }

        var rows = new List<HierarchyVisibleRow>();
        if (options.IncludeSceneRoot)
        {
            rows.Add(new HierarchyVisibleRow(
                new HierarchyNodeIdentity(0), 0, options.SceneRootName, 0,
                roots.Count > 0, true, HierarchyNodeKind.SceneRoot,
                new HierarchyNodePresentation()));
        }
        foreach (var root in roots) AppendRows(root, rows);
        return new HierarchyProjection
        {
            Roots = roots,
            VisibleRows = rows,
            HasFilter = !string.IsNullOrWhiteSpace(filterText),
            FilterText = filterText,
            ContextEntityIds = context
        };
    }

    private static HierarchyProjectionNode? BuildNode(
        IHierarchySceneSource source,
        ulong entityId,
        ulong parentEntityId,
        int depth,
        IReadOnlySet<ulong> collapsedEntityIds,
        string filterText,
        HashSet<ulong> seen,
        HashSet<ulong> context)
    {
        var children = source.ChildrenOf(entityId);
        var presentation = source.PresentationOf(entityId);
        var name = source.NameOf(entityId);
        var childNodes = new List<HierarchyProjectionNode>();
        var anyChildMatch = false;
        foreach (var childId in children)
        {
            if (childId == 0 || !seen.Add(childId)) continue;
            var child = BuildNode(source, childId, entityId, depth + 1,
                                  collapsedEntityIds, filterText, seen, context);
            if (child is not null)
            {
                childNodes.Add(child);
                anyChildMatch = true;
            }
        }

        var selfMatch = string.IsNullOrWhiteSpace(filterText) ||
                        name.Contains(filterText, StringComparison.OrdinalIgnoreCase);
        var hasFilter = !string.IsNullOrWhiteSpace(filterText);
        if (hasFilter && !selfMatch && !anyChildMatch) return null;
        if (hasFilter && anyChildMatch) context.Add(entityId);

        var isExpanded = !collapsedEntityIds.Contains(entityId);
        if (hasFilter) isExpanded = true;
        var node = new HierarchyProjectionNode
        {
            Identity = new HierarchyNodeIdentity(entityId),
            ParentEntityId = parentEntityId,
            Name = name,
            Depth = depth,
            HasChildren = children.Count > 0,
            IsExpanded = isExpanded,
            Kind = HierarchyNodeKind.Entity,
            Presentation = presentation
        };
        node.Children.AddRange(childNodes);
        return node;
    }

    private static void AppendRows(HierarchyProjectionNode node,
                                   List<HierarchyVisibleRow> rows)
    {
        rows.Add(new HierarchyVisibleRow(
            node.Identity, node.ParentEntityId, node.Name, node.Depth,
            node.HasChildren, node.IsExpanded, node.Kind, node.Presentation));
        if (!node.IsExpanded) return;
        foreach (var child in node.Children) AppendRows(child, rows);
    }
}

public sealed record HierarchyChange(
    HierarchyChangeKind Kind,
    HierarchyNodeIdentity Identity,
    string? Name = null,
    ulong? ParentEntityId = null,
    HierarchyNodePresentation? Presentation = null);

public sealed class HierarchyProjectionState
{
    private readonly Dictionary<ulong, HierarchyEntitySnapshot> _entities = new();
    public HashSet<ulong> CollapsedEntityIds { get; } = new();
    public HierarchyNodeIdentity? SelectedIdentity { get; set; }
    public HierarchyNodeIdentity? ScrollAnchor { get; set; }

    public void Apply(IEnumerable<HierarchyChange> changes)
    {
        foreach (var change in changes)
        {
            if (change.Identity.IsSceneRoot) continue;
            var id = change.Identity.EntityId;
            switch (change.Kind)
            {
                case HierarchyChangeKind.Removed:
                    _entities.Remove(id);
                    CollapsedEntityIds.Remove(id);
                    break;
                case HierarchyChangeKind.Added:
                case HierarchyChangeKind.Renamed:
                case HierarchyChangeKind.ParentChanged:
                case HierarchyChangeKind.ComponentsChanged:
                case HierarchyChangeKind.PrefabStateChanged:
                {
                    var previous = _entities.TryGetValue(id, out var old) ? old : null;
                    _entities[id] = new HierarchyEntitySnapshot(
                        id,
                        change.ParentEntityId ?? previous?.ParentEntityId ?? 0,
                        change.Name ?? previous?.Name ?? "",
                        change.Presentation ?? previous?.Presentation ??
                            new HierarchyNodePresentation());
                    break;
                }
            }
        }
    }
}

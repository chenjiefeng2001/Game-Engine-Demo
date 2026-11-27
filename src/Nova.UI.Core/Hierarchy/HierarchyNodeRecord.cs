namespace Nova.UI.Core.Hierarchy;

/// <summary>
/// One stable hierarchy node as published into the UI state store. The id is the
/// scene node identity (<c>entity.player</c>), never a row index, so incremental
/// updates can address a node without rebuilding the tree.
/// </summary>
public sealed record HierarchyNodeRecord(
    string Id,
    string Name,
    string Type,
    string? ParentId,
    int Order,
    bool IsVisible = true,
    bool IsLocked = false);

/// <summary>
/// UiState addressing for hierarchy records: one id per node, one key per record.
/// The payload is the record itself (a reference), so changes carry no string
/// parsing cost on the hot path.
/// </summary>
public static class HierarchyUiKeys
{
    public const string NodeKey = "node";

    /// <summary>Bumped after a full publish; consumers drop ids older than it.</summary>
    public const string ResetKey = "hierarchy.reset";

    private const string NodePrefix = "hierarchy.node.";

    public static string UiIdFor(string entityId)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(entityId);
        return NodePrefix + entityId;
    }

    /// <summary>Editor-only visibility/lock flags live in the same projection store.</summary>
    public const string ValueKey = "value";

    public static string VisibilityUiId(string entityId) => "hierarchy.visible." + entityId;

    public static string LockUiId(string entityId) => "hierarchy.locked." + entityId;

    public static bool TryParseEntityId(string? uiId, out string entityId)
    {
        entityId = string.Empty;
        if (uiId is null || !uiId.StartsWith(NodePrefix, StringComparison.Ordinal))
            return false;

        entityId = uiId[NodePrefix.Length..];
        return entityId.Length > 0;
    }
}

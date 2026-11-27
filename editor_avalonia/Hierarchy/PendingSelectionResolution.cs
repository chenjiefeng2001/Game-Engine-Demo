using System;

namespace AvaloniaEditor.Hierarchy;

/// <summary>
/// F4-2: a resolved pending selection intent becomes a real selection through
/// the one authority. The badge and Inspector read the service afterwards; they
/// never infer a count from the pending id. A repeated application is a no-op
/// because <see cref="HierarchySelectionService.SelectSingle"/> raises Changed
/// only for a real mutation.
/// </summary>
public static class PendingSelectionResolution
{
    public static bool Apply(ulong sceneId, HierarchySelectionService selection)
    {
        ArgumentNullException.ThrowIfNull(selection);
        if (sceneId == 0)
            return false;

        selection.SelectSingle(sceneId);
        return selection.SelectedEntityIds.Count == 1
               && selection.PrimaryEntityId == sceneId;
    }
}

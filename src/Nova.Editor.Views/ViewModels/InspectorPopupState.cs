namespace Nova.Editor.Views.ViewModels;

/// <summary>
/// Single-owner popover state for the Inspector. Each popup records the entity
/// and component it was opened against, and opening one closes the other so the
/// menu and the Add Component list can never both act on stale targets.
/// </summary>
public sealed class InspectorPopupState
{
    public string? ComponentEntityId { get; private set; }

    public string? ComponentType { get; private set; }

    public string? AddComponentEntityId { get; private set; }

    public bool IsComponentOpen { get; private set; }

    public bool IsAddComponentOpen { get; private set; }

    public void OpenComponent(string? entityId, string componentType)
    {
        ComponentEntityId = entityId;
        ComponentType = componentType;
        IsComponentOpen = true;

        IsAddComponentOpen = false;
        AddComponentEntityId = null;
    }

    public void OpenAddComponent(string? entityId)
    {
        AddComponentEntityId = entityId;
        IsAddComponentOpen = true;

        IsComponentOpen = false;
        ComponentEntityId = null;
        ComponentType = null;
    }

    public void CloseComponent()
    {
        IsComponentOpen = false;
        ComponentEntityId = null;
        ComponentType = null;
    }

    public void CloseAddComponent()
    {
        IsAddComponentOpen = false;
        AddComponentEntityId = null;
    }

    /// <summary>The menu is valid only for the snapshot it opened against.</summary>
    public bool ShouldCloseComponent(
        string? selectedEntityId,
        bool hasInspectorLock,
        bool canEditScene,
        bool targetStillExists)
        => IsComponentOpen
           && (!string.Equals(ComponentEntityId, selectedEntityId, StringComparison.Ordinal)
               || hasInspectorLock
               || !canEditScene
               || !targetStillExists);

    /// <summary>The Add Component popover is scoped to the entity that opened it.</summary>
    public bool ShouldCloseAddComponent(
        string? selectedEntityId,
        bool hasInspectorLock,
        bool canEditScene)
        => IsAddComponentOpen
           && (!string.Equals(AddComponentEntityId, selectedEntityId, StringComparison.Ordinal)
               || hasInspectorLock
               || !canEditScene);
}

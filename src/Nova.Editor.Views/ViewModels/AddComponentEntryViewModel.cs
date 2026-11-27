using Nova.Editor.Services.Model;

namespace Nova.Editor.Views.ViewModels;

/// <summary>One Add Component menu entry, projected from the component registry.</summary>
public sealed class AddComponentEntryViewModel
{
    public AddComponentEntryViewModel(ComponentTypeDescriptor descriptor)
    {
        TypeId = descriptor.TypeId;
        DisplayName = descriptor.DisplayName;
        Category = descriptor.Category.ToString();
        IsEnabled = descriptor.IsAvailable;
        Reason = descriptor.UnavailableReason ?? string.Empty;
    }

    public string TypeId { get; }
    public string DisplayName { get; }
    public string Category { get; }
    public bool IsEnabled { get; }
    public string Reason { get; }
}

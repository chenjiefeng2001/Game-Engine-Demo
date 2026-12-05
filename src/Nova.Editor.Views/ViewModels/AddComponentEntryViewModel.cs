using Nova.Editor.Services.Model;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.ViewModels;

/// <summary>One Add Component menu entry, projected from the component registry.</summary>
public sealed class AddComponentEntryViewModel
{
    public AddComponentEntryViewModel(ComponentTypeDescriptor descriptor)
    {
        TypeId = descriptor.TypeId;
        DisplayName = descriptor.DisplayName;
        Category = descriptor.Category switch
        {
            ComponentCategory.Core => NovaStrings.Get("component.category.core"),
            ComponentCategory.Rendering => NovaStrings.Get("component.category.rendering"),
            ComponentCategory.Camera => NovaStrings.Get("component.category.camera"),
            ComponentCategory.Physics => NovaStrings.Get("component.category.physics"),
            ComponentCategory.Audio => NovaStrings.Get("component.category.audio"),
            ComponentCategory.Animation => NovaStrings.Get("component.category.animation"),
            ComponentCategory.Gameplay => NovaStrings.Get("component.category.gameplay"),
            ComponentCategory.Ui => NovaStrings.Get("component.category.ui"),
            _ => descriptor.Category.ToString(),
        };
        IsEnabled = descriptor.IsAvailable;
        Reason = descriptor.UnavailableReason ?? string.Empty;
    }

    public string TypeId { get; }
    public string DisplayName { get; }
    public string Category { get; }
    public bool IsEnabled { get; }
    public string Reason { get; }
}

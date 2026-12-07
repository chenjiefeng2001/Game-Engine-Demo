using Nova.Editor.Views.ViewModels;
using Nova.UI.Core.Viewport;
using System.Globalization;
using Avalonia.Data.Converters;

namespace Nova.Editor.Views.Docking;

/// <summary>
/// Projects the snap-mode enum items in the snap flyout through the same
/// localized display names the toolbar label uses, so the dropdown never
/// exposes raw enum identifiers.
/// </summary>
public sealed class SnapModeLabelConverter : IValueConverter
{
    public static SnapModeLabelConverter Instance { get; } = new();

    public object? Convert(object? value, Type targetType, object? parameter,
        CultureInfo culture)
    {
        if (value is not SceneViewportSnapMode mode)
            return null;
        return SceneViewportViewModel.SnapModeDisplayName(mode);
    }

    public object? ConvertBack(object? value, Type targetType, object? parameter,
        CultureInfo culture)
        => throw new NotSupportedException();
}

using Nova.Editor.Views.ViewModels;
using Nova.UI.Core.Viewport;
using System.Globalization;
using Avalonia.Data.Converters;

namespace Nova.Editor.Views.Docking;

/// <summary>
/// Projects viewport enum items in the chrome flyouts through the same
/// localized display names the toolbar labels use, so dropdowns never expose
/// raw identifiers such as "Bounds" or "Cursor".
/// </summary>
public sealed class ViewportEnumLabelConverter : IValueConverter
{
    public static ViewportEnumLabelConverter Instance { get; } = new();

    public object? Convert(object? value, Type targetType, object? parameter,
        CultureInfo culture)
        => value switch
        {
            SceneViewportSnapMode snap =>
                SceneViewportViewModel.SnapModeDisplayName(snap),
            SceneViewportPivotMode pivot =>
                SceneViewportViewModel.PivotModeDisplayName(pivot),
            SceneViewportMeasureMode measure =>
                SceneViewportViewModel.MeasureModeDisplayName(measure),
            int layout when parameter is string key && key == "layout" =>
                SceneViewportViewModel.ViewportLayoutDisplayName(layout),
            _ => null,
        };

    public object? ConvertBack(object? value, Type targetType, object? parameter,
        CultureInfo culture)
        => throw new NotSupportedException();
}

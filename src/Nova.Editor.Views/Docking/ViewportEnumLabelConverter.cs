using Nova.Editor.Views.ViewModels;
using Nova.UI.Core.Layout;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Viewport;
using System.Globalization;
using Avalonia.Data.Converters;

namespace Nova.Editor.Views.Docking;

/// <summary>
/// Projects viewport enum items in the chrome flyouts through the same
/// localized display names the toolbar labels use, so dropdowns never expose
/// raw identifiers such as "Bounds" or "Cursor". It also formats completed
/// ruler annotations for the measurement list.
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
            SceneViewportFalloff falloff =>
                SceneViewportViewModel.ProportionalFalloffDisplayName(falloff),
            ViewportMeasureSegment segment when parameter is string key
                && key == "measure-annotation" =>
                MeasureAnnotationLabel(segment),
            int layout when parameter is string key && key == "layout" =>
                SceneViewportViewModel.ViewportLayoutDisplayName(layout),
            _ => null,
        };

    private static string MeasureAnnotationLabel(ViewportMeasureSegment segment)
        => segment.IsAngle
            ? NovaStrings.Format("viewport.measure.annotation.angle",
                segment.AngleDegrees)
            : NovaStrings.Format("viewport.measure.annotation.distance",
                segment.Length);

    public object? ConvertBack(object? value, Type targetType, object? parameter,
        CultureInfo culture)
        => throw new NotSupportedException();
}

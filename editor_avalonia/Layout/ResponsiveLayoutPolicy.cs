using System;

namespace AvaloniaEditor.Layout;

public enum ResponsiveLayoutMode
{
    Compact,
    Standard,
    Wide
}

public readonly record struct ResponsiveMetrics(
    double HierarchyWidth,
    double InspectorWidth,
    double BottomHeight,
    bool ShowHierarchy,
    bool ShowInspector,
    bool ShowBottom,
    bool ShowSplitters);

public static class ResponsiveLayoutPolicy
{
    public const double MinimumWindowWidth = 900;
    public const double MinimumWindowHeight = 600;
    public const double MinimumHierarchyWidth = 190;
    public const double MaximumHierarchyWidth = 340;
    public const double MinimumInspectorWidth = 260;
    public const double MaximumInspectorWidth = 440;
    public const double MinimumViewportWidth = 420;
    public const double MinimumBottomHeight = 140;
    public const double MaximumBottomHeight = 360;

    public static ResponsiveLayoutMode Evaluate(double widthDip, double heightDip)
    {
        if (widthDip >= 1500 && heightDip >= 800)
            return ResponsiveLayoutMode.Wide;
        if (widthDip >= 1200 && heightDip >= 700)
            return ResponsiveLayoutMode.Standard;
        return ResponsiveLayoutMode.Compact;
    }

    public static ResponsiveMetrics Metrics(
        ResponsiveLayoutMode mode,
        double preferredHierarchy,
        double preferredInspector,
        double preferredBottom)
    {
        return mode switch
        {
            ResponsiveLayoutMode.Wide => new ResponsiveMetrics(
                Clamp(preferredHierarchy, 240, MinimumHierarchyWidth, MaximumHierarchyWidth),
                Clamp(preferredInspector, 320, MinimumInspectorWidth, MaximumInspectorWidth),
                Clamp(preferredBottom, 220, MinimumBottomHeight, MaximumBottomHeight),
                true, true, true, true),
            ResponsiveLayoutMode.Standard => new ResponsiveMetrics(
                Clamp(preferredHierarchy, 210, MinimumHierarchyWidth, 300),
                Clamp(preferredInspector, 280, MinimumInspectorWidth, 340),
                Clamp(preferredBottom, 190, MinimumBottomHeight, 300),
                true, true, true, true),
            _ => new ResponsiveMetrics(
                220, 220, 160, true, true, true, false)
        };
    }

    public static double Clamp(double value, double preferred, double min, double max)
        => value > 0 ? Math.Clamp(value, min, max) : Math.Clamp(preferred, min, max);
}

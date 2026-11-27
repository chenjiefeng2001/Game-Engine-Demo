using System;
using System.IO;
using System.Text.Json;

namespace AvaloniaEditor.Layout;

/// <summary>
/// 窗口布局的持久化形态（VP8-B 扩展了窗口位置）。
///
/// <c>X</c>/<c>Y</c> 是**可空**的：旧配置文件没有这两个字段，反序列化后为
/// <c>null</c> ⇒ 保持操作系统给的默认位置，而不是把窗口拽到 (0,0)。
/// </summary>
public sealed record LayoutState(
    double Width,
    double Height,
    bool Maximized,
    double HierarchyWidth,
    double InspectorWidth,
    double BottomHeight,
    string CompactPanel,
    double? X = null,
    double? Y = null)
{
    public static LayoutState Default =>
        new(1100, 720, false, 240, 280, 220, "Hierarchy");
}

public static class LayoutStateStore
{
    private static string StatePath
    {
        get
        {
            var overridePath = Environment.GetEnvironmentVariable("AVALONIA_LAYOUT_STATE_PATH");
            if (!string.IsNullOrWhiteSpace(overridePath))
            {
                var parent = Path.GetDirectoryName(overridePath);
                if (!string.IsNullOrEmpty(parent)) Directory.CreateDirectory(parent);
                return overridePath;
            }
            var dir = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                "AvaloniaEditor");
            Directory.CreateDirectory(dir);
            return Path.Combine(dir, "layout.json");
        }
    }

    public static LayoutState Load()
    {
        try
        {
            if (!File.Exists(StatePath)) return LayoutState.Default;
            var state = JsonSerializer.Deserialize<LayoutState>(File.ReadAllText(StatePath));
            if (state is null) return LayoutState.Default;
            var width = Clamp(state.Width, 900, 10000);
            var height = Clamp(state.Height, 600, 10000);
            var hierarchy = Clamp(state.HierarchyWidth, 190, 340);
            var inspector = Clamp(state.InspectorWidth, 260, 440);
            var bottom = Clamp(state.BottomHeight, 140, 360);
            var compact = state.CompactPanel is "Inspector" or "Assets" or "Console"
                ? state.CompactPanel
                : "Hierarchy";
            // 位置只有在**两个**坐标都有限时才可信；单个坐标缺失 = 没有可用位置。
            double? x = state.X is { } xv && double.IsFinite(xv) ? xv : null;
            double? y = state.Y is { } yv && double.IsFinite(yv) ? yv : null;
            if (x is null || y is null) { x = null; y = null; }
            return new LayoutState(width, height, state.Maximized,
                                   hierarchy, inspector, bottom, compact, x, y);
        }
        catch
        {
            return LayoutState.Default;
        }
    }

    public static void Save(LayoutState state)
    {
        try
        {
            File.WriteAllText(StatePath, JsonSerializer.Serialize(state));
        }
        catch
        {
        }
    }

    private static double Clamp(double value, double min, double max)
        => double.IsFinite(value) ? Math.Clamp(value, min, max) : min;
}

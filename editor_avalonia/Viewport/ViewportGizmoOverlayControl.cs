using System;
using System.Numerics;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using Avalonia.Media.Immutable;

namespace AvaloniaEditor.Viewport;

/// <summary>
/// Single drawing surface for all gizmo handles. Visibility comes from the
/// shared GizmoHandleLayout (projection + depth occlusion), so pixels and hit
/// testing cannot disagree on which handle is present.
/// </summary>
public sealed class ViewportGizmoOverlayControl : Control
{
    private static readonly ImmutableSolidColorBrush XBrush =
        new(Color.FromRgb(0xE5, 0x48, 0x4D));
    private static readonly ImmutableSolidColorBrush YBrush =
        new(Color.FromRgb(0x3D, 0xD6, 0x8C));
    private static readonly ImmutableSolidColorBrush ZBrush =
        new(Color.FromRgb(0x4C, 0x8D, 0xFF));
    private static readonly ImmutableSolidColorBrush CenterBrush =
        new(Color.FromArgb(0xEE, 0xF2, 0xF2, 0xF2));
    private static readonly ImmutableSolidColorBrush LabelBackground =
        new(Color.FromArgb(0xB8, 0x16, 0x1A, 0x20));
    private static readonly ImmutableSolidColorBrush PlaneFill =
        new(Color.FromArgb(0x30, 0xF2, 0xF2, 0xF2));
    private static readonly ImmutablePen XPen = new(XBrush, 3);
    private static readonly ImmutablePen YPen = new(YBrush, 3);
    private static readonly ImmutablePen ZPen = new(ZBrush, 3);
    private static readonly ImmutablePen PlanePen = new(
        new ImmutableSolidColorBrush(Color.FromArgb(0xB0, 0xF2, 0xF2, 0xF2)), 1);
    private static readonly ImmutablePen[] AxisPens = { XPen, YPen, ZPen };
    private static readonly ImmutableSolidColorBrush[] AxisBrushes =
        { XBrush, YBrush, ZBrush };

    private GizmoHandleLayout? _layout;
    private ViewportTool _tool = ViewportTool.Select;

    public void SetLayout(GizmoHandleLayout? layout, ViewportTool tool)
    {
        _layout = layout;
        _tool = tool;
        IsVisible = layout is not null && layout.AnyHandleVisible(tool);
        InvalidateVisual();
    }

    public void Clear()
    {
        _layout = null;
        IsVisible = false;
        InvalidateVisual();
    }

    public override void Render(DrawingContext context)
    {
        base.Render(context);
        var layout = _layout;
        if (layout is null || _tool == ViewportTool.Select) return;

        if (_tool == ViewportTool.Rotate)
        {
            DrawRings(context, layout);
        }
        else
        {
            DrawPlanes(context, layout);
            DrawAxes(context, layout);
        }
        DrawLabels(context, layout);
        DrawCenter(context, layout);
    }

    private void DrawAxes(DrawingContext context, GizmoHandleLayout layout)
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            if (!layout.Axes.IsVisible((GizmoAxis)axis)) continue;
            var points = layout.AxisSamplePoints[axis];
            for (int i = 0; i < points.Length - 1; ++i)
            {
                if (!layout.IsAxisSampleVisible(axis, i) &&
                    !layout.IsAxisSampleVisible(axis, i + 1)) continue;
                context.DrawLine(AxisPens[axis], ToPoint(points[i]),
                                 ToPoint(points[i + 1]));
            }
            if (layout.IsAxisSampleVisible(axis, points.Length - 1))
                DrawArrow(context, layout.Arrowheads[axis], axis);
        }
    }

    private void DrawArrow(DrawingContext context, Vector2[] arrow, int axis)
    {
        if (arrow.Length != 3) return;
        var geometry = new StreamGeometry();
        using (var ctx = geometry.Open())
        {
            ctx.BeginFigure(ToPoint(arrow[0]), true);
            ctx.LineTo(ToPoint(arrow[1]));
            ctx.LineTo(ToPoint(arrow[2]));
            ctx.EndFigure(true);
        }
        context.DrawGeometry(AxisBrushes[axis], null, geometry);
    }

    private void DrawRings(DrawingContext context, GizmoHandleLayout layout)
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            var points = layout.RingSamplePoints[axis];
            if (points.Length < 2) continue;
            for (int i = 0; i < points.Length; ++i)
            {
                int next = (i + 1) % points.Length;
                if (!layout.IsRingSampleVisible(axis, i) &&
                    !layout.IsRingSampleVisible(axis, next)) continue;
                context.DrawLine(AxisPens[axis], ToPoint(points[i]),
                                 ToPoint(points[next]));
            }
        }
    }

    private void DrawPlanes(DrawingContext context, GizmoHandleLayout layout)
    {
        for (int plane = 0; plane < 3; ++plane)
        {
            var quad = layout.PlaneQuads[plane];
            if (quad.Length != 4) continue;
            bool anyVisible = false;
            for (int i = 0; i < 5; ++i)
                if (layout.IsPlaneSampleVisible(plane, i)) anyVisible = true;
            if (!anyVisible) continue;
            var geometry = new StreamGeometry();
            using (var ctx = geometry.Open())
            {
                ctx.BeginFigure(ToPoint(quad[0]), true);
                for (int i = 1; i < quad.Length; ++i)
                    ctx.LineTo(ToPoint(quad[i]));
                ctx.EndFigure(true);
            }
            context.DrawGeometry(PlaneFill, PlanePen, geometry);
        }
    }

    private void DrawLabels(DrawingContext context, GizmoHandleLayout layout)
    {
        string[] names = { "X", "Y", "Z" };
        for (int axis = 0; axis < 3; ++axis)
        {
            var points = layout.AxisSamplePoints[axis];
            if (points.Length == 0 ||
                !layout.IsAxisSampleVisible(axis, points.Length - 1))
                continue;
            var text = new FormattedText(
                names[axis],
                System.Globalization.CultureInfo.InvariantCulture,
                FlowDirection.LeftToRight,
                new Typeface("Segoe UI"),
                12,
                AxisBrushes[axis]);
            var origin = layout.Labels[axis];
            var rect = new Rect(origin.X - 6, origin.Y - 8, 14, 16);
            context.DrawRectangle(LabelBackground, null, rect, 3, 3);
            context.DrawText(text,
                new Point(origin.X - text.Width * 0.5f,
                          origin.Y - text.Height * 0.5f));
        }
    }

    private static void DrawCenter(DrawingContext context,
                                   GizmoHandleLayout layout)
    {
        if (!layout.IsCenterVisible) return;
        var center = ToPoint(layout.Center);
        context.DrawEllipse(CenterBrush, null, center,
                            GizmoHandleLayout.CenterRadiusPixels,
                            GizmoHandleLayout.CenterRadiusPixels);
    }

    private static Point ToPoint(Vector2 value) => new(value.X, value.Y);
}

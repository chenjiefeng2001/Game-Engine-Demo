using System.Globalization;
using System.Numerics;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Media;
using Nova.UI.Core.Viewport;

namespace Nova.UI.Avalonia.Viewport;

/// <summary>Raised when a visible cube face is clicked.</summary>
public sealed class ViewCubeFaceEventArgs(int axis, bool negative) : EventArgs
{
    /// <summary>0 = X, 1 = Y, 2 = Z.</summary>
    public int Axis { get; } = axis;

    /// <summary>True for the opposite side of the axis (Ctrl+NumPad convention).</summary>
    public bool Negative { get; } = negative;
}

/// <summary>
/// Orientation view cube. It draws the faces currently looking at the camera,
/// labels them with their world direction, and maps a face click back to the
/// same standard-view request as the axis tripod. Dragging the cube orbits the
/// camera through the shared <see cref="AxisTripodOrbitEventArgs"/> channel,
/// so both navigation widgets stay in lockstep.
/// </summary>
public sealed class ViewCube : Control
{
    public static readonly StyledProperty<double> CameraYawProperty =
        AvaloniaProperty.Register<ViewCube, double>(nameof(CameraYaw));

    public static readonly StyledProperty<double> CameraPitchProperty =
        AvaloniaProperty.Register<ViewCube, double>(nameof(CameraPitch));

    private static readonly Color XColor = Color.Parse("#E05B5B");
    private static readonly Color YColor = Color.Parse("#55B978");
    private static readonly Color ZColor = Color.Parse("#5B8DEF");

    private readonly List<(ViewCubeFace Face, Point[] Polygon, Point Center)> _faces = [];
    private bool _dragging;
    private bool _didOrbit;
    private int _pressFace = -1;
    private Point _pressPoint;
    private Point _lastPoint;

    static ViewCube()
    {
        AffectsRender<ViewCube>(CameraYawProperty, CameraPitchProperty);
    }

    public ViewCube()
    {
        Width = 64;
        Height = 64;
        Focusable = true;
    }

    public double CameraYaw
    {
        get => GetValue(CameraYawProperty);
        set => SetValue(CameraYawProperty, value);
    }

    public double CameraPitch
    {
        get => GetValue(CameraPitchProperty);
        set => SetValue(CameraPitchProperty, value);
    }

    public event EventHandler<ViewCubeFaceEventArgs>? FaceClicked;

    public event EventHandler<AxisTripodOrbitEventArgs>? OrbitDragged;

    public override void Render(DrawingContext context)
    {
        base.Render(context);

        _faces.Clear();
        if (Bounds.Width <= 0d || Bounds.Height <= 0d)
            return;

        var right = ViewCubeMath.Right(CameraYaw, CameraPitch);
        var up = ViewCubeMath.Up(CameraYaw, CameraPitch);
        var forward = ViewCubeMath.Forward(CameraYaw, CameraPitch);
        var visible = ViewCubeMath.VisibleFaces(CameraYaw, CameraPitch);
        if (visible.Length == 0)
            return;

        // Fit the projected cube into the control with a small margin. A unit
        // cube projects to at most sqrt(3), but measuring the actual corners
        // avoids a hard-coded scale and keeps every orientation centered.
        var unitCorners = visible
            .SelectMany(face => face.Corners)
            .Select(corner => ViewCubeMath.Project(corner, right, up))
            .ToArray();
        var minX = unitCorners.Min(point => point.X);
        var maxX = unitCorners.Max(point => point.X);
        var minY = unitCorners.Min(point => point.Y);
        var maxY = unitCorners.Max(point => point.Y);
        var extent = Math.Max(maxX - minX, maxY - minY);
        if (extent < 1e-6f)
            return;
        var scale = Math.Min(Bounds.Width, Bounds.Height) * 0.86 / extent;
        var center = new Point(Bounds.Width * 0.5, Bounds.Height * 0.5);

        var edgeColor = ThemeColor(
            "Nova.Brush.color.border.strong", Color.FromArgb(255, 105, 117, 138));
        var edgePen = new Pen(new SolidColorBrush(edgeColor, 0.85), 1);

        foreach (var face in visible)
        {
            var depth = Vector3.Dot(face.Normal, forward);
            var axisColor = face.Axis switch
            {
                0 => XColor,
                1 => YColor,
                _ => ZColor,
            };
            // Nearest face is the most negative dot product.
            var proximity = Math.Clamp((-depth), 0f, 1f);
            var alpha = (byte)(70 + 120 * proximity);
            var fill = new SolidColorBrush(Color.FromArgb(alpha,
                axisColor.R, axisColor.G, axisColor.B));

            var polygon = face.Corners
                .Select(corner => ViewCubeMath.Project(corner, right, up))
                .Select(point => new Point(
                    center.X + point.X * scale,
                    center.Y + point.Y * scale))
                .ToArray();
            var geometry = BuildGeometry(polygon);
            context.DrawGeometry(fill, edgePen, geometry);

            var sign = AxisSign(face.Normal, face.Axis);
            var labelText = new FormattedText(
                sign,
                CultureInfo.InvariantCulture,
                FlowDirection.LeftToRight,
                new Typeface("Segoe UI", FontStyle.Normal, FontWeight.SemiBold),
                9,
                new SolidColorBrush(Color.FromArgb(235, 245, 248, 255)));
            var labelCenter = polygon
                .Aggregate(new Point(0, 0), (sum, point) =>
                    new Point(sum.X + point.X, sum.Y + point.Y));
            var faceCenter = new Point(
                labelCenter.X / polygon.Length, labelCenter.Y / polygon.Length);
            context.DrawText(labelText, new Point(
                faceCenter.X - labelText.Width * 0.5,
                faceCenter.Y - labelText.Height * 0.5));

            _faces.Add((face, polygon, faceCenter));
        }
    }

    private static string AxisSign(Vector3 normal, int axis)
    {
        var value = axis switch
        {
            0 => normal.X,
            1 => normal.Y,
            _ => normal.Z,
        };
        var glyph = axis switch { 0 => "X", 1 => "Y", _ => "Z" };
        return value < 0f ? "-" + glyph : "+" + glyph;
    }

    private static StreamGeometry BuildGeometry(IReadOnlyList<Point> polygon)
    {
        var geometry = new StreamGeometry();
        using (var stream = geometry.Open())
        {
            stream.BeginFigure(polygon[0], isFilled: true);
            for (var index = 1; index < polygon.Count; index++)
                stream.LineTo(polygon[index]);
            stream.EndFigure(isClosed: true);
        }

        return geometry;
    }

    private static Color ThemeColor(string key, Color fallback)
    {
        if (Application.Current is { } app &&
            app.TryFindResource(key, out var value) &&
            value is ISolidColorBrush brush)
        {
            return brush.Color;
        }

        return fallback;
    }

    protected override void OnPointerPressed(PointerPressedEventArgs e)
    {
        base.OnPointerPressed(e);
        if (!IsEnabled || !e.GetCurrentPoint(this).Properties.IsLeftButtonPressed)
            return;

        var point = e.GetPosition(this);
        _dragging = true;
        _didOrbit = false;
        _pressFace = FindFaceAt(point);
        _pressPoint = point;
        _lastPoint = point;
        e.Pointer.Capture(this);
        e.Handled = true;
    }

    protected override void OnPointerMoved(PointerEventArgs e)
    {
        base.OnPointerMoved(e);
        if (!_dragging)
            return;

        var point = e.GetPosition(this);
        if (!e.GetCurrentPoint(this).Properties.IsLeftButtonPressed)
        {
            e.Pointer.Capture(null);
            EndDrag(commitClick: false);
            return;
        }

        if (Distance(point, _pressPoint) > 3d)
            _didOrbit = true;

        if (_didOrbit)
        {
            var delta = point - _lastPoint;
            if (delta.X != 0d || delta.Y != 0d)
            {
                OrbitDragged?.Invoke(this, new AxisTripodOrbitEventArgs(
                    delta.X, delta.Y, e.KeyModifiers.HasFlag(KeyModifiers.Shift)));
            }
        }

        _lastPoint = point;
        e.Handled = true;
    }

    protected override void OnPointerReleased(PointerReleasedEventArgs e)
    {
        base.OnPointerReleased(e);
        EndDrag(commitClick: true);
    }

    protected override void OnPointerCaptureLost(PointerCaptureLostEventArgs e)
    {
        base.OnPointerCaptureLost(e);
        EndDrag(commitClick: false);
    }

    private void EndDrag(bool commitClick)
    {
        if (!_dragging)
            return;

        var face = _pressFace;
        var wasClick = !_didOrbit;
        _dragging = false;
        _didOrbit = false;
        _pressFace = -1;
        if (commitClick && wasClick && face >= 0 && face < _faces.Count)
        {
            var target = _faces[face].Face;
            FaceClicked?.Invoke(this, new ViewCubeFaceEventArgs(
                target.Axis, target.Negative));
        }
    }

    private int FindFaceAt(Point point)
    {
        var screenPoint = new Vector2((float)point.X, (float)point.Y);
        // The list is drawn far-to-near; hit-test nearest first.
        for (var index = _faces.Count - 1; index >= 0; index--)
        {
            var polygon = _faces[index].Polygon
                .Select(value => new Vector2((float)value.X, (float)value.Y))
                .ToArray();
            if (ViewCubeMath.ContainsPoint(polygon, screenPoint))
                return index;
        }

        return -1;
    }

    private static double Distance(Point a, Point b)
    {
        var dx = a.X - b.X;
        var dy = a.Y - b.Y;
        return Math.Sqrt(dx * dx + dy * dy);
    }
}

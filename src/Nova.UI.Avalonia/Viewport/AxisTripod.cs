using System.Globalization;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Media;

namespace Nova.UI.Avalonia.Viewport;

/// <summary>Raised when the user clicks one of the tripod's world axes.</summary>
public sealed class AxisTripodEventArgs(int axis) : EventArgs
{
    /// <summary>0 = X, 1 = Y, 2 = Z.</summary>
    public int Axis { get; } = axis;
}

/// <summary>
/// Raised while the user drags the tripod body. Deltas are raw pointer
/// movement in DIPs; the view converts them with
/// <c>ViewportOrbitDrag.Resolve</c> so the tripod shares the native
/// Alt+LMB orbit sensitivity.
/// </summary>
public sealed class AxisTripodOrbitEventArgs(double deltaX, double deltaY, bool roll = false) : EventArgs
{
    public double DeltaX { get; } = deltaX;

    public double DeltaY { get; } = deltaY;

    /// <summary>Shift+drag rolls the camera instead of orbiting it.</summary>
    public bool Roll { get; } = roll;
}

/// <summary>
/// Compact 3D orientation widget. It projects the three world axes through the
/// current yaw/pitch snapshot and draws them as colored lines with solid tips.
/// Clicking a tip requests the matching orthographic view. The control is
/// deliberately platform-light: it uses only DrawingContext and a fixed 14x14
/// vector vocabulary, so it works in the same visual tree as the chrome.
/// </summary>
public sealed class AxisTripod : Control
{
    public static readonly StyledProperty<double> CameraYawProperty =
        AvaloniaProperty.Register<AxisTripod, double>(nameof(CameraYaw));

    public static readonly StyledProperty<double> CameraPitchProperty =
        AvaloniaProperty.Register<AxisTripod, double>(nameof(CameraPitch));

    private static readonly Color XColor = Color.Parse("#E05B5B");
    private static readonly Color YColor = Color.Parse("#55B978");
    private static readonly Color ZColor = Color.Parse("#5B8DEF");
    private static readonly Color RingColor = Color.Parse("#69758A");

    private readonly List<(int Axis, Point Tip)> _tips = [];
    private bool _dragging;
    private bool _didOrbit;
    private int _pressAxis = -1;
    private Point _pressPoint;
    private Point _lastPoint;

    static AxisTripod()
    {
        AffectsRender<AxisTripod>(CameraYawProperty, CameraPitchProperty);
    }

    public AxisTripod()
    {
        Width = 60;
        Height = 60;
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

    public event EventHandler<AxisTripodEventArgs>? AxisClicked;

    public event EventHandler<AxisTripodOrbitEventArgs>? OrbitDragged;

    public override void Render(DrawingContext context)
    {
        base.Render(context);

        var width = Bounds.Width > 0d ? Bounds.Width : 60d;
        var height = Bounds.Height > 0d ? Bounds.Height : 60d;
        var center = new Point(width * 0.5, height * 0.5);
        var radius = Math.Min(width, height) * 0.30;
        var opacity = IsEnabled ? 1d : 0.38d;

        var surface = ThemeColor("Nova.Brush.color.bg.elevated", Color.FromArgb(255, 18, 24, 34));
        var ringColor = ThemeColor("Nova.Brush.color.border.strong", RingColor);
        var disk = new SolidColorBrush(Color.FromArgb(42, surface.R, surface.G, surface.B));
        var ring = new Pen(new SolidColorBrush(ringColor, 0.55 * opacity), 1);
        context.DrawEllipse(disk, ring, center, radius + 6, radius + 6);

        var yaw = CameraYaw * Math.PI / 180d;
        var pitch = Math.Clamp(CameraPitch, -89.5, 89.5) * Math.PI / 180d;
        var forward = new Vector3(
            Math.Cos(pitch) * Math.Cos(yaw),
            Math.Sin(pitch),
            Math.Cos(pitch) * Math.Sin(yaw));
        // Screen right is cross(forward, worldUp), matching the native camera
        // and the view-cube maths. The previous cross(worldUp, forward) order
        // mirrored every axis horizontally.
        var right = Vector3.Cross(forward, Vector3.Up);
        if (right.LengthSquared < 1e-6)
            right = Vector3.Right;
        right = Vector3.Normalize(right);
        var up = Vector3.Normalize(Vector3.Cross(right, forward));

        var axes = new (int Axis, Vector3 Direction, Color Color, string Label)[]
        {
            (0, Vector3.Right, XColor, "X"),
            (1, Vector3.Up, YColor, "Y"),
            (2, Vector3.Forward, ZColor, "Z"),
        };

        var projected = axes
            .Select(axis => new
            {
                axis.Axis,
                axis.Color,
                axis.Label,
                Screen = new Vector(
                    Vector3.Dot(axis.Direction, right),
                    -Vector3.Dot(axis.Direction, up)),
                Depth = Vector3.Dot(axis.Direction, forward),
            })
            .OrderBy(axis => axis.Depth)
            .ToArray();

        _tips.Clear();
        foreach (var axis in projected)
        {
            var end = new Point(
                center.X + axis.Screen.X * radius,
                center.Y + axis.Screen.Y * radius);
            var color = Color.FromArgb((byte)(255 * opacity), axis.Color.R, axis.Color.G, axis.Color.B);
            var brush = new SolidColorBrush(color);
            var pen = new Pen(brush, 2.1, lineCap: PenLineCap.Round);

            context.DrawLine(pen, center, end);
            context.DrawEllipse(brush,
                new Pen(new SolidColorBrush(ThemeColor("Nova.Brush.color.bg.canvas",
                    Color.FromArgb(255, 10, 12, 16)), 0.85), 1), end, 4.2, 4.2);

            var label = new FormattedText(
                axis.Label,
                CultureInfo.InvariantCulture,
                FlowDirection.LeftToRight,
                new Typeface("Segoe UI", FontStyle.Normal, FontWeight.SemiBold),
                9,
                brush);
            context.DrawText(label, new Point(end.X + 5.5, end.Y - 6.5));
            _tips.Add((axis.Axis, end));
        }

        var coreColor = ThemeColor("Nova.Brush.color.bg.panel", Color.FromArgb(255, 28, 34, 46));
        var core = new SolidColorBrush(Color.FromArgb((byte)(220 * opacity),
            coreColor.R, coreColor.G, coreColor.B));
        context.DrawEllipse(core,
            new Pen(new SolidColorBrush(ringColor, 0.8 * opacity), 1), center, 3, 3);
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
        _pressAxis = FindAxisAt(point);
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

        // A short movement is still a click on the axis tip. Only once the
        // pointer clearly moved does the tripod switch to orbit, so a slightly
        // shaky click never spins the camera.
        if (Distance(point, _pressPoint) > 3d)
            _didOrbit = true;

        if (_didOrbit)
        {
            var delta = point - _lastPoint;
            if (delta.X != 0d || delta.Y != 0d)
            {
                var roll = e.KeyModifiers.HasFlag(KeyModifiers.Shift);
                OrbitDragged?.Invoke(this,
                    new AxisTripodOrbitEventArgs(delta.X, delta.Y, roll));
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

        var axis = _pressAxis;
        var wasClick = !_didOrbit;
        _dragging = false;
        _didOrbit = false;
        _pressAxis = -1;
        if (commitClick && wasClick && axis >= 0)
            AxisClicked?.Invoke(this, new AxisTripodEventArgs(axis));
    }

    private int FindAxisAt(Point point)
    {
        var bestAxis = -1;
        var bestDistance = 14d;
        foreach (var (axis, tip) in _tips)
        {
            var distance = Distance(point, tip);
            if (distance < bestDistance)
            {
                bestDistance = distance;
                bestAxis = axis;
            }
        }

        if (bestAxis < 0 && Distance(point, new Point(Bounds.Width * 0.5, Bounds.Height * 0.5)) < 9d)
        {
            // An axis pointing almost straight at the camera collapses onto the
            // center; pick the most forward one instead of making it unreachable.
            var yaw = CameraYaw * Math.PI / 180d;
            var pitch = Math.Clamp(CameraPitch, -89.5, 89.5) * Math.PI / 180d;
            var forward = new Vector3(
                Math.Cos(pitch) * Math.Cos(yaw),
                Math.Sin(pitch),
                Math.Cos(pitch) * Math.Sin(yaw));
            var candidates = new[]
            {
                (0, Vector3.Right),
                (1, Vector3.Up),
                (2, Vector3.Forward),
            };
            bestAxis = candidates
                .OrderByDescending(candidate => Math.Abs(Vector3.Dot(candidate.Item2, forward)))
                .First().Item1;
        }

        return bestAxis;
    }

    private static double Distance(Point a, Point b)
    {
        var dx = a.X - b.X;
        var dy = a.Y - b.Y;
        return Math.Sqrt(dx * dx + dy * dy);
    }

    private readonly record struct Vector3(double X, double Y, double Z)
    {
        public static Vector3 Right { get; } = new(1, 0, 0);
        public static Vector3 Up { get; } = new(0, 1, 0);
        public static Vector3 Forward { get; } = new(0, 0, 1);

        public double LengthSquared => X * X + Y * Y + Z * Z;

        public static Vector3 Cross(Vector3 a, Vector3 b)
            => new(a.Y * b.Z - a.Z * b.Y,
                   a.Z * b.X - a.X * b.Z,
                   a.X * b.Y - a.Y * b.X);

        public static double Dot(Vector3 a, Vector3 b)
            => a.X * b.X + a.Y * b.Y + a.Z * b.Z;

        public static Vector3 Normalize(Vector3 value)
        {
            var length = Math.Sqrt(value.LengthSquared);
            return length > 1e-9 ? new(value.X / length, value.Y / length, value.Z / length) : Right;
        }
    }
}

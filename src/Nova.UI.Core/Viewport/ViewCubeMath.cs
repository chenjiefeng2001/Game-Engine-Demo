using System.Numerics;

namespace Nova.UI.Core.Viewport;

/// <summary>
/// One clickable face of the orientation cube. <see cref="Normal"/> is the
/// outward face normal in world space; <see cref="Corners"/> are the four
/// world-space corners in convex order.
/// </summary>
public readonly record struct ViewCubeFace(
    int Axis,
    bool Negative,
    Vector3 Normal,
    Vector3[] Corners);

/// <summary>
/// Framework-neutral orientation-cube maths shared by the managed view cube
/// control. It mirrors the axis tripod basis (yaw around world up, pitch about
/// the camera right axis) and maps a face normal back to the same
/// <c>SetCameraAxis(axis, negative)</c> call the tripod uses, so clicking a
/// cube face and clicking an axis tip request an identical view.
/// </summary>
public static class ViewCubeMath
{
    public static Vector3 Forward(double yawDegrees, double pitchDegrees)
    {
        var yaw = yawDegrees * Math.PI / 180d;
        var pitch = pitchDegrees * Math.PI / 180d;
        var cosPitch = Math.Cos(pitch);
        return new Vector3(
            (float)(cosPitch * Math.Cos(yaw)),
            (float)Math.Sin(pitch),
            (float)(cosPitch * Math.Sin(yaw)));
    }

    public static Vector3 Right(double yawDegrees, double pitchDegrees)
    {
        // Match the native renderer: screen right is cross(forward, worldUp),
        // so looking along +Z puts world +X on the left, as it must.
        var right = Vector3.Cross(Forward(yawDegrees, pitchDegrees), Vector3.UnitY);
        return right.LengthSquared() > 1e-12f
            ? Vector3.Normalize(right)
            : Vector3.UnitZ;
    }

    public static Vector3 Up(double yawDegrees, double pitchDegrees)
    {
        var forward = Forward(yawDegrees, pitchDegrees);
        var up = Vector3.Cross(Right(yawDegrees, pitchDegrees), forward);
        return up.LengthSquared() > 1e-12f
            ? Vector3.Normalize(up)
            : Vector3.UnitY;
    }

    /// <summary>The six faces in a stable order: -X, +X, -Y, +Y, -Z, +Z.</summary>
    public static IReadOnlyList<ViewCubeFace> Faces { get; } = BuildFaces();

    /// <summary>
    /// Maps a face normal to the standard-view request that looks straight at
    /// that face. This is the inverse of <see cref="Forward"/> for the six
    /// principal directions:<para/>
    /// -X -> axis 0 positive (forward +X); +X -> axis 0 opposite;<para/>
    /// +Y -> axis 1 positive (top view); -Y -> axis 1 opposite;<para/>
    /// -Z -> axis 2 positive; +Z -> axis 2 opposite.
    /// </summary>
    public static (int Axis, bool Negative) ClassifyFace(Vector3 normal)
    {
        if (normal.X < -0.5f) return (0, false);
        if (normal.X > 0.5f) return (0, true);
        if (normal.Y > 0.5f) return (1, false);
        if (normal.Y < -0.5f) return (1, true);
        if (normal.Z < -0.5f) return (2, false);
        return (2, true);
    }

    /// <summary>
    /// Faces currently facing the camera (outward normal opposes the view
    /// direction), ordered far to near so the painter's algorithm draws the
    /// nearest face last.
    /// </summary>
    public static ViewCubeFace[] VisibleFaces(double yawDegrees, double pitchDegrees)
    {
        var forward = Forward(yawDegrees, pitchDegrees);
        return Faces
            .Where(face => Vector3.Dot(face.Normal, forward) < -1e-4f)
            .OrderByDescending(face => Vector3.Dot(face.Normal, forward))
            .ToArray();
    }

    /// <summary>The face nearest the camera for a given orientation.</summary>
    public static ViewCubeFace FrontFace(double yawDegrees, double pitchDegrees)
    {
        var forward = Forward(yawDegrees, pitchDegrees);
        var nearest = Faces[0];
        var best = float.MaxValue;
        foreach (var face in Faces)
        {
            var depth = Vector3.Dot(face.Normal, forward);
            if (depth < best)
            {
                best = depth;
                nearest = face;
            }
        }

        return nearest;
    }

    /// <summary>
    /// Projects a world point into the cube's screen plane. Screen Y is flipped
    /// so the control's +Y points down, matching Avalonia coordinates.
    /// </summary>
    public static Vector2 Project(Vector3 point, Vector3 right, Vector3 up)
        => new(Vector3.Dot(point, right), -Vector3.Dot(point, up));

    /// <summary>Convex/oriented polygon containment using the ray-cast rule.</summary>
    public static bool ContainsPoint(IReadOnlyList<Vector2> polygon, Vector2 point)
    {
        var inside = false;
        for (var index = 0; index < polygon.Count; index++)
        {
            var previous = polygon[index == 0 ? polygon.Count - 1 : index - 1];
            var current = polygon[index];
            if ((current.Y > point.Y) != (previous.Y > point.Y))
            {
                var crossX = (previous.X - current.X) *
                             (point.Y - current.Y) /
                             (previous.Y - current.Y) + current.X;
                if (point.X < crossX)
                    inside = !inside;
            }
        }

        return inside;
    }

    private static ViewCubeFace[] BuildFaces()
    {
        var faces = new ViewCubeFace[6];
        var index = 0;
        for (var axis = 0; axis < 3; axis++)
        {
            for (var sign = -1; sign <= 1; sign += 2)
            {
                var normal = axis switch
                {
                    0 => new Vector3(sign, 0, 0),
                    1 => new Vector3(0, sign, 0),
                    _ => new Vector3(0, 0, sign),
                };
                var mapping = ClassifyFace(normal);
                faces[index++] = new ViewCubeFace(
                    mapping.Axis, mapping.Negative, normal,
                    BuildCorners(axis, sign));
            }
        }

        return faces;
    }

    private static Vector3[] BuildCorners(int axis, int sign)
    {
        var (first, second) = axis switch
        {
            0 => (1, 2),
            1 => (0, 2),
            _ => (0, 1),
        };
        var corners = new Vector3[4];
        corners[0] = Make(axis, sign, first, -1, second, -1);
        corners[1] = Make(axis, sign, first, 1, second, -1);
        corners[2] = Make(axis, sign, first, 1, second, 1);
        corners[3] = Make(axis, sign, first, -1, second, 1);
        return corners;
    }

    private static Vector3 Make(int axis, int axisValue, int first, int firstValue,
        int second, int secondValue)
    {
        var values = new float[3];
        values[axis] = axisValue;
        values[first] = firstValue;
        values[second] = secondValue;
        return new Vector3(values[0], values[1], values[2]);
    }
}

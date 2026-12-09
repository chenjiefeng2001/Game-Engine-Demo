using System.Globalization;
using System.Numerics;

namespace Nova.Editor.Services.Viewport;

/// <summary>
/// Keyboard and modifier policy for a live transform drag. Kept free of
/// Avalonia so the precision, axis-constraint, and numeric-entry rules can be
/// regression-tested without a window or a native backend.
/// </summary>
public static class TransformDragPolicy
{
    /// <summary>Shift slows the drag down for precise placement.</summary>
    public const float FineScale = 0.1f;

    /// <summary>Ctrl accelerates the drag for large distances.</summary>
    public const float CoarseScale = 10f;

    public const int MaxNumericLength = 12;

    public static float PrecisionScale(bool fine, bool coarse)
        => fine && !coarse ? FineScale
         : coarse && !fine ? CoarseScale
         : 1f;

    public static float ApplyPrecision(float value, float precision)
        => value * precision;

    /// <summary>
    /// Scale factors are anchored at the neutral value 1, so fine/coarse
    /// modifiers change the amount of scaling rather than its starting point.
    /// </summary>
    public static float ApplyScalePrecision(float factor, float precision)
        => 1f + (factor - 1f) * precision;

    /// <summary>
    /// The axis a constraint or typed value applies to. A pressed X/Y/Z wins;
    /// otherwise the grabbed handle decides.
    /// </summary>
    public static int ResolveAxis(int hitAxis, int constraintAxis)
        => constraintAxis >= 0 ? constraintAxis : Math.Max(0, hitAxis);

    public static Vector3 ConstrainTranslation(
        Vector3 delta, Vector3 worldAxis, int constraintAxis)
    {
        if (constraintAxis < 0)
            return delta;
        if (worldAxis.LengthSquared() < 1e-8f)
            return Vector3.Zero;
        var axis = Vector3.Normalize(worldAxis);
        return axis * Vector3.Dot(delta, axis);
    }

    /// <summary>
    /// Removes the component along <paramref name="planeNormal"/>, keeping a
    /// snapped delta inside the active constraint plane.
    /// </summary>
    public static Vector3 ProjectOntoPlane(Vector3 delta, Vector3 planeNormal)
    {
        if (planeNormal.LengthSquared() < 1e-8f)
            return delta;
        var normal = Vector3.Normalize(planeNormal);
        return delta - normal * Vector3.Dot(delta, normal);
    }

    /// <summary>The two axes that survive when <paramref name="axis"/> is excluded.</summary>
    public static (int First, int Second) PlaneAxesExcluding(int axis)
        => axis switch
        {
            0 => (1, 2),
            1 => (0, 2),
            _ => (0, 1),
        };

    /// <summary>
    /// Toggles the live axis/plane constraint. Repeating the same combination
    /// clears it; a different axis or mode replaces the previous constraint.
    /// </summary>
    public static (int Axis, bool Plane) ToggleConstraint(
        int currentAxis, bool currentPlane, int axis, bool plane)
    {
        if (currentAxis == axis && currentPlane == plane)
            return (-1, false);
        return (axis, plane);
    }

    /// <summary>
    /// Parses the typed transform value. A comma decimal separator is accepted
    /// because the editor runs on locales where the numpad emits one.
    /// </summary>
    public static bool TryParseNumber(string text, out float value)
    {
        value = 0f;
        if (string.IsNullOrWhiteSpace(text))
            return false;
        var normalized = text.Replace(',', '.');
        return float.TryParse(
                   normalized, NumberStyles.Float, CultureInfo.InvariantCulture,
                   out value)
               && float.IsFinite(value);
    }

    /// <summary>
    /// Appends one keystroke to the numeric buffer. Returns false for a
    /// keystroke that would produce an invalid number (a second decimal point,
    /// a minus after a digit, or an over-long buffer).
    /// </summary>
    public static bool TryAppendNumber(string current, char ch, out string next)
    {
        next = current;
        if (ch is >= '0' and <= '9')
        {
            if (current.Length >= MaxNumericLength)
                return false;
            next = current + ch;
            return true;
        }

        switch (ch)
        {
            case '.':
            case ',':
                if (current.Contains('.') || current.Contains(','))
                    return false;
                next = current is "" or "-" ? current + "0." : current + ".";
                return true;
            case '-':
                if (current.Length != 0)
                    return false;
                next = "-";
                return true;
            default:
                return false;
        }
    }
}

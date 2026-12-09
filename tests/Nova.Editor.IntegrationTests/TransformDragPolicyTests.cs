using System.Numerics;
using Nova.Editor.Services.Viewport;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// Precision transform rules: Shift slows, Ctrl accelerates, X/Y/Z constrain a
/// drag, and typed values stay exact instead of following the pointer.
/// </summary>
[TestClass]
public sealed class TransformDragPolicyTests
{
    [TestMethod]
    public void Shift_is_fine_and_ctrl_is_coarse()
    {
        Assert.AreEqual(TransformDragPolicy.FineScale,
            TransformDragPolicy.PrecisionScale(fine: true, coarse: false));
        Assert.AreEqual(TransformDragPolicy.CoarseScale,
            TransformDragPolicy.PrecisionScale(fine: false, coarse: true));
        Assert.AreEqual(1f,
            TransformDragPolicy.PrecisionScale(fine: false, coarse: false));
        Assert.AreEqual(1f,
            TransformDragPolicy.PrecisionScale(fine: true, coarse: true),
            "opposing modifiers must not stack into a huge or tiny factor");
    }

    [TestMethod]
    public void Axis_constraint_keeps_only_the_named_component()
    {
        var delta = new Vector3(3f, 4f, 5f);

        Assert.AreEqual(delta,
            TransformDragPolicy.ConstrainTranslation(
                delta, Vector3.UnitX, constraintAxis: -1));

        var constrained = TransformDragPolicy.ConstrainTranslation(
            delta, Vector3.UnitX, constraintAxis: 0);
        Assert.AreEqual(new Vector3(3f, 0f, 0f), constrained);

        var oblique = TransformDragPolicy.ConstrainTranslation(
            delta, new Vector3(1f, 1f, 0f), constraintAxis: 0);
        Assert.AreEqual(3.5f, oblique.X, 1e-4f);
        Assert.AreEqual(3.5f, oblique.Y, 1e-4f);
        Assert.AreEqual(0f, oblique.Z, 1e-4f);
    }

    [TestMethod]
    public void Scale_precision_stays_anchored_at_one()
    {
        Assert.AreEqual(1.5f,
            TransformDragPolicy.ApplyScalePrecision(1.5f, precision: 1f), 1e-4f);
        Assert.AreEqual(1.05f,
            TransformDragPolicy.ApplyScalePrecision(1.5f, precision: 0.1f), 1e-4f);
        Assert.AreEqual(6f,
            TransformDragPolicy.ApplyScalePrecision(1.5f, precision: 10f), 1e-4f);

        // Translation and rotation are linear, not anchored.
        Assert.AreEqual(0.4f,
            TransformDragPolicy.ApplyPrecision(4f, precision: 0.1f), 1e-4f);
        Assert.AreEqual(40f,
            TransformDragPolicy.ApplyPrecision(4f, precision: 10f), 1e-4f);
    }

    [TestMethod]
    public void Numeric_entry_accepts_dots_commas_and_signs()
    {
        Assert.IsTrue(TransformDragPolicy.TryParseNumber("2.5", out var dot));
        Assert.AreEqual(2.5f, dot, 1e-4f);
        Assert.IsTrue(TransformDragPolicy.TryParseNumber("2,5", out var comma));
        Assert.AreEqual(2.5f, comma, 1e-4f);
        Assert.IsTrue(TransformDragPolicy.TryParseNumber("-1.25", out var signed));
        Assert.AreEqual(-1.25f, signed, 1e-4f);
        Assert.IsFalse(TransformDragPolicy.TryParseNumber("", out _));
        Assert.IsFalse(TransformDragPolicy.TryParseNumber("abc", out _));
    }

    [TestMethod]
    public void Numeric_entry_builds_one_valid_signed_decimal()
    {
        var buffer = string.Empty;
        Assert.IsTrue(TransformDragPolicy.TryAppendNumber(buffer, '-', out buffer));
        Assert.AreEqual("-", buffer);
        Assert.IsTrue(TransformDragPolicy.TryAppendNumber(buffer, '1', out buffer));
        Assert.AreEqual("-1", buffer);
        Assert.IsTrue(TransformDragPolicy.TryAppendNumber(buffer, '.', out buffer));
        Assert.AreEqual("-1.", buffer);
        Assert.IsTrue(TransformDragPolicy.TryAppendNumber(buffer, '5', out buffer));
        Assert.AreEqual("-1.5", buffer);

        Assert.IsFalse(TransformDragPolicy.TryAppendNumber(buffer, '.', out _),
            "a second decimal point must be rejected");
        Assert.IsFalse(TransformDragPolicy.TryAppendNumber(buffer, '-', out _),
            "a minus after digits must be rejected");

        Assert.IsTrue(TransformDragPolicy.TryAppendNumber("", ',', out var leading));
        Assert.AreEqual("0.", leading,
            "a leading decimal runs from zero instead of becoming invalid");
    }

    [TestMethod]
    public void Constrained_axis_resolution_prefers_the_pressed_key()
    {
        Assert.AreEqual(1, TransformDragPolicy.ResolveAxis(hitAxis: 0, constraintAxis: 1));
        Assert.AreEqual(2, TransformDragPolicy.ResolveAxis(hitAxis: -1, constraintAxis: 2));
        Assert.AreEqual(0, TransformDragPolicy.ResolveAxis(hitAxis: -1, constraintAxis: -1));
    }

    [TestMethod]
    public void Plane_lock_excludes_the_named_axis_and_keeps_the_other_two()
    {
        Assert.AreEqual((1, 2), TransformDragPolicy.PlaneAxesExcluding(0));
        Assert.AreEqual((0, 2), TransformDragPolicy.PlaneAxesExcluding(1));
        Assert.AreEqual((0, 1), TransformDragPolicy.PlaneAxesExcluding(2));

        var delta = new Vector3(3f, 4f, 5f);
        var projected = TransformDragPolicy.ProjectOntoPlane(
            delta, Vector3.UnitX);
        Assert.AreEqual(0f, projected.X, 1e-4f);
        Assert.AreEqual(4f, projected.Y, 1e-4f);
        Assert.AreEqual(5f, projected.Z, 1e-4f);

        var xy = TransformDragPolicy.ProjectOntoPlane(
            delta, Vector3.UnitZ);
        Assert.AreEqual(3f, xy.X, 1e-4f);
        Assert.AreEqual(4f, xy.Y, 1e-4f);
        Assert.AreEqual(0f, xy.Z, 1e-4f);
    }

    [TestMethod]
    public void Constraint_toggle_switches_between_axis_and_plane_then_clears()
    {
        var (axis, plane) = TransformDragPolicy.ToggleConstraint(
            -1, false, 0, plane: false);
        Assert.AreEqual(0, axis);
        Assert.IsFalse(plane);

        (axis, plane) = TransformDragPolicy.ToggleConstraint(
            axis, plane, 0, plane: true);
        Assert.AreEqual(0, axis);
        Assert.IsTrue(plane, "Shift+axis replaces an axis lock with a plane lock");

        (axis, plane) = TransformDragPolicy.ToggleConstraint(
            axis, plane, 0, plane: true);
        Assert.AreEqual(-1, axis);
        Assert.IsFalse(plane, "repeating the same constraint clears it");
    }
}

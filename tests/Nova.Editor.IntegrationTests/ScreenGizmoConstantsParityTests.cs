using System.Globalization;
using System.Text.RegularExpressions;
using Nova.Editor.Services.Viewport;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// Single-source guard for the gizmo pixel contract. The native header is the
/// authority; the managed TransformGizmoMath must parse the same values. This
/// replaces hand-maintained duplicate literals without any ABI change.
/// </summary>
[TestClass]
public sealed class ScreenGizmoConstantsParityTests
{
    private static string FindRepositoryRoot()
    {
        var directory = new DirectoryInfo(AppContext.BaseDirectory);
        while (directory is not null)
        {
            if (File.Exists(Path.Combine(directory.FullName, "engine", "include",
                    "Engine", "Editor", "ScreenGizmoGeometry.h")))
                return directory.FullName;
            directory = directory.Parent;
        }
        throw new DirectoryNotFoundException("ScreenGizmoGeometry.h not found from test output");
    }

    private static float NativeConstant(string name)
    {
        var path = Path.Combine(FindRepositoryRoot(), "engine", "include", "Engine",
            "Editor", "ScreenGizmoGeometry.h");
        var match = Regex.Match(
            File.ReadAllText(path),
            @"constexpr\s+float32\s+" + Regex.Escape(name) + @"\s*=\s*([0-9.]+)f\s*;");
        Assert.IsTrue(match.Success, $"native constant '{name}' missing or changed format");
        return float.Parse(match.Groups[1].Value, CultureInfo.InvariantCulture);
    }

    [TestMethod]
    public void Managed_gizmo_handle_clamp_matches_the_native_header()
    {
        var min = NativeConstant("kScreenGizmoMinPixels");
        var max = NativeConstant("kScreenGizmoMaxPixels");
        var factor = NativeConstant("kScreenGizmoSizeFactor");

        Assert.AreEqual(TransformGizmoMath.MinHandlePixels, min);
        Assert.AreEqual(TransformGizmoMath.MaxHandlePixels, max);
        Assert.AreEqual(TransformGizmoMath.HandleSizeFactor, factor, 1e-6f);
        // Factor 0.09 applied to min(w,h): 800 -> 72 -> clamped to 70;
        // 200 -> 18 -> clamped to 38; 600 -> 54 (inside clamp).
        Assert.AreEqual(max, TransformGizmoMath.ClampHandleLength(max / factor), 1e-3f);
        Assert.AreEqual(min, TransformGizmoMath.ClampHandleLength(min / factor / 2f), 1e-3f);
        Assert.AreEqual(54f, TransformGizmoMath.ClampHandleLength(600f), 1e-3f);
    }

    [TestMethod]
    public void Native_hover_radius_and_minimum_axis_match_the_managed_rule()
    {
        var radius = NativeConstant("kScreenGizmoHoverRadiusPixels");
        var minAxis = NativeConstant("kScreenGizmoMinimumAxisPixels");

        Assert.AreEqual(TransformGizmoMath.CenterHitRadiusPixels, radius);
        Assert.AreEqual(TransformGizmoMath.MinimumAxisPixels, minAxis);
    }
}

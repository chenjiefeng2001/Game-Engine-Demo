using System.Collections.Generic;

namespace Nova.UI.Core.Viewport;

/// <summary>
/// Presentation style for the native debug overlays. The values multiply the
/// per-overlay author colors; <see cref="MarkerScale"/> only affects the
/// screen-constant icon crosses, never real geometry such as bounds or frusta.
/// Defaults are neutral multipliers, so an untouched layout looks identical to
/// the pre-v1.37 overlay.
/// </summary>
public readonly record struct ViewportOverlayStyle(
    float Opacity,
    float TintR,
    float TintG,
    float TintB,
    float MarkerScale,
    float LineWidth)
{
    public const float DefaultOpacity = 1f;
    public const float DefaultMarkerScale = 1f;
    public const float DefaultLineWidth = 1f;
    public const float MinOpacity = 0f;
    public const float MaxOpacity = 1f;
    public const float MinMarkerScale = 0.25f;
    public const float MaxMarkerScale = 4f;
    public const float MinLineWidth = 1f;
    public const float MaxLineWidth = 6f;
    public const string DefaultTintName = "Neutral";

    public static readonly ViewportOverlayStyle Default =
        new(DefaultOpacity, 1f, 1f, 1f, DefaultMarkerScale, DefaultLineWidth);

    /// <summary>
    /// Tint presets are multipliers over the author colors. They are kept as
    /// small named presets instead of an arbitrary picker so the overlay keeps
    /// its semantic ordering (light colors, origin axis colors) recognizable.
    /// </summary>
    public static IReadOnlyList<ViewportOverlayTint> Tints { get; } =
    [
        new(DefaultTintName, 1f, 1f, 1f),
        new("Warm", 1f, 0.78f, 0.55f),
        new("Cool", 0.55f, 0.85f, 1f),
        new("Green", 0.65f, 1f, 0.65f),
    ];

    public static ViewportOverlayStyle Create(
        float opacity, string? tintName, float markerScale,
        float lineWidth = DefaultLineWidth)
    {
        var tint = ResolveTint(tintName);
        return new ViewportOverlayStyle(
            ClampFinite(opacity, DefaultOpacity, MinOpacity, MaxOpacity),
            tint.R,
            tint.G,
            tint.B,
            ClampFinite(
                markerScale, DefaultMarkerScale, MinMarkerScale, MaxMarkerScale),
            ClampFinite(
                lineWidth, DefaultLineWidth, MinLineWidth, MaxLineWidth));
    }

    public static ViewportOverlayTint ResolveTint(string? name)
    {
        if (!string.IsNullOrWhiteSpace(name))
        {
            foreach (var tint in Tints)
            {
                if (string.Equals(tint.Name, name, System.StringComparison.Ordinal))
                    return tint;
            }
        }

        return Tints[0];
    }

    public static bool IsKnownTint(string? name)
    {
        if (string.IsNullOrWhiteSpace(name))
            return false;
        foreach (var tint in Tints)
        {
            if (string.Equals(tint.Name, name, System.StringComparison.Ordinal))
                return true;
        }

        return false;
    }

    private static float ClampFinite(
        float value, float fallback, float min, float max)
    {
        if (float.IsNaN(value) || float.IsInfinity(value))
            return fallback;
        return System.Math.Clamp(value, min, max);
    }
}

/// <summary>Named multiplier preset exposed by the overlay style picker.</summary>
public readonly record struct ViewportOverlayTint(
    string Name, float R, float G, float B);

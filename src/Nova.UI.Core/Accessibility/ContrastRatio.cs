using Nova.UI.Core.Tokens;

namespace Nova.UI.Core.Accessibility;

/// <summary>
/// WCAG 2.1 contrast math over design-token colors. Framework-neutral: it is the
/// single place that defines what "readable" means for Nova UI, so the token
/// palette and the theme adapter cannot disagree about accessibility.
///
/// Ratios are computed on sRGB-relative luminance after alpha compositing, which
/// is what a user actually sees when a token carries transparency.
/// </summary>
public static class ContrastRatio
{
    /// <summary>WCAG AA for normal-size text.</summary>
    public const double TextMinimum = 4.5;

    /// <summary>WCAG AA for large text (>= 18.66px bold or >= 24px).</summary>
    public const double LargeTextMinimum = 3.0;

    /// <summary>WCAG AA for non-text UI parts (focus rings, selection indicators).</summary>
    public const double NonTextMinimum = 3.0;

    /// <summary>
    /// Flattens a possibly translucent color onto an opaque background the way a
    /// compositor would (source-over).
    /// </summary>
    public static RgbaColor Composite(RgbaColor foreground, RgbaColor background)
    {
        if (foreground.A == byte.MaxValue)
            return foreground;

        var alpha = foreground.A / 255d;
        var inverse = 1d - alpha;

        return new RgbaColor(
            byte.MaxValue,
            Blend(foreground.R, background.R),
            Blend(foreground.G, background.G),
            Blend(foreground.B, background.B));

        byte Blend(byte channel, byte baseChannel)
            => (byte)Math.Round(channel * alpha + baseChannel * inverse, MidpointRounding.AwayFromZero);
    }

    /// <summary>WCAG relative luminance of an sRGB color (alpha ignored).</summary>
    public static double RelativeLuminance(RgbaColor color)
        => 0.2126 * Linearize(color.R)
           + 0.7152 * Linearize(color.G)
           + 0.0722 * Linearize(color.B);

    /// <summary>Contrast ratio between two colors in the range [1, 21].</summary>
    public static double Of(RgbaColor first, RgbaColor second)
    {
        var a = RelativeLuminance(first);
        var b = RelativeLuminance(second);
        var lighter = Math.Max(a, b);
        var darker = Math.Min(a, b);
        return (lighter + 0.05) / (darker + 0.05);
    }

    /// <summary>Contrast ratio when <paramref name="foreground"/> may be translucent.</summary>
    public static double Of(RgbaColor foreground, RgbaColor background, bool composite)
        => composite ? Of(Composite(foreground, background), background) : Of(foreground, background);

    private static double Linearize(byte channel)
    {
        var value = channel / 255d;
        return value <= 0.03928d
            ? value / 12.92d
            : Math.Pow((value + 0.055d) / 1.055d, 2.4d);
    }
}

using Nova.UI.Core.Tokens;

namespace Nova.UI.Core.Motion;

/// <summary>
/// The two motion durations Nova UI uses. They are read from the design tokens so
/// a theme can retune the rhythm without touching controls, and they collapse to
/// zero through <see cref="MotionSettings"/> when reduced motion is requested.
/// </summary>
public sealed record MotionTokens(TimeSpan Fast, TimeSpan Normal)
{
    public static MotionTokens FromTokens(DesignTokenSet tokens)
    {
        ArgumentNullException.ThrowIfNull(tokens);
        return new MotionTokens(
            tokens.GetDuration(TokenKeys.DurationFast),
            tokens.GetDuration(TokenKeys.DurationNormal));
    }

    public static MotionTokens Default { get; } = new(
        TimeSpan.FromMilliseconds(120),
        TimeSpan.FromMilliseconds(180));

    /// <summary>Duration for pointer/keyboard state feedback (hover, press, focus).</summary>
    public TimeSpan ForStateFeedback(MotionSettings settings) => settings.Scale(Fast);

    /// <summary>Duration for surface changes (panel show, overlay reveal).</summary>
    public TimeSpan ForSurface(MotionSettings settings) => settings.Scale(Normal);
}

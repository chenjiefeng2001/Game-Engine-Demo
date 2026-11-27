using Nova.UI.Core.Tokens;

namespace Nova.UI.Core.Motion;

/// <summary>
/// The resolved motion plan for one theme: which transitions may run and for
/// how long. This is the whole decision, in one pure object, so the adapter only
/// maps durations onto Avalonia transitions.
/// </summary>
public sealed record MotionPlan
{
    public static MotionPlan None { get; } = new(false, TimeSpan.Zero, TimeSpan.Zero);

    public MotionPlan(bool animate, TimeSpan fast, TimeSpan normal)
    {
        Animate = animate && (fast > TimeSpan.Zero || normal > TimeSpan.Zero);
        Fast = Animate ? fast : TimeSpan.Zero;
        Normal = Animate ? normal : TimeSpan.Zero;
    }

    /// <summary>False means "paint the end state immediately".</summary>
    public bool Animate { get; }

    /// <summary>Pointer/keyboard feedback (hover, press, focus).</summary>
    public TimeSpan Fast { get; }

    /// <summary>Surface changes (panel reveal, overlay).</summary>
    public TimeSpan Normal { get; }

    public bool HasStateFeedback => Animate && Fast > TimeSpan.Zero;

    public bool HasSurfaceMotion => Animate && Normal > TimeSpan.Zero;

    public static MotionPlan Create(DesignTokenSet tokens, MotionSettings settings)
    {
        ArgumentNullException.ThrowIfNull(tokens);
        ArgumentNullException.ThrowIfNull(settings);

        var motion = MotionTokens.FromTokens(tokens);
        return new MotionPlan(
            settings.Animate,
            motion.ForStateFeedback(settings),
            motion.ForSurface(settings));
    }

    /// <summary>Uses the built-in rhythm, for hosts that have no token set at hand.</summary>
    public static MotionPlan Create(MotionSettings settings)
    {
        ArgumentNullException.ThrowIfNull(settings);

        var motion = MotionTokens.Default;
        return new MotionPlan(
            settings.Animate,
            motion.ForStateFeedback(settings),
            motion.ForSurface(settings));
    }
}

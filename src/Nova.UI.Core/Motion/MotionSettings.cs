using System.Globalization;

namespace Nova.UI.Core.Motion;

/// <summary>
/// Motion policy for Nova UI. Animation is opt-out-able, not opt-in: the shell
/// animates cheap state changes (hover/press/focus) and every one of those
/// collapses to zero duration when the user asks for reduced motion.
///
/// The platform-neutral part lives here so the rule is unit-testable without an
/// Avalonia application. The adapter maps the result onto transitions.
/// </summary>
public sealed record MotionSettings
{
    public const string ReduceMotionEnvironmentVariable = "NOVA_REDUCE_MOTION";

    /// <summary>Environment value that turns motion off ("1", "true", "yes", "on").</summary>
    public static MotionSettings FromEnvironment(string? value)
        => new(TryParseFlag(value));

    public static MotionSettings Default { get; } = new(false);

    public bool ReduceMotion { get; init; }

    public MotionSettings(bool reduceMotion) => ReduceMotion = reduceMotion;

    /// <summary>True when transitions may run.</summary>
    public bool Animate => !ReduceMotion;

    /// <summary>Applies the policy to a token duration.</summary>
    public TimeSpan Scale(TimeSpan duration)
    {
        if (ReduceMotion || duration <= TimeSpan.Zero)
            return TimeSpan.Zero;

        return duration;
    }

    /// <summary>
    /// Reads the current process policy. An unset or unparsable value means
    /// "animate"; an explicit false value also means "animate".
    /// </summary>
    public static MotionSettings Current { get; private set; } =
        FromEnvironment(Environment.GetEnvironmentVariable(ReduceMotionEnvironmentVariable));

    /// <summary>Test/DI hook: replaces the process policy.</summary>
    public static void Override(MotionSettings? settings)
        => Current = settings ?? FromEnvironment(
            Environment.GetEnvironmentVariable(ReduceMotionEnvironmentVariable));

    public static bool TryParseFlag(string? value)
    {
        if (string.IsNullOrWhiteSpace(value))
            return false;

        var text = value.Trim();
        return text.Equals("1", StringComparison.Ordinal)
               || text.Equals("true", StringComparison.OrdinalIgnoreCase)
               || text.Equals("yes", StringComparison.OrdinalIgnoreCase)
               || text.Equals("on", StringComparison.OrdinalIgnoreCase);
    }

    public override string ToString()
        => string.Format(
            CultureInfo.InvariantCulture,
            "motion={0}",
            ReduceMotion ? "reduced" : "animated");
}

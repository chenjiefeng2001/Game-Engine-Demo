using Nova.UI.Core.Motion;
using Nova.UI.Core.Tokens;

namespace Nova.UI.Core.Tests;

/// <summary>
/// Motion is a policy, not a per-control choice: reduced motion must zero every
/// duration, and the token rhythm must be the only source of durations.
/// </summary>
[TestClass]
public sealed class MotionPolicyTests
{
    [TestMethod]
    public void Reduced_motion_collapses_state_and_surface_durations_to_zero()
    {
        var tokens = NovaTokens.Dark;
        var animated = MotionPlan.Create(tokens, new MotionSettings(reduceMotion: false));
        var reduced = MotionPlan.Create(tokens, new MotionSettings(reduceMotion: true));

        Assert.IsTrue(animated.Animate);
        Assert.AreEqual(TimeSpan.FromMilliseconds(120), animated.Fast);
        Assert.AreEqual(TimeSpan.FromMilliseconds(180), animated.Normal);

        Assert.IsFalse(reduced.Animate);
        Assert.AreEqual(TimeSpan.Zero, reduced.Fast);
        Assert.AreEqual(TimeSpan.Zero, reduced.Normal);
    }

    [TestMethod]
    public void Motion_tokens_come_from_the_design_token_set()
    {
        var retuned = new DesignTokenSet(
            "nova.retuned",
            NovaTokens.Dark.Tokens.Values.Select(token => token.Key switch
            {
                TokenKeys.DurationFast => new DesignToken(token.Key, TokenType.Duration, "90"),
                TokenKeys.DurationNormal => new DesignToken(token.Key, TokenType.Duration, "150"),
                _ => token,
            }));

        var plan = MotionPlan.Create(retuned, MotionSettings.Default);

        Assert.AreEqual(TimeSpan.FromMilliseconds(90), plan.Fast);
        Assert.AreEqual(TimeSpan.FromMilliseconds(150), plan.Normal);
    }

    [TestMethod]
    public void Environment_flag_is_parsed_predictably()
    {
        foreach (var value in new[] { "1", "true", "TRUE", " yes ", "on" })
            Assert.IsTrue(MotionSettings.TryParseFlag(value), value);

        foreach (var value in new[] { null, "", "  ", "0", "false", "off", "nonsense" })
            Assert.IsFalse(MotionSettings.TryParseFlag(value), value ?? "<null>");
    }

    [TestMethod]
    public void Environment_policy_names_the_variable_and_reads_it()
    {
        var previous = Environment.GetEnvironmentVariable(
            MotionSettings.ReduceMotionEnvironmentVariable);

        try
        {
            Environment.SetEnvironmentVariable(
                MotionSettings.ReduceMotionEnvironmentVariable,
                "1");

            var settings = MotionSettings.FromEnvironment(
                Environment.GetEnvironmentVariable(MotionSettings.ReduceMotionEnvironmentVariable));

            Assert.IsTrue(settings.ReduceMotion);
            Assert.IsFalse(settings.Animate);
            StringAssert.Contains(settings.ToString(), "reduced");
        }
        finally
        {
            Environment.SetEnvironmentVariable(
                MotionSettings.ReduceMotionEnvironmentVariable,
                previous);
        }
    }

    [TestMethod]
    public void A_zero_duration_token_disables_motion_without_the_user_flag()
    {
        var zero = new DesignTokenSet(
            "nova.static",
            NovaTokens.Dark.Tokens.Values.Select(token => token.Key switch
            {
                TokenKeys.DurationFast => new DesignToken(token.Key, TokenType.Duration, "0"),
                TokenKeys.DurationNormal => new DesignToken(token.Key, TokenType.Duration, "0"),
                _ => token,
            }));

        var plan = MotionPlan.Create(zero, MotionSettings.Default);

        Assert.IsFalse(plan.Animate);
        Assert.IsFalse(plan.HasStateFeedback);
        Assert.IsFalse(plan.HasSurfaceMotion);
    }

    [TestMethod]
    public void Override_replaces_the_process_policy_and_null_restores_the_environment()
    {
        MotionSettings.Override(new MotionSettings(reduceMotion: true));
        Assert.IsTrue(MotionSettings.Current.ReduceMotion);

        MotionSettings.Override(null);
        Assert.AreEqual(
            MotionSettings.TryParseFlag(
                Environment.GetEnvironmentVariable(MotionSettings.ReduceMotionEnvironmentVariable)),
            MotionSettings.Current.ReduceMotion);
    }

    [TestMethod]
    public void Default_rhythm_matches_the_documented_tokens()
    {
        Assert.AreEqual(TimeSpan.FromMilliseconds(120), MotionTokens.Default.Fast);
        Assert.AreEqual(TimeSpan.FromMilliseconds(180), MotionTokens.Default.Normal);
        Assert.AreEqual(
            TimeSpan.FromMilliseconds(180),
            MotionTokens.Default.ForSurface(MotionSettings.Default));
        Assert.AreEqual(
            TimeSpan.Zero,
            MotionTokens.Default.ForStateFeedback(new MotionSettings(reduceMotion: true)));
    }
}

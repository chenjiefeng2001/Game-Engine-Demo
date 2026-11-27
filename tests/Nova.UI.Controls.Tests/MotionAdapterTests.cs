using Avalonia;
using Avalonia.Animation;
using Nova.UI.Avalonia;
using Nova.UI.Core.Motion;
using Nova.UI.Core.Tokens;

namespace Nova.UI.Controls.Tests;

/// <summary>
/// Motion is a policy, not a per-control decision. These gates prove the adapter
/// (1) publishes transitions only for paint properties, and (2) publishes none at
/// all when the user asked for reduced motion — so a control cannot animate by
/// ignoring the setting, and no transition can move a layout.
/// </summary>
[TestClass]
public sealed class MotionAdapterTests
{
    [TestCleanup]
    public void Restore() => MotionSettings.Override(null);

    [TestMethod]
    public void Default_settings_produce_brush_transitions_only()
    {
        MotionSettings.Override(MotionSettings.Default);

        var plan = NovaMotionAdapter.PlanFor(NovaTokens.Dark);
        Assert.IsTrue(plan.HasStateFeedback);

        var state = NovaMotionAdapter.StateBrushTransitions(plan);
        Assert.IsNotNull(state);
        Assert.IsTrue(state.All(transition => transition is BrushTransition),
            "state feedback may only recolor; a double/size transition would reflow");

        var surface = NovaMotionAdapter.SurfaceTransitions(plan);
        Assert.IsNotNull(surface);
        Assert.IsTrue(
            surface.All(transition => transition is BrushTransition or DoubleTransition),
            "surfaces may only fade and recolor");
        Assert.IsTrue(
            surface.OfType<DoubleTransition>().All(t => t.Property == Visual.OpacityProperty),
            "the only animated double is opacity");
    }

    [TestMethod]
    public void Reduced_motion_publishes_no_transitions_at_all()
    {
        MotionSettings.Override(MotionSettings.FromEnvironment("1"));

        var plan = NovaMotionAdapter.PlanFor(NovaTokens.Dark);
        Assert.IsFalse(plan.Animate);

        Assert.IsNull(NovaMotionAdapter.StateBrushTransitions(plan));
        Assert.IsNull(NovaMotionAdapter.SurfaceTransitions(plan));

        // The theme adapter consumes the same objects, so this is what a real
        // window installs: no transitions anywhere.
        var app = new Application();
        var theme = Nova.UI.Theme.NovaThemeCatalog.BuiltIn.Get("nova.dark");
        var applied = NovaThemeAdapter.Apply(app, theme);
        Assert.IsTrue(applied.Styles.Count > 0);
        Assert.IsTrue(app.Styles.Contains(applied.Styles),
            "the reduced-motion style set must still be the installed one");
    }

    [TestMethod]
    public void Every_reduced_motion_spelling_collapses_the_plan()
    {
        foreach (var value in new[] { "1", "true", "yes", "on", "TRUE", " Yes " })
        {
            MotionSettings.Override(MotionSettings.FromEnvironment(value));
            var plan = NovaMotionAdapter.PlanFor(NovaTokens.Dark);

            Assert.IsFalse(plan.Animate, $"'{value}' must reduce motion");
            Assert.AreEqual(TimeSpan.Zero, plan.Fast);
            Assert.AreEqual(TimeSpan.Zero, plan.Normal);
        }
    }

    [TestMethod]
    public void A_disabled_value_keeps_the_shipped_rhythm()
    {
        MotionSettings.Override(MotionSettings.FromEnvironment("0"));

        var plan = NovaMotionAdapter.PlanFor(NovaTokens.Dark);

        Assert.IsTrue(plan.Animate);
        Assert.IsTrue(plan.Fast > TimeSpan.Zero);
        Assert.IsTrue(plan.Normal > TimeSpan.Zero);
    }
}

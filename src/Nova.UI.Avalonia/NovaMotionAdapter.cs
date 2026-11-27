using Avalonia;
using Avalonia.Animation;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Nova.UI.Core.Motion;
using Nova.UI.Core.Tokens;

namespace Nova.UI.Avalonia;

/// <summary>
/// Maps a <see cref="MotionPlan"/> onto Avalonia transitions. This is the only
/// place that knows how Nova motion becomes framework animation; every style set
/// funnels through it so reduced motion cannot be bypassed by one stray control.
///
/// Transitions are limited to paint and size properties. Layout-affecting
/// animations are deliberately excluded: the dock and viewport must settle in one
/// pass (see docs/ui-spec/design-tokens.md "动效策略").
/// </summary>
public static class NovaMotionAdapter
{
    public static MotionPlan PlanFor(DesignTokenSet tokens)
        => MotionPlan.Create(tokens, MotionSettings.Current);

    /// <summary>Brush-only transitions for controls that recolor on state changes.</summary>
    public static Transitions? StateBrushTransitions(MotionPlan plan)
    {
        if (!plan.HasStateFeedback)
            return null;

        return new Transitions
        {
            new BrushTransition
            {
                Property = TemplatedControl.BackgroundProperty,
                Duration = plan.Fast,
            },
            new BrushTransition
            {
                Property = TemplatedControl.BorderBrushProperty,
                Duration = plan.Fast,
            },
        };
    }

    /// <summary>Brush and opacity transitions for surfaces and overlays.</summary>
    public static Transitions? SurfaceTransitions(MotionPlan plan)
    {
        if (!plan.HasSurfaceMotion)
            return null;

        return new Transitions
        {
            new BrushTransition
            {
                Property = Border.BackgroundProperty,
                Duration = plan.Normal,
            },
            new DoubleTransition
            {
                Property = Visual.OpacityProperty,
                Duration = plan.Normal,
            },
        };
    }
}

using System.Numerics;
using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Tests;

[TestClass]
public sealed class ViewportInputStateMachineTests
{
    [TestMethod]
    public void Right_press_stays_context_click_until_threshold_is_crossed()
    {
        var input = new ViewportInputStateMachine();
        input.BeginRightPress(new Vector2(10, 10));
        Assert.IsTrue(input.RightPressed);
        Assert.IsFalse(input.ShouldBeginRightDrag(new Vector2(12, 11)));

        Assert.IsTrue(input.ShouldBeginRightDrag(new Vector2(16, 10)));
        input.MarkRightDragStarted();
        Assert.IsTrue(input.RightDragging);
        Assert.AreEqual(ViewportRightReleaseAction.EndOrbit, input.ReleaseRight());
        Assert.IsFalse(input.RightPressed);
        Assert.IsFalse(input.RightDragging);
    }

    [TestMethod]
    public void Right_release_without_drag_is_a_context_click()
    {
        var input = new ViewportInputStateMachine();
        input.BeginRightPress(new Vector2(30, 40));
        Assert.IsFalse(input.ShouldBeginRightDrag(new Vector2(31, 41)));
        Assert.AreEqual(
            ViewportRightReleaseAction.ContextClick, input.ReleaseRight());
        Assert.AreEqual(
            ViewportRightReleaseAction.None, input.ReleaseRight());
    }

    [TestMethod]
    public void Alt_click_turns_into_orbit_only_after_moving_beyond_threshold()
    {
        var input = new ViewportInputStateMachine();
        input.BeginAltClick(new Vector2(5, 5));
        Assert.IsFalse(input.TryBeginAltOrbit(new Vector2(7, 6)));
        Assert.IsTrue(input.AltClickPending);
        Assert.IsTrue(input.TryBeginAltOrbit(new Vector2(12, 5)));
        Assert.IsFalse(input.AltClickPending);
        Assert.IsFalse(input.CompleteAltClick(new Vector2(12, 5)));
    }

    [TestMethod]
    public void Alt_release_inside_threshold_completes_a_cycle_click()
    {
        var input = new ViewportInputStateMachine();
        input.BeginAltClick(new Vector2(8, 8));
        Assert.IsTrue(input.CompleteAltClick(new Vector2(9, 9)));
        Assert.IsFalse(input.AltClickPending);
        Assert.IsFalse(input.CompleteAltClick(new Vector2(9, 9)));
    }

    [TestMethod]
    public void Pick_origin_survives_marquee_fallback_and_disarms_on_drag()
    {
        var input = new ViewportInputStateMachine();
        input.ArmPick(new Vector2(20, 20));
        Assert.IsTrue(input.PickArmed);
        Assert.IsFalse(input.DisarmPickIfMoved(new Vector2(22, 20)));
        input.SetPickOrigin(new Vector2(24, 20));
        Assert.AreEqual(new Vector2(24, 20), input.PickOrigin);
        Assert.IsTrue(input.DisarmPickIfMoved(new Vector2(29, 20)));
        Assert.IsFalse(input.PickArmed);
    }

    [TestMethod]
    public void Reset_clears_all_transient_pointer_gestures()
    {
        var input = new ViewportInputStateMachine();
        input.BeginRightPress(Vector2.Zero);
        input.MarkRightDragStarted();
        input.BeginAltClick(new Vector2(1, 1));
        input.ArmPick(new Vector2(2, 2));
        input.Reset();
        Assert.IsFalse(input.RightPressed);
        Assert.IsFalse(input.RightDragging);
        Assert.IsFalse(input.AltClickPending);
        Assert.IsFalse(input.PickArmed);
    }

    [TestMethod]
    public void Pointer_route_prefers_splitter_right_and_alt_before_selection()
    {
        var baseContext = new ViewportPressContext(
            LeftPressed: true,
            RightPressed: false,
            MiddlePressed: false,
            AltPressed: false,
            SplitterHit: false,
            MeasureActive: false);
        Assert.AreEqual(
            ViewportPressRoute.SplitterDrag,
            ViewportPointerRoutePolicy.ResolvePrimaryPress(
                baseContext with { SplitterHit = true }));
        Assert.AreEqual(
            ViewportPressRoute.RightPress,
            ViewportPointerRoutePolicy.ResolvePrimaryPress(
                baseContext with { RightPressed = true }));
        Assert.AreEqual(
            ViewportPressRoute.AltClickPending,
            ViewportPointerRoutePolicy.ResolvePrimaryPress(
                baseContext with { AltPressed = true }));
        Assert.AreEqual(
            ViewportPressRoute.Measure,
            ViewportPointerRoutePolicy.ResolvePrimaryPress(
                baseContext with { MeasureActive = true }));
    }

    [TestMethod]
    public void Pointer_route_orders_mesh_gizmo_marquee_and_click_fallbacks()
    {
        var baseContext = new ViewportPressContext(
            LeftPressed: true,
            RightPressed: false,
            MiddlePressed: false,
            AltPressed: false,
            SplitterHit: false,
            MeasureActive: false);
        Assert.AreEqual(
            ViewportPressRoute.MeshEditDrag,
            ViewportPointerRoutePolicy.ResolvePrimaryPress(
                baseContext with { MeshEditDragAccepted = true }));
        Assert.AreEqual(
            ViewportPressRoute.CustomTool,
            ViewportPointerRoutePolicy.ResolvePrimaryPress(
                baseContext with { CustomToolAccepted = true }));
        Assert.AreEqual(
            ViewportPressRoute.GizmoDrag,
            ViewportPointerRoutePolicy.ResolvePrimaryPress(
                baseContext with { GizmoDragAccepted = true }));
        Assert.AreEqual(
            ViewportPressRoute.GizmoDrag,
            ViewportPointerRoutePolicy.ResolvePrimaryPress(baseContext with
            {
                CircleSelectArmed = true,
                MeshEditEnabled = true,
                GizmoDragAccepted = true,
            }));
        Assert.AreEqual(
            ViewportPressRoute.MeshMarquee,
            ViewportPointerRoutePolicy.ResolvePrimaryPress(baseContext with
            {
                MeshEditEnabled = true,
                SupportsMeshEdit = true,
            }));
        Assert.AreEqual(
            ViewportPressRoute.RegionMarquee,
            ViewportPointerRoutePolicy.ResolvePrimaryPress(baseContext with
            {
                SupportsRegionPick = true,
            }));
        Assert.AreEqual(
            ViewportPressRoute.PointPick,
            ViewportPointerRoutePolicy.ResolvePrimaryPress(baseContext with
            {
                SupportsRegionPick = true,
                SupportsPick = true,
                PickArmed = true,
            }));
        Assert.AreEqual(
            ViewportPressRoute.None,
            ViewportPointerRoutePolicy.ResolvePrimaryPress(baseContext with
            {
                LeftPressed = false,
            }));
    }

    [TestMethod]
    public void Pane_activation_and_gesture_guards_are_explicit()
    {
        Assert.IsTrue(ViewportPointerRoutePolicy.ShouldActivatePane(
            leftPressed: true, multiPane: true, supportsLayout: true,
            splitterHandled: false));
        Assert.IsFalse(ViewportPointerRoutePolicy.ShouldActivatePane(
            leftPressed: true, multiPane: true, supportsLayout: true,
            splitterHandled: true));
        Assert.IsFalse(ViewportPointerRoutePolicy.ShouldBeginRegionMarquee(
            true, false, supportsRegionPick: true, pickArmed: true));
        Assert.IsFalse(ViewportPointerRoutePolicy.ShouldBeginPointPick(
            true, earlierGestureHandled: true, supportsPick: true));
    }
}

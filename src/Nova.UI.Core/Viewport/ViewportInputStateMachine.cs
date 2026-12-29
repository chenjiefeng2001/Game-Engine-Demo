using System.Numerics;

namespace Nova.UI.Core.Viewport;

/// <summary>Outcome of releasing a right-button press.</summary>
public enum ViewportRightReleaseAction
{
    None,
    ContextClick,
    EndOrbit,
}

/// <summary>
/// Pure state machine for the viewport's ambiguous pointer gestures: right
/// press (context click vs fly-orbit), Alt+click (cycle pick vs orbit), and the
/// point-pick click/drag threshold. It uses no Avalonia types so the routing
/// rules can be tested directly without constructing a control tree.
/// </summary>
public sealed class ViewportInputStateMachine
{
    public const double DragThreshold = ViewportPointerGesture.ContextClickThreshold;

    private bool _rightPressed;
    private bool _rightDragging;
    private Vector2 _rightPressPoint;
    private bool _altClickPending;
    private Vector2 _altPressPoint;
    private bool _pickArmed;
    private Vector2 _pickOrigin;

    public bool RightPressed => _rightPressed;
    public bool RightDragging => _rightDragging;
    public Vector2 RightPressPoint => _rightPressPoint;
    public bool AltClickPending => _altClickPending;
    public Vector2 AltPressPoint => _altPressPoint;
    public bool PickArmed => _pickArmed;
    public Vector2 PickOrigin => _pickOrigin;

    public void BeginRightPress(Vector2 position)
    {
        _rightPressed = true;
        _rightDragging = false;
        _rightPressPoint = position;
    }

    public bool ShouldBeginRightDrag(Vector2 position)
    {
        if (!_rightPressed || _rightDragging)
            return false;
        return !IsWithinClickThreshold(position, _rightPressPoint);
    }

    public void MarkRightDragStarted()
    {
        if (_rightPressed)
            _rightDragging = true;
    }

    public ViewportRightReleaseAction ReleaseRight()
    {
        if (!_rightPressed)
            return ViewportRightReleaseAction.None;
        var wasDragging = _rightDragging;
        _rightPressed = false;
        _rightDragging = false;
        return wasDragging
            ? ViewportRightReleaseAction.EndOrbit
            : ViewportRightReleaseAction.ContextClick;
    }

    public void BeginAltClick(Vector2 position)
    {
        _altClickPending = true;
        _altPressPoint = position;
    }

    /// <summary>
    /// Returns true when the pending Alt press left the click threshold and
    /// should turn into a fly-camera orbit. Within the threshold the caller must
    /// keep waiting for release.
    /// </summary>
    public bool TryBeginAltOrbit(Vector2 position)
    {
        if (!_altClickPending)
            return false;
        if (IsWithinClickThreshold(position, _altPressPoint))
            return false;
        _altClickPending = false;
        return true;
    }

    /// <summary>
    /// Completes a pending Alt release. Returns true for a click and false when
    /// the gesture already turned into an orbit or was not pending.
    /// </summary>
    public bool CompleteAltClick(Vector2 position)
    {
        if (!_altClickPending)
            return false;
        _altClickPending = false;
        return IsWithinClickThreshold(position, _altPressPoint);
    }

    public void ArmPick(Vector2 origin)
    {
        _pickOrigin = origin;
        _pickArmed = true;
    }

    public void SetPickOrigin(Vector2 origin) => _pickOrigin = origin;

    public bool DisarmPickIfMoved(Vector2 position)
    {
        if (!_pickArmed)
            return false;
        if (IsWithinClickThreshold(position, _pickOrigin))
            return false;
        _pickArmed = false;
        return true;
    }

    public void DisarmPick() => _pickArmed = false;

    /// <summary>Clears all ambiguous press state on pointer cancellation.</summary>
    public void Reset()
    {
        _rightPressed = false;
        _rightDragging = false;
        _altClickPending = false;
        _pickArmed = false;
    }

    public static bool IsWithinClickThreshold(Vector2 a, Vector2 b)
    {
        var dx = a.X - b.X;
        var dy = a.Y - b.Y;
        return ViewportPointerGesture.IsContextClick(dx, dy, DragThreshold);
    }
}

/// <summary>
/// Pure precedence predicates for the viewport's left/right/middle pointer
/// routing. The scene panel uses these to keep gesture ownership deterministic
/// (splitter, right-press, Alt, navigation, measure, gizmo/custom tool, mesh,
/// marquee, click) without embedding the decision tree in Avalonia code.
/// </summary>
public static class ViewportPointerRoutePolicy
{
    public static bool ShouldActivatePane(
        bool leftPressed, bool multiPane, bool supportsLayout,
        bool splitterHandled)
        => leftPressed && multiPane && supportsLayout && !splitterHandled;

    public static bool ShouldHandleRightPress(
        bool rightPressed, bool splitterHandled, bool multiPaneHandled)
        => rightPressed && !splitterHandled && !multiPaneHandled;

    public static bool ShouldHandleAltClick(
        bool altPressed, bool leftPressed, bool splitterHandled,
        bool rightHandled)
        => altPressed && leftPressed && !splitterHandled && !rightHandled;

    public static bool ShouldHandleMiddleOrbit(
        bool middlePressed, bool splitterHandled, bool rightHandled)
        => middlePressed && !splitterHandled && !rightHandled;

    public static bool ShouldHandleMeasure(
        bool leftPressed, bool earlierGestureHandled, bool measureActive)
        => leftPressed && !earlierGestureHandled && measureActive;

    public static bool ShouldBeginCircleSelect(
        bool leftPressed, bool earlierGestureHandled, bool circleSelectArmed,
        bool meshEditEnabled, bool hasMeshNode)
        => leftPressed && !earlierGestureHandled && circleSelectArmed
           && meshEditEnabled && hasMeshNode;

    public static bool ShouldBeginMeshMarquee(
        bool leftPressed, bool earlierGestureHandled, bool meshEditEnabled,
        bool hasMeshNode, bool supportsMeshEdit)
        => leftPressed && !earlierGestureHandled && meshEditEnabled
           && hasMeshNode && supportsMeshEdit;

    public static bool ShouldBeginRegionMarquee(
        bool leftPressed, bool earlierGestureHandled,
        bool supportsRegionPick, bool pickArmed)
        => leftPressed && !earlierGestureHandled && supportsRegionPick
           && !pickArmed;

    public static bool ShouldBeginPointPick(
        bool leftPressed, bool earlierGestureHandled, bool supportsPick)
        => leftPressed && !earlierGestureHandled && supportsPick;

    /// <summary>
    /// Routes press evidence to the highest-priority action that owns the
    /// gesture. Attempted drag handlers are represented by the booleans so
    /// callers can invoke their side-effecting probes in order first.
    /// </summary>
    public static ViewportPressRoute ResolvePrimaryPress(
        in ViewportPressContext context)
    {
        if (context.LeftPressed && context.SplitterHit)
            return ViewportPressRoute.SplitterDrag;
        if (context.RightPressed)
            return ViewportPressRoute.RightPress;
        if (context.AltPressed && context.LeftPressed)
            return ViewportPressRoute.AltClickPending;
        if (context.MiddlePressed)
            return ViewportPressRoute.Orbit;
        if (context.LeftPressed && context.MeasureActive)
            return ViewportPressRoute.Measure;
        if (context.LeftPressed && context.MeshEditDragAccepted)
            return ViewportPressRoute.MeshEditDrag;
        if (context.LeftPressed && context.CustomToolAccepted)
            return ViewportPressRoute.CustomTool;
        if (context.LeftPressed && context.GizmoDragAccepted)
            return ViewportPressRoute.GizmoDrag;
        if (context.LeftPressed && context.CircleSelectArmed &&
            context.MeshEditEnabled)
            return ViewportPressRoute.CircleSelect;
        if (context.LeftPressed && context.MeshEditEnabled &&
            context.SupportsMeshEdit)
            return ViewportPressRoute.MeshMarquee;
        if (context.LeftPressed && context.SupportsRegionPick &&
            !context.PickArmed)
            return ViewportPressRoute.RegionMarquee;
        if (context.LeftPressed && context.SupportsPick)
            return ViewportPressRoute.PointPick;
        return ViewportPressRoute.None;
    }
}

public enum ViewportPressRoute
{
    None,
    SplitterDrag,
    RightPress,
    AltClickPending,
    Orbit,
    Measure,
    MeshEditDrag,
    CustomTool,
    GizmoDrag,
    CircleSelect,
    MeshMarquee,
    RegionMarquee,
    PointPick,
}

public readonly record struct ViewportPressContext(
    bool LeftPressed,
    bool RightPressed,
    bool MiddlePressed,
    bool AltPressed,
    bool SplitterHit,
    bool MeasureActive,
    bool MeshEditDragAccepted = false,
    bool CustomToolAccepted = false,
    bool GizmoDragAccepted = false,
    bool CircleSelectArmed = false,
    bool MeshEditEnabled = false,
    bool SupportsMeshEdit = false,
    bool SupportsRegionPick = false,
    bool SupportsPick = false,
    bool PickArmed = false);

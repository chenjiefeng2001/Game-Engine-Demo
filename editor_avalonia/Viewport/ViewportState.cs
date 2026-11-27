using System;
using System.Collections.Generic;

namespace AvaloniaEditor.Viewport;

public enum ViewportTool { Select, Translate, Rotate, Scale }
public enum ViewportCoordinateSpace { World, Local }
public enum ViewportPivotMode { Center, Pivot }
public enum ViewportProjection { Perspective, Orthographic }
public enum ViewportViewMode { Lit }

public readonly record struct ViewportCameraState(
    ViewportProjection Projection,
    float FocusX, float FocusY, float FocusZ,
    float Yaw, float Pitch, float Distance,
    float FovDegrees, float OrthoSize,
    float NearPlane, float FarPlane);

public readonly record struct ViewportGridSnapState(
    bool GridVisible, float GridSize, float GridOpacity,
    bool TranslateSnap, float TranslateStep,
    bool RotateSnap, float RotateStepDegrees,
    bool ScaleSnap, float ScaleStep);

public readonly record struct ViewportDisplayState(
    ViewportViewMode ViewMode,
    bool GridOverlay, bool OriginOverlay, bool SelectionOutline,
    bool TransformGizmo, bool CameraGizmo, bool BoundsOverlay,
    bool ColliderOverlay);

public sealed class ViewportState
{
    public ViewportTool Tool { get; set; } = ViewportTool.Select;
    public ViewportCoordinateSpace CoordinateSpace { get; set; } =
        ViewportCoordinateSpace.World;
    public ViewportPivotMode PivotMode { get; set; } = ViewportPivotMode.Center;
    public ViewportCameraState Camera { get; set; } = new(
        ViewportProjection.Perspective, 0, 0, 0, 0, 0, 10,
        60, 5, 0.1f, 1000);
    public ViewportGridSnapState GridSnap { get; set; } = new(
        true, 1, 1, false, 0.5f, false, 15, false, 0.1f);
    public ViewportDisplayState Display { get; set; } = new(
        ViewportViewMode.Lit, true, true, true, true, true, false, false);
    public bool GameViewActive { get; set; }
    public float NavigationSpeed { get; set; } = 5.0f;
}

public sealed class ViewportInteractionState
{
    public bool MouseCaptured { get; set; }
    public bool CameraNavigationActive { get; set; }
    public bool GizmoDragActive { get; set; }
    public bool MarqueeActive { get; set; }
    public bool PendingPick { get; set; }
    public uint PendingPickToken { get; set; }
    public ulong ActiveGizmoEntityId { get; set; }

    public void ClearTransient()
    {
        MouseCaptured = false;
        CameraNavigationActive = false;
        GizmoDragActive = false;
        MarqueeActive = false;
        PendingPick = false;
        PendingPickToken = 0;
        ActiveGizmoEntityId = 0;
    }
}

public sealed class ViewportCapabilities
{
    public bool ProductionLit { get; init; }
    public bool Perspective { get; init; }
    public bool Orthographic { get; init; }
    public bool OrbitPanDolly { get; init; }
    public bool FrameSelectedAll { get; init; }
    public bool OrientationGizmo { get; init; }
    public bool ThreeDPicking { get; init; }
    public bool MarqueeSelection { get; init; }
    public bool MultiTransform { get; init; }
    public bool Grid { get; init; }
    public bool TranslationSnap { get; init; }
    public bool RotationSnap { get; init; }
    public bool ScaleSnap { get; init; }
    public bool SelectionOutline { get; init; }
    public bool GameView { get; init; }

    public static ViewportCapabilities Baseline { get; } = new()
    {
        ProductionLit = true,
        Perspective = true,
        Orthographic = true,
        OrbitPanDolly = true,
        Grid = false,
        TranslationSnap = false,
        RotationSnap = false,
        ScaleSnap = false
    };
}

public enum ViewportInputPriority
{
    UiControl = 0,
    Gizmo = 1,
    ScenePicking = 2,
    CameraNavigation = 3
}

public static class ViewportInputRouter
{
    public static ViewportInputPriority Route(bool pointerOverUi,
                                               bool gizmoHit,
                                               bool pickingGesture,
                                               bool navigationGesture)
    {
        if (pointerOverUi) return ViewportInputPriority.UiControl;
        if (gizmoHit) return ViewportInputPriority.Gizmo;
        if (pickingGesture) return ViewportInputPriority.ScenePicking;
        return ViewportInputPriority.CameraNavigation;
    }
}

public static class ViewportStateValidator
{
    public static IReadOnlyList<string> Validate(ViewportState state)
    {
        var errors = new List<string>();
        if (!float.IsFinite(state.NavigationSpeed) || state.NavigationSpeed <= 0)
            errors.Add("navigation speed must be finite and positive");
        if (!float.IsFinite(state.Camera.Distance) || state.Camera.Distance <= 0)
            errors.Add("camera distance must be finite and positive");
        if (!float.IsFinite(state.Camera.NearPlane) ||
            state.Camera.NearPlane <= 0 || state.Camera.NearPlane >= state.Camera.FarPlane)
            errors.Add("near/far planes are invalid");
        if (!float.IsFinite(state.GridSnap.GridSize) ||
            state.GridSnap.GridSize <= 0)
            errors.Add("grid size must be finite and positive");
        if (!float.IsFinite(state.GridSnap.GridOpacity) ||
            state.GridSnap.GridOpacity < 0 || state.GridSnap.GridOpacity > 1)
            errors.Add("grid opacity must be in [0,1]");
        return errors;
    }
}
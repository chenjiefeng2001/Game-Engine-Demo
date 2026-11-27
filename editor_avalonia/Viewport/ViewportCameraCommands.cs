using System;

namespace AvaloniaEditor.Viewport;

public enum ViewportStandardView
{
    Front,
    Back,
    Left,
    Right,
    Top,
    Bottom,
    Isometric,
}

public static class ViewportCameraCommands
{
    public static ViewportCameraState ToggleProjection(ViewportCameraState camera)
        => camera with
        {
            Projection = camera.Projection == ViewportProjection.Perspective
                ? ViewportProjection.Orthographic
                : ViewportProjection.Perspective,
        };

    public static ViewportCameraState FrameCenter(
        ViewportCameraState camera, float x, float y, float z, float radius)
    {
        const float pi = MathF.PI;
        float fieldOfView = Math.Clamp(camera.FovDegrees, 1.0f, 179.0f);
        float halfFov = fieldOfView * pi / 360.0f;
        float safeRadius = float.IsFinite(radius) && radius > 0.0f ? radius : 1.0f;
        float distance = MathF.Max(1.0f,
            safeRadius / MathF.Max(0.05f, MathF.Sin(halfFov)) * 1.25f);
        return camera with
        {
            FocusX = float.IsFinite(x) ? x : 0.0f,
            FocusY = float.IsFinite(y) ? y : 0.0f,
            FocusZ = float.IsFinite(z) ? z : 0.0f,
            Distance = distance,
        };
    }

    public static ViewportCameraState StandardView(
        ViewportCameraState camera, ViewportStandardView view)
    {
        var (yaw, pitch) = view switch
        {
            ViewportStandardView.Front => (-90.0f, 0.0f),
            ViewportStandardView.Back => (90.0f, 0.0f),
            ViewportStandardView.Left => (180.0f, 0.0f),
            ViewportStandardView.Right => (0.0f, 0.0f),
            ViewportStandardView.Top => (-90.0f, -89.0f),
            ViewportStandardView.Bottom => (-90.0f, 89.0f),
            ViewportStandardView.Isometric => (-45.0f, -35.264f),
            _ => (camera.Yaw, camera.Pitch),
        };
        return camera with { Yaw = yaw, Pitch = pitch };
    }
}
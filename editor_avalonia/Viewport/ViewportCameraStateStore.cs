using System;
using System.IO;
using System.Text.Json;

namespace AvaloniaEditor.Viewport;

public static class ViewportCameraStateStore
{
    private sealed record PersistedCamera(
        int Projection,
        float FocusX, float FocusY, float FocusZ,
        float Yaw, float Pitch, float Distance,
        float FovDegrees, float OrthoSize,
        float NearPlane, float FarPlane);

    private static string StatePath
    {
        get
        {
            var overridePath = Environment.GetEnvironmentVariable(
                "AVALONIA_VIEWPORT_CAMERA_PATH");
            if (!string.IsNullOrWhiteSpace(overridePath))
            {
                var parent = Path.GetDirectoryName(overridePath);
                if (!string.IsNullOrEmpty(parent)) Directory.CreateDirectory(parent);
                return overridePath;
            }
            var dir = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                "AvaloniaEditor");
            Directory.CreateDirectory(dir);
            return Path.Combine(dir, "viewport_camera.json");
        }
    }

    public static ViewportCameraState? Load()
    {
        try
        {
            if (!File.Exists(StatePath)) return null;
            var state = JsonSerializer.Deserialize<PersistedCamera>(
                File.ReadAllText(StatePath));
            if (state is null) return null;
            float fov = Clamp(state.FovDegrees, 1.0f, 179.0f, 60.0f);
            float ortho = Clamp(state.OrthoSize, 0.01f, 10000.0f, 5.0f);
            float near = Clamp(state.NearPlane, 0.0001f, 10000.0f, 0.1f);
            float far = Clamp(state.FarPlane, near + 0.0001f, 100000.0f, 1000.0f);
            float distance = Clamp(state.Distance, 0.01f, 100000.0f, 10.0f);
            return new ViewportCameraState(
                state.Projection == 1
                    ? ViewportProjection.Orthographic
                    : ViewportProjection.Perspective,
                Finite(state.FocusX), Finite(state.FocusY), Finite(state.FocusZ),
                Finite(state.Yaw), Finite(state.Pitch), distance,
                fov, ortho, near, far);
        }
        catch
        {
            return null;
        }
    }

    public static void Save(ViewportCameraState camera)
    {
        try
        {
            var state = new PersistedCamera(
                camera.Projection == ViewportProjection.Orthographic ? 1 : 0,
                camera.FocusX, camera.FocusY, camera.FocusZ,
                camera.Yaw, camera.Pitch, camera.Distance,
                camera.FovDegrees, camera.OrthoSize,
                camera.NearPlane, camera.FarPlane);
            File.WriteAllText(StatePath, JsonSerializer.Serialize(state));
        }
        catch
        {
        }
    }

    private static float Finite(float value) => float.IsFinite(value) ? value : 0.0f;

    private static float Clamp(float value, float min, float max, float fallback)
        => float.IsFinite(value) ? Math.Clamp(value, min, max) : fallback;
}
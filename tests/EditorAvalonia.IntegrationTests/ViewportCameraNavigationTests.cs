using System;
using System.IO;
using System.Numerics;
using AvaloniaEditor.Viewport;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EditorAvalonia.IntegrationTests;

[TestClass]
public sealed class ViewportCameraNavigationTests
{
    private string _previousPath = string.Empty;
    private string? _previousEnv;

    [TestInitialize]
    public void Initialize()
    {
        _previousEnv = Environment.GetEnvironmentVariable(
            "AVALONIA_VIEWPORT_CAMERA_PATH");
        _previousPath = Path.Combine(Path.GetTempPath(),
            "vp2_camera_" + Guid.NewGuid().ToString("N") + ".json");
        Environment.SetEnvironmentVariable(
            "AVALONIA_VIEWPORT_CAMERA_PATH", _previousPath);
    }

    [TestCleanup]
    public void Cleanup()
    {
        Environment.SetEnvironmentVariable(
            "AVALONIA_VIEWPORT_CAMERA_PATH", _previousEnv);
        try { if (File.Exists(_previousPath)) File.Delete(_previousPath); }
        catch { }
    }

    [TestMethod]
    public void FrameCenterUpdatesFocusAndDistance()
    {
        var camera = Default();
        var framed = ViewportCameraCommands.FrameCenter(camera, 3, -2, 7, 4);
        Assert.AreEqual(3.0f, framed.FocusX);
        Assert.AreEqual(-2.0f, framed.FocusY);
        Assert.AreEqual(7.0f, framed.FocusZ);
        Assert.IsTrue(framed.Distance > 4.0f);
        Assert.AreEqual(camera.Yaw, framed.Yaw);
        Assert.AreEqual(camera.Projection, framed.Projection);
    }

    [TestMethod]
    public void StandardViewsSetExpectedAngles()
    {
        var camera = Default() with { Yaw = 12, Pitch = 8 };
        Assert.AreEqual(-90.0f,
            ViewportCameraCommands.StandardView(camera, ViewportStandardView.Front).Yaw);
        Assert.AreEqual(90.0f,
            ViewportCameraCommands.StandardView(camera, ViewportStandardView.Back).Yaw);
        Assert.AreEqual(180.0f,
            ViewportCameraCommands.StandardView(camera, ViewportStandardView.Left).Yaw);
        Assert.AreEqual(0.0f,
            ViewportCameraCommands.StandardView(camera, ViewportStandardView.Right).Yaw);
        Assert.AreEqual(-89.0f,
            ViewportCameraCommands.StandardView(camera, ViewportStandardView.Top).Pitch);
        Assert.AreEqual(89.0f,
            ViewportCameraCommands.StandardView(camera, ViewportStandardView.Bottom).Pitch);
        Assert.AreEqual(-45.0f,
            ViewportCameraCommands.StandardView(camera, ViewportStandardView.Isometric).Yaw);
    }

    [TestMethod]
    public void ToggleProjectionAlternatesWithoutChangingCameraTarget()
    {
        var camera = Default();
        var ortho = ViewportCameraCommands.ToggleProjection(camera);
        Assert.AreEqual(ViewportProjection.Orthographic, ortho.Projection);
        Assert.AreEqual(camera.FocusX, ortho.FocusX);
        Assert.AreEqual(camera.Distance, ortho.Distance);
        Assert.AreEqual(ViewportProjection.Perspective,
            ViewportCameraCommands.ToggleProjection(ortho).Projection);
    }

    [TestMethod]
    public void TransformCompositionUsesParentRotationAndScale()
    {
        var parent = new ViewportWorldTransform(
            new Vector3(10, 0, 0),
            Quaternion.CreateFromAxisAngle(Vector3.UnitY, MathF.PI / 2),
            new Vector3(2, 1, 1));
        var child = ViewportTransformMath.Compose(parent, new float[]
        {
            1, 0, 0, 0, 0, 0, 1, 1, 1,
        });
        Assert.AreEqual(10.0f, child.Position.X, 1e-4f);
        Assert.AreEqual(0.0f, child.Position.Y, 1e-4f);
        Assert.AreEqual(-2.0f, child.Position.Z, 1e-4f);
        Assert.AreEqual(2.0f, child.Scale.X, 1e-4f);
    }

    [TestMethod]
    public void CameraStateStoreRoundTrips()
    {
        var camera = Default() with
        {
            Projection = ViewportProjection.Orthographic,
            FocusX = 2.5f,
            FocusY = -1.0f,
            FocusZ = 3.5f,
            Yaw = -45.0f,
            Pitch = -35.0f,
            Distance = 14.0f,
            OrthoSize = 7.5f,
        };
        ViewportCameraStateStore.Save(camera);
        var loaded = ViewportCameraStateStore.Load();
        Assert.IsNotNull(loaded);
        Assert.AreEqual(camera.Projection, loaded.Value.Projection);
        Assert.AreEqual(camera.FocusX, loaded.Value.FocusX);
        Assert.AreEqual(camera.FocusY, loaded.Value.FocusY);
        Assert.AreEqual(camera.FocusZ, loaded.Value.FocusZ);
        Assert.AreEqual(camera.Yaw, loaded.Value.Yaw);
        Assert.AreEqual(camera.Pitch, loaded.Value.Pitch);
        Assert.AreEqual(camera.Distance, loaded.Value.Distance);
        Assert.AreEqual(camera.OrthoSize, loaded.Value.OrthoSize);
    }

    [TestMethod]
    public void CameraStateStoreClampsInvalidValues()
    {
        File.WriteAllText(_previousPath, """
        {"Projection":1,"FocusX":0,"FocusY":0,"FocusZ":0,
         "Yaw":0,"Pitch":0,"Distance":-5,
         "FovDegrees":0,"OrthoSize":0,
         "NearPlane":2,"FarPlane":1}
        """);
        var loaded = ViewportCameraStateStore.Load();
        Assert.IsNotNull(loaded);
        Assert.IsTrue(loaded.Value.Distance > 0);
        Assert.IsTrue(loaded.Value.FovDegrees >= 1);
        Assert.IsTrue(loaded.Value.OrthoSize > 0);
        Assert.IsTrue(loaded.Value.FarPlane > loaded.Value.NearPlane);
    }

    private static ViewportCameraState Default()
        => new(ViewportProjection.Perspective, 0, 0, 0, 0, 0, 10,
               60, 5, 0.1f, 1000);
}
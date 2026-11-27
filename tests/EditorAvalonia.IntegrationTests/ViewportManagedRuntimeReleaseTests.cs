using System;
using System.IO;
using System.Runtime.InteropServices;
using AvaloniaEditor.Native;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EditorAvalonia.IntegrationTests;

[TestClass]
public sealed class ViewportManagedRuntimeReleaseTests
{
    private string _root = string.Empty;
    private string? _previousDirectory;
    private IntPtr _host = IntPtr.Zero;

    [TestInitialize]
    public void Initialize()
    {
        Assert.AreEqual(1, EditorBridgeApi.EditorBridge_RegisterMainThread());
        _previousDirectory = Directory.GetCurrentDirectory();
        Directory.SetCurrentDirectory(LocateRepoRoot());
        _root = Path.Combine(Path.GetTempPath(),
            "engine_vp_managed_" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(Path.Combine(_root, "assets", "gp01"));
        File.WriteAllText(Path.Combine(_root, "assets", "gp01", "manifest.json"),
            "{\"version\":1,\"assets\":[]}");
        File.WriteAllText(Path.Combine(_root, "assets", "gp01", "Main.scene"),
            "{\"format\":\"engine.scene\",\"version\":1,\"entities\":[]}");

        var result = new EditorBridgeApi.RuntimeResult();
        _host = EditorBridgeApi.EngineHost_Create(ref result);
        Assert.AreNotEqual(IntPtr.Zero, _host);
        Assert.AreEqual(0, EditorBridgeApi.EngineHost_OpenProjectRooted(
            _host, _root, "assets/gp01/manifest.json", "assets/gp01/Main.scene",
            ref result));
        Assert.AreEqual(0, EditorBridgeApi.EngineHost_PumpOneFrame(
            _host, 0.016f, ref result));
    }

    [TestCleanup]
    public void Cleanup()
    {
        if (_host != IntPtr.Zero)
        {
            var result = new EditorBridgeApi.RuntimeResult();
            EditorBridgeApi.EngineHost_Shutdown(_host, ref result);
            EditorBridgeApi.EngineHost_Destroy(_host);
            _host = IntPtr.Zero;
        }
        try
        {
            if (!string.IsNullOrEmpty(_root)) Directory.Delete(_root, true);
        }
        catch { }
        if (!string.IsNullOrEmpty(_previousDirectory))
            Directory.SetCurrentDirectory(_previousDirectory);
    }

    private static string LocateRepoRoot()
    {
        var dir = new DirectoryInfo(AppContext.BaseDirectory);
        for (; dir is not null; dir = dir.Parent)
        {
            if (File.Exists(Path.Combine(dir.FullName, "editor_avalonia",
                    "AvaloniaEditor.csproj")))
                return dir.FullName;
        }
        throw new InvalidOperationException("repo root not found");
    }

    [TestMethod]
    public void ManagedCameraSetGetLatestWinsAndPublishedState()
    {
        var initial = new EditorBridgeApi.EditorCameraState
        {
            StructSize = (uint)Marshal.SizeOf<EditorBridgeApi.EditorCameraState>()
        };
        Assert.AreEqual(0, EditorBridgeApi.EngineHost_GetEditorCameraState(
            _host, ref initial));

        var perspective = MakeState(0, 55.0f, 17.0f, 0.2f, 500.0f, 0.5f, 0.25f);
        Assert.AreEqual(0, EditorBridgeApi.EngineHost_SetEditorCameraState(
            _host, ref perspective));

        var beforePump = new EditorBridgeApi.EditorCameraState
        {
            StructSize = (uint)Marshal.SizeOf<EditorBridgeApi.EditorCameraState>()
        };
        Assert.AreEqual(0, EditorBridgeApi.EngineHost_GetEditorCameraState(
            _host, ref beforePump));
        Assert.AreEqual(initial.StateRevision, beforePump.StateRevision,
            "GET must not publish the pending camera request");

        var pumpResult = InitializedResult();
        Assert.AreEqual(0, EditorBridgeApi.EngineHost_PumpOneFrame(
            _host, 0.016f, ref pumpResult));
        var applied = ReadCamera();
        Assert.AreEqual(0, applied.Projection);
        Assert.AreEqual(12.0f, applied.Distance, 1e-3f);
        Assert.AreEqual(55.0f, applied.FieldOfView, 1e-3f);
        Assert.AreEqual(0.2f, applied.NearPlane, 1e-3f);
        Assert.AreEqual(500.0f, applied.FarPlane, 1e-3f);
        Assert.IsTrue(applied.StateRevision > initial.StateRevision);

        var ortho = MakeState(1, 60.0f, 9.5f, 0.05f, 200.0f, 0.75f, 0.25f);
        var latest = MakeState(1, 60.0f, 13.25f, 0.05f, 200.0f, 0.75f, 0.25f);
        Assert.AreEqual(0, EditorBridgeApi.EngineHost_SetEditorCameraState(
            _host, ref ortho));
        Assert.AreEqual(0, EditorBridgeApi.EngineHost_SetEditorCameraState(
            _host, ref latest));
        var latestPump = InitializedResult();
        Assert.AreEqual(0, EditorBridgeApi.EngineHost_PumpOneFrame(
            _host, 0.016f, ref latestPump));

        var final = ReadCamera();
        Assert.AreEqual(1, final.Projection);
        Assert.AreEqual(13.25f, final.OrthographicSize, 1e-3f);
        Assert.AreEqual(0.75f, final.Yaw, 1e-3f);
        Assert.IsTrue(final.StateRevision > applied.StateRevision);

        var repeat = ReadCamera();
        Assert.AreEqual(final.StateRevision, repeat.StateRevision,
            "GET must not mutate or resubmit camera state");
    }

    [TestMethod]
    public void ManagedPickLifecycleProducesOneFetchableResult()
    {
        var request = new EditorBridgeApi.RuntimeResult();
        float[] xy = { 12.0f, 34.0f };
        int editId = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.EngineHostOpPick, 0, 0,
            null, null, null, xy, ref request);
        Assert.IsTrue(editId > 0);
        Assert.AreEqual(EditorBridgeApi.EngineHostStatusEditAccepted, request.Status);
        Assert.IsTrue(request.OperationId > 0);

        var frame = new EditorBridgeApi.RuntimeResult();
        Assert.AreEqual(0, EditorBridgeApi.EngineHost_PumpOneFrame(
            _host, 0.016f, ref frame));

        var buffer = new byte[EditorBridgeApi.EngineHostPickPacketBytes];
        var fetch = new EditorBridgeApi.RuntimeResult();
        Assert.IsTrue(EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.EngineHostOpPick, 0, null, null, null,
            buffer, buffer.Length, ref fetch) >= 0);
        var packet = DecodePick(buffer);
        Assert.AreEqual((uint)buffer.Length, packet.StructSize);
        Assert.AreEqual(request.OperationId, packet.RequestId);
        Assert.IsTrue(packet.FrameId > 0);
        Assert.IsTrue(packet.Status is EditorBridgeApi.EngineHostPickHit
                      or EditorBridgeApi.EngineHostPickNoHit);

        var second = new EditorBridgeApi.RuntimeResult();
        Assert.IsTrue(EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.EngineHostOpPick, 0, null, null, null,
            buffer, buffer.Length, ref second) < 0,
            "a pick request publishes exactly one fetchable result");
    }

    private static EditorBridgeApi.EditorCameraState MakeState(
        int projection, float fov, float orthoSize, float near, float far,
        float yaw, float pitch)
    {
        return new EditorBridgeApi.EditorCameraState
        {
            StructSize = (uint)Marshal.SizeOf<EditorBridgeApi.EditorCameraState>(),
            Projection = projection,
            PositionX = 10.0f,
            PositionY = 20.0f,
            PositionZ = 30.0f,
            FocusX = 1.0f,
            FocusY = 2.0f,
            FocusZ = 3.0f,
            Yaw = yaw,
            Pitch = pitch,
            Distance = 12.0f,
            FieldOfView = fov,
            OrthographicSize = orthoSize,
            NearPlane = near,
            FarPlane = far,
        };
    }

    private EditorBridgeApi.EditorCameraState ReadCamera()
    {
        var state = new EditorBridgeApi.EditorCameraState
        {
            StructSize = (uint)Marshal.SizeOf<EditorBridgeApi.EditorCameraState>()
        };
        Assert.AreEqual(0, EditorBridgeApi.EngineHost_GetEditorCameraState(
            _host, ref state));
        return state;
    }

    private static EditorBridgeApi.RuntimeResult InitializedResult() =>
        new() { StructSize = (uint)Marshal.SizeOf<EditorBridgeApi.RuntimeResult>() };

    private static EditorBridgeApi.PickResultPacket DecodePick(byte[] bytes)
    {
        GCHandle handle = GCHandle.Alloc(bytes, GCHandleType.Pinned);
        try
        {
            return Marshal.PtrToStructure<EditorBridgeApi.PickResultPacket>(
                handle.AddrOfPinnedObject());
        }
        finally
        {
            handle.Free();
        }
    }
}
using System;
using System.Runtime.InteropServices;
using AvaloniaEditor.Native;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EditorAvalonia.IntegrationTests;

[TestClass]
public sealed class ViewportCameraAbiTests
{
    [TestMethod]
    public void CameraStateLayoutIsStable()
    {
        Assert.AreEqual(68, Marshal.SizeOf<EditorBridgeApi.EditorCameraState>());
        Assert.AreEqual(0, Marshal.OffsetOf<EditorBridgeApi.EditorCameraState>(
            nameof(EditorBridgeApi.EditorCameraState.StructSize)).ToInt32());
        Assert.AreEqual(4, Marshal.OffsetOf<EditorBridgeApi.EditorCameraState>(
            nameof(EditorBridgeApi.EditorCameraState.StateRevision)).ToInt32());
        Assert.AreEqual(8, Marshal.OffsetOf<EditorBridgeApi.EditorCameraState>(
            nameof(EditorBridgeApi.EditorCameraState.Projection)).ToInt32());
        Assert.AreEqual(12, Marshal.OffsetOf<EditorBridgeApi.EditorCameraState>(
            nameof(EditorBridgeApi.EditorCameraState.PositionX)).ToInt32());
        Assert.AreEqual(24, Marshal.OffsetOf<EditorBridgeApi.EditorCameraState>(
            nameof(EditorBridgeApi.EditorCameraState.FocusX)).ToInt32());
        Assert.AreEqual(36, Marshal.OffsetOf<EditorBridgeApi.EditorCameraState>(
            nameof(EditorBridgeApi.EditorCameraState.Yaw)).ToInt32());
        Assert.AreEqual(48, Marshal.OffsetOf<EditorBridgeApi.EditorCameraState>(
            nameof(EditorBridgeApi.EditorCameraState.FieldOfView)).ToInt32());
        Assert.AreEqual(56, Marshal.OffsetOf<EditorBridgeApi.EditorCameraState>(
            nameof(EditorBridgeApi.EditorCameraState.NearPlane)).ToInt32());
        Assert.AreEqual(60, Marshal.OffsetOf<EditorBridgeApi.EditorCameraState>(
            nameof(EditorBridgeApi.EditorCameraState.FarPlane)).ToInt32());
        Assert.AreEqual(64, Marshal.OffsetOf<EditorBridgeApi.EditorCameraState>(
            nameof(EditorBridgeApi.EditorCameraState.Roll)).ToInt32());
        Assert.AreEqual((1 << 16) | 32, EditorBridgeApi.EngineHostExpectedVersion);
    }

    [TestMethod]
    public void ViewportPickDetailLayoutIsStable()
    {
        Assert.AreEqual(64, Marshal.SizeOf<EditorBridgeApi.ViewportPickDetailV1>());
        Assert.AreEqual(24, Marshal.OffsetOf<EditorBridgeApi.ViewportPickDetailV1>(
            nameof(EditorBridgeApi.ViewportPickDetailV1.HitX)).ToInt32());
        Assert.AreEqual(36, Marshal.OffsetOf<EditorBridgeApi.ViewportPickDetailV1>(
            nameof(EditorBridgeApi.ViewportPickDetailV1.NormalX)).ToInt32());
        Assert.AreEqual(52, Marshal.OffsetOf<EditorBridgeApi.ViewportPickDetailV1>(
            nameof(EditorBridgeApi.ViewportPickDetailV1.Valid)).ToInt32());
    }

    [TestMethod]
    public void ViewportSnapDetailLayoutIsStable()
    {
        Assert.AreEqual(128, Marshal.SizeOf<EditorBridgeApi.ViewportSnapDetailV1>());
        Assert.AreEqual(48, Marshal.OffsetOf<EditorBridgeApi.ViewportSnapDetailV1>(
            nameof(EditorBridgeApi.ViewportSnapDetailV1.VertexX)).ToInt32());
        Assert.AreEqual(60, Marshal.OffsetOf<EditorBridgeApi.ViewportSnapDetailV1>(
            nameof(EditorBridgeApi.ViewportSnapDetailV1.EdgeAX)).ToInt32());
        Assert.AreEqual(84, Marshal.OffsetOf<EditorBridgeApi.ViewportSnapDetailV1>(
            nameof(EditorBridgeApi.ViewportSnapDetailV1.FaceX)).ToInt32());
        Assert.AreEqual(100, Marshal.OffsetOf<EditorBridgeApi.ViewportSnapDetailV1>(
            nameof(EditorBridgeApi.ViewportSnapDetailV1.SnapKind)).ToInt32());
    }

    [TestMethod]
    public void RegionPickAbiLayoutIsStable()
    {
        Assert.AreEqual(64, Marshal.SizeOf<EditorBridgeApi.RegionPickResultHeader>());
        Assert.AreEqual(8, Marshal.SizeOf<EditorBridgeApi.RegionPickEntity>());
        Assert.AreEqual(0, Marshal.OffsetOf<EditorBridgeApi.RegionPickResultHeader>(
            nameof(EditorBridgeApi.RegionPickResultHeader.StructSize)).ToInt32());
        Assert.AreEqual(4, Marshal.OffsetOf<EditorBridgeApi.RegionPickResultHeader>(
            nameof(EditorBridgeApi.RegionPickResultHeader.Version)).ToInt32());
        Assert.AreEqual(8, Marshal.OffsetOf<EditorBridgeApi.RegionPickResultHeader>(
            nameof(EditorBridgeApi.RegionPickResultHeader.RequestSequence)).ToInt32());
        Assert.AreEqual(16, Marshal.OffsetOf<EditorBridgeApi.RegionPickResultHeader>(
            nameof(EditorBridgeApi.RegionPickResultHeader.ViewportId)).ToInt32());
        Assert.AreEqual(24, Marshal.OffsetOf<EditorBridgeApi.RegionPickResultHeader>(
            nameof(EditorBridgeApi.RegionPickResultHeader.FrameId)).ToInt32());
        Assert.AreEqual(32, Marshal.OffsetOf<EditorBridgeApi.RegionPickResultHeader>(
            nameof(EditorBridgeApi.RegionPickResultHeader.SurfaceGeneration)).ToInt32());
        Assert.AreEqual(40, Marshal.OffsetOf<EditorBridgeApi.RegionPickResultHeader>(
            nameof(EditorBridgeApi.RegionPickResultHeader.SceneGeneration)).ToInt32());
        Assert.AreEqual(48, Marshal.OffsetOf<EditorBridgeApi.RegionPickResultHeader>(
            nameof(EditorBridgeApi.RegionPickResultHeader.Status)).ToInt32());
        Assert.AreEqual(52, Marshal.OffsetOf<EditorBridgeApi.RegionPickResultHeader>(
            nameof(EditorBridgeApi.RegionPickResultHeader.TotalCount)).ToInt32());
        Assert.AreEqual(56, Marshal.OffsetOf<EditorBridgeApi.RegionPickResultHeader>(
            nameof(EditorBridgeApi.RegionPickResultHeader.WrittenCount)).ToInt32());
        Assert.AreEqual(60, Marshal.OffsetOf<EditorBridgeApi.RegionPickResultHeader>(
            nameof(EditorBridgeApi.RegionPickResultHeader.Reserved)).ToInt32());
        Assert.AreEqual(75, EditorBridgeApi.EngineHostOpFetchViewportRegionPickResult);
        Assert.AreEqual(76, EditorBridgeApi.EngineHostOpSetViewportGrid);
        Assert.AreEqual(77, EditorBridgeApi.EngineHostOpSetViewportOverlays);
        Assert.AreEqual(78, EditorBridgeApi.EngineHostOpSetViewMode);
        Assert.AreEqual(79, EditorBridgeApi.EngineHostOpGetViewMode);
        Assert.AreEqual(80, EditorBridgeApi.EngineHostOpGetDrawCalls);
        Assert.AreEqual(81, EditorBridgeApi.EngineHostOpSetFlySpeed);
        Assert.AreEqual(82, EditorBridgeApi.EngineHostOpGetFlySpeed);
        Assert.AreEqual(83, EditorBridgeApi.EngineHostOpApplySceneProjection);
        Assert.AreEqual(84, EditorBridgeApi.EngineHostOpGetRenderFrameMetadata);
        Assert.AreEqual(85, EditorBridgeApi.EngineHostOpGetSceneProjectionState);
        Assert.AreEqual(86, EditorBridgeApi.EngineHostOpSetGameView);
        Assert.AreEqual(87, EditorBridgeApi.EngineHostOpGetGameViewFrame);
        Assert.AreEqual(88, EditorBridgeApi.EngineHostOpGetRuntimeGameCamera);
        Assert.AreEqual(89, EditorBridgeApi.EngineHostOpGetTransportState);
        Assert.AreEqual(90, EditorBridgeApi.EngineHostOpSetPresentationSurface);
        Assert.AreEqual(91, EditorBridgeApi.EngineHostOpGetPresentationSurfaceState);
        Assert.AreEqual(92, EditorBridgeApi.EngineHostOpCount);
        Assert.AreEqual(32, EditorBridgeApi.EngineHostPickPacketBytes);
        Assert.AreEqual(1, EditorBridgeApi.EngineHostPickArgRegion);
        Assert.AreEqual(4096, EditorBridgeApi.EngineHostRegionPickMaxEntities);
    }
}
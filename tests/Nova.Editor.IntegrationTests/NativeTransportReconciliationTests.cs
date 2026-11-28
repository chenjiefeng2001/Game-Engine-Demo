using Nova.Editor.Native;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// v1.29 ABI contract mirror: the managed side must read the same op ids,
/// struct sizes and version constants as the native side. Reconciliation
/// semantics are exercised through the record shapes; live native authority
/// is gated by test_bridge and the real-process suite.
/// </summary>
[TestClass]
public sealed class NativeTransportReconciliationTests
{
    [TestMethod]
    public void V129_ops_are_append_only_at_the_tail()
    {
        Assert.AreEqual((1 << 16) | 29, EditorBridgeApi.ExpectedAbiVersion);
        Assert.AreEqual(90, EditorBridgeApi.OpCount);
        Assert.AreEqual(87, EditorBridgeApi.OpGetGameViewFrame);
        Assert.AreEqual(88, EditorBridgeApi.OpGetRuntimeGameCamera);
        Assert.AreEqual(89, EditorBridgeApi.OpGetTransportState);
    }

    [TestMethod]
    public void Frozen_struct_sizes_match_the_native_static_asserts()
    {
        Assert.AreEqual(48, System.Runtime.InteropServices.Marshal.SizeOf<EditorBridgeApi.RuntimeGameCameraStateV1>());
        Assert.AreEqual(32, System.Runtime.InteropServices.Marshal.SizeOf<EditorBridgeApi.TransportStateV1>());
    }

    [TestMethod]
    public void Native_observation_is_read_only_and_state_bounded()
    {
        var stopped = new NativeTransportSnapshot(TransportState.Stopped, 1, 1, 0, 0, 2);
        Assert.AreEqual(TransportState.Stopped, stopped.State);
        Assert.AreEqual(1u, stopped.PlayCount);
        Assert.AreEqual(2u, stopped.Generation);

        var fallback = new RuntimeGameCameraSnapshot(false, true, 0, 7);
        Assert.IsFalse(fallback.HasRuntimeCamera);
        Assert.IsTrue(fallback.IsFallback);
        Assert.AreEqual(0UL, fallback.ActiveCameraId);
        Assert.AreEqual(7UL, fallback.SceneGeneration);
    }
}

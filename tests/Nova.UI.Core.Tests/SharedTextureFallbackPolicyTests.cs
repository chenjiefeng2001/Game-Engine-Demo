using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Tests;

[TestClass]
public sealed class SharedTextureFallbackPolicyTests
{
    private static SharedTextureRouteInput Input(
        bool capability = true,
        bool producerAvailable = true,
        bool snapshotUsable = true,
        uint status = 0,
        uint generation = 1,
        bool presenterReady = false,
        bool presenterFailed = false)
        => new(capability, producerAvailable, snapshotUsable, status,
            generation, presenterReady, presenterFailed);

    [TestMethod]
    public void Unsupported_capability_always_falls_back_to_readback()
    {
        var tracker = new SharedTextureFallbackTracker();
        var route = tracker.Evaluate(Input(capability: false));
        Assert.AreEqual(SharedTextureRouteDecision.FallbackReadback,
            route.Decision);
        Assert.AreEqual(SharedTextureRouteAction.None, route.Action);
        Assert.IsFalse(tracker.IsActive);
    }

    [TestMethod]
    public void Valid_snapshot_starts_presenter_then_uses_shared_texture()
    {
        var tracker = new SharedTextureFallbackTracker();
        var start = tracker.Evaluate(Input(presenterReady: false));
        Assert.AreEqual(SharedTextureRouteDecision.Wait, start.Decision);
        Assert.AreEqual(SharedTextureRouteAction.StartPresenter, start.Action);

        var use = tracker.Evaluate(Input(presenterReady: true));
        Assert.AreEqual(SharedTextureRouteDecision.UseSharedTexture,
            use.Decision);
        Assert.AreEqual(SharedTextureRouteAction.None, use.Action);
        tracker.NotifyPresented();
        Assert.IsTrue(tracker.IsActive);
    }

    [TestMethod]
    public void Device_lost_resets_presenter_and_falls_back_then_recovers_on_new_generation()
    {
        var tracker = new SharedTextureFallbackTracker();
        tracker.Evaluate(Input(presenterReady: true));
        tracker.NotifyPresented();
        Assert.IsTrue(tracker.IsActive);

        var lost = tracker.Evaluate(Input(
            producerAvailable: false, snapshotUsable: false, status: 2,
            generation: 3, presenterReady: true));
        Assert.AreEqual(SharedTextureRouteDecision.FallbackReadback,
            lost.Decision);
        Assert.AreEqual(SharedTextureRouteAction.ResetPresenter, lost.Action);
        Assert.IsTrue(lost.DeviceLost);
        Assert.IsTrue(tracker.DeviceLost);
        Assert.IsFalse(tracker.IsActive);

        // Repeated polls of the same lost generation do not re-trigger resets.
        var lostAgain = tracker.Evaluate(Input(
            producerAvailable: false, snapshotUsable: false, status: 2,
            generation: 3, presenterReady: false));
        Assert.AreEqual(SharedTextureRouteDecision.FallbackReadback,
            lostAgain.Decision);
        Assert.AreEqual(SharedTextureRouteAction.None, lostAgain.Action);
        Assert.IsTrue(lostAgain.DeviceLost);

        // A new producer generation is instantly usable again.
        var recovered = tracker.Evaluate(Input(
            generation: 4, presenterReady: false));
        Assert.AreEqual(SharedTextureRouteDecision.Wait,
            recovered.Decision);
        Assert.AreEqual(SharedTextureRouteAction.StartPresenter,
            recovered.Action);
        Assert.IsFalse(recovered.DeviceLost);
        Assert.IsFalse(tracker.DeviceLost);

        var use = tracker.Evaluate(Input(generation: 4, presenterReady: true));
        Assert.AreEqual(SharedTextureRouteDecision.UseSharedTexture,
            use.Decision);
    }

    [TestMethod]
    public void Presenter_fault_disables_gpu_until_session_reset()
    {
        var tracker = new SharedTextureFallbackTracker();
        var fault = tracker.Evaluate(Input(presenterFailed: true));
        Assert.AreEqual(SharedTextureRouteDecision.DisableSharedTexture,
            fault.Decision);
        Assert.AreEqual(SharedTextureRouteAction.DisablePresenter,
            fault.Action);
        Assert.IsTrue(tracker.IsDisabled);

        var later = tracker.Evaluate(Input(presenterReady: true));
        Assert.AreEqual(SharedTextureRouteDecision.FallbackReadback,
            later.Decision);
        Assert.AreEqual(SharedTextureRouteAction.None, later.Action);

        tracker.ResetForNewSession();
        Assert.IsFalse(tracker.IsDisabled);
        var restarted = tracker.Evaluate(Input(presenterReady: false));
        Assert.AreEqual(SharedTextureRouteAction.StartPresenter,
            restarted.Action);
    }

    [TestMethod]
    public void Unusable_snapshot_resets_active_presenter_and_allows_retry()
    {
        var tracker = new SharedTextureFallbackTracker();
        tracker.Evaluate(Input(presenterReady: true));
        tracker.NotifyPresented();
        var fallback = tracker.Evaluate(Input(
            snapshotUsable: false, status: 1, generation: 1,
            presenterReady: true));
        Assert.AreEqual(SharedTextureRouteDecision.FallbackReadback,
            fallback.Decision);
        Assert.AreEqual(SharedTextureRouteAction.ResetPresenter,
            fallback.Action);
        Assert.IsFalse(fallback.DeviceLost);
        Assert.IsFalse(tracker.IsActive);

        var retry = tracker.Evaluate(Input(
            snapshotUsable: true, generation: 1, presenterReady: false));
        Assert.AreEqual(SharedTextureRouteAction.StartPresenter,
            retry.Action);
    }
}

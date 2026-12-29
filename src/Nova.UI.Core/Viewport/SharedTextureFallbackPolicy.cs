namespace Nova.UI.Core.Viewport;

/// <summary>Route decision for one presentation tick.</summary>
public enum SharedTextureRouteDecision
{
    Wait,
    UseSharedTexture,
    FallbackReadback,
    DisableSharedTexture,
}

/// <summary>Side effect the view must apply for a route decision.</summary>
public enum SharedTextureRouteAction
{
    None,
    StartPresenter,
    ResetPresenter,
    DisablePresenter,
}

public readonly record struct SharedTextureRouteInput(
    bool CapabilitySupported,
    bool ProducerAvailable,
    bool SnapshotUsable,
    uint Status,
    uint Generation,
    bool PresenterReady,
    bool PresenterFailed);

public readonly record struct SharedTextureRouteResult(
    SharedTextureRouteDecision Decision,
    SharedTextureRouteAction Action,
    bool DeviceLost,
    string Reason);

/// <summary>
/// Pure shared-texture routing and device-lost fallback policy (U3.1).
/// Device-lost reports (status 2) and presenter faults always keep the CPU
/// RGBA readback path alive; a device-lost producer is retried automatically
/// once a newer generation publishes a usable snapshot, while a presenter
/// fault disables the GPU path until an explicit session reset.
/// </summary>
public sealed class SharedTextureFallbackTracker
{
    public const uint StatusDeviceLost = 2;

    private bool _disabled;
    private bool _active;
    private bool _deviceLost;
    private uint _lostGeneration;
    private bool _lostResetIssued;

    public bool IsDisabled => _disabled;
    public bool IsActive => _active;
    public bool DeviceLost => _deviceLost;
    public uint LostGeneration => _lostGeneration;

    public SharedTextureRouteResult Evaluate(in SharedTextureRouteInput input)
    {
        if (_disabled)
        {
            _active = false;
            return new SharedTextureRouteResult(
                SharedTextureRouteDecision.FallbackReadback,
                SharedTextureRouteAction.None, false,
                "shared texture disabled after presenter fault");
        }
        if (!input.CapabilitySupported)
        {
            _active = false;
            return new SharedTextureRouteResult(
                SharedTextureRouteDecision.FallbackReadback,
                SharedTextureRouteAction.None, false,
                "shared texture capability unsupported");
        }
        if (input.PresenterFailed)
        {
            _disabled = true;
            _active = false;
            return new SharedTextureRouteResult(
                SharedTextureRouteDecision.DisableSharedTexture,
                SharedTextureRouteAction.DisablePresenter, _deviceLost,
                "shared texture presenter failed");
        }

        if (input.Status == StatusDeviceLost)
        {
            var firstReport = !_deviceLost || _lostGeneration != input.Generation;
            _deviceLost = true;
            _lostGeneration = input.Generation;
            _active = false;
            SharedTextureRouteAction action = SharedTextureRouteAction.None;
            if (firstReport || (!_lostResetIssued && input.PresenterReady))
            {
                _lostResetIssued = true;
                action = SharedTextureRouteAction.ResetPresenter;
            }
            return new SharedTextureRouteResult(
                SharedTextureRouteDecision.FallbackReadback, action, true,
                "shared texture device lost; using readback");
        }

        if (_deviceLost && input.Generation != _lostGeneration)
        {
            _deviceLost = false;
            _lostResetIssued = false;
        }

        if (!input.SnapshotUsable)
        {
            var needsReset = _active || input.PresenterReady;
            _active = false;
            return new SharedTextureRouteResult(
                SharedTextureRouteDecision.FallbackReadback,
                needsReset
                    ? SharedTextureRouteAction.ResetPresenter
                    : SharedTextureRouteAction.None,
                _deviceLost,
                input.ProducerAvailable
                    ? "shared texture has no published frame"
                    : "producer unavailable; using readback");
        }

        if (_deviceLost && input.Generation == _lostGeneration)
        {
            // A usable snapshot from the lost generation is impossible by
            // contract; keep fail-closed to CPU until the generation changes.
            _active = false;
            return new SharedTextureRouteResult(
                SharedTextureRouteDecision.FallbackReadback,
                SharedTextureRouteAction.None, true,
                "shared texture generation marked lost");
        }
        _deviceLost = false;
        _lostResetIssued = false;

        if (!input.PresenterReady)
        {
            _active = false;
            return new SharedTextureRouteResult(
                SharedTextureRouteDecision.Wait,
                SharedTextureRouteAction.StartPresenter, false,
                "starting shared texture presenter");
        }
        return new SharedTextureRouteResult(
            SharedTextureRouteDecision.UseSharedTexture,
            SharedTextureRouteAction.None, false,
            "shared texture ready");
    }

    public void NotifyPresented() => _active = true;

    public void NotifyPresenterFault()
    {
        _disabled = true;
        _active = false;
    }

    public void NotifyReset()
    {
        _active = false;
    }

    public void ResetForNewSession()
    {
        _disabled = false;
        _active = false;
        _deviceLost = false;
        _lostGeneration = 0;
        _lostResetIssued = false;
    }
}

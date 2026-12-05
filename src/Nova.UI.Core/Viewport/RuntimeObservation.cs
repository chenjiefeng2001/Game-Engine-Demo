namespace Nova.UI.Core.Viewport;

/// <summary>
/// v1.29: native runtime Game Camera binding for the PiP surface.
/// </summary>
public readonly record struct RuntimeGameCameraSnapshot(
    bool HasRuntimeCamera,
    bool IsFallback,
    ulong ActiveCameraId,
    ulong SceneGeneration);

/// <summary>
/// v1.29: native-authoritative transport observation. The managed state
/// machine reconciles against this instead of only inferring its own state.
/// </summary>
public readonly record struct NativeTransportSnapshot(
    TransportState State,
    uint PlayCount,
    uint StopCount,
    uint PauseCount,
    uint StepCount,
    uint Generation);

/// <summary>
/// v1.33: GPU shared-texture capability probe. <see cref="Available"/> false
/// with <see cref="Status"/> 1 means the native path has no interop producer,
/// and the managed presenter must keep consuming RGBA readback frames.
/// </summary>
public readonly record struct PresentationSharedTextureSnapshot(
    uint Backend,
    bool Available,
    ulong Handle,
    uint Width,
    uint Height,
    uint Format,
    uint Generation,
    ulong FrameId,
    uint Status);

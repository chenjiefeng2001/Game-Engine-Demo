using Nova.Editor.Services;
using Nova.Editor.Services.Viewport;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Views.Viewport;

/// <summary>
/// Camera snapshot read/write adapter for the active viewport pane. Extracted
/// from the scene viewport view-model so active-slot routing to the native
/// frame source has one focused owner.
/// </summary>
public sealed class ViewportCameraController
{
    private readonly EditorWorkspace _workspace;
    private readonly Func<int> _activeViewportSlot;

    public ViewportCameraController(
        EditorWorkspace workspace, Func<int> activeViewportSlot)
    {
        _workspace = workspace ?? throw new ArgumentNullException(nameof(workspace));
        _activeViewportSlot = activeViewportSlot ??
            throw new ArgumentNullException(nameof(activeViewportSlot));
    }

    public bool TryReadActiveCamera(out ViewportCameraState camera)
    {
        camera = default;
        if (_workspace.ViewportFrameSource is not { } source)
            return false;
        if (_activeViewportSlot() <= 1)
            return source.TryGetCamera(out camera);
        if (!source.TryGetViewportCameraSnapshot(_activeViewportSlot(),
                out var snapshot))
        {
            return false;
        }
        camera = SnapshotToCameraState(snapshot);
        return true;
    }

    public bool TryWriteActiveCamera(ViewportCameraState camera)
    {
        if (_workspace.ViewportFrameSource is not { } source)
            return false;
        if (_activeViewportSlot() <= 1)
            return source.TrySetCamera(camera);
        if (!source.TryGetViewportCameraSnapshot(_activeViewportSlot(),
                out var snapshot))
        {
            return false;
        }
        return source.TrySetViewportCameraSnapshot(_activeViewportSlot(),
            snapshot with
            {
                Projection = camera.Projection,
                FieldOfView = camera.FieldOfView,
                OrthographicSize = camera.OrthographicSize,
                Yaw = camera.Yaw,
                Pitch = camera.Pitch,
                Distance = camera.Distance,
                Roll = camera.Roll,
            });
    }

    public bool TryReadActiveCameraSnapshot(out ViewportCameraSnapshot snapshot)
    {
        snapshot = default;
        if (_workspace.ViewportFrameSource is not { } source)
            return false;
        return _activeViewportSlot() <= 1
            ? source.TryGetCameraSnapshot(out snapshot)
            : source.TryGetViewportCameraSnapshot(_activeViewportSlot(),
                out snapshot);
    }

    public bool TryWriteActiveCameraSnapshot(ViewportCameraSnapshot snapshot)
        => _workspace.ViewportFrameSource is { } source &&
           (_activeViewportSlot() <= 1
               ? source.TrySetCameraSnapshot(snapshot)
               : source.TrySetViewportCameraSnapshot(_activeViewportSlot(),
                   snapshot));

    public static ViewportCameraState SnapshotToCameraState(
        ViewportCameraSnapshot snapshot)
        => new(snapshot.Projection, snapshot.FieldOfView,
            snapshot.OrthographicSize, snapshot.Yaw, snapshot.Pitch,
            snapshot.Distance, snapshot.Roll);
}

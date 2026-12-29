using Avalonia;
using Avalonia.Platform;
using Avalonia.Rendering.Composition;
using Nova.UI.Avalonia.Viewport;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// Frame transport must not rebuild the writeable bitmap for every pump. The
/// reuse rule lives in one place so it can be verified without a GPU: only a
/// missing surface, a changed pixel size, or a changed render scaling forces a
/// new allocation.
/// </summary>
[TestClass]
public sealed class SceneFramePresenterTests
{
    [TestMethod]
    public void Viewport_frame_present_reuses_the_rgba_buffer_and_bitmap()
    {
        var size = new PixelSize(64, 32);

        // First frame: no surface exists yet, so one allocation is required.
        Assert.IsTrue(SceneFramePresenter.RequiresReallocation(
            null, 0d, size, 1.0d));

        // Same size and scaling: reuse in place, no allocation churn.
        Assert.IsFalse(SceneFramePresenter.RequiresReallocation(
            size, 1.0d, size, 1.0d));

        // A real resize or DPI move must allocate a matching surface.
        Assert.IsTrue(SceneFramePresenter.RequiresReallocation(
            size, 1.0d, new PixelSize(64, 40), 1.0d));
        Assert.IsTrue(SceneFramePresenter.RequiresReallocation(
            size, 1.0d, size, 1.5d));
    }

    [TestMethod]
    public void Payload_fits_accepts_the_packet_header_offset()
    {
        const int width = 64;
        const int height = 32;
        var packet = new byte[ViewportFrameCodec.HeaderBytes + width * height * 4];
        var frame = new ViewportFrame(
            1, width, height, packet, ViewportFrameCodec.HeaderBytes);

        Assert.IsTrue(SceneFramePresenter.PayloadFits(frame));

        // The presenter must not infer the payload length from the array: a
        // packet can be larger than the current frame, and an offset frame can
        // be shorter than a whole decoded buffer.
        var shortFrame = new ViewportFrame(
            2, width, height, packet, packet.Length - 1);
        Assert.IsFalse(SceneFramePresenter.PayloadFits(shortFrame));

        var negativeOffset = new ViewportFrame(3, width, height, packet, -1);
        Assert.IsFalse(SceneFramePresenter.PayloadFits(negativeOffset));
    }

    [TestMethod]
    public void Shared_texture_snapshot_requires_a_published_keyed_mutex_frame()
    {
        var published = new PresentationSharedTextureSnapshot(
            Backend: 3,
            Available: true,
            Handle: 0x1234,
            Width: 640,
            Height: 480,
            Format: 0,
            Generation: 1,
            FrameId: 7,
            Status: 0);

        Assert.IsTrue(SharedTexturePresenter.IsUsableSnapshot(published));

        // A producer that exists but has not published yet must not make the
        // presenter wait on key 1.
        Assert.IsFalse(SharedTexturePresenter.IsUsableSnapshot(
            published with { FrameId = 0 }));
        // Interop failure and a missing handle stay on the RGBA path.
        Assert.IsFalse(SharedTexturePresenter.IsUsableSnapshot(
            published with { Available = false }));
        Assert.IsFalse(SharedTexturePresenter.IsUsableSnapshot(
            published with { Status = 1 }));
        Assert.IsFalse(SharedTexturePresenter.IsUsableSnapshot(
            published with { Handle = 0 }));
        Assert.IsFalse(SharedTexturePresenter.IsUsableSnapshot(
            published with { Backend = 0 }));
        Assert.IsFalse(SharedTexturePresenter.IsUsableSnapshot(
            published with { Width = 0, Height = 0 }));
        Assert.IsFalse(SharedTexturePresenter.IsUsableSnapshot(
            published with { Format = 2 }));

        // The producer may export RGBA or BGRA, both map to a known external
        // image format.
        Assert.IsTrue(SharedTexturePresenter.IsUsableSnapshot(
            published with { Format = 1 }));
    }

    [TestMethod]
    public async Task Shared_texture_presenter_disposes_through_explicit_state_machine()
    {
        var presenter = new SharedTexturePresenter();
        Assert.AreEqual(SharedTexturePresenterState.Created, presenter.State);
        Assert.IsFalse(presenter.IsReady);

        var snapshot = new PresentationSharedTextureSnapshot(
            Backend: 3, Available: true, Handle: 0x1234,
            Width: 640, Height: 480, Format: 0, Generation: 1,
            FrameId: 7, Status: 0);
        Assert.IsFalse(presenter.TryPresent(snapshot, 1.0d));
        Assert.AreEqual(SharedTexturePresenterState.Created, presenter.State);

        await presenter.DisposeAsync();
        Assert.AreEqual(SharedTexturePresenterState.Disposed, presenter.State);
        Assert.IsFalse(presenter.IsReady);
        Assert.IsFalse(presenter.IsFailed);
        await presenter.DisposeAsync();
        Assert.AreEqual(SharedTexturePresenterState.Disposed, presenter.State);
    }

    [TestMethod]
    public void Shared_texture_import_requires_handle_type_and_keyed_mutex()
    {
        var keyedMutex = CompositionGpuImportedImageSynchronizationCapabilities.KeyedMutex;
        var handleType = KnownPlatformGraphicsExternalImageHandleTypes
            .D3D11TextureGlobalSharedHandle;

        Assert.IsTrue(SharedTexturePresenter.HasImportCapabilities(
            new[] { handleType }, keyedMutex));
        Assert.IsFalse(SharedTexturePresenter.HasImportCapabilities(
            Array.Empty<string>(), keyedMutex));
        Assert.IsFalse(SharedTexturePresenter.HasImportCapabilities(
            new[] { handleType },
            CompositionGpuImportedImageSynchronizationCapabilities.Automatic));
        Assert.IsFalse(SharedTexturePresenter.HasImportCapabilities(
            new[] { KnownPlatformGraphicsExternalImageHandleTypes.D3D11TextureNtHandle },
            keyedMutex));
    }
}

using Avalonia.Controls;
using Nova.Editor.Services;
using Nova.Editor.Services.Viewport;
using Nova.Editor.Views;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class ViewportMenuShellTests
{
    [TestMethod]
    public async Task ViewMenuExposesRouterBackedViewportCommands()
    {
        var layoutPath = Path.Combine(
            Path.GetTempPath(), $"nova-viewport-menu-{Guid.NewGuid():N}.json");
        var workspace = EditorWorkspace.CreateSample(layoutPath);
        workspace.ViewportFrameSource = new EngineProfileSource();
        using var viewModel = new EditorShellViewModel(workspace);
        using var shell = new EditorShellView(viewModel);

        await shell.InitializeAsync();

        var menu = shell.FindControl<MenuItem>("ViewportMenu");
        Assert.IsNotNull(menu, "the View menu must expose the viewport submenu");
        var entries = menu.Items.OfType<MenuItem>().ToArray();
        Assert.AreEqual(16, entries.Length);

        var commands = entries.Select(entry => entry.Command).ToArray();
        CollectionAssert.Contains(commands, viewModel.ViewportFrameSelectedCommand);
        CollectionAssert.Contains(commands, viewModel.ViewportFrameAllCommand);
        CollectionAssert.Contains(commands, viewModel.ViewportLookDownXCommand);
        CollectionAssert.Contains(commands, viewModel.ViewportLookDownYCommand);
        CollectionAssert.Contains(commands, viewModel.ViewportLookDownZCommand);
        CollectionAssert.Contains(commands, viewModel.ViewportToggleQuadViewCommand);
        CollectionAssert.Contains(commands, viewModel.ViewportCycleShadingCommand);
        CollectionAssert.Contains(commands, viewModel.ViewportToggleProjectionCommand);
        CollectionAssert.Contains(commands, viewModel.ViewportCycleSpaceCommand);
        CollectionAssert.Contains(commands, viewModel.ViewportIsolateSelectionCommand);
        CollectionAssert.Contains(commands, viewModel.ViewportSelectSimilarCommand);
        CollectionAssert.Contains(commands, viewModel.ViewportSelectAllCommand);
        CollectionAssert.Contains(commands, viewModel.ViewportInvertSelectionCommand);
        CollectionAssert.Contains(commands, viewModel.ViewportSelectNoneCommand);
        CollectionAssert.Contains(commands, viewModel.ViewportToggleCameraViewCommand);
        CollectionAssert.Contains(commands, viewModel.ViewportToggleMeasureCommand);
    }

    private sealed class EngineProfileSource : IViewportFrameSource
    {
        public bool IsAvailable => true;
        public ISceneViewportCapabilities Capabilities
            => SceneViewportCapabilities.EngineHostQuad;
        public string BackendName => "test-engine";
        public ulong LastFrameId => 0;
        public double LastFrameSeconds => 0d;
        public bool TryPump(double deltaSeconds) => false;
        public bool TryFetchFrame(out ViewportFrame? frame)
        {
            frame = null;
            return false;
        }

        public bool TryResize(int width, int height) => true;
        public bool SetGrid(bool visible, float cellSize, float opacity) => true;
        public bool SetOverlays(int mask) => true;
        public bool TryGetCamera(out ViewportCameraState camera)
        {
            camera = default;
            return false;
        }

        public bool TrySetCamera(ViewportCameraState camera) => false;
        public void CameraPointerDelta(float dx, float dy) { }
        public void CameraWheel(float delta) { }
        public void CameraHover(float x, float y, bool inside) { }
        public void CameraKey(char key, bool down) { }
        public void CameraArrow(int direction, bool down) { }
        public void ReleaseCameraInput() { }
    }
}

using Nova.Editor.Services;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Viewport;
using Nova.Editor.Views.ViewModels;
using Nova.UI;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class ViewportSelectionOperationsTests
{
    private static EditorWorkspace CreateWorkspace() => EditorWorkspace.CreateSample(
        Path.Combine(Path.GetTempPath(), $"nova-select-ops-{Guid.NewGuid():N}.json"));

    private static SceneNode Find(EditorWorkspace workspace, string id)
        => workspace.Document.Find(new UiId(id))!;

    private static SceneNode AddEntity(EditorWorkspace workspace, string name)
    {
        var node = SceneNodeSchema.CreateNode(
            new UiId("entity." + Guid.NewGuid().ToString("N")), name, "Entity");
        workspace.Document.AddNode(workspace.Document.Root, node);
        return node;
    }

    [TestMethod]
    public void SelectSimilarMatchesTypeComponentSetAndPrimaryAsset()
    {
        var workspace = CreateWorkspace();
        var document = workspace.Document;
        var player = Find(workspace, "entity.player");
        var playerAsset = player.GetProperty("sprite.asset");

        var clone = SceneNodeCloner.CloneWithNewIds(player);
        document.AddNode(document.Root, clone);

        var sameAsset = AddEntity(workspace, "Same Asset");
        sameAsset.SetProperty("sprite.asset", playerAsset);

        var otherAsset = AddEntity(workspace, "Other Asset");
        otherAsset.SetProperty("sprite.asset", "sprites/other.png");

        var extraComponent = AddEntity(workspace, "Extra Component");
        extraComponent.AttachComponent(SceneComponentTypes.Mesh);
        extraComponent.SetProperty("sprite.asset", playerAsset);

        workspace.Selection.Select(player.Id);
        using var shell = new EditorShellViewModel(workspace);
        Assert.IsTrue(shell.Workspace.Execute(
            NovaCommandIds.ViewportSelectSimilar).Success);

        var selected = workspace.Selection.SelectedIds.ToArray();
        CollectionAssert.AreEquivalent(
            new[] { player.Id, clone.Id, sameAsset.Id }, selected);
        Assert.IsFalse(selected.Contains(otherAsset.Id));
        Assert.IsFalse(selected.Contains(extraComponent.Id));
    }

    [TestMethod]
    public void SelectSimilarRequiresAnEntitySelection()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Clear();
        var result = workspace.SelectSimilar();
        Assert.IsFalse(result.Success);
        Assert.IsNotNull(result.Message);

        var root = workspace.Document.Root;

        workspace.Selection.Select(root.Id);
        Assert.IsFalse(workspace.SelectSimilar().Success);
    }

    [TestMethod]
    public void IsolateCommandIsRegisteredAndNeedsASelection()
    {
        var workspace = CreateWorkspace();
        using var shell = new EditorShellViewModel(workspace);
        var router = shell.Workspace.Router;
        var player = Find(workspace, "entity.player");
        workspace.Selection.Clear();

        Assert.IsFalse(router.CanExecute(NovaCommandIds.ViewportIsolateSelection));
        workspace.Selection.Select(player.Id);
        Assert.IsTrue(router.CanExecute(NovaCommandIds.ViewportIsolateSelection));

        // Select Similar shares the same selection prerequisite.
        Assert.IsTrue(router.CanExecute(NovaCommandIds.ViewportSelectSimilar));
        workspace.Selection.Clear();
        Assert.IsFalse(router.CanExecute(NovaCommandIds.ViewportSelectSimilar));
    }

    [TestMethod]
    public void CameraViewCommandRequiresACameraOrAnActiveCameraView()
    {
        var workspace = CreateWorkspace();
        workspace.ViewportFrameSource = new EngineProfileSource();
        using var shell = new EditorShellViewModel(workspace);
        var router = shell.Workspace.Router;

        workspace.Selection.Clear();
        Assert.IsFalse(router.CanExecute(NovaCommandIds.ViewportToggleCameraView));

        var camera = Find(workspace, "entity.main-camera");
        workspace.Selection.Select(camera.Id);
        Assert.IsTrue(router.CanExecute(NovaCommandIds.ViewportToggleCameraView));

        var player = Find(workspace, "entity.player");
        workspace.Selection.Select(player.Id);
        Assert.IsFalse(router.CanExecute(NovaCommandIds.ViewportToggleCameraView));

        Assert.IsTrue(shell.CommandPalette.Entries.Any(
            entry => entry.Id == NovaCommandIds.ViewportToggleCameraView));
    }

    [TestMethod]
    public void AxisAndQuadViewCommandsAreRegisteredAndGated()
    {
        var workspace = CreateWorkspace();
        var source = new EngineProfileSource();
        workspace.ViewportFrameSource = source;
        using var shell = new EditorShellViewModel(workspace);
        var router = shell.Workspace.Router;

        Assert.IsTrue(router.CanExecute(NovaCommandIds.ViewportLookDownX));
        Assert.IsTrue(router.CanExecute(NovaCommandIds.ViewportLookDownY));
        Assert.IsTrue(router.CanExecute(NovaCommandIds.ViewportLookDownZ));
        Assert.IsTrue(router.CanExecute(NovaCommandIds.ViewportToggleQuadView));

        Assert.IsFalse(shell.Scene.QuadView);
        Assert.IsTrue(router.Execute(NovaCommandIds.ViewportToggleQuadView).Success);
        Assert.IsTrue(shell.Scene.QuadView);
        Assert.IsTrue(shell.ViewportQuadViewEnabled);
        Assert.IsTrue(router.Execute(NovaCommandIds.ViewportToggleQuadView).Success);
        Assert.IsFalse(shell.Scene.QuadView);
        Assert.IsFalse(shell.ViewportQuadViewEnabled);

        Assert.IsTrue(router.Execute(NovaCommandIds.ViewportLookDownX).Success);
        Assert.IsTrue(shell.Scene.Orthographic);
        Assert.IsTrue(router.Execute(NovaCommandIds.ViewportLookDownY).Success);
        Assert.IsTrue(router.Execute(NovaCommandIds.ViewportLookDownZ).Success);

        Assert.IsTrue(router.CanExecute(NovaCommandIds.ViewportCycleShading));
        Assert.AreEqual("Shaded", shell.Scene.RenderMode);
        Assert.IsTrue(router.Execute(NovaCommandIds.ViewportCycleShading).Success);
        Assert.AreEqual("Wireframe", shell.Scene.RenderMode);
        Assert.IsTrue(router.Execute(NovaCommandIds.ViewportCycleShading).Success);
        Assert.AreEqual("Unlit", shell.Scene.RenderMode);
        Assert.IsTrue(router.Execute(NovaCommandIds.ViewportCycleShading).Success);
        Assert.AreEqual("Shaded", shell.Scene.RenderMode);

        // v1.35: split ratios clamp to the native 0.1..0.9 contract and are
        // pushed to the host as presentation state.
        Assert.IsTrue(shell.Scene.SupportsViewportSplit);
        Assert.AreEqual(0.5d, shell.Scene.QuadSplitX);
        Assert.AreEqual(0.5d, shell.Scene.QuadSplitY);
        shell.Scene.QuadSplitX = 1.5d;
        Assert.AreEqual(0.9d, shell.Scene.QuadSplitX);
        Assert.AreEqual(0.9f, source.LastSplitX);
        shell.Scene.QuadSplitY = 0.01d;
        Assert.AreEqual(0.1d, shell.Scene.QuadSplitY);
        Assert.AreEqual(0.1f, source.LastSplitY);
        shell.Scene.QuadSplitX = 0.35d;
        Assert.AreEqual(0.35d, shell.Scene.QuadSplitX);
        Assert.AreEqual(0.35f, source.LastSplitX);
    }

    [TestMethod]
    public void Add_entity_places_the_node_at_a_requested_world_point()
    {
        var workspace = CreateWorkspace();
        var root = workspace.Document.Root;
        var before = root.Children.Count;

        var result = workspace.AddEntity(
            position: new System.Numerics.Vector3(1.5f, -2f, 3.25f),
            parentId: root.Id);

        Assert.IsTrue(result.Success);
        Assert.AreEqual(before + 1, root.Children.Count);
        var node = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.AreEqual(1.5d, Convert.ToDouble(node.GetProperty("position.x")));
        Assert.AreEqual(-2d, Convert.ToDouble(node.GetProperty("position.y")));
        Assert.AreEqual(3.25d, Convert.ToDouble(node.GetProperty("position.z")));

        workspace.History.Undo();
        Assert.AreEqual(before, root.Children.Count);
    }

    [TestMethod]
    public void Surface_alignment_maps_cardinal_normals_to_expected_euler_angles()
    {
        Assert.AreEqual(System.Numerics.Vector3.Zero,
            TransformGizmoMath.AlignmentEuler(System.Numerics.Vector3.UnitY));

        var down = TransformGizmoMath.AlignmentEuler(
            -System.Numerics.Vector3.UnitY);
        Assert.AreEqual(180f, MathF.Abs(down.X), 1e-3f);
        Assert.AreEqual(0f, down.Y, 1e-3f);
        Assert.AreEqual(0f, down.Z, 1e-3f);

        var right = TransformGizmoMath.AlignmentEuler(
            System.Numerics.Vector3.UnitX);
        Assert.AreEqual(0f, right.X, 1e-3f);
        Assert.AreEqual(0f, right.Y, 1e-3f);
        Assert.AreEqual(-90f, right.Z, 1e-3f);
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

        public float LastSplitX { get; private set; } = 0.5f;
        public float LastSplitY { get; private set; } = 0.5f;

        public bool TrySetViewportSplit(float splitX, float splitY)
        {
            LastSplitX = splitX;
            LastSplitY = splitY;
            return true;
        }

        public bool TryGetViewportSplit(out float splitX, out float splitY)
        {
            // Force the seed/push path so the test observes the managed ratios.
            splitX = 0.5f;
            splitY = 0.5f;
            return false;
        }
    }
}

using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Capabilities;

/// <summary>
/// EC-00 capability vocabulary. Every editor feature resolves to exactly one of
/// these states; UI must not guess availability from a version string or an
/// ad-hoc boolean.
/// </summary>
public enum CapabilityState
{
    Supported,
    BackendUnavailable,
    AbiUnavailable,
    AssetMissing,
    PlatformUnsupported,
    ConfigurationInvalid,
}

/// <summary>Stable feature ids shared by the shell, panels and tests.</summary>
public static class EditorFeatureIds
{
    public const string Hierarchy = "editor.hierarchy";
    public const string Scene = "editor.scene";
    public const string Inspector = "editor.inspector";
    public const string Console = "editor.console";
    public const string Assets = "editor.assets";
    public const string PropertyEditing = "editor.property-editing";
    public const string UndoRedo = "editor.undo-redo";

    public const string AddComponent = "editor.add-component";
    public const string RemoveComponent = "editor.remove-component";

    public const string GizmoMove = "viewport.gizmo.move";
    public const string GizmoRotate = "viewport.gizmo.rotate";
    public const string GizmoScale = "viewport.gizmo.scale";
    public const string GizmoSpace = "viewport.gizmo.space";
    public const string Snap = "viewport.snap";
    public const string RenderModes = "viewport.render-modes";
    public const string PictureInPicture = "viewport.picture-in-picture";
    public const string DrawCalls = "viewport.draw-calls";
    public const string FlySpeed = "viewport.fly-speed";
    public const string SceneSelectionMapping = "viewport.scene-selection-mapping";
    public const string SceneSave = "editor.scene-save";

    public const string TransportPlay = "transport.play";
    public const string TransportPause = "transport.pause";
    public const string TransportStep = "transport.step";
    public const string GameView = "transport.game-view";

    public const string AssetImport = "assets.import";
    public const string AssetPreview = "assets.preview";
    public const string AssetDragDrop = "assets.drag-drop";
    public const string Prefab = "editor.prefab";
    public const string ProjectSettings = "project.settings";
    public const string Build = "project.build";

    public const string Animation = "module.animation";
    public const string Audio = "module.audio";
    public const string Particles = "module.particles";
    public const string UiCanvas = "module.ui";
    public const string TileMap = "module.tilemap";
    public const string Terrain = "module.terrain";
    public const string Navigation = "module.navigation";
    public const string Profiler = "module.profiler";
    public const string VersionControl = "module.version-control";
    public const string Plugins = "module.plugins";
}

/// <summary>One feature's resolved availability and the reason for it.</summary>
public sealed record EditorCapability(
    string FeatureId,
    string DisplayName,
    CapabilityState State,
    string? RequiredBackend = null,
    string? RequiredAbi = null,
    string? UnavailableReason = null)
{
    public bool IsSupported => State == CapabilityState.Supported;
}

/// <summary>
/// Backend facts that are not viewport capabilities (scene bridge, asset
/// pipeline, prefab, transport, build). Defaults are the honest EC-00 baseline:
/// only the managed authoring loop is available.
/// </summary>
public sealed record CapabilityBackend(
    bool ComponentEditing = false,
    bool AssetImport = false,
    bool AssetPreview = false,
    bool AssetDragDrop = false,
    bool Prefab = false,
    bool Transport = false,
    bool GameView = false,
    bool ProjectBuild = false,
    bool Animation = false,
    bool Audio = false,
    bool Particles = false,
    bool UiCanvas = false,
    bool TileMap = false,
    bool Terrain = false,
    bool Navigation = false,
    bool Profiler = false,
    bool VersionControl = false,
    bool Plugins = false)
{
    /// <summary>
    /// The EC-01 managed authoring backend attaches/detaches component contracts
    /// and persists their property values in the scene document. Native renderer
    /// or physics binding is a separate capability and is not implied here.
    /// </summary>
    public static CapabilityBackend Current { get; } = new(
        ComponentEditing: true,
        AssetImport: true,
        AssetPreview: true,
        AssetDragDrop: true,
        Prefab: true);
}

/// <summary>
/// Single managed source of truth for feature availability. The viewport
/// capabilities are read through a provider so attaching the engine frame source
/// after startup does not leave a stale snapshot behind.
/// </summary>
public sealed class EditorCapabilityRegistry
{
    private readonly Func<ISceneViewportCapabilities?> _viewport;
    private readonly Func<CapabilityBackend> _backend;

    public EditorCapabilityRegistry(
        Func<ISceneViewportCapabilities?>? viewport = null,
        CapabilityBackend? backend = null)
    {
        _viewport = viewport ?? (() => null);
        _backend = () => backend ?? CapabilityBackend.Current;
    }

    public EditorCapabilityRegistry(
        Func<ISceneViewportCapabilities?>? viewport,
        Func<CapabilityBackend> backend)
    {
        _viewport = viewport ?? (() => null);
        _backend = backend ?? (() => CapabilityBackend.Current);
    }

    public IReadOnlyList<EditorCapability> All => Build();

    public EditorCapability Get(string featureId)
        => Build().First(capability =>
            string.Equals(capability.FeatureId, featureId, StringComparison.Ordinal));

    public bool Supports(string featureId) => Get(featureId).IsSupported;

    private IReadOnlyList<EditorCapability> Build()
    {
        var viewport = _viewport() ?? SceneViewportCapabilities.Offline;
        var backend = _backend();
        var backendName = viewport.BackendName;
        var list = new List<EditorCapability>(48);

        // Managed authoring loop: always available in the current shell.
        Add(list, EditorFeatureIds.Hierarchy, "Hierarchy", CapabilityState.Supported);
        Add(list, EditorFeatureIds.Scene, "Scene", CapabilityState.Supported);
        Add(list, EditorFeatureIds.Inspector, "Inspector", CapabilityState.Supported);
        Add(list, EditorFeatureIds.Console, "Console", CapabilityState.Supported);
        Add(list, EditorFeatureIds.Assets, "Assets", CapabilityState.Supported);
        Add(list, EditorFeatureIds.PropertyEditing, "Property editing", CapabilityState.Supported);
        Add(list, EditorFeatureIds.UndoRedo, "Undo / Redo", CapabilityState.Supported);

        // Component authoring needs the native scene bridge (EC-01).
        AddBackend(
            list,
            EditorFeatureIds.AddComponent,
            "Add Component",
            backend.ComponentEditing,
            backendName,
            "the native scene bridge has no component create transaction");
        AddBackend(
            list,
            EditorFeatureIds.RemoveComponent,
            "Remove Component",
            backend.ComponentEditing,
            backendName,
            "the native scene bridge has no component remove transaction");

        // Viewport capabilities come from the attached frame source.
        AddViewport(
            list,
            EditorFeatureIds.GizmoMove,
            "Move tool",
            viewport.SupportsGizmoState,
            backendName,
            "the managed gizmo projection seam is unavailable");
        AddViewport(
            list,
            EditorFeatureIds.GizmoRotate,
            "Rotate tool",
            viewport.SupportsGizmoState,
            backendName,
            "the managed gizmo projection seam is unavailable");
        AddViewport(
            list,
            EditorFeatureIds.GizmoScale,
            "Scale tool",
            viewport.SupportsGizmoState,
            backendName,
            "the managed gizmo projection seam is unavailable");
        AddViewport(
            list,
            EditorFeatureIds.GizmoSpace,
            "Gizmo space",
            viewport.SupportsGizmoState,
            backendName,
            "the managed gizmo projection seam is unavailable");
        AddViewport(
            list,
            EditorFeatureIds.Snap,
            "Snap",
            viewport.SupportsGizmoState,
            backendName,
            "the managed gizmo projection seam is unavailable");
        AddViewport(
            list,
            EditorFeatureIds.RenderModes,
            "Render modes",
            viewport.SupportsRenderModes,
            backendName,
            "the attached backend cannot render this mode");
        AddViewport(
            list,
            EditorFeatureIds.PictureInPicture,
            "Picture in picture",
            viewport.SupportsPictureInPicture,
            backendName,
            "no second runtime surface backend is attached");
        AddViewport(
            list,
            EditorFeatureIds.DrawCalls,
            "Draw-call statistics",
            viewport.SupportsDrawCallStats,
            backendName,
            "the attached backend has no draw-call counter");
        AddViewport(
            list,
            EditorFeatureIds.FlySpeed,
            "Fly speed",
            viewport.SupportsFlySpeed,
            backendName,
            "the attached backend has no fly-speed control");
        AddViewport(
            list,
            EditorFeatureIds.SceneSelectionMapping,
            "Scene selection mapping",
            viewport.SupportsSceneSelectionMapping,
            backendName,
            "scene projection identity mapping is unavailable");
        AddViewport(
            list,
            EditorFeatureIds.SceneSave,
            "Save Scene",
            viewport.SupportsSceneSave,
            backendName,
            "native scene persistence is unavailable");

        AddViewport(
            list,
            EditorFeatureIds.TransportPlay,
            "Play",
            backend.Transport || viewport.SupportsTransport,
            backendName,
            "no transport backend is attached");
        AddViewport(
            list,
            EditorFeatureIds.TransportPause,
            "Pause",
            backend.Transport || viewport.SupportsTransport,
            backendName,
            "no transport backend is attached");
        AddViewport(
            list,
            EditorFeatureIds.TransportStep,
            "Step",
            backend.Transport || viewport.SupportsTransport,
            backendName,
            "no transport backend is attached");
        AddBackend(
            list,
            EditorFeatureIds.GameView,
            "Game View",
            backend.GameView,
            backendName,
            "no runtime camera surface / transport backend");

        AddBackend(
            list,
            EditorFeatureIds.AssetImport,
            "Asset import",
            backend.AssetImport,
            backendName,
            "the asset import pipeline is not attached");
        AddBackend(
            list,
            EditorFeatureIds.AssetPreview,
            "Asset preview",
            backend.AssetPreview,
            backendName,
            "no preview provider is registered");
        AddBackend(
            list,
            EditorFeatureIds.AssetDragDrop,
            "Asset drag and drop",
            backend.AssetDragDrop,
            backendName,
            "no drop-target backend is registered");
        AddBackend(
            list,
            EditorFeatureIds.Prefab,
            "Prefab / instantiation",
            backend.Prefab,
            backendName,
            "no prefab editor backend is registered");
        AddBackend(
            list,
            EditorFeatureIds.ProjectSettings,
            "Project settings",
            backend.ProjectBuild,
            backendName,
            "project/player settings are not persisted yet");
        AddBackend(
            list,
            EditorFeatureIds.Build,
            "Build",
            backend.ProjectBuild,
            backendName,
            "no build pipeline is registered");

        AddModule(list, EditorFeatureIds.Animation, "Animation", backend.Animation, backendName);
        AddModule(list, EditorFeatureIds.Audio, "Audio", backend.Audio, backendName);
        AddModule(list, EditorFeatureIds.Particles, "Particles", backend.Particles, backendName);
        AddModule(list, EditorFeatureIds.UiCanvas, "UI / Canvas", backend.UiCanvas, backendName);
        AddModule(list, EditorFeatureIds.TileMap, "TileMap", backend.TileMap, backendName);
        AddModule(list, EditorFeatureIds.Terrain, "Terrain", backend.Terrain, backendName);
        AddModule(list, EditorFeatureIds.Navigation, "Navigation", backend.Navigation, backendName);
        AddModule(list, EditorFeatureIds.Profiler, "Profiler", backend.Profiler, backendName);
        AddModule(list, EditorFeatureIds.VersionControl, "Version control", backend.VersionControl, backendName);
        AddModule(list, EditorFeatureIds.Plugins, "Plugins", backend.Plugins, backendName);

        return list;

        static void Add(
            List<EditorCapability> target,
            string id,
            string name,
            CapabilityState state,
            string? backend = null,
            string? abi = null,
            string? reason = null)
            => target.Add(new EditorCapability(id, name, state, backend, abi, reason));

        static void AddBackend(
            List<EditorCapability> target,
            string id,
            string name,
            bool supported,
            string backend,
            string reason)
            => target.Add(new EditorCapability(
                id,
                name,
                supported ? CapabilityState.Supported : CapabilityState.BackendUnavailable,
                backend,
                null,
                supported ? null : reason));

        static void AddViewport(
            List<EditorCapability> target,
            string id,
            string name,
            bool supported,
            string backend,
            string reason)
            => target.Add(new EditorCapability(
                id,
                name,
                supported ? CapabilityState.Supported : CapabilityState.AbiUnavailable,
                backend,
                "1.28",
                supported ? null : reason));

        static void AddModule(
            List<EditorCapability> target,
            string id,
            string name,
            bool supported,
            string backend)
            => AddBackend(
                target,
                id,
                name,
                supported,
                backend,
                "no " + name + " backend is registered");
    }
}

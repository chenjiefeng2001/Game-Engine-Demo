using Avalonia;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Markup.Xaml;
using Avalonia.Threading;
using Nova.Editor.Services;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Projects;
using Nova.Editor.Services.Viewport;
using Nova.UI.Avalonia;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.App;

public partial class App : Application
{
    private readonly RecentProjectStore _recentProjects = new();
    private EditorWorkspace? _workspace;

    public override void Initialize() => AvaloniaXamlLoader.Load(this);

    public override void OnFrameworkInitializationCompleted()
    {
        if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
        {
            var options = ProjectLaunchOptions.Parse(desktop.Args);
            desktop.Exit += (_, _) => DisposeWorkspace();
            if (options.ShowHub && options.Error is null)
            {
                var hub = new ProjectHubWindow(_recentProjects, options.LayoutFile)
                {
                    OpenProjectHandler = request =>
                        OpenEditor(desktop, new ProjectLaunchOptions(
                            request.ProjectRoot,
                            request.SceneRelativePath,
                            Headless: false,
                            NewProjectTemplate: null,
                            request.LayoutFile,
                            ShowHub: false,
                            Error: null)),
                };
                desktop.MainWindow = hub;
            }
            else
            {
                _ = OpenEditor(desktop, options);
            }
        }

        base.OnFrameworkInitializationCompleted();
    }

    private bool OpenEditor(
        IClassicDesktopStyleApplicationLifetime desktop,
        ProjectLaunchOptions options)
    {
        var root = options.ProjectRoot ?? FindRepositoryRoot();
        var startupError = options.Error;
        var projectLoadFailed = startupError is not null;
        string? resolvedScene = null;
        ManagedSceneStore? sceneStore = null;
        ManagedSceneSnapshot? sceneSnapshot = null;

        if (startupError is null &&
            options.NewProjectTemplate is { } template)
        {
            if (root is null)
            {
                startupError = "project root is unavailable";
                projectLoadFailed = true;
            }
            else if (!ProjectTemplateService.CreateProject(
                         root, template, out var createError))
            {
                startupError = createError ?? "project creation failed";
                projectLoadFailed = true;
            }
        }

        if (!projectLoadFailed && root is not null)
        {
            if (!ProjectLocator.TryResolveScene(
                    root, options.SceneRelativePath,
                    out var sceneInfo, out var resolveError))
            {
                startupError = resolveError ?? "project scene is unavailable";
                projectLoadFailed = true;
            }
            else if (sceneInfo is not null)
            {
                resolvedScene = sceneInfo.SceneRelativePath;
            }
        }

        var prefabRoot = root is null ? null : Path.Combine(root, "assets", "prefabs");
        EditorWorkspace workspace;
        if (!projectLoadFailed && root is not null && resolvedScene is not null)
        {
            try
            {
                sceneStore = new ManagedSceneStore(root, resolvedScene);
                var (manifestPath, nativeScenePath) = sceneStore.ResolveNativeInputs();
                sceneSnapshot = sceneStore.Load();
                SceneDocument? document = sceneSnapshot?.Document;
                if (document is null &&
                    File.Exists(manifestPath) && File.Exists(nativeScenePath))
                    document = NativeSceneDocumentLoader.Load(nativeScenePath, manifestPath);
                if (document is not null)
                {
                    workspace = EditorWorkspace.CreateFromDocument(
                        document, layoutPath: options.LayoutFile,
                        prefabRoot: prefabRoot);
                    workspace.AttachSceneStore(sceneStore);
                    var restoredSnapshot = sceneSnapshot ?? new ManagedSceneSnapshot(
                        document, document.Revision,
                        sceneStore.ReadNativeRevision()?.Revision,
                        NativeSyncPending: false, NeedsNativeResync: false,
                        Camera: null, FlySpeed: null);
                    workspace.RestoreSceneState(restoredSnapshot);
                    if (sceneSnapshot is { NeedsNativeResync: true })
                        workspace.Log.Warning(
                            "Scene restored from managed authoring state; native resync pending");
                    _recentProjects.AddOrUpdate(root, resolvedScene);
                }
                else
                {
                    projectLoadFailed = true;
                    startupError ??= "project scene document could not be loaded";
                    workspace = EditorWorkspace.CreateSample(
                        options.LayoutFile, prefabRoot: prefabRoot);
                }
            }
            catch (Exception ex)
            {
                projectLoadFailed = true;
                sceneStore = null;
                sceneSnapshot = null;
                startupError = ex.Message;
                workspace = EditorWorkspace.CreateSample(
                    options.LayoutFile, prefabRoot: prefabRoot);
            }
        }
        else
        {
            workspace = EditorWorkspace.CreateSample(
                options.LayoutFile, prefabRoot: prefabRoot);
        }

        workspace.AssetRootPath = root is null
            ? string.Empty
            : Path.Combine(root, "assets");
        if (!projectLoadFailed)
            AttachEngineViewport(workspace, root, resolvedScene);
        if (!string.IsNullOrWhiteSpace(startupError))
        {
            workspace.ReportError("project.load",
                NovaStrings.Format("project.load.failed", startupError));
        }

        var previous = _workspace;
        _workspace = workspace;
        if (previous is not null && !ReferenceEquals(previous, workspace))
            DisposeWorkspace(previous);

        NovaThemeAdapter.Apply(this, workspace.Theme.Current);
        if (options.Headless)
        {
            Dispatcher.UIThread.Post(() => desktop.Shutdown(0));
            return true;
        }
        desktop.MainWindow = new MainWindow(workspace);
        return true;
    }

    private void DisposeWorkspace()
    {
        var workspace = _workspace;
        _workspace = null;
        if (workspace is not null)
            DisposeWorkspace(workspace);
    }

    private static void DisposeWorkspace(EditorWorkspace workspace)
    {
        (workspace.ViewportFrameSource as IDisposable)?.Dispose();
        workspace.Dispose();
    }

    /// <summary>
    /// Attaches the real engine frame source when the frozen ABI, the bridge DLL
    /// and the resolved project scene are available. Any missing piece keeps the
    /// offline placeholder - startup must never fail because of the viewport.
    /// </summary>
    private static void AttachEngineViewport(
        EditorWorkspace workspace, string? root, string? sceneRelativePath)
    {
        if (string.Equals(
                Environment.GetEnvironmentVariable("NOVA_VIEWPORT_OFFLINE"),
                "1",
                StringComparison.Ordinal))
        {
            workspace.Log.Info(
                "viewport: disabled by NOVA_VIEWPORT_OFFLINE=1; using offline placeholder");
            return;
        }

        if (root is null || string.IsNullOrWhiteSpace(sceneRelativePath))
        {
            workspace.Log.Warning(
                "viewport: project root or scene unavailable; using offline placeholder");
            return;
        }

        var manifest = string.Empty;
        var scene = string.Empty;
        try
        {
            var store = new ManagedSceneStore(root, sceneRelativePath);
            var (nativeManifest, nativeScene) = store.ResolveNativeInputs();
            if (!File.Exists(nativeManifest) || !File.Exists(nativeScene))
            {
                workspace.Log.Warning(
                    $"viewport: native content missing (manifest={nativeManifest}, " +
                    $"scene={nativeScene}); using offline placeholder");
                return;
            }

            // The native contract takes project-relative paths. ResolveNativeInputs
            // returns absolute paths (legacy or .engine-content revisions), so
            // normalize before handing them to the engine host.
            manifest = ToProjectRelative(root, nativeManifest);
            scene = ToProjectRelative(root, nativeScene);
        }
        catch (Exception ex)
        {
            workspace.Log.Warning(
                $"viewport: native content revision unavailable ({ex.Message}); " +
                "using offline placeholder");
            return;
        }

        var source = NativeViewportFrameSource.TryCreate(
            root, manifest, scene, out var error);
        if (source is null)
        {
            workspace.Log.Warning(
                $"viewport: engine host unavailable ({error}); using offline placeholder");
            return;
        }

        workspace.ViewportFrameSource = source;
        workspace.Log.Info($"viewport: engine-host frames attached ({scene})");
    }

    private static string ToProjectRelative(string root, string path)
        => Path.GetRelativePath(root, path).Replace('\\', '/');

    private static string? FindRepositoryRoot()
    {
        var directory = new DirectoryInfo(AppContext.BaseDirectory);
        while (directory is not null)
        {
            if (File.Exists(Path.Combine(directory.FullName, "Nova.sln")))
                return directory.FullName;
            directory = directory.Parent;
        }

        return null;
    }
}

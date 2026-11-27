using Avalonia;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Markup.Xaml;
using Nova.Editor.Services;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Viewport;
using Nova.UI.Avalonia;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.App;

public partial class App : Application
{
    public override void Initialize() => AvaloniaXamlLoader.Load(this);

    public override void OnFrameworkInitializationCompleted()
    {
        if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
        {
            var root = FindProjectRoot(desktop.Args) ?? FindRepositoryRoot();
            const string scene = "assets/gp01/Main.scene";
            var prefabRoot = root is null ? null : Path.Combine(root, "assets", "prefabs");
            EditorWorkspace workspace;
            ManagedSceneStore? sceneStore = null;
            ManagedSceneSnapshot? sceneSnapshot = null;
            if (root is not null)
            {
                try
                {
                    sceneStore = new ManagedSceneStore(root, scene);
                    var (manifestPath, nativeScenePath) = sceneStore.ResolveNativeInputs();
                    sceneSnapshot = sceneStore.Load();
                    SceneDocument? document = sceneSnapshot?.Document;
                    if (document is null && File.Exists(manifestPath) && File.Exists(nativeScenePath))
                        document = NativeSceneDocumentLoader.Load(nativeScenePath, manifestPath);
                    if (document is not null)
                    {
                        workspace = EditorWorkspace.CreateFromDocument(
                            document, layoutPath: FindLayoutPath(desktop.Args),
                            prefabRoot: prefabRoot);
                        workspace.AttachSceneStore(sceneStore);
                        workspace.RestoreSceneState(sceneSnapshot);
                        if (sceneSnapshot is { NeedsNativeResync: true })
                            workspace.Log.Warning("Scene restored from managed authoring state; native resync pending");
                    }
                    else
                    {
                        workspace = EditorWorkspace.CreateSample(
                            FindLayoutPath(desktop.Args), prefabRoot: prefabRoot);
                    }
                }
                catch (Exception ex)
                {
                    sceneStore = null;
                    sceneSnapshot = null;
                    workspace = EditorWorkspace.CreateSample(
                        FindLayoutPath(desktop.Args), prefabRoot: prefabRoot);
                    workspace.Log.Info(
                        $"project scene import failed ({ex.Message}); using offline sample");
                }
            }
            else
            {
                workspace = EditorWorkspace.CreateSample(
                    FindLayoutPath(desktop.Args), prefabRoot: prefabRoot);
            }
            AttachEngineViewport(workspace, root);
            NovaThemeAdapter.Apply(this, workspace.Theme.Current);
            desktop.MainWindow = new MainWindow(workspace);

            desktop.Exit += (_, _) => (workspace.ViewportFrameSource as IDisposable)?.Dispose();
        }

        base.OnFrameworkInitializationCompleted();
    }

    /// <summary>
    /// Production override for the layout file location. The default remains
    /// %LOCALAPPDATA%\NovaEditor\layout.json.
    /// </summary>
    private static string? FindLayoutPath(string[]? args)
    {
        if (args is null)
            return null;

        for (var index = 0; index < args.Length - 1; index++)
        {
            if (string.Equals(args[index], "--layout-file", StringComparison.Ordinal))
                return Path.GetFullPath(args[index + 1]);
        }

        return null;
    }

    /// <summary>
    /// Attaches the project prefab store. The directory may not exist yet; the
    /// first Create Prefab creates it, and tests keep using temp roots.
    /// </summary>
    private static void AttachPrefabRoot(EditorWorkspace workspace)
    {
        var root = FindRepositoryRoot();
        if (root is null)
            return;

        workspace.AttachPrefabRoot(Path.Combine(root, "assets", "prefabs"));
    }

    /// <summary>
    /// Attaches the real engine frame source when the frozen ABI, the bridge DLL
    /// and the sample project are all present. Any missing piece keeps the
    /// offline placeholder — startup must never fail because of the viewport.
    /// </summary>
    private static void AttachEngineViewport(EditorWorkspace workspace, string? root)
    {
        if (string.Equals(
                Environment.GetEnvironmentVariable("NOVA_VIEWPORT_OFFLINE"),
                "1",
                StringComparison.Ordinal))
        {
            return;
        }

        if (root is null)
            return;

        const string manifest = "assets/gp01/manifest.json";
        const string scene = "assets/gp01/Main.scene";
        try
        {
            var store = new ManagedSceneStore(root, scene);
            var (nativeManifest, nativeScene) = store.ResolveNativeInputs();
            if (!File.Exists(nativeManifest) || !File.Exists(nativeScene))
                return;
        }
        catch (Exception ex)
        {
            workspace.Log.Warning($"viewport: native content revision unavailable ({ex.Message})");
            return;
        }

        var source = NativeViewportFrameSource.TryCreate(root, manifest, scene, out var error);
        if (source is null)
        {
            workspace.Log.Info($"viewport: engine host unavailable ({error}); using offline placeholder");
            return;
        }

        workspace.ViewportFrameSource = source;
        workspace.Log.Info($"viewport: engine-host frames attached ({scene})");
    }

    /// <summary>
    /// Explicit project root for a launched session. The production default is
    /// the repository root; tests and multi-project shells can point the editor
    /// at an isolated root without copying the caller's working tree.
    /// </summary>
    private static string? FindProjectRoot(string[]? args)
    {
        if (args is null)
            return null;

        for (var index = 0; index < args.Length - 1; index++)
        {
            if (!string.Equals(args[index], "--project-root", StringComparison.Ordinal))
                continue;
            var candidate = Path.GetFullPath(args[index + 1]);
            return Directory.Exists(candidate) ? candidate : null;
        }

        return null;
    }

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

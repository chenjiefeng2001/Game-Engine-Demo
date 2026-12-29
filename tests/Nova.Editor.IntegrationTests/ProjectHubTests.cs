using Nova.Editor.Services.Model;
using Nova.Editor.Services.Plugins;
using Nova.Editor.Services.Projects;
using Nova.Editor.Services.Viewport;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class ProjectHubTests
{
    private string _root = null!;

    [TestInitialize]
    public void Setup()
    {
        _root = Path.Combine(
            Path.GetTempPath(), "nova-project-hub", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(_root);
    }

    [TestCleanup]
    public void Cleanup()
    {
        try { Directory.Delete(_root, recursive: true); }
        catch { /* best effort */ }
    }

    [TestMethod]
    public void Launch_options_parse_cli_and_only_show_hub_for_empty_args()
    {
        var hub = ProjectLaunchOptions.Parse([]);
        Assert.IsTrue(hub.ShowHub);
        Assert.IsNull(hub.Error);

        var layoutOnly = ProjectLaunchOptions.Parse(
            ["--layout-file", Path.Combine(_root, "layout.json")]);
        Assert.IsFalse(layoutOnly.ShowHub);
        Assert.IsNull(layoutOnly.Error);
        Assert.AreEqual(Path.Combine(_root, "layout.json"),
            layoutOnly.LayoutFile);

        var root = Path.Combine(_root, "project");
        var parsed = ProjectLaunchOptions.Parse(
        [
            "--project-root", root,
            "--scene", "assets/project/Main.scene",
            "--headless",
            "--new-project", "2d-sprite",
        ]);
        Assert.IsFalse(parsed.ShowHub);
        Assert.AreEqual(Path.GetFullPath(root), parsed.ProjectRoot);
        Assert.AreEqual("assets/project/Main.scene", parsed.SceneRelativePath);
        Assert.IsTrue(parsed.Headless);
        Assert.AreEqual(ProjectTemplateKind.Sprite2D, parsed.NewProjectTemplate);
        Assert.IsNull(parsed.Error);

        Assert.IsNotNull(ProjectLaunchOptions.Parse(
            ["--new-project", "unknown", "--project-root", root]).Error);
        Assert.IsNotNull(ProjectLaunchOptions.Parse(
            ["--new-project", "empty"]).Error);
    }

    [TestMethod]
    public void Every_template_creates_a_openable_project_scene()
    {
        foreach (var template in ProjectTemplateService.Templates)
        {
            var root = Path.Combine(_root, template.Id);
            Assert.IsTrue(
                ProjectTemplateService.CreateProject(root, template.Kind,
                    out var error), error);
            Assert.IsTrue(ProjectLocator.TryResolveScene(
                root, null, out var info, out var resolveError), resolveError);
            Assert.IsNotNull(info);
            Assert.AreEqual("assets/project/Main.scene",
                info!.SceneRelativePath);
            Assert.IsTrue(File.Exists(info.SceneFullPath));
            Assert.IsTrue(File.Exists(info.ManifestFullPath));
            Assert.IsTrue(File.Exists(Path.Combine(root, ".nova", "project.json")));
            var typesPath = Path.Combine(
                root, ".nova", "types", "engine_api.d.lua");
            Assert.IsTrue(File.Exists(typesPath), template.Id);
            var typeStub = File.ReadAllText(typesPath);
            StringAssert.Contains(typeStub, "---@meta");
            StringAssert.Contains(typeStub, "Engine.coroutine");
            StringAssert.Contains(typeStub, "Engine.waitFixed");
            StringAssert.Contains(typeStub, "Engine.emit");
            var document = NativeSceneDocumentLoader.Load(
                info.SceneFullPath, info.ManifestFullPath);
            Assert.AreEqual(template.Kind switch
            {
                ProjectTemplateKind.Empty => 0,
                ProjectTemplateKind.Sprite2D => 1,
                ProjectTemplateKind.Scene3D => 4,
                ProjectTemplateKind.ScriptDemo => 2,
                _ => -1,
            }, document.Root.Descendants().Count(), template.Id);
        }

        var spritePng = Path.Combine(
            _root, "2d-sprite", "assets", "project", "tex", "player.png");
        var header = File.ReadAllBytes(spritePng);
        CollectionAssert.AreEqual(
            new byte[] { 0x89, 0x50, 0x4E, 0x47 }, header[..4]);

        var script = File.ReadAllText(Path.Combine(
            _root, "script-demo", "assets", "project", "main.lua"));
        StringAssert.Contains(script, "function OnCreate()");
        StringAssert.Contains(script, "function OnUpdate(dt)");

        var pluginsRoot = Path.Combine(_root, "script-demo", "plugins");
        Assert.IsTrue(File.Exists(Path.Combine(
            pluginsRoot, "sample", "plugin.json")));
        var pluginScript = File.ReadAllText(Path.Combine(
            pluginsRoot, "sample", "plugin.lua"));
        StringAssert.Contains(pluginScript, "function OnUpdate(dt)");
        var pluginSnapshot = PluginCatalogService.Scan(pluginsRoot);
        Assert.IsNull(pluginSnapshot.Error);
        Assert.AreEqual(1, pluginSnapshot.Entries.Count);
        var samplePlugin = pluginSnapshot.Entries.Single();
        Assert.AreEqual("SamplePlugin", samplePlugin.Id);
        Assert.AreEqual("script", samplePlugin.Kind);
        Assert.AreEqual(PluginCatalogState.Validated, samplePlugin.State);
        Assert.IsFalse(Directory.Exists(
            Path.Combine(_root, "empty", "plugins")),
            "non-script-demo templates do not ship sample plugins");
    }

    [TestMethod]
    public void Template_creation_rejects_a_nonempty_destination()
    {
        var root = Path.Combine(_root, "busy");
        Directory.CreateDirectory(root);
        File.WriteAllText(Path.Combine(root, "keep.txt"), "x");

        Assert.IsFalse(ProjectTemplateService.CreateProject(
            root, ProjectTemplateKind.Empty, out var error));
        Assert.IsFalse(string.IsNullOrWhiteSpace(error));
        Assert.IsTrue(File.Exists(Path.Combine(root, "keep.txt")));
    }

    [TestMethod]
    public void Project_locator_rejects_traversal_and_missing_scenes()
    {
        var root = Path.Combine(_root, "located");
        Assert.IsTrue(ProjectTemplateService.CreateProject(
            root, ProjectTemplateKind.Empty, out var error), error);
        Assert.IsFalse(ProjectLocator.TryResolveScene(
            root, "../escape.scene", out _, out var traversalError));
        Assert.IsFalse(string.IsNullOrWhiteSpace(traversalError));
        Assert.IsFalse(ProjectLocator.TryResolveScene(
            root, "assets/project/Missing.scene", out _, out var missingError));
        Assert.IsFalse(string.IsNullOrWhiteSpace(missingError));
    }

    [TestMethod]
    public void Recent_projects_validate_paths_and_bound_history()
    {
        var storePath = Path.Combine(_root, "recent.json");
        var store = new RecentProjectStore(storePath);
        Assert.AreEqual(0, store.Load().Count);

        var validRoot = Path.Combine(_root, "valid");
        Assert.IsTrue(ProjectTemplateService.CreateProject(
            validRoot, ProjectTemplateKind.Empty, out var error), error);
        store.AddOrUpdate(validRoot, "assets/project/Main.scene");
        var missingRoot = Path.Combine(_root, "missing");
        store.AddOrUpdate(missingRoot, "assets/project/Main.scene");

        var snapshots = store.Snapshot();
        Assert.AreEqual(2, snapshots.Count);
        var valid = snapshots.Single(entry => entry.Entry.Path == validRoot);
        Assert.IsTrue(valid.IsValid);
        Assert.IsTrue(File.Exists(valid.ThumbnailPath ??
            Path.Combine(validRoot, "assets", "project", "tex", "player.png"))
            || valid.ThumbnailPath is null);
        var broken = snapshots.Single(entry => entry.Entry.Path == missingRoot);
        Assert.IsFalse(broken.IsValid);
        Assert.IsFalse(string.IsNullOrWhiteSpace(broken.ValidationError));

        for (var i = 0; i < RecentProjectStore.MaxEntries + 4; i++)
        {
            var root = Path.Combine(_root, $"bulk-{i:D2}");
            Directory.CreateDirectory(root);
            store.AddOrUpdate(root, "assets/project/Main.scene");
        }
        Assert.AreEqual(RecentProjectStore.MaxEntries, store.Load().Count);
        store.Remove(missingRoot);
        Assert.IsFalse(store.Load().Any(entry =>
            entry.Path == missingRoot));
    }
}

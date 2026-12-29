using Nova.Editor.Services;
using Nova.Editor.Services.Assets;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Prefabs;
using Nova.UI;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// EC-02 cross-domain asset move: the file moves (GUID preserved) and every
/// managed scene reference is rewritten in the same undo transaction, so the
/// projection never resolves a stale path after a rename.
/// </summary>
[TestClass]
public sealed class AssetReferenceRewriteTests
{
    private string _root = null!;

    [TestInitialize]
    public void Setup()
    {
        _root = Path.Combine(Path.GetTempPath(), "nova-asset-refs", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(Path.Combine(_root, "sprites"));
        Directory.CreateDirectory(Path.Combine(_root, "moved"));
    }

    [TestCleanup]
    public void Cleanup()
    {
        try { Directory.Delete(_root, recursive: true); } catch { /* best effort */ }
    }

    [TestMethod]
    public void Move_rewrites_scene_references_in_one_undo_transaction()
    {
        WriteFile("sprites/player.png");
        WriteFile("sprites/enemy.png");
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var workspace = EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        var enemy = workspace.Document.Find(new UiId("entity.enemy"))!;
        Assert.AreEqual("sprites/player.png", player.GetProperty("sprite.asset"));

        var result = workspace.MoveAsset(catalog, "sprites/player.png", "moved/player.png");

        Assert.IsTrue(result.Success, result.Message);
        Assert.AreEqual("moved/player.png", player.GetProperty("sprite.asset"));
        Assert.AreEqual("sprites/enemy.png", enemy.GetProperty("sprite.asset"));
        Assert.IsTrue(File.Exists(Path.Combine(_root, "moved", "player.png")));
        Assert.IsFalse(File.Exists(Path.Combine(_root, "sprites", "player.png")));
        Assert.IsNotNull(catalog.FindByRelativePath("moved/player.png"));
        Assert.IsTrue(workspace.HasUnsavedScene);
        Assert.AreEqual(1, workspace.History.UndoCount);

        workspace.History.Undo();

        Assert.AreEqual("sprites/player.png", player.GetProperty("sprite.asset"));
        Assert.IsTrue(File.Exists(Path.Combine(_root, "sprites", "player.png")));
        Assert.IsFalse(File.Exists(Path.Combine(_root, "moved", "player.png")));
        Assert.IsNotNull(catalog.FindByRelativePath("sprites/player.png"));

        workspace.History.Redo();

        Assert.AreEqual("moved/player.png", player.GetProperty("sprite.asset"));
        Assert.IsTrue(File.Exists(Path.Combine(_root, "moved", "player.png")));
    }

    [TestMethod]
    public void Move_rewrites_prefab_sources_and_undoes_them_with_the_file_move()
    {
        WriteFile("sprites/player.png");
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var prefabRoot = Path.Combine(_root, "prefabs");
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"), prefabRoot: prefabRoot);
        var template = SceneNodeSchema.CreateNode(
            new UiId("entity.prefab"), "Player", "Entity");
        template.SetProperty("sprite.asset", "sprites/player.png");
        var prefab = workspace.Prefabs.Create(template);

        var result = workspace.MoveAsset(
            catalog, "sprites/player.png", "moved/player.png");

        Assert.IsTrue(result.Success, result.Message);
        var rewritten = workspace.Prefabs.Find(prefab.Id)!.Template.GetProperty("sprite.asset");
        Assert.AreEqual("moved/player.png", rewritten);

        workspace.History.Undo();

        var restored = workspace.Prefabs.Find(prefab.Id)!.Template.GetProperty("sprite.asset");
        Assert.AreEqual("sprites/player.png", restored);
        Assert.IsTrue(File.Exists(Path.Combine(_root, "sprites", "player.png")));
    }

    [TestMethod]
    public void Move_rewrites_wasm_prefab_script_references()
    {
        WriteFile("scripts/agent.wasm");
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var prefabRoot = Path.Combine(_root, "prefabs");
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"), prefabRoot: prefabRoot);
        var template = SceneNodeSchema.CreateNode(
            new UiId("entity.prefab"), "Agent", "Entity");
        template.AttachComponent(SceneComponentTypes.Script);
        template.SetProperty("script.asset", "scripts/agent.wasm");
        var prefab = workspace.Prefabs.Create(template);

        var result = workspace.MoveAsset(
            catalog, "scripts/agent.wasm", "moved/agent.wasm");

        Assert.IsTrue(result.Success, result.Message);
        var rewritten = workspace.Prefabs.Find(prefab.Id)!
            .Template.GetProperty("script.asset");
        Assert.AreEqual("moved/agent.wasm", rewritten);
        Assert.AreEqual(AssetKind.Wasm,
            catalog.FindByRelativePath("moved/agent.wasm")!.Kind);

        workspace.History.Undo();

        var restored = workspace.Prefabs.Find(prefab.Id)!
            .Template.GetProperty("script.asset");
        Assert.AreEqual("scripts/agent.wasm", restored);
        Assert.IsTrue(File.Exists(Path.Combine(_root, "scripts", "agent.wasm")));
    }

    [TestMethod]
    public void Move_rewrites_prefab_overrides_and_preserves_the_assets_prefix()
    {
        WriteFile("sprites/player.png");
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var workspace = EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
        var node = workspace.Document.Find(new UiId("entity.player"))!;
        node.PrefabSourceId = Guid.NewGuid();
        node.PrefabLocalId = "1";
        node.IsPrefabRoot = true;
        node.SetProperty("sprite.asset", "assets/sprites/player.png");
        node.SetPrefabOverride("property:sprite.asset", "assets/sprites/player.png");

        var result = workspace.MoveAsset(catalog, "sprites/player.png", "moved/player.png");

        Assert.IsTrue(result.Success, result.Message);
        Assert.AreEqual("assets/moved/player.png", node.GetProperty("sprite.asset"));
        Assert.AreEqual("assets/moved/player.png", node.PrefabOverrides["property:sprite.asset"]);

        workspace.History.Undo();

        Assert.AreEqual("assets/sprites/player.png", node.GetProperty("sprite.asset"));
        Assert.AreEqual("assets/sprites/player.png",
            node.PrefabOverrides["property:sprite.asset"]);
    }

    [TestMethod]
    public void Move_does_not_rewrite_unrelated_or_prefix_only_overlaps()
    {
        WriteFile("sprites/hit.png");
        WriteFile("sprites/hitbox.png");
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var workspace = EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
        var node = workspace.Document.Find(new UiId("entity.player"))!;
        node.SetProperty("sprite.asset", "sprites/hitbox.png");
        node.SetProperty("script.asset", "sprites/hit.png");

        var result = workspace.MoveAsset(catalog, "sprites/hit.png", "moved/hit.png");

        Assert.IsTrue(result.Success, result.Message);
        Assert.AreEqual("sprites/hitbox.png", node.GetProperty("sprite.asset"));
        Assert.AreEqual("moved/hit.png", node.GetProperty("script.asset"));
    }

    [TestMethod]
    public void Move_is_rejected_during_play_and_for_unknown_or_unusable_targets()
    {
        WriteFile("sprites/player.png");
        WriteFile("sprites/taken.png");
        Directory.CreateDirectory(Path.Combine(_root, "moved", "taken.png"));
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var workspace = EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));

        var unknown = workspace.MoveAsset(catalog, "sprites/missing.png", "moved/missing.png");
        Assert.IsFalse(unknown.Success);

        var unusable = workspace.MoveAsset(catalog, "sprites/player.png", "sprites/taken.png");
        Assert.IsFalse(unusable.Success);
        Assert.IsTrue(File.Exists(Path.Combine(_root, "sprites", "player.png")));

        Assert.AreEqual(0, workspace.History.UndoCount);
    }

    [TestMethod]
    public void Reference_rewriter_normalizes_prefix_and_slashes_only()
    {
        Assert.IsTrue(AssetReferenceRewriter.References("assets\\sprites\\a.png", "sprites/a.png"));
        Assert.IsTrue(AssetReferenceRewriter.References("/assets/sprites/a.png", "sprites/a.png"));
        Assert.IsFalse(AssetReferenceRewriter.References("sprites/ab.png", "sprites/a.png"));
        Assert.IsFalse(AssetReferenceRewriter.References(null, "sprites/a.png"));

        // The rewrite keeps the spelling's `assets/` prefix so a project that
        // stores full asset paths keeps doing so.
        Assert.AreEqual("assets/sprites/b.png",
            AssetReferenceRewriter.Rewrite("assets/sprites/a.png", "sprites/a.png", "sprites/b.png"));
        Assert.AreEqual("assets/moved/b.png",
            AssetReferenceRewriter.Rewrite("assets/sprites/a.png",
                "sprites/a.png", "moved/b.png"));
        Assert.AreEqual("sprites/b.png",
            AssetReferenceRewriter.Rewrite("sprites/a.png", "sprites/a.png", "sprites/b.png"));
        Assert.AreEqual("sprites/a.png",
            AssetReferenceRewriter.Rewrite("sprites/a.png", "sprites/b.png", "sprites/c.png"));
    }

    private void WriteFile(string relativePath)
    {
        var path = Path.Combine(_root, relativePath.Replace('/', Path.DirectorySeparatorChar));
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllText(path, "x");
    }
}

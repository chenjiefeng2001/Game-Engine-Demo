using System.Collections.Concurrent;
using Nova.Editor.Services;
using Nova.Editor.Services.Assets;
using Nova.Editor.Services.Viewport;
using Nova.Editor.Views.ViewModels;
using Nova.UI;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class AssetSafetyTests
{
    private string _root = null!;
    private string _source = null!;

    [TestInitialize]
    public void Setup()
    {
        _root = Path.Combine(Path.GetTempPath(), "nova-assets-safe", Guid.NewGuid().ToString("N"));
        _source = Path.Combine(Path.GetTempPath(), "nova-assets-safe-src", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(_root);
        Directory.CreateDirectory(_source);
    }

    [TestCleanup]
    public void Cleanup()
    {
        try { Directory.Delete(_root, recursive: true); } catch { /* best effort */ }
        try { Directory.Delete(_source, recursive: true); } catch { /* best effort */ }
    }

    [TestMethod]
    public void Path_policy_rejects_rooted_traversal_and_hidden_paths()
    {
        Assert.IsTrue(AssetPathPolicy.TryNormalize(
            "sprites/player.png", out var normalized, out _));
        Assert.AreEqual("sprites/player.png", normalized);

        Assert.IsFalse(AssetPathPolicy.TryNormalize("C:/evil.png", out _, out var drive));
        Assert.AreEqual(AssetPathError.Rooted, drive);

        Assert.IsFalse(AssetPathPolicy.TryNormalize("../evil.png", out _, out var traversal));
        Assert.AreEqual(AssetPathError.Traversal, traversal);

        Assert.IsFalse(AssetPathPolicy.TryNormalize("a/../b.png", out _, out traversal));
        Assert.AreEqual(AssetPathError.Traversal, traversal);

        Assert.IsFalse(AssetPathPolicy.TryNormalize(".nova/assets.index.json", out _, out var hidden));
        Assert.AreEqual(AssetPathError.Hidden, hidden);

        Assert.IsFalse(AssetPathPolicy.TryNormalize("sprites/.hidden.png", out _, out hidden));
        Assert.AreEqual(AssetPathError.Hidden, hidden);
    }

    [TestMethod]
    public void Import_rejects_destination_escape()
    {
        var png = WritePng("hero.png");
        var catalog = new AssetCatalog(_root);

        var result = catalog.Import(png, "C:/evil.png");

        Assert.IsFalse(result.Success);
        Assert.IsFalse(File.Exists("C:/evil.png"));
    }

    [TestMethod]
    public void Hidden_metadata_is_never_a_card_or_an_index_entry()
    {
        Directory.CreateDirectory(Path.Combine(_root, ".nova"));
        File.WriteAllText(
            Path.Combine(_root, ".nova", "assets.index.json"), "{}");
        Directory.CreateDirectory(Path.Combine(_root, ".hidden"));
        File.WriteAllText(Path.Combine(_root, ".hidden", "secret.png"), "x");
        File.WriteAllText(Path.Combine(_root, "hero.png"), "x");

        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        Assert.AreEqual(1, catalog.Assets.Count);
        Assert.AreEqual("hero.png", catalog.Assets[0].RelativePath);

        var browser = new AssetBrowserViewModel(_root);
        Assert.IsFalse(browser.Folders.Any(row => row.Name is ".nova" or ".hidden"));
        Assert.IsFalse(browser.Cards.Any(card => card.Name is ".nova" or ".hidden"));

        Assert.IsTrue(catalog.TrySaveIndex(out var error), error);
        var index = File.ReadAllText(Path.Combine(_root, ".nova", "assets.index.json"));
        Assert.IsFalse(index.Contains(".nova/assets.index.json", StringComparison.Ordinal));
        Assert.IsFalse(index.Contains(".hidden/secret.png", StringComparison.Ordinal));
    }

    [TestMethod]
    public void Index_write_failure_is_visible()
    {
        Directory.CreateDirectory(Path.Combine(_root, ".nova"));
        // A directory at the file target forces File.Move to fail deterministically.
        Directory.CreateDirectory(Path.Combine(_root, ".nova", "assets.index.json"));

        var catalog = new AssetCatalog(_root);
        Assert.IsFalse(catalog.TrySaveIndex(out var error));
        Assert.IsFalse(string.IsNullOrWhiteSpace(error));
        Assert.IsFalse(string.IsNullOrWhiteSpace(catalog.LastIndexError));
    }

    [TestMethod]
    public void Active_scene_manifest_and_prefab_are_protected_from_moves()
    {
        Directory.CreateDirectory(Path.Combine(_root, "assets", "gp01"));
        File.WriteAllText(Path.Combine(_root, "assets", "gp01", "Main.scene"), "{}");
        var catalog = new AssetCatalog(Path.Combine(_root, "assets"));
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"),
            prefabRoot: Path.Combine(_root, "assets", "prefabs"));
        workspace.AttachSceneStore(new ManagedSceneStore(
            _root, "assets/gp01/Main.scene"));

        Assert.IsNotNull(workspace.GetAssetMoveRejection("assets/gp01/Main.scene"));
        Assert.IsNotNull(workspace.GetAssetMoveRejection("assets/gp01/manifest.json"));
        Assert.IsNotNull(workspace.GetAssetMoveRejection("assets/prefabs/player.prefab"));

        var result = workspace.MoveAsset(
            catalog, "assets/gp01/Main.scene", "assets/moved/Main.scene");
        Assert.IsFalse(result.Success);
        StringAssert.Contains(result.Message!, "scene");
    }

    [TestMethod]
    public void Keyboard_assign_path_uses_the_validated_workspace_transaction()
    {
        File.WriteAllText(Path.Combine(_root, "hero.png"), "x");
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"));
        var player = workspace.Document.Find(new Nova.UI.UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);

        var browser = new AssetBrowserViewModel(_root);
        browser.AssignHandler = workspace.AssignAssetToSelection;
        var card = browser.Cards.Single(item => item.Name == "hero.png");
        browser.SelectCard(card);

        Assert.IsTrue(browser.AssignSelectedCommand.CanExecute(null));
        browser.AssignSelectedCommand.Execute(null);

        Assert.AreEqual("hero.png", player.GetProperty("sprite.asset"));
        Assert.IsTrue(workspace.History.UndoCount > 0);
    }

    [TestMethod]
    public void Keyboard_assign_of_a_mesh_adds_the_mesh_component_in_one_undo_step()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"));
        var player = workspace.Document.Find(new Nova.UI.UiId("entity.player"))!;
        Assert.IsFalse(player.HasComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.Mesh));
        workspace.Selection.Select(player.Id);

        var before = workspace.History.UndoCount;
        var result = workspace.AssignAssetToSelection("meshes/box.obj");

        Assert.IsTrue(result.Success, result.Message);
        Assert.IsTrue(player.HasComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.Mesh));
        Assert.AreEqual("meshes/box.obj", player.GetProperty("mesh.asset"));
        Assert.AreEqual(before + 1, workspace.History.UndoCount);

        workspace.History.Undo();
        Assert.IsFalse(player.HasComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.Mesh));
        Assert.IsNull(player.GetProperty("mesh.asset"));
    }

    [TestMethod]
    public void Keyboard_assign_of_a_material_requires_and_binds_a_mesh()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"));
        var player = workspace.Document.Find(new Nova.UI.UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);

        var before = workspace.History.UndoCount;
        var missingMesh = workspace.AssignAssetToSelection("materials/skin.mat");
        Assert.IsFalse(missingMesh.Success);
        Assert.AreEqual(before, workspace.History.UndoCount);
        Assert.IsFalse(player.HasComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.Mesh));

        var mesh = workspace.AssignAssetToSelection("meshes/box.obj");
        Assert.IsTrue(mesh.Success, mesh.Message);
        var afterMesh = workspace.History.UndoCount;

        var result = workspace.AssignAssetToSelection("materials/skin.mat");
        Assert.IsTrue(result.Success, result.Message);
        Assert.AreEqual("materials/skin.mat", player.GetProperty("mesh.material"));
        Assert.AreEqual(afterMesh + 1, workspace.History.UndoCount);

        workspace.History.Undo();
        Assert.AreEqual(string.Empty, player.GetProperty("mesh.material"));
        Assert.AreEqual("meshes/box.obj", player.GetProperty("mesh.asset"));
    }

    [TestMethod]
    public void Asset_drop_routes_mesh_and_script_to_their_component_contracts()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"));
        var player = workspace.Document.Find(new Nova.UI.UiId("entity.player"))!;
        Assert.IsFalse(player.HasComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.Script));

        var before = workspace.History.UndoCount;
        var script = workspace.AssignAsset(player.Id, "scripts/hello.lua");

        Assert.IsTrue(script.Success, script.Message);
        Assert.IsTrue(player.HasComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.Script));
        Assert.AreEqual("scripts/hello.lua", player.GetProperty("script.asset"));
        Assert.AreEqual(before + 1, workspace.History.UndoCount);

        var mesh = workspace.AssignAsset(player.Id, "meshes/box.glb");

        Assert.IsTrue(mesh.Success, mesh.Message);
        Assert.IsTrue(player.HasComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.Mesh));
        Assert.AreEqual("meshes/box.glb", player.GetProperty("mesh.asset"));

        workspace.History.Undo();
        Assert.IsFalse(player.HasComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.Mesh));
        workspace.History.Undo();
        Assert.IsFalse(player.HasComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.Script));
        Assert.IsNull(player.GetProperty("script.asset"));
    }

    [TestMethod]
    public void Creating_an_entity_from_a_mesh_drop_uses_only_the_mesh_contract()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"));

        var result = workspace.AddEntityFromAsset("meshes/box.glb");

        Assert.IsTrue(result.Success, result.Message);
        var created = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.IsTrue(created.HasComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.Mesh));
        Assert.IsFalse(created.HasComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.Sprite));
        Assert.IsFalse(created.HasProperty("sprite.asset"));
        Assert.AreEqual("meshes/box.glb", created.GetProperty("mesh.asset"));

        workspace.History.Undo();
        Assert.IsNull(workspace.Document.Find(created.Id));
    }

    [TestMethod]
    public void Viewport_drop_cursor_accepts_entity_kinds_but_rejects_material()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"));

        Assert.IsTrue(workspace.CanCreateEntityFromAsset("sprites/hero.png"));
        Assert.IsTrue(workspace.CanCreateEntityFromAsset("meshes/box.glb"));
        Assert.IsFalse(workspace.CanCreateEntityFromAsset("materials/hero.mat"));
        Assert.IsTrue(workspace.CanPlaceAsset("meshes/box.glb"));
        Assert.IsFalse(workspace.CanPlaceAsset("materials/hero.mat"));
    }

    [TestMethod]
    public void New_entity_from_asset_still_rejects_material_drops()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"));
        var before = workspace.History.UndoCount;
        var roots = workspace.Document.Roots.Count;

        var result = workspace.AddEntityFromAsset("materials/hero.mat");

        Assert.IsFalse(result.Success);
        Assert.AreEqual(before, workspace.History.UndoCount);
        Assert.AreEqual(roots, workspace.Document.Roots.Count);
    }

    [TestMethod]
    public void Assign_action_is_disabled_for_asset_kinds_without_an_entity_binding()
    {
        File.WriteAllText(Path.Combine(_root, "hero.png"), "x");
        File.WriteAllText(Path.Combine(_root, "box.obj"), "o");
        File.WriteAllText(Path.Combine(_root, "move.lua"), "l");
        File.WriteAllText(Path.Combine(_root, "skin.mat"), "m");
        File.WriteAllText(Path.Combine(_root, "arena.scene"), "{}");
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"));
        var browser = new AssetBrowserViewModel(_root);
        browser.AssignHandler = _ => CommandResult.Ok();
        browser.CanAssignHandler = workspace.CanAssignAsset;

        foreach (var name in new[] { "hero.png", "box.obj", "move.lua", "skin.mat" })
        {
            browser.SelectCard(browser.Cards.Single(card => card.Name == name));
            Assert.IsTrue(
                browser.AssignSelectedCommand.CanExecute(null),
                $"Assign should be enabled for {name}");
        }

        foreach (var name in new[] { "arena.scene" })
        {
            browser.SelectCard(browser.Cards.Single(card => card.Name == name));
            Assert.IsFalse(
                browser.AssignSelectedCommand.CanExecute(null),
                $"Assign should be disabled for {name}");
        }
    }

    [TestMethod]
    public void Asset_binding_capability_matches_the_assign_routing_for_every_kind()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"));
        var cases = new (string Path, AssetKind Kind, bool Expected)[]
        {
            ("sprites/hero.png", AssetKind.Image, true),
            ("meshes/box.obj", AssetKind.Mesh, true),
            ("scripts/move.lua", AssetKind.Script, true),
            ("scripts/move.cs", AssetKind.Code, false),
            ("scripts/move.py", AssetKind.Code, false),
            ("scripts/move.js", AssetKind.Code, false),
            ("scripts/module.wasm", AssetKind.Wasm, true),
            ("materials/skin.mat", AssetKind.Material, true),
            ("scenes/arena.scene", AssetKind.Scene, false),
            ("prefabs/hero.prefab", AssetKind.Prefab, false),
            ("audio/hit.wav", AssetKind.Audio, false),
            ("shaders/glow.glsl", AssetKind.Shader, false),
            ("notes/readme.txt", AssetKind.Unknown, false),
        };

        foreach (var (path, kind, expected) in cases)
        {
            Assert.AreEqual(kind, AssetCatalog.Classify(path), path);
            Assert.AreEqual(expected, workspace.CanAssignAsset(path), path);
        }
    }

    [TestMethod]
    public void Lua_and_wasm_are_executable_script_assets_and_code_is_not()
    {
        File.WriteAllText(Path.Combine(_root, "scripts_move.lua"), "-- lua\n");
        File.WriteAllText(Path.Combine(_root, "scripts_move.cs"), "class C {}\n");
        File.WriteAllText(Path.Combine(_root, "scripts_move.py"), "print(1)\n");
        File.WriteAllText(Path.Combine(_root, "scripts_move.js"), "console.log(1)\n");
        File.WriteAllBytes(Path.Combine(_root, "scripts_move.wasm"),
            [0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00]);
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"));
        workspace.AssetCatalog = catalog;

        Assert.AreEqual(AssetKind.Script, AssetCatalog.Classify("scripts/move.lua"));
        Assert.AreEqual(AssetKind.Code, AssetCatalog.Classify("scripts/move.cs"));
        Assert.AreEqual(AssetKind.Code, AssetCatalog.Classify("scripts/move.py"));
        Assert.AreEqual(AssetKind.Code, AssetCatalog.Classify("scripts/move.js"));
        Assert.AreEqual(AssetKind.Wasm, AssetCatalog.Classify("scripts/move.wasm"));
        Assert.IsTrue(AssetReferenceValidator.TryNormalize(
            "script.asset", "scripts/move.lua", out _, out _));
        Assert.IsFalse(AssetReferenceValidator.TryNormalize(
            "script.asset", "scripts/move.cs", out _, out var error));
        Assert.IsFalse(string.IsNullOrWhiteSpace(error));
        Assert.IsTrue(AssetReferenceValidator.TryNormalize(
            "script.asset", "scripts/move.wasm", out _, out var wasmError));
        Assert.IsTrue(string.IsNullOrWhiteSpace(wasmError));
        Assert.IsTrue(AssetReferenceValidator.TryValidate(
            "script.asset", "scripts/move.wasm", catalog, out _, out var wasmValidateError));
        Assert.IsTrue(string.IsNullOrWhiteSpace(wasmValidateError));
        Assert.IsFalse(workspace.CanAssignAsset("scripts/move.cs"));
        Assert.IsFalse(workspace.CanCreateEntityFromAsset("scripts/move.cs"));
        Assert.IsTrue(workspace.CanAssignAsset("scripts/move.wasm"));
        Assert.IsTrue(workspace.CanCreateEntityFromAsset("scripts/move.wasm"));
        Assert.IsTrue(workspace.CanAssignAsset("scripts/move.lua"));
        var wasmAssignment = workspace.AssignAsset(
            workspace.Document.Root.Id, "scripts/move.wasm");
        Assert.IsTrue(wasmAssignment.Success, wasmAssignment.Message);
        Assert.IsTrue(workspace.Document.Root.Children[^1].HasComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.Script));
        Assert.AreEqual("scripts/move.wasm",
            workspace.Document.Root.Children[^1].GetProperty("script.asset"));
        workspace.History.Undo();
        Directory.CreateDirectory(Path.Combine(_root, "modules"));
        var moved = workspace.MoveAsset(catalog, "scripts_move.wasm",
            "scripts/modules/move.wasm");
        Assert.IsTrue(moved.Success, moved.Message);
        Assert.IsTrue(File.Exists(Path.Combine(_root, "scripts", "modules",
            "move.wasm")));
        Assert.AreEqual(AssetKind.Wasm,
            catalog.FindByRelativePath("scripts/modules/move.wasm")!.Kind);
    }

    [TestMethod]
    public void Dropping_an_assignable_asset_on_the_scene_root_creates_an_entity()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"));
        var root = workspace.Document.Root;
        var before = root.Children.Count;

        var mesh = workspace.AssignAsset(root.Id, "meshes/box.glb");

        Assert.IsTrue(mesh.Success, mesh.Message);
        Assert.AreEqual(before + 1, root.Children.Count);
        var created = root.Children[^1];
        Assert.IsTrue(created.HasComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.Mesh));
        Assert.IsFalse(created.HasComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.Sprite));
        Assert.AreEqual("meshes/box.glb", created.GetProperty("mesh.asset"));

        var script = workspace.AssignAsset(root.Id, "scripts/move.lua");

        Assert.IsTrue(script.Success, script.Message);
        Assert.AreEqual(before + 2, root.Children.Count);
        var scripted = root.Children[^1];
        Assert.IsTrue(scripted.HasComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.Script));
        Assert.AreEqual("scripts/move.lua", scripted.GetProperty("script.asset"));

        workspace.History.Undo();
        workspace.History.Undo();
        Assert.AreEqual(before, root.Children.Count);
    }

    [TestMethod]
    public void Wasm_asset_creates_a_script_entity_through_workspace_routing()
    {
        Directory.CreateDirectory(Path.Combine(_root, "scripts"));
        File.WriteAllBytes(Path.Combine(_root, "scripts", "agent.wasm"),
            [0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00]);
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"));
        workspace.AssetCatalog = catalog;
        var before = workspace.Document.Root.Children.Count;

        var result = workspace.AddEntityFromAsset(
            "scripts/agent.wasm", workspace.Document.Root.Id);

        Assert.IsTrue(result.Success, result.Message);
        Assert.AreEqual(before + 1, workspace.Document.Root.Children.Count);
        var created = workspace.Document.Root.Children[^1];
        Assert.IsTrue(created.HasComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.Script));
        Assert.IsFalse(created.HasComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.Sprite));
        Assert.AreEqual("scripts/agent.wasm",
            created.GetProperty("script.asset"));
    }

    [TestMethod]
    public void Keyboard_assign_keeps_the_legacy_mesh_renderer_contract()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"));
        var player = workspace.Document.Find(new Nova.UI.UiId("entity.player"))!;
        player.AttachComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.MeshRenderer);
        Nova.Editor.Services.Model.SceneNodeSchema.ApplyDefaults(
            player, Nova.Editor.Services.Model.SceneComponentTypes.MeshRenderer);
        workspace.Selection.Select(player.Id);

        var result = workspace.AssignAssetToSelection("meshes/box.glb");

        Assert.IsTrue(result.Success, result.Message);
        Assert.IsFalse(player.HasComponent(
            Nova.Editor.Services.Model.SceneComponentTypes.Mesh));
        Assert.AreEqual("meshes/box.glb", player.GetProperty("meshRenderer.mesh"));

        workspace.History.Undo();
        Assert.AreEqual("meshes/placeholder.obj",
            player.GetProperty("meshRenderer.mesh"));
    }

    [TestMethod]
    public void Material_assets_have_no_entity_binding_and_are_rejected_honestly()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"));
        var player = workspace.Document.Find(new Nova.UI.UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);

        var before = workspace.History.UndoCount;
        var result = workspace.AssignAssetToSelection("materials/probe.mat");

        Assert.IsFalse(result.Success);
        StringAssert.Contains(result.Message!, "Material");
        Assert.AreEqual(before, workspace.History.UndoCount);
        Assert.IsFalse(player.HasProperty("meshRenderer.material"));
    }

    [TestMethod]
    public void Rename_delete_and_create_folder_are_undoable()
    {
        File.WriteAllText(Path.Combine(_root, "hero.png"), "hero");
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var originalId = catalog.FindByRelativePath("hero.png")!.Id;
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"));

        Assert.IsTrue(workspace.CreateAssetFolder(catalog, "sprites").Success);
        Assert.IsTrue(Directory.Exists(Path.Combine(_root, "sprites")));

        workspace.History.Undo();
        Assert.IsFalse(Directory.Exists(Path.Combine(_root, "sprites")));
        workspace.History.Redo();
        Assert.IsTrue(Directory.Exists(Path.Combine(_root, "sprites")));

        var renamed = workspace.RenameAsset(catalog, "hero.png", "hero-2.png");
        Assert.IsTrue(renamed.Success, renamed.Message);
        Assert.IsTrue(File.Exists(Path.Combine(_root, "hero-2.png")));

        workspace.History.Undo();
        Assert.IsTrue(File.Exists(Path.Combine(_root, "hero.png")));

        var deleted = workspace.DeleteAsset(catalog, "hero.png");
        Assert.IsTrue(deleted.Success, deleted.Message);
        Assert.IsFalse(File.Exists(Path.Combine(_root, "hero.png")));
        Assert.IsNull(catalog.FindById(originalId));

        workspace.History.Undo();
        Assert.IsTrue(File.Exists(Path.Combine(_root, "hero.png")));
        Assert.AreEqual(originalId, catalog.FindByRelativePath("hero.png")!.Id);
    }

    [TestMethod]
    public void Delete_rejects_an_asset_referenced_by_the_scene()
    {
        File.WriteAllText(Path.Combine(_root, "hero.png"), "hero");
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"));
        var player = workspace.Document.Find(new Nova.UI.UiId("entity.player"))!;
        player.SetProperty("sprite.asset", "hero.png");

        var result = workspace.DeleteAsset(catalog, "hero.png");

        Assert.IsFalse(result.Success);
        Assert.IsTrue(File.Exists(Path.Combine(_root, "hero.png")));
    }

    [TestMethod]
    public async Task Deferred_browser_scan_populates_cards_off_the_constructor()
    {
        File.WriteAllText(Path.Combine(_root, "hero.png"), "hero");
        var browser = new AssetBrowserViewModel(_root, deferInitialScan: true);

        Assert.AreEqual(0, browser.Cards.Count);
        Assert.IsFalse(browser.HasCards);

        await browser.RebuildAsync();

        Assert.AreEqual(1, browser.Cards.Count);
        Assert.IsTrue(browser.HasCards);
        Assert.AreEqual("hero.png", browser.Cards[0].Name);
    }

    [TestMethod]
    public void Asset_browser_state_round_trips_through_the_layout()
    {
        var state = new Nova.UI.Core.Layout.AssetBrowserState
        {
            SearchText = "hero",
            FolderPath = "sprites",
            Zoom = 1.4,
            SortMode = "Size",
        };
        var layout = Nova.UI.Core.Layout.WorkspaceLayout.Default with
        {
            AssetBrowser = state,
        };
        var json = Nova.UI.Core.Layout.WorkspaceLayoutSerializer.Serialize(layout);
        var parsed = Nova.UI.Core.Layout.WorkspaceLayoutSerializer.Deserialize(json);

        Assert.AreEqual("hero", parsed.Layout.AssetBrowser!.SearchText);
        Assert.AreEqual("sprites", parsed.Layout.AssetBrowser.FolderPath);
        Assert.AreEqual(1.4, parsed.Layout.AssetBrowser.Zoom, 0.001);
        Assert.AreEqual("Size", parsed.Layout.AssetBrowser.SortMode);

        var browser = new AssetBrowserViewModel(_root);
        browser.ApplyState(state);
        Assert.AreEqual("hero", browser.SearchText);
        Assert.AreEqual(1.4, browser.Zoom, 0.001);
        Assert.AreEqual(AssetSortMode.Size, browser.SortMode);
    }

    [TestMethod]
    public void Asset_capabilities_follow_the_real_root()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"));
        Assert.IsFalse(workspace.Capabilities.Supports(
            Nova.UI.Core.Capabilities.EditorFeatureIds.AssetImport));

        workspace.AssetRootPath = _root;

        Assert.IsTrue(workspace.Capabilities.Supports(
            Nova.UI.Core.Capabilities.EditorFeatureIds.AssetImport));
        Assert.IsTrue(workspace.Capabilities.Supports(
            Nova.UI.Core.Capabilities.EditorFeatureIds.AssetPreview));
    }

    [TestMethod]
    public void Index_failure_reaches_the_browser_status()
    {
        File.WriteAllText(Path.Combine(_root, "hero.png"), "hero");
        Directory.CreateDirectory(Path.Combine(_root, "target"));
        Directory.CreateDirectory(Path.Combine(_root, ".nova"));
        Directory.CreateDirectory(Path.Combine(_root, ".nova", "assets.index.json"));
        var browser = new AssetBrowserViewModel(_root);

        Assert.IsTrue(browser.MoveAsset("hero.png", "target"));
        StringAssert.Contains(browser.ImportMessage, "index");
    }

    [TestMethod]
    public void Undo_move_refreshes_the_asset_browser_projection()
    {
        File.WriteAllText(Path.Combine(_root, "hero.png"), "hero");
        Directory.CreateDirectory(Path.Combine(_root, "moved"));
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"));
        var browser = new AssetBrowserViewModel(_root)
        {
            MoveHandler = workspace.MoveAsset,
            MoveGuard = workspace.GetAssetMoveRejection,
        };
        browser.SelectCard(browser.Cards.Single(card => card.Name == "hero.png"));

        Assert.IsTrue(browser.MoveAsset("hero.png", "moved"));
        Assert.IsTrue(browser.Cards.Any(card => card.Name == "hero.png" && card.RelativePath == "hero.png") == false);

        workspace.History.Undo();

        Assert.IsTrue(browser.Cards.Any(card =>
            card.Name == "hero.png" && card.RelativePath == "hero.png"));
    }

    [TestMethod]
    public void Asset_catalog_and_preview_text_has_no_legacy_hardcoded_phrases()
    {
        var root = FindRepositoryRoot();
        Assert.IsNotNull(root, "repository root");
        var catalog = File.ReadAllText(Path.Combine(
            root, "src", "Nova.Editor.Services", "Assets", "AssetCatalog.cs"));
        var validator = File.ReadAllText(Path.Combine(
            root, "src", "Nova.Editor.Services", "Assets", "AssetReferenceValidator.cs"));

        foreach (var phrase in new[]
                 {
                     "no preview provider",
                     "dimensions unavailable",
                     "an image",
                     "a mesh",
                     "a material",
                     "no importer",
                 })
        {
            Assert.IsFalse(catalog.Contains(phrase, StringComparison.Ordinal), phrase);
            Assert.IsFalse(validator.Contains(phrase, StringComparison.Ordinal), phrase);
        }
    }

    [TestMethod]
    public async Task Async_rebuild_keeps_the_catalog_consistent()
    {
        File.WriteAllText(Path.Combine(_root, "a.png"), "a");
        File.WriteAllText(Path.Combine(_root, "b.png"), "b");
        var catalog = new AssetCatalog(_root);

        await catalog.RebuildAsync();

        Assert.AreEqual(2, catalog.Assets.Count);
        Assert.IsTrue(catalog.Assets.All(asset => asset.Exists));
    }

    [TestMethod]
    public async Task Async_rebuild_reports_scan_progress()
    {
        for (var index = 0; index < 40; ++index)
            File.WriteAllText(Path.Combine(_root, $"image-{index:00}.png"), "x");

        var catalog = new AssetCatalog(_root);
        var reports = new ConcurrentQueue<AssetScanProgress>();

        await catalog.RebuildAsync(progress: new InlineProgress(reports));

        Assert.AreEqual(40, catalog.Assets.Count);
        Assert.IsFalse(reports.IsEmpty);
        Assert.IsTrue(reports.Any(report => report.ScannedFiles == report.TotalFiles));
    }

    [TestMethod]
    public void Junction_below_the_root_cannot_escape_the_catalog()
    {
        var outside = Path.Combine(
            Path.GetTempPath(), "nova-assets-outside", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(outside);
        var junction = Path.Combine(_root, "linked");
        try
        {
            File.WriteAllText(Path.Combine(outside, "secret.png"), "secret");
            if (!TryCreateJunction(junction, outside))
                Assert.Inconclusive("Junction creation is unavailable in this environment.");

            var escapePath = Path.Combine(junction, "secret.png");
            Assert.IsTrue(AssetPathPolicy.ContainsReparsePoint(_root, escapePath));
            Assert.IsFalse(AssetPathPolicy.IsSafeFullPath(_root, escapePath, out var error));
            Assert.AreEqual(AssetPathError.ReparsePoint, error);

            var catalog = new AssetCatalog(_root);
            catalog.Rebuild();

            Assert.IsFalse(catalog.Assets.Any(
                asset => asset.RelativePath.Contains("secret", StringComparison.OrdinalIgnoreCase)));
            Assert.ThrowsException<ArgumentException>(
                () => catalog.Ensure("linked/secret.png"));
        }
        finally
        {
            try { Directory.Delete(junction); } catch { /* best effort */ }
            try { Directory.Delete(outside, recursive: true); } catch { /* best effort */ }
        }
    }

    private static bool TryCreateJunction(string linkPath, string targetPath)
    {
        try
        {
            var start = new System.Diagnostics.ProcessStartInfo(
                "cmd.exe", $"/c mklink /J \"{linkPath}\" \"{targetPath}\"")
            {
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
            };
            using var process = System.Diagnostics.Process.Start(start);
            if (process is null)
                return false;
            process.WaitForExit(10000);
            return process.ExitCode == 0 && Directory.Exists(linkPath);
        }
        catch (Exception ex) when (ex is IOException
                                       or UnauthorizedAccessException
                                       or System.ComponentModel.Win32Exception)
        {
            return false;
        }
    }

    private sealed class InlineProgress(ConcurrentQueue<AssetScanProgress> reports)
        : IProgress<AssetScanProgress>
    {
        public void Report(AssetScanProgress value) => reports.Enqueue(value);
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

    private string WritePng(string name)
    {
        var path = Path.Combine(_source, name);
        var bytes = new byte[24];
        bytes[0] = 0x89;
        bytes[1] = (byte)'P';
        bytes[2] = (byte)'N';
        bytes[3] = (byte)'G';
        bytes[12] = (byte)'I';
        bytes[13] = (byte)'H';
        bytes[14] = (byte)'D';
        bytes[15] = (byte)'R';
        File.WriteAllBytes(path, bytes);
        return path;
    }
}

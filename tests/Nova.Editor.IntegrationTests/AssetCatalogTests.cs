using Nova.Editor.Services.Assets;
using Nova.Editor.Views.ViewModels;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// EC-02 managed asset identity and preview contract: GUID survives move/rename,
/// unsupported formats are rejected with a reason, missing assets are detected and
/// previews read real file headers.
/// </summary>
[TestClass]
public sealed class AssetCatalogTests
{
    private string _root = null!;
    private string _source = null!;

    [TestInitialize]
    public void Setup()
    {
        _root = Path.Combine(Path.GetTempPath(), "nova-assets-ec02", Guid.NewGuid().ToString("N"));
        _source = Path.Combine(Path.GetTempPath(), "nova-assets-src", Guid.NewGuid().ToString("N"));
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
    public void Import_is_supported_by_type_and_rejects_unknown_extensions()
    {
        var png = WritePng("hero.png", 64, 32);
        var txt = Path.Combine(_source, "notes.txt");
        File.WriteAllText(txt, "not an asset");
        var catalog = new AssetCatalog(_root);

        var imported = catalog.Import(png);
        var rejected = catalog.Import(txt);

        Assert.IsTrue(imported.Success, imported.Error);
        Assert.IsNotNull(imported.Asset);
        Assert.AreEqual(AssetKind.Image, imported.Asset!.Kind);
        Assert.IsTrue(File.Exists(imported.Asset.FullPath));
        Assert.IsFalse(rejected.Success);
        StringAssert.Contains(rejected.Error!, "no importer");
        Assert.AreEqual(1, catalog.Assets.Count);
    }

    [TestMethod]
    public void Move_and_rename_preserve_asset_identity()
    {
        var catalog = new AssetCatalog(_root);
        var imported = catalog.Import(WritePng("hero.png", 8, 8));
        var id = imported.Asset!.Id;

        Assert.IsTrue(catalog.Move(imported.Asset, "sprites/hero.png"));
        Assert.AreEqual(id, imported.Asset.Id);
        Assert.AreEqual("sprites/hero.png", imported.Asset.RelativePath);
        Assert.AreEqual(AssetKind.Image, imported.Asset.Kind);

        Assert.IsTrue(catalog.Rename(imported.Asset, "player.png"));
        Assert.AreEqual(id, imported.Asset.Id);
        Assert.AreEqual("sprites/player.png", imported.Asset.RelativePath);
        Assert.AreEqual(id, catalog.FindById(id)!.Id);
        Assert.IsNull(catalog.FindByRelativePath("hero.png"));
    }

    [TestMethod]
    public void Rescan_detects_missing_and_restores_the_same_record_when_the_file_returns()
    {
        var catalog = new AssetCatalog(_root);
        var imported = catalog.Import(WritePng("hero.png", 8, 8));
        var id = imported.Asset!.Id;

        File.Delete(imported.Asset.FullPath);
        catalog.Rebuild();

        Assert.IsFalse(imported.Asset.Exists);
        Assert.AreEqual("missing", imported.Asset.Status);
        Assert.AreEqual(id, catalog.FindById(id)!.Id);

        File.Copy(WritePng("hero-copy.png", 8, 8), imported.Asset.FullPath);
        catalog.Rebuild();

        Assert.IsTrue(imported.Asset.Exists);
        Assert.IsNull(imported.Asset.Status);
    }

    [TestMethod]
    public void Preview_reads_real_png_dimensions_and_audio_wav_metadata()
    {
        var catalog = new AssetCatalog(_root);
        var png = catalog.Import(WritePng("hero.png", 320, 180)).Asset!;
        var wav = catalog.Import(WriteWav("theme.wav", byteRate: 1000, length: 1044)).Asset!;

        var image = catalog.Preview(png);
        CollectionAssert.Contains(image.Lines.ToArray(), "320 x 180 px");

        var audio = catalog.Preview(wav);
        CollectionAssert.Contains(audio.Lines.ToArray(), "1.044 s");
        CollectionAssert.Contains(audio.Lines.ToArray(), "1 Hz · 1 ch · 8 bit");
    }

    [TestMethod]
    public void Preview_reads_obj_geometry_and_bounds()
    {
        var objPath = Path.Combine(_source, "quad.obj");
        File.WriteAllText(objPath,
            "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
        var catalog = new AssetCatalog(_root);
        var mesh = catalog.Import(objPath).Asset!;

        var preview = catalog.Preview(mesh);

        CollectionAssert.Contains(preview.Lines.ToArray(), "3 vertices");
        CollectionAssert.Contains(preview.Lines.ToArray(), "1 faces");
        CollectionAssert.Contains(preview.Lines.ToArray(),
            "bounds 0,0,0 .. 1,1,0");
    }

    [TestMethod]
    public void Wasm_modules_are_supported_and_preview_validates_the_real_header()
    {
        var valid = Path.Combine(_source, "probe.wasm");
        File.WriteAllBytes(valid, [0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00]);
        var invalid = Path.Combine(_source, "broken.wasm");
        File.WriteAllBytes(invalid, [0x00, 0x61, 0x73, 0x6d, 0x02, 0x00, 0x00, 0x00]);
        var truncated = Path.Combine(_source, "truncated.wasm");
        File.WriteAllBytes(truncated, [0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x05, 0x00]);
        var sectioned = Path.Combine(_source, "sectioned.wasm");
        File.WriteAllBytes(sectioned, [0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x00, 0x02, 0x01, 0x61]);
        var catalog = new AssetCatalog(_root);

        Assert.IsTrue(AssetCatalog.IsSupported("scripts/probe.wasm"));
        CollectionAssert.Contains(AssetCatalog.ImportableExtensions.ToArray(), ".wasm");
        var good = catalog.Import(valid);
        var bad = catalog.Import(invalid);
        var badTruncated = catalog.Import(truncated);
        var validSectioned = catalog.Import(sectioned);
        Assert.IsTrue(good.Success, good.Error);
        Assert.IsTrue(bad.Success, bad.Error);
        Assert.IsTrue(badTruncated.Success, badTruncated.Error);
        Assert.IsTrue(validSectioned.Success, validSectioned.Error);
        Assert.AreEqual(AssetKind.Wasm, good.Asset!.Kind);
        Assert.AreEqual(AssetKind.Wasm, bad.Asset!.Kind);
        Assert.AreEqual(AssetKind.Wasm, badTruncated.Asset!.Kind);
        Assert.AreEqual(AssetKind.Wasm, validSectioned.Asset!.Kind);

        var goodPreview = catalog.Preview(good.Asset);
        Assert.IsFalse(goodPreview.HasError);
        Assert.AreEqual("WASM Module", goodPreview.Kind);
        CollectionAssert.Contains(goodPreview.Lines.ToArray(),
            "WebAssembly binary, version 1");
        CollectionAssert.Contains(goodPreview.Lines.ToArray(), "Sections: 0");
        var badPreview = catalog.Preview(bad.Asset);
        Assert.IsTrue(badPreview.HasError);
        StringAssert.Contains(badPreview.Error!, "WebAssembly");
        var truncatedPreview = catalog.Preview(badTruncated.Asset);
        Assert.IsTrue(truncatedPreview.HasError);
        StringAssert.Contains(truncatedPreview.Error!, "WebAssembly");
        var sectionedPreview = catalog.Preview(validSectioned.Asset);
        Assert.IsFalse(sectionedPreview.HasError);
        CollectionAssert.Contains(sectionedPreview.Lines.ToArray(), "Sections: 1");
    }

    [TestMethod]
    public void Browser_selection_projects_the_catalog_preview()
    {
        var png = WritePng("hero.png", 10, 20);
        File.Copy(png, Path.Combine(_root, "hero.png"));
        var vm = new AssetBrowserViewModel(_root);

        var card = vm.Cards.Single(item => item.Name == "hero.png");
        vm.SelectCard(card);

        Assert.AreSame(card, vm.SelectedCard);
        Assert.IsTrue(card.IsSelected);
        Assert.IsTrue(vm.HasPreview);
        CollectionAssert.Contains(vm.Preview!.Lines.ToArray(), "10 x 20 px");
        Assert.AreNotEqual(Guid.Empty, card.AssetId);
    }

    [TestMethod]
    public void Browser_import_adds_supported_files_and_reports_failed_ones()
    {
        var png = WritePng("imported.png", 12, 6);
        var txt = Path.Combine(_source, "readme.txt");
        File.WriteAllText(txt, "no importer");
        var vm = new AssetBrowserViewModel(_root);

        var count = vm.Import([png, txt]);

        Assert.AreEqual(1, count);
        CollectionAssert.Contains(vm.Cards.Select(card => card.Name).ToArray(), "imported.png");
        StringAssert.Contains(vm.ImportMessage, "1 imported");
        StringAssert.Contains(vm.ImportMessage, "no importer");
    }

    [TestMethod]
    public void Index_persists_identity_across_catalogs()
    {
        var catalog = new AssetCatalog(_root);
        var imported = catalog.Import(WritePng("hero.png", 8, 8)).Asset!;
        var id = imported.Id;

        var reopened = new AssetCatalog(_root);
        reopened.Rebuild();
        var reloaded = reopened.FindByRelativePath("hero.png")!;

        Assert.AreEqual(id, reloaded.Id);
        Assert.IsTrue(File.Exists(Path.Combine(_root, ".nova", "assets.index.json")));
    }

    [TestMethod]
    public void Scene_dependencies_resolve_paths_and_report_missing_assets()
    {
        var sceneJson =
            "{\"root\":{\"id\":\"scene.root\",\"name\":\"Root\",\"type\":\"Scene\","
            + "\"components\":[],\"properties\":{},\"children\":["
            + "{\"id\":\"e.player\",\"name\":\"Player\",\"type\":\"Entity\","
            + "\"components\":[\"Sprite\"],"
            + "\"properties\":{\"sprite.asset\":\"hero.png\"}}]}}";
        var sceneSource = Path.Combine(_source, "level.scene");
        File.WriteAllText(sceneSource, sceneJson);

        var catalog = new AssetCatalog(_root);
        var hero = catalog.Import(WritePng("hero.png", 8, 8)).Asset!;
        var scene = catalog.Import(sceneSource).Asset!;

        Assert.AreEqual(1, scene.Dependencies.Count);
        Assert.AreEqual(hero.Id, scene.Dependencies[0]);
        Assert.AreEqual(0, scene.MissingDependencies.Count);

        File.Delete(hero.FullPath);
        catalog.Rebuild();

        Assert.AreEqual(0, scene.Dependencies.Count);
        CollectionAssert.Contains(scene.MissingDependencies.ToArray(), "hero.png");
    }

    [TestMethod]
    public void Browser_move_to_folder_keeps_the_card_identity()
    {
        var png = WritePng("moved.png", 4, 4);
        File.Copy(png, Path.Combine(_root, "moved.png"));
        Directory.CreateDirectory(Path.Combine(_root, "sprites"));
        var vm = new AssetBrowserViewModel(_root);
        var card = vm.Cards.Single(item => item.Name == "moved.png");
        var id = card.AssetId;

        Assert.IsTrue(vm.MoveAsset("moved.png", "sprites"));

        Assert.IsTrue(File.Exists(Path.Combine(_root, "sprites", "moved.png")));
        Assert.AreEqual(id, vm.Catalog.FindByRelativePath("sprites/moved.png")!.Id);
        StringAssert.Contains(vm.ImportMessage, "sprites/moved.png");
    }

    [TestMethod]
    public void Assign_sprite_asset_adds_the_component_when_missing_and_is_undoable()
    {
        var workspace = Nova.Editor.Services.EditorWorkspace.CreateSample(
            Path.Combine(Path.GetTempPath(), $"nova-assets-drop-{Guid.NewGuid():N}.json"));
        var camera = workspace.Document.Find(new Nova.UI.UiId("entity.main-camera"))!;
        Assert.IsFalse(camera.HasComponent(Nova.Editor.Services.Model.SceneComponentTypes.Sprite));

        var result = workspace.AssignSpriteAsset(camera.Id, "sprites/dropped.png");

        Assert.IsTrue(result.Success, result.Message);
        Assert.IsTrue(camera.HasComponent(Nova.Editor.Services.Model.SceneComponentTypes.Sprite));
        Assert.AreEqual("sprites/dropped.png", camera.GetProperty("sprite.asset"));

        workspace.History.Undo();
        workspace.History.Undo();
        Assert.IsFalse(camera.HasComponent(Nova.Editor.Services.Model.SceneComponentTypes.Sprite));
    }

    [TestMethod]
    public void Add_entity_with_asset_seeds_the_sprite_and_is_undoable()
    {
        var workspace = Nova.Editor.Services.EditorWorkspace.CreateSample(
            Path.Combine(Path.GetTempPath(), $"nova-assets-add-{Guid.NewGuid():N}.json"));
        var before = workspace.Document.AllNodes().Count();

        var result = workspace.AddEntity("sprites/hero.png");

        Assert.IsTrue(result.Success, result.Message);
        Assert.AreEqual(before + 1, workspace.Document.AllNodes().Count());
        var created = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.AreEqual("sprites/hero.png", created.GetProperty("sprite.asset"));

        workspace.History.Undo();
        Assert.AreEqual(before, workspace.Document.AllNodes().Count());
    }

    private string WritePng(string name, int width, int height)
    {
        var path = Path.Combine(_source, name);
        var bytes = new byte[24];
        bytes[0] = 0x89; bytes[1] = (byte)'P'; bytes[2] = (byte)'N'; bytes[3] = (byte)'G';
        bytes[12] = (byte)'I'; bytes[13] = (byte)'H'; bytes[14] = (byte)'D'; bytes[15] = (byte)'R';
        WriteBigEndian(bytes, 16, (uint)width);
        WriteBigEndian(bytes, 20, (uint)height);
        File.WriteAllBytes(path, bytes);
        return path;
    }

    private string WriteWav(string name, uint byteRate, int length)
    {
        var path = Path.Combine(_source, name);
        var bytes = new byte[length];
        bytes[0] = (byte)'R'; bytes[1] = (byte)'I'; bytes[2] = (byte)'F'; bytes[3] = (byte)'F';
        bytes[8] = (byte)'W'; bytes[9] = (byte)'A'; bytes[10] = (byte)'V'; bytes[11] = (byte)'E';
        bytes[22] = 1; // channels
        bytes[24] = 1; // sample rate
        bytes[28] = (byte)(byteRate & 0xFF);
        bytes[29] = (byte)((byteRate >> 8) & 0xFF);
        bytes[30] = (byte)((byteRate >> 16) & 0xFF);
        bytes[31] = (byte)((byteRate >> 24) & 0xFF);
        bytes[34] = 8; // bits
        File.WriteAllBytes(path, bytes);
        return path;
    }

    private static void WriteBigEndian(byte[] target, int offset, uint value)
    {
        target[offset] = (byte)(value >> 24);
        target[offset + 1] = (byte)(value >> 16);
        target[offset + 2] = (byte)(value >> 8);
        target[offset + 3] = (byte)value;
    }
}

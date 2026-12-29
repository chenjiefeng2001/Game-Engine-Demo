using Nova.Editor.Services.Assets;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Avalonia.Icons;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class AssetBrowserProjectionTests
{
    private string _directory = null!;

    [TestInitialize]
    public void Setup()
    {
        _directory = Path.Combine(
            Path.GetTempPath(), "nova-assets-b", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(_directory);
        Directory.CreateDirectory(Path.Combine(_directory, "sub"));
        Directory.CreateDirectory(Path.Combine(_directory, "sub", "deep"));
        File.WriteAllText(Path.Combine(_directory, "a.txt"), "a");
        File.WriteAllText(Path.Combine(_directory, "b.png"), "b");
        File.WriteAllText(Path.Combine(_directory, "sub", "c.lua"), "c");
        File.WriteAllText(Path.Combine(_directory, "sub", "d.wav"), "d");
        File.WriteAllText(Path.Combine(_directory, "sub", "deep", "e.scene"), "e");
    }

    [TestCleanup]
    public void Cleanup()
    {
        try { Directory.Delete(_directory, recursive: true); }
        catch { /* best effort */ }
    }

    [TestMethod]
    public void Run_editor_script_command_gates_on_script_kind_and_handler()
    {
        File.WriteAllText(Path.Combine(_directory, "tool.lua"), "-- lua\n");
        File.WriteAllText(Path.Combine(_directory, "tool.cs"), "class C {}\n");
        var vm = new AssetBrowserViewModel(_directory);
        var text = vm.Cards.Single(card => card.Name == "a.txt");
        vm.SelectCard(text);
        Assert.IsFalse(vm.RunEditorScriptCommand.CanExecute(null));

        string? seen = null;
        vm.RunScriptHandler = relative =>
        {
            seen = relative;
            return true;
        };
        Assert.IsFalse(vm.RunEditorScriptCommand.CanExecute(null),
            "a non-script selection stays disabled even with a handler");

        var code = vm.Cards.Single(card => card.Name == "tool.cs");
        vm.SelectCard(code);
        Assert.IsFalse(vm.RunEditorScriptCommand.CanExecute(null),
            "non-Lua source files are catalogued as Code and never sent to the Lua VM");

        var script = vm.Cards.Single(card => card.Name == "tool.lua");
        vm.SelectCard(script);
        Assert.IsTrue(vm.RunEditorScriptCommand.CanExecute(null));
        vm.RunEditorScriptCommand.Execute(null);
        Assert.AreEqual("tool.lua", seen);

        File.WriteAllBytes(Path.Combine(_directory, "module.wasm"),
            [0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00]);
        var wasmVm = new AssetBrowserViewModel(_directory);
        wasmVm.RunScriptHandler = _ => true;
        var wasm = wasmVm.Cards.Single(card => card.Name == "module.wasm");
        Assert.AreEqual(AssetKind.Wasm, wasm.Record!.Kind);
        wasmVm.SelectCard(wasm);
        Assert.IsFalse(wasmVm.RunEditorScriptCommand.CanExecute(null),
            "WASM scene scripts are never sent to the Lua editor-script runner");
    }

    [TestMethod]
    public void Material_selection_renders_a_preview_through_the_handler()
    {
        File.WriteAllText(Path.Combine(_directory, "red.material.json"), "{}");
        var vm = new AssetBrowserViewModel(_directory);
        var calls = 0;
        string? seenPath = null;
        var seenYaw = 0d;
        vm.MaterialPreviewHandler = (relative, yaw) =>
        {
            calls++;
            seenPath = relative;
            seenYaw = yaw;
            return new MaterialPreviewData(1, 1, new byte[] { 255, 0, 0, 255 });
        };

        var text = vm.Cards.Single(card => card.Name == "a.txt");
        vm.SelectCard(text);
        Assert.AreEqual(0, calls, "non-material assets never render a preview");
        Assert.IsNull(vm.MaterialPreview);
        Assert.IsFalse(vm.HasMaterialPreview);

        var material = vm.Cards.Single(card => card.Name == "red.material.json");
        vm.SelectCard(material);
        Assert.AreEqual(1, calls);
        Assert.AreEqual("red.material.json", seenPath);
        Assert.IsNotNull(vm.MaterialPreview);
        Assert.AreEqual(1, vm.MaterialPreview!.Width);
        Assert.IsTrue(vm.HasMaterialPreview);
        Assert.AreEqual(0d, seenYaw);

        vm.MaterialPreviewYaw = 90d;
        vm.RefreshMaterialPreview();
        Assert.AreEqual(2, calls);
        Assert.AreEqual(90d, seenYaw);
    }

    [TestMethod]
    public void Folder_tree_lists_every_directory_and_the_root_is_selected()
    {
        var vm = new AssetBrowserViewModel(_directory);

        CollectionAssert.AreEqual(
            new[] { "sub", "deep" },
            vm.Folders.Skip(1).Select(row => row.Name).ToArray());
        Assert.AreEqual(1, vm.Folders.Skip(1).First().Depth);
        Assert.AreEqual(2, vm.Folders.Last().Depth);
        Assert.AreEqual(vm.Folders[0], vm.SelectedFolder);
        Assert.IsTrue(vm.HasRoot);
    }

    [TestMethod]
    public void Root_cards_show_folders_then_files_with_type_icons()
    {
        var vm = new AssetBrowserViewModel(_directory);

        CollectionAssert.AreEqual(
            new[] { "sub", "a.txt", "b.png" },
            vm.Cards.Select(card => card.Name).ToArray());
        Assert.AreEqual(NovaIconKind.Folder, vm.Cards[0].Icon);
        Assert.AreEqual(NovaIconKind.File, vm.Cards[1].Icon);
        Assert.AreEqual(NovaIconKind.Image, vm.Cards[2].Icon);
        Assert.AreEqual("PNG", vm.Cards[2].KindLabel);
    }

    [TestMethod]
    public void Activating_a_folder_card_navigates_into_it()
    {
        var vm = new AssetBrowserViewModel(_directory);
        var sub = vm.Cards.Single(card => card.Name == "sub");

        vm.Activate(sub);

        Assert.AreEqual("sub", vm.SelectedFolder!.Name);
        CollectionAssert.AreEqual(
            new[] { "deep", "c.lua", "d.wav" },
            vm.Cards.Select(card => card.Name).ToArray());
        Assert.AreEqual(NovaIconKind.Script, vm.Cards[1].Icon);
        Assert.AreEqual(NovaIconKind.Audio, vm.Cards[2].Icon);
        Assert.AreEqual(Path.Combine("sub", "c.lua"), vm.Cards[1].RelativePath);
    }

    [TestMethod]
    public void Folder_expand_state_filters_the_flat_tree()
    {
        var vm = new AssetBrowserViewModel(_directory);
        Assert.IsTrue(vm.Folders.Any(folder => folder.Name == "sub"));

        vm.ToggleFolder(vm.Folders[0]);

        Assert.IsFalse(vm.Folders.Any(folder => folder.Name == "sub"));

        vm.ToggleFolder(vm.Folders[0]);

        Assert.IsTrue(vm.Folders.Any(folder => folder.Name == "sub"));
    }

    [TestMethod]
    public void Search_spans_the_tree_and_keeps_relative_context()
    {
        var vm = new AssetBrowserViewModel(_directory);

        vm.SearchText = "E.SCENE";

        Assert.AreEqual(1, vm.Cards.Count);
        Assert.AreEqual(NovaIconKind.Scene, vm.Cards[0].Icon);
        Assert.AreEqual(Path.Combine("sub", "deep", "e.scene"), vm.Cards[0].RelativePath);
    }

    [TestMethod]
    public void Zoom_is_clamped_and_resizes_the_grid_tiles()
    {
        var vm = new AssetBrowserViewModel(_directory);
        var initial = vm.TileWidth;

        vm.Zoom = 1.5;
        Assert.AreEqual(180d, vm.TileWidth, 1e-9);
        Assert.AreEqual(72d, vm.TileHeight, 1e-9);

        vm.Zoom = 9;
        Assert.AreEqual(1.6d, vm.Zoom, 1e-9);
        Assert.AreEqual(120d * 1.6d, vm.TileWidth, 1e-9);
        Assert.AreNotEqual(initial, vm.TileWidth);

        vm.Zoom = 0.1;
        Assert.AreEqual(0.75d, vm.Zoom, 1e-9);
    }

    [TestMethod]
    public void Cards_publish_the_documented_drag_payload_prefix()
    {
        var vm = new AssetBrowserViewModel(_directory);

        Assert.AreEqual("nova/asset-path", AssetBrowserViewModel.DragFormat);
        Assert.AreEqual(
            "nova/asset-path:" + vm.Cards[0].RelativePath,
            vm.Cards[0].DragPayload);
        StringAssert.StartsWith(vm.Cards[0].DragPayload, AssetBrowserViewModel.DragFormat + ":");
    }
}

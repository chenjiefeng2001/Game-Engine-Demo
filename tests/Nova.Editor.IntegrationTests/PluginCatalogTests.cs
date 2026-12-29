using System.Text;
using Nova.Editor.Services.Plugins;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class PluginCatalogTests
{
    private string _root = null!;

    [TestInitialize]
    public void Setup()
    {
        _root = Path.Combine(
            Path.GetTempPath(), "nova-plugins", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(_root);
    }

    [TestCleanup]
    public void Cleanup()
    {
        try { Directory.Delete(_root, recursive: true); } catch { }
    }

    private void WritePlugin(
        string directory, string id, string version, string entry,
        string extra = "", bool createEntry = true)
    {
        var dir = Path.Combine(_root, directory);
        Directory.CreateDirectory(dir);
        if (createEntry)
            File.WriteAllBytes(Path.Combine(dir, entry), [1, 2, 3, 4]);
        var json = "{\"format\":1,\"id\":\"" + id + "\",\"version\":\"" +
                   version + "\",\"entry\":\"" + entry + "\"" + extra + "}";
        File.WriteAllText(Path.Combine(dir, "plugin.json"), json,
            new UTF8Encoding(false));
    }

    private static PluginCatalogEntry? Find(
        PluginCatalogSnapshot snapshot, string id)
        => snapshot.Entries.FirstOrDefault(entry => entry.Id == id);

    [TestMethod]
    public void Valid_manifests_validate_and_order_dependencies()
    {
        WritePlugin("zz-base", "Base", "1.0.0", "base.dll",
            ",\"permissions\":[\"native.load\",\"editor.ui\"]");
        WritePlugin("aa-app", "App", "1.2.0", "app.dll",
            ",\"permissions\":[\"native.load\",\"asset.read\"],\"dependencies\":[{\"name\":\"Base\",\"version\":\">=1.0.0 <2.0.0\"}]");
        WritePlugin("script", "ScriptPlugin", "1.0.0", "plugin.lua",
            ",\"kind\":\"script\",\"permissions\":[\"editor.ui\"]");
        WritePlugin("wasm", "WasmPlugin", "1.0.0", "plugin.wasm",
            ",\"kind\":\"wasm\",\"permissions\":[\"editor.ui\"]");

        var snapshot = PluginCatalogService.Scan(_root);
        Assert.IsNull(snapshot.Error);
        Assert.AreEqual(4, snapshot.Entries.Count);
        var baseEntry = Find(snapshot, "Base")!;
        var appEntry = Find(snapshot, "App")!;
        var scriptEntry = Find(snapshot, "ScriptPlugin")!;
        var wasmEntry = Find(snapshot, "WasmPlugin")!;
        Assert.AreEqual(PluginCatalogState.Validated, baseEntry.State);
        Assert.AreEqual(PluginCatalogState.Validated, appEntry.State);
        Assert.AreEqual(PluginCatalogState.Validated, scriptEntry.State);
        Assert.AreEqual(PluginCatalogState.Validated, wasmEntry.State);
        Assert.AreEqual("script", scriptEntry.Kind);
        Assert.AreEqual("wasm", wasmEntry.Kind);
        Assert.AreEqual("native", appEntry.Kind);
        Assert.AreEqual(0, baseEntry.LoadOrder);
        Assert.AreEqual(1, appEntry.LoadOrder);
        CollectionAssert.AreEqual(new[] { "native.load", "editor.ui" },
            baseEntry.Permissions.ToArray());
        Assert.AreEqual("Base", appEntry.Dependencies.Single().Name);
        Assert.AreEqual(">=1.0.0 <2.0.0",
            appEntry.Dependencies.Single().VersionConstraint);
    }

    [TestMethod]
    public void Native_load_permission_is_known_and_valid()
    {
        WritePlugin("native-load", "NativeLoad", "1.0.0", "load.dll",
            ",\"permissions\":[\"native.load\"]");
        var snapshot = PluginCatalogService.Scan(_root);
        var entry = Find(snapshot, "NativeLoad")!;
        Assert.AreEqual(PluginCatalogState.Validated, entry.State,
            entry.Diagnostic);
        CollectionAssert.AreEqual(new[] { "native.load" },
            entry.Permissions.ToArray());
    }

    [TestMethod]
    public void Native_plugins_require_explicit_native_load_permission()
    {
        WritePlugin("denied", "DeniedNative", "1.0.0", "denied.dll");
        WritePlugin("allowed", "AllowedNative", "1.0.0", "allowed.dll",
            ",\"permissions\":[\"native.load\"]");
        WritePlugin("script", "ScriptNoNativeLoad", "1.0.0", "plugin.lua",
            ",\"kind\":\"script\"");
        WritePlugin("wasm", "WasmNoNativeLoad", "1.0.0", "plugin.wasm",
            ",\"kind\":\"wasm\"");

        var snapshot = PluginCatalogService.Scan(_root);
        var denied = Find(snapshot, "DeniedNative")!;
        Assert.AreEqual(PluginCatalogState.RejectedManifest, denied.State);
        StringAssert.Contains(denied.Diagnostic, "native.load");
        Assert.AreEqual(PluginCatalogState.Validated,
            Find(snapshot, "AllowedNative")!.State);
        Assert.AreEqual(PluginCatalogState.Validated,
            Find(snapshot, "ScriptNoNativeLoad")!.State);
        Assert.AreEqual(PluginCatalogState.Validated,
            Find(snapshot, "WasmNoNativeLoad")!.State);
    }

    [TestMethod]
    public void Manifest_entry_and_validation_order_match_native_parser()
    {
        // 100 CJK chars + ".lua" = 104 UTF-16 chars but 304 UTF-8 bytes.
        var cjkEntry = new string('\u4e2d', 100) + ".lua";
        WritePlugin("a-cjk", "CjkEntry", "1.0.0", cjkEntry,
            ",\"kind\":\"script\"");

        var doubleSlash = Path.Combine(_root, "b-double-slash");
        Directory.CreateDirectory(Path.Combine(doubleSlash, "sub"));
        File.WriteAllBytes(
            Path.Combine(doubleSlash, "sub", "plugin.lua"), [1]);
        File.WriteAllText(Path.Combine(doubleSlash, "plugin.json"),
            "{\"format\":1,\"kind\":\"script\",\"id\":\"DoubleSlash\"," +
            "\"version\":\"1.0.0\",\"entry\":\"sub//plugin.lua\"}",
            new UTF8Encoding(false));

        WritePlugin("c-space", "WhitespaceEntry", "1.0.0", "   ",
            ",\"permissions\":[\"native.load\"]", createEntry: false);
        WritePlugin("d-order-perm", "OrderPermission", "1.0.0",
            "missing.dll", ",\"permissions\":[\"root.everything\"]",
            createEntry: false);
        WritePlugin("e-order-gate", "OrderNativeGate", "1.0.0",
            "missing.dll", createEntry: false);

        var nulDir = Path.Combine(_root, "f-nul-entry");
        Directory.CreateDirectory(nulDir);
        File.WriteAllText(Path.Combine(nulDir, "plugin.json"),
            "{\"format\":1,\"id\":\"NulEntry\",\"version\":\"1.0.0\"," +
            "\"entry\":\"a\\u0000b.dll\",\"permissions\":[\"native.load\"]}",
            new UTF8Encoding(false));

        var snapshot = PluginCatalogService.Scan(_root);
        Assert.AreEqual(PluginCatalogState.RejectedManifest,
            Find(snapshot, "CjkEntry")!.State,
            "entry path limit is UTF-8 bytes like the native parser");
        Assert.AreEqual(PluginCatalogState.Validated,
            Find(snapshot, "DoubleSlash")!.State,
            "empty path segments normalize like std::filesystem::path");
        Assert.AreEqual(PluginCatalogState.RejectedEntry,
            Find(snapshot, "WhitespaceEntry")!.State,
            "whitespace-only entry is missing, not a manifest syntax fault");
        var orderPermission = Find(snapshot, "OrderPermission")!;
        Assert.AreEqual(PluginCatalogState.RejectedManifest,
            orderPermission.State);
        StringAssert.Contains(orderPermission.Diagnostic,
            "unknown permission");
        var orderGate = Find(snapshot, "OrderNativeGate")!;
        Assert.AreEqual(PluginCatalogState.RejectedManifest,
            orderGate.State);
        StringAssert.Contains(orderGate.Diagnostic, "native.load");
        Assert.AreEqual(PluginCatalogState.RejectedEntry,
            Find(snapshot, "NulEntry")!.State,
            "invalid path characters must fail as missing entry, not throw");
    }

    [TestMethod]
    public void Faults_are_classified_without_faking_load_state()
    {
        WritePlugin("a-bad", "BadVersion", "1.0", "bad.dll");
        WritePlugin("b-entry", "MissingEntry", "1.0.0", "missing.dll",
            ",\"permissions\":[\"native.load\"]", createEntry: false);
        WritePlugin("c-perm", "BadPermission", "1.0.0", "perm.dll",
            ",\"permissions\":[\"root.everything\"]");
        WritePlugin("d-dep", "MissingDep", "1.0.0", "dep.dll",
            ",\"permissions\":[\"native.load\"],\"dependencies\":[{\"name\":\"NoSuch\",\"version\":\">=1.0.0\"}]");
        WritePlugin("e-cycle-a", "CycleA", "1.0.0", "a.dll",
            ",\"permissions\":[\"native.load\"],\"dependencies\":[\"CycleB\"]");
        WritePlugin("f-cycle-b", "CycleB", "1.0.0", "b.dll",
            ",\"permissions\":[\"native.load\"],\"dependencies\":[\"CycleA\"]");
        WritePlugin("g-mismatch", "VersionMismatch", "1.0.0", "mismatch.dll",
            ",\"permissions\":[\"native.load\"],\"dependencies\":[{\"name\":\"MissingDep\",\"version\":\">2.0.0\"}]");
        WritePlugin("h-bad-wasm", "BadWasm", "1.0.0", "bad.lua",
            ",\"kind\":\"wasm\"");
        {
            var dir = Path.Combine(_root, "i-no-id");
            Directory.CreateDirectory(dir);
            File.WriteAllText(Path.Combine(dir, "a.dll"), "x");
            File.WriteAllText(Path.Combine(dir, "plugin.json"),
                "{\"format\":1,\"version\":\"1.0.0\",\"entry\":\"a.dll\"}",
                new UTF8Encoding(false));
        }
        {
            var dir = Path.Combine(_root, "j-wrong-types");
            Directory.CreateDirectory(dir);
            File.WriteAllText(Path.Combine(dir, "a.dll"), "x");
            File.WriteAllText(Path.Combine(dir, "plugin.json"),
                "{\"format\":1,\"id\":\"WrongTypes\",\"name\":123,\"version\":\"1.0.0\",\"entry\":\"a.dll\"}",
                new UTF8Encoding(false));
        }
        WritePlugin("k-long-desc", "LongDesc", "1.0.0", "a.dll",
            ",\"description\":\"" + new string('x', 1025) + "\"");
        WritePlugin("l-bad-dep-type", "BadDepType", "1.0.0", "a.dll",
            ",\"dependencies\":[{\"name\":\"Base\",\"optional\":\"yes\"}]");
        WritePlugin("m-dup-a", "Duplicate", "1.0.0", "a.dll",
            ",\"permissions\":[\"native.load\"]");
        WritePlugin("n-dup-b", "Duplicate", "1.0.0", "a.dll",
            ",\"permissions\":[\"native.load\"]");

        var snapshot = PluginCatalogService.Scan(_root);
        Assert.AreEqual(PluginCatalogState.RejectedManifest,
            Find(snapshot, "BadWasm")!.State);
        Assert.AreEqual(PluginCatalogState.RejectedManifest,
            snapshot.Entries.Single(entry => entry.Id.Length == 0).State);
        Assert.AreEqual(PluginCatalogState.RejectedManifest,
            Find(snapshot, "WrongTypes")!.State);
        Assert.AreEqual(PluginCatalogState.RejectedManifest,
            Find(snapshot, "LongDesc")!.State);
        Assert.AreEqual(PluginCatalogState.RejectedManifest,
            Find(snapshot, "BadDepType")!.State);
        var duplicates = snapshot.Entries
            .Where(entry => entry.Id == "Duplicate").ToArray();
        Assert.AreEqual(2, duplicates.Length);
        Assert.AreEqual(PluginCatalogState.Validated, duplicates[0].State);
        Assert.AreEqual(PluginCatalogState.RejectedManifest,
            duplicates[1].State);
        Assert.AreEqual(PluginCatalogState.RejectedManifest,
            Find(snapshot, "BadVersion")!.State);
        Assert.AreEqual(PluginCatalogState.RejectedEntry,
            Find(snapshot, "MissingEntry")!.State);
        Assert.AreEqual(PluginCatalogState.RejectedManifest,
            Find(snapshot, "BadPermission")!.State);
        Assert.AreEqual(PluginCatalogState.RejectedMissingDependency,
            Find(snapshot, "MissingDep")!.State);
        Assert.AreEqual(PluginCatalogState.RejectedCycle,
            Find(snapshot, "CycleA")!.State);
        Assert.AreEqual(PluginCatalogState.RejectedCycle,
            Find(snapshot, "CycleB")!.State);
        Assert.AreEqual(PluginCatalogState.RejectedMissingDependency,
            Find(snapshot, "VersionMismatch")!.State);
        Assert.IsTrue(snapshot.Entries.All(entry =>
            entry.State != PluginCatalogState.Loaded));
    }

    [TestMethod]
    public void Runtime_report_merges_loaded_timing_and_faults()
    {
        WritePlugin("base", "Base", "1.0.0", "base.dll",
            ",\"permissions\":[\"native.load\"]");
        WritePlugin("app", "App", "1.2.0", "app.dll",
            ",\"permissions\":[\"native.load\"],\"dependencies\":[\"Base\"]");
        WritePlugin("wasm", "WasmRuntime", "1.0.0", "plugin.wasm",
            ",\"kind\":\"wasm\"");
        File.WriteAllText(Path.Combine(_root, "runtime-report.json"),
            """
            {"format":1,"plugins":[
              {"id":"Base","name":"Base","version":"1.0.0","state":"loaded",
               "loaded":true,"loadOrder":0,"loadMicros":1234,"diagnostic":""},
              {"id":"App","name":"App","version":"1.2.0","state":"load_failed",
               "loaded":false,"loadOrder":1,"loadMicros":77,
               "diagnostic":"OnLoad threw"},
              {"id":"WasmRuntime","name":"WasmRuntime","kind":"wasm",
               "version":"1.0.0","state":"loaded","loaded":true,"loadOrder":2,
               "loadMicros":55,"enabled":true,"running":true,
               "updateCalls":42,"reloadCount":2,"diagnostic":""}
            ]}
            """, new UTF8Encoding(false));

        var snapshot = PluginCatalogService.Scan(_root);
        var baseEntry = Find(snapshot, "Base")!;
        var appEntry = Find(snapshot, "App")!;
        var wasmEntry = Find(snapshot, "WasmRuntime")!;
        Assert.AreEqual(PluginCatalogState.Loaded, baseEntry.State);
        Assert.AreEqual(1234, baseEntry.LoadMicros);
        Assert.IsTrue(baseEntry.HasRuntimeState);
        Assert.IsTrue(baseEntry.Enabled,
            "legacy loaded report entries default to enabled");
        Assert.IsTrue(baseEntry.Running,
            "legacy loaded report entries default to running");
        Assert.AreEqual(PluginCatalogState.LoadFailed, appEntry.State);
        Assert.AreEqual("OnLoad threw", appEntry.Diagnostic);
        Assert.AreEqual(77, appEntry.LoadMicros);
        Assert.IsTrue(appEntry.HasRuntimeState);
        Assert.IsFalse(appEntry.Enabled);
        Assert.IsFalse(appEntry.Running);
        Assert.AreEqual("wasm", wasmEntry.Kind);
        Assert.AreEqual(PluginCatalogState.Loaded, wasmEntry.State);
        Assert.AreEqual(55, wasmEntry.LoadMicros);
        Assert.IsTrue(wasmEntry.HasRuntimeState);
        Assert.IsTrue(wasmEntry.Enabled);
        Assert.IsTrue(wasmEntry.Running);
        Assert.AreEqual(42, wasmEntry.UpdateCalls);
        Assert.AreEqual(2, wasmEntry.ReloadCount);
    }

    [TestMethod]
    public void Optional_dependencies_do_not_reject_when_mismatched_or_unavailable()
    {
        WritePlugin("a-base", "Base", "1.0.0", "base.dll",
            ",\"permissions\":[\"native.load\"]");
        WritePlugin("b-optional", "Optional", "1.0.0", "optional.dll",
            ",\"permissions\":[\"native.load\"],\"dependencies\":[" +
            "{\"name\":\"Base\",\"version\":\">=2.0.0\",\"optional\":true}," +
            "{\"name\":\"MissingEntry\",\"optional\":true}," +
            "{\"name\":\"DoesNotExist\",\"optional\":true}]");
        WritePlugin("c-missing-entry", "MissingEntry", "1.0.0",
            "missing.dll", ",\"permissions\":[\"native.load\"]",
            createEntry: false);
        WritePlugin("d-required", "Required", "1.0.0", "required.dll",
            ",\"permissions\":[\"native.load\"],\"dependencies\":[{\"name\":\"Base\",\"version\":\">=2.0.0\"}]");

        var snapshot = PluginCatalogService.Scan(_root);
        var optional = Find(snapshot, "Optional")!;
        Assert.AreEqual(PluginCatalogState.Validated, optional.State,
            optional.Diagnostic);
        Assert.AreEqual(PluginCatalogState.Validated,
            Find(snapshot, "Base")!.State);
        Assert.AreEqual(PluginCatalogState.RejectedEntry,
            Find(snapshot, "MissingEntry")!.State);
        Assert.AreEqual(PluginCatalogState.RejectedMissingDependency,
            Find(snapshot, "Required")!.State,
            "required dependency mismatches must still reject");
        Assert.AreEqual(1, optional.LoadOrder);
    }

    [TestMethod]
    public void Runtime_report_ignores_stale_rejected_and_kind_mismatched_entries()
    {
        WritePlugin("a-stale", "StaleVersion", "2.0.0", "stale.dll",
            ",\"permissions\":[\"native.load\"]");
        WritePlugin("b-rejected", "RejectedManifest", "1.0.0",
            "rejected.dll", ",\"permissions\":[\"root.everything\"]");
        WritePlugin("c-kind", "KindMismatch", "1.0.0", "mismatch.lua",
            ",\"kind\":\"script\"");
        WritePlugin("d-valid", "Valid", "1.0.0", "valid.dll",
            ",\"permissions\":[\"native.load\"]");
        File.WriteAllText(Path.Combine(_root, "runtime-report.json"),
            """
            {"format":1,"plugins":[
              {"id":"StaleVersion","version":"1.0.0","kind":"native",
               "state":"loaded","updateCalls":99},
              {"id":"RejectedManifest","version":"1.0.0","kind":"native",
               "state":"loaded","updateCalls":88},
              {"id":"KindMismatch","version":"1.0.0","kind":"wasm",
               "state":"loaded","updateCalls":77},
              {"id":"Valid","version":"1.0.0","kind":"native",
               "state":"loaded","updateCalls":7}
            ]}
            """, new UTF8Encoding(false));

        var snapshot = PluginCatalogService.Scan(_root);
        var stale = Find(snapshot, "StaleVersion")!;
        Assert.AreEqual(PluginCatalogState.Validated, stale.State);
        Assert.IsFalse(stale.HasRuntimeState);
        Assert.AreEqual(0, stale.UpdateCalls);

        var rejected = Find(snapshot, "RejectedManifest")!;
        Assert.AreEqual(PluginCatalogState.RejectedManifest, rejected.State);
        Assert.IsFalse(rejected.HasRuntimeState);
        Assert.AreEqual(0, rejected.UpdateCalls);

        var kindMismatch = Find(snapshot, "KindMismatch")!;
        Assert.AreEqual(PluginCatalogState.Validated, kindMismatch.State);
        Assert.IsFalse(kindMismatch.HasRuntimeState);
        Assert.AreEqual(0, kindMismatch.UpdateCalls);

        var valid = Find(snapshot, "Valid")!;
        Assert.AreEqual(PluginCatalogState.Loaded, valid.State);
        Assert.IsTrue(valid.HasRuntimeState);
        Assert.AreEqual(7, valid.UpdateCalls);
    }

    [TestMethod]
    public void Snapshot_signature_tracks_live_runtime_report_updates()
    {
        WritePlugin("base", "Base", "1.0.0", "base.dll",
            ",\"permissions\":[\"native.load\"]");
        var reportPath = Path.Combine(_root,
            PluginCatalogService.RuntimeReportFileName);
        File.WriteAllText(reportPath,
            """
            {"format":1,"plugins":[
              {"id":"Base","name":"Base","version":"1.0.0","kind":"native",
               "state":"loaded","loaded":true,"loadOrder":0,"loadMicros":10,
               "enabled":true,"running":true,"updateCalls":1,
               "reloadCount":0,"diagnostic":""}
            ]}
            """, new UTF8Encoding(false));
        var first = PluginCatalogService.Scan(_root);
        var firstSignature = PluginCatalogService.ComputeSignature(first);
        Assert.AreEqual(1, Find(first, "Base")!.UpdateCalls);
        Assert.AreEqual(firstSignature, PluginCatalogService.ComputeSignature(
            PluginCatalogService.Scan(_root)),
            "unchanged scans must keep the same signature");

        File.WriteAllText(reportPath,
            """
            {"format":1,"plugins":[
              {"id":"Base","name":"Base","version":"1.0.0","kind":"native",
               "state":"loaded","loaded":true,"loadOrder":0,"loadMicros":10,
               "enabled":true,"running":true,"updateCalls":2,
               "reloadCount":0,"diagnostic":""}
            ]}
            """, new UTF8Encoding(false));
        var refreshed = PluginCatalogService.Scan(_root);
        Assert.AreEqual(2, Find(refreshed, "Base")!.UpdateCalls);
        Assert.AreNotEqual(firstSignature,
            PluginCatalogService.ComputeSignature(refreshed),
            "runtime counter changes must change the signature");
    }

    [TestMethod]
    public void Entry_escaping_through_a_junction_is_rejected()
    {
        var outside = Path.Combine(
            Path.GetTempPath(), "nova-plugin-outside",
            Guid.NewGuid().ToString("N"));
        var pluginDir = Path.Combine(_root, "escape");
        Directory.CreateDirectory(outside);
        Directory.CreateDirectory(pluginDir);
        var link = Path.Combine(pluginDir, "link");
        try
        {
            File.WriteAllText(Path.Combine(outside, "plugin.lua"),
                "return 1\n");
            if (!TryCreateJunction(link, outside))
                Assert.Inconclusive(
                    "Junction creation is unavailable in this environment.");
            File.WriteAllText(Path.Combine(pluginDir, "plugin.json"),
                "{\"format\":1,\"kind\":\"script\",\"id\":\"Escape\"," +
                "\"version\":\"1.0.0\",\"entry\":\"link/plugin.lua\"}",
                new UTF8Encoding(false));

            var snapshot = PluginCatalogService.Scan(_root);
            var entry = Find(snapshot, "Escape")!;
            Assert.AreEqual(PluginCatalogState.RejectedManifest, entry.State);
            StringAssert.Contains(entry.Diagnostic, "escapes plugin directory");
        }
        finally
        {
            try { Directory.Delete(link); } catch { /* best effort */ }
            try { Directory.Delete(outside, recursive: true); }
            catch { /* best effort */ }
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

    [TestMethod]
    public void Missing_directory_returns_empty_snapshot()
    {
        var missing = Path.Combine(_root, "absent");
        var snapshot = PluginCatalogService.Scan(missing);
        Assert.IsNull(snapshot.Error);
        Assert.AreEqual(0, snapshot.Entries.Count);
        Assert.AreEqual(Path.GetFullPath(missing), snapshot.PluginsRoot);
    }
}

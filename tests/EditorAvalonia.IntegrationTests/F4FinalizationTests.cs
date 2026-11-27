using System;
using System.IO;
using System.Text;
using AvaloniaEditor.Hierarchy;
using AvaloniaEditor.Native;
using AvaloniaEditor.Services;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EditorAvalonia.IntegrationTests;

/// <summary>
/// F4-1 gate: the native fetch code and the managed boundary must agree on the
/// three cases (value / empty value / rejected read). Kept independent from the
/// selection-badge gate so a failure names the defect directly.
/// </summary>
[TestClass]
public sealed class F4PropertyBoundaryTests
{
    private string _root = string.Empty;
    private string? _previousDirectory;
    private IntPtr _host = IntPtr.Zero;

    [TestInitialize]
    public void Initialize()
    {
        Assert.AreEqual(1, EditorBridgeApi.EditorBridge_RegisterMainThread());
        _previousDirectory = Directory.GetCurrentDirectory();
        Directory.SetCurrentDirectory(LocateRepoRoot());
        _root = Path.Combine(Path.GetTempPath(),
            "engine_f4_prop_" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(Path.Combine(_root, "assets", "gp01"));
        File.WriteAllText(Path.Combine(_root, "assets", "gp01", "manifest.json"),
            "{\"version\":1,\"assets\":[]}");
        File.WriteAllText(Path.Combine(_root, "assets", "gp01", "Main.scene"),
            "{\"format\":\"engine.scene\",\"version\":1,\"entities\":[]}");
    }

    [TestCleanup]
    public void Cleanup()
    {
        if (_host != IntPtr.Zero)
        {
            var result = new EditorBridgeApi.RuntimeResult();
            EditorBridgeApi.EngineHost_Shutdown(_host, ref result);
            EditorBridgeApi.EngineHost_Destroy(_host);
            _host = IntPtr.Zero;
        }
        try
        {
            if (!string.IsNullOrEmpty(_root) && Directory.Exists(_root))
                Directory.Delete(_root, true);
        }
        catch { }
        if (!string.IsNullOrEmpty(_previousDirectory))
            Directory.SetCurrentDirectory(_previousDirectory);
    }

    [TestMethod]
    public void F4_1_managed_decode_keeps_empty_value_and_failed_read_apart()
    {
        Assert.IsNull(ComponentPropertyBoundary.Decode(-1, new byte[8]),
            "a rejected fetch is null, never an empty default");
        Assert.AreEqual(string.Empty,
            ComponentPropertyBoundary.Decode(0, new byte[8]),
            "code 0 is a successful empty value");
        Assert.AreEqual("  ",
            ComponentPropertyBoundary.Decode(2, Encoding.UTF8.GetBytes("  \0")),
            "whitespace is a real value");
        Assert.AreEqual("F4Boundary",
            ComponentPropertyBoundary.Decode(10, Encoding.UTF8.GetBytes("F4Boundary\0")),
            "valid values decode unchanged");
        Assert.AreEqual(string.Empty,
            ComponentPropertyBoundary.Decode(0, Encoding.UTF8.GetBytes("\0")),
            "an explicit NUL is the empty value");
    }

    [TestMethod]
    public void F4_1_native_fetch_reports_empty_zero_and_missing_negative()
    {
        var result = new EditorBridgeApi.RuntimeResult();
        _host = EditorBridgeApi.EngineHost_Create(ref result);
        Assert.AreNotEqual(IntPtr.Zero, _host);
        Assert.AreEqual(0, EditorBridgeApi.EngineHost_OpenProjectRooted(
            _host, _root, "assets/gp01/manifest.json", "assets/gp01/Main.scene",
            ref result));

        Assert.AreEqual(0, Dispatch(EditorBridgeApi.EngineHostOpBeginSceneEdit,
            strArg: "f4 property boundary"));
        int index = Dispatch(EditorBridgeApi.EngineHostOpCreateEntity, strArg: "F4Boundary");
        Assert.IsTrue(index >= 0, "create entity index: " + index);
        Assert.AreEqual(0, Dispatch(EditorBridgeApi.EngineHostOpAddComponent,
            arg0: index, strArg: "Mesh"));
        Assert.AreEqual(0, Dispatch(EditorBridgeApi.EngineHostOpAddComponent,
            arg0: index, strArg: "Camera"));
        Assert.AreEqual(0, Dispatch(EditorBridgeApi.EngineHostOpSetComponentProperty,
            arg0: index, strArg: "Camera", strArg2: "viewport", strArg3: "F4Boundary"));
        Assert.AreEqual(0, Dispatch(EditorBridgeApi.EngineHostOpCommitSceneEdit,
            strArg: "f4 property boundary"));

        // Native op 72 (by id) and op 22 (by index): valid value is > 0.
        ulong sceneId = FetchSceneId(index);
        Assert.AreNotEqual(0UL, sceneId);
        Assert.AreEqual(10, FetchStringById(sceneId, "Camera", "viewport"));
        Assert.AreEqual(10, FetchStringByIndex(index, "Camera", "viewport"));
        Assert.AreEqual("F4Boundary", FetchDecodedById(sceneId, "Camera", "viewport"));

        // A read-only diagnostic that is legitimately empty is a success (0),
        // not the same thing as a rejected read.
        Assert.AreEqual(0, FetchStringById(sceneId, "Mesh", "runtimeError"));
        Assert.AreEqual(string.Empty, FetchDecodedById(sceneId, "Mesh", "runtimeError"));

        // A successful empty value is code 0 with an empty managed string.
        Assert.AreEqual(0, Dispatch(EditorBridgeApi.EngineHostOpBeginSceneEdit,
            strArg: "f4 empty property"));
        Assert.AreEqual(0, Dispatch(EditorBridgeApi.EngineHostOpSetComponentProperty,
            arg0: index, strArg: "Camera", strArg2: "viewport", strArg3: string.Empty));
        Assert.AreEqual(0, Dispatch(EditorBridgeApi.EngineHostOpCommitSceneEdit,
            strArg: "f4 empty property"));
        Assert.AreEqual(0, FetchStringById(sceneId, "Camera", "viewport"));
        Assert.AreEqual(string.Empty, FetchDecodedById(sceneId, "Camera", "viewport"));
        Assert.AreEqual(0, FetchStringByIndex(index, "Camera", "viewport"));
        Assert.AreEqual(string.Empty, FetchDecodedByIndex(index, "Camera", "viewport"));

        // A whitespace value is real content, not "not provided".
        Assert.AreEqual(0, Dispatch(EditorBridgeApi.EngineHostOpBeginSceneEdit,
            strArg: "f4 whitespace property"));
        Assert.AreEqual(0, Dispatch(EditorBridgeApi.EngineHostOpSetComponentProperty,
            arg0: index, strArg: "Camera", strArg2: "viewport", strArg3: "  "));
        Assert.AreEqual(0, Dispatch(EditorBridgeApi.EngineHostOpCommitSceneEdit,
            strArg: "f4 whitespace property"));
        Assert.AreEqual(2, FetchStringById(sceneId, "Camera", "viewport"));
        Assert.AreEqual("  ", FetchDecodedById(sceneId, "Camera", "viewport"));

        // A rejected read is negative and decodes to null, never "".
        Assert.IsTrue(FetchStringById(sceneId, "Mesh", "missingProperty") < 0);
        Assert.IsNull(FetchDecodedById(sceneId, "Mesh", "missingProperty"));
        Assert.IsTrue(FetchStringByIndex(index, "MissingType", "meshName") < 0);
        Assert.IsNull(FetchDecodedByIndex(index, "MissingType", "meshName"));
        Assert.IsTrue(FetchStringById(ulong.MaxValue, "Mesh", "meshName") < 0);

        // Repeated valid reads stay stable.
        Assert.AreEqual(2, FetchStringById(sceneId, "Camera", "viewport"));
        Assert.AreEqual("  ", FetchDecodedById(sceneId, "Camera", "viewport"));
    }

    [TestMethod]
    public void F4_2_pending_resolution_updates_the_authority_exactly_once()
    {
        var selection = new HierarchySelectionService();
        int changed = 0;
        selection.Changed += () => changed++;

        Assert.IsFalse(PendingSelectionResolution.Apply(0, selection),
            "a zero scene id is not a selectable intent");
        Assert.AreEqual(0, selection.SelectedEntityIds.Count);

        Assert.IsTrue(PendingSelectionResolution.Apply(41, selection));
        Assert.AreEqual(1, selection.SelectedEntityIds.Count);
        Assert.AreEqual(41UL, selection.PrimaryEntityId);
        Assert.AreEqual(41UL, selection.AnchorEntityId);
        Assert.AreEqual(1, changed, "the first resolution publishes once");

        Assert.IsTrue(PendingSelectionResolution.Apply(41, selection));
        Assert.AreEqual(1, changed, "re-applying the same id is silent");

        selection.Add(42);
        selection.SetPrimary(42);
        Assert.AreEqual(2, selection.SelectedEntityIds.Count);
        changed = 0;

        Assert.IsTrue(PendingSelectionResolution.Apply(43, selection));
        Assert.AreEqual(1, selection.SelectedEntityIds.Count,
            "a resolved intent replaces a multi-selection");
        Assert.AreEqual(43UL, selection.PrimaryEntityId);
        Assert.AreEqual(1, changed);

        selection.Clear();
        changed = 0;
        Assert.IsTrue(PendingSelectionResolution.Apply(44, selection));
        Assert.AreEqual(1, selection.SelectedEntityIds.Count);
        Assert.AreEqual(1, changed);
    }

    private int Dispatch(int op, int arg0 = 0,
                         string? strArg = null, string? strArg2 = null, string? strArg3 = null)
    {
        var result = new EditorBridgeApi.RuntimeResult();
        return EditorBridgeApi.EngineHost_Dispatch(
            _host, op, arg0, 0, strArg, strArg2, strArg3, null, ref result);
    }

    private ulong FetchSceneId(int index)
    {
        var result = new EditorBridgeApi.RuntimeResult();
        var buffer = new byte[8];
        int code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.EngineHostOpGetEntitySceneId, index,
            null, null, null, buffer, buffer.Length, ref result);
        Assert.AreEqual(8, code);
        return BitConverter.ToUInt64(buffer, 0);
    }

    private int FetchStringById(ulong id, string type, string property)
        => FetchStringByIdCore(id, type, property, out _);

    private string? FetchDecodedById(ulong id, string type, string property)
    {
        int code = FetchStringByIdCore(id, type, property, out var buffer);
        return ComponentPropertyBoundary.Decode(code, buffer);
    }

    private int FetchStringByIdCore(ulong id, string type, string property,
                                    out byte[] buffer)
    {
        var result = new EditorBridgeApi.RuntimeResult();
        buffer = new byte[512];
        return EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.EngineHostOpGetComponentPropertyById, 0,
            id.ToString(System.Globalization.CultureInfo.InvariantCulture),
            type, property, buffer, buffer.Length, ref result);
    }

    private int FetchStringByIndex(int index, string type, string property)
        => FetchStringByIndexCore(index, type, property, out _);

    private string? FetchDecodedByIndex(int index, string type, string property)
    {
        int code = FetchStringByIndexCore(index, type, property, out var buffer);
        return ComponentPropertyBoundary.Decode(code, buffer);
    }

    private int FetchStringByIndexCore(int index, string type, string property,
                                       out byte[] buffer)
    {
        var result = new EditorBridgeApi.RuntimeResult();
        buffer = new byte[512];
        return EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.EngineHostOpGetComponentProperty, index,
            type, property, null, buffer, buffer.Length, ref result);
    }

    private static string LocateRepoRoot()
    {
        var dir = new DirectoryInfo(AppContext.BaseDirectory);
        for (; dir is not null; dir = dir.Parent)
        {
            if (File.Exists(Path.Combine(dir.FullName, "editor_avalonia",
                    "AvaloniaEditor.csproj")))
                return dir.FullName;
        }
        throw new InvalidOperationException("repo root not found");
    }
}

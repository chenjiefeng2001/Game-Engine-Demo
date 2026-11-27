using System;
using System.IO;
using System.Linq;
using System.Text.Json;
using AvaloniaEditor.Diagnostics;
using AvaloniaEditor.Layout;
using AvaloniaEditor.Viewport;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EditorAvalonia.IntegrationTests;

/// <summary>
/// UI-VP8-B/-C 的**纯逻辑**证据面：工作区偏好持久化与测量采样器。
///
/// 这些断言不需要编辑器窗口，所以它们先于 UIA 证据运行：如果这里就错了，
/// UIA 只是把同一个错误再演示一遍。
/// </summary>
[TestClass]
public sealed class ViewportPersistenceAndTelemetryTests
{
    private static string NewTempDir()
    {
        string dir = Path.Combine(Path.GetTempPath(),
            "engine_vp8unit_" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(dir);
        return dir;
    }

    private static string WithWorkspacePath(string dir, Func<string> body)
    {
        string path = Path.Combine(dir, "workspace.json");
        string? previous = Environment.GetEnvironmentVariable(
            ViewportWorkspaceStateStore.PathOverrideVariable);
        Environment.SetEnvironmentVariable(
            ViewportWorkspaceStateStore.PathOverrideVariable, path);
        try { return body(); }
        finally
        {
            Environment.SetEnvironmentVariable(
                ViewportWorkspaceStateStore.PathOverrideVariable, previous);
        }
    }

    // ── VP8-B：工作区偏好 ─────────────────────────────────────────────

    [TestMethod]
    public void WorkspacePreferencesRoundTripEveryDurableField()
    {
        string dir = NewTempDir();
        try
        {
            WithWorkspacePath(dir, () =>
            {
                var source = new ViewportState();
                source.Tool = ViewportTool.Scale;
                source.CoordinateSpace = ViewportCoordinateSpace.Local;
                source.PivotMode = ViewportPivotMode.Pivot;
                source.GridSnap = new ViewportGridSnapState(
                    false, 2.5f, 0.35f,
                    true, 0.25f,
                    true, 30f,
                    true, 0.2f);
                source.Display = new ViewportDisplayState(
                    ViewportViewMode.Lit,
                    GridOverlay: false, OriginOverlay: false,
                    SelectionOutline: false, TransformGizmo: false,
                    CameraGizmo: false, BoundsOverlay: true,
                    ColliderOverlay: true);

                Assert.IsTrue(ViewportWorkspaceStateStore.Save(source));

                var loaded = ViewportWorkspaceStateStore.Load();
                Assert.IsNotNull(loaded, "the saved workspace must load back");
                var target = new ViewportState();
                loaded!.ApplyTo(target);

                Assert.AreEqual(ViewportTool.Scale, target.Tool);
                Assert.AreEqual(ViewportCoordinateSpace.Local, target.CoordinateSpace);
                Assert.AreEqual(ViewportPivotMode.Pivot, target.PivotMode);
                Assert.IsFalse(target.GridSnap.GridVisible);
                Assert.AreEqual(2.5f, target.GridSnap.GridSize);
                Assert.AreEqual(0.35f, target.GridSnap.GridOpacity);
                Assert.IsTrue(target.GridSnap.TranslateSnap);
                Assert.AreEqual(0.25f, target.GridSnap.TranslateStep);
                Assert.IsTrue(target.GridSnap.RotateSnap);
                Assert.AreEqual(30f, target.GridSnap.RotateStepDegrees);
                Assert.IsTrue(target.GridSnap.ScaleSnap);
                Assert.AreEqual(0.2f, target.GridSnap.ScaleStep);
                Assert.IsFalse(target.Display.OriginOverlay);
                Assert.IsFalse(target.Display.SelectionOutline);
                Assert.IsFalse(target.Display.TransformGizmo);
                Assert.IsFalse(target.Display.CameraGizmo);
                Assert.IsTrue(target.Display.BoundsOverlay);
                Assert.IsTrue(target.Display.ColliderOverlay);
                return "";
            });
        }
        finally
        {
            try { Directory.Delete(dir, true); } catch { }
        }
    }

    [TestMethod]
    public void WorkspacePreferencesNeverPersistTransientInteractionState()
    {
        string dir = NewTempDir();
        try
        {
            WithWorkspacePath(dir, () =>
            {
                // 瞬态：hover 目标、选择集合、进行中的 gizmo drag 都不在磁盘形态里。
                var state = new ViewportState();
                var interaction = new ViewportInteractionState
                {
                    MouseCaptured = true,
                    GizmoDragActive = true,
                    MarqueeActive = true,
                    PendingPick = true,
                    PendingPickToken = 7,
                    ActiveGizmoEntityId = 1234,
                };
                Assert.IsTrue(ViewportWorkspaceStateStore.Save(state));

                string json = File.ReadAllText(
                    ViewportWorkspaceStateStore.PathForDiagnostics);

                // 磁盘上**只能**出现耐久字段。任何瞬态字段名出现在这里都是缺陷。
                // 按**精确 JSON key** 检查（`"Name":`），避免 `CameraGizmo` 这类
                // 合法耐久字段被 `Camera` 前缀误判。
                foreach (string forbidden in new[]
                         {
                             "MouseCaptured", "GizmoDragActive", "MarqueeActive",
                             "PendingPick", "ActiveGizmoEntityId", "Hover",
                             "HoveredEntityId", "SelectionOutlineIds",
                             "SelectedEntityIds", "Camera", "GameViewActive",
                             "Interaction", "Transient",
                         })
                {
                    Assert.IsFalse(
                        json.Contains("\"" + forbidden + "\":", StringComparison.OrdinalIgnoreCase),
                        $"transient field '{forbidden}' must not be persisted: " + json);
                }

                // 反向检查：脏的瞬态状态被清掉后，文件内容**逐字节不变**。
                string before = json;
                interaction.ClearTransient();
                Assert.IsTrue(ViewportWorkspaceStateStore.Save(state));
                Assert.AreEqual(before,
                    File.ReadAllText(ViewportWorkspaceStateStore.PathForDiagnostics),
                    "clearing transient state must not change the persisted workspace");
                return "";
            });
        }
        finally
        {
            try { Directory.Delete(dir, true); } catch { }
        }
    }

    [TestMethod]
    public void MissingWorkspaceLoadsAsNullAndKeepsDefaults()
    {
        string dir = NewTempDir();
        try
        {
            WithWorkspacePath(dir, () =>
            {
                Assert.IsNull(ViewportWorkspaceStateStore.Load(),
                    "a missing file must be reported as 'no configuration', not as defaults");
                var state = new ViewportState();
                // 没有配置 ⇒ 一个字段都不许被改。
                Assert.AreEqual(ViewportTool.Select, state.Tool);
                Assert.AreEqual(ViewportPivotMode.Center, state.PivotMode);
                return "";
            });
        }
        finally
        {
            try { Directory.Delete(dir, true); } catch { }
        }
    }

    [TestMethod]
    public void CorruptAndUnknownVersionWorkspacesRecoverToDefaults()
    {
        string dir = NewTempDir();
        try
        {
            WithWorkspacePath(dir, () =>
            {
                string path = ViewportWorkspaceStateStore.PathForDiagnostics;
                foreach (string payload in new[]
                         {
                             "{not json at all",
                             "[1,2,3]",
                             "null",
                             "{\"SchemaVersion\":99,\"Tool\":3}",
                             "{\"SchemaVersion\":0,\"Tool\":3}",
                             "\"\"",
                         })
                {
                    File.WriteAllText(path, payload);
                    Assert.IsNull(ViewportWorkspaceStateStore.Load(),
                        "unusable payload must load as null (no guessing): " + payload);
                }
                return "";
            });
        }
        finally
        {
            try { Directory.Delete(dir, true); } catch { }
        }
    }

    [TestMethod]
    public void OutOfRangeWorkspaceValuesAreClampedNotTrusted()
    {
        string dir = NewTempDir();
        try
        {
            WithWorkspacePath(dir, () =>
            {
                string path = ViewportWorkspaceStateStore.PathForDiagnostics;
                File.WriteAllText(path, JsonSerializer.Serialize(new ViewportWorkspaceState(
                    ViewportWorkspaceState.CurrentSchemaVersion,
                    Tool: 99, CoordinateSpace: -5, PivotMode: 7,
                    GridVisible: true, GridSize: -3, GridOpacity: 12,
                    TranslateSnap: false, TranslateStep: 0,
                    RotateSnap: false, RotateStepDegrees: -1,
                    ScaleSnap: false, ScaleStep: -0.5f,
                    OriginOverlay: true, SelectionOutline: true,
                    TransformGizmo: true, CameraGizmo: true,
                    BoundsOverlay: false, ColliderOverlay: false)));

                var loaded = ViewportWorkspaceStateStore.Load();
                Assert.IsNotNull(loaded, "a parseable payload still loads (values are clamped)");
                var target = new ViewportState();
                loaded!.ApplyTo(target);

                Assert.IsTrue(Enum.IsDefined(typeof(ViewportTool), target.Tool),
                    "tool must stay inside the enum: " + target.Tool);
                Assert.IsTrue(Enum.IsDefined(typeof(ViewportCoordinateSpace), target.CoordinateSpace));
                Assert.IsTrue(Enum.IsDefined(typeof(ViewportPivotMode), target.PivotMode));
                Assert.IsTrue(target.GridSnap.GridSize > 0, "grid size must stay positive");
                Assert.IsTrue(target.GridSnap.GridOpacity is >= 0 and <= 1,
                    "grid opacity must stay a unit value");
                Assert.IsTrue(target.GridSnap.TranslateStep > 0);
                Assert.IsTrue(target.GridSnap.RotateStepDegrees > 0);
                Assert.IsTrue(target.GridSnap.ScaleStep > 0);
                return "";
            });
        }
        finally
        {
            try { Directory.Delete(dir, true); } catch { }
        }
    }

    [TestMethod]
    public void LayoutStateFromBeforeVp8StillLoadsAndKeepsNoPosition()
    {
        string dir = NewTempDir();
        string path = Path.Combine(dir, "layout.json");
        string? previous = Environment.GetEnvironmentVariable("AVALONIA_LAYOUT_STATE_PATH");
        Environment.SetEnvironmentVariable("AVALONIA_LAYOUT_STATE_PATH", path);
        try
        {
            // VP7 之前的窗口布局：没有 X/Y 字段。必须照旧可读，且不得伪造位置。
            File.WriteAllText(path,
                "{\"Width\":1440,\"Height\":900,\"Maximized\":false," +
                "\"HierarchyWidth\":240,\"InspectorWidth\":320," +
                "\"BottomHeight\":220,\"CompactPanel\":\"Hierarchy\"}");
            var state = LayoutStateStore.Load();
            Assert.AreEqual(1440.0, state.Width);
            Assert.AreEqual(900.0, state.Height);
            Assert.IsNull(state.X, "an old layout has no position: null, not 0");
            Assert.IsNull(state.Y, "an old layout has no position: null, not 0");

            // 新写入的位置可以被读回。
            LayoutStateStore.Save(state with { X = 120, Y = 80 });
            var reloaded = LayoutStateStore.Load();
            Assert.AreEqual(120.0, reloaded.X);
            Assert.AreEqual(80.0, reloaded.Y);
        }
        finally
        {
            Environment.SetEnvironmentVariable("AVALONIA_LAYOUT_STATE_PATH", previous);
            try { Directory.Delete(dir, true); } catch { }
        }
    }

    // ── VP8-C：测量采样器 ───────────────────────────────────────────

    [TestMethod]
    public void TelemetryReportsRealPercentilesFromRecordedSamples()
    {
        FrameTelemetry.Reset();
        Assert.IsNull(FrameTelemetry.Snapshot("present"),
            "an unmeasured span must be null, never a fabricated zero");

        for (int i = 1; i <= 100; ++i) FrameTelemetry.Record("present", i);
        var snapshot = FrameTelemetry.Snapshot("present");
        Assert.IsNotNull(snapshot);
        Assert.AreEqual(100, snapshot!.Value.SampleCount);
        Assert.AreEqual(50.0, snapshot.Value.P50Ms, 0.0001);
        Assert.AreEqual(95.0, snapshot.Value.P95Ms, 0.0001);
        Assert.AreEqual(100.0, snapshot.Value.MaxMs, 0.0001);
    }

    [TestMethod]
    public void TelemetryRingIsFixedCapacityAndNeverGrows()
    {
        FrameTelemetry.Reset();
        for (int i = 0; i < FrameTelemetry.RingCapacity * 3; ++i)
            FrameTelemetry.Record("hover", i);
        var snapshot = FrameTelemetry.Snapshot("hover");
        Assert.IsNotNull(snapshot);
        Assert.AreEqual(FrameTelemetry.RingCapacity, snapshot!.Value.SampleCount,
            "the ring must stay at capacity (no unbounded growth in a long run)");
        Assert.AreEqual(FrameTelemetry.RingCapacity * 3L, snapshot.Value.RecordedCount,
            "the total recorded count is still observable");
        Assert.AreEqual(1535.0, snapshot.Value.MaxMs, 0.0001);
    }

    [TestMethod]
    public void TelemetryIgnoresNonFiniteSamplesAndResetsCleanly()
    {
        FrameTelemetry.Reset();
        FrameTelemetry.Record("pick.point", double.NaN);
        FrameTelemetry.Record("pick.point", double.PositiveInfinity);
        FrameTelemetry.Record("pick.point", -1);
        Assert.AreEqual(0, FrameTelemetry.SampleCount("pick.point"));

        using (FrameTelemetry.Measure("pick.point"))
        {
            // 一个真实的、非零的测量段。
            for (int i = 0; i < 1000; ++i) _ = i * i;
        }
        Assert.AreEqual(1, FrameTelemetry.SampleCount("pick.point"));
        Assert.IsTrue(FrameTelemetry.Snapshot("pick.point")!.Value.P50Ms > 0,
            "a real span must record a real, non-zero duration");

        FrameTelemetry.Reset();
        Assert.AreEqual(0, FrameTelemetry.SampleCount("pick.point"));
    }

    [TestMethod]
    public void TelemetryDescribeUsesTheFrozenHintFormatAndSkipsUnmeasuredSpans()
    {
        FrameTelemetry.Reset();
        FrameTelemetry.Record("present", 4.0);
        FrameTelemetry.Record("present", 8.0);
        string described = FrameTelemetry.Describe(new[] { "absent", "present" });
        Assert.IsTrue(described.StartsWith("present n=2 ", StringComparison.Ordinal),
            "minified hint format: " + described);
        Assert.IsTrue(described.Contains("p50=", StringComparison.Ordinal));
        Assert.IsTrue(described.Contains("p95=", StringComparison.Ordinal));
        Assert.IsTrue(described.Contains("max=", StringComparison.Ordinal));
        Assert.IsFalse(described.Contains("absent", StringComparison.Ordinal),
            "an unmeasured span must not be reported at all: " + described);

        string empty = FrameTelemetry.Describe(new[] { "absent" });
        Assert.AreEqual("", empty, "nothing measured ⇒ empty hint, never a placeholder");
        FrameTelemetry.Reset();
    }

    [TestMethod]
    public void TelemetryRequiresExactlyTheFrozenSpanNames()
    {
        // 采样面清单是 gate 的契约：新增/改名必须显式改这里，不能静默漂移。
        CollectionAssert.AreEquivalent(
            new[]
            {
                "present", "pick.point", "pick.region",
                "hover", "outline", "gizmo.hit", "grid.publish",
            },
            FrameTelemetry.RequiredSpans);
        Assert.AreEqual(7, FrameTelemetry.RequiredSpans.Length);
        Assert.AreEqual(0, FrameTelemetry.RequiredSpans.Distinct().Count() - 7);
    }
}

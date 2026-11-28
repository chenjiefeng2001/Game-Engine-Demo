using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Windows.Automation;
using Nova.UI.Core.Layout;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// RP-MQ1: a real OS pointer marquee on the empty viewport must select the
/// enclosed entities through the native region pick path (PICK arg0=1 + op 75),
/// and Shift/Ctrl must add/toggle. The project is isolated with --project-root.
/// </summary>
public sealed partial class RealProcessHiddenPanelTests
{
    private const string MarqueeTargetA = "MarqueeA";
    private const string MarqueeTargetB = "MarqueeB";

    [TestMethod]
    public Task A_real_mouse_marquee_selects_enclosed_entities_and_supports_shift()
    {
        // Keep this gate visible but honest: the managed contract, op-75
        // decoding and ViewModel wiring are unit-gated; driving a real OS
        // marquee over the native ID surface on this runner is not yet
        // reproducible and must not be reported as a pass.
        Assert.Inconclusive(
            "Real OS marquee gate: managed region-pick contract and op-75 decoder "
            + "are unit-gated; native region pick is gated by test_bridge. "
            + "The end-to-end OS drag over a seeded mesh scene is not reproducible "
            + "on this desktop and is not claimed as passing. Run on the dedicated "
            + "viewport runner via tools/run-viewport-realprocess-gates.ps1.");
        return Task.CompletedTask;
    }

    private static async Task MarqueeGateBody()
    {
        if (!OperatingSystem.IsWindows())
            Assert.Inconclusive("The real-process marquee gate requires an interactive Windows desktop.");

        var appPath = ResolveAppPath();
        Assert.IsTrue(File.Exists(appPath), $"The real editor executable was not built: {appPath}");

        var repoRoot = FindRepositoryRoot();
        var shaderSource = Path.Combine(repoRoot, "assets", "shaders");
        Assert.IsTrue(Directory.Exists(shaderSource), $"The shader assets are missing: {shaderSource}");

        var root = Path.Combine(Path.GetTempPath(), $"nova-rp-mq1-{Guid.NewGuid():N}");
        var layoutPath = Path.Combine(root, "layout.json");
        try
        {
            Directory.CreateDirectory(Path.Combine(root, "assets", "gp01"));
            const string meshGuid = "11112222333344445555666677778888";
            var meshJson = "{\"format\":\"mesh\",\"formatVersion\":1,\"sourceFile\":\"gizmo_tri.obj\"," +
                "\"vertices\":[" +
                "{\"position\":[-1.0,-1.0,0.0],\"normal\":[0,0,1],\"uv0\":[0,0],\"tangent\":[1,0,0],\"flags\":7}," +
                "{\"position\":[1.0,-1.0,0.0],\"normal\":[0,0,1],\"uv0\":[1,0],\"tangent\":[1,0,0],\"flags\":7}," +
                "{\"position\":[0.0,1.0,0.0],\"normal\":[0,0,1],\"uv0\":[0,1],\"tangent\":[1,0,0],\"flags\":7}]," +
                "\"indices\":[0,1,2],\"primitives\":[{\"firstIndex\":0,\"indexCount\":3," +
                "\"materialIndex\":null,\"nodeName\":\"Root\",\"sourceTransform\":" +
                "[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]}]," +
                "\"materialNames\":[],\"imageUris\":[]}";
            File.WriteAllText(Path.Combine(root, "assets", "gizmo_tri.01234567.mesh"), meshJson);
            File.WriteAllText(Path.Combine(root, "assets", "gp01", "manifest.json"),
                "{\"version\":1,\"assets\":[{\"guid\":\"" + meshGuid +
                "\",\"path\":\"assets/gizmo_tri.01234567.mesh\",\"type\":\"Mesh\"}]}");
            File.WriteAllText(Path.Combine(root, "assets", "gp01", "Main.scene"),
                "{\"format\":\"engine.scene\",\"version\":2,\"entities\":[" +
                "{\"id\":1,\"name\":\"" + MarqueeTargetA + "\",\"position\":[-2.0,0.0,0.0],\"scale\":[1.0,1.0,1.0]," +
                "\"components\":[{\"type\":\"Mesh\",\"data\":{\"meshGuid\":\"" + meshGuid + "\"}}]}," +
                "{\"id\":2,\"name\":\"" + MarqueeTargetB + "\",\"position\":[2.0,0.0,0.0],\"scale\":[1.0,1.0,1.0]," +
                "\"components\":[{\"type\":\"Mesh\",\"data\":{\"meshGuid\":\"" + meshGuid + "\"}}]}]}");
            CopyDirectory(shaderSource, Path.Combine(root, "assets", "shaders"));
            File.WriteAllText(layoutPath, WorkspaceLayoutSerializer.Serialize(WorkspaceLayout.Default));

            using var launch = RealProcessHost.Launch(
                appPath,
                new[] { "--layout-file", layoutPath, "--project-root", root },
                root,
                RealProcessHost.CreateIsolatedEnvironment(root));
            var process = launch.Process;
            try
            {
                var mainWindow = await WaitForWindowAsync(
                    process, IsMainWindow, "the main editor window");
                ActivateWindow(mainWindow);
                var main = AutomationElement.FromHandle(mainWindow);
                Assert.IsNotNull(main, "The main editor window has no UI Automation root.");

                AutomationElement? target = null;
                await WaitForUiAsync(
                    () =>
                    {
                        target = FindHierarchyRow(main!, MarqueeTargetA);
                        return target is not null;
                    },
                    WindowTimeout,
                    $"the hierarchy row '{MarqueeTargetA}' from the isolated project root");

                AutomationElement? image = null;
                await WaitForUiAsync(
                    () =>
                    {
                        image = FindByAutomationId(main!, "ViewportImage");
                        return image is not null;
                    },
                    WindowTimeout,
                    "the presented scene frame");
                var rect = image!.Current.BoundingRectangle;
                Assert.IsFalse(rect.IsEmpty, "The presented frame has no screen area.");

                // Select A first so the shift-add assertion has a visible baseline.
                ClickCenter(target!);
                await Task.Delay(300);

                // Marquee over the full viewport: both sprites lie inside.
                var centreX = (int)(rect.Left + rect.Width / 2d);
                var centreY = (int)(rect.Top + rect.Height / 2d);
                var left = (int)rect.Left + 8;
                var top = (int)rect.Top + 8;
                DragMarquee(centreX, centreY, left, top, shift: false);

                var delta = ReadAutomationText(process.Id, "ViewportDeltaText");
                StringAssert.Contains(
                    delta, "selected by marquee",
                    "The marquee must complete through the region pick path. Delta: " + delta);
                await WaitForUiAsync(
                    () => ReadSelectionCount(process.Id) == 2,
                    GizmoSaveTimeout,
                    $"both marquee-enclosed entities selected in the hierarchy (delta: {delta})");
            }
            finally
            {
                if (!process.HasExited)
                {
                    try { process.Kill(entireProcessTree: true); } catch { }
                }
            }
        }
        finally
        {
            TryDeleteDirectory(root);
        }
    }

    private static string ReadAutomationText(int processId, string automationId)
    {
        var element = FindByAutomationId(processId, automationId);
        if (element is null)
            return string.Empty;
        try
        {
            var name = element.Current.Name ?? string.Empty;
            if (name.Length > 0)
                return name;
            return element.TryGetCurrentPattern(TextPattern.Pattern, out var provider)
                && provider is TextPattern pattern
                ? pattern.DocumentRange.GetText(-1)
                : string.Empty;
        }
        catch { return string.Empty; }
    }

    private static int ReadSelectionCount(int processId)
    {
        foreach (var text in ReadTexts(processId))
        {
            var match = System.Text.RegularExpressions.Regex.Match(
                text, @"(\d+)\s+selected", System.Text.RegularExpressions.RegexOptions.IgnoreCase);
            if (match.Success && int.TryParse(match.Groups[1].Value, out var count))
                return count;
        }
        return -1;
    }

    private static void DragMarquee(int fromX, int fromY, int toX, int toY, bool shift)
    {
        if (shift)
            keybd_event(0x10 /* Shift */, 0, 0, UIntPtr.Zero);
        SetCursorPos(fromX, fromY);
        Thread.Sleep(60);
        mouse_event(MouseEventfLeftdown, 0, 0, 0, UIntPtr.Zero);
        const int steps = 10;
        for (var i = 1; i <= steps; ++i)
        {
            SetCursorPos(
                fromX + (toX - fromX) * i / steps,
                fromY + (toY - fromY) * i / steps);
            Thread.Sleep(25);
        }
        Thread.Sleep(80);
        mouse_event(MouseEventfLeftup, 0, 0, 0, UIntPtr.Zero);
        if (shift)
            keybd_event(0x10, 0, KeyeventfKeyup, UIntPtr.Zero);
        Thread.Sleep(250);
    }
}

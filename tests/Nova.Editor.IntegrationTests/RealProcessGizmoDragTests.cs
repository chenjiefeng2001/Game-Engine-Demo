using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Windows.Automation;
using Nova.UI.Core.Layout;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// RP-GZ1: a real OS mouse drag on the managed transform gizmo must be one
/// undoable scene transaction. The project is launched through
/// <c>--project-root</c> so the drag never touches the repository scene.
/// </summary>
public sealed partial class RealProcessHiddenPanelTests
{
    private const string GizmoTargetName = "GizmoTarget";
    private static readonly TimeSpan GizmoSaveTimeout = TimeSpan.FromSeconds(15);

    [TestMethod]
    [TestCategory(RealProcessGate.FastSmokeCategory)]
    public async Task A_real_mouse_gizmo_drag_is_one_undo_step_and_persists_through_scene_save()
    {
        if (!OperatingSystem.IsWindows())
            Assert.Inconclusive("The real-process gizmo gate requires an interactive Windows desktop.");

        var appPath = ResolveAppPath();
        Assert.IsTrue(File.Exists(appPath), $"The real editor executable was not built: {appPath}");

        var repoRoot = FindRepositoryRoot();
        var shaderSource = Path.Combine(repoRoot, "assets", "shaders");
        Assert.IsTrue(Directory.Exists(shaderSource),
            $"The shader assets are missing: {shaderSource}");

        var root = Path.Combine(Path.GetTempPath(), $"nova-rp-gz1-{Guid.NewGuid():N}");
        var layoutPath = Path.Combine(root, "layout.json");
        var sidecarPath = Path.Combine(root, ".engine-content", "editor", "scenes", "Main.json");
        try
        {
            Directory.CreateDirectory(Path.Combine(root, "assets", "gp01"));
            File.WriteAllText(Path.Combine(root, "assets", "gp01", "manifest.json"),
                "{\"version\":1,\"assets\":[]}");
            File.WriteAllText(Path.Combine(root, "assets", "gp01", "Main.scene"),
                "{\"format\":\"engine.scene\",\"version\":2,\"entities\":[{" +
                "\"id\":1,\"name\":\"" + GizmoTargetName + "\"," +
                "\"position\":[0.0,0.0,0.0],\"scale\":[1.0,1.0,1.0]}]}");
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
                        target = FindHierarchyRow(main!, GizmoTargetName);
                        return target is not null;
                    },
                    WindowTimeout,
                    $"the hierarchy row '{GizmoTargetName}' from the isolated project root");

                // Real click (not a selection-pattern shortcut) so the same
                // path a user takes selects the node.
                ClickCenter(target!);
                await Task.Delay(500);

                var moveTool = await WaitForAutomationIdAsync(main!, "MoveToolButton");
                Assert.IsNotNull(moveTool, "The Move tool button is missing.");
                ((InvokePattern)moveTool!.GetCurrentPattern(InvokePattern.Pattern)).Invoke();
                await Task.Delay(600);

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

                // The seeded node sits at the camera focus, so its gizmo pivot
                // projects to the centre of the presented frame. A vertical
                // drag from there falls inside the centre/axis hit threshold and
                // is driven entirely by OS pointer input.
                var centreX = (int)(rect.Left + rect.Width / 2d);
                var centreY = (int)(rect.Top + rect.Height / 2d);
                DragCursor(centreX, centreY, centreX, centreY - 60);

                await Task.Delay(500);
                ActivateWindow(mainWindow);

                SendControlKey(0x53 /* S */);
                var moved = await WaitForSidecarPositionAsync(
                    sidecarPath, position => Length(position) > 0.05, GizmoSaveTimeout);
                Assert.IsTrue(moved,
                    "Saving after the drag must persist a moved transform. Sidecar: "
                    + DescribeSidecar(sidecarPath));

                // Refocus the hierarchy row so Ctrl+Z reaches the scene history
                // rather than a text editor that may have taken focus.
                ClickCenter(target!);
                await Task.Delay(200);
                ActivateWindow(mainWindow);
                SendControlKey(0x5A /* Z */);
                await Task.Delay(500);
                SendControlKey(0x53 /* S */);

                var restored = await WaitForSidecarPositionAsync(
                    sidecarPath, position => Length(position) < 0.005, GizmoSaveTimeout);
                Assert.IsTrue(restored,
                    "One undo must restore the pre-drag transform and the save must persist it "
                    + "(one drag = one undoable transaction). Sidecar: "
                    + DescribeSidecar(sidecarPath));
            }
            finally
            {
                if (!process.HasExited)
                {
                    try
                    {
                        process.Kill(entireProcessTree: true);
                    }
                    catch
                    {
                    }
                }
            }
        }
        finally
        {
            TryDeleteDirectory(root);
        }
    }

    private static AutomationElement? FindHierarchyRow(
        AutomationElement root, string name)
    {
        var rows = root.FindAll(
            TreeScope.Descendants,
            new PropertyCondition(AutomationElement.ControlTypeProperty, ControlType.ListItem));
        foreach (AutomationElement row in rows)
        {
            try
            {
                if (row.Current.Name.StartsWith(name + ",", StringComparison.Ordinal))
                    return row;
            }
            catch (Exception ex) when (ex is ElementNotAvailableException or COMException)
            {
            }
        }

        return null;
    }

    private static AutomationElement? FindByAutomationId(
        AutomationElement root, string automationId)
        => root.FindFirst(
            TreeScope.Descendants,
            new PropertyCondition(AutomationElement.AutomationIdProperty, automationId));

    private static async Task<AutomationElement?> WaitForAutomationIdAsync(
        AutomationElement root, string automationId)
    {
        AutomationElement? found = null;
        await WaitForUiAsync(
            () =>
            {
                found = FindByAutomationId(root, automationId);
                return found is not null;
            },
            WindowTimeout,
            $"the automation element '{automationId}'");
        return found;
    }

    private static void DragCursor(int fromX, int fromY, int toX, int toY)
    {
        MoveCursorTo(fromX, fromY);
        Thread.Sleep(120);
        mouse_event(MouseEventfLeftdown, 0, 0, 0, UIntPtr.Zero);
        Thread.Sleep(120);
        const int steps = 14;
        for (var step = 1; step <= steps; step++)
        {
            MoveCursorTo(
                fromX + (toX - fromX) * step / steps,
                fromY + (toY - fromY) * step / steps);
            Thread.Sleep(35);
        }

        Thread.Sleep(150);
        mouse_event(MouseEventfLeftup, 0, 0, 0, UIntPtr.Zero);
        Thread.Sleep(250);
    }

    private static void SendControlKey(byte key)
    {
        keybd_event(0x11 /* Ctrl */, 0, 0, UIntPtr.Zero);
        keybd_event(key, 0, 0, UIntPtr.Zero);
        keybd_event(key, 0, KeyeventfKeyup, UIntPtr.Zero);
        keybd_event(0x11, 0, KeyeventfKeyup, UIntPtr.Zero);
        Thread.Sleep(200);
    }

    private static async Task<bool> WaitForSidecarPositionAsync(
        string sidecarPath, Func<(double X, double Y, double Z), bool> predicate,
        TimeSpan timeout)
    {
        var deadline = DateTime.UtcNow + timeout;
        while (DateTime.UtcNow < deadline)
        {
            if (TryReadSidecarPosition(sidecarPath, GizmoTargetName, out var position) &&
                predicate(position))
            {
                return true;
            }

            await Task.Delay(150);
        }

        return false;
    }

    private static bool TryReadSidecarPosition(
        string sidecarPath, string nodeName, out (double X, double Y, double Z) position)
    {
        position = default;
        try
        {
            if (!File.Exists(sidecarPath))
                return false;
            using var document = JsonDocument.Parse(File.ReadAllText(sidecarPath));
            if (!document.RootElement.TryGetProperty("document", out var scene) ||
                !scene.TryGetProperty("root", out var root))
                return false;
            var node = FindNode(root, nodeName);
            if (node is null || !node.Value.TryGetProperty("properties", out var properties))
                return false;
            position = (
                Number(properties, "position.x"),
                Number(properties, "position.y"),
                Number(properties, "position.z"));
            return true;
        }
        catch (Exception ex) when (ex is IOException or JsonException
                                   or UnauthorizedAccessException)
        {
            return false;
        }
    }

    private static JsonElement? FindNode(JsonElement node, string name)
    {
        if (node.TryGetProperty("name", out var nodeName) &&
            nodeName.GetString() == name)
            return node;
        if (!node.TryGetProperty("children", out var children) ||
            children.ValueKind != JsonValueKind.Array)
            return null;
        foreach (var child in children.EnumerateArray())
        {
            var found = FindNode(child, name);
            if (found is not null) return found;
        }

        return null;
    }

    private static double Number(JsonElement properties, string key)
        => properties.TryGetProperty(key, out var value) &&
           value.ValueKind == JsonValueKind.Number
            ? value.GetDouble()
            : 0d;

    private static double Length((double X, double Y, double Z) position)
        => Math.Sqrt(position.X * position.X + position.Y * position.Y +
                     position.Z * position.Z);

    private static string DescribeSidecar(string sidecarPath)
    {
        if (!File.Exists(sidecarPath))
            return "<missing>";
        var text = File.ReadAllText(sidecarPath);
        return text.Length <= 400 ? text : text[..400] + "...";
    }

    private static string FindRepositoryRoot()
    {
        var directory = new DirectoryInfo(AppContext.BaseDirectory);
        while (directory is not null)
        {
            if (File.Exists(Path.Combine(directory.FullName, "Nova.sln")))
                return directory.FullName;
            directory = directory.Parent;
        }

        Assert.Fail("The repository root could not be resolved from the test output.");
        return string.Empty;
    }

    private static void CopyDirectory(string source, string destination)
    {
        Directory.CreateDirectory(destination);
        foreach (var file in Directory.EnumerateFiles(source))
        {
            File.Copy(file, Path.Combine(destination, Path.GetFileName(file)),
                overwrite: true);
        }

        foreach (var directory in Directory.EnumerateDirectories(source))
        {
            CopyDirectory(directory, Path.Combine(destination, Path.GetFileName(directory)));
        }
    }
}

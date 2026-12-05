using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Windows.Automation;
using Nova.Editor.Services.Layout;
using Nova.UI.Core.Layout;

namespace Nova.Editor.IntegrationTests;

public sealed partial class RealProcessHiddenPanelTests
{
    [TestMethod]
    public async Task Real_active_self_toggle_persists_through_native_save_and_restart()
    {
        RealProcessGate.RequireFullSuite(nameof(Real_active_self_toggle_persists_through_native_save_and_restart));
        if (!OperatingSystem.IsWindows())
            Assert.Inconclusive("The real-process gates require an interactive Windows desktop.");

        var appPath = ResolveAppPath();
        Assert.IsTrue(File.Exists(appPath), $"The real editor executable was not built: {appPath}");
        var repoRoot = FindRepositoryRoot();
        var shaderSource = Path.Combine(repoRoot, "assets", "shaders");
        Assert.IsTrue(Directory.Exists(shaderSource), $"The shader assets are missing: {shaderSource}");

        var root = Path.Combine(Path.GetTempPath(), $"nova-wave2-active-{Guid.NewGuid():N}");
        var layoutPath = Path.Combine(root, "layout.json");
        var sidecarPath = Path.Combine(root, ".engine-content", "editor", "scenes", "Main.json");
        try
        {
            Directory.CreateDirectory(Path.Combine(root, "assets", "gp01"));
            File.WriteAllText(Path.Combine(root, "assets", "gp01", "manifest.json"),
                "{\"version\":1,\"assets\":[]}");
            File.WriteAllText(Path.Combine(root, "assets", "gp01", "Main.scene"),
                "{\"format\":\"engine.scene\",\"version\":2,\"entities\":[{" +
                "\"id\":1,\"name\":\"ActiveSelfTarget\",\"position\":[0,0,0]}]}");
            CopyDirectory(shaderSource, Path.Combine(root, "assets", "shaders"));
            File.WriteAllText(layoutPath, WorkspaceLayoutSerializer.Serialize(WorkspaceLayout.Default));

            using (var launch = RealProcessHost.Launch(
                       appPath,
                       ["--layout-file", layoutPath, "--project-root", root],
                       root,
                       RealProcessHost.CreateIsolatedEnvironment(root)))
            {
                var process = launch.Process;
                var mainWindow = await WaitForWindowAsync(process, IsMainWindow, "the main editor window");
                ActivateWindow(mainWindow);
                var main = AutomationElement.FromHandle(mainWindow);
                Assert.IsNotNull(main);
                var toggle = await WaitForAutomationIdAsync(main!, "nova.inspector.active-self");
                Assert.IsNotNull(toggle, "The Inspector ActiveSelf toggle is missing.");
                Assert.AreEqual(ToggleState.On, ((TogglePattern)toggle!.GetCurrentPattern(TogglePattern.Pattern)).Current.ToggleState);

                ((TogglePattern)toggle.GetCurrentPattern(TogglePattern.Pattern)).Toggle();
                await WaitForUiAsync(
                    () =>
                    {
                        var current = FindByAutomationId(process.Id, "nova.inspector.active-self");
                        return current is not null &&
                               ((TogglePattern)current.GetCurrentPattern(TogglePattern.Pattern))
                               .Current.ToggleState == ToggleState.Off;
                    },
                    MenuTimeout,
                    "the ActiveSelf toggle to switch off");

                SendControlKey(0x53);
                await WaitForUiAsync(
                    () => File.Exists(sidecarPath) && ReadActiveSelf(sidecarPath) == false,
                    SaveTimeout,
                    "the native save and managed sidecar to persist ActiveSelf=false");
                Assert.AreEqual(0, await RealProcessHost.CloseGracefullyAsync(process, mainWindow, ExitTimeout));
            }

            using (var restart = RealProcessHost.Launch(
                       appPath,
                       ["--layout-file", layoutPath, "--project-root", root],
                       root,
                       RealProcessHost.CreateIsolatedEnvironment(root)))
            {
                var process = restart.Process;
                var mainWindow = await WaitForWindowAsync(process, IsMainWindow, "the restarted editor window");
                ActivateWindow(mainWindow);
                var main = AutomationElement.FromHandle(mainWindow);
                Assert.IsNotNull(main);
                var toggle = await WaitForAutomationIdAsync(main!, "nova.inspector.active-self");
                Assert.IsNotNull(toggle);
                Assert.AreEqual(ToggleState.Off,
                    ((TogglePattern)toggle!.GetCurrentPattern(TogglePattern.Pattern)).Current.ToggleState,
                    "ActiveSelf must be restored from the managed/native roundtrip.");
                Assert.AreEqual(0, await RealProcessHost.CloseGracefullyAsync(process, mainWindow, ExitTimeout));
            }
        }
        finally
        {
            TryDeleteDirectory(root);
        }
    }

    private static bool? ReadActiveSelf(string sidecarPath)
    {
        try
        {
            using var document = JsonDocument.Parse(File.ReadAllText(sidecarPath));
            if (!document.RootElement.TryGetProperty("document", out var scene) ||
                !scene.TryGetProperty("root", out var root) ||
                !root.TryGetProperty("children", out var children) ||
                children.GetArrayLength() == 0)
                return null;
            var node = children[0];
            return node.TryGetProperty("activeSelf", out var activeSelf)
                ? activeSelf.GetBoolean()
                : true;
        }
        catch (Exception ex) when (ex is IOException or JsonException or InvalidOperationException)
        {
            return null;
        }
    }
}

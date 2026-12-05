using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Windows.Automation;
using Nova.Editor.Services.Layout;
using Nova.UI.Core.Layout;

namespace Nova.Editor.IntegrationTests;

public sealed partial class RealProcessHiddenPanelTests
{
    [TestMethod]
    public async Task Real_project_load_failure_is_visible_and_never_attaches_native_viewport()
    {
        RealProcessGate.RequireFullSuite(nameof(Real_project_load_failure_is_visible_and_never_attaches_native_viewport));
        if (!OperatingSystem.IsWindows())
            Assert.Inconclusive("The real-process gates require an interactive Windows desktop.");

        var appPath = ResolveAppPath();
        Assert.IsTrue(File.Exists(appPath), $"The real editor executable was not built: {appPath}");
        var directory = Path.Combine(Path.GetTempPath(), $"nova-wave2-startup-{Guid.NewGuid():N}");
        Directory.CreateDirectory(directory);
        var layoutPath = Path.Combine(directory, "layout.json");
        var sidecar = Path.Combine(directory, ".engine-content", "editor", "scenes", "Main.json");
        Directory.CreateDirectory(Path.GetDirectoryName(sidecar)!);
        File.WriteAllText(sidecar, "{not-json");
        await File.WriteAllTextAsync(
            layoutPath,
            WorkspaceLayoutSerializer.Serialize(WorkspaceLayout.Default));

        try
        {
            await RunEditorAsync(appPath, layoutPath, async (process, _) =>
            {
                var pid = process.Id;
                var deadline = DateTime.UtcNow + MenuTimeout;
                while (DateTime.UtcNow < deadline &&
                       !ReadTexts(pid).Any(text => text.Contains("Project load failed", StringComparison.Ordinal)))
                {
                    await Task.Delay(100);
                }
                var visibleTexts = ReadTexts(pid);
                Assert.IsTrue(visibleTexts.Any(text => text.Contains("Project load failed", StringComparison.Ordinal)),
                    $"The project-load error was not visible. Texts: [{string.Join(" | ", visibleTexts)}]");
                var text = FindByAutomationId(pid, "nova.editor.error.text");
                Assert.IsNotNull(text);
                StringAssert.Contains(text!.Current.Name ?? string.Empty, "Project load failed");

                var play = FindByAutomationId(pid, "nova.toolbar.play");
                Assert.IsNotNull(play);
                Assert.IsFalse(play!.Current.IsEnabled,
                    "a failed project load must not attach the native viewport or enable Play");
            }, directory);
        }
        finally
        {
            TryDeleteDirectory(directory);
        }
    }
}

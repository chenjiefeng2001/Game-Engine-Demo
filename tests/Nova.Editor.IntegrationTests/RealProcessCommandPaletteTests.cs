using System.Windows.Automation;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// Real-process evidence that the command palette can execute a managed
/// authoring command against a live native engine host (the op 83 seam).
/// FastSmoke runs skip this honestly via RealProcessGate.
/// </summary>
public sealed partial class RealProcessHiddenPanelTests
{
    [TestMethod]
    public async Task Real_command_palette_adds_an_entity_through_the_live_host()
    {
        RealProcessGate.RequireFullSuite(
            nameof(Real_command_palette_adds_an_entity_through_the_live_host));
        if (!OperatingSystem.IsWindows())
            Assert.Inconclusive("The real-process gates require an interactive Windows desktop.");

        var appPath = ResolveAppPath();
        Assert.IsTrue(File.Exists(appPath), $"The real editor executable was not built: {appPath}");

        var directory = Path.Combine(
            Path.GetTempPath(), $"nova-command-palette-{Guid.NewGuid():N}");
        Directory.CreateDirectory(directory);
        var layoutPath = Path.Combine(directory, "layout.json");
        await File.WriteAllTextAsync(
            layoutPath, Nova.UI.Core.Layout.WorkspaceLayoutSerializer.Serialize(
                Nova.UI.Core.Layout.WorkspaceLayout.Default));

        try
        {
            await RunEditorAsync(appPath, layoutPath, async (process, _) =>
            {
                var pid = process.Id;
                await WaitForUiAsync(
                    () => FindByAutomationId(pid, "nova.toolbar.command-palette") is not null,
                    MenuTimeout,
                    "the command palette toolbar button");

                ClickAutomationId(pid, "nova.toolbar.command-palette");
                await WaitForUiAsync(
                    () => FindByAutomationId(pid, "nova.command.palette.search") is not null,
                    MenuTimeout,
                    "the command palette search box. Status: " + ReadStatusMessage(pid));

                var search = FindByAutomationId(pid, "nova.command.palette.search");
                Assert.IsNotNull(search);
                var value = search!.GetCurrentPattern(ValuePattern.Pattern) as ValuePattern;
                if (value is null)
                    Assert.Inconclusive("The palette search box does not expose ValuePattern.");
                value!.SetValue("Add Entity");
                Thread.Sleep(200);

                var list = FindByAutomationId(pid, "nova.command.palette.list");
                Assert.IsNotNull(list, "the filtered command list");
                SendEnter();

                await WaitForUiAsync(
                    () => ReadStatusMessage(pid).Contains("Entity", StringComparison.Ordinal),
                    SaveTimeout,
                    "the new entity to become selected. Status: " + ReadStatusMessage(pid));
            });
        }
        finally
        {
            try { Directory.Delete(directory, recursive: true); }
            catch { /* best effort */ }
        }
    }
}

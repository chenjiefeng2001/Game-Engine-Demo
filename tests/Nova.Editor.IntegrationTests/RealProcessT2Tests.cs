using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Windows.Automation;
using Nova.Editor.Services.Layout;
using Nova.UI.Core.Layout;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// Real-process T2 evidence for the ALIGN runtime surface. The claims are read
/// from the running shell through OS UI Automation and from the native status
/// text, so a disabled/native-rejected transport is reported as a rejection
/// rather than papered over as a pass.
/// </summary>
public sealed partial class RealProcessHiddenPanelTests
{
    private const string StatusMessageId = "nova.status.message";

    [TestMethod]
    public async Task Real_play_and_stop_drive_the_native_transport_through_the_toolbar()
    {
        RealProcessGate.RequireFullSuite(nameof(Real_play_and_stop_drive_the_native_transport_through_the_toolbar));
        if (!OperatingSystem.IsWindows())
            Assert.Inconclusive("The real-process gates require an interactive Windows desktop.");

        var appPath = ResolveAppPath();
        Assert.IsTrue(File.Exists(appPath), $"The real editor executable was not built: {appPath}");

        var directory = Path.Combine(Path.GetTempPath(), $"nova-t2-transport-{Guid.NewGuid():N}");
        Directory.CreateDirectory(directory);
        var layoutPath = Path.Combine(directory, "layout.json");
        await File.WriteAllTextAsync(
            layoutPath,
            WorkspaceLayoutSerializer.Serialize(WorkspaceLayout.Default));

        try
        {
            await RunEditorAsync(appPath, layoutPath, async (process, mainWindow) =>
            {
                var pid = process.Id;
                await WaitForUiAsync(
                    () => FindByAutomationId(pid, "nova.toolbar.play") is not null,
                    MenuTimeout,
                    "the transport toolbar");

                // A live engine-host viewport must enable Play; if the host is
                // unavailable the gate reports that instead of asserting a pass.
                var playButton = FindByAutomationId(pid, "nova.toolbar.play");
                Assert.IsNotNull(playButton, "the Play toolbar button is missing");
                Assert.IsTrue(
                    playButton!.Current.IsEnabled,
                    "Play must be enabled when the engine-host frame source is live. Status: "
                    + ReadStatusMessage(pid));

                ClickAutomationId(pid, "nova.toolbar.play");
                await WaitForUiAsync(
                    () => ReadStatusMessage(pid) == "Playing",
                    SaveTimeout,
                    "the shell to report Playing. Visible status: " + ReadStatusMessage(pid));

                var pause = FindByAutomationId(pid, "nova.toolbar.pause");
                Assert.IsNotNull(pause);
                Assert.IsTrue(pause!.Current.IsEnabled,
                    "Pause must be enabled while playing");

                ClickAutomationId(pid, "nova.toolbar.stop");
                await WaitForUiAsync(
                    () => ReadStatusMessage(pid) == "Stopped",
                    SaveTimeout,
                    "the shell to report Stopped after Stop. Visible status: "
                    + ReadStatusMessage(pid));

                var playAgain = FindByAutomationId(pid, "nova.toolbar.play");
                Assert.IsNotNull(playAgain);
                Assert.IsTrue(playAgain!.Current.IsEnabled,
                    "Play is available again after Stop");
            });
        }
        finally
        {
            TryDeleteDirectory(directory);
        }
    }

    [TestMethod]
    [TestCategory(RealProcessGate.FastSmokeCategory)]
    public async Task Real_game_view_menu_toggles_the_picture_in_picture_badge()
    {
        if (!OperatingSystem.IsWindows())
            Assert.Inconclusive("The real-process gates require an interactive Windows desktop.");

        var appPath = ResolveAppPath();
        Assert.IsTrue(File.Exists(appPath), $"The real editor executable was not built: {appPath}");

        var directory = Path.Combine(Path.GetTempPath(), $"nova-t2-gameview-{Guid.NewGuid():N}");
        Directory.CreateDirectory(directory);
        var layoutPath = Path.Combine(directory, "layout.json");
        await File.WriteAllTextAsync(
            layoutPath,
            WorkspaceLayoutSerializer.Serialize(WorkspaceLayout.Default));

        try
        {
            await RunEditorAsync(appPath, layoutPath, async (process, mainWindow) =>
            {
                var pid = process.Id;
                await WaitForUiAsync(
                    () => ReadTabs(pid).Any(tab => tab.Name == "Scene"),
                    MenuTimeout,
                    "the scene dock tab");

                Assert.IsFalse(HasGameViewBadge(pid),
                    "the Game View badge starts hidden");

                await ClickMenuPathAsync(process, mainWindow, "View", "Game View (PiP)");
                await WaitForUiAsync(
                    () => HasGameViewBadge(pid),
                    SaveTimeout,
                    "the GAME badge of the enabled picture-in-picture surface. "
                    + $"Visible texts: [{string.Join(" | ", ReadTexts(pid))}]");

                await ClickMenuPathAsync(process, mainWindow, "View", "Game View (PiP)");
                await WaitForUiAsync(
                    () => !HasGameViewBadge(pid),
                    SaveTimeout,
                    "the GAME badge to disappear on the second toggle");
            });
        }
        finally
        {
            TryDeleteDirectory(directory);
        }
    }

    private static string ReadStatusMessage(int processId)
    {
        var element = FindByAutomationId(processId, StatusMessageId);
        if (element is null)
            return string.Empty;
        try
        {
            return element.Current.Name ?? string.Empty;
        }
        catch (Exception ex) when (ex is ElementNotAvailableException or COMException)
        {
            return string.Empty;
        }
    }

    private static bool HasGameViewBadge(int processId)
        => ReadTexts(processId).Any(text => text == "GAME");
}

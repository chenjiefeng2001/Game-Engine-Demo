using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Windows.Automation;
using Nova.UI.Core.Localization;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// Real-process evidence for the dirty-close gate. Save is expected to fail in
/// the isolated offline sample (no persistence backend); the window must remain
/// usable, accept Cancel, and then accept Discard on a later close attempt.
/// </summary>
public sealed partial class RealProcessHiddenPanelTests
{
    [TestMethod]
    public async Task Real_unsaved_close_save_failure_cancel_then_discard_keeps_the_host_responsive()
    {
        RealProcessGate.RequireFullSuite(nameof(Real_unsaved_close_save_failure_cancel_then_discard_keeps_the_host_responsive));
        if (!OperatingSystem.IsWindows())
            Assert.Inconclusive("The real-process gates require an interactive Windows desktop.");

        var appPath = ResolveAppPath();
        Assert.IsTrue(File.Exists(appPath), $"The real editor executable was not built: {appPath}");

        var directory = Path.Combine(Path.GetTempPath(), $"nova-unsaved-close-{Guid.NewGuid():N}");
        Directory.CreateDirectory(directory);
        var layoutPath = Path.Combine(directory, "layout.json");
        var environment = new Dictionary<string, string>(RealProcessHost.CreateIsolatedEnvironment(directory))
        {
            ["NOVA_VIEWPORT_OFFLINE"] = "1",
        };

        try
        {
            using var launch = RealProcessHost.Launch(
                appPath,
                ["--layout-file", layoutPath, "--project-root", directory],
                directory,
                environment);
            var process = launch.Process;
            var mainWindow = await WaitForWindowAsync(process, IsMainWindow, "the main editor window");
            ActivateWindow(mainWindow);

            await WaitForUiAsync(
                () => FindByAutomationId(process.Id, "nova.toolbar.add-entity") is not null,
                MenuTimeout,
                "the editor toolbar");
            ClickAutomationId(process.Id, "nova.toolbar.add-entity");

            Assert.IsTrue(process.CloseMainWindow(), "WM_CLOSE was not posted to the editor window.");
            var dialog = await WaitForUnsavedDialogAsync(process.Id);
            AssertUnsavedSceneDialog(dialog, process.Id);

            // Enter must take the safe default rather than saving implicitly.
            SendEnter();
            await WaitForUiAsync(
                () => FindUnsavedDialog(process.Id) is null,
                MenuTimeout,
                "the default Cancel decision");
            Assert.IsFalse(process.HasExited);

            Assert.IsTrue(process.CloseMainWindow(), "the save-attempt WM_CLOSE was not posted");
            dialog = await WaitForUnsavedDialogAsync(process.Id);

            // The offline sample cannot save. The failed save must dismiss only
            // the dialog and leave both the editor and its dirty document alive.
            ClickDialogButton(dialog, "nova.unsaved.save");
            await WaitForUiAsync(
                () => FindUnsavedDialog(process.Id) is null
                      && ReadTexts(process.Id).Any(text => text.StartsWith(
                          "Scene save failed:", StringComparison.Ordinal)),
                MenuTimeout,
                "the failed-save report with the editor still open");
            Assert.IsFalse(process.HasExited);

            // Another close proves the failed attempt reset its reentrancy flag.
            Assert.IsTrue(process.CloseMainWindow(), "the retry WM_CLOSE was not posted");
            dialog = await WaitForUnsavedDialogAsync(process.Id);
            ClickDialogButton(dialog, "nova.unsaved.cancel");
            await WaitForUiAsync(
                () => FindUnsavedDialog(process.Id) is null,
                MenuTimeout,
                "Cancel to dismiss the confirmation");
            Assert.IsFalse(process.HasExited);

            Assert.IsTrue(process.CloseMainWindow(), "the final WM_CLOSE was not posted");
            dialog = await WaitForUnsavedDialogAsync(process.Id);
            ClickDialogButton(dialog, "nova.unsaved.discard");
            Assert.IsTrue(
                await WaitForExitAsync(process, ExitTimeout),
                "Discard did not complete the original shutdown sequence.");
            Assert.AreEqual(0, process.ExitCode);
        }
        finally
        {
            TryDeleteDirectory(directory);
        }
    }

    private static async Task<AutomationElement> WaitForUnsavedDialogAsync(int processId)
    {
        AutomationElement? dialog = null;
        var deadline = DateTime.UtcNow + MenuTimeout;
        while (DateTime.UtcNow < deadline)
        {
            dialog = FindUnsavedDialog(processId);
            if (dialog is not null)
                return dialog;
            using var process = Process.GetProcessById(processId);
            if (process.HasExited)
                Assert.Fail($"The editor exited without showing the unsaved-scene dialog. Texts: [{string.Join(" | ", ReadTexts(processId))}]");
            await Task.Delay(100);
        }
        Assert.Fail($"The unsaved-scene dialog did not appear. Texts: [{string.Join(" | ", ReadTexts(processId))}]");
        return null!;
    }

    private static void AssertUnsavedSceneDialog(AutomationElement dialog, int processId)
    {
        Assert.AreEqual("nova.unsaved.dialog", dialog.Current.AutomationId);
        Assert.AreEqual(NovaStrings.Get("unsaved.title"), dialog.Current.Name);
        Assert.AreEqual(
            NovaStrings.Get("unsaved.message"),
            ReadTexts(processId).Single(text => text == NovaStrings.Get("unsaved.message")));
        AssertButtonText("nova.unsaved.save", NovaStrings.Get("unsaved.save"));
        AssertButtonText("nova.unsaved.discard", NovaStrings.Get("unsaved.discard"));
        AssertButtonText("nova.unsaved.cancel", NovaStrings.Get("unsaved.cancel"));

        void AssertButtonText(string automationId, string expected)
        {
            var button = dialog.FindFirst(TreeScope.Descendants,
                new PropertyCondition(AutomationElement.AutomationIdProperty, automationId));
            Assert.IsNotNull(button, $"Missing unsaved-scene button '{automationId}'.");
            Assert.AreEqual(expected, button!.Current.Name);
        }
    }

    private static void ClickDialogButton(AutomationElement dialog, string automationId)
    {
        var button = dialog.FindFirst(TreeScope.Descendants,
            new PropertyCondition(AutomationElement.AutomationIdProperty, automationId));
        Assert.IsNotNull(button, $"Missing unsaved-scene button '{automationId}'.");
        ((InvokePattern)button!.GetCurrentPattern(InvokePattern.Pattern)).Invoke();
        Thread.Sleep(250);
    }

    private static AutomationElement? FindUnsavedDialog(int processId)
    {
        try
        {
            // Owned Avalonia dialogs can appear beneath the main window in the
            // UIA tree rather than as a root-level desktop child.
            return FindByAutomationId(processId, "nova.unsaved.dialog");
        }
        catch (Exception ex) when (ex is ElementNotAvailableException or COMException)
        {
            return null;
        }
    }
}

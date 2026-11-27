using System.Diagnostics;
using System.Windows.Automation;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// RP-AR1: the real editor must consume the asynchronous PBO/fence readback
/// path (not the synchronous fallback), keep presenting monotonically increasing
/// frames, and survive a real window resize without presenting a stale frame.
/// </summary>
public sealed partial class RealProcessHiddenPanelTests
{
    private const int SwMaximizeCommand = 3;
    private const int SwRestoreCommand = 9;

    [TestMethod]
    [TestCategory(RealProcessGate.FastSmokeCategory)]
    public async Task Async_frame_readout_advances_and_survives_a_real_window_resize()
    {
        if (!OperatingSystem.IsWindows())
            Assert.Inconclusive("The real-process readback gate requires an interactive Windows desktop.");

        var appPath = ResolveAppPath();
        Assert.IsTrue(File.Exists(appPath), $"The real editor executable was not built: {appPath}");

        var repoRoot = FindRepositoryRoot();
        var shaderSource = Path.Combine(repoRoot, "assets", "shaders");
        Assert.IsTrue(Directory.Exists(shaderSource),
            $"The shader assets are missing: {shaderSource}");

        var root = Path.Combine(Path.GetTempPath(), $"nova-rp-ar1-{Guid.NewGuid():N}");
        var layoutPath = Path.Combine(root, "layout.json");
        try
        {
            Directory.CreateDirectory(Path.Combine(root, "assets", "gp01"));
            File.WriteAllText(Path.Combine(root, "assets", "gp01", "manifest.json"),
                "{\"version\":1,\"assets\":[]}");
            File.WriteAllText(Path.Combine(root, "assets", "gp01", "Main.scene"),
                "{\"format\":\"engine.scene\",\"version\":2,\"entities\":[]}");
            CopyDirectory(shaderSource, Path.Combine(root, "assets", "shaders"));
            File.WriteAllText(layoutPath,
                Nova.UI.Core.Layout.WorkspaceLayoutSerializer.Serialize(
                    Nova.UI.Core.Layout.WorkspaceLayout.Default));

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

                // Deterministic start: the readout element existing is the
                // harness readiness signal (no fixed "wait for the UI" sleep).
                await WaitForUiAsync(
                    () => FindByAutomationId(main!, "ViewportFrameIdText") is not null,
                    WindowTimeout,
                    "the viewport frame readout");
                await WaitForUiAsync(
                    () => TryReadFrameReadout(main!, out _, out var mode) && mode == "async",
                    WindowTimeout,
                    "the async frame readout (frame N async)");
                Assert.IsTrue(TryReadFrameReadout(main!, out var firstFrame, out var firstMode));
                Assert.AreEqual("async", firstMode,
                    "The engine-host source must present frames through the async PBO/fence path.");

                ulong secondFrame = firstFrame;
                await WaitForUiAsync(
                    () => TryReadFrameReadout(main!, out secondFrame, out _) &&
                          secondFrame > firstFrame,
                    TimeSpan.FromSeconds(10),
                    $"a frame newer than {firstFrame}");

                var sizeBefore = ReadName(main!, "ViewportSizeText");
                Assert.IsFalse(string.IsNullOrEmpty(sizeBefore),
                    "The viewport size readout is missing.");

                ShowWindow(mainWindow, SwMaximizeCommand);
                await WaitForUiAsync(
                    () => ReadName(main!, "ViewportSizeText") != sizeBefore,
                    TimeSpan.FromSeconds(10),
                    "the viewport size readout to change after maximizing");

                ulong afterMaximize = secondFrame;
                await WaitForUiAsync(
                    () => TryReadFrameReadout(main!, out afterMaximize, out _) &&
                          afterMaximize > secondFrame,
                    TimeSpan.FromSeconds(10),
                    "a new async frame after the resize");
                Assert.IsTrue(TryReadFrameReadout(main!, out _, out var maximizeMode));
                Assert.AreEqual("async", maximizeMode,
                    "Resizing must keep using the async readback path.");

                ShowWindow(mainWindow, SwRestoreCommand);
                await WaitForUiAsync(
                    () => ReadName(main!, "ViewportSizeText") == sizeBefore,
                    TimeSpan.FromSeconds(10),
                    "the viewport size readout to return after restoring");

                ulong afterRestore = afterMaximize;
                await WaitForUiAsync(
                    () => TryReadFrameReadout(main!, out afterRestore, out _) &&
                          afterRestore > afterMaximize,
                    TimeSpan.FromSeconds(10),
                    "a new async frame after restoring the window");
                Assert.IsTrue(TryReadFrameReadout(main!, out var finalFrame, out var finalMode));
                Assert.AreEqual("async", finalMode);
                Assert.IsTrue(finalFrame >= afterRestore,
                    $"The presented frame id must never go backwards: {finalFrame} < {afterRestore}.");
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

    private static string ReadName(AutomationElement main, string automationId)
    {
        var element = FindByAutomationId(main, automationId);
        return element is null ? string.Empty : element.Current.Name;
    }

    private static bool TryReadFrameReadout(
        AutomationElement main, out ulong frameId, out string mode)
    {
        frameId = 0;
        mode = string.Empty;
        var readout = FindByAutomationId(main, "ViewportFrameIdText");
        if (readout is null)
            return false;
        var parts = readout.Current.Name.Split(
            ' ', StringSplitOptions.RemoveEmptyEntries);
        if (parts.Length != 3 || parts[0] != "frame")
            return false;
        mode = parts[2];
        return ulong.TryParse(parts[1], out frameId);
    }
}


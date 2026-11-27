using System.Windows.Automation;
using Nova.UI.Core.Layout;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// M2.1 Game View gate: the picture-in-picture surface must be presented
/// through the same asynchronous PBO/fence ring as the main viewport (never a
/// blocking <c>gl.ReadPixels</c>), its frame id must advance monotonically while
/// Play is running, and it must survive a real window resize.
///
/// The readout is only written after the PiP presenter accepted a frame, so a
/// pending poll or a stale packet can never advance it.
/// </summary>
public sealed partial class RealProcessHiddenPanelTests
{
    private const int GameViewResizeMaximize = 3;
    private const int GameViewResizeRestore = 9;

    [TestMethod]
    [TestCategory(RealProcessGate.FastSmokeCategory)]
    public async Task Async_game_view_readout_advances_monotonically_during_play_and_resize()
    {
        if (!OperatingSystem.IsWindows())
            Assert.Inconclusive("The real-process Game View gate requires an interactive Windows desktop.");

        var appPath = ResolveAppPath();
        Assert.IsTrue(File.Exists(appPath), $"The real editor executable was not built: {appPath}");

        var repoRoot = FindRepositoryRoot();
        var shaderSource = Path.Combine(repoRoot, "assets", "shaders");
        Assert.IsTrue(Directory.Exists(shaderSource),
            $"The shader assets are missing: {shaderSource}");
        // Play needs a resolvable script binding, so the isolated project copies
        // the real GP01 assets (director script + sprites) instead of a stub.
        var projectAssets = Path.Combine(repoRoot, "assets", "gp01");
        Assert.IsTrue(File.Exists(Path.Combine(projectAssets, "game.lua")),
            $"The GP01 project assets are missing: {projectAssets}");

        var root = Path.Combine(Path.GetTempPath(), $"nova-rp-gv1-{Guid.NewGuid():N}");
        var layoutPath = Path.Combine(root, "layout.json");
        try
        {
            CopyDirectory(projectAssets, Path.Combine(root, "assets", "gp01"));
            CopyDirectory(shaderSource, Path.Combine(root, "assets", "shaders"));
            File.WriteAllText(
                layoutPath, WorkspaceLayoutSerializer.Serialize(WorkspaceLayout.Default));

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

                // Anchor on the viewport readout first: it proves the engine-host
                // source attached, which is a prerequisite of the PiP surface.
                await WaitForUiAsync(
                    () => TryReadFrameReadout(main!, out _, out var mode) && mode == "async",
                    WindowTimeout,
                    "the async viewport frame readout");

                // Play: the PiP surface only publishes while the runtime advances.
                var playButton = FindByAutomationId(main!, "nova.toolbar.play");
                Assert.IsNotNull(playButton, "the Play toolbar button is missing");
                ((InvokePattern)playButton!.GetCurrentPattern(InvokePattern.Pattern)).Invoke();
                await WaitForUiAsync(
                    () => ReadStatusMessageText(main!) == "Playing",
                    SaveTimeout,
                    "the shell to report Playing. Status: " + ReadStatusMessageText(main!));

                await ClickMenuPathAsync(process, mainWindow, "View", "Game View (PiP)");
                await WaitForUiAsync(
                    () => HasGameViewBadge(main!),
                    SaveTimeout,
                    "the GAME badge of the enabled picture-in-picture surface. "
                    + $"Visible texts: [{string.Join(" | ", ReadTexts(main!))}]");

                await WaitForUiAsync(
                    () => TryReadGameViewReadout(main!, out _, out var gameMode)
                          && gameMode == "async",
                    SaveTimeout,
                    "the async Game View readout (view N async)");
                Assert.IsTrue(
                    TryReadGameViewReadout(main!, out var firstGameFrame, out var firstGameMode));
                Assert.AreEqual(
                    "async", firstGameMode,
                    "The Game View surface must use the shared async PBO/fence ring, "
                    + "not a blocking gl.ReadPixels.");

                // The runtime keeps advancing during Play, so the PiP frame id
                // must advance too (strictly increasing, never regressing).
                ulong secondGameFrame = firstGameFrame;
                await WaitForUiAsync(
                    () => TryReadGameViewReadout(main!, out secondGameFrame, out _)
                          && secondGameFrame > firstGameFrame,
                    TimeSpan.FromSeconds(10),
                    $"a Game View frame newer than {firstGameFrame}");
                Assert.IsTrue(
                    TryReadGameViewReadout(main!, out _, out var playMode));
                Assert.AreEqual("async", playMode, "Play must keep the async Game View path.");

                var sizeBefore = ReadName(main!, "ViewportSizeText");
                Assert.IsFalse(string.IsNullOrEmpty(sizeBefore),
                    "The viewport size readout is missing.");

                ShowWindow(mainWindow, GameViewResizeMaximize);
                await WaitForUiAsync(
                    () => ReadName(main!, "ViewportSizeText") != sizeBefore,
                    TimeSpan.FromSeconds(10),
                    "the viewport size readout to change after maximizing");

                ulong afterMaximize = secondGameFrame;
                await WaitForUiAsync(
                    () => TryReadGameViewReadout(main!, out afterMaximize, out _)
                          && afterMaximize > secondGameFrame,
                    TimeSpan.FromSeconds(10),
                    "a Game View frame after the resize");
                Assert.IsTrue(TryReadGameViewReadout(main!, out _, out var resizeMode));
                Assert.AreEqual(
                    "async", resizeMode,
                    "Resizing must keep the Game View on the async readback path.");

                ShowWindow(mainWindow, GameViewResizeRestore);
                await WaitForUiAsync(
                    () => ReadName(main!, "ViewportSizeText") == sizeBefore,
                    TimeSpan.FromSeconds(10),
                    "the viewport size readout to return after restoring");

                ulong afterRestore = afterMaximize;
                await WaitForUiAsync(
                    () => TryReadGameViewReadout(main!, out afterRestore, out _)
                          && afterRestore > afterMaximize,
                    TimeSpan.FromSeconds(10),
                    "a Game View frame after restoring the window");
                Assert.IsTrue(
                    TryReadGameViewReadout(main!, out var finalGameFrame, out var finalGameMode));
                Assert.AreEqual("async", finalGameMode);
                Assert.IsTrue(
                    finalGameFrame >= afterRestore,
                    $"The Game View frame id must never go backwards: "
                    + $"{finalGameFrame} < {afterRestore}.");

                // Stop so the process closes from a quiescent transport state.
                var stopButton = FindByAutomationId(main!, "nova.toolbar.stop");
                if (stopButton is not null && stopButton.Current.IsEnabled)
                    ((InvokePattern)stopButton.GetCurrentPattern(InvokePattern.Pattern)).Invoke();
                await WaitForUiAsync(
                    () => ReadStatusMessageText(main!) == "Stopped",
                    SaveTimeout,
                    "the shell to report Stopped. Status: " + ReadStatusMessageText(main!));
            }
            finally
            {
                // The launch lease kills the process tree and the job object.
            }
        }
        finally
        {
            TryDeleteDirectory(root);
        }
    }

    private static bool TryReadGameViewReadout(
        AutomationElement main, out ulong frameId, out string mode)
    {
        frameId = 0;
        mode = string.Empty;
        var readout = FindByAutomationId(main, "GameViewFrameIdText");
        if (readout is null)
            return false;
        var parts = readout.Current.Name.Split(
            ' ', StringSplitOptions.RemoveEmptyEntries);
        if (parts.Length != 3 || parts[0] != "view")
            return false;
        mode = parts[2];
        return ulong.TryParse(parts[1], out frameId);
    }

    private static bool HasGameViewBadge(AutomationElement main)
    {
        foreach (var element in main.FindAll(
                     TreeScope.Descendants,
                     new PropertyCondition(
                         AutomationElement.ControlTypeProperty, ControlType.Text))
                 .Cast<AutomationElement>())
        {
            try
            {
                if ((element.Current.Name ?? string.Empty) == "GAME")
                    return true;
            }
            catch (Exception ex) when (ex is ElementNotAvailableException or System.Runtime.InteropServices.COMException)
            {
            }
        }

        return false;
    }

    private static string ReadStatusMessageText(AutomationElement main)
    {
        var element = FindByAutomationId(main, "nova.status.message");
        if (element is null)
            return string.Empty;
        try
        {
            return element.Current.Name ?? string.Empty;
        }
        catch (Exception ex) when (ex is ElementNotAvailableException or System.Runtime.InteropServices.COMException)
        {
            return string.Empty;
        }
    }

    private static IReadOnlyList<string> ReadTexts(AutomationElement main)
    {
        var result = new List<string>();
        foreach (var element in main.FindAll(
                     TreeScope.Descendants,
                     new PropertyCondition(
                         AutomationElement.ControlTypeProperty, ControlType.Text))
                 .Cast<AutomationElement>())
        {
            try
            {
                result.Add(element.Current.Name ?? string.Empty);
            }
            catch (Exception ex) when (ex is ElementNotAvailableException or System.Runtime.InteropServices.COMException)
            {
            }
        }

        return result;
    }
}

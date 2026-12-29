using Avalonia.Controls;
using Avalonia.Threading;
using Nova.Editor.Services;
using Nova.Editor.Services.Plugins;
using Nova.Editor.Views;
using Nova.Editor.Views.ViewModels;

namespace Nova.Editor.App;

/// <summary>
/// Thin host window. It applies persisted window geometry and saves the measured
/// shell layout before closing; the shell itself owns the panel model.
/// </summary>
public sealed class MainWindow : Window
{
    private readonly EditorWorkspace _workspace;
    private readonly EditorShellViewModel _viewModel;
    private readonly EditorShellView _shell;
    private bool _closeConfirmed;
    private bool _closing;

    public MainWindow(EditorWorkspace workspace)
    {
        _workspace = workspace ?? throw new ArgumentNullException(nameof(workspace));
        Title = "Nova Editor — v0.2 Editor Foundation";
        MinWidth = 900;
        MinHeight = 620;
        Width = workspace.Layout.WindowWidth;
        Height = workspace.Layout.WindowHeight;
        WindowStartupLocation = WindowStartupLocation.CenterScreen;

        _viewModel = new EditorShellViewModel(workspace, ShowUnsavedSceneDialogAsync);
        _shell = new EditorShellView(_viewModel);
        _shell.PluginsRequested += OnPluginsRequested;
        _shell.AgentTraceRequested += OnAgentTraceRequested;
        Content = _shell;

        workspace.LayoutChanged += OnLayoutChanged;
        Closing += OnClosing;
    }

    private void OnLayoutChanged(object? sender, LayoutChangedEventArgs e)
    {
        void Apply()
        {
            if (double.IsFinite(e.Layout.WindowWidth) && e.Layout.WindowWidth > 0)
                Width = e.Layout.WindowWidth;
            if (double.IsFinite(e.Layout.WindowHeight) && e.Layout.WindowHeight > 0)
                Height = e.Layout.WindowHeight;
        }

        if (Dispatcher.UIThread.CheckAccess()) Apply();
        else Dispatcher.UIThread.Post(Apply);
    }

    private void OnPluginsRequested()
    {
        var assetRoot = _workspace.AssetRootPath;
        string pluginsRoot;
        if (!string.IsNullOrWhiteSpace(assetRoot))
        {
            try
            {
                var fullAssets = Path.GetFullPath(assetRoot)
                    .TrimEnd(Path.DirectorySeparatorChar,
                        Path.AltDirectorySeparatorChar);
                var projectRoot = Path.GetDirectoryName(fullAssets)
                    ?? Directory.GetCurrentDirectory();
                pluginsRoot = Path.Combine(projectRoot, "plugins");
            }
            catch (Exception ex) when (ex is ArgumentException
                                           or NotSupportedException
                                           or PathTooLongException)
            {
                pluginsRoot = Path.Combine(
                    Directory.GetCurrentDirectory(), "plugins");
            }
        }
        else
        {
            pluginsRoot = Path.Combine(
                Directory.GetCurrentDirectory(), "plugins");
        }
        var window = new PluginsWindow(pluginsRoot);
        _ = window.ShowDialog(this);
    }

    private void OnAgentTraceRequested()
    {
        var tracePath = DefaultAgentTracePath(_workspace.AssetRootPath);
        var window = new AgentTraceWindow(
            tracePath, () => _workspace.CoPilot.RollbackTrailingAgentCommands());
        _ = window.ShowDialog(this);
    }

    private static string DefaultAgentTracePath(string? assetRoot)
    {
        string projectRoot;
        if (!string.IsNullOrWhiteSpace(assetRoot))
        {
            try
            {
                var fullAssets = Path.GetFullPath(assetRoot)
                    .TrimEnd(Path.DirectorySeparatorChar,
                        Path.AltDirectorySeparatorChar);
                projectRoot = Path.GetDirectoryName(fullAssets)
                    ?? Directory.GetCurrentDirectory();
            }
            catch (Exception exception) when (exception is ArgumentException
                                                   or NotSupportedException
                                                   or PathTooLongException)
            {
                projectRoot = Directory.GetCurrentDirectory();
            }
        }
        else
        {
            projectRoot = Directory.GetCurrentDirectory();
        }
        return Path.Combine(projectRoot, "logs", "agent-trace.jsonl");
    }

    private async Task<UnsavedSceneDecision> ShowUnsavedSceneDialogAsync()
    {
        var dialog = new UnsavedSceneWindow();
        var decision = await dialog.ShowDialog<UnsavedSceneDecision?>(this);
        return decision ?? UnsavedSceneDecision.Cancel;
    }

    private void OnClosing(object? sender, WindowClosingEventArgs e)
    {
        if (_closeConfirmed)
            return;

        // The event only cancels and posts the workflow. Confirmation and saving
        // run after Avalonia has completely unwound the close request.
        e.Cancel = true;
        if (_closing)
            return;

        _closing = true;
        Dispatcher.UIThread.Post(() => _ = CompleteClosingAsync());
    }

    private async Task CompleteClosingAsync()
    {
        var canClose = false;
        try
        {
            if (!await _viewModel.ConfirmUnsavedSceneAsync())
                return;

            // Confirmation and the first asynchronous shutdown step must be
            // atomic from the authoring model's perspective. Otherwise an edit
            // made while the shell initializes would be silently discarded.
            _workspace.BeginShutdownAuthoring();
            canClose = true;
            await _shell.InitializeAsync();

            // The snapshot must be immutable and captured while hosts are still
            // alive. BeginShutdown only runs after the capture succeeds.
            var snapshot = _workspace.CaptureShutdownSnapshot(out var reason);
            try
            {
                _shell.DockWorkspace?.BeginShutdown();
            }
            catch (Exception ex)
            {
                _workspace.Log.Warning($"Dock shutdown failed: {ex.Message}");
            }

            if (snapshot is null)
            {
                if (!string.IsNullOrWhiteSpace(reason))
                    _workspace.Log.Warning($"Final layout not saved: {reason}");
            }
            else
            {
                await _workspace.SaveShutdownSnapshotAsync(snapshot);
            }
        }
        catch (Exception ex)
        {
            _workspace.Log.Warning($"Editor shutdown failed before the final save: {ex.Message}");
        }
        finally
        {
            _closing = false;
        }

        if (!canClose)
            return;

        _closeConfirmed = true;
        _shell.PluginsRequested -= OnPluginsRequested;
        _shell.AgentTraceRequested -= OnAgentTraceRequested;
        _workspace.LayoutChanged -= OnLayoutChanged;
        Closing -= OnClosing;
        Close();
    }
}

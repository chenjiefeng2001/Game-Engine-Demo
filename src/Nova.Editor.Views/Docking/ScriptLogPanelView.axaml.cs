using Avalonia.Controls;
using Avalonia.Interactivity;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Avalonia.Docking;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.Docking;

/// <summary>
/// Standalone dock panel over the Lua editor script output. It binds the
/// same <see cref="SceneViewportViewModel"/> the viewport shares, so entries
/// recorded by script runs appear here without a second log pipeline.
/// </summary>
public partial class ScriptLogPanelView : UserControl, IDockPanelView
{
    private SceneViewportViewModel? _viewModel;
    private bool _disposed;

    public ScriptLogPanelView() => InitializeComponent();

    public ScriptLogPanelView(EditorShellViewModel viewModel) : this()
    {
        if (viewModel is null)
            throw new System.ArgumentNullException(nameof(viewModel));

        ViewModel = viewModel;
        _viewModel = viewModel.Scene;
        DataContext = _viewModel;
    }

    public EditorShellViewModel? ViewModel { get; }

    public string Title => NovaStrings.Get("panel.scriptlog.title");

    Control IDockPanelView.Content => this;

    public void Dispose()
    {
        if (_disposed)
            return;

        _disposed = true;
        _viewModel = null;
        DataContext = null;
    }

    private void OnClearClick(object? sender, RoutedEventArgs e)
        => _viewModel?.ClearScriptLog();
}

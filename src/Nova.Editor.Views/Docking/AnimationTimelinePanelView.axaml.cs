using Avalonia.Controls;
using Avalonia.Interactivity;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Avalonia.Docking;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.Docking;

/// <summary>
/// Standalone dock panel for edit-mode animation: clip selection for
/// the primary selection plus scrub playhead and playback transport.
/// Binds the same <see cref="SceneViewportViewModel"/> the viewport
/// shares, so panel and View Options stay in sync through the host.
/// </summary>
public partial class AnimationTimelinePanelView : UserControl, IDockPanelView
{
    private SceneViewportViewModel? _viewModel;
    private bool _disposed;

    public AnimationTimelinePanelView() => InitializeComponent();

    public AnimationTimelinePanelView(EditorShellViewModel viewModel) : this()
    {
        if (viewModel is null)
            throw new System.ArgumentNullException(nameof(viewModel));

        ViewModel = viewModel;
        _viewModel = viewModel.Scene;
        DataContext = _viewModel;
    }

    public EditorShellViewModel? ViewModel { get; }

    public string Title => NovaStrings.Get("panel.animationtimeline.title");

    Control IDockPanelView.Content => this;

    public void Dispose()
    {
        if (_disposed)
            return;

        _disposed = true;
        _viewModel = null;
        DataContext = null;
    }

    private void OnRestartClick(object? sender, RoutedEventArgs e)
        => _viewModel?.RestartAnimationTransport();
}

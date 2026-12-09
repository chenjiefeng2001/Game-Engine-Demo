using Avalonia.Controls;
using Avalonia.Interactivity;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Avalonia.Docking;
using Nova.UI.Core.Layout;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.Docking;

/// <summary>
/// Standalone dock panel over the scene viewport's measurement session. It binds
/// the very same <see cref="SceneViewportViewModel"/> instance the viewport uses,
/// so toggling, readings and the annotation list stay in sync with the overlay.
/// </summary>
public partial class MeasurementsPanelView : UserControl, IDockPanelView
{
    private SceneViewportViewModel? _viewModel;
    private bool _disposed;

    public MeasurementsPanelView() => InitializeComponent();

    public MeasurementsPanelView(EditorShellViewModel viewModel) : this()
    {
        if (viewModel is null)
            throw new System.ArgumentNullException(nameof(viewModel));

        ViewModel = viewModel;
        _viewModel = viewModel.Scene;
        DataContext = _viewModel;
    }

    public EditorShellViewModel? ViewModel { get; }

    public string Title => NovaStrings.Get("panel.measurements.title");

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
        => _viewModel?.ClearMeasure();

    private void OnRemoveClick(object? sender, RoutedEventArgs e)
    {
        if (_viewModel is not null
            && sender is Button { DataContext: ViewportMeasureSegment segment })
        {
            _viewModel.RemoveMeasure(segment);
        }
    }
}

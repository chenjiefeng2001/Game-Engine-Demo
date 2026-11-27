using System.Collections.Specialized;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Nova.Editor.Services.Diagnostics;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Avalonia;
using Nova.UI.Avalonia.Docking;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.Docking;

public partial class ConsolePanelView : UserControl, IDockPanelView
{
    private bool _disposed;
    private double _detailHeight = 64d;

    public ConsolePanelView() => InitializeComponent();

    public ConsolePanelView(EditorShellViewModel viewModel) : this()
    {
        ViewModel = viewModel;
        DataContext = viewModel;

        NovaAutomation.SetName(ConsoleLogList, "panel.console.title");
        NovaAutomation.SetHelpText(ConsoleLogList, "panel.console.help");
        NovaAutomation.SetAutomationId(ConsoleLogList, "nova.console.log");
        NovaAutomation.SetAutomationId(ClearConsoleButton, "nova.console.clear");
        NovaAutomation.SetName(ClearConsoleButton, "console.clear");
        NovaAutomation.SetAutomationId(ConsoleSearchBox, "nova.console.search");
        NovaAutomation.SetName(ConsoleSearchBox, "console.search.watermark");
        NovaAutomation.SetAutomationId(InfoChipButton, "nova.console.info");
        NovaAutomation.SetName(InfoChipButton, "console.chip.info");
        NovaAutomation.SetAutomationId(WarningChipButton, "nova.console.warning");
        NovaAutomation.SetName(WarningChipButton, "console.chip.warning");
        NovaAutomation.SetAutomationId(ErrorChipButton, "nova.console.error");
        NovaAutomation.SetName(ErrorChipButton, "console.chip.error");
        NovaAutomation.SetAutomationId(ConsoleDetailText, "nova.console.detail");
        NovaAutomation.SetAutomationId(ConsoleDetailToggle, "nova.console.detail.toggle");
        NovaAutomation.SetName(ConsoleDetailToggle, "console.detail");
        NovaAutomation.SetLiveSetting(ConsoleLogList, AutomationLiveSetting.Polite);

        viewModel.Console.Visible.CollectionChanged += OnVisibleChanged;
    }

    public EditorShellViewModel? ViewModel { get; }

    public string Title => NovaStrings.Get("panel.console.title");

    Control IDockPanelView.Content => this;

    public void Dispose()
    {
        if (_disposed)
            return;

        _disposed = true;
        if (ViewModel is { } viewModel)
            viewModel.Console.Visible.CollectionChanged -= OnVisibleChanged;
        DataContext = null;
    }

    private void OnInfoChipClick(object? sender, RoutedEventArgs e)
        => ViewModel?.Console.ToggleLevel(EditorLogLevel.Info);

    private void OnWarningChipClick(object? sender, RoutedEventArgs e)
        => ViewModel?.Console.ToggleLevel(EditorLogLevel.Warning);

    private void OnErrorChipClick(object? sender, RoutedEventArgs e)
        => ViewModel?.Console.ToggleLevel(EditorLogLevel.Error);

    private void OnResumeClick(object? sender, RoutedEventArgs e)
        => ViewModel?.Console.Resume();

    private void OnDetailToggleClick(object? sender, RoutedEventArgs e)
    {
        if (ViewModel is { } viewModel)
            viewModel.Console.ShowDetail = !viewModel.Console.ShowDetail;
    }

    private void OnDetailDragStarted(object? sender, VectorEventArgs e)
        => _detailHeight = ConsoleDetailPane.Height;

    private void OnDetailDragDelta(object? sender, VectorEventArgs e)
    {
        _detailHeight = Math.Clamp(_detailHeight - e.Vector.Y, 28d, 220d);
        ConsoleDetailPane.Height = _detailHeight;
    }

    private void OnVisibleChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        if (e.Action != NotifyCollectionChangedAction.Add
            || ViewModel is not { } viewModel
            || viewModel.Console.IsPaused)
        {
            return;
        }

        // Follow new output unless an error paused the stream. Post keeps the
        // scroll after the new container has been realized by the virtualizer.
        if (viewModel.Console.Visible.Count > 0)
        {
            var last = viewModel.Console.Visible[^1];
            Dispatcher.UIThread.Post(() => ConsoleLogList.ScrollIntoView(last));
        }
    }
}

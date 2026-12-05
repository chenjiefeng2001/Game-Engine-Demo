using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.VisualTree;
using Nova.Editor.Views.ViewModels;

namespace Nova.Editor.Views.Docking;

/// <summary>
/// Keyboard-first command palette. All execution goes back through the shared
/// CommandPaletteViewModel so router gating and telemetry are preserved.
/// </summary>
public partial class CommandPaletteView : UserControl
{
    public CommandPaletteView()
    {
        InitializeComponent();
    }

    public CommandPaletteView(CommandPaletteViewModel viewModel) : this()
    {
        DataContext = viewModel;
    }

    private CommandPaletteViewModel? ViewModel => DataContext as CommandPaletteViewModel;

    protected override void OnDataContextChanged(EventArgs e)
    {
        if (ViewModel is not null)
            ViewModel.Opened -= OnPaletteOpened;
        base.OnDataContextChanged(e);
        if (ViewModel is not null)
            ViewModel.Opened += OnPaletteOpened;
    }

    private void OnPaletteOpened()
    {
        SearchBox.Focus();
        SearchBox.SelectAll();
    }

    private void OnSearchKeyDown(object? sender, KeyEventArgs e)
    {
        var viewModel = ViewModel;
        if (viewModel is null) return;

        switch (e.Key)
        {
            case Key.Escape:
                viewModel.Close();
                e.Handled = true;
                break;
            case Key.Enter:
                viewModel.ExecuteSelected();
                e.Handled = true;
                break;
            case Key.Down:
                viewModel.SelectNext();
                e.Handled = true;
                break;
            case Key.Up:
                viewModel.SelectPrevious();
                e.Handled = true;
                break;
        }
    }

    private void OnCommandDoubleTapped(object? sender, RoutedEventArgs e)
    {
        if (sender is ListBox list && list.SelectedItem is CommandPaletteEntry entry)
            ViewModel?.Execute(entry);
    }
}

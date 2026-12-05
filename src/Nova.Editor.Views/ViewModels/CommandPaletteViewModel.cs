using System.Collections.ObjectModel;
using Nova.UI;
using Nova.UI.Core.Commands;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.ViewModels;

/// <summary>One searchable command entry projected from ICommandRouter.Commands.</summary>
public sealed record CommandPaletteEntry(
    UiId Id, string Label, string? Gesture, bool IsEnabled)
{
    public string DisplayLabel => string.IsNullOrWhiteSpace(Gesture)
        ? Label
        : NovaStrings.Format("command.palette.entry", Label, Gesture);

    public string AutomationName => Label;
}

/// <summary>
/// Data source for the command palette. The router is the single authority:
/// entries are a filtered projection of its descriptors, and execution always
/// goes back through ICommandRouter.Execute so gating and telemetry stay shared.
/// </summary>
public sealed class CommandPaletteViewModel : ObservableObject
{
    private readonly ICommandRouter _router;
    private string _searchText = string.Empty;
    private CommandPaletteEntry? _selectedEntry;
    private bool _isOpen;

    public CommandPaletteViewModel(ICommandRouter router)
    {
        _router = router ?? throw new ArgumentNullException(nameof(router));
        OpenCommand = new RelayCommand(Open);
        CloseCommand = new RelayCommand(Close);
        ExecuteSelectedCommand = new RelayCommand(
            ExecuteSelected, () => SelectedEntry is { IsEnabled: true });
        SelectNextCommand = new RelayCommand(SelectNext);
        SelectPreviousCommand = new RelayCommand(SelectPrevious);
        Refresh();
    }

    public ObservableCollection<CommandPaletteEntry> Entries { get; } = new();

    /// <summary>Raised after the palette becomes visible so the view can focus search.</summary>
    public event Action? Opened;

    public string SearchText
    {
        get => _searchText;
        set
        {
            if (!Set(ref _searchText, value)) return;
            RefreshPreservingSelection();
        }
    }

    public CommandPaletteEntry? SelectedEntry
    {
        get => _selectedEntry;
        set
        {
            if (!Set(ref _selectedEntry, value)) return;
            ExecuteSelectedCommand.RaiseCanExecuteChanged();
        }
    }

    public bool IsOpen
    {
        get => _isOpen;
        private set => Set(ref _isOpen, value);
    }

    public bool HasEntries => Entries.Count > 0;

    public string Title => NovaStrings.Get("command.palette.title");
    public string Watermark => NovaStrings.Get("command.palette.watermark");
    public string EmptyText => NovaStrings.Get("command.palette.empty");
    public string HintText => NovaStrings.Get("command.palette.hint");

    public RelayCommand OpenCommand { get; }
    public RelayCommand CloseCommand { get; }
    public RelayCommand ExecuteSelectedCommand { get; }
    public RelayCommand SelectNextCommand { get; }
    public RelayCommand SelectPreviousCommand { get; }

    public void Open()
    {
        SearchText = string.Empty;
        Refresh();
        SelectedEntry = Entries.FirstOrDefault(entry => entry.IsEnabled);
        IsOpen = true;
        Opened?.Invoke();
    }

    public void RefreshPreservingSelection()
    {
        var selectedId = SelectedEntry?.Id;
        Refresh();
        if (selectedId is { } id)
        {
            var restored = Entries.FirstOrDefault(entry => entry.Id == id);
            if (restored is not null)
            {
                SelectedEntry = restored;
                return;
            }
        }
        SelectedEntry = Entries.FirstOrDefault(entry => entry.IsEnabled);
    }

    public void Close() => IsOpen = false;

    public void ExecuteSelected()
    {
        if (SelectedEntry is not { IsEnabled: true }) return;
        _router.Execute(SelectedEntry.Id);
        Close();
    }

    public void Execute(CommandPaletteEntry? entry)
    {
        if (entry is not { IsEnabled: true }) return;
        SelectedEntry = entry;
        ExecuteSelected();
    }

    public void SelectNext() => Move(1);

    public void SelectPrevious() => Move(-1);

    private void Move(int delta)
    {
        if (Entries.Count == 0) return;
        var index = SelectedEntry is null ? 0 : Entries.IndexOf(SelectedEntry);
        index = (index + delta + Entries.Count) % Entries.Count;
        SelectedEntry = Entries[index];
    }

    public void Refresh()
    {
        Entries.Clear();
        var query = SearchText.Trim();
        foreach (var descriptor in _router.Commands)
        {
            if (query.Length > 0
                && descriptor.Label.IndexOf(query, StringComparison.OrdinalIgnoreCase) < 0
                && (descriptor.Gesture?.IndexOf(query, StringComparison.OrdinalIgnoreCase) ?? -1) < 0)
            {
                continue;
            }

            Entries.Add(new CommandPaletteEntry(
                descriptor.Id,
                descriptor.Label,
                descriptor.Gesture,
                SafeCanExecute(descriptor)));
        }

        if (SelectedEntry is not null && !Entries.Contains(SelectedEntry))
            SelectedEntry = Entries.FirstOrDefault(entry => entry.IsEnabled);
        Raise(nameof(HasEntries));
        ExecuteSelectedCommand.RaiseCanExecuteChanged();
    }

    private static bool SafeCanExecute(CommandDescriptor descriptor)
    {
        try
        {
            return descriptor.CanExecute();
        }
        catch
        {
            // A descriptor that throws is unavailable, never fatal to the palette.
            return false;
        }
    }
}

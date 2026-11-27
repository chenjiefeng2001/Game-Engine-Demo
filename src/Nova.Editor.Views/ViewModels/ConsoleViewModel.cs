using System.Collections.ObjectModel;
using System.Collections.Specialized;
using Nova.Editor.Services.Diagnostics;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.ViewModels;

/// <summary>
/// Console projection: level filters, counted chips, search, consecutive-duplicate
/// collapse, error-pause and the selected-entry detail. The store is the shell's
/// bounded <see cref="ObservableCollection{T}"/>; increments are appended to the
/// filtered view instead of rebuilding it, so the virtualized list stays warm.
/// </summary>
public sealed class ConsoleViewModel : ObservableObject
{
    public const int MaximumEntries = 400;
    public const double MinimumZoom = 0.75;
    public const double MaximumZoom = 1.6;

    private readonly ObservableCollection<LogEntryViewModel> _source;

    private string _searchText = string.Empty;
    private bool _showInfo = true;
    private bool _showWarning = true;
    private bool _showError = true;
    private bool _collapseRepeats;
    private bool _errorPause = true;
    private bool _isPaused;
    private bool _showDetail;
    private LogEntryViewModel? _selectedEntry;

    public ConsoleViewModel(ObservableCollection<LogEntryViewModel> source)
    {
        _source = source ?? throw new ArgumentNullException(nameof(source));
        _source.CollectionChanged += OnSourceChanged;
        Rebuild();
    }

    public ObservableCollection<LogEntryViewModel> Visible { get; } = new();

    public string SearchText
    {
        get => _searchText;
        set
        {
            if (Set(ref _searchText, value))
                Rebuild();
        }
    }

    public bool ShowInfo
    {
        get => _showInfo;
        set
        {
            if (Set(ref _showInfo, value))
                Rebuild();
        }
    }

    public bool ShowWarning
    {
        get => _showWarning;
        set
        {
            if (Set(ref _showWarning, value))
                Rebuild();
        }
    }

    public bool ShowError
    {
        get => _showError;
        set
        {
            if (Set(ref _showError, value))
                Rebuild();
        }
    }

    /// <summary>When on, consecutive messages with the same text fold into (xN).</summary>
    public bool CollapseRepeats
    {
        get => _collapseRepeats;
        set
        {
            if (Set(ref _collapseRepeats, value))
                Rebuild();
        }
    }

    /// <summary>Pauses following new output as soon as an error arrives.</summary>
    public bool ErrorPause
    {
        get => _errorPause;
        set
        {
            if (Set(ref _errorPause, value) && !value)
                IsPaused = false;
        }
    }

    public bool IsPaused
    {
        get => _isPaused;
        private set => Set(ref _isPaused, value);
    }

    public LogEntryViewModel? SelectedEntry
    {
        get => _selectedEntry;
        set
        {
            if (!Set(ref _selectedEntry, value))
                return;
            if (value is not null)
                ShowDetail = true;
            Raise(nameof(HasSelection));
            Raise(nameof(DetailText));
        }
    }

    public bool HasSelection => _selectedEntry is not null;

    /// <summary>
    /// The detail strip is opened by selecting a row or by the toolbar toggle.
    /// The short default bottom strip keeps its rows for output until then.
    /// </summary>
    public bool ShowDetail
    {
        get => _showDetail;
        set => Set(ref _showDetail, value);
    }

    public string DetailText => _selectedEntry?.Detail
        ?? NovaStrings.Get("console.detail.empty");

    public int InfoCount => Count(EditorLogLevel.Info);
    public int WarningCount => Count(EditorLogLevel.Warning);
    public int ErrorCount => Count(EditorLogLevel.Error);

    public string InfoChip => NovaStrings.Format("console.chip.info", InfoCount);
    public string WarningChip => NovaStrings.Format("console.chip.warning", WarningCount);
    public string ErrorChip => NovaStrings.Format("console.chip.error", ErrorCount);

    public bool HasVisible => Visible.Count > 0;

    public void ToggleLevel(EditorLogLevel level)
    {
        switch (level)
        {
            case EditorLogLevel.Info:
                ShowInfo = !ShowInfo;
                break;
            case EditorLogLevel.Warning:
                ShowWarning = !ShowWarning;
                break;
            case EditorLogLevel.Error:
                ShowError = !ShowError;
                break;
        }
    }

    public void Resume()
    {
        if (!IsPaused)
            return;
        IsPaused = false;
    }

    private int Count(EditorLogLevel level) => _source.Count(entry => entry.Level == level);

    private bool Passes(LogEntryViewModel entry)
        => entry.Level switch
        {
            EditorLogLevel.Info => ShowInfo,
            EditorLogLevel.Warning => ShowWarning,
            EditorLogLevel.Error => ShowError,
            _ => true,
        }
        && (string.IsNullOrWhiteSpace(SearchText)
            || entry.Message.Contains(SearchText, StringComparison.OrdinalIgnoreCase));

    private void OnSourceChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        switch (e.Action)
        {
            case NotifyCollectionChangedAction.Add when e.NewItems is not null:
                foreach (LogEntryViewModel entry in e.NewItems)
                    Append(entry);
                break;
            case NotifyCollectionChangedAction.Remove when e.OldItems is not null:
                foreach (LogEntryViewModel entry in e.OldItems)
                    Visible.Remove(entry);
                RaiseCounts();
                break;
            default:
                Rebuild();
                break;
        }
    }

    private void Append(LogEntryViewModel entry)
    {
        if (entry.Level == EditorLogLevel.Error && ErrorPause)
            IsPaused = true;

        if (Passes(entry))
        {
            if (CollapseRepeats
                && Visible.Count > 0
                && Visible[^1].Level == entry.Level
                && string.Equals(Visible[^1].Message, entry.Message, StringComparison.Ordinal))
            {
                Visible[^1].IncrementRepeat();
            }
            else
            {
                Visible.Add(entry);
                while (Visible.Count > MaximumEntries)
                    Visible.RemoveAt(0);
            }
        }

        RaiseCounts();
        Raise(nameof(HasVisible));
    }

    private void Rebuild()
    {
        foreach (var entry in _source)
            entry.ResetRepeat();

        Visible.Clear();
        foreach (var entry in _source)
        {
            if (!Passes(entry))
                continue;

            if (CollapseRepeats
                && Visible.Count > 0
                && Visible[^1].Level == entry.Level
                && string.Equals(Visible[^1].Message, entry.Message, StringComparison.Ordinal))
            {
                Visible[^1].IncrementRepeat();
                continue;
            }

            Visible.Add(entry);
        }

        while (Visible.Count > MaximumEntries)
            Visible.RemoveAt(0);

        RaiseCounts();
        Raise(nameof(HasVisible));
    }

    private void RaiseCounts()
    {
        Raise(nameof(InfoCount));
        Raise(nameof(WarningCount));
        Raise(nameof(ErrorCount));
        Raise(nameof(InfoChip));
        Raise(nameof(WarningChip));
        Raise(nameof(ErrorChip));
    }
}

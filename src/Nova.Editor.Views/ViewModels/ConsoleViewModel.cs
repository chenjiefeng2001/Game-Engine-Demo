using System.Collections.ObjectModel;
using System.Collections.Specialized;
using System.Globalization;
using System.Text;
using System.Text.RegularExpressions;
using Nova.Editor.Services.Diagnostics;
using Nova.UI.Core.Layout;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.ViewModels;

/// <summary>Checkbox row for the multi-category filter flyout.</summary>
public sealed class CategoryFilterOption : ObservableObject
{
    private readonly Action<CategoryFilterOption> _changed;
    private bool _isSelected;

    internal CategoryFilterOption(string name, Action<CategoryFilterOption> changed)
    {
        Name = name;
        _changed = changed;
    }

    public string Name { get; }

    public bool IsSelected
    {
        get => _isSelected;
        set
        {
            if (Set(ref _isSelected, value))
                _changed(this);
        }
    }

    internal void SetSelectedSilently(bool value) => Set(ref _isSelected, value);
}

/// <summary>One entry in the Console source selector (local engine or a player).</summary>
public sealed class LogSourceOption : ObservableObject
{
    private string _displayName;
    private string _stateText;
    private ulong _cursor;
    private ulong _newestSequence;

    public LogSourceOption(IEngineLogSource source, string displayName)
    {
        Source = source ?? throw new ArgumentNullException(nameof(source));
        _displayName = displayName;
        _stateText = DescribeState();
    }

    public IEngineLogSource Source { get; }
    public string Id => Source.Id;
    public EngineLogSourceKind Kind => Source.Kind;
    public bool IsRemote => Kind != EngineLogSourceKind.Local;

    public string DisplayName
    {
        get => _displayName;
        internal set => Set(ref _displayName, value);
    }

    public string StateText
    {
        get => _stateText;
        internal set => Set(ref _stateText, value);
    }

    /// <summary>Cursor retained while the user switches between sessions.</summary>
    public ulong Cursor
    {
        get => _cursor;
        set => Set(ref _cursor, value);
    }

    public ulong NewestSequence
    {
        get => _newestSequence;
        set => Set(ref _newestSequence, value);
    }

    public string Endpoint => Source is RemoteEngineLogSource remote
        ? remote.Endpoint.ToString()
        : string.Empty;

    public void UpdateFromSource()
    {
        if (IsRemote && !string.IsNullOrWhiteSpace(Source.DisplayName))
            DisplayName = Source.DisplayName;
        StateText = DescribeState();
    }

    private string DescribeState() => (Kind, Source.State) switch
    {
        (EngineLogSourceKind.Local, EngineLogSourceState.Connected)
            => NovaStrings.Get("console.source.local.ready"),
        (EngineLogSourceKind.Local, _)
            => NovaStrings.Get("console.source.local.unavailable"),
        (_, EngineLogSourceState.Connecting)
            => NovaStrings.Get("console.source.connecting"),
        (_, EngineLogSourceState.Connected)
            => NovaStrings.Get("console.source.connected"),
        (_, EngineLogSourceState.Faulted)
            => NovaStrings.Format(
                "console.source.faulted",
                Source.LastError ?? NovaStrings.Get("console.source.unknown-error")),
        _ => NovaStrings.Get("console.source.disconnected"),
    };
}

/// <summary>
/// Console projection: level filters, counted chips, search, consecutive-duplicate
/// collapse, error-pause and the selected-entry detail. The store is the shell's
/// bounded <see cref="ObservableCollection{T}"/>; increments are appended to the
/// filtered view as one batch instead of rebuilding it, so the virtualized list
/// stays warm and a native poll never costs hundreds of notifications.
/// </summary>
public sealed class ConsoleViewModel : ObservableObject
{
    /// <summary>View cap, not a store cap: the bounded source keeps more history.</summary>
    public const int MaximumEntries = 2000;

    /// <summary>Shell-side store cap; the service queue keeps its own deeper ring.</summary>
    public const int StoreMaximumEntries = 4000;

    private readonly ObservableCollection<LogEntryViewModel> _source;
    private readonly HashSet<string> _knownCategories = new(StringComparer.OrdinalIgnoreCase);
    private readonly HashSet<string> _selectedCategories = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, int> _categoryCounts = new(StringComparer.OrdinalIgnoreCase);
    private readonly string _allCategories;
    private readonly int _maximumEntries;

    private string _searchText = string.Empty;
    private string _searchDraft = string.Empty;
    private string _excludeText = string.Empty;
    private string _excludeDraft = string.Empty;
    private bool _useRegex;
    private string _contextText = string.Empty;
    private bool _showInfo = true;
    private bool _showWarning = true;
    private bool _showError = true;
    private bool _showVerbose = true;
    private bool _collapseRepeats;
    private bool _errorPause = true;
    private bool _clearOnPlay;
    private bool _pausedByError;
    private bool _pausedByUser;
    private bool _userScrolledAway;
    private bool _showDetail;
    private LogEntryViewModel? _selectedEntry;
    private readonly ObservableCollection<LogEntryViewModel> _selectedEntries = new();
    private int _hiddenByFilterCount;
    private double _detailHeight = 64d;
    private double _scrollOffset;
    private double _timeColumnWidth = ConsoleColumnMetrics.DefaultTimeWidth;
    private double _categoryColumnWidth = ConsoleColumnMetrics.DefaultCategoryWidth;
    private string _remoteLogEndpoint = "tcp://127.0.0.1:45123";
    private string _remoteLogStatus = string.Empty;
    private LogSourceOption? _selectedLogSource;
    private readonly ObservableCollection<LogSourceOption> _logSources = new();
    private int _infoCount;
    private int _warningCount;
    private int _errorCount;
    private int _filterBatchDepth;
    private bool _rebuildPending;
    private bool _refreshingCategories;

    public ConsoleViewModel(ObservableCollection<LogEntryViewModel> source)
        : this(source, MaximumEntries)
    {
    }

    /// <summary>
    /// <paramref name="maximumEntries"/> caps only the filtered view; the bounded
    /// store stays authoritative for the chips and the category list.
    /// </summary>
    public ConsoleViewModel(
        ObservableCollection<LogEntryViewModel> source,
        int maximumEntries)
    {
        if (maximumEntries <= 0)
            throw new ArgumentOutOfRangeException(nameof(maximumEntries));

        _source = source ?? throw new ArgumentNullException(nameof(source));
        _maximumEntries = maximumEntries;
        _allCategories = NovaStrings.Get("console.category.all");
        Categories.Add(_allCategories);
        _source.CollectionChanged += OnSourceChanged;

        ShowAllCategoriesCommand = new RelayCommand(() =>
        {
            if (_selectedCategories.Count == 0)
                return;
            _selectedCategories.Clear();
            SyncCategorySelection();
            RequestRebuild();
        });

        ConnectRemoteLogSourceCommand = new RelayCommand(
            () => RemoteLogSourceConnectRequested?.Invoke(RemoteLogEndpoint.Trim()),
            () => !string.IsNullOrWhiteSpace(RemoteLogEndpoint));
        DisconnectRemoteLogSourceCommand = new RelayCommand(
            () => RemoteLogSourceDisconnectRequested?.Invoke(),
            () => _selectedLogSource?.IsRemote == true);

        OpenSourceCommand = new RelayCommand(
            () =>
            {
                if (_selectedEntry?.CanOpenSource == true)
                    OpenSourceRequested?.Invoke(_selectedEntry.Source);
            },
            () => _selectedEntry?.CanOpenSource == true);

        CopySelectedCommand = new RelayCommand(
            () => EmitCopy(BuildSelectedText()),
            () => HasSelection);
        CopyVisibleCommand = new RelayCommand(
            () => EmitCopy(BuildVisibleText()),
            () => Visible.Count > 0);
        ClearSearchCommand = new RelayCommand(
            () =>
            {
                // The debounced draft and the applied filter must clear together.
                SearchDraft = string.Empty;
                SearchText = string.Empty;
                ExcludeDraft = string.Empty;
                ExcludeText = string.Empty;
            },
            () => !string.IsNullOrWhiteSpace(SearchDraft)
                  || !string.IsNullOrWhiteSpace(SearchText)
                  || !string.IsNullOrWhiteSpace(ExcludeDraft)
                  || !string.IsNullOrWhiteSpace(ExcludeText));
        ClearFiltersCommand = new RelayCommand(() =>
        {
            // One projection pass for the whole reset: each setter would
            // otherwise re-filter the 4000-line store on its own.
            _filterBatchDepth++;
            _rebuildPending = false;
            try
            {
                ShowInfo = true;
                ShowWarning = true;
                ShowError = true;
                ShowVerbose = true;
                SelectedCategory = _allCategories;
                SearchDraft = string.Empty;
                SearchText = string.Empty;
                ExcludeDraft = string.Empty;
                ExcludeText = string.Empty;
                ContextText = string.Empty;
                UseRegex = false;
            }
            finally
            {
                _filterBatchDepth--;
                if (_filterBatchDepth == 0 && _rebuildPending)
                    Rebuild();
            }
        });
        JumpToLatestCommand = new RelayCommand(Resume, () => IsPaused);

        Rebuild();
    }

    public RangeObservableCollection<LogEntryViewModel> Visible { get; } = new();

    /// <summary>Raised with text that the view copies to the clipboard.</summary>
    public event Action<string>? CopyTextRequested;

    public RelayCommand CopySelectedCommand { get; }
    public RelayCommand CopyVisibleCommand { get; }
    public RelayCommand ClearSearchCommand { get; }
    public RelayCommand ClearFiltersCommand { get; }
    public RelayCommand JumpToLatestCommand { get; }
    public RelayCommand ShowAllCategoriesCommand { get; }
    public RelayCommand OpenSourceCommand { get; }
    public RelayCommand ConnectRemoteLogSourceCommand { get; }
    public RelayCommand DisconnectRemoteLogSourceCommand { get; }

    public ObservableCollection<LogSourceOption> LogSources => _logSources;

    public LogSourceOption? SelectedLogSource
    {
        get => _selectedLogSource;
        set
        {
            if (!Set(ref _selectedLogSource, value))
                return;
            Raise(nameof(LogSourceSummary));
            Raise(nameof(LogSourceStateText));
            Raise(nameof(IsRemoteLogSourceSelected));
            DisconnectRemoteLogSourceCommand.RaiseCanExecuteChanged();
            LogSourceSelectionChanged?.Invoke(this, EventArgs.Empty);
        }
    }

    public string LogSourceSummary => SelectedLogSource?.DisplayName
        ?? NovaStrings.Get("console.source.none");

    public string LogSourceStateText => SelectedLogSource?.StateText ?? string.Empty;

    public bool IsRemoteLogSourceSelected => SelectedLogSource?.IsRemote == true;

    /// <summary>Raised when the source button's selection changes.</summary>
    public event EventHandler? LogSourceSelectionChanged;

    /// <summary>Raised with the endpoint draft when the player tail is requested.</summary>
    public event Action<string>? RemoteLogSourceConnectRequested;

    /// <summary>Raised when the selected player session should be closed.</summary>
    public event Action? RemoteLogSourceDisconnectRequested;

    /// <summary>Raised with the selected row's raw file:line source string.</summary>
    public event Action<string>? OpenSourceRequested;

    public void AddLogSource(LogSourceOption option)
    {
        ArgumentNullException.ThrowIfNull(option);
        if (_logSources.Any(existing => existing.Id == option.Id))
            return;

        _logSources.Add(option);
        if (_selectedLogSource is null)
            SelectedLogSource = option;
    }

    public void RemoveLogSource(LogSourceOption option)
    {
        ArgumentNullException.ThrowIfNull(option);
        var wasSelected = ReferenceEquals(_selectedLogSource, option);
        if (!_logSources.Remove(option))
            return;

        if (wasSelected)
            SelectedLogSource = _logSources.FirstOrDefault();
    }

    public void NotifyLogSourceStateChanged()
    {
        Raise(nameof(LogSourceSummary));
        Raise(nameof(LogSourceStateText));
        Raise(nameof(IsRemoteLogSourceSelected));
    }

    public string SearchText
    {
        get => _searchText;
        set
        {
            if (Set(ref _searchText, value))
            {
                // Direct callers (tests, commands) keep the draft in sync;
                // the view's debounce normally writes this property last.
                if (!string.Equals(_searchDraft, value, StringComparison.Ordinal))
                    SearchDraft = value;
                ClearSearchCommand.RaiseCanExecuteChanged();
                Raise(nameof(HasSearch));
                RequestRebuild();
            }
        }
    }

    /// <summary>
    /// Text currently in the search box. The view debounces this into
    /// <see cref="SearchText"/> so a 4000-line store is not re-filtered on every
    /// keystroke.
    /// </summary>
    public string SearchDraft
    {
        get => _searchDraft;
        set
        {
            if (!Set(ref _searchDraft, value))
                return;
            ClearSearchCommand.RaiseCanExecuteChanged();
            Raise(nameof(HasSearch));
        }
    }

    public string ExcludeText
    {
        get => _excludeText;
        set
        {
            if (Set(ref _excludeText, value))
            {
                if (!string.Equals(_excludeDraft, value, StringComparison.Ordinal))
                    ExcludeDraft = value;
                ClearSearchCommand.RaiseCanExecuteChanged();
                Raise(nameof(HasSearch));
                RequestRebuild();
            }
        }
    }

    public string ExcludeDraft
    {
        get => _excludeDraft;
        set
        {
            if (!Set(ref _excludeDraft, value))
                return;
            ClearSearchCommand.RaiseCanExecuteChanged();
            Raise(nameof(HasSearch));
        }
    }

    /// <summary>Treats include/exclude text as .NET regular expressions.</summary>
    public bool UseRegex
    {
        get => _useRegex;
        set
        {
            if (!Set(ref _useRegex, value))
                return;
            RequestRebuild();
        }
    }

    /// <summary>Filters by object/context id or source/category label.</summary>
    public string ContextText
    {
        get => _contextText;
        set
        {
            if (!Set(ref _contextText, value))
                return;
            Raise(nameof(HasSearch));
            RequestRebuild();
        }
    }

    public bool ShowInfo
    {
        get => _showInfo;
        set
        {
            if (Set(ref _showInfo, value))
                RequestRebuild();
        }
    }

    public bool ShowWarning
    {
        get => _showWarning;
        set
        {
            if (Set(ref _showWarning, value))
                RequestRebuild();
        }
    }

    public bool ShowError
    {
        get => _showError;
        set
        {
            if (Set(ref _showError, value))
                RequestRebuild();
        }
    }

    /// <summary>Hides native Trace/Debug rows that map to Info for the chips.</summary>
    public bool ShowVerbose
    {
        get => _showVerbose;
        set
        {
            if (Set(ref _showVerbose, value))
                RequestRebuild();
        }
    }

    /// <summary>When on, consecutive messages with the same text fold into (xN).</summary>
    public bool CollapseRepeats
    {
        get => _collapseRepeats;
        set
        {
            if (Set(ref _collapseRepeats, value))
                RequestRebuild();
        }
    }

    /// <summary>Pauses following new output as soon as an error arrives.</summary>
    public bool ErrorPause
    {
        get => _errorPause;
        set
        {
            if (Set(ref _errorPause, value) && !value)
                IsPausedByError = false;
        }
    }

    /// <summary>Clears the console when the runtime transitions to Play.</summary>
    public bool ClearOnPlay
    {
        get => _clearOnPlay;
        set => Set(ref _clearOnPlay, value);
    }

    /// <summary>Error-driven pause; independent of a manual scroll-away.</summary>
    public bool IsPausedByError
    {
        get => _pausedByError;
        private set
        {
            if (Set(ref _pausedByError, value))
                RaisePauseState();
        }
    }

    /// <summary>Explicit user pause; independent of the error and scroll pauses.</summary>
    public bool IsPausedByUser
    {
        get => _pausedByUser;
        set
        {
            if (Set(ref _pausedByUser, value))
                RaisePauseState();
        }
    }

    /// <summary>
    /// Two-way binding for the toolbar Auto-scroll toggle. It cannot represent
    /// three independent pause reasons, so turning it on resumes all of them;
    /// turning it off records the explicit user pause.
    /// </summary>
    public bool IsAutoScrollEnabled
    {
        get => !IsPaused;
        set
        {
            if (value)
                Resume();
            else
                IsPausedByUser = true;
        }
    }

    /// <summary>
    /// Set by the panel view while the user reads history above the tail. It is
    /// public so the scroll-observer and tests can drive it without a platform.
    /// </summary>
    public bool IsUserScrolledAway
    {
        get => _userScrolledAway;
        set
        {
            if (Set(ref _userScrolledAway, value))
                RaisePauseState();
        }
    }

    /// <summary>True whenever new output must not drag the viewport to the tail.</summary>
    public bool IsPaused => _pausedByError || _pausedByUser || _userScrolledAway;

    /// <summary>All categories plus the localized "All" sentinel at index 0.</summary>
    public ObservableCollection<string> Categories { get; } = new();

    /// <summary>Checkbox options for the multi-category flyout (no sentinel).</summary>
    public ObservableCollection<CategoryFilterOption> CategoryFilters { get; } = new();

    /// <summary>Compatibility view of the selection: All, one name, or All when multi.</summary>
    public string SelectedCategory
    {
        get => _selectedCategories.Count == 1
            ? _selectedCategories.First()
            : _allCategories;
        set
        {
            var normalized = string.IsNullOrWhiteSpace(value) ? _allCategories : value;
            if (string.Equals(normalized, _allCategories, StringComparison.Ordinal))
            {
                if (_selectedCategories.Count == 0)
                    return;
                _selectedCategories.Clear();
            }
            else
            {
                if (_selectedCategories.Count == 1
                    && _selectedCategories.Contains(normalized))
                {
                    return;
                }
                _selectedCategories.Clear();
                _selectedCategories.Add(normalized);
            }

            SyncCategorySelection();
            Raise(nameof(SelectedCategory));
            RequestRebuild();
        }
    }

    public int SelectedCategoryCount => _selectedCategories.Count;

    public string CategorySummary => _selectedCategories.Count switch
    {
        0 => _allCategories,
        1 => _selectedCategories.First(),
        _ => NovaStrings.Format("console.category.multiple", _selectedCategories.Count),
    };

    private void OnCategoryOptionChanged(CategoryFilterOption option)
    {
        if (_refreshingCategories)
            return;
        if (option.IsSelected)
            _selectedCategories.Add(option.Name);
        else
            _selectedCategories.Remove(option.Name);

        Raise(nameof(SelectedCategory));
        Raise(nameof(CategorySummary));
        Raise(nameof(SelectedCategoryCount));
        RequestRebuild();
    }

    private void SyncCategorySelection()
    {
        foreach (var option in CategoryFilters)
            option.SetSelectedSilently(_selectedCategories.Contains(option.Name));
        Raise(nameof(SelectedCategory));
        Raise(nameof(CategorySummary));
        Raise(nameof(SelectedCategoryCount));
    }

    private void RefreshCategoryFilters()
    {
        _refreshingCategories = true;
        try
        {
            CategoryFilters.Clear();
            foreach (var category in Categories.Skip(1))
                CategoryFilters.Add(new CategoryFilterOption(category, OnCategoryOptionChanged));
            foreach (var option in CategoryFilters)
                option.SetSelectedSilently(_selectedCategories.Contains(option.Name));
        }
        finally
        {
            _refreshingCategories = false;
        }
    }

    public LogEntryViewModel? SelectedEntry
    {
        get => _selectedEntry;
        set
        {
            if (!Set(ref _selectedEntry, value))
                return;
            if (value is null)
                _selectedEntries.Clear();
            else if (!_selectedEntries.Contains(value))
            {
                _selectedEntries.Clear();
                _selectedEntries.Add(value);
            }
            RaiseSelectionState();
        }
    }

    /// <summary>All rows selected by the multi-select ListBox.</summary>
    public ObservableCollection<LogEntryViewModel> SelectedEntries => _selectedEntries;

    public bool HasSelection => _selectedEntry is not null || _selectedEntries.Count > 0;

    public void SetSelectedEntries(
        IEnumerable<LogEntryViewModel> entries,
        LogEntryViewModel? primary = null)
    {
        var selected = entries
            .Where(Visible.Contains)
            .Distinct()
            .ToArray();
        _selectedEntries.Clear();
        foreach (var entry in selected)
            _selectedEntries.Add(entry);

        var effectivePrimary = primary is not null && selected.Contains(primary)
            ? primary
            : selected.Length > 0 ? selected[^1] : null;
        Set(ref _selectedEntry, effectivePrimary);
        RaiseSelectionState();
    }

    private LogEntryViewModel[] SnapshotSelection()
        => _selectedEntries.Count > 0
            ? _selectedEntries.ToArray()
            : _selectedEntry is null ? Array.Empty<LogEntryViewModel>() : [_selectedEntry];

    private void RaiseSelectionState()
    {
        Raise(nameof(HasSelection));
        Raise(nameof(SelectedEntry));
        Raise(nameof(DetailText));
        Raise(nameof(DetailBody));
        Raise(nameof(DetailHeader));
        Raise(nameof(SelectedSource));
        Raise(nameof(CanOpenSource));
        CopySelectedCommand.RaiseCanExecuteChanged();
        OpenSourceCommand.RaiseCanExecuteChanged();
    }

    public string SelectedSource => _selectedEntry?.Source ?? string.Empty;

    public bool CanOpenSource => _selectedEntry?.CanOpenSource == true;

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

    /// <summary>Selectable body under the meta row; the header lives above it.</summary>
    public string DetailBody => _selectedEntry?.DetailBody
        ?? NovaStrings.Get("console.detail.empty");

    /// <summary>Structured header above the selectable detail body.</summary>
    public string DetailHeader => _selectedEntry is null
        ? NovaStrings.Get("console.detail.empty")
        : NovaStrings.Format(
            "console.detail.meta",
            _selectedEntry.Timestamp.ToString(
                "yyyy-MM-dd HH:mm:ss.fff", CultureInfo.InvariantCulture),
            _selectedEntry.Level.ToString().ToUpperInvariant(),
            _selectedEntry.CategoryKey
            + (string.IsNullOrWhiteSpace(_selectedEntry.Source)
                ? string.Empty
                : "/" + _selectedEntry.Source))
          + (string.IsNullOrWhiteSpace(_selectedEntry.FrameLabel)
              ? string.Empty
              : "  " + _selectedEntry.FrameLabel)
          + (string.IsNullOrWhiteSpace(_selectedEntry.ThreadLabel)
              ? string.Empty
              : "  " + _selectedEntry.ThreadLabel)
          + (string.IsNullOrWhiteSpace(_selectedEntry.ContextLabel)
              ? string.Empty
              : "  " + _selectedEntry.ContextLabel)
          + (_selectedEntry.HasTruncation
              ? "  " + NovaStrings.Get("console.truncated")
              : string.Empty);

    public int InfoCount => _infoCount;
    public int WarningCount => _warningCount;
    public int ErrorCount => _errorCount;

    public string InfoChip => NovaStrings.Format("console.chip.info", InfoCount);
    public string WarningChip => NovaStrings.Format("console.chip.warning", WarningCount);
    public string ErrorChip => NovaStrings.Format("console.chip.error", ErrorCount);

    /// <summary>Rows in the bounded store that the current filter hides.</summary>
    public int HiddenByFilterCount
    {
        get => _hiddenByFilterCount;
        private set
        {
            if (Set(ref _hiddenByFilterCount, value))
            {
                Raise(nameof(HasHiddenEntries));
                Raise(nameof(HiddenSummaryText));
                Raise(nameof(HasStatusStrip));
            }
        }
    }

    public bool HasHiddenEntries => _hiddenByFilterCount > 0;

    public string HiddenSummaryText => NovaStrings.Format(
        "console.hidden", _hiddenByFilterCount);

    public bool HasVisible => Visible.Count > 0;

    /// <summary>True once the search or exclude box holds a non-blank query.</summary>
    public bool HasSearch => !string.IsNullOrWhiteSpace(_searchDraft)
                             || !string.IsNullOrWhiteSpace(_excludeDraft);

    /// <summary>True when the narrow status strip (hidden rows / pause) shows.</summary>
    public bool HasStatusStrip => _hiddenByFilterCount > 0 || IsPaused;

    public string PauseReasonText => _pausedByError
        ? NovaStrings.Get("console.paused.reason.error")
        : _pausedByUser
            ? NovaStrings.Get("console.paused.reason.user")
            : NovaStrings.Get("console.paused.reason.scroll");

    /// <summary>
    /// Empty-state copy distinguishes "nothing was ever logged" from "the
    /// current search/category/level filter rejects every row".
    /// </summary>
    public string EmptyText => HasNarrowedFilters
        ? NovaStrings.Get("console.empty.filter")
        : NovaStrings.Get("console.empty");

    private bool HasNarrowedFilters
        => HasSearch
           || !string.IsNullOrWhiteSpace(_contextText)
           || !ShowInfo
           || !ShowWarning
           || !ShowError
           || !ShowVerbose
           || _selectedCategories.Count > 0;

    /// <summary>Detail pane height survives panel hide/show and float redock.</summary>
    public double DetailHeight
    {
        get => _detailHeight;
        set
        {
            if (!double.IsFinite(value))
                return;
            Set(ref _detailHeight, Math.Clamp(value, 28d, 220d));
        }
    }

    /// <summary>Last scroll offset; persisted for the next session.</summary>
    public double ScrollOffset
    {
        get => _scrollOffset;
        set
        {
            if (!double.IsFinite(value))
                return;
            Set(ref _scrollOffset, Math.Max(0d, value));
        }
    }

    /// <summary>
    /// Time column width in DIP. The header thumb and every virtualized row bind
    /// to this same value, so resizing is a single model mutation.
    /// </summary>
    public double TimeColumnWidth
    {
        get => _timeColumnWidth;
        set => Set(ref _timeColumnWidth, ConsoleColumnMetrics.ClampTimeWidth(value));
    }

    /// <summary>Category column width in DIP; minimum/maximum live in the layout model.</summary>
    public double CategoryColumnWidth
    {
        get => _categoryColumnWidth;
        set => Set(ref _categoryColumnWidth, ConsoleColumnMetrics.ClampCategoryWidth(value));
    }

    /// <summary>Last player/remote log endpoint, persisted with the console state.</summary>
    public string RemoteLogEndpoint
    {
        get => _remoteLogEndpoint;
        set
        {
            if (!Set(ref _remoteLogEndpoint, value ?? string.Empty))
                return;
            ConnectRemoteLogSourceCommand.RaiseCanExecuteChanged();
        }
    }

    /// <summary>Last connection/protocol message for the source flyout.</summary>
    public string RemoteLogStatus
    {
        get => _remoteLogStatus;
        private set
        {
            if (Set(ref _remoteLogStatus, value))
                Raise(nameof(HasRemoteLogStatus));
        }
    }

    public bool HasRemoteLogStatus => _remoteLogStatus.Length > 0;

    public void SetRemoteLogStatus(string value)
        => RemoteLogStatus = value ?? string.Empty;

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

    /// <summary>Snapshots the persisted Console state for the workspace layout.</summary>
    public ConsoleState CaptureState() => new()
    {
        ShowInfo = ShowInfo,
        ShowWarning = ShowWarning,
        ShowError = ShowError,
        ShowVerbose = ShowVerbose,
        CollapseRepeats = CollapseRepeats,
        ErrorPause = ErrorPause,
        ClearOnPlay = ClearOnPlay,
        UseRegex = UseRegex,
        ShowDetail = ShowDetail,
        SearchText = SearchText,
        ExcludeText = ExcludeText,
        ContextText = ContextText,
        DetailHeight = DetailHeight,
        ScrollOffset = ScrollOffset,
        TimeColumnWidth = TimeColumnWidth,
        CategoryColumnWidth = CategoryColumnWidth,
        RemoteLogEndpoint = RemoteLogEndpoint,
        SelectedCategories = _selectedCategories.ToArray(),
    };

    /// <summary>Restores state read from the workspace layout before the panel is shown.</summary>
    public void ApplyState(ConsoleState state)
    {
        ArgumentNullException.ThrowIfNull(state);

        _showInfo = state.ShowInfo;
        _showWarning = state.ShowWarning;
        _showError = state.ShowError;
        _showVerbose = state.ShowVerbose;
        _collapseRepeats = state.CollapseRepeats;
        _errorPause = state.ErrorPause;
        _clearOnPlay = state.ClearOnPlay;
        _useRegex = state.UseRegex;
        _showDetail = state.ShowDetail;
        _searchText = state.SearchText ?? string.Empty;
        _searchDraft = _searchText;
        _excludeText = state.ExcludeText ?? string.Empty;
        _excludeDraft = _excludeText;
        _contextText = state.ContextText ?? string.Empty;
        _detailHeight = Math.Clamp(state.DetailHeight, 28d, 220d);
        _scrollOffset = Math.Max(0d, state.ScrollOffset);
        _timeColumnWidth = ConsoleColumnMetrics.ClampTimeWidth(state.TimeColumnWidth);
        _categoryColumnWidth = ConsoleColumnMetrics.ClampCategoryWidth(state.CategoryColumnWidth);
        _remoteLogEndpoint = string.IsNullOrWhiteSpace(state.RemoteLogEndpoint)
            ? "tcp://127.0.0.1:45123"
            : state.RemoteLogEndpoint;

        _selectedCategories.Clear();
        foreach (var category in state.SelectedCategories ?? Array.Empty<string>())
        {
            if (!string.IsNullOrWhiteSpace(category))
                _selectedCategories.Add(category.Trim());
        }

        Rebuild();

        Raise(nameof(ShowInfo));
        Raise(nameof(ShowWarning));
        Raise(nameof(ShowError));
        Raise(nameof(ShowVerbose));
        Raise(nameof(CollapseRepeats));
        Raise(nameof(ErrorPause));
        Raise(nameof(ClearOnPlay));
        Raise(nameof(UseRegex));
        Raise(nameof(ShowDetail));
        Raise(nameof(SearchText));
        Raise(nameof(SearchDraft));
        Raise(nameof(ExcludeText));
        Raise(nameof(ExcludeDraft));
        Raise(nameof(ContextText));
        Raise(nameof(DetailHeight));
        Raise(nameof(ScrollOffset));
        Raise(nameof(TimeColumnWidth));
        Raise(nameof(CategoryColumnWidth));
        Raise(nameof(RemoteLogEndpoint));
        Raise(nameof(HasSearch));
        SyncCategorySelection();
    }

    /// <summary>Clears all pause sources; the view then scrolls to the tail.</summary>
    public void Resume()
    {
        IsPausedByError = false;
        IsPausedByUser = false;
        IsUserScrolledAway = false;
    }

    /// <summary>Clear leaves no stale selection and no paused stream behind.</summary>
    public void ResetOnClear()
    {
        IsPausedByError = false;
        IsPausedByUser = false;
        IsUserScrolledAway = false;
        SelectedEntry = null;
    }

    public string BuildSelectedText()
    {
        var entries = SelectedEntries.Count > 0
            ? SelectedEntries.ToArray()
            : _selectedEntry is null ? Array.Empty<LogEntryViewModel>() : [_selectedEntry];
        return string.Join(Environment.NewLine, entries.Select(entry => entry.CopyText));
    }

    public string BuildVisibleText()
    {
        var builder = new StringBuilder();
        foreach (var entry in Visible)
        {
            if (builder.Length > 0)
                builder.AppendLine();
            builder.Append(entry.CopyText);
        }
        return builder.ToString();
    }

    private void EmitCopy(string text)
    {
        if (string.IsNullOrEmpty(text))
            return;
        CopyTextRequested?.Invoke(text);
    }

    private bool Passes(LogEntryViewModel entry)
    {
        if (entry.IsVerbose && !ShowVerbose)
            return false;

        var levelPass = entry.Level switch
        {
            EditorLogLevel.Info => ShowInfo,
            EditorLogLevel.Warning => ShowWarning,
            EditorLogLevel.Error => ShowError,
            _ => true,
        };
        if (!levelPass)
            return false;

        if (!MatchesCategory(entry))
            return false;

        if (!MatchesContext(entry))
            return false;

        return MatchesSearch(entry);
    }

    private bool MatchesCategory(LogEntryViewModel entry)
        => _selectedCategories.Count == 0
           || _selectedCategories.Contains(entry.CategoryKey);

    private bool MatchesSearch(LogEntryViewModel entry)
    {
        if (!MatchesPattern(SearchText, entry))
            return false;

        return string.IsNullOrWhiteSpace(ExcludeText)
               || !MatchesPattern(ExcludeText, entry);
    }

    private bool MatchesPattern(string pattern, LogEntryViewModel entry)
    {
        if (string.IsNullOrWhiteSpace(pattern))
            return true;

        if (UseRegex)
        {
            try
            {
                var options = RegexOptions.IgnoreCase | RegexOptions.CultureInvariant;
                var timeout = TimeSpan.FromMilliseconds(100);
                return Regex.IsMatch(entry.Message, pattern, options, timeout)
                    || Regex.IsMatch(entry.Category, pattern, options, timeout)
                    || Regex.IsMatch(entry.Source, pattern, options, timeout);
            }
            catch (ArgumentException)
            {
                // An incomplete/invalid expression must not crash the console or
                // silently match everything.
                return false;
            }
            catch (RegexMatchTimeoutException)
            {
                return false;
            }
        }

        return entry.Message.Contains(pattern, StringComparison.OrdinalIgnoreCase)
            || entry.Category.Contains(pattern, StringComparison.OrdinalIgnoreCase)
            || entry.Source.Contains(pattern, StringComparison.OrdinalIgnoreCase);
    }

    private bool MatchesContext(LogEntryViewModel entry)
    {
        var filter = ContextText;
        if (string.IsNullOrWhiteSpace(filter))
            return true;

        return entry.ContextLabel.Contains(filter, StringComparison.OrdinalIgnoreCase)
            || entry.ContextId.ToString(CultureInfo.InvariantCulture)
                .Contains(filter, StringComparison.OrdinalIgnoreCase)
            || entry.Source.Contains(filter, StringComparison.OrdinalIgnoreCase)
            || entry.Category.Contains(filter, StringComparison.OrdinalIgnoreCase);
    }

    private void OnSourceChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        switch (e.Action)
        {
            case NotifyCollectionChangedAction.Add when e.NewItems is not null:
                var categoryAdded = false;
                var selectedBeforeAdd = SnapshotSelection();
                // Stage the visible rows of this batch and append them with one
                // ranged notification; a per-row Add would wake the virtualizer
                // up to 32 times per native poll.
                var toAppend = new List<LogEntryViewModel>(e.NewItems.Count);
                foreach (LogEntryViewModel entry in e.NewItems)
                {
                    CollectForAppend(entry, toAppend);
                    CountAdded(entry);
                    categoryAdded |= TrackCategory(entry.CategoryKey);
                }

                if (toAppend.Count > 0)
                    Visible.AddRange(toAppend);
                TrimVisible();
                RestoreSelection(selectedBeforeAdd);
                if (categoryAdded)
                {
                    SortCategoriesInPlace();
                    RefreshCategoryFilters();
                }
                RaiseProjectionState();
                break;
            case NotifyCollectionChangedAction.Remove when e.OldItems is not null:
                var selectedBeforeRemove = SnapshotSelection();
                // A store trim removes from the head, which is also the head of
                // the filtered view. Match the leading run so a 32-row trim is
                // still one ranged notification instead of 32 removes; rows the
                // filter hid have no visible counterpart and only affect counts.
                var headRun = 0;
                var detached = new List<LogEntryViewModel>();
                foreach (LogEntryViewModel entry in e.OldItems)
                {
                    if (Visible.Count > headRun && ReferenceEquals(Visible[headRun], entry))
                        headRun++;
                    else
                        detached.Add(entry);
                }

                if (headRun > 0)
                    Visible.RemoveHeadRange(headRun);
                foreach (var entry in detached)
                    Visible.Remove(entry);

                var selectionInvalidated = false;
                foreach (LogEntryViewModel entry in e.OldItems)
                {
                    CountRemoved(entry);
                    selectionInvalidated |= RemoveCategory(entry.CategoryKey);
                }

                if (selectionInvalidated)
                {
                    // The selected category just lost its last store row. Rebuild
                    // so the list follows the combo box back to All categories.
                    Rebuild();
                    break;
                }

                // Collapse folds N store rows into one visible row. A head trim
                // only affects the first fold; an arbitrary mid-store removal
                // cannot be repaired incrementally, so fall back to a rebuild.
                if (CollapseRepeats)
                {
                    if (e.OldStartingIndex != 0)
                    {
                        Rebuild();
                        break;
                    }

                    RefreshCollapsedHead();
                }
                RestoreSelection(selectedBeforeRemove);
                RaiseProjectionState();
                break;
            default:
                Rebuild();
                break;
        }
    }

    /// <summary>Registers a new category; returns true when the list grew.</summary>
    private bool TrackCategory(string key)
    {
        if (string.IsNullOrEmpty(key))
            return false;

        _categoryCounts.TryGetValue(key, out var count);
        _categoryCounts[key] = count + 1;

        if (!_knownCategories.Add(key))
            return false;

        Categories.Add(key);
        return true;
    }

    /// <summary>
    /// Decrements a category's store count and prunes it from the flyout when the
    /// last row leaves. Returns true when the selection became empty and the
    /// projection must fall back to All categories.
    /// </summary>
    private bool RemoveCategory(string key)
    {
        if (string.IsNullOrEmpty(key) || !_categoryCounts.TryGetValue(key, out var count))
            return false;

        if (count > 1)
        {
            _categoryCounts[key] = count - 1;
            return false;
        }

        _categoryCounts.Remove(key);
        _knownCategories.Remove(key);
        var wasSelected = _selectedCategories.Remove(key);

        for (var index = Categories.Count - 1; index > 0; index--)
        {
            if (string.Equals(Categories[index], key, StringComparison.OrdinalIgnoreCase))
                Categories.RemoveAt(index);
        }

        RefreshCategoryFilters();
        if (wasSelected)
        {
            Raise(nameof(SelectedCategory));
            Raise(nameof(CategorySummary));
            Raise(nameof(SelectedCategoryCount));
        }

        return wasSelected && _selectedCategories.Count == 0;
    }

    /// <summary>Counts only the rows the current filter rejects.</summary>
    private void CountAdded(LogEntryViewModel entry)
    {
        switch (entry.Level)
        {
            case EditorLogLevel.Info: _infoCount++; break;
            case EditorLogLevel.Warning: _warningCount++; break;
            default: _errorCount++; break;
        }
        if (!Passes(entry))
            _hiddenByFilterCount++;
    }

    private void CountRemoved(LogEntryViewModel entry)
    {
        switch (entry.Level)
        {
            case EditorLogLevel.Info: _infoCount = Math.Max(0, _infoCount - 1); break;
            case EditorLogLevel.Warning: _warningCount = Math.Max(0, _warningCount - 1); break;
            default: _errorCount = Math.Max(0, _errorCount - 1); break;
        }
        if (!Passes(entry))
            _hiddenByFilterCount = Math.Max(0, _hiddenByFilterCount - 1);
    }

    /// <summary>Publishes the incremental counters after a source add/remove.</summary>
    private void RaiseProjectionState()
    {
        Raise(nameof(InfoCount));
        Raise(nameof(WarningCount));
        Raise(nameof(ErrorCount));
        Raise(nameof(InfoChip));
        Raise(nameof(WarningChip));
        Raise(nameof(ErrorChip));
        Raise(nameof(HiddenByFilterCount));
        Raise(nameof(HasHiddenEntries));
        Raise(nameof(HiddenSummaryText));
        Raise(nameof(HasVisible));
        Raise(nameof(HasStatusStrip));
        Raise(nameof(EmptyText));
        CopyVisibleCommand.RaiseCanExecuteChanged();
    }

    /// <summary>
    /// Appends one row to the staging batch. Returns nothing; the caller trims
    /// once after the whole ranged Add so a 32-line poll never notifies 32 times.
    /// </summary>
    private void CollectForAppend(LogEntryViewModel entry, List<LogEntryViewModel> staging)
    {
        if (entry.Level == EditorLogLevel.Error && ErrorPause)
            IsPausedByError = true;

        if (!Passes(entry))
            return;

        var previous = staging.Count > 0 ? staging[^1] : (Visible.Count > 0 ? Visible[^1] : null);
        if (CollapseRepeats
            && previous is not null
            && previous.Level == entry.Level
            && string.Equals(previous.Message, entry.Message, StringComparison.Ordinal)
            && string.Equals(previous.CategoryKey, entry.CategoryKey, StringComparison.OrdinalIgnoreCase)
            && string.Equals(previous.Source, entry.Source, StringComparison.OrdinalIgnoreCase))
        {
            previous.IncrementRepeat();
            return;
        }

        staging.Add(entry);
    }

    private void TrimVisible()
    {
        var excess = Visible.Count - _maximumEntries;
        if (excess > 0)
            Visible.RemoveHeadRange(excess);
    }

    /// <summary>
    /// Rebuilds only the first visible fold after a collapse-mode store trim.
    /// The evicted prefix may remove the representative of a folded run while
    /// later duplicates remain; promote the first remaining visible duplicate
    /// and recount just that run. All other folds are untouched.
    /// </summary>
    private void RefreshCollapsedHead()
    {
        LogEntryViewModel? leading = null;
        var repeat = 0;
        foreach (var entry in _source)
        {
            if (!Passes(entry))
                continue;

            if (leading is null)
            {
                leading = entry;
                repeat = 1;
                continue;
            }

            if (entry.Level == leading.Level
                && string.Equals(entry.Message, leading.Message, StringComparison.Ordinal)
                && string.Equals(entry.CategoryKey, leading.CategoryKey, StringComparison.OrdinalIgnoreCase)
                && string.Equals(entry.Source, leading.Source, StringComparison.OrdinalIgnoreCase))
            {
                repeat++;
                continue;
            }

            break;
        }

        if (leading is null)
            return;

        leading.SetRepeatCount(repeat);
        var index = Visible.IndexOf(leading);
        if (index > 0)
        {
            Visible.Move(index, 0);
            return;
        }

        if (index == 0 || Visible.Count >= _maximumEntries)
            return;

        // A head insert is a correction, not new output; the view's scroll
        // observer ignores non-append notifications.
        Visible.Insert(0, leading);
    }

    /// <summary>
    /// Full projection pass. Rows are staged in a detached list and swapped in
    /// with a single Reset, so a filter change never raises one notification
    /// per row on a 4000-line store. Filter setters route through
    /// <see cref="RequestRebuild"/> so a multi-filter reset costs one pass.
    /// </summary>
    private void RequestRebuild()
    {
        if (_filterBatchDepth > 0)
        {
            _rebuildPending = true;
            return;
        }

        Rebuild();
    }

    private void Rebuild()
    {
        _rebuildPending = false;

        var selected = SnapshotSelection();

        // Refresh/prune the category list *before* filtering: if the selected
        // category disappeared with the evicted history, this resets the
        // selection to All before the staging pass, so the visible list and the
        // combo box cannot disagree.
        RefreshCategoriesFull();

        // Reset before folding: a row that was hidden by a previous filter may
        // still carry its old folded count, and staging reuses that instance.
        foreach (var entry in _source)
            entry.ResetRepeat();

        var staging = new List<LogEntryViewModel>(Math.Min(_source.Count, _maximumEntries));
        var hidden = 0;
        var info = 0;
        var warning = 0;
        var error = 0;
        foreach (var entry in _source)
        {
            switch (entry.Level)
            {
                case EditorLogLevel.Info: info++; break;
                case EditorLogLevel.Warning: warning++; break;
                default: error++; break;
            }

            if (!Passes(entry))
            {
                hidden++;
                continue;
            }

            if (CollapseRepeats
                && staging.Count > 0
                && staging[^1].Level == entry.Level
                && string.Equals(staging[^1].Message, entry.Message, StringComparison.Ordinal)
                && string.Equals(staging[^1].CategoryKey, entry.CategoryKey, StringComparison.OrdinalIgnoreCase)
                && string.Equals(staging[^1].Source, entry.Source, StringComparison.OrdinalIgnoreCase))
            {
                staging[^1].IncrementRepeat();
                continue;
            }

            staging.Add(entry);
        }

        if (staging.Count > _maximumEntries)
            staging.RemoveRange(0, staging.Count - _maximumEntries);

        Visible.ReplaceAll(staging);
        RestoreSelection(selected);
        RecalculateCounts(hidden, info, warning, error);
    }

    /// <summary>
    /// Rebuilds the category list from the bounded store: prunes categories the
    /// store no longer holds (Clear/reset) and adds any it gained.
    /// </summary>
    private void RefreshCategoriesFull()
    {
        _knownCategories.Clear();
        _categoryCounts.Clear();
        foreach (var entry in _source)
        {
            var key = entry.CategoryKey;
            if (string.IsNullOrEmpty(key))
                continue;
            _knownCategories.Add(key);
            _categoryCounts.TryGetValue(key, out var count);
            _categoryCounts[key] = count + 1;
        }

        // Drop rows whose category left the store; the sentinel at index 0 stays.
        for (var index = Categories.Count - 1; index > 0; index--)
        {
            if (!_knownCategories.Contains(Categories[index]))
                Categories.RemoveAt(index);
        }

        foreach (var key in _knownCategories)
        {
            if (!Categories.Any(existing =>
                    string.Equals(existing, key, StringComparison.OrdinalIgnoreCase)))
            {
                Categories.Add(key);
            }
        }

        SortCategoriesInPlace();

        var selectionChanged = false;
        foreach (var key in _selectedCategories.ToArray())
        {
            if (!_knownCategories.Contains(key))
            {
                _selectedCategories.Remove(key);
                selectionChanged = true;
            }
        }

        RefreshCategoryFilters();
        if (selectionChanged)
        {
            Raise(nameof(SelectedCategory));
            Raise(nameof(CategorySummary));
            Raise(nameof(SelectedCategoryCount));
        }
    }

    private void SortCategoriesInPlace()
    {
        if (Categories.Count <= 2)
            return;

        var sorted = Categories
            .Skip(1)
            .Order(StringComparer.OrdinalIgnoreCase)
            .ToArray();

        var current = Categories.Skip(1).ToArray();
        if (current.SequenceEqual(sorted, StringComparer.OrdinalIgnoreCase))
            return;

        for (var index = 0; index < sorted.Length; index++)
        {
            if (!string.Equals(Categories[index + 1], sorted[index], StringComparison.Ordinal))
                Categories[index + 1] = sorted[index];
        }
    }

    private void RecalculateCounts(int hidden, int info, int warning, int error)
    {
        _infoCount = info;
        _warningCount = warning;
        _errorCount = error;
        HiddenByFilterCount = hidden;

        Raise(nameof(InfoCount));
        Raise(nameof(WarningCount));
        Raise(nameof(ErrorCount));
        Raise(nameof(InfoChip));
        Raise(nameof(WarningChip));
        Raise(nameof(ErrorChip));
        Raise(nameof(HasVisible));
        Raise(nameof(HasStatusStrip));
        Raise(nameof(EmptyText));
        CopyVisibleCommand.RaiseCanExecuteChanged();
    }

    private void EnsureSelectionVisible()
    {
        var invalid = _selectedEntries.Where(entry => !Visible.Contains(entry)).ToArray();
        foreach (var entry in invalid)
            _selectedEntries.Remove(entry);

        if (_selectedEntry is not null && !_selectedEntries.Contains(_selectedEntry))
        {
            Set(ref _selectedEntry, _selectedEntries.Count > 0 ? _selectedEntries[^1] : null);
            RaiseSelectionState();
        }
    }

    /// <summary>
    /// A Reset/range Remove can transiently clear the ListBox selection and
    /// echo null through the TwoWay binding. Restore the model choices when the
    /// rows still exist; otherwise let the normal clear path run.
    /// </summary>
    private void RestoreSelection(IReadOnlyList<LogEntryViewModel> selected)
    {
        var visible = selected.Where(Visible.Contains).Distinct().ToArray();
        if (visible.Length > 0)
        {
            var primary = _selectedEntry is not null && visible.Contains(_selectedEntry)
                ? _selectedEntry
                : visible[^1];
            SetSelectedEntries(visible, primary);
            return;
        }

        EnsureSelectionVisible();
    }

    private void RaisePauseState()
    {
        Raise(nameof(IsPaused));
        Raise(nameof(IsAutoScrollEnabled));
        Raise(nameof(HasStatusStrip));
        Raise(nameof(PauseReasonText));
        JumpToLatestCommand.RaiseCanExecuteChanged();
    }
}

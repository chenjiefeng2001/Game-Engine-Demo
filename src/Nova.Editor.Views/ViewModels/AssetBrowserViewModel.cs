using System.Collections.ObjectModel;
using System.Globalization;
using Avalonia.Threading;
using Nova.Editor.Services.Assets;
using Nova.UI;
using Nova.UI.Avalonia.Icons;
using Nova.UI.Core.Layout;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.ViewModels;

public enum AssetSortMode
{
    Name,
    Kind,
    Size,
}

public sealed class AssetSortOption
{
    public AssetSortOption(AssetSortMode mode, string displayName)
    {
        Mode = mode;
        DisplayName = displayName;
    }

    public AssetSortMode Mode { get; }
    public string DisplayName { get; }
    public override string ToString() => DisplayName;
}

/// <summary>Bottom-up RGBA rows rendered by the native preview sphere (op 100).</summary>
public sealed record MaterialPreviewData(int Width, int Height, byte[] Rgba);

/// <summary>
/// Asset browser projection over the project's <c>assets/</c> folder: a folder
/// tree for navigation, a responsive card grid with search/sort/zoom, preview,
/// import and guarded move/CRUD actions. Cards publish the shared
/// <see cref="DragFormat"/> payload consumed by the hierarchy and inspector.
/// </summary>
public sealed class AssetBrowserViewModel : ObservableObject
{
    public const string DragFormat = "nova/asset-path";

    private readonly AssetCatalog _catalog;

    private string _searchText = string.Empty;
    private double _zoom = 1d;
    private AssetRowViewModel? _selectedFolder;
    private AssetCardViewModel? _selectedCard;
    private AssetPreviewViewModel? _preview;
    private MaterialPreviewData? _materialPreview;
    private string _importMessage = string.Empty;
    private CancellationTokenSource? _scanCancellation;
    private int _scanVersion;
    private bool _isScanning;
    private string _scanStatus = string.Empty;
    private double _scanProgress;
    private bool _isImporting;
    private string _importStatus = string.Empty;
    private double _importProgress;
    private bool _suppressCatalogChanged;
    private readonly ObservableCollection<AssetCardViewModel> _selectedCards = new();
    private Func<string, CommandResult>? _assignHandler;
    private Func<string, bool>? _runScriptHandler;
    private Func<string, bool>? _canAssignHandler;
    private AssetSortMode _sortMode = AssetSortMode.Name;
    private string? _pendingFolderPath;
    private AssetSortOption? _selectedSortOption;
    private readonly List<AssetRowViewModel> _allFolders = new();
    private string _newFolderName = string.Empty;
    private string _renameDraft = string.Empty;
    private Func<string, string, CommandResult>? _renameHandler;
    private Func<string, CommandResult>? _deleteHandler;
    private Func<string, CommandResult>? _createFolderHandler;

    public AssetBrowserViewModel()
        : this(null)
    {
    }

    public AssetBrowserViewModel(string? assetsRoot, bool deferInitialScan = false)
    {
        RootPath = assetsRoot ?? string.Empty;
        _catalog = new AssetCatalog(RootPath);
        _catalog.Changed += OnCatalogChanged;
        _newFolderName = NovaStrings.Get("assets.create-folder.default");
        SortOptions =
        [
            new AssetSortOption(AssetSortMode.Name, NovaStrings.Get("assets.sort.name")),
            new AssetSortOption(AssetSortMode.Kind, NovaStrings.Get("assets.sort.kind")),
            new AssetSortOption(AssetSortMode.Size, NovaStrings.Get("assets.sort.size")),
        ];
        _selectedSortOption = SortOptions[0];
        RefreshCommand = new RelayCommand(
            () => _ = RebuildAsync(),
            () => HasRoot && !IsScanning);
        AssignSelectedCommand = new RelayCommand(
            () => AssignSelected(),
            () => _assignHandler is not null
                  && _selectedCard is { IsFolder: false } card
                  && (_canAssignHandler?.Invoke(card.RelativePath) ?? true));
        RunEditorScriptCommand = new RelayCommand(
            () =>
            {
                if (_runScriptHandler is not null &&
                    _selectedCard is { IsFolder: false } card)
                    _runScriptHandler(card.RelativePath);
            },
            () => _runScriptHandler is not null
                  && _selectedCard?.Record?.Kind == AssetKind.Script);
        CopySelectedPathCommand = new RelayCommand(
            () =>
            {
                var paths = _selectedCards.Count > 0
                    ? _selectedCards.Select(card => card.FullPath)
                    : _selectedCard is { } card
                        ? new[] { card.FullPath }
                        : Array.Empty<string>();
                if (paths.Any())
                    CopyTextRequested?.Invoke(string.Join(Environment.NewLine, paths));
            },
            () => _selectedCard is not null);
        RevealSelectedCommand = new RelayCommand(
            () =>
            {
                if (_selectedCard is { } card)
                    RevealRequested?.Invoke(card.FullPath);
            },
            () => _selectedCard is not null);
        CreateFolderCommand = new RelayCommand(
            () => _ = CreateFolderAsync(),
            () => HasRoot && !string.IsNullOrWhiteSpace(NewFolderName));
        RenameSelectedCommand = new RelayCommand(
            () => RenameSelected(),
            () => _renameHandler is not null
                  && _selectedCard is { IsFolder: false }
                  && !string.IsNullOrWhiteSpace(RenameDraft));
        DeleteSelectedCommand = new RelayCommand(
            () => DeleteSelected(),
            () => _deleteHandler is not null && _selectedCard is { IsFolder: false });
        ReimportSelectedCommand = new RelayCommand(
            () => ReimportSelected(),
            () => _selectedCard?.Record is { Exists: true });
        if (!deferInitialScan)
            Rebuild();
    }

    public string RootPath { get; }

    public AssetCatalog Catalog => _catalog;

    public RelayCommand RefreshCommand { get; }
    public RelayCommand AssignSelectedCommand { get; }
    public RelayCommand RunEditorScriptCommand { get; }
    public RelayCommand CopySelectedPathCommand { get; }
    public RelayCommand RevealSelectedCommand { get; }
    public RelayCommand CreateFolderCommand { get; }
    public RelayCommand RenameSelectedCommand { get; }
    public RelayCommand DeleteSelectedCommand { get; }
    public RelayCommand ReimportSelectedCommand { get; }

    public string NewFolderName
    {
        get => _newFolderName;
        set
        {
            if (Set(ref _newFolderName, value ?? string.Empty))
                CreateFolderCommand.RaiseCanExecuteChanged();
        }
    }

    public string RenameDraft
    {
        get => _renameDraft;
        set
        {
            if (Set(ref _renameDraft, value ?? string.Empty))
                RenameSelectedCommand.RaiseCanExecuteChanged();
        }
    }

    public IReadOnlyList<AssetSortOption> SortOptions { get; }

    public AssetSortOption? SelectedSortOption
    {
        get => _selectedSortOption;
        set
        {
            if (!Set(ref _selectedSortOption, value) || value is null)
                return;
            _sortMode = value.Mode;
            Raise(nameof(SortSummary));
            RefreshCards();
        }
    }

    public string SortSummary => SelectedSortOption?.DisplayName
        ?? NovaStrings.Get("assets.sort.name");

    public AssetSortMode SortMode => _sortMode;

    public ObservableCollection<AssetCardViewModel> SelectedCards => _selectedCards;

    public bool HasSelection => _selectedCard is not null;

    public event Action<string>? CopyTextRequested;
    public event Action<string>? RevealRequested;

    public Func<string, CommandResult>? AssignHandler
    {
        get => _assignHandler;
        set
        {
            _assignHandler = value;
            AssignSelectedCommand.RaiseCanExecuteChanged();
        }
    }

    /// <summary>
    /// Shell-provided Lua editor script runner (native op 107). Null keeps
    /// the Run action disabled even for script assets.
    /// </summary>
    public Func<string, bool>? RunScriptHandler
    {
        get => _runScriptHandler;
        set
        {
            _runScriptHandler = value;
            RunEditorScriptCommand.RaiseCanExecuteChanged();
        }
    }

    /// <summary>
    /// Optional capability query for the Assign action. When present it must
    /// agree with the assignment transaction: an unsupported asset kind (for
    /// example a material with no per-entity native binding) disables Assign
    /// instead of letting the click fail.
    /// </summary>
    public Func<string, bool>? CanAssignHandler
    {
        get => _canAssignHandler;
        set
        {
            _canAssignHandler = value;
            AssignSelectedCommand.RaiseCanExecuteChanged();
        }
    }

    public Func<string, string, CommandResult>? RenameHandler
    {
        get => _renameHandler;
        set
        {
            _renameHandler = value;
            RenameSelectedCommand.RaiseCanExecuteChanged();
        }
    }

    public Func<string, CommandResult>? DeleteHandler
    {
        get => _deleteHandler;
        set
        {
            _deleteHandler = value;
            DeleteSelectedCommand.RaiseCanExecuteChanged();
        }
    }

    public Func<string, CommandResult>? CreateFolderHandler
    {
        get => _createFolderHandler;
        set => _createFolderHandler = value;
    }

    public bool HasRoot => _catalog.HasRoot;

    public bool CanImport => HasRoot && !IsImporting;

    public bool IsScanning
    {
        get => _isScanning;
        private set
        {
            if (!Set(ref _isScanning, value))
                return;
            RefreshCommand.RaiseCanExecuteChanged();
            Raise(nameof(IsIdle));
            Raise(nameof(IsEmptyStateVisible));
        }
    }

    public bool IsIdle => !IsScanning && !IsImporting;

    public bool HasCards => Cards.Count > 0;

    public bool IsEmptyStateVisible => !IsScanning && !HasCards;

    public string ScanStatus
    {
        get => _scanStatus;
        private set => Set(ref _scanStatus, value);
    }

    public double ScanProgress
    {
        get => _scanProgress;
        private set => Set(ref _scanProgress, value);
    }

    public bool IsImporting
    {
        get => _isImporting;
        private set
        {
            if (!Set(ref _isImporting, value))
                return;
            RefreshCommand.RaiseCanExecuteChanged();
            Raise(nameof(IsIdle));
            Raise(nameof(CanImport));
        }
    }

    public string ImportStatus
    {
        get => _importStatus;
        private set => Set(ref _importStatus, value);
    }

    public double ImportProgress
    {
        get => _importProgress;
        private set => Set(ref _importProgress, value);
    }

    public ObservableCollection<AssetRowViewModel> Folders { get; } = new();

    public ObservableCollection<AssetCardViewModel> Cards { get; } = new();

    public AssetCardViewModel? SelectedCard => _selectedCard;

    public AssetPreviewViewModel? Preview
    {
        get => _preview;
        private set
        {
            if (Set(ref _preview, value))
                Raise(nameof(HasPreview));
        }
    }

    public bool HasPreview => _preview is not null;

    /// <summary>
    /// Shell-provided renderer for Material assets (native op 100) taking
    /// the preview yaw in degrees. Null keeps the preview text-only; a null
    /// result for one asset likewise shows no image instead of a fabricated
    /// thumbnail.
    /// </summary>
    public Func<string, double, MaterialPreviewData?>? MaterialPreviewHandler
    { get; set; }

    /// <summary>Preview-sphere yaw in degrees, driven by dragging the image.</summary>
    public double MaterialPreviewYaw { get; set; }

    /// <summary>Re-renders the selected material at the current yaw.</summary>
    public void RefreshMaterialPreview()
    {
        MaterialPreview = _selectedCard?.Record is { Kind: AssetKind.Material } record
            ? MaterialPreviewHandler?.Invoke(record.RelativePath, MaterialPreviewYaw)
            : null;
    }

    /// <summary>Rendered preview sphere rows for the selected Material asset.</summary>
    public MaterialPreviewData? MaterialPreview
    {
        get => _materialPreview;
        private set
        {
            if (Set(ref _materialPreview, value))
                Raise(nameof(HasMaterialPreview));
        }
    }

    public bool HasMaterialPreview => _materialPreview is not null;

    public string ImportMessage
    {
        get => _importMessage;
        private set => Set(ref _importMessage, value);
    }

    public AssetRowViewModel? SelectedFolder
    {
        get => _selectedFolder;
        set
        {
            if (!Set(ref _selectedFolder, value))
                return;
            Raise(nameof(FolderPathText));
            RefreshCards();
        }
    }

    public string FolderPathText
    {
        get
        {
            var root = Path.GetFileName(
                RootPath.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar));
            if (root.Length == 0)
                root = RootPath;
            var relative = SelectedFolder?.RelativePath ?? string.Empty;
            return relative.Length == 0
                ? root
                : root + " / " + string.Join(
                    " / ", relative.Replace('\\', '/').Split('/'));
        }
    }

    public string SearchText
    {
        get => _searchText;
        set
        {
            if (Set(ref _searchText, value))
                RefreshCards();
        }
    }

    /// <summary>Grid zoom in the range 0.75x .. 1.6x; drives the tile size.</summary>
    public double Zoom
    {
        get => _zoom;
        set
        {
            var clamped = Math.Clamp(value, 0.75d, 1.6d);
            if (!Set(ref _zoom, clamped))
                return;
            Raise(nameof(TileWidth));
            Raise(nameof(TileHeight));
        }
    }

    public double TileWidth => 120d * Zoom;

    public double TileHeight => 48d * Zoom;

    public string FooterText => NovaStrings.Format(
        "assets.footer",
        Cards.Count(card => !card.IsFolder),
        Cards.Count(card => card.IsFolder));

    public string EmptyText
    {
        get
        {
            if (!HasRoot)
                return NovaStrings.Get("assets.empty");
            if (!string.IsNullOrWhiteSpace(SearchText))
                return NovaStrings.Get("assets.empty.filter");
            return NovaStrings.Get("assets.empty.folder");
        }
    }

    public void Rebuild()
    {
        _scanCancellation?.Cancel();
        _scanVersion++;
        IsScanning = false;
        _suppressCatalogChanged = true;
        try
        {
            _catalog.Rebuild();
        }
        finally
        {
            _suppressCatalogChanged = false;
        }
        ProjectFromCatalog();
    }

    /// <summary>
    /// Background catalog scan followed by one projection update. The previous
    /// scan is cancelled by version; its results can never overwrite a newer
    /// folder/search state.
    /// </summary>
    public async Task RebuildAsync()
    {
        _scanCancellation?.Cancel();
        _scanCancellation?.Dispose();
        var cancellation = new CancellationTokenSource();
        _scanCancellation = cancellation;
        var version = ++_scanVersion;
        IsScanning = true;
        ScanProgress = 0d;
        ScanStatus = NovaStrings.Get("assets.scanning");
        var scanToken = cancellation.Token;

        try
        {
            var progress = new Progress<AssetScanProgress>(value =>
            {
                if (version != _scanVersion || scanToken.IsCancellationRequested)
                    return;
                ScanProgress = value.TotalFiles == 0
                    ? 0d
                    : (double)value.ScannedFiles / value.TotalFiles;
                ScanStatus = NovaStrings.Format(
                    "assets.scanning.progress", value.ScannedFiles, value.TotalFiles);
            });

            _suppressCatalogChanged = true;
            try
            {
                await _catalog.RebuildAsync(cancellation.Token, progress);
            }
            finally
            {
                _suppressCatalogChanged = false;
            }
            if (version != _scanVersion || cancellation.IsCancellationRequested)
                return;

            ProjectFromCatalog();
            ScanProgress = 1d;
            ScanStatus = NovaStrings.Format("assets.scan.done", _catalog.Assets.Count);
        }
        catch (OperationCanceledException)
        {
            if (version == _scanVersion)
                ScanStatus = NovaStrings.Get("assets.scan.cancelled");
        }
        catch (Exception ex)
        {
            if (version == _scanVersion)
            {
                ImportMessage = NovaStrings.Format("assets.scan.failed", ex.Message);
                ScanStatus = ImportMessage;
            }
        }
        finally
        {
            if (version == _scanVersion)
                IsScanning = false;
            if (ReferenceEquals(_scanCancellation, cancellation))
                _scanCancellation = null;
            cancellation.Dispose();
        }
    }

    private void ProjectFromCatalog()
    {
        var previous = SelectedFolder?.FullPath;
        var desiredRelative = _pendingFolderPath;
        _pendingFolderPath = null;
        var previousCard = _selectedCard?.RelativePath;
        Folders.Clear();
        Cards.Clear();

        if (!HasRoot)
        {
            SelectCard(null);
            RaiseCardState();
            return;
        }

        var rootName = Path.GetFileName(
            RootPath.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar));
        bool rootHasChildren;
        try
        {
            rootHasChildren = Directory.EnumerateDirectories(RootPath).Any();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            rootHasChildren = false;
        }

        var root = new AssetRowViewModel(
            rootName.Length == 0 ? RootPath : rootName,
            RootPath,
            relativePath: string.Empty,
            depth: 0,
            isFolder: true,
            NovaIconKind.Folder,
            hasChildren: rootHasChildren);
        _allFolders.Clear();
        _allFolders.Add(root);
        _allFolders.AddRange(EnumerateFolders(RootPath, string.Empty, 1));
        RefreshVisibleFolders();

        _selectedFolder = desiredRelative is not null
            ? _allFolders.FirstOrDefault(folder => string.Equals(
                  folder.RelativePath, desiredRelative, StringComparison.OrdinalIgnoreCase)) ?? root
            : previous is null
                ? root
                : _allFolders.FirstOrDefault(folder => string.Equals(
                      folder.FullPath, previous, StringComparison.OrdinalIgnoreCase)) ?? root;
        if (!Folders.Contains(_selectedFolder))
            _selectedFolder = root;
        Raise(nameof(SelectedFolder));
        Raise(nameof(FolderPathText));
        RefreshCards();

        var restored = previousCard is null
            ? null
            : Cards.FirstOrDefault(card => string.Equals(
                card.RelativePath, previousCard, StringComparison.OrdinalIgnoreCase));
        SelectCard(restored);
        if (_catalog.LastIndexError is { Length: > 0 } indexError
            && string.IsNullOrWhiteSpace(ImportMessage))
        {
            ImportMessage = NovaStrings.Format("assets.index.warning", indexError);
        }
    }

    /// <summary>
    /// Selects one card and resolves its preview from the real asset catalog.
    /// Selection is display-only; it never mutates disk or the scene.
    /// </summary>
    public void SelectCard(AssetCardViewModel? card)
        => SetSelectedCards(
            card is null ? Array.Empty<AssetCardViewModel>() : new[] { card },
            card);

    public void SetSelectedCards(
        IEnumerable<AssetCardViewModel> cards,
        AssetCardViewModel? primary = null)
    {
        var selected = cards
            .Where(Cards.Contains)
            .Distinct()
            .ToArray();
        foreach (var card in Cards)
            card.IsSelected = selected.Contains(card);

        _selectedCards.Clear();
        foreach (var card in selected)
            _selectedCards.Add(card);

        var effective = primary is not null && selected.Contains(primary)
            ? primary
            : selected.Length > 0 ? selected[^1] : null;
        var changed = !ReferenceEquals(_selectedCard, effective);
        _selectedCard = effective;
        Preview = effective?.Record is { } record
            ? new AssetPreviewViewModel(_catalog.Preview(record))
            : null;
        // v1.49: Material selections additionally render the preview sphere
        // through the shell handler (native op 100). Any other kind — or a
        // host without the op — keeps the text-only preview.
        MaterialPreview = effective?.Record is { Kind: AssetKind.Material } materialRecord
            ? MaterialPreviewHandler?.Invoke(materialRecord.RelativePath, MaterialPreviewYaw)
            : null;

        if (changed)
        {
            Raise(nameof(SelectedCard));
            if (effective is { IsFolder: false })
                RenameDraft = effective.Name;
        }
        Raise(nameof(HasSelection));
        AssignSelectedCommand.RaiseCanExecuteChanged();
        RunEditorScriptCommand.RaiseCanExecuteChanged();
        CopySelectedPathCommand.RaiseCanExecuteChanged();
        RevealSelectedCommand.RaiseCanExecuteChanged();
        RenameSelectedCommand.RaiseCanExecuteChanged();
        DeleteSelectedCommand.RaiseCanExecuteChanged();
        ReimportSelectedCommand.RaiseCanExecuteChanged();
    }

    private void AssignSelected()
    {
        if (_selectedCard is not { IsFolder: false } card || AssignHandler is null)
            return;
        if (_canAssignHandler?.Invoke(card.RelativePath) == false)
            return;

        var result = AssignHandler(card.RelativePath);
        ImportMessage = result.Success
            ? NovaStrings.Format("assets.assign.done", card.Name)
            : NovaStrings.Format(
                "assets.assign.failed",
                result.Message ?? NovaStrings.Get("assets.assign.unknown-error"));
    }

    private async Task CreateFolderAsync()
    {
        var parent = SelectedFolder?.RelativePath ?? string.Empty;
        var path = string.IsNullOrEmpty(parent)
            ? NewFolderName.Trim()
            : parent.TrimEnd('/') + "/" + NewFolderName.Trim();
        CommandResult result;
        if (CreateFolderHandler is { } handler)
        {
            result = handler(path);
        }
        else if (_catalog.CreateFolder(path, out var error))
        {
            result = CommandResult.Ok(path);
        }
        else
        {
            result = CommandResult.Fail(error ?? string.Empty);
        }

        if (!result.Success)
        {
            ImportMessage = NovaStrings.Format(
                "assets.create-folder.failed", result.Message ?? string.Empty);
            return;
        }

        ImportMessage = NovaStrings.Format("assets.create-folder.done", path);
        await RebuildAsync();
        SelectFolder(Path.Combine(RootPath, path));
    }

    private void RenameSelected()
    {
        if (_selectedCard is not { IsFolder: false } card || RenameHandler is null)
            return;

        var result = RenameHandler(card.RelativePath, RenameDraft.Trim());
        ImportMessage = result.Success
            ? NovaStrings.Format("assets.rename.done", RenameDraft.Trim())
            : NovaStrings.Format(
                "assets.rename.failed",
                result.Message ?? NovaStrings.Get("assets.assign.unknown-error"));
        if (result.Success)
            RenameDraft = string.Empty;
    }

    private void DeleteSelected()
    {
        if (_selectedCard is not { IsFolder: false } card || DeleteHandler is null)
            return;

        var result = DeleteHandler(card.RelativePath);
        ImportMessage = result.Success
            ? NovaStrings.Format("assets.delete.done", card.Name)
            : NovaStrings.Format(
                "assets.delete.failed",
                result.Message ?? NovaStrings.Get("assets.assign.unknown-error"));
    }

    private void ReimportSelected()
    {
        if (_selectedCard?.Record is not { } record)
            return;
        if (!_catalog.Reimport(record))
        {
            ImportMessage = NovaStrings.Get("assets.reimport.failed");
            return;
        }

        ImportMessage = NovaStrings.Format("assets.reimport.done", record.Name);
    }

    /// <summary>Folder selection from either the tree or a folder card.</summary>
    public void SelectFolder(string fullPath)
    {
        var match = _allFolders.FirstOrDefault(folder => string.Equals(
            folder.FullPath, fullPath, StringComparison.OrdinalIgnoreCase));
        if (match is not null)
        {
            if (!Folders.Contains(match))
                ExpandAncestors(match);
            SelectedFolder = match;
        }
    }

    public void ToggleFolder(AssetRowViewModel folder)
    {
        if (!folder.HasChildren || !_allFolders.Contains(folder))
            return;
        folder.IsExpanded = !folder.IsExpanded;
        RefreshVisibleFolders();
        if (_selectedFolder is null || !Folders.Contains(_selectedFolder))
        {
            _selectedFolder = folder;
            Raise(nameof(SelectedFolder));
            Raise(nameof(FolderPathText));
        }
        RefreshCards();
    }

    private void RefreshVisibleFolders()
    {
        if (_allFolders.Count == 0)
            return;

        var byPath = _allFolders.ToDictionary(
            folder => folder.RelativePath, StringComparer.OrdinalIgnoreCase);
        var previous = _selectedFolder;
        Folders.Clear();
        Folders.Add(_allFolders[0]);
        foreach (var folder in _allFolders.Skip(1))
        {
            if (IsVisibleUnderExpandedAncestors(folder, byPath))
                Folders.Add(folder);
        }

        if (previous is not null && !Folders.Contains(previous))
        {
            _selectedFolder = FindNearestVisibleAncestor(previous, byPath);
            Raise(nameof(SelectedFolder));
            Raise(nameof(FolderPathText));
        }
    }

    private static bool IsVisibleUnderExpandedAncestors(
        AssetRowViewModel folder,
        IReadOnlyDictionary<string, AssetRowViewModel> byPath)
    {
        if (byPath.TryGetValue(string.Empty, out var root) && !root.IsExpanded)
            return false;

        var parent = folder.ParentRelativePath;
        while (parent.Length > 0)
        {
            if (!byPath.TryGetValue(parent, out var row))
                return false;
            if (!row.IsExpanded)
                return false;
            parent = row.ParentRelativePath;
        }
        return true;
    }

    private static AssetRowViewModel FindNearestVisibleAncestor(
        AssetRowViewModel folder,
        IReadOnlyDictionary<string, AssetRowViewModel> byPath)
    {
        var parent = folder.ParentRelativePath;
        while (parent.Length > 0)
        {
            if (!byPath.TryGetValue(parent, out var row))
                break;
            if (IsVisibleUnderExpandedAncestors(row, byPath))
                return row;
            parent = row.ParentRelativePath;
        }
        return byPath[string.Empty];
    }

    private void ExpandAncestors(AssetRowViewModel folder)
    {
        var byPath = _allFolders.ToDictionary(
            item => item.RelativePath, StringComparer.OrdinalIgnoreCase);
        var parent = folder.ParentRelativePath;
        while (parent.Length > 0)
        {
            if (!byPath.TryGetValue(parent, out var row))
                break;
            row.IsExpanded = true;
            parent = row.ParentRelativePath;
        }
        RefreshVisibleFolders();
    }

    public void Activate(AssetCardViewModel card)
    {
        if (!card.IsFolder)
            return;

        // A result card from a global search must leave search mode before the
        // selected folder can drive the grid; otherwise the double-click appears
        // to do nothing.
        if (!string.IsNullOrEmpty(SearchText))
            SearchText = string.Empty;
        SelectFolder(card.FullPath);
    }

    /// <summary>
    /// Imports supported files into the asset root and rebuilds the projection.
    /// Unsupported files are reported and never create a card.
    /// </summary>
    public int Import(IEnumerable<string> sourcePaths)
    {
        if (!HasRoot)
        {
            ImportMessage = NovaStrings.Get("assets.import.no-root");
            return 0;
        }

        var imported = 0;
        var errors = new List<string>();
        _suppressCatalogChanged = true;
        try
        {
            foreach (var source in sourcePaths)
            {
                var result = _catalog.Import(source);
                if (result.Success)
                {
                    imported++;
                }
                else if (result.Error is { Length: > 0 } error)
                {
                    errors.Add(error);
                }
            }
        }
        finally
        {
            _suppressCatalogChanged = false;
        }

        Rebuild();
        ImportMessage = WithIndexWarning(errors.Count == 0
            ? NovaStrings.Format("assets.import.done", imported)
            : NovaStrings.Format("assets.import.failed", imported, errors[0]));
        return imported;
    }

    /// <summary>
    /// Imports into the current folder, updates progress between files, then
    /// rescans and selects the first imported asset. File copies run off the UI
    /// thread so a large import does not freeze the panel.
    /// </summary>
    public async Task<int> ImportAsync(IEnumerable<string> sourcePaths)
    {
        if (!HasRoot)
        {
            ImportMessage = NovaStrings.Get("assets.import.no-root");
            return 0;
        }

        var sources = sourcePaths.Where(path => !string.IsNullOrWhiteSpace(path)).ToArray();
        if (sources.Length == 0)
            return 0;

        var folder = SelectedFolder?.RelativePath ?? string.Empty;
        IsImporting = true;
        ImportProgress = 0d;
        ImportStatus = NovaStrings.Format("assets.import.progress", 0, sources.Length);
        var imported = 0;
        var errors = new List<string>();
        var importedPaths = new List<string>();

        try
        {
            _suppressCatalogChanged = true;
            try
            {
                for (var index = 0; index < sources.Length; index++)
                {
                    var source = sources[index];
                    var name = Path.GetFileName(source);
                    var destination = string.IsNullOrEmpty(folder)
                        ? name
                        : folder.Replace('\\', '/').TrimEnd('/') + "/" + name;
                    var result = await _catalog.ImportAsync(source, destination);
                    if (result.Success)
                    {
                        imported++;
                        if (result.Asset is { } asset)
                            importedPaths.Add(asset.RelativePath);
                    }
                    else if (result.Error is { Length: > 0 } error)
                    {
                        errors.Add(error);
                    }

                    ImportProgress = (double)(index + 1) / sources.Length;
                    ImportStatus = NovaStrings.Format(
                        "assets.import.progress", index + 1, sources.Length);
                }
            }
            finally
            {
                _suppressCatalogChanged = false;
            }

            await RebuildAsync();
            var first = importedPaths.FirstOrDefault(
                path => Cards.Any(card => string.Equals(
                    card.RelativePath, path, StringComparison.OrdinalIgnoreCase)));
            if (first is not null)
            {
                var card = Cards.FirstOrDefault(item => string.Equals(
                    item.RelativePath, first, StringComparison.OrdinalIgnoreCase));
                if (card is not null)
                    SelectCard(card);
            }
        }
        finally
        {
            IsImporting = false;
            ImportProgress = 0d;
            ImportStatus = string.Empty;
        }

        ImportMessage = WithIndexWarning(errors.Count == 0
            ? NovaStrings.Format("assets.import.done", imported)
            : NovaStrings.Format("assets.import.failed", imported, errors[0]));
        return imported;
    }

    private string WithIndexWarning(string message)
        => _catalog.LastIndexError is { Length: > 0 } warning
            ? message + " · " + NovaStrings.Format("assets.index.warning", warning)
            : message;

    public AssetBrowserState CaptureState() => new()
    {
        SearchText = SearchText,
        FolderPath = SelectedFolder?.RelativePath ?? string.Empty,
        Zoom = Zoom,
        SortMode = _sortMode.ToString(),
    };

    public void ApplyState(AssetBrowserState state)
    {
        ArgumentNullException.ThrowIfNull(state);
        _pendingFolderPath = state.FolderPath ?? string.Empty;
        _sortMode = Enum.TryParse<AssetSortMode>(
            state.SortMode, ignoreCase: true, out var sortMode)
            ? sortMode
            : AssetSortMode.Name;
        _selectedSortOption = SortOptions.FirstOrDefault(
            option => option.Mode == _sortMode) ?? SortOptions[0];
        Raise(nameof(SelectedSortOption));
        Raise(nameof(SortSummary));
        Zoom = state.Zoom;
        SearchText = state.SearchText ?? string.Empty;
    }

    /// <summary>
    /// Moves one asset into a folder while keeping its GUID. When the shell
    /// attaches a workspace handler, the move also rewrites scene references in
    /// one undo transaction; without a handler (headless browser tests) only the
    /// catalog file/index move happens.
    /// </summary>
    public bool MoveAsset(string relativePath, string targetFolderRelative)
    {
        if (MoveGuard?.Invoke(relativePath) is { Length: > 0 } rejected)
        {
            ImportMessage = NovaStrings.Format("assets.move.rejected", rejected);
            return false;
        }

        var record = _catalog.FindByRelativePath(relativePath);
        if (record is null)
        {
            ImportMessage = NovaStrings.Get("assets.move.unknown");
            return false;
        }

        var name = Path.GetFileName(record.RelativePath);
        var destination = string.IsNullOrEmpty(targetFolderRelative)
            ? name
            : targetFolderRelative.Replace('\\', '/').TrimEnd('/') + "/" + name;
        if (destination == record.RelativePath)
        {
            ImportMessage = NovaStrings.Format("assets.move.done", destination);
            return true;
        }

        _suppressCatalogChanged = true;
        try
        {
            if (MoveHandler is { } handler)
            {
                var result = handler(_catalog, record.RelativePath, destination);
                if (!result.Success)
                {
                    ImportMessage = result.Message is { Length: > 0 } reason
                        ? NovaStrings.Format("assets.move.rejected", reason)
                        : NovaStrings.Format("assets.move.failed", destination);
                    return false;
                }
            }
            else if (!_catalog.Move(record, destination))
            {
                ImportMessage = NovaStrings.Format("assets.move.failed", destination);
                return false;
            }
        }
        finally
        {
            _suppressCatalogChanged = false;
        }

        Rebuild();
        ImportMessage = WithIndexWarning(
            NovaStrings.Format("assets.move.done", destination));
        return true;
    }

    /// <summary>
    /// Host hook for the cross-domain move. The shell binds it to
    /// <c>EditorWorkspace.MoveAsset</c> so scene references are rewritten atomically.
    /// </summary>
    public Func<AssetCatalog, string, string, CommandResult>? MoveHandler { get; set; }

    /// <summary>
    /// Host guard for files whose ownership extends beyond the asset catalog
    /// (active scene, manifest, prefab source). Returns a localized reason or
    /// null when the move is safe.
    /// </summary>
    public Func<string, string?>? MoveGuard { get; set; }

    private void RefreshCards()
    {
        Cards.Clear();
        if (!HasRoot)
        {
            SelectCard(null);
            RaiseCardState();
            return;
        }

        var search = SearchText.Trim();
        var next = new List<AssetCardViewModel>();
        if (search.Length > 0)
        {
            // A search spans the whole tree; the relative path is shown on each
            // card so a match keeps its context.
            next.AddRange(EnumerateCards(RootPath, RootPath, search, recurse: true));
        }
        else
        {
            var folder = SelectedFolder ?? Folders.FirstOrDefault();
            if (folder is not null)
                next.AddRange(EnumerateCards(RootPath, folder.FullPath, search, recurse: false));
        }

        var ordered = next
            .OrderByDescending(card => card.IsFolder)
            .ThenBy(
                card => _sortMode switch
                {
                    AssetSortMode.Kind => card.KindLabel,
                    AssetSortMode.Size => (card.Record?.Size ?? 0).ToString(
                        "D20", System.Globalization.CultureInfo.InvariantCulture),
                    _ => card.Name,
                },
                StringComparer.OrdinalIgnoreCase)
            .ThenBy(card => card.Name, StringComparer.OrdinalIgnoreCase);
        foreach (var card in ordered)
            Cards.Add(card);

        if (_selectedCard is not null && !Cards.Contains(_selectedCard))
            SelectCard(null);
        RaiseCardState();
    }

    private void RaiseCardState()
    {
        Raise(nameof(FooterText));
        Raise(nameof(EmptyText));
        Raise(nameof(HasCards));
        Raise(nameof(IsEmptyStateVisible));
    }

    private void OnCatalogChanged(object? sender, EventArgs e)
    {
        if (_suppressCatalogChanged || IsScanning)
            return;
        if (!Dispatcher.UIThread.CheckAccess())
        {
            Dispatcher.UIThread.Post(ProjectFromCatalog);
            return;
        }
        ProjectFromCatalog();
    }

    private IEnumerable<AssetRowViewModel> EnumerateFolders(
        string path,
        string relativeRoot,
        int depth)
    {
        IEnumerable<string> folders;
        try
        {
            folders = Directory
                .EnumerateDirectories(path)
                .Order(StringComparer.OrdinalIgnoreCase)
                .ToArray();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            yield break;
        }

        foreach (var child in folders)
        {
            var name = Path.GetFileName(child);
            var relative = string.IsNullOrEmpty(relativeRoot)
                ? name
                : relativeRoot + "/" + name;
            if (!AssetPathPolicy.IsVisibleRelative(relative)
                || !AssetPathPolicy.IsSafeFullPath(RootPath, child, out _))
            {
                continue;
            }

            bool hasChildren;
            try
            {
                hasChildren = Directory.EnumerateDirectories(child).Any();
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
            {
                hasChildren = false;
            }

            yield return new AssetRowViewModel(
                name,
                child,
                relative,
                depth,
                isFolder: true,
                NovaIconKind.Folder,
                parentRelativePath: relativeRoot,
                hasChildren: hasChildren);

            foreach (var nested in EnumerateFolders(child, relative, depth + 1))
                yield return nested;
        }
    }

    private IEnumerable<AssetCardViewModel> EnumerateCards(
        string root,
        string path,
        string search,
        bool recurse)
    {
        IEnumerable<string> folders;
        IEnumerable<string> files;
        try
        {
            folders = Directory
                .EnumerateDirectories(path)
                .Order(StringComparer.OrdinalIgnoreCase)
                .ToArray();
            files = Directory
                .EnumerateFiles(path)
                .Order(StringComparer.OrdinalIgnoreCase)
                .ToArray();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            yield break;
        }

        foreach (var child in folders)
        {
            var name = Path.GetFileName(child);
            var relative = Relative(root, child);
            if (!AssetPathPolicy.IsVisibleRelative(relative)
                || !AssetPathPolicy.IsSafeFullPath(root, child, out _))
            {
                continue;
            }

            if (search.Length == 0 || name.Contains(search, StringComparison.OrdinalIgnoreCase))
            {
                yield return new AssetCardViewModel(
                    name,
                    child,
                    relative,
                    isFolder: true,
                    NovaIconKind.Folder);
            }

            if (recurse)
            {
                foreach (var nested in EnumerateCards(root, child, search, recurse: true))
                    yield return nested;
            }
        }

        foreach (var file in files)
        {
            var name = Path.GetFileName(file);
            if (search.Length > 0 && !name.Contains(search, StringComparison.OrdinalIgnoreCase))
                continue;

            var relative = Relative(root, file);
            if (!AssetPathPolicy.IsVisibleRelative(relative)
                || !AssetPathPolicy.IsSafeFullPath(root, file, out _))
            {
                continue;
            }

            var record = _catalog.FindByRelativePath(relative) ?? _catalog.Ensure(relative);
            yield return new AssetCardViewModel(
                name,
                file,
                relative,
                isFolder: false,
                IconFor(file),
                record);
        }
    }

    private static string Relative(string root, string path)
        => path.StartsWith(root, StringComparison.OrdinalIgnoreCase)
            ? path[root.Length..].TrimStart(Path.DirectorySeparatorChar)
            : Path.GetFileName(path);

    private static NovaIconKind IconFor(string path)
    {
        if (path.EndsWith(".material.json", StringComparison.OrdinalIgnoreCase))
            return NovaIconKind.Grid;

        return Path.GetExtension(path).ToLowerInvariant() switch
        {
            ".png" or ".jpg" or ".jpeg" or ".bmp" or ".tga" or ".gif" => NovaIconKind.Image,
            ".lua" or ".cs" or ".py" or ".js" or ".wasm" => NovaIconKind.Script,
            ".wav" or ".ogg" or ".mp3" or ".flac" => NovaIconKind.Audio,
            ".scene" => NovaIconKind.Scene,
            ".prefab" => NovaIconKind.Entity,
            ".obj" or ".gltf" or ".glb" => NovaIconKind.Entity,
            ".mat" or ".material" => NovaIconKind.Grid,
            ".glsl" or ".frag" or ".vert" or ".shader" or ".comp" => NovaIconKind.Grid,
            _ => NovaIconKind.File,
        };
    }
}

/// <summary>One folder row in the flattened tree.</summary>
public sealed class AssetRowViewModel : ObservableObject
{
    public AssetRowViewModel(
        string name,
        string fullPath,
        string relativePath,
        int depth,
        bool isFolder,
        NovaIconKind icon,
        string parentRelativePath = "",
        bool hasChildren = false)
    {
        Name = name;
        FullPath = fullPath;
        RelativePath = relativePath;
        Depth = depth;
        IsFolder = isFolder;
        Icon = icon;
        ParentRelativePath = parentRelativePath;
        HasChildren = hasChildren;
    }

    public string Name { get; }
    public string FullPath { get; }
    public string RelativePath { get; }
    public int Depth { get; }
    public bool IsFolder { get; }
    public NovaIconKind Icon { get; }
    public string ParentRelativePath { get; }
    public bool HasChildren { get; }

    private bool _isExpanded = true;

    public bool IsExpanded
    {
        get => _isExpanded;
        set
        {
            if (Set(ref _isExpanded, value))
            {
                Raise(nameof(ExpandIcon));
                Raise(nameof(ExpandAutomationName));
            }
        }
    }

    public NovaIconKind ExpandIcon
        => IsExpanded ? NovaIconKind.ChevronDown : NovaIconKind.ChevronRight;

    public string ExpandAutomationName => IsExpanded
        ? NovaStrings.Format("assets.folder.collapse", Name)
        : NovaStrings.Format("assets.folder.expand", Name);

    /// <summary>Left inset for the row: 12 DIP per level, the same guide step as the outliner.</summary>
    public Avalonia.Thickness Indent => new(Depth * 12d, 0, 0, 0);

    public string AutomationName => IsFolder
        ? NovaStrings.Format("assets.automation.folder", Name, Depth)
        : NovaStrings.Format("assets.automation.file", Name, Depth);
}

/// <summary>One grid card: a folder or a file, with its drag payload.</summary>
public sealed class AssetCardViewModel : ObservableObject
{
    private bool _isSelected;

    public AssetCardViewModel(
        string name,
        string fullPath,
        string relativePath,
        bool isFolder,
        NovaIconKind icon,
        AssetRecord? record = null)
    {
        Name = name;
        FullPath = fullPath;
        RelativePath = relativePath;
        IsFolder = isFolder;
        Icon = icon;
        Record = record;
    }

    public string Name { get; }
    public string FullPath { get; }
    public string RelativePath { get; }
    public bool IsFolder { get; }
    public NovaIconKind Icon { get; }
    public AssetRecord? Record { get; }

    public Guid AssetId => Record?.Id ?? Guid.Empty;

    public bool IsSelected
    {
        get => _isSelected;
        set => Set(ref _isSelected, value);
    }

    public string KindLabel => IsFolder
        ? NovaStrings.Get("assets.kind.folder")
        : Path.GetExtension(Name).TrimStart('.').ToUpperInvariant();

    public string SizeText => Record is { Size: > 0 } record
        ? FormatBytes(record.Size)
        : string.Empty;

    public bool HasSize => Record is { Size: > 0 };

    public bool IsImage => Record?.Kind == AssetKind.Image;

    public string? ThumbnailPath => IsImage ? FullPath : null;

    public bool HasMissingDependencies
        => Record is { MissingDependencies.Count: > 0 };

    public string DependencyText => Record is { MissingDependencies.Count: > 0 } record
        ? NovaStrings.Format("assets.missing-deps", record.MissingDependencies.Count)
        : string.Empty;

    public string DragPayload => AssetBrowserViewModel.DragFormat + ":" + RelativePath;

    private static string FormatBytes(long bytes)
        => bytes switch
        {
            >= 1024 * 1024 => (bytes / (1024d * 1024d)).ToString(
                "0.#", CultureInfo.InvariantCulture) + " MB",
            >= 1024 => (bytes / 1024d).ToString(
                "0.#", CultureInfo.InvariantCulture) + " KB",
            _ => bytes.ToString(CultureInfo.InvariantCulture) + " B",
        };

    public string AutomationName => NovaStrings.Format(
        IsFolder ? "assets.automation.folder" : "assets.automation.file",
        Name,
        0);
}

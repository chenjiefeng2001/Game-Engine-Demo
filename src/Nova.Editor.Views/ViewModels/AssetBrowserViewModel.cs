using System.Collections.ObjectModel;
using Nova.Editor.Services.Assets;
using Nova.UI;
using Nova.UI.Avalonia.Icons;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.ViewModels;

/// <summary>
/// Read-only asset browser projection over the repository's <c>assets/</c>
/// folder: a folder tree for navigation plus a responsive card grid with search
/// and zoom. Cards publish a text drag payload (<see cref="DragFormat"/>); no
/// drop target exists in the editor yet, so the browser never mutates disk.
/// </summary>
public sealed class AssetBrowserViewModel : ObservableObject
{
    public const string DragFormat = "nova/asset-path";

    private static readonly string[] EmptyRoots = [];

    private readonly string[] _roots;
    private readonly AssetCatalog _catalog;

    private string _searchText = string.Empty;
    private double _zoom = 1d;
    private AssetRowViewModel? _selectedFolder;
    private AssetCardViewModel? _selectedCard;
    private AssetPreviewViewModel? _preview;
    private string _importMessage = string.Empty;

    public AssetBrowserViewModel()
        : this(TryLocateRepositoryAssets())
    {
    }

    public AssetBrowserViewModel(string? assetsRoot)
    {
        RootPath = assetsRoot ?? string.Empty;
        _roots = assetsRoot is null ? EmptyRoots : [assetsRoot];
        _catalog = new AssetCatalog(RootPath);
        Rebuild();
    }

    public string RootPath { get; }

    public AssetCatalog Catalog => _catalog;

    public bool HasRoot => RootPath.Length > 0;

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
            RefreshCards();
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

    public double TileHeight => 30d * Zoom;

    public string FooterText => NovaStrings.Format(
        "assets.footer",
        Cards.Count(card => !card.IsFolder),
        Cards.Count(card => card.IsFolder));

    public string EmptyText => HasRoot
        ? NovaStrings.Get("assets.empty.filter")
        : NovaStrings.Get("assets.empty");

    public void Rebuild()
    {
        var previous = SelectedFolder?.FullPath;
        var previousCard = _selectedCard?.RelativePath;
        Folders.Clear();
        Cards.Clear();

        if (!HasRoot)
        {
            SelectCard(null);
            Raise(nameof(FooterText));
            return;
        }

        _catalog.Rebuild();

        var root = new AssetRowViewModel(
            Path.GetFileName(RootPath.TrimEnd(Path.DirectorySeparatorChar)),
            RootPath,
            relativePath: string.Empty,
            depth: 0,
            isFolder: true,
            NovaIconKind.Folder);
        Folders.Add(root);

        foreach (var row in EnumerateFolders(RootPath, root.Name, 1))
            Folders.Add(row);

        _selectedFolder = previous is null
            ? root
            : Folders.FirstOrDefault(folder => string.Equals(
                  folder.FullPath, previous, StringComparison.OrdinalIgnoreCase)) ?? root;
        Raise(nameof(SelectedFolder));
        RefreshCards();

        if (previousCard is not null)
        {
            var restored = Cards.FirstOrDefault(card => string.Equals(
                card.RelativePath, previousCard, StringComparison.OrdinalIgnoreCase));
            if (restored is not null)
                SelectCard(restored);
        }
    }

    /// <summary>
    /// Selects one card and resolves its preview from the real asset catalog.
    /// Selection is display-only; it never mutates disk or the scene.
    /// </summary>
    public void SelectCard(AssetCardViewModel? card)
    {
        if (ReferenceEquals(_selectedCard, card))
            return;

        if (_selectedCard is not null)
            _selectedCard.IsSelected = false;
        _selectedCard = card;
        if (_selectedCard is not null)
            _selectedCard.IsSelected = true;

        Preview = card?.Record is { } record
            ? new AssetPreviewViewModel(_catalog.Preview(record))
            : null;

        Raise(nameof(SelectedCard));
    }

    /// <summary>Folder selection from either the tree or a folder card.</summary>
    public void SelectFolder(string fullPath)
    {
        var match = Folders.FirstOrDefault(folder => string.Equals(
            folder.FullPath, fullPath, StringComparison.OrdinalIgnoreCase));
        if (match is not null)
            SelectedFolder = match;
    }

    public void Activate(AssetCardViewModel card)
    {
        if (card.IsFolder)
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

        Rebuild();
        ImportMessage = errors.Count == 0
            ? NovaStrings.Format("assets.import.done", imported)
            : NovaStrings.Format("assets.import.failed", imported, errors[0]);
        return imported;
    }

    /// <summary>
    /// Moves one asset into a folder while keeping its GUID. When the shell
    /// attaches a workspace handler, the move also rewrites scene references in
    /// one undo transaction; without a handler (headless browser tests) only the
    /// catalog file/index move happens.
    /// </summary>
    public bool MoveAsset(string relativePath, string targetFolderRelative)
    {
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

        if (MoveHandler is { } handler)
        {
            var result = handler(_catalog, record.RelativePath, destination);
            if (!result.Success)
            {
                ImportMessage = result.Message is { Length: > 0 } reason
                    ? NovaStrings.Format("assets.move.failed", reason)
                    : NovaStrings.Format("assets.move.failed", destination);
                return false;
            }
        }
        else if (!_catalog.Move(record, destination))
        {
            ImportMessage = NovaStrings.Format("assets.move.failed", destination);
            return false;
        }

        Rebuild();
        ImportMessage = NovaStrings.Format("assets.move.done", destination);
        return true;
    }

    /// <summary>
    /// Host hook for the cross-domain move. The shell binds it to
    /// <c>EditorWorkspace.MoveAsset</c> so scene references are rewritten atomically.
    /// </summary>
    public Func<AssetCatalog, string, string, CommandResult>? MoveHandler { get; set; }

    private void RefreshCards()
    {
        Cards.Clear();
        if (!HasRoot)
        {
            Raise(nameof(FooterText));
            return;
        }

        var search = SearchText.Trim();
        if (search.Length > 0)
        {
            // A search spans the whole tree; the relative path is shown on each
            // card so a match keeps its context.
            foreach (var card in EnumerateCards(RootPath, RootPath, search, recurse: true))
                Cards.Add(card);
        }
        else
        {
            var folder = SelectedFolder ?? Folders.FirstOrDefault();
            if (folder is not null)
            {
                foreach (var card in EnumerateCards(RootPath, folder.FullPath, search, recurse: false))
                    Cards.Add(card);
            }
        }

        Raise(nameof(FooterText));
        Raise(nameof(EmptyText));
    }

    private static IEnumerable<AssetRowViewModel> EnumerateFolders(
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
            var relative = Path.Combine(relativeRoot, name);
            yield return new AssetRowViewModel(
                name,
                child,
                relative,
                depth,
                isFolder: true,
                NovaIconKind.Folder);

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
            if (search.Length == 0 || name.Contains(search, StringComparison.OrdinalIgnoreCase))
            {
                yield return new AssetCardViewModel(
                    name,
                    child,
                    Relative(root, child),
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
        => Path.GetExtension(path).ToLowerInvariant() switch
        {
            ".png" or ".jpg" or ".jpeg" or ".bmp" or ".tga" or ".gif" => NovaIconKind.Image,
            ".lua" or ".cs" or ".py" or ".js" => NovaIconKind.Script,
            ".wav" or ".ogg" or ".mp3" or ".flac" => NovaIconKind.Audio,
            ".scene" or ".json" => NovaIconKind.Scene,
            ".prefab" => NovaIconKind.Entity,
            ".glsl" or ".frag" or ".vert" or ".shader" => NovaIconKind.Grid,
            _ => NovaIconKind.File,
        };

    private static string? TryLocateRepositoryAssets()
    {
        var directory = new DirectoryInfo(AppContext.BaseDirectory);
        while (directory is not null)
        {
            if (File.Exists(Path.Combine(directory.FullName, "Nova.sln")))
            {
                var assets = Path.Combine(directory.FullName, "assets");
                return Directory.Exists(assets) ? assets : null;
            }

            directory = directory.Parent;
        }

        return null;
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
        NovaIconKind icon)
    {
        Name = name;
        FullPath = fullPath;
        RelativePath = relativePath;
        Depth = depth;
        IsFolder = isFolder;
        Icon = icon;
    }

    public string Name { get; }
    public string FullPath { get; }
    public string RelativePath { get; }
    public int Depth { get; }
    public bool IsFolder { get; }
    public NovaIconKind Icon { get; }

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

    public string DragPayload => AssetBrowserViewModel.DragFormat + ":" + RelativePath;

    public string AutomationName => NovaStrings.Format(
        IsFolder ? "assets.automation.folder" : "assets.automation.file",
        Name,
        0);
}

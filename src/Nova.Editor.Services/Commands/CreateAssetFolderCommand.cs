using Nova.Editor.Services.Assets;
using Nova.UI;

namespace Nova.Editor.Services.Commands;

/// <summary>Undoable creation of one empty folder inside the asset root.</summary>
public sealed class CreateAssetFolderCommand : IUndoableCommand
{
    private readonly AssetCatalog _catalog;
    private readonly string _relativePath;
    private readonly string _fullPath;
    private readonly Guid _contextId;
    private bool _created;

    public CreateAssetFolderCommand(
        AssetCatalog catalog,
        string relativePath,
        Guid contextId = default)
    {
        _catalog = catalog ?? throw new ArgumentNullException(nameof(catalog));
        ArgumentException.ThrowIfNullOrWhiteSpace(relativePath);
        _relativePath = relativePath.Replace('\\', '/').Trim('/');
        _fullPath = Path.Combine(catalog.RootPath, _relativePath);
        _contextId = contextId;
    }

    public UiId Id => new("editor.create-asset-folder");
    public string Label => $"Create asset folder {_relativePath}";
    public Guid ContextId => _contextId;
    public string RelativePath => _relativePath;

    public bool CanExecute()
        => _catalog.HasRoot
           && !File.Exists(_fullPath)
           && !Directory.Exists(_fullPath);

    public bool CanUndo() => _created;

    public void Execute()
    {
        if (!_catalog.CreateFolder(_relativePath, out var error))
            throw new InvalidOperationException(error ?? "could not create asset folder");
        _created = true;
    }

    public void Undo()
    {
        if (!_created)
            return;

        if (Directory.Exists(_fullPath)
            && !Directory.EnumerateFileSystemEntries(_fullPath).Any())
        {
            Directory.Delete(_fullPath);
        }

        _created = false;
        _catalog.NotifyChanged();
    }
}

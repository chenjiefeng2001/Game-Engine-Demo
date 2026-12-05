using Nova.Editor.Services.Assets;
using Nova.UI;

namespace Nova.Editor.Services.Commands;

/// <summary>
/// Moves one asset into the hidden .nova trash instead of deleting bytes, so
/// undo can restore the exact GUID and file. References are validated before
/// the command is created; a referenced asset never reaches disk deletion.
/// </summary>
public sealed class DeleteAssetCommand : IUndoableCommand
{
    private readonly AssetCatalog _catalog;
    private readonly AssetRecord _record;
    private readonly string _relativePath;
    private readonly string _trashPath;
    private readonly Guid _contextId;
    private bool _moved;

    public DeleteAssetCommand(
        AssetCatalog catalog,
        AssetRecord record,
        Guid contextId = default)
    {
        _catalog = catalog ?? throw new ArgumentNullException(nameof(catalog));
        _record = record ?? throw new ArgumentNullException(nameof(record));
        ArgumentException.ThrowIfNullOrWhiteSpace(record.RelativePath);
        _contextId = contextId;

        _relativePath = record.RelativePath;
        var name = Path.GetFileName(record.RelativePath);
        _trashPath = Path.Combine(
            catalog.RootPath,
            AssetPathPolicy.InternalDirectory,
            "trash",
            record.Id.ToString("N"),
            name);
    }

    public UiId Id => new("editor.delete-asset");
    public string Label => $"Delete asset {_relativePath}";
    public Guid ContextId => _contextId;
    public string RelativePath => _relativePath;
    public string TrashPath => _trashPath;

    public bool CanExecute()
        => _record.Exists && File.Exists(_record.FullPath);

    public bool CanUndo() => _moved;

    public void Execute()
    {
        if (!CanExecute())
            throw new InvalidOperationException(
                $"could not delete '{_relativePath}': source file is missing");

        Directory.CreateDirectory(Path.GetDirectoryName(_trashPath)!);
        File.Move(_record.FullPath, _trashPath);
        _moved = true;
        _catalog.RemoveRecord(_record);
        _record.Exists = false;
        _record.Status = "deleted";
    }

    public void Undo()
    {
        if (!_moved)
            return;

        Directory.CreateDirectory(Path.GetDirectoryName(_record.FullPath)!);
        File.Move(_trashPath, _record.FullPath);
        _record.Exists = true;
        _record.Status = null;
        _record.FullPath = Path.Combine(_catalog.RootPath, _relativePath);
        _catalog.RestoreRecord(_record);
        _moved = false;
    }
}

using Nova.Editor.Services.Model;

namespace Nova.Editor.Services.Assets;

/// <summary>
/// Pure asset-kind to component-contract routing used by assignment and entity
/// creation. Kept outside EditorWorkspace so UI capability gates and command
/// routing cannot drift.
/// </summary>
public static class WorkspaceAssetRouting
{
    public static bool TryRouteAssetKind(
        AssetKind kind,
        out string componentType,
        out string key)
    {
        switch (kind)
        {
            case AssetKind.Image:
                componentType = SceneComponentTypes.Sprite;
                key = "sprite.asset";
                return true;
            case AssetKind.Mesh:
                componentType = SceneComponentTypes.Mesh;
                key = "mesh.asset";
                return true;
            case AssetKind.Script:
            case AssetKind.Wasm:
                componentType = SceneComponentTypes.Script;
                key = "script.asset";
                return true;
            case AssetKind.Material:
                // Material binds to the entity's Mesh contract; it does not
                // create a standalone entity and cannot replace mesh.asset.
                componentType = SceneComponentTypes.Mesh;
                key = "mesh.material";
                return true;
            default:
                componentType = string.Empty;
                key = string.Empty;
                return false;
        }
    }

    public static string SafeFullPath(string path)
    {
        try
        {
            return Path.GetFullPath(path);
        }
        catch (Exception ex) when (ex is ArgumentException or NotSupportedException
                                       or PathTooLongException)
        {
            return path;
        }
    }
}

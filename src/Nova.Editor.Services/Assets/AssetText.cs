using Nova.UI.Core.Localization;

namespace Nova.Editor.Services.Assets;

/// <summary>
/// Keyword-to-catalog bridge for model-level asset text. Keeping the switch
/// here avoids constructing catalog keys dynamically (and keeps the coverage
/// test able to see every literal).
/// </summary>
internal static class AssetText
{
    public static string Kind(AssetKind kind) => kind switch
    {
        AssetKind.Folder => NovaStrings.Get("assets.kind.folder"),
        AssetKind.Image => NovaStrings.Get("assets.kind.image"),
        AssetKind.Mesh => NovaStrings.Get("assets.kind.mesh"),
        AssetKind.Scene => NovaStrings.Get("assets.kind.scene"),
        AssetKind.Shader => NovaStrings.Get("assets.kind.shader"),
        AssetKind.Audio => NovaStrings.Get("assets.kind.audio"),
        AssetKind.Material => NovaStrings.Get("assets.kind.material"),
        AssetKind.Script => NovaStrings.Get("assets.kind.script"),
        AssetKind.Code => NovaStrings.Get("assets.kind.code"),
        AssetKind.Wasm => NovaStrings.Get("assets.kind.wasm"),
        AssetKind.Prefab => NovaStrings.Get("assets.kind.prefab"),
        _ => NovaStrings.Get("assets.kind.unknown"),
    };

    public static string Bytes(long size)
        => NovaStrings.Format("assets.preview.bytes", size);

    public static string Unsupported(string path)
        => string.IsNullOrEmpty(Path.GetExtension(path))
            ? NovaStrings.Get("assets.error.no-extension")
            : NovaStrings.Format(
                "assets.error.unsupported", Path.GetExtension(path));
}

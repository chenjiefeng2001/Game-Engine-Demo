using Avalonia.Input;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Views.Viewport;

/// <summary>
/// One entry in the viewport tool registry. The four built-in transform tools
/// carry a <see cref="Transform"/> kind, so activating them reuses the existing
/// gizmo state. Extension tools leave <see cref="Transform"/> null and provide
/// an <see cref="Activate"/> callback; the registry then owns discovery,
/// shortcut dispatch and toolbar placement instead of the shell hard-coding a
/// fixed enum. A descriptor never silently does nothing: it must map to a
/// transform or carry a callback.
/// </summary>
public sealed class ViewportToolDescriptor
{
    public ViewportToolDescriptor(
        string id,
        string label,
        string? tooltip = null,
        Key shortcut = Key.None,
        KeyModifiers shortcutModifiers = KeyModifiers.None,
        SceneViewportTool? transform = null,
        Action<SceneViewportViewModel>? activate = null)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(id);
        ArgumentException.ThrowIfNullOrWhiteSpace(label);
        if (transform is null && activate is null)
        {
            throw new ArgumentException(
                "A viewport tool must map to a transform or provide an Activate callback.",
                nameof(activate));
        }
        if (transform is not null && activate is not null)
        {
            throw new ArgumentException(
                "A viewport tool cannot be both a transform tool and a custom callback.",
                nameof(activate));
        }

        Id = id.Trim();
        Label = label.Trim();
        Tooltip = string.IsNullOrWhiteSpace(tooltip) ? Label : tooltip!.Trim();
        Shortcut = shortcut;
        ShortcutModifiers = shortcutModifiers;
        Transform = transform;
        Activate = activate;
    }

    public string Id { get; }

    public string Label { get; }

    public string Tooltip { get; }

    public Key Shortcut { get; }

    public KeyModifiers ShortcutModifiers { get; }

    public SceneViewportTool? Transform { get; }

    public Action<SceneViewportViewModel>? Activate { get; }

    /// <summary>True for the four tools the native gizmo can drive.</summary>
    public bool IsBuiltIn => Transform is not null;

    public bool MatchesShortcut(Key key, KeyModifiers modifiers)
        => Shortcut != Key.None
            && Shortcut == key
            && ShortcutModifiers == modifiers;
}

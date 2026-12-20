using Avalonia.Input;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Views.Viewport;

/// <summary>
/// One entry in the viewport tool registry. Every tool must either map to a
/// <see cref="Transform"/> (driving the corresponding native gizmo) or provide
/// an <see cref="Activate"/> callback — and may combine both so a plugin tool
/// can reuse a native gizmo kind while running host-side activation logic.
/// The four built-in transform tools additionally carry <see cref="IsBuiltIn"/>
/// so the registry can distinguish them from extension entries that also bind
/// a native transform.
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
        : this(id, label, tooltip, shortcut, shortcutModifiers,
               transform, activate, isBuiltIn: false)
    {
    }

    internal ViewportToolDescriptor(
        string id,
        string label,
        string? tooltip,
        Key shortcut,
        KeyModifiers shortcutModifiers,
        SceneViewportTool? transform,
        Action<SceneViewportViewModel>? activate,
        bool isBuiltIn)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(id);
        ArgumentException.ThrowIfNullOrWhiteSpace(label);
        if (transform is null && activate is null)
        {
            throw new ArgumentException(
                "A viewport tool must map to a transform or provide an Activate callback.",
                nameof(activate));
        }

        Id = id.Trim();
        Label = label.Trim();
        Tooltip = string.IsNullOrWhiteSpace(tooltip) ? Label : tooltip!.Trim();
        Shortcut = shortcut;
        ShortcutModifiers = shortcutModifiers;
        Transform = transform;
        Activate = activate;
        IsBuiltIn = isBuiltIn;
    }

    public string Id { get; }

    public string Label { get; }

    public string Tooltip { get; }

    public Key Shortcut { get; }

    public KeyModifiers ShortcutModifiers { get; }

    public SceneViewportTool? Transform { get; }

    public Action<SceneViewportViewModel>? Activate { get; }

    /// <summary>True only for the four built-in transform tools registered by CreateDefault.</summary>
    public bool IsBuiltIn { get; }

    public bool MatchesShortcut(Key key, KeyModifiers modifiers)
        => Shortcut != Key.None
            && Shortcut == key
            && ShortcutModifiers == modifiers;
}

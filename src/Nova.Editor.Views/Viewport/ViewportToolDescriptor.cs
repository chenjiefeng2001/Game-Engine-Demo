using Avalonia.Input;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Views.Viewport;

/// <summary>
/// One entry in the viewport tool registry. Every tool must map to a
/// <see cref="Transform"/> (driving the corresponding native gizmo), provide
/// an <see cref="Activate"/> callback, or expose a custom native gizmo shape /
/// pointer handler — and may combine them. v1.65 custom gizmo tools supply a
/// <see cref="Gizmo"/> shape (sent through op 128) and optional
/// <see cref="Pointer"/> drag semantics; the four built-in tools additionally
/// carry <see cref="IsBuiltIn"/>.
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
        Action<SceneViewportViewModel>? activate = null,
        Func<SceneViewportViewModel, ViewportToolGizmoShape?>? gizmo = null,
        Action<SceneViewportViewModel, ViewportToolPointerEvent>? pointer = null)
        : this(id, label, tooltip, shortcut, shortcutModifiers,
               transform, activate, gizmo, pointer, isBuiltIn: false)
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
        Func<SceneViewportViewModel, ViewportToolGizmoShape?>? gizmo = null,
        Action<SceneViewportViewModel, ViewportToolPointerEvent>? pointer = null,
        bool isBuiltIn = false)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(id);
        ArgumentException.ThrowIfNullOrWhiteSpace(label);
        if (transform is null && activate is null && gizmo is null && pointer is null)
        {
            throw new ArgumentException(
                "A viewport tool must map to a transform, provide an Activate callback, or supply a custom gizmo/pointer handler.",
                nameof(activate));
        }

        Id = id.Trim();
        Label = label.Trim();
        Tooltip = string.IsNullOrWhiteSpace(tooltip) ? Label : tooltip!.Trim();
        Shortcut = shortcut;
        ShortcutModifiers = shortcutModifiers;
        Transform = transform;
        Activate = activate;
        Gizmo = gizmo;
        Pointer = pointer;
        IsBuiltIn = isBuiltIn;
    }

    public string Id { get; }

    public string Label { get; }

    public string Tooltip { get; }

    public Key Shortcut { get; }

    public KeyModifiers ShortcutModifiers { get; }

    public SceneViewportTool? Transform { get; }

    public Action<SceneViewportViewModel>? Activate { get; }

    /// <summary>v1.65: optional custom native gizmo shape provider (op 128).</summary>
    public Func<SceneViewportViewModel, ViewportToolGizmoShape?>? Gizmo { get; }

    /// <summary>v1.65: optional pointer handler for custom drag semantics.</summary>
    public Action<SceneViewportViewModel, ViewportToolPointerEvent>? Pointer { get; }

    /// <summary>True only for the four built-in transform tools registered by CreateDefault.</summary>
    public bool IsBuiltIn { get; }

    public bool MatchesShortcut(Key key, KeyModifiers modifiers)
        => Shortcut != Key.None
            && Shortcut == key
            && ShortcutModifiers == modifiers;
}

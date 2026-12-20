using Avalonia.Input;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Views.Viewport;

/// <summary>
/// Ordered registry of viewport tools. The four transform tools are registered
/// at construction so the toolbar, keyboard shortcuts and programmatic
/// activation all read the same source of truth. Extensions can add further
/// tools with <see cref="Register"/>; those appear in the toolbar strip and can
/// bind their own shortcut, drive a native gizmo transform and/or run an
/// activation callback. Registration is additive and never replaces a tool
/// with an existing id, so a plugin cannot shadow a built-in.
/// </summary>
public sealed class ViewportToolRegistry
{
    private readonly List<ViewportToolDescriptor> _tools = [];

    public event EventHandler? Changed;

    public IReadOnlyList<ViewportToolDescriptor> Tools => _tools;

    public bool Register(ViewportToolDescriptor tool)
    {
        ArgumentNullException.ThrowIfNull(tool);
        if (_tools.Exists(existing => existing.Id == tool.Id))
            return false;

        _tools.Add(tool);
        Changed?.Invoke(this, EventArgs.Empty);
        return true;
    }

    public bool Unregister(string id)
    {
        var index = _tools.FindIndex(tool => tool.Id == id);
        if (index < 0)
            return false;

        _tools.RemoveAt(index);
        Changed?.Invoke(this, EventArgs.Empty);
        return true;
    }

    public ViewportToolDescriptor? Find(string id)
        => _tools.Find(tool => tool.Id == id);

    public ViewportToolDescriptor? FindByShortcut(Key key, KeyModifiers modifiers)
        => key == Key.None
            ? null
            : _tools.Find(tool => tool.MatchesShortcut(key, modifiers));

    /// <summary>
    /// The built-in registry: Select/Move/Rotate/Scale in toolbar order, with
    /// the Q/W/E/R shortcuts Blender and Nova already use. Labels and tooltips
    /// come from the shared catalog so the registry never invents UI text.
    /// </summary>
    public static ViewportToolRegistry CreateDefault()
    {
        var registry = new ViewportToolRegistry();
        registry.Register(BuiltIn("select", SceneViewportTool.Select, Key.Q));
        registry.Register(BuiltIn("move", SceneViewportTool.Move, Key.W));
        registry.Register(BuiltIn("rotate", SceneViewportTool.Rotate, Key.E));
        registry.Register(BuiltIn("scale", SceneViewportTool.Scale, Key.R));
        return registry;
    }

    private static ViewportToolDescriptor BuiltIn(
        string name, SceneViewportTool transform, Key shortcut)
        => new(
            $"viewport.tool.{name}",
            NovaStrings.Get($"viewport.tool.{name}"),
            NovaStrings.Get($"viewport.tool.{name}.tip"),
            shortcut,
            KeyModifiers.None,
            transform,
            activate: null,
            isBuiltIn: true);
}

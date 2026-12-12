namespace Nova.UI.Core.Docking;

/// <summary>
/// Built-in panel instance ids used by the default dock tree. Instance ids are
/// stable identities, never titles or array positions.
/// </summary>
public static class DockPanelIds
{
    public static readonly PanelInstanceId Hierarchy = new("editor.hierarchy");
    public static readonly PanelInstanceId Scene = new("editor.scene");
    public static readonly PanelInstanceId Inspector = new("editor.inspector");
    public static readonly PanelInstanceId Console = new("editor.console");
    public static readonly PanelInstanceId Assets = new("editor.assets");

    /// <summary>
    /// Opened on demand rather than seeded into the default tree, so existing
    /// layouts keep their five-panel baseline until the user asks for it.
    /// </summary>
    public static readonly PanelInstanceId Measurements = new("editor.measurements");

    /// <summary>
    /// Opened on demand like Measurements; shows Lua editor script output.
    /// </summary>
    public static readonly PanelInstanceId ScriptLog = new("editor.scriptlog");

    /// <summary>
    /// Opened on demand like Measurements; edit-mode animation timeline
    /// (clip selection, scrub playhead and playback transport).
    /// </summary>
    public static readonly PanelInstanceId AnimationTimeline = new("editor.animation-timeline");
}

namespace Nova.UI.Core.Layout;

/// <summary>
/// Serializable workspace shell layout. Schema v3 adds optional hidden panels
/// to tab groups; schema v5 adds persisted viewport bookmarks and the ruler
/// segment; schema v6 adds the orbit-style preference; schema v7 adds the
/// viewport display preferences (grid, overlays, render mode, navigation
/// hints) and the quad presentation layout; schema v8 stores the full list of
/// completed ruler segments (v7's single Start/End pair migrates into it);
/// schema v10 also persists the authoring 3D cursor as optional fields;
/// v1 shell fields and the v2 dock snapshot remain readable.
/// </summary>
public sealed record WorkspaceLayout
{
    public const int CurrentSchemaVersion = 10;
    public const int HiddenPanelsSchemaVersion = 3;

    /// <summary>First schema that carries the current viewport state block.</summary>
    public const int ViewportStateSchemaVersion = 7;
    public const int MinPanelWidth = 160;
    public const int MinPanelHeight = 120;
    public const int MinConsoleHeight = 80;
    public const int MaxConsoleHeight = 600;
    public const int MinWindowWidth = 800;
    public const int MinWindowHeight = 600;

    public int SchemaVersion { get; init; } = CurrentSchemaVersion;
    public double WindowWidth { get; init; } = 1280;
    public double WindowHeight { get; init; } = 800;
    public double HierarchyWidth { get; init; } = 240;
    public double InspectorWidth { get; init; } = 300;
    public double ConsoleHeight { get; init; } = 180;
    public bool ShowHierarchy { get; init; } = true;
    public bool ShowInspector { get; init; } = true;
    public bool ShowConsole { get; init; } = true;
    public string ThemeId { get; init; } = "nova.dark";

    /// <summary>Console filter/detail state; null keeps the defaults.</summary>
    public ConsoleState? Console { get; init; }

    /// <summary>Assets panel navigation/filter state; null keeps the defaults.</summary>
    public AssetBrowserState? AssetBrowser { get; init; }

    /// <summary>
    /// Camera bookmarks and the completed ruler segment; null keeps the
    /// default empty viewport authoring state.
    /// </summary>
    public ViewportWorkspaceState? Viewport { get; init; }

    /// <summary>Null means the default dock workspace.</summary>
    public DockWorkspaceSnapshot? Dock { get; init; }

    public static WorkspaceLayout Default { get; } = new();
}

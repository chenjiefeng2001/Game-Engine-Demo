namespace Nova.UI.Core.Viewport;

/// <summary>
/// The render modes the production viewport can really produce, mapped onto
/// <c>Engine::ViewMode</c> values (ABI v1.26 op 78). The list is intentionally
/// smaller than the engine enum: a mode is offered only when the native
/// renderer has the data to draw it.
/// </summary>
public static class SceneViewportRenderMode
{
    public const int Shaded = 0;      // Engine::ViewMode::Normal
    public const int Unlit = 1;       // Engine::ViewMode::Unlit
    public const int Wireframe = 2;   // Engine::ViewMode::Wireframe

    /// <summary>Display names in toolbar order; index maps to <see cref="ToViewMode"/>.</summary>
    public static IReadOnlyList<string> Names { get; } = ["Shaded", "Wireframe", "Unlit"];

    /// <summary>Maps a display name to the engine enum; unknown names stay Shaded.</summary>
    public static int ToViewMode(string? name) => name switch
    {
        "Unlit" => Unlit,
        "Wireframe" => Wireframe,
        _ => Shaded,
    };

    /// <summary>Maps an engine enum back to its display name.</summary>
    public static string ToName(int viewMode) => viewMode switch
    {
        Unlit => "Unlit",
        Wireframe => "Wireframe",
        _ => "Shaded",
    };
}

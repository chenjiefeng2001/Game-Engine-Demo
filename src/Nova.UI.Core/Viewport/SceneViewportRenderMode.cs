namespace Nova.UI.Core.Viewport;

/// <summary>
/// The render modes the production viewport can really produce, mapped onto
/// <c>Engine::ViewMode</c> values (ABI v1.26 op 78). The list is intentionally
/// smaller than the engine enum: a mode is offered only when the native
/// renderer has the data to draw it.
/// </summary>
public static class SceneViewportRenderMode
{
    public const int Shaded = 0;          // Engine::ViewMode::Normal
    public const int Unlit = 1;           // Engine::ViewMode::Unlit
    public const int Wireframe = 2;       // Engine::ViewMode::Wireframe
    public const int XRay = 4;            // Engine::ViewMode::XRay
    public const int Cavity = 5;          // Engine::ViewMode::Cavity
    public const int Normals = 10;        // Engine::ViewMode::GBuffer_Normal
    public const int Depth = 11;          // Engine::ViewMode::GBuffer_Depth
    public const int Albedo = 12;         // Engine::ViewMode::GBuffer_Albedo
    public const int Roughness = 13;      // Engine::ViewMode::GBuffer_Roughness
    public const int Metallic = 14;       // Engine::ViewMode::GBuffer_Metallic
    public const int Specular = 15;      // Engine::ViewMode::GBuffer_Specular
    public const int AmbientOcclusion = 16; // Engine::ViewMode::GBuffer_AO
    public const int LightingOnly = 20;  // Engine::ViewMode::LightingOnly
    public const int Rendered = 23;      // Engine::ViewMode::Rendered (v1.57)

    /// <summary>
    /// Display names in toolbar order; every entry is a mode the production
    /// 3D shader actually produces (the native boundary rejects the rest).
    /// </summary>
    public static IReadOnlyList<string> Names { get; } =
        ["Shaded", "Rendered", "Wireframe", "Unlit", "X-Ray", "Cavity",
         "Normals", "Depth", "Albedo", "Roughness", "Metallic", "Specular",
         "Ambient Occlusion", "Lighting Only"];

    /// <summary>
    /// True when the name maps to a mode the renderer actually produces. Used
    /// when restoring a persisted layout so a stale/unknown name falls back to
    /// Shaded instead of being sent to the native boundary.
    /// </summary>
    public static bool IsKnown(string? name)
        => name is not null && Names.Contains(name);

    /// <summary>Maps a display name to the engine enum; unknown names stay Shaded.</summary>
    public static int ToViewMode(string? name) => name switch
    {
        "Unlit" => Unlit,
        "Wireframe" => Wireframe,
        "X-Ray" => XRay,
        "Cavity" => Cavity,
        "Normals" => Normals,
        "Depth" => Depth,
        "Albedo" => Albedo,
        "Roughness" => Roughness,
        "Metallic" => Metallic,
        "Specular" => Specular,
        "Ambient Occlusion" => AmbientOcclusion,
        "Lighting Only" => LightingOnly,
        "Rendered" => Rendered,
        _ => Shaded,
    };

    /// <summary>Maps an engine enum back to its display name.</summary>
    public static string ToName(int viewMode) => viewMode switch
    {
        Unlit => "Unlit",
        Wireframe => "Wireframe",
        XRay => "X-Ray",
        Cavity => "Cavity",
        Normals => "Normals",
        Depth => "Depth",
        Albedo => "Albedo",
        Roughness => "Roughness",
        Metallic => "Metallic",
        Specular => "Specular",
        AmbientOcclusion => "Ambient Occlusion",
        LightingOnly => "Lighting Only",
        Rendered => "Rendered",
        _ => "Shaded",
    };
}

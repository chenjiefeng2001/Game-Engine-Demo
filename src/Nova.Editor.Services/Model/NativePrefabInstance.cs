using System.Text.Json;

namespace Nova.Editor.Services.Model;

/// <summary>
/// One native prefab override record, preserved with its raw JSON value so
/// integer/boolean/string typing survives a roundtrip. Native scene v2 is the
/// only producer; the managed editor never invents these records.
/// </summary>
public sealed record NativePrefabOverride(
    ulong LocalId,
    string Component,
    string Field,
    JsonElement Value);

/// <summary>
/// Native scene v2 <c>prefabInstance</c> payload. Managed prefab authoring keeps
/// its own identity model (<see cref="SceneNode.PrefabSourceId"/> +
/// template-local ids); this record preserves the native source identity and
/// override records verbatim so importing a native scene and re-saving the
/// managed document does not silently downgrade it to a legacy identity.
/// </summary>
public sealed class NativePrefabInstance
{
    public Guid PrefabId { get; init; }
    public long SourceRevision { get; init; }
    public string? SourceDigest { get; init; }
    public string? SourcePath { get; init; }
    public bool LegacySourceIdentity { get; init; }
    public string SyncState { get; init; } = "clean";

    /// <summary>Reconciliation JSON; present only for the conflict sync state.</summary>
    public JsonElement? Reconciliation { get; init; }

    public IReadOnlyList<NativePrefabOverride> Overrides { get; init; } = [];

    /// <summary>Native local id to scene entity id, in the order loaded.</summary>
    public IReadOnlyDictionary<ulong, ulong> LocalToScene { get; init; } =
        new Dictionary<ulong, ulong>();
}

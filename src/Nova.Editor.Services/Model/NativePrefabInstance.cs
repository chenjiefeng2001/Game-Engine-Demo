using System.Globalization;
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

    /// <summary>
    /// Produces an independent copy with a different override list. The managed
    /// editor treats imported native metadata as read-only: structural edits
    /// (for example removing a component that owns override records) replace
    /// the envelope on the instance root instead of mutating it in place.
    /// </summary>
    public NativePrefabInstance WithOverrides(IEnumerable<NativePrefabOverride> overrides)
    {
        ArgumentNullException.ThrowIfNull(overrides);

        var records = new List<NativePrefabOverride>();
        foreach (var record in overrides)
        {
            ArgumentNullException.ThrowIfNull(record);
            records.Add(new NativePrefabOverride(
                record.LocalId,
                record.Component,
                record.Field,
                record.Value.Clone()));
        }

        var map = new Dictionary<ulong, ulong>(LocalToScene.Count);
        foreach (var (localId, sceneId) in LocalToScene)
            map[localId] = sceneId;

        return new NativePrefabInstance
        {
            PrefabId = PrefabId,
            SourceRevision = SourceRevision,
            SourceDigest = SourceDigest,
            SourcePath = SourcePath,
            LegacySourceIdentity = LegacySourceIdentity,
            SyncState = SyncState,
            Reconciliation = Reconciliation,
            Overrides = records,
            LocalToScene = map,
        };
    }

    /// <summary>Returns a copy whose override records satisfy <paramref name="keep"/>.</summary>
    public NativePrefabInstance Prune(Func<NativePrefabOverride, bool> keep)
    {
        ArgumentNullException.ThrowIfNull(keep);
        return WithOverrides(Overrides.Where(record => keep(record)));
    }

    /// <summary>
    /// Validates the envelope's intrinsic constraints. This mirrors native
    /// scene v2 validation so an imported document cannot silently keep a
    /// malformed prefab identity. Callers that also know the scene graph should
    /// use the subtree overload below.
    /// </summary>
    public static bool TryValidate(NativePrefabInstance instance, out string? reason)
    {
        reason = null;
        if (instance is null)
            return Fail(out reason, "prefab instance metadata is missing");
        if (instance.PrefabId == Guid.Empty)
            return Fail(out reason, "prefab instance guid is empty");
        if (instance.SourceRevision < 0)
            return Fail(out reason, "prefab instance source revision is negative");
        if (instance.LocalToScene is null || instance.LocalToScene.Count == 0)
            return Fail(out reason, "prefab instance local id map is empty");

        var sceneIds = new HashSet<ulong>();
        foreach (var (localId, sceneId) in instance.LocalToScene)
        {
            if (localId == 0 || sceneId == 0)
                return Fail(out reason, "prefab instance map contains a zero id");
            if (!sceneIds.Add(sceneId))
                return Fail(out reason,
                    $"prefab instance maps scene id {sceneId.ToString(CultureInfo.InvariantCulture)} more than once");
        }

        var overrideKeys = new HashSet<string>(StringComparer.Ordinal);
        var hasOverrides = instance.Overrides is { Count: > 0 };
        if (instance.Overrides is not null)
        {
            foreach (var record in instance.Overrides)
            {
                if (record is null)
                    return Fail(out reason, "prefab instance has a null override record");
                if (record.LocalId == 0)
                    return Fail(out reason, "prefab override local id is zero");
                if (string.IsNullOrWhiteSpace(record.Component)
                    || string.IsNullOrWhiteSpace(record.Field))
                {
                    return Fail(out reason, "prefab override component/field is empty");
                }
                if (record.Value.ValueKind == JsonValueKind.Undefined)
                    return Fail(out reason, "prefab override value is missing");
                if (!instance.LocalToScene.ContainsKey(record.LocalId))
                {
                    return Fail(out reason,
                        $"prefab override local id {record.LocalId.ToString(CultureInfo.InvariantCulture)} is not mapped");
                }

                var key = record.LocalId.ToString(CultureInfo.InvariantCulture)
                          + "|" + record.Component + "|" + record.Field;
                if (!overrideKeys.Add(key))
                    return Fail(out reason, $"duplicate prefab override identity '{key}'");
            }
        }

        if (instance.SyncState is not ("clean" or "overrides" or "apply_pending"
                                       or "recovery_required" or "conflict"))
        {
            return Fail(out reason, $"prefab instance sync state '{instance.SyncState}' is invalid");
        }

        if (instance.LegacySourceIdentity)
        {
            if (!string.IsNullOrEmpty(instance.SourceDigest)
                || !string.IsNullOrEmpty(instance.SourcePath))
            {
                return Fail(out reason, "legacy prefab instance carries source identity fields");
            }
            if (hasOverrides)
                return Fail(out reason, "legacy prefab instance cannot have overrides");
            if (instance.Reconciliation is not null)
                return Fail(out reason, "legacy prefab instance cannot have reconciliation records");
        }
        else
        {
            if (!IsCanonicalDigest(instance.SourceDigest))
                return Fail(out reason, "prefab instance source digest must be 16 lowercase hex characters");
            if (!IsSafeSourcePath(instance.SourcePath))
                return Fail(out reason, "prefab instance source path is unsafe");
        }

        if (instance.Reconciliation is { } reconciliation)
        {
            if (instance.SyncState != "conflict")
                return Fail(out reason, "prefab reconciliation requires conflict state");
            if (reconciliation.ValueKind != JsonValueKind.Object)
                return Fail(out reason, "prefab reconciliation must be an object");
            if (!reconciliation.TryGetProperty("conflicts", out var conflicts)
                || conflicts.ValueKind != JsonValueKind.Array
                || conflicts.GetArrayLength() == 0)
            {
                return Fail(out reason, "prefab reconciliation conflicts are missing");
            }

            var conflictIds = new HashSet<string>(StringComparer.Ordinal);
            foreach (var conflict in conflicts.EnumerateArray())
            {
                if (conflict.ValueKind != JsonValueKind.Object
                    || !conflict.TryGetProperty("id", out var id)
                    || id.ValueKind != JsonValueKind.String
                    || string.IsNullOrWhiteSpace(id.GetString()))
                {
                    return Fail(out reason, "prefab reconciliation conflict id is invalid");
                }
                if (!conflictIds.Add(id.GetString()!))
                    return Fail(out reason, "prefab reconciliation conflict id is duplicated");
                if (!conflict.TryGetProperty("localId", out var localId)
                    || !localId.TryGetUInt64(out var mapped) || mapped == 0)
                {
                    return Fail(out reason, "prefab reconciliation conflict local id is invalid");
                }
            }
        }
        else if (instance.SyncState == "conflict")
        {
            return Fail(out reason, "prefab conflict state has no reconciliation records");
        }

        if (!hasOverrides && instance.SyncState is "overrides" or "apply_pending")
            return Fail(out reason, "prefab instance sync state expects overrides");
        if (hasOverrides && instance.SyncState == "clean")
            return Fail(out reason, "prefab instance sync state does not reflect overrides");

        reason = null;
        return true;
    }

    /// <summary>
    /// Validates the envelope against the scene graph it belongs to: the root
    /// must be mapped, every mapped entity must be inside the instance subtree,
    /// and the map must describe that subtree exactly.
    /// </summary>
    public static bool TryValidate(
        NativePrefabInstance instance,
        ulong rootSceneId,
        IReadOnlyCollection<ulong> subtreeSceneIds,
        out string? reason)
    {
        if (!TryValidate(instance, out reason))
            return false;
        if (rootSceneId == 0)
            return Fail(out reason, "prefab instance root scene id is zero");
        if (subtreeSceneIds is null)
            return Fail(out reason, "prefab instance subtree ids are missing");

        var subtree = new HashSet<ulong>(subtreeSceneIds);
        if (!subtree.Contains(rootSceneId))
            return Fail(out reason, "prefab instance root is not in the supplied subtree");
        if (subtree.Count != instance!.LocalToScene.Count)
        {
            return Fail(out reason,
                "prefab instance local id map does not match its subtree");
        }

        foreach (var sceneId in instance.LocalToScene.Values)
        {
            if (!subtree.Contains(sceneId))
            {
                return Fail(out reason,
                    $"prefab instance map escapes its root (scene id {sceneId.ToString(CultureInfo.InvariantCulture)})");
            }
        }

        reason = null;
        return true;
    }

    private static bool Fail(out string? reason, string message)
    {
        reason = message;
        return false;
    }

    private static bool IsCanonicalDigest(string? digest)
    {
        if (digest is not { Length: 16 }) return false;
        foreach (var character in digest)
        {
            if (character is not ((>= '0' and <= '9') or (>= 'a' and <= 'f')))
                return false;
        }
        return true;
    }

    private static bool IsSafeSourcePath(string? path)
        => path is { Length: > 0 }
           && path[0] is not ('/' or '\\')
           && !path.Contains("..", StringComparison.Ordinal);
}

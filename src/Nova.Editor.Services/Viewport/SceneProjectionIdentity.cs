using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using Nova.Editor.Services.Model;
using Nova.UI;

namespace Nova.Editor.Services.Viewport;

/// <summary>
/// Stable identity map between managed SceneNode UiIds and native scene ids.
/// Native ids are a deterministic SHA-256 prefix of the authoritative UiId;
/// renderer indexes and object-id tokens are never persisted identities.
/// </summary>
public sealed class SceneProjectionIdentity
{
    private readonly Dictionary<UiId, ulong> _toNative = new();
    private readonly Dictionary<ulong, UiId> _toManaged = new();

    public IReadOnlyDictionary<UiId, ulong> ToNative => _toNative;
    public IReadOnlyDictionary<ulong, UiId> ToManaged => _toManaged;

    public void Rebuild(SceneDocument document)
    {
        _toNative.Clear();
        _toManaged.Clear();
        foreach (var node in document.AllNodes())
        {
            if (ReferenceEquals(node, document.Root)) continue;
            var nativeId = FromUiId(node.Id);
            if (nativeId == 0 || !_toManaged.TryAdd(nativeId, node.Id))
                throw new InvalidOperationException(
                    $"scene projection identity collision for '{node.Id}'");
            _toNative.Add(node.Id, nativeId);
        }
    }

    public bool TryGetNativeId(UiId id, out ulong nativeId)
        => _toNative.TryGetValue(id, out nativeId);

    public bool TryGetManagedId(ulong nativeId, out UiId id)
        => _toManaged.TryGetValue(nativeId, out id);

    public static ulong FromUiId(UiId id)
    {
        const string prefix = "native.";
        if (id.Value.StartsWith(prefix, StringComparison.Ordinal) &&
            ulong.TryParse(id.Value.AsSpan(prefix.Length),
                System.Globalization.NumberStyles.HexNumber,
                System.Globalization.CultureInfo.InvariantCulture,
                out var nativeId) && nativeId != 0)
        {
            return nativeId;
        }
        var hash = SHA256.HashData(Encoding.UTF8.GetBytes("nova.scene-entity\0" + id.Value));
        var value = BinaryPrimitives.ReadUInt64BigEndian(hash);
        return value == 0 ? 1u : value;
    }
}

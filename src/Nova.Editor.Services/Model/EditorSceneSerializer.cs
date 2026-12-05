using System.Text.Json;
using Nova.UI;

namespace Nova.Editor.Services.Model;

/// <summary>
/// EC-01 managed scene persistence. This is the editor authoring model's own
/// roundtrip format, not the native SceneSerializerV1 contract: the native scene
/// format remains v2 and is untouched. The format is explicit and versioned so a
/// future migration can reject or upgrade old documents instead of guessing.
/// </summary>
public static class EditorSceneSerializer
{
    public const int CurrentFormat = 1;

    private static readonly JsonSerializerOptions Options = new()
    {
        WriteIndented = false,
        DefaultIgnoreCondition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull,
    };

    public static string Serialize(SceneDocument document)
    {
        ArgumentNullException.ThrowIfNull(document);
        return JsonSerializer.Serialize(
            new
            {
                format = CurrentFormat,
                root = ToDto(document.Root),
            },
            Options);
    }

    /// <summary>Serializes one detached subtree (used by the EC-03 prefab store).</summary>
    public static string SerializeNode(SceneNode node)
    {
        ArgumentNullException.ThrowIfNull(node);
        return JsonSerializer.Serialize(ToDto(node), Options);
    }

    public static SceneNode DeserializeNode(string json)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(json);
        using var parsed = JsonDocument.Parse(json);
        return FromDto(parsed.RootElement);
    }

    public static SceneDocument Deserialize(string json, Guid? contextId = null)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(json);

        using var parsed = JsonDocument.Parse(json);
        var root = parsed.RootElement;
        if (root.ValueKind != JsonValueKind.Object)
            throw new InvalidDataException("scene root must be an object");
        if (!root.TryGetProperty("format", out var format)
            || format.ValueKind != JsonValueKind.Number
            || !format.TryGetInt32(out var version))
        {
            throw new InvalidDataException("scene format is missing");
        }
        if (version != CurrentFormat)
            throw new InvalidDataException($"unsupported scene format {version}");
        if (!root.TryGetProperty("root", out var rootElement))
            throw new InvalidDataException("scene root node is missing");

        var node = FromDto(rootElement);
        return new SceneDocument(node, contextId);
    }

    private static object ToDto(SceneNode node) => new
    {
        id = node.Id.Value,
        name = node.Name,
        type = node.Type,
        activeSelf = node.ActiveSelf,
        components = node.Components.ToArray(),
        nativeComponents = node.NativeComponentCount > 0
            ? node.NativeComponents.ToDictionary(
                pair => pair.Key,
                pair => pair.Value.Clone(),
                StringComparer.Ordinal)
            : null,
        properties = node.Properties.ToDictionary(
            pair => pair.Key,
            pair => pair.Value,
            StringComparer.Ordinal),
        prefabSource = node.PrefabSourceId?.ToString("N"),
        prefabLocal = node.PrefabLocalId,
        prefabRevision = node.PrefabSourceRevision,
        prefabRoot = node.IsPrefabRoot ? (bool?)true : null,
        prefabDigest = node.PrefabSourceDigest,
        prefabPath = node.PrefabSourcePath,
        prefabLegacy = node.PrefabLegacySourceIdentity ? (bool?)true : null,
        prefabSyncState = node.PrefabNativeSyncState,
        prefabNativeInstance = node.NativePrefab is { } native
            ? ToNativePrefabDto(native)
            : null,
        prefabOverrides = node.PrefabOverrideCount > 0
            ? node.PrefabOverrides.ToDictionary(
                pair => pair.Key,
                pair => pair.Value,
                StringComparer.Ordinal)
            : null,
        children = node.Children.Select(ToDto).ToArray(),
    };

    private static SceneNode FromDto(JsonElement element)
    {
        if (element.ValueKind != JsonValueKind.Object)
            throw new InvalidDataException("scene node must be an object");

        var id = RequireString(element, "id");
        var name = RequireString(element, "name");
        var type = RequireString(element, "type");
        var node = new SceneNode(new UiId(id), name, type);

        if (element.TryGetProperty("activeSelf", out var activeSelf))
        {
            if (activeSelf.ValueKind is not (JsonValueKind.True or JsonValueKind.False))
                throw new InvalidDataException($"node '{id}' activeSelf must be a boolean");
            node.ActiveSelf = activeSelf.GetBoolean();
        }

        if (element.TryGetProperty("components", out var components))
        {
            if (components.ValueKind != JsonValueKind.Array)
                throw new InvalidDataException($"node '{id}' components must be an array");
            foreach (var component in components.EnumerateArray())
            {
                if (component.ValueKind != JsonValueKind.String)
                    throw new InvalidDataException($"node '{id}' component id must be a string");
                node.AttachComponent(component.GetString()!);
            }
        }

        // A legacy empty component list must not produce a schema rowless node.
        // Migrate to the same defaults a newly created node would receive; the
        // property pass below keeps any authored values intact.
        if (node.Components.Count == 0)
        {
            foreach (var component in SceneNodeSchema.DefaultComponentsFor(type))
            {
                if (node.HasComponent(component)) continue;
                node.AttachComponent(component);
                SceneNodeSchema.ApplyDefaults(node, component);
            }
        }

        if (element.TryGetProperty("nativeComponents", out var nativeComponents))
        {
            if (nativeComponents.ValueKind != JsonValueKind.Object)
                throw new InvalidDataException($"node '{id}' nativeComponents must be an object");
            foreach (var component in nativeComponents.EnumerateObject())
            {
                if (component.Value.ValueKind != JsonValueKind.Object)
                    throw new InvalidDataException(
                        $"node '{id}' native component '{component.Name}' data must be an object");
                node.SetNativeComponent(component.Name, component.Value);
            }
        }

        if (element.TryGetProperty("prefabSource", out var prefabSource)
            && prefabSource.ValueKind == JsonValueKind.String
            && Guid.TryParse(prefabSource.GetString(), out var sourceId))
        {
            node.PrefabSourceId = sourceId;
        }

        if (element.TryGetProperty("prefabLocal", out var prefabLocal)
            && prefabLocal.ValueKind == JsonValueKind.String)
        {
            node.PrefabLocalId = prefabLocal.GetString();
        }

        if (element.TryGetProperty("prefabRevision", out var prefabRevision)
            && prefabRevision.ValueKind == JsonValueKind.Number
            && prefabRevision.TryGetInt64(out var revision))
        {
            node.PrefabSourceRevision = revision;
        }

        node.IsPrefabRoot = element.TryGetProperty("prefabRoot", out var prefabRoot)
                            && prefabRoot.ValueKind == JsonValueKind.True;

        if (element.TryGetProperty("prefabDigest", out var prefabDigest)
            && prefabDigest.ValueKind == JsonValueKind.String)
        {
            node.PrefabSourceDigest = prefabDigest.GetString();
        }

        if (element.TryGetProperty("prefabPath", out var prefabPath)
            && prefabPath.ValueKind == JsonValueKind.String)
        {
            node.PrefabSourcePath = prefabPath.GetString();
        }

        node.PrefabLegacySourceIdentity =
            element.TryGetProperty("prefabLegacy", out var prefabLegacy)
            && prefabLegacy.ValueKind == JsonValueKind.True;

        if (element.TryGetProperty("prefabSyncState", out var prefabSyncState)
            && prefabSyncState.ValueKind == JsonValueKind.String)
        {
            node.PrefabNativeSyncState = prefabSyncState.GetString();
        }

        if (element.TryGetProperty("prefabNativeInstance", out var nativePrefab)
            && nativePrefab.ValueKind == JsonValueKind.Object)
        {
            node.NativePrefab = FromNativePrefabDto(nativePrefab, id);
        }

        if (element.TryGetProperty("prefabOverrides", out var overrides))
        {
            if (overrides.ValueKind != JsonValueKind.Object)
                throw new InvalidDataException($"node '{id}' prefabOverrides must be an object");
            foreach (var property in overrides.EnumerateObject())
                node.SetPrefabOverride(property.Name, FromJsonValue(property.Value, id, property.Name));
        }

        if (element.TryGetProperty("properties", out var properties))
        {
            if (properties.ValueKind != JsonValueKind.Object)
                throw new InvalidDataException($"node '{id}' properties must be an object");
            foreach (var property in properties.EnumerateObject())
                node.SetProperty(property.Name, FromJsonValue(property.Value, id, property.Name));
        }

        if (element.TryGetProperty("children", out var children))
        {
            if (children.ValueKind != JsonValueKind.Array)
                throw new InvalidDataException($"node '{id}' children must be an array");
            foreach (var child in children.EnumerateArray())
                node.AddChild(FromDto(child));
        }

        // Format-1 sidecars may predate a schema field. Fill only missing keys
        // for attached known components; never overwrite authored values.
        foreach (var component in node.Components)
            SceneNodeSchema.ApplyDefaults(node, component);

        return node;
    }

    private static string RequireString(JsonElement element, string name)
    {
        if (!element.TryGetProperty(name, out var value)
            || value.ValueKind != JsonValueKind.String)
        {
            throw new InvalidDataException($"scene node is missing string '{name}'");
        }

        return value.GetString()!;
    }

    private static object ToNativePrefabDto(NativePrefabInstance native) => new
    {
        guid = native.PrefabId.ToString("N"),
        sourceRevision = native.SourceRevision,
        sourceDigest = native.SourceDigest,
        sourcePath = native.SourcePath,
        legacySourceIdentity = native.LegacySourceIdentity ? (bool?)true : null,
        syncState = native.SyncState,
        reconciliation = native.Reconciliation?.Clone(),
        overrides = native.Overrides.Select(record => new
        {
            localId = record.LocalId,
            component = record.Component,
            field = record.Field,
            value = record.Value.Clone(),
        }).ToArray(),
        localToScene = native.LocalToScene.ToDictionary(
            pair => pair.Key.ToString(System.Globalization.CultureInfo.InvariantCulture),
            pair => pair.Value,
            StringComparer.Ordinal),
    };

    private static NativePrefabInstance FromNativePrefabDto(JsonElement element, string nodeId)
    {
        if (!element.TryGetProperty("guid", out var guidElement)
            || guidElement.ValueKind != JsonValueKind.String
            || !Guid.TryParse(guidElement.GetString(), out var prefabId)
            || prefabId == Guid.Empty)
        {
            throw new InvalidDataException($"node '{nodeId}' prefabNativeInstance guid is invalid");
        }
        var sourceRevision = element.TryGetProperty("sourceRevision", out var revisionElement)
                             && revisionElement.TryGetInt64(out var revision) ? revision : 0;
        var legacy = element.TryGetProperty("legacySourceIdentity", out var legacyElement)
                     && legacyElement.ValueKind == JsonValueKind.True;
        var syncState = element.TryGetProperty("syncState", out var syncElement)
                        && syncElement.ValueKind == JsonValueKind.String
            ? syncElement.GetString()! : "clean";

        var overrides = new List<NativePrefabOverride>();
        if (element.TryGetProperty("overrides", out var overridesElement)
            && overridesElement.ValueKind == JsonValueKind.Array)
        {
            foreach (var item in overridesElement.EnumerateArray())
            {
                if (item.ValueKind != JsonValueKind.Object
                    || !item.TryGetProperty("localId", out var localElement)
                    || !localElement.TryGetUInt64(out var localId)
                    || !item.TryGetProperty("component", out var componentElement)
                    || componentElement.ValueKind != JsonValueKind.String
                    || !item.TryGetProperty("field", out var fieldElement)
                    || fieldElement.ValueKind != JsonValueKind.String
                    || !item.TryGetProperty("value", out var valueElement))
                {
                    throw new InvalidDataException($"node '{nodeId}' prefabNativeInstance override is malformed");
                }
                overrides.Add(new NativePrefabOverride(
                    localId, componentElement.GetString()!, fieldElement.GetString()!,
                    valueElement.Clone()));
            }
        }

        var localToScene = new Dictionary<ulong, ulong>();
        if (element.TryGetProperty("localToScene", out var mapElement)
            && mapElement.ValueKind == JsonValueKind.Object)
        {
            foreach (var entry in mapElement.EnumerateObject())
            {
                if (!ulong.TryParse(entry.Name, out var localId) || localId == 0
                    || !entry.Value.TryGetUInt64(out var sceneId) || sceneId == 0)
                {
                    throw new InvalidDataException($"node '{nodeId}' prefabNativeInstance map is invalid");
                }
                localToScene[localId] = sceneId;
            }
        }

        JsonElement? reconciliation = null;
        if (element.TryGetProperty("reconciliation", out var reconciliationElement)
            && reconciliationElement.ValueKind == JsonValueKind.Object)
        {
            reconciliation = reconciliationElement.Clone();
        }

        return new NativePrefabInstance
        {
            PrefabId = prefabId,
            SourceRevision = sourceRevision,
            SourceDigest = element.TryGetProperty("sourceDigest", out var digestElement)
                           && digestElement.ValueKind == JsonValueKind.String
                ? digestElement.GetString() : null,
            SourcePath = element.TryGetProperty("sourcePath", out var pathElement)
                         && pathElement.ValueKind == JsonValueKind.String
                ? pathElement.GetString() : null,
            LegacySourceIdentity = legacy,
            SyncState = syncState,
            Reconciliation = reconciliation,
            Overrides = overrides,
            LocalToScene = localToScene,
        };
    }

    private static object? FromJsonValue(JsonElement value, string nodeId, string key)
        => value.ValueKind switch
        {
            JsonValueKind.Null => null,
            JsonValueKind.String => value.GetString(),
            JsonValueKind.True => true,
            JsonValueKind.False => false,
            JsonValueKind.Number when value.TryGetDouble(out var number) => number,
            _ => throw new InvalidDataException(
                $"node '{nodeId}' property '{key}' has an unsupported value kind {value.ValueKind}"),
        };
}

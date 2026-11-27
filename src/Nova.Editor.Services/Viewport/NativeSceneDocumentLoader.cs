using System.Globalization;
using System.Text.Json;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Prefabs;
using Nova.UI;

namespace Nova.Editor.Services.Viewport;

/// <summary>
/// Imports an existing native scene v2 into the managed authoring document.
/// This is used once when opening a project that does not yet have a managed
/// scene; after that SceneDocument is authoritative and native is projection.
/// Native prefab instance metadata is preserved so the projection can rebuild
/// the same prefab envelope instead of flattening it.
/// </summary>
public static class NativeSceneDocumentLoader
{
    public static SceneDocument Load(string scenePath, string manifestPath)
    {
        using var sceneJson = JsonDocument.Parse(File.ReadAllText(scenePath));
        using var manifestJson = JsonDocument.Parse(File.ReadAllText(manifestPath));
        var root = sceneJson.RootElement;
        if (root.ValueKind != JsonValueKind.Object)
            throw new InvalidDataException("native scene root must be an object");
        var version = root.TryGetProperty("version", out var versionElement)
            ? versionElement.GetInt32() : 1;
        if (version is < 1 or > 2)
            throw new InvalidDataException($"unsupported native scene version {version}");

        var pathsByGuid = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        if (manifestJson.RootElement.TryGetProperty("assets", out var assets) &&
            assets.ValueKind == JsonValueKind.Array)
        {
            foreach (var asset in assets.EnumerateArray())
            {
                if (asset.TryGetProperty("guid", out var guid) &&
                    asset.TryGetProperty("path", out var path))
                {
                    pathsByGuid[guid.GetString()!] = path.GetString()!;
                }
            }
        }

        var documentRoot = SceneNodeSchema.CreateNode(
            new UiId("scene.root"), "Scene", "Scene");
        var nodes = new Dictionary<ulong, SceneNode>();
        var orderedEntities = new List<(JsonElement Entity, ulong Id)>();
        var prefabInstances = new List<(ulong RootId, NativePrefabInstance Instance)>();
        var entityIndex = 0;
        foreach (var entity in root.GetProperty("entities").EnumerateArray())
        {
            var name = entity.GetProperty("name").GetString()!;
            var id = version >= 2
                ? entity.GetProperty("id").GetUInt64()
                : SceneProjectionIdentity.FromUiId(
                    new UiId($"legacy.{entityIndex}:{name}"));
            orderedEntities.Add((entity, id));
            var node = new SceneNode(new UiId($"native.{id:x16}"), name, "Entity");
            node.AttachComponent(SceneComponentTypes.Transform);
            ApplyTransform(node, entity);
            nodes[id] = node;

            if (entity.TryGetProperty("sprite", out var sprite))
            {
                node.AttachComponent(SceneComponentTypes.Sprite);
                SceneNodeSchema.ApplyDefaults(node, SceneComponentTypes.Sprite);
                var guid = sprite.GetString()!;
                if (pathsByGuid.TryGetValue(guid, out var path))
                    node.SetProperty("sprite.asset", path);
            }
            if (entity.TryGetProperty("script", out var script))
            {
                var guid = script.GetString()!;
                if (pathsByGuid.TryGetValue(guid, out var path))
                    node.SetProperty("script.asset", path);
            }

            if (entity.TryGetProperty("components", out var components) &&
                components.ValueKind == JsonValueKind.Array)
            {
                foreach (var component in components.EnumerateArray())
                {
                    var type = component.GetProperty("type").GetString()!;
                    var data = component.GetProperty("data");
                    switch (type)
                    {
                        case SceneComponentTypes.Camera:
                            node.AttachComponent(type);
                            SceneNodeSchema.ApplyDefaults(node, type);
                            CopyNumber(data, node, "fov", "camera.fov");
                            CopyNumber(data, node, "near", "camera.near");
                            CopyNumber(data, node, "far", "camera.far");
                            break;
                        case SceneComponentTypes.Light:
                            node.AttachComponent(type);
                            SceneNodeSchema.ApplyDefaults(node, type);
                            CopyNumber(data, node, "intensity", "light.intensity");
                            if (data.TryGetProperty("color", out var color) &&
                                color.ValueKind == JsonValueKind.Array && color.GetArrayLength() >= 3)
                            {
                                node.SetProperty("light.color", "#" +
                                    ((int)Math.Round(color[0].GetDouble() * 255)).ToString("X2") +
                                    ((int)Math.Round(color[1].GetDouble() * 255)).ToString("X2") +
                                    ((int)Math.Round(color[2].GetDouble() * 255)).ToString("X2") + "FF");
                            }
                            break;
                        case SceneComponentTypes.Mesh:
                            node.AttachComponent(type);
                            SceneNodeSchema.ApplyDefaults(node, type);
                            if (data.TryGetProperty("meshGuid", out var meshGuid) &&
                                pathsByGuid.TryGetValue(meshGuid.GetString()!, out var meshPath))
                            {
                                node.SetProperty("mesh.asset", meshPath);
                            }
                            CopyBool(data, node, "visible", "mesh.visible");
                            break;
                        case SceneComponentTypes.Collider:
                            node.AttachComponent(type);
                            SceneNodeSchema.ApplyDefaults(node, type);
                            CopyString(data, node, "shape", "collider.shape");
                            CopyNumber(data, node, "radius", "collider.radius");
                            CopyNumber(data, node, "halfX", "collider.halfX");
                            CopyNumber(data, node, "halfY", "collider.halfY");
                            CopyBool(data, node, "isSensor", "collider.isSensor");
                            CopyNumber(data, node, "category", "collider.category");
                            CopyNumber(data, node, "mask", "collider.mask");
                            break;
                        case SceneComponentTypes.RigidBody:
                            node.AttachComponent(type);
                            SceneNodeSchema.ApplyDefaults(node, type);
                            CopyString(data, node, "motionType", "rigidbody.motionType");
                            CopyNumber(data, node, "linearDamping", "rigidbody.linearDamping");
                            CopyNumber(data, node, "angularDamping", "rigidbody.angularDamping");
                            break;
                    }
                }
            }

            if (version >= 2 &&
                entity.TryGetProperty("prefabInstance", out var prefabInstance) &&
                prefabInstance.ValueKind == JsonValueKind.Object)
            {
                if (!TryReadPrefabInstance(prefabInstance, out var metadata))
                {
                    // Native v2 validates this field too; refusing to open is
                    // better than silently dropping prefab identity/overrides.
                    throw new InvalidDataException(
                        $"native scene entity '{name}' has invalid prefabInstance metadata");
                }
                prefabInstances.Add((id, metadata));
            }
            entityIndex++;
        }

        foreach (var (entity, id) in orderedEntities)
        {
            var node = nodes[id];
            if (entity.TryGetProperty("parent", out var parent) &&
                nodes.TryGetValue(parent.GetUInt64(), out var parentNode))
            {
                parentNode.AddChild(node);
            }
            else
            {
                documentRoot.AddChild(node);
            }
        }

        foreach (var (rootId, metadata) in prefabInstances)
            ApplyPrefabInstance(nodes[rootId], metadata, nodes);

        return new SceneDocument(documentRoot);
    }

    private static bool TryReadPrefabInstance(
        JsonElement value, out NativePrefabInstance metadata)
    {
        metadata = null!;
        if (!value.TryGetProperty("guid", out var guidElement) ||
            guidElement.ValueKind != JsonValueKind.String ||
            !Guid.TryParse(guidElement.GetString(), out var prefabId) ||
            prefabId == Guid.Empty)
        {
            return false;
        }
        if (!value.TryGetProperty("sourceRevision", out var revisionElement) ||
            revisionElement.ValueKind != JsonValueKind.Number ||
            !revisionElement.TryGetInt64(out var sourceRevision) ||
            sourceRevision < 0)
        {
            return false;
        }
        if (!value.TryGetProperty("localToScene", out var mapElement) ||
            mapElement.ValueKind != JsonValueKind.Object)
        {
            return false;
        }

        var localToScene = new Dictionary<ulong, ulong>();
        foreach (var entry in mapElement.EnumerateObject())
        {
            if (!ulong.TryParse(entry.Name, NumberStyles.None, CultureInfo.InvariantCulture,
                    out var localId) || localId == 0 ||
                entry.Value.ValueKind != JsonValueKind.Number ||
                !entry.Value.TryGetUInt64(out var sceneId) || sceneId == 0)
            {
                return false;
            }
            localToScene[localId] = sceneId;
        }
        if (localToScene.Count == 0)
            return false;

        var legacy = value.TryGetProperty("legacySourceIdentity", out var legacyElement) &&
                     legacyElement.ValueKind == JsonValueKind.True;
        string? digest = null;
        string? path = null;
        if (!legacy)
        {
            if (!value.TryGetProperty("sourceDigest", out var digestElement) ||
                digestElement.ValueKind != JsonValueKind.String ||
                !value.TryGetProperty("sourcePath", out var pathElement) ||
                pathElement.ValueKind != JsonValueKind.String)
            {
                return false;
            }
            digest = digestElement.GetString();
            path = pathElement.GetString();
            if (digest is not { Length: 16 } || path is not { Length: > 0 })
                return false;
        }

        var syncState = value.TryGetProperty("syncState", out var syncElement) &&
                        syncElement.ValueKind == JsonValueKind.String
            ? syncElement.GetString()!
            : legacy ? "clean" : "clean";
        if (syncState is not ("clean" or "overrides" or "apply_pending"
            or "recovery_required" or "conflict"))
        {
            return false;
        }

        var overrides = new List<NativePrefabOverride>();
        if (value.TryGetProperty("overrides", out var overridesElement) &&
            overridesElement.ValueKind == JsonValueKind.Array)
        {
            foreach (var item in overridesElement.EnumerateArray())
            {
                if (item.ValueKind != JsonValueKind.Object ||
                    !item.TryGetProperty("localId", out var localElement) ||
                    !localElement.TryGetUInt64(out var localId) || localId == 0 ||
                    !item.TryGetProperty("component", out var componentElement) ||
                    componentElement.ValueKind != JsonValueKind.String ||
                    !item.TryGetProperty("field", out var fieldElement) ||
                    fieldElement.ValueKind != JsonValueKind.String ||
                    !item.TryGetProperty("value", out var valueElement))
                {
                    return false;
                }
                overrides.Add(new NativePrefabOverride(
                    localId,
                    componentElement.GetString()!,
                    fieldElement.GetString()!,
                    valueElement.Clone()));
            }
        }

        JsonElement? reconciliation = null;
        if (value.TryGetProperty("reconciliation", out var reconciliationElement) &&
            reconciliationElement.ValueKind == JsonValueKind.Object)
        {
            reconciliation = reconciliationElement.Clone();
        }

        metadata = new NativePrefabInstance
        {
            PrefabId = prefabId,
            SourceRevision = sourceRevision,
            SourceDigest = digest,
            SourcePath = path,
            LegacySourceIdentity = legacy,
            SyncState = syncState,
            Reconciliation = reconciliation,
            Overrides = overrides,
            LocalToScene = localToScene,
        };
        return true;
    }

    private static void ApplyPrefabInstance(
        SceneNode instanceRoot,
        NativePrefabInstance metadata,
        IReadOnlyDictionary<ulong, SceneNode> nodes)
    {
        instanceRoot.PrefabSourceId = metadata.PrefabId;
        instanceRoot.IsPrefabRoot = true;
        instanceRoot.PrefabSourceRevision = metadata.SourceRevision;
        instanceRoot.PrefabSourceDigest = metadata.SourceDigest;
        instanceRoot.PrefabSourcePath = metadata.SourcePath;
        instanceRoot.PrefabLegacySourceIdentity = metadata.LegacySourceIdentity;
        instanceRoot.PrefabNativeSyncState = metadata.SyncState;
        instanceRoot.NativePrefab = metadata;

        var byLocalId = new Dictionary<ulong, SceneNode>();
        foreach (var (localId, sceneId) in metadata.LocalToScene)
        {
            if (!nodes.TryGetValue(sceneId, out var node))
                continue;
            node.PrefabLocalId = localId.ToString(CultureInfo.InvariantCulture);
            node.PrefabSourceId = metadata.PrefabId;
            node.PrefabSourceRevision = metadata.SourceRevision;
            byLocalId[localId] = node;
        }

        foreach (var record in metadata.Overrides)
        {
            if (!byLocalId.TryGetValue(record.LocalId, out var node))
                continue;
            if (!PrefabOverrideMapping.TryMapNativeOverride(
                    record.Component, record.Field, out var key, out _, out var kind))
            {
                continue;
            }
            node.SetPrefabOverride(key, ManagedOverrideValue(record.Value, kind));
        }
    }

    private static object? ManagedOverrideValue(
        JsonElement value,
        PrefabOverrideMapping.ValueKind kind)
        => kind switch
        {
            PrefabOverrideMapping.ValueKind.Bool =>
                value.ValueKind is JsonValueKind.True or JsonValueKind.False
                    ? value.GetBoolean() : null,
            PrefabOverrideMapping.ValueKind.String =>
                value.ValueKind == JsonValueKind.String ? value.GetString() : null,
            PrefabOverrideMapping.ValueKind.Integer =>
                value.ValueKind == JsonValueKind.Number && value.TryGetInt64(out var integer)
                    ? integer : null,
            _ => value.ValueKind == JsonValueKind.Number
                 && value.TryGetDouble(out var number) ? number : null,
        };

    private static void ApplyTransform(SceneNode node, JsonElement entity)
    {
        if (entity.TryGetProperty("position", out var position) &&
            position.ValueKind == JsonValueKind.Array && position.GetArrayLength() >= 3)
        {
            node.SetProperty("position.x", position[0].GetDouble());
            node.SetProperty("position.y", position[1].GetDouble());
            node.SetProperty("position.z", position[2].GetDouble());
        }
        if (entity.TryGetProperty("scale", out var scale) &&
            scale.ValueKind == JsonValueKind.Array && scale.GetArrayLength() >= 3)
        {
            node.SetProperty("scale.x", scale[0].GetDouble());
            node.SetProperty("scale.y", scale[1].GetDouble());
            node.SetProperty("scale.z", scale[2].GetDouble());
        }
        if (entity.TryGetProperty("rotation", out var rotation) &&
            rotation.ValueKind == JsonValueKind.Array && rotation.GetArrayLength() >= 4)
        {
            var x = rotation[0].GetDouble();
            var y = rotation[1].GetDouble();
            var z = rotation[2].GetDouble();
            var w = rotation[3].GetDouble();
            var length = Math.Sqrt(x * x + y * y + z * z + w * w);
            if (length > 1e-9)
            {
                x /= length; y /= length; z /= length; w /= length;
                var pitch = Math.Atan2(2d * (y * z + w * x),
                    w * w - x * x - y * y + z * z);
                var yaw = Math.Asin(Math.Clamp(-2d * (x * z - w * y), -1d, 1d));
                var roll = Math.Atan2(2d * (x * y + w * z),
                    w * w + x * x - y * y - z * z);
                const double radiansToDegrees = 180d / Math.PI;
                node.SetProperty("rotation.x", pitch * radiansToDegrees);
                node.SetProperty("rotation.y", yaw * radiansToDegrees);
                node.SetProperty("rotation.z", roll * radiansToDegrees);
            }
        }
    }

    private static void CopyNumber(JsonElement data, SceneNode node, string from, string to)
    {
        if (data.TryGetProperty(from, out var value) && value.ValueKind == JsonValueKind.Number)
            node.SetProperty(to, value.GetDouble());
    }

    private static void CopyBool(JsonElement data, SceneNode node, string from, string to)
    {
        if (data.TryGetProperty(from, out var value) && value.ValueKind is JsonValueKind.True or JsonValueKind.False)
            node.SetProperty(to, value.GetBoolean());
    }

    private static void CopyString(JsonElement data, SceneNode node, string from, string to)
    {
        if (data.TryGetProperty(from, out var value) && value.ValueKind == JsonValueKind.String)
            node.SetProperty(to, value.GetString());
    }
}

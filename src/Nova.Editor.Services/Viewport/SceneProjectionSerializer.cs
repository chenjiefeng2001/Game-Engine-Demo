using System.Globalization;
using System.Text.Json;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Prefabs;
using Nova.UI;

namespace Nova.Editor.Services.Viewport;

/// <summary>
/// Serializes the authoritative managed document into the v1.27 native scene
/// projection envelope. Native scene format stays v2; this is a transport
/// envelope, not a second persistence format.
/// </summary>
public static class SceneProjectionSerializer
{
    private static readonly JsonSerializerOptions Options = new()
    {
        WriteIndented = false,
    };

    public static string SerializeFull(
        SceneDocument document,
        SceneProjectionIdentity identity,
        long targetRevision,
        ulong projectionGeneration)
    {
        ArgumentNullException.ThrowIfNull(document);
        ArgumentNullException.ThrowIfNull(identity);
        identity.Rebuild(document);

        var entities = new List<object>();
        foreach (var node in document.AllNodes())
        {
            if (ReferenceEquals(node, document.Root)) continue;
            entities.Add(SerializeEntity(node, document, identity));
        }

        return JsonSerializer.Serialize(new
        {
            format = "nova.scene-projection",
            version = 1,
            mode = "full",
            baseRevision = 0L,
            targetRevision,
            projectionGeneration,
            sceneId = document.ContextId.ToString("N"),
            entities,
        }, Options);
    }

    public static Dictionary<ulong, string> BuildEntityMap(
        SceneDocument document,
        SceneProjectionIdentity identity)
    {
        identity.Rebuild(document);
        var result = new Dictionary<ulong, string>();
        foreach (var node in document.AllNodes())
        {
            if (ReferenceEquals(node, document.Root)) continue;
            result[identity.ToNative[node.Id]] = JsonSerializer.Serialize(
                SerializeEntity(node, document, identity), Options);
        }
        return result;
    }

    public static string SerializePatch(
        SceneDocument document,
        SceneProjectionIdentity identity,
        IReadOnlyDictionary<ulong, string> previousEntities,
        long baseRevision,
        long targetRevision,
        ulong projectionGeneration)
    {
        ArgumentNullException.ThrowIfNull(document);
        ArgumentNullException.ThrowIfNull(identity);
        identity.Rebuild(document);

        var current = new Dictionary<ulong, string>();
        var upserts = new List<JsonElement>();
        foreach (var node in document.AllNodes())
        {
            if (ReferenceEquals(node, document.Root)) continue;
            var json = JsonSerializer.Serialize(
                SerializeEntity(node, document, identity), Options);
            var nativeId = identity.ToNative[node.Id];
            current[nativeId] = json;
            if (!previousEntities.TryGetValue(nativeId, out var previous) ||
                previous != json)
            {
                upserts.Add(JsonDocument.Parse(json).RootElement.Clone());
            }
        }

        var deleted = previousEntities.Keys
            .Where(id => !current.ContainsKey(id))
            .ToArray();

        return JsonSerializer.Serialize(new
        {
            format = "nova.scene-projection",
            version = 1,
            mode = "patch",
            baseRevision,
            targetRevision,
            projectionGeneration,
            sceneId = document.ContextId.ToString("N"),
            upserts,
            deletedIds = deleted,
        }, Options);
    }

    private static object SerializeEntity(
        SceneNode node,
        SceneDocument document,
        SceneProjectionIdentity identity)
    {
        var nativeId = identity.ToNative[node.Id];
        var parentId = node.Parent is null || ReferenceEquals(node.Parent, document.Root)
            ? 0u
            : identity.ToNative[node.Parent.Id];

        var position = Number(node, "position.x", 0d);
        var positionY = Number(node, "position.y", 0d);
        var positionZ = Number(node, "position.z", 0d);
        var rotationXDegrees = Number(node, "rotation.x", 0d);
        var rotationYDegrees = Number(node, "rotation.y", 0d);
        var rotationZDegrees = Number(node, "rotation.z", 0d);
        var rotation = EulerQuaternion(rotationXDegrees, rotationYDegrees, rotationZDegrees);
        var scaleX = Number(node, "scale.x", 1d);
        var scaleY = Number(node, "scale.y", 1d);
        var scaleZ = Number(node, "scale.z", 1d);

        var scriptPath = Text(node, "script.asset");
        var components = new List<object>();
        var projectedComponents = new HashSet<string>(StringComparer.Ordinal);
        string? spritePath = null;
        var spriteVisible = true;
        var spriteLayer = "Default";
        foreach (var component in node.Components)
        {
            switch (component)
            {
                case SceneComponentTypes.Sprite:
                    spritePath = NativeAssetPath(Text(node, "sprite.asset"));
                    spriteVisible = Bool(node, "sprite.visible", true);
                    spriteLayer = Text(node, "sprite.layer", "Default");
                    break;
                case SceneComponentTypes.Camera:
                    components.Add(new
                    {
                        type = "Camera",
                        data = new
                        {
                            enabled = true,
                            zoom = 1d,
                            fov = Number(node, "camera.fov", 60d),
                            near = Number(node, "camera.near", 0.1d),
                            far = Number(node, "camera.far", 1000d),
                        },
                    });
                    break;
                case SceneComponentTypes.Light:
                    components.Add(new
                    {
                        type = "Light",
                        data = new
                        {
                            type = "Directional",
                            color = ColorRgb(Text(node, "light.color", "#FFFFFFFF")),
                            intensity = Number(node, "light.intensity", 1d),
                            radius = 10d,
                        },
                    });
                    break;
                case SceneComponentTypes.Mesh:
                case SceneComponentTypes.MeshRenderer:
                    var meshPath = component == SceneComponentTypes.MeshRenderer
                        ? Text(node, "meshRenderer.mesh")
                        : Text(node, "mesh.asset");
                    meshPath = NativeAssetPath(meshPath);
                    if (!string.IsNullOrWhiteSpace(meshPath) &&
                        projectedComponents.Add("Mesh"))
                    {
                        components.Add(new
                        {
                            type = "Mesh",
                            data = new
                            {
                                meshPath,
                                visible = Bool(node,
                                    component == SceneComponentTypes.MeshRenderer
                                        ? "meshRenderer.visible" : "mesh.visible", true),
                            },
                        });
                    }
                    break;
                case SceneComponentTypes.Collider:
                    components.Add(new
                    {
                        type = "Collider",
                        data = new
                        {
                            enabled = true,
                            shape = Text(node, "collider.shape", "Box"),
                            radius = Number(node, "collider.radius", 0.5d),
                            halfX = Number(node, "collider.halfX", 0.5d),
                            halfY = Number(node, "collider.halfY", 0.5d),
                            isSensor = Bool(node, "collider.isSensor", false),
                            category = (int)Number(node, "collider.category", 1d),
                            mask = (int)Number(node, "collider.mask", 65535d),
                        },
                    });
                    break;
                case SceneComponentTypes.RigidBody:
                    components.Add(new
                    {
                        type = "RigidBody",
                        data = new
                        {
                            motionType = Text(node, "rigidbody.motionType", "Dynamic"),
                            linearDamping = Number(node, "rigidbody.linearDamping", 0d),
                            angularDamping = Number(node, "rigidbody.angularDamping", 0.05d),
                        },
                    });
                    break;
            }
        }

        var entity = new Dictionary<string, object?>
        {
            ["id"] = nativeId,
            ["name"] = node.Name,
            ["position"] = new[] { position, positionY, positionZ },
            ["rotation"] = new[] { rotation.X, rotation.Y, rotation.Z, rotation.W },
            ["scale"] = new[] { scaleX, scaleY, scaleZ },
            ["components"] = components,
        };
        if (parentId != 0) entity["parent"] = parentId;
        if (!string.IsNullOrWhiteSpace(spritePath))
        {
            entity["spritePath"] = spritePath;
            entity["spriteVisible"] = spriteVisible;
            entity["spriteLayer"] = SortingLayer(spriteLayer);
        }
        if (!string.IsNullOrWhiteSpace(scriptPath))
            entity["scriptPath"] = NativeAssetPath(scriptPath);
        if (BuildPrefabInstance(node, document, identity) is { } prefabInstance)
            entity["prefabInstance"] = prefabInstance;
        return entity;
    }

    /// <summary>
    /// Rebuilds the native scene v2 <c>prefabInstance</c> envelope for one
    /// managed instance root. Native local ids are preserved when an imported
    /// native scene supplied them; otherwise they are reassigned deterministically
    /// from the subtree. Nested instances are flattened because native scene v2
    /// rejects nesting.
    /// </summary>
    private static object? BuildPrefabInstance(
        SceneNode node,
        SceneDocument document,
        SceneProjectionIdentity identity)
    {
        if (!node.IsPrefabRoot || node.PrefabSourceId is not { } prefabId)
            return null;
        if (HasInstanceAncestor(node, document))
            return null;

        var localToScene = BuildLocalToSceneMap(node, identity);
        if (localToScene.Count == 0)
            return null;

        var native = node.NativePrefab;
        var filteredNative = new List<NativePrefabOverride>();
        if (native is not null && native.PrefabId == prefabId)
        {
            filteredNative.AddRange(native.Overrides.Where(record =>
                localToScene.Map.ContainsKey(
                    record.LocalId.ToString(CultureInfo.InvariantCulture))));
        }

        // Managed override keys are authoritative, but native-only fields (for
        // example Camera.zoom or Mesh.meshGuid) have no managed row, so the
        // native records are merged rather than replaced.
        var merged = filteredNative
            .Select(record => (
                Key: OverrideKey(record.LocalId, record.Component, record.Field),
                Record: (object)new
                {
                    localId = record.LocalId,
                    component = record.Component,
                    field = record.Field,
                    value = record.Value.Clone(),
                }))
            .ToDictionary(entry => entry.Key, entry => entry.Record, StringComparer.Ordinal);
        foreach (var item in node.Descendants().Prepend(node))
        {
            if (!localToScene.ByNode.TryGetValue(item, out var localId))
                continue;
            foreach (var (key, value) in item.PrefabOverrides)
            {
                if (!PrefabOverrideMapping.TryMapManagedOverride(
                        key, value, out var field, out var projected))
                    continue;
                merged[OverrideKey(localId, field.Component, field.Field)] = new
                {
                    localId,
                    component = field.Component,
                    field = field.Field,
                    value = projected,
                };
            }
        }

        var overrides = merged.Values.ToList();

        if (native is not null && native.PrefabId == prefabId)
        {
            var hasOverrides = overrides.Count > 0;
            string syncState;
            object? reconciliation = null;
            if (native.SyncState == "conflict" && native.Reconciliation is { } recorded)
            {
                // Native requires reconciliation iff the state is conflict.
                syncState = "conflict";
                reconciliation = recorded.Clone();
            }
            else if (hasOverrides)
            {
                // Keep native's finer-grained pending states instead of
                // flattening them into "overrides".
                syncState = native.SyncState is "apply_pending" or "recovery_required"
                    ? native.SyncState
                    : "overrides";
            }
            else if (native.SyncState == "recovery_required")
            {
                syncState = "recovery_required";
            }
            else
            {
                syncState = "clean";
            }

            // Native validation rejects a legacy identity that carries source
            // fields or override records; fall back to the plain legacy shape.
            var legacy = native.LegacySourceIdentity ||
                         !IsNativeSourceDigest(native.SourceDigest) ||
                         !IsSafeNativePath(native.SourcePath);
            if (legacy)
            {
                return new
                {
                    guid = prefabId.ToString("N"),
                    sourceRevision = native.SourceRevision,
                    legacySourceIdentity = true,
                    localToScene = localToScene.Map,
                    syncState = "clean",
                    overrides = Array.Empty<object>(),
                };
            }

            return new
            {
                guid = prefabId.ToString("N"),
                sourceRevision = native.SourceRevision,
                sourceDigest = native.SourceDigest,
                sourcePath = native.SourcePath,
                localToScene = localToScene.Map,
                syncState,
                overrides,
                reconciliation,
            };
        }

        // Managed-only prefab source: there is no native prefab asset behind the
        // GUID, so only the instance identity can be described. Native calls the
        // shape without a source digest/path a "legacy source identity", and a
        // legacy identity may not carry override records, so managed overrides
        // stay in the managed sidecar (the authoritative store).
        return new
        {
            guid = prefabId.ToString("N"),
            sourceRevision = node.PrefabSourceRevision ?? 0L,
            legacySourceIdentity = true,
            localToScene = localToScene.Map,
            syncState = "clean",
            overrides = Array.Empty<object>(),
        };
    }

    private static bool HasInstanceAncestor(SceneNode node, SceneDocument document)
    {
        var current = node.Parent;
        while (current is not null && !ReferenceEquals(current, document.Root))
        {
            if (current.IsPrefabRoot && current.PrefabSourceId is not null)
                return true;
            current = current.Parent;
        }
        return false;
    }

    private static bool IsSafeNativePath(string? path)
        => path is { Length: > 0 }
           && path[0] is not ('/' or '\\')
           && !path.Contains("..", StringComparison.Ordinal);

    private static bool IsNativeSourceDigest(string? digest)
    {
        if (digest is not { Length: 16 }) return false;
        foreach (var character in digest)
        {
            if (character is not ((>= '0' and <= '9') or (>= 'a' and <= 'f')))
                return false;
        }
        return true;
    }

    private static string OverrideKey(ulong localId, string component, string field)
        => localId.ToString(CultureInfo.InvariantCulture) + "|" + component + "|" + field;

    /// <summary>
    /// Maps native local ids to projected native entity ids for the whole
    /// instance subtree. Imported native local ids are reused verbatim; nodes
    /// without one receive a deterministic id above the highest reused value.
    /// </summary>
    private static LocalToSceneMap BuildLocalToSceneMap(
        SceneNode instanceRoot,
        SceneProjectionIdentity identity)
    {
        var subtree = instanceRoot.Descendants().Prepend(instanceRoot).ToArray();
        var nodes = new List<(SceneNode Node, ulong? Assigned)>();
        foreach (var node in subtree)
        {
            ulong parsed = 0;
            if (node.PrefabLocalId is { Length: > 0 } text &&
                ulong.TryParse(text, System.Globalization.NumberStyles.None,
                    CultureInfo.InvariantCulture, out parsed) &&
                parsed != 0)
            {
                nodes.Add((node, parsed));
            }
            else
            {
                nodes.Add((node, null));
            }
        }

        var assignedIds = new HashSet<ulong>();
        ulong next = 1;
        for (var index = 0; index < nodes.Count; index++)
        {
            var assigned = nodes[index].Assigned;
            if (assigned is not { } value || !assignedIds.Add(value))
            {
                // Duplicate or absent local ids are reassigned below.
                nodes[index] = (nodes[index].Node, null);
                continue;
            }
            if (value >= next) next = value + 1;
        }
        for (var index = 0; index < nodes.Count; index++)
        {
            if (nodes[index].Assigned is not null) continue;
            while (!assignedIds.Add(next)) next++;
            nodes[index] = (nodes[index].Node, next);
            next++;
        }

        var map = new Dictionary<string, ulong>(StringComparer.Ordinal);
        var byNode = new Dictionary<SceneNode, ulong>(ReferenceEqualityComparer.Instance);
        foreach (var (node, assigned) in nodes)
        {
            if (assigned is not { } localId) continue;
            if (!identity.TryGetNativeId(node.Id, out var nativeId)) continue;
            map[localId.ToString(CultureInfo.InvariantCulture)] = nativeId;
            byNode[node] = localId;
        }
        return new LocalToSceneMap(map, byNode);
    }

    private readonly record struct LocalToSceneMap(
        Dictionary<string, ulong> Map,
        Dictionary<SceneNode, ulong> ByNode)
    {
        public int Count => Map.Count;
    }

    private static double Number(SceneNode node, string key, double fallback)
        => node.GetProperty(key) is double value && double.IsFinite(value)
            ? value : fallback;

    private static bool Bool(SceneNode node, string key, bool fallback)
        => node.GetProperty(key) is bool value ? value : fallback;

    private static string Text(SceneNode node, string key, string fallback = "")
        => node.GetProperty(key) as string ?? fallback;

    private static int SortingLayer(string layer) => layer switch
    {
        "Background" => 0,
        "Foreground" => 2,
        "UI" => 3,
        _ => 1,
    };

    private static (double X, double Y, double Z, double W) EulerQuaternion(
        double xDegrees, double yDegrees, double zDegrees)
    {
        const double halfToRadians = Math.PI / 360d;
        var cx = Math.Cos(xDegrees * halfToRadians);
        var cy = Math.Cos(yDegrees * halfToRadians);
        var cz = Math.Cos(zDegrees * halfToRadians);
        var sx = Math.Sin(xDegrees * halfToRadians);
        var sy = Math.Sin(yDegrees * halfToRadians);
        var sz = Math.Sin(zDegrees * halfToRadians);
        return (
            sx * cy * cz - cx * sy * sz,
            cx * sy * cz + sx * cy * sz,
            cx * cy * sz - sx * sy * cz,
            cx * cy * cz + sx * sy * sz);
    }

    private static string NativeAssetPath(string path)
    {
        var normalized = path.Replace('\\', '/').TrimStart('/');
        if (normalized.Length == 0) return normalized;
        return normalized.StartsWith("assets/", StringComparison.OrdinalIgnoreCase)
            ? normalized
            : "assets/" + normalized;
    }

    private static double[] ColorRgb(string hex)
    {
        if (string.IsNullOrWhiteSpace(hex)) return [1d, 1d, 1d];
        var value = hex.TrimStart('#');
        if (value.Length == 8) value = value[..6];
        if (value.Length != 6 ||
            !int.TryParse(value.AsSpan(0, 2), NumberStyles.HexNumber,
                CultureInfo.InvariantCulture, out var r) ||
            !int.TryParse(value.AsSpan(2, 2), NumberStyles.HexNumber,
                CultureInfo.InvariantCulture, out var g) ||
            !int.TryParse(value.AsSpan(4, 2), NumberStyles.HexNumber,
                CultureInfo.InvariantCulture, out var b))
        {
            return [1d, 1d, 1d];
        }
        return [r / 255d, g / 255d, b / 255d];
    }
}

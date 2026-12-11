using System.Globalization;
using System.Text.Json;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Prefabs;
using Nova.UI;
using Nova.UI.Core.Localization;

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
        ulong projectionGeneration,
        IReadOnlySet<UiId>? visibleEntities = null)
    {
        ArgumentNullException.ThrowIfNull(document);
        ArgumentNullException.ThrowIfNull(identity);
        identity.Rebuild(document);

        var entities = new List<object>();
        foreach (var node in document.AllNodes())
        {
            if (ReferenceEquals(node, document.Root)) continue;
            entities.Add(SerializeEntity(
                node, document, identity, visibleEntities));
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
        SceneProjectionIdentity identity,
        IReadOnlySet<UiId>? visibleEntities = null)
    {
        identity.Rebuild(document);
        var result = new Dictionary<ulong, string>();
        foreach (var node in document.AllNodes())
        {
            if (ReferenceEquals(node, document.Root)) continue;
            result[identity.ToNative[node.Id]] = JsonSerializer.Serialize(
                SerializeEntity(node, document, identity, visibleEntities), Options);
        }
        return result;
    }

    public static string SerializePatch(
        SceneDocument document,
        SceneProjectionIdentity identity,
        IReadOnlyDictionary<ulong, string> previousEntities,
        long baseRevision,
        long targetRevision,
        ulong projectionGeneration,
        IReadOnlySet<UiId>? visibleEntities = null)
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
                SerializeEntity(node, document, identity, visibleEntities),
                Options);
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
        SceneProjectionIdentity identity,
        IReadOnlySet<UiId>? visibleEntities)
    {
        var hidden = visibleEntities is not null &&
                     !visibleEntities.Contains(node.Id);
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

        var scriptPath = NativeAssetPath(Text(node, "script.asset"));
        var components = new List<object>();
        var projectedComponents = new HashSet<string>(StringComparer.Ordinal);
        var hasMeshComponent = node.HasComponent(SceneComponentTypes.Mesh);
        string? spritePath = null;
        var spriteVisible = true;
        var spriteLayer = 1;
        foreach (var component in node.Components)
        {
            switch (component)
            {
                case SceneComponentTypes.Sprite:
                    spritePath = NativeAssetPath(Text(node, "sprite.asset"));
                    var managedVisibility = node.GetProperty("native.spriteVisibilityManaged") is true;
                    var managedLayer = node.GetProperty("native.spriteLayerManaged") is true;
                    spriteVisible = managedVisibility
                        ? Bool(node, "sprite.visible", true)
                        : node.GetProperty("native.spriteVisible") is bool nativeVisible
                            ? nativeVisible
                            : Bool(node, "sprite.visible", true);
                    spriteLayer = managedLayer
                        ? ManagedSortingLayer(node)
                        : (int)Number(node, "native.spriteLayer", ManagedSortingLayer(node));
                    if (hidden) spriteVisible = false;
                    projectedComponents.Add(SceneComponentTypes.Sprite);
                    break;
                case SceneComponentTypes.Camera:
                    if (projectedComponents.Add(SceneComponentTypes.Camera))
                    {
                        var data = NativeComponentData(node, SceneComponentTypes.Camera);
                        MergeBool(node, data, "camera.enabled", "enabled", true);
                        MergeNumber(node, data, "camera.zoom", "zoom", 1d);
                        MergeText(node, data, "camera.viewport", "viewport", "0 0 1280 720");
                        MergeText(node, data, "camera.bounds", "bounds", string.Empty);
                        MergeNumber(node, data, "camera.fov", "fov", 60d);
                        MergeNumber(node, data, "camera.near", "near", 0.1d);
                        MergeNumber(node, data, "camera.far", "far", 1000d);
                        components.Add(new { type = SceneComponentTypes.Camera, data });
                    }
                    break;
                case SceneComponentTypes.Light:
                    if (projectedComponents.Add(SceneComponentTypes.Light))
                    {
                        var data = NativeComponentData(node, SceneComponentTypes.Light);
                        if (node.HasProperty("light.type"))
                            data["type"] = Text(node, "light.type", "Directional");
                        else if (!data.ContainsKey("type"))
                            data["type"] = "Directional";
                        if (node.HasProperty("light.color"))
                            data["color"] = ColorRgb(Text(node, "light.color", "#FFFFFFFF"));
                        else if (!data.ContainsKey("color"))
                            data["color"] = ColorRgb("#FFFFFFFF");
                        MergeNumber(node, data, "light.intensity", "intensity", 1d);
                        MergeNumber(node, data, "light.radius", "radius", 10d);
                        components.Add(new { type = SceneComponentTypes.Light, data });
                    }
                    break;
                case SceneComponentTypes.Mesh:
                case SceneComponentTypes.MeshRenderer:
                    if (projectedComponents.Contains(SceneComponentTypes.Mesh)) break;
                    // Mesh is canonical whenever both are attached, no matter
                    // which component happens to be first in the node's list.
                    if (hasMeshComponent && component == SceneComponentTypes.MeshRenderer) break;

                    var useRendererAlias = !hasMeshComponent;
                    var meshAssetKey = useRendererAlias ? "meshRenderer.mesh" : "mesh.asset";
                    var meshFlagKey = useRendererAlias
                        ? "native.meshRendererAssetManaged" : "native.meshAssetManaged";
                    var meshAssetText = Text(node, meshAssetKey);
                    var meshPath = NativeAssetPath(meshAssetText);
                    var meshPathEmpty = string.IsNullOrWhiteSpace(meshAssetText)
                                        || string.IsNullOrWhiteSpace(meshPath);
                    var hasNativeMesh = node.NativeComponents.ContainsKey(SceneComponentTypes.Mesh);
                    if (meshPathEmpty && !hasNativeMesh) break;

                    var meshData = NativeComponentData(node, SceneComponentTypes.Mesh);
                    if (meshPathEmpty)
                    {
                        // An empty transport path would make the bridge erase
                        // meshGuid. Legacy data keeps the raw GUID; an explicit
                        // managed clear drops both path and GUID.
                        meshData.Remove("meshPath");
                        if (node.GetProperty(meshFlagKey) is true)
                            meshData.Remove("meshGuid");
                    }
                    else
                    {
                        meshData["meshPath"] = meshPath;
                    }
                    MergeBool(node, meshData,
                        useRendererAlias ? "meshRenderer.visible" : "mesh.visible",
                        "visible", true);
                    MergeNumber(node, meshData, "mesh.roughness", "roughness", 0.5d);
                    MergeNumber(node, meshData, "mesh.metallic", "metallic", 0.0d);
                    // Per-entity Material override. The bridge resolves
                    // materialPath to the registry GUID and the native runtime
                    // reconciles it into a single-slot binding. The legacy
                    // MeshRenderer alias still shares this canonical key.
                    var materialText = Text(node, "mesh.material");
                    var materialPath = NativeAssetPath(materialText);
                    if (string.IsNullOrWhiteSpace(materialText) ||
                        string.IsNullOrWhiteSpace(materialPath))
                    {
                        meshData.Remove("materialPath");
                        if (node.GetProperty("native.meshMaterialManaged") is true)
                            meshData.Remove("materialGuid");
                    }
                    else
                    {
                        meshData["materialPath"] = materialPath;
                    }
                    if (hidden) meshData["visible"] = false;
                    projectedComponents.Add(SceneComponentTypes.Mesh);
                    components.Add(new { type = SceneComponentTypes.Mesh, data = meshData });
                    break;
                case SceneComponentTypes.Collider:
                    if (projectedComponents.Add(SceneComponentTypes.Collider))
                    {
                        var data = NativeComponentData(node, SceneComponentTypes.Collider);
                        MergeBool(node, data, "collider.enabled", "enabled", true);
                        MergeText(node, data, "collider.shape", "shape", "Box");
                        MergeNumber(node, data, "collider.radius", "radius", 0.5d);
                        MergeNumber(node, data, "collider.halfX", "halfX", 0.5d);
                        MergeNumber(node, data, "collider.halfY", "halfY", 0.5d);
                        MergeNumber(node, data, "collider.halfZ", "halfZ", 0.5d);
                        MergeNumber(node, data, "collider.capsuleHeight", "capsuleHeight", 1.0d);
                        MergeBool(node, data, "collider.isSensor", "isSensor", false);
                        if (node.HasProperty("collider.category"))
                            data["category"] = (int)Number(node, "collider.category", 1d);
                        else if (!data.ContainsKey("category"))
                            data["category"] = 1;
                        if (node.HasProperty("collider.mask"))
                            data["mask"] = (int)Number(node, "collider.mask", 65535d);
                        else if (!data.ContainsKey("mask"))
                            data["mask"] = 65535;
                        components.Add(new { type = SceneComponentTypes.Collider, data });
                    }
                    break;
                case SceneComponentTypes.LightProbe:
                    if (projectedComponents.Add(SceneComponentTypes.LightProbe))
                    {
                        var data = NativeComponentData(node, SceneComponentTypes.LightProbe);
                        MergeBool(node, data, "lightProbe.enabled", "enabled", true);
                        MergeNumber(node, data, "lightProbe.range", "range", 5d);
                        components.Add(new { type = SceneComponentTypes.LightProbe, data });
                    }
                    break;
                case SceneComponentTypes.RigidBody:
                    if (projectedComponents.Add(SceneComponentTypes.RigidBody))
                    {
                        var data = NativeComponentData(node, SceneComponentTypes.RigidBody);
                        MergeText(node, data, "rigidbody.motionType", "motionType", "Dynamic");
                        MergeNumber(node, data, "rigidbody.linearDamping", "linearDamping", 0d);
                        MergeNumber(node, data, "rigidbody.angularDamping", "angularDamping", 0.05d);
                        components.Add(new { type = SceneComponentTypes.RigidBody, data });
                    }
                    break;
            }
        }

        // Native-only and unknown component contracts have no managed rows.
        // Append their owned raw payloads instead of dropping them on projection.
        foreach (var (type, data) in node.NativeComponents)
        {
            if (projectedComponents.Contains(type)) continue;
            var rawData = CopyNativeData(data);
            if (type == SceneComponentTypes.Mesh &&
                     rawData.TryGetValue("meshPath", out var rawMeshPath) &&
                     string.IsNullOrWhiteSpace(rawMeshPath as string))
            {
                rawData.Remove("meshPath");
            }
            components.Add(new { type, data = rawData });
        }

        var entity = new Dictionary<string, object?>
        {
            ["id"] = nativeId,
            ["name"] = node.Name,
            ["activeSelf"] = node.ActiveSelf,
            ["position"] = new[] { position, positionY, positionZ },
            ["rotation"] = new[] { rotation.X, rotation.Y, rotation.Z, rotation.W },
            ["scale"] = new[] { scaleX, scaleY, scaleZ },
            ["components"] = components,
        };
        if (parentId != 0) entity["parent"] = parentId;
        if (node.HasComponent(SceneComponentTypes.Sprite))
        {
            if (!string.IsNullOrWhiteSpace(spritePath))
            {
                entity["spritePath"] = spritePath;
            }
            else if (Text(node, "native.spriteGuid") is { Length: > 0 } spriteGuid
                     && node.GetProperty("native.spriteAssetManaged") is not true)
            {
                // No spritePath: the bridge leaves this native GUID untouched
                // unless the user explicitly cleared the managed asset path.
                entity["sprite"] = spriteGuid;
            }
            entity["spriteVisible"] = spriteVisible;
            entity["spriteLayer"] = spriteLayer;
        }
        if (!string.IsNullOrWhiteSpace(scriptPath))
        {
            entity["scriptPath"] = scriptPath;
        }
        else if (Text(node, "native.scriptGuid") is { Length: > 0 } scriptGuid
                 && node.GetProperty("native.scriptAssetManaged") is not true)
        {
            // An explicit managed clear must drop the native binding.
            entity["script"] = scriptGuid;
        }
        if (BuildPrefabInstance(node, document, identity) is { } prefabInstance)
            entity["prefabInstance"] = prefabInstance;
        return entity;
    }

    private static Dictionary<string, object?> NativeComponentData(SceneNode node, string type)
        => node.NativeComponents.TryGetValue(type, out var native)
            ? CopyNativeData(native)
            : new Dictionary<string, object?>(StringComparer.Ordinal);

    private static Dictionary<string, object?> CopyNativeData(JsonElement native)
    {
        var data = new Dictionary<string, object?>(StringComparer.Ordinal);
        if (native.ValueKind != JsonValueKind.Object) return data;
        foreach (var property in native.EnumerateObject())
            data[property.Name] = property.Value.Clone();
        return data;
    }

    private static void MergeBool(
        SceneNode node,
        IDictionary<string, object?> data,
        string property,
        string field,
        bool fallback)
    {
        if (node.HasProperty(property))
            data[field] = Bool(node, property, fallback);
        else if (!data.ContainsKey(field))
            data[field] = fallback;
    }

    private static void MergeNumber(
        SceneNode node,
        IDictionary<string, object?> data,
        string property,
        string field,
        double fallback)
    {
        if (node.HasProperty(property))
            data[field] = Number(node, property, fallback);
        else if (!data.ContainsKey(field))
            data[field] = fallback;
    }

    private static void MergeText(
        SceneNode node,
        IDictionary<string, object?> data,
        string property,
        string field,
        string fallback)
    {
        if (node.HasProperty(property))
            data[field] = Text(node, property, fallback);
        else if (!data.ContainsKey(field))
            data[field] = fallback;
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
            var attachedKeys = SceneNodeSchema.ForNode(item)
                .Select(property => property.Key)
                .ToHashSet(StringComparer.Ordinal);
            foreach (var (key, value) in item.PrefabOverrides)
            {
                if (key.StartsWith("property:", StringComparison.Ordinal) &&
                    !attachedKeys.Contains(key["property:".Length..]))
                    continue;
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

    /// <summary>
    /// Resolves a managed layer edit. Imported custom layers use the stable
    /// display string "Custom (8)"; choosing a standard layer clears that
    /// display companion, so a stale custom value cannot win.
    /// </summary>
    private static int ManagedSortingLayer(SceneNode node)
    {
        if (TryParseCustomLayer(Text(node, "sprite.layer.display"), out var custom))
            return custom;
        return SortingLayer(Text(node, "sprite.layer", "Default"));
    }

    private static bool TryParseCustomLayer(string display, out int layer)
    {
        layer = 0;
        var prefix = NovaStrings.Format("inspector.layer.custom", string.Empty);
        prefix = prefix[..^1]; // drop the closing parenthesis; the number follows.
        if (!display.StartsWith(prefix, StringComparison.Ordinal) || !display.EndsWith(')'))
            return false;
        var number = display[prefix.Length..^1];
        return int.TryParse(number, NumberStyles.None, CultureInfo.InvariantCulture, out layer)
               && layer >= 0;
    }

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

using Nova.UI;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Services.Model;

/// <summary>Stable component contract ids shared by the registry and schema.</summary>
public static class SceneComponentTypes
{
    public const string Transform = "Transform";
    public const string Sprite = "Sprite";
    public const string Script = "Script";
    public const string Camera = "Camera";
    public const string Light = "Light";
    public const string Mesh = "Mesh";
    public const string MeshRenderer = "MeshRenderer";
    public const string Collider = "Collider";
    public const string RigidBody = "RigidBody";
    public const string Physics3D = "Physics3D";
    public const string LightProbe = "LightProbe";
}

/// <summary>
/// Explicit property schema per component and node type. Kept pure so command
/// tests can use it. A node renders the union of its attached components, which
/// is what makes the EC-01 Add/Remove Component workflow schema-driven.
/// </summary>
public static class SceneNodeSchema
{
    private static readonly PropertyDefinition EntityActiveSelf =
        new(SceneNode.ActiveSelfPropertyKey, NovaStrings.Get("inspector.entity.active-self"),
            PropertyEditorKind.Boolean, true);

    private static readonly PropertyDefinition EntityTag =
        new("entity.tag", NovaStrings.Get("inspector.entity.tag"), PropertyEditorKind.Choice,
            "Untagged", Options: ["Untagged", "Player", "Enemy", "Environment", "UI"]);

    /// <summary>
    /// Managed edit -> native-ownership flag. An edit marks the native field as
    /// managed; the projection then treats an empty value as an explicit clear
    /// instead of preserving a legacy native GUID.
    /// </summary>
    private static readonly IReadOnlyDictionary<string, string> NativeManagedFlags =
        new Dictionary<string, string>(StringComparer.Ordinal)
        {
            ["sprite.asset"] = "native.spriteAssetManaged",
            ["sprite.visible"] = "native.spriteVisibilityManaged",
            ["sprite.layer"] = "native.spriteLayerManaged",
            ["script.asset"] = "native.scriptAssetManaged",
            ["mesh.asset"] = "native.meshAssetManaged",
            ["mesh.material"] = "native.meshMaterialManaged",
            ["meshRenderer.mesh"] = "native.meshRendererAssetManaged",
        };

    /// <summary>True when <paramref name="key"/> has a native-ownership flag.</summary>
    public static bool TryGetNativeManagedFlag(string key, out string flagKey)
    {
        if (NativeManagedFlags.TryGetValue(key, out var found))
        {
            flagKey = found;
            return true;
        }

        flagKey = string.Empty;
        return false;
    }

    /// <summary>
    /// Marks an asset reference as explicitly managed/cleared. Call this when a
    /// caller writes an empty path outside EditPropertyCommand (for example a
    /// test or a bulk migration) so the serializer drops the native GUID.
    /// </summary>
    public static bool ApplyExplicitClear(SceneNode node, string key)
    {
        ArgumentNullException.ThrowIfNull(node);
        if (!TryGetNativeManagedFlag(key, out var flagKey))
            return false;
        node.SetProperty(flagKey, true);
        return true;
    }

    private static readonly PropertyDefinition[] Transform =
    [
        new("position.x", NovaStrings.Get("inspector.prop.position-x"), PropertyEditorKind.Number, 0d, -10000, 10000, 0.1, "0.###"),
        new("position.y", NovaStrings.Get("inspector.prop.position-y"), PropertyEditorKind.Number, 0d, -10000, 10000, 0.1, "0.###"),
        new("position.z", NovaStrings.Get("inspector.prop.position-z"), PropertyEditorKind.Number, 0d, -10000, 10000, 0.1, "0.###"),
        new("rotation.x", NovaStrings.Get("inspector.prop.rotation-x"), PropertyEditorKind.Number, 0d, -360, 360, 1, "0.###"),
        new("rotation.y", NovaStrings.Get("inspector.prop.rotation-y"), PropertyEditorKind.Number, 0d, -360, 360, 1, "0.###"),
        new("rotation.z", NovaStrings.Get("inspector.prop.rotation-z"), PropertyEditorKind.Number, 0d, -360, 360, 1, "0.###"),
        new("scale.x", NovaStrings.Get("inspector.prop.scale-x"), PropertyEditorKind.Number, 1d, 0.001, 1000, 0.1, "0.###"),
        new("scale.y", NovaStrings.Get("inspector.prop.scale-y"), PropertyEditorKind.Number, 1d, 0.001, 1000, 0.1, "0.###"),
        new("scale.z", NovaStrings.Get("inspector.prop.scale-z"), PropertyEditorKind.Number, 1d, 0.001, 1000, 0.1, "0.###"),
    ];

    private static readonly PropertyDefinition[] Sprite =
    [
        new("sprite.visible", NovaStrings.Get("inspector.prop.visible"), PropertyEditorKind.Boolean, true),
        new("sprite.asset", NovaStrings.Get("inspector.prop.asset"), PropertyEditorKind.Asset,
            "sprites/placeholder.png"),
        new("sprite.layer", NovaStrings.Get("inspector.prop.layer"), PropertyEditorKind.Choice, "Default",
            Options: ["Background", "Default", "Foreground", "UI"]),
    ];

    // Native CameraComponent owns enabled/zoom/viewport/bounds plus the
    // projection fields that drive the editor frustum overlay.
    private static readonly PropertyDefinition[] Camera =
    [
        new("camera.enabled", NovaStrings.Get("inspector.prop.enabled"), PropertyEditorKind.Boolean, true),
        new("camera.zoom", NovaStrings.Get("inspector.prop.zoom"), PropertyEditorKind.Slider,
            1d, 0.001, 1000, 0.05, "0.###"),
        new("camera.viewport", NovaStrings.Get("inspector.prop.viewport"), PropertyEditorKind.Rect,
            "0 0 1280 720"),
        new("camera.bounds", NovaStrings.Get("inspector.prop.bounds"), PropertyEditorKind.Text, ""),
        new("camera.fov", NovaStrings.Get("inspector.prop.fov"), PropertyEditorKind.Number,
            60d, 1, 179, 1, "0.#"),
        new("camera.near", NovaStrings.Get("inspector.prop.near"), PropertyEditorKind.Number,
            0.1d, 0.001, 10000, 0.01, "0.###"),
        new("camera.far", NovaStrings.Get("inspector.prop.far"), PropertyEditorKind.Number,
            1000d, 1, 1000000, 10, "0.#"),
    ];

    private static readonly PropertyDefinition[] Light =
    [
        new("light.type", NovaStrings.Get("inspector.prop.type"), PropertyEditorKind.Choice, "Directional",
            Options: ["Directional", "Point"]),
        new("light.color", NovaStrings.Get("inspector.prop.color"), PropertyEditorKind.Color, "#FFFFFFFF"),
        new("light.intensity", NovaStrings.Get("inspector.prop.intensity"), PropertyEditorKind.Slider,
            1d, 0, 100, 0.05, "0.##"),
        new("light.radius", NovaStrings.Get("inspector.prop.radius"), PropertyEditorKind.Slider,
            10d, 0, 1000, 0.05, "0.##"),
    ];

    private static readonly PropertyDefinition[] LightProbe =
    [
        new("lightProbe.enabled", NovaStrings.Get("inspector.prop.enabled"), PropertyEditorKind.Boolean, true),
        new("lightProbe.range", NovaStrings.Get("inspector.prop.radius"), PropertyEditorKind.Slider,
            5d, 0.1d, 100d, 0.1d, "0.##"),
    ];

    /// <summary>Script is entity-level native state, not a native component.</summary>
    private static readonly PropertyDefinition[] Script =
    [
        new("script.asset", NovaStrings.Get("inspector.prop.script"), PropertyEditorKind.Asset, ""),
    ];

    private static readonly PropertyDefinition[] Mesh =
    [
        new("mesh.asset", NovaStrings.Get("inspector.prop.mesh-asset"), PropertyEditorKind.Asset,
            "meshes/placeholder.obj"),
        new("mesh.material", NovaStrings.Get("inspector.prop.mesh-material"), PropertyEditorKind.Asset,
            ""),
        new("mesh.visible", NovaStrings.Get("inspector.prop.visible"), PropertyEditorKind.Boolean, true),
        new("mesh.roughness", NovaStrings.Get("inspector.prop.roughness"), PropertyEditorKind.Slider,
            0.5d, 0, 1, 0.01, "0.##"),
        new("mesh.metallic", NovaStrings.Get("inspector.prop.metallic"), PropertyEditorKind.Slider,
            0d, 0, 1, 0.01, "0.##"),
    ];

    // Legacy alias for Mesh. Kept for imported documents; meshRenderer.material
    // has no native projection and is no longer an authoring row.
    private static readonly PropertyDefinition[] MeshRenderer =
    [
        new("meshRenderer.mesh", NovaStrings.Get("inspector.prop.mesh"), PropertyEditorKind.Asset,
            "meshes/placeholder.obj"),
        new("meshRenderer.visible", NovaStrings.Get("inspector.prop.visible"), PropertyEditorKind.Boolean, true),
    ];

    private static readonly PropertyDefinition[] Collider =
    [
        new("collider.enabled", NovaStrings.Get("inspector.prop.enabled"), PropertyEditorKind.Boolean, true),
        new("collider.shape", NovaStrings.Get("inspector.prop.shape"), PropertyEditorKind.Choice, "Box",
            Options: ["Box", "Circle", "Sphere3D", "Box3D", "Capsule3D"]),
        new("collider.radius", NovaStrings.Get("inspector.prop.radius"), PropertyEditorKind.Number,
            0.5, 0.001, 1000, 0.05),
        new("collider.halfX", NovaStrings.Get("inspector.prop.half-x"), PropertyEditorKind.Number,
            0.5, 0.001, 1000, 0.05),
        new("collider.halfY", NovaStrings.Get("inspector.prop.half-y"), PropertyEditorKind.Number,
            0.5, 0.001, 1000, 0.05),
        new("collider.halfZ", NovaStrings.Get("inspector.prop.half-z"), PropertyEditorKind.Number,
            0.5, 0.001, 1000, 0.05),
        new("collider.capsuleHeight", NovaStrings.Get("inspector.prop.capsule-height"), PropertyEditorKind.Number,
            1.0, 0.001, 1000, 0.05),
        new("collider.isSensor", NovaStrings.Get("inspector.prop.is-sensor"), PropertyEditorKind.Boolean, false),
        new("collider.category", NovaStrings.Get("inspector.prop.category"), PropertyEditorKind.BitMask,
            1d, 0, 65535, 1, Integer: true),
        new("collider.mask", NovaStrings.Get("inspector.prop.mask"), PropertyEditorKind.BitMask,
            65535d, 0, 65535, 1, Integer: true),
    ];

    private static readonly PropertyDefinition[] RigidBody =
    [
        new("rigidbody.motionType", NovaStrings.Get("inspector.prop.motion-type"), PropertyEditorKind.Choice, "Dynamic",
            Options: ["Static", "Kinematic", "Dynamic"]),
        new("rigidbody.linearDamping", NovaStrings.Get("inspector.prop.linear-damping"),
            PropertyEditorKind.Slider, 0d, 0, 100, 0.05),
        new("rigidbody.angularDamping", NovaStrings.Get("inspector.prop.angular-damping"),
            PropertyEditorKind.Slider, 0.05, 0, 100, 0.05),
    ];

    /// <summary>Property definitions owned by one component contract type.</summary>
    public static IReadOnlyList<PropertyDefinition> DefinitionsFor(string componentType)
        => componentType switch
        {
            SceneComponentTypes.Transform => Transform,
            SceneComponentTypes.Sprite => Sprite,
            SceneComponentTypes.Script => Script,
            SceneComponentTypes.Camera => Camera,
            SceneComponentTypes.Light => Light,
            SceneComponentTypes.Mesh => Mesh,
            SceneComponentTypes.MeshRenderer => MeshRenderer,
            SceneComponentTypes.Collider => Collider,
            SceneComponentTypes.RigidBody => RigidBody,
            SceneComponentTypes.LightProbe => LightProbe,
            _ => [],
        };

    /// <summary>Default component set for a node type.</summary>
    public static IReadOnlyList<string> DefaultComponentsFor(string type) => type switch
    {
        "Entity" => [SceneComponentTypes.Transform, SceneComponentTypes.Sprite],
        "Camera" => [SceneComponentTypes.Transform, SceneComponentTypes.Camera],
        "Light" => [SceneComponentTypes.Transform, SceneComponentTypes.Light],
        "LightProbe" => [SceneComponentTypes.Transform, SceneComponentTypes.LightProbe],
        _ => [],
    };

    /// <summary>Aggregate definitions for a node type's default components.</summary>
    public static IReadOnlyList<PropertyDefinition> For(string type)
        => Aggregate(DefaultComponentsFor(type));

    /// <summary>Aggregate definitions for one node's attached components.</summary>
    public static IReadOnlyList<PropertyDefinition> ForNode(SceneNode node)
    {
        ArgumentNullException.ThrowIfNull(node);
        var componentDefinitions = node.Components.Count == 0
            ? For(node.Type)
            : Aggregate(node.Components);

        // The synthetic document root is a Scene, not an entity: Active Self
        // has no meaning there. Detached prefab template roots keep the row when
        // their Type is an actual entity-like contract (Entity/Camera/Light).
        if (string.Equals(node.Type, "Scene", StringComparison.Ordinal))
            return componentDefinitions;
        return [EntityActiveSelf, EntityTag, .. componentDefinitions];
    }

    public static PropertyDefinition? Find(string type, string key)
        => For(type).FirstOrDefault(property => string.Equals(property.Key, key, StringComparison.Ordinal));

    public static PropertyDefinition? Find(SceneNode node, string key)
        => ForNode(node).FirstOrDefault(property => string.Equals(property.Key, key, StringComparison.Ordinal));

    public static SceneNode CreateNode(UiId id, string name, string type)
    {
        var node = new SceneNode(id, name, type);
        foreach (var component in DefaultComponentsFor(type))
        {
            node.AttachComponent(component);
            ApplyDefaults(node, component);
        }

        if (!string.Equals(type, "Scene", StringComparison.Ordinal))
            node.SetProperty("entity.tag", EntityTag.DefaultValue);

        return node;
    }

    /// <summary>
    /// Attaches every default property for a component. Existing keys keep their
    /// current value so adding a component never silently overwrites a value.
    /// </summary>
    public static void ApplyDefaults(SceneNode node, string componentType)
    {
        foreach (var property in DefinitionsFor(componentType))
        {
            if (!node.HasProperty(property.Key))
                node.SetProperty(property.Key, property.DefaultValue);
        }
    }

    private static PropertyDefinition[] Aggregate(IReadOnlyList<string> components)
    {
        var result = new List<PropertyDefinition>();
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (var component in components)
        {
            foreach (var property in DefinitionsFor(component))
            {
                if (seen.Add(property.Key))
                    result.Add(property);
            }
        }

        return [.. result];
    }
}

using Nova.UI;

namespace Nova.Editor.Services.Model;

/// <summary>Stable component contract ids shared by the registry and schema.</summary>
public static class SceneComponentTypes
{
    public const string Transform = "Transform";
    public const string Sprite = "Sprite";
    public const string Camera = "Camera";
    public const string Light = "Light";
    public const string Mesh = "Mesh";
    public const string MeshRenderer = "MeshRenderer";
    public const string Collider = "Collider";
    public const string RigidBody = "RigidBody";
    public const string Physics3D = "Physics3D";
}

/// <summary>
/// Explicit property schema per component and node type. Kept pure so command
/// tests can use it. A node renders the union of its attached components, which
/// is what makes the EC-01 Add/Remove Component workflow schema-driven.
/// </summary>
public static class SceneNodeSchema
{
    private static readonly PropertyDefinition[] Transform =
    [
        new("position.x", "Position X", PropertyEditorKind.Number, 0d, -10000, 10000, 0.1, "0.###"),
        new("position.y", "Position Y", PropertyEditorKind.Number, 0d, -10000, 10000, 0.1, "0.###"),
        new("position.z", "Position Z", PropertyEditorKind.Number, 0d, -10000, 10000, 0.1, "0.###"),
        new("rotation.x", "Rotation X", PropertyEditorKind.Number, 0d, -360, 360, 1, "0.###"),
        new("rotation.y", "Rotation Y", PropertyEditorKind.Number, 0d, -360, 360, 1, "0.###"),
        new("rotation.z", "Rotation Z", PropertyEditorKind.Number, 0d, -360, 360, 1, "0.###"),
        new("scale.x", "Scale X", PropertyEditorKind.Number, 1d, 0.001, 1000, 0.1, "0.###"),
        new("scale.y", "Scale Y", PropertyEditorKind.Number, 1d, 0.001, 1000, 0.1, "0.###"),
        new("scale.z", "Scale Z", PropertyEditorKind.Number, 1d, 0.001, 1000, 0.1, "0.###"),
    ];

    private static readonly PropertyDefinition[] Sprite =
    [
        new("sprite.visible", "Visible", PropertyEditorKind.Boolean, true),
        new("sprite.asset", "Asset", PropertyEditorKind.Text, "sprites/placeholder.png"),
        new("sprite.layer", "Layer", PropertyEditorKind.Choice, "Default",
            Options: ["Background", "Default", "Foreground", "UI"]),
    ];

    private static readonly PropertyDefinition[] Camera =
    [
        new("camera.fov", "Field of view", PropertyEditorKind.Number, 60d, 10, 120, 1, "0.#"),
        new("camera.near", "Near plane", PropertyEditorKind.Number, 0.1, 0.001, 100, 0.01, "0.###"),
        new("camera.far", "Far plane", PropertyEditorKind.Number, 1000d, 1, 100000, 10, "0.#"),
    ];

    private static readonly PropertyDefinition[] Light =
    [
        new("light.intensity", "Intensity", PropertyEditorKind.Number, 1d, 0, 100, 0.05, "0.##"),
        new("light.color", "Color", PropertyEditorKind.Text, "#FFFFFFFF"),
    ];

    private static readonly PropertyDefinition[] Mesh =
    [
        new("mesh.asset", "Mesh asset", PropertyEditorKind.Text, "meshes/placeholder.obj"),
        new("mesh.visible", "Visible", PropertyEditorKind.Boolean, true),
    ];

    private static readonly PropertyDefinition[] MeshRenderer =
    [
        new("meshRenderer.mesh", "Mesh", PropertyEditorKind.Text, "meshes/placeholder.obj"),
        new("meshRenderer.material", "Material", PropertyEditorKind.Text, "materials/default.mat"),
        new("meshRenderer.visible", "Visible", PropertyEditorKind.Boolean, true),
    ];

    private static readonly PropertyDefinition[] Collider =
    [
        new("collider.shape", "Shape", PropertyEditorKind.Choice, "Box",
            Options: ["Box", "Circle"]),
        new("collider.radius", "Radius", PropertyEditorKind.Number, 0.5, 0.001, 1000, 0.05),
        new("collider.halfX", "Half X", PropertyEditorKind.Number, 0.5, 0.001, 1000, 0.05),
        new("collider.halfY", "Half Y", PropertyEditorKind.Number, 0.5, 0.001, 1000, 0.05),
        new("collider.isSensor", "Is sensor", PropertyEditorKind.Boolean, false),
        new("collider.category", "Category", PropertyEditorKind.Number, 1d, 0, 65535, 1),
        new("collider.mask", "Mask", PropertyEditorKind.Number, 65535d, 0, 65535, 1),
    ];

    private static readonly PropertyDefinition[] RigidBody =
    [
        new("rigidbody.motionType", "Motion type", PropertyEditorKind.Choice, "Dynamic",
            Options: ["Static", "Kinematic", "Dynamic"]),
        new("rigidbody.mass", "Mass", PropertyEditorKind.Number, 1d, 0.001, 100000, 0.1),
        new("rigidbody.linearDamping", "Linear damping", PropertyEditorKind.Number, 0d, 0, 100, 0.05),
        new("rigidbody.angularDamping", "Angular damping", PropertyEditorKind.Number, 0.05, 0, 100, 0.05),
    ];

    /// <summary>Property definitions owned by one component contract type.</summary>
    public static IReadOnlyList<PropertyDefinition> DefinitionsFor(string componentType)
        => componentType switch
        {
            SceneComponentTypes.Transform => Transform,
            SceneComponentTypes.Sprite => Sprite,
            SceneComponentTypes.Camera => Camera,
            SceneComponentTypes.Light => Light,
            SceneComponentTypes.Mesh => Mesh,
            SceneComponentTypes.MeshRenderer => MeshRenderer,
            SceneComponentTypes.Collider => Collider,
            SceneComponentTypes.RigidBody => RigidBody,
            _ => [],
        };

    /// <summary>Default component set for a node type.</summary>
    public static IReadOnlyList<string> DefaultComponentsFor(string type) => type switch
    {
        "Entity" => [SceneComponentTypes.Transform, SceneComponentTypes.Sprite],
        "Camera" => [SceneComponentTypes.Transform, SceneComponentTypes.Camera],
        "Light" => [SceneComponentTypes.Transform, SceneComponentTypes.Light],
        _ => [],
    };

    /// <summary>Aggregate definitions for a node type's default components.</summary>
    public static IReadOnlyList<PropertyDefinition> For(string type)
        => Aggregate(DefaultComponentsFor(type));

    /// <summary>Aggregate definitions for one node's attached components.</summary>
    public static IReadOnlyList<PropertyDefinition> ForNode(SceneNode node)
    {
        ArgumentNullException.ThrowIfNull(node);
        return node.Components.Count == 0
            ? For(node.Type)
            : Aggregate(node.Components);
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

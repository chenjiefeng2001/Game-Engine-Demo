using Nova.UI.Core.Capabilities;

namespace Nova.Editor.Services.Model;

public enum ComponentCategory
{
    Core,
    Rendering,
    Camera,
    Physics,
    Audio,
    Animation,
    Gameplay,
    Ui,
}

public enum ComponentFieldKind
{
    Float,
    Integer,
    Boolean,
    Enum,
    Vector2,
    Vector3,
    Color,
    AssetReference,
    EntityReference,
    ReadOnly,
}

public sealed record ComponentFieldDescriptor(
    string Key,
    string Label,
    ComponentFieldKind Kind,
    bool Editable,
    IReadOnlyList<string>? Options = null);

/// <summary>
/// EC-00/EC-01 component metadata: one entry per engine component contract. The
/// Add Component menu and the schema-driven Inspector both read this list; no
/// hand-written button list is allowed to drift from it.
/// </summary>
public sealed record ComponentTypeDescriptor(
    string TypeId,
    string DisplayName,
    ComponentCategory Category,
    bool CanAdd,
    bool CanRemove,
    bool AllowMultiple,
    CapabilityState Availability,
    string? UnavailableReason,
    IReadOnlyList<ComponentFieldDescriptor> Fields,
    IReadOnlyList<string>? Dependencies = null)
{
    public bool IsAvailable => Availability == CapabilityState.Supported;
}

/// <summary>
/// Built-in component catalog. Availability describes the editor authoring
/// backend (the managed scene model). Native renderer/physics binding is a
/// separate capability and must never be inferred from this flag.
/// </summary>
public static class ComponentRegistry
{
    public static IReadOnlyList<ComponentTypeDescriptor> BuiltIn { get; } =
    [
        new(
            SceneComponentTypes.Transform,
            "Transform",
            ComponentCategory.Core,
            CanAdd: false,
            CanRemove: false,
            AllowMultiple: false,
            CapabilityState.Supported,
            UnavailableReason: "every entity owns exactly one Transform",
            Fields:
            [
                new("position", "Position", ComponentFieldKind.Vector3, true),
                new("rotation", "Rotation", ComponentFieldKind.Vector3, true),
                new("scale", "Scale", ComponentFieldKind.Vector3, true),
            ]),
        new(
            SceneComponentTypes.Sprite,
            "Sprite Renderer",
            ComponentCategory.Rendering,
            CanAdd: true,
            CanRemove: true,
            AllowMultiple: false,
            CapabilityState.Supported,
            UnavailableReason: null,
            Fields:
            [
                new("sprite.visible", "Visible", ComponentFieldKind.Boolean, true),
                new("sprite.asset", "Sprite", ComponentFieldKind.AssetReference, true),
                new("sprite.layer", "Sorting Layer", ComponentFieldKind.Enum, true,
                    ["Background", "Default", "Foreground", "UI"]),
            ]),
        new(
            SceneComponentTypes.Camera,
            "Camera",
            ComponentCategory.Camera,
            CanAdd: true,
            CanRemove: true,
            AllowMultiple: false,
            CapabilityState.Supported,
            UnavailableReason: null,
            Fields:
            [
                new("camera.fov", "Field of View", ComponentFieldKind.Float, true),
                new("camera.near", "Near", ComponentFieldKind.Float, true),
                new("camera.far", "Far", ComponentFieldKind.Float, true),
            ]),
        new(
            SceneComponentTypes.Light,
            "Light",
            ComponentCategory.Rendering,
            CanAdd: true,
            CanRemove: true,
            AllowMultiple: true,
            CapabilityState.Supported,
            UnavailableReason: null,
            Fields:
            [
                new("light.color", "Color", ComponentFieldKind.Color, true),
                new("light.intensity", "Intensity", ComponentFieldKind.Float, true),
            ]),
        new(
            SceneComponentTypes.Mesh,
            "Mesh",
            ComponentCategory.Rendering,
            CanAdd: true,
            CanRemove: true,
            AllowMultiple: false,
            CapabilityState.Supported,
            UnavailableReason: null,
            Fields:
            [
                new("mesh.asset", "Mesh", ComponentFieldKind.AssetReference, true),
                new("mesh.visible", "Visible", ComponentFieldKind.Boolean, true),
            ]),
        new(
            SceneComponentTypes.MeshRenderer,
            "Mesh Renderer",
            ComponentCategory.Rendering,
            CanAdd: true,
            CanRemove: true,
            AllowMultiple: false,
            CapabilityState.Supported,
            UnavailableReason: null,
            Fields:
            [
                new("meshRenderer.mesh", "Mesh", ComponentFieldKind.AssetReference, true),
                new("meshRenderer.material", "Material", ComponentFieldKind.AssetReference, true),
                new("meshRenderer.visible", "Visible", ComponentFieldKind.Boolean, true),
            ]),
        new(
            SceneComponentTypes.Collider,
            "Collider",
            ComponentCategory.Physics,
            CanAdd: true,
            CanRemove: true,
            AllowMultiple: false,
            CapabilityState.Supported,
            UnavailableReason: null,
            Fields:
            [
                new("collider.shape", "Shape", ComponentFieldKind.Enum, true, ["Box", "Circle"]),
                new("collider.radius", "Radius", ComponentFieldKind.Float, true),
                new("collider.halfX", "Half X", ComponentFieldKind.Float, true),
                new("collider.halfY", "Half Y", ComponentFieldKind.Float, true),
                new("collider.isSensor", "Is Sensor", ComponentFieldKind.Boolean, true),
                new("collider.category", "Category", ComponentFieldKind.Integer, true),
                new("collider.mask", "Mask", ComponentFieldKind.Integer, true),
            ]),
        new(
            SceneComponentTypes.RigidBody,
            "RigidBody",
            ComponentCategory.Physics,
            CanAdd: true,
            CanRemove: true,
            AllowMultiple: false,
            CapabilityState.Supported,
            UnavailableReason: null,
            Fields:
            [
                new("rigidbody.motionType", "Motion Type", ComponentFieldKind.Enum, true,
                    ["Static", "Kinematic", "Dynamic"]),
                new("rigidbody.mass", "Mass", ComponentFieldKind.Float, true),
                new("rigidbody.linearDamping", "Linear Damping", ComponentFieldKind.Float, true),
                new("rigidbody.angularDamping", "Angular Damping", ComponentFieldKind.Float, true),
            ]),
        new(
            SceneComponentTypes.Physics3D,
            "Physics 3D",
            ComponentCategory.Physics,
            CanAdd: false,
            CanRemove: false,
            AllowMultiple: false,
            CapabilityState.BackendUnavailable,
            UnavailableReason: "Physics3D is a world/body system, not an attachable editor component",
            Fields: [],
            Dependencies: [SceneComponentTypes.RigidBody]),
    ];

    public static ComponentTypeDescriptor? Find(string typeId)
        => BuiltIn.FirstOrDefault(component =>
            string.Equals(component.TypeId, typeId, StringComparison.Ordinal));

    /// <summary>Components the Add Component menu can offer for a node.</summary>
    public static IReadOnlyList<ComponentTypeDescriptor> AddableFor(SceneNode node)
    {
        ArgumentNullException.ThrowIfNull(node);
        return BuiltIn
            .Where(component => component.CanAdd && component.IsAvailable)
            .Where(component => component.AllowMultiple || !node.HasComponent(component.TypeId))
            .Where(component => component.Dependencies is null
                || component.Dependencies.All(node.HasComponent))
            .ToArray();
    }

    public static IReadOnlyList<ComponentTypeDescriptor> Addable
        => BuiltIn.Where(component => component.CanAdd && component.IsAvailable).ToArray();

    public static IEnumerable<IGrouping<ComponentCategory, ComponentTypeDescriptor>> ByCategory
        => BuiltIn.GroupBy(component => component.Category);
}

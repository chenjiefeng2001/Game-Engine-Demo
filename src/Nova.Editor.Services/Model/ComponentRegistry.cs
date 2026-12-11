using Nova.UI.Core.Capabilities;
using Nova.UI.Core.Localization;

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
    Text,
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
            NovaStrings.Get("component.name.transform"),
            ComponentCategory.Core,
            CanAdd: false,
            CanRemove: false,
            AllowMultiple: false,
            CapabilityState.Supported,
            UnavailableReason: NovaStrings.Get("component.reason.transform"),
            Fields:
            [
                new("position.x", NovaStrings.Get("inspector.prop.position-x"), ComponentFieldKind.Float, true),
                new("position.y", NovaStrings.Get("inspector.prop.position-y"), ComponentFieldKind.Float, true),
                new("position.z", NovaStrings.Get("inspector.prop.position-z"), ComponentFieldKind.Float, true),
                new("rotation.x", NovaStrings.Get("inspector.prop.rotation-x"), ComponentFieldKind.Float, true),
                new("rotation.y", NovaStrings.Get("inspector.prop.rotation-y"), ComponentFieldKind.Float, true),
                new("rotation.z", NovaStrings.Get("inspector.prop.rotation-z"), ComponentFieldKind.Float, true),
                new("scale.x", NovaStrings.Get("inspector.prop.scale-x"), ComponentFieldKind.Float, true),
                new("scale.y", NovaStrings.Get("inspector.prop.scale-y"), ComponentFieldKind.Float, true),
                new("scale.z", NovaStrings.Get("inspector.prop.scale-z"), ComponentFieldKind.Float, true),
            ]),
        new(
            SceneComponentTypes.Sprite,
            NovaStrings.Get("component.name.sprite-renderer"),
            ComponentCategory.Rendering,
            CanAdd: true,
            CanRemove: true,
            AllowMultiple: false,
            CapabilityState.Supported,
            UnavailableReason: null,
            Fields:
            [
                new("sprite.visible", NovaStrings.Get("inspector.prop.visible"), ComponentFieldKind.Boolean, true),
                new("sprite.asset", NovaStrings.Get("inspector.prop.asset"), ComponentFieldKind.AssetReference, true),
                new("sprite.layer", NovaStrings.Get("inspector.prop.layer"), ComponentFieldKind.Enum, true,
                    ["Background", "Default", "Foreground", "UI"]),
            ]),
        new(
            SceneComponentTypes.Script,
            NovaStrings.Get("component.name.script"),
            ComponentCategory.Gameplay,
            CanAdd: true,
            CanRemove: true,
            AllowMultiple: false,
            CapabilityState.Supported,
            UnavailableReason: null,
            Fields:
            [
                new("script.asset", NovaStrings.Get("inspector.prop.script"), ComponentFieldKind.AssetReference, true),
            ]),
        new(
            SceneComponentTypes.Camera,
            NovaStrings.Get("component.name.camera"),
            ComponentCategory.Camera,
            CanAdd: true,
            CanRemove: true,
            AllowMultiple: false,
            CapabilityState.Supported,
            UnavailableReason: null,
            Fields:
            [
                new("camera.enabled", NovaStrings.Get("inspector.prop.enabled"), ComponentFieldKind.Boolean, true),
                new("camera.zoom", NovaStrings.Get("inspector.prop.zoom"), ComponentFieldKind.Float, true),
                new("camera.viewport", NovaStrings.Get("inspector.prop.viewport"), ComponentFieldKind.Text, true),
                new("camera.bounds", NovaStrings.Get("inspector.prop.bounds"), ComponentFieldKind.Text, true),
                new("camera.fov", NovaStrings.Get("inspector.prop.fov"), ComponentFieldKind.Float, true),
                new("camera.near", NovaStrings.Get("inspector.prop.near"), ComponentFieldKind.Float, true),
                new("camera.far", NovaStrings.Get("inspector.prop.far"), ComponentFieldKind.Float, true),
            ]),
        new(
            SceneComponentTypes.Light,
            NovaStrings.Get("component.name.light"),
            ComponentCategory.Rendering,
            CanAdd: true,
            CanRemove: true,
            AllowMultiple: false,
            CapabilityState.Supported,
            UnavailableReason: null,
            Fields:
            [
                new("light.type", NovaStrings.Get("inspector.prop.type"), ComponentFieldKind.Enum, true,
                    ["Directional", "Point"]),
                new("light.color", NovaStrings.Get("inspector.prop.color"), ComponentFieldKind.Color, true),
                new("light.intensity", NovaStrings.Get("inspector.prop.intensity"), ComponentFieldKind.Float, true),
                new("light.radius", NovaStrings.Get("inspector.prop.radius"), ComponentFieldKind.Float, true),
            ]),
        new(
            SceneComponentTypes.LightProbe,
            NovaStrings.Get("component.name.lightprobe"),
            ComponentCategory.Rendering,
            CanAdd: true,
            CanRemove: true,
            AllowMultiple: false,
            CapabilityState.Supported,
            UnavailableReason: null,
            Fields:
            [
                new("lightProbe.enabled", NovaStrings.Get("inspector.prop.enabled"),
                    ComponentFieldKind.Boolean, true),
                new("lightProbe.range", NovaStrings.Get("inspector.prop.radius"),
                    ComponentFieldKind.Float, true),
            ]),
        new(
            SceneComponentTypes.Mesh,
            NovaStrings.Get("component.name.mesh"),
            ComponentCategory.Rendering,
            CanAdd: true,
            CanRemove: true,
            AllowMultiple: false,
            CapabilityState.Supported,
            UnavailableReason: null,
            Fields:
            [
                new("mesh.asset", NovaStrings.Get("inspector.prop.mesh-asset"),
                    ComponentFieldKind.AssetReference, true),
                new("mesh.material", NovaStrings.Get("inspector.prop.mesh-material"),
                    ComponentFieldKind.AssetReference, true),
                new("mesh.visible", NovaStrings.Get("inspector.prop.visible"), ComponentFieldKind.Boolean, true),
                new("mesh.roughness", NovaStrings.Get("inspector.prop.roughness"), ComponentFieldKind.Float, true),
                new("mesh.metallic", NovaStrings.Get("inspector.prop.metallic"), ComponentFieldKind.Float, true),
            ]),
        new(
            SceneComponentTypes.MeshRenderer,
            NovaStrings.Get("component.name.mesh-renderer"),
            ComponentCategory.Rendering,
            CanAdd: false,
            CanRemove: true,
            AllowMultiple: false,
            CapabilityState.Supported,
            UnavailableReason: NovaStrings.Get("component.reason.mesh-renderer"),
            Fields:
            [
                new("meshRenderer.mesh", NovaStrings.Get("inspector.prop.mesh"),
                    ComponentFieldKind.AssetReference, true),
                new("meshRenderer.visible", NovaStrings.Get("inspector.prop.visible"),
                    ComponentFieldKind.Boolean, true),
            ]),
        new(
            SceneComponentTypes.Collider,
            NovaStrings.Get("component.name.collider"),
            ComponentCategory.Physics,
            CanAdd: true,
            CanRemove: true,
            AllowMultiple: false,
            CapabilityState.Supported,
            UnavailableReason: null,
            Fields:
            [
                new("collider.enabled", NovaStrings.Get("inspector.prop.enabled"),
                    ComponentFieldKind.Boolean, true),
                new("collider.shape", NovaStrings.Get("inspector.prop.shape"), ComponentFieldKind.Enum, true,
                    ["Box", "Circle", "Sphere3D", "Box3D", "Capsule3D"]),
                new("collider.radius", NovaStrings.Get("inspector.prop.radius"), ComponentFieldKind.Float, true),
                new("collider.halfX", NovaStrings.Get("inspector.prop.half-x"), ComponentFieldKind.Float, true),
                new("collider.halfY", NovaStrings.Get("inspector.prop.half-y"), ComponentFieldKind.Float, true),
                new("collider.halfZ", NovaStrings.Get("inspector.prop.half-z"), ComponentFieldKind.Float, true),
                new("collider.capsuleHeight", NovaStrings.Get("inspector.prop.capsule-height"), ComponentFieldKind.Float, true),
                new("collider.isSensor", NovaStrings.Get("inspector.prop.is-sensor"),
                    ComponentFieldKind.Boolean, true),
                new("collider.category", NovaStrings.Get("inspector.prop.category"),
                    ComponentFieldKind.Integer, true),
                new("collider.mask", NovaStrings.Get("inspector.prop.mask"), ComponentFieldKind.Integer, true),
            ]),
        new(
            SceneComponentTypes.RigidBody,
            NovaStrings.Get("component.name.rigidbody"),
            ComponentCategory.Physics,
            CanAdd: true,
            CanRemove: true,
            AllowMultiple: false,
            CapabilityState.Supported,
            UnavailableReason: null,
            Fields:
            [
                new("rigidbody.motionType", NovaStrings.Get("inspector.prop.motion-type"),
                    ComponentFieldKind.Enum, true, ["Static", "Kinematic", "Dynamic"]),
                new("rigidbody.linearDamping", NovaStrings.Get("inspector.prop.linear-damping"),
                    ComponentFieldKind.Float, true),
                new("rigidbody.angularDamping", NovaStrings.Get("inspector.prop.angular-damping"),
                    ComponentFieldKind.Float, true),
            ]),
        new(
            SceneComponentTypes.Physics3D,
            NovaStrings.Get("component.name.physics3d"),
            ComponentCategory.Physics,
            CanAdd: false,
            CanRemove: false,
            AllowMultiple: false,
            CapabilityState.BackendUnavailable,
            UnavailableReason: NovaStrings.Get("component.reason.physics3d"),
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

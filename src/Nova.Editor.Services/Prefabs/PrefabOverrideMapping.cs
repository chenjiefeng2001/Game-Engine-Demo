using System.Globalization;

namespace Nova.Editor.Services.Prefabs;

/// <summary>
/// Translation between the managed inspector override keys
/// (<c>property:&lt;sceneKey&gt;</c>, <c>component:&lt;typeId&gt;</c>) and the native
/// scene v2 prefab override records (<c>component</c> + <c>field</c> + typed
/// <c>value</c>).
/// <para>
/// Only fields that both vocabularies define are mapped. Native's allowlist
/// (<c>Transform</c> TRS, <c>Mesh</c> GUID/PBR factors, <c>Camera</c> view fields,
/// <c>Collider</c> and <c>RigidBody</c>) is broader in some places and narrower
/// in others than the managed property schema, so anything unmapped is kept
/// verbatim in the native envelope instead of being silently rewritten.
/// </para>
/// </summary>
public static class PrefabOverrideMapping
{
    public enum ValueKind
    {
        Float,
        Integer,
        Bool,
        String,
    }

    public readonly record struct NativeOverrideField(
        string Component,
        string Field,
        ValueKind Kind);

    private static readonly Dictionary<string, NativeOverrideField> ManagedToNative =
        new(StringComparer.Ordinal)
        {
            ["position.x"] = new("Transform", "position.x", ValueKind.Float),
            ["position.y"] = new("Transform", "position.y", ValueKind.Float),
            ["position.z"] = new("Transform", "position.z", ValueKind.Float),
            ["rotation.x"] = new("Transform", "rotation.x", ValueKind.Float),
            ["rotation.y"] = new("Transform", "rotation.y", ValueKind.Float),
            ["rotation.z"] = new("Transform", "rotation.z", ValueKind.Float),
            ["scale.x"] = new("Transform", "scale.x", ValueKind.Float),
            ["scale.y"] = new("Transform", "scale.y", ValueKind.Float),
            ["scale.z"] = new("Transform", "scale.z", ValueKind.Float),
            ["mesh.roughness"] = new("Mesh", "roughness", ValueKind.Float),
            ["mesh.metallic"] = new("Mesh", "metallic", ValueKind.Float),
            ["camera.enabled"] = new("Camera", "enabled", ValueKind.Bool),
            ["camera.zoom"] = new("Camera", "zoom", ValueKind.Float),
            ["camera.viewport"] = new("Camera", "viewport", ValueKind.String),
            ["camera.bounds"] = new("Camera", "bounds", ValueKind.String),
            ["camera.fov"] = new("Camera", "fov", ValueKind.Float),
            ["camera.near"] = new("Camera", "near", ValueKind.Float),
            ["camera.far"] = new("Camera", "far", ValueKind.Float),
            ["collider.enabled"] = new("Collider", "enabled", ValueKind.Bool),
            ["collider.shape"] = new("Collider", "shape", ValueKind.String),
            ["collider.radius"] = new("Collider", "radius", ValueKind.Float),
            ["collider.halfX"] = new("Collider", "halfX", ValueKind.Float),
            ["collider.halfY"] = new("Collider", "halfY", ValueKind.Float),
            ["collider.halfZ"] = new("Collider", "halfZ", ValueKind.Float),
            ["collider.capsuleHeight"] = new("Collider", "capsuleHeight", ValueKind.Float),
            ["collider.isSensor"] = new("Collider", "isSensor", ValueKind.Bool),
            ["collider.category"] = new("Collider", "category", ValueKind.Integer),
            ["collider.mask"] = new("Collider", "mask", ValueKind.Integer),
            ["lightProbe.enabled"] = new("LightProbe", "enabled", ValueKind.Bool),
            ["lightProbe.range"] = new("LightProbe", "range", ValueKind.Float),
            ["rigidbody.motionType"] = new("RigidBody", "motionType", ValueKind.String),
            ["rigidbody.linearDamping"] = new("RigidBody", "linearDamping", ValueKind.Float),
            ["rigidbody.angularDamping"] = new("RigidBody", "angularDamping", ValueKind.Float),
        };

    /// <summary>Native field to managed scene property key, when a mapping exists.</summary>
    public static bool TryMapNativeField(
        string component,
        string field,
        out string sceneKey,
        out ValueKind kind)
    {
        sceneKey = string.Empty;
        kind = ValueKind.Float;
        switch (component)
        {
            case "Transform":
                if (field is "position.x" or "position.y" or "position.z"
                    or "rotation.x" or "rotation.y" or "rotation.z"
                    or "scale.x" or "scale.y" or "scale.z")
                {
                    sceneKey = field;
                    kind = ValueKind.Float;
                    return true;
                }
                return false;
            case "Mesh":
                if (field is "roughness" or "metallic")
                {
                    sceneKey = "mesh." + field;
                    kind = ValueKind.Float;
                    return true;
                }
                // Mesh.meshGuid cannot become a managed path without the registry.
                return false;
            case "Camera":
                if (field is "enabled" or "zoom" or "viewport" or "bounds"
                    or "fov" or "near" or "far")
                {
                    sceneKey = "camera." + field;
                    kind = field is "enabled" ? ValueKind.Bool
                        : field is "viewport" or "bounds" ? ValueKind.String
                        : ValueKind.Float;
                    return true;
                }
                return false;
            case "Collider":
                if (field is "enabled" or "shape" or "radius" or "halfX" or "halfY"
                    or "halfZ" or "capsuleHeight"
                    or "isSensor" or "category" or "mask")
                {
                    sceneKey = "collider." + field;
                    kind = field is "shape" ? ValueKind.String
                        : field is "enabled" or "isSensor" ? ValueKind.Bool
                        : field is "category" or "mask" ? ValueKind.Integer
                        : ValueKind.Float;
                    return true;
                }
                return false;
            case "LightProbe":
                if (field is "enabled" or "range")
                {
                    sceneKey = "lightProbe." + field;
                    kind = field is "enabled" ? ValueKind.Bool : ValueKind.Float;
                    return true;
                }
                return false;
            case "RigidBody":
                if (field is "motionType" or "linearDamping" or "angularDamping")
                {
                    sceneKey = "rigidbody." + field;
                    kind = field is "motionType" ? ValueKind.String : ValueKind.Float;
                    return true;
                }
                return false;
            // Mesh.meshGuid cannot become a managed path without the registry;
            // Camera and the rest of native's allowlist have no managed rows yet.
            default:
                return false;
        }
    }

    /// <summary>
    /// Maps a native override record to its managed key, or returns false when
    /// the field has no managed counterpart.
    /// </summary>
    public static bool TryMapNativeOverride(
        string component,
        string field,
        out string overrideKey,
        out object? managedValue,
        out ValueKind kind)
    {
        managedValue = null;
        if (TryMapNativeField(component, field, out var sceneKey, out kind))
        {
            overrideKey = "property:" + sceneKey;
            return true;
        }
        overrideKey = string.Empty;
        return false;
    }

    /// <summary>
    /// Maps a managed override key to a native record. <c>component:&lt;type&gt;</c>
    /// keys describe an added/removed component and have no native record
    /// equivalent, so they are never mapped.
    /// </summary>
    public static bool TryMapManagedOverride(
        string overrideKey,
        object? managedValue,
        out NativeOverrideField field,
        out object? nativeValue)
    {
        field = default;
        nativeValue = null;
        string sceneKey;
        if (overrideKey.StartsWith("property:", StringComparison.Ordinal))
            sceneKey = overrideKey["property:".Length..];
        else if (overrideKey.StartsWith("component:", StringComparison.Ordinal))
            return false;
        else
            sceneKey = overrideKey; // tolerate a bare scene key

        if (!ManagedToNative.TryGetValue(sceneKey, out field))
            return false;

        switch (field.Kind)
        {
            case ValueKind.Float:
                if (!TryAsDouble(managedValue, out var number)) return false;
                if (!double.IsFinite(number)) return false;
                if (Math.Abs(number) > float.MaxValue) return false;
                nativeValue = number;
                return true;
            case ValueKind.Integer:
                if (!TryAsDouble(managedValue, out var integral)) return false;
                if (!double.IsFinite(integral)) return false;
                if (Math.Abs(integral - Math.Round(integral)) > 1e-9) return false;
                if (integral < 0 || integral > 65535) return false;
                nativeValue = (long)Math.Round(integral);
                return true;
            case ValueKind.Bool:
                if (managedValue is bool flag)
                {
                    nativeValue = flag;
                    return true;
                }
                return false;
            case ValueKind.String:
                if (managedValue is string text)
                {
                    nativeValue = text;
                    return true;
                }
                return false;
            default:
                return false;
        }
    }

    private static bool TryAsDouble(object? value, out double number)
    {
        switch (value)
        {
            case double d: number = d; return true;
            case float f: number = f; return true;
            case int i: number = i; return true;
            case long l: number = l; return true;
            case decimal m: number = (double)m; return true;
            case string s when double.TryParse(s, NumberStyles.Float,
                CultureInfo.InvariantCulture, out var parsed):
                number = parsed;
                return true;
            default:
                number = 0d;
                return false;
        }
    }
}

using Avalonia.Media;

namespace AvaloniaEditor.Hierarchy;

public static class HierarchyIcons
{
    private static readonly Geometry EmptyEntity = Geometry.Parse("M12,4 L20,12 L12,20 L4,12 Z M12,8 L16,12 L12,16 L8,12 Z");
    private static readonly Geometry Group = Geometry.Parse("M3,6 H9 L11,8 H21 V19 H3 Z");
    private static readonly Geometry Entity = Geometry.Parse("M12,3 L21,12 L12,21 L3,12 Z M12,7 L17,12 L12,17 L7,12 Z");
    public static readonly Geometry ChevronDown = Geometry.Parse("M5,7 L19,7 L12,16 Z");
    public static readonly Geometry ChevronRight = Geometry.Parse("M7,5 L16,12 L7,19 Z");
    private static readonly Geometry Mesh = Geometry.Parse("M12,3 L21,8 V19 L12,24 L3,19 V8 Z M12,3 V24 M3,8 L12,13 L21,8");
    private static readonly Geometry Camera = Geometry.Parse("M3,7 H17 V19 H3 Z M17,11 L22,8 V18 L17,15 Z");
    private static readonly Geometry Physics = Geometry.Parse("M12,2 A10,10 0 1 0 12,22 A10,10 0 1 0 12,2 M12,6 V18 M6,12 H18");
    private static readonly Geometry Prefab = Geometry.Parse("M3,6 H9 L11,8 H21 V19 H3 Z M8,12 H16 V16 H8 Z");

    public static Geometry ForKind(string kind) => kind switch
    {
        "Mesh" => Mesh,
        "Camera" => Camera,
        "Physics" => Physics,
        "Prefab" => Prefab,
        "PrefabRoot" => Prefab,
        "Group" => Group,
        "Empty" => EmptyEntity,
        _ => Entity
    };
}
using System;
using System.IO;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace AvaloniaEditor.Viewport;

/// <summary>
/// UI-VP8-B：**编辑器工作区偏好**的持久化形态。
///
/// 只保存"下次启动时应当在"的**耐久**状态：gizmo 工具/坐标系/pivot、吸附与网格参数、
/// 显示开关。明确**不**包含任何瞬态：
///   - hover 目标 / 悬停高亮；
///   - selection 集合（选择是工程内容，不是工作区偏好，且不得跨工程泄漏）；
///   - 进行中的 gizmo drag（半提交的变换绝不能落盘）；
///   - 相机（由 <see cref="ViewportCameraStateStore"/> 独立负责）。
///
/// 这些字段的"不持久化"是契约的一部分，不是遗漏：把瞬态写进配置文件会在
/// 重启后制造一个**从未被用户确认过**的编辑状态。
/// </summary>
public sealed record ViewportWorkspaceState(
    int SchemaVersion,
    int Tool,
    int CoordinateSpace,
    int PivotMode,
    bool GridVisible,
    float GridSize,
    float GridOpacity,
    bool TranslateSnap,
    float TranslateStep,
    bool RotateSnap,
    float RotateStepDegrees,
    bool ScaleSnap,
    float ScaleStep,
    bool OriginOverlay,
    bool SelectionOutline,
    bool TransformGizmo,
    bool CameraGizmo,
    bool BoundsOverlay,
    bool ColliderOverlay)
{
    /// <summary>当前 schema 版本。未知版本的配置文件一律按"无配置"处理。</summary>
    public const int CurrentSchemaVersion = 1;

    public static ViewportWorkspaceState Default => new(
        CurrentSchemaVersion,
        Tool: 0,
        CoordinateSpace: 0,
        PivotMode: 0,
        GridVisible: true, GridSize: 1, GridOpacity: 1,
        TranslateSnap: false, TranslateStep: 0.5f,
        RotateSnap: false, RotateStepDegrees: 15,
        ScaleSnap: false, ScaleStep: 0.1f,
        OriginOverlay: true, SelectionOutline: true, TransformGizmo: true,
        CameraGizmo: true, BoundsOverlay: false, ColliderOverlay: false);

    public static ViewportWorkspaceState From(ViewportState state)
    {
        ArgumentNullException.ThrowIfNull(state);
        return new ViewportWorkspaceState(
            CurrentSchemaVersion,
            (int)state.Tool,
            (int)state.CoordinateSpace,
            (int)state.PivotMode,
            state.GridSnap.GridVisible, state.GridSnap.GridSize,
            state.GridSnap.GridOpacity,
            state.GridSnap.TranslateSnap, state.GridSnap.TranslateStep,
            state.GridSnap.RotateSnap, state.GridSnap.RotateStepDegrees,
            state.GridSnap.ScaleSnap, state.GridSnap.ScaleStep,
            state.Display.OriginOverlay, state.Display.SelectionOutline,
            state.Display.TransformGizmo, state.Display.CameraGizmo,
            state.Display.BoundsOverlay, state.Display.ColliderOverlay);
    }

    /// <summary>
    /// 把已保存的偏好写回 <paramref name="state"/>。**只**触碰耐久字段：
    /// 相机、选择、game view、hover 全部保持不变。
    ///
    /// 所有可枚举值都在这里做**范围校验**：损坏的配置不能把工具设成 99。
    /// </summary>
    public void ApplyTo(ViewportState state)
    {
        ArgumentNullException.ThrowIfNull(state);
        state.Tool = (ViewportTool)ClampEnum(Tool, 0, 3);
        state.CoordinateSpace = (ViewportCoordinateSpace)ClampEnum(CoordinateSpace, 0, 1);
        state.PivotMode = (ViewportPivotMode)ClampEnum(PivotMode, 0, 1);
        state.GridSnap = state.GridSnap with
        {
            GridVisible = GridVisible,
            GridSize = Positive(GridSize, 1.0f),
            GridOpacity = Unit(GridOpacity, 1.0f),
            TranslateSnap = TranslateSnap,
            TranslateStep = Positive(TranslateStep, 0.5f),
            RotateSnap = RotateSnap,
            RotateStepDegrees = Positive(RotateStepDegrees, 15.0f),
            ScaleSnap = ScaleSnap,
            ScaleStep = Positive(ScaleStep, 0.1f),
        };
        state.Display = state.Display with
        {
            OriginOverlay = OriginOverlay,
            SelectionOutline = SelectionOutline,
            TransformGizmo = TransformGizmo,
            CameraGizmo = CameraGizmo,
            BoundsOverlay = BoundsOverlay,
            ColliderOverlay = ColliderOverlay,
        };
    }

    private static int ClampEnum(int value, int min, int max)
        => Math.Clamp(value, min, max);

    private static float Positive(float value, float fallback)
        => float.IsFinite(value) && value > 0.0f ? value : fallback;

    private static float Unit(float value, float fallback)
        => float.IsFinite(value) ? Math.Clamp(value, 0.0f, 1.0f) : fallback;
}

public static class ViewportWorkspaceStateStore
{
    public const string PathOverrideVariable = "AVALONIA_VIEWPORT_WORKSPACE_PATH";

    private static readonly JsonSerializerOptions Options = new()
    {
        WriteIndented = false,
        DefaultIgnoreCondition = JsonIgnoreCondition.Never,
    };

    private static string StatePath
    {
        get
        {
            var overridePath = Environment.GetEnvironmentVariable(PathOverrideVariable);
            if (!string.IsNullOrWhiteSpace(overridePath))
            {
                var parent = Path.GetDirectoryName(overridePath);
                if (!string.IsNullOrEmpty(parent)) Directory.CreateDirectory(parent);
                return overridePath;
            }
            var dir = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                "AvaloniaEditor");
            Directory.CreateDirectory(dir);
            return Path.Combine(dir, "viewport_workspace.json");
        }
    }

    /// <summary>
    /// 读取已保存的工作区偏好。
    /// 返回 <c>null</c> 表示"没有可用配置"（缺失 / 损坏 / 版本未知）。
    /// **不**抛出、**不**猜测：调用方据此保持默认值。
    /// </summary>
    public static ViewportWorkspaceState? Load()
    {
        try
        {
            var path = StatePath;
            if (!File.Exists(path)) return null;
            var state = JsonSerializer.Deserialize<ViewportWorkspaceState>(
                File.ReadAllText(path), Options);
            if (state is null) return null;
            // 版本未知 = 不可解释的数据：宁可回到默认，也不做"有损猜测"。
            if (state.SchemaVersion != ViewportWorkspaceState.CurrentSchemaVersion)
                return null;
            return state;
        }
        catch
        {
            return null;
        }
    }

    public static bool Save(ViewportWorkspaceState state)
    {
        ArgumentNullException.ThrowIfNull(state);
        try
        {
            File.WriteAllText(StatePath, JsonSerializer.Serialize(state, Options));
            return true;
        }
        catch
        {
            return false;
        }
    }

    public static bool Save(ViewportState state)
    {
        ArgumentNullException.ThrowIfNull(state);
        return Save(ViewportWorkspaceState.From(state));
    }

    /// <summary>gate 用：显式删除，模拟"首次启动"。返回是否真的删掉了文件。</summary>
    public static bool Delete()
    {
        try
        {
            var path = StatePath;
            if (!File.Exists(path)) return false;
            File.Delete(path);
            return true;
        }
        catch
        {
            return false;
        }
    }

    public static string PathForDiagnostics => StatePath;
}

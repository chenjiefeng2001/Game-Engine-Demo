# Scene Viewport Capabilities (ABI v1.28 / 88 ops inventory)

> EC-ALIGN update (2026-11-25): the engine-host profile now also exposes scene
> projection + selection mapping + Save Scene + async PBO readback. Ops 83..85
> are documented in `capi.h` and `docs/EC-ALIGN-Delivery-Status.md`. The legacy
> table below is retained as the v1.26 baseline; where it says selection mapping
> is unavailable, that statement is superseded by v1.28.

> 本文是**只读盘点**结果，不是愿望清单。Nova 的 Scene 视口只能消费下列
> 已存在的 op / export；任何高阶能力缺失时，UI 必须由
> `SceneViewportCapabilities` 隐藏或置灰，**禁止扩写不存在的后端**。

## 1. 现有 op 能力映射

| 能力 | Bridge 入口 | 状态 | Nova 消费点 |
| --- | --- | --- | --- |
| 呈现帧拉取 | `EngineHost_Fetch(op 28 GET_PRESENTATION_FRAME)` | 支持 | `SceneFramePresenter` → `Image` |
| 视口回读尺寸 | packet header `width/height` + `SET_VIEWPORT_SIZE` | 支持 | `ViewportSizing` 比较后才下发 |
| 视口尺寸下发 | `EngineHost_Dispatch(op 30 SET_VIEWPORT_SIZE, float[2])` | 支持 | 画布 DIP × `RenderScaling` |
| 相机输入 | `EngineHost_Dispatch(op 31 SET_CAMERA_INPUT)` | 支持 | 悬浮工具胶囊 / 拖拽相机 |
| 相机状态（FOV/投影/轨道） | `EngineHost_Get/SetEditorCameraState` (export) | 支持 | 右上「Camera」弹出层、三轴 Tripod 读 yaw/pitch、轴点击写正交投影 |
| 选中实体回传 | `Fetch(op 29 PICK)` + `Dispatch(op 31 SET_CAMERA_INPUT, payloadVersion=2)` | 支持（单点 pick；scene entity id 由 op 47 解析） | 画布点击 → 选中轮廓 + 屏幕空间 Gizmo（注意：托管 Hierarchy 文档仍无 scene bridge） |
| 视图投影矩阵 | `EngineHost_Fetch(op 46 GET_EDITOR_VIEW_PROJECTION)` | 支持 | 悬浮层与拾取对齐 |
| 点击拾取 | `Dispatch(op 29 PICK)` → `Fetch(op 29)` | 支持 | 画布点击选择 |
| 框选拾取 | `Fetch(op 75 FETCH_VIEWPORT_REGION_PICK_RESULT)` | op 可回包，当前壳禁用 | 无 scene bridge，`SupportsSceneSelectionMapping=false`，不绘制框选壳 |
| 世界网格 | `Dispatch(op 76 SET_VIEWPORT_GRID)` | 支持 | 右上「Grid」开关 / 步长 / 透明度 |
| 叠加层 | `Dispatch(op 77 SET_VIEWPORT_OVERLAYS, mask)` | 支持（bit0 原点轴 / bit1 包围盒 / bit2 2D 碰撞体） | 右上「Overlays」多选 |
| 帧结果 / 帧时间 | `RuntimeResult.RawDtSeconds` / `EffectiveDtSeconds` / `FrameId` | 支持 | 左下遥测（FPS / Frame Time） |
| HUD 脏标记 | `EditorSessionRuntimeStats.HudDirty`（**仅 legacy session**） | EngineHost 无对应 op | 调度器降级为 `FrameId` 变化驱动 |
| Gizmo 模式 / 空间 / 吸附 | `EditorSession_SetGizmo*`（**仅 legacy session**） | EngineHost 无 op、无 session handle | 工具组按钮禁用 + Tooltip 说明 |
| DrawCall 计数 | `EngineHost_Fetch(op 80 GET_DRAW_CALLS)` | 支持（上一帧提交数；非破坏性读取） | 左下遥测真实数字 |
| 渲染模式枚举（Shaded/Wireframe/Unlit） | `Dispatch(op 78 SET_VIEW_MODE)` / `Fetch(op 79 GET_VIEW_MODE)` | 支持（仅 production 3D 能产出的模式） | Camera 弹出层下拉框，下一帧生效 |
| PiP / 第二视口 | 无 op | 缺失 | 不渲染入口 |
| 框选 → 选中实体映射 | Fetch 75 可回包，但回包是 native scene entity id，Nova 托管文档尚无 scene bridge | 当前壳不可用 | 框选手势禁用（`SupportsSceneSelectionMapping=false`） |
| Fly Speed 调节 | `Dispatch(op 81 SET_FLY_SPEED)` / `Fetch(op 82 GET_FLY_SPEED)` | 支持（0.05–100 u/s，下一帧生效） | Camera 弹出层滑块 |
| 视口背景 / 无限网格 | engine-internal shader（`assets/shaders/viewport_grid.frag`）+ `op 76 SET_VIEWPORT_GRID` | 支持（零 ABI 变更） | 深灰蓝渐变 + fwidth 抗锯齿 XZ 网格 |
| 选中 Gizmo | engine-internal DebugDraw screen pass | 视觉支持；拖动写回不在本切片 | 选中实体屏幕位置绘制轴杆/箭头/平面柄/Hover 黄色态 |

**结论**：视口帧、尺寸、相机、拾取、框选、网格、叠加层、帧时间、渲染模式、
DrawCall、Fly Speed 可用；PiP、Gizmo 写入、托管/native scene 选择映射不可用，
全部走能力降级。

## 2. `ISceneViewportCapabilities` 契约

实现：`src/Nova.UI.Core/Viewport/SceneViewportCapabilities.cs`。

```csharp
public interface ISceneViewportCapabilities
{
    string BackendName { get; }
    bool SupportsFrames { get; }
    bool SupportsResize { get; }
    bool SupportsCameraInput { get; }
    bool SupportsCameraState { get; }
    bool SupportsPick { get; }
    bool SupportsRegionPick { get; }
    bool SupportsGrid { get; }
    bool SupportsOverlays { get; }
    bool SupportsHudDirty { get; }
    bool SupportsGizmoState { get; }
    bool SupportsRenderModes { get; }
    bool SupportsPictureInPicture { get; }
    bool SupportsDrawCallStats { get; }
    bool SupportsFlySpeed { get; }
    bool SupportsSceneSelectionMapping { get; }
}
```

预置值：

- `SceneViewportCapabilities.EngineHost` — 上表状态的固定映射（ABI v1.28 / 88 ops；在 v1.27 基础上新增 op 86 `SET_GAME_VIEW` 与 op 87 `GET_GAME_VIEW_FRAME`，PiP 由此变为真实后端能力）。
- `SceneViewportCapabilities.Offline` — 全部 false，面板显示占位与离线说明。

`FromAbi` 只在 `abiVersion >= (1 << 16) | 28` 且 `opCount >= 88` 时选择
`EngineHost`；旧 bridge 一律降级为 `Offline`，不会用旧 op 语义解释新 UI。

## 3. 降级规则

1. 不可用菜单项**保留可见但置灰**，Tooltip = `viewport.capability.unavailable`，
   避免用户以为功能消失；`Supports* = false` 时绝不发送对应 Dispatch。
2. `HudDirty` 不可用时，调度器以 **`FrameId` 变化**作为脏信号；两者都没有时
   按 `RequestAnimationFrame` 节拍空转但**不重建位图**。
3. `DrawCall` 不可用时遥测显示 `—`，不得伪造数字；可用时数字来自
   `GET_DRAW_CALLS`（native 上一帧计数，非托管估算）。
4. Gizmo 现在由 managed VP4 数学投影驱动：Select/Move/Rotate/Scale/Space/Snap
   都对应真实的 Transform 属性事务；拖动结束只提交一条 undo 记录，Escape
   取消预览。native screen gizmo 仍是可见的轴指示器，命中测试使用同一
   `GET_EDITOR_VIEW_PROJECTION` 投影。
5. 渲染模式只接受 production 3D 真能产出的枚举值（Normal/Unlit/Wireframe/
   G-Buffer Normal/Depth/Albedo/LightingOnly）。枚举里存在但管线没有数据的
   模式在 ABI 边界显式拒绝，不下发、不静默回退。
6. Fly Speed 是 native 相机参数。面板打开时优先读取 host 值；读不到才用 UI
   默认值种子化 host，滑块范围 [0.1, 10] 落在 ABI 校验范围 [0.05, 100] 内。

## 4. 证据

- `tests/Nova.UI.Core.Tests/SceneViewportCapabilityTests.cs`
- `tests/Nova.UI.Core.Tests/SceneViewportOverlayModelTests.cs`
- `tests/Nova.UI.Core.Tests/SceneViewportSizingTests.cs`
- `tests/Nova.UI.Core.Tests/SceneViewportScheduleTests.cs`
- `tests/Nova.Editor.IntegrationTests/SceneViewportWiringTests.cs`（v1.26 面板 → frame source）
- `tests/Nova.Editor.IntegrationTests/TransformGizmoMathTests.cs`（gizmo 轴/hierarchy/undo 事务）
- `tests/test_bridge/test_mesh_runtime_host.cpp`（v1.26 ops 78..82 的 native 行为）
- `tests/test_bridge/test_scene_projection.cpp`（v1.27 ops 83..85、exact ids、async readback；v1.28 ops 86..87 Game View 尺寸/帧号/无新帧/独立 surface）
- `tests/Nova.Editor.IntegrationTests/ScenePersistenceTests.cs`（v1.28 / 88 managed mirror pin）
- `tests/Nova.Editor.IntegrationTests/SceneViewportWiringTests.cs`（当前 op/版本 pin；legacy `EditorAvalonia` 测试已归档移除）

# Layout and Rendering

## Shell 分区（v0.2）

```
Menu
Toolbar
┌────────────┬──────────────┬────────────┐
│ Hierarchy  │   Viewport   │ Inspector  │
│            │ grid surface │            │
├────────────┴──────────────┴────────────┤
│ Console / Output                       │
└────────────────────────────────────────┘
Status
```

实现：`src/Nova.Editor.Views/EditorShellView.axaml`。
模型：`WorkspaceLayout`（`src/Nova.UI.Core/Layout`）。
视口：`ViewportGridSpec`（`src/Nova.UI.Core/Layout`）+ `ViewportGridPanel`
（`src/Nova.UI.Avalonia/Layout`）。

## 布局规则

- 左/右面板最小宽度 `size.panel.min-width`（当前 160）。
- Console 最小高度 80；最大 600，且不超过窗口高度 - 220。
- 左右面板 + 中央视口至少保留 320px 中央列；贪婪配置会被按比例压缩。
- Splitter 使用 `GridSplitter`；v0.2 关闭拖动预览（`ShowsPreview=false`）。
- 面板隐藏时列/行宽度置 0，但保留上次尺寸；重新显示时恢复。
- 显示/隐藏命令执行前，workspace 通过 `LayoutMeasurer` 读取当前实际 Splitter 尺寸；因此隐藏前的手动调整不会丢失。
- 隐藏面板不销毁 workspace 状态；只改变可见性。

## 微网格（Micro-Grid）

- Avalonia 11.2 没有内建 `Grid.ColumnSpacing/RowSpacing`；`NovaGrid`
  （`src/Nova.UI.Controls/NovaGrid.cs`）在 measure/arrange 中按 token gutter
  预留间距，所有复合控件显式使用 `ColumnDefinitions`/`RowDefinitions` +
  `ColumnSpacing`/`RowSpacing`，不再用 `StackPanel` + 魔法 margin 模拟间距。
- 工具按钮统一 24 DIP（`nova-tool`），轴按钮 20 DIP，行高
  `size.outliner.row = 24`；所有间距落在 2/4/8/12 token 基线上。
- Inspector 复合行用 `Grid` 两列 + `SharedSizeGroup="NovaInspectorLabel"`，
  `ItemsControl` 设置 `Grid.IsSharedSizeScope="True"`，标签列跨行对齐；
  编辑器与描述改为两行 `NovaGrid`，`RowSpacing` 使用 `spacing.xxs`。
- 图标只允许 `NovaPathIcon`（`StreamGeometry`，14/16 DIP，
  `StyleKeyOverride=typeof(PathIcon)` 复用内置模板），不得用 emoji/符号字形。

## 持久化

文件：`%LOCALAPPDATA%/NovaEditor/layout.json`（可注入路径用于测试）。

流程：

1. 启动后 `InitializeLayoutAsync()` 后台读取；UI 先使用 `WorkspaceLayout.Default`。
2. 反序列化失败 / schema 不匹配 / 文件不可读 → 返回默认布局并记录原因。
3. 损坏文件尝试重命名为 `layout.json.corrupt-<UTC>`，不阻塞启动。
4. 保存写入同目录临时文件，再 `File.Move(..., overwrite: true)` 原子替换。
5. 并发保存通过 `SemaphoreSlim(1,1)` 串行化；失败返回 `LayoutSaveResult`。
6. 窗口关闭时取消首次 close，`await` 保存后再次 close；UI 线程不执行阻塞 I/O。

## 渲染边界

- `ViewportGridSpec` 只拥有视口 **chrome**（toolbar / canvas / status）的 DIP 几何；
  canvas 是唯一的 `*` 消费者，chrome 在高度不足时按固定顺序先收 status、再收 toolbar，
  诊断写入 `Diagnostics`，canvas 不会被压到最小尺寸以下。
- DIP→像素只有一处：`ViewportGridSpec.ToPixels`（`ceil(dip × scale)`）。视口状态行的
  DIP/px 读数由 `ViewportReadout` 从同一份解算结果生成，两者不会互相矛盾。
- toolbar / status 是**固定高度**的 chrome 行（28 / 22 DIP），因此这两个 Border 只允许
  横向 padding（`Padding="8,0"`）。主题类 `nova-toolbar` / `nova-status` 的四周 padding
  会把内容盒压到 5 DIP 以下，读数会被裁切、工具栏第二行文字会被不透明 canvas 覆盖——
  `ScenePanelViewportTests.Viewport_chrome_rows_do_not_spend_their_spec_height_on_vertical_padding`
  锁死该约束。
- `ViewportGridPanel` 只做放置与解算上报；它不创建图形表面、不绑定帧、不接触 native bridge。
  真实后端通过 `IEngineViewportHost` 注入，把帧挂到 `ScenePanelView.ViewportSurface` 里；
  `Nova.UI.Core` 不依赖具体图形 API。
- 自定义绘制控件（v0.4 Timeline/Grid）在进入前必须定义：
  - 命中测试区域与裁剪；
  - 资源生命周期（位图/几何缓存）；
  - 每帧分配上限；
  - 与虚拟化视口的协作方式。

## Scene 真实视口（v0.2）

- **帧链路**：`NativeViewportFrameSource`（`src/Nova.Editor.Services/Viewport`）通过新增的
  `Nova.Editor.Native` 消费既有 ABI v1.25：create → openProjectRooted → pump(31 camera input)
  → fetch(28) → present。零 ABI 变更；DLL/项目缺失时 fail-soft 回占位符。
- **呈递**：`SceneFramePresenter`（`Nova.UI.Avalonia/Viewport`）沿用既有 DPI 契约
  （bitmap DPI = `96 × RenderScaling`，`Stretch=None`），但**原地复用**位图：
  只有尺寸或缩放变化才重建，旧 frame_id 拒绝。
- **尺寸**：`ViewportSizing.ToPhysical` 是唯一 DIP→物理像素入口（`ceil`，1920×1080 上限），
  只有像素尺寸变化才下发 `SET_VIEWPORT_SIZE`。
- **调度**：`SceneViewportSchedule` + `TopLevel.RequestAnimationFrame`。首帧必泵；
  之后仅 frame_id 变化才泵；不可见/关闭立即停止；`HudDirty` 仅当传输层声明支持时参与。
- **悬浮 Chrome**：3×3 安全区（`SceneViewportOverlayLayout`）。左上 = 工具/坐标系/吸附，
  右上 = View/Camera/64×64 Axis Tripod，左下 = FPS/FrameTime/DrawCalls/拖拽增量。
  顶部 `viewport.toolbar` 行已删除（`ShowToolbar=false`），画布高度 = 总高 − 22 DIP 状态条；
  宿主标识只在状态条右侧出现一次。宽度 < 560 DIP 时 Camera/Tripod 折叠进溢出菜单；
  < 400 DIP 再折叠 Snap 预设；不可用能力（RenderMode/PiP/DrawCall/Gizmo 写入/FlySpeed）
  置灰并附 Tooltip，未选中但可用的按钮使用 `fg.secondary`，禁用态单独降透明度。
- **背景 / 网格**：`viewport_grid.frag` 在全屏 pass 中绘制深灰蓝渐变 +
  fwidth 抗锯齿的无限 XZ 网格与 X 红/Z 蓝轴；`op 76` 只控制可见性与 cell/opacity。
  `MeshRenderer` 增加半球环境色 + 补光，避免无灯光场景全黑。
- **指针**：右键/中键/Alt+左键 = 轨道相机（`Pointer.Capture`），滚轮 = 缩放；
  相机输入经既有 31 号 op 的 39-float 协议下发。左键短按 → `op 29` 单点 pick，
  命中后把 scene entity id 放进 op-31 payload v2 的 selection 槽，native 绘制琥珀色
  选中轮廓与屏幕空间 Gizmo（轴杆/箭头/平面柄，Hover 黄色）。
  Select 左键拖拽不绘制框选矩形：op 75 虽可回包，但 native scene entity id
  尚不能映射到托管文档，`SupportsSceneSelectionMapping=false`。

## Hierarchy Outliner（v0.2 现代化重构）

结构：`src/Nova.UI.Core/Hierarchy/`（模型）+ `src/Nova.Editor.Services/Hierarchy/`（发布器）
+ `HierarchyPanelViewModel` / `HierarchyRowViewModel`（投影）+ `HierarchyPanelView`（视图）。

- **双层投影**：命令层把每个节点作为一条 `HierarchyNodeRecord` 写进 `UiState`
  （id = `hierarchy.node.<entityId>`，key = `node`，载荷是 record 本身）。面板订阅
  `UiState.Changed` 并用 `GetChanges` 逐条 upsert/remove，按稳定 id 复用行对象；
  重命名、移动、增删都不会重建列表。
- **扁平可见投影**：`HierarchyProjection.Flatten` 产出
  `HierarchyEntry(EntityId, Depth, HasChildren, IsExpanded, IsAncestorGhost)`；
  搜索时只保留匹配节点与其祖先，祖先标记为 ghost（`RowOpacity = 0.55`）。
- **虚拟化**：`ListBox` + `VirtualizingStackPanel`，行高固定为 token
  `size.outliner.row = 24` DIP。
- **多列栅格**：`[eye 20] [lock 20] [guides + expander + icon + name *] [type 84]`；
  eye/lock 默认 `Opacity=0`，行 hover 或状态非默认时显示；斑马纹为低透明度覆盖层；
  禁用态行透明度 0.45。
- **3-Zone 拖放**：行高上 25% = Before、中 50% = Inside、下 75%+ = After；
  `HierarchyDrop.CanDrop` 拒绝自身与"父拖入子孙"的成环操作，全部经
  `MoveNodeCommand` 进入 `CommandHistory`。悬停折叠节点 500ms 自动展开。
- **键盘**：`Ctrl+A` 全选、`F2` 重命名、`Delete` 删除、`Ctrl+Space` 切换选择、
  `Shift+↑/↓` 区间选择、`→` 展开/进入首子节点、`←` 折叠/回到父节点、
  `Alt+点击箭头` 递归展开或折叠整棵子树。
- **外部选中**：视口/其他面板改选中时自动展开所有祖先并 `ScrollIntoView`。
- **搜索快照**：第一次进入搜索时捕获展开状态，清空搜索后精确恢复。
- **状态条**：`{shown} shown · {total} total · {selected} selected`。

## 虚拟化

- `NovaTreeView`/`NovaListView` 使用 Avalonia 默认虚拟化容器。
- 列表必须位于受约束的可视区域内（ScrollViewer/Grid 有明确高度），否则虚拟化退化为全量创建。
- 不在 ItemTemplate 中做文件扫描、同步 I/O 或大对象构造。
- Console 有界（400 行）并保留虚拟化 ListBox；这是 UI 侧上限，不是日志系统容量上限。

## 性能预算

| 指标 | 预算 | 测试 |
| --- | --- | --- |
| 单次状态写入 P95 | < 50 ms | `InteractionBudgetTests.Local_state_update_p95_is_under_50ms` |
| 1 万节点属性命令 P95 | < 50 ms | `Edit_command_on_10k_nodes_p95_is_under_50ms` |
| 1 万次索引查找总耗时 | < 500 ms | `Scene_lookup_is_indexed_not_linear` |
| `ViewportGridSpec.Solve` P95 | < 200 µs | `UiModernizationBudgetTests.Viewport_grid_solve_p95_is_under_200us` |
| 同尺寸重复求解分配 | 预热后 0 B | `UiModernizationBudgetTests.Viewport_grid_solve_at_a_stable_size_allocates_nothing_after_warmup` |
| `DockTreeDiff.Compute` P95 | < 1 ms | `UiModernizationBudgetTests.Dock_tree_diff_on_the_default_workspace_p95_is_under_1ms` |
| `DockWorkspaceDigest.Compute` P95 | < 1 ms | `UiModernizationBudgetTests.Dock_tree_digest_p95_is_under_1ms` |
| 单套调色板对比度审计 P95 | < 5 ms | `UiModernizationBudgetTests.Contrast_audit_on_a_palette_is_cheap_enough_to_run_in_a_contract_test` |
| `MotionPlan` 分配 | 有界（纯函数） | `UiModernizationBudgetTests.Motion_plan_resolution_is_pure_and_allocates_a_bounded_amount` |
| 减少动效折叠 | 所有时长归零 | `UiModernizationBudgetTests.Reduced_motion_collapses_every_duration_to_zero` |
| 10k 节点扁平投影 P95 | < 16 ms | `InteractionBudgetTests.Hierarchy_flatten_of_10k_nodes_p95_is_under_16ms` |
| 10k 节点搜索过滤 P95 | < 16 ms | `InteractionBudgetTests.Hierarchy_search_filter_over_10k_nodes_p95_is_under_16ms` |
| 10k 节点增量增删 P95 | < 16 ms | `InteractionBudgetTests.Hierarchy_incremental_add_and_remove_p95_is_under_16ms` |

这些是回归门禁，不是目标硬件性能承诺。正式基准见 `docs/benchmarks/nova-ui-baseline.md`。

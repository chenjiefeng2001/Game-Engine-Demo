# 工单 A 证据：金色四区布局 + 现代 Inspector + 层级清理 + 工具栏

日期：2026-11-23
状态：本地实现完成，等待人工评审后进入工单 B。未执行任何 git add/commit/push。

## 截图

| 文件 | 内容 |
| --- | --- |
| `01_default_layout_1262x759.png` | 默认四区布局全窗口截图（Hierarchy 22% / Scene 54% / Inspector 24% 全高 / Console 底栏 24%） |
| `02_inspector_vector3.png` | Inspector 3x 放大：实体头、Transform/Sprite 组件卡、内联 Vector3（X/Y/Z 轴色） |
| `03_hierarchy_player_marker.png` | Hierarchy 3x 放大：Scene/Entity/Light/Camera 14x14 单色图标、Player 红色标记线、选中行 Type 对比度 |

截图采集：

```powershell
# 删除 %LOCALAPPDATA%\NovaEditor\layout.json 以使用新默认布局
pwsh -File tools/ui/capture_nova_screenshot.ps1 `
  -Project src/Nova.Editor.App/Nova.Editor.App.csproj -WaitMilliseconds 5000
```

## 验证结果

| 门禁 | 结果 |
| --- | --- |
| `python tools/ui/check_no_emoji.py` | clean |
| `dotnet build Nova.sln -c Release` | 0 errors |
| `dotnet test Nova.sln -c Release` | Core 203/203，Controls 118/118，Performance 15/15，Editor.Integration 192/192 |
| `dotnet format Nova.sln --verify-no-changes` | exit 0 |
| `cmake --build build/Debug --config Release` | 成功 |
| `cmake --build build/Debug --config Debug` | 成功 |
| `ctest --test-dir build/Debug -C Release` | 23/23 passed |

### Vector3 专项

`tests/Nova.Editor.IntegrationTests/InspectorVector3Tests.cs`：

- `Scrub_math_uses_the_step_shift_precision_and_schema_range`
  - 50 DIP 拖拽、Step 0.1 -> +5.0
  - Shift 精确模式 -> +0.5
  - 越界钳制 -> 上限 10 / 下限 0
- `Vector3_edit_commits_through_the_property_row_and_undoes`
  - X=4.25 / Y=-1.5 直接写入 `SceneNode`
  - 两次 `CommandHistory` 撤销分别恢复 Y、X

`tests/Nova.UI.Controls.Tests/ControlContractTests.cs`：

- `Vector3_field_is_one_row_of_three_equal_axis_columns`
  - 3 个等宽星号列，每格 `18 + *`
  - 轴标签 X/Y/Z，数字框为 `NovaNumberField`
- `Vector3_field_collapses_the_z_column_when_it_is_hidden`
  - Scale 只有 X/Y 时 Z 列宽度归零、整格隐藏

### 布局专项

- `DockInteractionTests` 13/13、`DockDragTests` 13/13、`DockShellIntegrationTests` 13/13
- 默认拓扑：`dock.main` 0.22/0.78 -> 左 Hierarchy + 右拆分 54/78、24/78 -> 中列 0.76/0.24（Scene 上、`[Console, Assets]` 下）+ 右 Inspector
- 五面板计数、Header 顺序、隐藏/关闭/重开、真实鼠标拖拽与撤销均按新拓扑更新并通过

## 已实现

- 四区默认布局、表面层级 `#111318 / #181B22 / #222630`、1px 分隔线、2px 活动页签下划线。
- Inspector：
  - 实体头（Active、名称、类型、Layer chip）
  - Transform / Sprite Renderer / Camera / Light 组件卡（可折叠、Reset、More）
  - 内联 `NovaVector3Field`（3 等分、18 DIP 轴标、`SizeWestEast` 拖拽、Shift 0.1x、范围 tooltip + 非法边框）
  - 全宽 `+ Add Component`（无后端，禁用并给出说明）
- Hierarchy：14x14 单色 `PathIcon`、移除重复计数副标题、1px 缩进参考线、选中行 Type 对比度、Player 2px 红线、Eye/Lock 悬停一致。
- 工具栏：左侧 Undo/Redo 图标 + 中性 `+ Entity`，中间 Play/Pause/Step，右侧面包屑 + `*` + `Layout` 菜单（Save/Reset/Default/Wide/Theme）。
- 新增目录键与测试：`inspector.*`、`shell.toolbar.*`，目录覆盖率与死键检查保持 0。

## 能力门控（不伪造）

- Play/Pause/Step：ABI v1.25 无 transport op，按钮可见但禁用并显示 tooltip。
- `+ Add Component`：无组件目录后端，禁用。
- 组件卡 More 菜单、Wide Layout：无后端，禁用。
- Tag：无 schema/后端，实体头只显示真实存在的 Layer。
- MeshRenderer：`SceneNodeSchema` 无该组，按实际 schema 只渲染 Transform/Sprite/Camera/Light，不生成空卡。

## 待评审确认

1. `Player red line` 当前按“给 Player 行加 2px 红色标记线”实现；若原意是移除某条红色残留线，请指出，我改为删除。
2. `NovaComponentCard` 目前是 Inspector 内的 `NovaGrid` 卡片模板（复用 `NovaPathIcon`），未抽成 `Nova.UI.Controls` 的公共控件类；若工单要求公共控件契约，我下一步抽取。
3. 工单 B 的冲突见对话正文。

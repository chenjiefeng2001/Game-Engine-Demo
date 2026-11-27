# 工单 B 证据：Console / Asset Browser / Scene 打磨

日期：2026-11-24
路线：A（守 ABI 冻结红线，能力门控，不新增 bridge op）
状态：本地实现完成，未执行任何 git add/commit/push。

## 截图

| 文件 | 内容 |
| --- | --- |
| `01_console_toolbar_and_detail.png` | 全窗口：Console 工具栏、计数 chips、搜索、Error Pause、Details 开关 |
| `02_assets_grid_search_zoom.png` | Assets 面板：文件夹树 + 响应式卡片网格 + 搜索 + Zoom 滑杆 |
| `03_console_toolbar_zoom.png` | Console 工具栏 2x 放大 |

说明：Console 列表滚动跟随新输出；选中一行或点 `Details` 打开底部详情条，
`GridSplitter` 语义由 `Thumb` 实现（`GridSplitter` 的静态初始化需要 cursor factory，
无窗口的集成测试无法构造），可上下拖动调整详情高度；Error Pause 打开时遇到 Error
会暂停跟随并出现 `Paused` 恢复按钮。

## 实现内容

### Console

- 工具栏：`Clear` / `Collapse` / `Error Pause` / 搜索框 / `Info n` `Warn n` `Error n` 计数 chips / `Paused` / `Details`。
- 计数 chips 可点击过滤级别，不改写有界日志存储。
- 搜索大小写不敏感，按消息过滤。
- `Collapse` 将连续相同消息折叠为 `(xN)`。
- `Error Pause` 遇到 Error 暂停自动跟随；点击 `Paused` 恢复。
- 选中日志显示详情（毫秒时间戳 + 级别 + 完整消息）。
- 列表使用 `NovaListView` + `VirtualizingStackPanel`；VM 在追加时增量插入，不重建整表。

### Asset Browser

- 只读文件夹树（左侧）+ `NovaResponsiveGrid` 响应式卡片网格（右侧）。
- 卡片图标按扩展名：Folder / Image（png/jpg/bmp/tga/gif）/ Script（lua/cs/py/js）/ Audio（wav/ogg/mp3/flac）/ Scene（scene/json）/ Grid（shader）/ File。
- 搜索跨整棵树，卡片显示相对路径上下文；双击文件夹卡片进入。
- Zoom 滑杆 0.75x..1.6x 驱动 `TileWidth`/`TileHeight`，列数随 Dock 宽度自动重排。
- DnD 契约：卡片发布 `nova/asset-path:<relative>` 文本载荷；当前编辑器没有落点后端，拖拽不会写盘或改场景。

### Scene

- 可用工具前景统一提亮到 `#CBD5E1`（禁用的 Move/Rotate/Scale 仍为 0.42 透明度）。
- 3/4 默认相机已由引擎 `EditorCamera::Reset()` 提供（yaw 45 / pitch -30），无需覆盖。
- gizmo 形状切换/回写仍按 ABI 门控禁用；选中轮廓为引擎内部绘制。

## 验证

| 门禁 | 结果 |
| --- | --- |
| `python tools/ui/check_no_emoji.py` | clean |
| `dotnet build Nova.sln -c Release` | 0 errors |
| `dotnet test`（Core / Controls / Performance / Integration） | 203 / 119 / 15 / 204 |
| `dotnet format Nova.sln --verify-no-changes` | exit 0 |

新增测试：

- `ConsoleProjectionTests`：计数/chips、级别过滤、搜索、折叠、Error Pause、选中详情与增量追加。
- `AssetBrowserProjectionTests`：文件夹树、卡片排序与图标、进入文件夹、跨树搜索、Zoom 钳制、Drag 载荷前缀。
- `ControlContractTests`：`NovaResponsiveGrid` 换行/列宽/位置、`NovaVector3Field` 布局与 Z 列折叠。

## 仍然 gated

- Move/Rotate/Scale 的真实 gizmo 形状切换、回写、悬停：ABI v1.25 无 gizmo op。
- Play/Pause/Step：无 transport op（按钮禁用 + tooltip）。
- Add Component / Tag：无后端（按钮禁用 / 字段不渲染）。
- Render modes / PiP / DrawCalls / Fly Speed / Asset 拖拽落点：无 ABI 读写或落点后端。
- 3D 示例场景：gp01 仍为 2D sprite 场景；相机与光照由引擎侧提供。

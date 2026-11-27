# Interaction States

## 焦点

- 可交互控件使用 Avalonia 默认 Tab 顺序；不要通过 `IsTabStop=false` 规避布局问题。
- 自定义控件继承标准控件，保留其焦点行为（Button/TextBox/ComboBox/Expander/TreeView）。
- 焦点视觉由 token `color.focus` 驱动；TextBox focus 边框使用该 token。
- 键盘焦点环使用 `:focus-visible` + `size.focus-ring`（2 DIP）厚度，只在键盘路径出现；
  鼠标点击不画环，符合平台惯例。Button 与 `nova-subtle` 类控件都有该环，
  TextBox 的 `:focus` 边框同样取 `size.focus-ring` 厚度。

## 键盘

| 场景 | 行为 |
| --- | --- |
| `Ctrl+Z` / `Ctrl+Y` | Undo / Redo（shell KeyBinding → CommandRouter 命令） |
| `Ctrl+Shift+N` | 新增 Entity |
| `Delete` | 删除选中实体（根节点禁止） |
| `Ctrl+Shift+T` | 切换主题 |
| NumberField `Up`/`Down` | 按 `Step` 增减并提交 |
| NumberField `Enter` | 提交 |
| NumberField `Escape` | 回退到最后提交值 |
| TextField `Enter` / blur | 触发 `TextCommitted`，由行 ViewModel 走命令层 |

命令注册表 `CommandDescriptor.Gesture` 是快捷键元数据；实际 KeyBinding 由 Host/View 安装。v0.2 在 `EditorShellView` 中显式安装，便于后续迁移到可配置快捷键服务。

## Hierarchy Outliner 键盘

| 场景 | 行为 |
| --- | --- |
| `↑` / `↓` | 移动选中行 |
| `Shift+↑` / `Shift+↓` | 以锚点做区间选择 |
| `→` | 折叠节点展开；已展开则进入首个子节点 |
| `←` | 展开节点折叠；否则回到父节点行 |
| `Ctrl+Space` | 切换当前行选择 |
| `Ctrl+A` | 全选可见行 |
| `F2` | 行内重命名（Enter 提交 / Esc 取消） |
| `Delete` | 删除选中节点（含子树），走撤销栈 |
| `Alt+点击展开箭头` | 递归展开或折叠整棵子树 |
| `Esc`（搜索框外） | 清空搜索并恢复展开快照 |

## 禁用态

- 按钮 disabled 使用 opacity 0.45，由主题样式统一设置。
- 命令层 `CanExecute` 是唯一事实源；菜单/工具栏按钮状态应绑定命令可用性。
- 禁用控件不进入键盘交互；TreeView/ListBox 的禁用继承 Avalonia 行为。

## 错误态

- `NovaTextField.IsInvalid` / `NovaNumberField` 解析失败添加 `nova-invalid` 类，边框使用 `color.danger`。
- 模型校验失败（命令层）不会写入模型，不产生撤销记录；诊断进入 Console。
- `PropertyRowViewModel` 在失败时从模型重新同步显示值，避免 UI 与模型漂移。

## 主题切换

- 主题是数据；切换只重建 resource/style 集合。
- 控件的状态机、命令、焦点不随主题改变。
- 当前主题 ID 写入 `WorkspaceLayout.ThemeId` 并持久化。

## 动效态

- 状态反馈（hover/pressed/selected 的背景与边框）时长取 `duration.fast`，
  面板/浮层显现取 `duration.normal`。
- 只允许绘制属性做过渡（背景、边框、不透明度）；**不做**尺寸/位置动画，
  避免交互期间触发重排或第二趟布局。
- `NOVA_REDUCE_MOTION` ∈ {`1`,`true`,`yes`,`on`} 时所有过渡折叠为零，
  控件立即绘制终态；`MotionAdapterTests` 断言此时不安装任何 `Transitions`。
- 过渡由 `NovaMotionAdapter` 统一发布，不允许单个控件自建动画绕过该策略。

## 播报态（无障碍）

- 保存结果、选中项、dock 诊断三条状态行是 `AutomationLiveSetting.Polite` live region；
  命令结束播报，不抢焦点、不打断输入。
- 每个非文本控件的 `AutomationProperties.Name` 来自文案目录，
  `AutomationId` 是稳定的英文标识（`nova.status.message` 等），不随语言变化。
- 面板标题、列表、树、按钮的自动化元数据由 `NovaAutomation` 设置；
  `ShellLocalizationAndA11yTests` 断言名称、ID 与 live setting 三者都在。

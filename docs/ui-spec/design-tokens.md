# Design Tokens

实现：`src/Nova.UI.Core/Tokens/TokenKeys.cs`、`NovaTokens.cs`、`DesignTokenSet.cs`。
主题：`src/Nova.UI.Theme/NovaThemeCatalog.cs`。
Avalonia 映射：`src/Nova.UI.Avalonia/NovaThemeAdapter.cs`、`NovaResourceKeys.cs`。

## 类型

| TokenType | 例子 | Avalonia 资源 |
| --- | --- | --- |
| Color | `color.bg.panel = #181B22` | `Nova.Color.<key>` (`Color`) / `Nova.Brush.<key>` (`SolidColorBrush`) |
| Dimension | `spacing.md = 12` | `Nova.Number.<key>` (`double`) |
| FontSize | `font.size.sm = 12` | `Nova.Number.<key>` (`double`) |
| FontFamily | `font.family.ui = Segoe UI, ...` | `Nova.FontFamily.<key>` |
| FontWeight | `font.weight.semibold = SemiBold` | `Nova.FontWeight.<key>` |
| Duration | `duration.fast = 120` (ms) | `Nova.Duration.<key>` (`TimeSpan`) |

## 必需键（节选）

| 组 | 键 |
| --- | --- |
| 背景 | `color.bg.canvas/panel/elevated/input/hover/selected` |
| 前景 | `color.fg.primary/secondary/muted` |
| 语义 | `color.accent/accent.hover/accent.pressed`, `color.danger/warning/success`, `color.on-accent/on-danger`, `color.focus`, `color.border/border.strong`, `color.overlay` |
| 字体 | `font.family.ui/mono`, `font.size.xs/sm/md/lg/xl`, `font.weight.regular/semibold` |
| 间距 | `spacing.xxs/xs/sm/md/lg/xl` |
| 圆角 | `radius.sm/md/lg` |
| 尺寸 | `size.control.height(.sm/.lg)`, `size.icon`, `size.panel.header`, `size.splitter`, `size.panel.min-width/min-height`, `size.focus-ring`, `size.outliner.row`（24，Hierarchy 行高） |
| 动效 | `duration.fast/normal` |

完整清单由 `TokenKeys.Required` 定义；`DesignTokenSet.Validate` 校验缺失键与语法。

## 规则

1. 新增控件状态优先复用现有 token；不足时才新增 token，并同时更新 Dark/Light。
2. token 值使用 invariant culture 的字符串表示。
3. 颜色支持 `#RRGGBB` 与 `#AARRGGBB`。
4. 主题切换通过重建 Avalonia resources/styles 完成；控件本身不包含主题分支。
5. 主题缺失/非法时启动失败应 fail-fast（`NovaThemeAdapter.Apply` 抛异常）；布局损坏则 fail-soft（回退默认布局）。

## 对比度契约（WCAG AA）

实现：`src/Nova.UI.Core/Accessibility/ContrastRatio.cs`、`ContrastAudit.cs`；
Avalonia 映射由 `NovaThemeAdapter` 消费同一 token 表。

- 正文/语义对（surface ↔ 文本）必须 ≥ **4.5:1**。
- 状态对（hover / selected 背景上的文本）与**非文本**指示（焦点环、边框、选中条）必须 ≥ **3:1**。
  3:1 是 WCAG 1.4.11「非文本对比」与 1.4.3 大字号文本的下限，不因状态短暂而放宽。
- `NovaContrastContract.Pairs` 是硬编码的检查清单；`ContrastAudit.Run(NovaTokens.Dark/Light)`
  必须返回 0 条违规，否则 `Nova.UI.Core.Tests` 的 `ContrastAuditTests` 直接失败——调色板改动不能"顺手"降低可读性。
- 填充控件的前景使用 `color.on-accent` / `color.on-danger`，不允许使用 `Brushes.White`
  之类的字面量，否则浅色主题下会失去对比。

## 动效策略

实现：`src/Nova.UI.Core/Motion/MotionSettings.cs`、`MotionTokens.cs`、`MotionPlan.cs`；
Avalonia 侧 `src/Nova.UI.Avalonia/NovaMotionAdapter.cs`。

- 时长来自 token `duration.fast`（状态反馈）与 `duration.normal`（面板/浮层显现）。
- 只对**绘制属性**（背景/边框/不透明度）做过渡；尺寸与布局不做动画，避免交互期间触发重排。
- 减少动效：环境变量 `NOVA_REDUCE_MOTION` ∈ {`1`,`true`,`yes`,`on`} 时，
  `MotionPlan` 把两条时长都折叠为 `TimeSpan.Zero`，`Animate=false`，控件立即绘制终态。
- `MotionSettings.Current` 是进程级可变值，测试修改后必须 `MotionSettings.Override(null)` 还原。

## 文案目录（i18n）

实现：`src/Nova.UI.Core/Localization/TextCatalog.cs`（`TextCatalogFactory.English`、`NovaStrings`）；
XAML 标记扩展 `src/Nova.UI.Avalonia/Localization/TextExtension.cs`（`{loc:Text key}`）。

- 视图中不允许出现用户可见字面量：XAML 用 `{loc:Text surface.key}`，代码用 `NovaStrings.Get/Format`。
- 键按界面分组（`shell.*` / `panel.*` / `viewport.*` / `dock.*` / `devtools.*` / `status.*`），
  缺失键显示键本身而不是抛异常——UI 不会因为翻译缺失而崩溃。
- 实数进程门禁断言的状态文本（`Layout saved`、`Layout undone (panel content is not restored)` 等）
  由 `TextCatalogTests` 锁定，目录不得漂移。
- 解析发生在 XAML 加载时，所以 `NovaStrings.Use(...)` 要在窗口创建之前调用；换语言只影响之后创建的视图。
- 下划线加速键保留在目录值里（`_File`），Avalonia 自动化会剥离 `_`，所以菜单路径断言仍然是 `File → Save Layout`。
- `TextCatalogCoverageTests` 双向锁死目录：视图请求的键必须存在，目录里的键也必须有人用——
  没有死键，也没有拼错的键悄悄退化成"显示键名"。

## 无障碍

实现：`src/Nova.UI.Avalonia/NovaAutomation.cs`（`AutomationProperties` 的薄封装）。

- 每个非文本控件都有显式 `AutomationProperties.Name`（来自目录），不依赖控件内容推断。
- `AutomationProperties.AutomationId` 是稳定英文标识（`nova.status.message`、`nova.dock.root`…），**不翻译**。
- 状态行（保存结果、选择、dock 诊断）标记为 `AutomationLiveSetting.Polite` live region，
  屏幕阅读器在命令结束时播报而不抢焦点。
- 焦点环用 `:focus-visible` + `size.focus-ring` 厚度，只在键盘路径出现，符合平台惯例。

## 当前内置主题

- `nova.dark` — 默认离线深色主题。
- `nova.light` — 用于验证切换不会改变控件行为。

切换：`ThemeManager.Toggle()` 或命令 `theme.toggle`；当前主题 ID 持久化在 `WorkspaceLayout.ThemeId`。

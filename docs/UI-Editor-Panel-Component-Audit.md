# Nova 编辑器面板 / 功能组件审计报告

**审计日期**: 2026-11-24
**基线**: `bb76cea` + 当前工作树（F4 已收口；ABI v1.25 / 78 ops；Scene v2）
**审计对象**: 重构后的 Nova 编辑器（`src/Nova.Editor.*`、`src/Nova.UI.*`）
**参照**: Unity 6.x、Unreal Engine 5.x、Godot 4.x（公开文档与日常工作流，数量为近似值）
**性质**: 只读审计；不修改代码、不运行测试、不做 Git 操作。

**后续状态（2026-11-24）**: 本报告保留为 UI-EC 的审计基线。EC-00（Capability/组件注册）、EC-01（组件目录/Add-Remove/Inspector）和 EC-02 核心（资产身份/导入/预览/依赖/拖放）已在其后实施；当前状态、证据和明确延后项见 `docs/UI-EC-Delivery-Status.md` 与 `docs/UI-EC-Program-Plan.md`。本报告中的“Add Component 禁用 / 只读 Assets”等计数是审计时点事实。

---

## 1. 审计口径

### 1.1 计数规则

| 术语 | 口径 |
|---|---|
| 面板 (Panel) | 可停靠/可切换的顶层 dock 面板；不含菜单、工具栏、弹窗、flyout |
| 面板视图类 | `src/Nova.Editor.Views/Docking/*PanelView.axaml` 的独立视图 |
| 功能组件 (Inspector group/card) | Inspector 中可编辑的组件卡；一个卡可含多个属性行 |
| 属性 (Property) | `SceneNodeSchema` 中一个可编辑键（如 `position.x`） |
| 引擎组件类 | `engine/include/Engine/Core/GameObject/*Component.h` 中实际存在的可挂载组件（不含基类 `Component` 与 `TransformComponent` 核心） |
| 可用控件 | 实际可操作；禁用/能力门控单列，不混入可用计数 |
| 主流引擎数量 | 公开文档/常见安装的**代表性**数量，非穷举；不同版本/包会增减 |

### 1.2 版本与边界

- Nova：当前重构后 UI；旧 `editor_avalonia` UI-Viewport 仅作为 F4 合同的历史实现记录，不计入 Nova 面板数。
- Unity 6.x：核心编辑器窗口 + 常用包；组件按 `UnityEngine` 公开类估算。
- Unreal Engine 5.x：核心编辑器 + 常用编辑器；组件按常用 Actor Component 估算。
- Godot 4.x：核心 dock + 常用 Node 类估算。
- 数量用于量级比较，不声称逐项精确。

---

## 2. 当前 Nova 清单（实测）

### 2.1 Dock 面板：5 个

| # | 面板 | 实例 ID | 默认区域 | 实际功能 |
|---|---|---|---|---|
| 1 | Hierarchy | `editor.hierarchy` | 左侧 22% 全高 | 树、搜索、多选、展开/折叠、Eye/Lock、拖放重排/改父、内联重命名、footer 计数 |
| 2 | Scene | `editor.scene` | 中央 54% 上部 76% | 真实引擎 viewport、相机、网格、Pick、选择轮廓、工具条 |
| 3 | Inspector | `editor.inspector` | 右侧 24% 全高 | 实体头 + 4 个组件卡、属性编辑、Undo/Redo |
| 4 | Console | `editor.console` | 中央下部 24% | 级别过滤、搜索、折叠重复、Error Pause、详情、清空 |
| 5 | Assets | `editor.assets` | 中央下部 24% 右 tab | 只读文件夹树 + 响应式卡片网格、搜索、Zoom、拖拽载荷 |

补充：默认底部组为 `[Console, Assets]`；`Console` 为默认活动 tab。面板数为 5（不是 4）。

### 2.2 外壳与工具区

| 区域 | 数量 | 明细 |
|---|---|---|
| 顶部菜单 | 5 | File / Edit / Scene / View / Help |
| 工具栏 | 7 个主控件 | Undo、Redo、+ Entity、Play、Pause、Step、Layout 菜单 |
| 工具栏分组 | 3 | 左（Undo/Redo/Add）、中（transport）、右（breadcrumb + Layout） |
| 状态栏 | 4 个字段 | 保存状态、选择状态、层级数量、Dock 诊断 |
| Flyout | 2 + 1 | Scene View、Scene Camera、Layout |
| Layout 菜单项 | 5 | Save Layout、Reset Layout、Default Layout、Wide Layout（禁用）、Theme |

### 2.3 Inspector 组件卡与属性：4 卡 / 14 属性

| 组件卡 | 属性数 | 属性键 | 说明 |
|---|---:|---|---|
| Transform | 6 | `position.x/y/z`、`rotation.z`、`scale.x/y` | Position/Scale 用内联 Vector3；Rotation 仅 Z（2D） |
| Sprite Renderer | 3 | `sprite.visible`、`sprite.asset`、`sprite.layer` | 仅 Entity 有；Layer 4 选项 |
| Camera | 3 | `camera.fov`、`camera.near`、`camera.far` | 仅 Camera |
| Light | 2 | `light.intensity`、`light.color` | 仅 Light |
| **合计** | **14** | | 节点类型 `Entity`/`Camera`/`Light` |

组件卡头部含：折叠箭头、组件图标、标题、Reset、More（禁用）。
底部 `+ Add Component` 为全宽按钮，但**禁用**（无组件目录后端）。
实体头含 Active、名称、类型、Layer chip；Tag 未暴露（无 schema）。

### 2.4 引擎组件类 vs 编辑器暴露

| 引擎组件类 | 引擎存在 | Nova Inspector 暴露 | 备注 |
|---|---:|---:|---|
| Transform | 是（核心） | 是（Transform 卡） | 3 轴位置/缩放、Z 旋转 |
| Sprite | 是 | 是（Sprite Renderer 卡） | visible/asset/layer |
| Camera | 是 | 是（Camera 卡） | FOV/near/far |
| Light | 是 | 是（Light 卡） | intensity/color |
| Collider | 是 | **否** | 无 schema/卡 |
| RigidBody | 是 | **否** | 无 schema/卡 |
| Mesh | 是 | **否** | 无 schema/卡 |
| MeshRenderer | 是 | **否** | 无 schema/卡 |
| Physics3D | 是 | **否** | 无 schema/卡 |
| **合计** | **9** | **4 类（含 Transform）** | 3 个可挂载组件 + Transform |

结论：引擎已有 9 类组件，Nova 只暴露了 4 类；`Add Component` 禁用，因此 5 类组件（Collider/RigidBody/Mesh/MeshRenderer/Physics3D）在编辑器内不可创建或编辑。

### 2.5 Scene 工具 / 覆盖层

| 类别 | 数量 | 明细 | 可用性 |
|---|---:|---|---|
| 变换工具 | 4 | Select、Move、Rotate、Scale | 仅 Select 可用；Move/Rotate/Scale 因无 gizmo op 禁用 |
| 空间 | 1 | World/Local | 禁用（`SupportsGizmoState=false`） |
| 吸附 | 1 | Snap 0.25 | 禁用 |
| View flyout | 5 个开关 | Grid、Origin、Bounds、Colliders、Gizmo | Grid/Origin/Bounds/Colliders 可用；Gizmo 受限 |
| Render mode | 1 | Shaded | 禁用（无 Render mode ABI） |
| Camera flyout | 3 + 3 | FOV、Ortho、Fly Speed（禁用）；X/Y/Z 轴视角按钮 | FOV/Ortho/轴视角可用 |
| Transport | 3 | Play、Pause、Step | 全部禁用（无 transport op） |
| 状态读数 | 3 | FPS、Frame ms、Draw calls | FPS/Frame 可用；Draw calls 禁用 |

### 2.6 其余功能服务

| 服务 | 能力 | 缺口 |
|---|---|---|
| Hierarchy | 搜索、多选、拖放、重命名、Eye/Lock | 无类型过滤 chip、无场景/预制体分组、无原生选中双向映射 |
| Console | 级别过滤、搜索、折叠、Error Pause、详情 | 无堆栈/源码跳转、无日志持久化 |
| Assets | 只读树、卡片、搜索、Zoom、拖拽载荷 | 无导入/预览/缩略图、无 drop target、无上下文菜单 |
| Inspector | 实体头、组件卡、属性编辑、Undo/Redo | 无 Add/Remove Component、无 Tag、无 Material 预览 |
| Undo/Redo | 属性命令、层级拖动、布局 | 组件结构变更未覆盖（无 Add Component） |

---

## 3. 主流引擎对比

### 3.1 面板/编辑器窗口

| 引擎 | 核心面板/窗口数量 | 代表面板 | 与 Nova 的差距 |
|---|---:|---|---|
| **Nova** | **5** | Hierarchy、Scene、Inspector、Console、Assets | — |
| Unity 6.x | 20+（含包 30+） | Hierarchy、Scene、Game、Inspector、Project、Console、Animation、Animator、Profiler、Lighting、Navigation、Audio Mixer、Timeline、Package Manager、Build Profiles、Player Settings、Shader Graph、VFX Graph、Prefab Stage、Test Runner、Version Control | 缺 15+ 类：Game/Play、Profiler、Project Settings、Build、Material/Shader、Animation/Timeline、Prefab、Audio、Nav、Lighting、VCS、插件 |
| Unreal 5.x | 20+ | World Outliner、Details、Content Browser、Place Actors、World Settings、Output Log、Message Log、Statistics、Insights、Blueprint Editor、Material Editor、Niagara、Sequencer、Static/Skeletal Mesh Editor、Animation Editor、Project Settings、Plugins、Source Control、Build/Cook | 缺 15+ 类：Blueprint、Niagara、Sequencer、Material/Mesh 编辑器、World Settings、Statistics/Insights、Build/Cook、插件、VCS |
| Godot 4.x | 15–20 | Scene、Import、FileSystem、Node、Inspector、History、Output、Debugger、Audio、Animation、Shader、TileMap、AssetLib、Project Settings、Editor Settings、Script、Monitor、Profiler | 缺 10+ 类：Import、FileSystem 完整资产、Node 库、History、Debugger、Animation、Shader、TileMap、Profiler、Project Settings |

**面板覆盖率**（按 20 个主流核心面板计）：Nova 5/20 ≈ **25%**。
**按“完整编辑器窗口”计**：Nova 5/30+ ≈ **17%**。

### 3.2 功能组件/节点数量

| 引擎 | 组件/节点量级 | 代表组件/节点 | Nova 对应 |
|---|---:|---|---|
| **Nova** | **4 个 Inspector 组 / 14 属性** | Transform、Sprite Renderer、Camera、Light | — |
| Unity 6.x | 100+ 内置组件类；常用 3D 工作流 30–40 | Transform、Mesh Filter/Renderer、Collider 系列、Rigidbody、CharacterController、Camera、Light 系列、AudioSource、Animator、ParticleSystem、Canvas/UI、NavMeshAgent、Terrain、Tilemap、VideoPlayer、XR | 4/30–40 ≈ **10–13%**（常用 3D）；4/100+ ≈ **4%**（全量） |
| Unreal 5.x | 60–100+ 常用 Actor Component；引擎类更多 | Scene、StaticMesh、SkeletalMesh、Camera、SpringArm、Light 系列、PostProcess、Collision、Audio、Niagara、CharacterMovement、ProjectileMovement、Widget、Spline、Decal | 4/60–100 ≈ **4–7%** |
| Godot 4.x | 100+ Node 类；常用 2D/3D 30–50 | Node2D/3D、Sprite2D/3D、AnimatedSprite、Camera2D/3D、Light2D/3D、CollisionShape、RigidBody/CharacterBody、AudioStreamPlayer、AnimationPlayer、GPUParticles、Control/UI、TileMap、NavigationAgent | 4/30–50 ≈ **8–13%** |

**组件广度结论**：Nova 的功能组件广度约为主流通用引擎常用组件集的 **4–13%**；仅就“2D 精灵 + 相机 + 灯光 + 变换”这一窄切片，Nova 覆盖了该切片的 **约 80–100%**。

### 3.3 编辑工作流成熟度

| 维度 | Nova | Unity | Unreal | Godot |
|---|---|---|---|---|
| 停靠/布局 | 5 面板，四区 + 底部组，可拖动 | 完整可停靠 | 完整可停靠 | 完整可停靠 |
| 场景视口 | 真实引擎 viewport、相机、Pick、轮廓 | 完整 | 完整 | 完整 |
| Gizmo | 仅 Select；Move/Rotate/Scale 禁用 | 完整 | 完整 | 完整 |
| 组件增删 | 无（Add Component 禁用） | 完整 | 完整 | 完整 |
| 属性编辑/Undo | 14 属性 + 命令历史 | 完整 | 完整 | 完整 |
| Play/运行时 | 0（transport 禁用） | 完整 | 完整 | 完整 |
| 资产管线 | 只读浏览 | 导入/预览/依赖/构建 | 导入/预览/引用/烘焙 | 导入/预览/依赖 |
| Prefab/Blueprint | 无 | Prefab | Blueprint | Scene/PackedScene |
| 调试/Profiler | Console + FPS/Frame | Profiler/Frame Debugger | Insights/Statistics | Debugger/Profiler |
| 扩展/插件 | 无 | 包/插件 | 插件/模块 | 插件/AssetLib |
| 构建/发布 | 无 | Build Profiles | Build/Cook | Export Templates |
| 版本控制 | 无 | VCS 包 | Source Control | Git 插件 |
| 2D/3D 广度 | 2D sprite + 3D 视口 | 2D/3D 全量 | 3D 为主 | 2D/3D 全量 |

### 3.4 量化评估（0–5 分，审计评分）

| 维度 | 权重 | Nova | Unity | Unreal | Godot |
|---|---:|---:|---:|---:|---:|
| 面板/布局 | 10% | 2.5 | 5 | 5 | 4.5 |
| Inspector/组件 | 20% | 2.0 | 5 | 5 | 4.5 |
| 视口/导航 | 15% | 3.0 | 5 | 5 | 4.5 |
| Gizmo/交互 | 15% | 1.5 | 5 | 5 | 4.5 |
| 资产管线 | 10% | 1.5 | 5 | 5 | 4.5 |
| 调试/控制台 | 5% | 3.5 | 5 | 5 | 4.5 |
| Play/运行时 | 10% | 0.5 | 5 | 5 | 5 |
| 扩展/预制体 | 10% | 0.5 | 5 | 5 | 4.5 |
| 2D/3D 广度 | 5% | 1.5 | 5 | 5 | 4.5 |
| **加权总分** | 100% | **≈1.83 / 5（37%）** | ≈5.0 | ≈5.0 | ≈4.6 |

> 加权分是“通用引擎编辑器”视角；如果只按 Nova 的目标切片（2D sprite 场景查看/属性编辑/层级/控制台/资产浏览）计算，核心闭环完成度约 **75–85%**；但按面板与组件**广度**衡量，通用编辑器能力仅约 **1/5**（面板 17–25%，常用组件 4–13%）。

---

## 4. 缺口清单（按优先级）

### P0 — 阻断“编辑器”基本闭环

| ID | 缺口 | 现状 | 影响 | 可行性 |
|---|---|---|---|---|
| GAP-01 | Play/Pause/Step + 运行时状态 | 按钮存在但禁用 | 无法试玩/验证游戏逻辑 | 需 transport ABI |
| GAP-02 | Add/Remove Component + 组件目录 | `+ Add Component` 禁用 | 无法搭建实体 | 需组件目录 + schema/后端 |
| GAP-03 | Move/Rotate/Scale gizmo | 仅 Select；其余禁用 | 只能在 Inspector 输数字 | 需 gizmo ABI |
| GAP-04 | MeshRenderer / 3D 场景 | 引擎有 Mesh/MeshRenderer，编辑器不暴露 | 无法做 3D 资产编辑 | 需 schema + 渲染同步 |
| GAP-05 | Collider/RigidBody/Physics3D | 引擎有，编辑器不暴露 | 无法做物理/碰撞编辑 | 需 schema + 后端 |
| GAP-06 | Prefab/实例化 | 无 | 无法复用实体 | 需 prefab 模型/命令 |
| GAP-07 | 资产导入/预览/DnD 落点 | 只读浏览 | 资产无法进入场景 | 需导入服务 + drop target |
| GAP-08 | Project/Player/Build 设置 | 无 | 无法配置/构建项目 | 需设置模型 + 构建管线 |

### P1 — 影响日常生产效率

| ID | 缺口 | 说明 |
|---|---|---|
| GAP-09 | 材质/Shader 编辑器 | 无材质预览、无 Shader Graph |
| GAP-10 | Profiler/Statistics/Frame Debugger | 仅 FPS/Frame；Draw calls 禁用 |
| GAP-11 | 动画/时间轴 | 无 Animation/Timeline/Sequencer |
| GAP-12 | 音频混音器/AudioSource | 无音频组件/混音面板 |
| GAP-13 | 粒子/VFX | 无 Particle/Niagara 等价物 |
| GAP-14 | UI/Canvas 编辑器 | 无 UI 搭建 |
| GAP-15 | TileMap/Terrain/NavMesh | 无 2D 地图/地形/导航 |
| GAP-16 | Game View / 多视口 / PiP | 仅 Scene 视口 |
| GAP-17 | Render modes / 后处理 | 仅 Shaded；无 Unlit/Wireframe/Post |
| GAP-18 | 版本控制/协作 | 无 VCS 面板 |
| GAP-19 | 插件/扩展系统 | 无插件 API/包管理 |
| GAP-20 | 控制台堆栈/源码跳转/持久化 | 仅内存日志 |

### P2 — 生态与规模化

| ID | 缺口 |
|---|---|
| GAP-21 | 本地化/多语言（当前主要为英文 + 少量中文注释） |
| GAP-22 | 快捷键方案/输入映射编辑 |
| GAP-23 | 多窗口/多显示器布局记忆 |
| GAP-24 | 脚本编辑器/调试器 |
| GAP-25 | 资源依赖/引用查看器 |
| GAP-26 | 光照烘焙/全局光照 |
| GAP-27 | 地形/植被/大世界 |
| GAP-28 | 网络/多人编辑 |
| GAP-29 | 自动化测试/CI 编辑器集成 |
| GAP-30 | 崩溃报告/遥测（crashes 仅本地） |

---

## 5. 能力门控说明（不是实现缺陷，而是 ABI 冻结结果）

| 功能 | 门控原因 |
|---|---|
| Move/Rotate/Scale/World/Snap | `SupportsGizmoState=false`；ABI v1.25 无 gizmo op |
| Play/Pause/Step | 无 transport op |
| Render modes / Draw calls / Fly Speed | 无对应读写 op |
| PiP / Game View | 无第二视口/运行时帧通道 |
| Add Component / Tag | 无组件目录/标签后端 |
| Asset DnD 落点 | 无资产导入/场景落点服务 |
| Hierarchy → 原生选中 | `SupportsSceneSelectionMapping=false` |

> 审计把这些计为“已门控的未实现能力”，不按“缺陷”重复计数；它们仍是与主流引擎的主要差距。

---

## 6. 结论

1. **规模结论**：Nova 当前是 **5 个 dock 面板、4 个 Inspector 组件卡、14 个可编辑属性、9 个引擎组件类中暴露 4 类**的聚焦型编辑器。
2. **横向结论**：相对 Unity/UE/Godot 的通用编辑器，Nova 的面板覆盖约 **17–25%**，常用组件覆盖约 **4–13%**，加权成熟度约 **1.83/5（37%）**；按功能广度仍约为主流编辑器的 **1/5**。
3. **纵向结论**：按“2D sprite 场景 + 层级 + Inspector + 控制台 + 只读资产浏览”的目标切片，核心闭环约 **75–85%**，已能支撑当前演示与属性编辑，但还不具备通用引擎编辑器的搭建、试玩、资产导入、预制体、调试与构建能力。
4. **最大短板**：Play/运行时、组件增删、gizmo、Prefab、资产导入/预览、3D/材质/物理/动画/音频。
5. **建议路线**：
   - **先补管理侧闭环（不需解冻 ABI）**：组件目录与 Add/Remove（managed schema）、Prefab 数据模型、Project Settings、资产预览/依赖、Console 堆栈、Profiler 只读面板。
   - **再解冻必要 ABI（需单独授权）**：gizmo 写回、transport、render modes、Draw calls、第二视口。
   - **内容侧**：3D 示例场景、Mesh/Material 资产、Collider/RigidBody 示例，才能让新增组件卡有真实后端。
   - **不建议**在 ABI 冻结期用“看起来可用但无后端”的按钮填充面板数量；当前门控策略应保持。

**审计结论：Nova 是一个高质量的“核心编辑闭环”实现，但按主流引擎编辑器的功能广度衡量，仍处于早期聚焦版本（约 1/5 的通用编辑器成熟度）。**

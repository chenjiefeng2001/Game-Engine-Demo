# Nova Scene / Viewport 实现分析与引擎对比

- 日期：2026-11-25
- 代码基线：HEAD `bb76cea` + 当前未提交工作树
- 范围：`src/Nova.Editor.*`、`src/Nova.UI.Core/Viewport`、`bridge/`、`engine/` 中与 Scene/Viewport 有关的实现
- ABI：EngineHost v1.27 / 86 ops；native scene format v2；managed scene format 1
  （本文的实现细节基线为 v1.26；v1.27 增量见 `docs/UI-EC-ABI-v1.27-Inventory.md`）

> 本报告区分“当前代码已经做到的能力”和“仍开放/仅设计的能力”。不会把 capability 开关、占位 UI 或旧文档中的目标态当成已实现事实。

## 1. 执行摘要

Nova 当前不是传统意义上“编辑器与引擎同进程、共享一份场景对象”的实现，而是一个**双轨制 Scene/Viewport 架构**：

1. **托管 authoring 轨**：`EditorWorkspace` + `SceneDocument` + `SelectionService` + command/history 负责 Hierarchy、Inspector、组件、Prefab、资产编辑和 undo/redo。
2. **原生呈现轨**：`EngineHost` 从 `assets/gp01/Main.scene` 打开 native scene，独立拥有相机、渲染、拾取、网格、overlay、runtime world 和 presentation FBO。
3. 两轨通过稳定的 C ABI（`EditorBridge`）和 `IViewportFrameSource`  seam 连接；UI 拿到的是 native 渲染后的 RGBA 帧，而不是 native 场景对象的直接引用。

因此：

- **帧、相机、拾取、网格、overlay、render mode、draw call、fly speed** 有真实 native 后端；
- **托管 SceneDocument 与 native scene 没有 id 映射**，当前不是 WYSIWYG；
- native pick 只更新 native 选中轮廓，不会选中 Hierarchy 中的托管节点；
- Hierarchy/Inspector 的编辑不会自动出现在 native gp01 画面中；
- Move/Rotate/Scale、World/Local、Snap 的 toolbar 状态没有可用 gizmo 后端，按钮保持禁用；
- Game View、PiP、第二 runtime surface 尚未实现；
- transport 的 Pause/Step 是 managed frame gating，不是 native runtime pause；更关键的是 **native Play 只 tick runtime scene，presentation 始终渲染 edit scene**；
- 当前 managed→native 相机接线缺少鼠标按钮/修饰键，实际只有滚轮缩放生效，orbit/pan/fly 链路未闭合；
- op80 draw-call 只统计 `DrawIndexed*`/primitive batch，未覆盖 sprite/background/DebugDraw 等 pass，且面板 XAML 尚未绑定真实数字。

这套架构的优点是边界清晰、ABI 可测试、UI 可离线运行、native 线程与 GL context 不变量明确；代价是跨进程同步成本高、场景权威分裂、交互式 viewport 工具（gizmo/框选/WYSIWYG）需要额外的 projection 层。

## 2. 与 Unity / Unreal / Godot 的总体结论

| 维度 | Nova 当前实现 | Unity | Unreal Engine | Godot 4 |
|---|---|---|---|---|
| 场景对象权威 | **双轨**：managed `SceneDocument` + native `EditorSession` scene | 单一 GameObject/Component 世界 | 单一 UObject/Actor/World 世界 | 单一 Node/SceneTree 世界 |
| 编辑器与引擎 | **跨进程 C ABI**，native 独立 runtime 线程 | 同进程 Editor + Player | 同进程 Editor + Runtime/PIE | 同进程 Editor + SceneTree |
| Viewport 输出 | FBO → CPU RGBA readback → Avalonia bitmap | Editor GPU viewport | `FViewport`/RHI 直接呈现 | editor `SubViewport` |
| Scene View / Game View | 只有 Scene 呈现面；Game View 未实现；Play 时仍渲染 edit scene | Scene view + Game view/Simulator | Level viewport + Game View + PIE/SIE | editor viewport + 独立运行场景 |
| 选择 | managed 单选 + native GPU pick 轮廓，二者未映射 | Hierarchy/Scene view 统一选择、多选、piercing | Outliner/Viewport 统一 Actor 选择 | Scene dock/Viewport 统一 Node 选择 |
| Gizmo | 仅有屏幕空间选择指示器；transform gizmo 写入未实现 | `Handles`/`Gizmos` API，W/E/R | InteractiveTools/GizmoManager + transaction | `EditorNode3DGizmo`/plugin，W/E/R |
| Undo | managed command history + native scene history 分离 | Editor Undo API | `FTransaction`/`UTransBuffer` | `EditorUndoRedoManager` |
| Prefab | managed `.prefab`，无 nested；native P8 分离 | Prefab Asset + instance override + nested/variant | Blueprint/Actor instance + component override | PackedScene/instance + inherited scene |
| Render modes | 真正实现 Lit/Unlit/Wireframe + 少量 debug channel | Draw Modes + 大量 GI/Deferred/Overdraw debug | Viewport Modes + Show Flags + GBuffer | Debug Draw（Unshaded/Wireframe/Overdraw 等） |
| 多 Viewport | shell 单 Scene panel；native surface 机制较底层 | 多 Scene/Game view、多 Camera display | 四宫格/tear-off/immersive/PiP | 最多 4 个 editor 3D viewport、SubViewportTexture |
| 性能工具 | FPS/frame time/draw calls | Game View Stats、Frame Debugger、Profiler | `stat` 命令、GPU/CPU profiler、scalability | Performance monitor、Debugger、RenderingServer |
| 扩展性 | capability registry + ABI seam，但编辑器插件面较窄 | Editor scripting/custom editor/package | Editor module/Slate/ToolsMenu/plugin | `EditorPlugin`、`EditorNode3DGizmoPlugin` |

**判断**：Nova 的“呈现基础设施”已经达到可验证的编辑器原型水平，但“交互式 authoring viewport”仍处在 projection/gizmo 之前。与 Unity/Unreal/Godot 相比，最大差距不是画不出来，而是**场景对象没有统一到可交互的编辑器世界中**。

## 3. 架构与接线图

### 3.1 总体分层

```mermaid
flowchart LR
    subgraph UI["Avalonia Editor UI"]
        HW[HierarchyPanelView]
        IN[InspectorPanelView]
        SV[ScenePanelView]
        VM[SceneViewportViewModel]
        IMG[SceneFramePresenter / Image]
    end

    subgraph Managed["Managed authoring authority"]
        WS[EditorWorkspace]
        DOC[SceneDocument / SceneNode]
        SEL[SelectionService]
        HIST[CommandHistory]
        CAP[EditorCapabilityRegistry]
        PREF[PrefabCatalog]
    end

    subgraph Seam["Viewport seam"]
        IFS[IViewportFrameSource]
        NVFS[NativeViewportFrameSource]
    end

    subgraph Native["Native EngineHost process"]
        NVS[NativeViewportSession]
        API[EditorBridgeApi P/Invoke]
        EH[EngineHost runtime thread]
        APP[Application / EditorCamera]
        GL[OpenGLContext / FBO / render passes]
        SESSION[EditorSession native scene]
    end

    HW --> WS
    IN --> WS
    WS --> DOC
    WS --> SEL
    WS --> HIST
    WS --> PREF
    CAP --> WS

    SV --> VM
    SV --> IMG
    VM --> IFS
    IFS --> NVFS --> NVS --> API --> EH
    EH --> APP --> GL
    EH --> SESSION
    GL -->|RGBA packet| NVS -->|ViewportFrame| IMG
```

### 3.2 两条权威链

```mermaid
flowchart LR
    M["Managed authoring chain"] --> M1["Hierarchy / Inspector"]
    M1 --> M2["EditorWorkspace commands"]
    M2 --> M3["SceneDocument + CommandHistory"]
    M3 --> M4["EditorSceneSerializer format 1"]
    M4 -. "当前无 id 映射 / 无写回" .-> N

    N["Native presentation chain"] --> N1["assets/gp01/Main.scene"]
    N1 --> N2["EditorSession native edit scene v2"]
    N2 --> N3["Application production renderer"]
    N3 --> N4["Presentation FBO"]
    N4 --> N5["EngineHost_Fetch RGBA packet"]
    N5 --> N6["Avalonia Image"]

    N2 -->|"Play clones"| RT["EditorSession runtime scene"]
    RT -->|"scripts / physics tick"| RTL["RuntimeTick"]
    RTL -. "当前不进入 presentation" .-> N3
```

### 3.3 一帧的生命周期

```mermaid
sequenceDiagram
    autonumber
    participant P as ScenePanelView
    participant S as NativeViewportFrameSource
    participant N as NativeViewportSession
    participant H as EngineHost runtime thread
    participant ES as EditorSession
    participant A as Application
    participant F as Presentation FBO / GL

    P->>P: RequestAnimationFrame / dispatcher tick
    P->>S: TryPump(delta)
    S->>N: Pump(delta)
    N->>H: EngineHost_PumpOneFrame
    H->>H: make GL context current
    H->>H: apply view mode / fly speed / camera / viewport
    H->>H: DrainPendingEdits
    H->>A: PumpOneFrame(effectiveDt) — update only
    H->>ES: RuntimeTick(effectiveDt) if playing
    H->>H: SyncMeshRuntime + 64x64 probe readback
    H->>H: enable pick/hover + CPU broadphase
    H->>F: Clear then Bind presentation FBO
    H->>A: gradient / procedural grid background
    H->>A: 2D color pass + optional 2D Object-ID
    H->>A: 3D camera / mesh / DebugDraw / 3D Object-ID
    H->>A: selection / hover highlight
    H->>A: screen-space selection gizmo
    H->>F: service point/region pick readback
    H->>H: publish draw-call delta / unbind / un-current / frame_id++
    N-->>P: Pump success
    P->>S: TryFetchFrame
    S->>N: TryFetchFrame
    N->>H: EngineHost_Fetch(op 28)
    H-->>N: width/height/frame_id + RGBA bytes
    N-->>P: ViewportFrame
    P->>P: codec copy + bitmap row flip + Present
```

### 3.4 一次拾取请求

```mermaid
sequenceDiagram
    autonumber
    participant U as User
    participant V as ScenePanelView
    participant S as NativeViewportFrameSource
    participant H as EngineHost
    participant Q as PendingEdit queue
    participant A as Application / ID passes
    participant F as Presentation FBO

    U->>V: left click in canvas
    V->>S: RequestPick(physical x, y)
    S->>H: Dispatch(op 29 PICK, float[2])
    H->>H: lifecycle + shared capacity=1 check
    H->>Q: enqueue edit, reserve outstanding id
    H-->>S: EDIT_ACCEPTED + operation_id
    V->>S: TryPump(next frame)
    S->>H: PumpOneFrame
    H->>Q: DrainPendingEdits
    Q->>H: register PickFrameRequest
    H->>A: enable ID pass + CPU candidate
    A->>F: clear IDs to -1
    A->>F: optional 2D ID pass
    A->>F: optional solid 3D ID pass
    H->>F: point pixel readback
    H->>H: publish typed result, keep outstanding
    V->>S: TryFetchPick
    S->>H: Fetch(op 29)
    H-->>S: 32-byte PickResultPacket
    H->>H: consume shared capacity
    S-->>V: Hit/Miss + native sceneEntityId
    V->>S: SetSelection([sceneEntityId])
    Note over V,S: 当前只更新 native 轮廓；不映射到托管 SceneDocument
```

## 4. Nova 当前实现细节

### 4.1 启动、场景与命令权威

启动链为 `Program.Main` → `App.OnFrameworkInitializationCompleted`：

1. `EditorWorkspace.CreateSample(...)` 创建内存项目、managed scene、selection、history、布局与离线 viewport host（`src/Nova.Editor.App/App.axaml.cs:14-27`、`src/Nova.Editor.Services/EditorWorkspace.cs:262-295`）。
2. 附加 `assets/prefabs`。
3. 尝试创建 `NativeViewportFrameSource`，固定打开 `assets/gp01/manifest.json` 与 `assets/gp01/Main.scene`；失败则保留离线占位（`App.axaml.cs:68-96`）。
4. 创建 `MainWindow` 与 `EditorShellViewModel`。

托管 authoring 链：

- `SceneDocument` 维护稳定 `UiId → SceneNode` 索引与树结构（`src/Nova.Editor.Services/Model/SceneDocument.cs:9-109`）。
- `EditorWorkspace.Transition` 先构造候选文档，成功后才替换会话；新 `ContextId` 防止旧 history command 作用到新场景（`EditorWorkspace.cs:1357-1407`）。
- `CommandHistory` 做 context 校验、线性 Undo/Redo，最大深度 100（`src/Nova.UI.Core/Commands/CommandHistory.cs:18-108`）。
- `CommandRouter` 是菜单、工具栏、快捷键与自动化的统一入口（`CommandRouter.cs:29-53`）。
- Inspector 行提交走 `PropertyRowViewModel.Commit → EditorWorkspace.TryEditProperty → EditPropertyCommand`（`PropertyRowViewModel.cs:102-205`、`EditorWorkspace.cs:837-880`）。
- Hierarchy 通过 `HierarchyStatePublisher` 发布稳定 ID，面板增量 upsert/remove（`HierarchyStatePublisher.cs:20-79`、`HierarchyPanelViewModel.cs:551-580`）。

native presentation 链：

- `IViewportFrameSource` 是框架无关 seam（`src/Nova.Editor.Services/Viewport/IViewportFrameSource.cs:12-115`）。
- `NativeViewportFrameSource` 将帧、尺寸、相机、pick、render mode、transport 转发给 `NativeViewportSession`（`NativeViewportFrameSource.cs:53-188`）。
- `EditorBridgeApi` 固定 v1.26 / 83 ops（`src/Nova.Editor.Native/EditorBridgeApi.cs:12-35`）。

**关键事实**：managed sample scene 与 native `gp01/Main.scene` 不是同一份数据。切换 managed `scene.main/scene.arena` 不会切换 native scene；两套场景没有 id 映射。

### 4.2 帧调度、尺寸与位图呈现

#### 调度

- 面板可见且 source 可用时，`ScenePanelView` 通过 `TopLevel.RequestAnimationFrame` 递归调度，不是固定 33 ms 定时器（`src/Nova.Editor.Views/Docking/ScenePanelView.axaml.cs:127-167`）。
- `SceneViewportSchedule.Evaluate`：
  - hidden/detached/disposed → `Idle`；
  - 首 tick、`LastFrameId` 变化或 HUD revision 变化 → `PumpAndPresent`；
  - 否则 → `PresentOnly`，不 pump，但仍 fetch、轮询 pick、刷新指标并排下一 RAF。  
  （`src/Nova.UI.Core/Viewport/SceneViewportSchedule.cs:61-87`、`ScenePanelView.axaml.cs:169-225`）
- 首帧 delta 为 `1/60`，之后为两个 RAF timestamp 的实际差值；native 再夹到 `[0, 0.1]` 秒（`ScenePanelView.axaml.cs:180-184`、`NativeViewportFrameSource.cs:53-54`）。
- 隐藏 Scene panel 会停止唯一的 pump owner；native RuntimeLoop 是命令驱动，不自主 tick，因此运行时切走该面板也会暂停 runtime 推进。
- Paused 且没有 Step 时，`NativeViewportSession.Pump` 会在分发相机输入前直接返回；暂停期间相机输入不生效（`NativeViewportSession.cs:233-247`）。

#### 尺寸

- Canvas DIP × `RenderScaling` 经 `ceil` 转物理像素，最大 `1920×1080`，小于 8 px 视为折叠（`src/Nova.UI.Core/Viewport/ViewportSizing.cs:27-45`）。
- 仅在尺寸变化时调用 `TryResize`（`ScenePanelView.axaml.cs:233-262`）。

#### 位图链路

```text
EngineHost_Fetch(op 28)
  → NativeViewportSession._frameBuffer（复用 byte[]）
  → ViewportFrameCodec.TryDecode（校验 16B header，复制出新 byte[] Rgba）
  → SceneFramePresenter.Present（拒绝旧 FrameId；复用 WriteableBitmap）
  → Lock() + 逐行 Marshal.Copy（GL bottom-up → Avalonia top-down）
  → InvalidateVisual()
```

依据：`NativeViewportSession.cs:456-478`、`src/Nova.UI.Core/Viewport/ViewportFrame.cs:31-80`、`src/Nova.UI.Avalonia/Viewport/SceneFramePresenter.cs:48-94`。

位图 DPI 为 `96 × renderScaling`，XAML 用 `Stretch="None"` 保持 1:1 物理像素（`SceneFramePresenter.cs:59-75`、`ScenePanelView.axaml:73-84`）。

**性能含义**：一帧 1920×1080 RGBA8 约 8.3 MB；60 fps 时仅原始像素吞吐就约 498 MB/s，尚未计 P/Invoke、解码复制、bitmap lock、行翻转与 Avalonia 合成。当前是 CPU readback 架构，不像 Unity/Unreal/Godot 那样在 editor GPU surface 上直接呈现。

### 4.3 输入、相机、拾取与选择

#### 按键路由

| 按键 | managed tool | native camera key |
|---|---|---|
| Q | Select | `q` |
| W | Move（无 gizmo 能力时收敛 Select） | `w` |
| E | Rotate（无 gizmo 能力时收敛 Select） | `e` |
| R | Scale（无 gizmo 能力时收敛 Select） | 不发送 |
| A/S/D | 不变 | `a/s/d` |
| 方向键 | 不变 | `CameraArrow(0..3)` |
| Space | 本地 World/Local 切换 | 无原生 space op |
| Esc | 清 delta | `ReleaseCameraInput()` |

依据：`ScenePanelView.axaml.cs:371-418`、`SceneViewportViewModel.cs:465-477`。native 语义中 W/S 前后、A/D 横移、Q/E 降升（`engine/src/Editor/EditorCamera.cpp:131-151`）。

#### 指针

- 右键、中键、Alt+左键进入本地 `_orbiting`，发送 `CameraPointerDelta`（`ScenePanelView.axaml.cs:288-330`）。
- 滚轮发送 `CameraWheel`（`:356-360`）。
- 左键按下武装 pick，移动超过 4 DIP 取消；释放时把 DIP × `RenderScaling` 后请求 pick（`:307-350`）。

#### 已确认的相机桥接缺口

`IViewportFrameSource` 没有暴露 `CameraButton` / `CameraModifiers`。`NativeViewportSession` 内部有这两个方法，但 adapter 与 ScenePanel 从不调用。因此 39-float payload 中：

```text
rightDown / middleDown / leftDown / altHeld / shiftHeld == false
```

（`IViewportFrameSource.cs:63-74`、`NativeViewportSession.cs:278-299,413-454`）

native `EditorCamera::ProcessInput` 只有这些状态为真时才处理拖拽与飞行键（`EditorCamera.cpp:116-162`）。结论：

- **orbit / pan / fly 实际不工作**；
- WASDQE / 方向键飞行也不工作；
- 滚轮缩放仍有效，因为不依赖按键状态。

这是当前 viewport 最严重的功能性接线缺口之一。

#### 选择权威

- `SelectionService` 只有一个 `UiId? SelectedId`（`src/Nova.Editor.Services/Selection/SelectionService.cs:17-33`）。
- Hierarchy 面板自己有多选 `HashSet`，但写入 workspace 的始终只有 `_primary`（`HierarchyPanelViewModel.cs:214-270,724-738`）。
- Inspector 只投影 workspace 的单一主选择（`EditorShellViewModel.cs:578-638`）。

#### Pick 流程

1. 点击释放 → `RequestPick(physicalX, physicalY)`。
2. 最多轮询 30 个 RAF。
3. Hit → `SetSelection([nativeSceneEntityId])`；Miss → 空数组。
4. **只更新 native 轮廓，不调用 managed `SelectionService.Select`**。

依据：`ScenePanelView.axaml.cs:197-214,342-350`、`NativeViewportSession.cs:360-410`。

因此：

- `SupportsSceneSelectionMapping=false`；
- Hierarchy/Inspector 选择不会推送 native 高亮；
- native pick 不会改变 Hierarchy/Inspector；
- region pick native 可回包，但 managed 没有框选手势或映射消费；
- native selection payload 可接受 16 个 id，但当前只发送 0/1 个。

### 4.4 工具栏、能力与 telemetry

| 状态 | 当前接线 |
|---|---|
| Tool | 本地 VM；`SupportsGizmoState=false`，Move/Rotate/Scale 禁用，`SetTool` 收敛 Select |
| Space | 本地状态；按钮禁用，Space 快捷键仍可改本地值 |
| Snap | 本地状态/step；无 native snap op |
| Render Mode | Shaded/Wireframe/Unlit → op 78，下一帧生效 |
| Grid | op 76；固定 `cellSize=1, opacity=0.5`，UI 只有开关 |
| Overlays | op 77；bit0 origin、bit1 bounds、bit2 collider |
| Fly Speed | op 81/82；ABI `[0.05,100]`，UI 滑块 `[0.1,10]` |
| FOV/Ortho | 读完整相机快照后局部修改；FOV `[20,120]` |
| Axis View | X/Z yaw 0/90，Y pitch -89.9，切正交 |
| Draw Calls | 每 RAF 非破坏读取 op 80，写入 VM `DrawCallsText` |

依据：`SceneViewportViewModel.cs:17-35,108-337,358-408,479-509`、`SceneViewportRenderMode.cs:9-32`、`NativeViewportSession.cs:480-654`、`ScenePanelView.axaml:107-347`。

能力注册表通过 provider 每次实时读取 frame source（`EditorCapabilityRegistry`，`EditorCapability.cs:124-158`）。EngineHost 支持 frames/resize/camera/pick/region/grid/overlays/render modes/draw calls/fly speed/transport；不支持 HudDirty、GizmoState、PiP、SceneSelectionMapping（`SceneViewportCapabilities.cs:90-115`）。

**已确认 UI 缺口**：VM 更新了真实 `DrawCallsText`，但 `ScenePanelView.axaml:349-360` 的 `ViewportDrawCallText` 绑定的是静态本地化文本 `"DrawCalls -"`，没有绑定 `DrawCallsText`。所以真实数字当前不会显示在面板上。

### 4.5 Transport 与 runtime edit lock

状态机：`Stopped / Starting / Playing / Pausing / Paused / Stopping`（`SceneViewportCapabilities.cs:3-12`）。

| 操作 | 行为 |
|---|---|
| Play | Stopped → Starting → Playing；失败回 Stopped；Paused → Resume |
| Pause | Playing → Pausing → Paused |
| Step | 仅 Paused；VM 固定 `1/60`，立即 pump 一帧并保持 Paused |
| Stop | 非 Stopped → Stopping → Stopped |

依据：`NativeViewportSession.cs:62-148`、`SceneViewportViewModel.cs:57-106`。

`EditorWorkspace.IsRuntimeActive => RuntimeState != Stopped`，所有非 Stopped 状态锁编辑（`EditorWorkspace.cs:203-215`）。已覆盖：

- `TryEditProperty`；
- `TryAddComponent/TryRemoveComponent`；
- Prefab create/instantiate/apply/revert/unpack；
- Move/Delete/Duplicate/Rename/AddEntity/AssignSpriteAsset；
- Inspector 整个编辑滚动区与 READ-ONLY banner。

**绕过路径**：Router 注册的 Undo/Redo、Add/Delete/Duplicate 的 `CanExecute` 不检查 `CanEditScene`。尤其 Delete 命令直接调用私有 `DeleteSelected()` → `DeleteNodeCommand`，绕过公共 `DeleteNode` guard（`EditorWorkspace.cs:1410-1446,1659-1671`）。因此 runtime 中 Undo/Redo 和工具栏 Delete 仍可能改 managed document。

### 4.6 Persistence

- **布局**：`%LOCALAPPDATA%\NovaEditor\layout.json`，可用 `--layout-file` 覆盖；异步读取、临时文件 + Move 原子替换（`App.axaml.cs:36-47`、`LayoutPersistenceService.cs:65-173`）。
- **managed scene**：`EditorSceneSerializer` 支持 format 1 完整 roundtrip，但当前 workspace/App **没有调用它保存/加载正在编辑的场景**（`EditorSceneSerializer.cs:22-68`）。
- **Prefab**：`assets/prefabs/*.prefab`，format 1，复用节点 DTO，临时文件原子保存；实例保存 source id/local id/revision/overrides（`PrefabCatalog.cs:75-217,270-307,432-436`）。
- **Asset 索引**：`.nova/assets.index.json` 持久化 GUID/path（`AssetCatalog.cs:434-463`）。
- **未持久化**：selection、viewport tool/space/snap/grid/overlay/render mode/fly speed、managed camera pose。
- native scene 固定为 `gp01/Main.scene`，没有把 managed 编辑写回 native project 的路径。

### 4.7 其他明确缺陷/限制

1. 无 WYSIWYG：managed Transform/Component/Prefab/Asset 编辑不会同步 native 画面。
2. 相机按钮/修饰键没有跨 seam，orbit/pan/fly 失效，只有滚轮有效。
3. runtime edit lock 有 Router Delete/Undo/Redo 旁路。
4. DrawCall 数字没有绑定到 XAML。
5. hover 坐标仍直接传 DIP，而 click pick 坐标乘了 scaling，DPI 下可能不一致（`ScenePanelView.axaml.cs:326-330,342-348`）。
6. `TryResize` 返回 false 时 `_lastResize` 仍更新；若该帧未发布，调度器可能停在 `PresentOnly`（`:248-261`）。
7. `ViewportFrameSource` 是普通 setter，动态 attach/detach 不主动刷新已绑定 capability 属性；当前 App 靠在创建 VM 前 attach 规避。
8. Hierarchy Eye/Lock 只写 `UiState`，不阻止选择、编辑或 native 呈现（`HierarchyPanelViewModel.cs:198-210,413-433`）。

### 4.8 Native EngineHost / 渲染内部

#### 线程与命令模型

- `EditorBridge_GetVersion()` 是 legacy facade 的 v1.1；生产 viewport 使用 `EngineHost_GetApiVersion()`，当前为 v1.26 / 83 ops（`bridge/src/capi.cpp:211-216,1166-1168`、`bridge/include/editor_bridge/capi.h:554-558,754-771`）。
- `RuntimeResult` 仍为 packed 76B；ops 78..82 是 4B value op，没有新结构（`capi.h:912-929`）。
- `EngineHost` 在 creation thread 创建 persistent hidden GL context，然后启动唯一 `std::jthread(RuntimeLoop)`（`bridge/src/EngineHost.cpp:921-1002`）。
- `Dispatch`、`Fetch`、`PumpOneFrame` **共用同一个 FIFO `m_Commands`**；没有独立 fetch queue。外部线程通过 `std::promise/future` 同步等待（`EngineHost.cpp:347-405`）。
- GL/pending op 只在下一帧 current-context 窗口的 `DrainPendingEdits()` 执行；`SET_VIEWPORT_SIZE`/`SET_CAMERA_INPUT` 只登记 last-state（`:3130-3202,3551-3609`）。
- 每个 GL command 自己 make/un-current；帧结束必须 `graphicsCurrent == 0`（`:584-591,1691-1697`）。

#### 一帧精确顺序

主入口 `EngineHost::PumpOneFrame`（`bridge/src/EngineHost.cpp:1369-1715`）：

1. 校验 dt，`effectiveDt = min(requestedDt, 0.1)`，make context current。
2. `ApplyPendingPresentationState()`（view mode/fly speed）→ `ApplyPendingEditorCameraState()` → `ApplyPendingViewportSize()` → `DrainPendingEdits()`。
3. `Application::PumpOneFrame(effectiveDt)`。headless Application **只做 `InternalUpdate`，不渲染**（`engine/src/Core/Application.cpp:154-160,490-544`）。
4. playing 时 `EditorSession::RuntimeTick(effectiveDt)`。
5. `SyncMeshRuntime()`；独立 64×64 probe FBO clear，并读 `(32,32)` 单像素验证 clear color。
6. 有 pick/hover 才启用 Object-ID pass；CPU broadphase 判断是否启用 3D ID pass。
7. presentation FBO：`Clear → Bind → Viewport`，记录 draw-call baseline，断言 draw FBO 正确。
8. `RenderProductionViewportBackground()`：gradient + 程序化无限 XZ grid/axes。
9. `RenderProductionFrame()`：2D sprite color pass + 可选 2D Object-ID pass；2D camera 按 sprite 世界包围盒自动拟合。
10. `RenderProduction3DFrame()`：更新 production camera、`ProcessInput(0.016)`、mesh Direct/RenderGraph、DebugDraw overlays、可选 solid 3D Object-ID。
11. selection scene id → object id；hover `ReadPickPixel`；Object-ID highlight；screen-space gizmo。
12. 记录本帧 draw-call delta；unbind；关闭 pick pass；`ServicePickRequestForFrame()`；un-current；`++frame_id`；写 `RuntimeResult`。

编辑态 pump 返回 code 0，但 `RuntimeResult.status = SKIPPED_NOT_PLAYING`；playing 时才为 SUCCESS（`EngineHost.cpp:1699-1709`）。

**重要限制：production frame 始终渲染 `m_Session->GetEditScene()`，即使 playing；runtime scene 只被脚本/物理 tick，不进入 presentation。** 因此当前 Play 不是 runtime WYSIWYG，也没有 Game View（`EngineHost.cpp:1603-1616`、`bridge/src/EditorSession.h:317-322`）。

#### FBO、packet 与 CPU readback

- 默认 presentation FBO 800×600，最大 1920×1080（`capi.h:571-576`）。
- attachment 0：RGBA8 color；attachment 1：R32I Object-ID；DEPTH24_STENCIL8 renderbuffer（`engine/src/OpenGL/OpenGLFramebuffer.cpp:114-159`）。
- frame packet：16B header（width/height/frame_id）+ RGBA8；GL 行序左下起。默认 1,920,016B，最大容量 8,294,416B（`capi.h:655-668,774-789`）。
- frame Fetch 预要求最大容量；无新帧返回 0/`NO_NEW_FRAME`，不写任何字节（`EngineHost.cpp:2441-2452,3362-3431,3484-3507`）。
- 每个新帧 `glReadPixels` 都是同步全屏读回：默认约 1.92MB/帧，最大约 8.29MB/帧；60Hz 时仅 GL→CPU 约 115～498MB/s，并造成 pipeline stall（`:3411-3421`）。
- UI 线程通过 `Submit()` future 等 runtime thread 完成 readback。
- managed 侧复用 `_frameBuffer`，但 `ViewportFrameCodec` 每帧再复制一份 `rgba[]`，presenter 又逐行翻转到 bitmap。
- 固定一像素 probe readback；hover 一点 readback；region pick 读取裁剪矩形全部 int32 ID。4096 限制只限制返回 ID 数，不限制 readback 像素量。

#### Pick / Region Pick

- point pick 与 region pick **共享 capacity=1**；outstanding 覆盖 queued/dispatched/produced-not-fetched；第二请求返回 `PICK_BUSY`（`EngineHost.h:556-597`、`EngineHost.cpp:3611-3687`）。
- hover 使用同一 ID pass，但不创建 request、不占 capacity。
- point Dispatch：`op29, floatArg=[x,y]`，top-left canonical framebuffer pixels，不是 NDC。
- point 结果 32B：entity id、scene index、frame id、request id；无法解析写 `0xFFFFFFFF`。Fetch 成功返回 0，不是 32（`capi.h:806-909`、`EngineHost.cpp:4534-4626,3272-3281`）。
- NoHit / OutsideViewport / InvalidCoordinate / NotReady 明确区分，越界不 clamp。
- region Dispatch：`op29,arg0=1,floatArg=[x0,y0,x1,y1]`；返回稳定 `SceneEntityId`，排序去重，不含 scene index。
- region header 64B + 每 entity 8B，理论最大 32,832B。header-only fetch 不消费；完整 fetch 才释放 capacity（`EngineHost.cpp:3284-3360,4655-4731`）。
- 同帧 resize：point → `NOT_READY`，region → `STALE`，不做 readback。
- 实现问题：region `request_sequence` 不是 point 回显的 Dispatch `operation_id`；overflow 时实体被清空且 `total_count` 也写 0，只能从 `status=OVERFLOW` 识别（`:4707-4729`）。
- Nova shell 只有 point pick 调用链，op75 只有常量，没有 region request/fetch。

#### Resize / generation / retirement / 多 surface

- `SET_VIEWPORT_SIZE`：有限正数、≤1920×1080、`lround`、capacity=1、last-wins、下一帧 render 前应用；同尺寸不重建、不推进 generation（`EngineHost.cpp:3862-3921,4206-4225`）。
- 应用时构造并验证 candidate FBO，成功后原子 swap；失败保留旧 surface，本帧不发布，最多重试 8 次（`:4227-4330`）。
- 成功 commit 插 `glFenceSync`，旧 FBO 进入 retirement queue，推进 surface generation，并使 pending pick/hover stale；RenderGraph ticket 未完成时额外引用（`:4136-4204`）。
- 后续每帧非阻塞 poll fence/ticket，引用全为 0 才删除；shutdown 最长等 1s，再 `Abandon()` GL names（`:4056-4134`）。
- **当前 native 只有一个 probe FBO + 一个 active presentation FBO**（`EngineHost.h:474-479`）。`AcquireActiveSurfaceLease()` 只是裸指针 + 原子计数，不是多视口 API（`EngineHost.cpp:4040-4054`）。
- 所有请求 `viewport_id=1`，没有第二 camera/scene/frame stream。
- `ViewportRuntimeCoordinator::AdvanceSceneGeneration()` 有 API，但 EngineHost 从未调用；Open/Close project 不推进 scene generation，region 的 scene-stale 检查实际惰性（`bridge/src/ViewportRuntimeContract.h:119-122`、`EngineHost.cpp:1156-1211,1718-1771`）。

#### 相机、grid、overlay、screen gizmo

- `EditorCameraState` 有 projection/position/focus/yaw/pitch/distance/FOV/ortho/near/far；`ApplyPendingEditorCameraState()` **忽略传入 position**，由 focus+yaw+pitch+distance 重算 eye（`EngineHost.cpp:2069-2139`）。
- op31 是 39-float payload：mouse/buttons/keys/dt、hover、selection count、最多 16 个 selection scene id（`:3784-3860`）。
- native 相机：wheel 缩放；中键/Alt+左键 pan；右键 rotate + WASD/方向键/E/Q fly；Alt+左键 orbit；Shift ×3；默认 fly speed 5（`engine/src/Editor/EditorCamera.cpp:59-163`）。
- production camera 固定 `ProcessInput(0.016)` / `OnUpdate(0.016)`，不使用请求 dt 或 payload deltaTime（`Application.cpp:1255-1265`）。
- CPU mesh broadphase 在 camera `ProcessInput/OnUpdate` **之前**执行，使用旧相机；快速移动相机同帧可能错误关闭 3D ID pass（`EngineHost.cpp:1519-1533`、`Application.cpp:1255-1261`）。
- op76 grid：`visible, baseCellSize, opacity`；cell 0.01..1000，opacity 0..1。程序化 grid 使用 inverse VP + ray/XZ plane + `fwidth`（`assets/shaders/viewport_grid.frag:22-68`）。
- op77 overlay：bit0 origin triad（仅无 selection）、bit1 可见 mesh AABB、bit2 真实 Collider 轮廓；bounds/collider depth-tested，origin X-ray（`Application.cpp:1060-1230`）。
- selection/hover 高亮采样 attachment 1，最多 16 个 ID（`Application.cpp:1406-1526`、`assets/shaders/object_id_highlight.frag:1-71`）。
- screen gizmo 以最近成功 point pick 为 anchor，仅有视觉与 hover 变色，**没有 drag、没有 transform writeback**（`Application.cpp:1528-1645`、`EngineHost.cpp:4616-4620`）。

#### ABI v1.26 ops 78..82

| Op | 行为 |
|---|---|
| 78 `SET_VIEW_MODE` | 校验 production 支持值，记录 requested，下一帧应用 |
| 79 `GET_VIEW_MODE` | Fetch 4B int32；未设置时返回 Application 默认 |
| 80 `GET_DRAW_CALLS` | Fetch 4B uint32；上一帧 baseline delta，非破坏性 |
| 81 `SET_FLY_SPEED` | 有限且 `[0.05,100]`，下一帧写 camera |
| 82 `GET_FLY_SPEED` | Fetch 4B float；未设置时返回默认 5 |

生产实际支持：`Normal/Unlit/Wireframe/GBuffer_Normal/GBuffer_Depth/GBuffer_Albedo/LightingOnly`。`ShadedWireframe=3` 及其他枚举会被拒绝；ABI 注释“10..39”比实际支持宽（`engine/include/Engine/Core/ViewMode.h:202-222`、`assets/shaders/3d_lit.frag:62-81`）。

Wireframe 只包住 visible mesh pass，随后恢复 Normal，所以 Object-ID pick 始终 solid（`Application.cpp:1333-1338,1367-1369,1378-1400`）。

**Draw-call 统计并不完整**：`OpenGLContext` 只统计 `DrawIndexed*` 与 primitive batch sink；2D sprite batch 的直接 `DrawElements`、背景、高亮、screen gizmo、DebugDraw 的 `DrawArrays` 都不计数（`engine/include/Engine/OpenGL/OpenGLContext.h:33-42`、`OpenGLContext.cpp:95-142`、`engine/src/OpenGL/Resources/OpenGLSpriteBatch.cpp:189-216`）。

#### Transport 的关键事实

- native exports：`EngineHost_Play/Reload/Stop/PumpOneFrame`；没有 native Pause/Step/GetTransportState（`capi.h:1037-1046`、`bridge/src/capi.cpp:1246-1298`）。
- `EditorSession::Play()` 克隆 edit scene 为 runtime scene，启动脚本/2D physics；`Stop()` 销毁 runtime 并恢复 edit binding（`EditorSession.cpp:4921-5105`）。
- managed Pause 是停止 pump；Step 是暂停态允许一次 pump。
- **runtime scene 不进入 presentation**，所以当前 transport 不能证明 gameplay 画面、Stop 恢复 edit frame 或 Game View。
- legacy `EditorSession_SetGizmoMode/Space/Snap` 只存字段，production render 不消费（`capi.h:427-440`、`EditorSession.cpp:5922-5938`）。
- legacy `EditorSession_GetViewportTextureHandle()` 固定返回 0，`ViewportPick()` 固定 -1，仍是 TODO；生产必须走 EngineHost op28/29（`EditorSession.cpp:5752-5757,5914-5919`）。
- `tests/test_bridge/test_pick_transport.cpp:266-269` 仍断言 v1.25，而 ABI 与 `test_editor_capi.cpp` 已 v1.26，存在测试版本漂移。



## 5. 与 Unity 的对比

### 5.1 Unity 的实现模型

Unity 的 Scene view 和 Game view 共用同一个进程内的 GameObject/Component 世界：

- Scene view 使用 editor Scene Camera，支持透视/正交、轴向吸附、Move/Orbit/Zoom、flythrough；
- Game view 直接使用场景中的 Camera，可切换多个 display；
- Play Mode 在同一进程中运行，但进入 Play Mode 后的修改是临时的，退出时恢复；
- Hierarchy、Inspector、Scene view 共享同一 selection；
- Gizmo/handle 是编辑器 API，可直接读取/写回 Transform，并进入 Editor Undo；
- Prefab instance 与 asset 是同一对象模型，override 可逐项 Apply/Revert，也支持 nested prefab 与 variant。

### 5.2 对 Nova 的启示

Nova 目前把上述职责拆成了 managed authoring 和 native presentation 两条链。好处是 native 可以独立演进、UI 可离线测试；但代价是 Unity 中“点选 → 同一对象高亮 → gizmo 拖动 → Undo → 保存”的闭环在 Nova 中被切断。

要接近 Unity 的交互体验，Nova 不一定要改成同进程，但必须补上稳定的 **native scene id ↔ managed node id projection**，并把 gizmo 写回和 undo 绑定到同一事务链。

## 6. 与 Unreal Engine 的对比

### 6.1 Unreal 的实现模型

Unreal 的 Level Editor viewport 是 `FViewport`/Viewport Client 体系的一部分：

- 支持 Perspective、Top/Front/Side 多 viewport、tear-off、immersive；
- Transform gizmo、World/Local、Snap、Show Flags 都直接作用于 Actor/SceneComponent；
- Editor 修改通过 `FTransaction`/`UTransBuffer` 记录，gizmo 状态 target 在 Begin/EndUpdate 内打开/关闭事务；
- PIE 会复制一份 level world，保证 editor world 不被 gameplay 污染；SIE 又允许在 editor world 上模拟并保留部分修改；
- Viewport Modes/Show Flags/scalability/platform preview 都是成熟的一等编辑器能力。

### 6.2 对 Nova 的启示

Nova 的 `CompositeCommand`、`PrefabStateCommand`、runtime edit lock 在概念上已经接近 transaction 思想，但还没有覆盖 native viewport 交互。Unreal 的关键不是“按钮更多”，而是 **viewport、selection、transaction、world 状态是同一套 editor 基础设施**。

Nova 后续应优先统一：

1. 一个 editor selection key（managed id + native id）；
2. 一个 edit transaction boundary（managed history + native scene edit）；
3. 一个 viewport surface 抽象（Scene/Game/PiP/多视图）；
4. 一套 view mode/show flag 注册表，而不是继续堆布尔 capability。

## 7. 与 Godot 的对比

### 7.1 Godot 的实现模型

Godot 把 Viewport 做成引擎节点：

- `SceneTree` 的 root 是 Viewport，编辑器 3D viewport 本身是一个 `SubViewport`；
- `EditorInterface.get_editor_viewport_3d(idx)` 可访问 0..3 个 editor viewport；
- `Node3D` 的本地/全局 transform、SceneTree、`EditorSelection`、`EditorUndoRedoManager` 天然共享；
- 空间编辑器提供 W/E/R、World/Local、Snap、Trackball、Preserve Children Transform；
- 自定义工具通过 `EditorNode3DGizmo` 或 `EditorNode3DGizmoPlugin` 扩展；
- 运行时可以直接 `play_current_scene()`，也可用 SubViewport/ViewportTexture 做 PiP 或 split-screen。

### 7.2 对 Nova 的启示

Godot 的优势是“世界即节点、viewport 即节点”，因此多 viewport、相机、输入和拾取都能复用同一对象图。Nova 当前为了进程隔离牺牲了这一点。

Nova 可以保留进程隔离，但应在 ABI 上引入更接近 Godot Viewport 的 **surface lease** 概念：

- surface id；
- camera/scene binding；
- size/generation；
- frame packet；
- input lease；
- retire/lease token。

现在 native 已有部分 surface/generation/retirement 基础，下一步应把它提升为稳定的多 surface 合同，而不是继续用一个全局 presentation target 表达所有视图。

## 8. 能力成熟度与差距

### 8.1 已真实实现

- 稳定 EngineHost ABI、版本 lockstep、Dispatch/Fetch 分流；
- native runtime 线程、GL current/uncurrent 窗口；
- presentation FBO、frame packet、frame id、surface generation；
- 2D/3D production render path；
- 相机 wheel、相机状态、透视/正交、fly speed；鼠标按钮/修饰键尚未跨 seam；
- GPU Object-ID 单点 pick、region pick 传输；
- grid/overlay/selection outline/screen-space gizmo 视觉；
- Lit/Unlit/Wireframe + 部分 debug channel；
- 非破坏性但覆盖不完整的 draw-call 统计；
- transport 状态机与主要 runtime edit lock（Router 仍有旁路）；
- managed SceneDocument、组件/Prefab/资产/undo；
- capability registry 与 disabled reason。

### 8.2 部分实现或仅基础

- 多 presentation surface：native 有 lease/retirement 机制，但 shell 只使用一个 Scene panel；
- 框选：native op 可回包，但 managed scene mapping 未实现，UI 禁用；
- transport：Play/Stop 有 native export，Pause/Step 是 managed gating，真机 transport 在当前环境被 host 拒绝；
- Prefab：managed 功能较完整，但 nested prefab 未实现，native P8 与 managed prefab 仍未统一；
- render modes：只有 shader 真有数据源的模式被接受，大量引擎枚举被显式拒绝；
- 性能统计：只有 FPS/frame time/draw calls，没有 CPU/GPU profiler、frame debugger、memory。

### 8.3 未实现

- native scene projection / managed↔native id mapping；
- viewport click → Hierarchy/Inspector 选择；
- Hierarchy 选择 → viewport 高亮；
- Move/Rotate/Scale gizmo 的绘制、命中、拖动、snap、undo；
- World/Local/Space/Pivot 的真实消费；
- Game View / PiP / 第二 runtime surface；
- viewport asset drop；
- 多 Scene/Game viewport；
- editor-only show flags 的完整体系；
- physics/collider 的可视化与编辑闭环。

## 9. 风险与建议路线

### 9.1 当前优先修复清单

| 优先级 | 问题 | 影响 | 证据 |
|---|---|---|---|
| P0 | managed/native scene 无 projection | Hierarchy/Inspector 与画面不是同一世界，WYSIWYG 不成立 | ADR-002；`SceneViewportCapabilities.SupportsSceneSelectionMapping=false` |
| P0 | `CameraButton/CameraModifiers` 未跨 seam | orbit/pan/fly 实际失效，只有 wheel 生效 | `IViewportFrameSource` 缺方法；native 只在 button/modifier 为真时处理 |
| P0 | runtime scene 不进入 presentation | Play 不显示 gameplay 结果，无法验收 Game View/Stop 恢复 | `EngineHost.cpp:1603-1616` |
| P1 | Router Delete/Undo/Redo 绕过 runtime lock | runtime 中仍可修改 edit document | `EditorWorkspace.cs:1410-1446,1659-1671` |
| P1 | DrawCall XAML 未绑定真实值 | 后端有数字但 UI 仍显示占位 | `ScenePanelView.axaml:349-360` |
| P1 | CPU broadphase 使用旧相机 | 快速移动相机同帧可能关闭 3D ID pass | `EngineHost.cpp:1519-1533` vs `Application.cpp:1255-1261` |
| P1 | 全屏同步 `glReadPixels` + 双重复制 | 高分辨率下延迟/吞吐风险 | `EngineHost.cpp:3411-3421`；codec/presenter copy |
| P2 | draw-call 统计不完整 | 不能代表真实 GPU submission 总数 | sprite/background/DebugDraw 未计数 |
| P2 | region overflow 丢失真实总数 | 只能知道 overflow，无法做进度/诊断 | `EngineHost.cpp:4707-4729` |
| P2 | scene generation 不推进 | region scene-stale 检查惰性 | `ViewportRuntimeCoordinator.AdvanceSceneGeneration` 未被 EngineHost 调用 |
| P2 | 文档/测试 pin 漂移 | 证据可信度下降 | Wiring 5→8、Transport 2→3、pick test 仍 v1.25 |

### P0：先统一场景身份，再谈 WYSIWYG

建议新增 `NativeSceneProjection`，至少包含：

- `nativeSceneId -> managed UiId` 双向映射；
- native scene tree/name/transform/component 读取；
- managed command 执行时向 native op 54/55/56/57/58/70-73 写回；
- native scene revision/generation 与 managed dirty state 的冲突检测；
- selection 统一：Hierarchy 选择和 viewport pick 都写同一 editor selection；
- 一个端到端测试：managed node → native scene id → viewport 可见变化 → pick 回同一 node。

没有这一步，gizmo、viewport DnD、多选框选都只是在两个世界上各做一半。

### P1：统一 viewport surface

把当前单 FBO 提升为 `ViewportSurfaceV1`：

- Scene/Game/PiP 使用同一 surface 协议；
- 每个 surface 有 camera、size、generation、lease；
- frame fetch 按 surface id 隔离；
- pick 请求携带 surface id；
- 释放/重建走 retirement ticket。

### P1：gizmo 与 transaction

- gizmo 状态不要在 EngineHost 和 legacy EditorSession 各存一份；
- 由统一 editor tool service 持有 tool/space/snap；
- native 负责 handle 绘制/命中/深度遮挡，managed 负责命令与 undo；
- drag 开始/结束形成单一 transaction，禁止每帧一条 undo。

### P2：渲染与调试能力

- 建立 view mode/show flag registry；
- 只为有真实数据源的 channel 开放 UI；
- 补 frame debugger/GPU timer/memory/CPU profiler；
- 评估 shared GPU texture/zero-copy，减少当前 CPU RGBA readback。

### P2：Prefab/资产统一

- nested prefab metadata stack；
- native P8 与 managed `.prefab` 的映射；
- viewport asset drop 通过 projection 落到 native scene；
- material/mesh preview 使用真实 render target，而不是纯元数据。

## 10. 测试与证据

### 10.1 当前测试规模

| 测试面 | 数量 | 证据性质 |
|---|---:|---|
| `Nova.UI.Core.Tests` | 207 | 纯 managed/Core；文档记录 Debug/Release 207/207 |
| `Nova.Editor.IntegrationTests` | 248 = 225 非真实进程 + 23 真实进程 | fake/托管模型 + Windows UIA |
| `test_bridge` | 178 / 19 suites | 真实 EngineHost/OpenGL，Debug 记录 178/178 |
| `test_pick_transport` | 9 | 真实 native pick 生命周期 |
| `test_viewport_resize` | 17 Debug / 15 Release | 真实 surface resize/retirement |
| `SceneViewportWiringTests` | 8 | fake frame source 的 UI→seam 接线 |
| `TransportTests` | 3 | fake transport 状态机与 edit lock |
| `PrefabWorkflowTests` | 15 | managed prefab 模型/文件/undo |

### 10.2 能力覆盖矩阵

| 能力 | Native 证据 | Managed/fake 证据 | Nova 真实进程证据 |
|---|---|---|---|
| 帧拉取/呈现 | `ProductionSceneFrameRendersSessionContent`、`P2FrameFetchIsAtomicAndSignalsNoNewFrame`、`HostPumpsCommittedMeshThroughSharedRenderer` | `SceneViewportScheduleTests` | 无 |
| 尺寸/DPI | `test_viewport_resize`、surface recreate/retirement parity | `SceneViewportSizingTests` | 无 Nova 当前轨道证据 |
| 相机 | `SetGetAndLatestWinsUseRuntimePump`、`RightMouseWasdMovesFocus` | camera roundtrip/axis preset fake tests | 无 |
| Pick | `test_pick_transport`、3D Object-ID overlap/hover/lifecycle | 仅 capability 断言 | F4 不是 viewport pick |
| Region pick | native overlap/empty/occlusion/capacity=1/two-stage fetch | `SupportsRegionPick=true` | 无手势/映射消费 |
| Grid/Overlays | native 主要只有 op pin | wiring/bitmask fake tests | 无 |
| Render modes | ops 78/79、拒绝无数据模式、buffer 校验 | VM→source wiring | 无 |
| Draw calls | op 80、>0、非破坏性重复读 | VM text test | 无；且 XAML 数字未绑定 |
| Fly speed | ops 81/82、范围/下一帧/readback | VM clamp/wiring | 无 |
| Transport | legacy `EditorSession` runtime tests | Nova managed state machine/edit lock | `host is not accepting commands`，未作为通过 |
| Gizmo/PiP/Game View/scene mapping | 无 | disabled capability tests | 未实现 |

关键 native 定位：

- ops 78..82：`tests/test_bridge/test_mesh_runtime_host.cpp:139-244`
- region pick：`tests/test_bridge/test_mesh_runtime_host.cpp:483-949`
- frame fetch：`tests/test_bridge/test_editor_capi.cpp:2324,2494`
- resize：`tests/test_bridge/test_viewport_resize.cpp:28-575`
- camera/pick/hover：`test_viewport_camera_runtime_release.cpp:65,137,171`、`test_pick_transport.cpp:214-539`、`test_viewport_hover.cpp:60-278`
- managed wiring：`tests/Nova.Editor.IntegrationTests/SceneViewportWiringTests.cs:17-146`
- transport lock：`tests/Nova.Editor.IntegrationTests/TransportTests.cs`

### 10.3 真实进程证据的边界

已有真实进程测试主要验证布局/Hierarchy：

- `RealProcessRestoreTests` 12；
- `RealProcessHiddenPanelTests` 7；
- `RealProcessLayoutUndoTests` 3；
- F4 selection footer 1。

F4 验证的是 `+ Entity`、Delete、Undo/Redo、Scene switch 后 Hierarchy footer 与 UIA selection 一致，**没有断言 viewport 像素、pick、grid、overlay、render mode、draw calls、fly speed 或 transport**。

因此，UI-EC inventory 中“render mode/draw calls/fly speed 有 real-process green”的表述过强；准确表述应是：native op 行为有真实 OpenGL 证据，managed wiring 有 fake-source 证据，Nova 当前应用尚缺端到端 viewport capability 验收。

### 10.4 已知证据风险

1. 文档计数漂移：`SceneViewportWiringTests` 实际 8（旧文档写 5）、`TransportTests` 3（旧文档写 2）、非真实 Integration 已到 225。
2. 文档引用不存在的 `SceneViewportOverlayModelTests.cs`。
3. Release 的 `test_bridge.exe`、`test_pick_transport.exe`、`test_viewport_resize.exe` 时间戳早于当前 `EngineHost.cpp`/`capi.h`，不能作为当前源码的 Release native 证据。
4. App/测试目录旁没有 `EditorBridge.dll`；`NativeBridgeLocator` 首先回退 `build/Debug/bridge/Debug`，Release 应用可能实际加载 Debug bridge（`src/Nova.Editor.Native/NativeBridgeLocator.cs:73-89`）。
5. 二进制 SHA-256 pin 会随重建漂移；分析报告不把某一次 hash 当作长期接口契约。
6. 真实进程测试共享桌面键盘/鼠标和前台窗口，存在菜单焦点、UIA 时序 flake；应串行化或隔离桌面会话。
7. 真实 transport 在当前环境返回 `host is not accepting commands`；没有发布假通过。

### 10.5 测试盲区

现有测试没有覆盖以下真实缺陷：

- `CameraButton/CameraModifiers` 未跨 seam → orbit/pan/fly 失效；
- DrawCall `TextBlock` 未绑定 `DrawCallsText`；
- runtime Router Delete/Undo/Redo 旁路；
- hover DIP 与 click physical pixel 不一致；
- resize 失败后 `_lastResize` 仍更新；
- hidden Scene panel 会停止 runtime pump；
- managed scene 与 native scene 无映射。

这些都需要“真实 native + 真实 Avalonia 输入”的 T2 测试，而不是继续增加 fake getter 测试。


## 11. 官方参考

- Unity：Scene view Draw Modes / View Options  
  https://docs.unity.com/en-us/engine/6000.0/manual/working-with-scenes/scenes-manage-gameobjects/overlays/view-modes
- Unity：Game view / Play Mode  
  https://docs.unity.com/en-us/engine/6000.0/manual/unity-editor/editor-windows-views-reference/game-view
- Unity：Scene view navigation / flythrough  
  https://docs.unity.com/en-us/engine/6000.0/manual/unity-editor/editor-windows-views-reference/using-the-scene-view/scene-view-navigation
- Unity：Scene picking / selection  
  https://docs.unity.com/en-us/engine/6000.3/manual/working-with-scenes/scenes-manage-gameobjects/scene-picking/select-game-objects
- Unity：Prefab instance overrides / nested prefabs  
  https://docs.unity.com/en-us/engine/6000.6/manual/working-with-gameobjects/prefabs/override/prefab-instance-overrides
- Unreal：Viewport Toolbar  
  https://dev.epicgames.com/documentation/en-us/unreal-engine/viewport-toolbar
- Unreal：Viewport Modes  
  https://dev.epicgames.com/documentation/en-us/unreal-engine/viewport-modes-in-unreal-engine
- Unreal：Using Editor Viewports  
  https://dev.epicgames.com/documentation/en-us/unreal-engine/using-editor-viewports-in-unreal-engine
- Unreal：In-Editor Testing (PIE/SIE)  
  https://dev.epicgames.com/documentation/en-us/unreal-engine/ineditor-testing-play-and-simulate-in-unreal-engine
- Unreal：Transactions / Undo-Redo  
  https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Editor/UnrealEd/FTransaction
- Godot：Introduction to 3D / spatial editor  
  https://docs.godotengine.org/en/stable/tutorials/3d/introduction_to_3d.html
- Godot：Using Viewports / SubViewportTexture  
  https://docs.godotengine.org/en/stable/tutorials/rendering/viewports.html
- Godot：EditorInterface / editor viewports / undo  
  https://docs.godotengine.org/en/stable/classes/class_editorinterface.html
- Godot：EditorUndoRedoManager  
  https://docs.godotengine.org/en/stable/classes/class_editorundoredomanager.html

## 12. 最终结论

Nova 当前最成熟的部分是 **EngineHost 传输与 native viewport 呈现基础设施**：版本化 ABI、单 runtime 线程、GL context 窗口、FBO/readback、Object-ID pick、surface retirement、grid/overlay、render mode 和 telemetry 都有真实实现与 native 测试。

但 Nova 目前还不是“所见即所得的场景编辑器”：

- Hierarchy/Inspector 编辑的是 managed `SceneDocument`；
- 画面编辑的是 native `gp01/Main.scene`；
- 两者没有 id 映射、没有统一 selection、没有统一 undo；
- Play 只 tick runtime scene，却仍渲染 edit scene；
- 相机按钮/修饰键没有跨 seam，实际交互链不完整；
- gizmo、Game View、PiP、多 viewport 均未闭环。

因此，后续不应继续优先堆更多孤立按钮，而应按以下顺序推进：

1. **修复相机输入 seam 与 runtime presentation**，让现有 Scene panel 的交互先真实可用；
2. **实现 native scene projection**，统一 managed/native id、selection、transform/component writeback 与 undo；
3. **抽象多 surface**，在此基础上实现 Game View/PiP/多 viewport；
4. **实现统一 gizmo/transaction**，最后补 viewport DnD、框选、材质/物理编辑与高级调试模式。

完成前三步后，Nova 才具备与 Unity/Unreal/Godot 进行“编辑器工作流完整性”对比的基础；当前更准确的定位是：**一个拥有真实 native 呈现链、但 authoring 与 presentation 尚未统一的编辑器原型**。

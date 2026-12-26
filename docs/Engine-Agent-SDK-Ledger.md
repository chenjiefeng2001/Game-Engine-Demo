# Engine Agent SDK Ledger（AI-0 ~ AI-5 / 9.440–9.460）

目标：原生进程内 AI Agent SDK（`EngineAgentCore` + 稳定 C ABI `EngineAgentABI` +
C++20/C#/Python 一等 SDK），不做 MCP/HTTP/JSON-RPC 浅包装层。

## 现有地基映射（只读侦察结论）

| 工单引用 | 仓库实际资产 | 说明 |
|---|---|---|
| `RuntimeGuard` | `bridge/src/capi.cpp` 局部 `RuntimeGuard` 模板 | Agent 模块在 `agent/src/EngineAgentCapi.cpp` 建立同纪律的异常边界（捕获所有异常转稳定错误码） |
| `CommandHistory` | `engine/include/Engine/Editor/UndoSystem.h`（`UndoManager`/`UndoCommand`），Nova C# `src/Nova.UI.Core/Commands/CommandHistory.cs` | 原生 Agent 分支提交后续接入原生 `UndoManager` |
| `SceneDocument` | `Engine/Core/Scene/Scene.h` + `SceneSerializerV1` + Nova C# `SceneDocument` | 同名类型在 Nova C# 侧；原生侧以 `Scene` 为权威场景模型 |
| `AuthoringLock` | 目前无同名 C++ 资产（Nova 编辑器侧授权锁/交互状态） | 9.441 先在 Agent 内核建立权限域/抢占门控，9.453 再接 Nova 编辑器 |
| `LogRing` | `engine/include/Engine/Core/LogRing.h` | 已有 4096 条进程级环形日志，后续 DiffSummary 诊断复用 |
| Object-ID 拾取 / PBO | `engine/src/Editor/PickingFBO.cpp` / `ViewportPanel` 读回路径 | 9.449 观测管线复用 |
| 反射 | `engine/include/Engine/Editor/Reflect.h` + `Reflect.cpp` | 9.442 SchemaCatalog 从反射元数据导入 |
| 路径沙箱 | `engine/include/Engine/Core/Content/ProjectPaths.h`（`ProjectRoot`） | 9.441 复用其 K4 规范化/越界/链接检查 |
| EditorBridge ABI | `bridge/include/editor_bridge/capi.h`（`kFormatVersion=2` 体系） | 保持不动；`EngineAgentABI` 独立版本化（当前 v1.0） |

## 切片台账

| 切片 | 状态 | 产出 | 验证 |
|---|---|---|---|
| `9.440` EngineAgentABI C 契约与强类型句柄 | 完成 | `agent/include/engine_agent/capi.h`、`AgentHandles.h`、`agent/src/AgentCore.*`、`EngineAgentCapi.cpp`、独立 `EngineAgent` 静态库 + `test_engine_agent` | `test_engine_agent` 3/3 通过（ABI v1.0、结构尺寸/偏移静态断言、C TU 编译兼容、强类型句柄 kind/generation 注册表失败关闭、RuntimeGuard 异常边界、CreateDesc/KillSession 失败关闭、ActorTag 审计与 LastError） |
| `9.441` 权限域/动作预算/路径沙箱/抢占令牌 | 完成 | `agent/include/engine_agent/AgentPolicy.h`、`AgentCore.*`、`EngineAgentCapi.cpp`、ABI v1.1 增量函数（CheckPermission/GetPermissionMask/SetProjectRoot/ValidatePath/Begin/Commit/CancelTransaction/RecordEntityModifications/RecordStepTime/GetBudgetInfo/NotifyHumanInput/ClearPreemption/IsPreempted、`EngineAgentBudgetInfo`） | `test_engine_agent` 5/5 通过（权限域拒绝、ProjectRoot 沙箱相对/绝对/越界/越权校验、事务实体上限 3 回滚不变、步进耗时 10ms 上限与违规计数、人类抢占阻断全部变更且 Clear 后恢复） |
| `9.442` 反射驱动 SchemaCatalog & ActionRegistry | 完成 | `agent/include/engine_agent/AgentSchema.h`、`AgentCore.*` 内建 Transform Schema + 9 个动作描述、`capi.h` ABI v1.2 自省查询（GetSchemaCount/GetSchemaInfo/GetSchemaFieldInfo/GetActionCount/GetActionInfo 与 SchemaInfo/FieldInfo/ActionInfo 布局） | `test_engine_agent` 7/7 通过（字段/组件/动作失败关闭校验、Reflect::MetaClass 范围/类型导入、重复注册拒绝、C ABI 查询 Transform 字段与动作权限/副作用/前置条件、销毁会话后失效关闭） |
| `9.443` 确定性 Headless 步进控制器 | 完成 | `agent/include/engine_agent/AgentDeterministicStep.h`（SplitMix64 `AgentDeterministicRng`、`AgentDeterministicStepController` 固定种子/固定 dt、帧计数/累计时间/滚动 FNV 状态哈希、回调步进与 payload hash 注入）、`AgentCore.*` 会话绑定与 C ABI v1.3 `EngineAgent_ConfigureStepper/StepFrames/GetStepperInfo` + `EngineAgentStepInfo`、内置 configure_stepper/step_frames 动作描述 | `test_engine_agent` 9/9 通过（RNG 同种子序列一致/异种子不同、非法 dt/frames/未配置/回调失败关闭、两次运行同种子同 dt 哈希与模拟状态一致、C ABI 权限拒绝、抢占期间拒绝、ABA 同参复现同哈希、异种子哈希不同） |
| `9.444` SpeculativeBranchSandbox | 完成 | `agent/include/engine_agent/AgentBranchSandbox.h`（Fork/Commit/Rollback、嵌套深度上限、修改计数、异常保留快照、O(1) 容器 move 恢复）、`AgentCore.*` 将会话实体/步进状态迁入分支沙箱、`AgentBranchCommand` 提交时向现有 `UndoManager::GetGlobalStack()` 压入单条撤销项（weak_ptr 生命周期安全）、C ABI v1.4 `ForkBranch/CommitBranch/RollbackBranch/GetBranchInfo` + `EngineAgentBranchInfo` | `test_engine_agent` 11/11 通过（纯沙箱嵌套/上限/回调异常回滚；C ABI 分支内实体+步进修改后 Rollback 完整恢复且 Undo 栈不变；Commit 仅 +1 Undo 项且 Undo/Redo 往返恢复实体句柄与确定性步进哈希；嵌套分支；抢占期间拒绝 Fork/Commit、允许 Rollback；8 层深度上限；销毁会话后 Undo/Redo 安全空操作） |
| `9.445` DiffSummary 与诊断反馈聚合 | 完成 | `agent/include/engine_agent/AgentDiffSummary.h`（实体 Created/Destroyed/Modified、属性 before/after 精确 Diff、Warning/Error 日志切片、CPU/GPU Pass 耗时与总计、失败关闭校验）、会话实体创删/步进 LogRing 轮询/分支状态包含 Diff、C ABI v1.5 `GetDiffInfo/GetDiffEntityInfo/GetDiffPropertyInfo/GetDiffLogInfo/GetDiffPassTimingInfo/RecordPassTiming/ClearDiffSummary` 与 5 个 ABI 结构 | `test_engine_agent` 13/13 通过（Diff 纯逻辑非法项拒绝；C ABI 实体创删 Diff 查询、Pass 耗时 CPU/GPU 累计与非法参数拒绝；分支回滚恢复 Diff 快照；分支提交保留 Diff 且 Undo/Redo 带 Diff 往返；销毁会话后失效关闭） |
| `9.446` Agent Trace 录制与确定性回放 | 完成 | `agent/include/engine_agent/AgentTrace.h`（JSONL 记录/严格解析/输出保持、滚动上限 4096、`ReplayAgentStepperTrace` 重建控制器并逐条校验 configure/step 状态哈希）、`AgentSession::RecordAudit` 自动附带步进上下文（seed/fixed_dt/frame/state_hash/action/actor）、C ABI v1.6 `GetTraceCount/ExportTraceJsonl/ReplayStepperTraceJsonl` + `ENGINE_AGENT_ERR_REPLAY_MISMATCH` | `test_engine_agent` 15/15 通过（JSONL 往返、篡改 state_hash 回放不匹配、缺 configure 失败关闭、异常/乱序/非法 kind/负 dt 解析失败且不写 out、C ABI 导出缓冲区不足失败、离线回放哈希与 GetStepperInfo 一致、会话销毁后失效关闭） |
| `9.447` 3D 空间与几何语义 Oracle | 完成 | `agent/include/engine_agent/AgentSpatialOracle.h`（AABB 校验/穿透 MTD、batch raycast 距离+id 排序、重叠/穿透对、悬空支撑检测、相对方位分类、column-major OpenGL 视锥构建与可见集、最近遮挡查询；全部非法输入失败关闭不写输出） | `test_engine_agent` 16/16 通过（射线进入面法线/内部原点/射程/零方向失败；批量射线排序与 id 去重失败；重叠/穿透 pair 排序与法线；悬空/支撑；相对方位 Above/Below/Right/InFront/Behind/Inside/Overlapping；视锥矩阵/非法矩阵；最近遮挡与目标后遮挡忽略） |
| `9.448` 场景与资产健康诊断 Oracle | 完成 | `agent/include/engine_agent/AgentHealthOracle.h`（缺失 GUID/断链资产、零权重/未归一化权重、UV 重叠/拉伸、翻转法线、非流形边、GLSL 报错 NodeId、异常/过大缩放；11 种 `AgentHealthIssueCode` + Severity + 建议修复动作 ID；按 (entityId,code,subject,detail) 确定性排序；非法阈值/重复实体 id/空 shader message/负 NodeId 失败关闭且不写 out） | `test_engine_agent` 17/17 通过（干净实体零问题；13 条多类型问题及 severity/建议动作 ID 校验；shader 报错按 NodeId 排序；全列表确定性排序断言；8 类非法查询保持输出不变） |
| `9.449` 零拷贝多通道帧观测 | 完成 | `agent/include/engine_agent/AgentFrameObservation.h`（`AgentFrameObserver` 零拷贝只读视图：Color RGBA8/LinearDepth float/ObjectId u32/WorldNormal 3xf32/Velocity 2xf32；按需通道掩码；ROI+整数降采样通过 data 指针/rowStride/pixelStride 表达不搬运像素；同 `frameId` 原子观测、过期帧拒绝、非法尺寸/通道/ROI/pitch/空指针失败关闭不写 out；固定通道数组无堆分配） | `test_engine_agent` 19/19 通过（全通道视图指针等于源缓冲、typed pixel 读取匹配源、按需通道未请求视图无效、ROI+downsample 指针/步长/奇数 ROI ceil 采样点正确、过期/非法源/非法 ROI/非法掩码/非法降采样保持 out 不变、同帧重复 ROI 允许、Reset 后可观察低帧号） |
| `9.450` 观测吞吐与内存零泄漏压测 | 完成 | `AgentFrameObservation` 固定结构（`sizeof <= 2048`）+ 复用栈上 observation；`AgentDeterministicStepController` 联合压测 | `test_engine_agent` 1000 步 Observe→Act→Step（160×90 全通道源，交替通道掩码/ROI/降采样）：两次同种子 checksum 与最终状态哈希一致、异种子哈希不同、观测计数/末帧号/步进帧数=1000、视图始终指向源缓冲无拷贝无源缓冲重分配；GPU 多目标 FBO 源绑定留待渲染适配器接线（不写假数据） |
| `9.451` 向量化批量操作原语 | 完成 | `agent/include/engine_agent/AgentBatchTools.h`、`AgentCore.*` 实体 Transform/属性分支状态、C ABI v1.7 `BatchCreateEntities/BatchSetTransforms/BatchSetProperties/BatchAlignEntities/BatchScatterEntities/GetEntityTransform/GetEntityProperty` 与 `EngineAgentTransform/BatchCreateDesc/BatchTransformItem/BatchPropertyItem` 冻结结构 | `test_engine_agent` 21/21 通过（纯 scatter 布局/Transform 有限性；1000 实体批量创建/更新/属性/对齐/网格散布；重复句柄/NaN/重复属性键/越界轴/零列/NaN 源全部原子失败不变；事务上限 4 批量创建 5 失败且修改数保持 0；抢占拒绝；分支 Rollback 恢复 Transform/属性；Debug 单测 1000 实体批量调用耗时阈值 <250ms，Release <5ms 目标未单独测量） |
| `9.452` Play/PIE 权威控制与输入注入 | 完成 | `agent/include/engine_agent/AgentPieControl.h`（Stopped/Playing/Paused 权威状态机、Play/Pause(切换)/Step 请求/Stop、键盘/鼠标/手柄 Down/Up/Axis FIFO 输入队列容量 4096 与逐帧消费）、`AgentCore.*` PIE 编辑快照隔离（Play 复制分支状态，Stop 恢复实体/变换/属性/步进/Diff，运行时修改丢弃）、`StepFrames` Paused 仅允许已请求单步且消费一帧、C ABI v1.8 `PiePlay/PiePause/PieStep/PieStop/PieInjectInput/GetPieInfo` + `EngineAgentInputEventDesc`/`EngineAgentPieInfo` + `ENGINE_AGENT_ERR_INVALID_STATE` | `test_engine_agent` 23/23 通过（纯状态机全转换、输入队列 4096 容量满拒绝、非法设备/动作/负 code/NaN value 拒绝且队列不变；C ABI 无权限拒绝、分支活动 Play 拒绝、暂停无请求步进拒绝、Paused 多帧拒绝、注入 2 事件逐帧消费计数、Play 期间建实体与步进在 Stop 后完整丢弃并恢复编辑态步进哈希、抢占期间 Pause/Step/Inject 拒绝而 Stop 可清理、销毁后失效关闭） |
| `9.453` Nova 人机共驾接线 | 完成 | `Nova.UI.Abstractions/Commands.cs`（`IUndoableCommand.ActorTag`、`AgentActorTags` `agent:<id>` 规范化/校验、`CommandHistoryEntry`）；`Nova.UI.Core/Commands/CommandHistory.cs`（`UndoEntries` 来源投影、`RollbackTrailingActor` 连续尾部 agent 段一键回滚/陈旧项清理/AuthoringGate 与上下文校验）；`AgentAttributedCommand`；`Nova.Editor.Services/Collaboration/AgentCoPilotCoordinator.cs`（agent 归因执行、人类输入抢占通知/IAgentPreemptionSink/嵌套 Gizmo 作用域、抢占或 AuthoringGate 关闭时失败关闭、整段回滚）；`EditorWorkspace` 暴露 `CoPilot` 并在 `TryEditProperty/TryEditProperties` 键入即抢占；`ScenePanelView` Gizmo 拖拽 `BeginGizmoDrag` 作用域在 End/Cancel 释放；零 Emoji、无新增 XAML 字面量（TextCatalog 覆盖测试保持通过） | `Nova.UI.Core.Tests` 全量 297/297 通过（Core 定向 13/13：ActorTag 规范化/非法、AttributedCommand 透传、UndoEntries 归因、连续 agent 段回滚、人工边界停止、AuthoringGate 阻止回滚、陈旧项剪枝）；`Nova.Editor.IntegrationTests` 定向 4/4 通过（agent 归因执行/段回滚、typed/输入抢占事件与 sink、嵌套 Gizmo 作用域、手动抢占不被作用域提前清除、AuthoringGate 阻止执行/回滚、Workspace 属性键入抢占并写入 `agent:copilot` 历史、Gizmo 作用域释放后可恢复） |
| `9.454` 安全对抗与故障隔离回归门禁 | 待开始 | — | — |
| `9.455` UV & 材质节点图适配器 | 待开始 | — | — |
| `9.456` 动画 & 绑定适配器 | 待开始 | — | — |
| `9.457` 雕刻 & 程序化网格适配器 | 待开始 | — | — |
| `9.458` C++20 Header-Only SDK | 待开始 | — | — |
| `9.459` C# (.NET) SDK | 待开始 | — | — |
| `9.460` Python 原生扩展 SDK + 端到端用例 | 待开始 | — | — |

# Game Engine Demo

Game Engine Demo 是一个使用 **C++20** 开发的实验性模块化游戏引擎与编辑器工程，包含原生引擎核心、多渲染后端、2D/3D 物理、音频、动画、资产导入管线、C++/ImGui 编辑器、Nova 托管编辑器（.NET 9 / Avalonia），以及进程内 AI Agent SDK。

> **项目状态：实验性开发中。** API、文件格式与架构可能发生破坏性变化，不适合直接用于生产项目。

## 目录

- [功能概览](#功能概览)
- [架构概览](#架构概览)
- [仓库结构](#仓库结构)
- [环境要求](#环境要求)
- [构建](#构建)
- [运行](#运行)
- [测试](#测试)
- [文档](#文档)
- [第三方依赖](#第三方依赖)
- [开发约定与状态](#开发约定与状态)
- [许可证](#许可证)

## 功能概览

### 渲染与 RHI

- **RHI 抽象层**：纯虚接口隔离渲染后端，统一下发资源、命令列表、交换链、管线状态与查询。
- **OpenGL 4.6 后端**：2D 精灵批处理、3D 前向/延迟渲染、SSAO、GPU 可见性剔除、抗锯齿与调试可视化。
- **Vulkan 1.3 后端**：Dynamic Rendering、VMA 显存管理、Bindless Descriptor、SPIR-V 反射与 PSO 缓存；离屏三角形与像素断言已在无头环境验证，完整场景路径仍在演进，详见 [Vulkan 无头验证文档](docs/Handoff-Vulkan-Headless-GPU-Verification.md)。
- **D3D12 后端**：代码与实验性验证保留，当前非主力迭代与验证路径。

### 物理、动画与运行时基础

- **2D 物理**：Box2D 3.1 与自研 CPU 物理后端 Bare2D（SAT、Sequential Impulse、CCD），通过 `IPhysicsWorld` 统一抽象。
- **3D 物理**：Jolt Physics 5.5，支持多线程 JobSystem 适配、CharacterController、常用 3D 关节、Batch API、无锁碰撞事件队列、TLS DebugRenderer 与固定步长同步。
- **动画系统**：骨骼与蒙皮网格、关键帧轨道、采样/重定时/量化/精简、姿势与分层混合、混合树/混合空间、动画状态机、IK、重定向、压缩与运行时 `Skeleton` 桥接。
- **音频与输入**：OpenAL Soft 3D 音频（WAV/OGG）、GLFW 窗口与输入动作管理。
- **核心基础设施**：子系统生命周期调度、JobSystem、EventBus、带优先级的日志、配置/VFS/异步流、崩溃处理、截图、内存跟踪与 Tracy 性能剖析。
- **脚本与序列化**：Lua 5.4 脚本引擎（沙箱、指令/内存配额、确定性协程/事件）、WAMR 2.4.3 WASM 第二运行时（经典解释器 + 指令计量、逐调用 Fuel 上限、`nova` 导入 allowlist、显式 opt-in WASI 文件/网络白名单）、JSON/YAML 序列化、可注册组件序列化。

### 资产管线

- glTF / FBX 导入：蒙皮、动画、morph target、多 UV 集，以及常见 PBR 材质扩展（clearcoat、sheen、transmission 等）。
- OBJ/MTL 导入、贴图与音频导入、运行时 Mesh 资源与 `.mesh` 资产回写。
- 资源 GUID / 元数据数据库、依赖追踪、热重载、Prefab 模型与实例覆盖/还原/源协调工作流。

### 编辑器与 3D 创作工具链

- **原生视口**：相机导航、拾取与框选、变换 Gizmo、吸附、网格编辑与修改器、PIE 隔离与撤销/重做。
- **DCC 创作工具（纯逻辑层 + 可停靠 ImGui 面板）**：
  - UV 编辑器：投影、展开、打包、变换与固定、布局对齐/分布、通道管理、诊断与热力图。
  - 材质节点图：类型化引脚、DAG 校验、CPU 与 GLSL 330 编译、CPU 球体预览、序列化与自动布局。
  - 动画时间线：多轨关键帧、曲线切线、标记/范围/事件、播放区间与事件回调、序列化。
  - 绑定与蒙皮：骨骼层级、自动蒙皮、权重笔刷/镜像/传递/清理/平滑/归一化、诊断与姿势求值。
  - 雕刻网格：多种雕刻笔刷、镜像对称、遮罩操作、平滑/细分/减面/对称化与序列化。
- **工程面板**：场景层级、检视器、内容/资产浏览器、控制台、性能/内存、依赖图、场景管理与布局/主题系统。

### Nova 托管编辑器层

- `.NET 9` + Avalonia 托管 UI 与编辑器服务（`Nova.UI.*`、`Nova.Editor.*`），通过共享库 **EditorBridge** 的稳定 C ABI 访问原生引擎，不替代原生 C++ 编辑器。
- 停靠布局、双向可见性同步、场景/属性/变换编辑、Gizmo、资产工作流、Prefab 与源协调、撤销/重做、人机共驾协作。

### 进程内 AI Agent SDK

- **EngineAgentCore + 稳定 C ABI**：纯进程内调用，无 MCP/HTTP/JSON-RPC 包装层；独立版本化 ABI，与 EditorBridge 的 C ABI 解耦。
- **能力覆盖**：类型化句柄、权限域、动作预算、路径沙箱、人类抢占门禁、Schema/Action 自省、确定性 Headless 步进、投机分支沙箱（嵌套回滚/单条 Undo 提交）、Diff/日志/Pass 计时、JSONL Trace 与离线回放、向量化批量操作、PIE 快照隔离与输入注入、零拷贝多通道帧观测（Color/Depth/ObjectId/Normal/Velocity，支持 ROI/降采样）、空间/健康诊断 Oracle，以及 UV、材质图、动画、绑定、雕刻、程序化网格领域适配器。
- **多语言 SDK**：C++20 Header-Only SDK（`Result`/强类型句柄/`std::span`/`BranchScope`）、C# `.NET` SDK 与 `IAgentPreemptionSink` 接线、Python 原生扩展（pybind11，NumPy Buffer Protocol + DLPack）。

详细切片与验证记录见 [AI Agent SDK 台账](docs/Engine-Agent-SDK-Ledger.md)。

## 架构概览

```text
┌────────────────────────────────────────────────────────────────────────────┐
│ 沙盒与演示（sandbox/）                                                     │
│ C++ 引擎示例、2D/3D/动画/物理/音频/渲染测试程序                             │
└───────────────────────────────┬────────────────────────────────────────────┘
                                │ Engine API / 组件 / 子系统
┌───────────────────────────────▼────────────────────────────────────────────┐
│ 原生编辑器与工具链（engine/include/Engine/Editor + engine/src/Editor）      │
│ ImGui 面板、视口、UV/材质图/动画/绑定/雕刻/网格工具、撤销栈                │
└───────────────────────────────┬────────────────────────────────────────────┘
                                │
┌───────────────────────────────▼────────────────────────────────────────────┐
│ EngineCore（C++20 静态库）                                                 │
│ 渲染/RHI · 物理 PAL · 动画 · 音频 · 资产导入 · 资源/场景 · 脚本 · 调试      │
│   ├── 渲染：OpenGL 4.6 / Vulkan 1.3 / D3D12（实验）                        │
│   ├── 物理：Box2D / Bare2D / Jolt Physics + 统一 Physics PAL               │
│   └── 运行时：JobSystem · SubsystemManager · EventBus · Serialization      │
└───────────────────────────────┬────────────────────────────────────────────┘
                                │ 稳定 C ABI
          ┌─────────────────────┴──────────────────────┐
          ▼                                            ▼
┌─────────────────────────────┐          ┌────────────────────────────────────┐
│ EditorBridge（共享库）       │          │ EngineAgentCore / EngineAgent ABI  │
│ C# ↔ C++ 唯一边界            │          │ 会话/策略/步进/分支/观测/Oracle     │
└──────────────┬──────────────┘          └──────────────┬─────────────────────┘
               ▼                                        ▼
┌─────────────────────────────┐          ┌────────────────────────────────────┐
│ Nova 托管编辑器（.NET 9）    │          │ C++20 / C# / Python SDK            │
│ Nova.UI.* / Nova.Editor.*   │          │ 进程内 Agent 客户端与零拷贝视图      │
└─────────────────────────────┘          └────────────────────────────────────┘
```

设计原则：

- **接口与实现分离**：核心层依赖纯虚接口（`IGraphicsFactory`、`IPhysicsWorld*`、`IAudioEngine` 等），后端在装配阶段注入。
- **多后端可替换**：渲染与物理后端通过 RHI / Physics PAL 解耦，不向调用方暴露具体后端类型。
- **失败关闭（Fail-Closed）**：解析、编辑、脚本与 ABI 边界对非法输入返回明确错误且不破坏已有状态。
- **确定性优先**：Agent 步进、回放、Oracle 查询与关键编辑操作提供确定性排序/哈希。
- **单一职责的跨语言边界**：EditorBridge 与 EngineAgent ABI 均为 POD 结构 + 固定宽度整数 + 不透明句柄，不泄漏 C++/STL 类型。

## 仓库结构

```text
.
├── engine/                 # C++20 引擎核心（include/Engine、src/）
│   ├── include/Engine/     # 公共头：Animation/Editor/Core/Rendering/RHI/Physics/Audio/...
│   └── src/                # 各子系统实现（OpenGL/Vulkan/D3D12/Box2D/Jolt/OpenAL/...）
├── agent/                  # EngineAgentCore、稳定 C ABI、C++/C#/Python SDK 与领域适配器
│   ├── include/engine_agent/
│   ├── src/
│   └── python/             # pybind11 扩展、示例与 pytest
├── bridge/                 # EditorBridge 共享库（稳定 C ABI，供 Nova 托管编辑器调用）
├── src/                    # Nova 托管编辑器与 SDK（.NET 9）
│   ├── Nova.UI.*           # UI 抽象、核心、控件、主题、Avalonia 适配
│   ├── Nova.Editor.*       # 原生桥接、编辑器服务、视图、应用
│   └── Nova.EngineAgent.Sdk/ # C# Agent SDK
├── samples/                # Nova.UI.Playground 示例
├── sandbox/                # C++ 沙盒与演示可执行程序
├── tests/                  # GoogleTest 原生测试与 .NET 测试项目
├── docs/                   # 架构、台账、ADR、UI 规范、子系统总结与验证记录
├── third_party/            # 第三方依赖（git submodules）
└── tools/                  # 辅助构建/验证工具
```

## 环境要求

| 依赖 | 要求 |
|---|---|
| CMake | >= 3.20 |
| C++ 编译器 | Windows: MSVC 2022 (Visual Studio 17, x64)；Linux/macOS: GCC 12+ 或 Clang 16+ |
| C++ 标准 | C++20 |
| Git | 克隆子模块需要 `--recursive` 或手动初始化 |
| .NET SDK | .NET 9（Nova 托管编辑器与 C# SDK 测试） |
| Python | Python 3.10+（仅 Python SDK / 测试需要；依赖 `pybind11`、`numpy`、`pytest`） |
| Vulkan SDK | 可选；构建/验证 Vulkan 后端时需要，Linux 需要 Vulkan 开发包与驱动 |
| 平台库 | Linux 需要 X11/Wayland/OpenGL/Vulkan 开发包（见 CI 工作流安装列表） |

## 构建

### 1. 获取源码

```powershell
git clone --recursive https://github.com/chenjiefeng2001/game-engine-demo.git
cd game-engine-demo

# 已克隆但未初始化子模块时：
git submodule update --init --recursive
```

### 2. Windows 构建（CMake Presets）

仓库提供 `Debug`、`Debug-ASan`、`Release`、`RelWithDebInfo` 预设；测试目标默认不参与构建，需要开启 `ENABLE_TESTS=ON`。

```powershell
# 调试构建（启用测试目标）
cmake --preset Debug -DENABLE_TESTS=ON
cmake --build build/Debug --config Debug --target EngineCore EditorBridge EditorDemo AudioPhysicsSandbox test_engine_agent

# 发布构建
cmake --preset Release
cmake --build build/Release --config Release --target EngineCore EditorBridge EditorDemo

# AddressSanitizer 调试构建
cmake --preset Debug-ASan -DENABLE_TESTS=ON
cmake --build build/Debug-ASan --config Debug-ASan --target test_engine_agent
```

> `RelWithDebInfo` 预设同样启用 ASan，构建前需按预设说明准备对应的 shaderc 产物。

### 3. Linux / macOS 构建

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DENABLE_TESTS=ON
cmake --build build --target EngineCore EditorDemo -j
```

Linux CI 使用 GCC 与 Clang 在 `Release` 下构建；如配置了 Python 开发头与 `pybind11`，会额外生成 `engine_agent_py` 目标。

### 4. Nova 托管层构建

```powershell
dotnet restore Nova.sln
dotnet build Nova.sln -c Debug
```

托管编辑器通过 `EditorBridge.dll` 访问原生引擎；运行编辑器或部分集成测试前先完成上文的 CMake 构建（至少构建 `EditorBridge` 目标）。

### 5. Python Agent SDK 构建

```powershell
python -m pip install pybind11 numpy pytest
cmake --preset Debug -DENABLE_TESTS=ON
cmake --build build/Debug --config Debug --target engine_agent_py
```

扩展包输出到 `build/<Config>/python/engine_agent/`（Windows 同时暂存 `OpenAL32.dll`）。若 CMake 未找到 `pybind11`，`engine_agent_py` 目标会被跳过，不影响原生构建。

## 运行

```powershell
# 原生编辑器示例
./build/Debug/sandbox/EditorDemo/Debug/EditorDemo.exe

# 音频 + 物理沙盒示例
./build/Debug/sandbox/AudioPhysicsSandbox/Debug/AudioPhysicsSandbox.exe

# Nova 托管编辑器与 UI Playground
dotnet run --project src/Nova.Editor.App/Nova.Editor.App.csproj
dotnet run --project samples/Nova.UI.Playground/Nova.UI.Playground.csproj

# Python Agent SDK 端到端示例
python agent/python/examples/demo_scene_branch_trace.py
python agent/python/examples/demo_preemption_pie.py
python agent/python/examples/demo_observation_control_loop.py
python agent/python/examples/demo_oracle_audit.py
```

沙盒可执行文件输出目录遵循 `build/<Preset>/sandbox/<Target>/<Config>/<Target>.exe`（非预设构建为 `build/sandbox/<Target>/<Config>/<Target>.exe`）。

## 测试

### 原生 C++ 测试

先以 `-DENABLE_TESTS=ON` 配置，再按目标构建并通过 CTest 运行：

```powershell
cmake --preset Debug -DENABLE_TESTS=ON
cmake --build build/Debug --config Debug --target test_viewport_gizmo test_editor_layout test_engine_agent
ctest --test-dir build/Debug -C Debug -R "test_viewport_gizmo|test_editor_layout|test_engine_agent" --output-on-failure
```

- `test_engine_agent`：C ABI 静态断言、C 编译兼容、句柄/权限/分支/步进/观测/Oracle/安全对抗与 SDK 回归。
- 更多原生测试目标位于 `tests/CMakeLists.txt`（Core、ECS、物理、渲染、脚本、内容管线、资产导入、音频、动画、桥接、视口与编辑器布局等）。

### Nova / .NET 测试

```powershell
# CI 使用的过滤口径：排除需要交互式 Windows 桌面的 RealProcess 套件
dotnet test Nova.sln -c Debug --filter "FullyQualifiedName!~RealProcess"

# 定向运行
dotnet test tests/Nova.UI.Core.Tests/Nova.UI.Core.Tests.csproj -c Debug
dotnet test tests/Nova.Editor.IntegrationTests/Nova.Editor.IntegrationTests.csproj -c Debug --filter "FullyQualifiedName~AgentCoPilotCoordinatorTests|FullyQualifiedName~EngineAgentSdkTests"
```

> `RealProcess*` 套件驱动真实 Avalonia 窗口与系统 UI Automation，需要交互式 Windows 桌面及干净的进程环境，不作为普通 CI 的必跑门禁。

### Python Agent SDK 测试

```powershell
python -m pytest agent/python/tests/test_engine_agent_py.py -q
```

若环境已安装 `pytest` 与 `numpy`，CMake 还会注册同名 CTest `test_engine_agent_py`。

### CI

`.github/workflows/` 包含原生多平台 CI（Linux GCC/Clang、Windows MSVC Release 与 Windows RelWithDebInfo ASan）、Nova UI CI（.NET Release 构建、非 RealProcess 测试与 `dotnet format` 检查）及发布工作流。

## 文档

| 文档 | 内容 |
|---|---|
| [docs/Engine-Agent-SDK-Ledger.md](docs/Engine-Agent-SDK-Ledger.md) | AI Agent SDK 切片台账、ABI 布局、多语言 SDK 与验证记录 |
| [docs/Project-Gap-Register.md](docs/Project-Gap-Register.md) | 项目能力差距与未闭合项 |
| [docs/Project-Delivery-Readiness.md](docs/Project-Delivery-Readiness.md) | 交付就绪度与集成基线 |
| [docs/Physics-Subsystem-Summary.md](docs/Physics-Subsystem-Summary.md) | 2D/3D 物理 PAL、Box2D/Bare2D/Jolt 与同步管线 |
| [docs/Animation-Subsystem-Summary.md](docs/Animation-Subsystem-Summary.md) | 动画运行时、混合、状态机与重定向 |
| [docs/Rendering-Subsystem-Summary.md](docs/Rendering-Subsystem-Summary.md) | 渲染管线与 RHI 架构 |
| [docs/Audio-Subsystem-Summary.md](docs/Audio-Subsystem-Summary.md) | OpenAL 音频子系统 |
| [docs/Core-Infrastructure-Summary.md](docs/Core-Infrastructure-Summary.md) | 核心基础设施与调度 |
| [docs/Editor-Subsystem-Summary.md](docs/Editor-Subsystem-Summary.md) | 原生编辑器与 3D 创作工具链 |
| [docs/Nova-UI-v0.2-Editor-Foundation.md](docs/Nova-UI-v0.2-Editor-Foundation.md) | Nova 托管编辑器基础架构 |
| [docs/ui-spec/README.md](docs/ui-spec/README.md) | Nova UI 规范、令牌、布局与交互契约 |
| [docs/decisions/ADR-001-ui-foundation-scope.md](docs/decisions/ADR-001-ui-foundation-scope.md) | 架构决策记录（ADR）入口 |
| [docs/migration/legacy-avalonia-to-nova.md](docs/migration/legacy-avalonia-to-nova.md) | Avalonia → Nova 迁移指南 |
| [docs/Handoff-Vulkan-Headless-GPU-Verification.md](docs/Handoff-Vulkan-Headless-GPU-Verification.md) | Vulkan 无头 GPU 验证记录 |
| [agent/python/README.md](agent/python/README.md) | Python Agent SDK 构建、绑定与示例说明 |

## 第三方依赖

第三方源码通过 `third_party/` 子模块管理，核心依赖如下：

| 类别 | 依赖 |
|---|---|
| 窗口 / 图形数学 / 加载 | GLFW、glad、glm、stb |
| 原生编辑器 UI | Dear ImGui、ImGuizmo、Font Awesome |
| 2D / 3D 物理 | Box2D 3.1、Jolt Physics 5.5（Bare2D 为仓库内自研实现） |
| 音频 | OpenAL Soft |
| Vulkan | Vulkan-Headers、Vulkan Memory Allocator (VMA)、SPIRV-Cross、shaderc |
| D3D12 | D3D12 Memory Allocator |
| 序列化 / 日志 / 文本 | nlohmann/json、yaml-cpp、spdlog、FreeType |
| 性能剖析 / 测试 | Tracy、GoogleTest |

具体版本以子模块提交与 `third_party/` 目录为准；许可证信息见各子模块内的 LICENSE 文件。

## 开发约定与状态

- 项目使用 `master` 为主干；`engine/Core/ECS/` 中的 ECS 相关实现仍为实验性能力，当前主干以 `GameObject` + `Component` 模型与 Nova 编辑器为主。
- 新增或修改行为必须配备可复现测试；禁止占位、伪造数据或未接线功能进入主干。
- 原生 UI 文本统一使用 `TextCatalog` 并保持零 Emoji；布局遵循 `docs/ui-spec/` 契约。
- 跨语言边界（EditorBridge、EngineAgent ABI）保持 POD 契约与结构尺寸静态断言；ABI 变更采用增量版本化。
- 项目当前不提供稳定发布 API；交付范围与已知缺口以 `docs/` 台账和 [docs/Project-Gap-Register.md](docs/Project-Gap-Register.md) 为准，不在本 README 中维护变更日志。

## 许可证

本项目采用 **MIT License**，详见 [LICENSE.txt](LICENSE.txt)。

项目仍处于实验阶段，不保证适用性与稳定性，请谨慎评估后使用。

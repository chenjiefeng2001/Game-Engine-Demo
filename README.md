# <span class="material-symbols-outlined">sports_esports</span> Game Engine Demo

<p align="center">
  <h3 align="center">一个模块化游戏引擎演示项目 · 技术验证与原型开发</h3>
  <p align="center">
    <a href="#快速开始">快速开始</a>
    ·
    <a href="#引擎架构">引擎架构</a>
    ·
    <a href="#模块详解">模块详解</a>
    ·
    <a href="#沙盒示例">沙盒示例</a>
    ·
    <a href="#分支策略">分支策略</a>
    ·
    <a href="#构建说明">构建说明</a>
    ·
    <a href="#许可证">许可证</a>
    <br />
    <br />
    <img src="https://img.shields.io/badge/C%2B%2B-20-blue" alt="C++20"/>
    <img src="https://img.shields.io/badge/status-experimental-red" alt="status: experimental"/>
    <img src="https://img.shields.io/badge/license-MIT-blue" alt="license: MIT"/>
    <img src="https://img.shields.io/badge/OpenGL-4.6-green" alt="OpenGL 4.6"/>
    <img src="https://img.shields.io/badge/Vulkan-1.3-purple" alt="Vulkan 1.3"/>
    <img src="https://img.shields.io/badge/Box2D-3.1-orange" alt="Box2D 3.1"/>
    <img src="https://img.shields.io/badge/Jolt%20Physics-5.5-brightgreen" alt="Jolt Physics 5.5"/>
    <img src="https://img.shields.io/badge/OpenAL--Soft-latest-lightgrey" alt="OpenAL Soft"/>
    <img src="https://img.shields.io/badge/Dear%20ImGui-1.92-cyan" alt="Dear ImGui 1.92"/>
  </p>
</p>

---

## <span class="material-symbols-outlined">menu_book</span> 项目简介

**Game Engine Demo** 是一个实验性的模块化游戏引擎演示项目，使用 **C++20** 标准开发。项目采用分层解耦架构，通过纯虚接口层（RHI 风格）将核心逻辑与具体实现分离，已集成：

- **OpenGL 4.6** 渲染（2D 精灵批处理 + 3D 光照管线 + 延迟渲染 / SSAO）
- **Vulkan 1.3** 渲染后端（Dynamic Rendering / VMA / Bindless Descriptor；详见
  `docs/Handoff-Vulkan-Headless-GPU-Verification.md`，不宣称百分比完成度）
- **D3D12** 渲染后端（独立分支线上迭代，未作为日常迭代重心）
- **Jolt Physics 5.5** 3D 物理引擎（多线程 JobSystem 适配，v4.0-v7.0 迭代）
- **Box2D 3.1** 2D 物理模拟（刚体、碰撞、关节）
- **Bare2D** 纯 CPU 2D 物理引擎（自制，1302 行完整物理管线）
- **动画系统**（骨骼蒙皮、混合树、IK、动画状态机、重定向）
- **glTF/FBX 资产管线**（蒙皮/动画/morph/顶点色/双 UV 集；PBR 材质覆盖 KHR_texture_transform、specular、ior、emissive_strength、clearcoat、sheen、anisotropy、iridescence、transmission+volume、pbrSpecGloss、unlit、doubleSided；FBX 逐键插值与内嵌媒体）
- **Nova 编辑器 3D 视口**（相机/拾取/Gizmo、蒙皮姿势预览与时间轴、网格编辑（含多对象 Join 合并、Origin to Geometry/3D Cursor、Apply Transform to Mesh/Reset Transform）：元素选择、拖拽/轴向手柄、元素排序（顶点/面按轴向、面按材质）、拓扑删除/逐面挤出/面区域共享顶点挤出/面区域内插 Inset Region/Loop 平滑细分/旋转成型 Spin/螺旋成型 Screw/顶点撕裂分割 Rip/Split/合并到活动顶点/分离选中面/边分裂/翻转三角边/平滑与平直着色/锐边边分离 Edge Split/倒角/内插/环切/补洞/桥接/Poke/实体化/凸包 Convex Hull/平面切割封口/平面二分切割保留两侧/镜像/阵列/径向阵列/扰动/剪切/膨胀、边界/非流形/孤立点/锐边/关联共面片/法线/面积/内部面选择过滤/最短顶点路径选择、三轴/枢轴感知旋转缩放、To Sphere、吸附到 3D 游标、表面射线/最近点/顶点吸附、屏幕矩形/圆形/套索框选子元素（Alt+拖拽圆形、Shift+Alt 拖拽套索）、网格清理（焊接/退化面/重复面/孤立点/聚类减面/松散部件拆分与保留最大件/松散部件分离为独立对象/按材质分离为独立对象）、网格拓扑/流形/绕序/面积/体积统计、Twist/Taper/Bend 变形/程序化 Displace 置换、网格比例编辑、对象落地/场景表面落地/网格吸附/选中吸附到活动对象、修改器栈（含细分曲面/Cast 球化/Shear 剪切/Screw 螺旋）参数编辑与 JSON 持久化、扩展修改器栈、撤销栈、写回资产）
- **DCC 3D 创作工具链**（9.404–9.443，纯引擎层逻辑 + 可停靠 ImGui 面板）：
  - 共享基础：`EditorCanvas2D` 平移/缩放/网格/框选/命中、`EditorIncrementalTransaction` 稀疏增量事务、`EditorSurfaceBrush` 射线表面笔刷
  - UV 编辑器：平面/盒/柱/球面投影、展开/平均岛缩放/打包、选择（含 More/Less 扩展收缩）/变换/固定/稀疏撤销、诊断与热力图、布局对齐/分布/拉直/翻转/90° 旋转、可停靠面板
  - 材质节点图：19 类节点、类型端口、环检测/校验、CPU 与 GLSL 330 编译、球体预览、JSON/剪贴板序列化、有界撤销、目录搜索、DAG 自动布局、对齐分布、可停靠面板
  - 动画时间线：多轨关键帧、选择与有界撤销、关键帧/轨道剪贴板复制粘贴与复制/删除、轨道上下移排序、帧率帧网格步进/吸附、插值采样、自动/线性/阶梯/自由切线、逐关键帧切线模式与自由切线手柄、可撤销全轨切线预设、标记/范围/事件编辑与撤销（含标记移动/重命名、范围改写）、轨道裁剪/拆分与重定时/反转/量化/精简命令、姿势与分层混合、JSON 序列化、可停靠面板
  - 绑定与蒙皮：骨骼层级与重父校验、骨骼重命名、权重文档与自动绑定、权重笔刷、镜像/传递/清理/平滑、诊断与热力图、序列化与姿势变形、矩阵 TRS/绑定/姿势/蒙皮矩阵求值与加权 LBS 变形、姿势复制/粘贴/镜像、运行时 Skeleton 桥接、可停靠面板
  - 雕刻：雕刻网格与法线/边界、Draw/Inflate/Smooth/Pinch/Flatten/Grab/Clay/Scrape/Mask/Crease 笔刷、负强度反向雕刻（Draw 内凹/Pinch 外扩/Mask 擦除）、衰减曲线、多轴镜像对称、笔触/遮罩（含反向/模糊）、合成与平滑、诊断/序列化、可停靠面板
- **OpenAL Soft** 3D 空间音频
- **Dear ImGui + ImGuizmo** 编辑器界面
- **nlohmann/json** 场景序列化
- **Tracy** 性能剖析
- **FreeType** 字体渲染

> <span class="material-symbols-outlined">warning</span> 该项目仍处于快速迭代阶段，API 可能发生破坏性变化，不建议直接用于正式项目。

---

## <span class="material-symbols-outlined">rocket_launch</span> 快速开始

### 环境要求

| 依赖 | 版本 |
|------|------|
| CMake | ≥ 3.20 |
| 编译器 | MSVC 2022 (Visual Studio 17) / GCC 12+ / Clang 16+ |
| C++ 标准 | C++20 或更高 |
| Vulkan SDK | 可选（构建 Vulkan 后端时需要） |

### Windows 构建

```powershell
# 克隆仓库（含子模块）
git clone --recursive https://github.com/chenjiefeng2001/game-engine-demo.git
cd game-engine-demo

# 如果已克隆但未拉取子模块：
# git submodule update --init --recursive

# 配置项目（使用 Visual Studio 2022）
cmake -B build -G "Visual Studio 17 2022"

# 构建引擎核心库
cmake --build build --target EngineCore --config Release

# 构建并运行沙盒示例
cmake --build build --target AudioPhysicsSandbox --config Release
./build/sandbox/AudioPhysicsSandbox/Release/AudioPhysicsSandbox.exe

# 构建并运行编辑器演示
cmake --build build --target EditorDemo --config Release
./build/sandbox/EditorDemo/Release/EditorDemo.exe

# 运行编辑器与 3D 创作回归
ctest --test-dir build -C Release -R "test_viewport_gizmo|test_editor_layout" --output-on-failure
```

### Linux / macOS 构建

```bash
git clone https://github.com/chenjiefeng2001/game-engine-demo.git
cd game-engine-demo
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target AudioPhysicsSandbox
./build/sandbox/AudioPhysicsSandbox/AudioPhysicsSandbox
```

---

## <span class="material-symbols-outlined">architecture</span> 引擎架构

```
┌──────────────────────────────────────────────────────────────────────────┐
│                          Sandbox Layer                                   │
│  (沙盒示例, 直接使用引擎 API 构建场景和游戏逻辑)                          │
├──────────────────────────────────────────────────────────────────────────┤
│                           Engine API                                     │
│  IGraphicsFactory · IWindow · IRenderContext · IPhysicsWorld             │
│  IPhysicsWorld3D · IP hysicsDebugDraw · IAudioEngine · Scene            │
│  GameObject · Component · JobSystem · SubsystemManager · EventBus        │
├──────────────┬──────────────┬──────────────┬─────────────────────────────┤
│  OpenGL      │  Vulkan      │  Box2D 3.1   │  Jolt Physics v5.5          │
│  Backend     │  Backend     │  Backend     │  v4.0: 碰撞管道/四元数      │
│  GL46CmdList │  VkDevice    │  Box2DPhysWld│  v5.0: TLS無鎖/SetShape     │
│  GL46SwapChn │  VkCmdList   │  Box2DPhysBd │  v6.0: CharacterController  │
│  GL46Device  │  VkSwapChain │  Box2DJoint  │  v6.0: Joint3D 系统        │
│  OpenGLShader│  VkPSO       │  PhysicsDebug│  v7.0: 關節生命週期/Collision│
│  OpenGLTex   │  BindlessDesc│  Draw        │  Listener/ CCT 固定步進     │
│  GLResources │  VMA+VkPSOCch│  Bare2D      │  JoltDebugRenderer(TLS)    │
│              │              │  (自製物理)   │  LockFreeEventQueue(MPSC)  │
├──────────────┴──────────────┴──────────────┴─────────────────────────────┤
│  Animation                 │  Rendering / RHI                            │
│  Skeleton · SkinnedMesh    │  SceneRenderer · RenderQueue                │
│  AnimationController       │  AntiAliasing · BufferVisualization         │
│  AnimationBlend · BlendTree│  GeometryDebug · HelperToggles              │
│  IK · ConstraintSolver     │  PrimitiveBatch / IPrimitiveBatch           │
│  AnimationRetarget         │  PhysicsLayers · LockFreeEventQueue         │
│  AnimStateMachine          │  FixedTimestepAccumulator                   │
│  TransformSystem           │  PhysicsSyncSystem (三級同步)              │
├────────────────────────────┴─────────────────────────────────────────────┤
│  Physics PAL (Physics Abstraction Layer — v4.0-v7.0)                    │
│  2D: IPhysicsWorld · IPhysicsBody · IJoint · IForceGenerator           │
│  3D: IPhysicsWorld3D · IPhysicsBody3D · IJoint3D · ICharacterController│
│  Batch API: BatchSetKinematicTargets / BatchGetTransforms              │
│  ECS: Joint3DComponent · CollisionListenerComponent · PhysicsSyncSystem│
│  Data: PhysicsDefs · PhysicsDefs3D · PhysicsLayers · PhysicsMaterial   │
│  Events: LockFreeEventQueue (MPSC) · ContactListenerImpl (BodyID-only)│
│  Debug: IPhysicsDebugDraw · IPhysicsDebugDraw3D · JoltDebugRenderer   │
├──────────────────────────────────────────────────────────────────────────┤
│  Debug                       │  Editor                                  │
│  CrashHandler · StackTrace   │  EngineEditor                            │
│  ScreenshotCapture           │  MainMenuBar · Toolbar                   │
│  CrashContext                │  Viewport · ContentBrowser                │
│  Profiler · MemoryTracker    │  AssetBrowser · DepGraph                 │
│  ConsoleVariableRegistry     │  SceneHierarchy · Inspector              │
│                              │  ConsolePanel · PerformanceWindow        │
│                              │  MemoryPanel · UV Editor                 │
│                              │  Material Graph · Animation Timeline     │
│                              │  Rig and Skin · Sculpt                   │
├──────────────────────────────┴──────────────────────────────────────────┤
│                       Third Party Libraries                              │
│  GLFW · glad · glm · Box2D · JoltPhysics · OpenAL Soft · stb           │
│  imgui · imguizmo · nlohmann/json · spdlog · freetype · tracy          │
│  yaml-cpp · VMA · SPIRV-Cross · shaderc                                 │
└──────────────────────────────────────────────────────────────────────────┘
```

### 设计原则

- **接口与实现分离** — 核心层只依赖纯虚接口（`IPhysicsWorld`、`IPhysicsWorld3D`、`IAudioEngine` 等），实现层在编译时注入
- **多后端架构** — 同时支持 OpenGL 4.6 和 Vulkan 1.3 渲染后端，物理层支持 Box2D (2D)、Bare2D (自製) 和 Jolt Physics (3D)
- **工厂模式** — 通过 `IGraphicsFactory` 统一创建窗口、上下文、着色器、精灵批处理等资源
- **组件化** — `GameObject` 通过 `TransformComponent`、`SpriteComponent`、`PhysicsComponent`、`AudioSourceComponent` 等组合行为
- **SubsystemManager** — 管理所有子系统初始化和关闭的生命周期，支持阶段式启动
- **混合驱动调度** — 每个子系统可独立声明更新策略（可变步长/固定步长/限频/事件驱动/手动），由 `Application` 统一调度
- **JobSystem** — 基于线程池的任务级并行调度，支持 `ParallelFor` 和 `Wait()` 工作窃取；Jolt Physics 通过 `JoltJobSystemAdapter` 接入
- **注册式序列化** — 组件在静态初始化期自动注册到 `JsonSerializer`，新增组件无需修改序列化器代码
- **RAII 资源管理** — 使用 `shared_ptr` / 智能指针管理 OpenGL 纹理、OpenAL 缓冲区和物理体的生命周期
- **ECS 架构（实验性）** — 在 `ECS` 分支上提供 Archetype-based ECS（EntityManager + Chunk + Archetype + ECB + Query）
- **Physics PAL** — 纯虚接口隔离物理引擎，不暴露 Box2D/Jolt/PhysX 类型，支持运行时后端切换

---

## <span class="material-symbols-outlined">inventory_2</span> 模块详解

### <span class="material-symbols-outlined">image</span> 渲染系统 — OpenGL 4.6

| 组件 | 说明 |
|------|------|
| `OpenGLContext` | OpenGL 上下文封装，管理视口和清除状态 |
| `OpenGLGraphicsFactory` | 工厂实现，创建窗口/着色器/纹理/批处理器 |
| `OpenGLSpriteBatch` | 2D 精灵批处理渲染器 |
| `OpenGLShader` | GLSL 着色器编译与链接（支持多阶段：顶点/几何/细分/片元） |
| `OpenGLTexture` | OpenGL 纹理对象管理 |
| `GLVertexBuffer` / `GLIndexBuffer` / `GLVertexArray` | GPU 几何数据封装 |
| `OrthographicCamera` | 正交投影相机，支持缩放和移动 |
| `Shader` / `Texture` / `VertexBuffer` / `IndexBuffer` / `VertexArray` | 渲染资源抽象接口 |
| `ISpriteBatch` / `IPrimitiveBatch` | 批处理抽象接口（精灵 + 图元） |
| `TextureManager` | 纹理缓存管理器，自动去重 |

### <span class="material-symbols-outlined">image</span> 渲染系统 — Vulkan 1.3

> **状态**：<span class="material-symbols-outlined">check_circle</span> 离屏三角形**像素断言已通过**
> （`centre pixel = 64 128 191 255`，WSL + lavapipe 实测）。
> 根因是 `frontFace` 绕序与 `cullMode` 不匹配，导致几何被整体剔除而画面只剩 clear；
> 另有两处真实但非根因的缺陷（动态视口未设置、`att.clearValue` 未赋值）同期修复。
> 尚未绘制带顶点缓冲的几何 —— `GraphicsPSODesc` 仍无顶点输入契约。
> 详见 `docs/Handoff-Vulkan-Headless-GPU-Verification.md`。

| 组件 | 说明 |
|------|------|
| `VulkanDevice` | Vulkan 设备封装（VkInstance / VkPhysicalDevice / VkDevice / VMA）。直连 `vulkan-1`，**未使用 Volk** |
| `VulkanCommandList` | Vulkan 命令列表（Begin / End / Draw / DrawIndexed / Barrier / Viewport / Scissor / **BeginRendering** / **EndRendering**） |
| `VulkanSwapChain` | 交换链（**AcquireNextImage** / Present / Resize / FrameInFlight 三帧飞行） |
| `VulkanPipelineState` | 管线状态（SPIR-V 反射 + Dynamic Rendering + PSO Factory） |
| `VulkanPipelineLayoutCache` | PipelineLayout 缓存（SPIRV-Cross 反射 UBO / Sampler / SSBO / PushConstant） |
| `BindlessAllocator` | Bindless Descriptor Indexing（4096 binding，UpdateAfterBind，VariableDescriptorCount） |
| `VulkanBuffer` | VMA Buffer（Vertex / Index / Uniform / Storage） |
| `VulkanTexture` | VMA Image + image view；`mipLevels` 目前固定为 1 |
| `VulkanQueue` | 命令队列（Graphics / Compute） |
| `VulkanFrameResource` | 每帧资源（Fence / Semaphore / CommandPool / DynamicUBO） |
| `VulkanLoader` | **空壳**：直接链接 `vulkan-1`，`Initialize`/`LoadInstance`/`LoadDevice` 均不做函数解析 |
| `ShaderRegistry` | 运行时着色器注册表（StringID → SPIR-V）；`CreateGraphicsPSO` 经它解析着色器 |
| `VulkanOffscreenTarget` | 独立离屏目标（自有image/view 与一次性命令缓冲）；**仅被 sandbox 测试使用** |
| `PSOCache` | PSO 去重缓存（64-bit hash，线程安全 Find / Store） |
| `DescriptorRingBuffer` | 描述符环缓冲区（支持多帧飞行） |
| `GPUProfiler` | GPU 性能剖析（Timestamp Query） |

### <span class="material-symbols-outlined">view_in_ar</span> 物理系统 — 2D (Box2D + Bare2D)

| 组件 | 说明 |
|------|------|
| `IPhysicsWorld` | 2D 物理世界抽象接口 |
| `IPhysicsBody` | 刚体抽象接口 |
| `IJoint` | 关节抽象接口（支持鼠标/距离/旋转/滑动/焊接/轮式/弹簧关节） |
| `IForceGenerator` | 力发生器抽象（重力/空气阻力） |
| `Box2DPhysicsWorld` | Box2D 3.1 物理世界封装 |
| `Box2DPhysicsBody` | Box2D 刚体封装 |
| `Bare2DPhysicsWorld` | 纯 CPU 2D 物理世界（完整 SAT + Sequential Impulse + CCD） |
| `Bare2DPhysicsBody` | 自制 2D 刚体（多 Fixture / 力累加器 / 休眠 / 插值） |
| `PhysicsComponent` | 可挂载到 GameObject 的物理组件 |
| `PhysicsDefs` | 纯数据结构（BodyDef/ShapeDef/JointDef/ContactManifold/CollisionLayers） |

### <span class="material-symbols-outlined">view_in_ar</span> 物理系统 — 3D (Jolt Physics) — v4.0 至 v7.0 迭代

| 版本 | 核心改进 | 文件 |
|------|----------|------|
| **v4.0** | 四元数内部存储 + 碰撞安全管道 + Batch API + Collider Dirty | `TransformComponent` / `LockFreeEventQueue` / `IPhysicsWorld3D` |
| **v5.0** | TLS 无锁 DebugRenderer + SetShape 惯性张量重算 + 3 hotspot fix | `JoltDebugRenderer` (TLS) / `JoltPhysicsBody::SetShape` |
| **v6.0** | CharacterController + 6 种 3D 关节 + ECS 绑定 + CollisionListener | `JoltCharacterController3D` / `JoltJoint3D` / `Joint3DComponent` |
| **v7.0** | 关节生命周期（延迟创建+级联销毁）+ CCT 固定步进 + 碰撞路由 | `PhysicsSyncSystem` (v7.0) |

**当前接口与组件概览：**

| 组件 | 说明 |
|------|------|
| `IPhysicsWorld3D` | 3D 物理世界抽象接口（Init / Step / CreateBody / RayCast / Query） |
| `IPhysicsBody3D` | 3D 刚体抽象接口（变换/运动/力/冲量/SetShape/碰撞过滤/休眠） |
| `IJoint3D` | 3D 关节抽象接口（Hinge/Slider/Ball/Fixed/Distance/Spring/SixDOF） |
| `ICharacterController3D` | 虚拟角色控制器接口（基于 JPH::CharacterVirtual） |
| `IPhysicsDebugDraw3D` | 3D 调试绘制接口（Line/Sphere/Box/Capsule/Text/Axes） |
| `JoltPhysicsWorld` | Jolt Physics 5.5 实现（BodyLock 安全管道，6 种 Joint 创建） |
| `JoltPhysicsBody` | Jolt Body 封装（GetRotationQuat/SetShape/SetCollisionFilter） |
| `JoltJoint3D` | 6 种 JPH 约束封装（SetLimits/EnableMotor/GetCurrentAngle） |
| `JoltCharacterController3D` | CharacterVirtual::ExtendedUpdate 完整封装（爬坡/爬楼梯） |
| `JoltDebugRenderer` | TLS 无锁 DebugRenderer（16 线程独立 Buffer，无 hash 碰撞） |
| `JoltJobSystemAdapter` | JPH::JobSystem → Engine::JobSystem 适配 |
| `JoltContactListener` | Jolt → Engine 碰撞回调桥接（BodyID-only 安全管道） |
| `LockFreeEventQueue` | MPSC 无锁碰撞事件队列（CAS 原子对齐，只传 BodyID 不传指针） |
| `FixedTimestepAccumulator` | 固定步长累加器（防螺旋式死亡，渲染插值 alpha） |
| `PhysicsSyncSystem` | 三级同步管线（ECS→Physics→Step→Physics→ECS + 关节管理） |
| `PhysicsSystemManager` | 统一管理 2D + 3D 物理世界 + BackendType 枚举 |

**支持的回调：**
- **碰撞开始 / 结束 / 持续** `SetContactBegin/End/PersistCallback` — 带 BodyID 安全路由
- **碰撞滤波** `SetContactPreSolveCallback` — 运行时控制碰撞
- **ECS 碰撞监听** `CollisionListenerComponent` — OnCollisionEnter/Exit 回调

### <span class="material-symbols-outlined">volume_up</span> 音频系统 (`Engine::OpenAL`)

| 组件 | 说明 |
|------|------|
| `IAudioEngine` | 音频引擎抽象接口 |
| `IAudioSource` | 3D 音源抽象接口 |
| `IAudioBuffer` | 音频缓冲区抽象接口 |
| `OpenALAudioEngine` | OpenAL Soft 引擎封装 |
| `OpenALAudioSource` | OpenAL 音源封装 |
| `OpenALAudioBuffer` | OpenAL 缓冲区封装 |
| `AudioClip` | 高层音频资源类（加载文件/内存 → 自动解码 → 上传 OpenAL） |
| `AudioClipManager` | 音频剪辑缓存管理器 |
| `AudioSourceComponent` | 可挂载到 GameObject 的音频源组件 |
| `AudioSystem` | 便捷工具 — `PlayOneShot` / `UpdateOneShots` 一次性音效播放 |
| `AudioLoader` | WAV/OGG 文件解码器 |
| `Listener` | OpenAL 听者参数管理 |

支持的音频格式：`.wav`、`.ogg`（通过 stb_vorbis 解码）

### <span class="material-symbols-outlined">sports_esports</span> 输入系统

| 组件 | 说明 |
|------|------|
| `IWindow` | 窗口抽象接口 |
| `Input` | 输入状态查询（键盘/鼠标） |
| `InputManager` | 输入动作系统（按键映射与事件绑定） |
| `GlfwWindow` | GLFW 窗口实现（支持事件回调、窗口缩放自适应、输入抢占） |
| `GlfwInput` | GLFW 输入轮询实现 |

### <span class="material-symbols-outlined">movie</span> 场景与游戏对象

| 组件 | 说明 |
|------|------|
| `Scene` | 场景管理容器，维护游戏对象列表与更新/渲染遍历 |
| `GameObject` | 游戏对象基类，持有 Transform/Sprite/Physics 组件，支持 `ForEachComponent` |
| `Component` | 组件基类，提供 `Serialize`/`Deserialize` 虚方法供序列化 |
| `TransformComponent` | 位置/四元数旋转/缩放组件（v4.0: 内部 Quat，避免万向锁） |
| `TransformSystem` | 版本号驱动的线性批处理世界矩阵更新（Lazy Validation，O(N) 单次扫描） |
| `SpriteComponent` | 精灵渲染组件，支持 JSON 序列化 |
| `PhysicsComponent` | 物理组件（连接 GameObject 与 IPhysicsBody），支持 JSON 序列化 |
| `AudioSourceComponent` | 音频源组件（可挂载到 GameObject） |

### <span class="material-symbols-outlined">extension</span> Core 基础设施

| 组件 | 说明 |
|------|------|
| `Application` | 引擎应用基类，管理主循环、子系统生命周期、UI 集成 |
| `SubsystemManager` | 子系统管理器，支持阶段式启动/关闭 |
| `SubsystemConfig` | 子系统更新策略配置（可变/固定/限频/事件驱动/手动） |
| `JobSystem` | 线程池任务级并行调度，支持 `ParallelFor` 和 `Wait()` 工作窃取 |
| `FileSystem` | 跨平台文件系统抽象，支持 VFS 挂载点、异步 I/O、目录扫描 |
| `AsyncStream` | 异步文件流，支持分块读取、流式加载和后台预取 |
| `FileStream` | 文件流包装器，将 VFS 适配为 stb_image/stb_vorbis 等库的回调 |
| `Config` | JSON 配置系统，支持 section.key 组织、默认模板和恢复 |
| `EngineSettings` | 引擎全局设置 |
| `UserSettings` | 用户自定义设置 |
| `Log` | 日志系统（基于 spdlog） |
| `MenuManager` | 菜单管理器 |
| `Time` | 时间管理 |
| `IGraphicsFactory` | 图形工厂抽象接口 |
| `IUIManager` | UI 管理器接口 |
| `IRenderContext` | 渲染上下文接口 |
| `EventBus` | 类型安全的发布-订阅事件总线（支持 ECS 集成事件） |

### <span class="material-symbols-outlined">inventory_2</span> 资源管理系统

| 组件 | 说明 |
|------|------|
| `ResourceManager` | 统一资源管理器，模板方法 `Load<T>()` 自动匹配，引用计数管理 |
| `Resource` | 资源基类 |
| `ResourceRegistry` | 资源类型注册表 |
| `ResourceGUID` | 资源全局唯一标识 |
| `ResourcePoolAllocator` | 资源池分配器 |
| `AssetDatabase` | 资产数据库 |
| `AssetRegistry` | 资产注册表（GUID 驱动，支持 .physmat 材质预留） |
| `AssetPipeline` | 资产处理管线 |
| `SceneSerializer` | 场景序列化器（支持 yaml-cpp） |
| `AsyncLoadData` | 异步加载数据结构 |
| `FileWatcher` | 文件变更监视器，后台轮询 mtime，支持资源热加载 |

### <span class="material-symbols-outlined">theater_comedy</span> 动画系统 (`Engine::Animation`)

| 组件 | 说明 |
|------|------|
| `Skeleton` | 骨骼数据结构，维护骨骼层级和绑定姿势 |
| `SkinnedMesh` | 蒙皮网格，支持线性混合蒙皮（LBS） |
| `SkinningComponent` | 可挂载到 GameObject 的蒙皮组件 |
| `Bone` | 骨骼节点，支持本地/模型空间变换 |
| `AnimationController` | 动画控制器，管理动画播放与过渡 |
| `AnimationInstance` | 动画实例，管理单条动画的播放状态 |
| `AnimationClip` → `AnimationResource` | 动画资源（关键帧数据） |
| `AnimationTrack` | 动画轨道（位置/旋转/缩放通道） |
| `AnimationPose` | 动画姿势（骨骼局部变换集合） |
| `AnimationBlend` | 动画混合（线性/叠加混合） |
| `BlendTree` | 混合树节点系统 |
| `BlendSpace1D` / `BlendSpace2D` | 混合空间（1D/2D 参数化混合） |
| `AnimStateMachine` | 动画状态机（状态转换与条件） |
| `AnimationLayer` | 动画分层（基础层/覆盖层） |
| `AnimationBatch` | 动画批处理，GPU 蒙皮优化 |
| `AnimationCompression` | 动画压缩（关键帧降采样/量化） |
| `AnimationGlobalTimeline` | 全局动画时间线管理 |
| `AnimationLocalTimeline` | 局部动画时间线 |
| `AnimationManager` | 动画管理器，统一更新与调度 |
| `AnimationPipeline` | 动画管线（采样→混合→IK→提交） |
| `AnimationRetarget` | 动画重定向（不同骨骼间的动画映射） |
| `IK` | 反向动力学（Two-Bone IK / FABRIK） |
| `Constraint` | 约束基类 |
| `ConstraintSolver` | 约束求解器 |
| `ConstraintTarget` | 约束目标 |
| `Locator` | 定位器（用于挂载点 / 附着点） |
| `BlendMask` | 混合遮罩（控制每根骨骼的混合权重） |

### <span class="material-symbols-outlined">desktop_windows</span> RHI / Rendering 层

| 组件 | 说明 |
|------|------|
| `IRHIDevice` | 渲染硬件设备抽象（CreateBuffer/CreateTexture/CreatePSO/CreateSwapChain） |
| `IRHICommandList` | 命令列表抽象（Begin/End/Draw/Barrier/Bind/**BeginRendering**/**EndRendering**）。渲染作用域默认空操作，立即模式后端（OpenGL）无需覆盖 |
| `IRHICommandQueue` | 命令队列抽象（ExecuteCommandLists/WaitIdle） |
| `IRHISwapChain` | 交换链抽象（Present/Resize/GetBackBuffer） |
| `RHIDeviceFactory` | 后端 → `IRHIDevice` 的创建入口（`CreateRHIDevice`）。`RHIWindow` 尚不持有设备，该路径仍未接入引擎运行时 |
| `IRHIBuffer` / `IRHITexture` / `IRHIPipelineState` | 渲染资源抽象 |
| `PSOCache` | 全局 PSO 去重缓存，64-bit hash，线程安全 |
| `SceneRenderer` | 场景渲染器 — 管理渲染队列和 pass 执行 |
| `RenderQueue` | 渲染队列 — 排序/剔除/提交 |
| `DynamicUBOAllocator` | 动态 Uniform Buffer 分配器 |
| `AntiAliasingConfig` / `AntiAliasingCaps` / `AntiAliasingTypes` | 抗锯齿配置与能力查询 |
| `BufferVisualization` | 缓冲区可视化调试工具 |
| `GeometryDebug` | 几何调试绘制 |
| `HelperToggles` | 辅助调试开关 |
| `ComputeCullingPass` | GPU Drivan 可见性剔除计算 Pass |
| `IDBufferPass` | 延迟渲染 ID Buffer Pass |

### <span class="material-symbols-outlined">palette</span> DCC 3D 创作与对齐工具链（9.404–9.443）

全部创作能力以“纯逻辑头文件优先 + 可停靠 ImGui 面板”的方式实现：核心算法、数据模型、校验、序列化与撤销均位于引擎层，面板只负责交互与绘制。所有失败路径保持 Fail-Closed（不修改已有状态/输出、错误提示可见），UI 标签使用纯 ASCII、显式表格布局，且面板接入 `PanelVisibility`、`MainMenuBar`、`EditorLayoutSpec` 与 `EngineEditor::SyncPanelVisibility` 双向可见性同步；支持与视口选中对象联动（UV / Material Graph / Animation Timeline / Rig and Skin / Sculpt），并暴露只读 `SelectedName()` 供测试与外部查询。

#### 编译期优化（9.545）

面向 CI `Build` 耗时（占 job 65%–81%）的结构性优化，不改变编辑器行为：

| 优化 | 说明 |
|------|------|
| `nlohmann/json_fwd.hpp` | 随仓库提供的自包含前向声明头（与 json.hpp 3.11.3 的 ABI 宏/命名空间完全一致），无需解析 944 KB 的 json.hpp |
| `Component.h` 去 json 重依赖 | 组件基类仅前向声明 `nlohmann::json`；`LightComponent` / `LightProbeComponent` / `MeshComponent` / `MeshRendererComponent` 的内联序列化实现移入 `ComponentSerialization.cpp`，公共组件头不再拉入 json.hpp |
| 显式包含清理 | `ContentAsset.h` 删除未使用的 json 包含，`Serializer.h` / `ViewportSerializer.h` 改用 json_fwd，所有真正使用 json 的 .cpp 补上显式 `#include <nlohmann/json.hpp>` |
| EngineCore PCH 扩容 | `Engine/PCH.h` 预热 `Types.h`、`Log.h`、`MathTypes.h`、`ResourceGUID.h`、`Component.h`、`GameObject.h`、`Scene.h`、json、glm，约 315 个 EngineCore TU 不再逐个解析公共头图 |
| `EngineVendor` 独立目标 | SPIRV-Cross 10 个源 + D3D12MA 移出 EngineCore 到独立静态库：不加载 EngineCore PCH，非 Debug 构建以 `/O1`（GCC/Clang `-O1`）且静默警告编译 |
| EditorBridge PCH | `bridge/PCH.h` 预热 json/Scene/GameObject + STL，6 个 bridge TU 共享一次解析 |
| 测试 PCH | `tests/test_pch.h`（gtest + glm + json + STL，刻意保持 engine-free 避免名字二义）自动注入到 ≥3 个源文件的测试目标；单/双源 target 不摊薄 PCH，不启用 |
| `test_viewport_gizmo` 拆分 | 14,610 行单体源拆成 8 个子系统 TU（viewport / mesh_edit / uv / material_graph / animation / rig_sculpt / mesh_ops / panels）+ 共享 `test_viewport_gizmo_common.h`，并为该 target 预编译共享头；测试总数仍为 285 |
| CI 编译缓存 | Linux 构建 job 安装 `ccache` 并用 `actions/cache@v4` 持久化 `~/.cache/ccache`，通过 `CMAKE_C/CXX_COMPILER_LAUNCHER` 接入；平台已带 `sccache` 时优先使用，缺失时 fail-open 普通编译 |

#### 公共头文件依赖收敛（9.546，完整重构）

在 9.545 基础上把残留的公共头 JSON/面板耦合彻底拆开，**所有引擎公共头不再直接包含 `nlohmann/json.hpp`**（仅私有 `Engine/PCH.h` 与测试支持头保留预编译/测试用途）：

| 重构 | 说明 |
|------|------|
| `JsonValue` 封装 | 新增 `Engine/Core/JsonValue.h/.cpp`：pimpl 持有 `nlohmann::json`，公共头只需 `json_fwd.hpp`；提供深拷贝/移动、`is_*`/`contains`/`size`/`dump`/下标/`at`/`Raw`、标量与字符串构造/赋值/比较、显式实例化的 `get<T>()`（bool/整数/浮点/std::string），并精确复刻 nlohmann 花括号列表的对象/数组推导语义 |
| Prefab/场景值模型去 json | `PrefabComponentData::data`、`PrefabOverrideRecord::value`、`PrefabLocalComponentSnapshot::data`、`PrefabReconciliation*` 的 JSON 字段、`PrefabApplyRecord` 新旧元数据、`SerializedComponent::data` 全部改为 `JsonValue`，对应头文件改为 `json_fwd` + `JsonValue.h` |
| `Scene.h` 去 Prefab/JSON | `PrefabInstanceMetadata` 移至新头 `Engine/Core/Scene/PrefabInstanceMetadata.h`；`Scene` 的 prefab 实例表改为 `std::unique_ptr<Detail::ScenePrefabInstances>` pimpl（定义在 `Scene.cpp`）；拷贝构造/赋值保持原语义并在 .cpp 中显式实现；`Scene.h` 不再包含 `PrefabOverride.h` / `PrefabReconciliation.h` |
| `Config.h` pimpl | JSON 存储（`data`/`defaults`）移入 `Config.cpp` 的 `Config::Impl`；构造/析构/移动、`GetRaw()` 改为 .cpp 定义，`Config.h` 仅前向声明 `nlohmann::json` |
| `UndoSystem.h` 去 json | 命令快照字段改用 `JsonValue`；`SnapshotCommand` 的 `SetBeforeSnapshot` / `SetAfterSnapshot` / `SetApplyCallback` 移出头文件定义到 `UndoSystem.cpp`；头文件仅 `json_fwd` |
| 编辑器序列化头声明化 | `EditorAnimationTimelineSerialization.h`、`EditorMeshModifierSerialization.h`、`MaterialGraphSerialization.h`、`EditorRigSkinSerialization.h`、`EditorSculptSerialization.h` 只保留声明 + `json_fwd`，全部实现（含内部 Detail 辅助）移入 `engine/src/Editor/` 下对应 .cpp；面板头不再传递依赖这些实现，仅动画/材质面板 .cpp 按需包含 |
| `EngineEditor.h` pimpl | 全部面板/状态/回调成员收敛到 `EngineEditor::Impl`（定义于 `EngineEditor.cpp`）；头文件仅前向声明各面板类型 + 必要值类型，所有访问器/配置/选择/渲染注入方法移出头文件为 out-of-line 声明；`EngineEditor.cpp` 显式包含所需面板头 |
| `ViewportPanel.h` 减依赖 | 移除 `EditorCamera.h`、`EditorMeshCleanup/Components/Separation/Analysis/Join.h` 传递包含；前置声明 `EditorCamera`/`AlignmentUpdate`/`MeshCleanupOptions`/`MeshStatistics`；`GetCamera`/`SetCameraFlySpeed` 移入 `ViewportPanel.cpp`；.cpp 与测试按需显式包含 |

验证：全部 32 个测试目标与 36 个 sandbox 目标 Debug 构建通过；`test_viewport_gizmo` **285/285**、`test_editor_layout` **11/11**、`EditorDemo` 构建通过；额外回归 `test_bridge` 244/244、`test_content` 195 通过 + 1 跳过、`test_core` 138/138、`test_io` 262/262、`test_physics` 92/92、`test_gp01` 22/22、`test_assetimport` 291/291、`test_animation` 129/129、`test_debugdraw` 45/45。

#### 新一轮审计对齐（9.547）

审计对比主流 3D DCC 能力后补齐三处工作流缺口：

| 组件 | 说明 |
|------|------|
| `Sculpt/EditorSculptCompositing.h` · `SubdivideSculptMesh` | 雕刻网格 Loop 细分（multires 式提升分辨率）：共享边中点按确定顺序只建一次、边界/内部顶点标准 Loop 权重、中间点遮罩取端点平均（钳 0..1）、锁定取端点 OR、法线重算；1..3 次迭代与 250k 顶点 / 500k 三角保护，非法/非流形/退化输入 Fail-Closed 不改网格 |
| `Sculpt/SculptPanel.h/.cpp` · `SubdivideMesh` | 面板细分包装：成功后入撤销栈并可 Undo/Redo，失败不改网格/不写历史；工具栏新增 `##SculptSubdivideIterations` 输入与 `Subdivide Mesh` 按钮 |
| `Animation/EditorAnimationSampling.h` · `AdvanceEditorAnimationPlayhead` | 播放头推进纯函数：Once 到达 duration 置 reachedEnd 并停止、Loop 取模循环、PingPong 沿 direction 折返并在端点翻转并保留暂停/恢复方向；非有限/非正 dt/非法 duration/负播放头拒绝且不改输出 |
| `Animation/AnimationTimelinePanel.h/.cpp` · 播放传输 | `Playhead()`/`SetPlayhead()`/`IsPlaying()`/`TogglePlayback()`/`AdvancePlayback()`；OnImGui 播放时按 ImGui DeltaTime 推进，Once 到末尾重置/停止，循环与乒乓遵守 time 线设置；工具栏 `Play/Pause` 按钮；非法参数与零时长 Fail-Closed |
| `Rig/RigSkinPanel.h/.cpp` · `CleanupWeights` | `Clean Weights` 不再硬编码 0.01/4：新增 `CleanupWeights(minWeight, maxInfluences)`（校验非有限/负阈值与 1..4 影响数、文档有效，成功清理并归一化/清旧姿势求值，失败不改 Skin）；工具栏新增 Min/Max 输入 |

- 测试：`test_viewport_gizmo` 新增 3 个测试（`SculptPanel.SubdivideMeshAddsResolutionAndUndo`、`AnimationTimelinePanel.PlaybackTransport`、`RigSkinPanel.CleanupWeightsThresholdAndLimit`），总数 285→288；288/288 通过。

#### 新一轮审计对齐（9.548）

审计发现绑定的镜像/传递权重纯逻辑已有但面板未接线、时间线播放头只能手工输入时间而无标尺擦洗：

| 组件 | 说明 |
|------|------|
| `Rig/EditorSkinWeightOperations.h` · `BuildSkinWeightMirrorMap` | 按世界轴（0=X/1=Y/2=Z）与容差生成几何镜像顶点映射：每个顶点取轴反射位置容差内最近顶点（平局取最低索引），平面上的顶点映射自身，无匹配为 -1；非法文档/轴/非有限或非正容差拒绝且不改输出 |
| `Rig/RigSkinPanel.h/.cpp` · 权重镜像/剪贴板 | `MirrorWeights(axis, tolerance=1e-4)` 经几何镜像映射调用 `MirrorSkinWeights`（无自镜像对/非法参数/无效文档拒绝且不改 Skin，成功清旧姿势求值）；`CopyWeights()`/`PasteWeights()`/`HasWeightClipboard()` 经 `TransferSkinWeights` 复用纯传递逻辑（顶点数不匹配/无效拒绝，成功清旧姿势求值）；Skin 面板新增 Mirror Weights X/Y/Z、Copy Weights、Paste Weights 按钮 |
| `Animation/AnimationTimelinePanel.h/.cpp` · 标尺擦洗 | `SetPlayheadFromTimelineBar(localX, width)` 将时间线栏局部 X 映射到 `duration * clamp(localX, 0, width) / width`；非有限/宽度<=0/时长<=0 拒绝且不改播放头；Once 播放中拖到末尾停止播放；`DrawTimeline` 用 `InvisibleButton("##TimelineScrubBar")` 支持点击/拖拽实时擦洗 |

- 测试：`test_viewport_gizmo` 新增 2 个测试（`RigSkinPanel.MirrorAndCopyPasteWeights`、`AnimationTimelinePanel.TimelineBarScrubbing`），总数 288→290；290/290 通过。

#### 新一轮审计对齐（9.549）

审计发现材质图缺少程序化噪声节点、绑定面板姿势模式缺缩放与单骨复位入口：

| 组件 | 说明 |
|------|------|
| `MaterialGraph/MaterialGraph.h` · `Noise` / `Fract` 节点 | 新增 2 类节点（共 21 类）：`Noise`（Procedural，UV 可选输入 Vec2 → Value Float，默认 Scale values[0]=1.0）与 `Fract`（Math，In Vec4 → Result Vec4）；目录搜索、布局与序列化字符串名 `"Noise"` / `"Fract"` 自动纳入 |
| `MaterialGraph/MaterialGraphCompiler.h` · 确定性噪声与 Fract | `MaterialNoiseHash2D` / `MaterialValueNoise2D` 整数哈希 + smoothstep 插值值噪声（[0,1]，非有限/超范围输入 Safe 0）；CPU 求值与 GLSL 330 同步实现（GLSL 仅在含 Noise 节点时发射 `MgMaterialNoiseHash`/`MgMaterialValueNoise` helper）；Noise 未连接 UV 默认 `vUV`；`Fract` 输出各分量 `v - floor(v)`（GLSL `fract`） |
| `MaterialGraphPanel.h/.cpp` · Noise 参数检查器 | 选中 Noise 节点时显示 `Scale` 拖拽输入（经 `SetNodeValue` 校验并标记图编辑，失败显示 `Noise scale rejected.`） |
| `Rig/RigSkinPanel.h/.cpp` · 姿势缩放/单骨复位 | `ScaleBonePose(boneId, scaleFactor)` 对局部姿态 scale 分量相乘（拒绝非有限/零分量、未知骨与非法结果并恢复骨架，成功清旧姿势求值）；`ResetSelectedBonePose()` 将选中骨（无选中用根骨）localPose 恢复 bindLocal（空/无效骨架与未知选中骨拒绝，成功清旧姿势求值）；工具栏 Pose Scale 输入、Scale Bone 与 Reset Selected Pose 按钮 |

- 测试：`test_viewport_gizmo` 新增 2 个测试（`MaterialGraphCompiler.EvaluatesNoiseAndFractNodes`、`RigSkinPanel.ScaleBonePoseAndResetSelectedBone`），总数 290→292；292/292 通过。

#### 新一轮审计对齐（9.550）

审计发现雕刻分辨率降低/减面入口缺失、网格高级选择缺少可复现随机选择：

| 组件 | 说明 |
|------|------|
| `Sculpt/EditorSculptCompositing.h` · `DecimateSculptMesh` | 雕刻网格顶点聚类减面：按 `cellSize` 体素合并顶点到同格最低索引代表（代表保留位置、合并 mask 取平均钳 0..1、locked 取 OR），丢弃退化三角形、压缩未引用顶点、重建紧凑索引并重算法线；非法网格/非正或非有限 cellSize、无合并或结果无面均 Fail-Closed 不改网格 |
| `Sculpt/SculptPanel.h/.cpp` · `DecimateMesh` | 面板减面包裹：成功后入撤销并可 Undo/Redo，失败不改网格/不写历史；工具栏新增 `##SculptDecimateCellSize` 输入与 `Decimate Mesh` 按钮 |
| `EditorMeshSelectionTools.h` · `FindMeshRandomSelection` | 确定性种子随机选择（Vertex/Edge/Face，Object 拒绝）：候选 id 以稳定整数混合哈希判断是否低于 `fraction * 2^32`（同 seed 下小比例严格包含于大比例），fraction ∈ (0,1]、非法输入/空结果 Fail-Closed 不改输出，边 id 沿用首入射角 id 约定并排序去重 |
| `ViewportPanel` · `SelectMeshRandomElements` | 当前子元素模式随机选择包装（清空并填充子元素选择）；上下文菜单 Select Advanced 新增 Random 25%/50%/75% 入口 |

- 测试：`test_viewport_gizmo` 新增 3 个测试（`SculptPanel.DecimateMeshByClusteringAndUndo`、`EditorMeshSelectionTools.SelectsRandomElementsDeterministically`、`ViewportPanelMeshEdit.SelectMeshRandomIntegratesWithSubElements`），总数 292→295；295/295 通过。

#### 新一轮审计对齐（9.551）

审计发现 UV 编辑器布局/清理工具缺少主流 DCC 常用的选中顶点合并与重叠/退化面选择：

| 组件 | 说明 |
|------|------|
| `EditorUvLayoutTools.h` · `WeldUvSelectionByDistance` / `MergeUvSelectionAtCenter` | 选中 UV 合并：`WeldUvSelectionByDistance(controller, tolerance)` 将未固定受影响顶点按欧氏距离 <= tolerance 做确定性并查集聚类（升序并查），每簇移到双精度簇均值并记为单步稀疏撤销；`MergeUvSelectionAtCenter` 将未固定受影响顶点移到质心；少于 2 个未固定顶点、非有限/tolerance<=0、无合并簇或无变化均 Fail-Closed 不改文档/选区/历史；固定顶点不动且不参与聚类/质心 |
| `EditorUvSelection.h` · `SelectOverlapping` / `SelectDegenerate` | `SelectOverlapping(additive)` 两两检测非退化 UV 三角交叠面积 > 1e-7 并按当前模式映射（面、顶点、边、所在岛）；`SelectDegenerate(additive)` 选择 UV 面积 <= 1e-10 的面并映射；无命中/无效文档 Fail-Closed 保持原选区；支持 additive 追加与排序去重 |
| `EditorUvEditorState.h` · 包装与写回 | `WeldSelectionUv(tolerance)`/`MergeSelectionUvAtCenter()` 经 `CommitSelectionEdit` 单步写入绑定通道与网格；`SelectUvOverlaps`/`SelectUvDegenerate` 暴露问题选择 |
| `UvEditorPanel.h/.cpp` · UV 工具 UI | Layout 栏新增 `Weld Tolerance` 输入、`Weld Selected` 与 `Merge at Center` 按钮；Diagnostics 栏新增 `Select Overlaps`/`Select Degenerate` 按钮与成功/失败状态反馈 |

- 测试：`test_viewport_gizmo` 新增 3 个测试（`EditorUvLayoutTools.WeldsSelectionByDistanceAndUndo`、`EditorUvLayoutTools.MergesSelectionAtCenterAndWritesThroughState`、`EditorUvSelection.SelectsOverlappingAndDegenerateElements`），总数 295→298；298/298 通过。

#### 新一轮审计对齐（9.552）

审计发现材质图 21 类节点缺少 PBR 材质常用的视角相关 Fresnel 与程序化棋盘 Checker 节点：

| 组件 | 说明 |
|------|------|
| `MaterialGraph/MaterialGraph.h` · `Fresnel` / `Checker` 节点 | 新增 2 类节点（共 23 类）：`Fresnel`（Procedural，可选 `Normal: Vec3` → `Value: Float`，默认 exponent values[0]=5.0）与 `Checker`（Procedural，可选 `UV: Vec2` → `Value: Float` + `Color: Color`，默认 scale values[0]=4.0，按 `floor(uv*scale)` 格子和奇偶输出 0/1 与灰阶 RGBA）；目录搜索、布局与序列化 `"Fresnel"`/`"Checker"` 自动纳入 |
| `MaterialGraph/MaterialGraphCompiler.h` · Fresnel/Checker 求值与 GLSL | `MaterialEvaluationContext` 新增 `normal`/`viewDirection`（默认 (0,0,1)）；`MaterialFresnel3D` 计算 `pow(1 - clamp(N·V,0,1), exponent)`（退化法线/视线回退 (0,0,1)、exponent<=0 得 1）；`MaterialCheckerValue2D` 求 `floor(uv*scale)` 奇偶（非有限/超 ±1e6 安全返回 0）；Fresnel 未接 Normal 默认 context.normal、非有限输入 Fail-Closed；CPU 与 GLSL 330 同步，GLSL 仅在含对应节点时发射 `uMaterialNormal`/`uMaterialViewDir`/`MgMaterialFresnel` 与 `MgMaterialChecker` |
| `MaterialGraph/MaterialGraphPreview.h` · 预览上下文 | 向 `MaterialEvaluationContext` 传入球面几何法线与视线方向，使 Fresnel 在 CPU 球体预览中生效 |
| `MaterialGraphPanel.h/.cpp` · 参数检查器 | Fresnel 显示 `Exponent`（0..32），Checker 显示 `Scale` 拖拽输入（经 `SetNodeValue` 校验并标记图编辑，成功/失败状态反馈） |

- 测试：`test_viewport_gizmo` 新增 1 个测试（`MaterialGraphCompiler.EvaluatesFresnelAndCheckerNodes`），总数 298→299；299/299 通过。

#### 新一轮审计对齐（9.553）

审计发现相机书签只记录焦点/距离而丢失视角方向、Roll、投影与镜头参数（加载后无法还原书签视图），且时间线缺少主流 DCC 的上一/下一关键帧与标记跳转：

| 组件 | 说明 |
|------|------|
| `EditorDefs.h` / `EditorTools.h/.cpp` · 相机书签全状态 | `CameraBookmark` 补齐默认值与 `roll`、`orthographic`、`fieldOfView`、`orthographicSize`、`nearPlane`、`farPlane`、`valid`；新增 `CaptureCameraBookmark(camera, out)` 与 `ApplyCameraBookmark(bookmark, camera)` 捕获/还原完整视图状态（焦点、距离、Yaw/Pitch/Roll、投影模式、FOV/正交尺寸、裁剪面），逐字段校验有限性与范围（distance>0、0<FOV<180、orthoSize>0、0<near<far、|pitch|<=90），非法捕获/书签 Fail-Closed 不改输出/相机；新增按槽位 `SaveCameraBookmark`/`LoadCameraBookmark`/`HasCameraBookmark`（0..9），快捷键管理器改为复用上述逻辑并保留名称/日志 |
| `Animation/EditorAnimationTimeline.h` · 关键帧/标记导航 | 新增 `FindNextEditorAnimationKeyframeTime`/`FindPreviousEditorAnimationKeyframeTime`（严格大于/小于当前时间；跳过 muted 轨道、任意 solo 时仅 solo 轨道、可选 trackId 限定）与 `FindNextEditorAnimationMarkerTime`/`FindPreviousEditorAnimationMarkerTime`；无匹配/无效时间/无效时间线 Fail-Closed 且不改输出 |
| `Animation/AnimationTimelinePanel.h/.cpp` · 播放头跳转 | 新增 `JumpToPreviousKeyframe`/`JumpToNextKeyframe`/`JumpToPreviousMarker`/`JumpToNextMarker`，经 `SetPlayhead` 更新播放头（Once 播放中跳到末尾自动停止）；工具栏新增 Prev Key/Next Key/Prev Marker/Next Marker 按钮与状态反馈 |

- 测试：`test_viewport_gizmo` 新增 3 个测试（`EditorCameraBookmark.CapturesAndRestoresFullViewState`、`EditorAnimationTimeline.NavigatesPreviousNextKeyframesAndMarkers`、`AnimationTimelinePanel.JumpsToPreviousNextKeyframesAndMarkers`），总数 299→302；302/302 通过。

#### 新一轮审计对齐（9.554）

审计发现 UV 编辑器缺少跨通道管理（拷贝/交换/清空 UV1/UV2/UV0），VFX Graph 的 `BlockCategory` 已声明 `Update_Vortex`、`Update_Collision`、`Output_Trail`、`Output_Light` 却无对应 Block 与工厂登记：

| 组件 | 说明 |
|------|------|
| `EditorUvDocument.h` · 通道工具 | 新增 `GetVertexUvChannel`/`SetVertexUvChannel`、`CopyUvChannel(mesh, src, dst)`、`SwapUvChannels(mesh, a, b)`、`ClearUvChannel(mesh, channel)`；非法网格、越界或相同通道、源/交换双方含非有限 UV 均 Fail-Closed 不改网格 |
| `EditorUvEditorState.h` · 通道状态封装 | 新增 `CopyChannelTo(target)`（以当前文档含未保存编辑写入目标通道，活动通道/选区/历史不变并更新同步哈希）、`SwapChannelWith(other)`（交换后重载活动通道，保留选择模式、清选区/历史并更新哈希）、`ClearChannel(channel)`（清活动通道经整文档写回；清其他通道只改网格）；同通道/越界/无目标/非有限均拒绝且不修改 |
| `UvEditorPanel.h/.cpp` · Channel Tools UI | Target 栏新增目标通道下拉与 `Copy To` / `Swap With` / `Clear Channel` 按钮、成功/失败状态反馈 |
| `VFXGraph/VFXNodes.h` · Vortex/Collision/Trail/Light Block | 新增 4 个主流 VFX Block：`VortexBlock`（Update_Vortex，绕轴切向涡旋速度与距离衰减，Strength/Radius/Center/Axis）、`CollisionBlock`（Update_Collision，平面 Y 碰撞 + 回弹/摩擦，Restitution/Friction/Plane Y）、`TrailOutputBlock`（Output_Trail，Texture/Trail Length 输入 + Samples/Width/Ribbon）、`LightOutputBlock`（Output_Light，Intensity/Radius 输入 + Color）；均实现 `GenerateHLSL`/`GeneratePropertyDecl`/`Clone`/`DrawInlineContent` |
| `VFXGraph/VFXNodeFactory.h` · 工厂登记 | `RegisterAllVFXBlocks` 注册 `Vortex`/`Collision`（Update 组）与 `Trail`/`Point Light`（Output 组），使面板目录、`CreateBlockByCategory`、JSON 反序列化均可用；默认示例图仍为 8 个 Block 保持不变 |

- 测试：`test_viewport_gizmo` 新增 2 个测试（`EditorUvDocument.ChannelCopySwapClearAndStateWrappers`、`EditorVFXGraph.VortexCollisionTrailAndLightBlocksRegister`），总数 302→304；304/304 通过。

#### 新一轮审计对齐（9.555）

审计发现时间线缺少播放子区间（loop region）；ShaderGraph 头部声明但缺失 `Vector4`/`Gradient`/`TexelSize` 节点，且节点 `Clone` 会丢失已编辑的参数默认值：

| 组件 | 说明 |
|------|------|
| `Animation/EditorAnimationSampling.h` · 区间播放推进 | 新增 `AdvanceEditorAnimationPlayheadInRange(playhead, direction, dt, rangeStart, rangeEnd, loopMode, reachedEnd)`：内部偏移 `rangeStart` 后在 `rangeEnd - rangeStart` 上复用现有推进逻辑（Once 钳到 `rangeEnd` 并置 `reachedEnd`、Loop 区间内取模、PingPong 在区间两端折返并更新方向）；非有限/负 dt/非法区间/播放头越界均 Fail-Closed 且不改任何输出 |
| `Animation/AnimationTimelinePanel.h/.cpp` · 播放范围 UI/逻辑 | 新增 `SetPlaybackRange(start, end)`（要求 duration>0、`0 <= start < end <= duration`，失败保留旧范围）、`ClearPlaybackRange`、`HasPlaybackRange`、`PlaybackRangeStart`/`PlaybackRangeEnd` 与 `UseSelectedRangeForPlayback`；`TogglePlayback` 在范围外跳到 `start`，`AdvancePlayback` 使用区间推进（越界先钳入范围），`SetPlayhead`/`SetPlayheadFromTimelineBar` 在 Once 播放中到达 `rangeEnd` 停止；工具栏新增 `Clear Playback Range`，范围列表新增 `Use as Playback Range` 按钮 |
| `ShaderGraph/ShaderNodes.h` + `ShaderNodeFactory.cpp` · 节点补齐 | 新增 `Vector4Node`（Art，`XYZW` Float4 → `Out`）、`GradientNode`（Art，`T` Float + `Color A`/`Color B` Color → `Out`，输出 `lerp(A, B, saturate(T))` 并支持连接覆盖默认值）、`TexelSizeNode`（Texture，Texture2D 输入 → Float2 输出 `_MainTex_TexelSize.xy` 并声明 `_MainTex_TexelSize`）；工厂注册 `"Vector 4"`/`"Gradient"`/`"Texel Size"` 并同步 JSON 类型解析 |
| `ShaderGraph/ShaderNodes.h` · Clone 保留参数默认值 | 新增 `CopyShaderPinDefaults(source, target)` 并接入 `DECLARE_SHADER_NODE` 宏及手写 `Color`/`Float`/`Vector2/3/4`/`Gradient`/`Noise`/`SampleTexture2D`/`TexelSize`/Master 的 `Clone`：复制输入/输出引脚 `defaultValue`（矢量/颜色/浮点/Noise 参数、纹理路径与 Master 默认输入），修复复制节点参数丢失 |

- 测试：`test_viewport_gizmo` 新增 3 个测试（`EditorAnimationSampling.AdvancesPlayheadInsideRange`、`AnimationTimelinePanel.PlaybackRangeHonorsLoopOncePingPongAndSelectedRange`、`EditorShaderGraph.AddsVector4GradientAndTexelSizeNodes`），总数 304→307；307/307 通过。

#### 新一轮审计对齐（9.556）

审计发现网格清理缺少“删除内部面”，且法线重算只按现有绕序求平均、没有主流 DCC 的 `Recalculate Outside`（统一绕序并把封闭壳体朝外）：

| 组件 | 说明 |
|------|------|
| `EditorMeshEdit.h` · `RecalculateMeshFacesOutside` | 以流形边邻接 BFS 为每个面分配翻转位（共享边在两侧面中绕序需相反），非流形边（>2 面）/退化面/非有限坐标/不可定向冲突均 Fail-Closed 不改网格；封闭壳体按有向体积 `< 0` 整体翻转使其朝外，开放壳体保留种子面方向并统一相邻面；完成后重算顶点法线；可选输出翻转面数，对已正确网格幂等 |
| `EditorMeshCleanup.h` · `RemoveMeshInteriorFaces` | 复用 `FindMeshInteriorFaces` 找出所有边均被 >=3 面共享的内部面并从临时副本删除、压缩未引用顶点并保留 Span/面材质；无内部面/无效网格返回 false 不改网格；`MeshCleanupOptions` 新增 `removeInteriorFaces`（默认 true）与报告 `removedInteriorFaces`，`CleanupMesh` 在重复面清理后、孤立点清理前执行 |
| `ViewportPanel` · 网格菜单/API | 新增 `RecalculateSelectedMeshFacesOutside()` 与 `RemoveSelectedMeshInteriorFaces()`（经 `ApplyMeshEdit` 入撤销栈）；Mesh Edit 菜单新增 `Recalculate Outside`，Mesh Cleanup 菜单新增 `Remove Interior Faces` 并更新 `Clean Up All`；`Weld All by Distance` 显式关闭内部面清理避免误删 |

- 测试：`test_viewport_gizmo` 新增 2 个测试（`EditorMeshEdit.RecalculatesFacesOutsideAndFailsClosed`、`EditorMeshCleanup.RemovesInteriorFacesAndViewportIntegration`），总数 307→309；309/309 通过。

#### 新一轮审计对齐（9.557）

审计发现材质图缺少常用逐分量数学节点 `Abs`/`Saturate`/`Step`，雕刻遮罩只有 Clear/Invert/Blur，缺少主流 DCC 的遮罩扩张/收缩（Grow/Shrink Mask）：

| 组件 | 说明 |
|------|------|
| `MaterialGraph/MaterialGraph.h` · `Abs` / `Saturate` / `Step` 节点 | 新增 3 类 Math 节点（共 26 类）：`Abs`（In Vec4 → Result Vec4 逐分量绝对值）、`Saturate`（In Vec4 → Result Vec4 逐分量钳 0..1）、`Step`（In Vec4 → Result Vec4，values[0] 为阈值默认 0.5，`x >= edge ? 1 : 0`）；目录搜索/布局/序列化 `"Abs"`/`"Saturate"`/`"Step"` 自动纳入 |
| `MaterialGraph/MaterialGraphCompiler.h` · CPU/GLSL 同步 | CPU 逐分量 `fabs` / `clamp(0,1)` / `>= edge`；GLSL 330 分别输出 `abs` / `clamp(..., vec4(0.0), vec4(1.0))` / `step(vec4(edge), ...)`，阈值非有限时安全回退 0.5 |
| `MaterialGraphPanel.cpp` · Step 检查器 | 选中 Step 节点时显示 `Edge` 拖拽输入（经 `SetNodeValue` 校验并标记编辑，成功/失败状态反馈） |
| `Sculpt/EditorSculptStroke.h` · `GrowSculptMask` / `ShrinkSculptMask` | 按三角邻接（共享确定性邻接构建辅助）迭代扩张/收缩遮罩：未锁定顶点每轮朝自身与未锁定邻居的最大/最小 mask 按 `strength` (0,1] 混合并钳 0..1；锁定顶点保持原值且不传播；非法网格/迭代数<=0/非有限或越界 strength Fail-Closed 不改遮罩 |
| `Sculpt/SculptPanel.h/.cpp` · 遮罩扩张/收缩包装 | 新增 `GrowMask(iterations, strength)` / `ShrinkMask(iterations, strength)`（成功仅在遮罩实际变化时记撤销，失败不改网格/不写历史）；工具栏新增迭代/强度输入与 `Grow Mask`/`Shrink Mask` 按钮 |

- 测试：`test_viewport_gizmo` 新增 2 个测试（`MaterialGraphCompiler.EvaluatesAbsSaturateAndStepNodes`、`SculptPanel.GrowsAndShrinksMaskWithLockedVerticesAndUndo`），总数 309→311；311/311 通过。

#### 新一轮审计对齐（9.558）

审计发现光标吸附只有表面、最近点与顶点，缺少主流 3D 光标“吸附到边”；VFX Graph 枚举仍有 `Spawn_Distance`、`Update_VectorField`、`Update_Noise`、`Utility_SampleTex`、`Utility_Math` 五个类别没有对应 Block 与工厂登记：

| 组件 | 说明 |
|------|------|
| `EditorMeshSnap.h` · `ClosestPointOnMeshEdge` | 新增 `ClosestPointOnSegment` 与 `ClosestPointOnMeshEdge(mesh, worldMatrix, queryPoint, maxDistance, outPoint, outFaceIndex, outEdgeIndex)`：对变换后的每条三角形边投影最近点，按面/边顺序确定性选择（等距保留首个），可选输出面索引与角点边 id（`face * 3 + edge`）；非法网格/变换/查询点/负 maxDistance 或未命中均 Fail-Closed 且不改输出 |
| `ViewportPanel.h/.cpp` · `SnapCursorToSelectedMeshEdge` | 新增 `SnapCursorToSelectedMeshEdge(queryPoint, maxDistance)`：把 3D 光标吸附到选中对象网格最近边（经世界矩阵），无选中/无网格/未命中/非法输入返回 false 且不改光标 |
| `VFXGraph/VFXNodes.h` · 剩余 5 类 Block | 新增 `SpawnDistanceBlock`（Spawn_Distance，Distance 输入/Spawned Count 输出与每距离发射速率）、`VectorFieldBlock`（Update_VectorField，流动方向 × Strength 速度平流）、`NoiseBlock`（Update_Noise，确定性程序化速度噪声 Amplitude/Frequency/Speed）、`SampleTextureBlock`（Utility_SampleTex，UV/Texture 输入 → Color/Alpha，`_VFXTexture.SampleLevel` 与属性声明）、`MathBlock`（Utility_Math，A/B → Result，Add/Subtract/Multiply/Divide 安全除法与 SetOperation/SetOperands）；均实现 HLSL/PropertyDecl/Clone/DrawInlineContent |
| `VFXGraph/VFXNodeFactory.h` · 全类别工厂覆盖 | `RegisterAllVFXBlocks` 注册 `Spawn Distance`/`Vector Field`/`Noise`/`Sample Texture`/`Math`；所有 `BlockCategory` 均有至少一个工厂 Block，`CreateBlockByCategory` 与 JSON 反序列化可用；默认示例图仍为 8 个 Block |

- 测试：`test_viewport_gizmo` 新增 2 个测试（`EditorMeshSnap.ClosestPointOnMeshEdgeAndViewportCursor`、`EditorVFXGraph.RemainingCategoriesRegisteredAndBlocksGenerate`），总数 311→313；313/313 通过。

#### 新一轮审计对齐（9.559）

审计发现蒙皮权重工具链缺少主流绑定流程的“全量归一化”（Normalize All）：`CleanupWeights` 会先清理再归一化，无法仅修复权重和不为 1 的文档：

| 组件 | 说明 |
|------|------|
| `Rig/EditorSkinWeightDocument.h` · `NormalizeAllSkinWeights` | 在临时副本上校验尺寸、有限位置、有限非负权重与骨骼索引范围；对每个权重和 >0 的顶点将四槽权重除以权重和归一化，sum==0 的未加权顶点保持零权重；全部合法后一次提交并以 `IsValid` 复验；非法输入或已全部归一化（无变化）均 Fail-Closed 且不改文档/输出计数，成功输出变更顶点数 |
| `Rig/RigSkinPanel.h/.cpp` · `NormalizeWeights` | 新增 `NormalizeWeights()` 包装（空/无效/已归一化拒绝，成功清旧姿势求值）；工具栏新增 `Normalize Weights` 按钮与成功/失败状态反馈 |

- 测试：`test_viewport_gizmo` 新增 1 个测试（`RigSkinPanel.NormalizeAllSkinWeightsAndPoseInvalidation`），总数 313→314；314/314 通过。

#### 新一轮审计对齐（9.560）

审计发现网格比例编辑只支持欧氏距离软选择，缺少主流 DCC 的 Connected Only（仅沿拓扑连通区域生效）；VFX 编译器未输出 Block 属性声明，也忽略 Spawn/Output 上下文中的 Block：

| 组件 | 说明 |
|------|------|
| `EditorMeshProportional.h` · Connected Only | `ComputeMeshProportionalWeights(..., connectedOnly=false)` 新增连通模式：构建无向三角边邻接并按边长多源 Dijkstra 计算到选中顶点的测地距离（仅扩展 `<= radius`），断开/不可达顶点权重为 0；非连通模式保持原欧氏距离；`ApplyMeshProportionalTranslation`/`ApplyMeshProportionalTransform` 新增可选 `connectedOnly` 参数并透传，仍为 All-or-nothing |
| `ViewportConfig.h` / `ViewportSerializer.cpp` / `ViewportPanel` · UI 与配置 | ViewportConfig 新增 `ProportionalConnectedOnly`（JSON 可选布尔、仅 true 时写出、类型校验严格）；ViewportPanel 新增 `SetProportionalConnectedOnly`/`IsProportionalConnectedOnly`，`CaptureConfig`/`ApplyConfig` 同步该字段，网格比例平移/矩阵变换传入该开关，比例菜单新增 `Connected Only` 切换项 |
| `VFXGraph/VFXCompiler.h` · 属性与上下文代码生成 | 按 Block id 升序把所有启用 Block 的 `GeneratePropertyDecl()` 输出到 HLSL（禁用 Block 不输出）；`VFXEmit` 内新增 Spawn 上下文 Block 代码（`// Spawn Block: ...` + GenerateHLSL）；Update 函数后新增 Output 上下文 Block 段（`// Output Block: ...` + GenerateHLSL）；输出确定性可重复 |

- 测试：`test_viewport_gizmo` 新增 2 个测试（`EditorMeshProportional.ConnectedOnlyUsesTopologyDistance`、`EditorVFXGraph.CompilerEmitsBlockPropertiesAndSpawnOutputBlocks`），总数 314→316；316/316 通过。

#### 新一轮审计对齐（9.561）

审计发现 UV 打包只有固定朝向的 shelf packing，缺少主流 DCC 的 Rotate Islands 选项；雕刻缺少对称化（Symmetrize）操作：

| 组件 | 说明 |
|------|------|
| `EditorUvUnwrap.h` · `PackUvIslands` 旋转岛 | 新增可选 `allowRotation`（默认 false 保持旧行为）：密度均衡后若岛包围盒 height > width，则围绕包围盒中心旋转 90° 并重算包围盒，再进入确定性 shelf packing；密度/间距保持，非法参数/退化岛/非有限值 Fail-Closed 不改文档 |
| `EditorUvEditorState.h` / `UvEditorPanel` · 包装与 UI | `Pack(padding, allowRotation=false)` 透传旋转选项；工具栏 Pack 行新增 `Rotate Islands` 复选框 |
| `Sculpt/EditorSculptCompositing.h` · `SymmetrizeSculptMesh` | 按轴（X/Y/Z）与正/负保留侧对称化雕刻网格：保留侧完整面保留，距对称面 `<= epsilon` 的顶点吸附到平面并被两侧共享（缝合），非平面顶点镜像副本保留 mask/locked 并取反该轴法线，镜像面反绕序追加，随后重算法线；非法网格/轴/epsilon、无保留面或结果无效 Fail-Closed 不改网格 |
| `Sculpt/SculptPanel.h/.cpp` · `SymmetrizeMesh` | 面板包装，仅在结果变化时记录撤销，失败不改网格/不写历史；工具栏轴下拉、正侧复选框与 `Symmetrize Mesh` 按钮 |

- 测试：`test_viewport_gizmo` 新增 2 个测试（`EditorUvUnwrap.PackRotationReorientsTallIslands`、`SculptPanel.SymmetrizeMeshReflectsKeepsMaskAndUndo`），总数 316→318；318/318 通过。

#### 新一轮审计对齐（9.562）

审计发现两点：材质图缺少主流的通道筛选与重排节点（Component Mask / Swizzle）；`EditorCamera::SetStandardView` 未清除既有 Roll，导致带滚转的相机切到标准轴视图时画面倾斜：

| 组件 | 说明 |
|------|------|
| `MaterialGraph/MaterialGraph.h` · `ComponentMask` / `Swizzle` 节点 | 新增 2 类 Math 节点（共 28 类）：`ComponentMask`（In Vec4 → Result Vec4，values[0..3] 为 X/Y/Z/W 开关默认全 1，未勾选通道置零）与 `Swizzle`（In Vec4 → Result Vec4，values[0..3] 为输出通道选择器 0=X..3=W 默认 0/1/2/3）；目录搜索、布局与序列化 `"ComponentMask"`/`"Swizzle"` 自动纳入 |
| `MaterialGraph/MaterialGraphCompiler.h` · CPU/GLSL 同步 | ComponentMask CPU 逐分量乘 0/1 掩码、GLSL 输出 `(in) * vec4(mask...)`；Swizzle CPU 按选择器取源分量（非有限回退默认，越界/负值钳 0..3）、GLSL 输出 `(in).<xxxx>`；输出确定性可重复 |
| `MaterialGraphPanel.cpp` · 节点检查器 | ComponentMask 显示 X/Y/Z/W 复选框，Swizzle 显示四通道下拉（经 `SetNodeValue` 校验并标记图编辑，成功/失败状态反馈） |
| `EditorCamera.cpp` · 标准视图清除 Roll | `SetStandardView` 在设置轴向前/右/顶等方向后显式 `m_Roll = 0`，保证 Top/Bottom 及四向标准视图始终正立，同时保留焦点与距离；带 Roll 的相机切换任意标准视图后 Roll 归零且视图矩阵有限 |

- 测试：`test_viewport_gizmo` 新增 2 个测试（`MaterialGraphCompiler.EvaluatesComponentMaskAndSwizzleNodes`、`EditorCamera.StandardViewResetsRollAndAlignsAxes`），总数 318→320；320/320 通过。

#### 新一轮审计对齐（9.563）

审计发现 ShaderGraph 核心已声明 `RerouteNode`/`CustomHLSLNode`/`SubgraphRefNode` 但缺少实现与工厂条目（无法创建/生成/持久化）；按材质选面逻辑仅存在于 ViewportPanel 包装内且未做纯函数边界校验：

| 组件 | 说明 |
|------|------|
| `ShaderGraph/ShaderNodeFactory.cpp` + `ShaderNodes.h` · 工具节点补齐 | 实现 `RerouteNode`（In/Out DynamicVector 透传）、`CustomHLSLNode`（`ParsePins` 从 `// @input`/`// @output <type> <name>` 解析引脚，`GenerateHLSL` 提取 return 表达式并把输入标识符替换为连接表达式，`DrawInlineContent` 多行代码编辑，`Clone` 保留代码与引脚默认值）、`SubgraphRefNode`（In/Out 透传 + `Set/GetSubgraphPath`）；工厂注册 `"Reroute"`/`"Custom HLSL"`/`"Subgraph"`；面板 `GetNodeColor` 补齐 `Utility`/`Reroute`/`CustomHLSL`/`SubgraphRef` 颜色 |
| `ShaderGraph/ShaderNodeFactory.cpp` · JSON 持久化 | `ToJSON` 保存 `CustomHLSLNode` 的 `hlslCode` 与 `SubgraphRefNode` 的 `subgraphPath`；`FromJSON` 先恢复代码（重建引脚）再映射保存的引脚默认值与连接 |
| `EditorMeshSelectionTools.h` · `FindMeshFacesByMaterial` | 纯函数按材质槽从 MeshSpan 收集面索引（索引边界钳制、排序去重；无效网格/空 Span/无匹配 Fail-Closed 且不改输出）；`ViewportPanel::SelectMeshFacesByMaterial` 改用该纯函数，非 Face 模式或无匹配时保持原选择 |

- 测试：`test_viewport_gizmo` 新增 2 个测试（`EditorShaderGraph.AddsRerouteCustomHlslAndSubgraphNodes`、`EditorMeshSelectionTools.SelectsFacesByMaterialSpans`），总数 320→322；322/322 通过。

#### 新一轮审计对齐（9.564）

审计发现时间线已有事件模型但播放期间不会派发事件，外部无法在动画播放时响应事件：

| 组件 | 说明 |
|------|------|
| `Animation/EditorAnimationMarkers.h` · `CollectEditorAnimationEventsCrossed` | 方向感知事件收集：正向 `from < to` 取 `from < time <= to`，反向 `from > to` 取 `to <= time < from`（到达包含、离开排除），按 time/id 排序；非有限输入 Fail-Closed 且不改输出，相等时间返回空成功 |
| `Animation/AnimationTimelinePanel.h/.cpp` · 播放事件回调 | 新增 `SetAnimationEventCallback`；`AdvancePlayback` 在 Once/Loop/PingPong 及播放范围内沿实际路径派发被跨越的事件：Loop 处理回绕并派发起始边界事件，PingPong 在本步折返中按方向顺序派发；无回调/无事件零开销，清空回调后安全 |

- 测试：`test_viewport_gizmo` 新增 2 个测试（`EditorAnimationMarkers.CollectsEventsCrossedInDirection`、`AnimationTimelinePanel.DispatchesEventsDuringOnceLoopPingPongAndRange`），总数 322→324；324/324 通过。

#### 新一轮审计对齐（9.565）

审计发现场景层级面板右键 `Duplicate` 仅创建同名空对象（丢失变换/组件/子节点），与视口 Ctrl+D 的子树复制不一致；材质图缺少 `Min`/`Max`/`Append` 数学节点：

| 组件 | 说明 |
|------|------|
| `SceneHierarchyPanel` · `DuplicateObject` | 改为经 `Scene::DuplicateEntity(sourceId, true, ...)` 复制对象及完整子树（变换/旋转/缩放、受支持合同组件与子节点均保留且分配新实体 ID），空对象/无场景/不支持的组件均 Fail-Closed 不改场景；设置 `UndoStack` 时按深度升序为每个克隆推送 `CreateGameObjectCommand` 支持 Undo/Redo，成功选中新根并发布 `EntitySelectedEvent` |
| `MaterialGraph/MaterialGraph.h` · `Min` / `Max` / `Append` 节点 | 新增 3 类 Math 节点（共 31 类）：`Min`/`Max`（A/B Vec4 → Result Vec4 逐分量最小/最大）、`Append`（A Vec3 + B Float → Result Vec4 = `(A.xyz, B.x)`）；目录搜索、布局与序列化 `"Min"`/`"Max"`/`"Append"` 自动纳入 |
| `MaterialGraph/MaterialGraphCompiler.h` · CPU/GLSL 同步 | CPU 逐分量 `min`/`max` 与 Append 组装；GLSL 330 输出 `min`/`max` 与 `vec4((A).xyz, (B).x)`，输出确定性可重复 |

- 测试：`test_viewport_gizmo` 新增 2 个测试（`SceneHierarchyPanel.DuplicatesSubtreeTransformComponentsAndUndo`、`MaterialGraphCompiler.EvaluatesMinMaxAndAppendNodes`），总数 324→326；326/326 通过。

#### 新一轮审计对齐（9.566）

审计发现资产浏览器右键菜单缺少资产复制能力，`AssetBrowserPanel::SelectAsset` 仅有声明未实现；UV 编辑器缺少将任意选区归一化到 0–1 平铺空间的布局工具：

| 组件 | 说明 |
|------|------|
| `Editor/AssetDatabase.h/.cpp` · `DuplicateAsset(sourceGuid, newStem, outNewGuid)` | 在原文件同目录复制资产并生成新 GUID：复制源文件内容、沿用扩展名与导入设置写出新 `.meta`、更新 GUID/路径/虚拟路径映射后释放锁再触发 `onAssetImported`；初始化为空/非法 GUID/目录/空名或含路径分隔符与非法字符/目标已存在/源文件缺失/写入失败均 Fail-Closed 不改数据库且不修改 `outNewGuid` |
| `Editor/AssetBrowserPanel.h/.cpp` · 复制菜单与 `SelectAsset` | 资产右键菜单新增 `Duplicate`（自动选择 `_Copy`/`_CopyN` 不冲突文件名，成功后重新扫描并选中新 GUID）；实现 `SelectAsset(guid)` 设置选中项/索引并回调 `onAssetSelect`（未在当前列表时经数据库解析路径） |
| `EditorUvLayoutTools.h` · `NormalizeUvSelectionToTile(controller, padding)` | 未固定选中顶点按宽高比等比缩放并适配到 `[padding, 1-padding]²`，长轴贴边、短轴居中；要求有限且 `0 <= padding < 0.5`、两轴非退化且有实际变化，Fail-Closed 不改文档/撤销历史，固定顶点不参与边界且保持不动，单步稀疏撤销 |
| `EditorUvEditorState.h` / `UvEditorPanel.h/.cpp` | `NormalizeSelectionToTile(padding)` 包装并写回绑定网格通道；面板 Layout 栏新增 `Norm Pad` 输入与 `Normalize 0-1` 按钮及状态提示 |

- 测试：`test_viewport_gizmo` 新增 2 个测试（`EditorAssetDatabase.DuplicatesAssetWithFreshGuidMetaAndFailClosed`、`EditorUvLayoutTools.NormalizesSelectionToTileWithPaddingPinnedAndUndo`），总数 326→328；328/328 通过。

#### 新一轮审计对齐（9.567）

审计发现场景管理器面板 `Apply Changes` 按钮为空实现、十余个已声明方法（运行时监控/性能/校验/快速工具/新建场景对话框等）未定义；`SceneManager::SaveGroupConfig` 丢失 `description`/`boundingRadius`/`isStreaming`/`loadAsync` 字段，`LoadGroupConfigFromString` 遇到非法 JSON 会清空已有场景组并返回成功；缺少场景组增删改与严格校验 API：

| 组件 | 说明 |
|------|------|
| `Core/Scene/SceneTypes.h` · 校验与严格解析 | 新增 `IsValidSceneIdentifier`（非空、≤128 字符、无首尾空白/控制字符/路径与保留字符、拒绝 `.`/`..`）、`ValidateSceneGroup`（组名/主场景/非负有限半径、子场景名唯一且不与主场景重复、优先级 0..100）与 `ValidateSceneGroups`（逐组校验并拒绝重名组）；`SceneGroupConfig::TryLoadFromJson(json, out, error)` 严格校验 JSON schema/字段类型并保持输出不变失败，支持合法空数组；`LoadFromJson` 复用严格解析 |
| `Core/Scene/SceneManager.h/.cpp` · 场景组 CRUD 与持久化 | 新增 `UpsertSceneGroup`（校验后按名替换或追加）、`ReplaceSceneGroup`（原位替换/改名，拒绝缺失原组、非法数据与其他组重名）、`DeleteSceneGroup`；未初始化/非法输入均 Fail-Closed 不改列表；`LoadGroupConfigFromString` 解析失败保留已有场景组；`SaveGroupConfig` 改用 `SceneGroupConfig::ToJson` 完整保存 `description`/`boundingRadius`/`isStreaming`/`loadAsync` 等全部字段 |
| `EditorSceneGroupTools.h` · 纯编辑/筛选/问题收集 | `SceneGroupEditState` 增加 `boundingRadius`；`MakeSceneGroupEditState`/`BuildSceneGroupFromEditState` 自动裁剪名称与描述并验证，失败不改输出；`SceneGroupMatchesSearch` 对组名/主场景/描述/子场景名不区分大小写匹配；`CollectSceneGroupIssues` 汇总逐组校验错误与重名组问题 |
| `Editor/SceneManagerPanel.h/.cpp` · 补全面板 | 实现全部已声明方法：`Apply Changes` 走 `SaveCurrentGroup`（校验、拒绝新建重名/改名冲突、修改 `SceneManager` 并持久化至配置路径，持久化失败回滚内存列表，失败不丢现有组）、`DeleteGroup`、侧栏搜索/Streaming/Normal 过滤、`New Scene` 模态对话框与 `CreateSceneLevel`（拒绝重复/非法名/未初始化）、`QuickSwitchToGroup` 回调或回退组加载、运行时监控及生命周期状态色标、加载性能表与清空、校验面板、Quick Tools（重载/保存配置/校验）与状态栏提示 |

- 测试：`test_viewport_gizmo` 新增 3 个测试（`EditorSceneGroupTools.BuildsValidatesFiltersAndCollectsIssues`、`SceneManager.LoadsValidatesUpsertsReplacesDeletesAndSavesFullFields`、`SceneManagerPanel.EditsSavesDeletesFiltersCreatesAndSwitches`），总数 328→331；331/331 通过。

#### 新一轮审计对齐（9.568）

审计发现资产浏览器 VFS/导航/格式化 API 缺失（`NavigateTo`、`VFSToVirtual`、`IsPathUnderMount`、`FormatFileSize`、`FormatTime` 仅声明未定义），`DrawListView`/`DrawSearchBar`/`DrawFilterBar` 为空实现；点击挂载根分支不扫描任何内容，创建资源使用数据库 `ToPhysicalPath` 导致挂载路径失效，搜索过滤未在收藏集/收藏夹分支生效且非法 `size:` 查询可能抛出异常，缺少视图模式与过滤栏 UI：

| 组件 | 说明 |
|------|------|
| `EditorAssetBrowserTools.h` · 纯工具 | `FormatAssetBrowserSize`（1024 进制 B/KB/MB/GB/TB）、`FormatAssetBrowserTime`（UTC `YYYY-MM-DD HH:MM`，非正时间 `Never`）；`ParseMountVfsPath`/`NormalizeAssetRelativeSubpath`/`FormatMountVfsPath`（规范 `Mount:Sub/Dir`，拒绝空/绝对路径、`.`/`..`、控制字符/保留字符与空段）；`IsPathWithinRoot` 组件级包含判断（Windows 大小写不敏感）与 `BuildMountPhysicalPath`（路径逃逸 Fail-Closed）；`ScanMountDirectory` 确定性列举挂载目录直接子项（目录优先、跳过隐藏项与 `.meta`，生成挂载虚拟路径/类型/大小） |
| `Editor/AssetBrowserPanel.h/.cpp` · 导航/VFS/格式化 | 实现 `NavigateTo`（校验挂载或 `Assets` 虚拟路径、更新活动根/当前目录/清空集合与选择、刷新并同步选中目录索引，非法/未知路径不改状态）、`ResolveVFSPath`、`VFSToVirtual`（优先活动根挂载，回退挂载优先级与数据库虚拟路径）、`IsPathUnderMount`、`IsReadOnlyPath`、`FormatFileSize`/`FormatTime`；工具栏/目录树/双击/右键 Open 统一走 `NavigateTo`，创建 Folder/Material/Shader 与 Show in Explorer 经 `ResolveVFSPath` 解析挂载物理目录 |
| `AssetBrowserPanel.cpp` · 挂载扫描/搜索/过滤/视图 | 后台扫描实现挂载目录分支（`ScanMountDirectory` + 数据库元数据/收藏富化）；过滤统一在 `RefreshEntries` 主线程执行（类型过滤、仅收藏、解析查询与标签 `MatchQuery`），`SearchQuery::Match` 对非法 `size:` 令牌返回不匹配而不抛异常并跳过由 `MatchQuery` 处理的标签令牌；智能收藏集选中时应用其保存查询；补齐 `DrawSearchBar`/`DrawFilterBar`（类型下拉/仅收藏/重置）及 Grid/List/LargeIcon 模式切换，`DrawListView` 提供可排序列表行/双击/右键菜单；状态栏显示选中项大小与修改时间 |

- 测试：`test_viewport_gizmo` 新增 2 个测试（`EditorAssetBrowserTools.FormatsPathsMountsAndScansDirectory`、`AssetBrowserPanel.NavigatesResolvesVfsAndFilters`），总数 331→333；333/333 通过。

#### 新一轮审计对齐（9.569）

审计发现着色器图面板头文件宣传的点阵网格、空格快速搜索、Reroute 节点绘制、节点对齐/分布、指令统计与节点微预览等 12 个方法仅有声明未定义；快捷创建节点未标记脏、工具栏缺少对齐/分布/搜索/统计入口：

| 组件 | 说明 |
|------|------|
| `ShaderGraph/ShaderGraphLayoutTools.h` · 纯布局/搜索 | `AlignShaderGraphNodesTop`/`AlignShaderGraphNodesLeft`（按最小 Y/X 对齐）、`DistributeShaderGraphNodesHorizontally`/`Vertically`（按节点中心等距分布并固定首尾中心）；要求 ≥2/≥3 个合法唯一有限节点且产生实际变化，否则 Fail-Closed 不改图，成功时标脏并返回移动数量。`ScoreShaderNodeSearch`/`FilterShaderGraphNodeCatalog` 提供精确/前缀/子串/子序列加权匹配、分类匹配与 `vec2/3/4`/`tex` 别名，按分数降序稳定排序 |
| `ShaderGraph/ShaderGraphPanel.h/.cpp` · 补全声明与 UI | 实现全部已声明方法：`DrawDotGrid`（点阵网格 + 主点，最小间距 LOD）、`DrawNodePins`（提取复用引脚绘制与断线菜单）、`DrawRerouteNodes`（紧凑路由节点、引脚点、选中/拖动/删除与拖线连接，普通节点循环跳过 Reroute）、`HandleQuickSearch`/`DrawQuickSearchOverlay`（Space 打开节点快速搜索，点击/Enter 在当前光标位置创建节点，Esc/外部点击关闭）、`IsMouseNearPin`（供引脚命中/拖线复用）、`DrawInstructionStats`（工具栏指令/采样统计与 Stats 开关）、`AlignNodesTop`/`AlignNodesLeft`/`DistributeNodesHorizontally`/`DistributeNodesVertically`（工具栏按钮按选中数量禁用）、`DrawNodeMiniPreview`（悬停显示节点分类与默认引脚求值表达式）；新增 `CreateShaderNodeAt` 统一 DND/右键/快速搜索创建并标脏与选中新节点 |

- 测试：`test_viewport_gizmo` 新增 2 个测试（`ShaderGraphLayoutTools.AlignsTopLeftAndDistributesSelectedNodes`、`ShaderGraphLayoutTools.FiltersCatalogWithFuzzyAndAliasSearch`），总数 333→335；335/335 通过。

#### 新一轮审计对齐（9.570）

审计发现 VFX 图面板 `DrawBlockListPanel`、`DrawBlockPins`、`HandleDragDropToContext`、`GenerateVFXCode` 仅有声明未定义；工具栏/预览面板 Play/Pause/Stop 为空实现，编译产物 `showCodePreview` 从不显示；`VFXUndoManager` 从未被任何操作写入导致 Undo/Redo 恒不可用；拖拽创建 Block 不识别落点 Context、不标选/标脏/入撤销，Block 搜索仅做简单子串匹配：

| 组件 | 说明 |
|------|------|
| `VFXGraph/VFXGraphTools.h` · 纯搜索/上下文工具 | `ScoreVFXBlockSearch`/`FilterVFXBlockCatalog`：按名称/分组/分类做精确/前缀/子串/子序列加权模糊匹配，支持 `tex`/`texture` 别名（别名降权）并稳定排序；`FindVFXContextAtPoint` 从后向前查找包含落点的最上层可见 Context（非有限坐标/退化矩形跳过）；`AssignVFXBlockToContext` 将 Block 移入唯一 Context（落点命中优先于分类回退），需要时创建目标 Context 并标脏，未知 Block/非有限落点 Fail-Closed 不改图 |
| `VFXGraph/VFXGraphPanel.h/.cpp` · 补全声明与交互 | 实现全部缺失方法：`DrawBlockListPanel`/`DrawBlockSearchPanel` 使用 `m_FilteredBlockIndices` 分组显示、悬停提示 Context 并支持拖拽负载；`DrawBlockPins` 提取复用输入/输出引脚绘制；`HandleDragDropToContext` 处理 Block 与黑板属性拖放，按落点分配 Context、选中新 Block 并登记撤销快照；`GenerateVFXCode` 封装 `VFXCompiler::Compile` 更新编译错误/指令数/生成代码/`showCodePreview` 并返回成功，工具栏 Compile 改走该入口，新增 `DrawCodePreview` 只读代码窗口 |
| `VFXGraph/VFXGraphPanel.h/.cpp` · 预览/撤销/状态 | 新增基于 `VFXInstance` 的 `PlayPreview`/`PausePreview`/`StopPreview`/`UpdatePreview(dt)`（非法/负 dt 忽略、单步钳制 0.1s），工具栏与预览面板 Play/Pause/Stop 全部接线，预览窗口按粒子缓冲绘制粒子并按年龄着色、显示实时粒子数/状态；`VFXEditorState` 增加预览状态与 `previewParticleCount` 并通过 `GetEditorState` 暴露，`SetGraph` 切换时重置选择/编译/预览；`VFXUndoManager` 快照接入 Add Context/Add Block/Add Property Node/Delete Block/Connect/Remove Link/切换启用、工具栏 Undo/Redo 成功后清理选择与预览；统计面板显示预览粒子/状态，Block 悬停写入 `hoveredBlockId` |

- 测试：`test_viewport_gizmo` 新增 2 个测试（`VFXGraphTools.FiltersCatalogAndAssignsBlocksToContexts`、`VFXGraphPanel.GeneratesCodeRunsPreviewAndResetsOnGraphChange`），总数 335→337；337/337 通过。

#### 新一轮审计对齐（9.571）

审计发现 `EditorAssetDatabase::Update()` 为空实现，`EnableFileWatching` 仅设置标志且资产浏览器从未启用/轮询文件监视，外部修改资源不会入库；`LoadMetaFile`/`SaveAllMetaFiles` 仅声明未定义；`.meta` 读写仅覆盖部分纹理设置，丢失 Model/Audio 导入设置与 md5/导入错误字段；文件连同 `.meta` 移动后路径信息陈旧：

| 组件 | 说明 |
|------|------|
| `Editor/AssetDatabase.h/.cpp` · `.meta` 完整持久化 | `ReadMetaFile`/`WriteMetaFile` 补全 `md5Hash`/`importError`/`errorMessage`、纹理 `wrapU/wrapV/filter/mipGen/compressionQuality/spritePixelsPerUnit`、完整 `ModelImportSettings` 与 `AudioImportSettings`（缺省字段向后兼容默认值，非对象 JSON Fail-Closed）；实现 `LoadMetaFile`（按 `.meta` 文件路径推导真实资产路径、保留/补全 GUID、修正路径/虚拟路径映射冲突与重写过期 meta）并供 `ProcessFile` 使用；实现公开 `SaveAllMetaFiles()`（锁内快照后逐个重写，任一失败返回 false 但继续尝试其余资产） |
| `Editor/AssetDatabase.cpp` · `Update()` 文件监视 | 仅在已初始化、已启用监视且资产根目录存在时执行；递归发现资产并处理四类变更：同 `.meta` 携带旧 GUID 的移动文件（旧路径消失时保留 GUID、更新 originalPath/虚拟路径/meta 并触发 `onAssetMoved`）；消失资产删除映射与依赖并触发 `onAssetDeleted`；大小/写入时间变化的已知资产刷新 meta 并触发 `onAssetImported`；新文件优先沿用无冲突孤儿 meta GUID 否则生成新 GUID 并写 meta/触发导入；已知资产缺失 meta 时补写；所有回调在释放锁后触发，有变更时刷新缓存；禁用监视/根目录缺失时 no-op |
| `Editor/AssetBrowserPanel.cpp` | `Init` 合并保留现有回调并挂接导入/删除/移动回调置刷新标志，启用文件监视；`OnUpdate` 每帧调用 `m_Database->Update()` 使外部改动自动刷新 |

- 测试：`test_viewport_gizmo` 新增 2 个测试（`EditorAssetDatabase.PersistsAllImportSettingsAndSaveAllMetaFiles`、`EditorAssetDatabase.FileWatchingUpdateHandlesModifyNewMoveDelete`），总数 337→339；339/339 通过。

#### 新一轮审计对齐（9.572）

审计发现场景查看器面板 `CategorizeScene`/`DrawCategoryGroup` 仅有声明未定义；搜索框输入完全不过滤列表；运行时热力图仅为占位文字；`HighlightGroup` 写入的高亮集从未在列表或 3D Overlay 中显示；`OnOverlay` 仅绘制标签而不绘制 AABB 包围盒，并忽略 Distances/Load Volumes 选项；场景选择回调从未触发，注入编辑场景恒归为 Gameplay：

| 组件 | 说明 |
|------|------|
| `EditorSceneViewerTools.h` · 纯工具 | `MapLevelCategoryToViewerGroup` 将 Level 分类映射到查看器分组；`GuessSceneCategoryFromName` 对未注册场景按名称确定性回退（Debug/Cinematic/UI/Persistent/Environment/Gameplay）；`SceneViewerNameMatchesSearch` 做空白裁剪 + 不区分大小写子串匹配；`ProjectSceneViewerPoint` 按列主序矩阵投影世界点到视口像素（校验有限矩阵/坐标/视口尺寸，w<=1e-4 背面剔除） |
| `Editor/SceneViewerPanel.h/.cpp` · 分类/搜索/高亮/热力图 | 实现 `CategorizeScene`（优先读取已注册 Level 分类，否则名称回退）与 `DrawCategoryGroup`（分组色标题、匹配计数、按搜索过滤条目）；层级树使用纯搜索函数并在无匹配时提示；刷新数据复制 LoadProfile 的 IO/反序列化/初始化/总耗时；热力图改为真实表格（场景/生命周期状态/对象数比例条/包围盒尺寸/加载耗时与可见场景、总对象、总耗时统计）；`DrawSceneEntry` 高亮行显示金色 `*` 前缀并在选中时触发 `SceneSelectCallback`；工具栏新增 Distances 与 Load Volumes 开关；新增 `IsSceneHighlighted` |
| `Editor/SceneViewerPanel.cpp` · 3D Overlay/编辑场景 | `OnOverlay` 改写为基于 `ProjectSceneViewerPoint`：按 `m_BoundsOpacity` 绘制场景 AABB 线框（高亮场景金色加粗）、Load Volumes 开关绘制外扩 2m 加载触发盒、`m_ShowDistances` 控制标签距离行，并给高亮标签金色底/描边与文字；`SetEditorScene` 使用 `CategorizeScene` 分组并采用对应分组颜色 |

- 测试：`test_viewport_gizmo` 新增 2 个测试（`SceneViewerTools.ClassifiesScenesMatchesSearchAndProjectsPoints`、`SceneViewerPanel.CategorizesLevelsAndHighlightsGroups`），总数 339→341；341/341 通过。

#### 新一轮审计对齐（9.573）

审计发现 `EditorCamera` 的 `SnapToGrid`/`SnapAngle` 仅有声明未定义，`ProcessFlyInput` 及 5 个废弃私有输入方法为空/未定义桩；`LockRotation` 标志仅做存取、实际轨道旋转与右键漫游旋转均未检查，导致旋转锁定无效；`SetFlySpeed`/`SetGridSnapSize` 接受非有限或非正输入：

| 组件 | 说明 |
|------|------|
| `EditorCamera.h/.cpp` · 吸附与参数校验 | 实现 `SnapToGrid`（各轴按 `round(v / grid) * grid` 吸附到最近网格点，非有限坐标/网格或结果溢出时 Fail-Closed 返回原位置）与 `SnapAngle`（四舍五入到最近整数度，非有限输入原样返回）；`SetFlySpeed` 拒绝非有限/非正值保留旧值；`SetGridSnapSize` 拒绝非有限值并将有限值钳制到 >=0.01；移除 6 个未定义/空实现的私有废弃方法声明与桩 |
| `EditorCamera.cpp` · 旋转锁定 | `LockRotation(true)` 时右键漫游的鼠标 yaw/pitch 旋转与 Alt+左键轨道旋转均跳过，同时保留中键平移、WASD/QE 位移与滚轮缩放；解锁后旋转正常恢复 |

- 测试：`test_viewport_gizmo` 新增测试 `EditorCamera.SnapsGridAngleAndRespectsRotationLock`，总数 341→342；342/342 通过（`test_editor_camera` 21/21 通过）。

#### 新一轮审计对齐（9.574）

审计发现嵌入动画面板的曲线编辑器 `SaveToFile`/`LoadFromFile`/`DrawTimeline`/`DrawKeyframeHandles`/`DrawEventMarkers`/`DrawBezierCurve` 仅有声明未定义；`AnimTrack::Evaluate` 假设关键帧已排序、忽略 Linear/Stepped/Constant 切线模式、Hermite 斜率未按区间 dt 缩放导致与 UI 贝塞尔控制点不一致，重复时间戳可能产生除零/NaN；工具栏无曲线保存/加载入口，事件标记与选中关键帧切线控制柄均不显示：

| 组件 | 说明 |
|------|------|
| `Animation/CurveEditor.cpp` · 曲线求值 | `AnimTrack::Evaluate` 对副本稳定排序后求值并校验有限值；区间 dt<=1e-8 安全跳过；支持 Stepped/Constant 保持左值、Linear 线性插值、Hermite 按 `dt` 缩放出入切线（与 UI 控制点一致），非有限输入/结果返回安全值不再产生 NaN |
| `Animation/CurveEditor.cpp` · JSON 持久化 | `SaveToFile` 输出 version/duration/playhead/tracks(name,path,property,min/max,expanded,color)/keyframes(time,value,in/outTangent,in/outMode,selected)/events(time,name,parameter)，写入前拒绝空路径、非有限数据或 duration<=0；`LoadFromFile` 严格校验类型、有限值与模式范围 0..4，在局部容器构建成功后一次性提交（清空选择/拖拽状态），任何畸形/缺失字段 Fail-Closed 保留原状态；工具栏新增 Save/Load 文件对话框按钮 |
| `Animation/CurveEditor.cpp` · 绘制方法 | 实现 `DrawTimeline`（自适应步长的时间刻度、竖向网格与标签）、`DrawEventMarkers`（事件竖线、菱形标记与名称）、`DrawKeyframeHandles`（选中关键帧相邻区间的切线控制线/控制点）、`DrawBezierCurve`（按 Stepped/Constant 直角拐线、Linear 直线、Hermite 贝塞尔控制点绘制并校验有限值）；在 DopeSheet 与 CurveArea 中统一调用 |

- 测试：`test_viewport_gizmo` 新增测试 `CurveEditor.EvaluatesModesPersistsFixturesAndRejectsMalformed`，总数 342→343；343/343 通过。

#### 新一轮审计对齐（9.575）

审计发现 `DependencyTracker::DeserializeFromJson` 持锁调用 `AddDependency` 造成自死锁，且解析失败前已清空/部分写入状态；`AddDependency`/`RemoveAllDependencies`/`DeserializeFromJson` 在持有互斥锁时触发回调，回调查询 tracker 会死锁；序列化顺序不确定。`DependencyGraphPanel::DrawDependencyView` 在未选中资产分支提前调用 `ImGui::End()` 导致列布局内窗口提前结束/重复 End；`ViewModePanel::DrawModeGroup` 仅有声明未定义：

| 组件 | 说明 |
|------|------|
| `Editor/DependencyTracker.cpp` · 锁与回调 | `AddDependency` 拒绝非法/自依赖 GUID，仅在真正新增依赖时触发回调；`RemoveAllDependencies` 仅在确有移除时触发；两处均将回调复制后在释放锁后调用，允许回调安全查询 tracker |
| `Editor/DependencyTracker.cpp` · 序列化 | `SerializeToJson` 对 GUID 键与依赖列表排序输出确定性 JSON；`DeserializeFromJson` 先在局部容器完整校验对象/有效 GUID/数组字符串/非自依赖，构建正反向映射后持锁原子替换，失败 Fail-Closed 保留旧状态；受影响资产回调在释放锁后触发 |
| `Editor/DependencyGraphPanel.cpp` · 面板修复 | 移除 `DrawDependencyView` 未选中资产分支中的提前 `ImGui::End()`，由 `OnImGui` 在列布局结束后统一关闭窗口 |
| `Editor/ViewModePanel.cpp` | 实现 `DrawModeGroup`（分组树节点 + 按数量自适应网格排列模式按钮）并在 Basic 分组中调用 |

- 测试：`test_viewport_gizmo` 新增测试 `DependencyTracker.NotifiesOutsideLockSerializesFailClosedAndCyclesSafe`，总数 343→344；344/344 通过。

#### 新一轮审计对齐（9.576）

审计发现 `UndoStack::CloseGroup` 为简化实现，只把动作组内第一条命令推入撤销栈，组内其余命令被直接丢弃，导致批量/连续编辑无法整体撤销重做：

| 组件 | 说明 |
|------|------|
| `Editor/UndoSystem.cpp` · `CompoundUndoCommand` | 新增复合命令：`Execute` 按顺序执行全部子命令、`Undo` 逆序撤销、`GetDescription` 返回组标签、`GetAffectedObjectIDs` 合并去重子命令影响对象 ID |
| `Editor/UndoSystem.cpp` · `UndoStack::CloseGroup` | 最外层动作组关闭时把全部组内命令打包为单个 `CompoundUndoCommand` 压栈（计数为一、描述为组标签、脏回调收到合并受影响 ID）；嵌套组扁平合并到最外层标签，空组不产生栈项，额外 `CloseGroup` 安全无操作，`Clear` 清空组状态与标签 |

- 测试：`test_viewport_gizmo` 新增测试 `UndoStack.GroupClosesIntoCompoundUndoRedoAndAffectedIds`，总数 344→345；345/345 通过。

#### 新一轮审计对齐（9.577）

审计发现场景面板中介者 `OnSceneSelected` 把所有非空场景名都当场景组名传给 `HighlightGroup`，查看器选中单个场景时高亮不到任何节点；`OnSceneLoaded`/`OnSceneUnloaded` 仅有刷新占位注释；`ScenePanel::RegisterPanels` 声称连接面板回调实际未注册任何回调；`SceneViewerPanel` 缺少单场景高亮与公开刷新接口：

| 组件 | 说明 |
|------|------|
| `Editor/SceneViewerPanel.h/.cpp` | 新增 `HighlightScene(sceneName)`（清除旧高亮并高亮单个场景，空名清空）与公开 `Refresh()`（立即重建运行时条目/Overlay 缓存） |
| `Editor/ScenePanelMediator.cpp` | `OnSceneSelected` 按来源同步查看器：`Manager` 事件按场景组名调用 `HighlightGroup`；`Viewer`/其他非空场景名调用 `FocusOnScene` + `HighlightScene`；空名清除高亮；`OnSceneLoaded` 触发查看器刷新；`OnSceneUnloaded` 清除高亮并刷新 |
| `Editor/ScenePanel.cpp` | `RegisterPanels` 为 `SceneViewerPanel::SetSceneSelectCallback` 注册转发到中介者的回调（`SceneSelectionSource::Viewer`），使 Tabbed/独立模式下场景选择可同步全局选择回调与查看器高亮 |

- 测试：`test_viewport_gizmo` 新增测试 `SceneViewerPanel.HighlightsScenesAndMediatorSyncsTabbedPanels`，总数 345→346；346/346 通过。

#### 新一轮审计对齐（9.578）

审计发现 PIE 场景管理器状态机不严谨：`Play()` 允许在 Pause 下重启并直接覆盖旧运行时场景而不调用 `OnDestroy`，忽略 `JsonSerializer::Deserialize` 返回值，反序列化/`OnCreate` 异常时会留下半初始化运行时场景；`Stop()` 在运行时场景为空时提前返回导致状态卡在 Play/Pause；`TogglePause()` 在 Edit 模式仍触发状态回调；析构时不销毁运行时场景；缺少生命周期测试：

| 组件 | 说明 |
|------|------|
| `Editor/EditorSceneManager.cpp` · `Play` | 仅允许从 Edit 启动（拒绝 Play/Pause 重启）；在局部 `shared_ptr<Scene>` 中完成序列化、反序列化并检查 `Deserialize` 布尔结果、执行 `OnCreate`，全部成功后才原子提交 `m_RuntimeScene`、清步进标志、切换 Play 并触发面板/状态回调；任意阶段异常或失败保持 Edit 状态与原场景不变 |
| `Editor/EditorSceneManager.cpp` · `Stop`/`TogglePause`/析构 | `Stop` 不再因运行时指针为空提前返回：存在则 `OnDestroy` 并释放，统一清步进/恢复 Edit/通知面板与状态回调，在 Edit 下幂等无回调；`TogglePause` 在 Edit 下无操作不触发回调；析构时对残留运行时场景调用 `OnDestroy` 并清理状态（不触发外部回调） |

- 测试：`test_viewport_gizmo` 新增测试 `EditorSceneManager.PlayClonesIsolatesAndStopRestoresLifecycle`，总数 346→347；347/347 通过。

#### 新一轮审计对齐（9.579）

审计发现场景层级面板头文件虽声明 `m_LockedObjects` 但没有任何锁定 API/UI，锁定集合永远为空、也未在任何操作中生效；`DeleteObject` 为私有 void 无法 Fail-Closed 返回，外部无法程序化锁定/校验对象：

| 组件 | 说明 |
|------|------|
| `SceneHierarchyPanel.h/.cpp` · 锁定 API | 公开 `SetObjectLocked(obj, locked)`/`IsObjectLocked(obj)`，空对象、未绑定场景或非当前场景对象 Fail-Closed 返回 false；新增祖先/子树锁定检查辅助 |
| `SceneHierarchyPanel.cpp` · UI 与编辑保护 | 表格增加 Lock 列（锁/解锁按钮与提示），右键菜单新增 Lock/Unlock 并禁用锁定对象的 Create Empty Parent/Duplicate/Rename/Delete；锁定对象及带锁定祖先的对象禁止双击/F2 重命名、拖拽排序/重挂（`CanReparent` 同时检查目标父级）与创建空父级；`DuplicateObject`/`DeleteObject` 拒绝锁定对象、带锁定祖先对象及包含锁定后代的子树；`DeleteObject` 改为公开 `bool`，成功删除后清理隐藏/锁定/展开/多选状态并返回 true |

- 测试：`test_viewport_gizmo` 新增测试 `SceneHierarchyPanel.LocksBlockMutationsAcrossSubtrees`，总数 347→348；348/348 通过。

#### 新一轮审计对齐（9.580）

审计发现引擎资源浏览器 `ContentBrowserPanel` 头文件声称支持 Texture/Shader/AudioClip 等资源，但实际只扫描 `assets/textures` 与 `assets/shaders` 两个目录（无 Audio/Model/Material）；无搜索过滤；Shader 列表只能文本查看无法选中/拖拽；选中项只显示路径；目录为空时每帧重复扫描且无确定性排序：

| 组件 | 说明 |
|------|------|
| `EditorContentBrowserTools.h` · 纯资源目录工具 | `EditorResourceCategory` 与 `ClassifyEditorResourcePath` 不区分大小写按扩展名分类（Texture 含 hdr/psd、Shader、Audio、Model、Material）；`EditorResourceCategoryName/Directory` 提供名称与默认目录；`ScanEditorResourceDirectory` 安全扫描非隐藏普通文件并按文件名/完整路径排序（缺失目录返回空）；`FilterEditorResourcePaths` 做空白裁剪 + 不区分大小写子串过滤并保持原顺序 |
| `Editor/ContentBrowserPanel.h/.cpp` | 新增 Audio/Models/Materials 缓存、筛选复选框与页签；统一 `DrawResourceGrid` 网格（图标、选中高亮、悬停完整路径、拖拽 `CONTENT_BROWSER_ITEM` 负载）；新增搜索框与每类页签过滤；`m_ScanAttempted` 避免空目录每帧重复扫描，Refresh 重扫全部类别；`DrawSelectedInfo` 显示选中资源分类、大小与修改时间（经 `EditorAssetBrowserTools` 格式化） |

- 测试：`test_viewport_gizmo` 新增测试 `EditorContentBrowserTools.ClassifiesScansAndFiltersResourceDirectories`，总数 348→349；349/349 通过。

#### 新一轮审计对齐（9.581）

审计发现性能分析器 `ProfilerPanel` 模块切换存在明显缺陷：`case 1`（GPU）无 `break` 直接贯穿到 `DrawMemoryChart`，GPU 页签实际显示内存图；`case 3`（Physics）为空分支无任何视图；CPU 时间轴图例标称 “Hover to inspect” 却未实现悬停读数；CPU/GPU 只有原始帧时间柱状，缺少 GPU 通道耗时表与物理步进统计：

| 组件 | 说明 |
|------|------|
| `EditorProfilerTools.h` · 纯聚合工具 | `BuildEditorProfilerGpuSummary` 跨帧按 pass 名聚合 GPU 样本（空名称跳过、负值/NaN/Inf 耗时钳制为 0、总耗时降序 + 名称升序稳定排序）并汇总采样数/耗时/绘制/顶点/三角形/着色器切换；`SummarizeEditorProfilerPhysics` 计算物理步进最新/均值/最小/最大、最新/峰值刚体数、最新/累计碰撞测试与接触数（空帧跳过、非法步长钳制）；`PickEditorProfilerFrameIndex` 将时间轴画布横坐标安全映射到帧索引（空集/越界/零宽/非有限值返回 -1） |
| `Editor/ProfilerPanel.h/.cpp` · 模块视图 | 修复 `OnImGui` 分支贯穿：GPU 调用 `DrawGPUTimeline`、Physics 调用 `DrawPhysicsView`；抽取通用 `DrawTimelineGraph` 供 CPU/GPU 复用，CPU/GPU 时间轴统一实现悬停 Tooltip（帧号、帧时间/CPU/GPU、Draw Calls、GPU Pass 数）；GPU 视图新增最近 60 帧 GPU Pass 明细表（Pass、样本数、总/最大耗时、Draws、Verts、Tris、Shader Switches）；Physics 视图新增步进耗时柱状图（8ms/16ms 阈值、悬停查看 Frame/Step/Bodies/Collision Tests/Contacts）与最新/窗口/累计统计 |

- 测试：`test_viewport_gizmo` 新增测试 `EditorProfilerTools.AggregatesGpuPassesSummarizesPhysicsAndPicksTimelineFrames`，总数 349→350；350/350 通过。

#### 新一轮审计对齐（9.582）

审计发现撤销系统存在两类执行层缺陷：`UndoStack` 合并属性命令时调用 `TryMerge` 后直接丢弃新命令，导致连续滑块/变换拖拽只保留最初的新值且合并分支不清空重做栈；`AddComponentCommand`/`RemoveComponentCommand` 的 `Execute`/`Undo` 仅打印日志，完全未修改对象组件（占位实现）：

| 组件 | 说明 |
|------|------|
| `Editor/UndoSystem.cpp` · 命令合并 | `PushCommand`（组内）与 `PushInternal`（栈顶）在 `TryMerge` 成功后用保留“最旧旧值 + 最新新值”的新命令替换原命令；栈顶合并同时清空重做栈、标记脏并触发受影响 ID 回调，避免新编辑后仍可重做旧分支 |
| `Editor/UndoSystem.cpp` · 组件命令 | 新增内部 `ApplySerializedComponentData`（兼容扁平字段与 `{"data":{...}}` 形状，应用后同步顶层 `enabled`）与 `AttachUndoComponent`（按稳定契约类型名经 `ComponentRegistryGo::Create` 创建、反序列化后 `Attach`，重名/空名/未注册类型/空目标均 Fail-Closed 返回空）；`AddComponentCommand::Execute/Undo` 实际挂载/移除组件；`RemoveComponentCommand::Execute/Undo` 实际移除/按保存数据重建组件（保留 enabled 与字段值） |

- 测试：`test_viewport_gizmo` 新增测试 `UndoStack.MergedPropertyCommandsKeepLatestValuesAndClearRedo` 与 `UndoStack.AddAndRemoveComponentCommandsRestoreRegisteredComponents`（覆盖组内/栈顶合并、重做栈清理、组件增删撤销重做、嵌套 data 负载及非法目标 Fail-Closed），总数 350→352；352/352 通过。

#### 新一轮审计对齐（9.583）

审计发现状态栏存在多项未完成/不安全实现：`ShowNotification` 仅把消息压入队列，`UpdateNotifications` 从未被宿主调用且通知没有任何绘制代码（全局通知功能实际不可见）；后台任务虽存储 `cancellable`/`onCancel` 却从不提供取消按钮；`PushTask` 接受空名称任务且重复名称无法稳定更新，`UpdateTask` 不限制进度范围；`OnImGui` 在持有任务互斥锁期间绘制 ImGui 控件；`HasActiveTasks()` 未加锁读取任务列表存在数据竞争：

| 组件 | 说明 |
|------|------|
| `EditorStatusBarTools.h` · 纯逻辑工具 | 新增 `StatusBarNotification` 与 `PushEditorStatusBarNotification`（拒绝空/纯空白消息与零容量、非法时长回退 3 秒、超过容量丢弃最旧项）、`UpdateEditorStatusBarNotifications`（按有效 dt 推进计时并清理过期/非法条目，非有限/非正 dt 仅清理不推进）、`SanitizeStatusBarDuration`、`ClampEditorStatusBarProgress`（NaN/Inf/负值钳制为 0，超过 1 钳制为 1） |
| `Editor/StatusBar.h/.cpp` · 通知与任务 UI | `OnImGui` 每帧驱动通知计时，并在状态栏上方右下角绘制自动尺寸通知浮层（消息自动换行 + 剩余时间进度条）；任务绘制改为先在锁内拷贝快照、释放锁后再提交 ImGui，支持 `cancellable && onCancel` 任务的 Cancel 按钮（回调延迟到状态栏绘制结束/释放锁后执行）；`PushTask` 拒绝空名称任务、规范化描述与进度并按名称替换去重；`UpdateTask` 忽略空名称并钳制进度；`PopTask` 忽略空名称；`HasActiveTasks` 加锁实现；`ShowNotification`/`UpdateNotifications` 接入纯工具并修复无界/无绘制问题 |

- 测试：`test_viewport_gizmo` 新增测试 `EditorStatusBarTools.NotificationsSanitizeAdvanceAndProgressClamps` 与 `StatusBar.RejectsInvalidTasksAndDeduplicatesByName`，总数 352→354；354/354 通过。

#### 新一轮审计对齐（9.584）

审计发现检视器（Inspector）存在锁失效、筛选未接线与头部编辑不可撤销等缺陷：`DrawContext::isReadOnly` 虽由 `m_Locked` 计算，但 Transform/MeshRenderer/Physics 内置控件从未检查该标志，锁定后仍可改写对象，且 Debug 模式会绕过锁定（`m_Locked && !m_DebugMode`）；`m_Filter` 与 `PassesFilter` 已声明却无任何搜索 UI/实现；Header 的 Active 复选框与名称输入不触发撤销快照，`UndoSnap` 与 `ApplyObjectSnapshot` 也不包含 `active` 字段：

| 组件 | 说明 |
|------|------|
| `EditorInspectorTools.h` · 纯逻辑工具 | 新增 `IsInspectorEditingAllowed(locked)`（锁定始终禁用编辑，Debug 不再绕过）、`InspectorTextMatchesFilter(candidate, query, matchCase)`（按空白拆分多 token 全部命中，空查询匹配全部，可选区分大小写）、`IsInspectorComponentVisible`（组合禁用显示开关与文本过滤） |
| `Editor/InspectorPanel.h/.cpp` · 锁定与筛选 | `MakeDrawContext` 使用纯工具计算只读；Transform/MeshRenderer/Physics 控件统一 `BeginDisabled(ctx.isReadOnly)` 并阻止组件启用/删除/重置等变更；组件折叠头新增 `readOnly` 参数禁用启用复选框、删除与自定义菜单；工具栏新增搜索框、`Aa` 区分大小写与 `Disabled` 显示开关；`OnImGui` 使用过滤函数跳过不匹配/被隐藏组件并显示无匹配提示；实现 `PassesFilter` |
| `Editor/InspectorPanel.cpp` · 撤销快照 | `DrawHeader(obj, ctx)` 在 Active/名称变化时调用 `ctx.recordUndo()`；`UndoSnap` 记录 `active`；`FlushUndoFromSnapshot` 将 `active/name/transform` 一起比较并生成/合并命令 |
| `Editor/UndoSystem.cpp` · 属性恢复 | `ApplyObjectSnapshot` 增加 `active` 布尔字段恢复，使撤销/重做同时还原启用状态 |

- 测试：`test_viewport_gizmo` 新增测试 `EditorInspectorTools.FiltersTokensAndRespectsLock` 与 `InspectorPanel.LockFilterAndUndoSnapshotRestoreState`，总数 354→356；356/356 通过。

#### 新一轮审计对齐（9.585）

审计发现控制台面板存在焦点追踪失效与过滤缺陷：`FocusInput()` 在 ImGui 帧外直接调用 `SetKeyboardFocusHere()`，`DrawInputLine()` 从不消费焦点请求且从不更新 `m_InputActive`，导致 `IsCapturingInput()` 恒为 false、`FocusInput()` 无效；频道菜单的 `showGeneral` 复选框从未参与过滤，`General`/`Console`/`Engine` 及自定义频道永远显示；非法正则在异常分支被直接关闭过滤（Fail-Open）从而显示全部日志；严重性/频道/折叠开关使用函数内部 `static` 导致多控制台实例共享状态：

| 组件 | 说明 |
|------|------|
| `EditorConsoleTools.h` · 纯逻辑工具 | 新增 `ConsoleChannelFilter` 与 `IsConsoleChannelVisible`（Graphics/Physics/Network/AI/Audio 映射专属开关，其余频道统一由 `showGeneral` 控制）；`TryCompileConsoleRegex`（不区分大小写编译，失败时保持输出正则不变并返回错误信息）；`ConsoleRegexMatches`（匹配失败 Fail-Closed 返回 false） |
| `ConsolePanel.h/.cpp` · 焦点与过滤 | 新增 `m_FocusInputPending`，`FocusInput()`/`SetVisible(true)` 仅置位并在下一帧 `DrawInputLine()` 输入框前调用 `SetKeyboardFocusHere()`；输入框提交/激活状态实时写回 `m_InputActive`，隐藏或关闭时清零，使 `IsCapturingInput()` 正确反映捕获态；严重性/折叠/频道过滤状态改为实例成员；每帧编译一次正则，非法正则显示错误提示并按 Fail-Closed 隐藏全部日志；频道判断接入纯工具函数 |

- 测试：`test_viewport_gizmo` 新增测试 `EditorConsoleTools.ChannelsAndRegexCompileFailClosed` 与 `ConsolePanel.TracksInputFocusVisibilityAndToggle`，总数 356→358；358/358 通过。

#### 新一轮审计对齐（9.586）

审计发现场景层级面板存在事件生命周期隐患与未接线功能：`Init()` 丢弃 `EventBus::Subscribe` 返回的 `SubscriptionHandle`，重复调用 `Init()` 会累积重复回调，面板析构后回调仍持有悬空 `this`（潜在 use-after-free）；`m_NodeData`（对象颜色标签）仅声明未使用，无 API/UI；Ctrl 多选时点击主选中对象会把主选中重复插入 `m_MultiSelected`，底部计数重复且选择集合未做场景归属与去重校验：

| 组件 | 说明 |
|------|------|
| `EditorHierarchyTools.h` · 纯逻辑调色板 | 新增 `kEditorHierarchyColorTagCount`、`IsValidEditorHierarchyColorTag`（0 清除，1..8 有效）、`EditorHierarchyColorTagName` 与 `EditorHierarchyColorTagColor`（8 色 RGBA 调色板，无效/0 返回透明） |
| `SceneHierarchyPanel.h/.cpp` · 订阅生命周期 | 将事件订阅存入 `SubscriptionHandle m_SelectionSubscription`；`Init()` 重新订阅时自动取消旧订阅，析构显式 `Unsubscribe()`；重复 `Init()` 不再产生重复回调，面板销毁后事件总线不再调用悬空指针 |
| `SceneHierarchyPanel.h/.cpp` · 选择与颜色标签 | 新增 `GetSelectedObjects()`（主选中优先、仅包含当前场景对象并去重）、`ToggleObjectSelection()`（Ctrl-click 语义，忽略主选中/外部/空对象）；底部选中计数改用去重结果；新增 Fail-Closed 的 `SetObjectColorTag(obj, tag)` / `GetObjectColorTag(obj)`；`SetScene`/`DeleteObject` 清理标签；行内绘制左侧颜色条，右键菜单新增 `Color Tag` 子菜单（None + 8 色带色文本与勾选） |

- 测试：`test_viewport_gizmo` 新增测试 `EditorHierarchyTools.ColorTagPaletteValidation` 与 `SceneHierarchyPanel.ColorTagsUniqueSelectionAndInitSubscriptionLifetime`，总数 358→360；360/360 通过。

#### 新一轮审计对齐（9.587）

审计发现视口面板多个已接线回调从未被调用：`EngineEditor` 注册的 `ResizeCallback` 在视口尺寸变化时不会触发，渲染上下文无法同步 `OnResize`；注册的 `LayerDrawCallback`（`SceneViewerPanel::OnOverlay`）从未执行，场景查看器的包围盒/标签叠加层在视口中不可见；`DropAssetCallback` 从不触发且视口无 `CONTENT_BROWSER_ITEM` 拖放目标，从资产浏览器拖入视口完全无效：

| 组件 | 说明 |
|------|------|
| `EditorViewportDropTools.h` · 纯逻辑工具 | `ExtractViewportDropAssetPath`（从拖放负载提取以 NUL 结尾的非空路径、裁剪首尾空白，空/越界/未终止负载 Fail-Closed 返回空）、`DeriveViewportDropEntityName`（路径最后一段去扩展名，无可用名称回退 `Dropped Asset`）、`ComputeEditorViewportDropPosition`（优先射线与 y=0 水平面交点，并行/反向时沿归一化射线回退 `fallbackDistance`；非有限输入、零方向、负回退距离 Fail-Closed） |
| `Editor/ViewportPanel.h/.cpp` · 回调与拖放 | 新增 `DropAssetAtScreenPosition(path, localX, localY, width, height)`：校验路径/像素范围/尺寸，`ScreenToRay` 后经纯工具计算世界落点并调用回调（缺相机或回调返回 false）；`OnImGui` 尺寸变化分支触发 `m_ResizeCallback(m_RenderWidth, m_RenderHeight)`；场景图绘制后以视口左上角为游标上下文调用 `m_LayerDrawCallback` 并恢复游标；`InvisibleButton` 上注册拖放目标，接受 `CONTENT_BROWSER_ITEM` 负载并按鼠标视口局部坐标调用落点处理 |
| `Editor/EngineEditor.cpp` · 默认拖放宿主行为 | 注册 `SetDropAssetCallback`：按 `DeriveViewportDropEntityName` 生成唯一实体名，在世界落点创建 GameObject、入场景、压入 `CreateGameObjectCommand` 可撤销并选中新实体 |

- 测试：`test_viewport_gizmo` 新增测试 `EditorViewportDropTools.ExtractsPathsDerivesNamesAndComputesDropPositions` 与 `ViewportPanel.DropAssetAtScreenPositionInvokesCallbackAndFailsClosed`，总数 360→362；362/362 通过。

#### 新一轮审计对齐（9.588）

审计发现资产浏览器拖放链路不完整：`SetAssetDragCallback` 保存的 `m_OnAssetDrag` 从未被调用；网格视图内联拖拽源不触发回调、且重命名时仍可能启动拖拽；列表视图完全没有拖拽源（无法向视口/其他面板拖拽资产）；拖拽资格没有统一的 Fail-Closed 校验：

| 组件 | 说明 |
|------|------|
| `EditorAssetBrowserTools.h` · 纯逻辑工具 | 新增 `CanDragAssetBrowserEntry(entry, readOnlyPath)`：拒绝目录、只读挂载、空物理路径及纯空白路径 |
| `Editor/AssetBrowserPanel.h/.cpp` · 拖拽回调与列表视图 | 新增公开 `NotifyAssetDrag(entry)`：资格校验通过且回调已注册时触发 `m_OnAssetDrag(guid, physicalPath)` 并返回 true，否则 Fail-Closed 返回 false；抽取共享 `DrawAssetDragSource(entry, icon)`，网格/列表视图统一使用：重命名中或不合格条目不启动拖拽，拖拽开始时仅触发一次回调（`m_AssetDragNotified` 在鼠标左键释放后复位），持续设置 `CONTENT_BROWSER_ITEM` 物理路径负载；列表视图新增拖拽源，与网格/视口拖放目标对齐 |

- 测试：`test_viewport_gizmo` 新增测试 `EditorAssetBrowserTools.DragEligibilityFailsClosed` 与 `AssetBrowserPanel.NotifiesDragCallbackAndRejectsReadOnlyOrInvalidEntries`，总数 362→364；364/364 通过。

#### 新一轮审计对齐（9.589）

审计发现删除对象的撤销记录不完整：`DeleteGameObjectCommand` 只序列化根节点自身（名称/激活/Layer/契约组件），完全遗漏 Transform 且不记录任何子节点；而 `Scene::RemoveObject` 会移除整棵子树，导致撤销后根对象回到默认变换、全部后代永久丢失；`CreateGameObjectCommand` 同样遗漏 Transform，重做克隆也回到默认变换：

| 组件 | 说明 |
|------|------|
| `Editor/UndoSystem.cpp` · 节点序列化/恢复 | 新增 `SerializeGameObjectNode(object, includeChildren)`：记录名称、激活、Layer、实体 ID、位置/旋转/缩放、契约组件（契约类型名 + enabled + 序列化字段），按需递归记录 `children`；`RestoreSerializedObject` 先通过 `ApplyObjectSnapshot` 恢复变换/状态，再恢复 Layer、组件、首选实体 ID、父级/兄弟索引，并递归恢复子节点（保留子节点顺序与实体 ID） |
| `Editor/UndoSystem.cpp` · 删除/创建命令 | `DeleteGameObjectCommand` 构造时序列化完整子树（`includeChildren=true`），撤销可无损恢复整棵子树及原兄弟位置，重做再次移除；`CreateGameObjectCommand` 保持单节点序列化（避免与 DuplicateObject 的逐克隆命令重复恢复子树），但补齐变换恢复使重做不再丢失位置/旋转/缩放 |

- 测试：`test_viewport_gizmo` 新增测试 `UndoSystem.DeleteCommandRestoresFullSubtreeTransformComponentsAndOrder`（覆盖子树变换、激活/Layer、契约组件字段与 enabled、实体 ID、兄弟顺序及撤销-重做-再撤销），总数 364→365；365/365 通过。

#### 新一轮审计对齐（9.590）

审计发现场景层级交互与检视器通知存在多项接线遗漏：Ctrl 多选后没有批量删除入口，右键行会立即 `SetSelected` 清空多选且无 Delete 快捷键；右键删除在表格行遍历中立即销毁对象，`DrawRow` 随后访问已释放对象；批量删除缺嵌套选择折叠、锁定子树 Fail-Closed 与复合撤销；根级对象删除未记录 `Scene::GetObjects()` 索引导致撤销后根级顺序丢失。拖拽重挂 `Reparent` 不记录撤销，且重挂立即在行遍历期间执行（`m_PendingReparentChild/Parent` 从未被赋值）；子节点移到场景根使用的 `AddObject` 因实体 ID 已注册而失败；`CreateEmptyParent` 未通过 Scene API 注册 holder，其撤销会连带删除原对象。检视器 `SetModifyCallback` 保存的 `m_ModifyCallback` 从未触发，`OnPropertyModified` 仅声明未定义：

| 组件 | 说明 |
|------|------|
| `SceneHierarchyPanel.h/.cpp` · 批量删除与延迟执行 | `DeleteSelectedObjects()`：基于去重选择集合并折叠嵌套选择（仅删除最上层根对象）；任一根对象被锁定或子树含锁定后代时整批 Fail-Closed；按同父级兄弟索引降序删除配合复合命令逆序撤销恢复顺序；绑定 UndoStack 时以 `Delete Selected` 组提交单一复合命令并清理整棵子树的面板状态。右键多选保留多选并显示计数与 `Delete Selected`（经 `m_PendingDeleteSelected` 延迟）；单选右键删除经 `m_PendingDestroyObj` 延迟到 `ProcessPendingActions()` 再调用 `DeleteObject`（统一锁定检查与撤销）；新增 Delete 快捷键（重命名/文本输入中禁用） |
| `SceneHierarchyPanel.cpp` · 重挂撤销与 Create Empty Parent | 新增公开 `Reparent(child, parent, index)`：改用 `Scene::SetEntityParent/SetEntitySiblingIndex` 保持实体注册与父子列表同步（修复移动至场景根失败），记录 `ReparentObjectCommand`；`CreateEmptyParent` 通过 `Scene::AddEntity` 正确注册 holder，并以分组命令（创建 holder + 重挂子对象）提交，撤销时先还原子对象位置再移除空父级；`ReparentObjectCommand` 记录旧/新父级实体 ID 与索引，支持撤销/重做 |
| `Editor/UndoSystem.h/.cpp` · 重挂命令与根级顺序 | 新增 `ReparentObjectCommand`（`Execute/Undo` 调用 `SetEntityParent + SetEntitySiblingIndex`，缺失实体/非法父级失败关闭）；`DeleteGameObjectCommand` 对无父级根对象记录其在 `Scene::GetObjects()` 中的索引 |
| `Editor/InspectorPanel.*` · 修改通知 | `DrawContext` 新增 `notifyModified`，`MakeDrawContext` 注入 `OnPropertyModified`；实现 `OnPropertyModified` 调用 `m_ModifyCallback`（空对象忽略、空属性名归一为空串）；Active/Name、Transform 三轴、MeshRenderer/Physics 各控件与组件启停/移除/重置操作均触发通知；删除未定义的 `DrawComponentSection` 与 `AutoDrawComponent` 死声明 |

- 测试：`test_viewport_gizmo` 新增测试 `SceneHierarchyPanel.DeleteSelectedObjectsGroupsUndoAndFailsClosedOnLocks`、`SceneHierarchyPanel.DragReparentRecordsUndoableHierarchyMove` 与 `InspectorPanel.ModifyCallbackNotifiesPropertyChanges`，总数 365→368；368/368 通过。

#### 新一轮审计对齐（9.591）

审计发现场景三面板的联动只接通了三分之一，且大纲的“眼睛”开关是空操作：`SceneHierarchyPanel::IsNodeVisible` 声明并定义但全仓库无调用点，`VisitVisible`/`VisitFiltered` 从不查隐藏集，被隐藏对象依旧留在行数组里；`ScenePanel::RegisterPanels` 只装了 Viewer 的选中回调，Manager 的场景组切换与 Hierarchy 的选中都没进中介者，`OnSceneSelected` 的层级同步分支与 `OnSoloModeChanged` 的层级分支是空块；Hierarchy 只有一个 `SetSelectionCallback` 槽位已被 EngineEditor 的 Inspector 路由占用，中介者没有可用通道。此外中介者对未知场景名一律清空高亮，用户已有高亮会被“幻影事件”抹掉。

| 组件 | 说明 |
|------|------|
| `Editor/EditorScenePanelLinkTools.h` · 纯逻辑解析 | 新增 `HighlightAction {None, ClearHighlights, HighlightScene, HighlightGroup}`、`HighlightRequest{action,target}`、`kMaxPanelNameLength=256`；`TrimName`/`IsUsableName`（去空白、长度上限、拒绝控制字符）与 `SelectionSourceTag`/`HighlightActionTag`/`FormatHighlightRequest`/`FormatSelectionSummary`；`ResolveHighlightRequest(event, hasGroup, hasScene)` 按来源 Fail-Closed：Manager 组优先→场景→清空，Viewer 场景优先→组→清空，External 未知名称保持现状（`None`），Hierarchy 未知名称绝不清空；`WantsObjectSelection`（层级自身选中不回灌）、`WantsFocusOnScene`（只有查看器列表点选才拉相机）、`IsSoloRequestValid` |
| `SceneHierarchyPanel.h/.cpp` · 隐藏隔离 | 新增公开 `SetObjectHidden/IsObjectHidden/ClearHiddenObjects/GetHiddenObjectCount`：对象或任一祖先被隐藏时整棵子树不进行数组（`VisitVisible`/`VisitFiltered` 顶部剪枝），隐藏当前选中项就地丢弃隐形选中、保留场景内容与展开状态；眼睛按钮与右键菜单改调 `SetObjectHidden`，工具栏新增“全部显示”（带数量 tooltip 与禁用态）；`RebuildFlatRows` 提为公开以便无 GUI 校验行投影；删除从未被调用的 `IsNodeVisible` |
| `SceneHierarchyPanel.h/.cpp` · 选中监听与按名定位 | 新增 `AddSelectionListener/RemoveSelectionListener`（返回句柄、空回调拒绝为 0），`SetSelected/ClearSelection` 经 `NotifySelectionListeners` 基于快照通知（回调内自我注销安全），与原单槽 `SetSelectionCallback` 并行不覆盖；新增 `SelectObjectByName`（精确优先→大小写不敏感，展开全部祖先并解除隐藏，找不到保留原选中）；删除对象时同步清理隐藏/锁定/颜色/展开状态 |
| `Editor/ScenePanelMediator.cpp` · 中介者接线 | `OnSceneSelected` 重写：非层级来源且携带对象名的选中经 `WantsObjectSelection` 反向 `SelectObjectByName`；高亮经 `ResolveHighlightRequest` 解析（组名查 `SceneManager::GetSceneGroups()`，场景名查 `GetLoadedSceneNames()` 与场景组 master/sub 场景），未知名称不清空；`FocusOnScene` 仅在查看器点选时调用；`OnSoloModeChanged` 经 `IsSoloRequestValid` 校验（空名视为退出），solo 目标正是当前编辑场景时清除大纲隐藏而不静默切场景 |
| `Editor/ScenePanel.cpp/.h` · 注册补全 | `RegisterPanels` 增装 Manager 的 `SetSceneSwitchCallback`（组切换→中介者 Manager 事件）与 Hierarchy 的 `AddSelectionListener`（实体选中→中介者 Hierarchy 事件，携带场景名/对象名/ID），重复注册先注销旧句柄避免重复转发 |

- 测试：`test_viewport_gizmo` 新增测试 `EditorScenePanelLinkTools.ValidatesNamesAndTags`、`EditorScenePanelLinkTools.ResolvesHighlightActionsFailClosedPerSource`、`SceneHierarchyPanel.HiddenSubtreesArePrunedFromRowsAndRestorable`、`SceneHierarchyPanel.SelectObjectByNameExpandsAncestorsAndFailsClosed`、`SceneHierarchyPanel.SelectionListenersNotifyUnsubscribeAndSurviveRemoval`、`ScenePanelMediator.UnknownNamesNeverClobberHighlightsOrSelection` 与 `ScenePanel.RoutesHierarchySelectionThroughMediator`，总数 368→375；375/375 通过（112 个测试套件）。

#### 新一轮审计对齐（9.592）

审计发现检视器只能编辑单个对象：视口/大纲多选后只有最后点选的对象进入检视器，`EngineEditor::SyncSelectionFromViewport` 直接丢弃其余选中项；`DrawContext` 没有任何多选字段，Transform 控件也没有混合值（mixed value）显示，且 `PropertyChangeCommand` 的快照键与 `ApplyObjectSnapshot` 约定不一致，写入大驼峰 `Position` 键导致撤销/重做静默跳过变换字段。

| 组件 | 说明 |
|------|------|
| `Editor/EditorInspectorTools.h` · 纯逻辑 | 新增 `kInspectorMaxMultiTargets=256`、`SanitizeInspectorMultiTargets`（剔除空指针、去重保序、上限截断，上限 0 返回空）、`IsMixedInspectorVec3`（不足两个样本永不算混合；任一分量非有限值一律算混合；epsilon 小于 0 归一为 0 走精确比较）与 `ApplyInspectorTransformDelta`（以主目标 before→after 偏移量施加到目标值，任一侧非有限或结果非有限时 Fail-Closed 不写回） |
| `Editor/PropertyAttributes.h` · 编辑上下文 | 新增 `enum class TransformEditField {Position, Rotation, Scale}`；`DrawContext` 新增 `multiTargets` 与 `onTransformEdited(field, before, after)` 回调，控件只在多选时把主目标的字段增量上报给面板 |
| `InspectorPanel.h/.cpp` · 多目标编辑 | 新增 `GetMultiTargets/GetMultiTargetCount/SetMultiTarget/ClearMultiTarget/IsMultiSelection/ApplyMultiTransformDelta`：`SetMultiTarget` 经 `SanitizeInspectorMultiTargets` 归一化并把首个目标设为主目标；`ClearMultiTarget`/`SetMultiTarget` 在锁定时不生效；`ApplyMultiTransformDelta` 在锁定、主目标不在列表中、偏移为零时返回 0，否则对每个非主目标按偏移写回并各自记录 `PropertyChangeCommand` 与 `OnPropertyModified`；Transform 控件在多选且分量不一致时显示混合标记，编辑经主目标 before/after 转发；面板顶部新增多选摘要与 tooltip |
| `Editor/InspectorPanel.cpp` · 快照键修复 | 拆分 `TransformFieldName`（显示/通知用大驼峰）与 `TransformFieldSnapshotKey`（快照用小写 `position/rotation/scale`，与 `ApplyObjectSnapshot` 约定一致），修复撤销/重做静默跳过变换字段的问题 |
| `Editor/EngineEditor.cpp` · 选中同步 | `SyncSelectionFromViewport` 收集完整视口选中集（主选中置首）并调用 `SetMultiTarget`，空集或单项回退 `SetTarget` |

- 测试：`test_viewport_gizmo` 新增测试 `EditorInspectorTools.SanitizesMultiTargetsAndDetectsMixAndDeltas`、`InspectorPanel.MultiTargetSelectionIsSanitizedAndLockAware` 与 `InspectorPanel.ApplyMultiTransformDeltaOffsetsTargetsAndRecordsUndo`，总数 375→378；378/378 通过（112 个测试套件）。

#### 新一轮审计对齐（9.593）

审计发现性能分析器面板的“实时数据”与“火焰图”都只是声明：`SetFrameTime/SetDrawCalls/SetVertexCount` 三个 setter 全仓库没有调用点，对应字段永远是 0，实时帧信息从未渲染；`m_ShowFlameGraph` 初始化后从未被读取，头文件宣称的火焰图并不存在；模块页用 `TabItemButton`（按钮语义）实现，点击只写 `m_SelectedModule`，没有选中态反馈，用户无法判断当前停留在哪个模块；`FrameSample::cpuSamples`（含 name/startTimeMs/elapsedMs/depth）在整个面板中从未被可视化，只有帧级柱状图。

| 组件 | 说明 |
|------|------|
| `Editor/EditorProfilerTools.h` · 纯逻辑 | 新增 `EditorProfilerFrameVerdict{Unknown,Good,Warning,OverBudget}`、`IsValidEditorProfilerBudgetRange`、`ClassifyEditorProfilerFrameVerdict`（非有限/负帧时间与阈值倒置一律 `Unknown`，绝不误判为健康帧）、`EditorProfilerFrameVerdictLabel`；`ClampEditorProfilerModuleIndex`（负索引与空模块表收敛到 0，超界钳到末项）；`EditorProfilerFlameNode/EditorProfilerFlameGraph` 与 `BuildEditorProfilerFlameGraph(frames, maxDepth=8)`：按 (名称, 深度) 聚合 occurrences/totalMs/maxMs，跳过空名称与空帧，非有限/负耗时为 0，超出 `maxDepth` 的深度折叠到最深行，`rootTotalMs` 取全部 depth-0 耗时之和，节点按 深度升序→总耗时降序→名称升序 排序 |
| `Editor/ProfilerPanel.h/.cpp` · 实时帧头 | 删除三个从未被调用的 setter 与对应死字段，改为 `DrawLiveFrameHeader` 直接读 `ProfilerCore::GetLastFrame()`：帧序号、帧时间、预算判定（颜色 + `On Budget`/`Below 60 FPS`/`Below 30 FPS`）、FPS、CPU/GPU 毫秒、Draw Call 与 scope 数；无样本时显示禁用提示 |
| `Editor/ProfilerPanel.h/.cpp` · 模块页选中态 | 新增 `kModuleCount`、`SelectModule/GetSelectedModule`（经 `ClampEditorProfilerModuleIndex` Fail-Closed）与 `DrawModuleTabs`：选中模块高亮按钮配色，替代无状态 `TabItemButton` |
| `Editor/ProfilerPanel.h/.cpp` · CPU 火焰图 | 新增 `SetFlameGraphEnabled/IsFlameGraphEnabled/ToggleFlameGraph` 与 `DrawFlameGraph`：CPU 页提供 `Flame Graph` 复选框（`m_ShowFlameGraph` 首次被真正读取），按深度分行绘制按根耗时归一化的条块（最小宽度 1px、深度着色、宽度足够时内嵌名称、悬停显示名称/深度/出现次数/总耗时/峰值），无 scope 时显示禁用提示 |

- 测试：`test_viewport_gizmo` 新增测试 `EditorProfilerTools.BuildsFlameGraphRowsAndClassifiesFrameBudgets` 与 `ProfilerPanel.ClampsModuleSelectionAndTogglesFlameGraph`，总数 378→380；380/380 通过（113 个测试套件）。

#### 新一轮审计对齐（9.594）

审计发现 `DockspaceBuilder::SetupDefaultLayout()` 是空实现，注释错误地声称 ImGui 没有 DockBuilder API（`imgui_internal.h` 实际提供 `DockBuilderAddNode/SplitNode/DockWindow/Finish`）；`EditorLayoutSpec.h` 已定义的切分比例与窗口归属从未被运行时应用，传统工作台路径（`Application::Run` 中 `m_UseEngineEditorDockspace == false`）因此启动时所有面板全部漂浮。

| 组件 | 说明 |
|------|------|
| `Editor/EditorDockspaceLayoutTools.h` · 纯逻辑 | 新增 `EditorDockspaceRect/EditorDockspaceZoneBox/EditorDockspaceLayout`（`Find`、`CoveredArea`）、`IsValidEditorDockspaceExtent`、`IsValidEditorDockFraction`（严格 (0,1)）、`EditorDockZoneIndex`（越界枚举钳制到 Center）、`EditorDockspaceRectsOverlap`；`ComputeEditorDockspaceLayout(width,height,bottom,right,left,rightBottom)` 与 `DockBuilderSplitNode` 同序：先切满宽 Bottom，再对剩余节点切 Right、Left，右列再切上下（RightTop 占 `1-rightBottom`）；非有限/非正尺寸、任一比例越界、任一区域塌陷一律 `valid==false` 且矩形全零；`ResolveEditorDockZone(title,out)` 对未登记/空/null 标题返回 false 且不写输出 |
| `DockspaceBuilder.h` · 状态暴露 | 新增 `IsLayoutApplied()`/`GetDockedWindowCount()`；`Begin()` 仅在布局真正应用成功后才标记 `m_LayoutInitialized`，失败保持未初始化并在下一帧重试，避免留下没有停靠关系的空 DockSpace |
| `Editor/DockspaceBuilder.cpp` · 实际布局 | `SetupDefaultLayout()` 改为真实实现：校验工作区尺寸后调用纯逻辑切分，再依次 `DockBuilderRemoveNode/AddNode(DockSpace|PassthruCentralNode)/SetNodeSize/SplitNode(Down,Right,Left + 右列 Down)/DockWindow(逐条 kEditorDockEntries)/Finish`；跳过区域越界与空标题条目，并以 `Log::Info` 报告停靠窗口与区域数 |

- 测试：`test_viewport_gizmo` 新增测试 `EditorDockspaceLayoutTools.SplitsCanonicalZonesWithoutGapsOrOverlap`、`EditorDockspaceLayoutTools.RejectsInvalidInputFailClosed` 与 `DockspaceBuilder.StartsUnappliedAndExposesDockCount`，总数 380→383；383/383 通过（115 个测试套件）。

#### 新一轮审计对齐（9.595）

审计发现 `AnimationEditorPanel` 的状态机侧栏 `+ Bool` / `+ Float` 按钮是空实现（`{}`），参数无法创建；`UpdatePlayback()` 虽有实现但全仓零调用，点击 Play 后播放头冻结；删除状态节点只擦除节点本身，过渡端点不重映射，且允许重复/自环/非法过渡，AnyState 也能被设为默认状态。

| 组件 | 说明 |
|------|------|
| `Editor/Animation/EditorAnimationEditorTools.h` · 纯逻辑 | 新增 `AnimParameterType` 与 `AnimStateMachineParameter`、`AnimParameterTypeName`/`IsValidAnimParameterType`/`SanitizeAnimParameterFloat`/`NormalizeAnimParameterBaseName`/`MakeUniqueAnimParameterName`、`AddAnimStateMachineParameter`（唯一名、非法类型返回 -1）、`RemoveAnimStateMachineParameter`、`FindAnimStateMachineParameter`；`AnimStateMachineTransition` 与 `AddAnimStateMachineTransition`（拒绝越界/自环/重复边/非有限或负混合时长）；`RemoveAnimStateMachineNode` 删除相邻过渡并把其余端点大于被删下标的减一、`RemapAnimStateMachineSelectionAfterErase` 重算选中下标；`AdvanceAnimPlayback` 支持循环回绕、非循环到点停止、非法输入（非有限/非正时长/速度/dt）失败关闭保持不动 |
| `AnimationEditorPanel.h/.cpp` · 参数与图接线 | 公开参数增删/查询与状态机节点、过渡、默认状态操作 API；`SMTransitionData` 改为 `AnimStateMachineTransition` 别名；侧栏 `+ Bool`/`+ Float` 真实创建参数并按行渲染（Bool 复选框、Float 数值拖动且非有限值回退 0、行尾删除按钮）；右键删除节点/设为默认/引脚连线全部改走失败关闭助手，默认状态节点被删后自动回退到首个非 AnyState 节点，AnyState 拒绝设为默认 |
| `AnimationEditorPanel.cpp` · 播放时钟 | `OnImGui()` 每帧调用 `UpdatePlayback(ImGui::GetIO().DeltaTime)`，`UpdatePlayback` 改用 `AdvanceAnimPlayback`（同步 CurveEditor 播放头）；新增 `SetPlaying`/`SetLooping`/`IsLooping`/`SetPlaybackSpeed`（有限值钳制到 [0.1,5]，NaN 忽略）/`GetPlaybackSpeed`/`AdvancePlayback` 可测试入口 |

- 测试：`test_viewport_gizmo` 新增测试 `EditorAnimationEditorTools.AuthoringParametersTransitionsAndPlaybackFailClosed` 与 `AnimationEditorPanel.ParametersGraphAndPlaybackStayConsistent`，总数 383→385；385/385 通过（117 个测试套件）。

#### 新一轮审计对齐（9.596）

审计发现 `MainMenuBar` 偏好设置窗口把 `Graphics/Audio/Physics` 待编辑副本放在文件级 `static` 全局量里，并用函数内 `static bool initialized` 控制装载：点击标题栏 X 关闭不会重置 `initialized`，再次打开会显示上次未保存的陈旧草稿；所有输入无范围校验（负窗口尺寸、非法 MSAA/级联数可直接落盘）；`Save & Apply` 忽略 `Save()` 失败返回值且写完文件后不通知宿主“应用”，只能等文件监视轮询；`ImGui::Begin()` 返回 false（折叠/关闭）时仍继续绘制控件；另有零调用者的 `SetToggleDemoCallback` 死 API。

| 组件 | 说明 |
|------|------|
| `Editor/EditorPreferencesTools.h` · 纯逻辑 | 新增 `kEditorPreferencesPath`、`EditorPreferencesDraft` 与 `SanitizeEditorGraphics/Audio/PhysicsPreferences`：窗口 320..16384 × 240..16384、targetFPS 0..1000（0=不限）、renderScale 非有限/≤0 回退 1.0 后钳制 0.25..2.0、shadowMapSize 256..8192、MSAA 吸附 0/2/4/8、shadowCascades 1..4、shadowDistance 非有限回退 100 后钳制 0..500、音量非有限回退默认后钳制 0..1、audioChannels >0 取 min(512) 否则默认 32、物理迭代 1..64、gravityScale 非有限回退 1.0 后钳制 0..5；`LoadEditorPreferencesDraft` 读取并校验、`ApplyEditorPreferencesDraft` 校验后写回 `EngineSettings` 并返回洁净草稿 |
| `MainMenuBar.h/.cpp` · 实例草稿与失败可见 | 删除静态待编辑全局量、`static initialized` 与死 API `ToggleDemoCallback/SetToggleDemoCallback`；草稿/状态成为每个 MenuBar 实例成员；`LoadPreferencesDraft(path)` 每次打开菜单重新从磁盘装载并校验；`ApplyPendingPreferences(path)` 先 `Load` 保留未知键，再校验草稿、写入、检查 `Save()` 返回值：成功清空状态并触发 `SettingsAppliedCallback`，失败保留窗口并显示错误状态；`Restore Defaults` 填充默认值并提示尚未保存，`Cancel`/标题栏 X 丢弃草稿与状态；`ImGui::Begin` 返回 false 时不再绘制控件但仍配对 `End()` |
| `Editor/EngineEditor.cpp` · 即时应用 | `Init(Application*)` 通过 `SetSettingsAppliedCallback` 接线 `app->LoadEngineSettingsFile(kEditorPreferencesPath)`，使 Preferences 的 Save & Apply 写盘后立即重新加载并应用（不再等待文件监视轮询） |

- 测试：`test_viewport_gizmo` 新增测试 `EditorPreferencesTools.SanitizesPreferencesToRuntimeRanges` 与 `MainMenuBar.PreferencesDraftPersistsSanitizedAndFailsClosed`，总数 385→387；387/387 通过（119 个测试套件）。

#### 新一轮审计对齐（9.597）

审计发现生产 `EngineEditor` 从未初始化资产链路：`EditorAssetDatabase::Get().Initialize` 在引擎生产代码中零调用，`m_AssetBrowser.Init` 从未执行，`OnUpdate` 在无场景时提前 return 导致 `AssetBrowserPanel::OnUpdate` 永远不跑；因此生产 Asset Browser 绑定空数据库。另 `AssetBrowserPanel` 的所有“打开”入口都直接 `ShellExecuteA` 交给操作系统，`AnimationEditorPanel::OpenClip/OpenStateMachine` 全仓零调用者；重复双击同一 `.anim` 还会把同一 GUID 反复追加进 `m_Clips`，非法 GUID 也会被接受。

| 组件 | 说明 |
|------|------|
| `Editor/EditorAssetOpenTools.h` · 纯逻辑 | 新增 `EditorAssetOpenRoute {External, AnimationClip}`、`EndsWithAnimExtension`（大小写不敏感且要求有文件名主干）与 `ResolveEditorAssetOpenRoute(type, physicalPath)`：已知类型优先（`AnimationClip` → 内部编辑器；已知非动画类型即使扩展名为 `.anim` 也走外部），`Unknown` 才按 `.anim` 扩展名兜底，其余失败关闭到 `External`；`IsInternalEditorAssetOpenRoute` 判定内部路由 |
| `AssetBrowserPanel.h/.cpp` · 打开回调 | 新增 `AssetOpenCallback`/`SetAssetOpenCallback` 与 `NotifyAssetOpen`（目录、非法 GUID、空物理路径、无回调均失败关闭返回 false，回调携带 guid/path/type）；新增 `OpenAssetEntry` 统一处理目录导航、内部回调优先、否则回退 `OpenAssetExternally`；网格双击、列表双击与右键 Open 全部改走该入口 |
| `Editor/EngineEditor.cpp` · 生产接线 | `Impl` 新增 `DependencyTracker`；`Init` 在未初始化时对 `EditorAssetDatabase::Get()` 执行 `Initialize("assets/", "Library/")` + 首次 `ScanSync()`，随后 `m_AssetBrowser.Init(&db, &m_DepTracker)`，并注册打开回调把 `AnimationClip` 路由到 `m_Visibility.animationEditor = true` + `AnimationEditorPanel::OpenClip(guid)`；`OnUpdate(dt)` 在场景空判断之前调用 `m_AssetBrowser.OnUpdate(dt)`，保证文件监视/刷新队列持续运行 |
| `AnimationEditorPanel.h/.cpp` · 片段缓存 | `OpenClip`/`OpenStateMachine` 拒绝非法 GUID；`OpenClip` 按 GUID 查已有 `m_Clips` 缓存命中则复用下标并同步时长，不再重复追加；新增 `HasActiveAsset`/`GetClipCount`/`GetCurrentClipIndex` 供测试与宿主查询 |

- 测试：`test_viewport_gizmo` 新增测试 `EditorAssetOpenTools.RoutesAnimationClipsAndFallsBackExternally`、`AssetBrowserPanel.NotifiesAssetOpenCallbackAndFailsClosed` 与 `AnimationEditorPanel.OpenClipDeduplicatesByGuidAndRejectsInvalidGuid`，总数 387→390；390/390 通过（120 个测试套件）。

#### 新一轮审计对齐（9.598）

审计发现 `AnimationEditorPanel` 的 `File > Save Asset` 与工具栏 `Save` 两个入口只输出一条 `ENGINE_LOG_INFO` 日志就当作保存成功——典型“虚假可供性”；`OpenClip` 也从不读取磁盘上的 `.anim` 内容，已保存的轨道/关键帧/事件无法在重开后恢复，编辑器的片段状态完全没有持久化格式。

| 组件 | 说明 |
|------|------|
| `Editor/Animation/EditorAnimationClipSerialization.h` · 纯逻辑持久化 | 新增 `EditorAnimClipFile`（name/guid/duration/fps/tracks/events）与 `EngineAnimClip`/version=1 严格 JSON 文档；`IsValidEditorAnimClipFile` 校验非空 GUID、有限正时长/FPS、有限轨道范围与颜色、关键帧有限 time/value/tangents、inMode/outMode 0..4 与事件有限时间；`EditorAnimClipToJson` 确定性写出 track path/property/min/max/expanded/color 与 keyframe tangents/modes/selected、event parameter/selected；`ParseEditorAnimClipJson` 失败关闭（缺字段、类型错误、非法模式、颜色长度非 4、空 GUID 均拒绝且不写 out）；`SaveEditorAnimClipToFile` 先整体校验再写盘，`LoadEditorAnimClipFromFile` 捕获解析异常并在缺失/损坏文件时返回 false |
| `AnimationEditorPanel.h/.cpp` · 保存与打开接线 | 新增 `SaveActiveClip()`/`SaveClipToFile(path)`/`LoadClipFromFile(path)`；`SaveClipToFile` 从活动片段元数据与 CurveEditor 的 tracks/events/duration 构建快照，`SaveActiveClip` 解析 AssetDatabase 物理路径后写盘并在失败时记录警告；菜单 `Save Asset (Ctrl+S)` 与工具栏 `Save` 全部改为调用 `SaveActiveClip`，不再只打日志；`OpenClip` 在物理文件存在时按 GUID 匹配读取并替换缓存/重建 CurveEditor 轨道事件与时长（播放头与播放态复位），文件损坏或 GUID 不匹配则回退默认空片段；`LoadClipFromFile` 校验失败时保持当前面板状态不变，重复载入同一文件复用缓存且不堆叠片段 |

- 测试：`test_viewport_gizmo` 新增测试 `EditorAnimationClipSerialization.RoundTripsAndRejectsMalformedClipData` 与 `AnimationEditorPanel.SavesAndLoadsClipFilesFailClosed`，总数 390→392；392/392 通过（121 个测试套件）。

#### 新一轮审计对齐（9.599）

审计发现相机书签（Ctrl+1-9 保存 / 1-9 加载）只存在于进程内的文件级 `CameraBookmarkManager`，`Saved bookmark` 日志之后没有任何落盘动作，编辑器重启后所有保存的视角全部丢失；书签有效性校验也只是埋在 `EditorTools.cpp` 里的局部实现，无法被持久化路径复用。

| 组件 | 说明 |
|------|------|
| `Editor/EditorCameraBookmarkTools.h` · 纯逻辑校验与序列化 | 新增 `kCameraBookmarkSlotCount=10`、`CameraBookmarkTable`、`MakeDefaultCameraBookmarkTable`（默认名 Bookmark 1..10）；`IsValidCameraBookmark` 统一校验有限 position/focusPoint/distance/yaw/pitch/roll/orbitYaw/orbitPitch/FOV/正投影尺寸/近远裁剪面，pitch 限 [-90,90]、FOV 限 (0,180)、far > near；`CameraBookmarkTableToJson` 输出 `EngineCameraBookmarks` v1 文档（跳过无效槽位）；`ParseCameraBookmarkTableJson` 失败关闭（格式/版本错误、bookmarks 非数组、index 越界或重复、字段缺失/类型错误、Vec3 非 3 元有限数、orthographic 非 bool、有效性校验不通过均拒绝且不写 out）；文件保存/加载捕获异常 |
| `EditorTools.h/.cpp` · 管理器持久化 | `CameraBookmarkManager` 新增可配置存储路径：空路径保持纯内存（兼容现有单测），非空路径首次访问惰性装载，`SaveBookmark` 成功后创建父目录并写盘，写失败记录警告；`LoadBookmark/HasBookmark/HandleShortcuts` 先确保已装载；无效相机不覆盖原槽位；公开 `SaveCameraBookmarksToFile`/`LoadCameraBookmarksFromFile`/`SetCameraBookmarkStoragePath`/`GetCameraBookmarkStoragePath`，显式 Load 失败不破坏现有内存状态；`Capture/ApplyCameraBookmark` 改用共享的 `IsValidCameraBookmark` |
| `Editor/EngineEditor.cpp` · 默认存储 | `Init` 配置 `SetCameraBookmarkStoragePath("Library/camera_bookmarks.json")`，生产编辑器书签跨重启持久化 |

- 测试：`test_viewport_gizmo` 新增测试 `EditorCameraBookmarkTools.RoundTripsAndRejectsMalformedBookmarkFiles` 与 `EditorCameraBookmarkPersistence.SavesLoadsAndFailsClosed`，总数 392→394；394/394 通过（123 个测试套件）。

#### 网格编辑增强（9.445–9.544 对象级延伸）

| 组件 | 说明 |
|------|------|
| `FindMeshBoundaryLoops` | 确定性查找闭合流形边界环；非流形边界/开口链/非法网格返回空 |
| `FillMeshHoles` | 边界环中心三角扇补洞，继承相邻面材质并重建 Span，反向共享边保持流形绕序 |
| `BridgeMeshBoundaryLoops` / `BridgeMeshHoles` | 等边数边界环桥接为两三角/段条带；拒绝尺寸不匹配、共享顶点与非边界边 |
| `PokeMeshFaces` | 选中面替换为围绕质心新顶点的三三角扇，继承材质并重建 Span |
| `SolidifyMesh` | 沿面积加权顶点法线向内生成厚度壳层、反转内表面并沿边界环缝合侧壁，保持流形闭合 |
| `ClipMeshByPlane` | 平面裁剪并保留指定半空间：跨平面三角形拆分、边交点缓存去重、属性线性插值、材质/Span 保留、可选切面三角扇封口、压缩未引用顶点；退化平面/无裁剪结果 Fail-Closed |
| `BisectMeshByPlane` | 平面二分切割并保留两侧：跨平面三角形拆分为正/负多边形共享去重交点（属性线性插值）、材质/Span 保留、闭合拓扑保持；退化平面/非有限数据/未穿过任何三角形 Fail-Closed 且不改网格 |
| `EditorMeshSelectionTools.h` | 确定性的主流选择过滤：`FindMeshBoundarySelection`（边界顶点/边/面）、`FindMeshNonManifoldSelection`（>2 面共享边及孤立顶点）、`FindMeshLooseSelection`（未引用顶点）、`FindMeshSharpEdges`（二面角阈值锐边/边界边及端点/邻面）、`FindMeshLinkedFlatFaces`（从种子面沿共享边 BFS 选择夹角阈值内连通共面片）、`FindMeshFacesByNormal`（法线夹角阈值）、`FindMeshFacesByArea`（面积区间）、`FindMeshInteriorFaces`（三边均被 ≥3 面共享的内部面，输出面/角点/边并排序去重，无内部面/非法网格 Fail-Closed 且不改输出）、`FindMeshShortestVertexPath`（按欧氏边长加权确定 Dijkstra 最短顶点路径，非法索引/非有限坐标/不连通 Fail-Closed 且不改输出）、`FindMeshRandomSelection(mesh, mode, fraction, seed, out)`（确定性种子随机选择：Vertex/Edge/Face；稳定整数哈希阈值 fraction∈(0,1] 且同 seed 小比例包含于大比例；非法输入/空结果 Fail-Closed 不改输出，边按首入射角 id 排序去重）、`FindMeshFacesByMaterial(mesh, materialIndex, outFaces)`（按 MeshSpan 材质槽收集面索引并排序去重/钳制边界；无匹配/无效网格 Fail-Closed 不改输出） |
| `MakeRotationAroundAxis` / `MakeScaleAboutAxis` / `ToSphereMeshVertices` | 绕任意轴/枢轴旋转矩阵、单轴或均匀缩放矩阵、选中顶点向质心球面收拢（factor ∈ (0,1]）；非有限/越界输入 Fail-Closed |
| `EvaluateMeshModifierStack` | 非破坏性预览：将启用修改器按序求值到独立输出网格，失败不改输出且不触碰源网格；`ApplyMeshModifierStack` 委托该路径 |
| `EditorMeshModifierSerialization.h` | 修改器栈 schema v1 JSON/文件持久化：全部 24 类修改器字符串类型（含可选 `frequency` 字段缺失默认 1.0、可选 `screwOffset` 字段缺失默认 0.0）、enabled/amount/axis/count/segments/screwOffset 严格类型与范围校验，未知类型/越界/非有限/错误版本拒绝且不改输出；`MeshModifierStack` 提供 `SetType`/`Clear` |
| `EditorMeshBoxSelect.h` | 屏幕空间矩形框选 `SelectMeshSubElementsInScreenRect`：world×viewProjection 投影、顶点/边/面触摸或完全包含两种模式、边段与矩形/三角形相交及矩形角点在三角形内判定；非法矩阵/视口/矩形 Fail-Closed 且不改输出，元素 id 排序去重 |
| `EditorMeshCircleSelect.h` | 屏幕空间圆形框选 `SelectMeshSubElementsInScreenCircle`：world×viewProjection 投影、顶点/边/面触摸（点/线段距离/三角形与圆心）或完全包含模式、圆内点与线段最近距离判定；非法矩阵/视口/圆心/半径/非有限坐标 Fail-Closed 且不改输出，元素 id 排序去重 |
| `EditorMeshLassoSelect.h` | 屏幕空间套索（手绘多边形）框选 `SelectMeshSubElementsInScreenLasso`：even-odd 点在多边形内、边/面触摸（端点在内/线段相交/多边形点在三角形内）或完全包含模式；非法矩阵/视口/少于 3 点/非有限点/非有限坐标 Fail-Closed 且不改输出，元素 id 排序去重 |
| `EditorMeshSnap.h` | 网格吸附查询：`RaycastMesh`（世界空间双面 Möller–Trumbore 最近命中点/法线/面索引/距离）、`ClosestPointOnMesh`（三角形最近点与 maxDistance）、`SnapToNearestMeshVertex`（最近顶点与索引）；输入/矩阵/射线校验，未命中不改输出、`ClosestPointOnMeshEdge(mesh, worldMatrix, queryPoint, maxDistance, outPoint, outFaceIndex*, outEdgeIndex*)`（变换后三角形边最近点，确定性面/边顺序，可选输出面与角点边 id；非法输入/未命中 Fail-Closed 不改输出） |
| `EditorMeshCleanup.h` | 主流网格清理管线：`RemoveDegenerateMeshFaces`（重复顶点/近零面积面）、`RemoveDuplicateMeshFaces`（无序顶点三元组重复面保留首个）、`CleanupMesh`（临时副本上顺序焊接→退化→重复→孤立点，报告前后统计/移除数，无效选项或不合法网格不改原网格，保留材质 Span 并压缩顶点）、`RemoveMeshInteriorFaces`（删除所有边均 >=3 面共享的内部面并压缩顶点/保留 Span 材质；无内部面或无效网格 Fail-Closed 不改网格）、`MeshCleanupOptions.removeInteriorFaces` 与报告 `removedInteriorFaces` |
| `DecimateMeshByClustering` | 顶点聚类减面：按 `cellSize` 体素合并同格顶点、丢弃退化面并压缩顶点/重建 Span；无合并为成功无操作，非法网格/非正/非有限 cellSize 或结果无面 Fail-Closed 且不改网格 |
| `EditorMeshComponents.h` | 松散连通部件分析/清理：`SplitMeshIntoComponents`（按顶点/边连通分量确定性拆分并保留属性/材质/Span，孤立顶点为单点部件）、`RemoveSmallMeshComponents(minVertices)`（移除小于阈值部件，至少保留一个部件）、`KeepLargestMeshComponent`（保留最大分量）、`SeparateMeshLooseParts(source, outBase, outParts)`（最大分量留在 outBase，其余分量按原分量顺序输出到 outParts，孤立顶点为单点部件，保留属性/标志/材质/Span）；无变化/非法输入 Fail-Closed 且不改输出 |
| `EditorMeshSeparation.h` | 面区域分离：`SeparateMeshFaces(source, faces, outSeparated, outRemaining)` 将选中面拆为独立压缩网格、其余面保留在剩余网格，保留顶点属性/标志/面材质/Span，共享边界顶点按需复制，未被任何面引用的孤立顶点留在剩余网格；`SeparateMeshByMaterial(source, outBase, outParts)` 按材质槽分组（无覆盖面归材质 0），最大材质组（面数并列取最低材质索引）留在 outBase，其余按材质升序输出到 outParts，保留属性/标志/材质/Span；空选择/越界面/全选/单材质/非法网格 Fail-Closed 且不触碰输出 |
| `EditorMeshAnalysis.h` | 确定性网格统计：`ComputeMeshStatistics` 输出顶点/三角面/唯一边/边界边/非流形边/绕序冲突边/孤立顶点/连通分量/退化三角/欧拉示性数/表面积/有符号体积/包围盒与 `isClosedManifold`；校验索引、空顶点与所有坐标/面积/体积有限，失败不改输出 |
| `EditorMeshJoin.h` | 网格对象合并：`JoinMeshInto(target, source, sourceToTarget)` 将 source 顶点按局部变换（法线/切线逆 transpose 处理并归一化法线）并入 target，索引偏移、顶点标志对齐合并、Span 偏移追加（保留材料与 node/transform 元数据）；校验双网格非空合法、变换有限非奇异、结果属性有限与索引不溢出，失败不修改 target |
| `EditorMeshOrigin.h` | 网格原点工具：`ComputeMeshBoundsCenter`（全顶点包围盒中心，非法/空/非有限 Fail-Closed 且不改输出）、`ShiftMeshToLocalOrigin`（全部顶点减 localOrigin，保留属性/标志/材质/Span，失败不改网格）、`ComputeMeshOriginLocalShift`（局部矩阵线性部分×localOrigin，忽略平移分量）、`BakeTransformIntoMesh`（全顶点按矩阵烘焙位置并按逆 transpose 处理法线/切线，保留索引/标志/材质/Span）、`IsIdentityMat4`（带容差与有限校验的单位矩阵判定） |
| `TwistMeshVertices` / `TaperMeshVertices` | 沿轴线性 Twist（角度 0→angleDegrees，随轴坐标插值并同步旋转位置/法线/切线）与 Taper（垂直轴缩放 1→factor，法线/切线逆缩放）；退化跨度、零/非法角度、1/非法缩放与非法轴 Fail-Closed 且不改网格 |
| `BendMeshVertices` | 沿轴弧线 Bend：轴坐标映射为 `(bendAxis, offsetAxis)` 平面圆弧（最小轴坐标 0→最大总角度），法线/切线随局部弧角旋转；非法/相同轴、零/非有限角、退化跨度 Fail-Closed 且不改网格 |
| `MirrorMeshGeometry` / `ArrayMeshGeometry` | 整网格镜像（反向绕序 + 可选阈值焊接）与沿轴 N 份阵列，保留材质/Span/顶点标志 |
| `RadialArrayMeshGeometry` | 绕轴枢轴径向阵列：按倍率步进旋转追加 count-1 份副本，位置/法线/切线同步旋转，保留材质/Span/顶点标志；非有限变换/非法轴/count 0..256 Fail-Closed |
| `ExtrudeMeshFaceRegion` | 主流面区域挤出：选中面共享一份平移后新顶点并替换为移动端盖面，仅区域边界边生成侧壁（内部边不重复建墙），保留未选中面/材质/Span 并压缩未引用旧内部顶点；空/非法选择、非有限/零偏移 Fail-Closed |
| `ExtrudeMeshFaceRegionTransformed` / `SpinMeshFaceRegion` | 任意仿射变换面区域挤出返回值新端盖面索引；Spin 绕轴枢轴按 steps 段逐步旋转端盖并桥接相邻环（共享顶点/边界侧壁），steps 1..64、零角/非法轴/非有限输入 Fail-Closed 且不改网格 |
| `ScrewMeshFaceRegion` | 螺旋成型：每 step 组合绕轴枢轴旋转 `angleDegrees/steps` 与沿轴平移 `screwOffset/steps` 并挤出桥接相邻环；支持零角非零螺距的阶梯直挤出；零角零螺距、非有限参数、steps 0/65、非法轴/面/枢轴均 Fail-Closed 且不改网格 |
| `MergeMeshVerticesToTarget` | 顶点合并到活动目标：将选中顶点重映射到指定目标顶点（保留目标位置），丢弃退化三角形、压缩未引用顶点并保留材质/Span/顶点标志；空选择、非法/非有限目标、无实际合并、越界索引或结果无面 Fail-Closed 且不改网格 |
| `RipMeshVertices` | 顶点撕裂/分割：选中顶点按相邻面数量复制（首面保留原点，其余副本按 `ripOffset` 平移），保持面索引/材质/Span/顶点标志；无可分割多面顶点、非法索引或非有限偏移 Fail-Closed 且不改网格 |
| `ShadeMeshFlat` / `ShadeMeshSmooth` | 平直着色按三角面拆分为独立顶点并写入面法线（保持面顺序/材质 Span/标志）；平滑着色按 1e-4 位置分组共享归一化邻面法线并去重共面三角贡献，不改拓扑；空/退化网格 Fail-Closed |
| `SplitMeshBySharpEdges` | 锐边边分离：按面法线二面角阈值 (0..180°) 对共享流形边判定；每个顶点通过非锐共享边并查集划分平滑扇区并复制顶点，保持面顺序/顶点属性/标志/材质 Span；无锐边为成功无操作；非法网格/阈值/退化面/非有限值 Fail-Closed 且不改网格 |
| `EditorMeshSort.h` | 元素排序：`SortMeshVerticesByAxis(origin, axis, descending)`（按顶点位置沿轴有符号偏移稳定排序并重映射索引/属性/标志，Span 范围因索引一致重映射保持有效）、`SortMeshFacesByAxis`（按面质心偏移稳定重排三角索引与面材质并重建 Span）、`SortMeshFacesByMaterial`（按材质槽升序稳定分组、无覆盖面归 0，重建连续 Span）；已排序/单材质/非法输入/非有限质心均 Fail-Closed 且不改网格 |
| `ComputeMeshConvexHull` | 凸包：去重位置（1e-5 网格）后按有向边旋转包装（gift wrapping）枚举外向三角面；种子边由 XZ 投影 2D 包装 + 支撑垂直平面最低/最高点保证收敛；共面簇（四边形/N 边形/面上共线点）按平面内 2D 凸包（单调链去共线）的最小字典序顶点做扇形三角化并以支撑平面校验收敛结果，保证同一面各边推导出一致对角线；输出保留源顶点属性/标志，丢弃输入索引与 Span；少于 4 点/共线/共面/非有限/数值退化（面数超过 2V-4 或包装不收敛）Fail-Closed 且不触碰输出 |
| `FlipMeshEdge` | 翻转流形边三角剖分对角线：将 (a,b,c)/(b,a,d) 替换为 (a,d,c)/(d,b,c)；拒绝边界/非流形边、绕序不一致、对边已存在、退化结果与非法索引且不改网格 |
| `InsetMeshFaceRegion` | 面区域整体内插：围绕选中区域顶点质心按 (1-fraction) 缩放并复用区域挤出拓扑生成内端盖与边界环带（内部顶点不重复）；fraction 需在 (0,1)，非法网格/选择/参数 Fail-Closed 且不改网格 |
| `DisplaceMeshVertices` | 确定性程序化噪声置换：沿面积加权顶点法线按频率/振幅正弦叠加位移（负振幅反向），回退存储法线；零/非有限振幅、非正/非有限频率与非法顶点 Fail-Closed 且不改网格 |
| `LoopSubdivideMesh` | 三角网格 Loop 平滑细分：边界顶点 3/4+1/8+1/8、内部顶点 beta 掩码、边界边中点线性平均、流形内边 3/8+3/8+1/8+1/8，每三角拆 4 面并插值 UV/顶点色/切线/重算法线；非流形边/退化/非有限输入 Fail-Closed 且不改网格 |
| `RandomizeMeshVertices` / `ShearMeshVertices` / `InflateMeshVertices` | 确定性种子扰动、双轴剪切、按面积加权顶点法线膨胀；全部 all-or-nothing |
| `InvertMeshVertexColors` | 顶点色反转：RGB 通道取 1-x（可选 alpha 反转）；空选择/越界顶点/非有限颜色拒绝且不改网格；`InvertSelectedMeshVertexColors` 优先按子元素选择、无选择时回退到全部被引用顶点，入撤销栈并清理子选择 |
| `EditorMeshProportional.h` | 网格编辑模式比例编辑（软选择）：按到最近选中顶点的距离与共享衰减曲线计算每顶点权重，支持加权平移与加权矩阵变换并重算法线；选中顶点权重恒为 1、`connectedOnly` 模式（按三角边邻接的多源 Dijkstra 测地距离；不可达/超出半径顶点权重 0），平移/矩阵变换均支持该开关 |
| `MeshModifierType` 扩展 | 修改器栈新增 `Mirror`/`Array`/`RadialArray`/`Bevel`/`Smooth`/`Inflate`/`FillHoles`/`Poke`/`Solidify`/`Twist`/`Taper`/`Bend`/`Decimate`/`SubdivisionSurface`/`Cast`/`Shear`/`Displace`/`Screw`（全网格以包围盒中心为枢轴调用 `ScrewMeshFaceRegion`，angle=amount、pitch=screwOffset、steps=segments）/`EdgeSplit`（amount 为 0..180° 二面角阈值调用 `SplitMeshBySharpEdges`）/`ConvexHull`（调用 `ComputeMeshConvexHull` 替换为凸包），带 `axis`/`count`/`segments` 校验 setter |
| `ViewportPanel` 网格 API | 新增补洞/桥接/Poke/实体化/平面切割/镜像/阵列/扰动/剪切/膨胀方法（统一经 `ApplyMeshEdit` 入撤销栈）；新增 `SelectMeshBoundary`/`SelectMeshNonManifold`/`SelectMeshLooseVertices`/`SelectMeshSharpEdges`/`SelectMeshFacesByNormal`/`SelectMeshFacesByArea`/`SelectMeshInteriorFaces` 选择过滤（Select Advanced 子菜单新增 Sharp Edges 30°/60°/90° 与 Interior Faces）；新增 `SelectMeshLinkedFlatFaces(5/15/30/45°)` 与 Linked Flat Faces 子菜单；新增枢轴感知 `RotateSelectedMeshElement(degrees, axis)` / `ScaleSelectedMeshElement(factor, axis)`（Median/Active/Bounds/Cursor 枢轴）、`ToSphereSelectedMeshVertices`、`SnapSelectedMeshVerticesToCursor`；网格移动/变换在开启比例编辑时自动套用软选择权重；上下文菜单（含 Clip Plane/Bisect Plane 原点预设、Select Advanced、Rotate/Scale Around Pivot、To Sphere）与 Modifier Stack 菜单同步提供入口；新增 `BisectSelectedMeshByPlane`；Modifier Stack 菜单支持逐项编辑 amount/axis/count/segments 与保存/加载 JSON，视口新增 `SaveSelectedModifierStackToFile`/`LoadSelectedModifierStackFromFile`；新增 `SelectMeshSubElementsInScreenRect` 并在编辑模式拖拽框选时优先按顶点/边/面模式执行屏幕矩形框选（支持 Ctrl/Shift 追加），新增 `SelectMeshSubElementsInScreenCircle` 并支持 Alt+拖拽以按下点为圆心的圆形框选与圆形覆盖层/半径气泡，新增 `SelectMeshSubElementsInScreenLasso` 并支持 Shift+Alt 拖拽记录鼠标轨迹的套索框选与折线覆盖层/点数气泡（Ctrl 追加）；新增 `SnapCursorToSelectedMeshSurface`/`SnapCursorToSelectedMeshSurfaceAt`/`SnapCursorToSelectedMeshClosestPoint`/`SnapCursorToSelectedMeshVertex` 点击/射线/最近点/最近顶点吸附游标，3D Cursor 菜单新增 under-mouse 表面吸附入口；新增 `CleanupSelectedMesh`/`RemoveSelectedMeshDegenerateFaces`/`RemoveSelectedMeshDuplicateFaces` 与 `Mesh Cleanup` 子菜单（全清理/退化面/重复面/按距离焊接）；新增 `TwistSelectedMeshVertices`/`TaperSelectedMeshVertices` 及 Twist/Taper Selection 上下文菜单与修改器入口；新增 `RadialArraySelectedMeshGeometry` 与 `Radial Array (Origin)` 上下文菜单/修改器入口；新增 `ExtrudeSelectedMeshFaceRegion` 与 `Extrude Region (+0.5 Z)` 上下文菜单入口；新增 `SpinSelectedMeshFaces` 与 `Spin Faces` 上下文菜单（Z 90°×4 / Z 360°×8 / X/Y 90°×4）；新增 `BendSelectedMeshVertices` 与 `Bend Selection` 上下文菜单及 Bend 修改器入口；新增 `ScrewSelectedMeshFaces` 与 `Screw Faces` 上下文菜单（Z 360°×8(+1.0) / Z 720°×16(+2.0) / Z 180°×6(+0.5) / X 360°×8(+1.0)）；新增 `DecimateSelectedMesh` 与 Mesh Cleanup 菜单 Decimate 0.25 及 Decimate 修改器入口；新增 `RemoveSmallSelectedMeshComponents`/`KeepLargestSelectedMeshComponent` 与 Mesh Cleanup 菜单（删除小于 4 顶点的松散部件、保留最大松散部件）；新增 `RipSelectedMeshVertices` 与 `Rip/Split Vertices` 上下文菜单（Split Only / ±轴 0.2 撕裂）；新增 `MergeSelectedMeshVerticesToActive` 与 `Merge at Active Vertex` 上下文菜单入口；新增 `SeparateSelectedMeshFaces`（经宿主 `SetSeparateMeshCallback` 创建独立网格对象，回调缺失或拒绝则 Fail-Closed 不改源网格）与 `Separate Faces` 上下文菜单入口；新增 `SelectMeshShortestVertexPath(start, end, additive)`/`SelectMeshShortestPathBetweenSelected` 与 `Shortest Path (Selected)` 顶点上下文菜单入口；新增 `ComputeSelectedMeshStatistics` 与 Mesh Cleanup 菜单 Print Mesh Statistics 日志输出（V/F/E/边界/非流形/绕序冲突/孤立点/连通分量/退化面/面积/体积/闭合流形）；新增 `SeparateSelectedMeshLooseParts`（经宿主 `SetSeparateLoosePartsCallback` 为各松散部件创建对象，回调缺失或拒绝则 Fail-Closed 不改源网格）与 Mesh Cleanup 菜单 Separate Loose Parts；新增 `SeparateSelectedMeshByMaterial`（复用宿主部件回调，建议名 `<Name> Mat`，源对象保留最大材质组）与 Mesh Cleanup 菜单 Separate By Material；新增 `CanJoinSelectedMeshObjects`/`JoinSelectedMeshObjects`（宿主 `SetSceneJoinCallback` 将多选网格对象变换并入活动对象、删除来源对象并记录删除与几何撤销，拒绝来源含子级/无效网格）与上下文菜单 Join Selected Objects；新增 `CanSetSelectedMeshOrigin`/`SetSelectedMeshOriginToGeometry`/`SetSelectedMeshOriginToCursor`（平移网格局部原点到包围盒中心或 3D 游标位置并补偿对象变换保持世界几何不变，入 Transform + MeshGeometry 撤销并清理子选择）与上下文菜单 Origin to Geometry/Origin to 3D Cursor；新增 `CanApplySelectedMeshTransform`/`ApplySelectedMeshTransform`（将对象局部变换烘焙进网格顶点并将变换重置为单位，保持世界几何不变，入 Transform + MeshGeometry 撤销并清理子选择；单位变换拒绝为无操作）与 `ResetSelectedObjectTransform`（局部 TRS 重置为单位、已是单位拒绝）及上下文菜单 Apply Transform to Mesh/Reset Transform；新增 `ShadeSelectedMeshFlat`/`ShadeSelectedMeshSmooth` 与 Shading 上下文菜单；新增 `EdgeSplitSelectedMesh(thresholdDegrees)` 与 Shading 菜单 `Edge Split 45 deg`；新增 `ConvexHullSelectedMesh` 与 Solidify 菜单旁 `Convex Hull` 上下文菜单入口；新增 `SortSelectedMeshVertices(axis, descending)`/`SortSelectedMeshFaces(axis, descending)`/`SortSelectedMeshFacesByMaterial()` 与 `Sort Elements` 上下文子菜单（Vertices by Axis X/Y/Z 升降、Faces by Axis X/Y/Z 升降、Faces by Material）；新增 `FlipSelectedMeshEdge` 与 Flip Edge 上下文菜单入口；新增 `InsetSelectedMeshFaceRegion` 与 `Inset Region 25%` 上下文菜单入口；新增 `LoopSubdivideSelectedMesh` 与 `Loop Subdivide (Smooth)` 上下文菜单入口；Modifier Stack Add 菜单新增 Subdiv Surface（1-4 迭代，segments）、Cast To Sphere、Shear X into Y、Displace、Screw Z 360°×8(+1.0)、Edge Split 45 deg、Convex Hull 与对应 axis/segments/frequency/screwOffset/角度参数编辑；新增 `DisplaceSelectedMeshVertices` 与 Displace Selection 子菜单；Set Vertex Color 菜单新增 Invert RGB/Invert RGBA 入口、`SelectMeshRandomElements(fraction, seed)`（按当前子元素模式随机选择并更新子元素集，Select Advanced 菜单新增 Random 25%/50%/75% 入口）、`RecalculateSelectedMeshFacesOutside()`（Recalculate Outside 绕序/外向修复并重算法线入撤销栈）与 `RemoveSelectedMeshInteriorFaces()`（删除内部面入撤销栈），菜单新增 Recalculate Outside / Remove Interior Faces、`SnapCursorToSelectedMeshEdge(queryPoint, maxDistance)`（3D 光标吸附选中网格最近边，失败不改光标）、`SelectMeshFacesByMaterial` 改走 `FindMeshFacesByMaterial` 纯函数 |

#### 对象级对齐与吸附（9.456–9.464）

| 组件 | 说明 |
|------|------|
| `PlanSelectionDropToFloor` / `SnapSelectedObjectsToGrid` | 对象模式多选落地计划（世界 AABB 最小 Y 对齐地面，已在地面/无效输入返回空计划）与逐对象世界原点网格吸附计划（有限正网格、已对齐对象省略）；`ViewportPanel` 提供 `DropSelectedObjectsToFloor`/`SnapSelectedObjectsToGrid` 走统一 `ApplyAlignmentUpdates` 撤销，上下文菜单新增 Drop to Floor / Snap to Grid 入口 |
| `PlanSelectionDropToSurface` | 逐对象世界包围盒中心向下射线命中场景角色网格表面（排除选中根及其后代），按最近目标命中计算 Y 落地增量；无命中/已贴合/非法 maxDistance/空输入返回空计划；`ViewportPanel::DropSelectedObjectsToSceneSurface` 经 SceneObjectsProvider 取目标并统一入撤销栈，上下文菜单新增 Drop to Scene Surface |
| `PlanSelectionScaleAlign` | 将参考对象的世界缩放复制到其他选中对象并保持各自世界位置与旋转；校验参考在选中集内、分解成功、缩放有限且非零；`ViewportPanel::AlignSelectionScaleToActive` 经 `ApplyAlignmentUpdates` 入撤销栈，Align 菜单新增 Scale to Active |
| `PlanSelectionSnapToActive` | 将每个选中对象的世界原点平移到参考对象的世界原点（主流 Selection to Active 吸附）；已在目标位（1e-6 容差）的对象从计划中省略使重复调用为无操作；参考缺失/空输入返回空计划；`ViewportPanel::SnapSelectionToActive` 经 `ApplyAlignmentUpdates` 入撤销栈，Align 菜单新增 Selection to Active |

#### 共享基础层（Phase F，9.404–9.406）

| 组件 | 说明 |
|------|------|
| `EditorCanvas2D.h` | 通用 2D 交互画布：窗口↔世界坐标映射、DPI、光标中心缩放、自适应网格线与坐标轴、框选矩形、最近点命中；拒绝非有限值 |
| `EditorIncrementalTransaction.h` | 稀疏增量事务：记录/提交/取消/预览生命周期与有界撤销/重做 |
| `EditorSurfaceBrush.h` | 可插拔表面笔刷：射线命中 provider、衰减曲线（线性/平滑/常量等）、镜像对称、懒鼠标采样 |

#### UV 编辑器（M1，9.407–9.412）

| 组件 | 说明 |
|------|------|
| `EditorUvDocument.h` | UV 文档：多通道、网格同步、写回网格、内容哈希、`Get/SetVertexUvChannel`、`CopyUvChannel`/`SwapUvChannels`/`ClearUvChannel`（跨通道拷贝/交换/清空；非法网格、越界/同通道、非有限 UV 均 Fail-Closed 不改网格） |
| `EditorUvSelection.h` | UV 元素选择（顶点/边/面）、框选、`GrowSelection`/`ShrinkSelection`（顶点按边邻接、边按共享顶点、面按共享边逐级扩展/收缩；岛模式拒绝、空选择/无变化/收缩为空拒绝且保持选择）、扩展/反选与命中测试、`SelectOverlapping(additive)`/`SelectDegenerate(additive)`（UV 面两两交叠面积 > 1e-7 / UV 面积 <= 1e-10 退化面，按当前模式映射到面/顶点/边/岛；无命中或无效文档 Fail-Closed 保持选区，支持 additive 追加） |
| `EditorUvUnwrap.h` | 平面/盒/柱投影、`ProjectSphericalUvDocument`（U=经度 atan2 归一 0..1、V=纬度 asin(轴向/全半径) 0..1， tileSize 缩放与 vOffset 偏移，原点退化安全）、展开、`AverageUvIslandScale`（按场景面积加权平均纹理密度围绕各岛 UV 包围盒中心缩放所有岛，保持岛中心位置；非法/退化面积/非有限值 Fail-Closed）、打包与岛处理（`PackUvIslands` 可选 `allowRotation` 将高于宽的岛旋转 90° 排布，密度/间距保持；非法参数 Fail-Closed） |
| `EditorUvDiagnostics.h` | 翻转/重叠/退化等诊断指标与热力图 |
| `EditorUvEditorState.h` | 选择/变换/固定/稀疏撤销、`GrowSelection`/`ShrinkSelection` 包装、`ProjectSpherical` 整文档应用与写回、网格选择同步与写回、`AverageIslandScale` 整文档应用、`SelectUvOverlaps`/`SelectUvDegenerate` 问题选择包装、`WeldSelectionUv(tolerance)`/`MergeSelectionUvAtCenter()` 合并并单步写回绑定通道与网格、`CopyChannelTo(target)`/`SwapChannelWith(other)`/`ClearChannel(channel)`（拷贝当前文档到目标通道、交换并重载活动通道保留模式、清通道；校验失败不改网格，成功更新同步哈希）、`Pack(padding, allowRotation)` 透传旋转选项、`NormalizeSelectionToTile(padding)`（归一化选区并单步写回绑定网格通道） |
| `EditorUvLayoutTools.h` | 布局工具：对齐、分布、拉直、翻转、90° 旋转、`WeldUvSelectionByDistance(controller, tolerance)`（未固定选中顶点按距离 <= tolerance 确定性并查集聚类至双精度簇均值，单步稀疏撤销）与 `MergeUvSelectionAtCenter`（移至未固定顶点质心）；少于 2 个未固定顶点/非法 tolerance/无变化 Fail-Closed 不改文档或历史，固定顶点保持固定、`NormalizeUvSelectionToTile(controller, padding)`（未固定选中顶点保持宽高比等比适配 `[padding, 1-padding]²` 且短轴居中；非法 padding/退化/无变化 Fail-Closed 不改文档或历史，固定顶点保持固定并排除出边界，单步稀疏撤销） |
| `UvEditorPanel.h/.cpp` | 可停靠 UV 面板：工具栏（含 Planar/Box/Cylindrical/Sphere 投影、Avg Scale、More/Less）、画布、框选/拖拽、棋盘格/热力叠加、属性与诊断栏、Layout 栏 `Weld Tolerance` 输入与 `Weld Selected`/`Merge at Center` 按钮、Diagnostics 栏 `Select Overlaps`/`Select Degenerate` 按钮、Target 栏 Channel Tools（目标通道下拉 + `Copy To`/`Swap With`/`Clear Channel` 按钮）、Pack 行 `Rotate Islands` 复选框、Layout 栏 `Norm Pad` 输入与 `Normalize 0-1` 按钮 |

#### 材质节点图（M2，9.413–9.419）

| 组件 | 说明 |
|------|------|
| `MaterialGraph/MaterialGraph.h` | 类型化端口与值兼容、31 类节点（含 Noise / Fract / Fresnel / Checker 程序化节点与 Abs/Saturate/Step/ComponentMask/Swizzle/Min/Max/Append 等数学节点）、稳定节点/连线 ID、Kahn 环检测与严格校验、Fail-Closed 增删改连 |
| `MaterialGraph/MaterialGraphCompiler.h` | CPU 求值与标量/向量/颜色广播、PBR `MaterialSurface`、`ApplyMaterialSurfaceToPbr`、确定性 GLSL 330 生成、纹理槽排序；`PreparedMaterialEvaluation` 一次校验/拓扑/索引预计算后多次求值、`MaterialNoiseHash2D`/`MaterialValueNoise2D` 确定性值噪声（整数哈希 + smoothstep，CPU 与 GLSL 一致，Noise 未连接 UV 默认 vUV；GLSL helper 仅含 Noise 节点时发射）、`Fract` 节点（CPU/GLSL `fract`）、`Fresnel`/`Checker` 节点（`MaterialFresnel3D` Schlick 式 1-N·V 幂、`MaterialCheckerValue2D` 2D 棋盘奇偶；context 新增 normal/viewDirection，CPU 与 GLSL helper 同步，GLSL 仅含对应节点时发射 `uMaterialNormal`/`uMaterialViewDir`/`MgMaterialFresnel` 与 `MgMaterialChecker`）、`Abs`/`Saturate`/`Step` 逐分量节点（CPU 与 GLSL `abs`/`clamp`/`step` 同步，Step 阈值 values[0] 默认 0.5）、`ComponentMask`/`Swizzle` 节点（逐分量 0/1 掩码与 `.xyzw` 通道重排，CPU/GLSL 同步，越界选择器钳 0..3）、`Min`/`Max`/`Append` 节点（逐分量最小/最大与 Vec3+Float 组装为 Vec4，CPU 与 GLSL `min`/`max`/`vec4((A).xyz,(B).x)` 同步） |
| `MaterialGraph/MaterialGraphSerialization.h` | Schema v1 确定性 JSON/文本/文件读写，严格反序列化；剪贴板子图复制/粘贴与 ID 重映射、失败回滚 |
| `MaterialGraph/MaterialGraphEditorState.h` | 选择、有界快照撤销/重做、节点/连线命令、拖拽预览事务（`PreviewMoveSelection(delta, gridSize=0)` 支持可选网格吸附，非有限/负网格拒绝）、复制/粘贴/复制选中、批量位置命令、`SnapSelectedNodesToGrid(gridSize)`（选中节点位置按最近 `gridSize` 取整，可撤销；非法网格/空选择/无变化拒绝）、`ClearHistory`（清空撤销/重做栈）、`LastError()` 最近失败原因与 `TakeLastError()`（读取并清空，供状态栏一次性展示） |
| `MaterialGraph/MaterialGraphPreview.h` | CPU RGBA8 球体预览：棋盘背景、等距柱状 UV、切线空间法线映射、Blinn-Phong PBR、Alpha 合成、Gamma 2.2；设置校验与纹理 provider Fail-Closed、向求值上下文提供球面几何法线与视线方向以支持 Fresnel |
| `MaterialGraph/MaterialGraphLayout.h` | 节点尺寸/目录搜索、最长路径 DAG 自动布局与重心迭代、对齐/分布（含间距/空间校验）、原子应用 |
| `MaterialGraphPanel.h/.cpp` | 可停靠材质图面板：工具栏（文件/历史/剪贴板/自动布局/对齐分布）、平移缩放画布、节点拖动事务、引脚拉线、搜索目录、属性检查器、校验问题列表、无 GL 上下文的 CPU 预览绘制、画布键盘快捷键（Delete 删除、Ctrl+Z/Y 撤销/重做、Ctrl+C/V/D 复制/粘贴/复制选中、Ctrl+A 经 `SelectAllNodes` 全选、方向键经 `NudgeSelectedNodes` 微移选中节点（`kNodeNudgeStep=5`，Shift 为 `kNodeNudgeLargeStep=50`），均经状态层入撤销并置预览失效）、Grid 输入与 `Snap Grid` 按钮（`SnapSelectedNodesToGrid` 对齐网格）、`Snap Drag` 复选框（`SetSnapDragToGrid`/`SnapDragGridSize`，拖拽预览传入有效网格）、`Clear History` 按钮（`ClearHistory()`，无历史拒绝）、`Status()`/`IsStatusOk()` 与 `AddNodeAtCanvasCenter(kind)`（调色板加节点：失败时消耗状态 `LastError()` 并以 `"<fallback> (<reason>)"` 追加到状态文本、缓存给 Validation 区 `Last error` 显示；成功时清空）、Noise 节点检查器 Scale 拖拽输入（`SetNodeValue` 校验并标记编辑，成功/失败状态反馈）、Fresnel 检查器 Exponent（0..32）与 Checker Scale 拖拽输入（`SetNodeValue` 校验并标记编辑，成功/失败状态反馈）、Step 检查器 Edge 拖拽输入（`SetNodeValue` 校验并标记编辑，成功/失败状态反馈）、ComponentMask X/Y/Z/W 复选框与 Swizzle 四通道下拉检查器 |

#### 动画时间线（M3，9.420–9.426）

| 组件 | 说明 |
|------|------|
| `Animation/EditorAnimationTimeline.h` | 多轨时间线模型：关键帧/切线模式/标记/范围/事件、排序、ID 唯一性与结构校验、时长重算、`FindNext/PreviousEditorAnimationKeyframeTime`（跳过 muted、任意 solo 时仅 solo、可限定 trackId）与 `FindNext/PreviousEditorAnimationMarkerTime`（严格时间先后、无匹配/非法输入 Fail-Closed 不改输出） |
| `Animation/EditorAnimationTimelineState.h` | 轨道/关键帧/标记/范围/事件命令与有界撤销/重做、选择状态、关键帧剪贴板 `CopySelectedKeyframe`/`PasteKeyframeAt`（同时间覆盖）/`DuplicateSelectedKeyframe`/`DeleteSelectedKeyframe`、轨道剪贴板 `CopySelectedTrack`/`PasteTrackAt`/`DuplicateSelectedTrack`/`DeleteSelectedTrack`（唯一 Copy 命名、关键帧 ID 重映射与时间偏移）、`MoveSelectedTrack(delta)`（轨道列表相邻上下移、边界/无选中/已就位拒绝且不写历史）、`TrimSelectedTrack`、`SplitSelectedTrackAt`（右侧新轨道/关键帧 ID 重映射与时间平移/撤销）、`RetimeSelectedTrack`/`ReverseSelectedTrack`/`QuantizeSelectedTrack`/`ReduceSelectedTrack`（复用纯重定时算法，无变化/非法参数拒绝）、`RetimeTimeline(scale, offset)`（整条时间线重定时：全部轨道关键帧/标记/事件/范围按 `time*scale+offset` 变换并同步缩放 duration，入撤销；非有限/scale≤0/单位变换/负关键帧时间/负 duration 拒绝且不写历史）、`RemoveRange`/`RemoveEvent`（`AddEvent` 插入后经 `SortEditorAnimationEvents` 按时间/id 排序，`AddMarker` 插入后经 `SortEditorAnimationMarkers` 按时间/id 排序）、`SelectMarker`/`MoveMarker`（移动后按时间排序）/`SetMarkerName`（空名拒绝）、`RecalculateDuration`（按关键帧/标记/事件/范围重算 duration，无变化不写撤销历史）、`SelectRange`/`SetRange`（倒序/NaN/无操作拒绝）/`SetRangeName`（空名/同名拒绝）、`SelectEvent`/`MoveEvent`（移动后按时间排序，同值/NaN 拒绝）/`SetEventName`（空名/同名拒绝）/`SetEventPayload`（同值拒绝）、`SetSelectedKeyframeTangentMode`/`SetSelectedKeyframeTangentHandles`（逐关键帧模式与自由手柄，入撤销）、`ApplyTangentPresetToAllTracks`（全轨切线预设入撤销、失败不改时间线）、`SnapPlayheadToFrame`/`StepPlayheadByFrames`/`SnapSelectedTrackToFrames`/`SnapAllTracksToFrames`（帧网格命令，轨道吸附入撤销、无变化拒绝）、`SetTrackMuted`/`SetTrackSolo`/`SetTrackLocked`/`IsTrackLocked`（轨道静音/独奏/锁定标志命令，入撤销、无变化/未知轨道拒绝；锁定轨道拒绝关键帧增删改/重命名/插值/裁剪拆分/重定时/反转量化精简/帧吸附/排序/删除，全轨切线预设与帧吸附跳过锁定轨道）、`SetFrameRate`/`SetLoopMode`（播放设置：帧率有限且 >0、循环模式 Once/Loop/PingPong，无变化/非法拒绝，入撤销）；维度不匹配/非有限参数拒绝且不写历史 |
| `Animation/EditorAnimationSampling.h` | 轨道采样与插值（Step/Linear/Smooth）、时间环绕（Once/Loop/PingPong）、`AdvanceEditorAnimationPlayhead` 播放头推进（Once 到末尾/停止、Loop 取模、PingPong 折返并更新方向；非法输入 Fail-Closed）、`AdvanceEditorAnimationPlayheadInRange`（[rangeStart, rangeEnd] 子区间 Once/Loop/PingPong 推进；非法/越界 Fail-Closed 不改输出） |
| `Animation/EditorAnimationMarkers.h` | 标记/事件排序、裁剪、拆分（含边界去重）、范围删除与按时间查事件、`CollectEditorAnimationEventsCrossed(events, from, to, out)`（方向感知跨越事件收集并排序；非有限输入 Fail-Closed 不改输出） |
| `Animation/EditorAnimationRetiming.h` | 批量重定时、反转、量化、关键帧精简与整条时间线重定时 |
| `Animation/EditorAnimationFrames.h` | 帧网格工具：`EditorAnimationFrameDuration`/`EditorAnimationTimeToFrame`（floor）/`EditorAnimationFrameToTime`、`SnapEditorAnimationTimeToFrame`（最近帧边界）、`StepEditorAnimationTimeByFrames`（先四舍五入到帧再步进）、`SnapEditorAnimationTrackToFrames`（全部关键帧吸附并重排序、无变化拒绝）；非有限/非法帧率/越界帧号 Fail-Closed 且不改输出 |
| `Animation/EditorAnimationPoseSampler.h` | 按目标路径采样姿势（尊重轨道 `muted`；任一轨道 `solo` 时仅采样 solo 轨道）、多时间线分层混合 |
| `Animation/EditorAnimationTangents.h` | 自动切线：按归一化段参数 Hermite 约定计算 Catmull-Rom 中心差分 in/outTangent（按相邻段时长缩放，Auto 模式更新、Free/Linear/Stepped/Constant 保留）；`ApplyAnimationTangentPreset` 批量设置切线模式（Linear/Stepped/Constant 清零，Auto 重算，失败恢复原轨道）；`SetAnimationKeyTangentMode` 设置单关键帧模式（自动重算/清零/Free 保留），`SetAnimationKeyTangentHandles` 写入自由 in/out 手柄并置 Free 模式，均校验维度非有限并 Fail-Closed；非法/单关键帧轨道拒绝 |
| `Animation/EditorAnimationTimelineSerialization.h` | Schema v1 JSON/文件读写，枚举/类型/维度严格校验 |
| `Animation/AnimationTimelinePanel.h/.cpp` | 可停靠时间线面板：文件/撤销重做、轨道与关键帧/标记编辑、Auto Tangents/Linear Tangents（可撤销）、Prev/Next Frame/Snap Playhead/Recalc Duration（`RecalculateTimelineDuration`）、Frame Rate 输入与 Set FPS 按钮（`SetFrameRate`）、Loop Mode 下拉（`SetLoopMode`）、Key Auto/Linear/Stepped/Free 按钮、In/Out Tangent 输入与 Apply Free Tangents、Snap Track to Frames/Snap All Tracks、Copy/Paste/Duplicate/Delete Key 与 Copy/Paste/Duplicate/Delete Track、Add Key To First Track/Add Key To Selected Track（`AddKeyToSelectedTrack(time, value)`：优先选中轨道，否则第一条轨道）、`SampleSelectedTrackAt(time, outValues)`/`SampleSelectedTrackAtPlayhead(outValues)`（按时间线 duration/loopMode 包裹后采样选中轨道，无选中/无关键帧/非有限时间拒绝且不改输出）与 `Sampled @ Playhead` 数值显示、Track Up/Track Down 按钮、轨道列表可选中、选中轨道的关键帧列表（可点选行经 `SelectKeyframe`）、选中关键帧编辑（Key Move Time + `Move Keyframe` 经 `MoveSelectedKeyframe`、Edit Key Value + `Set Key Value` 经 `SetSelectedKeyframeValue`）、轨道行 Mute/Solo/Lock 复选框（`SetTrackMuted`/`SetTrackSolo`/`SetTrackLocked`）、Rename Track 按钮、Interpolation 下拉（Step/Linear/Smooth，`SetSelectedTrackInterpolation`）、Trim Track/Split @ Playhead、Retime Track/Retime Timeline/Reverse @ Duration/Quantize Track/Reduce Track、Add Event @ Playhead、Range Name/Start/End 与 Add Range 按钮（`AddRangeFromInputs`）、标记/范围/事件列表（可点选，事件行经 `SelectEvent` 选中）、Move Marker to Playhead/Rename Marker、Range to Playhead Span/Rename Range（`RenameSelectedRange`）、Move Event to Playhead/Rename Event/Set Event Payload（`MoveSelectedEvent`/`RenameSelectedEvent`/`SetSelectedEventPayload`）、刻度/关键帧/标记/播放头绘制、诊断状态栏、播放传输（`Playhead()`/`SetPlayhead()`/`IsPlaying()`/`TogglePlayback()`/`AdvancePlayback()`；`OnImGui` 播放时按 ImGui DeltaTime 推进并遵守 Once/Loop/PingPong，Once 末尾重启/停止，暂停恢复保留 PingPong 方向；工具栏 Play/Pause 按钮）、点击/拖拽时间线栏擦洗播放头（`SetPlayheadFromTimelineBar(localX, width)`：clamp 到 [0,duration]，非有限/宽度<=0/时长<=0 拒绝且不改播放头；Once 播放中擦到末尾停止；`DrawTimeline` `##TimelineScrubBar` InvisibleButton 实时映射）、`JumpToPreviousKeyframe`/`JumpToNextKeyframe`/`JumpToPreviousMarker`/`JumpToNextMarker` 播放头导航与工具栏 Prev Key/Next Key/Prev Marker/Next Marker 按钮、`SetPlaybackRange`/`ClearPlaybackRange`/`HasPlaybackRange`/`UseSelectedRangeForPlayback` 播放范围（区间 Loop/Once/PingPong、越界钳入、选中范围应用、工具栏 `Clear Playback Range` 与 `Use as Playback Range` 按钮）、`SetAnimationEventCallback` 播放事件回调（Once/Loop/PingPong/播放范围沿实际路径派发跨越事件，Loop 回绕边界事件与 PingPong 折返顺序） |

#### 绑定与蒙皮（M4，9.427–9.433）

| 组件 | 说明 |
|------|------|
| `Rig/EditorRigHierarchy.h` | 骨骼层级：名称唯一、父索引/无环校验、增删/重父（含环拒绝与级联删除）、`RenameRigBone`（空名/重复名/未知 ID/同名无操作拒绝，校验失败恢复原名）、子节点查询、世界姿势计算 |
| `Rig/EditorSkinWeightDocument.h` | 每顶点最多 4 影响、权重和校验/归一化、按槽设置、最近骨骼自动绑定与反距离权重、`NormalizeAllSkinWeights(doc, outNormalized*)`（临时副本结构校验后归一化所有 sum>0 顶点，未加权保持零；非法/已归一化 Fail-Closed 不改文档） |
| `Rig/EditorSkinWeightBrush.h` | 权重笔刷：半径/强度/衰减指数、镜像轴、影响槽复用/最小权重替换、绘制后归一化 |
| `Rig/EditorSkinWeightOperations.h` | 顶点映射镜像、权重文档传递、按最小权重/最大影响数清理并归一化、`SmoothSkinWeights(doc, triangles, iterations, factor)` 按三角网格唯一邻接迭代平滑权重（当前值×(1-factor)+邻居均值×factor，保留最强 4 骨并按权重降序/骨 ID 升序打破平局，孤立顶点保持，失败不改文档）、`RemoveRigBoneFromSkin(rig, doc, boneId)`（移除骨骼及后代、被删权重合并到存活根骨、存活骨骼索引下移、每顶点保留最强 4 影响并归一化；至少保留一根骨骼，非法文档/未知骨骼 Fail-Closed 且不改 rig/doc）、`BuildSkinWeightMirrorMap(doc, axis, tolerance, outMap)`（几何镜像顶点映射：轴反射位置容差内最近顶点、平局取最低索引、平面点自映射、无匹配 -1；非法文档/轴/容差 Fail-Closed 不改输出） |
| `Rig/EditorSkinWeightDiagnostics.h` | 未加权、权重和偏差、超限影响、非法骨骼索引诊断；按骨骼/总权重生成 0..1 热力图 |
| `Rig/EditorRigSkinSerialization.h` | 骨骼层级与蒙皮权重 schema v1 JSON/文件读写（新增 `SaveSkinWeightsToFile`/`LoadSkinWeightsFromFile`）；基于骨骼世界平移与顶点权重的线性混合姿势变形 |
| `Rig/EditorRigPose.h` | 骨骼 TRS（弧度欧拉）合成列主序本地矩阵；沿层级递归计算 bind/current-pose 世界矩阵、4x4 高斯消元求逆绑定矩阵、`worldPose * inverseBind` 蒙皮矩阵；`DeformSkinnedPositionsWithMatrices` 以最多 4 权重线性混合变换顶点；`EditorRigPoseSnapshot` + `CaptureRigPose`/`ApplyRigPoseSnapshot`（按骨 ID 校验完整匹配、无效骨架/缺失骨/非有限值/重复 ID Fail-Closed 且不改输出）、`MirrorRigPoseX`（X 反射共轭：translation.x 与 Euler y/z 取反，x/scale 保持）、`MirrorRigPoseY`（Y 反射共轭：translation.y 与 Euler x/z 取反）、`MirrorRigPoseZ`（Z 反射共轭：translation.z 与 Euler x/y 取反）；非法骨架/奇异绑定/矩阵数量不匹配 Fail-Closed |
| `Rig/EditorRigSkeletonBridge.h` | `BuildEngineSkeletonFromRig`：按父先于子遍历使用 bind 世界矩阵与姿势本地矩阵构建运行时 `Skeleton`，校验绑定矩阵可逆、无重复名称，调用 `UpdateWorldPoses` 生成与编辑器一致的蒙皮矩阵；失败不改输出 Skeleton |
| `Rig/RigSkinPanel.h/.cpp` | 可停靠绑定与蒙皮面板：增骨、骨骼点选（`SelectBone`/`SelectedBoneId`）与 `RenameSelectedBone`（重命名后清理旧变形求值）、自动绑定、权重清理、Smooth Weights（需选中网格顶点数与 Skin 顶点数一致）、Rig/Skin 文件保存加载、Reset Pose、Root +X 姿势偏移、`OffsetBoneRotation(boneId, rotationDelta)`（骨骼局部姿态欧拉弧度增量叠加并清理变形求值，非有限/未知骨拒绝且不改骨架；工具栏 Pose Rotate (deg) 输入与 Rotate Bone 按钮，角度转弧度后作用于选中骨或根骨）、`RotateSelectedBoneYDegrees(degrees)`（绕 Y 轴旋转选中骨，无选中用根骨；工具栏 `Pose Rot Y +15`/`Pose Rot Y -15` 快捷按钮）、Copy/Paste Pose 与 Mirror Pose X/Y/Z 按钮（清理旧变形求值状态）、`RemoveSelectedBone`/Remove Bone（经 `RemoveRigBoneFromSkin` 重映射蒙皮权重并清除选中骨）、`WeightBrush()` 与 `PaintSelectedBoneWeightsAt(center)`（按选中骨的 rig 索引用 `PaintSkinWeightBrush` 以半径/强度/衰减/镜像轴涂刷并归一化，无选中骨/文档无效/参数非有限或越界/无变化均拒绝且不改 Skin，成功后清理变形求值）、`EvaluatePoseSkinning` 计算变形顶点并显示数量、层级列表（可点选 + Rename Bone/Remove Bone/Mirror Pose）、Weight Paint 区（Radius/Strength/Falloff 滑杆、Mirror 下拉 None/X/Y/Z、Brush Center 与 Paint Weights 按钮）、`SelectedBoneWeightHeatmap()`（按选中骨 rig 索引经 `ComputeSkinWeightHeatmap` 返回归一化 0..1 每顶点热力图，无选中骨/文档无效/骨索引越界返回空）、`SetSkinVertexInfluence(vertexIndex, slot, boneIndex, weight)`（经 `SetSkinInfluence` 设某顶点某影响槽的骨索引与权重并归一化，越界/负值/非有限/文档无效 Fail-Closed 且不改 Skin，成功后清理变形求值）、诊断与选中网格导入、Selected Bone Heatmap 显示（加权顶点计数）与 Vertex Influence 区（Vertex Index/Slot/Bone Index/Weight 输入与 Set Vertex Influence 按钮）、`AddChildBoneToSelected(name)`（以单位局部变换在选中骨下新增子骨、无选中时加为根骨，同步 Skin boneCount 并清理变形求值，空名/重名/非法状态返回 0）、`ReparentSelectedBone(newParentBoneId)`（将选中骨改挂到指定骨 id，0 表示根；无选中/未知父骨/父骨未变/成环均拒绝且不改骨架，成功后清理变形求值）、工具栏 Add Child Bone 按钮与层级区 New Parent ID/Reparent 控件、`CleanupWeights(minWeight, maxInfluences)`（可配置清理阈值与 1..4 最大影响数，校验失败/无效文档不改 Skin，成功清旧姿势求值；工具栏 Min/Max 输入与 Clean Weights 按钮）、`MirrorWeights(axis, tolerance=1e-4)`（经几何镜像映射镜像权重，无自镜像对/非法参数/无效文档拒绝且不改 Skin，成功清旧姿势求值；Skin 面板 Mirror Weights X/Y/Z 按钮）、`CopyWeights()`/`PasteWeights()`/`HasWeightClipboard()`（权重剪贴板经 `TransferSkinWeights` 覆盖当前 Skin，顶点数不匹配/无效拒绝且不改 Skin，成功清旧姿势求值；Skin 面板 Copy/Paste Weights 按钮）、`ScaleBonePose(boneId, scaleFactor)`（局部姿势缩放分量相乘；非有限/零分量、未知骨、非法结果拒绝并恢复骨架，成功清旧姿势求值）、`ResetSelectedBonePose()`（选中骨/无选中根骨 localPose 恢复 bindLocal；空/无效骨架、未知选中骨拒绝，成功清旧姿势求值；工具栏 Pose Scale 输入、Scale Bone 与 Reset Selected Pose 按钮）、`NormalizeWeights()`（全量归一化包装，成功清旧姿势求值）与工具栏 `Normalize Weights` 按钮 |

#### 雕刻（M5，9.434–9.439）

| 组件 | 说明 |
|------|------|
| `Sculpt/EditorSculptMesh.h` | 雕刻网格：位置/法线/遮罩/锁定、三角形索引、校验、法线重算、包围盒 |
| `Sculpt/EditorSculptBrush.h` | Draw / Inflate / Smooth / Pinch / Flatten / Grab / Clay / Scrape / Mask / Crease 笔刷，半径/强度/衰减、负强度反向雕刻（Draw/Inflate 沿法线内拉、Pinch 外扩、Flatten/Clay/Scrape 反向、Mask 负强度擦除遮罩并钳制 0..1）、非有限半径/强度/衰减整体拒绝、遮罩衰减影响（Mask 笔刷无视遮罩衰减按衰减绘制）、Scrape 仅将平均法线正侧顶点压向平面、Crease 将顶点切向拉向中心并沿平均法线内凹（切向 amount×0.25、法向内凹 amount×0.1）、`mirrorMask` X/Y/Z 多轴镜像对称（`CollectSculptBrushCenters` 生成去重后的中心集，`ApplySculptBrush` 共用）、锁定顶点跳过 |
| `Sculpt/EditorSculptStroke.h` | 笔触管理（开始/追加/结束）、遮罩绘制/清除/反相/邻接 Laplacian 模糊（`PaintSculptMask` 跳过锁定顶点并校验中心/半径/数值有限且半径 >0，数值钳制 0..1；清除/反相/模糊同样跳过锁定顶点）、`GrowSculptMask`/`ShrinkSculptMask`（按三角邻接迭代朝未锁定邻居最大/最小 mask 以 strength(0,1] 混合并钳 0..1；锁定顶点不变且不传播；非法输入 Fail-Closed） |
| `Sculpt/EditorSculptCompositing.h` | 笔触应用、法线重算、网格平滑、`SubdivideSculptMesh`（Loop 细分 1..3 次：确定性共享边中点、边界/内部 Loop 权重、遮罩平均/锁定 OR、法线重算、250k 顶点/500k 三角保护；非法/非流形/退化 Fail-Closed 不改网格）、`ConvertSculptMeshToEngineMesh`（雕刻网格→引擎 Mesh：复制位置/法线/三角形与默认其余顶点属性；非法或无三角网格拒绝且不改输出）、`DecimateSculptMesh(mesh, cellSize)`（体素聚类减面：同格最低索引代表保留位置、合并 mask 平均钳 0..1、locked OR；丢退化面/压缩顶点/重算法线；非法网格/cellSize、无合并或结果无面 Fail-Closed 不改网格）、`SymmetrizeSculptMesh(mesh, axis, keepPositive, epsilon)`（按轴保留一侧并镜像/缝合对称面顶点、保留 mask/locked、反绕序镜像面、重算法线；非法/无保留面 Fail-Closed） |
| `Sculpt/EditorSculptSerialization.h` | 网格诊断、schema v1 JSON/文件读写 Fail-Closed |
| `Sculpt/SculptPanel.h/.cpp` | 可停靠雕刻面板：笔刷选择/参数（含 Clay/Scrape/Mask/Crease）、`Brush()` 访问器、Radius/Strength/Falloff 滑杆与 Invert 复选框（负强度反向雕刻）、Mirror X/Y/Z、`ApplySculptDab(center)`（按当前笔刷在中心落笔并重算法线；非法中心/笔刷参数/网格拒绝并恢复网格）、笔触生命周期 `BeginStrokeAt`/`AppendStrokePointAt`/`EndStroke`（按序应用全部落笔并重算法线，失败恢复网格）/`CancelStroke`、`BrushCenter()`、`BrushOutlineCenters()`（`BrushCenter` 加 `Brush().mirrorMask` 镜像中心，去重同 `CollectSculptBrushCenters`）、`ViewportPointToBrushCenter(localX, localY, width, height, outCenter, pixelsPerUnit=40)`（视口局部像素→雕刻空间 XZ 投影，与预览一致的 40px/单位映射、Y=0；非有限/非正尺寸或单位/越出视口拒绝且不改输出）、`PickBrushCenterAt(...)`（写入 BrushCenter，非法不改）、视口左键按下-拖动-释放笔触（`InvisibleButton` + `IsItemActivated`/`IsItemActive`/`IsItemDeactivated`：按下经 `BeginViewportStrokeAt` 拾取 BrushCenter 并开始笔触、拖动经 `AppendViewportStrokePointAt` 追加点（同位置 1e-5 去重）、释放 `EndStroke` 整体应用并重算法线；单次点击等价单点落笔）与笔刷中心点标记及按 `radius*scale` 绘制的笔刷轮廓圆环（含镜像轴副本）、撤销/重做历史（`kMaxUndoDepth=32`、`CanUndo`/`CanRedo`/`UndoDepth`/`RedoDepth`/`Undo`/`Redo`；`ApplySculptDab` 与 `EndStroke` 在网格实际变化时记录快照、新编辑清空 redo；`SmoothMesh`/`ClearMask`/`InvertMask`/`BlurMask` 包装仅在网格变化时记录撤销；工具栏 Undo/Redo 按钮）、Smooth Mesh / Blur Mask 迭代次数输入（`m_SmoothIterations`/`m_MaskBlurIterations` 传入 `SmoothMesh`/`BlurMask`，0 拒绝）、平滑、遮罩清除/反向/模糊、保存/加载、诊断（含 `RecomputeSculptBounds` 包围盒显示）、线框/顶点预览、选中网格导入、`ApplyToSelectedMesh()`（雕刻网格写回绑定的引擎 Mesh：顶点数与索引一致时仅回写位置/法线并保留 UV/颜色/切线/Span/顶点标志，否则按转换结果替换并清空 Span/顶点标志；无绑定目标/网格非法/无三角拒绝且不改目标）、工具栏 Apply To Selected Mesh 按钮、`ImportSelectedMesh()`（将绑定的场景网格导入雕刻网格：位置/法线/三角形，mask/lock 重置、name 取选中对象名，结果变化时记录撤销；无绑定/无效拒绝）、`LoadMeshFile(path)`（经 `LoadSculptMeshFromFile` 载入并替换当前雕刻网格，变化时记录撤销，非法文件拒绝且不改当前网格）、Grab 笔刷拖拽差值（`AppendStrokePointAt` 与 `AppendViewportStrokePointAt` 追加的点以相对上一笔触点的 center 差作为 `grabDelta`，视口拖动/非视口笔触均生效；`ApplySculptDab` 使用 `Brush().grabDelta`）、顶点锁定（`SetVerticesLockedInRadius(center, radius, locked)` 与 `SetAllVerticesLocked(locked)`，锁定顶点被所有笔刷跳过；仅标志实际变化时记录撤销；预览中锁定顶点显示为蓝色）、工具栏 Lock In Radius/Unlock In Radius/Unlock All 按钮、`PaintMaskInRadius(center, radius, value)`（经 `PaintSculptMask` 在半径内绘制遮罩，锁定顶点保持不变；仅遮罩变化时记录撤销）与 Mask Value 输入/Mask In Radius 按钮、Brush Center 输入与 Sculpt Dab/Begin Stroke/Stroke Point/End Stroke/Cancel Stroke 按钮、`SubdivideMesh(iterations)` 细分包装（成功入撤销并可 Undo/Redo，失败不改网格/不写历史）与工具栏 `##SculptSubdivideIterations` 输入/`Subdivide Mesh` 按钮、`DecimateMesh(cellSize)` 减面包裹（成功入撤销并可 Undo/Redo，失败不改网格/不写历史）与工具栏 `##SculptDecimateCellSize` 输入/`Decimate Mesh` 按钮、`GrowMask`/`ShrinkMask` 包装（仅实际变化时入撤销，失败不改网格/不写历史）与工具栏迭代/强度输入及 `Grow Mask`/`Shrink Mask` 按钮、`SymmetrizeMesh(axis, keepPositive, epsilon)` 包装（仅变化入撤销）与工具栏轴/侧切换及 `Symmetrize Mesh` 按钮 |

### <span class="material-symbols-outlined">bug_report</span> 调试系统

| 组件 | 说明 |
|------|------|
| `CrashHandler` | 崩溃报告系统 — MiniDump + 截图 + 分配器状态转储 |
| `StackTrace` | 堆栈回溯（基于 DbgHelp） |
| `ScreenshotCapture` | 崩溃时自动截屏 |
| `CrashContext` | 崩溃上下文数据结构 |
| `Profiler` | Tracy 性能剖析集成 |
| `OpenGLPhysicsDebugDraw` | 2D 物理调试可视化（碰撞体轮廓/关节/质心） |
| `OpenGLPhysicsDebugDraw3D` | 3D 物理调试可视化（Sphere/Box/Capsule/Line/Axes） |
| `JoltDebugRenderer` | TLS 无锁 Jolt 原生调试渲染转发 |
| `ConsoleVariable` | 控制台变量系统，支持运行时修改 |
| `ConsoleCommandRegistry` | 控制台命令注册表 |

---

## <span class="material-symbols-outlined">eco</span> 分支策略

本项目以 `master` 为主分支；当前工作来自 `avalonia` 与 `arch-refactor` 分支并已同步/合并到 `master`（含 DCC 创作工具链 9.404–9.443）。
另保留以下长期分支：

### `master` 分支（当前主干）
**主分支** — 使用 OOP 风格的 `GameObject` + `Component` 模型，并承载托管 Nova Editor。

- 渲染：OpenGL 4.6 + Vulkan 1.3（Vulkan 后端编译/像素验证状态见 `docs/Handoff-Vulkan-Headless-GPU-Verification.md`）
- 物理：Box2D 3.1（2D）+ Jolt Physics 5.5（3D，v4.0-v7.0 迭代）
- 实体：`GameObject` — 组件化 `shared_ptr<Component>` 容器
- 变换：`TransformComponent`（Quat）+ `TransformSystem`（版本号批处理）
- 事件：`EventBus` — 类型安全 Pub/Sub
- 编辑器：C++ 原生 ImGui `EngineEditor`（含 UV / Material Graph / Animation Timeline / Rig and Skin / Sculpt 可停靠面板）+ 托管 `src/Nova.Editor.*` / `src/Nova.UI.*`（native bridge ABI v1.65 / ops 0..128，详见 `bridge/include/editor_bridge/capi.h` 与 `docs/Project-Gap-Register.md`）

### `ECS` 分支（实验性）
**ECS 架构实验分支** — 使用 Archetype-based 数据导向设计，同步 master 分支所有物理改进。

- 64-bit Generational EntityHandle（32-bit Index + 32-bit Generation）
- 16KB Cache-aligned Chunk 内存块（ComponentMeta 安全处理非 POD 类型）
- Archetype 组件签名分类 + 自动迁移
- EntityCommandBuffer（延迟结构性变更，解决遍历安全性）
- Query 引擎（Archetype 匹配缓存 + Chunk 迭代器）
- SparseSet 实体池（O(1) 分配/释放）
- ECSBridge（GameObject ↔ EntityHandle 双向映射，向后兼容）
- **ECS 物理同步**: `PhysicsSyncSystem` 三级同步管线、`Joint3DComponent`、`CollisionListenerComponent`

> ECS 分支保留 Archetype 实验线；其 D3D12 / 物理后端等通用改进另在 `GPU_PHYSIC_SUBSYSTEM` 等分支线上维护。

---

## <span class="material-symbols-outlined">science</span> 沙盒示例

| 目标 | 说明 |
|------|------|
| **`Sandbox`** | 基础应用入口，仅创建窗口和运行主循环 |
| **`InputTest`** | 输入系统测试 — WASD/鼠标/按键映射 |
| **`SpriteBatchTest`** | 精灵批处理渲染性能测试 |
| **`GameObjectTest`** | 游戏对象 / Transform / Sprite 组件测试 |
| **`TextureManagerTest`** | 纹理缓存与资源管理测试 |
| **`PhysicsTest`** | Box2D 物理集成测试 — 碰撞/堆叠/关节/鼠标拖拽/调试绘制 |
| **`BarePhysicsTest`** | 无渲染的裸物理测试，仅验证物理模拟正确性 |
| **`AudioTest`** | OpenAL 3D 空间音频测试 — WASD 移动音源/音高音量控制 |
| **`AudioSystemTest`** | 音频系统组件集成测试 |
| **`CollisionAudioTest`** | 碰撞音效测试 — 不同材质(Stone/Wood/Metal)碰撞发声 |
| **`ImGuiDemo`** | Dear ImGui 集成演示 — Docking 布局/基本控件/交互 |
| **`ImGuiTest`** | ImGui 功能测试 — 窗口管理/输入抢占/性能窗口 |
| **`SerializationTest`** | 场景 JSON 序列化/反序列化单元测试 |
| **`ComplexSceneTest`** | 复杂场景序列化与重建测试 |
| **`MarioDemo`** | <span class="material-symbols-outlined">flag</span> 超级马里奥 Demo — 2D 平台游戏完整实现，含 BGM |
| **`AudioPhysicsSandbox`** | <span class="material-symbols-outlined">flag</span> 综合演示 — 物理+音频+输入 |
| **`EditorDemo`** | <span class="material-symbols-outlined">flag</span> 编辑器框架演示 — EngineEditor 全功能面板 |
| **`SystemTest`** | <span class="material-symbols-outlined">flag</span> 系统综合测试 — JobSystem/FileSystem/Config/混合调度 |
| **`_3DTest`** | <span class="material-symbols-outlined">flag</span> 3D 渲染测试 — 3D 光照 / 延迟渲染管线验证 |
| **`AnimationTest`** | <span class="material-symbols-outlined">flag</span> 动画系统测试 — 骨骼/蒙皮/混合树基础功能 |
| **`AnimationDemo`** | <span class="material-symbols-outlined">flag</span> 动画系统演示 — 骨骼动画播放与混合展示 |
| **`CrashTest`** | 崩溃报告测试 — 触发 SEH 异常验证 CrashHandler |

---

## <span class="material-symbols-outlined">folder</span> 项目结构

```
game-engine-demo/
├── assets/
│   ├── shaders/                      # GLSL / SPIR-V 着色器
│   ├── sounds/                       # 音频资源
│   ├── scenes/                       # 场景文件（.json / .yaml）
│   └── textures/                     # 纹理贴图
├── engine/                           # 引擎核心库 (EngineCore)
│   ├── include/Engine/
│   │   ├── Animation/                # 动画系统
│   │   ├── Audio/                    # 音频工具
│   │   ├── Box2D/                    # Box2D 物理实现
│   │   ├── Core/                     # 抽象接口层与核心工具
│   │   │   ├── ECS/                  # ECS 架构（PhysicsComponents/SyncSystem）
│   │   │   ├── GameObject/           # 游戏对象与组件（Transform v4.0 四元数）
│   │   │   ├── Physics/              # 物理接口（IPhysicsWorld/3D + 数据结构）
│   │   │   ├── RHI/                  # 渲染硬件接口（IRHIDevice/List/SwapChain）
│   │   │   └── Resources/            # 资源管理（AssetRegistry/GUID/SceneSerializer）
│   │   ├── Debug/                    # 调试系统
│   │   ├── Editor/                   # 编辑器框架
│   │   │   ├── Animation/             # 时间线模型/采样/重定时/序列化/面板 (9.420-9.426)
│   │   │   ├── MaterialGraph/         # 材质图模型/编译/预览/序列化/布局 (9.413-9.419)
│   │   │   ├── Rig/                   # 骨骼层级/蒙皮权重/笔刷/诊断/面板 (9.427-9.433)
│   │   │   ├── Sculpt/                # 雕刻网格/笔刷/笔触/合成/面板 (9.434-9.439)
│   │   │   ├── EditorCanvas2D.h       # 共享 2D 画布 (9.404)
│   │   │   ├── EditorIncrementalTransaction.h # 稀疏增量事务 (9.405)
│   │   │   ├── EditorSurfaceBrush.h   # 表面笔刷 (9.406)
│   │   │   ├── EditorUv*.h / UvEditorPanel.* # UV 文档/展开/诊断/布局/面板 (9.407-9.412)
│   │   │   ├── MaterialGraphPanel.*   # 可停靠材质图面板 (9.419)
│   │   │   └── RigSkinPanel.cpp / SculptPanel.cpp # 绑定蒙皮与雕刻面板 (9.433/9.439)
│   │   ├── Jolt/                     # Jolt Physics（World/Body/Joint3D/DebugRenderer/
│   │   │                               CharacterController + v4.0-v7.0 迭代）
│   │   ├── OpenAL/                   # OpenAL 音频实现
│   │   ├── OpenGL/                   # OpenGL 渲染实现
│   │   ├── Platform/                 # 平台层（GLFW 窗口/输入）
│   │   ├── Rendering/                # 渲染管线（SceneRenderer/ComputeCulling/IDBuffer）
│   │   ├── Vulkan/                   # Vulkan 渲染实现
│   │   └── Types.h / Config.h / EventBus.h / JobSystem.h / ...
│   └── src/                          # 引擎源码
│       ├── Jolt/                     # Jolt 实现（+JoltDebugRenderer/JoltJoint3D/
│       │                               JoltCharacterController3D）
│       ├── Core/ECS/                 # PhysicsSyncSystem v7.0（关节生命周期/CCT 步进）
│       └── ...
├── sandbox/                          # 沙盒测试可执行文件
├── docs/                             # 项目文档（Physics-Subsystem-Summary.md）
├── third_party/                      # 第三方库
└── CMakeLists.txt / LICENSE.txt / README.md
```

---

## <span class="material-symbols-outlined">toolbox</span> 第三方依赖

| 库 | 版本 | 用途 |
|----|------|------|
| [Box2D](https://github.com/erincatto/box2d) | 3.1 | 2D 物理模拟 |
| [Jolt Physics](https://github.com/jrouwe/JoltPhysics) | 5.5 | 3D 物理引擎（多线程 JobSystem） |
| [glfw](https://github.com/glfw/glfw) | 最新 | 跨平台窗口创建和输入处理 |
| [glad](https://github.com/Dav1dde/glad) | 2+ | OpenGL 4.6 函数加载 |
| [glm](https://github.com/g-truc/glm) | 1.1+ | 图形数学库 |
| [OpenAL Soft](https://github.com/kcat/openal-soft) | 1.25.2 | 3D 空间音频 |
| [Dear ImGui](https://github.com/ocornut/imgui) | 1.92+ | 即时模式 GUI 框架 |
| [ImGuizmo](https://github.com/CedricGuillemet/ImGuizmo) | 最新 | 3D 变换操纵器 |
| [nlohmann/json](https://github.com/nlohmann/json) | 3.11.3 | JSON 序列化 |
| [yaml-cpp](https://github.com/jbeder/yaml-cpp) | 最新 | YAML 序列化（场景/材质） |
| [spdlog](https://github.com/gabime/spdlog) | 1.x | 高性能日志库 |
| [stb](https://github.com/nothings/stb) | 最新 | 纹理加载 + 音频解码 |
| [Vulkan Memory Allocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) | 2.1.x | Vulkan 显存管理 |
| [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross) | 最新 | SPIR-V 着色器反射 |
| [FreeType](https://github.com/freetype/freetype) | 最新 | 字体栅格化 |
| [Tracy](https://github.com/wolfpld/tracy) | 最新 | 实时性能剖析 |
| [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) | 1.4.x | Vulkan 头文件 |
| [shaderc](https://github.com/google/shaderc) | 2026.x | GLSL→SPIR-V 编译（CI 强制产物） |

---

## <span class="material-symbols-outlined">warning</span> 注意事项

- 项目处于**快速迭代阶段**，API 和架构可能随时变更
- 渲染后端支持 **OpenGL 4.6** 和 **Vulkan 1.3**；Vulkan 的实际能力以 CI 探针实测为准（见 `docs/Handoff-Vulkan-Headless-GPU-Verification.md`），**D3D12** 在独立分支线上迭代
- **物理引擎 v4.0-v7.0**：四元数 → 碰撞管道 → Batch API → TLS DebugRenderer → SetShape → CharacterController → Joint3D → 碰撞路由
- 零 stub 承诺：CreateJoint/DestroyJoint/CharacterVirtual 全生产级实现
- ECS 架构在 `ECS` 分支上维护，`master` 分支使用 OOP `GameObject`+`Component` 模型并承载托管 Nova Editor
- Windows 构建需要安装 **Visual Studio 2022**（MSVC v14.4+）
- Vulkan 后端需要安装 **Vulkan SDK**，cmake 会自动检测
- ImGui / JoltPhysics 使用 git submodule 引入，克隆时需 `--recursive` 或执行 `git submodule update --init --recursive`
- Tracy Profiler 在 Debug 配置下默认启用，Release 配置下自动关闭

---

## Nova UI / Nova Editor（托管编辑器层）

托管编辑器基础层与 C++ 引擎/ImGui 编辑器并行存在，通过 native bridge 访问引擎运行时（不替代 native 编辑器）：

```powershell
dotnet build Nova.sln
dotnet test Nova.sln
dotnet run --project src/Nova.Editor.App/Nova.Editor.App.csproj
dotnet run --project samples/Nova.UI.Playground/Nova.UI.Playground.csproj
```

当前交付状态（Debug，已验证）：`test_bridge` 244/244、`test_assetimport` 291/291、
`test_physics` 92/92、UI Core 292/292、非 real-process Integration 758/758
（过滤口径另含 DockLayoutHistory 单独补跑 6/6）。
真实进程套件需要无并发负载的干净环境；CI 默认跑 Release 全量、native 矩阵与格式门禁。

### Native / DCC 编辑器验证（本地 Debug，9.599）

当前 `master` 上的 C++ 原生编辑器与 3D 创作工具链回归结果：

| 目标 | 结果 |
|------|------|
| `test_viewport_gizmo` | **394/394** 通过（覆盖相机书签 JSON 校验与持久化往返/损坏文件失败关闭、动画片段 JSON 严格持久化/保存读盘与损坏文件失败关闭、资产打开路由/资产浏览器打开回调失败关闭/动画片段按 GUID 去重与非法 GUID 拒绝、偏好设置范围校验/草稿写入与保存失败关闭/即时应用回调、动画编辑器状态机参数唯一命名/过渡去重与节点删除重映射/默认状态保护/播放时钟循环与失败关闭、默认停靠布局切分/区域无重叠无缺口/非法尺寸与比例失败关闭/窗口停靠计数、性能分析器火焰图聚合/帧预算判定/模块页钳制与火焰图开关、共享基础层、检视器多目标归一化/混合值标记/变换偏移编辑与撤销小写快照键、层级批量删除/重挂撤销/Create Empty Parent 分组恢复/检视器修改回调、删除撤销整棵子树/变换/组件/顺序恢复、资产浏览器拖拽回调/列表拖拽源/资格失败关闭、视口回调接线/资产拖放落点与负载解析、层级面板颜色标签/选择去重/事件订阅生命周期、控制台焦点捕获/频道过滤/非法正则失败关闭、检视器锁定只读/组件过滤/头部活动与名称撤销快照、状态栏通知计时渲染/任务取消与进度钳制、撤销命令合并/组件增删撤销重做、性能分析器 GPU 通道聚合/物理步进统计/时间轴悬停映射、引擎资源浏览器分类扫描/搜索过滤/多类型网格、层级面板对象锁定/子树保护、PIE 播放克隆隔离/生命周期与失败关闭、场景面板中介选中/加载同步与单场景高亮与未知名称失败关闭、大纲隐藏子树剪枝/按名定位/选中监听自我注销、撤销栈分组复合命令、依赖追踪回调锁安全/确定性序列化/失败回滚/依赖面板修复、曲线编辑器求值/JSON 持久化/时间线事件手柄绘制、EditorCamera 网格/角度吸附与旋转锁定、场景查看器分类/搜索/热力图/高亮/叠加包围盒、资产数据库文件监视/元数据全字段持久化、VFX Block 搜索/上下文拖放/编译/预览/撤销、ShaderGraph 节点对齐/分布与快速搜索、资产浏览器 VFS 导航/挂载扫描/搜索过滤/列表视图、场景组编辑/校验/持久化、资产数据库复制与 UV 选区归一化、层级面板子树复制保留变换/组件与撤销、材质图 Min/Max/Append、时间线播放事件回调、ShaderGraph Reroute/Custom HLSL/Subgraph 与持久化、按材质选面纯函数、材质图 ComponentMask/Swizzle、标准视图清除 Roll、UV Pack 旋转岛、雕刻 Symmetrize、比例编辑 Connected Only、VFX 编译输出 Block 属性与 Spawn/Output 上下文、蒙皮全量权重归一化、网格边吸附、VFX 全类别 Block 注册与生成、网格 Recalculate Outside 与内部面清理、相机书签全状态恢复、UV 通道拷贝/交换/清空、岛平均缩放/球面投影、More/Less 与重叠/退化/合并选择、材质图含 Fresnel/Checker/Abs/Saturate/Step、雕刻遮罩 Grow/Shrink、VFX Vortex/Collision/Trail/Light 块编译与 JSON 往返、ShaderGraph Vector4/Gradient/TexelSize 与 Clone 默认值保留、时间线含关键帧/标记跳转/播放子区间/自动切线/采样/帧网格步进吸附/逐关键帧切线模式与自由手柄/可撤销预设/关键帧与轨道剪贴板/轨道排序/裁剪拆分/重定时反转量化精简/标记范围事件含移动重命名改写、绑定蒙皮/权重平滑/矩阵姿势求值/面板姿势与文件往返/姿势剪贴板与 X 镜像/运行时 Skeleton 桥接、雕刻含 Clay/Scrape/Mask/Crease/镜像/遮罩、网格编辑增强、网格比例编辑、平面裁剪/二分切割、区域挤出/内插/Loop 细分/Spin/Screw、顶点 Rip/Split 与合并到活动顶点、面区域分离、翻转三角边、锐边边分离 Edge Split、凸包 Convex Hull、平滑/平直着色、顶点色填充/反转（RGB/RGBA）、高级选择过滤含锐边/关联共面片/内部面/最短路径选择、屏幕矩形/圆形/套索子元素框选、表面/顶点吸附、网格清理/聚类减面/松散部件拆分与分离/按材质分离、网格统计/流形/绕序分析、元素排序、多对象 Join 合并、Twist/Taper/Bend/Displace/径向阵列变形、对象落地/场景表面落地/网格吸附/缩放对齐/选中吸附到活动对象、枢轴感知变换/To Sphere/吸附、Origin to Geometry/3D Cursor、变换烘焙/重置、修改器栈含细分曲面/Cast/Shear/Displace/Screw/EdgeSplit/ConvexHull 持久化、选中绑定与面板状态） |
| `test_editor_layout` | **11/11** 通过（面板标题唯一性、停靠项、默认可见性与双向可见性同步扫描） |
| `EditorDemo` | 构建通过 |
| 全量 Debug 构建 | 通过（9.545 编译优化 + 9.546 头文件依赖收敛：全部 32 测试目标 / 36 sandbox 目标构建通过；`Scene.h`/`Config.h`/`UndoSystem.h`/`Prefab*`/`SceneSerializerV1.h`/`EngineEditor.h` 等公共头不再包含 `nlohmann/json.hpp`，`ViewportPanel.h` 已前置声明并移出网格辅助头） |
| 额外回归 | `test_bridge` 244/244、`test_content` 195 通过 + 1 跳过、`test_core` 138/138、`test_io` 262/262、`test_physics` 92/92、`test_gp01` 22/22、`test_assetimport` 291/291、`test_animation` 129/129、`test_debugdraw` 45/45 |

复现命令：

```powershell
cmake --build build --config Debug --target test_viewport_gizmo EditorDemo test_editor_layout
ctest --test-dir build -C Debug -R "test_viewport_gizmo|test_editor_layout" --output-on-failure
```

- 交付/差距台账：[docs/Project-Gap-Register.md](docs/Project-Gap-Register.md)
- 设计说明：[docs/Nova-UI-v0.2-Editor-Foundation.md](docs/Nova-UI-v0.2-Editor-Foundation.md)
- UI 规范：[docs/ui-spec/README.md](docs/ui-spec/README.md)
- 架构决策：[docs/decisions/ADR-001-ui-foundation-scope.md](docs/decisions/ADR-001-ui-foundation-scope.md)
- 迁移指南：[docs/migration/legacy-avalonia-to-nova.md](docs/migration/legacy-avalonia-to-nova.md)
- 提交前审计：[docs/Nova-UI-v0.2-Precommit-Audit.md](docs/Nova-UI-v0.2-Precommit-Audit.md)
- 生命周期切片：[docs/Nova-UI-Lifecycle-v0.1.md](docs/Nova-UI-Lifecycle-v0.1.md)

EC-06..EC-09（3D/材质/物理编辑、项目构建、高级模块、最终验收）仍未闭合；
详见 `docs/Project-Gap-Register.md`。

---

## <span class="material-symbols-outlined">description</span> 许可证

本项目采用 **MIT License** 开源。详见 [LICENSE.txt](./LICENSE.txt)。

项目仍处于试验阶段，不具有投入生产的可能，请慎重考虑使用。
